/*
 * avatars.h
 * Copyright (C) 2006  Remko Troncon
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

#ifndef AVATARS_H
#define AVATARS_H

#include <QByteArray>
#include <functional>
#include <QMap>
#include <QPixmap>
#include <QQueue>
#include <QString>
#include <QTimer>

#define PEP_AVATAR_DATA_TN "data"
#define PEP_AVATAR_DATA_NS "urn:xmpp:avatar:data"
#define PEP_AVATAR_METADATA_TN "metadata"
#define PEP_AVATAR_METADATA_NS "urn:xmpp:avatar:metadata"

class Avatar;
class FileAvatar;
class PEPAvatar;
class PsiAccount;
class VCardAvatar;
class VCardMucAvatar;
class VCardStaticAvatar;

namespace XMPP {

class DiscoItem;
class Jid;
class Resource;
class Status;
class Task;
}
using namespace XMPP;

//------------------------------------------------------------------------------

class AvatarFactory : public QObject {
    Q_OBJECT

public:
    struct UserHashes {
        QByteArray avatar; // current active avatar
        QByteArray vcard;  // avatar hash just in case
    };

    struct AvatarData {
        QByteArray data;
        QString    metaType;
    };

    enum Flag { MucRoom = 0x1, MucUser = 0x2, Cache = 0x4 };
    Q_DECLARE_FLAGS(Flags, Flag);

    AvatarFactory(PsiAccount *pa);
    ~AvatarFactory();

    QPixmap getAvatar(const Jid &jid);
    // QPixmap getAvatarByHash(const QString& hash);
    static AvatarData avatarDataByHash(const QByteArray &hash);
    UserHashes        userHashes(const Jid &jid) const;
    PsiAccount       *account() const;
    QByteArray        selfAvatarData() const;
    void              setSelfAvatar(const QString &fileName);
    // The profile editor already writes the full legacy card.
    XMPP::Task       *publishProfileAvatar(const QImage &image);

    void importManualAvatar(const Jid &j, const QString &fileName);
    void removeManualAvatar(const Jid &j);
    bool hasManualAvatar(const Jid &j);

    QPixmap getMucAvatar(const Jid &jid);
    bool requestMucAvatar(const Jid &jid, const QByteArray &hash, std::function<bool()> stillNeeded);
    void forgetMucOccupant(const Jid &jid);

    static QString getCacheDir();
    static int     maxAvatarSize();
    static QPixmap roundedAvatar(const QPixmap &pix, int rad, int avatarSize);

    void statusUpdate(const Jid &jid, const XMPP::Status &status, Flags flags = {});
    void ensureVCardUpdated(const Jid &jid, const QByteArray &hash, Flags flags = {});
signals:
    void avatarChanged(const XMPP::Jid &);
    void avatarPublishFailed(const QString &reason);

private:
    enum class EditSource { Menu, Profile };
    XMPP::Task *publishAvatar(const QImage &image, EditSource source);

    class Private;
    Private *d;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(AvatarFactory::Flags)

#endif // AVATARS_H
