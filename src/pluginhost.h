/*
 * Copyright (C) 2006  Kevin Smith
 * Copyright (C) 2008  Maciej Niedzielski
 */

#ifndef PLUGINHOST_H
#define PLUGINHOST_H

#include "accountinfoaccessinghost.h"
#include "activetabaccessinghost.h"
#include "applicationinfo.h"
#include "applicationinfoaccessinghost.h"
#include "contactcapabilitiesaccessor.h"
#include "directmessageaccessor.h"
#include "contactinfoaccessinghost.h"
#include "contactstateaccessinghost.h"
#include "encryptionmethodaccessinghost.h"
#include "encryptionmethodprovider.h"
#include "eventcreatinghost.h"
#include "iconfactoryaccessinghost.h"
#include "iconset.h"
#include "iqfilteringhost.h"
#include "contactsettingsaccessor.h"
#include "historyaccessor.h"
#include "optionaccessinghost.h"
#include "pluginaccessinghost.h"
#include "popupaccessinghost.h"
#include "psiaccountcontrollinghost.h"
#include "psimediahost.h"
#include "shortcutaccessinghost.h"
#include "soundaccessinghost.h"
#include "stanzasendinghost.h"
#include "tabbablewidget.h"
#include "tabdlg.h"
#include "userlist.h"

#include <QDomElement>
#include <QMultiMap>
#include <QPointer>
#include <QRegularExpression>
#include <QTextEdit>
#include <QVariant>

class IqNamespaceFilter;
class PluginManager;
class QPluginLoader;
class QWidget;
namespace PsiMedia {
class Provider;
}

class PluginHost : public QObject,
                   public StanzaSendingHost,
                   public IqFilteringHost,
                   public ContactSettingsAccessingHost,
                   public HistoryAccessingHost,
                   public OptionAccessingHost,
                   public ShortcutAccessingHost,
                   public IconFactoryAccessingHost,
                   public ActiveTabAccessingHost,
                   public ApplicationInfoAccessingHost,
                   public AccountInfoAccessingHost,
                   public PopupAccessingHost,
                   public ContactStateAccessingHost,
                   public PsiAccountControllingHost,
                   public EventCreatingHost,
                   public ContactInfoAccessingHost,
                   public ContactCapabilitiesAccessingHost,
                   public DirectMessageAccessingHost,
                   public SoundAccessingHost,
                   public EncryptionMethodAccessingHost,
                   public PluginAccessingHost,
                   public PsiMediaHost {
    Q_OBJECT
    Q_INTERFACES(StanzaSendingHost IqFilteringHost HistoryAccessingHost ContactSettingsAccessingHost OptionAccessingHost ShortcutAccessingHost IconFactoryAccessingHost
                     ActiveTabAccessingHost ApplicationInfoAccessingHost AccountInfoAccessingHost PopupAccessingHost
                         ContactStateAccessingHost PsiAccountControllingHost EventCreatingHost ContactInfoAccessingHost
                             ContactCapabilitiesAccessingHost DirectMessageAccessingHost SoundAccessingHost EncryptionMethodAccessingHost
                                 PluginAccessingHost PsiMediaHost)

public:
    PluginHost(PluginManager *manager, const QString &pluginFile);
    virtual ~PluginHost();

    PluginHost(const PluginHost &)            = delete;
    PluginHost &operator=(const PluginHost &) = delete;

    bool           isValid() const;
    const QString &path() const;
    QWidget       *optionsWidget() const;

    // cached basic info
    const QString &name() const;
    const QString &shortName() const;
    const QString &version() const;
    const QString &vendor() const;
    const QString &description() const;
    int            priority() const;
    const QIcon   &icon() const;

    QStringList pluginFeatures() const;

    // loading
    void updateMetadata();
    bool load();
    bool unload();
    bool isLoaded() const;

    // enabling
    bool enable();
    bool disable();
    bool isEnabled() const;
    QString enableError() const { return enableError_; }

    // for StanzaFilter and IqNamespaceFilter
    bool incomingXml(int account, const QDomElement &e);
    bool outgoingXml(int account, QDomElement &e);

    DirectMessageAccessor *directMessageAccessor() const;
    QString normalizeDirectJid(const QString &jid) const override;
    QString sendDirectMessage(int account, const QString &jid, const QString &body, bool requireEncryption) override;

    // for EventFilter
    bool processEvent(int account, QDomElement &e);
    bool processMessage(int account, const QString &jidFrom, const QString &body, const QString &subject);
    bool processOutgoingMessage(int account, const QString &jidTo, QString &body, const QString &type,
                                QString &subject);
    void logout(int account);

    // StanzaSendingHost
    void    sendStanza(int account, const QDomElement &xml) override;
    void    sendStanza(int account, const QString &xml) override;
    void    sendMessage(int account, const QString &to, const QString &body, const QString &subject,
                        const QString &type) override;
    QString uniqueId(int account) override;
    QString escape(const QString &str) override;

    // IqFilteringHost
    void addIqNamespaceFilter(const QString &ns, IqNamespaceFilter *filter) override;
    void addIqNamespaceFilter(const QRegularExpression &ns, IqNamespaceFilter *filter) override;
    void removeIqNamespaceFilter(const QString &ns, IqNamespaceFilter *filter) override;
    void removeIqNamespaceFilter(const QRegularExpression &ns, IqNamespaceFilter *filter) override;

    bool appendTemporaryNote(int account, const QString &bare, const QString &text, int lifetimeSeconds) override;
    QVariant contactOption(int account, const QString &jid, const QString &key) const override;
    bool setContactOption(int account, const QString &jid, const QString &key, const QVariant &value,
                          ContactSettingsAccessingHost::Lifetime lifetime, qint64 expires) override;
    void contactOptionChanged(int account, const QString &jid, const QString &key);

    // OptionAccessingHost
    void     setPluginOption(const QString &option, const QVariant &value) override;
    QVariant getPluginOption(const QString &option, const QVariant &defValue = {}) override;
    void     setGlobalOption(const QString &option, const QVariant &value) override;
    QVariant getGlobalOption(const QString &option) override;
    void     optionChanged(const QString &option);
    void     addSettingPage(OAH_PluginOptionsTab *tab) override;
    void     removeSettingPage(OAH_PluginOptionsTab *tab) override;

    // ShortcutAccessingHost
    void setShortcuts();
    void connectShortcut(const QKeySequence &shortcut, QObject *receiver, const char *slot) override;
    void disconnectShortcut(const QKeySequence &shortcut, QObject *receiver, const char *slot) override;
    void requestNewShortcut(QObject *receiver, const char *slot) override;

    // IconFacrotyAccessingHost
    QIcon getIcon(const QString &name) override;
    void  addIcon(const QString &name, const QByteArray &icon) override;

    // ActiveTabHost
    QTextEdit *getEditBox() override;
    QString    getJid() override;
    QString    getYourJid() override;

    // ApplicationInfoAccessingHost
    Proxy   getProxyFor(const QString &obj) override;
    QString appName() override;
    QString appVersion() override;
    QString appCapsNode() override;
    QString appCapsVersion() override;
    QString appOsName() override;
    QString appOsVersion() override;
    QString appHomeDir(HomedirType type) override;
    QString appResourcesDir() override;
    QString appLibDir() override;
    QString appProfilesDir(HomedirType type) override;
    QString appHistoryDir() override;
    QString appCurrentProfileDir(HomedirType type) override;
    QString appVCardDir() override;

    // AccountInfoAcsessingHost
    QString                getStatus(int account) override;
    QString                getStatusMessage(int account) override;
    QString                proxyHost(int account) override;
    int                    proxyPort(int account) override;
    QString                proxyUser(int account) override;
    QString                proxyPassword(int account) override;
    QString                getJid(int account) override;
    QString                getId(int account) override;
    QString                getName(int account) override;
    QStringList            getRoster(int account) override;
    int                    findOnlineAccountForContact(const QString &jid) const override;
    QString                getPgpKey(int account) override;
    QMap<QString, QString> getKnownPgpKeys(int account) override;

    // ContactInfoAccessingHost
    bool        isSelf(int account, const QString &jid) override;
    bool        isAgent(int account, const QString &jid) override;
    bool        inList(int account, const QString &jid) override;
    bool        isPrivate(int account, const QString &jid) override;
    bool        isConference(int account, const QString &jid) override;
    QString     name(int account, const QString &jid) override;
    QString     status(int account, const QString &jid) override;
    QString     statusMessage(int account, const QString &jid) override;
    QStringList resources(int account, const QString &jid) override;
    QString     realJid(int account, const QString &jid) override;
    QString     mucNick(int account, const QString &mucJid) override;
    QStringList mucNicks(int account, const QString &mucJid) override;
    bool        hasCaps(int account, const QString &jid, const QStringList &caps) override;

    // ContactCapabilitiesAccessingHost
    bool contactCapabilities(int account, const QString &jid, QStringList &features) const override;
    QMetaObject::Connection requestContactCapabilities(int account, const QString &jid, QObject *context,
                                                       Completion completion) override;

    // ContactStateAccessor
    bool setActivity(int account, const QString &Jid, QDomElement xml) override;
    bool setMood(int account, const QString &Jid, QDomElement xml) override;
    bool setTune(int account, const QString &Jid, QString tune) override;

    // PopupAccessingHost
    void initPopup(const QString &text, const QString &title, const QString &icon, int type) override;
    void initPopupForJid(int account, const QString &jid, const QString &text, const QString &title,
                         const QString &icon, int type) override;
    int  registerOption(const QString &name, int initValue = 5, const QString &path = QString()) override;
    int  popupDuration(const QString &name) override;
    void setPopupDuration(const QString &name, int value) override;
    void unregisterOption(const QString &name) override;

    void addToolBarButton(QObject *parent, QWidget *toolbar, int account, const QString &contact);
    bool hasToolBarButton();

    void addGCToolBarButton(QObject *parent, QWidget *toolbar, int account, const QString &contact);
    bool hasGCToolBarButton();

    void addAccountMenu(QMenu *menu, int account);
    void addContactMenu(QMenu *menu, int account, const QString &jid);
    void addMucOccupantMenu(QMenu *menu, int account, const QString &jid);

    // ChatTabAccessor
    void setupChatTab(QWidget *tab, int account, const QString &contact);

    // GCTabAccessor
    void setupGCTab(QWidget *tab, int account, const QString &contact);

    bool appendingChatMessage(int account, const QString &contact, QString &body, QDomElement &html, bool local);

    void applyOptions();
    void restoreOptions();

    QString pluginInfo();
    bool    hasInfoProvider();

    // PsiAccountControllingHost
    void setStatus(int account, const QString &status, const QString &statusMessage) override;
    bool appendSysMsg(int account, const QString &jid, const QString &message) override;
    bool appendSysHtmlMsg(int account, const QString &jid, const QString &message) override;
    void subscribeBeforeLogin(QObject *context, std::function<void(int account)> callback) override;
    void subscribeLogout(QObject *context, std::function<void(int account)> callback) override;
    void setPgpKey(int account, const QString &keyId) override;
    void removeKnownPgpKey(int account, const QString &jid) override;
    void setClientVersionInfo(int account, const QVariantMap &info) override;

    void createNewEvent(int account, const QString &jid, const QString &descr, QObject *receiver,
                        const char *slot) override;
    void createNewMessageEvent(int account, QDomElement const &element) override;

    void playSound(const QString &fileName) override;

    // EncryptionMethodAccessingHost
    bool registerEncryptionMethod(EncryptionMethodProvider *method) override;
    void unregisterEncryptionMethod(EncryptionMethodProvider *method) override;
    void encryptionMethodStateChanged(EncryptionMethodProvider *method) override;

    // PluginAccessingHost

    QObject    *getPlugin(const QString &name) override;
    QVariantMap selfMetadata() const override;

    // PsiMediaHost (calls from plugin to psi)
    void selectMediaDevices(const QString &audioInput, const QString &audioOutput, const QString &videoInput) override;
    void setMediaProvider(PsiMedia::Provider *provider) override;

private:
    bool loadPlugin(QObject *pluginObject);

signals:
    void enabled();
    void disabled();

private:
    QMetaObject::Connection mediaInputPreferencesConnection_;
    PluginManager    *manager_ = nullptr;
    QPointer<QObject> plugin_;
    QString           file_;
    QString           name_;
    QString           shortName_;
    QString           version_;
    QString           vendor_;
    QString           description_;
    int               priority_ = 0;
    QByteArray        rawIcon_;
    QIcon             icon_;
    QPluginLoader    *loader_       = nullptr;
    QPointer<QObject> enableHandler = nullptr;
    Iconset           iconset_;
    bool              hasToolBarButton_   = false;
    bool              hasGCToolBarButton_ = false;

    bool    valid_     = false;
    bool    connected_ = false;
    bool    enabled_   = false;
    bool    lazyMedia_ = false;
    bool    enableNow();
    bool    disableNow();
    bool    unloadLibrary();
    bool    keepResident_ = false; // Provides native chat renderers; never unloaded.
    bool    hasInfo_   = false;
    QString infoString_;
    QString enableError_;

    QMultiMap<QString, IqNamespaceFilter *>            iqNsFilters_;
    QMultiMap<QRegularExpression, IqNamespaceFilter *> iqNsxFilters_;
    QList<QVariantHash>                                buttons_;
    QList<QVariantHash>                                gcbuttons_;

    QList<QVariantHash> accMenu_;
    QList<QVariantHash> contactMenu_;
};

#endif // PLUGINHOST_H
