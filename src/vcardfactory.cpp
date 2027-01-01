/*
 * vcardfactory.cpp - class for caching vCards
 * Copyright (C) 2003  Michail Pishchagin
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#include "vcardfactory.h"
#include "vcardpublication.h"
#include <utility>

#include "applicationinfo.h"
#include "iris/xmpp_client.h"
#include "iris/xmpp_tasks.h"
#include "iris/xmpp_vcard.h"
#include "jidutil.h"
#include "profiles.h"
#include "psiaccount.h"

#include "iris/xmpp_pubsub.h"
#include "iris/xmpp-im/xmpp_serverinfomanager.h"
#include "iris/xmpp-im/xmpp_vcard4.h"

#include <QApplication>
#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QMap>
#include <QObject>
#include <QTextStream>

// #define VCF_DEBUG 1

#define PEP_VCARD4_NODE "urn:xmpp:vcard4"
#define PEP_VCARD4_NS "urn:ietf:params:xml:ns:vcard-4.0"

using VCardRequestQueue = QList<VCardRequest *>;

class VCardFactory::QueuedLoader : public QObject {
    Q_OBJECT

    static const int VcardReqInterval = 500; // query vcards

    VCardRequestQueue          queue_;
    QHash<Jid, VCardRequest *> jid2req;
    QHash<Jid, VCardRequest *> photoReqs_; // independent of full-card requests
    QTimer                     timer_;
    QHash<VCardRequest *, std::function<bool()>> optionalRequests_;

signals:
    void vcardReceived(const VCardRequest *);

public:
    enum Priority { HighPriority, NormalPriority };

    QueuedLoader(VCardFactory *vcf);
    ~QueuedLoader();
    VCardRequest *enqueue(PsiAccount *acc, const Jid &jid, Flags flags, Priority prio,
                          std::function<bool()> stillNeeded = {});
    void forgetOptionalPhoto(const Jid &jid);
};

/**
 * \brief Factory for retrieving and changing VCards.
 */
VCardFactory::VCardFactory() : QObject(qApp), dictSize_(5), queuedLoader_(new QueuedLoader(this))
{
    connect(queuedLoader_, &QueuedLoader::vcardReceived, this, [this](const VCardRequest *request) {
        if (request->success()) {
            if (request->flags() & PhotoOnly) {
                // The server returns the whole vcard-temp stanza, but the
                // photo request may update only the cached PHOTO field.
                VCard4::VCard cached = (request->flags() & MucUser)
                    ? mucVcard(request->jid()) : vcard(request->jid());
                if (applyLegacyPhoto(cached, request->vcard()))
                    saveVCard(request->jid(), cached, request->flags() & ~PhotoOnly);
            } else {
                saveVCard(request->jid(), request->vcard(), request->flags());
            }
        }
#ifdef VCF_DEBUG
        else {
            qDebug() << "vcard query failed for " << request->jid().full() << ": " << request->errorString();
        }
#endif
    });
}

/**
 * \brief Destroys all cached VCards.
 */
VCardFactory::~VCardFactory() { }

/**
 * \brief Returns the VCardFactory instance.
 */
VCardFactory *VCardFactory::instance()
{
    if (!instance_) {
        instance_ = new VCardFactory();
    }
    return instance_;
}

/**
 * Adds a vcard to the cache (and removes other items if necessary)
 */
void VCardFactory::checkLimit(const QString &jid, const VCard4::VCard &vcard)
{
    if (vcardList_.contains(jid)) {
        vcardList_.removeAll(jid);
        vcardDict_.remove(jid);
    } else if (vcardList_.size() > dictSize_) {
        QString j = vcardList_.takeLast();
        vcardDict_.remove(j);
    }

    vcardDict_.insert(jid, vcard);
    vcardList_.push_front(jid);
}

void VCardFactory::saveVCard(const Jid &j, const VCard4::VCard &vcard, Flags flags)
{
#ifdef VCF_DEBUG
    qDebug() << "VCardFactory::saveVCard" << j.full();
#endif
    if (flags & MucUser) {

        auto &nick2vcard = mucVcardDict_[j.bare()];
        auto  nickIt     = nick2vcard.find(j.resource());
        if (nickIt == nick2vcard.end()) {
            nick2vcard.insert(j.resource(), vcard);
            auto &resQueue = lastMucVcards_[j.bare()];
            resQueue.enqueue(j.resource());
            while (resQueue.size() > 3) { // keep max 3 vcards per muc
                nick2vcard.remove(resQueue.dequeue());
            }
        } else {
            *nickIt = vcard;
        }

        if (!(flags & Silent)) {
            emit vcardChanged(j, flags);
        }
        return;
    }

    checkLimit(j.bare(), vcard);

    // save vCard to disk

    // ensure that there's a vcard directory to save into
    QDir p(pathToProfile(activeProfile, ApplicationInfo::CacheLocation));
    QDir v(pathToProfile(activeProfile, ApplicationInfo::CacheLocation) + "/vcard");
    if (!v.exists())
        p.mkdir("vcard");

    auto filename = ApplicationInfo::vCardDir() + '/' + JIDUtil::encode(j.bare()).toLower() + ".xml";
    if (vcard) {
        vcard.save(filename);
    } else {
        QFile::remove(filename);
    }

    Jid jid = j;
    if (!(flags & Silent)) {
        emit vcardChanged(jid, flags);
    }
}

/**
 * \brief Call this, when you need a runtime cached vCard.
 */
const VCard4::VCard VCardFactory::mucVcard(const Jid &j) const
{
    QHash<QString, VCard4::VCard>                d  = mucVcardDict_.value(j.bare());
    QHash<QString, VCard4::VCard>::ConstIterator it = d.constFind(j.resource());
    if (it != d.constEnd()) {
        return *it;
    }
    return {};
}

void VCardFactory::forgetMucVCard(const Jid &j)
{
    queuedLoader_->forgetOptionalPhoto(j);
    // MUC vCards are keyed by room and nickname, not a stable occupant ID.
    // An unavailable presence makes the stored PHOTO unsafe for a later
    // participant who happens to reuse the same nickname.
    auto room = mucVcardDict_.find(j.bare());
    if (room != mucVcardDict_.end()) {
        room.value().remove(j.resource());
        if (room.value().isEmpty())
            mucVcardDict_.erase(room);
    }
    auto ordered = lastMucVcards_.find(j.bare());
    if (ordered != lastMucVcards_.end()) {
        ordered.value().removeAll(j.resource());
        if (ordered.value().isEmpty())
            lastMucVcards_.erase(ordered);
    }
}

/**
 * \brief Call this, when you need a cached vCard.
 */
VCard4::VCard VCardFactory::vcard(const Jid &j, Flags flags)
{
    if (flags & MucUser) {
        return mucVcard(j);
    }

    // first, try to get vCard from runtime cache
    if (vcardDict_.contains(j.bare())) {
        return vcardDict_[j.bare()];
    }

    // The first successful disk lookup must return the parsed card now,
    // not only after the object has been inserted into the RAM cache.
    const auto fileName = ApplicationInfo::vCardDir() + '/' + JIDUtil::encode(j.bare()).toLower() + ".xml";
    VCard4::VCard card = readCachedVCard(fileName);
    if (card)
        checkLimit(j.bare(), card);
    return card;
}

/**
 * \brief Updates vCard on specified \a account.
 */
Task *VCardFactory::setVCard(PsiAccount *account, const VCard4::VCard &v, const Jid &targetJid, Flags flags)
{
    JT_VCard *legacy = nullptr;
    if (flags & (MucRoom | ForceVCardTemp)) {
        legacy = new JT_VCard(account->client()->rootTask());
        legacy->set(targetJid.isNull() ? account->jid() : targetJid, v.toVCardTemp(), !targetJid.isNull());
    }
    return sendWrite(account, legacy, targetJid, v, flags);
}

/**
 * \brief Call this when you need to retrieve fresh vCard from server (and store it in cache afterwards)
 */
VCardRequest *VCardFactory::getVCard(PsiAccount *account, const Jid &jid, Flags flags)
{
    return queuedLoader_->enqueue(account, jid, flags, QueuedLoader::HighPriority);
}

VCardRequest *VCardFactory::getVCardPhoto(PsiAccount *account, const Jid &jid, Flags flags)
{
    return queuedLoader_->enqueue(account, jid, flags | PhotoOnly, QueuedLoader::HighPriority);
}

void VCardFactory::cacheOwnNick(const Jid &jid, const QString &nick)
{
    auto card = vcard(jid);
    if (card.nickName().preferred().data.value(0) == nick)
        return;
    card.detach();
    card.setNickName(VCard4::PStringLists {});
    if (!nick.isEmpty())
        card.setNickName(QStringList { nick });
    saveVCard(jid.withResource({}), card, {});
}

namespace {
    using VCardPublication::NickNode;
    enum class NickStep { ReadSource, Update };
    using NickDone = std::function<void(bool, const QStringList &)>;

    // Read the most recent item, not just Psi's conventional "current" ID.
    // Only an empty result or item-not-found permits creating a fresh card.
    void syncNickItem(PsiAccount *account, const Jid &jid, const QString &nick, NickNode target, NickStep step,
                      NickDone done)
    {
        const bool modern = target == NickNode::VCard4;
        const QString node = modern ? QStringLiteral(PEP_VCARD4_NODE)
                                    : QStringLiteral("http://jabber.org/protocol/nick");
        auto *read = account->client()->pubSubManager()->items(jid, node, {}, 1);
        VCardPublication::watchWrites(account, { read },
            [account, jid, nick, modern, step, node, done, read = QPointer<PubSubItemsTask>(read)](const QStringList &errors) {
                if (!read || !account->isAvailable() || !jid.compare(account->jid(), false)) {
                    done(false, { VCardFactory::tr("Disconnected while updating the nickname.") });
                    return;
                }
                if (!errors.isEmpty() && read->error().condition != Stanza::Error::ErrorCond::ItemNotFound) {
                    done(false, errors);
                    return;
                }
                const auto &items = read->items();
                const auto item = items.value(0);
                auto original = item.payload();
                const bool valid = modern ? VCardFactory::isVCard4Item(node, original)
                                          : original.namespaceURI() == node && original.localName() == QLatin1String("nick");
                if (items.size() > 1 || (!items.isEmpty() && (item.id().isEmpty() || !valid))) {
                    done(false, { VCardFactory::tr("Unexpected profile data in %1.").arg(node) });
                    return;
                }
                if (step == NickStep::ReadSource) {
                    // Do not propagate stale notifications or a retraction of
                    // an older item when a replacement is already present.
                    const auto actual = modern ? VCard4::VCard(original).nickName().preferred().data.value(0)
                                               : original.text().trimmed();
                    done(actual == nick, {});
                    return;
                }
                if (items.isEmpty() && nick.isEmpty()) {
                    done(true, {});
                    return;
                }
                auto *manager = account->client()->pubSubManager();
                auto &doc = *account->client()->doc();
                Task *write = nullptr;
                if (!modern && nick.isEmpty()) {
                    write = manager->retract({}, node, item.id());
                } else {
                    if (modern && original.isNull())
                        original = doc.createElementNS(QStringLiteral(PEP_VCARD4_NS), QStringLiteral("vcard"));
                    const auto payload = modern ? VCardPublication::withModernNickname(original, nick)
                                                : VCardPublication::nickPayload(doc, nick);
                    if (modern ? payload == original : original.text() == nick) {
                        done(true, {});
                        return;
                    }
                    const auto id = items.isEmpty() ? QStringLiteral("current") : item.id();
                    write = manager->publish({}, node, PubSubItem(id, payload));
                }
                VCardPublication::watchWrites(account, { write }, [done](const QStringList &result) {
                    done(result.isEmpty(), result);
                });
                write->go(true);
            });
        read->go(true);
    }
}

void VCardFactory::publishOwnNick(PsiAccount *account, const QString &nick, VCardPublication::NickSource source,
                                  std::function<void(bool, const QStringList &)> finished)
{
    using VCardPublication::NickSource;
    const auto jid = account->jid().withResource({});
    const auto current = [account, jid] { return account->isAvailable() && jid.compare(account->jid(), false); };
    const auto complete = [this, current, jid, nick, finished](bool saved, const QStringList &errors) {
        if (saved && current())
            cacheOwnNick(jid, nick);
        finished(saved && current(), errors);
    };
    // Serialize writes so that each subsequent read observes server conversion.
    const auto updateLegacy = [account, nick, current, complete](bool saved, const QStringList &errors) {
        if (!current() || (saved && !account->serverInfoManager()->serverFeatures().hasVCard())) {
            complete(saved, errors);
            return;
        }
        auto *task = new JT_VCard(account->client()->rootTask());
        task->edit([nick](const QDomElement &original) { return VCardPublication::withNickname(original, nick); },
                   current);
        VCardPublication::watchWrites(account, { task }, [complete, saved, errors](const QStringList &legacy) {
            complete(saved || legacy.isEmpty(), errors + legacy);
        });
        task->go(true);
    };
    if (!account->serverInfoManager()->hasPEP()) {
        updateLegacy(false, {});
        return;
    }
    const auto plan = VCardPublication::nickPlan(source);
    const auto updateCard = [account, jid, nick, plan, current, updateLegacy](bool saved, const QStringList &errors) {
        if (!plan.publishCard || !current()) {
            updateLegacy(saved, errors);
            return;
        }
        syncNickItem(account, jid, nick, NickNode::VCard4, NickStep::Update,
                     [saved, errors, updateLegacy](bool modern, const QStringList &result) {
            updateLegacy(saved || modern, errors + result);
        });
    };
    const auto publish = [account, jid, nick, plan, source, complete, updateCard](bool confirmed, const QStringList &errors) {
        if (!confirmed) {
            complete(false, errors);
            return;
        }
        if (!plan.publishPep) {
            updateCard(true, {});
            return;
        }
        syncNickItem(account, jid, nick, NickNode::Pep, NickStep::Update,
                     [source, updateCard](bool published, const QStringList &result) {
            updateCard(published || source != NickSource::Editor, result);
        });
    };
    if (plan.verifyEvent) {
        const auto origin = source == NickSource::Pep ? NickNode::Pep : NickNode::VCard4;
        syncNickItem(account, jid, nick, origin, NickStep::ReadSource, publish);
    } else {
        publish(true, {});
    }
}

Task *VCardFactory::publishOwnFields(PsiAccount *account, const VCard4::VCard &fields)
{
    auto *task = new JT_VCard(account->client()->rootTask());
    task->edit([xml = fields.toVCardTemp().toXml(task->doc())](const QDomElement &original) {
        return XMPP::VCard::withProfile(original, xml);
    });
    return sendWrite(account, task, {}, fields, {});
}

Task *VCardFactory::publishOwnPhoto(PsiAccount *account, const QByteArray &png, std::function<bool()> current)
{
    auto *task = new JT_VCard(account->client()->rootTask());
    task->edit([png](const QDomElement &original) { return XMPP::VCard::withPhoto(original, png); },
               std::move(current));
    return sendWrite(account, task, {}, {}, PhotoOnly);
}

Task *VCardFactory::sendWrite(PsiAccount *account, JT_VCard *legacy, const Jid &target,
                              const VCard4::VCard &fields, Flags flags)
{
    Task *task = legacy;
    if (!legacy) {
        task = account->publishPep(fields.toXmlElement(*account->client()->doc()), QLatin1String(PEP_VCARD4_NODE));
        // On a dual write the legacy reply owns the cache update and PHOTO.
        if (!task || !account->serverInfoManager()->accountFeatures().hasAvatarConversion())
            return task;
    }

    const bool own = target.isNull() && !(flags & MucRoom);
    const auto jid = own ? account->jid().withResource({}) : target;
    connect(task, &Task::finished, account, [this, account, task, legacy, fields, flags, jid, own] {
        if (!task->success())
            return;
        auto card = flags & PhotoOnly ? vcard(jid) : fields;
        if (!legacy) {
            // XEP-0084 can finish before the profile IQ. Keep the latest PHOTO.
            applyLegacyPhoto(card, vcard(jid));
        }
        if (!legacy || applyPublishedCard(card, legacy->vcard(), flags & PhotoOnly))
            saveVCard(jid, card, flags & ~PhotoOnly);
        if (legacy && own)
            emit legacyPhotoPublished(account, legacy->vcard().photo());
    });
    if (legacy)
        legacy->go(true);
    return task;
}

void VCardFactory::setPhoto(const Jid &j, const QByteArray &photo, Flags flags)
{
    VCard4::VCard vc;
    Jid           sj;
    if (flags & MucUser) {
        sj = j;
        vc = mucVcard(j);
    } else {
        sj = j.withResource({});
        vc = vcard(sj);
    }
    if (replacePhoto(vc, photo))
        saveVCard(sj, vc, flags);
}

void VCardFactory::deletePhoto(const Jid &j, Flags flags)
{
    setPhoto(j, {}, flags);
}

void VCardFactory::ensureVCardPhotoUpdated(PsiAccount *acc, const Jid &jid, Flags flags, const QByteArray &newPhotoHash,
                                           std::function<bool()> stillNeeded)
{
    if (newPhotoHash.isEmpty()) {
        deletePhoto(jid, flags);
        return;
    }
    const auto vc = flags & MucUser ? mucVcard(jid) : vcard(jid);
    const auto oldHash = vc ? QCryptographicHash::hash(QByteArray(vc.photo()), QCryptographicHash::Sha1) : QByteArray();
    if (oldHash != newPhotoHash) {
#ifdef VCF_DEBUG
        qDebug() << "hash mismatch. old=" << oldHash.toHex() << "new=" << newPhotoHash.toHex();
#endif
        flags |= VCardFactory::ForceVCardTemp;
        queuedLoader_->enqueue(acc, jid, flags | PhotoOnly, QueuedLoader::NormalPriority, std::move(stillNeeded));
    }
}

VCardFactory *VCardFactory::instance_ = nullptr;

class VCardRequest::Private {
public:
    QList<QPointer<PsiAccount>> accounts;
    Jid                         jid;
    VCardFactory::Flags         flags;

    using ErrorPtr = std::unique_ptr<XMPP::Stanza::Error>;
    VCard4::VCard vcard;
    ErrorPtr      error;
    bool          modernRead = false;
    bool          legacyRead = false;
    QString       statusString;

    Private(PsiAccount *pa, const Jid &jid, VCardFactory::Flags flags) :
        accounts({ { pa } }), jid(jid), flags(flags) { }
};

VCardRequest::VCardRequest(PsiAccount *account, const Jid &jid, VCardFactory::Flags flags) :
    d(new Private(account, jid, flags))
{
}

Jid &VCardRequest::jid() const { return d->jid; }

VCardFactory::Flags VCardRequest::flags() const { return d->flags; }

bool VCardRequest::execute()
{
    auto paIt = std::ranges::find_if(d->accounts, [](auto pa) { return pa && pa->isConnected(); });
    if (paIt == d->accounts.end())
        return false;

    // Client resource capabilities do not describe the account's server-side
    // vCard stores. Only explicit request modes determine which to query.
    if (VCardFactory::shouldFetchModern(d->flags))
        executePubSub(*paIt); // Continues with vcard-temp after PEP.
    else
        executeVCardTemp(*paIt);
    return true;
}

void VCardRequest::executeVCardTemp(PsiAccount *pa)
{
    JT_VCard *task = new JT_VCard(pa->client()->rootTask());
    task->connect(task, &JT_VCard::finished, this, [this, task]() {
        if (task->success()) {
            VCard4::VCard legacy;
            legacy.fromVCardTemp(task->vcard());
            d->legacyRead = true;
            VCardFactory::supplementFromLegacy(d->vcard, legacy);
            d->error.reset();
            d->statusString.clear();
        } else if (task->error().condition == Stanza::Error::ErrorCond::ItemNotFound) {
            d->legacyRead = true;
            d->error.reset();
            d->statusString.clear();
        } else if (!d->vcard) {
            d->error.reset(new Stanza::Error(task->error()));
            d->statusString = task->statusString();
        }
        // Emit exactly once after the last store, so cache is updated once.
        emit finished();
        deleteLater();
    });
    task->get(d->jid);
    task->go(true);
}

bool VCardFactory::isVCard4Item(const QString &node, const QDomElement &payload)
{
    return (node == QLatin1String(PEP_VCARD4_NODE) || node == QLatin1String(PEP_VCARD4_NS))
        && payload.namespaceURI() == QLatin1String(PEP_VCARD4_NS) && payload.localName() == QLatin1String("vcard");
}

void VCardRequest::executePubSub(PsiAccount *pa)
{
    auto *task = pa->client()->pubSubManager()->items(d->jid.withResource({}), QLatin1String(PEP_VCARD4_NODE), {}, 1);
    connect(task, &Task::finished, this, [this, task, ppa = QPointer<PsiAccount>(pa)] {
        if (task->success()) {
            if (task->items().empty())
                d->modernRead = true;
            for (const auto &item : task->items()) {
                if (VCardFactory::isVCard4Item(QLatin1String(PEP_VCARD4_NODE), item.payload())) {
                    d->vcard = VCard4::VCard(item.payload());
                    d->modernRead = bool(d->vcard);
                    break;
                }
            }
        } else if (task->error().condition == Stanza::Error::ErrorCond::ItemNotFound) {
            d->modernRead = true;
        } else {
            d->error.reset(new Stanza::Error(task->error()));
            d->statusString = task->statusString();
        }
        if (ppa && ppa->isConnected()) {
            executeVCardTemp(ppa);
            return;
        }
        // A missing PEP item cannot confirm that there is no legacy card.
        if (!d->vcard && !d->error) {
            d->error = std::make_unique<Stanza::Error>();
            d->statusString = tr("Disconnected before the vCard could be retrieved.");
        }
        emit finished();
        deleteLater();
    });
    task->go(true);
}

void VCardRequest::merge(PsiAccount *account, const Jid &, VCardFactory::Flags flags)
{
    d->flags |= flags;
    if (!std::any_of(d->accounts.begin(), d->accounts.end(), [account](auto const &p) { return p == account; })) {
        d->accounts << QPointer(account);
    }
}

// Fallback data can be displayed even if a store we would overwrite was unreadable.
bool VCardRequest::readForPublication(bool pep, bool legacy) const
{
    return (!pep || d->modernRead) && (!legacy || d->legacyRead);
}

bool VCardRequest::success() const { return d->error == nullptr; }

VCard4::VCard VCardRequest::vcard() const { return d->vcard; }

QString VCardRequest::errorString() const { return d->statusString.isEmpty() ? d->error->toString() : d->statusString; }

VCardRequest::~VCardRequest() = default;

VCardFactory::QueuedLoader::QueuedLoader(VCardFactory *vcf) : QObject(vcf)
{
    timer_.setSingleShot(false);
    timer_.setInterval(VcardReqInterval);
    QObject::connect(&timer_, &QTimer::timeout, this, [this]() {
        if (queue_.isEmpty()) {
            timer_.stop();
            return;
        }
        auto request = queue_.takeFirst();
        const auto stillNeeded = optionalRequests_.value(request);
        if (stillNeeded && !stillNeeded()) {
            optionalRequests_.remove(request);
            (request->flags() & PhotoOnly ? photoReqs_ : jid2req).remove(request->jid());
            request->deleteLater();
            if (queue_.isEmpty())
                timer_.stop();
            return;
        }
        connect(request, &VCardRequest::finished, this, [this, request]() {
#ifdef VCF_DEBUG
            qDebug() << "received VCardRequest" << request->jid().full();
#endif
            optionalRequests_.remove(request);
            (request->flags() & PhotoOnly ? photoReqs_ : jid2req).remove(request->jid());
            emit vcardReceived(request);
            request->deleteLater();
        });
        auto started = request->execute();
        if (!started) {
            optionalRequests_.remove(request);
            (request->flags() & PhotoOnly ? photoReqs_ : jid2req).remove(request->jid());
            request->deleteLater();
        }
        if (queue_.isEmpty()) {
            timer_.stop();
        }
    });
}

VCardFactory::QueuedLoader::~QueuedLoader()
{
    qDeleteAll(jid2req);
    qDeleteAll(photoReqs_);
}

void VCardFactory::QueuedLoader::forgetOptionalPhoto(const Jid &jid)
{
    auto *request = photoReqs_.value(jid);
    if (!request || !optionalRequests_.remove(request))
        return;
    photoReqs_.remove(jid);
    queue_.removeAll(request);
    disconnect(request, nullptr, this, nullptr);
    // Ignore a response to the previous occupant even if its IQ was already sent.
    delete request;
    if (queue_.isEmpty())
        timer_.stop();
}

VCardRequest *VCardFactory::QueuedLoader::enqueue(PsiAccount *acc, const Jid &jid, Flags flags, Priority prio,
                                                  std::function<bool()> stillNeeded)
{
    auto sanitized_jid = jid;
    if (!(flags & MucUser)) {
        sanitized_jid = jid.withResource({});
    }
    auto &requests = flags & PhotoOnly ? photoReqs_ : jid2req;
    auto req = requests.value(sanitized_jid);
    if (!req) {
#ifdef VCF_DEBUG
        qDebug() << "new VCardRequest" << sanitized_jid.full() << flags;
#endif
        req                    = new VCardRequest(acc, sanitized_jid, flags);
        requests.insert(sanitized_jid, req);
        if (stillNeeded)
            optionalRequests_.insert(req, std::move(stillNeeded));
        if (prio == HighPriority) {
            queue_.prepend(req);
        } else {
            queue_.append(req);
        }
    } else {
#ifdef VCF_DEBUG
        qDebug() << "merge VCardRequest" << sanitized_jid.full() << flags;
#endif
        req->merge(acc, sanitized_jid, flags);
        // Explicit requests must not be cancelled by an optional viewport request.
        if (!stillNeeded) {
            optionalRequests_.remove(req);
        } else if (optionalRequests_.contains(req)) {
            auto previous = optionalRequests_.value(req);
            optionalRequests_[req] = [previous, stillNeeded] {
                const bool first = previous();
                const bool second = stillNeeded();
                return first || second;
            };
        }
    }

    if (!timer_.isActive()) {
        timer_.start();
    }
    return req;
}

#include "vcardfactory.moc"
