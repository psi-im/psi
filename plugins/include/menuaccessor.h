#ifndef MENUACCESSOR_H
#define MENUACCESSOR_H

#include <QList>
#include <QVariantHash>
#include <QtPlugin>

class QAction;
class QObject;
class QString;

class MenuAccessor {
public:
    virtual ~MenuAccessor() { }

    virtual QList<QVariantHash> getAccountMenuParam()                                                  = 0;
    virtual QList<QVariantHash> getContactMenuParam()                                                  = 0;
    virtual QAction            *getContactAction(QObject *parent, int account, const QString &contact) = 0;
    virtual QAction            *getAccountAction(QObject *parent, int account)                         = 0;
};

Q_DECLARE_INTERFACE(MenuAccessor, "org.psi-im.MenuAccessor/0.1");

// Optional opt-in for MUC occupant menus. Existing contact-menu plugins
// must not receive an occupant address unless they explicitly support it.
class MucOccupantMenuAccessor {
public:
    virtual ~MucOccupantMenuAccessor() = default;
    virtual QAction *getMucOccupantAction(QObject *parent, int account, const QString &occupantJid) = 0;
};

Q_DECLARE_INTERFACE(MucOccupantMenuAccessor, "org.psi-im.MucOccupantMenuAccessor/0.1");

#endif // MENUACCESSOR_H
