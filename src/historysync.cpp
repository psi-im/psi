/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "historysync.h"
#include "widgets/MamHistoryLog.h"

#include "historymessageextras.h"
#include "iris/xmpp_client.h"
#include "iris/xmpp_encryption.h"
#include "iris/xmpp_forwarding.h"
#include "iris/xmpp_mammanager.h"
#include "iris/xmpp_stream.h"
#include "iris/xmpp_xmlcommon.h"
#include "messagefileshares.h"
#include "messageforward.h"
#include "mucmessageauthor.h"
#include "widgets/MamArchivePeerPolicy.h"
#include "widgets/MamHistorySourcePolicy.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <QTimer>
#include <algorithm>

namespace {
bool parseXml(QDomDocument &doc, const QString &xml)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return bool(doc.setContent(xml, QDomDocument::ParseOption::UseNamespaceProcessing));
#else
    return doc.setContent(xml, true);
#endif
}

// Only the routing envelope is usable when decryption has failed. In
// particular, unauthenticated corrections, HTML and media must not become
// part of the local plaintext projection.
XMPP::Message failedArchiveMessage(const XMPP::Message &envelope, XMPP::Message::DecryptionFailure failure)
{
    XMPP::Message message(envelope.to());
    message.setFrom(envelope.from());
    message.setType(envelope.type());
    message.setTimeStamp(envelope.timeStamp());
    message.setSpooled(true);
    message.setId(envelope.id());
    message.setOriginId(envelope.originId());
    message.setStanzaIds(envelope.stanzaIds());
    message.setOccupantId(envelope.occupantId());
    message.setProcessingHints(envelope.processingHints());
    message.setWasEncrypted(true);
    message.setDecryptionFailure(failure);
    message.setBody(HistoryMessageExtras::decryptionFailureText(failure));
    return message;
}
}

HistorySync::HistorySync(Context context, const QString &peer, bool room, const QString &before, QObject *parent,
                         int pageSize) :
    HistorySync(std::move(context), Query { Query::Before, before, -1, pageSize }, peer, room, parent)
{
}

HistorySync::HistorySync(Context context, Query query, const QString &peer, bool room, QObject *parent) :
    QObject(parent), context_(std::move(context)), query_(query),
    before_(query.mode == Query::Before || query.mode == Query::Detached ? query.cursor : QString()),
    after_(query.mode == Query::After ? query.cursor : QString()), pageSize_(qBound(1, query.limit, PageSize))
{
    key_ = { context_.accountId, room ? peer : context_.owner.bare(), peer, room };
}

HistorySync::~HistorySync()
{
    if (task_)
        task_->safeDelete();
    if (activeDecryptionJob_)
        delete activeDecryptionJob_;
    for (auto session : std::as_const(archiveSessions_))
        if (session)
            session->close();
}

void HistorySync::safeDelete()
{
    cancelled_ = true;
    if (activeDecryptionJob_)
        delete activeDecryptionJob_;
    if (task_) {
        task_->disconnect(this);
        task_->safeDelete();
        task_.clear();
    }
    disconnect();
    deleteLater();
}

QList<QDomElement> HistorySync::archive() const
{
    QList<QDomElement> results;
    for (const auto &entry : page_.entries) {
        if (entry.suppressed)
            continue;
        const auto element = readResult(entry.xml);
        if (!element.isNull())
            results.append(element);
    }
    return results;
}

QDomElement HistorySync::readResult(const QString &xml) const
{
    QDomDocument doc;
    if (!parseXml(doc, xml))
        return {};
    documents_.append(doc);
    return documents_.last().documentElement();
}

qint64 HistorySync::eventId(const QString &uid) const
{
    for (const auto &entry : page_.entries)
        if (entry.uid == uid)
            return entry.eventId;
    return 0;
}

HistorySync::ResolvedMessage HistorySync::resolvedMessage(const QString &uid) const
{
    return resolved_.value(eventId(uid));
}

bool HistorySync::parseResults(const QList<QDomElement> &results, HistoryArchive::Page &page, bool saved)
{
    QSet<QString> ids;
    for (const auto &result : results) {
        HistoryArchive::Entry entry;
        entry.uid = result.attribute(QStringLiteral("id"));
        const auto forwarded
            = childElementsByTagNameNS(result, QStringLiteral("urn:xmpp:forward:0"), QStringLiteral("forwarded"))
                  .item(0)
                  .toElement();
        XMPP::Forwarding wrapper;
        if (entry.uid.isEmpty() || ids.contains(entry.uid) || !wrapper.fromXml(forwarded, context_.client))
            return false; // Never certify a page with missing/invalid results.
        ids.insert(entry.uid);
        const auto raw = wrapper.message();
        // A room may replace an already cached plaintext message with a
        // tombstone. The authenticated archive envelope is authoritative for
        // moderation; a cached decrypted payload must not mask that change.
        const bool rawModeration = key_.room
            && raw.moderatedRetraction().kind != XMPP::Message::ModeratedRetraction::Kind::None;
        const auto message = rawModeration || !decoded_.contains(entry.uid) ? raw : decoded_.value(entry.uid);
        if (key_.room) {
            if (message.type() != XMPP::Message::Type::Groupchat || message.from().bare() != key_.peer)
                return false;
        } else if (!PsiMam::belongsToConversation(context_.owner.bare(), key_.peer, message.from().bare(),
                                                  message.to().bare())) {
            return false;
        }
        entry.timestamp = wrapper.timeStamp().isValid() ? wrapper.timeStamp() : message.timeStamp();
        if (!entry.timestamp.isValid())
            return false;
        QDomDocument doc;
        doc.appendChild(doc.importNode(result, true));
        entry.xml       = doc.toString(-1);
        entry.messageId = message.id();
        entry.replaceId = message.retraction().isEmpty() ? message.replaceId() : QString();
        entry.sender    = message.from().full();
        entry.body      = decryptionFailures_.contains(entry.uid) ? QString() : message.body();
        entry.subject   = message.subject();
        entry.language  = message.lang();
        // Trust only the room's outer envelope. Replaying a cached page must
        // never promote a raw occupant ID based on a later disco result.
        QString mucAuthor;
        if (key_.room && !raw.from().resource().isEmpty() && raw.from().compare(message.from())) {
            if (saved)
                mucAuthor = cachedLookups_.value(entry.uid).mucAuthor;
            else if (query_.archiveFeatures.test(QStringLiteral("urn:xmpp:occupant-id:0")))
                mucAuthor = MucMessageAuthor::occupant(raw.occupantId());
        }
        entry.extra     = HistoryMessageExtras::encode(message, {}, mucAuthor);
        auto extra      = QJsonDocument::fromJson(entry.extra.toUtf8()).object();
        // Presence of an empty <body/> is content, unlike a receipt/chatstate.
        const auto stanza  = forwarded.firstChildElement(QStringLiteral("message"));
        entry.ciphertextFingerprint = authenticatedFingerprints_.value(entry.uid);
        if (!entry.ciphertextFingerprint.isEmpty() && !decryptionFailures_.contains(entry.uid))
            extra.insert("psi:ciphertext-fingerprint", entry.ciphertextFingerprint);
        const bool hasBody = !stanza.firstChildElement("body").isNull() || bodyElements_.contains(entry.uid);
        extra.insert("psi:has-body", hasBody);
        extra.insert("psi:decoded",
                     !decryptionFailures_.contains(entry.uid)
                         && (decoded_.contains(entry.uid) || stanza.firstChildElement("encrypted").isNull()));
        if (decryptionFailures_.contains(entry.uid))
            extra.insert("psi:decryption-error", true);
        const bool textless = !stanza.isNull() && !hasBody && stanza.firstChildElement("subject").isNull()
            && stanza.firstChildElement("html").isNull() && !MessageFileShares::hasFileShares(message)
            && message.body().isEmpty() && !MessageForward::hasQuote(message);
        const bool failedProtocolOnly = decryptionFailures_.contains(entry.uid)
            && context_.client->encryptionManager()
            && context_.client->encryptionManager()->isProtocolOnlyStanza(stanza);
        const bool tombstone = rawModeration
            && raw.moderatedRetraction().kind == XMPP::Message::ModeratedRetraction::Kind::Tombstone;
        if (tombstone) {
            extra.insert("psi:mam-tombstone", true);
            extra.insert("psi:decoded", true);
            extra.remove("psi:decryption-error");
            extra.insert("psi:protocol-only", false);
        } else if (protocolOnly_.contains(entry.uid) || textless || failedProtocolOnly)
            extra.insert("psi:protocol-only", true);
        if (key_.room && result.namespaceURI() == QLatin1String("urn:xmpp:mam:2")) {
            // The authenticated room archive UID is its assigned ID.
            auto ids = extra.value("psi:ids").toArray();
            if (message.stanzaId(XMPP::Jid(key_.peer)).id.isEmpty()) {
                ids.append(QJsonObject { { "by", key_.peer }, { "id", entry.uid } });
                extra.insert("psi:ids", ids);
            }
        }
        entry.extra     = QString::fromUtf8(QJsonDocument(extra).toJson(QJsonDocument::Compact));
        if (suppressionChecks_.value(entry.uid)) {
            entry.suppressed = true;
            entry.xml = entry.body = entry.subject = entry.extra = entry.language = QStringLiteral("");
        }
        entry.type      = key_.room                                ? 9
                 : message.type() == XMPP::Message::Type::Chat     ? 1
                 : message.type() == XMPP::Message::Type::Error    ? 4
                 : message.type() == XMPP::Message::Type::Headline ? 5
                                                                   : 0;
        entry.direction = !key_.room && message.from().bare() == context_.owner.bare() ? 1 : 2;
        entry.storable  = !((message.processingHints() | wrapper.message().processingHints())
                           & (XMPP::Message::NoStore | XMPP::Message::NoPermanentStore));
        if (query_.mode == Query::Detached && decryptionFailures_.contains(entry.uid))
            entry.storable = false;
        page.entries.append(entry);
    }
    return true;
}

XMPP::Message HistorySync::message(const QString &uid) const
{
    for (const auto &entry : page_.entries) {
        if (entry.uid != uid)
            continue;
        if (entry.suppressed)
            return {};
        const auto extra = QJsonDocument::fromJson(entry.extra.toUtf8()).object();
        if (key_.room && extra.contains("psi:moderation")) {
            XMPP::Forwarding wrapper;
            const auto element = readResult(entry.xml);
            if (wrapper.fromXml(element.firstChildElement("forwarded"), context_.client)
                && wrapper.message().moderatedRetraction().kind != XMPP::Message::ModeratedRetraction::Kind::None)
                return wrapper.message();
        }
        break;
    }
    if (decoded_.contains(uid))
        return decoded_.value(uid);
    const auto resolved = resolvedMessage(uid);
    if (resolved.found)
        return resolved.message;
    for (const auto &entry : page_.entries) {
        if (entry.uid != uid)
            continue;
        const auto element = readResult(entry.xml);
        if (element.isNull())
            break;
        const auto forwarded = element.firstChildElement("forwarded");
        // A cached plaintext revision can be replayed without decrypting the
        // same OMEMO ciphertext a second time (ratchets may reject duplicates).
        const auto saved = context_.lookupAsync
            ? cachedLookups_.value(uid)
            : context_.lookup(key_, uid,
                              QDateTime::fromString(forwarded.firstChildElement("delay").attribute("stamp"),
                                                    Qt::ISODate));
        const auto &plain = saved.message;
        if (!plain.isNull()
            && (!plain.body().isEmpty() || MessageForward::hasQuote(plain) || saved.protocolOnly
                || plain.messageReceipt() == XMPP::ReceiptReceived
                || !plain.displayedMarkerId().isEmpty() || !plain.reactions().targetId.isEmpty()
                || !plain.retraction().isEmpty()))
            return plain;
        XMPP::Forwarding wrapper;
        if (wrapper.fromXml(element.firstChildElement("forwarded"), context_.client))
            return wrapper.message();
    }
    return {};
}

bool HistorySync::protocolOnly(const QString &uid) const
{
    for (const auto &entry : page_.entries)
        if (entry.uid == uid)
            return QJsonDocument::fromJson(entry.extra.toUtf8()).object().value("psi:protocol-only").toBool();
    return false;
}

void HistorySync::go()
{
    QTimer::singleShot(0, this, [this] {
        if (cancelled_)
            return;
        if (query_.mode == Query::Detached) {
            if (!context_.connected()) {
                finishError(tr("Server archive is unavailable while offline"));
                return;
            }
            requestPage();
            return;
        }
        if (context_.logging() && context_.readAsync) {
            Query query = query_;
            query.limit = pageSize_;
            context_.readAsync(
                key_, query, this,
                [this](HistoryArchive::Page saved, HistoryArchive::Snapshot snapshot, bool ok) {
                    if (cancelled_)
                        return;
                    if (!ok) {
                        // A cache read error must not certify a page or its
                        // cursor. Fetch from the server if still connected.
                        if (context_.connected())
                            requestPage();
                        else
                            finishError(tr("Could not read cached archive page"));
                        return;
                    }
                    snapshot_ = snapshot;
                    processSavedPage(std::move(saved));
                });
            return;
        }

        HistoryArchive::Page saved;
        if (context_.logging()) {
            if (context_.readSnapshot)
                snapshot_ = context_.readSnapshot(key_);
            if (query_.mode == Query::Before)
                saved = context_.read(key_, before_, pageSize_);
            else if (query_.mode == Query::Index && context_.readIndex && query_.snapshotCount >= 0)
                saved = context_.readIndex(key_, query_.index, pageSize_, query_.snapshotCount);
            else if (query_.mode == Query::After && context_.readAfter)
                saved = context_.readAfter(key_, after_, pageSize_, query_.snapshotCount);
        }
        processSavedPage(std::move(saved));
    });
}

void HistorySync::processSavedPage(HistoryArchive::Page saved)
{
    if (cancelled_)
        return;
    if (context_.logging()) {
        if (context_.lookupAsync && saved.found && saved.stable && !saved.entries.isEmpty()
            && !savedLookupsStarted_) {
            savedLookupsStarted_ = true;
            pendingSavedPage_ = std::move(saved);
            savedLookupsRemaining_ = 0;
            for (const auto &entry : pendingSavedPage_.entries)
                savedLookupsRemaining_ += !entry.suppressed;
            if (!savedLookupsRemaining_) {
                processSavedPage(std::move(pendingSavedPage_));
                return;
            }
            // Every read runs on the same SQL worker. Collect all decoded
            // projections before validating/replaying the cached MAM page.
            for (const auto &entry : pendingSavedPage_.entries) {
                if (entry.suppressed)
                    continue;
                const auto element = readResult(entry.xml);
                const QDateTime stamp = QDateTime::fromString(
                    element.firstChildElement("forwarded").firstChildElement("delay").attribute("stamp"),
                    Qt::ISODate);
                context_.lookupAsync(key_, entry.uid, stamp, this,
                                     [this, uid = entry.uid](CachedMessage cached, bool ok) {
                                         if (cancelled_ || savedLookupsRemaining_ == 0)
                                             return;
                                         if (!ok) {
                                             savedLookupsRemaining_ = 0; // Ignore remaining callbacks for this page.
                                             finishError(tr("Could not read cached archive message"));
                                             return;
                                         }
                                         cachedLookups_.insert(uid, std::move(cached));
                                         if (--savedLookupsRemaining_ == 0)
                                             processSavedPage(std::move(pendingSavedPage_));
                                     });
            }
            return;
        }
            qCDebug(PsiMam::historyLog) << "cache account=" << key_.account << "peer=" << key_.peer
                                        << "mode=" << query_.mode << "index=" << query_.index << "before=" << before_
                                        << "after=" << after_ << "limit=" << pageSize_ << "hit=" << saved.found
                                        << "stable=" << saved.stable << "events=" << saved.entries.size();
            HistoryArchive::Page validated;
            QList<QDomElement>   xml;
            bool                 valid = true;
            for (const auto &entry : saved.entries) {
                if (entry.suppressed)
                    continue;
                const auto element = readResult(entry.xml);
                if (element.isNull()) {
                    valid = false;
                    break;
                }
                xml.append(element);
                const auto row = context_.lookupAsync
                    ? cachedLookups_.value(entry.uid)
                    : context_.lookup(
                          key_, entry.uid,
                          QDateTime::fromString(
                              element.firstChildElement("forwarded").firstChildElement("delay").attribute("stamp"),
                              Qt::ISODate));
                if (!row.message.isNull()) {
                    if (!context_.lookupAsync && key_.room)
                        cachedLookups_.insert(entry.uid, row);
                    decoded_.insert(entry.uid, row.message);
                    if (!row.message.body().isNull())
                        bodyElements_.insert(entry.uid);
                    if (row.protocolOnly)
                        protocolOnly_.insert(entry.uid);
                }
            }
            valid = valid && parseResults(xml, validated, true);
            QList<HistoryArchive::Entry> ordered;
            int                          visible = 0;
            for (const auto &entry : saved.entries) {
                if (entry.suppressed) {
                    ordered.append(entry);
                } else if (visible >= validated.entries.size() || validated.entries.at(visible).uid != entry.uid) {
                    valid = false;
                    break;
                } else {
                    auto decoded    = validated.entries.at(visible++);
                    decoded.eventId = entry.eventId;
                    ordered.append(decoded);
                }
            }
            validated.entries = std::move(ordered);
            if (saved.found && saved.stable && valid) {
                validated.found    = true;
                validated.stable   = saved.stable;
                validated.complete = saved.complete;
                validated.resultCount   = saved.resultCount;
                validated.firstIndex    = saved.firstIndex;
                validated.requestIndex  = saved.requestIndex;
                validated.queryComplete = saved.queryComplete;
                validated.checkpoint    = saved.checkpoint;
                validated.previous      = saved.previous;
                for (int i = 0; i < validated.entries.size(); ++i)
                    validated.entries[i].eventId = saved.entries.at(i).eventId;
                replaySaved_ = query_.mode == Query::Before
                    ? PsiMam::mayReuseArchivePage(before_.isEmpty(), context_.connected(), true, true,
                                                  saved.entries.size(), pageSize_, saved.complete)
                    : saved.entries.size() == pageSize_ || saved.queryComplete;
                if (replaySaved_
                    || (query_.mode == Query::Before && before_.isEmpty() && !validated.entries.isEmpty())) {
                    tail_          = validated;
                    results_       = xml;
                    decodingSaved_ = true;
                    decodeIndex_   = 0;
                    // Cached pages do not trigger snapshot-only MAM traffic.
                    // A real, user-driven MAM page updates the count and UID.
                    decodeNext();
                    return;
                }
            }
    }
    if (!context_.connected()) {
        finishError(tr("Account is offline"));
        return;
    }
    requestPage();
}

void HistorySync::finishError(const QString &error)
{
    qCWarning(PsiMam::historyLog) << "source-error account=" << key_.account << "peer=" << key_.peer
                                  << "before=" << before_ << "error=" << error;
    page_.entries.clear();
    success_ = false;
    error_   = error;
    emit finished();
}

void HistorySync::requestPage()
{
    if (cancelled_)
        return;
    if (!after_.isEmpty() && visitedAfter_.contains(after_)) {
        finishError(tr("Archive catch-up repeated a cursor"));
        return;
    }
    if (!after_.isEmpty())
        visitedAfter_.insert(after_);
    qCDebug(PsiMam::historyLog) << "network account=" << key_.account << "peer=" << key_.peer << "before=" << before_
                                << "after=" << after_ << "limit=" << pageSize_;
    const bool       forward = !after_.isEmpty();
    XMPP::MAMManager manager(context_.client, pageSize_, pageSize_, false, !forward);
    if (query_.mode == Query::Detached) {
        task_ = new XMPP::MAMTask(context_.client->rootTask());
        task_->setArchiveFeatures(query_.archiveFeatures);
        const auto with = key_.room ? XMPP::Jid() : XMPP::Jid(key_.peer);
        if (query_.backwards)
            task_->getBeforePage(with, query_.from, query_.to, before_, pageSize_, key_.room, query_.fullText);
        else
            task_->getAfterPage(with, query_.from, query_.to, before_, pageSize_, key_.room, query_.fullText);
    } else if (query_.mode == Query::Index)
        task_ = manager.getArchiveAtIndex(key_.room ? XMPP::Jid() : XMPP::Jid(key_.peer), query_.index, pageSize_,
                                          key_.room);
    else
        task_ = manager.getArchiveByIDRange(key_.room ? XMPP::Jid() : XMPP::Jid(key_.peer), after_,
                                            forward ? QString() : before_, key_.room);
    if (key_.room)
        task_->setArchiveJid(XMPP::Jid(key_.archive));
    connect(task_, &XMPP::Task::finished, this, [this] {
        auto *task = task_.data();
        task_.clear();
        networkComplete_ = task->isComplete();
        networkStable_   = task->isStable();
        resultCount_      = task->resultCount();
        firstResultIndex_ = task->firstResultIndex();
        if (!task->success()) {
            const bool expired = query_.mode == Query::Before && !after_.isEmpty()
                && task->error().condition == XMPP::Stanza::Error::ErrorCond::ItemNotFound;
            const QString error = task->statusString();
            task->deleteLater();
            if (expired) {
                // Retention invalidated the saved cursor. Fetch one new tail;
                // do not infer connectivity across the expired gap.
                after_.clear();
                tail_ = {};
                requestPage();
            } else
                finishError(error);
            return;
        }
        if (query_.mode == Query::Index && firstResultIndex_ < 0) {
            // An ignored index can return an unrelated beginning/tail page.
            // Do not decrypt, cache or project it as the requested island.
            task->deleteLater();
            finishError(tr("Archive response omitted the requested index"));
            return;
        }
        if (query_.mode == Query::Detached)
            nextCursor_ = task->nextCursor();
        results_ = task->archive();
        if (!results_.isEmpty())
            documents_.append(results_.constFirst().ownerDocument());
        qCDebug(PsiMam::historyLog) << "network-result account=" << key_.account << "peer=" << key_.peer
                                    << "events=" << results_.size() << "count=" << resultCount_
                                    << "firstIndex=" << firstResultIndex_ << "stable=" << networkStable_
                                    << "complete=" << networkComplete_;
        task->deleteLater();
        decodeIndex_ = 0;
        decodeNext();
    });
    task_->go();
}

void HistorySync::decodeNext()
{
    if (cancelled_)
        return;
    while (decodeIndex_ < results_.size()) {
        const auto    result    = results_.at(decodeIndex_++);
        const QString uid       = result.attribute("id");
        const auto    forwarded = result.firstChildElement("forwarded");
        const auto    stanza    = forwarded.firstChildElement("message");
        if (context_.suppressionAsync && !key_.room && !suppressionChecks_.contains(uid)) {
            XMPP::Forwarding identity;
            if (!identity.fromXml(forwarded, context_.client)) {
                finishError(tr("Invalid archive message"));
                return;
            }
            const auto message = identity.message();
            if (!PsiMam::belongsToConversation(context_.owner.bare(), key_.peer, message.from().bare(),
                                               message.to().bare())) {
                finishError(tr("Invalid archive conversation"));
                return;
            }
            auto entry = HistoryMessageExtras::identity(message, message.from().compare(context_.owner, false), uid);
            context_.suppressionAsync(key_, std::move(entry), this, [this, uid](bool hidden, bool ok) {
                if (cancelled_)
                    return;
                if (!ok) {
                    finishError(tr("Could not check locally deleted messages"));
                    return;
                }
                suppressionChecks_.insert(uid, hidden);
                --decodeIndex_;
                QTimer::singleShot(0, this, &HistorySync::decodeNext);
            });
            return;
        }
        if (suppressionChecks_.value(uid))
            continue;
        auto *crypto = context_.client->encryptionManager();
        auto *method = crypto ? crypto->methodForStanza(stanza) : nullptr;
        const bool supported = method != nullptr;
        // Recognize OMEMO envelopes even without a registered provider,
        // so an unavailable method is not mistaken for a plaintext message.
        if (!supported
            && childElementsByTagNameNS(stanza, QStringLiteral("urn:monocles:omemo-pq:1"), QStringLiteral("encrypted"))
                   .isEmpty()
            && childElementsByTagNameNS(stanza, QStringLiteral("urn:xmpp:omemo:2"), QStringLiteral("encrypted"))
                   .isEmpty()
            && childElementsByTagNameNS(stanza, QStringLiteral("eu.siacs.conversations.axolotl"),
                                        QStringLiteral("encrypted")).isEmpty())
            continue;
        if (key_.room && method) {
            const auto    plain = context_.client->archivedGroupchatEcho(stanza, uid);
            XMPP::Message message;
            if (!plain.isNull() && message.fromStanza(XMPP::Stanza::fromXml(plain.documentElement()))) {
                documents_.append(plain);
                message.setWasEncrypted(true);
                message.setEncryptionProtocol(method->id());
                const auto fingerprint = HistoryArchive::ciphertextIdentity(method->id(), method->stanzaFingerprint(stanza));
                if (!fingerprint.isEmpty())
                    authenticatedFingerprints_.insert(uid, fingerprint);
                if (!message.body().isNull())
                    bodyElements_.insert(uid);
                decoded_.insert(uid, message);
                continue;
            }
        }
        const auto stamp = QDateTime::fromString(forwarded.firstChildElement("delay").attribute("stamp"), Qt::ISODate);
        if (context_.lookupAsync && !cachedLookups_.contains(uid)) {
            context_.lookupAsync(key_, uid, stamp, this, [this, uid](CachedMessage cached, bool ok) {
                if (cancelled_)
                    return;
                if (!ok) {
                    finishError(tr("Could not read cached archive message"));
                    return; // A failed lookup must not decrypt an already consumed ciphertext again.
                }
                cachedLookups_.insert(uid, std::move(cached));
                --decodeIndex_;
                QTimer::singleShot(0, this, &HistorySync::decodeNext);
            });
            return;
        }
        const auto saved = context_.lookupAsync ? cachedLookups_.value(uid) : context_.lookup(key_, uid, stamp);
        if (!saved.message.isNull()) {
            decoded_.insert(uid, saved.message);
            if (!saved.message.body().isNull())
                bodyElements_.insert(uid);
            if (saved.protocolOnly)
                protocolOnly_.insert(uid);
            continue;
        }
        // A live encrypted receive may already have consumed the message key,
        // and a sent stanza need not contain a key for the sending device.
        const XMPP::Jid from(stanza.attribute(QStringLiteral("from"))), to(stanza.attribute(QStringLiteral("to")));
        const bool      own = from.compare(context_.owner, false);
        const bool lookupLocal = !key_.room && (context_.localPlaintext || context_.localPlaintextAsync)
            && PsiMam::belongsToConversation(context_.owner.bare(), key_.peer, from.bare(), to.bare());
        const auto identityFingerprint = lookupLocal && method
            ? HistoryArchive::ciphertextIdentity(method->id(), method->stanzaFingerprint(stanza)) : QString();
        if (lookupLocal && (own || !identityFingerprint.isEmpty())) {
            if (!localLookups_.contains(uid)) {
                XMPP::Message envelope;
                if (!envelope.fromStanza(XMPP::Stanza::fromXml(stanza))) {
                    finishError(tr("Invalid archive message"));
                    return;
                }
                auto identity      = HistoryMessageExtras::identity(envelope, own, uid);
                identity.timestamp = stamp;
                identity.ciphertextFingerprint = identityFingerprint;
                if (context_.localPlaintextAsync) {
                    context_.localPlaintextAsync(key_, identity, this, [this, uid](CachedMessage cached, bool ok) {
                        if (cancelled_)
                            return;
                        if (!ok) {
                            finishError(tr("Could not read local message plaintext"));
                            return;
                        }
                        localLookups_.insert(uid, std::move(cached));
                        --decodeIndex_;
                        QTimer::singleShot(0, this, &HistorySync::decodeNext);
                    });
                    return;
                }
                localLookups_.insert(uid, context_.localPlaintext(key_, identity));
            }
            auto local = localLookups_.value(uid);
            if (!local.message.isNull()) {
                // Retain the stored identity where it agrees with the archive
                // routing. Older rows can omit the original addresses.
                if (!local.message.from().compare(from, false))
                    local.message.setFrom(from);
                if (!local.message.to().compare(to, false))
                    local.message.setTo(to);
                decoded_.insert(uid, local.message);
                if (!identityFingerprint.isEmpty())
                    authenticatedFingerprints_.insert(uid, identityFingerprint);
                if (!local.message.body().isNull())
                    bodyElements_.insert(uid);
                if (local.protocolOnly)
                    protocolOnly_.insert(uid);
                continue;
            }
        }
        if (query_.mode == Query::Detached) {
            // The independently cancellable browser must never be the first
            // consumer of an encrypted receive key. Until the shared resident
            // history store owns decoding, show only already cached plaintext.
            XMPP::Forwarding wrapper;
            wrapper.fromXml(forwarded, context_.client);
            decoded_.insert(uid, failedArchiveMessage(wrapper.message(), XMPP::Message::DecryptionFailure::Failed));
            decryptionFailures_.insert(uid);
            continue;
        }
        if (!supported || duplicateReplays_.contains(uid)) {
            // A second lookup after a receive-key replay may still miss (for
            // example logging is off). Keep an unavailable archive position,
            // but never submit the same ciphertext to the ratchet again.
            XMPP::Forwarding wrapper;
            wrapper.fromXml(forwarded, context_.client);
            const auto plain = failedArchiveMessage(wrapper.message(), XMPP::Message::DecryptionFailure::Failed);
            decoded_.insert(uid, plain);
            decryptionFailures_.insert(uid);
            continue;
        }
        XMPP::EncryptionContext context;
        context.setArchiveReplay();
        // Use the archive's forwarding timestamp, never a timestamp embedded by the sender.
        if (stamp.isValid())
            context.options.insert(QStringLiteral("archiveTimestamp"), stamp);
        if (key_.room) {
            // XEP-0313 §6.1.2: a non-anonymous room's archive supplies
            // the historical sender in muc#user/item@jid. Never use the
            // current occupant roster to resolve an archived nickname.
            const XMPP::Jid occupant(stanza.attribute("from"));
            if (occupant.bare() != key_.peer || occupant.resource().isEmpty()
                || stanza.attribute("type") != QLatin1String("groupchat")) {
                finishError(tr("Invalid archive conversation"));
                return;
            }
            const auto ns = QStringLiteral("http://jabber.org/protocol/muc#user");
            const auto users = childElementsByTagNameNS(stanza, ns, QStringLiteral("x"));
            const auto items = users.size() == 1
                ? childElementsByTagNameNS(users.at(0).toElement(), ns, QStringLiteral("item")) : XDomNodeList();
            const XMPP::Jid sender(items.size() == 1
                ? items.at(0).toElement().attribute(QStringLiteral("jid")) : QString());
            if (sender.isValid() && !sender.node().isEmpty())
                context.options.insert(QStringLiteral("mucRealSender"), sender.bare());
        }
        const XMPP::Jid conversation(key_.peer);
        auto           *session = method ? archiveSessions_.value(method->id()).data() : nullptr;
        if (method && (!session || session->isClosing())) {
            // Do not create a fake contact for old messages. Retain a
            // method-specific session for this HistorySync's lifetime.
            XMPP::EncryptionContext base;
            base.recipients = { conversation };
            session         = crypto->startSession(method->id(), XMPP::EncryptionMethod::XmppStanza, base);
            if (session)
                archiveSessions_.insert(method->id(), session);
        }
        auto *job = session ? session->decrypt(stanza, context) : nullptr;
        if (job && context_.observeDecryption)
            context_.observeDecryption(method->id(), job);
        if (!job) {
            // Keep the archived entry visible as undecryptable; never turn a
            // failure to select a session into plaintext fallback.
            XMPP::Forwarding wrapper;
            wrapper.fromXml(results_.at(decodeIndex_ - 1).firstChildElement("forwarded"), context_.client);
            const auto plain = failedArchiveMessage(wrapper.message(), XMPP::Message::DecryptionFailure::Failed);
            decoded_.insert(uid, plain);
            decryptionFailures_.insert(uid);
            QTimer::singleShot(0, this, &HistorySync::decodeNext);
            return;
        }
        auto finish = [this, job, uid] {
            activeDecryptionJob_.clear();
            if (cancelled_) {
                job->deleteLater();
                return;
            }
            XMPP::Forwarding wrapper;
            wrapper.fromXml(results_.at(decodeIndex_ - 1).firstChildElement("forwarded"), context_.client);
            XMPP::Message plain = wrapper.message();
            if (job->success()) {
                bool parsed = false;
                if (!job->stanza().isNull()) {
                    parsed = plain.fromStanza(XMPP::Stanza::fromXml(job->stanza()));
                    if (!job->stanza().firstChildElement("body").isNull())
                        bodyElements_.insert(uid);
                }
                // A body-only decryption may leave untrusted outer extensions in the result.
                if (!parsed || !job->metadata().fullContentAuthenticated)
                    plain.setForwarded({});
                plain.setWasEncrypted(true);
                plain.setEncryptionProtocol(job->metadata().methodId);
                const auto fingerprint = HistoryArchive::ciphertextIdentity(job->metadata().methodId,
                                                                            job->metadata().ciphertextFingerprint);
                if (!fingerprint.isEmpty())
                    authenticatedFingerprints_.insert(uid, fingerprint);
                if (job->metadata().protocolOnly)
                    protocolOnly_.insert(uid);
            } else if (job->error() == XMPP::EncryptionJob::Error::DuplicateMessage) {
                // Live/Carbon may have consumed the key between our first
                // asynchronous history lookup and decryption. Recheck the
                // existing local projection once, not the ratchet.
                duplicateReplays_.insert(uid);
                cachedLookups_.remove(uid);
                localLookups_.remove(uid);
                --decodeIndex_;
                job->deleteLater();
                QTimer::singleShot(0, this, &HistorySync::decodeNext);
                return;
            } else {
                // Never silently turn an encrypted message into a blank row.
                plain = failedArchiveMessage(plain, job->error() == XMPP::EncryptionJob::Error::NoRecipients
                    ? XMPP::Message::DecryptionFailure::NotForThisDevice : XMPP::Message::DecryptionFailure::Failed);
                decryptionFailures_.insert(uid); // Retry later instead of certifying an error placeholder.
            }
            decoded_.insert(uid, plain);
            job->deleteLater();
            QTimer::singleShot(0, this, &HistorySync::decodeNext);
        };
        if (job->isFinished())
            finish();
        else {
            activeDecryptionJob_ = job;
            connect(job, &XMPP::EncryptionJob::finished, this, finish);
        }
        return;
    }
    acceptPage();
}

void HistorySync::acceptPage()
{
    HistoryArchive::Page received;
    received.stable   = networkStable_;
    received.complete      = query_.mode == Query::Index ? firstResultIndex_ == 0 : networkComplete_;
    received.resultCount   = resultCount_;
    received.firstIndex    = firstResultIndex_;
    received.checkpoint    = query_.mode == Query::Before;
    received.requestIndex  = query_.mode == Query::Index ? query_.index : -1;
    received.queryComplete = networkComplete_;
    if (!parseResults(results_, received, decodingSaved_)) {
        finishError(tr("Invalid archive page"));
        return;
    }
    checkAcceptedPage(std::move(received));
}

void HistorySync::checkAcceptedPage(HistoryArchive::Page received, int index)
{
    if (cancelled_)
        return;
    while (index < received.entries.size() && received.entries.at(index).suppressed)
        ++index;
    if (!context_.suppressionAsync || key_.room || index == received.entries.size()) {
        acceptDecodedPage(std::move(received));
        return;
    }
    // A correction target or origin ID may become visible only after decrypt.
    // Check again even when logging is disabled, before exposing plaintext.
    auto        identity = received.entries.at(index);
    const auto  extra    = QJsonDocument::fromJson(identity.extra.toUtf8()).object();
    QJsonObject ids;
    for (const auto &name : { "psi:origin", "psi:ids", "psi:events", "psi:protocol-only" })
        if (extra.contains(QLatin1String(name)))
            ids.insert(QLatin1String(name), extra.value(QLatin1String(name)));
    identity.extra = QString::fromUtf8(QJsonDocument(ids).toJson(QJsonDocument::Compact));
    identity.body.clear();
    identity.subject.clear();
    identity.xml.clear();
    context_.suppressionAsync(
        key_, std::move(identity), this, [this, received = std::move(received), index](bool hidden, bool ok) mutable {
            if (cancelled_)
                return;
            if (!ok) {
                finishError(tr("Could not check locally deleted messages"));
                return;
            }
            if (hidden) {
                auto &entry      = received.entries[index];
                entry.suppressed = true;
                entry.xml = entry.body = entry.subject = entry.extra = entry.language = QStringLiteral("");
                decoded_.remove(entry.uid);
            }
            checkAcceptedPage(std::move(received), index + 1);
        });
}

void HistorySync::acceptDecodedPage(HistoryArchive::Page received)
{
    if (cancelled_)
        return;
    if (decodingSaved_) {
        decodingSaved_    = false;
        received.complete = tail_.complete;
        received.stable   = tail_.stable;
        received.resultCount   = tail_.resultCount;
        received.firstIndex    = tail_.firstIndex;
        received.requestIndex  = tail_.requestIndex;
        received.queryComplete = tail_.queryComplete;
        received.checkpoint    = tail_.checkpoint;
        received.previous      = tail_.previous;
        QList<HistoryArchive::Entry> ordered;
        int                          visible = 0;
        for (const auto &entry : tail_.entries) {
            if (entry.suppressed) {
                ordered.append(entry);
            } else {
                if (visible >= received.entries.size() || received.entries.at(visible).uid != entry.uid) {
                    finishError(tr("Cached archive positions changed"));
                    return;
                }
                auto decoded    = received.entries.at(visible++);
                decoded.eventId = entry.eventId;
                ordered.append(decoded);
            }
        }
        received.entries = std::move(ordered);
        // Repair the saved projection through the same atomic worker
        // transaction as a network MAM page, without emitting notifications.
        auto repaired = [this](HistoryArchive::Page page, bool ok) {
            if (cancelled_)
                return;
            if (!ok) {
                finishError(tr("Could not repair cached archive page"));
                return;
            }
            if (replaySaved_) {
                page_ = std::move(page);
                cached_ = true;
                finishResolvedPage();
            } else {
                tail_ = std::move(page);
                after_ = tail_.entries.last().uid;
                requestPage();
            }
        };
        if (context_.logging() && context_.mergeAsync) {
            context_.mergeAsync(key_, before_, pageSize_, std::move(received), this, std::move(repaired));
            return;
        }
        const bool ok = !context_.logging() || context_.merge(key_, before_, pageSize_, received);
        repaired(std::move(received), ok);
        return;
    }
    if (query_.mode == Query::Detached) {
        received.detached = true;
        received.checkpoint = false;
        received.snapshot = {};
        page_ = std::move(received);
        if (context_.logging() && context_.mergeAsync) {
            context_.mergeAsync(key_, {}, pageSize_, page_, this, [this](HistoryArchive::Page page, bool ok) {
                if (cancelled_)
                    return;
                if (!ok) {
                    finishError(tr("Could not persist archive search results"));
                    return;
                }
                page_ = std::move(page);
                finishResolvedPage();
            });
            return;
        }
        if (context_.logging() && !context_.merge(key_, {}, pageSize_, page_)) {
            finishError(tr("Could not persist archive search results"));
            return;
        }
        finishResolvedPage();
        return;
    }
    const bool latest = (query_.mode == Query::Before && before_.isEmpty() && after_.isEmpty())
        || (!after_.isEmpty() && networkComplete_)
        || (query_.mode == Query::Index && firstResultIndex_ >= 0 && resultCount_ >= 0
            && firstResultIndex_ + received.entries.size() == resultCount_);
    // Optional metadata can disappear on individual responses. Keep the last
    // actual count/UID pair as an estimate; don't invent a new count for a
    // different tail or erase a useful old snapshot.
    if (resultCount_ >= 0 || (latest && snapshot_.resultCount < 0)) {
        snapshot_.observedAt = QDateTime::currentDateTimeUtc();
        snapshot_.stable     = networkStable_;
        if (resultCount_ != snapshot_.resultCount)
            snapshot_.lastUid.clear();
        snapshot_.resultCount = resultCount_;
        if (latest)
            snapshot_.lastUid = received.entries.isEmpty() ? after_ : received.entries.last().uid;
    }
    received.snapshot     = snapshot_;
    const QString next    = received.entries.isEmpty() ? QString() : received.entries.last().uid;
    const bool    forward = !after_.isEmpty();
    if (forward && query_.mode == Query::Before) {
        if (!networkComplete_ && (next.isEmpty() || next == after_)) {
            finishError(tr("Archive catch-up did not advance"));
            return;
        }
        auto entries = tail_.entries;
        entries.append(received.entries);
        QString previous = tail_.previous;
        bool    complete = tail_.complete;
        int     firstIndex = tail_.firstIndex >= 0            ? tail_.firstIndex
                : received.firstIndex >= tail_.entries.size() ? received.firstIndex - tail_.entries.size()
                                                              : -1;
        while (entries.size() > pageSize_) {
            previous = entries.takeFirst().uid;
            if (firstIndex >= 0)
                ++firstIndex;
            complete = false;
        }
        page_.entries  = entries;
        page_.previous = previous;
        page_.complete = complete;
        page_.stable   = tail_.stable && received.stable;
        page_.firstIndex  = firstIndex;
        page_.resultCount = received.resultCount >= 0 ? received.resultCount : tail_.resultCount;
        page_.snapshot    = snapshot_;
    } else {
        page_ = received;
        if (query_.mode == Query::After) {
            page_.previous = after_;
            page_.complete = false; // Forward fin does not certify the archive's beginning.
        }
    }
    if (context_.logging() && context_.mergeAsync) {
        context_.mergeAsync(key_, before_, pageSize_, page_, this,
                            [this](HistoryArchive::Page page, bool ok) {
                                if (cancelled_)
                                    return;
                                if (!ok) {
                                    // Never advance the persistent cursor on a failed write.
                                    finishError(tr("Could not persist archive page"));
                                    return;
                                }
                                page_ = std::move(page); // Worker supplies permanent event IDs.
                                finishAcceptedPage();
                            });
        return;
    }
    if (context_.logging() && !context_.merge(key_, before_, pageSize_, page_)) {
        finishError(tr("Could not persist archive page"));
        return;
    }
    finishAcceptedPage();
}

void HistorySync::finishAcceptedPage()
{
    if (cancelled_)
        return;
    const bool forward = !after_.isEmpty();
    if (query_.mode == Query::Before && forward && !networkComplete_ && networkStable_) {
        // A large offline gap is not a request to scan the entire archive.
        // The bounded delta is now persisted with real adjacency. Jump once
        // to the latest page and leave the gap for explicit scroll/seek demand.
        // No connection is invented between the delta and the new tail.
        tail_ = {};
        after_.clear();
        QTimer::singleShot(0, this, &HistorySync::requestPage);
        return;
    }
    finishResolvedPage();
}

void HistorySync::finishResolvedPage()
{
    if (cancelled_)
        return;
    if (!context_.resolveAsync) {
        success_ = true;
        emit finished();
        return;
    }
    QList<qint64> ids;
    QSet<qint64> known;
    for (const auto &entry : page_.entries) {
        if (entry.eventId > 0 && !known.contains(entry.eventId)) {
            known.insert(entry.eventId);
            ids.append(entry.eventId);
        }
    }
    if (ids.isEmpty()) {
        success_ = true;
        emit finished();
        return;
    }
    context_.resolveAsync(ids, this, [this](QHash<qint64, ResolvedMessage> resolved, bool ok) {
        if (cancelled_)
            return;
        if (ok)
            resolved_ = std::move(resolved);
        // The page itself remains usable if revision-resolution fails.
        // Never claim that its persisted cursor was rolled back.
        success_ = true;
        emit finished();
    });
}
