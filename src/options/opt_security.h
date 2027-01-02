/*
 * opt_security.h - encryption and key-management options page
 * Copyright (C) 2026 Sergey Ilinykh
 * Copyright (C) 2018 Vyacheslav Karpukhin
 * Copyright (C) 2020 Boris Pek
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#ifndef OPT_SECURITY_H
#define OPT_SECURITY_H

#include "optionstab.h"

#include <QMetaObject>
#include <QPointer>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class KeyTreeWidget;
class QTabWidget;
class QWidget;
class PsiAccount;
class PsiCon;
class PsiEncryptionController;

class OptionsTabSecurity : public OptionsTab {
    Q_OBJECT
public:
    explicit OptionsTabSecurity(QObject *parent);

    QWidget *widget() override;
    void     setData(PsiCon *psi, QWidget *) override;
    void     applyOptions() override;
    void     restoreOptions() override;
    bool     stretchable() const override { return true; }

private:
    PsiAccount *currentAccount() const;
    void        refreshAccounts();
    void        refresh();
    void        refreshMethods();
    void        refreshOmemo();
    void        updateControllerConnections();
    void        setTrustForSelection(bool trusted);

    PsiCon  *psi_ = nullptr;
    QWidget *w_   = nullptr;

    QComboBox    *accounts_          = nullptr;
    QLabel       *accountStatus_     = nullptr;
    QCheckBox    *followPeer_        = nullptr;
    QTabWidget   *methodTabs_        = nullptr;
    QWidget      *omemoPage_         = nullptr;
    QLabel       *ownDeviceId_       = nullptr;
    QLabel       *ownFingerprint_    = nullptr;
    QLabel       *omemoProfiles_     = nullptr;
    QLineEdit    *ownDeviceLabel_    = nullptr;
    KeyTreeWidget *knownKeys_         = nullptr;
    KeyTreeWidget *ownDevices_        = nullptr;
    QPushButton  *toggleOmemo_ = nullptr;
#ifdef IRIS_ENABLE_OMEMO
    QPushButton  *manageDevices_ = nullptr;
#endif
    QPushButton  *deletePep_ = nullptr;
    QPushButton  *showQr_            = nullptr;
    QPushButton  *setUpOmemo_        = nullptr;
    QPushButton  *trustKey_          = nullptr;
    QPushButton  *distrustKey_       = nullptr;
    QPushButton  *retireOwnDevice_   = nullptr;
    QPushButton  *sanitizePep_       = nullptr;
    QRadioButton *alwaysEnabled_     = nullptr;
    QRadioButton *enabledByDefault_  = nullptr;
    QCheckBox    *requireEndToEnd_   = nullptr;
    QRadioButton *disabledByDefault_ = nullptr;

    QMetaObject::Connection cleanupConnection_;
    QMetaObject::Connection activityConnection_;
    QMetaObject::Connection methodsConnection_;
    QMetaObject::Connection stateConnection_;
    QMetaObject::Connection errorConnection_;
    QPointer<PsiEncryptionController> settingsController_;
    bool                    changingTrust_ = false;
    bool                    refreshingMethods_ = false;
};

#endif // OPT_SECURITY_H
