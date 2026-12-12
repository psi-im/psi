#ifndef WINTRAYICON_H
#define WINTRAYICON_H

#include <QIcon>
#include <QObject>
#include <QSystemTrayIcon>
#include <memory>

class QMenu;

// Windows notification icon with a Psi-rendered tooltip. No Qt private APIs.
class WinTrayIcon : public QObject {
    Q_OBJECT
public:
    explicit WinTrayIcon(QObject *parent = nullptr);
    ~WinTrayIcon() override;

    bool isValid() const;
    void setIcon(const QIcon &icon);
    void setContextMenu(QMenu *menu);
    void setToolTip(const QString &plain, const QString &rich);
    void show();
    void hide();

signals:
    void activated(QSystemTrayIcon::ActivationReason reason);

private:
    class Private;
    std::unique_ptr<Private> d;
};

#endif
