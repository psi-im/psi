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
#include "iris/xmpp_xmlcommon.h"
#include <utility>

#include "applicationinfo.h"
#include "iris/xmpp_client.h"
#include "iris/xmpp_tasks.h"
#include "iris/xmpp_vcard.h"
#include "jidutil.h"
#include "pepmanager.h"
#include "profiles.h"
#include "psiaccount.h"

#include "iris/xmpp-im/xmpp_pubsubitem.h"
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
#define CONTACTS_NODE "urn:xmpp:contacts"
#define PEP_VCARD4_NS "urn:ietf:params:xml:ns:vcard-4.0"

using VCardRequestQueue = QList<VCardRequest *>;

namespace {

// XEP-0054 has no field-level write. Read the current server XML and
// change PHOTO only. A failed or malformed read must never erase a card.
class LegacyCardEdit final : public Task {
public:
    LegacyCardEdit(Task *parent, const QByteArray &png, std::function<bool()> current) :
        Task(parent), png_(png), current_(std::move(current)) { }

    LegacyCardEdit(Task *parent, const VCard4::VCard &fields) :
        Task(parent), fields_(fields.toVCardTemp().toXml(doc())) { }

    QDomElement card() const { return card_; }

    void onGo() override
    {
        auto iq = createIQ(doc(), "get", QString(), id());
        iq.appendChild(doc()->createElementNS("vcard-temp", "vCard"));
        send(iq);
    }

    bool take(const QDomElement &reply) override
    {
        const bool writing = !writeId_.isEmpty();
        if (!iqVerify(reply, Jid(), writing ? writeId_ : id()))
            return false;
        const auto type = reply.attribute("type");
        if (type != "result" && type != "error")
            return false;
        if (current_ && !current_()) {
            setError(0, tr("Avatar change superseded"));
            return true;
        }

        QDomElement original;
        if (type == "error") {
            const auto error = reply.firstChildElement("error");
            if (error.isNull()) {
                setError(0, tr("Invalid vCard error response"));
                return true;
            }
            const auto missing = error.firstChildElement("item-not-found");
            if (writing || missing.namespaceURI() != QLatin1String("urn:ietf:params:xml:ns:xmpp-stanzas")) {
                setError(reply);
                return true;
            }
            original = doc()->createElementNS("vcard-temp", "vCard");
        } else if (writing) {
            setSuccess();
            return true;
        } else {
            original = reply.firstChildElement();
        }

        card_ = fields_.isNull() ? VCardPublication::withPhoto(original, png_)
                                 : VCardPublication::withProfile(original, fields_);
        if (card_.isNull()) {
            setError(0, tr("Invalid vCard response"));
            return true;
        }
        if (fields_.isNull() && png_.isEmpty() && VCardPublication::photoOf(original).isNull()) {
            setSuccess();
            return true;
        }
        writeId_ = genUniqueID();
        auto iq = createIQ(doc(), "set", QString(), writeId_);
        iq.appendChild(doc()->importNode(card_, true));
        send(iq);
        return true;
    }

private:
    QByteArray            png_;
    std::function<bool()> current_;
    QString               writeId_;
    QDomElement           card_;
    QDomElement           fields_;
};

} // namespace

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
 * \brief Call this when you need to update vCard in cache.
 */
// void VCardFactory::setVCard(const Jid &j, const VCard &v) { saveVCard(j, v); }

/**
 * \brief Updates vCard on specified \a account.
 */
Task *VCardFactory::setVCard(PsiAccount *account, const VCard4::VCard &v, const Jid &targetJid, Flags flags)
{
    if ((flags & MucRoom) || (flags & ForceVCardTemp)) {
        // || !account->client()->serverInfoManager()->hasPersistentStorage()) {
        JT_VCard *jtVCard_ = new JT_VCard(account->client()->rootTask());
        const QPointer<PsiAccount> owner(account);
        connect(jtVCard_, &JT_VCard::finished, this, [this, v, jtVCard_, flags, owner, self = targetJid.isNull()] {
            if (jtVCard_->success()) {
                saveVCard(jtVCard_->jid(), v, flags);
                if (self && owner && !(flags & MucRoom))
                    emit legacyPhotoPublished(owner.data(), jtVCard_->vcard().photo());
            }
        });
        jtVCard_->set(targetJid.isNull() ? account->jid() : targetJid, v.toVCardTemp(), !targetJid.isNull());
        jtVCard_->go(true);
        return jtVCard_;
    }
    QDomDocument *doc = account->client()->doc();
    QDomElement   el  = v.toXmlElement(*doc);

    return account->pepManager()->publish(QLatin1String(PEP_VCARD4_NODE), PubSubItem(QLatin1String("current"), el));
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

Task *VCardFactory::publishOwnFields(PsiAccount *account, const VCard4::VCard &fields)
{
    auto *task = new LegacyCardEdit(account->client()->rootTask(), fields);
    connect(task, &Task::finished, account, [this, account, task, fields] {
        if (!task->success())
            return;
        const auto legacy = XMPP::VCard::fromXml(task->card());
        auto card = fields;
        card.detach();
        if (!legacy.photo().isEmpty())
            replacePhoto(card, legacy.photo());
        else if (!legacy.photoURI().isEmpty())
            card.setPhoto(VCard4::UriValue(legacy.photoURI()));
        saveVCard(account->jid().withResource({}), card, {});
        emit legacyPhotoPublished(account, legacy.photo());
    });
    task->go(true);
    return task;
}

Task *VCardFactory::publishOwnPhoto(PsiAccount *account, const QByteArray &png, std::function<bool()> current)
{
    auto *task = new LegacyCardEdit(account->client()->rootTask(), png, std::move(current));
    connect(task, &Task::finished, account, [this, account, task, png] {
        if (!task->success())
            return;
        const auto jid = account->jid().withResource({});
        auto cached = vcard(jid);
        if (!cached) {
            cached.fromVCardTemp(XMPP::VCard::fromXml(task->card()));
            saveVCard(jid, cached, {});
        } else if (replacePhoto(cached, png)) {
            saveVCard(jid, cached, {});
        }
        emit legacyPhotoPublished(account, png);
    });
    task->go(true);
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
    VCard4::VCard vc;
    if (flags & MucUser) {
        vc = mucVcard(jid);
    } else {
        vc = vcard(jid);
    }
    if (newPhotoHash.isEmpty()) {
        if (!vc || vc.photo().isEmpty()) { // we didn't have it and still don't
            return;
        }
        vc.setPhoto(VCard4::PAdvUris {}); // reset photo;
        saveVCard(jid, vc, flags);

        return;
    }
    auto oldHash = vc ? QCryptographicHash::hash(QByteArray(vc.photo()), QCryptographicHash::Sha1) : QByteArray();
    if (oldHash != newPhotoHash) {
#ifdef VCF_DEBUG
        qDebug() << "hash mismatch. old=" << oldHash.toHex() << "new=" << photoHash.toHex();
#endif
        if (!newPhotoHash.isEmpty()) {
            flags |= VCardFactory::ForceVCardTemp;
        }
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
    QString       statusString;
    bool          storeAnswered = false;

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
            VCardFactory::supplementFromLegacy(d->vcard, legacy);
            d->storeAnswered = true;
            d->error.reset();
            d->statusString.clear();
        } else if (task->error().condition == Stanza::Error::ErrorCond::ItemNotFound) {
            d->storeAnswered = true;
            d->error.reset();
            d->statusString.clear();
        } else if (!d->storeAnswered) {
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

void VCardRequest::executePubSub(PsiAccount *pa)
{
    auto task = pa->pepManager()->get(d->jid, QLatin1String(PEP_VCARD4_NODE), QLatin1String("current"));
    task->connect(task, &PEPGetTask::finished, this, [this, task, ppa = QPointer<PsiAccount>(pa)]() {
        if (task->success()) {
            d->storeAnswered = true;
            if (!task->items().empty())
                d->vcard = VCard4::VCard(task->items().last().payload());
        } else if (task->error().condition == Stanza::Error::ErrorCond::ItemNotFound) {
            d->storeAnswered = true;
        } else {
            d->error.reset(new Stanza::Error(task->error()));
            d->statusString = task->statusString();
        }
        if (ppa && ppa->isConnected()) {
            executeVCardTemp(ppa);
            return;
        }
        // Disconnected between the two requests; terminate the queue entry.
        emit finished();
        deleteLater();
    });
}

void VCardRequest::merge(PsiAccount *account, const Jid &, VCardFactory::Flags flags)
{
    d->flags |= flags;
    if (!std::any_of(d->accounts.begin(), d->accounts.end(), [account](auto const &p) { return p == account; })) {
        d->accounts << QPointer(account);
    }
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
