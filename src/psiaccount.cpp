/*
 * psiaccount.cpp - handles a Psi account
 * Copyright (C) 2001-2005  Justin Karneges
 * Copyright (C) 2020  Boris Pek <tehnick-8@yandex.ru>
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * You can also redistribute and/or modify this program under the
 * terms of the Psi License, specified in the accompanied COPYING
 * file, as published by the Psi Project; either dated January 1st,
 * 2005, or (at your option) any later version.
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

#include "contactsettings.h"
#include "mucroomaddress.h"
#include "historyhints.h"
#include "psiaccount.h"
#include "Certificates/CertificateDisplayDialog.h"
#include "Certificates/CertificateHelpers.h"
#include "accountclientidentity.h"
#include "accountconnectionguard.h"
#include "accounttlshandler.h"
#include "connectionhealth.h"
#include "accountincomingmessage.h"
#include "accountoutgoingmessage.h"
#include "selfchatecho.h"
#include "historymessageextras.h"
#include "accountmanagedlg.h"
#include "accountmodifydlg.h"
#include "activity.h"
#include "activitydlg.h"
#include "adduserdlg.h"
#include "ahcommanddlg.h"
#include "ahcservermanager.h"
#include "alertable.h"
#include "alertmanager.h"
#include "applicationinfo.h"
#include "avatars.h"
#include "avcall/avcall.h"
#include "avcall/calldlg.h"
#include "avcall/callringer.h"
#include "avcall/mediadevicewatcher.h"
#include "bobfilecache.h"
#include "bookmarkmanagedlg.h"
#include "bookmarkmanager.h"
#include "captchadlg.h"
#include "changepwdlg.h"
#include "chatdlg.h"
#include "contactupdatesmanager.h"
#include "discodlg.h"
#include "eventdb.h"
#include "eventdlg.h"
#include "filesharedlg.h"
#include "filesharingmanager.h"
#include "fileutil.h"
#include "geolocationdlg.h"
#include "iris/bsocket.h"
#include "iris/xmpp-im/xmpp_vcard4.h"
#include "options/optionsdlg.h"
#include "psithememanager.h"
#include "serverless.h"
#include <iris/xmpp_linklocalservice.h>
#ifdef GOOGLE_FT
#include "googleftmanager.h"
#endif
#include "gpgtransaction.h"
#include "historydlg.h"
#include "httpauthmanager.h"
#include "infodlg.h"
#include "iris/httpfileupload.h"
#include "irisprotocol/iris_discoinfoquerier.h"
#include "jidutil.h"
#ifdef HAVE_JINGLE
#include "jinglevoicecaller.h"
#endif
#include "iris/jingle-session.h"
#include "messagefileshares.h"
#include "messageforward.h"
#include "forwardselection.h"
#include "mood.h"
#include "mooddlg.h"
#include "networkaccessmanager.h"
#include "passdialog.h"
// #include "physicallocation.h"
#ifdef PSI_PLUGINS
#include "pluginmanager.h"
#endif
#include "popupmanager.h"
#include "profiles.h"
#include "proxy.h"
#include "psicon.h"
#include "psicontact.h"
#include "psicontactlist.h"
#include "psidisplayedsync.h"
#include "psiencryptioncontroller.h"
#include "psievent.h"
#include "psiiconset.h"
#include "psioptions.h"
#include "psiprivacymanager.h"
#include "qwextend.h"
#include "statuspreset.h"
// #include "qssl.h"
#include "iris/s5b.h"
#include "iris/xmpp_caps.h"
#include "iris/xmpp_captcha.h"
#include "iris/xmpp_carbons.h"
#include "iris/xmpp_clientstream.h"
#include "iris/xmpp_encryption.h"
#include "iris/xmpp_pubsub.h"
#include "iris/xmpp_stanza.h"
#include "iris/xmpp_stream.h"
#include "iris/xmpp_forwarding.h"
#include "iris/xmpp_serverinfomanager.h"
#include "iris/xmpp_tasks.h"
#include "iris/xmpp_xmlcommon.h"
#include "rc.h"
#include "registrationdlg.h"
#include "rosteritemexchangetask.h"
#include "searchdlg.h"
#include "statusdlg.h"
#include "systeminfo.h"
#include "tabdlg.h"
#include "tabmanager.h"
#include "textutil.h"
#include "translationmanager.h"
#include "tune.h"
#include "tunecontrollermanager.h"
#include "userlist.h"
#include "ownavatarpresence.h"
#include "vcardfactory.h"
#include "vcardpublication.h"
#include "iris/xmpp_vcard.h"
#include "voicecalldlg.h"
#include "voicecaller.h"
#include "xmlconsole.h"
#ifdef FILETRANSFER
#include "filetransdlg.h"
#include "iris/filetransfer.h"
#include "iris/jingle-ft.h"
#include "iris/jingle-ice.h"
#include "iris/jingle-s5b.h"
#endif
#ifdef GROUPCHAT
#include "groupchatdlg.h"
#include "mucjoindlg.h"
#include "mucjoinhistory.h"
#endif
#ifdef HAVE_PGPUTIL
#include "multifiletransferdlg.h"
#include "pgputil.h"
#endif
#ifdef WHITEBOARDING
#include "whiteboarding/wbmanager.h"

#include <iris/xmpp-im/jingle-sxe.h>
#endif

#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHash>
#include <QHostInfo>
#include <QIcon>
#include <QInputDialog>
#include <QLayout>
#include <QList>
#include <QElapsedTimer>
#include <QLoggingCategory>
#include "mucmetadatalog.h"
#include <QMap>
#include <QMessageBox>
#include <QNetworkProxy>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QNetworkInformation>
#elif !defined(QT_NO_BEARERMANAGEMENT)
#include <QNetworkConfigurationManager>
#endif
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QQueue>
#include <QScopedValueRollback>
#include <QTimer>
#include <QUrl>
#include <QtCrypto>
#include <qca.h>
#ifdef HAVE_KEYCHAIN
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
#include <qt5keychain/keychain.h>
#else
#include <qt6keychain/keychain.h>
#endif
#endif

#if defined(HAVE_KEYCHAIN) && defined(IRIS_CLIENTSTREAM_FAST_TOKEN_STORAGE)
#include "accountfasttoken.h"
#define PSI_FAST_KEYCHAIN
#endif

#include <optional>
#include <utility>

/*#ifdef Q_OS_WIN
#    include <windows.h>
typedef int socklen_t;
#else
#    include <netinet/in.h>
#    include <sys/socket.h>
#endif*/

using namespace XMPP;

Q_LOGGING_CATEGORY(serverlessLifecycleLog, "psi.serverless.lifecycle", QtWarningMsg)
Q_LOGGING_CATEGORY(chatSendTiming, "psi.chat.send.timing", QtWarningMsg)
Q_LOGGING_CATEGORY(rttDeliveryLog, "psi.rtt.delivery", QtWarningMsg)

static AdvancedConnector::Proxy convert_proxy(const UserAccount &acc, const Jid &jid)
{
    bool    useHost = false;
    QString host;
    int     port = -1;
    if (acc.opt_host) {
        useHost = true;
        host    = acc.host;
        if (host.isEmpty()) {
            host = jid.domain();
        }
        port = acc.port;
    }

    AdvancedConnector::Proxy p;
    if (!acc.proxyID.isEmpty()) {
        const ProxyItem &pi = ProxyManager::instance()->getItem(acc.proxyID);
        if (pi.type == "http") // HTTP Connect
            p.setHttpConnect(pi.settings.host, quint16(pi.settings.port));
        else if (pi.type == "socks") // SOCKS
            p.setSocks(pi.settings.host, quint16(pi.settings.port));
        else if (pi.type == "poll") { // HTTP Poll
            QUrl      u = pi.settings.url;
            QUrlQuery q(u.query(QUrl::FullyEncoded));
            if (q.queryItems().isEmpty()) {
                if (useHost)
                    q.addQueryItem("server", host + ':' + QString::number(port));
                else
                    q.addQueryItem("server", jid.domain());
                u.setQuery(q);
            }
            p.setHttpPoll(pi.settings.host, quint16(pi.settings.port), u.toString());
            p.setPollInterval(2);
        }

        if (pi.settings.useAuth)
            p.setUserPass(pi.settings.user, pi.settings.pass);
    }
    return p;
}

struct GCContact {
    Jid    jid;
    Status status;
    QString messageVisit;
    // One small cache per existing MUC occupant, not an account-wide JID map.
    QHash<QString, QPointer<EncryptedSession>> encryptionSessions;

    ~GCContact() { closeEncryptionSessions(); }

    void closeEncryptionSessions()
    {
        auto sessions = std::move(encryptionSessions);
        encryptionSessions.clear();
        for (auto session : std::as_const(sessions))
            if (session)
                session->close();
    }

    void updateStatus(const Status &next)
    {
        const Jid previous = status.hasMUCItem() ? status.mucItem().jid() : Jid();
        const Jid current  = next.hasMUCItem() ? next.mucItem().jid() : Jid();
        if (!next.isAvailable() || (previous.isValid() && previous.bare() != current.bare())) {
            messageVisit.clear();
            closeEncryptionSessions();
        }
        status = next;
    }

    EncryptedSession *encryptionSession(EncryptionManager *registry, const QString &methodId,
                                        Client::EncryptionSessionPurpose purpose)
    {
        if (!registry || !status.isAvailable())
            return nullptr;
        const auto key     = methodId + QLatin1Char('\n') + QString::number(int(purpose));
        auto      *session = encryptionSessions.value(key).data();
        if (session && !session->isClosing())
            return session;
        EncryptionContext context;
        context.recipients = { jid };
        session            = registry->startSession(methodId, EncryptionMethod::XmppStanza, context);
        if (session)
            encryptionSessions.insert(key, session);
        else
            encryptionSessions.remove(key);
        return session;
    }
};

//----------------------------------------------------------------------------
// BlockTransportPopup -- blocks popups on transport status changes
//----------------------------------------------------------------------------

class BlockTransportPopupList;

class BlockTransportPopup : public QObject {
    Q_OBJECT
public:
    BlockTransportPopup(QObject *, const Jid &);

    Jid jid() const;

private slots:
    void timeout();

private:
    Jid j;
    int userCounter;
    friend class BlockTransportPopupList;
};

BlockTransportPopup::BlockTransportPopup(QObject *parent, const Jid &_j) : QObject(parent)
{
    j           = _j;
    userCounter = 0;

    QTimer::singleShot(15000, this, SLOT(timeout()));
}

void BlockTransportPopup::timeout()
{
    if (userCounter > 1) {
        QTimer::singleShot(15000, this, SLOT(timeout()));
        userCounter = 0;
    } else
        deleteLater();
}

Jid BlockTransportPopup::jid() const { return j; }

//----------------------------------------------------------------------------
// BlockTransportPopupList
//----------------------------------------------------------------------------

class BlockTransportPopupList : public QObject {
    Q_OBJECT
public:
    BlockTransportPopupList();

    bool find(const Jid &, bool online = false);
};

BlockTransportPopupList::BlockTransportPopupList() : QObject() { }

bool BlockTransportPopupList::find(const Jid &j, bool online)
{
    if (j.node().isEmpty()) // always show popups for transports
        return false;

    QList<BlockTransportPopup *> list = findChildren<BlockTransportPopup *>();
    for (BlockTransportPopup *btp : std::as_const(list)) {
        if (j.domain() == btp->jid().domain()) {
            if (online)
                btp->userCounter++;
            return true;
        }
    }

    return false;
}

//----------------------------------------------------------------------------
// IdleServer
//----------------------------------------------------------------------------
class IdleServer : public XMPP::Task {
    Q_OBJECT
public:
    IdleServer(PsiAccount *pa, Task *parent) : Task(parent), pa_(pa) { }

    ~IdleServer() { }

    bool take(const QDomElement &e)
    {
        if (e.tagName() != "iq" || e.attribute("type") != "get")
            return false;

        const QString ns = queryNS(e);
        if (ns == "jabber:iq:last") {
            QDomElement iq    = createIQ(doc(), "result", e.attribute("from"), e.attribute("id"));
            QDomElement query = doc()->createElementNS(ns, "query");
            iq.appendChild(query);
            query.setAttribute("seconds", pa_->psi()->idle());

            send(iq);
            return true;
        }
        return false;
    }

private:
    PsiAccount *pa_;
};

//----------------------------------------------------------------------------
// PsiAccount
//----------------------------------------------------------------------------

struct ReconnectData {
    ReconnectData(int _delay, int _timeout) : delay(_delay), timeout(_timeout) { }
    int delay;
    int timeout;
};

static const int RECONNECT_TIMEOUT_ERROR = -10;

static QList<ReconnectData> reconnectData()
{
    static QList<ReconnectData> data;
    static const int            max_timeout = 5 * 60;
    if (data.isEmpty()) {
        data << ReconnectData(15, max_timeout);
        data << ReconnectData(15, max_timeout);
        data << ReconnectData(15, max_timeout);
        data << ReconnectData(15, max_timeout);

        data << ReconnectData(15, max_timeout);
        data << ReconnectData(15, max_timeout);
        data << ReconnectData(15, max_timeout);
        data << ReconnectData(15, max_timeout);

        data << ReconnectData(2 * 60, max_timeout);
    }

    return data;
}

class PsiAccount::Private : public Alertable {
    Q_OBJECT
public:
    SelfChatEcho selfChatEcho;

    void noteSelfChatDelivery(const Jid &peer, const QString &id, SelfChatEcho::Event event)
    {
        if (!selfChatEcho.confirm(id, event))
            return;

        projectDelivery(peer, id);
    }

    void projectDelivery(const Jid &peer, const QString &id)
    {
        if (id.isEmpty())
            return;
        // Project the echo as a local delivery receipt. Never send it back
        // over XMPP or treat it as an archive ID or a displayed marker.
        Message receipt(client->jid());
        receipt.setFrom(peer);
        receipt.setType(Message::Type::Chat);
        receipt.setTimeStamp(QDateTime::currentDateTime());
        receipt.setMessageReceipt(ReceiptReceived);
        receipt.setMessageReceiptId(id);
        MessageEvent::Ptr stored(new MessageEvent(receipt, account));
        stored->setOriginLocal(false);
        account->logEvent(peer, stored, EDB::Contact);

        const auto update = MessageView::receiptMessage(id);
        for (auto *chat : account->findChatDialogs(peer, false))
            chat->dispatchMessage(update);
    }

    Private(PsiAccount *parent) : Alertable(parent), account(parent), xmlRingbuf(1000)
    {
        reconnectDelayTimer_ = new QTimer(this);
        reconnectDelayTimer_->setSingleShot(true);
        connect(reconnectDelayTimer_, &QTimer::timeout, account, &PsiAccount::reconnect);

        reconnectTimeoutTimer_ = new QTimer(this);
        reconnectTimeoutTimer_->setSingleShot(true);

        updateOnlineContactsCountTimer_ = new QTimer(this);
        updateOnlineContactsCountTimer_->setInterval(500);
        updateOnlineContactsCountTimer_->setSingleShot(true);
        connect(updateOnlineContactsCountTimer_, &QTimer::timeout, this, &Private::updateOnlineContactsCountTimeout);

        logoutTimer = new QTimer(this);
        logoutTimer->setInterval(1000);
        logoutTimer->setSingleShot(true);
        connect(logoutTimer, &QTimer::timeout, account, [this]() {
            client->close(true);
            finishLogout();
        });
    }

    PsiContactList            *contactList = nullptr;
    PsiContact                *selfContact = nullptr;
    PsiCon                    *psi         = nullptr;
    PsiAccount                *account     = nullptr;
    Client                    *client      = nullptr;
    QPointer<LinkLocalService> serverless;
    std::optional<Status>      serverlessRestartStatus;
    bool bookmarksMigrated = false;
    bool contactOptionsMigrated = false;
    ContactSettings           *contactSettings = nullptr;
    PsiEncryptionController   *encryptionController = nullptr;
    QVariantMap                clientVersionInfo;
    FileSharingDeviceOpener   *fileSharingDeviceOpener = nullptr;
    UserAccount                acc;
    Jid                        jid, nextJid;
    PresetPresence             pendingPresence;
    Status                     loginStatus;
    QMetaObject::Connection    reconnectConnection;
#ifdef PSI_FAST_KEYCHAIN
    QPointer<AccountFastToken> fastToken;
#endif
    quint64                    connectionGeneration = 0;
    bool                       loginInProgress      = false;
    bool                       loginWithPriority    = false;
    // bool reconnectingOnce;
    bool                          nickFromVCard = false;
    bool                          publishingNick = false;
    bool                          pepAvailable  = false;
    bool                          vcardChecked  = false;
    EventQueue                   *eventQueue    = nullptr;
    XmlConsole                   *xmlConsole    = nullptr;
    UserList                      userList;
    UserListItem                  self;
    QString                       cur_pgpSecretKey;
    QList<AccountIncomingMessage> messageQueue;
    bool                          pgpDecryptPending = false;
    BlockTransportPopupList      *blockTransportPopupList = nullptr;
    int                           userCounter             = 0;
    PsiPrivacyManager            *privacyManager          = nullptr;
    RosterItemExchangeTask       *rosterItemExchangeTask  = nullptr;
    QString                       currentConnectionError;
    int                           currentConnectionErrorCondition = -1;
    QTimer                       *updateOnlineContactsCountTimer_ = nullptr;
    QTimer                       *logoutTimer                     = nullptr;

    // Tune
    Tune lastTune;

    // Ad-hoc commands
    AHCServerManager   *ahcManager         = nullptr;
    RCSetStatusServer  *rcSetStatusServer  = nullptr;
    RCSetOptionsServer *rcSetOptionsServer = nullptr;
    RCForwardServer    *rcForwardServer    = nullptr;
    RCLeaveMucServer   *rcLeaveMucServer   = nullptr;

    // Avatars
    AvatarFactory     *avatarFactory = nullptr;
    OwnAvatarPresence  ownAvatar;

    // Voice Call
    VoiceCaller   *voiceCaller   = nullptr;
    AvCallManager *avCallManager = nullptr;

    TabManager *tabManager = nullptr;

#ifdef GOOGLE_FT
    // Google file transfer manager
    GoogleFTManager *googleFTManager = nullptr;
#endif

#ifdef WHITEBOARDING
    // Whiteboard
    WbManager *wbManager = nullptr;
#endif

    PsiDisplayedSync *displayedSync = nullptr;

    // Bookmarks
    BookmarkManager *bookmarkManager = nullptr;

    // HttpAuth
    HttpAuthManager *httpAuthManager = nullptr;

    QPointer<QNetworkAccessManager> httpUploadNAM;

    QList<GCContact *> gcbank;
    QStringList        groupchats;

    QPointer<AdvancedConnector> conn;
    QPointer<ClientStream>      stream;
    QPointer<ConnectionHealth>  health;
    std::shared_ptr<QCA::TLSSession> tlsTicket;
    QPointer<QCA::TLS>          tls;
    QPointer<QCATLSHandler>     tlsHandler;
    bool                        usingSSL = false;

    QVector<xmlRingElem> xmlRingbuf;
    int                  xmlRingbufWrite = 0;

    QHostAddress localAddress;

    QList<PsiContact *> contacts;
    int                 onlineContactsCount = 0;

private:
    bool doPopups_ = true;

public:
    bool noPopup(ActivationType activationType) const
    {
        if (activationType == FromXml || !doPopups_)
            return true;

        if (lastManualStatus().isAvailable()) {
            if (lastManualStatus().type() == XMPP::Status::DND
                && PsiOptions::instance()
                       ->getOption("options.ui.notifications.passive-popups.suppress-while-dnd")
                       .toBool()) {
                return true;
            }
            if ((lastManualStatus().type() == XMPP::Status::Away || lastManualStatus().type() == XMPP::Status::XA)
                && PsiOptions::instance()
                       ->getOption("options.ui.notifications.passive-popups.suppress-while-away")
                       .toBool()) {
                return true;
            }
        }

        return false;
    }

    bool noPopupDialogs(ActivationType activationType) const
    {
        if (activationType == FromXml || !doPopups_)
            return true;

        if (lastManualStatus().isAvailable()) {
            if (lastManualStatus().type() == XMPP::Status::DND)
                return true;
            if ((lastManualStatus().type() == XMPP::Status::Away || lastManualStatus().type() == XMPP::Status::XA)
                && PsiOptions::instance()
                       ->getOption("options.ui.notifications.popup-dialogs.suppress-while-away")
                       .toBool()) {
                return true;
            }
        }

        return false;
    }

private slots:
    void removeContact(PsiContact *contact)
    {
        Q_ASSERT(contacts.contains(contact));
        contacts.removeAll(contact);
        emit account->removedContact(contact);
    }

    /**
     * TODO: make it work with multiple groups per contact.
     * And with metacontacts too.
     */
    PsiContact *addContact(const UserListItem &u)
    {
        Q_ASSERT(!findContact(u.jid()));
        PsiContact *contact = new PsiContact(u, account);
        contacts.append(contact);
        connect(contact, &PsiContact::destroyed, this, &Private::removeContact);
        emit account->addedContact(contact);
        return contact;
    }

public:
    PsiContact *findContact(const Jid &jid) const
    {
        for (PsiContact *contact : contacts)
            if (contact->find(jid))
                return contact;

        return nullptr;
    }

    PsiContact *findContactOrSelf(const Jid &jid) const
    {
        PsiContact *contact = findContact(jid);
        if (!contact) {
            if (selfContact->find(jid)) {
                contact = selfContact;
            }
        }
        return contact;
    }

    QStringList groupList() const
    {
        QStringList groupList;

        for (PsiContact *contact : contacts) {
            const auto groups = contact->userListItem().groups();
            for (const QString &group : groups)
                if (!groupList.contains(group))
                    groupList.append(group);
        }

        groupList.sort();
        return groupList;
    }

    QString pathToProfileEvents() const
    {
        return pathToProfile(activeProfile, ApplicationInfo::DataLocation) + "/events-"
            + JIDUtil::encode(acc.id).toLower() + ".xml";
    }

private slots:
    void updateOnlineContactsCountTimeout()
    {
        int newOnlineContactsCount = 0;
        for (const PsiContact *c : std::as_const(contacts)) {
            if ((c->isPrivate() || (c->inList() && c->status().type() != XMPP::Status::Offline)) && !c->isSelf()) {
                ++newOnlineContactsCount;
            }
        }

        if (newOnlineContactsCount != onlineContactsCount) {
            onlineContactsCount = newOnlineContactsCount;
        }
    }

public:
    void updateOnlineContactsCount()
    {
        updateOnlineContactsCountTimer_
            ->start(); // a little delay to not load cpu when bunch of contacts change their state
    }

    // FIXME: Rename updateEntry -> updateContact
    void updateEntry(const UserListItem &u)
    {
        if (u.isSelf()) {
            selfContact->update(u);
        } else {
            PsiContact *contact = findContact(u.jid());
            if (!contact) {
                addContact(u);
            } else {
                contact->update(u);
            }
        }

        updateOnlineContactsCount();
    }

    // FIXME: Rename removeEntry -> removeContact
    void removeEntry(const Jid &jid)
    {
        PsiContact *contact = findContact(jid);
        if (contact) {
            delete contact;
            emit account->removeContact(jid);
        }
        updateOnlineContactsCount();
    }

    void setState(int state)
    {
        const PsiIcon *alert = nullptr;
        if (state == -1)
            alert = IconsetFactory::iconPtr("psi/connect");
        Alertable::setAlert(alert);
    }

    void setAlert(const Jid &jid, const PsiIcon *icon)
    {
        PsiContact *contact = findContactOrSelf(jid);
        if (contact)
            contact->setAlert(icon);
    }

    void clearAlert(const Jid &jid)
    {
        PsiContact *contact = findContactOrSelf(jid);
        if (contact)
            contact->setAlert(nullptr);
    }

    void animateNick(const Jid &jid)
    {
        PsiContact *contact = findContact(jid);
        if (contact)
            contact->startAnim();
    }

public slots:
    void queueChanged()
    {
        eventQueue->toFile(pathToProfileEvents());
        updateRinging();
    }

public:
    // Incoming calls and whiteboard invitations ring while their events wait in the queue. An opened
    // invitation rings in its call window until it is answered.
    QList<QWeakPointer<PsiEvent>> ringingEvents;
    QPointer<CallRinger>          incomingRinger;

    void updateRinging()
    {
        ringingEvents.erase(std::remove_if(ringingEvents.begin(), ringingEvents.end(),
                                           [this](const QWeakPointer<PsiEvent> &weak) {
                                               const auto event = weak.toStrongRef();
                                               return !event || !eventQueue->contains(event);
                                           }),
                            ringingEvents.end());
        if (ringingEvents.isEmpty())
            delete incomingRinger.data();
        else if (!incomingRinger)
            incomingRinger = new CallRinger(account, CallRinger::Incoming, true, this);
    }

public slots:

    void loadQueue()
    {
        bool soundEnabled = PsiOptions::instance()->getOption("options.ui.notifications.sounds.enable").toBool();
        PsiOptions::instance()->setOption("options.ui.notifications.sounds.enable",
                                          false); // disable the sound and popups
        doPopups_ = false;

        QFileInfo fi(pathToProfileEvents());
        if (fi.exists())
            eventQueue->fromFile(pathToProfileEvents());

        PsiOptions::instance()->setOption("options.ui.notifications.sounds.enable", soundEnabled);
        doPopups_ = true;
    }

    void setEnabled(bool e)
    {
        acc.opt_enabled = e;
        account->cpUpdate(self);
        // account->updateParent();

        eventQueue->setEnabled(e);

        // signals
        emit account->enabledChanged();
        emit account->updatedAccount();
    }

    void finishLogout()
    {
        logoutTimer->stop();
        account->cleanupStream(false);
        account->isDisconnecting = false;
        emit account->disconnected();
    }

    void client_xmlIncoming(const QString &s)
    {
        xmlRingbuf[xmlRingbufWrite].type = RingXmlIn;
        xmlRingbuf[xmlRingbufWrite].xml  = s;
        xmlRingbuf[xmlRingbufWrite].time = QDateTime::currentDateTime();
        xmlRingbufWrite                  = (xmlRingbufWrite + 1) % xmlRingbuf.count();
    }
    void client_xmlOutgoing(const QString &s)
    {
        xmlRingbuf[xmlRingbufWrite].type = RingXmlOut;
        xmlRingbuf[xmlRingbufWrite].xml  = s;
        xmlRingbuf[xmlRingbufWrite].time = QDateTime::currentDateTime();
        xmlRingbufWrite                  = (xmlRingbufWrite + 1) % xmlRingbuf.count();
    }

    void client_stanzaElementOutgoing(QDomElement &s)
    {
        if (MucMetadata::log().isDebugEnabled() && s.tagName() == QLatin1String("iq")
            && s.attribute(QStringLiteral("type")) == QLatin1String("get")) {
            const Jid to(s.attribute(QStringLiteral("to")));
            const auto child = s.firstChildElement();
            const auto ns = child.namespaceURI().isEmpty() ? child.attribute(QStringLiteral("xmlns")) : child.namespaceURI();
            if (!to.resource().isEmpty()) {
                if (ns == QLatin1String("http://jabber.org/protocol/disco#info"))
                    qCDebug(MucMetadata::log).noquote() << "MUC_METADATA_IQ disco" << to.full();
                else if (ns == QLatin1String("vcard-temp"))
                    qCDebug(MucMetadata::log).noquote() << "MUC_METADATA_IQ vcard" << to.full();
            }
        }
#ifdef PSI_PLUGINS
        PluginManager::instance()->processOutgoingStanza(account, s);
#endif
        if (encryptionController)
            encryptionController->appendPlaintextDiscovery(s);
        if (!s.isNull() && s.tagName() == QLatin1String("message")) {
            const auto type = s.attribute(QStringLiteral("type"));
            if (type.isEmpty() || type == QLatin1String("normal") || type == QLatin1String("chat")) {
                const Jid to(s.attribute(QStringLiteral("to")));
                if (to.isValid() && contactSettings->history(to.bare()) == ContactSettings::History::Never
                    && !account->isRoomPrivatePeer(to))
                    HistoryHints::avoidArchiving(s);
            }
        }
        // Record the final wire ID before the transport can return a copy.
        if (SelfChatEcho::isDirectMessage(s))
            selfChatEcho.remember(client->jid(), Jid(s.attribute(QStringLiteral("to"))), s.attribute(QStringLiteral("id")));
    }

    void pm_proxyRemoved(QString proxykey)
    {
        if (acc.proxyID == proxykey)
            acc.proxyID = "";
    }

    void updateOwnPhoto(quint64 revision, const QByteArray &photo)
    {
        if (account->isDisconnecting || !account->isConnected()
            || client->serverInfoManager()->accountFeatures().hasAvatarConversion())
            return;
        if (ownAvatar.update(revision, photo) && account->presenceSent)
            account->setStatusActual(loginStatus);
    }

    void fetchOwnPhoto()
    {
        // XEP-0398 servers inject the hash even into directed MUC presence.
        // An explicit empty photo would prevent that injection.
        if (client->serverInfoManager()->accountFeatures().hasAvatarConversion() || ownAvatar.hash())
            return;
        auto *task = new JT_VCard(client->rootTask());
        connect(task, &JT_VCard::finished, this, [this, task, revision = ownAvatar.revision()] {
            if (task->success())
                updateOwnPhoto(revision, task->vcard().photo());
        });
        task->get(jid.withResource({}));
        task->go(true);
    }

private:
    struct item_dialog2 {
        QWidget *widget;
        Jid      jid;
    };

    QList<item_dialog2 *> dialogList;

    bool compareJids(const Jid &j1, const Jid &j2, bool compareResource) const
    {
        return j1.compare(j2, compareResource);
    }

public:
    // implementation for QList<PsiAccount::xmlRingElem> PsiAccount::dumpRingbuf()
    QList<xmlRingElem> dumpRingbuf()
    {
        xmlRingElem        el;
        QList<xmlRingElem> ret;
        for (int i = 0; i < xmlRingbuf.count(); i++) {
            el = xmlRingbuf[(xmlRingbufWrite + i) % xmlRingbuf.count()];
            if (!el.xml.isEmpty()) {
                ret += el;
            }
        }
        return ret;
    }
    QWidget *findDialog(const QMetaObject &mo, const Jid &jid, bool compareResource) const
    {
        for (item_dialog2 *i : dialogList) {
            if (mo.cast(i->widget) && compareJids(i->jid, jid, compareResource)) {
                return i->widget;
            }
        }
        return nullptr;
    }

    void findDialogs(const QMetaObject &mo, const Jid &jid, bool compareResource, QList<void *> *list) const
    {
        for (item_dialog2 *i : dialogList) {
            if (mo.cast(i->widget) && compareJids(i->jid, jid, compareResource)) {
                list->append(i->widget);
            }
        }
    }

    void findDialogs(const QMetaObject &mo, QList<void *> *list) const
    {
        for (item_dialog2 *i : dialogList) {
            if (mo.cast(i->widget))
                list->append(i->widget);
        }
    }

    void dialogRegister(QWidget *w, const Jid &jid)
    {
        item_dialog2 *i;
        if (connect(w, &QWidget::destroyed, this, &Private::forceDialogUnregister, Qt::UniqueConnection)) {
            i         = new item_dialog2;
            i->widget = w;
            dialogList.append(i);
            // qDebug("registerd: %s for jid=%s", qPrintable(w->objectName()), qPrintable(jid.full()));
        } else {
            auto it = std::ranges::find_if(dialogList, [w](auto const &v) { return v->widget == w; });
            if (it == dialogList.end()) {
                qWarning("dialog registration inconsistency: %s jid=%s", qPrintable(w->objectName()),
                         qPrintable(jid.full()));
                return;
            }
            i = *it;
            // qDebug("jid updated: %s for jid=%s", qPrintable(w->objectName()), qPrintable(jid.full()));
        }
        i->jid = jid;
    }

    void dialogUnregister(QWidget *w)
    {
        for (item_dialog2 *i : std::as_const(dialogList)) {
            if (i->widget == w) {
                disconnect(w, &QWidget::destroyed, this, &Private::forceDialogUnregister);
                dialogList.removeAll(i);
                delete i;
                return;
            }
        }
    }

    void deleteDialogList()
    {
        while (!dialogList.isEmpty()) {
            item_dialog2 *i = dialogList.takeFirst();

            delete i->widget;
            delete i;
        }
    }

private slots:
    void forceDialogUnregister(QObject *obj) { dialogUnregister(static_cast<QWidget *>(obj)); }

public slots:
    void doModify()
    {
        if (account->isServerless()) {
            psi->doOptions();
            if (auto *options = qobject_cast<OptionsDlg *>(psi->dialogFind("OptionsDlg")))
                options->openTab(QStringLiteral("accounts/accounts-serverless"));
            return;
        }
        AccountModifyDlg *w = account->findDialog<AccountModifyDlg *>();
        if (!w) {
            w = new AccountModifyDlg(account, nullptr);
            w->show();
        }

        bringToFront(w);
    }

    void incoming_call()
    {
        AvCall          *sess = avCallManager->takeIncoming();
        AvCallEvent::Ptr ae(new AvCallEvent(sess->jid().full(), sess, account));
        ae->setTimeStamp(QDateTime::currentDateTime());

        // A JMI retract or a carbon from another answering resource can arrive
        // before the event is opened. Remove the stale event after the signal
        // stack unwinds; dequeuing synchronously would destroy the AvCall while
        // it is emitting cancelled().
        const auto weakEvent = ae.toWeakRef();
        connect(sess, &AvCall::cancelled, account, [account = account, weakEvent] {
            QTimer::singleShot(0, account, [account, weakEvent] {
                if (const auto event = weakEvent.toStrongRef())
                    account->eventQueue()->dequeue(event);
            });
        });

        account->handleEvent(ae, IncomingStanza);
    }

public:
    void setAutoAway(AutoAway autoAway)
    {
        if (!account->isAvailable())
            return;
        bool   withPriority = false;
        Status status       = autoAwayStatus(autoAway, withPriority);
        if (status.type() != loginStatus.type() || status.status() != loginStatus.status()) {
            account->setStatusDirect(status, withPriority);
        }
    }

    void setManualStatus(Status status) { lastManualStatus_ = status; }

    const Status &lastManualStatus() const { return lastManualStatus_; }

    void updateAvCallSettings(const UserAccount &acc)
    {
        QString stunHost = acc.stunHost.section(":", 0, 0);
        int     stunPort = acc.stunHost.section(":", 1, 1).toInt();
        if (!stunPort) {
            stunPort = 3478; // STUN default port
        }
        avCallManager->setStunBindService(stunHost, stunPort);
        avCallManager->setStunRelayUdpService(stunHost, stunPort, acc.stunUser, acc.stunPass);
        avCallManager->setStunRelayTcpService(stunHost, stunPort, convert_proxy(acc, jid), acc.stunUser, acc.stunPass);
        avCallManager->setAllowIpExposure(!acc.onlyMyTurn);
    }

private:
    Status lastManualStatus_;

    XMPP::Status autoAwayStatus(AutoAway autoAway, bool &withPriority)
    {
        withPriority = loginWithPriority;
        if (!lastManualStatus().isAway() && !lastManualStatus().isInvisible()) {
            int priority;
            if (autoAway == AutoAway_Away
                && PsiOptions::instance()->getOption("options.status.auto-away.force-priority").toBool()) {
                priority     = PsiOptions::instance()->getOption("options.status.auto-away.priority").toInt();
                withPriority = true;
            } else if (autoAway == AutoAway_XA
                       && PsiOptions::instance()->getOption("options.status.auto-away.force-xa-priority").toBool()) {
                priority     = PsiOptions::instance()->getOption("options.status.auto-away.xa-priority").toInt();
                withPriority = true;
            } else {
                priority = acc.priority;
                if (autoAway == AutoAway_Away || autoAway == AutoAway_XA) {
                    // We reach here when function was called for auto-status (not recover after it)
                    // and priority for this auto-status was not set, so we force:
                    withPriority = false;
                }
            }

            switch (autoAway) {
            case AutoAway_Away:
                return Status(XMPP::Status::Away,
                              PsiOptions::instance()->getOption("options.status.auto-away.message").toString(),
                              priority);
            case AutoAway_XA:
                return Status(XMPP::Status::XA,
                              PsiOptions::instance()->getOption("options.status.auto-away.message").toString(),
                              priority);
            case AutoAway_Offline:
                return Status(Status::Offline, loginStatus.status(), priority);
            default:;
            }
        }
        return lastManualStatus();
    }

public slots:
    void startReconnect()
    {
        reconnectData_++;
        Q_ASSERT(::reconnectData().count());
        reconnectData_     = qMax(0, qMin(reconnectData_, ::reconnectData().count() - 1));
        ReconnectData data = ::reconnectData().at(reconnectData_);

        int delay = data.delay * 1000;
        reconnectTimeoutTimer_->stop();
        reconnectTimeoutTimer_->setInterval(data.timeout * 1000);
        account->doReconnect = true;

        reconnectScheduledAt_ = QDateTime::currentDateTime();
        reconnectScheduledAt_ = reconnectScheduledAt_.addSecs(data.delay);
        reconnectDelayTimer_->start(delay);
        account->stateChanged();
    }

    void startReconnectTimeout()
    {
        reconnectScheduledAt_ = QDateTime();
        account->doReconnect  = false;
        reconnectDelayTimer_->stop();
        // A timeout must never tear down a newer stream.
        QObject::disconnect(reconnectTimeoutConnection_);
        const AccountConnectionGuard<ClientStream> guard(stream.data(), connectionGeneration);
        reconnectTimeoutConnection_ = connect(reconnectTimeoutTimer_, &QTimer::timeout, this,
                                              guard.callback(this, &Private::reconnectTimerTimeout));
        reconnectTimeoutTimer_->start();
    }

    void stopReconnect()
    {
        reconnectScheduledAt_ = QDateTime();
        reconnectData_        = -1;
        account->doReconnect  = false;
        reconnectDelayTimer_->stop();
        reconnectTimeoutTimer_->stop();
    }

private slots:
    void reconnectTimerTimeout()
    {
        reconnectScheduledAt_ = QDateTime();
        account->v_isActive   = true;
        account->cs_error(RECONNECT_TIMEOUT_ERROR);
    }

public:
    QDateTime               reconnectScheduledAt_;
    QTimer                 *reconnectDelayTimer_   = nullptr;
    QTimer                 *reconnectTimeoutTimer_ = nullptr;
    QMetaObject::Connection reconnectTimeoutConnection_;
    int                     reconnectData_         = -1;
    bool                    reconnectInfrequently_ = false;
};

PsiAccount *PsiAccount::create(const UserAccount &acc, PsiContactList *parent, TabManager *tabManager)
{
    PsiAccount *account = new PsiAccount(acc, parent, tabManager);

    account->init();
    return account;
}

void PsiAccount::init() { }

static bool migrateLocalBookmarks(ContactSettings *settings, const UserAccount &acc)
{
    QHash<QString, QString> local;
    QSet<QString> ignored;
    bool valid = true;
    for (const auto &entry : acc.localMucBookmarks) {
        const Jid jid(entry);
        if (!jid.isValid() || jid.bare().isEmpty()) {
            valid = false;
            continue;
        }
        if (!local.contains(jid.bare()) || local.value(jid.bare()).isEmpty())
            local.insert(jid.bare(), jid.resource());
    }
    for (const auto &entry : acc.ignoreMucBookmarks) {
        const Jid jid(entry);
        if (!jid.isValid() || jid.bare().isEmpty() || !jid.resource().isEmpty() || jid.bare() != entry) {
            valid = false;
            continue;
        }
        ignored.insert(entry);
    }
    // Keep malformed source data in XML, even if the valid rows committed.
    return settings->migrateBookmarks(local, ignored) && valid;
}

PsiAccount::PsiAccount(const UserAccount &acc, PsiContactList *parent, TabManager *tabManager) : QObject(parent)
{
    d = new Private(this);
    QPointer<Private> boom(d);
    d->contactList             = parent;
    d->tabManager              = tabManager;
    d->psi                     = parent->psi();
    d->blockTransportPopupList = new BlockTransportPopupList();

    v_isActive      = false;
    isDisconnecting = false;
    notifyOnlineOk  = false;
    doReconnect     = false;
    presenceSent    = false;

    d->loginStatus = Status(Status::Offline);
    d->setManualStatus(Status(Status::Offline, "", 0));

    d->eventQueue = new EventQueue(this);
    connect(d->eventQueue, &EventQueue::queueChanged, this, &PsiAccount::queueChanged);
    connect(d->eventQueue, &EventQueue::queueChanged, d, &Private::queueChanged);
    connect(d->eventQueue, &EventQueue::eventFromXml, this, &PsiAccount::eventFromXml);
    d->self = UserListItem(true);
    d->self.setSubscription(Subscription::Both);

    // we need to copy groupState, because later initialization will depend on that
    d->acc.groupState = acc.groupState;
    d->acc.type       = acc.type;

    // create XMPP::Client
    d->client = new Client;

    d->contactSettings = new ContactSettings(pathToProfile(activeProfile, ApplicationInfo::DataLocation), acc.id, this);
    d->bookmarksMigrated = migrateLocalBookmarks(d->contactSettings, acc);
    d->contactOptionsMigrated = d->contactSettings->migrateAccount(
        acc.encryptionMethods, acc.alwaysVisibleContacts, acc.mucHistoryRooms, acc.pgpEnabledChats, acc.pgpDisabledChats);
    d->encryptionController
        = new PsiEncryptionController(this, d->client,
                                      pathToProfile(activeProfile, ApplicationInfo::DataLocation), acc.id, this);
    connect(d->encryptionController, &PsiEncryptionController::encryptionError, this,
            [this](const Jid &peer, const QString &message) {
                // Account diagnostics also reach Security settings. An absent
                // peer never identifies a conversation, even with one chat open.
                if (peer.isEmpty()) {
                    qWarning().noquote() << "Account encryption warning:" << message;
                    return;
                }
                if (auto *chat = findChatDialogEx(peer))
                    chat->appendSysMsg(QStringLiteral("[Encryption] ") + message);
            });
    connect(d->client->encryptionManager(), &EncryptionManager::selfMessageDelivered, this,
            [this](const Jid &from, const QString &id, const QString &origin) {
                if (d->selfChatEcho.matches(from, {}, id)) {
                    d->noteSelfChatDelivery(from, id, SelfChatEcho::Event::Received);
                    return;
                }
                const auto key = SelfChatEcho::siblingKey(from, origin, id);
                if (d->selfChatEcho.seen(key))
                    d->projectDelivery(from, d->selfChatEcho.takeDelivery(key));
                else
                    d->selfChatEcho.noteEnvelope(key);
            });
    // Psi handles incoming encrypted stanzas. Historical MUC deliveries
    // may lack a real sender JID; restore cached plaintext before checking
    // the prerequisites for actual cryptographic decryption.
    d->client->setIncomingEncryptedStanzaHandler([this](const QDomElement &stanza, const QString &methodId,
                                                        const EncryptionContext         &context,
                                                        Client::EncryptionSessionPurpose purpose) -> EncryptionJob * {
        const Jid from(stanza.attribute(QStringLiteral("from")));
        const Jid to(stanza.attribute(QStringLiteral("to")));
        const Jid peer
            = purpose == Client::EncryptionSessionPurpose::Carbon && from.bare() == d->client->jid().bare() ? to : from;
        if (!peer.isValid())
            return nullptr;
        const bool groupchat = purpose == Client::EncryptionSessionPurpose::Groupchat;
        // A received carbon has the same sender route as a direct delivery.
        // A sent carbon still has our own original sender address.
        auto operation = context;
        if ((purpose == Client::EncryptionSessionPurpose::Message || purpose == Client::EncryptionSessionPurpose::Carbon)
            && from == peer && stanza.attribute(QStringLiteral("type")) == QStringLiteral("chat")
            && !d->encryptionController->prepareMessageRoute(methodId, from, operation).isValid()) {
            auto *job = new EncryptionJob(d->client);
            job->fail(EncryptionJob::Error::AuthenticationFailed, tr("No verified real JID for this room participant."));
            return job;
        }
        const bool replay = groupchat && context.isArchiveReplay();
        const auto decrypt = [this, stanza, methodId, peer, context = operation, groupchat, replay]() -> EncryptionJob * {
            if (!replay) {
                if (auto *session = encryptionSession(methodId, peer, groupchat))
                    return session->decrypt(stanza, context);
            }

            // Historical senders need not still occupy the room. Use an
            // operation-scoped session without creating a provisional contact.
            if (!replay && (groupchat || peer.node().isEmpty() || d->groupchats.contains(peer.bare())))
                return nullptr;
            auto *registry = d->client->encryptionManager();
            if (!registry)
                return nullptr;
            const auto *method = registry->method(methodId);
            if (replay && method && method->groupchatRequirements().testFlag(EncryptionMethod::NonAnonymous)) {
                const Jid sender(context.options.value(QStringLiteral("mucRealSender")).toString());
                if (!sender.isValid() || sender.node().isEmpty() || !sender.resource().isEmpty()) {
                    auto *job = new EncryptionJob(registry);
                    job->fail(EncryptionJob::Error::AuthenticationFailed,
                              tr("No authenticated real JID for historical MUC sender %1").arg(peer.full()));
                    return job;
                }
            }
            EncryptionContext base;
            base.recipients = { replay ? Jid(peer.bare()) : peer };
            auto *session = registry->startSession(methodId, EncryptionMethod::XmppStanza, base);
            if (!session)
                return nullptr;
            auto *job = session->decrypt(stanza, context);
            connect(job, &QObject::destroyed, session, &EncryptedSession::close);
            if (job->isFinished())
                session->close();
            else
                connect(job, &EncryptionJob::finished, session, &EncryptedSession::close);
            return job;
        };
        if (!replay || !edb() || !(edb()->features() & EDB::ArchiveCache)) {
            auto *job = decrypt();
            d->encryptionController->observeDecryption(methodId, job);
            return job;
        }

        Message envelope;
        if (!envelope.fromStanza(Stanza::fromXml(stanza)))
            return decrypt();
        const Jid room(peer.bare());
        const auto uid = envelope.stanzaId(room).id;
        if (uid.isEmpty() || !envelope.timeStamp().isValid())
            return decrypt();

        // The same room-assigned ID is used by the MAM archive and join
        // history. Consult the authenticated local projection before touching
        // the ratchet. The job's lifetime also cancels the database callback.
        auto *result = new EncryptionJob(d->client->encryptionManager());
        const HistoryArchive::Key key { id(), room.bare(), room.bare(), true };
        edb()->requestArchivedEvent(key, uid, envelope.timeStamp(), result,
            [this, result, envelope, stanza, methodId, peer, room, uid, decrypt](EDBItemPtr item, bool ok) {
                if (!ok) {
                    result->fail(EncryptionJob::Error::StorageError, tr("Could not read cached room message"));
                    return;
                }
                if (item && item->event() && item->event()->type() == PsiEvent::Message) {
                    auto cached = item->event().staticCast<MessageEvent>()->message().displayMessage();
                    if (cached.wasEncrypted() && cached.decryptionFailure() == Message::DecryptionFailure::None
                        && cached.from().compare(peer)
                        && cached.stanzaId(room).id == uid && cached.id() == envelope.id()
                        && d->client->hasStream()) {
                        cached.setTo(envelope.to());
                        auto plaintext = cached.toStanza(&d->client->stream()).element();
                        plaintext.setAttribute(QStringLiteral("from"), peer.full());
                        plaintext.setAttribute(QStringLiteral("to"), envelope.to().full());
                        plaintext.setAttribute(QStringLiteral("id"), envelope.id());
                        // Preserve the server's historical timestamp and EME
                        // marker, not any synthesized timestamp on the SQL row.
                        for (const auto &name : { QStringLiteral("delay"), QStringLiteral("encryption"),
                                                  QStringLiteral("stanza-id") }) {
                            for (auto child = plaintext.firstChildElement(name); !child.isNull();
                                 child = plaintext.firstChildElement(name))
                                plaintext.removeChild(child);
                            for (auto child = stanza.firstChildElement(name); !child.isNull();
                                 child = child.nextSiblingElement(name))
                                plaintext.appendChild(plaintext.ownerDocument().importNode(child, true));
                        }
                        EncryptionMetadata metadata;
                        metadata.methodId = methodId;
                        metadata.protocolOnly = item->protocolOnly();
                        metadata.details.insert(QStringLiteral("archiveReplay"), true);
                        result->complete(plaintext, metadata);
                        return;
                    }
                }
                auto *job = decrypt();
                if (!job) {
                    result->fail(EncryptionJob::Error::NoSession, tr("Cannot create a room history decryption session"));
                    return;
                }
                const auto finish = [job, result] {
                    if (job->success())
                        result->complete(job->stanza(), job->metadata());
                    else
                        result->fail(job->error(), job->errorString(), job->metadata());
                    job->deleteLater();
                };
                if (job->isFinished())
                    finish();
                else {
                    connect(result, &QObject::destroyed, job, &QObject::deleteLater);
                    connect(job, &EncryptionJob::finished, result, finish);
                }
            });
        return result;
    });

    connect(d->client, &Client::disconnected, this, [this]() {
        if (d->selfContact)
            d->selfContact->closeEncryptionSessions();
        for (auto *contact : std::as_const(d->contacts))
            contact->closeEncryptionSessions();
        for (auto *occupant : std::as_const(d->gcbank))
            occupant->closeEncryptionSessions();
    });
    // Plugins may register additional encryption methods through the Psi plugin API.
#ifdef PSI_PLUGINS
    PluginManager::instance()->addAccount(this, d->client);
#endif
    d->client->bobManager()->setCache(new BoBFileCache(acc.id, this)); // xep-0231

    DiscoItem::Identity identity;
    identity.category = "client";
    identity.type     = "pc";
    identity.name     = ApplicationInfo::name();
    d->client->setIdentity(identity);
    updateFeatures();

    // another hack. We rather should have PsiMedia single instance as a member of PsiCon
    connect(MediaDeviceWatcher::instance(), &MediaDeviceWatcher::capabilitiesChanged, this,
            &PsiAccount::updateFeatures);

#ifdef FILETRANSFER
    d->client->setFileTransferEnabled(true);
#else
    d->client->setFileTransferEnabled(false);
#endif

    // connect(d->client, SIGNAL(connected()), SLOT(client_connected()));
    // connect(d->client, SIGNAL(handshaken()), SLOT(client_handshaken()));
    // connect(d->client, SIGNAL(error(const StreamError &)), SLOT(client_error(const StreamError &)));
    // connect(d->client, SIGNAL(sslCertReady(const QSSLCert &)), SLOT(client_sslCertReady(const QSSLCert &)));
    // connect(d->client, SIGNAL(closeFinished()), SLOT(client_closeFinished()));
    // connect(d->client, SIGNAL(authFinished(bool, int, const QString &)), SLOT(client_authFinished(bool, int, const
    // QString &)));
    connect(d->client, &Client::rosterRequestFinished, this, &PsiAccount::client_rosterRequestFinished);
    connect(d->client, &Client::rosterItemAdded, this, &PsiAccount::client_rosterItemAdded);
    connect(d->client, &Client::rosterItemAdded, this, &PsiAccount::client_rosterItemUpdated);
    connect(d->client, &Client::rosterItemUpdated, this, &PsiAccount::client_rosterItemUpdated);
    connect(d->client, &Client::rosterItemRemoved, this, &PsiAccount::client_rosterItemRemoved);
    connect(d->client, &Client::resourceAvailable, this, &PsiAccount::client_resourceAvailable);
    connect(d->client, &Client::resourceUnavailable, this, &PsiAccount::client_resourceUnavailable);
    connect(d->client, &Client::presenceError, this, &PsiAccount::client_presenceError);
    connect(d->client, &Client::messageReceived, this, &PsiAccount::client_messageReceived);
    connect(d->client, &Client::subscription, this, &PsiAccount::client_subscription);
    connect(d->client, &Client::debugText, this, &PsiAccount::client_debugText);
    connect(d->client, &Client::groupChatJoined, this, &PsiAccount::client_groupChatJoined);
    connect(d->client, &Client::groupChatLeft, this, &PsiAccount::client_groupChatLeft);
    connect(d->client, &Client::groupChatPresence, this, &PsiAccount::client_groupChatPresence);
    connect(d->client, &Client::groupChatError, this, &PsiAccount::client_groupChatError);
    connect(d->client, &Client::beginImportRoster, this, &PsiAccount::beginBulkContactUpdate);
    connect(d->client, &Client::endImportRoster, this, &PsiAccount::endBulkContactUpdate);
    connect(d->client, &Client::xmlIncoming, d, &Private::client_xmlIncoming);
    connect(d->client, &Client::xmlOutgoing, d, &Private::client_xmlOutgoing);
    connect(d->client, &Client::stanzaElementOutgoing, d, &Private::client_stanzaElementOutgoing);

    // Privacy manager
    d->privacyManager = new PsiPrivacyManager(d->account, d->client->rootTask());

    // Caps manager
    d->client->capsManager()->setEnabled(
        PsiOptions::instance()->getOption("options.service-discovery.enable-entity-capabilities").toBool());

    bool ok;
    int  ftPort
        = PsiOptions::instance()->getOption(QString::fromLatin1("options.p2p.bytestreams.listen-port")).toInt(&ok);
    if (ok && ftPort > 0 && ftPort < 65536) {
        d->client->jingleICEManager()->setBasePort(quint16(ftPort));
    }

    // Roster item exchange task
    d->rosterItemExchangeTask = new RosterItemExchangeTask(d->client->rootTask());
    connect(d->rosterItemExchangeTask, &RosterItemExchangeTask::rosterItemExchange, this,
            &PsiAccount::actionRecvRosterExchange);

    // Initialize server info stuff
    connect(d->client->serverInfoManager(), &ServerInfoManager::featuresChanged, this,
            &PsiAccount::serverFeaturesChanged);
    connect(d->client->serverInfoManager(), &ServerInfoManager::accountDiscoveryFinished, this, [this]() {
        if (isDisconnecting || !isConnected())
            return;
        d->fetchOwnPhoto();
        if (d->encryptionController)
            d->encryptionController->accountDiscovered();
    });

    d->client->setNetworkAccessManager(d->psi->networkAccessManager());

    // Apply retractions before replacements from the same notification.
    connect(d->client->pubSubManager(), &PubSubManager::eventReceived, this,
            [this](const Jid &service, const PubSubEvent &event) {
                if (event.node() == QLatin1String("http://jabber.org/protocol/nick")) {
                    // XEP-0163 notifications originate from the owner's bare JID.
                    if (!service.isValid() || !service.resource().isEmpty())
                        return;
                    if (!service.compare(jid(), false)) {
                        auto *contact = d->userList.find(service);
                        if (contact && contact->applyNickname(event))
                            cpUpdate(*contact);
                        return;
                    }
                }
                if (event.type() != PubSubEvent::Type::Items)
                    return;
                if (!event.retractions().isEmpty()) {
                    if (event.node() == QLatin1String("http://jabber.org/protocol/nick")) {
                        if (event.items().isEmpty() && service.compare(jid(), false))
                            ownNickEvent({}, VCardPublication::NickSource::Pep);
                    } else {
                        itemRetracted(service, event.node());
                    }
                }
                for (const auto &item : event.items()) {
                    if (!item.payload().isNull())
                        itemPublished(service, event.node(), item);
                }
            });
    d->pepAvailable = false;
    d->displayedSync = new PsiDisplayedSync(*this);
    connect(d->displayedSync, &PsiDisplayedSync::unreadQueueChanged, this, [this](const Jid &chat) {
        for (auto *contact : findRelevant(chat))
            cpUpdate(*contact);
        updateReadNext(chat);
    });

#ifdef WHITEBOARDING
    // Whiteboards are Jingle SXE sessions (XEP-0284)
    d->wbManager = new WbManager(d->client, this);
    connect(d->wbManager, &WbManager::wbRequest, this, &PsiAccount::wbRequest);
#endif

    // Avatars
    d->avatarFactory = new AvatarFactory(this);
    d->self.setAvatarFactory(avatarFactory());
    connect(d->avatarFactory, &AvatarFactory::avatarPublishFailed, this, [this](const QString &reason) {
        if (isAvailable())
            QMessageBox::warning(nullptr, tr("Avatar"),
                                 tr("Unable to update the avatar for %1.\n%2").arg(jid().bare(), reason));
    }, Qt::QueuedConnection);

    connect(VCardFactory::instance(), &VCardFactory::legacyPhotoPublished, this,
            [this](PsiAccount *owner, const QByteArray &photo) {
                if (owner == this)
                    d->updateOwnPhoto(d->ownAvatar.revision(), photo);
            });

    // Bookmarks
    d->bookmarkManager = new BookmarkManager(this);
    connect(d->bookmarkManager, &BookmarkManager::availabilityChanged, this, &PsiAccount::bookmarksAvailabilityChanged);
    connect(d->bookmarkManager, &BookmarkManager::syncError, this, [this](const QString &message) {
        psi()->popupManager()->doPopup(this, jid(), IconsetFactory::iconPtr("status/error"),
                                       tr("Bookmark synchronization failed"), QPixmap(), nullptr, message, false,
                                       PopupManager::AlertCustom);
    });
#ifdef GROUPCHAT
    connect(d->bookmarkManager, &BookmarkManager::remoteConferenceChanged, this,
            [this](const Jid &room, bool autoJoin, bool removed) {
                scheduleBookmarkAutoJoin(this, room, autoJoin, removed,
                    [this] { return d->bookmarkManager->conferences(); },
                    [this](const ConferenceBookmark &bookmark) {
                        if (isAvailable() && d->bookmarkManager->isAvailable()
                            && PsiOptions::instance()->getOption("options.muc.bookmarks.auto-join").toBool())
                            autoJoinBookmark(bookmark);
                    });
            });
#endif

#ifdef USE_PEP
    // Tune Controller
    connect(d->psi->tuneManager(), &TuneControllerManager::stopped, this, &PsiAccount::tuneStopped);
    connect(d->psi->tuneManager(), &TuneControllerManager::playing, this, &PsiAccount::tunePlaying);
#endif

    // HttpAuth
    d->httpAuthManager = new HttpAuthManager(d->client->rootTask());
    connect(d->httpAuthManager, &HttpAuthManager::confirmationRequest, this, &PsiAccount::incomingHttpAuthRequest);

    // Initialize Adhoc Commands server
    d->ahcManager = new AHCServerManager(this);
    setRCEnabled(PsiOptions::instance()->getOption("options.external-control.adhoc-remote-control.enable").toBool());

    // Idle server
    if (PsiOptions::instance()->getOption("options.service-discovery.last-activity").toBool()) {
        new IdleServer(this, d->client->rootTask());
    }

    d->fileSharingDeviceOpener = new FileSharingDeviceOpener(this);

    d->selfContact = new PsiContact(d->self, this, true);

    // Seed Iris as well as the UI. An incremental result does not re-emit unchanged contacts.
#ifdef IRIS_CLIENT_ROSTER_VERSIONING
    if (acc.type == UserAccount::Type::Xmpp && acc.rosterVersionJid == Jid(acc.jid).bare())
        d->client->restoreRoster(Jid(acc.jid), acc.roster, acc.rosterVersion);
#endif
    // restore cached roster
    for (const auto &it : std::as_const(acc.roster))
        client_rosterItemUpdated(it);

    // restore pgp key bindings
    setKnownPgpKeys(acc.pgpKnownKeys);

    setUserAccount(acc);
#ifdef PSI_FAST_KEYCHAIN
    connect(parent, &PsiContactList::accountRemoved, this, [this](PsiAccount *removed) {
        if (removed == this)
            forgetFastToken();
    });
#endif
    XmlConsole::startAccountLogging(this);
    connect(ProxyManager::instance(), &ProxyManager::proxyRemoved, d, &Private::pm_proxyRemoved);

    connect(d->psi, &PsiCon::emitOptionsUpdate, this, &PsiAccount::optionsUpdate);

    d->setEnabled(enabled());

    // Listen to the capabilities manager
    connect(d->client->capsManager(), &CapsManager::capsChanged, this, &PsiAccount::capsChanged);

    // printf("PsiAccount: [%s] loaded\n", name().latin1());

    if (enabled() && XmlConsole::openOnLogin(this->id())) {
        this->showXmlConsole();
        d->xmlConsole->enable();
    }

    // TIP OF THE DAY: You cannot change content of caps extension.
    // You have to rename it. If you just change what's inside, some people
    // will cache one set of features and some people will cache other set.
    // And this of course is a Bad Thing.

    // Voice Calling
#ifdef HAVE_JINGLE
    d->voiceCaller = new JingleVoiceCaller(this);
#endif
    if (d->voiceCaller) {
        connect(d->voiceCaller, &VoiceCaller::incoming, this, &PsiAccount::incomingVoiceCall);
    }

#ifdef FILETRANSFER
    reconfigureFTManager();
    connect(d->client->fileTransferManager(), &FileTransferManager::incomingReady, this,
            &PsiAccount::client_incomingFileTransfer);
    connect(d->client->jingleManager(), &Jingle::Manager::incomingSession, this, &PsiAccount::client_incomingJingle);
#endif
#ifdef GOOGLE_FT
    d->googleFTManager = new GoogleFTManager(client());
    d->client->addExtension("share-v1", Features(QString("http://www.google.com/xmpp/protocol/share/v1")));
    connect(d->googleFTManager, &GoogleFTManager::incomingFileTransfer, this, &PsiAccount::incomingGoogleFileTransfer);
#endif

    d->avCallManager = new AvCallManager(this);
    connect(d->avCallManager, &AvCallManager::incomingReady, d, &Private::incoming_call);
#ifdef WHITEBOARDING
    // A call may carry a whiteboard; CallDlg answers it.
    d->avCallManager->setCompanionApplications({ Jingle::SXE::NS_SVG_WHITEBOARD });
#endif
    d->updateAvCallSettings(acc);

    // load event queue from disk
    QTimer::singleShot(0, d, SLOT(loadQueue()));

    d->contactList->link(this);
}

PsiAccount::~PsiAccount()
{
    logout(true, loggedOutStatus());

    setRCEnabled(false);

    emit accountDestroyed();
    // nuke all related dialogs
    deleteAllDialogs();

    d->messageQueue.clear();

#ifdef FILETRANSFER
    d->psi->ftdlg()->killTransfers(this);
#endif

    delete d->fileSharingDeviceOpener;
    delete d->avCallManager;
    delete d->voiceCaller;
    delete d->ahcManager;
    delete d->privacyManager;
    // PsiEncryptionController unregisters Iris methods and owns the encryption
    // backend, so it must die while XMPP::Client is still alive.
    delete d->encryptionController;
    d->encryptionController = nullptr;
    delete d->client->serverInfoManager();
#ifdef WHITEBOARDING
    delete d->wbManager;
#endif
    delete d->bookmarkManager;
    cleanupStream(false);
    delete d->displayedSync;
    delete d->client;
    delete d->httpAuthManager;
    delete d->eventQueue;
    delete d->avatarFactory;

    delete d->blockTransportPopupList;

    qDeleteAll(d->userList);
    d->userList.clear();

    d->contactList->unlink(this);
    delete d;

    // printf("PsiAccount: [%s] unloaded\n", str.latin1());
}

void PsiAccount::cleanupStream(bool warnIfUnconfirmed)
{
    if (d->serverless) {
        d->serverless->disconnect(this);
        d->client->close(true);
        delete d->serverless.data();
        d->serverless = nullptr;
    }
    // Invalidate queued stream signals and pending credential lookups before
    // deleting anything: teardown may itself emit signals.
    ++d->connectionGeneration;
    delete d->health.data();
    d->displayedSync->endSession();
    d->reconnectDelayTimer_->stop();
    d->reconnectTimeoutTimer_->stop();
    d->reconnectScheduledAt_ = QDateTime();
    doReconnect              = false;

#ifdef IRIS_CLIENTSTREAM_UNACKNOWLEDGED_STANZAS
    // The server may have handled these even though we never received its ACK.
    // Do not replay them into a new session or present them as definitely lost.
    if (warnIfUnconfirmed && d->stream) {
        const auto peers = unconfirmedMessageRecipients(d->stream->unacknowledgedStanzas());
        if (!peers.isEmpty()) {
            QTimer::singleShot(0, this, [this, peers] {
                const auto text = tr("The connection was lost before the server confirmed all outgoing messages. "
                                     "Check delivery before sending them again.");
                bool missingChat = false;
                for (const auto &peer : peers) {
                    const Jid jid(peer);
                    if (auto *room = findDialog<GCMainDlg *>(jid))
                        room->appendSysMsg(text, true);
                    else if (auto *chat = findChatDialogEx(jid))
                        chat->appendSysMsg(text);
                    else
                        missingChat = true;
                }
                if (missingChat)
                    psi()->alertManager()->raiseMessageBox(AlertManager::ConnectionError, QMessageBox::Warning,
                                                           tr("Unconfirmed messages — %1").arg(name()), text);
            });
        }
    }
#else
    Q_UNUSED(warnIfUnconfirmed)
#endif

    delete d->stream;

    delete d->tls;
    d->tls        = nullptr;
    d->tlsHandler = nullptr;

    delete d->conn;
    d->conn = nullptr;

    d->usingSSL = false;

    d->localAddress = QHostAddress();
}

bool PsiAccount::enabled() const { return d->acc.opt_enabled; }

void PsiAccount::setEnabled(bool e)
{
    if (d->acc.opt_enabled == e)
        return;

    if (!e) {
        if (eventQueue()->count()) {
            QMessageBox::information(nullptr, tr("Error"),
                                     tr("Unable to disable the account, as it has pending events."));
            return;
        }
        if (isActive()) {
            if (QMessageBox::information(nullptr, tr("Disable Account"),
                                         tr("The account is currently active.\nDo you want to log out ?"),
                                         QMessageBox::Yes | QMessageBox::No)
                == QMessageBox::Yes) {
                logout(false, loggedOutStatus());
            } else {
                return;
            }
        }
        delete d->xmlConsole;
        d->xmlConsole = nullptr;
    }

    d->setEnabled(e);
}

bool PsiAccount::isActive() const { return v_isActive; }

bool PsiAccount::isConnected() const
{
    return isServerless() ? d->serverless && d->serverless->isOnline() : d->stream && d->stream->isAuthenticated();
}

bool PsiAccount::isServerless() const { return d->acc.type == UserAccount::Type::Serverless; }

/**
 * This function returns true when the account is connected to the server,
 * authenticated and is not currently trying to disconnect.
 */
bool PsiAccount::isAvailable() const
{
    return isConnected() && isActive() && loggedIn() && !isDisconnecting && !(d->health && d->health->interrupted());
}

const QString &PsiAccount::name() const { return d->acc.name; }

ContactSettings *PsiAccount::contactSettings() const { return d->contactSettings; }

const QString &PsiAccount::id() const { return d->acc.id; }

/**
 * TODO: FIXME: Has side-effects of updating toggle's status, clearing
 * the roster and keybindings.
 */
// FIXME: we should move all PsiAccount::userAccount() users to PsiAccount::accountOptions()
const UserAccount &PsiAccount::userAccount() const
{
    // save the roster and pgp key bindings
    d->acc.roster.clear();
    d->acc.rosterVersion.clear();
#ifdef IRIS_CLIENT_ROSTER_VERSIONING
    const Jid owner(d->acc.jid);
    d->acc.rosterVersionJid = owner.bare();
    d->acc.rosterVersion = d->client->rosterVersion(owner);
    // Persist the server snapshot with its version. UI entries can include
    // local edits or temporary rooms that the server has never returned.
    if (!d->acc.rosterVersion.isEmpty()) {
        for (const auto &item : d->client->roster())
            d->acc.roster.append(item);
    }
#endif
    d->acc.pgpKnownKeys.clear();
    for (UserListItem *u : std::as_const(d->userList)) {
        // Joined rooms are visible in the roster but lose their conference flag on disk.
        if (d->acc.rosterVersion.isEmpty() && u->inList() && !u->isConference())
            d->acc.roster += *u;

        if (!u->publicKeyID().isEmpty())
            d->acc.pgpKnownKeys.set(u->jid().full(), u->publicKeyID());
    }

    return d->acc;
}

UserAccount PsiAccount::accountOptions() const { return d->acc; }

UserList *PsiAccount::userList() const { return &d->userList; }

Client *PsiAccount::client() const { return d->client; }

PsiEncryptionController *PsiAccount::encryptionController() const { return d->encryptionController; }

PsiDisplayedSync *PsiAccount::displayedSync() const { return d->displayedSync; }

EncryptedSession *PsiAccount::encryptionSession(const QString &methodId, const Jid &peer, bool groupchat)
{
    if (!peer.isValid() || methodId.isEmpty())
        return nullptr;
    auto *registry = d->client->encryptionManager();
    if (!registry)
        return nullptr;

    if (groupchat) {
        // A MUC participant is identified by the live occupant JID, not by
        // the bare room or an inferred real JID.
        auto *occupant = peer.resource().isEmpty() ? nullptr : findGCContact(peer);
        return occupant ? occupant->encryptionSession(registry, methodId, Client::EncryptionSessionPurpose::Groupchat)
                        : nullptr;
    }
    if (auto *occupant = findGCContact(peer))
        return occupant->encryptionSession(registry, methodId, Client::EncryptionSessionPurpose::Message);

    if (auto *item = findFirstRelevant(peer)) {
        auto *contact = item->isSelf() ? d->selfContact : d->findContact(item->jid());
        if (!contact) {
            d->updateEntry(*item);
            contact = d->findContact(item->jid());
        }
        return contact ? contact->encryptionSession(methodId, peer, registry) : nullptr;
    }

    // A non-roster chat owns its encryption session while the window is open.
    // Check the selected peer so an unrelated resource cannot borrow it.
    if (auto *chat = findChatDialogEx(peer)) {
        if (chat->encryptionMethodId() == methodId) {
            auto *session = chat->encryptionSession();
            if (session && !session->isClosing() && session->context().recipients.size() == 1) {
                const Jid selected = session->context().recipients.constFirst();
                if (selected == peer || (selected.resource().isEmpty() && selected.bare() == peer.bare()))
                    return session;
            }
        }
    }
    return nullptr;
}

EventQueue *PsiAccount::eventQueue() const { return d->eventQueue; }

void PsiAccount::clearEventQueue()
{
    const auto affected = d->eventQueue->clear();
    for (const auto &address : affected) {
        const Jid peer(address);
        if (auto *item = find(peer))
            cpUpdate(*item);
    }
}

void PsiAccount::clearContactEvents(const Jid &jid)
{
    // Match the same queue key as cpUpdate(), including the nick for room PMs.
    d->eventQueue->clear(jid, true);
    if (auto *item = find(jid))
        cpUpdate(*item);
    updateReadNext(jid);
}

void PsiAccount::forgetLocallyDeletedEvents(const QString &peer, const QStringList &incomingIds,
                                            const QStringList &outgoingIds)
{
    const auto events = d->eventQueue->eventsFor(XMPP::Jid(peer), false);
    for (const auto &queued : events) {
        const auto event = queued.second;
        if (!event || event->type() != PsiEvent::Message)
            continue;
        const auto message = event.staticCast<MessageEvent>()->message().displayMessage();
        if (findGCContact(message.from()) || message.hasMUCUser())
            continue;
        const auto &ids = event->originLocal() ? outgoingIds : incomingIds;
        if (ids.contains(message.id()) || (!message.replaceId().isEmpty() && ids.contains(message.replaceId())))
            d->eventQueue->dequeue(event);
    }
}

EDB *PsiAccount::edb() const { return d->psi->edb(); }

PsiCon *PsiAccount::psi() const { return d->psi; }

AvatarFactory *PsiAccount::avatarFactory() const { return d->avatarFactory; }

VoiceCaller *PsiAccount::voiceCaller() const { return d->voiceCaller; }
#ifdef WHITEBOARDING
WbManager *PsiAccount::wbManager() const { return d->wbManager; }
#endif
PrivacyManager *PsiAccount::privacyManager() const { return d->privacyManager; }

bool PsiAccount::hasPgp() const { return !d->cur_pgpSecretKey.isEmpty(); }

QString PsiAccount::pgpKeyId() const { return d->cur_pgpSecretKey; }

QHostAddress *PsiAccount::localAddress() const
{
    QString s = d->localAddress.toString();
    if (s.isEmpty() || s == "0.0.0.0")
        return nullptr;
    return &d->localAddress;
}

void PsiAccount::setKnownPgpKeys(const VarList &list)
{
    for (const auto &kit : list) {
        const VarListItem &i = kit;
        UserListItem      *u = find(Jid(i.key()));
        if (u) {
            u->setPublicKeyID(i.data());
            cpUpdate(*u);
        }
    }
}

void PsiAccount::removeKnownPgpKey(const QString &jid)
{
    UserListItem *u = find(Jid(jid));
    if (u) {
        u->setPublicKeyID(QString());
        cpUpdate(*u);
    }
}

void PsiAccount::setUserAccount(const UserAccount &_acc)
{
    d->tlsTicket.reset();
    UserAccount acc          = _acc;
    const bool  restartLocal = isServerless() && d->serverless
        && (acc.serverlessInterface != d->acc.serverlessInterface || acc.serverlessPort != d->acc.serverlessPort);
    if (restartLocal && acc.opt_enabled && !isDisconnecting)
        d->serverlessRestartStatus = d->loginStatus;
    if (!acc.opt_enabled)
        d->serverlessRestartStatus.reset();
    if (isServerless())
        qCDebug(serverlessLifecycleLog) << "options" << "enabled" << enabled() << "->" << acc.opt_enabled
                                       << "service" << bool(d->serverless) << "disconnecting" << isDisconnecting
                                       << "interfaceRestart" << restartLocal
                                       << "pendingRestart" << d->serverlessRestartStatus.has_value();

    bool    renamed = false;
    QString oldfname;
    if (d->acc.name != acc.name) {
        renamed  = true;
        oldfname = d->pathToProfileEvents();
    }

#ifdef PSI_FAST_KEYCHAIN
    if (!d->acc.jid.isEmpty()
        && (d->acc.jid != acc.jid || d->acc.id != acc.id || d->acc.customAuth != acc.customAuth
            || d->acc.opt_sm != acc.opt_sm))
        forgetFastToken();
#endif
    d->acc = acc;
    // An account editor may have opened before migration. Its snapshot
    // must never overwrite a newer per-contact choice.
    if (d->bookmarksMigrated) {
        d->acc.localMucBookmarks.clear();
        d->acc.ignoreMucBookmarks.clear();
    }
    if (d->contactOptionsMigrated) {
        d->acc.encryptionMethods.clear();
        d->acc.alwaysVisibleContacts.clear();
        d->acc.mucHistoryRooms.clear();
        d->acc.pgpEnabledChats.clear();
        d->acc.pgpDisabledChats.clear();
    }
    d->setEnabled(enabled());

    // rename queue file?
    if (renamed) {
        QFileInfo oldfi(oldfname);
        QFileInfo newfi(d->pathToProfileEvents());
        if (oldfi.exists()) {
            QDir dir = oldfi.dir();
            dir.rename(oldfi.fileName(), newfi.fileName());
        }
    }

    if (d->health && loggedIn())
        d->health->enable(d->acc.opt_keepAlive);

    // d->cp->setName(d->acc.name);

    Jid j      = acc.jid;
    d->nextJid = j;
    if (!isActive()) {
        d->jid = j;
        d->self.setJid(j);
        profileUpdateEntry(d->self);
    }
    if (!d->nickFromVCard)
        setNick(isServerless() ? acc.serverlessName : j.node());
    if (d->serverless) {
        d->serverless->setDisplayName(acc.serverlessName);
        if (restartLocal || !acc.opt_enabled)
            logout(false, loggedOutStatus());
    }

    d->self.setPublicKeyID(d->acc.pgpSecretKey);
#ifdef HAVE_PGPUTIL
    if (PGPUtil::instance().pgpAvailable()) {
        bool updateStatus   = !PGPUtil::instance().equals(d->acc.pgpSecretKey, d->cur_pgpSecretKey) && loggedIn();
        d->cur_pgpSecretKey = d->acc.pgpSecretKey;
        emit pgpKeyChanged();
        if (updateStatus) {
            d->loginStatus.setXSigned("");
            setStatusDirect(d->loginStatus);
        }
    }
#endif

    if (d->avCallManager)
        d->updateAvCallSettings(d->acc);

    if (d->acc.opt_useProxyForUpload && !d->acc.proxyID.isEmpty()) {
        if (!d->httpUploadNAM)
            d->httpUploadNAM = new QNetworkAccessManager(this);
        auto proxy = convert_proxy(acc, d->jid);
        d->httpUploadNAM->setProxy(proxy);
        d->client->httpFileUploadManager()->setNetworkAccessManager(d->httpUploadNAM);
    } else {
        delete d->httpUploadNAM;
    }

    cpUpdate(d->self);
    emit updatedAccount();
}

void PsiAccount::updateClientVersionInfo()
{
    AccountClientIdentity::apply(*d->client, d->clientVersionInfo,
                                 { ApplicationInfo::name(), ApplicationInfo::version(), SystemInfo::instance()->osName(),
                                   SystemInfo::instance()->osVersion(), ApplicationInfo::capsNode() },
                                 { PsiOptions::instance()->getOption("options.client-info.share-version").toBool(),
                                   PsiOptions::instance()->getOption("options.client-info.share-os").toBool() });
}

void PsiAccount::deleteQueueFile()
{
    QFileInfo fi(d->pathToProfileEvents());
    if (fi.exists()) {
        QDir dir = fi.dir();
        dir.remove(fi.fileName());
    }
}

const Jid &PsiAccount::jid() const { return d->jid; }

QString PsiAccount::nameWithJid() const { return (name() + " (" + JIDUtil::toString(jid(), true) + ')'); }

void PsiAccount::updateFeatures()
{
    QStringList features = d->psi->xmppFatures();
    features << QStringLiteral("urn:xmpp:rtt:0");
    // TODO update features depending on account settings

    if (d->voiceCaller) {
        features << "http://www.google.com/xmpp/protocol/voice/v1"; // isn't obsoleted?
    }

#ifdef PSI_PLUGINS
    features << PluginManager::instance()->pluginFeatures();
#endif

#ifdef USE_PEP
    features << QLatin1String("http://jabber.org/protocol/mood") << QLatin1String("http://jabber.org/protocol/activity")
             << QLatin1String("http://jabber.org/protocol/tune") << QLatin1String("http://jabber.org/protocol/geoloc")
             << QLatin1String("urn:xmpp:avatar:data") << QLatin1String("urn:xmpp:avatar:metadata");
#endif
    if (AvCallManager::isSupported()) {
        features << QLatin1String("urn:xmpp:jingle:transports:ice-udp:1");
        features << QLatin1String("urn:xmpp:jingle:transports:ice:0");
        features << QLatin1String("urn:xmpp:jingle:apps:rtp:1");
        features << QLatin1String("urn:xmpp:jingle:apps:rtp:rtcp-fb:0");
        if (AvCallManager::isAudioSupported())
            features << QLatin1String("urn:xmpp:jingle:apps:rtp:audio");
        if (AvCallManager::isVideoSupported())
            features << QLatin1String("urn:xmpp:jingle:apps:rtp:video");
    }

    features << QLatin1String("jabber:x:conference"); // allow direct invites
    if (PsiOptions::instance()->getOption("options.ui.chat.legacy-formatting").toBool())
        features << QLatin1String("urn:xmpp:styling:0");
    features << QLatin1String("urn:xmpp:reply:0") << QStringLiteral("urn:xmpp:message-retract:1")
             << QStringLiteral("urn:xmpp:reactions:0") << QStringLiteral("urn:xmpp:sfs:0");
    if (!isServerless())
        features << PsiDisplayedSync::notificationFeature();

    // Iris owns capability hashing and re-announcement.
    d->client->setFeatures(Features(features));
}

void PsiAccount::autoLogin()
{
    if (enabled() && d->acc.opt_auto && !isActive())
        applyAutoStatus();
}

void PsiAccount::applyAutoStatus()
{
    if (!d->acc.autoStatusPreset.isEmpty()) {
        StatusPreset preset;
        preset.fromOptions(PsiOptions::instance(), d->acc.autoStatusPreset);
        if (!preset.name().isEmpty() && Status(preset.status()).isAvailable()) {
            const auto priority = preset.priority();
            setStatus(Status(preset.status(), preset.message(), priority.hasValue() ? priority.value() : 0),
                      priority.hasValue(), true, preset.presence);
            return;
        }
    }
    if (d->acc.opt_autoSameStatus && d->acc.lastStatus.isAvailable())
        setStatus(d->acc.lastStatus, d->acc.lastStatusWithPriority, true);
    else
        setStatus(makeStatus(XMPP::Status::Online, ""), false, true);
}

void PsiAccount::reconnectOnce()
{
    if (isActive()) {
        if (d->reconnectConnection) {
            return; // wa are already reconnecting
        }
        d->reconnectConnection = QObject::connect(this, &PsiAccount::disconnected, this, [this]() {
            QObject::disconnect(d->reconnectConnection);
            isDisconnecting = false;
            setStatus(d->lastManualStatus(), d->loginWithPriority, false);
        });
        logout(false, Status(Status::Offline, tr("Reconnecting"), 0));
    }
}

void PsiAccount::loginServerless()
{
    qCDebug(serverlessLifecycleLog) << "login requested" << "enabled" << enabled()
                                   << "disconnecting" << isDisconnecting << "service" << bool(d->serverless);
    if (!enabled() || isDisconnecting || d->serverless)
        return;
    clearCurrentConnectionError();
    v_isActive    = true;
    rosterDone    = false;
    presenceSent  = false;
    auto *service = new LinkLocalService(this);
    d->serverless = service;
    d->client->connectToStream(service, d->jid);
    connect(service, &LinkLocalService::identityChanged, this, [this, service](const Jid &identity) {
        if (d->serverless != service)
            return;
        d->jid = identity;
        d->self.setJid(identity);
        profileUpdateEntry(d->self);
        emit updatedAccount();
    });
    connect(service, &LinkLocalService::online, this, [this, service] {
        qCDebug(serverlessLifecycleLog) << "online signal" << "currentService" << (d->serverless == service)
                                       << "disconnecting" << isDisconnecting;
        if (d->serverless != service || isDisconnecting)
            return;
        rosterDone = true;
        setNick(d->acc.serverlessName);
        setStatusActual(d->loginStatus);
    });
    connect(service, &LinkLocalService::error, this, [this, service](int) {
        if (d->serverless != service)
            return;
        d->currentConnectionError = service->errorText();
        qCDebug(serverlessLifecycleLog) << "service error" << d->currentConnectionError;
        emit connectionError(d->currentConnectionError);
    });
    connect(service, &LinkLocalService::peerError, this, [this](const Jid &peer, const QString &error) {
        psi()->popupManager()->doPopup(this, peer, IconsetFactory::iconPtr("status/error"),
                                       tr("Serverless delivery failed"), QPixmap(), nullptr, error, false,
                                       PopupManager::AlertCustom);
    });
    connect(service, &LinkLocalService::connectionClosed, this, [this, service] {
        qCDebug(serverlessLifecycleLog) << "closed signal" << "currentService" << (d->serverless == service)
                                       << "enabled" << enabled()
                                       << "pendingRestart" << d->serverlessRestartStatus.has_value();
        if (d->serverless != service)
            return;
        if (d->client->hasStream())
            d->client->close(true);
        d->serverless = nullptr;
        service->deleteLater();
        d->localAddress = QHostAddress();
        v_isActive = presenceSent = rosterDone = isDisconnecting = false;
        d->loginStatus                                           = Status(Status::Offline);
        simulateRosterOffline();
        stateChanged();
        emit disconnected();
        if (d->serverlessRestartStatus && enabled()) {
            const auto status = *d->serverlessRestartStatus;
            d->serverlessRestartStatus.reset();
            qCDebug(serverlessLifecycleLog) << "resuming queued status";
            setStatus(status);
        }
    });
    const auto address = Serverless::addressForInterface(d->acc.serverlessInterface);
    d->localAddress    = address;
    service->setStatus(d->loginStatus);
    const bool started = service->start(d->jid, address, d->acc.serverlessName, d->acc.serverlessPort);
    qCDebug(serverlessLifecycleLog) << "service start" << "accepted" << started << "port" << d->acc.serverlessPort;
    stateChanged();
}

// logs on with the active account settings
void PsiAccount::login()
{
    if (isServerless()) {
        loginServerless();
        return;
    }
    // Only cleanupStream() may retire an attempt. Never overwrite its stream,
    // even if a reconnect timer or a nested event loop asks us to log in again.
    if (isDisconnecting || d->loginInProgress || d->stream || (isActive() && !doReconnect))
        return;
    QScopedValueRollback<bool> starting(d->loginInProgress, true);

    const bool tlsSupported             = QCA::isSupported("tls");
    const bool keyStoreManagerAvailable = !QCA::KeyStoreManager().isBusy();
    if (d->acc.ssl == UserAccount::TLS_Yes || d->acc.ssl == UserAccount::Direct_TLS) {
        if (!tlsSupported) {
            QString title;
            if (d->psi->contactList()->enabledAccounts().count() > 1) {
                title = QStringLiteral("%1: ").arg(name());
            }
            title += tr("Encryption Error");
            QString message = tr("Cannot connect: Encryption is enabled but no QCA2 SSL/TLS plugin is available.");

            psi()->alertManager()->raiseMessageBox(AlertManager::ConnectionError, QMessageBox::Information, title,
                                                   message);
            return;
        }
        if (!keyStoreManagerAvailable) {
            // setTrustedCertificates() requires keystore manager
            QString title;
            if (d->psi->contactList()->enabledAccounts().count() > 1) {
                title = QStringLiteral("%1: ").arg(name());
            }
            title += tr("Encryption Error");
            QString message = tr("Cannot connect: Encryption is enabled but no QCA keystore manager is not available.");

            psi()->alertManager()->raiseMessageBox(AlertManager::ConnectionError, QMessageBox::Information, title,
                                                   message);
            return;
        }
    }

    const bool reconnectAttempt = doReconnect;
    d->reconnectDelayTimer_->stop();
    d->reconnectTimeoutTimer_->stop();
    d->reconnectScheduledAt_ = QDateTime();
    doReconnect              = false;
    const auto generation    = ++d->connectionGeneration;
    d->ownAvatar.reset();
    d->displayedSync->beginSession(d->nextJid);

#ifdef PSI_PLUGINS
    PluginManager::instance()->startLogin(this);
#endif
    updateClientVersionInfo();
    if (generation != d->connectionGeneration || isDisconnecting)
        return;

    d->jid = d->nextJid;

    v_isActive      = true;
    isDisconnecting = false;
    notifyOnlineOk  = false;
    rosterDone      = false;
    presenceSent    = false;

    stateChanged();
    if (generation != d->connectionGeneration || !v_isActive || isDisconnecting)
        return;

    bool    useHost = false;
    QString host;
    int     port = -1;
    if (d->acc.opt_host) {
        useHost = true;
        host    = d->acc.host;
        if (host.isEmpty()) {
            host = d->jid.domain();
        }
        port = d->acc.port;
    }

    AdvancedConnector::Proxy p = convert_proxy(d->acc, d->jid);

    // stream
    d->conn = new AdvancedConnector;
    if (d->acc.ssl != UserAccount::TLS_No && tlsSupported && keyStoreManagerAvailable) {
        d->tls = new QCA::TLS;
        d->tls->setTrustedCertificates(CertificateHelpers::allCertificates(ApplicationInfo::getCertificateStoreDirs()));
#if defined(IRIS_HAS_XMPP_TLS_IDENTITY) && QCA_VERSION >= QCA_VERSION_CHECK(3, 5, 4)
        if (!d->tlsTicket)
            d->tlsTicket = std::make_shared<QCA::TLSSession>();
        d->tlsHandler = new AccountTLSHandler(d->tls, d->tlsTicket);
#else
        d->tlsHandler = new QCATLSHandler(d->tls);
#endif
        d->tlsHandler->setXMPPCertCheck(true);
        const AccountConnectionGuard<QCATLSHandler> guard(d->tlsHandler.data(), d->connectionGeneration);
        connect(d->tlsHandler, &QCATLSHandler::tlsHandshaken, this, guard.callback(this, &PsiAccount::tls_handshaken));
    }
    d->conn->setProxy(p);
    if (!d->acc.proxyID.isEmpty() && d->acc.opt_remoteSrvLookup)
        d->conn->setRemoteDns(ProxyManager::instance()->getItem(d->acc.proxyID).settings.dnsServer());
    d->conn->setOptTlsSrv(d->acc.ssl == UserAccount::TLS_Auto || d->acc.ssl == UserAccount::TLS_Yes);
    if (useHost) {
        d->conn->setOptHostPort(host, quint16(port));
        d->conn->setOptSSL(d->acc.ssl == UserAccount::Direct_TLS);
    }

    d->stream = new ClientStream(d->conn, d->tlsHandler);
    d->stream->setRequireMutualAuth(d->acc.req_mutual_auth);
    d->stream->setSSFRange(d->acc.security_level, 256);
    d->stream->setAllowPlain(d->acc.allow_plain);
    d->stream->setCompress(d->acc.opt_compress);
    d->stream->setLang(TranslationManager::instance()->currentXMLLanguage());
    const AccountConnectionGuard<ClientStream> guard(d->stream.data(), d->connectionGeneration);
    auto                                      *health = new ConnectionHealth(
        d->stream,
        { [this] {
             auto iq = createIQ(client()->doc(), "get", QString(), client()->genUniqueId());
             iq.appendChild(client()->doc()->createElementNS(QStringLiteral("urn:xmpp:ping"), QStringLiteral("ping")));
             client()->send(iq);
         },
          [this, guard] { QTimer::singleShot(0, this, guard.callback(this, &PsiAccount::stateChanged)); },
          [this, guard] {
              QTimer::singleShot(0, this, [this, guard] {
                  if (guard.isCurrent() && d->health && d->health->timedOut() && isConnected())
                      cs_error(-1);
              });
          },
          [this] { return isConnected(); },
          [this] {
#ifdef IRIS_CLIENTSTREAM_SM_PROBE
              // On current Iris only unmanaged streams use the IQ fallback.
              return false;
#elif defined(IRIS_CLIENTSTREAM_UNACKNOWLEDGED_STANZAS)
              // The unanswered ping itself is queued when SM is negotiated.
              return !d->stream->unacknowledgedStanzas().isEmpty();
#else
              return d->acc.opt_sm;
#endif
          },
          [this](int timeoutMs) {
#ifdef IRIS_CLIENTSTREAM_SM_PROBE
              return d->stream->probeStreamManagement(timeoutMs);
#else
              Q_UNUSED(timeoutMs)
              return false;
#endif
          } });
    d->health = health;
    connect(d->stream, &ClientStream::incomingXml, health, &ConnectionHealth::received);
    connect(d->stream, &ClientStream::stanzasAcked, health, &ConnectionHealth::received);
    connect(d->stream, &ClientStream::readyRead, health, &ConnectionHealth::received);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (!QNetworkInformation::instance())
        QNetworkInformation::loadDefaultBackend();
    if (auto *network = QNetworkInformation::instance())
        connect(
            network, &QNetworkInformation::reachabilityChanged, health,
            [health](QNetworkInformation::Reachability value) {
                health->networkChanged(value == QNetworkInformation::Reachability::Disconnected);
            },
            Qt::QueuedConnection);
#elif !defined(QT_NO_BEARERMANAGEMENT)
    QT_WARNING_PUSH
    QT_WARNING_DISABLE_DEPRECATED
    auto *network = new QNetworkConfigurationManager(health);
    connect(
        network, &QNetworkConfigurationManager::onlineStateChanged, health,
        [health](bool online) { health->networkChanged(!online); }, Qt::QueuedConnection);
    QT_WARNING_POP
#endif
    connect(d->stream, &ClientStream::connected, this, guard.callback(this, &PsiAccount::cs_connected));
    connect(d->stream, &ClientStream::securityLayerActivated, this,
            guard.callback(this, &PsiAccount::cs_securityLayerActivated));
    connect(d->stream, &ClientStream::needAuthParams, this, guard.callback(this, &PsiAccount::cs_needAuthParams));
    connect(d->stream, &ClientStream::authenticated, this, guard.callback(this, &PsiAccount::cs_authenticated));
    connect(d->stream, &ClientStream::connectionClosed, this, guard.callback(this, &PsiAccount::cs_connectionClosed),
            Qt::QueuedConnection);
    connect(d->stream, &ClientStream::delayedCloseFinished, this,
            guard.callback(this, &PsiAccount::cs_delayedCloseFinished));
    connect(d->stream, &ClientStream::warning, this, guard.callback(this, &PsiAccount::cs_warning));
    connect(d->stream, &ClientStream::error, this, guard.callback(this, &PsiAccount::cs_error), Qt::QueuedConnection);

    Jid j = d->jid.withResource((d->acc.opt_automatic_resource ? localHostName() : d->acc.resource));
    d->stream->setSMEnabled(d->acc.opt_sm);
#ifdef IRIS_CLIENTSTREAM_BIND2_FAST
    d->stream->setAllowBind2(d->acc.opt_automatic_resource);
    if (d->acc.opt_sm && !d->acc.customAuth) {
        d->stream->setFastUserAgent(QUuid(d->acc.id));
#ifdef PSI_FAST_KEYCHAIN
        if (d->tls && isKeychainEnabled() && !QUuid(d->acc.id).isNull())
            d->fastToken = new AccountFastToken(d->stream, AccountFastToken::key(d->acc.id, d->jid.bare()));
#endif
    }
#endif
    if (reconnectAttempt)
        d->startReconnectTimeout();
    d->client->connectToServer(d->stream, j);
}

void PsiAccount::fastLogout() { logout(true, loggedOutStatus()); }

// disconnect or stop reconnecting
// fast - drop all meesage queues. send offline presense immediately and
//        finalize connection as fast as possible. Even so xmpp connection must be closed properly.
void PsiAccount::logout(bool fast, const Status &s)
{
    d->tlsTicket.reset();
    delete d->health.data();
    if (isServerless()) {
        qCDebug(serverlessLifecycleLog) << "logout requested" << "service" << bool(d->serverless)
                                       << "disconnecting" << isDisconnecting
                                       << "pendingRestart" << d->serverlessRestartStatus.has_value();
        if (!d->serverless || isDisconnecting)
            return;
        isDisconnecting = true;
        v_isActive      = false;
        presenceSent    = false;
        d->loginStatus  = Status(Status::Offline);
        simulateRosterOffline();
        d->serverless->close();
        stateChanged();
        return;
    }
    if (!isActive())
        return;

#ifdef PSI_PLUGINS
    PluginManager::instance()->logout(this);
#endif
    clearCurrentConnectionError();

    d->stopReconnect();

    bool waitForLogout = false;
    if (loggedIn()) {
        if (fast) {
            d->client->clearSendQueue(); // clears pending send items
        }
        // Extended Presence
        if (PsiOptions::instance()->getOption("options.extended-presence.tune.publish").toBool()
            && !d->lastTune.isNull())
            publishTune(Tune());

        // send logout status
        d->client->groupChatLeaveAll(PsiOptions::instance()->getOption("options.muc.leave-status-message").toString());
        d->client->setPresence(s);
        waitForLogout = true;
    } else if (v_isActive) {         // if initial resense wasn't sent
        d->client->clearSendQueue(); // clears pending send items
    }

    isDisconnecting = true;

    if (!fast)
        simulateRosterOffline();
    else {
        qDeleteAll(d->gcbank);
        d->gcbank.clear();
    }

    v_isActive     = false;
    d->loginStatus = Status(Status::Offline);
    stateChanged();

    if (waitForLogout) {
        d->logoutTimer->start();
    } else {
        d->client->close(fast);
        d->finishLogout(); // we can't rely on receiving stream disconnected signal
    }
}

// TODO: search through the Psi and replace most of loggedIn() calls with isAvailable()
// because it's safer
bool PsiAccount::loggedIn() const { return (v_isActive && presenceSent); }

void PsiAccount::tls_handshaken()
{
    const AccountConnectionGuard<QCATLSHandler> guard(d->tlsHandler.data(), d->connectionGeneration);
    bool                                        certificateOk = CertificateHelpers::checkCertificate(
        d->tls, d->tlsHandler, d->acc.tlsOverrideDomain, d->acc.tlsOverrideCert, this,
        (d->psi->contactList()->enabledAccounts().count() > 1 ? QString("%1: ").arg(name()) : "")
            + tr("Server Authentication"),
        d->jid.domain());
    // Certificate approval may run a nested event loop and retire this attempt.
    if (!guard.isCurrent() || isDisconnecting)
        return;
    if (certificateOk) {
#ifdef PSI_FAST_KEYCHAIN
        if (d->fastToken) {
            d->fastToken->restore([this, guard] {
                if (guard.isCurrent() && !isDisconnecting)
                    d->tlsHandler->continueAfterHandshake();
            });
            return;
        }
#endif
        d->tlsHandler->continueAfterHandshake();
    } else {
        logout(false, loggedOutStatus());
    }
}

void PsiAccount::showCert()
{
    if (!d->tls || !d->tls->isHandshaken())
        return;
    QCA::Certificate cert = d->tls->peerCertificateChain().primary();
    const auto       r    = CertificateHelpers::identityResult(d->tls, d->tlsHandler);
    QCA::Validity            validity = d->tls->peerCertificateValidity();
    CertificateDisplayDialog dlg(cert, r, validity);
    dlg.exec();
}

void PsiAccount::cs_connected()
{
    // get IP address
    ByteStream *bs = d->conn ? d->conn->stream() : nullptr;
    if (!bs)
        return;

    // ICE gathers candidates on all interfaces (RFC 8445); the server connection's address is only one of them and
    // may be a VPN the peer cannot reach.
    if (bs->inherits("BSocket") || bs->inherits("XMPP::BSocket"))
        d->localAddress = static_cast<BSocket *>(bs)->address();
}

void PsiAccount::cs_securityLayerActivated(int layer)
{
    if ((layer == ClientStream::LayerSASL) && (d->stream->saslSSF() <= 1)) {
        // integrity protected only
    } else {
        d->usingSSL = true;
        stateChanged();
    }
}

void PsiAccount::cs_needAuthParams(bool user, bool pass, bool realm)
{
    const AccountConnectionGuard<ClientStream> guard(d->stream.data(), d->connectionGeneration);
    if (!guard.isCurrent() || isDisconnecting)
        return;
    if (user) {
        if (d->acc.customAuth && !d->acc.authid.isEmpty())
            d->stream->setUsername(d->acc.authid);
        else
            d->stream->setUsername(d->jid.node());
    } else if (d->acc.customAuth && !d->acc.authid.isEmpty())
        qWarning("Custom authentication user not used");

    if (pass) {
        d->stream->setPassword(d->acc.pass);
        if (d->acc.storeSaltedHashedPassword) // TODO can we keep this in keychain too?
            d->stream->setSCRAMStoredSaltedHash(d->acc.scramSaltedHashPassword);
    }
    if (realm) {
        if (d->acc.customAuth && !d->acc.realm.isEmpty()) {
            d->stream->setRealm(d->acc.realm);
        } else {
            d->stream->setRealm(d->jid.domain());
        }
    } else if (d->acc.customAuth && !d->acc.realm.isEmpty())
        qWarning("Custom authentication realm not used");

    if (d->acc.customAuth)
        d->stream->setAuthzid(d->jid.bare());

#ifdef HAVE_KEYCHAIN
    const bool useKeyring = pass && isKeychainEnabled();
    if (pass) {
        if (useKeyring) {
            auto pwJob = new QKeychain::ReadPasswordJob(QLatin1String("xmpp"),
                                                        this); // qApp is kind of wrong, but "this" is not QObject
            pwJob->setKey(d->jid.bare());
            pwJob->setAutoDelete(true);
            QObject::connect(pwJob, &QKeychain::ReadPasswordJob::finished, this, [this, guard](QKeychain::Job *job) {
                // Unlocking the keyring may finish after logout or another login.
                if (!guard.isCurrent() || isDisconnecting)
                    return;
                if (job->error() == QKeychain::AccessDeniedByUser) {
                    if (d->stream) {
                        d->stream->abortAuth();
                    }
                    return;
                }
                if (job->error() == QKeychain::NoError) {
                    // REVIEW can we protect from mem dumps?
                    d->acc.pass = static_cast<QKeychain::ReadPasswordJob *>(job)->textData();
#ifdef PSI_FAST_KEYCHAIN
                    if (d->fastToken && !d->acc.pass.isEmpty())
                        d->fastToken->passwordSaved();
#endif
                }
                if (d->acc.pass.isEmpty()) {
                    if (job->error() != QKeychain::EntryNotFound && job->error() != QKeychain::NoError) {
                        PsiOptions::instance()->setOption("options.keychain.enabled", false);
                        psi()->popupManager()->doPopup(
                            this, jid(), IconsetFactory::iconPtr("psi/cancel"), tr("Keychain failure"), QPixmap(),
                            nullptr,
                            tr("Psi switched to the internal password storage because system "
                               "password manager is unavailable (%1).")
                                .arg(job->errorString()),
                            false, PopupManager::AlertNone);
                        qWarning("KeyChain error=%d: %s", job->error(), qPrintable(job->errorString()));
                    }
                    if (!guard.isCurrent() || isDisconnecting)
                        return;
                    if (!passwordPrompt()) { // this will also save password on success
                        if (guard.isCurrent() && !isDisconnecting) {
                            d->stream->abortAuth();
                        }
                        return;
                    }
                } else if (job->error() == QKeychain::EntryNotFound) {
                    // the password was already set to stream (see above)
                    savePassword();
                }
                // The password dialog and updatedAccount handlers may reconnect.
                if (guard.isCurrent() && !isDisconnecting) {
                    d->stream->setPassword(d->acc.pass);
                    if (job->error() == QKeychain::NoError && d->acc.opt_pass) {
                        // keychain read success. erase from xml if any
                        d->acc.opt_pass = false;
                        emit updatedAccount();
                    }
                    if (guard.isCurrent() && !isDisconnecting)
                        d->stream->continueAfterParams();
                }
            });
            pwJob->start();
        } else {
            d->stream->setPassword(d->acc.pass);
        }
    }
    if (!useKeyring) { // in case of keyring we do this from callback
        d->stream->continueAfterParams();
    }
#else
    if (pass) {
        d->stream->setPassword(d->acc.pass);
    }
    d->stream->continueAfterParams();
#endif
}

void PsiAccount::cs_authenticated()
{
    if (isDisconnecting)
        return;
    if (d->conn.isNull() || d->stream.isNull()) {
        cs_error(RECONNECT_TIMEOUT_ERROR);
        return;
    }

    if (d->acc.storeSaltedHashedPassword) {
        const auto hash = d->stream->getSCRAMStoredSaltedHash();
        // No new SCRAM credential was negotiated: retain the existing secret.
        if (!hash.isEmpty()) {
            d->acc.scramSaltedHashPassword = hash;
            d->acc.pass.clear();
        }
    }

    QObject::disconnect(d->reconnectConnection);
    d->reconnectConnection = QMetaObject::Connection();

    // printf("PsiAccount: [%s] authenticated\n", name().latin1());
    d->conn->changePollInterval(10); // for http poll, slow down after login

    // Update our jid (if necessary)
    if (!d->stream->jid().isEmpty()) {
        d->jid = d->stream->jid().bare();
    }

    QString resource
        = (d->stream->jid().resource().isEmpty() ? (d->acc.opt_automatic_resource ? localHostName() : d->acc.resource)
                                                 : d->stream->jid().resource());

    d->client->start(d->jid.domain(), d->jid.node(), d->acc.pass, resource);
    if (d->client->isSessionRequired()) {
        JT_Session                                *j = new JT_Session(d->client->rootTask());
        const AccountConnectionGuard<ClientStream> guard(d->stream.data(), d->connectionGeneration);
        connect(j, &JT_Session::finished, this, guard.callback(this, &PsiAccount::sessionStart_finished));
        j->go(true);
    } else {
        sessionStarted();
    }
}

void PsiAccount::sessionStart_finished()
{
    JT_Session *j = static_cast<JT_Session *>(sender());
    if (j->success()) {
        sessionStarted();
    } else {
        cs_error(-1);
    }
}

void PsiAccount::sessionStarted()
{
    if (d->voiceCaller)
        d->voiceCaller->initialize();

    // flag roster for delete
    for (UserListItem *u : std::as_const(d->userList)) {
        if (u->inList())
            u->setFlagForDelete(true);
    }

    // PsiContact uses the fixed local group delimiter (::), so do not delay
    // login waiting for an XEP-0083 delimiter that the UI does not consume.
    d->client->rosterRequest(false);
}

void PsiAccount::cs_connectionClosed()
{
    if (isDisconnecting)
        d->finishLogout();
    else
        cs_error(-1);
}

void PsiAccount::cs_delayedCloseFinished()
{
    // printf("PsiAccount: [%s] connection closed\n", name().latin1());
}

void PsiAccount::cs_warning(int w)
{
    if (w == ClientStream::WarnSMReconnection) {
        if (d->health)
            d->health->resuming();
        return;
    }

    bool showNoTlsWarning = w == ClientStream::WarnNoTLS && d->acc.ssl == UserAccount::TLS_Yes;
    bool doCleanupStream  = !d->stream || showNoTlsWarning;

    if (doCleanupStream) {
        d->client->close();
        cleanupStream();
        v_isActive     = false;
        d->loginStatus = Status(Status::Offline);
        stateChanged();
        emit disconnected();
    }

    if (showNoTlsWarning) {
        QString message = tr("The server does not support TLS encryption.");
        QString title;
        if (d->psi->contactList()->enabledAccounts().count() > 1) {
            title = QString("%1: ").arg(name());
        }
        title += tr("Server Error");

        psi()->alertManager()->raiseMessageBox(AlertManager::ConnectionError, QMessageBox::Critical, title, message);
    } else if (!doCleanupStream) {
        Q_ASSERT(d->stream);
        d->stream->continueAfterWarning();
    }
}

void PsiAccount::getErrorInfo(int err, AdvancedConnector *conn, Stream *stream, QCATLSHandler *tlsHandler,
                              QString *_str, bool *_reconn, bool *_badPass, bool *_disableAutoConnect,
                              bool *_isTemporaryAuthFailure, bool *_needAlert)
{
    QString str;
    bool    reconn                 = false;
    bool    badPass                = false;
    bool    disableAutoConnect     = false;
    bool    isTemporaryAuthFailure = false;
    bool    needAlert              = true;

    QString detail;
    if (stream) { // Stream can apparently be gone if you disconnect in time
        QString localizedDetail = LanguageManager::bestUiMatch(stream->errorLangText());
        detail                  = stream->errorText();
        if (!localizedDetail.isEmpty()) {
            if (detail.isEmpty()) {
                detail = localizedDetail;
            } else {
                detail += (QLatin1Char('\n') + localizedDetail);
            }
        }
    }

    if (err == -1) {
        str    = tr("Disconnected");
        reconn = true;
    } else if (err == XMPP::ClientStream::ErrParse) {
        str    = tr("XML Parsing Error");
        reconn = true;
    } else if (err == XMPP::ClientStream::ErrProtocol) {
        str    = tr("XMPP Protocol Error");
        reconn = true;
    } else if (err == XMPP::ClientStream::ErrStream) {
        int     x;
        QString s;
        reconn = true;
        if (stream) { // Stream can apparently be gone if you disconnect in time
            x = stream->errorCondition();
        } else {
            x      = XMPP::Stream::GenericStreamError;
            reconn = false;
        }

        if (x == XMPP::Stream::GenericStreamError)
            s = tr("Generic stream error");
        else if (x == XMPP::ClientStream::Conflict) {
            s                  = tr("Conflict (remote login replacing this one)");
            reconn             = false;
            disableAutoConnect = true;
        } else if (x == XMPP::ClientStream::ConnectionTimeout)
            s = tr("Timed out from inactivity");
        else if (x == XMPP::ClientStream::InternalServerError)
            s = tr("Internal server error");
        else if (x == XMPP::ClientStream::InvalidFrom)
            s = tr("Invalid From");
        else if (x == XMPP::ClientStream::InvalidXml)
            s = tr("Invalid XML");
        else if (x == XMPP::ClientStream::PolicyViolation) {
            s      = tr("Policy violation");
            reconn = false;
        } else if (x == XMPP::ClientStream::ResourceConstraint) {
            s      = tr("Server out of resources");
            reconn = false;
        } else if (x == XMPP::ClientStream::SystemShutdown) {
            s = tr("Server is shutting down");
        } else if (x == XMPP::ClientStream::StreamReset) {
            s = tr("Stream reset (security implications)");
        }
        str = tr("XMPP Stream Error: %1").arg(s) + "\n" + detail;
    } else if (err == XMPP::ClientStream::ErrConnection) {
        int     x = conn ? conn->errorCode() : XMPP::AdvancedConnector::ErrStream;
        QString s;
        reconn = true;
        if (x == XMPP::AdvancedConnector::ErrConnectionRefused)
            s = tr("Unable to connect to server");
        else if (x == XMPP::AdvancedConnector::ErrHostNotFound)
            s = tr("Host not found");
        else if (x == XMPP::AdvancedConnector::ErrProxyConnect)
            s = tr("Error connecting to proxy");
        else if (x == XMPP::AdvancedConnector::ErrProxyNeg)
            s = tr("Error during proxy negotiation");
        else if (x == XMPP::AdvancedConnector::ErrProxyAuth) {
            s      = tr("Proxy authentication failed");
            reconn = false;
        } else if (x == XMPP::AdvancedConnector::ErrStream)
            s = tr("Socket/stream error");
        str = tr("Connection Error: %1").arg(s);
    } else if (err == XMPP::ClientStream::ErrNeg) {
        QString s;
        int     x;
        if (stream) {
            x = stream->errorCondition();
        } else {
            x      = XMPP::Stream::GenericStreamError;
            reconn = false;
        }
        if (x == XMPP::ClientStream::HostGone)
            s = tr("Host no longer hosted");
        else if (x == XMPP::ClientStream::HostUnknown)
            s = tr("Host unknown");
        else if (x == XMPP::ClientStream::RemoteConnectionFailed) {
            s      = tr("A required remote connection failed");
            reconn = true;
        } else if (x == XMPP::ClientStream::SeeOtherHost)
            s = tr("See other host: %1").arg((stream) ? stream->errorText() : QString());
        else if (x == XMPP::ClientStream::UnsupportedVersion)
            s = tr("Server does not support proper XMPP version");
        str = tr("Stream Negotiation Error: %1").arg(s) + "\n" + detail;
    } else if (err == XMPP::ClientStream::ErrTLS) {
        int     x;
        QString s;
        if (stream) {
            x = stream->errorCondition();
        } else {
            x      = XMPP::Stream::GenericStreamError;
            reconn = false;
        }

        if (x == XMPP::ClientStream::TLSStart)
            s = tr("Server rejected STARTTLS");
        else if (x == XMPP::ClientStream::TLSFail) {
            int t = tlsHandler->tlsError();
            if (t == QCA::TLS::ErrorHandshake)
                s = tr("TLS handshake error");
            else
                s = tr("Broken security layer (TLS)");
        }
        str = s;
    } else if (err == XMPP::ClientStream::ErrAuth) {
        int     x = stream->errorCondition();
        QString s;
        if (x == XMPP::ClientStream::GenericAuthError) {
            s = tr("Unable to login");
        } else if (x == XMPP::ClientStream::NoMech) {
            s = tr("No appropriate mechanism available for given security settings (e.g. SASL library too weak, or "
                   "plaintext authentication not enabled)");
            s += "\n" + stream->errorText();
        } else if (x == XMPP::ClientStream::Aborted) {
            s         = tr("Authentication aborted");
            needAlert = false;
        } else if (x == XMPP::ClientStream::AccountDisabled) {
            s = tr("Account disabled");
        } else if (x == XMPP::ClientStream::CredentialsExpired) {
            s = tr("Credentials expired");
        } else if (x == XMPP::ClientStream::EncryptionRequired) {
            s = tr("Encryption required for chosen SASL mechanism");
        } else if (x == XMPP::ClientStream::InvalidAuthzid) {
            s = tr("Invalid account information");
        } else if (x == XMPP::ClientStream::InvalidMech) {
            s = tr("Invalid SASL mechanism");
        } else if (x == XMPP::ClientStream::MalformedRequest) {
            s = tr("Malformed request");
        } else if (x == XMPP::ClientStream::MechTooWeak) {
            s = tr("SASL mechanism too weak for this account");
        } else if (x == XMPP::ClientStream::NotAuthorized) {
            s       = tr("Wrong Password");
            badPass = true;
        } else if (x == XMPP::ClientStream::TemporaryAuthFailure) {
            s                      = tr("Temporary auth failure");
            isTemporaryAuthFailure = true;
        } else if (x == XMPP::ClientStream::BadServ) {
            s = tr("Server failed mutual authentication");
        }
        str = tr("Authentication error: %1").arg(s) + "\n" + detail;
    } else if (err == XMPP::ClientStream::ErrSecurityLayer) {
        str = tr("Broken security layer (SASL)");
    } else if (err == XMPP::ClientStream::ErrSmResume) {
        str    = tr("Server refused to resume the session (SM)");
        reconn = true;
    } else {
        str    = tr("None");
        reconn = true;
    }
    // printf("str[%s], reconn=%d\n", str.latin1(), reconn);
    *_str                    = str;
    *_reconn                 = reconn;
    *_badPass                = badPass;
    *_disableAutoConnect     = disableAutoConnect;
    *_isTemporaryAuthFailure = isTemporaryAuthFailure;
    *_needAlert              = needAlert;
}

void PsiAccount::cs_error(int err)
{
    QString str;
    bool    reconn;
    bool    badPass;
    bool    isTemporaryAuthFailure;
    bool    needAlert;

    if (!isActive() || isDisconnecting)
        return; // already cleaned up, or currently retiring this attempt

    bool disableAutoConnect;
    getErrorInfo(err, d->conn, d->stream, d->tlsHandler, &str, &reconn, &badPass, &disableAutoConnect,
                 &isTemporaryAuthFailure, &needAlert);
    d->currentConnectionError.clear();
    if (err != RECONNECT_TIMEOUT_ERROR) {
        d->currentConnectionError          = str;
        d->currentConnectionErrorCondition = -1;
    }
    if (err == XMPP::ClientStream::ErrAuth && d && d->stream) {
        d->currentConnectionErrorCondition = d->stream->errorCondition();
    }

    // Closing the client emits signals too. Do not allow those handlers to
    // start a replacement until this attempt has been fully cleaned up.
    isDisconnecting = true;
    d->client->close();
    cleanupStream();

    emit connectionError(d->currentConnectionError);
    // printf("Error: [%s]\n", str.latin1());

    if (loggedIn()) { // FIXME: is this condition okay?
        simulateRosterOffline();
    }

    presenceSent = false; // this stops the idle detector?? (FIXME)

    // Auto-Reconnect?
    if (d->acc.opt_reconn && reconn && !badPass) {
        isDisconnecting = false;
        d->startReconnect();
        return;
    }

    v_isActive = false;

    // If a password failure, prompt for correct password
    if (badPass) {
        if (passwordPrompt()) {
            isDisconnecting = false;
            login();
            return;
        }
        needAlert = false;
    }

    d->loginStatus = Status(Status::Offline);
    stateChanged();
    emit disconnected();
    isDisconnecting = false;

    if (needAlert) {
        QString title;
        if (d->psi->contactList()->enabledAccounts().count() > 1) {
            title = QString("%1: ").arg(name());
        }
        title += tr("Server Error");
        QString message = tr("There was an error communicating with the server.\nDetails: %1").arg(str);
        psi()->alertManager()->raiseMessageBox(AlertManager::ConnectionError, QMessageBox::Critical, title, message);
    }
}

void PsiAccount::clearCurrentConnectionError()
{
    d->currentConnectionError          = QString();
    d->currentConnectionErrorCondition = -1;
    emit connectionError(d->currentConnectionError);
}

QString PsiAccount::currentConnectionError() const { return d->currentConnectionError; }

int PsiAccount::currentConnectionErrorCondition() const { return d->currentConnectionErrorCondition; }

void PsiAccount::client_rosterRequestFinished(bool success, int, const QString &)
{
    if (success) {
        if (d->contactSettings->hasRosterSettings()) {
            QSet<QString> members;
            for (const auto &item : std::as_const(d->client->roster()))
                members.insert(item.jid().bare());
            d->contactSettings->reconcileRoster(members);
        }
        // printf("PsiAccount: [%s] roster retrieved ok.  %d entries.\n", name().latin1(), d->client->roster().count());

        // Only full snapshots remove entries by omission. For incremental
        // results the server sends an explicit push for each deletion.
#ifdef IRIS_CLIENT_ROSTER_VERSIONING
        const bool incremental = d->client->incrementalRosterResult();
#else
        const bool incremental = false;
#endif
        QMutableListIterator<UserListItem *> it(d->userList);
        while (it.hasNext()) {
            auto u = it.next();
            if (incremental)
                u->setFlagForDelete(false);
            else if (u->flagForDelete()) {
                // QMessageBox::information(0, "blah", QString("deleting: [%1]").arg(u->jid().full()));

                d->eventQueue->clear(u->jid());
                updateReadNext(u->jid());

                profileRemoveEntry(u->jid());
                it.remove();
                delete u;
            }
        }

        d->stopReconnect();
    } else {
        // printf("PsiAccount: [%s] error retrieving roster: [%d, %s]\n", name().latin1(), code, str.latin1());
    }

    rosterDone = true;

    // Get stored options
    // FIXME: Should be an account-specific option
    // if (PsiOptions::instance()->getOption("options.options-storage.load").toBool())
    //    PsiOptions::instance()->load(d->client);

    setStatusDirect(d->loginStatus, d->loginWithPriority);

    emit rosterRequestFinished();
}

void PsiAccount::resolveContactName(const Jid &j)
{
    auto req = VCardFactory::instance()->getVCard(this, j, {});
    connect(req, &VCardRequest::finished, this, [this, req]() {
        if (req->success() && req->vcard()) {
            QString nick = req->vcard().nickName().preferred().data.value(0);
            QString full = req->vcard().fullName().preferred();
            if (!nick.isEmpty()) {
                actionRename(req->jid(), nick);
            } else if (!full.isEmpty()) {
                actionRename(req->jid(), full);
            }
        }
    });
}

void PsiAccount::setClientVersionInfoMap(const QVariantMap &info)
{
    d->clientVersionInfo = info;
    updateClientVersionInfo();
}

void PsiAccount::serverFeaturesChanged()
{
    setPEPAvailable(d->client->serverInfoManager()->hasPEP());

    if (isDisconnecting || !isConnected()) {
        return;
    }

    if (d->client->serverInfoManager()->canMessageCarbons()) {
        d->client->carbonsManager()->setEnabled(true);
    }

    if (!d->vcardChecked && (d->client->serverInfoManager()->serverFeatures().hasVCard()
                             || d->client->serverInfoManager()->hasPEP())) {
        // Get the vcard
        const auto vcard = VCardFactory::instance()->vcard(d->jid);
        d->nickFromVCard = true;
        if (!vcard.nickName().isEmpty())
            setNick(vcard.nickName());
        else if (!vcard.fullName().isEmpty())
            setNick(vcard.fullName());
        d->vcardChecked = true;
    }
}

void PsiAccount::setPEPAvailable(bool b)
{
    if (d->pepAvailable == b)
        return;

    d->pepAvailable = b;
    if (b)
        publishPresetPresence();

#ifdef USE_PEP
    // Publish current tune information
    if (b && d->psi->tuneManager()
        && PsiOptions::instance()->getOption("options.extended-presence.tune.publish").toBool()) {
        Tune current = d->psi->tuneManager()->currentTune();
        if (!current.isNull())
            publishTune(current);
    }
#endif
}

void PsiAccount::bookmarksAvailabilityChanged()
{
    if (!d->bookmarkManager->isAvailable()
        || !PsiOptions::instance()->getOption("options.muc.bookmarks.auto-join").toBool()) {
        return;
    }

#ifdef GROUPCHAT
    const auto bookmarks = d->bookmarkManager->conferences();
    for (const auto &bookmark : bookmarks)
        autoJoinBookmark(bookmark);
#endif
}

#ifdef GROUPCHAT
void PsiAccount::autoJoinBookmark(const ConferenceBookmark &bookmark)
{
    const Jid room(bookmark.jid().bare());
    // A missing local exclusion after a failed read must not cause a join.
    if (d->contactSettings->readFailed() || !bookmark.needJoin() || findDialog<GCMainDlg *>(room))
        return;
    const auto contacts = findRelevant(Jid(QString(), room.domain()));
    if (contacts.isEmpty() || !contacts[0]->isTransport() || !contacts[0]->resourceList().isEmpty())
        actionJoin(bookmark, true, false);
}
#endif

void PsiAccount::incomingHttpAuthRequest(const PsiHttpAuthRequest &req)
{
    HttpAuthEvent::Ptr e(new HttpAuthEvent(req, this));
    handleEvent(e, IncomingStanza);
}

void PsiAccount::client_rosterItemAdded(const RosterItem &r)
{
    if (r.isPush() && r.name().isEmpty()
        && PsiOptions::instance()->getOption("options.contactlist.resolve-nicks-on-contact-add").toBool()) {
        // automatically resolve nickname from vCard, if newly added item doesn't have any
        resolveContactName(r.jid());
    }
}

void PsiAccount::client_rosterItemUpdated(const RosterItem &r)
{
    // see if the item added is already in our local list
    UserListItem *u = d->userList.find(r.jid());
    if (u) {
        u->setFlagForDelete(false);
        u->setRosterItem(r);
    } else {
        // we don't have it at all, so add it
        u = new UserListItem;
        u->setRosterItem(r);
        u->setAvatarFactory(avatarFactory());
        d->userList.append(u);
    }
    u->setInList(true);

    profileUpdateEntry(*u);
}

void PsiAccount::client_rosterItemRemoved(const RosterItem &r)
{
    d->contactSettings->rosterRemoved(r.jid().bare());
    UserListItem *u = d->userList.find(r.jid());
    if (!u)
        return;

    u->setInList(false);
    simulateContactOffline(u);

    // if the item has messages queued, then move them to 'not in list'
    if (d->eventQueue->count(r.jid()) > 0) {
        u->setInList(false);
        profileUpdateEntry(*u);
    }
    // else remove them for good!
    else {
        profileRemoveEntry(u->jid());
        d->userList.removeAll(u);
        delete u;
    }
}

void PsiAccount::tryVerify(UserListItem *u, UserResource *ur)
{
#ifdef HAVE_PGPUTIL
    if (PGPUtil::instance().pgpAvailable())
        verifyStatus(u->jid().withResource(ur->name()), ur->status());
#endif
}

void PsiAccount::incomingVoiceCall(const Jid &j)
{
    VoiceCallDlg *vc = new VoiceCallDlg(j, voiceCaller());
    vc->show();
    vc->incoming();
}

void PsiAccount::client_resourceAvailable(const Jid &j, const Resource &r)
{
    // Notification
    enum PopupType { PopupOnline = 0, PopupStatusChange = 1 };
    PopupType popupType = PopupOnline;

    if (j.node().isEmpty())
        new BlockTransportPopup(d->blockTransportPopupList, j);

    bool        doSound = false;
    bool        doPopup = false;
    auto const &users   = findRelevant(j);
    for (UserListItem *u : users) {
        bool doAnim = false;
        bool local  = false;
        if (u->isSelf() && r.name() == d->client->resource())
            local = true;

        // add/update the resource
        QString                    oldStatus, oldKey;
        UserResource              *rp;
        UserResourceList::Iterator rit   = u->userResourceList().find(j.resource());
        bool                       found = !(rit == u->userResourceList().end());
        if (!found) {
            popupType = PopupOnline;

            UserResource ur(r);
            // ur.setSecurityEnabled(true);
            if (local) {
                // TODO populate caps manager with this too
                ur.setClient(ApplicationInfo::name(), ApplicationInfo::version(), SystemInfo::instance()->os());
            } else {
                CapsManager *cm = d->client->capsManager();
                ur.setClient(cm->clientName(j), cm->clientVersion(j), cm->osVersion(j));
            }

            u->userResourceList().append(ur);
            rp = &u->userResourceList().last();

            if (notifyOnlineOk && !local) {
                doAnim = true;
                if (!u->isHidden()) {
                    doSound = true;
                    doPopup = true;
                }
            }
        } else {
            if (!doPopup)
                popupType = PopupStatusChange;

            oldStatus = (*rit).status().status();
            oldKey    = (*rit).status().keyID();
            rp        = &(*rit);

            (*rit).setResource(r);

            if (!local && !u->isHidden())
                doPopup = true;
        }

        rp->setPgpVerifyStatus(-1);
        if (!rp->status().xsigned().isEmpty())
            tryVerify(u, rp);

        u->setPresenceError("");
        cpUpdate(*u, r.name(), true);

        if (doAnim && PsiOptions::instance()->getOption("options.ui.contactlist.use-status-change-animation").toBool())
            profileAnimateNick(u->jid());

#ifdef GROUPCHAT
        if (u->isTransport() && !d->contactSettings->readFailed() && d->bookmarkManager->isAvailable()
            && PsiOptions::instance()->getOption("options.muc.bookmarks.auto-join").toBool()) {
            for (const ConferenceBookmark &c : d->bookmarkManager->conferences()) {
                Jid cj = c.jid().withResource(QString());
                if (u->jid().domain() == cj.domain() && !findDialog<GCMainDlg *>(cj) && c.needJoin()) {
                    // now join MUCs on connected transport
                    actionJoin(c, true, false);
                }
            }
        }
#endif
    }

    if (doSound)
        playSound(eOnline);

    // Do the popup test earlier (to avoid needless JID lookups)
    if ((popupType == PopupOnline
         && PsiOptions::instance()->getOption("options.ui.notifications.passive-popups.status.online").toBool())
        || (popupType == PopupStatusChange
            && PsiOptions::instance()
                   ->getOption("options.ui.notifications.passive-popups.status.other-changes")
                   .toBool())) {
        if (notifyOnlineOk && doPopup && !d->blockTransportPopupList->find(j, popupType == PopupOnline)
            && !d->noPopup(IncomingStanza)) {
            UserListItem           *u  = findFirstRelevant(j);
            PopupManager::PopupType pt = PopupManager::AlertNone;
            if (popupType == PopupOnline)
                pt = PopupManager::AlertOnline;
            else if (popupType == PopupStatusChange)
                pt = PopupManager::AlertStatusChange;

            if ((popupType == PopupOnline
                 && PsiOptions::instance()->getOption("options.ui.notifications.passive-popups.status.online").toBool())
                || (popupType == PopupStatusChange
                    && PsiOptions::instance()
                           ->getOption("options.ui.notifications.passive-popups.status.other-changes")
                           .toBool())) {
                psi()->popupManager()->doPopup(this, pt, j, r, u, PsiEvent::Ptr(), false);
            }
        } else if (!notifyOnlineOk) {
            d->userCounter++;
        }
    }

    // Update entity capabilities.
    // This has to happen after the userlist item has been created.
    if (r.status().caps().isValid()) {
        CapsManager *cm = client()->capsManager();

        // Update the client version
        const auto &items = findRelevant(j);
        for (UserListItem *u : items) {
            UserResourceList::Iterator rit = u->userResourceList().find(j.resource());
            if (rit != u->userResourceList().end()) {
                if (cm->capsSpec(j).isValid()) {
                    (*rit).setClient(cm->clientName(j), cm->clientVersion(j),
                                     cm->osVersion(j)); // FIXME it seems it's impossible if not in cache
                }
                cpUpdate(*u, (*rit).name());
            }
        }
    }
}

void PsiAccount::userListItemUnavailable(UserListItem *u, const Jid &j, const Resource &r, bool *doSound, bool *doPopup)
{
    bool local = false;
    if (u->isSelf() && r.name() == d->client->resource())
        local = true;

    // remove resource
    bool found = u->isConference();
    if (!found) {
        auto rit = u->userResourceList().find(j.resource());
        found    = !(rit == u->userResourceList().end());
    }
    if (found) {
        u->setLastUnavailableStatus(r.status());
        if (u->isConference()) {
            u->removeAllResources();
        } else {
            u->removeResource(j.resource());
        }

        if (!u->isAvailable())
            u->setLastAvailable(QDateTime::currentDateTime());

        if (!u->isAvailable() || u->isSelf()) {
            // don't sound for our own resource
            if (!isDisconnecting && !local && !u->isHidden()) {
                if (doSound)
                    *doSound = true;
                if (doPopup)
                    *doPopup = true;
            }
        }
    } else {
        // if we get here, then we've received unavailable
        //   presence for a contact that is already considered
        //   unavailable
        u->setLastUnavailableStatus(r.status());

        if (!u->isAvailable()) {
            QDateTime ts = r.status().timeStamp();
            if (ts.isValid()) {
                u->setLastAvailable(ts);
            }
        }

        // no sounds/popups in this case
    }

    u->setPresenceError("");
    cpUpdate(*u, r.name(), true);
}

void PsiAccount::client_resourceUnavailable(const Jid &j, const Resource &r)
{
    bool doSound = false;
    bool doPopup = false;

    if (j.node().isEmpty())
        new BlockTransportPopup(d->blockTransportPopupList, j);

    const auto &items = findRelevant(j);
    for (UserListItem *u : items) {
        // Retire a resource even when it has no prior presence entry.
        // The stable PsiContact remains available for subsequent messages.
        if (auto *contact = u->isSelf() ? d->selfContact : d->findContact(u->jid()))
            contact->closeEncryptionSessionsForResource(j.resource());
        userListItemUnavailable(u, j, r, &doSound, &doPopup);
    }
    if (doSound)
        playSound(eOffline);

    // Do the popup test earlier (to avoid needless JID lookups)
    if (PsiOptions::instance()->getOption("options.ui.notifications.passive-popups.status.offline").toBool() && doPopup
        && !d->blockTransportPopupList->find(j) && !d->noPopup(IncomingStanza)) {
        UserListItem *u = findFirstRelevant(j);

        if (PsiOptions::instance()->getOption("options.ui.notifications.passive-popups.status.offline").toBool()) {
            psi()->popupManager()->doPopup(this, PopupManager::AlertOffline, j, r, u, PsiEvent::Ptr(), false);
        }
    }
}

void PsiAccount::client_presenceError(const Jid &j, int, const QString &str)
{
    const auto &items = findRelevant(j);
    for (UserListItem *u : items) {
        simulateContactOffline(u);
        u->setPresenceError(str);
        cpUpdate(*u, j.resource(), false);
    }
}

void PsiAccount::client_messageReceived(const Message &m)
{
    Message                      _m(m);
    if (_m.decryptionFailure() != Message::DecryptionFailure::None)
        _m.setBody(HistoryMessageExtras::decryptionFailureText(_m.decryptionFailure()));
    // Body-only providers can remove the outer EME marker while decrypting.
    // Record successful decryption independently of sender authentication.
    const auto *metadata = d->client->currentEncryptionMetadata();
    // A direct quote is part of the encrypted message. A carbon wraps a
    // separate delivery whose security state belongs to the inner message.
    if (metadata && !metadata->methodId.isEmpty() && !metadata->protocolOnly
        && !_m.forwarded().isCarbons() && !_m.wasEncrypted()) {
        _m.setWasEncrypted(true);
        _m.setEncryptionProtocol(metadata->methodId);
    }
    Message dm = _m.displayMessage();
    if ((dm.type() == Message::Type::Chat || dm.type() == Message::Type::Normal)
        && d->selfChatEcho.matches(dm.from(), dm.to(), dm.id())) {
        if (_m.forwarded().type() != Forwarding::ForwardedCarbonsSent)
            d->noteSelfChatDelivery(dm.from(), dm.id(), SelfChatEcho::Event::Received);
        return;
    }
    AccountIncomingMessage incoming(_m, metadata);
#ifdef GROUPCHAT
    // Bind the sender before storage checks or asynchronous OpenPGP work.
    // A later occupant of the nick must not inherit a queued delivery.
    if (dm.type() == Message::Type::Groupchat && !dm.from().resource().isEmpty()) {
        if (auto *room = findDialog<GCMainDlg *>(Jid(dm.from().bare()))) {
            using Policy = MucMessageAuthor::Policy;
            const auto policy = room->messageAuthorPolicy();
            QString *visit = nullptr;
            if (!dm.spooled() && (policy == Policy::NonAnonymous || policy == Policy::SemiAnonymous)) {
                auto *contact = findGCContact(dm.from());
                if (contact && contact->status.isAvailable())
                    visit = &contact->messageVisit;
            }
            incoming.mucAuthor = MucMessageAuthor::identify(policy, dm.occupantId(), visit);
        }
    }
#endif

    // check if it's a server message without a from, and set the from appropriately
    if (dm.from().isEmpty()) {
        dm.setFrom(jid().domain());
    }

    // if there is no timestamp in the message, forwarded timestamp will be used
    if (_m.forwarded().isCarbons() && !dm.spooled()) {
        QDateTime ts = _m.forwarded().timeStamp();
        if (ts.isValid())
            dm.setTimeStamp(ts);
    }

    // Discovery is a live plaintext protocol signal, not a replay or a
    // decrypted payload. Do not let it alter the selected method or the message.
    if (d->encryptionController && incoming.isLivePlaintextProtocolMessage()
        && dm.from().bare() != jid().bare()) {
        d->encryptionController->observePlaintextDiscovery(dm.from(), dm.body());
    }

    // Iris keeps encryption metadata scoped to delivery of the decrypted
    // stanza. Ask Psi's application-level controller to verify a newly seen
    // identity without delaying or hiding the already authenticated
    // plaintext message. The prompt itself is queued by the controller.
    if (d->encryptionController) {
        if (const auto *metadata = incoming.liveEncryption()) {
            if (dm.type() == Message::Type::Groupchat)
                d->encryptionController->adoptIncomingMethod(dm.from(), metadata->methodId,
                    EncryptionMethod::XmppStanza | EncryptionMethod::Groupchat);
            d->encryptionController->requestTrustDecision(
                metadata->methodId, metadata->sender, false, findChatDialog(metadata->sender), {},
                *metadata);
        }
    }

    // Pure RTT is transient, including when an unrelated OpenPGP message is
    // waiting for decryption or storage. Never retain live drafts in that queue.
    const auto content = incoming.content();
    if (rttDeliveryLog().isDebugEnabled() && (dm.rtt() || (incoming.encryption && dm.body().isEmpty())))
        qCDebug(rttDeliveryLog) << "intake" << bool(dm.rtt()) << content.normal << content.liveRtt
                                << int(incoming.rttDelivery()) << int(dm.type()) << dm.spooled();
    if (content.liveRtt && !content.normal && dm.xencrypted().isEmpty()) {
        processIncomingMessage(incoming);
        return;
    }

    // Deliver the live component of a mixed stanza or final body immediately
    // through the existing transient route. Ordinary payloads still go through
    // the storage privacy check and cannot replay a stale RTT action later.
    if (auto live = incoming.takeTransientRtt())
        processIncomingMessage(*live);

    // if the sender is already in the queue, then queue this message also
    for (const auto &mi : std::as_const(d->messageQueue)) {
        if (mi.message.from().compare(dm.from())) {
            d->messageQueue.append(incoming);
            return;
        }
    }

    // check to see if message was forwarded from another resource
    if (jid().compare(dm.from(), false)) {
        AddressList oFrom = dm.findAddresses(Address::OriginalFrom);
        AddressList oTo   = dm.findAddresses(Address::OriginalTo);
        if ((oFrom.count() > 0) && (oTo.count() > 0)) {
            // might want to store current values in MessageEvent object
            // replace out the from and to addresses with the original addresses
            dm.setFrom(oFrom.at(0).jid());
            dm.setTo(oTo.at(0).jid());
        }
    }

#ifdef HAVE_PGPUTIL
    // encrypted message?
    if (PGPUtil::instance().pgpAvailable() && !dm.xencrypted().isEmpty()) {
        d->messageQueue.append(incoming);
        processMessageQueue();
        return;
    }
#endif

    processIncomingMessage(incoming);
}

#ifdef WHITEBOARDING
void PsiAccount::wbRequest(const Jid &j, int id)
{
    SxeEvent::Ptr se(new SxeEvent(id, this));
    XMPP::Message m;
    m.setSubject(tr("Whiteboard invitation"));
    m.setFrom(j);
    se->setFrom(j);
    se->setMessage(m);

    // The invitation can be withdrawn or answered on another device before the event is opened.
    const auto weakEvent  = se.toWeakRef();
    auto       connection = std::make_shared<QMetaObject::Connection>();
    *connection
        = connect(d->wbManager, &WbManager::requestCancelled, this, [this, id, weakEvent, connection](int cancelled) {
              if (cancelled != id)
                  return;
              disconnect(*connection);
              QTimer::singleShot(0, this, [this, weakEvent] {
                  if (const auto event = weakEvent.toStrongRef())
                      eventQueue()->dequeue(event);
              });
          });
    handleEvent(se, IncomingStanza);
}
#endif

static bool siblingChat(const Message &message, const Jid &owner)
{
    const auto dm = message.displayMessage();
    const auto type = message.forwarded().type();
    const bool direct = type == Forwarding::ForwardedNone || type == Forwarding::ForwardedMessage;
    return (direct || message.forwarded().isCarbons())
        && (dm.type() == Message::Type::Chat || dm.type() == Message::Type::Normal)
        && !message.mamResult().isValid() && message.decryptionFailure() == Message::DecryptionFailure::None
        && dm.decryptionFailure() == Message::DecryptionFailure::None
        && !dm.hasMUCUser() && (!dm.body().isEmpty() || dm.containsHTML() || MessageForward::hasQuote(dm)
                                || MessageFileShares::hasFileShares(dm))
        && SelfChatEcho::sibling(owner, dm.from(), dm.to(), direct);
}

/**
 * Handles the passed Message \param m. Also message's type could be modified
 * here, if certain options are set.
 *
 * TODO: Generalize option.incomingAs and PsiOptions::singleMessagesEnabled()
 * processing in one common function that could be applied to the messages
 * loaded from the event queue, and settings were changed prior to that.
 */
void PsiAccount::checkLocalMessage(const AccountIncomingMessage &incoming, std::function<void(bool)> finished)
{
    if (!edb()) {
        QTimer::singleShot(1000, this, [this, incoming, finished] { checkLocalMessage(incoming, finished); });
        return;
    }
    const auto message = incoming.message.displayMessage();
    if (!(edb()->features() & EDB::LocalDeletion)
        || (message.type() != Message::Type::Chat && message.type() != Message::Type::Normal)
        || findGCContact(message.from()) || message.hasMUCUser()) {
        finished(false);
        return;
    }
    const bool local = incoming.message.forwarded().type() == Forwarding::ForwardedCarbonsSent
        || siblingChat(incoming.message, d->client->jid())
        || (message.from().compare(jid(), false) && !message.to().compare(jid(), false));
    const auto peer = local && !message.to().isEmpty() ? message.to().bare() : message.from().bare();
    if (peer.isEmpty()) {
        finished(false);
        return;
    }
    const HistoryArchive::Key key { id(), jid().bare(), peer, false };
    edb()->requestLocalSuppression(
        key, HistoryMessageExtras::identity(message, local), this, [this, incoming, finished](bool hidden, bool ok) {
            if (!ok) {
                // Preserve the incoming delivery while storage is unavailable.
                // Never turn a failed privacy check into permission to display.
                QTimer::singleShot(1000, this, [this, incoming, finished] { checkLocalMessage(incoming, finished); });
                return;
            }
            finished(hidden);
        });
}

void PsiAccount::processIncomingMessage(const AccountIncomingMessage &incoming, bool suppressionChecked)
{
    const Message &_m          = incoming.message;
    bool           selfMessage = _m.forwarded().type() == Forwarding::ForwardedCarbonsSent;
    Message        dm          = _m.displayMessage();
    const auto content          = incoming.content();
    if (!content.normal && !content.liveRtt)
        return;
    // Pure RTT is ephemeral and has no history identity to suppress. Do not
    // queue it behind storage retries; mixed stanzas retain normal privacy checks.
    if (!suppressionChecked && content.normal) {
        checkLocalMessage(incoming, [this, incoming](bool hidden) {
            if (!hidden)
                processIncomingMessage(incoming, true);
        });
        return;
    }

#ifdef GROUPCHAT
    if (incoming.isRoomDecline()) {
        if (auto *room = findDialog<GCMainDlg *>(dm.from())) {
            const auto decline = dm.mucDecline();
            const auto contact = decline.from().bare();
            room->appendSysMsg(decline.reason().isEmpty()
                                   ? tr("%1 declined your invitation.").arg(contact)
                                   : tr("%1 declined your invitation. Reason: %2").arg(contact, decline.reason()),
                               true);
            return;
        }
        if (dm.body().isEmpty())
            return;
    }
#endif

    // skip headlines?
    if (dm.type() == Message::Type::Headline
        && PsiOptions::instance()->getOption("options.messages.ignore-headlines").toBool())
        return;

    if (dm.type() != Message::Type::Error && dm.getForm().registrarType() == "urn:xmpp:captcha") {
        CaptchaChallenge challenge(dm);
        if (challenge.isValid()) {
            if (selfMessage) {
                return;
            }
            QWidget    *pw      = nullptr;
            MUCJoinDlg *joinDlg = nullptr;
            if (dm.from().resource().isEmpty()) {
                pw = findDialog<GCMainDlg *>(dm.from());
                if (!pw) {
                    joinDlg = findDialog<MUCJoinDlg *>(dm.from());
                    pw      = joinDlg;
                }
            }
            if (!pw) {
                pw = findChatDialog(dm.from());
            }
            // it's possible there is no any related dialog. like registration form?
            CaptchaDlg *dlg = new CaptchaDlg(pw, dm.from(), dm.body(), challenge, this);
            if (joinDlg) {
                connect(dlg, &CaptchaDlg::rejected, joinDlg, &MUCJoinDlg::reject);
            }
            dlg->show();
            bringToFront(dlg);
            return;
        }
    }

#ifdef GROUPCHAT
    if (dm.type() == Message::Type::Groupchat) {
        MessageEvent::Ptr me(new MessageEvent(_m, this));
        me->setMucAuthor(incoming.mucAuthor);
        me->setOriginLocal(false);
        handleEvent(me, IncomingStanza);
        return;
    }
#endif

    const bool sibling = siblingChat(_m, d->client->jid());
    const auto key = sibling ? SelfChatEcho::siblingKey(dm.from(), dm.originId(), dm.id()) : QString();
    const bool received = sibling && (d->selfChatEcho.consumeEnvelope(key) || !selfMessage);
    if (sibling && d->selfChatEcho.seen(key)) {
        if (received)
            d->projectDelivery(dm.from(), d->selfChatEcho.takeDelivery(key));
        return;
    }
    Jid                   dj = _m.displayJid();
    QList<UserListItem *> ul;
    if (!selfMessage) {
        ul = findRelevant(dj);
        if (content.normal && dm.type() != Message::Type::Error && !ul.isEmpty()) {
            if (dm.type() == Message::Type::Chat)
                ul.first()->setLastMessageType(1);
            else
                ul.first()->setLastMessageType(0);
        }
    }

    Message m   = _m;
    Message dm2 = m.displayMessage();

    // smartchat: try to match up the incoming event to an existing chat
    // (prior to 0.9, m.from() always contained a resource)
    ChatDlg *c;

    // ignore events from non-roster JIDs?
    if (!selfMessage && ul.isEmpty()
        && PsiOptions::instance()->getOption("options.messages.ignore-non-roster-contacts").toBool()) {
        if (PsiOptions::instance()->getOption("options.messages.exclude-muc-from-ignore").toBool()) {
#ifdef GROUPCHAT
            GCMainDlg *w = findDialog<GCMainDlg *>(Jid(_m.from().bare()));
            if (!w) {
                return;
            }
#endif
        } else {
            return;
        }
    }


    const bool roomPrivate = AccountIncomingMessage::isMarkedRoomPrivate(m) || isRoomPrivatePeer(dj);
    if (!roomPrivate)
        dj = ul.isEmpty() ? Jid(dj.bare()) : ul.first()->jid();

    /*c = findChatDialog(j);
    if(!c)
        c = findChatDialog(m.from().full());*/

    if (dm2.type() == Message::Type::Error) {
        if (selfMessage)
            return;
        m = incoming.errorNotice();
        m.setBody(tr("Message error: %1").arg(m.body()));
    } else {
        // only toggle if not an invite or body is not empty
        if (_m.invite().isEmpty() && (!_m.body().isEmpty() || MessageForward::hasQuote(_m))
            && _m.mucInvites().isEmpty()
            && _m.rosterExchangeItems().isEmpty())
            toggleSecurity(dj, _m.wasEncrypted());

        // A live direct message can establish or restore the outgoing method.
        // Base the choice on the successful decryption result.
        if (d->encryptionController && !roomPrivate && (!selfMessage || sibling)
            && !groupchats().contains(dj.bare())
            && _m.invite().isEmpty() && _m.mucInvites().isEmpty() && _m.rosterExchangeItems().isEmpty()) {
            const bool followPeer
                = PsiOptions::instance()->getOption(PsiEncryptionController::FollowPeerOption, true).toBool();
            // A sent carbon may be the only usable copy from our other device.
            const auto method = selfMessage
                ? AccountIncomingMessage(dm, incoming.encryption ? &*incoming.encryption : nullptr)
                      .directReplyMethod(followPeer, d->client->jid())
                : incoming.directReplyMethod(followPeer, d->client->jid());
            if (method) {
                if (method->isEmpty()) {
                    if (!d->encryptionController->selectedMethod(dj).isEmpty())
                        d->encryptionController->setSelectedMethod(dj, {});
                } else if (!dm.hasMUCUser() && !findGCContact(dm.from())) {
                    d->encryptionController->adoptIncomingMethod(dj, *method, EncryptionMethod::XmppStanza);
                }
            }
        }

        // Roster item exchange
        if (!_m.forwarded().isCarbons() && !_m.rosterExchangeItems().isEmpty()) {
            RosterExchangeEvent::Ptr ree(new RosterExchangeEvent(dj, _m.rosterExchangeItems(), _m.body(), this));
            handleEvent(ree, IncomingStanza);
            return;
        }

        // change the type?
        if (content.normal && dm2.type() != Message::Type::Headline && dm2.invite().isEmpty()
            && dm2.mucInvites().isEmpty()) {
            const QString type
                = PsiOptions::instance()->getOption("options.messages.force-incoming-message-type").toString();
            if (type == "message")
                dm2.setType(Message::Type::Normal);
            else if (type == "chat")
                dm2.setType(Message::Type::Chat);
            else if (type == "current-open") {
                c                = nullptr;
                const auto &dlgs = findChatDialogs(dj, roomPrivate);
                for (ChatDlg *cl : dlgs) {
                    if (cl->autoSelectContact() || cl->jid().resource().isEmpty()
                        || m.from().resource() == cl->jid().resource()) {
                        c = cl;
                        break;
                    }
                }
                if (c != nullptr && !c->isHidden())
                    dm2.setType(Message::Type::Chat);
                else
                    dm2.setType(Message::Type::Normal);
            }
        }

        // urls or subject on a chat message?  convert back to regular message
        // if(m.type() == "chat" && (!m.urlList().isEmpty() || !m.subject().isEmpty()))
        //    m.setType("");

        if (dm2.messageReceipt() == ReceiptRequest
            && PsiOptions::instance()->getOption("options.ui.notifications.send-receipts").toBool()) {
            UserListItem *u;
            if (dj.compare(d->self.jid(), false) || groupchats().contains(dj.bare())
                || (!d->loginStatus.isInvisible() && (u = d->userList.find(dj))
                    && (u->subscription().type() == Subscription::To
                        || u->subscription().type() == Subscription::Both))) {
                incoming.sendReceipt(
                    d->client, [guard = QPointer<PsiAccount>(this)](const Message &receipt,
                                                                    const QString &fingerprint) {
                        if (guard)
                            guard->finishSentMessage(receipt, true, fingerprint);
                    });
            }
        }

        // JMI messages are protocol signalling, not chat events. Process
        // ordinary message receipts above, but do not put the signalling
        // stanza itself into the user's message/event queue.
        if (dm2.jingleMessageInitiation().isValid())
            return;
    }

    const auto ciphertextIdentity = incoming.encryption
        ? HistoryArchive::ciphertextIdentity(incoming.encryption->methodId, incoming.encryption->ciphertextFingerprint)
        : QString();
    MessageEvent::Ptr me(new MessageEvent(m, this, ciphertextIdentity));
    me->setOriginLocal(selfMessage || sibling);
    if (sibling)
        d->selfChatEcho.rememberSibling(key, dm.id());
    handleEvent(me, IncomingStanza, &incoming, !content.normal);
    if (received)
        d->projectDelivery(dm.from(), d->selfChatEcho.takeDelivery(key));
}

void PsiAccount::client_subscription(const Jid &j, const QString &str, const QString &nick)
{
    // if they remove our subscription, then we lost presence
    if (str == "unsubscribed") {
        UserListItem *u = d->userList.find(j);
        if (u)
            simulateContactOffline(u);
    }

    AuthEvent::Ptr ae(new AuthEvent(j, str, this));
    ae->setTimeStamp(QDateTime::currentDateTime());
    ae->setNick(nick);
    handleEvent(ae, IncomingStanza);
}

void PsiAccount::client_debugText(const QString &txt)
{
    Q_UNUSED(txt);
    // printf("%s\n", qPrintable(txt));
    // fflush(stdout);
}

#ifdef GOOGLE_FT
void PsiAccount::incomingGoogleFileTransfer(GoogleFileTransfer *ft)
{
    if (QMessageBox::information(0, tr("Incoming file"),
                                 QString(tr("Do you want to accept %1 (%2 kb) from %3?"))
                                     .arg(ft->fileName())
                                     .arg((float)ft->fileSize() / 1000)
                                     .arg(ft->peer().full()),
                                 QMessageBox::Yes, QMessageBox::No | QMessageBox::Default | QMessageBox::Escape,
                                 QMessageBox::NoButton)
        == QMessageBox::Yes) {
        GoogleFileTransferProgressDialog *d = new GoogleFileTransferProgressDialog(ft);
        d->show();
        ft->accept();
    } else
        ft->reject();
}
#endif

void PsiAccount::client_incomingFileTransfer()
{
#ifdef FILETRANSFER
    FileTransfer *ft = d->client->fileTransferManager()->takeIncoming();
    if (!ft)
        return;

    /*printf("psiaccount: incoming file transfer:\n");
    printf("  From: [%s]\n", ft->peer().full().latin1());
    printf("  Name: [%s]\n", ft->fileName().latin1());
    printf("  Size: %d bytes\n", ft->fileSize());*/

    FileEvent::Ptr fe(new FileEvent(ft->peer().full(), ft, this));
    fe->setTimeStamp(QDateTime::currentDateTime());
    handleEvent(fe, IncomingStanza);
#endif
}

void PsiAccount::client_incomingJingle(Jingle::Session *session)
{
    if (!session)
        return;
#ifdef WHITEBOARDING
    if (d->wbManager && d->wbManager->incomingSession(session))
        return;
#endif
    QString ns = session->preferredApplication();
#ifdef FILETRANSFER
    if (ns == Jingle::FileTransfer::NS) {
        if (session->allApplicationTypes().size() > 1) {
            // file transfer dialog understands only file transfers..
            session->terminate(XMPP::Jingle::Reason::GeneralError, "FileTransfer is not compatible with anything else");
            return;
        }

        if (!psi()->fileSharingManager()->answerFileRequest(session, this)) {
            FileEvent::Ptr fe(new FileEvent(session->peer().full(), session, this));
            fe->setTimeStamp(QDateTime::currentDateTime());
            handleEvent(fe, IncomingStanza);
        }
    }
#endif
}

FileSharingDeviceOpener *PsiAccount::fileSharingDeviceOpener() const { return d->fileSharingDeviceOpener; }

void PsiAccount::reconnect()
{
    if (doReconnect && !d->stream && !d->loginInProgress && !isDisconnecting) {
        // printf("PsiAccount: [%s] reconnecting...\n", name().latin1());
        const auto generation = d->connectionGeneration;
        emit       reconnecting();
        // A reconnecting handler can cancel the retry or start it itself.
        if (generation == d->connectionGeneration && doReconnect && !d->stream && !isDisconnecting)
            login();
    }
}

Status PsiAccount::status() const { return d->loginStatus; }

Status PsiAccount::loggedOutStatus() { return Status(Status::Offline, tr("Logged out"), 0); }

void PsiAccount::setStatus(const Status &_s, bool withPriority, bool isManualStatus, const PresetPresence &presence)
{
    Status s = _s;
    if (isServerless() && (!s.isAvailable() || s.isInvisible())) {
        d->serverlessRestartStatus.reset();
        s = Status(Status::Offline);
    }
    if (!withPriority)
        s.setPriority(d->acc.defaultPriority(s));

    if (isManualStatus) {
        d->pendingPresence = s.isAvailable() && !s.isInvisible() && !isServerless() ? presence : PresetPresence { };
        d->setManualStatus(s);

        if (s.isAvailable()
            && (d->acc.lastStatus.type() != s.type() || d->acc.lastStatus.status() != s.status()
                || d->acc.lastStatusWithPriority != withPriority
                || (withPriority && d->acc.lastStatus.priority() != s.priority()))) {
            // Persist manual changes even if the process does not exit cleanly.
            d->acc.lastStatus             = s;
            d->acc.lastStatusWithPriority = withPriority;
            emit updatedAccount();
        }
    }

    // Block all transports' contacts' status change popups from popping
    {
        for (const auto &i : std::as_const(d->acc.roster)) {
            if (i.jid().node().isEmpty() /*&& i.jid().resource() == "registered"*/) // it is very likely then,
                                                                                    // that it's transport
                new BlockTransportPopup(d->blockTransportPopupList,
                                        i.jid()); // FIXME this code looks like a source for memory leak
        }
    }

    d->loginStatus       = s;
    d->loginWithPriority = withPriority;

    if (s.isAvailable()) {
        // if we are in the process of disconnecting, then do nothing.
        //   the desired status will be noted in loginStatus for
        //   reconnect
        if (isDisconnecting) {
            if (isServerless()) {
                d->serverlessRestartStatus = s;
                qCDebug(serverlessLifecycleLog) << "queued online status while disconnecting";
            }
            return;
        }

        // if client is not active then attempt to login
        if (!isActive()) {
            // iris will anyway ask for credentials. no need to ask eplicitly.
            /*if (!d->acc.opt_pass && !d->acc.storeSaltedHashedPassword) {
                passwordPrompt();
            }
            else*/
            login();
        }

        // change status
        else {
            if (isServerless() && d->serverless) {
                setStatusActual(s);
                return;
            }
            if (!isConnected()) {
                cleanupStream();
                v_isActive = false;
                login();
            }
            if (rosterDone) {
                setStatusDirect(s, withPriority);
            }

            if (s.isInvisible()) { //&&Pass invis to transports KEVIN
                // this is a nasty hack to let the transports know we're invisible, since they get an offline
                // packet when we go invisible
                for (UserListItem *u : std::as_const(d->userList)) {
                    if (u->isTransport()) {
                        JT_Presence *j = new JT_Presence(d->client->rootTask());
                        j->pres(u->jid(), s);
                        j->go(true);
                    }
                }
            }
        }
    } else {
        if (isActive())
            logout(false, s);
    }
}

void PsiAccount::showStatusDialog(const QString &presetName)
{
    StatusPreset preset;
    preset.fromOptions(PsiOptions::instance(), presetName);
    Status        status(preset.status(), preset.message(),
                  preset.priority().hasValue() ? preset.priority().value() : this->status().priority());
    StatusSetDlg *w = new StatusSetDlg(this, status, preset.priority().hasValue());
    w->selectPreset(presetName);
    connect(w, &StatusSetDlg::set, this, &PsiAccount::setStatus);
    w->show();
}

int PsiAccount::defaultPriority(const XMPP::Status &s) { return d->acc.defaultPriority(s); }

/**
 * @brief PsiAccount::passwordPrompt
 * @return true if proceeded with login.
 */
bool PsiAccount::passwordPrompt()
{
    const auto generation = d->connectionGeneration;
    PassDialog dialog(d->jid.full());
    dialog.setSavePassword(d->acc.opt_pass);

    if (dialog.exec() == QDialog::Accepted && generation == d->connectionGeneration && !dialog.password().isEmpty()) {
        d->acc.pass     = dialog.password();
        d->acc.opt_pass = dialog.savePassword();
        savePassword();
        return true;
    }
    return false;
}

void PsiAccount::forgetFastToken()
{
#ifdef PSI_FAST_KEYCHAIN
    if (d->fastToken)
        d->fastToken->invalidate();
    else if (!d->acc.jid.isEmpty() && !QUuid(d->acc.id).isNull())
        AccountFastToken::forget(AccountFastToken::key(d->acc.id, Jid(d->acc.jid).bare()));
#endif
}

void PsiAccount::savePassword()
{
#ifdef HAVE_KEYCHAIN
    if (!isKeychainEnabled() || !d->acc.opt_pass) {
        return;
    }
    auto pwJob = new QKeychain::WritePasswordJob(QLatin1String("xmpp"), this);
    pwJob->setTextData(d->acc.pass);
    pwJob->setKey(d->jid.bare());
    pwJob->setAutoDelete(true);
    const auto generation = d->connectionGeneration;
    connect(pwJob, &QKeychain::Job::finished, this, [this, generation](QKeychain::Job *job) {
        if (generation != d->connectionGeneration)
            return;
        if (job->error() != QKeychain::NoError) {
            qWarning("Failed to save password in keyring manager");
            if (job->error() > QKeychain::AccessDeniedByUser) { // unrecoverable
                PsiOptions::instance()->setOption("options.keychain.enabled", false);
            }
            return;
        }
#ifdef PSI_FAST_KEYCHAIN
        if (d->fastToken)
            d->fastToken->passwordSaved();
#endif
        d->acc.opt_pass = false;
        d->acc.pass.clear();
        emit updatedAccount(); // to rewrite accounts.xml
    });
    pwJob->start();
#endif
}

/**
 * @brief Loads bits of binary either from babManager cache or from remote entity if no in cache
 * @param jid - jid of remote entity
 * @param cid - cache item id / bob hash
 * @param callback - accepts data and content-type. null data means failure
 */
void PsiAccount::loadBob(const Jid &jid, const QString &cid, QObject *context,
                         std::function<void(bool success, const QByteArray &, const QByteArray &)> callback)
{
    JT_BitsOfBinary *task = new JT_BitsOfBinary(d->client->rootTask());
    QObject::connect(task, &JT_BitsOfBinary::finished, context, [task, callback]() {
        if (task->success()) {
            callback(true, task->data().data(), task->data().type().toLatin1());
        } else {
            callback(false, QByteArray(), QByteArray());
        }
    });
    task->get(jid, cid);
    task->go(true);
}

void PsiAccount::setStatusDirect(const Status &_s, bool withPriority)
{
    Status s = _s;
    if (!withPriority)
        s.setPriority(defaultPriority(s));

    if (d->reconnectConnection) {
        // If we reconnect once and got here, user chosen status and we must stop reconnecting
        QObject::disconnect(d->reconnectConnection);
        d->reconnectConnection = QMetaObject::Connection();
    }

    // send presence
    setStatusActual(s);
}

void PsiAccount::setStatusActual(const Status &_s)
{
    if (isServerless()) {
        if (!_s.isAvailable() || _s.isInvisible()) {
            logout(false, loggedOutStatus());
            return;
        }
        d->loginStatus = _s;
        d->client->setPresence(_s);
        if (isConnected()) {
            const bool initial = !presenceSent;
            presenceSent       = true;
            stateChanged();
            if (initial)
                sentInitialPresence();
        }
        return;
    }
    const Status s = _s;
    if (!presenceSent)
        simulateRosterOffline();

    d->loginStatus = s;
    d->client->setPresence(d->ownAvatar.forPresence(s));
    if (presenceSent) {
        stateChanged();
    } else {
        presenceSent = true;
        stateChanged();
        sentInitialPresence();

        clearCurrentConnectionError();
    }
    publishPresetPresence();
}

void PsiAccount::publishPresetPresence()
{
    if (!loggedIn() || !d->pepAvailable || !serverInfoManager()->hasPEP() || d->loginStatus.isInvisible())
        return;
    auto pending = std::exchange(d->pendingPresence, PresetPresence { });
    if (pending.mood)
        publishPep(pending.mood->toXml(*client()->doc()));
    if (pending.activity)
        publishPep(pending.activity->toXml(*client()->doc()));
}

bool PsiAccount::noPopup() const { return d->noPopup(UserAction); }

void PsiAccount::sentInitialPresence()
{
    if (d->health)
        d->health->enable(d->acc.opt_keepAlive);
    QTimer::singleShot(15000, this, SLOT(enableNotifyOnline()));
    d->displayedSync->start();
}

void PsiAccount::capsChanged(const Jid &j)
{
    if (!loggedIn())
        return;

    CapsManager *cm      = d->client->capsManager();
    QString      name    = cm->clientName(j);
    QString      version = (name.isEmpty() ? QString() : cm->clientVersion(j));
    QString      os;

    if (!name.isEmpty()) {
        version = cm->clientVersion(j);
        os      = cm->osVersion(j);
    }

    const auto &items = findRelevant(j);
    for (UserListItem *u : items) {
        UserResourceList::Iterator rit   = u->userResourceList().find(j.resource());
        bool                       found = !(rit == u->userResourceList().end());
        if (!found)
            continue;
        (*rit).setClient(name, version, os);
        cpUpdate(*u);
    }
}

void PsiAccount::tuneStopped()
{
    if (loggedIn()) {
        publishTune(Tune());
    }
}

void PsiAccount::tunePlaying(const Tune &tune)
{
    if (loggedIn() && PsiOptions::instance()->getOption("options.extended-presence.tune.publish").toBool()) {
        publishTune(tune);
    }
}

void PsiAccount::publishTune(const Tune &tune)
{
    QDomDocument *doc = d->client->rootTask()->doc();
    QDomElement   t   = doc->createElementNS("http://jabber.org/protocol/tune", "tune");
    if (!tune.artist().isEmpty())
        t.appendChild(textTag(doc, "artist", tune.artist()));
    if (!tune.name().isEmpty())
        t.appendChild(textTag(doc, "title", tune.name()));
    if (!tune.album().isEmpty())
        t.appendChild(textTag(doc, "source", tune.album()));
    if (!tune.track().isEmpty())
        t.appendChild(textTag(doc, "track", tune.track()));
    if (tune.time() != 0)
        t.appendChild(textTag(doc, "length", QString::number(tune.time())));

    d->lastTune = tune;
    publishPep(t);
}

void PsiAccount::setAutoAwayStatus(AutoAway status) { d->setAutoAway(status); }

void PsiAccount::playSound(PsiAccount::SoundType _onevent)
{
    int onevent = static_cast<int>(_onevent);
    if (onevent < 0) {
        return;
    }

    QString str;
    switch (onevent) {
    case eMessage:
        str = PsiOptions::instance()->getOption("options.ui.notifications.sounds.incoming-message").toString();
        break;
    case eChat1:
        str = PsiOptions::instance()->getOption("options.ui.notifications.sounds.new-chat").toString();
        break;
    case eChat2:
        str = PsiOptions::instance()->getOption("options.ui.notifications.sounds.chat-message").toString();
        break;
    case eGroupChat:
        str = PsiOptions::instance()->getOption("options.ui.notifications.sounds.groupchat-message").toString();
        break;
    case eHeadline:
        str = PsiOptions::instance()->getOption("options.ui.notifications.sounds.incoming-headline").toString();
        break;
    case eSystem:
        str = PsiOptions::instance()->getOption("options.ui.notifications.sounds.system-message").toString();
        break;
    case eOnline:
        str = PsiOptions::instance()->getOption("options.ui.notifications.sounds.contact-online").toString();
        break;
    case eOffline:
        str = PsiOptions::instance()->getOption("options.ui.notifications.sounds.contact-offline").toString();
        break;
    case eSend:
        str = PsiOptions::instance()->getOption("options.ui.notifications.sounds.outgoing-chat").toString();
        break;
    case eIncomingFT:
        str = PsiOptions::instance()->getOption("options.ui.notifications.sounds.incoming-file-transfer").toString();
        break;
    case eFTComplete:
        str = PsiOptions::instance()->getOption("options.ui.notifications.sounds.completed-file-transfer").toString();
        break;
    case eIncomingCall:
        str = PsiOptions::instance()->getOption("options.ui.notifications.sounds.incoming-call").toString();
        break;
    case eOutgoingCall:
        str = PsiOptions::instance()->getOption("options.ui.notifications.sounds.outgoing-call").toString();
        break;
    default:
        Q_ASSERT(false);
    }

    if (str.isEmpty())
        return;

    XMPP::Status::Type s = XMPP::Status::Offline;
    if (loggedIn())
        s = d->lastManualStatus().type();

    if (s == XMPP::Status::DND)
        return;

    // no away sounds?
    if (PsiOptions::instance()->getOption("options.ui.notifications.sounds.silent-while-away").toBool()
        && (s == STATUS_AWAY || s == STATUS_XA))
        return;

    d->psi->playSound(str);
}

QString PsiAccount::localHostName()
{
    QString hostname = QHostInfo::localHostName();
    int     i        = hostname.indexOf('.');
    if (i != -1)
        return hostname.left(hostname.indexOf('.'));
    else
        return hostname;
}

bool PsiAccount::validRosterExchangeItem(const RosterExchangeItem &item)
{
    if (item.action() == RosterExchangeItem::Add) {
        return (d->client->roster().find(item.jid(), true) == d->client->roster().end());
    } else if (item.action() == RosterExchangeItem::Delete) {
        LiveRoster::ConstIterator i = d->client->roster().find(item.jid(), true);
        if (i == d->client->roster().end())
            return false;

        for (const QString &group : item.groups()) {
            if (!(*i).groups().contains(group))
                return false;
        }
        return true;
    } else if (item.action() == RosterExchangeItem::Modify) {
        // TODO
        return false;
    }
    return false;
}

ChatDlg *PsiAccount::findChatDialog(const Jid &jid, bool compareResource) const
{
    return findDialog<ChatDlg *>(jid, compareResource);
}

ChatDlg *PsiAccount::findChatDialogEx(const Jid &jid) const
{
    // Room resources are different people, including for sent carbons.
    if (d->groupchats.contains(jid.bare()) || isRoomPrivatePeer(jid))
        return findChatDialog(jid);
    for (auto *chat : findChatDialogs(jid, false)) {
        if (!isRoomPrivatePeer(chat->jid()))
            return chat;
    }
    return nullptr;
}

QList<ChatDlg *> PsiAccount::findChatDialogs(const Jid &jid, bool compareResource) const
{
    return findDialogs<ChatDlg *>(jid, compareResource);
}

QList<PsiContact *> PsiAccount::activeContacts() const
{
    QList<PsiContact *> ret;
    for (PsiContact *pc : contactList()) {
        if (pc->isActiveContact()) {
            ret.append(pc);
        }
    }
    return ret;
}

QWidget *PsiAccount::findDialog(const QMetaObject &mo, const Jid &jid, bool compareResource) const
{
    return d->findDialog(mo, jid, compareResource);
}

void PsiAccount::findDialogs(const QMetaObject &mo, const Jid &jid, bool compareResource, QList<void *> *list) const
{
    d->findDialogs(mo, jid, compareResource, list);
}

void PsiAccount::findDialogs(const QMetaObject &mo, QList<void *> *list) const { d->findDialogs(mo, list); }

void PsiAccount::dialogRegister(QWidget *w, const Jid &j) { d->dialogRegister(w, j); }

void PsiAccount::dialogUnregister(QWidget *w) { d->dialogUnregister(w); }

void PsiAccount::deleteAllDialogs()
{
    delete d->xmlConsole;
    d->xmlConsole = nullptr;
    d->deleteDialogList();
}

bool PsiAccount::checkConnected(QWidget *par)
{
    if (!isAvailable()) {
        QMessageBox::information(par, CAP(tr("Error")), tr("You must be connected to the server in order to do this."));
        return false;
    }

    return true;
}

void PsiAccount::modify() { d->doModify(); }

void PsiAccount::reconfigureFTManager()
{
#ifdef FILETRANSFER
    d->client->fileTransferManager()->setDisabled(S5BManager::ns(),
                                                  d->acc.ibbOnly); // TODO more stream types?
    d->client->jingleS5BManager()->setUserProxy(d->acc.dtProxy);
#endif
}

void PsiAccount::changeVCard() { actionInfo(d->jid, false); }

void PsiAccount::changePW()
{
    if (!checkConnected()) {
        return;
    }

    ChangePasswordDlg *w = findDialog<ChangePasswordDlg *>();
    if (w) {
        bringToFront(w);
    } else {
        w = new ChangePasswordDlg(this);
        w->show();
    }
}

void PsiAccount::showXmlConsole(const QString &filterJid)
{
    if (!d->xmlConsole) {
        d->xmlConsole = new XmlConsole(this);
    }
    if (!filterJid.isEmpty())
        d->xmlConsole->showForJid(filterJid);
    bringToFront(d->xmlConsole);
}

void PsiAccount::openAddUserDlg() { openAddUserDlg(QString(), QString(), QString()); }

void PsiAccount::openAddUserDlg(const Jid &jid, const QString &nick, const QString &group)
{
    auto *w = new AddUserDlg(this, jid, nick, group);
    w->show();
}

void PsiAccount::doDisco() { actionDisco(d->jid.domain(), ""); }

void PsiAccount::doWakeup()
{
    if (userAccount().opt_connectAfterSleep) {
        // Should we do this when the network comes up ?
        cleanupStream();
        applyAutoStatus();
    }
}

void PsiAccount::actionDisco(const Jid &j, const QString &node)
{
    DiscoDlg *w = new DiscoDlg(this, j, node);
    connect(w, &DiscoDlg::featureActivated, this, &PsiAccount::featureActivated);
    w->show();
}

void PsiAccount::featureActivated(QString feature, Jid jid, QString node)
{
    Features f(feature);

    if (f.hasRegister())
        actionRegister(jid);
    else if (f.hasSearch())
        actionSearch(jid);
    else if (f.hasGroupchat())
        actionJoin(jid);
    else if (f.hasCommand())
        actionExecuteCommand(jid, node);
    else if (f.hasDisco())
        actionDisco(jid, node);
    else if (f.hasGateway()) {
        if (QMessageBox::question(nullptr, tr("Unregister from %1").arg(jid.bare()), tr("Are you sure?"),
                                  QMessageBox::Yes | QMessageBox::No)
            == QMessageBox::Yes)
            actionUnregister(jid);
    } else if (f.hasVCard())
        actionInfo(jid);
    else if (f.id() == Features::FID_Add) {
        QStringList sl;
        dj_add(jid, QString(), sl, true);
    } else if (f.hasVersion()) {
        actionQueryVersion(jid);
    }
}

void PsiAccount::actionSendStatus(const Jid &jid)
{
    StatusSetDlg *w = new StatusSetDlg(psi(), makeLastStatus(status().type()), lastPriorityNotEmpty());
    w->setJid(jid);
    connect(w, qOverload<const Jid &, const Status &>(&StatusSetDlg::setJid), this,
            [this](const Jid &j, const Status &s) {
                JT_Presence *p = new JT_Presence(client()->rootTask());
                p->pres(j, s);
                p->go(true);
            });
    w->show();
}

void PsiAccount::actionManageBookmarks()
{
    BookmarkManageDlg *dlg = findDialog<BookmarkManageDlg *>();
    if (dlg) {
        bringToFront(dlg);
    } else {
        dlg = new BookmarkManageDlg(this);
        dlg->show();
    }
}

void PsiAccount::actionJoin(const Jid &mucJid, const QString &password)
{
    actionJoin(ConferenceBookmark(QString(), mucJid, ConferenceBookmark::Never, QString(), password), false);
}

void PsiAccount::actionJoin(const ConferenceBookmark &bookmark, bool connectImmediately, bool custom)
{
#ifdef GROUPCHAT
    auto        reason = custom ? MUCJoinDlg::MucCustomJoin : MUCJoinDlg::MucAutoJoin;
    MUCJoinDlg *w      = new MUCJoinDlg(psi(), this);

    if (reason != MUCJoinDlg::MucAutoJoin
        || !PsiOptions::instance()->getOption("options.ui.muc.hide-on-autojoin").toBool())
        w->show();
    w->setJid(bookmark.jid());
    w->setNick(bookmark.nick().isEmpty() ? this->nick() : bookmark.nick());
    w->setPassword(bookmark.password());
    if (connectImmediately) {
        w->doJoin(reason);
    }
#else
    Q_UNUSED(bookmark);
    Q_UNUSED(connectImmediately);
#endif
}

void PsiAccount::stateChanged()
{
    if (loggedIn() && !(d->health && d->health->interrupted())) {
        d->setState(makeSTATUS(status()));
    } else {
        if (isActive()) {
            d->setState(-1);
        } else {
            d->setState(STATUS_OFFLINE);
        }
    }

    emit updatedActivity();
}

void PsiAccount::simulateContactOffline(const XMPP::Jid &contact)
{
    const auto &items = findRelevant(contact);
    for (UserListItem *u : items) {
        simulateContactOffline(u);
    }
}

void PsiAccount::simulateContactOffline(UserListItem *u)
{
    UserResourceList rl = u->userResourceList();
    u->setPresenceError("");
    if (!rl.isEmpty()) {
        for (const auto &r : rl) {
            Jid j = u->jid();
            if (u->isConference()) {
                userListItemUnavailable(u, j, r);
            } else {
                if (u->jid().resource().isEmpty()) {
                    j = j.withResource(r.name());
                }
                client_resourceUnavailable(j, r);
            }
        }
    }
    u->setLastUnavailableStatus(makeStatus(STATUS_OFFLINE, ""));
    u->setLastAvailable(QDateTime());
    cpUpdate(*u);
}

void PsiAccount::simulateRosterOffline()
{
    emit beginBulkContactUpdate();

    notifyOnlineOk = false;
    for (UserListItem *u : std::as_const(d->userList))
        simulateContactOffline(u);

    // self
    {
        UserListItem    *u  = &d->self;
        UserResourceList rl = u->userResourceList();
        for (auto rit = rl.constBegin(); rit != rl.constEnd(); ++rit) {
            Jid j = u->jid();
            if (u->jid().resource().isEmpty()) {
                j = j.withResource((*rit).name());
            }
            u->setPresenceError("");
            client_resourceUnavailable(j, *rit);
        }
    }

    qDeleteAll(d->gcbank);
    d->gcbank.clear();
    emit endBulkContactUpdate();
}

bool PsiAccount::notifyOnline() const { return notifyOnlineOk; }

void PsiAccount::enableNotifyOnline()
{
    if (d->userCounter > 1) {
        QTimer::singleShot(15000, this, SLOT(enableNotifyOnline()));
        d->userCounter = 0;
    } else
        notifyOnlineOk = true;
}

void PsiAccount::itemRetracted(const Jid &j, const QString &n)
{
    // User Tune
    if (n == "http://jabber.org/protocol/tune") {
        // Parse tune
        const auto &items = findRelevant(j);
        for (UserListItem *u : items) {
            // FIXME: try to find the right resource using XEP-33 'replyto'
            // UserResourceList::Iterator rit = u->userResourceList().find(<resource>);
            // bool found = (rit == u->userResourceList().end()) ? false: true;
            // if(found)
            //    (*rit).setTune(tune);
            u->setTune(QString());
            cpUpdate(*u);
        }
    } else if (n == "http://jabber.org/protocol/mood") {
        const auto &items = findRelevant(j);
        for (UserListItem *u : items) {
            u->setMood(Mood());
            cpUpdate(*u);
        }
    } else if (n == "http://jabber.org/protocol/activity") {
        const auto &items = findRelevant(j);
        for (UserListItem *u : items) {
            u->setActivity(Activity());
            cpUpdate(*u);
        }
    } else if (n == "http://jabber.org/protocol/geoloc") {
        // FIXME: try to find the right resource using XEP-33 'replyto'
        // see tune case above
        const auto &items = findRelevant(j);
        for (UserListItem *u : items) {
            u->setGeoLocation(GeoLocation());
            cpUpdate(*u);
        }
    }
}

void PsiAccount::itemPublished(const Jid &j, const QString &n, const PubSubItem &item)
{
    if (n == QLatin1String("http://jabber.org/protocol/nick")) {
        const auto payload = item.payload();
        const auto nick = payload.text().trimmed();
        if (j.compare(d->jid, false) && payload.namespaceURI() == n && payload.localName() == QLatin1String("nick"))
            ownNickEvent(nick, VCardPublication::NickSource::Pep);
        return;
    }
    // User Tune
    if (n == "http://jabber.org/protocol/tune") {
        // Parse tune
        QDomElement element = item.payload();
        QDomElement e;
        QString     tune;

        e = element.firstChildElement("artist");
        if (!e.isNull())
            tune += e.text() + " - ";

        e = element.firstChildElement("title");
        if (!e.isNull())
            tune += e.text();

        const auto &items = findRelevant(j);
        for (UserListItem *u : items) {
            // FIXME: try to find the right resource using XEP-33 'replyto'
            // UserResourceList::Iterator rit = u->userResourceList().find(<resource>);
            // bool found = (rit == u->userResourceList().end()) ? false: true;
            // if(found)
            //    (*rit).setTune(tune);
            u->setTune(tune);
            cpUpdate(*u);
        }
    } else if (n == "http://jabber.org/protocol/mood") {
        Mood        mood(item.payload());
        const auto &items = findRelevant(j);
        for (UserListItem *u : items) {
            u->setMood(mood);
            cpUpdate(*u);
        }
    } else if (n == "http://jabber.org/protocol/activity") {
        Activity    activity(item.payload());
        const auto &items = findRelevant(j);
        for (UserListItem *u : items) {
            u->setActivity(activity);
            cpUpdate(*u);
        }
    } else if (n == "http://jabber.org/protocol/geoloc") {
        // FIXME: try to find the right resource using XEP-33 'replyto'
        // see tune case above
        GeoLocation geoloc(item.payload());
        const auto &items = findRelevant(j);
        for (UserListItem *u : items) {
            u->setGeoLocation(geoloc);
            cpUpdate(*u);
        }
    } else if (VCardFactory::isVCard4Item(n, item.payload())) {
        if (j.compare(d->jid, false)) {
            const VCard4::VCard card(item.payload());
            if (card)
                ownNickEvent(card.nickName().preferred().data.value(0), VCardPublication::NickSource::VCard4);
        }
    }
}

Jid PsiAccount::occupantIdentity(const Jid &address) const
{
    const auto *occupant = findGCContact(address);
    if (!occupant || !occupant->status.isAvailable() || !occupant->status.hasMUCItem())
        return {};
    return occupant->status.mucItem().jid();
}

Jid PsiAccount::realJid(const Jid &j) const
{
    GCContact *c = findGCContact(j);
    if (c) {
        if (c->status.hasMUCItem()) {
            return c->status.mucItem().jid();
        } else {
            return Jid();
        }
    } else {
        return j;
    }
}

QList<UserListItem *> PsiAccount::findRelevant(const Jid &j) const
{
    QList<UserListItem *> list;

    // self?
    if (j.compare(d->self.jid(), false))
        list.append(&d->self);
    else {
        for (UserListItem *u : std::as_const(d->userList)) {
            if (!u->jid().compare(j, false))
                continue;

            if (!u->jid().resource().isEmpty()) {
                if (u->jid().resource() != j.resource())
                    continue;
            } else {
                // skip status changes from muc participants
                // if the MUC somehow got into userList.
                if (isRoomPrivatePeer(j))
                    continue;
            }
            list.append(u);
        }
    }

    return list;
}

UserListItem *PsiAccount::findFirstRelevant(const Jid &j) const
{
    QList<UserListItem *> list = findRelevant(j);
    if (list.isEmpty())
        return nullptr;
    else
        return list.first();
}

PsiContact *PsiAccount::selfContact() const { return d->selfContact; }

const QList<PsiContact *> &PsiAccount::contactList() const { return d->contacts; }

int PsiAccount::onlineContactsCount() const { return d->onlineContactsCount; }

PsiContact *PsiAccount::findContact(const Jid &jid) const { return d->findContact(jid); }

UserListItem *PsiAccount::find(const Jid &j) const
{
    UserListItem *u;
    if (j.compare(d->self.jid()))
        u = &d->self;
    else
        u = d->userList.find(j);

    return u;
}

void PsiAccount::cpUpdate(const UserListItem &u, const QString &rname, bool fromPresence)
{
    PsiEvent::Ptr e = d->eventQueue->peek(u.jid());

    if (e) {
        profileSetAlert(u.jid(), PsiIconset::instance()->event2icon(e));
    } else {
        profileClearAlert(u.jid());
    }

    profileUpdateEntry(u);
    emit updateContact(u);
    Jid  j = u.jid();
    if (!rname.isEmpty())
        j = j.withResource(rname);
    emit updateContact(j);
    emit updateContact(j, fromPresence);
    d->psi->updateContactGlobal(this, j);
}

EventDlg *PsiAccount::createEventDlg(const Jid &j)
{
    EventDlg *w = new EventDlg(j, this, true);
    connect(w, &EventDlg::aReadNext, this, qOverload<const Jid &>(&PsiAccount::processReadNext));
    connect(w, &EventDlg::aChat, this, &PsiAccount::actionOpenChat2);
    connect(w, &EventDlg::aReply, this,
            qOverload<const Jid &, const QString &, const QString &, const QString &>(&PsiAccount::dj_replyMessage));
    connect(w, &EventDlg::aAuth, this, &PsiAccount::ed_addAuth);
    connect(w, &EventDlg::aDeny, this, &PsiAccount::ed_deny);
    connect(w, &EventDlg::aHttpConfirm, this, &PsiAccount::dj_confirmHttpAuth);
    connect(w, &EventDlg::aHttpDeny, this, &PsiAccount::dj_denyHttpAuth);
    connect(w, &EventDlg::aRosterExchange, this, &PsiAccount::dj_rosterExchange);
    connect(d->psi, &PsiCon::emitOptionsUpdate, w, &EventDlg::optionsUpdate);
    connect(this, qOverload<const Jid &>(&PsiAccount::updateContact), w, &EventDlg::updateContact);
    connect(w, &EventDlg::aFormSubmit, this, &PsiAccount::dj_formSubmit);
    connect(w, &EventDlg::aFormCancel, this, &PsiAccount::dj_formCancel);
    return w;
}

ChatDlg *PsiAccount::ensureChatDlg(const Jid &j)
{
    /*ChatDlg *c = findChatDialog(j);*/
    ChatDlg *c = findChatDialogEx(j);
    if (!c) {
        // create the chatbox
        c = ChatDlg::create(j, this, d->tabManager);
        connect(c, &ChatDlg::aSend, this, [this, c](XMPP::Message &msg, const MessageEvent::Ptr &delivery) {
            dj_sendMessage(msg, true, c->encryptionSession(), c->encryptionMethodId(), delivery);
        });
        connect(c, &ChatDlg::messagesRead, this, &PsiAccount::chatMessagesRead);
        connect(c, &ChatDlg::aInfo, this, [this](const XMPP::Jid &jid) { actionInfo(jid); });
        connect(c, &ChatDlg::aHistory, this, &PsiAccount::actionHistory);
        connect(c, &ChatDlg::aFile, this, [this](const XMPP::Jid &jid) { sendFiles(jid); });
        // A resource chosen in the chat is called as is; otherwise all of the contact's devices ring.
        connect(c, &ChatDlg::aVoice, this, [this, c](const XMPP::Jid &jid) {
            c->autoSelectContact() ? actionVoice(jid) : actionVoiceSpecific(jid);
        });
        connect(c, &ChatDlg::aWhiteboard, this, [this, c](const XMPP::Jid &jid) {
            c->autoSelectContact() ? actionOpenWhiteboard(jid) : actionOpenWhiteboardSpecific(jid);
        });
        connect(d->psi, &PsiCon::emitOptionsUpdate, c, &ChatDlg::optionsUpdate);
        connect(this, static_cast<void (PsiAccount::*)(const XMPP::Jid &, bool)>(&PsiAccount::updateContact), c,
                &ChatDlg::updateContact);
    } else {
        c->setJid(j);
    }

    Q_ASSERT(c);
    return c;
}

void PsiAccount::changeStatus(int x, bool forceDialog)
{
    QString optionName;
    if (!forceDialog) {
        switch (x) {
        case STATUS_OFFLINE:
            optionName = "offline";
            break;
        case STATUS_ONLINE:
            optionName = "online";
            break;
        case STATUS_CHAT:
            optionName = "chat";
            break;
        case STATUS_AWAY:
            optionName = "away";
            break;
        case STATUS_XA:
            optionName = "xa";
            break;
        case STATUS_DND:
            optionName = "dnd";
            break;
        }
    }

    PsiOptions *o = PsiOptions::instance();

    // If option name is not empty (it is empty for Invisible) and option is set to ask for message, show dialog
    if (forceDialog
        || (!optionName.isEmpty() && o->getOption("options.status.ask-for-message-on-" + optionName).toBool())) {
        StatusSetDlg *w = new StatusSetDlg(this, makeLastStatus(x), lastPriorityNotEmpty());
        connect(w, &StatusSetDlg::set, this, &PsiAccount::setStatus);
        w->show();
    } else {
        Status status;
        switch (x) {
        case STATUS_OFFLINE:
            status = PsiAccount::loggedOutStatus();
            break;
        case STATUS_INVISIBLE:
            status = Status("", "", 0, true);
            status.setIsInvisible(true);
            break;
        default:
            status = Status(XMPP::Status::Type(x), "", 0);
            break;
        }
        if (o->getOption("options.status.last-overwrite.by-status").toBool()) {
            o->setOption("options.status.last-priority", "");
            o->setOption("options.status.last-message", "");
            o->setOption("options.status.last-status", status.typeString());
        }
        setStatus(status, false, true);
    }
}

static bool callCapable(const XMPP::Features &features)
{
    return features.test(QStringLiteral("urn:xmpp:jingle:1"))
        && features.test(QStringLiteral("urn:xmpp:jingle:transports:ice-udp:1"))
        && features.test(QStringLiteral("urn:xmpp:jingle:apps:rtp:1"))
        && features.test(QStringLiteral("urn:xmpp:jingle:apps:dtls:0"))
        && features.test(QStringLiteral("urn:xmpp:jingle:apps:rtp:audio"));
}

// Calls \a test for the full JID, or for every available resource of a bare JID.
template <typename Test> static bool anyResource(const PsiAccount *account, const Jid &jid, Test test)
{
    if (!jid.resource().isEmpty())
        return test(jid);
    const UserListItem *u = account->find(jid);
    if (!u)
        return false;
    for (const auto &resource : u->userResourceList())
        if (test(jid.withResource(resource.name())))
            return true;
    return false;
}

bool PsiAccount::canCall(const Jid &jid) const
{
    return anyResource(this, jid,
                       [this](const Jid &full) { return callCapable(d->client->capsManager()->features(full)); });
}

bool PsiAccount::canWhiteboard(const Jid &jid) const
{
    return d->wbManager && anyResource(this, jid, [this](const Jid &full) { return d->wbManager->checkSupport(full); });
}

bool PsiAccount::callUsesMedia(const Jid &jid) const
{
    // Without a media backend, or for a contact that has whiteboards but no calls, the action opens a whiteboard.
    // Contacts with unknown capabilities are called as before.
    return AvCallManager::isSupported() && (canCall(jid) || !canWhiteboard(jid));
}

Jid PsiAccount::sessionTarget(const Jid &jid) const
{
    // A call or whiteboard to a contact rings all of its devices; the window sends a proposal to the bare JID
    // or picks a resource when the devices cannot take proposals. A group chat occupant has only its full JID.
    if (!jid.resource().isEmpty() && d->groupchats.contains(jid.bare()))
        return jid;
    return jid.withResource(QString());
}

void PsiAccount::actionVoice(const Jid &j) { actionVoiceSpecific(sessionTarget(j)); }

void PsiAccount::actionVoiceSpecific(const Jid &j)
{
    // Without media for this contact the call window starts a whiteboard (CallDlg decides).
    const Jid j2 = j;

    CallDlg *w = new CallDlg(this, nullptr);
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->setOutgoing(j2);
    w->show();
    /*
    Q_ASSERT(voiceCaller() != nullptr);

    Jid jid;
    if (j.resource().isEmpty()) {
        bool found = false;
        UserListItem *u = find(j);
        if (u) {
            const UserResourceList &rl = u->userResourceList();
            for (UserResourceList::ConstIterator it = rl.begin(); it != rl.end() && !found; ++it) {
                if (capsManager()->features(j.withResource((*it).name())).canVoice()) {
                    jid = j.withResource((*it).name());
                    found = true;
                }
            }
        }

        if (!found)
            return;
    }
    else {
        jid = j;
    }

    VoiceCallDlg* vc = new VoiceCallDlg(jid,voiceCaller());
    vc->show();
    vc->call();
    */
}

void PsiAccount::sendFiles(const Jid &j, const QStringList &fileList)
{
#ifdef FILETRANSFER
    Jid j2 = j;
    if (j.resource().isEmpty()) {
        UserListItem *u = find(j);
        if (u && u->isAvailable())
            j2 = j2.withResource((*u->userResourceList().priority()).name());
    }
    // #if 0
    Features f = client()->capsManager()->features(j2);

    if (f.hasJingleFT()) { // we have to check supported transprts as well. but s5b is mandatory
        auto w = new MultiFileTransferDlg(this);
        w->initOutgoing(j2, fileList);
        w->show();
        return;
    }
    // #endif
    //  Create a dialog for each file in the list. Once the xfer dialog itself
    //  supports multiple files, only the 'else' branch needs to stay.
    if (!fileList.isEmpty()) {
        for (auto const &f : fileList) {
            FileRequestDlg *w = new FileRequestDlg(j2, d->psi, this, QStringList(f));
            w->show();
        }
    } else {
        FileRequestDlg *w = new FileRequestDlg(j2, d->psi, this, fileList);
        w->show();
    }
#else
    Q_UNUSED(j);
    Q_UNUSED(l);
    Q_UNUSED(direct);
#endif
}

void PsiAccount::actionQueryVersion(const Jid &j)
{
    JT_ClientVersion *task = new JT_ClientVersion(d->client->rootTask());
    task->get(j);
    connect(task, &JT_ClientVersion::finished, this, &PsiAccount::queryVersionFinished);
    task->go(true);
}

void PsiAccount::queryVersionFinished()
{
    JT_ClientVersion *j = static_cast<JT_ClientVersion *>(sender());
    QString           text;
    text += tr("Name:\t") + j->name();
    text += "\n" + tr("Version:\t") + j->version();
    text += "\n" + tr("Os:\t") + j->os();

    QMessageBox::information(nullptr, QString(tr("Version Query Information")), text);
}

void PsiAccount::actionExecuteCommand(const Jid &j, const QString &node)
{
    Jid j2 = j;
    if (j.resource().isEmpty()) {
        UserListItem *u = find(j);
        if (u && u->isAvailable())
            j2 = j2.withResource((*u->userResourceList().priority()).name());
    }

    actionExecuteCommandSpecific(j2, node);
}

void PsiAccount::actionExecuteCommandSpecific(const Jid &j, const QString &node)
{
    if (node.isEmpty()) {
        AHCommandDlg *w = new AHCommandDlg(this, j);
        w->show();
    } else {
        AHCommandDlg::executeCommand(d->psi, d->client, j, node);
    }
}

void PsiAccount::actionSetBlock(bool blocked) { d->acc.ignore_global_actions = blocked; }

void PsiAccount::actionSetMood()
{
    QList<PsiAccount *> list;
    list.append(this);
    MoodDlg *w = new MoodDlg(list);
    w->show();
}

void PsiAccount::actionSetActivity()
{
    QList<PsiAccount *> list;
    list.append(this);
    ActivityDlg *w = new ActivityDlg(list);
    w->show();
}

void PsiAccount::actionSetGeoLocation()
{
    QList<PsiAccount *> list;
    list.append(this);
    GeoLocationDlg *w = new GeoLocationDlg(list);
    w->show();
}

void PsiAccount::actionSetAvatar()
{
    QString str = FileUtil::getImageFileName(nullptr);
    if (!str.isEmpty()) {
        avatarFactory()->setSelfAvatar(str);
    }
}

void PsiAccount::actionUnsetAvatar() { avatarFactory()->setSelfAvatar(""); }

void PsiAccount::actionDefault(const Jid &j)
{
    UserListItem *u = find(j);
    if (!u)
        return;

    if (d->eventQueue->count(u->jid()) > 0)
        openNextEvent(*u, UserAction);
    else if (groupchats().contains(j.full())) {
        TabbableWidget *tab = findDialog<TabbableWidget *>(Jid(j.full()));
        if (tab) {
            tab->ensureTabbedCorrectly();
            tab->bringToFront();
        }
    } else {
        if (PsiOptions::defaultToSingleMessage())
            actionSendMessage(u->jid());
        else
            actionOpenChat(u->jid());
    }
}

void PsiAccount::actionRecvEvent(const Jid &j)
{
    UserListItem *u = find(j);
    if (!u)
        return;

    openNextEvent(*u, UserAction);
}

void PsiAccount::actionRecvRosterExchange(const Jid &j, const RosterExchangeItems &items)
{
    handleEvent(RosterExchangeEvent::Ptr(new RosterExchangeEvent(j, items, "", this)), IncomingStanza);
}

void PsiAccount::actionSendMessage(const Jid &j)
{
    EventDlg *w = d->psi->createMessageDlg(j.full(), this);
    if (!w)
        return;
    w->show();
}

void PsiAccount::actionSendMessage(const QList<XMPP::Jid> &j)
{
    QString str;
    bool    first = true;
    for (const auto &jid : j) {
        if (!first)
            str += ", ";
        first = false;

        str += jid.full();
    }

    EventDlg *w = d->psi->createMessageDlg(str, this);
    if (!w)
        return;
    w->show();
}

void PsiAccount::actionSendUrl(const Jid &j)
{
    EventDlg *w = d->psi->createMessageDlg(j.full(), this);
    if (!w)
        return;
    w->setUrlOnShow();
    w->show();
}

void PsiAccount::actionRemove(const Jid &j)
{
    // Custom pictures belong to the profile. Removing one roster entry
    // must not clear another account's picture, even on a rejected request.
    dj_remove(j);
}

void PsiAccount::actionRename(const Jid &j, const QString &name) { dj_rename(j, name); }

void PsiAccount::actionGroupRename(const QString &oldname, const QString &newname)
{
    QList<UserListItem *> nu;
    for (UserListItem *u : std::as_const(d->userList)) {
        if (u->inGroup(oldname)) {
            u->removeGroup(oldname);
            u->addGroup(newname);
            cpUpdate(*u);
            if (u->inList()) {
                nu.append(u);
            }
        }
    }

    if (!nu.isEmpty()) {
        for (UserListItem *u : nu) {
            JT_Roster *r = new JT_Roster(d->client->rootTask());
            r->set(u->jid(), u->name(), u->groups());
            r->go(true);
        }
    }
}

void PsiAccount::actionHistory(const Jid &j)
{
    HistoryDlg *w = findDialog<HistoryDlg *>(j);
    if (w)
        bringToFront(w);
    else {
        w = new HistoryDlg(j, this);
        // connect(w, SIGNAL(openEvent(PsiEvent *)), SLOT(actionHistoryBox(PsiEvent *)));
        w->show();
    }
}

void PsiAccount::actionHistoryBox(const PsiEvent::Ptr &e)
{
    if (!PsiOptions::singleMessagesEnabled())
        return;

    EventDlg *w = new EventDlg(e->from(), this, false);
    connect(w, &EventDlg::aChat, this, &PsiAccount::actionOpenChat2);
    connect(
        w, &EventDlg::aReply, this,
        qOverload<const XMPP::Jid &, const QString &, const QString &, const QString &>(&PsiAccount::dj_replyMessage));
    connect(w, &EventDlg::aAuth, this, &PsiAccount::ed_addAuth);
    connect(w, &EventDlg::aDeny, this, &PsiAccount::ed_deny);
    connect(w, &EventDlg::aRosterExchange, this, &PsiAccount::dj_rosterExchange);
    connect(d->psi, &PsiCon::emitOptionsUpdate, w, &EventDlg::optionsUpdate);

    connect(this, qOverload<const Jid &>(&PsiAccount::updateContact), w, &EventDlg::updateContact);
    w->updateEvent(e);
    w->show();
}

ChatDlg *PsiAccount::actionOpenChat(const Jid &j)
{
    UserListItem *u = isRoomPrivatePeer(j) ? find(j) : find(j.bare());
    if (!u) {
        qWarning("[%s] not in userlist\n", qPrintable(j.full()));
        return nullptr;
    }

    // if 'j' is bare, we might want to switch to a specific resource
    QString res;
    if (j.resource().isEmpty()) {
        // first, are there any queued chats?
        /*PsiEvent *e = d->eventQueue->peekFirstChat(j, false);
        if(e) {
            res = e->from().resource();
            // if we have a bare chat, change to 'res'
            ChatDlg *c = findChatDialog(j);
            if(c)
                c->setJid(j.withResource(res));
        }
        // else, is there a priority chat window available?
        else*/
        if (u->isAvailable()) {
            QString pr = (*u->userResourceList().priority()).name();
            if (!pr.isEmpty() && findChatDialog(j.withResource(pr)))
                res = pr;
        } else {
            QStringList list = hiddenChats(j);
            if (!list.isEmpty())
                res = list.first();
        }
    }

    if (!res.isEmpty())
        return openChat(j.withResource(res), UserAction);
    else
        return openChat(j, UserAction);
}

// unlike actionOpenChat(), this function will work on jids that aren't
//   necessarily in the userlist.
ChatDlg *PsiAccount::actionOpenChat2(const Jid &_j)
{
    Jid           j = _j;
    UserListItem *u = findFirstRelevant(j);
    if (u) {
        j = u->jid();
    } else {
        // this can happen if the contact is not in the roster at all

        GCContact *c = findGCContact(j);
        if (c) {
            // if the contact is from a groupchat, use invokeGCChat
            return invokeGCChat(j);
        } else {
            // otherwise, make an item
            u = new UserListItem;
            // HACK: reverting to bare jid is probably "wrong", but
            //   i think in almost every case it's what you'd want
            j = j.withResource(QString());
            u->setJid(j);
            u->setInList(false);
            d->userList.append(u);
            cpUpdate(*u);
        }
    }
    return actionOpenChat(j);
}

void PsiAccount::actionOpenSavedChat(const Jid &j) { openChat(j, FromXml); }

void PsiAccount::actionOpenChatSpecific(const Jid &j) { openChat(j, UserAction); }

void PsiAccount::actionOpenPassiveChatSpecific(const Jid &j) { openChat(j, UserPassiveAction); }

#ifdef WHITEBOARDING
void PsiAccount::actionOpenWhiteboard(const Jid &j) { actionOpenWhiteboardSpecific(sessionTarget(j)); }

/*! \brief Opens a whiteboard to \a target.
 *  \a ownJid and \a groupChat should be specified in the case of a group chat session.
 */

void PsiAccount::actionOpenWhiteboardSpecific(const Jid &target, Jid ownJid, bool groupChat)
{
    Q_UNUSED(ownJid)
    if (groupChat) {
        QMessageBox::information(nullptr, tr("Unsupported"), tr("Group chat whiteboards are not supported yet."));
        return;
    }
    CallDlg *w = new CallDlg(this, nullptr);
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->setOutgoingWhiteboard(target);
    w->show();
}
#endif

void PsiAccount::actionAgentSetStatus(const Jid &j, const Status &s)
{
    if (j.node().isEmpty()) // add all transport popups to block list
        new BlockTransportPopup(d->blockTransportPopupList, j);

    JT_Presence *p = new JT_Presence(d->client->rootTask());
    p->pres(j, s);
    p->go(true);
}

void PsiAccount::actionInfo(const Jid &_j, bool showStatusInfo)
{
    bool isMucMember = false;
    bool isSelf      = _j.compare(d->jid, false);
    bool isMuc       = false;
    Jid  j;
    if (!isSelf && findGCContact(_j)) {
        isMucMember = true;
        j           = _j;
    } else {
        auto js = _j.bare();
        j       = js;
        isMuc   = d->groupchats.contains(js) || findDialog<GCMainDlg *>(j);
    }

    InfoDlg *w = findDialog<InfoDlg *>(j);
    if (w) {
        w->infoWidget()->updateStatus();
        w->infoWidget()->setStatusVisibility(showStatusInfo);
        bringToFront(w);
    } else {
        VCard4::VCard vcard;
        if (isMucMember) {
            vcard = VCardFactory::instance()->mucVcard(j);
        } else {
            vcard = VCardFactory::instance()->vcard(j);
        }
        w = new InfoDlg(isSelf            ? InfoWidget::Self
                            : isMucMember ? InfoWidget::MucContact
                            : isMuc       ? InfoWidget::MucView
                                          : InfoWidget::Contact,
                        j, vcard, this, nullptr);

        w->infoWidget()->setStatusVisibility(showStatusInfo);
        w->show();

        // Refresh self and room profiles even when a cached card is available.
        if ((isSelf || isMuc || !vcard) && loggedIn())
            w->infoWidget()->doRefresh();
    }
}

void PsiAccount::actionAuth(const Jid &j) { dj_auth(j); }

void PsiAccount::actionAuthRequest(const Jid &j) { dj_authReq(j); }

void PsiAccount::actionAuthRemove(const Jid &j) { dj_deny(j); }

void PsiAccount::actionAdd(const Jid &j) { dj_addAuth(j); }

void PsiAccount::actionGroupAdd(const Jid &j, const QString &g)
{
    UserListItem *u = d->userList.find(j);
    if (!u)
        return;

    if (!u->addGroup(g))
        return;
    cpUpdate(*u);

    JT_Roster *r = new JT_Roster(d->client->rootTask());
    r->set(u->jid(), u->name(), u->groups());
    r->go(true);
}

void PsiAccount::actionGroupRemove(const Jid &j, const QString &g)
{
    UserListItem *u = d->userList.find(j);
    if (!u)
        return;

    if (!u->removeGroup(g))
        return;
    cpUpdate(*u);

    JT_Roster *r = new JT_Roster(d->client->rootTask());
    r->set(u->jid(), u->name(), u->groups());
    r->go(true);
}

void PsiAccount::actionGroupsSet(const Jid &j, const QStringList &g)
{
    UserListItem *u = d->userList.find(j);
    if (!u)
        return;

    QStringList g1 = g;
    g1.sort();
    QStringList g2 = u->groups();
    g2.sort();
    if (g1 == g2)
        return;

    u->setGroups(g);
    cpUpdate(*u);

    JT_Roster *r = new JT_Roster(d->client->rootTask());
    r->set(u->jid(), u->name(), u->groups());
    r->go(true);
}

void PsiAccount::actionRegister(const Jid &j)
{
    if (!checkConnected())
        return;

    RegistrationDlg *w = findDialog<RegistrationDlg *>(j);
    if (w)
        bringToFront(w);
    else {
        w = new RegistrationDlg(j, this);
        w->show();
    }
}

void PsiAccount::actionUnregister(const Jid &j)
{
    JT_UnRegister *ju = new JT_UnRegister(d->client->rootTask());
    ju->unreg(j);
    ju->go(true);
}

void PsiAccount::actionSearch(const Jid &j)
{
    if (!checkConnected())
        return;

    SearchDlg *w = findDialog<SearchDlg *>(j);
    if (w)
        bringToFront(w);
    else {
        w = new SearchDlg(j, this);
        connect(w, &SearchDlg::add, this, &PsiAccount::dj_add);
        connect(w, &SearchDlg::aInfo, this, [this](const XMPP::Jid &jid) { actionInfo(jid); });
        w->show();
    }
}

void PsiAccount::actionInvite(const Jid &j, const QString &gc)
{
    Message m;
    Jid     room(gc);
    m.setTo(room);
    m.addMUCInvite(MUCInvite(j));

    QString password = d->client->groupChatPassword(room.domain(), room.node());
    if (!password.isEmpty())
        m.setMUCPassword(password);
    m.setTimeStamp(QDateTime::currentDateTime());
    // A mediated invitation is addressed to the room but is not a chat message.
    dj_sendMessage(m, false);
}

void PsiAccount::actionAssignPgpKey(const Jid &j)
{
    if (ensureKey(j)) {
        UserListItem *u = findFirstRelevant(j);
        if (u) {
            cpUpdate(*u);
        }
    }
}

void PsiAccount::actionUnassignPgpKey(const Jid &j)
{
    UserListItem *u = findFirstRelevant(j);
    if (u) {
        u->setPublicKeyID("");
        cpUpdate(*u);
    }
}

void PsiAccount::openUri(const QUrl &uriToOpen, bool joinImmediately)
{
    // entity
    QString path = uriToOpen.path();
    if (path.startsWith('/')) { // this happens when authority part is present
        path = path.mid(1);
    }
    Jid entity = JIDUtil::fromString(path);

    // query
    QUrlQuery uri;
    uri.setQueryDelimiters('=', ';');
    uri.setQuery(uriToOpen.query(QUrl::FullyEncoded));

    QString querytype = uri.queryItems().value(0).first; // defaults to empty string

    /*if (0) {
        //} else if (querytype == "command") {
        //    // action
        //} else if (querytype == "disco") {
        //    actionDisco(entity, uri.queryItemValue("node")); //x
        //    // request, type
    } else */
    if (querytype == "invite") {
        actionJoin(entity, uri.queryItemValue("password"));
        // jid
    } else if (querytype == "join") {
        if (joinImmediately) {
            const auto room = MucRoomAddress::parse(uriToOpen.toString(QUrl::FullyEncoded));
            if (!room.jid.isValid()) {
                QMessageBox::warning(nullptr, tr("Invalid URI"), tr("Invalid conference address."));
                return;
            }
            actionJoin(ConferenceBookmark(QString(), Jid(room.jid.bare()), ConferenceBookmark::Never,
                                          room.jid.resource(), room.password), true);
        } else {
            actionJoin(entity, uri.queryItemValue("password", QUrl::FullyDecoded));
        }
    } else if (querytype == "message") {
        QString subject = uri.queryItemValue("subject", QUrl::FullyDecoded);
        QString body    = uri.queryItemValue("body", QUrl::FullyDecoded);
        QString type    = uri.queryItemValue("type");
        if (type == "chat" && subject.isEmpty()) {
            if (!find(entity.bare())) {
                addUserListItem(entity);
            }
            ChatDlg *dlg = actionOpenChat(entity);
            if (dlg && !body.isEmpty()) {
                dlg->setInputText(body);
            }
        } else {
            dj_newMessage(entity, body, subject, "");
        }
    } else if (querytype == "vcard") {
        actionInfo(entity);

        // thread, from, id
        //} else if (querytype == "pubsub") {
        //    // action, node
        //} else if (querytype == "recvfile") {
        //    // ...
        //} else if (querytype == "register") {
        //} else if (querytype == "remove") {
    } else if (querytype == "roster") {
        openAddUserDlg(entity, uri.queryItemValue("name"), uri.queryItemValue("group"));
        //} else if (querytype == "sendfile") {
        //} else if (querytype == "subscribe") {
        //} else if (querytype == "unregister") {
        //} else if (querytype == "unsubscribe") {
        //} else if (querytype == "vcard") {
        //    pa->actionInfo(entity, true, true);
    } else {

        // TODO: default case - be more smart!! ;-)

        // if (QMessageBox::question(0, tr("Hmm.."), QString(tr("So, you'd like to open %1 URI, right?\n"
        //    "Unfortunately, this URI only identifies an entity, but it doesn't say what action to perform (or
        //    at least Psi cannot understand it). " "So it's pretty much like if I said \"John\" to you - you'd
        //    immediately ask
        //    \"But what about John?\".\n" "So... What about %1??\n" "At worst, you may send a message to %2 to
        //    ask what to do (and maybe complain about this URI ;)) " "Would you like to do this
        //    now?")).arg(uri).arg(entity.full()), QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) ==
        //    QMessageBox::Yes)
        actionSendMessage(entity);
    }
}

void PsiAccount::dj_sendMessage(Message &m, bool log)
{
    const QString methodId = usesAutomaticContactEncryption(m) && d->encryptionController
        ? d->encryptionController->selectedMethod(m.to())
        : QString();
    sendMessageInternal(m, log, nullptr, methodId, true);
}

bool PsiAccount::sendForwardedMessage(const Jid &to, const Jid &from, const ForwardSelection &selection,
                                      const QMap<int, XMPP::Reference> &uploads)
{
    const auto &current = selection.current;
    if (selection.text.isEmpty() || !to.isValid() || to.isEmpty() || !isAvailable())
        return false;

    const auto *controller = d->encryptionController;
    const auto method = controller ? controller->selectedMethod(to) : QString();
    const auto peer   = controller ? controller->capabilityJid(to) : to;
    // Only put text outside the body when the peer understands it and the
    // selected provider can protect it. Never change the encryption method.
    const bool structured = d->client->capsManager()->features(peer).list().contains(QStringLiteral("urn:xmpp:forward:0"))
        && (method.isEmpty() || controller->fullContentAvailable(peer, method));
    auto message = MessageForward::compose(to, from, selection.messageId, selection.text, selection.timestamp,
                                           structured, selection.unstyled, selection.styles);
    if (selection.files) {
        if (!method.isEmpty() || !controller || uploads.isEmpty())
            return false;
        message = MessageForward::withPublications(message, *selection.files, uploads,
                                                   d->client->capsManager()->features(peer));
    }
    if (message.isNull() || !current || !current())
        return false;
    message.setId(d->client->genUniqueId());
    message.setTimeStamp(QDateTime::currentDateTime());
    auto valid = [this, to, peer, method, current] {
        auto *controller = d->encryptionController;
        return isAvailable() && current() && controller && controller->selectedMethod(to) == method
            && controller->capabilityJid(to) == peer;
    };
    return sendMessageInternal(message, true, nullptr, method, true, {}, valid);
}

void PsiAccount::sendRttMessage(const Jid &peer, const XMPP::Rtt::Packet &packet, const QString &methodId,
                                std::function<bool()> allowed, std::function<void(bool)> completed)
{
    const auto selected = d->encryptionController ? d->encryptionController->selectedMethod(peer) : QString();
    if (!isConnected() || !loggedIn() || peer.resource().isEmpty() || peer.bare() == jid().bare()
        || findGCContact(peer) || groupchats().contains(peer.bare()) || !allowed()
        || (!selected.isEmpty() && selected != methodId)
        || (!methodId.isEmpty() && (!d->encryptionController
                                    || !d->encryptionController->fullContentAvailable(peer, methodId)))) {
        completed(false);
        return;
    }
    Message message(peer);
    message.setRtt(packet.event, packet.sequence, packet.actions, packet.id);
    if (!message.rtt()) {
        completed(false);
        return;
    }
    message.setId(d->client->genUniqueId());
    message.setType(Message::Type::Chat);
    message.setProcessingHints(Message::NoStore | Message::NoCopy);
    message.setCarbonsPrivate(true);
    const QPointer<XMPP::Stream> stream = d->client->hasStream() ? &d->client->stream() : nullptr;
    const auto authorize = [this, peer, selected, stream, allowed = std::move(allowed)] {
        return isConnected() && loggedIn() && d->encryptionController
            && d->encryptionController->selectedMethod(peer) == selected && allowed()
            && stream && d->client->hasStream() && &d->client->stream() == stream;
    };
    if (!authorize()) {
        completed(false);
        return;
    }
    const auto stanza = message.toStanza(stream.data());
    if (stanza.isNull()) {
        completed(false);
        return;
    }
    if (methodId.isEmpty()) {
        completed(authorize() && d->client->sendStanza(stanza.element()));
        return;
    }

    // RTT is encrypted by the same contact session as ordinary messages,
    // but the application decides whether its asynchronous result is still relevant.
    bool transient = false;
    auto *session = outgoingEncryptionSession(methodId, peer, transient);
    if (!session || !authorize()) {
        if (transient && session)
            session->close();
        completed(false);
        return;
    }
    XMPP::EncryptionContext operation;
    operation.recipients = { peer };
    operation.requireFullContent = true;
    auto *job = session->encrypt(stanza.element(), operation);
    if (transient)
        session->close();
    const auto finish = [this, job, authorize, completed] {
        const auto encrypted = job->success() ? job->stanza() : QDomElement();
        job->deleteLater();
        completed(!encrypted.isNull() && authorize() && d->client->sendStanza(encrypted));
    };
    if (job->isFinished()) {
        finish();
    } else {
        const auto destroyed = connect(job, &QObject::destroyed, this, [completed] { completed(false); });
        connect(job, &XMPP::EncryptionJob::finished, this, [finish, destroyed] {
            QObject::disconnect(destroyed);
            finish();
        });
    }
}

void PsiAccount::dj_sendMessage(Message &m, bool log, XMPP::EncryptedSession *session, const QString &methodId,
                                const MessageEvent::Ptr &delivery)
{
    sendMessageInternal(m, log, session, methodId, false, delivery);
}

bool PsiAccount::sendMessageInternal(Message &m, bool log, XMPP::EncryptedSession *session, const QString &methodId,
                                     bool allowTransientSession, const MessageEvent::Ptr &delivery, std::function<bool()> forwardCurrent)
{
    const bool protectedShare = MessageFileShares::requiresEncryption(m);
    if (protectedShare && methodId.isEmpty()) {
        if (d->encryptionController)
            d->encryptionController->reportError(m.to(), tr("The encrypted file key was not sent without encryption."));
        if (delivery)
            delivery->finishHistoryCommit(0);
        return false;
    }
    UserListItem *u = findFirstRelevant(m.to());

    if (PsiOptions::instance()->getOption("options.messages.force-incoming-message-type").toString()
        == "current-open") {
        if (u) {
            switch (u->lastMessageType()) {
            case 0:
                m.setType(Message::Type::Normal);
                break;
            case 1:
                m.setType(Message::Type::Chat);
                break;
            }
        }
    }

#ifdef PSI_PLUGINS
    // A text transformation must not invalidate the complete encrypted URL fallback.
    if (!protectedShare && !m.body().isEmpty()) {
        QString body    = m.body();
        QString subject = m.subject();

        if (PluginManager::instance()->processOutgoingMessage(this, m.to().full(), body, m.typeStr(), subject)) {
            if (delivery)
                delivery->finishHistoryCommit(0);
            return false;
        }
        if (body != m.body()) {
            m.setBody(body);
        }
        if (subject != m.subject()) {
            m.setSubject(subject);
        }
    }
#endif

    if (!m.body().isEmpty()) {
        UserListItem *u = findFirstRelevant(m.to());
        if (!u
            || (!u->isConference() && u->subscription().type() != Subscription::Both
                && u->subscription().type() != Subscription::From)) {
            m.setNick(nick());
        }
    }

    if (forwardCurrent && (!forwardCurrent() || MessageFileShares::requiresEncryption(m)))
        return false;

    if (!methodId.isEmpty()) {
        // The legacy OpenPGP chat path submits an already wrapped message
        // with no method ID. Never send plaintext for an explicit method.
        sendEncryptedMessage(m, log, methodId, session, allowTransientSession, delivery, forwardCurrent);
        return true;
    }

    // Use the final body after outgoing plugins have transformed it.
    MessageFileShares::addMediaLinkOob(m);
    d->client->sendMessage(m);
    finishSentMessage(m, log, {}, delivery, bool(forwardCurrent));
    return true;
}

void PsiAccount::finishSentMessage(const Message &sent, bool log, const QString &ciphertextIdentity,
                                   const MessageEvent::Ptr &delivery, bool echoOnSuccess)
{
    const bool hasText = !sent.body().isEmpty() || MessageForward::hasQuote(sent);
    // Let the chat show whether this message actually went out encrypted.
    if (sent.type() != Message::Type::Groupchat && !sent.id().isEmpty() && hasText)
        if (ChatDlg *chat = findChatDialogEx(sent.to()))
            chat->outgoingMessageSecurity(sent.id(), sent.wasEncrypted(), sent.encryptionProtocol());
    // only toggle if not an invite or body is not empty
    if (sent.invite().isEmpty() && hasText)
        toggleSecurity(sent.to(), sent.wasEncrypted());

    // don't log groupchat or OpenPGP-wrapped messages
    if (log && sent.type() != Message::Type::Groupchat && sent.xencrypted().isEmpty()) {
        int     type     = isRoomPrivatePeer(sent.to()) ? EDB::GroupChatContact : EDB::Contact;
        Message recorded = sent;
        if (recorded.from().isEmpty())
            recorded.setFrom(d->client->jid().isEmpty() ? jid() : d->client->jid());
        if (!recorded.timeStamp().isValid())
            recorded.setTimeStamp(QDateTime::currentDateTime());
        MessageEvent::Ptr me(new MessageEvent(recorded, this, ciphertextIdentity));
        me->setOriginLocal(true);
        me->setTimeStamp(recorded.timeStamp());
        const AddressList al = sent.addresses();
        if (al.isEmpty()) {
            logEvent(sent.to(), me, type, echoOnSuccess ? me : delivery);
            if (echoOnSuccess) {
                if (auto *chat = findChatDialogEx(sent.to()))
                    chat->incomingMessage(recorded, RttDelivery::None, me);
            }
        } else {
            // An echo has only one peer. Never attach an arbitrary recipient's
            // local history ID to it when sending one stanza to many peers.
            if (delivery)
                delivery->finishHistoryCommit(0);
            for (const Address &a : al)
                logEvent(a.jid(), me, type);
        }
    } else if (delivery) {
        delivery->finishHistoryCommit(0);
    }

    if (sent.messageReceipt() == ReceiptRequest && sent.to().compare(d->client->jid(), false))
        d->noteSelfChatDelivery(sent.to(), sent.id(), SelfChatEcho::Event::ReceiptRequested);

    // don't sound when sending groupchat messages or message events
    if (sent.type() != Message::Type::Groupchat && hasText && log)
        playSound(eSend);

    // auto close an open messagebox (if non-chat)
    if (sent.type() != Message::Type::Chat && !sent.body().isEmpty()) {
        UserListItem *item = findFirstRelevant(sent.to());
        if (item) {
            EventDlg *e = findDialog<EventDlg *>(item->jid());
            if (e)
                e->closeAfterReply();
        }
    }
}

XMPP::EncryptedSession *PsiAccount::outgoingEncryptionSession(const QString &methodId, const Jid &peer,
                                                               bool &transient)
{
    transient = false;
    if (auto *session = encryptionSession(methodId, peer))
        return session;
    XMPP::EncryptionContext context;
    context.recipients = { peer };
    auto *session = d->client->encryptionManager()->startSession(methodId, XMPP::EncryptionMethod::XmppStanza, context);
    transient = session != nullptr;
    return session;
}

void PsiAccount::sendEncryptedMessage(const Message &message, bool log, const QString &methodId,
                                      XMPP::EncryptedSession *session, bool allowTransientSession,
                                      const MessageEvent::Ptr &delivery, std::function<bool()> forwardCurrent)
{
    const auto fail = [&](const QString &reason) {
        if (delivery)
            delivery->finishHistoryCommit(0);
        if (d->encryptionController)
            d->encryptionController->reportError(message.to(), reason);
    };
    if (!d->encryptionController) {
        fail({});
        return;
    }

    auto *method = d->client->encryptionManager()->method(methodId);
    if (!method || !method->capabilities().testFlag(XMPP::EncryptionMethod::XmppStanza)) {
        fail(tr("The selected encryption method '%1' is not available.").arg(methodId));
        return;
    }

    const bool                       boundToChatSession = session != nullptr;
    QPointer<XMPP::EncryptedSession> sessionGuard(session);
    bool transient = false;
    Message                          sent = message;
    XMPP::EncryptionContext operation;
    const auto trustPeer = d->encryptionController->prepareMessageRoute(methodId, sent.to(), operation);
    if (!trustPeer.isValid()) {
        fail(tr("Cannot encrypt a private message without a verified real JID for this room participant."));
        return;
    }
    const auto policyError = d->encryptionController->sendPolicyError(methodId, trustPeer);
    if (!policyError.isEmpty()) {
        fail(policyError);
        return;
    }
    if (MessageForward::hasQuote(sent))
        operation.requireFullContent = true;
    if (MessageFileShares::requiresEncryption(sent)) {
        // An SFS-only message has no key in the body. Never silently drop its
        // encrypted source when selecting a body-only encryption provider.
        if (!sent.fileSharings().isEmpty() && !AesGcmUrl::parse(QUrl(sent.body().trimmed()))
            && !MessageFileShares::hasJingleFallback(sent))
            operation.requireFullContent = true;
        else
            operation.setBodyOnlyFallback();
    }
    if (!session && allowTransientSession)
        session = outgoingEncryptionSession(methodId, d->encryptionController->capabilityJid(sent.to()), transient);
    if (!session || session->methodId() != methodId || session->isClosing()) {
        fail(tr("The selected encryption session is unavailable."));
        return;
    }
    QElapsedTimer sendTimer;
    sendTimer.start();
    // Iris messages are explicitly shared. Remove the generated extension
    // after synchronous serialization so a trust retry starts from the body.
    const bool addedOob = !d->encryptionController->fileExtensionFallbackNeeded(trustPeer, methodId)
        && MessageFileShares::addMediaLinkOob(sent);
    if (addedOob)
        operation.setBodyOnlyFallback();
    auto *job = d->client->sendMessageEncrypted(sent, session, operation);
    if (addedOob)
        sent.urlsClear();
    qCDebug(chatSendTiming) << "synchronousSendMs" << sendTimer.elapsed() << "finished" << job->isFinished();
    if (transient)
        session->close();
    const Jid  recipient       = sent.to();
    const auto finishEncrypted = [this, job, recipient, trustPeer, sent, log, methodId, sessionGuard,
                                  boundToChatSession, delivery, forwardCurrent, sendTimer] {
        qCDebug(chatSendTiming) << "encryptAndSendMs" << sendTimer.elapsed();
        // The Client convenience API consumes the encryption result before
        // notifying this caller. Success means encryption, not delivery.
        job->deleteLater();
        if (job->success()) {
            finishSentMessage(sent, log,
                              HistoryArchive::ciphertextIdentity(job->metadata().methodId,
                                                                 job->metadata().ciphertextFingerprint), delivery, bool(forwardCurrent));
            return;
        }

        if (job->error() == XMPP::EncryptionJob::Error::NetworkError
            || job->error() == XMPP::EncryptionJob::Error::Cancelled) {
            if (delivery)
                delivery->finishHistoryCommit(0);
            d->encryptionController->reportError(recipient, tr("Message NOT sent: %1").arg(job->errorString()));
            return;
        }

        if (job->error() == XMPP::EncryptionJob::Error::UntrustedIdentity && d->encryptionController) {
            auto *parent = findChatDialogEx(recipient);
            // Reuse the filtered stanza and its original echo. Sending through
            // the composer again would also consume the user's next draft.
            const auto resume = [account = QPointer<PsiAccount>(this), chat = QPointer<ChatDlg>(parent),
                                 sent, log, methodId, sessionGuard, boundToChatSession, delivery, trustPeer, forwardCurrent] {
                if (!account || !account->d->encryptionController)
                    return false;
                const bool changed = delivery
                    && (!chat || !chat->jid().compare(sent.to(), !chat->autoSelectContact())
                        || chat->encryptionMethodId() != methodId || chat->encryptionSession() != sessionGuard.data());
                EncryptionContext operation;
                const auto currentPeer = account->d->encryptionController->prepareMessageRoute(methodId, sent.to(), operation);
                if (!account->isAvailable() || changed || currentPeer != trustPeer || (forwardCurrent && !forwardCurrent())
                    || (boundToChatSession && (!sessionGuard || sessionGuard->isClosing()))) {
                    account->d->encryptionController->reportError(
                        sent.to(), tr("Message NOT sent: the original encrypted chat session is unavailable."));
                    return false;
                }
                if (delivery)
                    delivery->beginHistoryCommit();
                account->sendEncryptedMessage(sent, log, methodId, sessionGuard.data(), !boundToChatSession, delivery,
                                              forwardCurrent);
                return true;
            };
            const bool hasContent = !sent.body().isEmpty() || MessageForward::hasQuote(sent)
                || MessageFileShares::hasFileShares(sent);
            const bool requested = d->encryptionController->requestTrustDecision(
                methodId, trustPeer, true, parent,
                [this, recipient, delivery, resume, hasContent](bool retry) {
                    if (retry && resume())
                        return;
                    if (delivery) {
                        delivery->finishHistoryCommit(0);
                        if (delivery->offerSendRetry(resume))
                            return;
                    }
                    if (!retry && (delivery || hasContent) && d->encryptionController)
                        d->encryptionController->reportError(
                            recipient, tr("Message NOT sent: device verification is incomplete."));
                },
                job->metadata());
            if (requested)
                return;
        }

        if (delivery)
            delivery->finishHistoryCommit(0);
        d->encryptionController->reportError(recipient, tr("Encryption failed: %1").arg(job->errorString()));
    };
    if (job->isFinished())
        finishEncrypted();
    else
        connect(job, &XMPP::EncryptionJob::finished, this, finishEncrypted);
}

void PsiAccount::dj_newMessage(const Jid &jid, const QString &body, const QString &subject, const QString &thread)
{
    EventDlg *w = d->psi->createMessageDlg(jid.full(), this);
    if (!w)
        return;

    if (!body.isEmpty()) {
        w->setHtml(TextUtil::plain2rich(body));
    }
    if (!subject.isEmpty()) {
        w->setSubject(subject);
    }
    if (!thread.isEmpty()) {
        w->setThread(thread);
    }
    w->show();
}

void PsiAccount::dj_replyMessage(const Jid &jid, const QString &body, const QString &subject, const QString &thread)
{
    if (!PsiOptions::singleMessagesEnabled()) {
        if (auto *chat = actionOpenChat2(jid); chat && !body.isEmpty())
            chat->insertQuote(body);
        return;
    }
    QString re = (!subject.isEmpty() && subject.left(3) != "Re:") ? "Re: " : QString();
    dj_newMessage(jid, !body.isEmpty() ? TextUtil::quote(body) : body, re + subject, thread);
}

void PsiAccount::dj_replyMessage(const Jid &j, const QString &body) { dj_replyMessage(j, body, QString(), QString()); }

void PsiAccount::dj_addAuth(const Jid &j) { dj_addAuth(j, QString()); }

void PsiAccount::dj_addAuth(const Jid &j, const QString &nick)
{
    QString       name;
    QStringList   groups;
    UserListItem *u = d->userList.find(j);
    if (u) {
        name   = u->name();
        groups = u->groups();
    } else if (!nick.isEmpty()) {
        name = nick;
    }

    dj_add(j, name, groups, true);
    dj_auth(j);
}

void PsiAccount::dj_confirmHttpAuth(const PsiHttpAuthRequest &req) { d->httpAuthManager->confirm(req); }

void PsiAccount::dj_denyHttpAuth(const PsiHttpAuthRequest &req) { d->httpAuthManager->deny(req); }

void PsiAccount::dj_formSubmit(const XData &data, const QString &thread, const Jid &jid)
{
    Message m;

    m.setTo(jid);
    m.setThread(thread, true);
    m.setForm(data);

    d->client->sendMessage(m);
}

void PsiAccount::dj_formCancel(const XData &data, const QString &thread, const Jid &jid)
{
    Message m;

    m.setTo(jid);
    m.setThread(thread, true);
    m.setForm(data);

    d->client->sendMessage(m);
}

void PsiAccount::dj_add(const XMPP::Jid &j, const QString &name, const QStringList &groups, bool authReq)
{
    JT_Roster *r = new JT_Roster(d->client->rootTask());
    r->set(j, name, groups);
    r->go(true);

    if (authReq)
        dj_authReq(j);
}

void PsiAccount::dj_authReq(const Jid &j) { d->client->sendSubscription(j, "subscribe", nick()); }

void PsiAccount::dj_auth(const Jid &j)
{
    psi()->contactUpdatesManager()->contactAuthorized(this, j);
    d->client->sendSubscription(j, "subscribed");
}

void PsiAccount::dj_deny(const Jid &j)
{
    psi()->contactUpdatesManager()->contactDeauthorized(this, j);
    d->client->sendSubscription(j, "unsubscribed");
}

void PsiAccount::dj_rename(const Jid &j, const QString &name)
{
    UserListItem *u = d->userList.find(j);
    if (!u)
        return;

    QString str;
    if (name == u->jid().full())
        str = "";
    else
        str = name;

    // strange workaround to avoid a null string ??
    QString uname;
    if (u->name().isEmpty())
        uname = "";
    else
        uname = u->name();

    if (uname == str)
        return;
    u->setName(str);

    cpUpdate(*u);

    if (u->inList()) {
        JT_Roster *r = new JT_Roster(d->client->rootTask());
        r->set(u->jid(), u->name(), u->groups());
        r->go(true);
    }
}

void PsiAccount::dj_remove(const Jid &j)
{
    psi()->contactUpdatesManager()->contactRemoved(this, j);

    UserListItem *u = d->userList.find(j);
    if (!u)
        return;

    // remove all events from the queue
    d->eventQueue->clear(j);
    updateReadNext(j);

    // TODO: delete the item immediately (to simulate local change)
    // should be done with care though, as the server could refuse
    // to delete a contact
    if (!u->inList()) {
        profileRemoveEntry(u->jid());
        d->userList.removeAll(u);
        delete u;
    } else {
        JT_Roster *r = new JT_Roster(d->client->rootTask());
        r->remove(j);
        r->go(true);

        // if it looks like a transport, unregister (but not if it is the server!!)
        if (u->isTransport() && j.isValid() && !Jid(d->client->host()).compare(u->jid())) {
            actionUnregister(j);
        }
    }
}

void PsiAccount::dj_rosterExchange(const RosterExchangeItems &items)
{
    for (const RosterExchangeItem &item : items) {
        if (!validRosterExchangeItem(item))
            continue;

        if (item.action() == RosterExchangeItem::Add) {
            if (d->client->roster().find(item.jid(), true) == d->client->roster().end()) {
                dj_add(item.jid(), item.name(), item.groups(), true);
            }
        } else if (item.action() == RosterExchangeItem::Delete) {
            // dj_remove(item.jid());
        } else if (item.action() == RosterExchangeItem::Modify) {
            // TODO
        }
    }
}

void PsiAccount::eventFromXml(const PsiEvent::Ptr &e)
{
    if (e && e->type() == PsiEvent::Message) {
        checkLocalMessage(AccountIncomingMessage(e.staticCast<MessageEvent>()->message()), [this, e](bool hidden) {
            if (!hidden)
                handleEvent(e, FromXml);
        });
    } else {
        handleEvent(e, FromXml);
    }
}

#ifdef PSI_PLUGINS
void PsiAccount::createNewPluginEvent(int account, const QString &jid, const QString &descr, QObject *receiver,
                                      const char *slot)
{
    PluginEvent::Ptr pe(new PluginEvent(account, jid, descr, this));
    connect(pe.data(), &PluginEvent::activated, [receiver, slot](const QString &jid, int account) {
        QMetaObject::invokeMethod(receiver, slot, Qt::DirectConnection, Q_ARG(const QString &, jid),
                                  Q_ARG(int, account));
    });
    handleEvent(pe, IncomingStanza);
}

void PsiAccount::createNewMessageEvent(const QDomElement &element)
{
    Stanza stanza = client()->stream().createStanza(addCorrectNS(element));

    XMPP::Message message;
    message.fromStanza(stanza, client()->manualTimeZoneOffset(), client()->timeZoneOffset());
    processIncomingMessage(AccountIncomingMessage(message));
}
#endif

// handle an incoming event
void PsiAccount::handleEvent(const PsiEvent::Ptr &e, ActivationType activationType,
                             const AccountIncomingMessage *incoming, bool transient)
{
    PsiOptions *o = PsiOptions::instance();
    if (e && activationType != FromXml) {
        setEnabled();
    }

    bool                    doPopup    = false;
    bool                    putToQueue = true;
    PopupManager::PopupType popupType  = PopupManager::AlertNone;
    SoundType               soundType  = eNone;

    // The occupant may have left before delivery. A MUC private chat
    // still belongs to the full JID, even if the room is in the roster.
    const bool roomPrivate = e->type() == PsiEvent::Message
        && (AccountIncomingMessage::isMarkedRoomPrivate(e.staticCast<MessageEvent>()->message())
            || isRoomPrivatePeer(e->from()));
    Jid                   j;
    QList<UserListItem *> ul = findRelevant(e->from());
    if (roomPrivate) {
        j = e->from();
    } else if (ul.isEmpty()) {
        // if groupchat, then we want the full JID
        if (findGCContact(e->from())) {
            j = e->from();
        } else {
            Jid bare = e->from().bare();
            Jid reg  = bare.withResource("registered");

            // see if we have a "registered" variant of the jid
            if (findFirstRelevant(reg)) {
                j = reg;
                e->setFrom(reg); // HACK!!
            }
            // retain full jid if sent to "registered"
            else if (e->from().resource() == "registered")
                j = e->from();
            // otherwise don't use the resource for new entries
            else
                j = bare;
        }
    } else {
        j = ul.first()->jid();
    }

    e->setJid(j);

#if defined(PSI_PLUGINS) && defined(DEPRECATED_EVENT_FILTER)
    QDomDocument doc;
    QDomElement  eXml = e->toXml(&doc);
    if (PluginManager::instance()->processEvent(this, eXml)) {
        return;
    } else {
        e->fromXml(psi(), this, &eXml);
    }
#endif

    if (d->psi->filterEvent(this, e)) {
        return;
    }

    MessageEvent::Ptr me = nullptr;
    if (e->type() == PsiEvent::Message)
        me = e.staticCast<MessageEvent>();

    if (activationType != FromXml && !transient) {
        if (e->type() == PsiEvent::Message || e->type() == PsiEvent::Auth) {
            if (!me || !me->message().displayMessage().body().isEmpty()
                || MessageForward::hasQuote(me->message().displayMessage())
                || MessageFileShares::hasFileShares(me->message().displayMessage())
                || me->message().displayMessage().containsHTML()
                || me->message().displayMessage().messageReceipt() == ReceiptReceived
                || !me->message().displayMessage().displayedMarkerId().isEmpty()
                || !me->message().displayMessage().reactions().targetId.isEmpty()
                || !me->message().displayMessage().retraction().isEmpty()) {
                bool isMuc = false;
#ifdef GROUPCHAT
                if (me && me->message().displayMessage().type() == Message::Type::Groupchat)
                    isMuc = true;
#endif
                if (!isMuc) {
                    Jid chatJid = e->from();
                    int type    = roomPrivate ? EDB::GroupChatContact : EDB::Contact;
                    logEvent(chatJid, e, type, me);
                } else {
                    // Live messages and the history delivered at room join use
                    // the same opt-in local history policy. A stanza ID helps
                    // reconcile with MAM but is not required for local history.
                    const auto message = me->message().displayMessage();
                    const auto room = message.from().withResource({});
                    if (!(message.processingHints() & (Message::NoStore | Message::NoPermanentStore)))
                        logEvent(room, e, EDB::GroupChat, me);
                    else
                        me->finishHistoryCommit(0, true);
                }
            }
        }
    }

    if (me) {
        const Message &m           = me->message();
        const Message  dm          = m.displayMessage();
        const bool     selfMessage = me->originLocal() || m.forwarded().type() == Forwarding::ForwardedCarbonsSent;
        auto rtt = incoming ? incoming->rttDelivery() : RttDelivery::None;
        if (rtt != RttDelivery::None
            && (!isConnected() || !loggedIn() || dm.from().resource().isEmpty()
                || dm.from().bare() == jid().bare() || findGCContact(dm.from())
                || groupchats().contains(dm.from().bare())))
            rtt = RttDelivery::None;
        if (transient && rtt == RttDelivery::None)
            return;

#ifdef PSI_PLUGINS
        // TODO(mck): clean up
        // UserListItem *ulItem=nullptr;
        // if ( !ul.isEmpty() )
        //    ulItem=ul.first();
        if (!selfMessage) {
            if (PluginManager::instance()->processMessage(this, e->from().full(), dm.body(), dm.subject())) {
                return;
            }
            if (incoming && activationType == IncomingStanza && !transient)
                PluginManager::instance()->notifyDirectMessage(this, *incoming);
        }
#endif
        // Receipts and transient chat events address existing matching dialogs;
        // neither opens a window or changes its selected resource.
        if (transient || dm.messageReceipt() == ReceiptReceived || !dm.displayedMarkerId().isEmpty()) {
            if (transient || rtt != RttDelivery::None
                || o->getOption("options.ui.notifications.request-receipts").toBool()) {
                const auto &dialogs = findChatDialogs(e->from(), roomPrivate);
                if (rtt != RttDelivery::None)
                    qCDebug(rttDeliveryLog) << "transient route" << int(rtt) << dialogs.size();
                for (ChatDlg *c : dialogs) {
                    if (c->autoSelectContact() || c->jid().resource().isEmpty()
                        || e->from().resource() == c->jid().resource()) {
                        c->incomingMessage(m, rtt);
                    }
                }
            }
            return;
        }

        // Pass message events to chat window
        if ((dm.containsEvents() || dm.chatState() != StateNone) && dm.body().isEmpty()
            && !MessageForward::hasQuote(dm) && dm.type() != Message::Type::Groupchat) {
            if (selfMessage) {
                return; // ignore own composing for carbon. TODO should we?
            }
            if (rtt != RttDelivery::None || o->getOption("options.messages.send-composing-events").toBool()) {
                ChatDlg *c = roomPrivate ? findChatDialog(e->from()) : findChatDialogEx(e->from());
                if (c) {
                    c->setJid(e->from());
                    c->incomingMessage(m, rtt);
                }
            }
            if (dm.chatState() == StateComposing) {
                doPopup    = true;
                putToQueue = false;
                popupType  = PopupManager::AlertComposing;
            } else {
                return;
            }
        }

        // pass chat messages directly to a chat window if possible (and deal with sound)
        else if (dm.type() == Message::Type::Chat) {
            Jid chatJid = m.displayJid();
            if (selfMessage)
                e->setOriginLocal(true);

            ChatDlg *c = roomPrivate ? findChatDialog(chatJid) : findChatDialogEx(chatJid);
            if (c && c->jid().resource().isEmpty())
                c->setJid(chatJid);

            // if the chat exists, and is either open in a tab,
            // or in a window
            if (c && (d->tabManager->isChatTabbed(c) || !c->isHidden())) {
                c->incomingMessage(m, rtt, me);
                soundType = eChat2;
                if (!selfMessage
                    && ((o->getOption("options.ui.chat.alert-for-already-open-chats").toBool() && !c->isActiveTab())
                        || (c->isTabbed() && c->getManagingTabDlg()->isHidden()))) {

                    // to alert the chat also, we put it in the queue
                    me->setSentToChatWindow(true);
                } else {
                    putToQueue = false;
                }
            } else {
                bool firstChat = !d->eventQueue->hasChats(e->from());
                soundType      = firstChat ? eChat1 : eChat2;
            }

            if (putToQueue && !selfMessage) {
                doPopup   = true;
                popupType = PopupManager::AlertChat;
            }
        } // /chat
        else if (dm.type() == Message::Type::Headline) {
            soundType = eHeadline;
            doPopup   = true;
            popupType = PopupManager::AlertHeadline;
        } // /headline
#ifdef GROUPCHAT
        else if (dm.type() == Message::Type::Groupchat) {
            putToQueue = false;
            if (activationType != FromXml) {
                GCMainDlg *c = findDialog<GCMainDlg *>(e->from());
                if (c) {
                    c->message(m, e);
                    // Unread highlights feed the same EventNotifier/tray queue
                    // as other unread messages. The dialog owns alert matching.
                    if (!c->isActiveTab() && c->isLastMessageAlert() && !dm.spooled()
                        && !dm.from().resource().isEmpty() && dm.from().resource() != c->nick())
                        putToQueue = true;
                }
            } else {
                // Only previously queued MUC events are restored from profile.
                putToQueue = true;
            }
        } // /groupchat
#endif
        else if (dm.type() == Message::Type::Normal) {
            soundType = eMessage;
            doPopup   = true;
            popupType = PopupManager::AlertMessage;
        } // /""
        else {
            soundType = eSystem;
        }

        if (selfMessage) {
            doPopup    = false;
            soundType  = eNone;
            putToQueue = false;
        }
        if (dm.type() == Message::Type::Error && !selfMessage && activationType == IncomingStanza) {
            auto *chat = roomPrivate ? findChatDialog(e->from()) : findChatDialogEx(e->from());
            if (chat && (chat->autoSelectContact() || chat->jid().resource().isEmpty()
                         || chat->jid().resource() == e->from().resource())
                && (d->tabManager->isChatTabbed(chat) || !chat->isHidden())) {
                chat->appendSysMsg(dm.body());
                putToQueue = !chat->isActiveTab();
            }
            doPopup   = putToQueue;
            popupType = PopupManager::AlertMessage;
        }
    } else if (e->type() == PsiEvent::HttpAuth) {
        soundType = eSystem;
    }
#ifdef WHITEBOARDING
    else if (e->type() == PsiEvent::Sxe) {
        soundType = eNone; // rings, see Private::updateRinging()
        doPopup   = true;
        popupType = PopupManager::AlertAvCall;
    }
#endif
    else if (e->type() == PsiEvent::File) {
        soundType = eIncomingFT;
        doPopup   = true;
        popupType = PopupManager::AlertFile;
    } else if (e->type() == PsiEvent::AvCallType) {
        soundType = eNone; // rings, see Private::updateRinging()
        doPopup   = true;
        popupType = PopupManager::AlertAvCall;
    } else if (e->type() == PsiEvent::RosterExchange) {
        RosterExchangeEvent::Ptr re = e.staticCast<RosterExchangeEvent>();
        RosterExchangeItems      items;
        for (const RosterExchangeItem &item : re->rosterExchangeItems()) {
            if (validRosterExchangeItem(item))
                items += item;
        }
        if (items.isEmpty()) {
            return;
        }
        re->setRosterExchangeItems(items);
        soundType = eSystem;
    } else if (e->type() == PsiEvent::Auth) {
        soundType = eSystem;

        AuthEvent::Ptr ae = e.staticCast<AuthEvent>();
        if (ae->authType() == "subscribe") {
            if (o->getOption("options.subscriptions.automatically-allow-authorization").toBool()) {
                // Check if we want to request auth as well
                UserListItem *u = d->userList.find(ae->from());
                if (!u
                    || (u->subscription().type() != Subscription::Both
                        && u->subscription().type() != Subscription::To)) {
                    dj_addAuth(ae->from(), ae->nick());
                } else {
                    dj_auth(ae->from());
                }
                putToQueue = false;
            }
        } else if (ae->authType() == "subscribed") {
            if (!o->getOption("options.ui.notifications.successful-subscription").toBool())
                putToQueue = false;
        } else if (ae->authType() == "unsubscribe") {
            putToQueue = false;
        }
    }
#ifdef PSI_PLUGINS
    else if (e->type() == PsiEvent::Plugin) {
        soundType = eSystem;
        doPopup   = true;
        popupType = PopupManager::AlertHeadline;
    }
#endif
    else {
        putToQueue = false;
        doPopup    = false;
    }

    if (doPopup && !d->noPopup(activationType)) {
        // The roster JID is for grouping events, not the sender of this event.
        const Jid popupJid = e->from().isEmpty() ? j : e->from();
        Resource r;
        UserListItem *u = findFirstRelevant(popupJid);
        if (u) {
            const auto resource = popupJid.resource().isEmpty() ? u->priority()
                                                                : u->userResourceList().find(popupJid.resource());
            if (resource != u->userResourceList().end())
                r = *resource;
        }

        if ((popupType == PopupManager::AlertChat
             && o->getOption("options.ui.notifications.passive-popups.incoming-chat").toBool())
            || (popupType == PopupManager::AlertMessage
                && o->getOption("options.ui.notifications.passive-popups.incoming-message").toBool())
            || (popupType == PopupManager::AlertHeadline
                && o->getOption("options.ui.notifications.passive-popups.incoming-headline").toBool())
            || (popupType == PopupManager::AlertFile
                && o->getOption("options.ui.notifications.passive-popups.incoming-file-transfer").toBool())
            || (popupType == PopupManager::AlertAvCall
                && o->getOption("options.ui.notifications.passive-popups.incoming-message").toBool())
            || (popupType == PopupManager::AlertComposing
                && o->getOption("options.ui.notifications.passive-popups.composing").toBool())) {
#ifdef PSI_PLUGINS
            if (e->type() != PsiEvent::Plugin) {
#endif
                psi()->popupManager()->doPopup(this, popupType, popupJid, r, u, e, false);
#ifdef PSI_PLUGINS
            } else {
                psi()->popupManager()->doPopup(this, j, IconsetFactory::iconPtr("psi/headline"), tr("Headline"),
                                               QPixmap(), nullptr, e->description(), false, popupType);
            }
#endif
        }
        emit startBounce();
    }

    if (soundType >= 0 && activationType != FromXml) {
        playSound(soundType);
    }

    if (putToQueue)
        queueEvent(e, activationType, roomPrivate);
    if (putToQueue && activationType != FromXml && (e->type() == PsiEvent::AvCallType || e->type() == PsiEvent::Sxe)) {
        d->ringingEvents.append(e.toWeakRef());
        d->updateRinging();
    }
}

UserListItem *PsiAccount::addUserListItem(const Jid &jid, const QString &nick, bool roomPrivate)
{
    // create item
    UserListItem *u = new UserListItem;
    u->setJid(jid);
    u->setInList(false);
    u->setAvatarFactory(avatarFactory());
    u->setName(nick);
    u->setConference(groupchats().contains(jid.full()));

    // is it a private groupchat?
    Jid        j = u->jid();
    GCContact *c = findGCContact(j);
    if (c || roomPrivate) {
        u->setName(j.resource());
        u->setPrivate(true);
    }
    if (c) {
        // make a resource so the contact appears online
        UserResource ur;
        ur.setName(j.resource());
        ur.setStatus(c->status);
        u->userResourceList().append(ur);
    }

    if (u->isConference()) {
        // make a resource so the contact appears online
        QString      name = j.node();
        UserResource ur;
        for (const ConferenceBookmark &c : d->bookmarkManager->conferences()) {
            if (c.jid().full() == j.bare())
                name = c.name();
        }
        u->setInList(true);
        u->setName(name);
        ur.setName("Muc");
        ur.setStatus(status());
        u->userResourceList().append(ur);
    }

    // treat it like a push  [pushinfo]
    // VCard info;
    // if(readUserInfo(item->jid, &info) && !info.field[vNickname].isEmpty())
    //    item->nick = info.field[vNickname];
    // else {
    //    if(localStatus != STATUS_OFFLINE)
    //        serv->getVCard(item->jid);
    //}

    d->userList.append(u);
    cpUpdate(*u);
    return u;
}

void PsiAccount::addMucItem(const Jid &jid)
{
    if (jid.isEmpty())
        return;
    UserListItem *u = find(jid);
    if (u) {
        d->removeEntry(jid);
        d->userList.removeAll(u);
        delete u;
    }
    if (!d->groupchats.contains(jid.bare()))
        d->groupchats += jid.bare();
    addUserListItem(jid.bare(), "");
}

// put an event into the event queue, and update the related alerts
void PsiAccount::queueEvent(const PsiEvent::Ptr &e, ActivationType activationType, bool roomPrivate)
{
    // do we have roster item for this?
    UserListItem *u = find(e->jid());
    if (!u) {
        QString nick;
        if (e->type() == PsiEvent::Auth) {
            AuthEvent::Ptr ae = e.staticCast<AuthEvent>();
            nick              = ae->nick();
        } else if (e->type() == PsiEvent::Message) {
            MessageEvent::Ptr me = e.staticCast<MessageEvent>();
            if (me->message().displayMessage().type() != Message::Type::Error)
                nick = me->nick();
        }

        u = addUserListItem(e->jid(), nick, roomPrivate);
    }

    // printf("queuing message from [%s] for [%s].\n", e->from().full().latin1(), e->jid().full().latin1());
    d->eventQueue->enqueue(e);

    updateReadNext(e->jid());
    if (PsiOptions::instance()->getOption("options.ui.contactlist.raise-on-new-event").toBool())
        d->psi->raiseMainwin();

    // update the roster
    cpUpdate(*u);

    // if we have both (option.popupMsgs || option.popupChats) && option.alertOpenChats,
    // then option.alertOpenChats will have NO USER-VISIBLE EFFECT as the
    // events will be immediately deleted from the event queue

    // FIXME: We shouldn't be doing this kind of stuff here, because this
    // function is named *queue*Event() not deleteThisMessageSometimes()
    if (!d->noPopupDialogs(activationType)) {
        bool doPopup = false;

        // Check to see if we need to popup
        if (e->type() == PsiEvent::Message) {
            MessageEvent::Ptr me = e.staticCast<MessageEvent>();
            const Message     dm = me->message().displayMessage();
            if (dm.type() == Message::Type::Chat)
                doPopup = PsiOptions::instance()->getOption("options.ui.chat.auto-popup").toBool();
            else if (dm.type() == Message::Type::Headline)
                doPopup = PsiOptions::instance()->getOption("options.ui.message.auto-popup-headlines").toBool();
            else
                doPopup = PsiOptions::instance()->getOption("options.ui.message.auto-popup").toBool();
        } else if (e->type() == PsiEvent::File) {
            doPopup = PsiOptions::instance()->getOption("options.ui.file-transfer.auto-popup").toBool();
        }
#ifdef PSI_PLUGINS
        else if (e->type() == PsiEvent::Plugin)
            doPopup = false;
#endif
        else {
            doPopup = PsiOptions::instance()->getOption("options.ui.message.auto-popup").toBool();
        }

        // Popup
        if (doPopup) {
            UserListItem *u = find(e->jid());
            if (u
                && (!PsiOptions::instance()
                         ->getOption("options.ui.notifications.popup-dialogs.suppress-when-not-on-roster")
                         .toBool()
                    || u->inList()))
                openNextEvent(*u, activationType);
        }
    }
}

// take the next event from the queue and display it
void PsiAccount::openNextEvent(const UserListItem &u, ActivationType activationType)
{
    PsiEvent::Ptr e = d->eventQueue->peek(u.jid());
    if (!e)
        return;
#ifdef PSI_PLUGINS
    if (e->type() == PsiEvent::Plugin) {
        PluginEvent::Ptr pe = e.staticCast<PluginEvent>();
        pe->activate();
        eventQueue()->dequeue(e);
        emit          queueChanged();
        UserListItem *u = e->account()->find(e->jid());
        if (u)
            e->account()->cpUpdate(*u);
        return;
    }
#endif

    psi()->processEvent(e, activationType);
}

void PsiAccount::openNextEvent(ActivationType activationType)
{
    PsiEvent::Ptr e = d->eventQueue->peekNext();
    if (!e)
        return;

    if (e->type() == PsiEvent::PGP) {
        psi()->processEvent(e, activationType);
        return;
    }

    UserListItem *u = find(e->jid());
    if (!u) {
        u = new UserListItem();
        u->setJid(e->jid());
        u->setInList(false);
        d->userList.append(u);
    }
    openNextEvent(*u, activationType);
}

int PsiAccount::forwardPendingEvents(const Jid &jid)
{
    QList<PsiEvent::Ptr> chatList;
    d->eventQueue->extractMessages(&chatList);
    for (const PsiEvent::Ptr &e : std::as_const(chatList)) {
        MessageEvent::Ptr me = e.staticCast<MessageEvent>();
        Message           m  = me->message();
        if (m.forwarded().isCarbons())
            continue;

        AddressList oFrom = m.findAddresses(Address::OriginalFrom);
        AddressList oTo   = m.findAddresses(Address::OriginalTo);

        if (oFrom.count() == 0)
            m.addAddress(Address(Address::OriginalFrom, m.from()));
        if (oTo.count() == 0)
            m.addAddress(Address(Address::OriginalTo, m.to()));

        m.setTimeStamp(m.timeStamp(), true);
        m.setTo(jid);
        m.setFrom("");

        d->client->sendMessage(m);

        // update the eventdlg
        UserListItem *u = find(e->jid());

        // update the contact
        if (u) {
            cpUpdate(*u);
        }

        updateReadNext(u->jid());
    }
    return chatList.count();
}

void PsiAccount::updateReadNext(const Jid &j)
{
    // update eventdlg's read-next
    EventDlg *w = findDialog<EventDlg *>(j);
    if (w) {
        PsiIcon *nextAnim   = nullptr;
        int      nextAmount = d->eventQueue->count(j);
        if (nextAmount > 0)
            nextAnim = PsiIconset::instance()->event2icon(d->eventQueue->peek(j));
        w->updateReadNext(nextAnim, nextAmount);
    }

    emit queueChanged();
}

void PsiAccount::processReadNext(const Jid &j)
{
    UserListItem *u = find(j);
    if (u)
        processReadNext(*u);
}

void PsiAccount::processReadNext(const UserListItem &u)
{
    EventDlg *w = findDialog<EventDlg *>(u.jid());
    if (!w) {
        // this should NEVER happen
        return;
    }

    // peek the event
    PsiEvent::Ptr e = d->eventQueue->peek(u.jid());
    if (!e)
        return;

    bool isChat = false;
#ifdef GROUPCHAT
    bool isMuc = false;
#endif
    if (e->type() == PsiEvent::Message) {
        MessageEvent::Ptr me = e.staticCast<MessageEvent>();
        const Message    &dm = me->message().displayMessage();
        if (dm.type() == Message::Type::Chat && dm.getForm().fields().empty())
            isChat = true;
#ifdef GROUPCHAT
        else if (dm.type() == Message::Type::Groupchat)
            isMuc = true;
#endif
    }

    // if it's a chat message, just open the chat window.  there is no need to do
    // further processing.  the chat window will remove it from the queue, update
    // the cvlist, etc etc.
    if (isChat) {
        openChat(e->from(), UserAction);
        return;
    }

#ifdef GROUPCHAT
    if (isMuc) {
        GCMainDlg *c = findDialog<GCMainDlg *>(e->from());
        if (c) {
            c->bringToFront(true);
            return;
        }
    }
#endif

    // remove from queue
    e = d->eventQueue->dequeue(u.jid());

    // update the eventdlg
    w->updateEvent(e);

    // update the contact
    cpUpdate(u);

    updateReadNext(u.jid());
}

void PsiAccount::processChatsHelper(const Jid &j, bool removeEvents)
{
    // printf("processing chats for [%s]\n", j.full().latin1());
    ChatDlg *c = findChatDialogEx(j);
    if (!c)
        return;
    // extract the chats
    QList<PsiEvent::Ptr> chatList;
    const bool compareResources = !c->autoSelectContact() || isRoomPrivatePeer(j)
        || d->groupchats.contains(j.bare());

    d->eventQueue->extractChats(&chatList, j, compareResources, removeEvents);

    if (!chatList.isEmpty()) {
        // dump the chats into the chat window, and remove the related cvlist alerts

        // TODO FIXME: Contact's status changes should also be cached in order to
        // insert them to chatdlg correctly.
        //
        // 15:07 *mblsha is Online
        // 15:15 *mblsha is Offline
        // 15:10 <mblsha> hello!

        for (const PsiEvent::Ptr &e : std::as_const(chatList)) {
            if (e->type() == PsiEvent::Message) {
                MessageEvent::Ptr me = e.staticCast<MessageEvent>();
                // process the message
                if (!me->sentToChatWindow()) {
                    c->incomingMessage(me->message(), RttDelivery::None, me);
                    me->setSentToChatWindow(true);
                }
            }
        }

        if (removeEvents) {
            QList<UserListItem *> ul = findRelevant(j);
            if (!ul.isEmpty()) {
                UserListItem *u = ul.first();
                cpUpdate(*u);
                updateReadNext(u->jid());
            }
        }
    }
}

void PsiAccount::processChats(const Jid &j) { processChatsHelper(j, true); }

ChatDlg *PsiAccount::openChat(const Jid &j, ActivationType activationType)
{
    ChatDlg *chat = ensureChatDlg(j);
    chat->ensureTabbedCorrectly();

    processChats(j);
    if (activationType == UserAction) {
        chat->bringToFront(true);
    } else if (activationType == UserPassiveAction) {
        chat->bringToFront(false);
        TabDlg *dlg = chat->getManagingTabDlg();
        if (dlg) {
            QTimer::singleShot(1000, dlg, SLOT(showTabWithoutActivation()));
        }
    }
    return chat;
}

void PsiAccount::chatMessagesRead(const Jid &j)
{
    //    if(PsiOptions::instance()->getOption("options.ui.chat.alert-for-already-open-chats").toBool()) {
    processChats(j);
    //    }
}

#ifdef GROUPCHAT
void PsiAccount::groupChatMessagesRead(const Jid &j)
{
    d->eventQueue->clear(j);

    QList<UserListItem *> ul = findRelevant(j);
    if (!ul.isEmpty()) {
        UserListItem *u = ul.first();
        cpUpdate(*u);
    }
}
#endif

void PsiAccount::logEvent(const Jid &j, const PsiEvent::Ptr &e, int type, const MessageEvent::Ptr &delivery)
{
    const auto notStored = [&delivery] {
        if (delivery)
            delivery->finishHistoryCommit(0, true);
    };
    if (e->type() == PsiEvent::Message) {
        const auto message = e.staticCast<MessageEvent>()->message().displayMessage();
        // Respect no-store hints on body-bearing messages. Existing receipt
        // and marker persistence policy is not changed here.
        if ((!message.body().isEmpty() || message.containsHTML() || MessageForward::hasQuote(message)
             || MessageFileShares::hasFileShares(message))
            && (message.processingHints() & (Message::NoStore | Message::NoPermanentStore))) {
            notStored();
            return;
        }
    }
    if (!(type == EDB::Contact ? directHistoryEnabled(j) : d->acc.opt_log)) {
        notStored();
        return;
    }

    if (type == EDB::GroupChat
        && (!mucHistoryLoggingEnabled(j) || !(edb()->features() & EDB::ArchiveCache))) {
        notStored();
        return;
    }

    if (type == EDB::GroupChatContact) {
        if (!PsiOptions::instance()->getOption("options.history.store-muc-private").toBool()
            || (edb()->features() & EDB::PrivateContacts) == 0) {
            notStored();
            return;
        }
    }

    EDBHandle *h = new EDBHandle(d->psi->edb());
    const auto commit = delivery ? delivery->beginHistoryCommit() : MessageHistoryCommit::Ptr();
    connect(h, &EDBHandle::finished, h, [h, commit] {
        // The handle retires even if the account disconnected while SQL
        // owned the serialized append.
        h->deleteLater();
        if (commit)
            commit->finish(h->writtenPayloadMatches() ? h->writtenEventId() : 0);
    });
    h->append(id(), j, e, type);
}

static Status roomPresence(const ContactSettings *settings, const QString &host, const QString &room, Status s)
{
    if (s.isAvailable() && !s.isInvisible() && settings->keepRoomOnline(Jid(room, host).bare())) {
        s.setType(Status::Online);
        s.setStatus(QString());
        s.setTimeStamp(QDateTime());
        s.setXSigned(QString());
    }
    return s;
}

bool PsiAccount::groupChatJoin(const QString &host, const QString &room, const QString &nick, const QString &pass,
                               bool nohistory, const QDateTime &localHistoryTime)
{
    Status s = d->ownAvatar.forPresence(roomPresence(d->contactSettings, host, room, d->loginStatus));
    s.setXSigned("");
    if (nohistory)
        return d->client->groupChatJoin(host, room, nick, pass, 0, -1, -1, {}, s);
    else {
        const auto *w = findDialog<GCMainDlg *>(Jid(room, host));
        const auto last = w && w->lastMsgTime().isValid() ? w->lastMsgTime() : localHistoryTime;
        const auto since = MucJoinHistory::irisSince(last, QDateTime::currentDateTimeUtc());

        return d->client->groupChatJoin(
            host, room, nick, pass, PsiOptions::instance()->getOption("options.muc.context.maxchars").toInt(),
            PsiOptions::instance()->getOption("options.muc.context.maxstanzas").toInt(),
            PsiOptions::instance()->getOption("options.muc.context.seconds").toInt(), since, s);
    }
}

void PsiAccount::groupChatChangeNick(const QString &host, const QString &room, const QString &nick, const Status &s)
{
    const auto presence = roomPresence(d->contactSettings, host, room, s);
    d->client->groupChatChangeNick(host, room, nick, d->ownAvatar.forPresence(presence));
}

void PsiAccount::groupChatSetStatus(const QString &host, const QString &room, const Status &s)
{
    const auto presence = roomPresence(d->contactSettings, host, room, s);
    d->client->groupChatSetStatus(host, room, d->ownAvatar.forPresence(presence));
}

void PsiAccount::groupChatLeave(const QString &host, const QString &room)
{
    Jid j(room + '@' + host);
    d->groupchats.removeAll(j.bare());
    d->client->groupChatLeave(host, room,
                              PsiOptions::instance()->getOption("options.muc.leave-status-message").toString());
    UserListItem *u = find(j);
    if (u) {
        d->removeEntry(j);
        d->userList.removeAll(u);
        delete u;
    }
}

bool PsiAccount::directHistoryEnabled(const Jid &peer) const
{
    return d->contactSettings->logDirect(peer.bare(), d->acc.opt_log);
}

bool PsiAccount::mucHistoryEnabled(const Jid &room) const
{
    return d->contactSettings->historyEnabled(room.bare());
}

bool PsiAccount::mucHistoryLoggingEnabled(const Jid &room) const
{
    return d->acc.opt_log && mucHistoryEnabled(room);
}

void PsiAccount::shareImage(const Jid &target, const QImage &image, const QString &description,
                            std::function<void(const QString &getUrl)> callback)
{
    Q_UNUSED(target)
    Q_UNUSED(description)

    // this method is intended to use xep-0385. But let's do something simple first. xep-0385 will be
    // implemented later
    auto buffer = new QBuffer();
    buffer->open(QIODevice::ReadWrite);
    image.save(buffer, "PNG");
    buffer->seek(0);

    auto hfu = d->client->httpFileUploadManager()->upload(
        buffer, size_t(buffer->size()),
        QString("psi-share-%1.png").arg(QString::number(QDateTime::currentMSecsSinceEpoch())),
        QLatin1String("image/png"));
    buffer->setParent(hfu);

    connect(hfu, &HttpFileUpload::finished, this, [hfu, callback]() {
        if (hfu->success()) {
            callback(hfu->getHttpSlot().get.url);
        } else {
            callback(QString());
        }

        hfu->deleteLater();
    });
}

bool PsiAccount::isRoomPrivatePeer(const Jid &j) const
{
    if (j.resource().isEmpty())
        return false;
    if (d->groupchats.contains(j.bare()) || findGCContact(j))
        return true;
    const auto *item = find(j);
    return item && item->isPrivate();
}

GCContact *PsiAccount::findGCContact(const Jid &j) const
{
    for (GCContact *c : std::as_const(d->gcbank)) {
        if (c->jid.compare(j))
            return c;
    }
    return nullptr;
}

Status PsiAccount::gcContactStatus(const Jid &j)
{
    GCContact *c = findGCContact(j);
    if (c) {
        return c->status;
    } else {
        return Status();
    }
}

const QStringList &PsiAccount::groupchats() const { return d->groupchats; }

void PsiAccount::client_groupChatJoined(const Jid &j)
{
#ifdef GROUPCHAT
    // d->client->groupChatSetStatus(j.host(), j.user(), d->loginStatus);

    GCMainDlg *m = findDialog<GCMainDlg *>(Jid(j.bare()));
    if (m) {
        m->setPassword(d->client->groupChatPassword(j.domain(), j.node()));
        m->joined();
        return;
    }
    MUCJoinDlg *w = findDialog<MUCJoinDlg *>(j);
    if (!w)
        return;
    auto r = w->getReason();
    w->joined();

    GCMainDlg *chat = new GCMainDlg(this, j, d->tabManager);
    chat->setPassword(d->client->groupChatPassword(j.domain(), j.node()));
    connect(chat, &GCMainDlg::aSend, this, [chat](Message &msg) { chat->sendMessage(msg); });
    connect(chat, &GCMainDlg::messagesRead, this, &PsiAccount::groupChatMessagesRead);
    connect(chat, &GCMainDlg::unreadStateChanged, this, &PsiAccount::mucUnreadChanged);
    connect(chat, &QObject::destroyed, this, [this] {
        // Let PsiAccount's dialog registry finish removing the destroyed room.
        QTimer::singleShot(0, this, [this] { emit mucUnreadChanged(); });
    });
    emit mucUnreadChanged();
    connect(d->psi, &PsiCon::emitOptionsUpdate, chat, &GCMainDlg::optionsUpdate);
    // This window did not exist when groupChatJoined was emitted. Complete
    // the same transition as a rejoined window, including archive readiness.
    chat->joined();

    if (r != MUCJoinDlg::MucAutoJoin
        || !PsiOptions::instance()->getOption("options.ui.muc.hide-on-autojoin").toBool()) {
        chat->ensureTabbedCorrectly();
        chat->bringToFront();
    }

#endif
}

void PsiAccount::client_groupChatLeft(const Jid &j)
{
    // remove all associated groupchat contacts from the bank
    for (QList<GCContact *>::Iterator it = d->gcbank.begin(); it != d->gcbank.end();) {
        GCContact *c = *it;

        // contact from this room?
        if (!c->jid.compare(j, false)) {
            ++it;
            continue;
        }
        if (auto *u = find(c->jid))
            simulateContactOffline(u);
        it = d->gcbank.erase(it);
        delete c;
    }
}

void PsiAccount::client_groupChatPresence(const Jid &j, const Status &s)
{
#ifdef GROUPCHAT
    GCMainDlg *w = findDialog<GCMainDlg *>(Jid(j.bare()));
    if (j.resource().isEmpty()) {
        if (w)
            w->gcSelfPresence(s);
        return;
    }
    GCContact *c = findGCContact(j);
    if (!c) {
        c      = new GCContact;
        c->jid = j;
        d->gcbank.append(c);
    }
    c->updateStatus(s);

    // Even a joined room without an open GC dialog needs an occupant identity
    // and an owner for its encrypted groupchat session.
    if (!w)
        return;
    w->presence(j.resource(), s);

    // pass through the core presence handling also (so that roster items
    // from groupchat contacts get a resource as well
    Resource r;
    r.setName(j.resource());
    r.setStatus(s);
    if (s.isAvailable())
        client_resourceAvailable(j, r);
    else
        client_resourceUnavailable(j, j.resource());
#endif
}

void PsiAccount::client_groupChatError(const Jid &j, int code, const QString &str)
{
#ifdef GROUPCHAT
    GCMainDlg *w = findDialog<GCMainDlg *>(Jid(j.bare()));
    if (w) {
        w->error(code, str);
    } else {
        MUCJoinDlg *w = findDialog<MUCJoinDlg *>(j);
        if (w) {
            w->error(code, str);
        }
    }
#endif
}

QStringList PsiAccount::hiddenChats(const Jid &j) const
{
    QStringList list;

    const auto &chats = findDialogs<ChatDlg *>(j, false);
    for (ChatDlg *chat : chats)
        list += chat->jid().resource();

    return list;
}

bool PsiAccount::canPublishNick() const { return isAvailable() && !isServerless() && !d->publishingNick; }

void PsiAccount::publishNick(const QString &nick)
{
    if (!canPublishNick() || nick.trimmed().isEmpty()) {
        emit nickPublicationFinished({ tr("Connect before updating your nickname.") });
        return;
    }
    syncNick(nick, VCardPublication::NickSource::Editor, [this](const QStringList &errors) {
        emit nickPublicationFinished(errors);
    });
}

void PsiAccount::syncNick(const QString &nick, VCardPublication::NickSource source,
                          std::function<void(const QStringList &)> done)
{
    d->publishingNick = true;
    VCardFactory::instance()->publishOwnNick(this, nick, source, [this, nick, done](bool saved, const QStringList &errors) {
        if (saved) {
            d->nickFromVCard = true;
            d->vcardChecked = true;
            setNick(nick.isEmpty() ? d->jid.node() : nick);
        }
        d->publishingNick = false;
        emit nickPublicationStateChanged();
        done(errors);
    });
    if (d->publishingNick)
        emit nickPublicationStateChanged();
}

void PsiAccount::watchProfileNick(const QString &nick, const QList<Task *> &writes,
                                  std::function<void(const QStringList &)> done)
{
    // The profile's first write is vCard4. A separate photo upload can fail
    // without invalidating an acknowledged nickname change.
    d->publishingNick = true;
    emit nickPublicationStateChanged();
    auto confirmed = std::make_shared<bool>(false);
    auto *profile = writes.first();
    if (profile)
        connect(profile, &Task::finished, this, [profile, confirmed] { *confirmed = profile->success(); });
    const auto owner = jid();
    VCardPublication::watchWrites(this, writes, [this, owner, nick, confirmed, done](const QStringList &errors) {
        if (!*confirmed || !owner.compare(jid(), false) || !isAvailable()) {
            d->publishingNick = false;
            emit nickPublicationStateChanged();
            done(errors);
            return;
        }
        syncNick(nick, VCardPublication::NickSource::Profile, [done, errors](const QStringList &syncErrors) {
            done(errors + syncErrors);
        });
    });
}

void PsiAccount::ownNickEvent(const QString &nick, VCardPublication::NickSource source)
{
    if (!canPublishNick())
        return;
    const auto cached = VCardFactory::instance()->vcard(jid()).nickName().preferred().data.value(0);
    if (cached == nick) {
        if (!nick.isEmpty() && this->nick() != nick)
            setNick(nick);
        return;
    }
    syncNick(nick, source, [](const QStringList &errors) {
        if (!errors.isEmpty())
            qWarning() << "Nickname synchronization failed" << errors;
    });
}

void PsiAccount::setNick(const QString &nick)
{
    d->self.setName(nick);
    cpUpdate(d->self);
    emit nickChanged();
}

QString PsiAccount::nick() const { return JIDUtil::nickOrJid(d->self.name(), d->jid.node()); }

const Activity &PsiAccount::activity() const { return d->self.activity(); }

const GeoLocation &PsiAccount::geolocation() const { return d->self.geoLocation(); }

const Mood &PsiAccount::mood() const { return d->self.mood(); }

void PsiAccount::verifyStatus(const Jid &j, const Status &s)
{
#ifdef HAVE_PGPUTIL
    GpgTransaction *transaction = new GpgTransaction(GpgTransaction::Type::Verify, QString());
    connect(transaction, &GpgTransaction::transactionFinished, this, &PsiAccount::pgp_verifyFinished);

    transaction->setJid(j);
    transaction->setData(s.status().toUtf8());
    transaction->setStdInString(PGPUtil::instance().addHeaderFooter(s.xsigned(), 1));
    transaction->start();
#endif
}

void PsiAccount::pgp_verifyFinished()
{
#ifdef HAVE_PGPUTIL
    GpgTransaction *transaction = static_cast<GpgTransaction *>(sender());

    const Jid  &j     = transaction->jid();
    const auto &items = findRelevant(j);
    for (UserListItem *u : items) {
        UserResourceList::Iterator rit   = u->userResourceList().find(j.resource());
        bool                       found = !(rit == u->userResourceList().end());
        if (!found)
            continue;
        UserResource &ur = *rit;

        if (transaction->success()) {
            const auto &signature = PGPUtil::parseSecureMessageSignature(transaction->stdOutString());

            ur.setPublicKeyID(signature.publicKeyId);
            ur.setPgpVerifyStatus(signature.identityResult);
            ur.setSigTimestamp(QDateTime::fromSecsSinceEpoch(signature.sigTimestamp));

            if (u->publicKeyID().isEmpty() && PsiOptions::instance()->getOption("options.pgp.auto-assign").toBool()) {
                if (!signature.publicKeyId.isEmpty()) {
                    u->setPublicKeyID(signature.publicKeyId);
                }
            }
        } else {
            ur.setPgpVerifyStatus(-1);
        }
        cpUpdate(*u);
    }

    transaction->deleteLater();
#endif
}

int PsiAccount::sendPgpEncryptedMessage(const Message &m, const MessageEvent::Ptr &delivery)
{
#ifdef HAVE_PGPUTIL
    if (!ensureKey(m.to()))
        return -1;

    QString keyID = findFirstRelevant(m.to())->publicKeyID();
    if (keyID.isEmpty())
        return -1;

    GpgTransaction *transaction = new GpgTransaction(GpgTransaction::Type::Encrypt, keyID);
    connect(transaction, &GpgTransaction::transactionFinished, this, [this, transaction, delivery] {
        pgp_encryptFinished(transaction, delivery);
    });

    transaction->setOrigMessage(m);
    transaction->setStdInString(m.body());
    transaction->start();
    return transaction->id();
#else
    Q_ASSERT(false);
    return -1;
#endif
}

void PsiAccount::pgp_encryptFinished(GpgTransaction *transaction, const MessageEvent::Ptr &delivery)
{
#ifdef HAVE_PGPUTIL
    if (!transaction)
        return;

    if (transaction->success()) {
        const Message &origMsg = transaction->origMessage();

        // log the message here, before we encrypt it
        {
            MessageEvent::Ptr me(new MessageEvent(origMsg, this));
            me->setOriginLocal(true);
            me->setTimeStamp(QDateTime::currentDateTime());
            logEvent(origMsg.to(), me, EDB::Contact, delivery);
        }

        Message mwrap;
        mwrap.setTo(origMsg.to());
        mwrap.setType(origMsg.type());
        QString enc = PGPUtil::instance().stripHeaderFooter(transaction->stdOutString());
        mwrap.setBody(tr("[ERROR: This message is encrypted, and you are unable to decrypt it.]"));
        mwrap.setXEncrypted(enc);
        mwrap.setWasEncrypted(true);
        mwrap.setEncryptionProtocol("Legacy OpenPGP");
        // FIXME: Should be done cleaner, with an extra method in Iris
        if (origMsg.containsEvent(OfflineEvent))
            mwrap.addEvent(OfflineEvent);
        if (origMsg.containsEvent(DeliveredEvent))
            mwrap.addEvent(DeliveredEvent);
        if (origMsg.containsEvent(DisplayedEvent))
            mwrap.addEvent(DisplayedEvent);
        if (origMsg.containsEvent(ComposingEvent))
            mwrap.addEvent(ComposingEvent);
        if (origMsg.containsEvent(CancelEvent))
            mwrap.addEvent(CancelEvent);
        if (origMsg.messageReceipt() == ReceiptRequest)
            mwrap.setMessageReceipt(ReceiptRequest);
        mwrap.setChatState(origMsg.chatState());
        mwrap.setId(origMsg.id());
        dj_sendMessage(mwrap);
    } else if (delivery) {
        delivery->finishHistoryCommit(0);
    }

    emit encryptedMessageSent(transaction->id(), transaction->success(), transaction->exitCode(),
                              transaction->errorString());
    transaction->deleteLater();
#else
    Q_UNUSED(transaction);
    Q_UNUSED(delivery);
#endif
}

void PsiAccount::processPgpEncryptedMessage(const Message &m)
{
#ifdef HAVE_PGPUTIL
    GpgTransaction *transaction = new GpgTransaction(GpgTransaction::Type::Decrypt, pgpKeyId());
    connect(transaction, &GpgTransaction::transactionFinished, this, &PsiAccount::pgp_decryptFinished);

    transaction->setOrigMessage(m);
    transaction->setStdInString(PGPUtil::instance().addHeaderFooter(m.displayMessage().xencrypted(), 0));
    transaction->start();
#endif
}

void PsiAccount::pgp_decryptFinished()
{
#ifdef HAVE_PGPUTIL
    GpgTransaction *transaction = dynamic_cast<GpgTransaction *>(sender());
    if (!transaction)
        return;
    Message m  = transaction->origMessage();
    Message dm = m.displayMessage();
    if (transaction->success()) {
        dm.setBody(transaction->stdOutString());
        dm.setXEncrypted({});
        dm.setWasEncrypted(true);
        dm.setEncryptionProtocol("Legacy OpenPGP");
        AccountIncomingMessage decrypted(m);
        if (!d->messageQueue.isEmpty())
            decrypted.mucAuthor = d->messageQueue.first().mucAuthor;
        processIncomingMessage(decrypted);
    } else {
        if (loggedIn() && m.forwarded().type() != Forwarding::ForwardedCarbonsSent) {
            Message m;
            m.setTo(dm.displayJid());
            m.setType(Message::Type::Error);
            if (!dm.id().isEmpty())
                m.setId(dm.id());
            m.setBody(dm.body());

            m.setError(Stanza::Error(Stanza::Error::ErrorType::Modify, Stanza::Error::ErrorCond::NotAcceptable,
                                     "Unable to decrypt"));
            d->client->sendMessage(m);
        }
    }
    transaction->deleteLater();

    processPgpEncryptedMessageDone();
#endif
}

void PsiAccount::processMessageQueue()
{
    while (!d->messageQueue.isEmpty()) {
        const auto incoming = d->messageQueue.first();

#ifdef HAVE_PGPUTIL
        // encrypted?
        if (PGPUtil::instance().pgpAvailable() && !incoming.message.displayMessage().xencrypted().isEmpty()) {
            processPgpEncryptedMessageNext();
            break;
        }
#endif

        processIncomingMessage(incoming);
        d->messageQueue.removeFirst();
    }
}

void PsiAccount::processPgpEncryptedMessageNext()
{
    if (d->pgpDecryptPending || d->messageQueue.isEmpty())
        return;
    // Reserve the queue head across both the asynchronous privacy check and
    // decryption. A message from another peer must not start this head twice.
    d->pgpDecryptPending = true;
    // 'peek' and try to process it
    const auto incoming = d->messageQueue.first();
    checkLocalMessage(incoming, [this, incoming](bool hidden) {
        if (d->messageQueue.isEmpty()) {
            d->pgpDecryptPending = false;
            return;
        }
        if (hidden)
            processPgpEncryptedMessageDone();
        else
            processPgpEncryptedMessage(incoming.message);
    });
}

void PsiAccount::processPgpEncryptedMessageDone()
{
    d->pgpDecryptPending = false;
    // 'pop' the message
    if (!d->messageQueue.isEmpty())
        d->messageQueue.removeFirst();

    // do the rest of the queue
    processMessageQueue();
}

void PsiAccount::optionsUpdate()
{
    PsiOptions *o = PsiOptions::instance();
    profileUpdateEntry(d->self);

    // Tune
#ifdef USE_PEP // Tune cleaning not working. It's implemented in psicon.cpp in PsiCon::optionChanged
    bool publish = o->getOption("options.extended-presence.tune.publish").toBool();
    if (!d->lastTune.isNull() && !publish) {
        publishTune(Tune());
    } else if (d->lastTune.isNull() && publish) {
        Tune current = d->psi->tuneManager()->currentTune();
        if (!current.isNull())
            publishTune(current);
    }
#endif

    // Remote Controlling
    setRCEnabled(o->getOption("options.external-control.adhoc-remote-control.enable").toBool());

    // Roster item exchange
    d->rosterItemExchangeTask->setIgnoreNonRoster(o->getOption("options.messages.ignore-non-roster-contacts").toBool());

    // Caps manager
    d->client->capsManager()->setEnabled(o->getOption("options.service-discovery.enable-entity-capabilities").toBool());

    bool ok;
    int  ftPort = o->getOption(QString::fromLatin1("options.p2p.bytestreams.listen-port")).toInt(&ok);
    if (ok && ftPort > 0 && ftPort < 65536) {
        d->client->jingleICEManager()->setBasePort(quint16(ftPort));
    }

    updateFeatures();
}

void PsiAccount::setRCEnabled(bool b)
{
    // DNS-SD identities are not authenticated. Do not inherit remote-control
    // permissions intended for authenticated server accounts.
    b = b && !isServerless();
    if (b && !d->rcSetStatusServer) {
        d->rcSetStatusServer  = new RCSetStatusServer(d->ahcManager);
        d->rcForwardServer    = new RCForwardServer(d->ahcManager);
        d->rcLeaveMucServer   = new RCLeaveMucServer(d->ahcManager);
        d->rcSetOptionsServer = new RCSetOptionsServer(d->ahcManager, d->psi);
    } else if (!b && d->rcSetStatusServer) {
        delete d->rcSetStatusServer;
        d->rcSetStatusServer = nullptr;
        delete d->rcForwardServer;
        d->rcForwardServer = nullptr;
        delete d->rcLeaveMucServer;
        d->rcLeaveMucServer = nullptr;
        delete d->rcSetOptionsServer;
        d->rcSetOptionsServer = nullptr;
    }
}

void PsiAccount::invokeGCMessage(const Jid &j)
{
    GCContact *c = findGCContact(j);
    if (!c)
        return;

    // create dummy item, open chat, then destroy item.  HORRIBLE HACK!
    UserListItem *u = new UserListItem;
    u->setJid(j);
    u->setInList(false);
    u->setName(j.resource());
    u->setPrivate(true);
    u->setAvatarFactory(avatarFactory());

    // make a resource so the contact appears online
    UserResource ur;
    ur.setName(j.resource());
    ur.setStatus(c->status);
    u->userResourceList().append(ur);

    d->userList.append(u);
    actionSendMessage(j);
    d->userList.removeAll(u);
    delete u;
}

ChatDlg *PsiAccount::invokeGCChat(const Jid &j)
{
    GCContact *c = findGCContact(j);
    if (!c)
        return nullptr;

    // create dummy item, open chat, then destroy item.  HORRIBLE HACK!
    // note: we no longer destroy the item (commented out below)
    UserListItem *u = new UserListItem;
    u->setJid(j);
    u->setInList(false);
    u->setName(j.resource());
    u->setPrivate(true);
    u->setAvatarFactory(avatarFactory());

    // make a resource so the contact appears online
    UserResource ur;
    ur.setName(j.resource());
    ur.setStatus(c->status);
    u->userResourceList().append(ur);

    d->userList.append(u);
    auto *chat = actionOpenChat(j);
    cpUpdate(*u);
    return chat;
}

void PsiAccount::invokeGCInfo(const Jid &j) { actionInfo(j); }

void PsiAccount::toggleSecurity(const Jid &j, bool b)
{
    UserListItem *u = findFirstRelevant(j);
    if (!u)
        return;

    bool isBare     = j.resource().isEmpty();
    bool isPriority = false;

    // sick sick sick sick sick sick
    UserResource *r1, *r2;
    r1 = r2                        = nullptr;
    UserResourceList::Iterator it1 = u->userResourceList().find(j.resource());
    UserResourceList::Iterator it2 = u->userResourceList().priority();
    r1                             = (it1 != u->userResourceList().end() ? &(*it1) : nullptr);
    r2                             = (it2 != u->userResourceList().end() ? &(*it2) : nullptr);
    if (r1 && (r1 == r2))
        isPriority = true;

    bool needUpdate = false;
    bool sec        = u->isSecure(j.resource());
    if (sec != b) {
        u->setSecure(j.resource(), b);
        needUpdate = true;
    }
    if (isBare && r2) {
        sec = u->isSecure(r2->name());
        if (sec != b) {
            u->setSecure(r2->name(), b);
            needUpdate = true;
        }
    }
    if (isPriority) {
        sec = u->isSecure("");
        if (sec != b) {
            u->setSecure("", b);
            needUpdate = true;
        }
    }

    if (needUpdate) {
        cpUpdate(*u);
    }
}

bool PsiAccount::ensureKey(const Jid &j)
{
#ifdef HAVE_PGPUTIL
    if (!PGPUtil::instance().pgpAvailable())
        return false;

    UserListItem *u = findFirstRelevant(j);
    if (!u)
        return false;

    // no key?
    if (u->publicKeyID().isEmpty()) {
        // does the user have any presence signed with a key?
        QString                 akey;
        const UserResourceList &rl = u->userResourceList();
        for (const auto &r : rl) {
            if (!r.publicKeyID().isEmpty()) {
                akey = r.publicKeyID();
                break;
            }
        }

        if (akey.isEmpty()) {
            QMessageBox::information(nullptr, CAP(tr("No key")),
                                     tr("<p>Psi was unable to locate the OpenPGP key to use for <b>%1</b>.<br>"
                                        "<br>"
                                        "This can happen if you do not have the key that the contact is advertising "
                                        "via signed presence, or if the contact is not advertising any key at all.</p>")
                                         .arg(JIDUtil::toString(u->jid(), true)),
                                     QMessageBox::Ok);
            return false;
        }

        // Select a key
        const QString &&title = tr("Public Key: %1").arg(JIDUtil::toString(j, true));
        QString       &&keyId = PGPUtil::chooseKey(PGPKeyDlg::Public, akey, title);
        if (keyId.isEmpty())
            return false;
        u->setPublicKeyID(keyId);
        cpUpdate(*u);
    }

    return true;
#else
    return false;
#endif
}

ServerInfoManager *PsiAccount::serverInfoManager() { return d->client->serverInfoManager(); }

XMPP::Task *PsiAccount::publishPep(const QDomElement &payload, const QString &node)
{
    if (!serverInfoManager()->hasPEP() || payload.isNull())
        return nullptr;
    const auto target = node.isEmpty() ? payload.namespaceURI() : node;
    auto *task = d->client->pubSubManager()->publish({}, target, PubSubItem(QStringLiteral("current"), payload));
    connect(task, &Task::finished, this, [task, target] {
        if (!task->success())
            qWarning() << "PEP publish failed" << target << task->statusString();
    });
    task->go(true);
    return task;
}

BookmarkManager *PsiAccount::bookmarkManager() { return d->bookmarkManager; }

QStringList PsiAccount::groupList() const { return d->groupList(); }

/**
 * FIXME: Make InfoDlg use some other way of updating items.
 */
void PsiAccount::updateEntry(const UserListItem &u) { profileUpdateEntry(u); }

AvCallManager *PsiAccount::avCallManager() { return d->avCallManager; }

/**
 * \brief Returns the current contents of the debug ringbuffer.
 * it doesn't clear the ringbuffer
 * \return a QList<xmlRingElem> of the current debug buffer items.
 */
QList<PsiAccount::xmlRingElem> PsiAccount::dumpRingbuf() { return d->dumpRingbuf(); }

/**
 * Release stored XML without shrinking the history capacity.
 */
void PsiAccount::clearRingbuf()
{
    d->xmlRingbuf.fill(xmlRingElem {});
    d->xmlRingbufWrite = 0;
}

/**
 * Helper to prevent automated outgoing presences from happening
 */
void PsiAccount::resetLastManualStatusSafeGuard() { d->setManualStatus(XMPP::Status()); }

ContactProfile *PsiAccount::contactProfile() const { return nullptr; }

bool PsiAccount::usingSSL() const { return d->usingSSL; }

void PsiAccount::profileUpdateEntry(const UserListItem &u) { d->updateEntry(u); }

void PsiAccount::profileRemoveEntry(const Jid &jid) { d->removeEntry(jid); }

void PsiAccount::profileAnimateNick(const Jid &jid) { d->animateNick(jid); }

void PsiAccount::profileSetAlert(const Jid &jid, const PsiIcon *icon) { d->setAlert(jid, icon); }

void PsiAccount::profileClearAlert(const Jid &jid) { d->clearAlert(jid); }

bool PsiAccount::alerting() const { return d->alerting(); }

QIcon PsiAccount::alertPicture() const
{
    Q_ASSERT(alerting());
    if (!alerting())
        return QIcon();
    return d->currentAlertFrame();
}

void PsiAccount::ed_addAuth(const Jid &j)
{
    dj_addAuth(j);
    if (static_cast<EventDlg *>(sender())->isForAll()) {
        QList<PsiEvent::Ptr> events;
        d->eventQueue->extractByType(PsiEvent::Auth, &events);
        for (const PsiEvent::Ptr &e : std::as_const(events)) {
            dj_addAuth(e->jid());
        }
    }
}

void PsiAccount::ed_deny(const Jid &j)
{
    dj_deny(j);
    if (static_cast<EventDlg *>(sender())->isForAll()) {
        QList<PsiEvent::Ptr> events;
        d->eventQueue->extractByType(PsiEvent::Auth, &events);
        for (const PsiEvent::Ptr &e : std::as_const(events)) {
            dj_deny(e->jid());
        }
    }
}

#include "psiaccount.moc"
