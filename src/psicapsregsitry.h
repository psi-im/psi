#ifndef PSICAPSREGSITRY_H
#define PSICAPSREGSITRY_H

#include "iris/xmpp_caps.h"

#include <QString>
#include <QTimer>

class PsiCapsRegistry : public XMPP::CapsRegistry {
    Q_OBJECT

public:
    explicit PsiCapsRegistry(const QString &cacheFile, QObject *parent = nullptr);
    ~PsiCapsRegistry() override;

protected:
    void       saveData(const QByteArray &data) override;
    QByteArray loadData() override;

private:
    QString cacheFile_;
    QTimer  saveTimer_;
};

#endif // PSICAPSREGSITRY_H
