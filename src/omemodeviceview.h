// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#ifdef IRIS_ENABLE_OMEMO
#include <QPointer>
#include <QWidget>

class PsiAccount;
class KeyTreeWidget;
class QLabel;
class QPushButton;
namespace XMPP {
class Jid;
class OmemoEncryption;
}

class OmemoDeviceView final : public QWidget {
    Q_OBJECT
public:
    OmemoDeviceView(PsiAccount *, const XMPP::Jid &, QWidget *, bool includeLocal = false);
    static void showDialog(PsiAccount *, const XMPP::Jid &, QWidget *);
    bool        hasDevices() const;

signals:
    void rowsChanged();

private:
    void                            rebuild();
    void                            load();
    void                            updateActions();
    void                            setTrust(bool);
    void                            editName();
    QPointer<PsiAccount>            account;
    QPointer<XMPP::OmemoEncryption> observed;
    QString                         peer;
    bool                            includeLocal;
    bool                            columnsFitted = false;
    KeyTreeWidget                  *keys;
    QLabel                         *detail;
    QLabel                         *status;
    QPushButton                    *trust, *distrust, *copy, *copyLegacy, *rename;
#ifdef PSI_ENABLE_PQOMEMO
    QPushButton *setup;
#endif
};
#endif
