/*
 * vcardfactory.h - class for caching vCards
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

#ifndef VCARDFACTORY_H
#define VCARDFACTORY_H

#include <QHash>
#include <QMap>
#include <QObject>
#include <QStringList>

#include <memory>
#include <functional>

namespace VCardPublication { enum class NickSource; }
class QDomElement;
class PsiAccount;

namespace XMPP {
class JT_VCard;
class Jid;
class Task;
class VCard;
namespace VCard4 {
    class VCard;
}
}
using namespace XMPP;

class VCardRequest;

class VCardFactory : public QObject {
    Q_OBJECT

public:
    enum Flag { MucRoom = 0x1, MucUser = 0x2, Cache = 0x4, ForceVCardTemp = 0x8, Silent = 0x10, PhotoOnly = 0x20 };
    Q_DECLARE_FLAGS(Flags, Flag);

    static VCardFactory *instance();
    static bool isVCard4Item(const QString &node, const QDomElement &payload);
    VCard4::VCard        vcard(const Jid &, Flags flags = {});
    const VCard4::VCard  mucVcard(const Jid &j) const;
    // MUC occupant nicks are reusable; discard a departed occupant's
    // runtime-only vCard before the same full JID can identify someone else.
    void forgetMucVCard(const Jid &j);

    Task *setVCard(PsiAccount *account, const VCard4::VCard &v, const Jid &targetJid, VCardFactory::Flags flags);
    void cacheOwnNick(const Jid &jid, const QString &nick);
    void publishOwnNick(PsiAccount *account, const QString &nick, VCardPublication::NickSource source,
                        std::function<void(bool, const QStringList &)> finished);
    Task *publishOwnFields(PsiAccount *account, const VCard4::VCard &fields);
    Task *publishOwnPhoto(PsiAccount *account, const QByteArray &png, std::function<bool()> current);
    VCardRequest *getVCard(PsiAccount *account, const Jid &, VCardFactory::Flags flags = {});
    // Fetch only the legacy vcard-temp store, which owns XEP-0153 photo hashes.
    // The caller still receives the full vcard-temp IQ payload; only the
    // photo field is applied to the cached vCard4 representation.
    VCardRequest *getVCardPhoto(PsiAccount *account, const Jid &, VCardFactory::Flags flags = {});

    void setPhoto(const Jid &j, const QByteArray &photo, Flags flags);
    void deletePhoto(const Jid &j, Flags flags);

    // 1. check if it's needed to do a request,
    // 2. enqueue request if necessary (no vcard, or if hash doesn't match)
    // 3. vcardChanged() will be sent as usually when vcard is updated
    void ensureVCardPhotoUpdated(PsiAccount *acc, const Jid &jid, Flags flags, const QByteArray &newPhotoHash,
                                 std::function<bool()> stillNeeded = {});

signals:
    void vcardChanged(const Jid &, VCardFactory::Flags);
    void legacyPhotoPublished(PsiAccount *owner, const QByteArray &photo);

protected:
    void checkLimit(const QString &jid, const VCard4::VCard &vcard);

private:
    VCardFactory();
    ~VCardFactory();
    friend class VCardRequest;
    Task *sendWrite(PsiAccount *account, JT_VCard *legacy, const Jid &target,
                    const VCard4::VCard &fields, Flags flags);
    static bool applyPublishedCard(VCard4::VCard &card, const XMPP::VCard &published, bool photoOnly);
    void saveVCard(const Jid &, const VCard4::VCard &, VCardFactory::Flags flags);

    // Keep the disk parser out of headers; tests call the same production
    // reader without needing to link all of PsiAccount.
    static VCard4::VCard readCachedVCard(const QString &fileName);
    static bool shouldFetchModern(Flags flags);
    static void supplementFromLegacy(VCard4::VCard &modern, const VCard4::VCard &legacy);
    static bool replacePhoto(VCard4::VCard &cached, const QByteArray &photo);
    static bool applyLegacyPhoto(VCard4::VCard &cached, const VCard4::VCard &legacy);
    friend class VCardDiskCacheTest;
    friend class VCardRequestMergeTest;

    static VCardFactory         *instance_;
    const int                    dictSize_;
    QStringList                  vcardList_;
    QMap<QString, VCard4::VCard> vcardDict_;

    // QHash in case of big mucs mucBareJid => {resoure => vcard}
    QMap<QString, QHash<QString, VCard4::VCard>> mucVcardDict_;

    // to limit the hash above. this one keeps ordered resource. mucBareJid => resource_list
    QMap<QString, QQueue<QString>> lastMucVcards_;

    class QueuedLoader;
    QueuedLoader *queuedLoader_;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(VCardFactory::Flags)

class VCardRequest : public QObject {
    Q_OBJECT
public:
    VCardRequest(PsiAccount *account, const Jid &, VCardFactory::Flags flags);
    ~VCardRequest();

    Jid                &jid() const;
    VCardFactory::Flags flags() const;

    bool execute();
    bool readForPublication(bool pep, bool legacy) const;
    void merge(PsiAccount *account, const Jid &, VCardFactory::Flags flags);

    // result stuff
    bool          success() const; // item-not-found is considered success but vcard will be null
    VCard4::VCard vcard() const;
    QString       errorString() const;

signals:
    void finished();

private:
    void executeVCardTemp(PsiAccount *pa);
    void executePubSub(PsiAccount *pa);

    class Private;
    friend class QueuedLoader;
    std::unique_ptr<Private> d;
};

#endif // VCARDFACTORY_H
