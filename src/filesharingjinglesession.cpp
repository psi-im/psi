#include "filesharingjinglesession.h"
#include <QCache>
#include <QDateTime>
#include <QHash>
#include <QPointer>
#include <QTimer>
#include <algorithm>
#include <iris/jingle-ft.h>
#include <iris/jingle-session.h>
#include <iris/jingle-transport.h>
#include <iris/xmpp_caps.h>
#include <iris/xmpp_client.h>
#include <iris/xmpp_jid.h>
#include <utility>

namespace J  = XMPP::Jingle;
namespace FT = J::FileTransfer;

class FileSharingJingleSession::Private {
public:
    struct Request {
        FT::File                  file;
        QPointer<QObject>         consumer;
        Ready                     ready;
        QPointer<FT::Application> app;
        bool                      cancelled = false, verified = false, accepted = false, closing = false;
        bool                      retireScheduled = false, retireNow = false;
        bool                      forcedIbb = false;
        QString                   preferredTransportNs;
    };
    struct Peer {
        XMPP::Jid                       jid;
        QPointer<J::Session>            session;
        QList<std::shared_ptr<Request>> queue, parts;
        std::shared_ptr<Request>        current;
    };
    FileSharingJingleSession             *q;
    QPointer<J::Manager>                  manager;
    QHash<QString, std::shared_ptr<Peer>> peers;
    bool                                  scheduled = false;

    // The queue can disappear between ranges. Keep the wait budget outside
    // Peer, but never cache data from disco here: only Iris verifies caps.
    QHash<QString, XMPP::CapsSpec>  waiting;
    QCache<QString, XMPP::CapsSpec> attempted { 64 };

    void finishWait(const QString &address, const XMPP::CapsSpec &spec)
    {
        if (waiting.value(address) != spec)
            return;
        waiting.remove(address);
        attempted.insert(address, new XMPP::CapsSpec(spec));
        schedule();
    }

    bool waitForCaps(const XMPP::Jid &jid)
    {
        auto *caps = manager->client()->capsManager();
        const auto spec = caps->capsSpec(jid);
        if (!caps->isEnabled() || !spec.isValid() || XMPP::CapsRegistry::instance()->isRegistered(spec))
            return false;
        const auto address = jid.full();
        if (const auto *previous = attempted.object(address); previous && *previous == spec)
            return false;
        if (waiting.value(address) != spec) {
            waiting.insert(address, spec);
            // Only the media queue times out. Keep the shared task alive so a
            // late verified response can upgrade the next independent range.
            QTimer::singleShot(5000, Qt::PreciseTimer, q, [this, address, spec] { finishWait(address, spec); });
            caps->requestCaps(jid); // Also join an existing lookup for this spec.
        }
        return true;
    }

    // Older installed Iris SDKs notify successful lookups only. Their error
    // path still has the same bounded wait.
    template<typename Caps>
    auto watchCompletion(Caps *caps, int) -> decltype(&Caps::capsRequestFinished, void())
    {
        QObject::connect(caps, &Caps::capsRequestFinished, q, [this](const XMPP::CapsSpec &spec) {
            for (const auto &address : waiting.keys(spec))
                finishWait(address, spec);
        });
    }
    void watchCompletion(XMPP::CapsManager *, ...) { }

    // A verified range teaches the pool which transport actually worked for
    // this peer and file. A later independent session can try it first; Iris
    // still owns transport negotiation and fallback for that session.
    struct LearnedTransport {
        QString ns;
        qint64  expiresAt = 0;
    };
    QHash<QString, LearnedTransport> learnedTransports;
    static constexpr int            LearnedTransportLifetimeMs = 5 * 60 * 1000;
    static constexpr int            MaxLearnedTransports = 64;

    static QString affinityKey(const XMPP::Jid &jid, const FT::File &file)
    {
        if (!file.size())
            return {};
        // Ranged hashes vary between requests; only the immutable whole-file
        // content identity may carry a preference into another Jingle session.
        for (const auto &hash : file.computedHashes()) {
            if (hash.isValid() && !hash.data().isEmpty())
                return jid.full() + QChar(0x1f) + QString::number(*file.size()) + QChar(0x1f) + hash.toString();
        }
        return {};
    }

    QString lastSuccessfulTransport(const XMPP::Jid &jid, const FT::File &file)
    {
        const auto key = affinityKey(jid, file);
        if (key.isEmpty())
            return {};
        const auto it = learnedTransports.find(key);
        if (it == learnedTransports.end())
            return {};
        if (it->expiresAt <= QDateTime::currentMSecsSinceEpoch()) {
            learnedTransports.erase(it);
            return {};
        }
        return it->ns;
    }

    void forgetTransport(const XMPP::Jid &jid, const FT::File &file, const QString &ns)
    {
        const auto key = affinityKey(jid, file);
        const auto it  = learnedTransports.find(key);
        // An older failed request must not invalidate a newer verified choice.
        if (it != learnedTransports.end() && it->ns == ns)
            learnedTransports.erase(it);
    }

    void rememberTransport(const XMPP::Jid &jid, const FT::File &file, const QString &transportNs)
    {
        const auto key = affinityKey(jid, file);
        if (key.isEmpty() || transportNs.isEmpty())
            return;
        if (!learnedTransports.contains(key) && learnedTransports.size() >= MaxLearnedTransports) {
            auto oldest = learnedTransports.begin();
            for (auto it = learnedTransports.begin(); it != learnedTransports.end(); ++it)
                if (it->expiresAt < oldest->expiresAt)
                    oldest = it;
            learnedTransports.erase(oldest);
        }
        learnedTransports.insert(key, { transportNs, QDateTime::currentMSecsSinceEpoch() + LearnedTransportLifetimeMs });
    }

    void schedule()
    {
        if (scheduled)
            return;
        scheduled = true;
        QTimer::singleShot(0, q, [this] {
            scheduled                                         = false;
            const auto                               snapshot = peers;
            const QPointer<FileSharingJingleSession> guard(q);
            for (const auto &peer : snapshot) {
                plan(peer);
                if (!guard)
                    return;
            }
        });
    }

    static bool grouped(const std::shared_ptr<Request> &part, J::Session *session)
    {
        if (!part || !part->app || !session || session->state() != J::State::Active || !part->app->transport()
            || !part->app->transport()->supportsSharedTransport())
            return false;
        for (const auto &g : session->negotiatedGroupings())
            if (g.semantics == QLatin1String("BUNDLE") && g.contents.contains(part->app->contentName()))
                return true;
        return false;
    }

    void close(const std::shared_ptr<Request> &part)
    {
        if (!part || part->closing || !part->app)
            return;
        part->closing = true;
        if (part->verified)
            part->app->acknowledgeReceived();
        else
            part->app->remove(J::Reason::Cancel, QStringLiteral("Media request cancelled"));
    }

    void plan(const std::shared_ptr<Peer> &peer)
    {
        peer->queue.erase(std::remove_if(peer->queue.begin(), peer->queue.end(),
                                         [](const auto &r) { return r->cancelled || !r->consumer; }),
                          peer->queue.end());
        // Retire a previous member before proposing another BUNDLE topology.
        for (const auto &r : std::as_const(peer->parts))
            if (r->app && r->closing && r->app->state() != J::State::Finished)
                return;
        peer->parts.erase(
            std::remove_if(peer->parts.begin(), peer->parts.end(),
                           [](const auto &r) { return !r->app || r->app->state() == J::State::Finished; }),
            peer->parts.end());
        if (peer->current && (!peer->current->app || peer->current->app->state() == J::State::Finished))
            peer->current.reset();

        if (peer->current) {
            const auto current = peer->current;
            if (current->cancelled || !current->consumer) {
                // A verified request can already have delivered its bytes and
                // released its consumer. Keep it until its queued successor is accepted.
                if (!current->verified) {
                    close(current);
                    return;
                }
            }
            if (!current->accepted || !current->verified)
                return;
            if (peer->queue.isEmpty() && !current->retireNow && grouped(current, peer->session)) {
                // The media reader enqueues its next range only after the previous
                // one has been stored. Keep a verified BUNDLE transport briefly
                // so a later range can use content-add instead of another ICE/DTLS setup.
                if (!current->retireScheduled) {
                    current->retireScheduled = true;
                    QTimer::singleShot(IdleBundleGraceMs, q, [this, current] {
                        current->retireNow = true;
                        schedule();
                    });
                }
                return;
            }
            if (peer->queue.isEmpty() || !grouped(current, peer->session)) {
                close(current);
                return;
            }
        }
        if (peer->queue.isEmpty()) {
            if (peer->parts.isEmpty())
                peers.remove(peer->jid.full());
            return;
        }
        const auto previous = peer->current;
        const bool shared   = grouped(previous, peer->session);
        if (!shared && manager && waitForCaps(peer->jid))
            return;
        auto                                     part = peer->queue.takeFirst();
        const QPointer<FileSharingJingleSession> guard(q);
        if (!manager) {
            auto ready = std::exchange(part->ready, {});
            if (part->consumer)
                ready(nullptr);
            if (guard)
                schedule();
            return;
        }
        if (!shared) {
            peer->session = manager->newSession(peer->jid);
            QObject::connect(peer->session, &J::Session::newContentReceived, q, [peer] {
                if (peer->session)
                    peer->session->terminate(J::Reason::Decline, QStringLiteral("Unexpected media content"));
            });
        }
        auto *session = peer->session.data();
        auto *app     = static_cast<FT::Application *>(session->newContent(FT::NS, session->peerRole()));
        if (!app) {
            // A missing application manager is a terminal local setup failure.
            auto ready = std::exchange(part->ready, {});
            if (part->consumer)
                ready(nullptr);
            if (guard) {
                session->terminate(J::Reason::FailedApplication);
                schedule();
            }
            return;
        }
        part->app = app;
        peer->parts.append(part);
        peer->current = part;
        app->setFile(part->file);
        app->setStreamingMode(true);
        app->setKeepTransportUntilReceipt();
        app->setReceiptDeferred();
        if (shared) {
            auto transport = session->newOutgoingTransport(previous->app->transport()->pad()->ns());
            if (!transport || !app->setTransport(transport)) {
                if (transport)
                    transport->releaseIfUnused();
                // Let normal transport selection choose a supported alternative.
            }
        } else {
            const auto preferredNs = session->isEndToEndRequired() ? QString() : lastSuccessfulTransport(peer->jid, part->file);
            if (!preferredNs.isEmpty()) {
                if (session->checkPeerCaps(preferredNs)) {
                    // Only an initial preference: the FT selector retains all
                    // other supported namespaces for normal transport-replace.
                    auto transport = session->newOutgoingTransport(preferredNs);
                    if (transport && app->setTransport(transport)) {
                        part->preferredTransportNs = preferredNs;
                        qInfo("Jingle media: trying last successful transport %s for %s",
                              qPrintable(preferredNs), qPrintable(peer->jid.full()));
                    } else {
                        if (transport)
                            transport->releaseIfUnused();
                        forgetTransport(peer->jid, part->file, preferredNs);
                    }
                } else {
                    // The occupant may have changed capabilities since the
                    // successful range; do not keep a stale preference.
                    forgetTransport(peer->jid, part->file, preferredNs);
                }
            }
            if (!app->transport() && manager->client()->capsManager()->features(peer->jid).isEmpty()) {
                // A player starting in the disk cache may not need a Jingle session
                // until the first seek. In a MUC, the occupant can be online while
                // its entity capabilities are still unresolved. NSTransportsList
                // otherwise permanently discards every candidate because
                // checkPeerCaps() returns false, and no session-initiate is sent.
                // We can safely offer IBB without advertised DTLS support. ICE/SCTP
                // must NOT be offered blindly here: Iris enables outgoing DTLS
                // only when the peer's fingerprint capability is known, and SCTP
                // cannot operate without DTLS. Once verified peer caps arrive,
                // the normal selector can prefer ICE for subsequent ranges.
                const auto transports = manager->availableTransports(
                    J::TransportFeature::Reliable | J::TransportFeature::Ordered | J::TransportFeature::DataOriented);
                // Jingle IBB's namespace is stable; its implementation header is
                // private to Iris and is not installed in the external SDK.
                const auto ibbNs = QStringLiteral("urn:xmpp:jingle:transports:ibb:1");
                if (transports.contains(ibbNs)) {
                    auto transport = session->newOutgoingTransport(ibbNs);
                    if (transport && app->setTransport(transport)) {
                        part->forcedIbb = true;
                        qInfo("Jingle media peer caps unavailable; offering safe IBB fallback to %s",
                              qPrintable(peer->jid.full()));
                    } else {
                        if (transport)
                            transport->releaseIfUnused();
                        qWarning("Jingle media could not prepare IBB fallback for %s", qPrintable(peer->jid.full()));
                    }
                } else {
                    qWarning("Jingle media has unknown peer caps and no safe IBB fallback for %s",
                             qPrintable(peer->jid.full()));
                }
            }
        }
        QObject::connect(app, &FT::Application::payloadVerified, q, [this, peer, part] {
            part->verified = true;
            if (!part->forcedIbb && part->app && part->app->transport())
                rememberTransport(peer->jid, part->file, part->app->transport()->pad()->ns());
            schedule();
        });
        QObject::connect(app, &J::Application::stateChanged, q, [this, peer, part, previous](J::State state) {
            if (state == J::State::Connecting || state == J::State::Active) {
                // A BUNDLE extension is committed when content-accept finishes,
                // before its new SCTP data channel becomes connected. The old
                // range may still be holding its receipt, and waiting for the
                // successor's Active state can deadlock the handover.
                // Defer until after the acceptance stack has committed the
                // negotiated group before releasing that receipt.
                QTimer::singleShot(0, q, [this, peer, part, previous] {
                    if (!part->app || part->app->state() >= J::State::Finishing)
                        return;
                    if (previous && !grouped(part, peer->session))
                        return; // The BUNDLE extension has not committed.
                    if (!part->accepted) {
                        part->accepted = true;
                        schedule();
                    }
                    close(previous);
                });
            } else if (state == J::State::Finished) {
                if (!part->preferredTransportNs.isEmpty() && !part->verified)
                    forgetTransport(peer->jid, part->file, part->preferredTransportNs);
                // A rejected successor must not leave the old receipt stranded.
                schedule();
                // The next content is already accepted before its predecessor's
                // receipt is released. Finished range applications have no more
                // consumers and must not accumulate for the life of the session.
                if (part->app)
                    part->app->deleteLater();
                close(previous);
            }
        });
        QObject::connect(app, &QObject::destroyed, q, [this] { schedule(); });
        auto ready = std::exchange(part->ready, {});
        if (part->consumer)
            ready(app);
        if (!guard)
            return;
        if (part->cancelled || !part->consumer) {
            // It has not been added to Session's content map yet.
            delete app;
            schedule();
            close(previous);
            return;
        }
        session->addContent(app);
        if (!shared)
            session->initiate();
    }
};

FileSharingJingleSession::FileSharingJingleSession(J::Manager *manager, QObject *parent) :
    QObject(parent), d(new Private)
{
    d->q       = this;
    d->manager = manager;
    if (!manager)
        return;
    auto *caps = manager->client()->capsManager();
    d->watchCompletion(caps, 0);
    connect(caps, &XMPP::CapsManager::capsChanged, this, [this](const XMPP::Jid &jid) {
        const auto address = jid.full();
        d->attempted.remove(address);
        if (d->waiting.remove(address))
            d->schedule();
    });
}

FileSharingJingleSession::~FileSharingJingleSession()
{
    for (const auto &peer : std::as_const(d->peers)) {
        for (const auto &part : std::as_const(peer->parts))
            if (part->app)
                part->app->disconnect(this);
        if (peer->session)
            peer->session->terminate(J::Reason::Cancel, QStringLiteral("Media source closed"));
    }
}

void FileSharingJingleSession::fileCompleted(const FT::File &file)
{
    for (const auto &peer : std::as_const(d->peers)) {
        const auto &part = peer->current;
        if (!part || part->retireNow || part->file.size() != file.size())
            continue;
        const auto key = Private::affinityKey(peer->jid, file);
        if (!key.isEmpty() && key == Private::affinityKey(peer->jid, part->file)) {
            part->retireNow = true;
            d->schedule(); // plan() still requires payload verification and BUNDLE handover.
        }
    }
}

MediaChunkAbort FileSharingJingleSession::request(const XMPP::Jid &jid, const FT::File &file, QObject *consumer,
                                                  Ready ready)
{
    auto &peer = d->peers[jid.full()];
    if (!peer) {
        peer      = std::make_shared<Private::Peer>();
        peer->jid = jid;
    }
    auto part      = std::make_shared<Private::Request>();
    part->file     = file;
    const auto range = file.range();
    part->retireNow = !range.isValid() || (!range.offset && (!range.length || (file.size() && range.length == *file.size())));
    part->consumer = consumer;
    part->ready    = std::move(ready);
    peer->queue.append(part);
    const QPointer<FileSharingJingleSession> guard(this);
    connect(consumer, &QObject::destroyed, this, [this] { d->schedule(); });
    d->schedule();
    return [guard, part] {
        part->cancelled = true;
        if (guard)
            guard->d->schedule();
    };
}
