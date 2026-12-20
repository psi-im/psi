#include "psicapsregsitry.h"

#include <QFile>
#include <QSaveFile>

PsiCapsRegistry::PsiCapsRegistry(const QString &cacheFile, QObject *parent) :
    CapsRegistry(parent), cacheFile_(cacheFile)
{
    // Coalesce discoveries without postponing the write indefinitely during a busy join.
    saveTimer_.setSingleShot(true);
    saveTimer_.setInterval(5000);
    connect(&saveTimer_, &QTimer::timeout, this, &XMPP::CapsRegistry::save);
    connect(this, &XMPP::CapsRegistry::registered, this, [this] {
        if (!saveTimer_.isActive())
            saveTimer_.start();
    });
}

PsiCapsRegistry::~PsiCapsRegistry()
{
    // Persist refreshed access times and discoveries made since the last write.
    // The derived saveData implementation is still available here.
    saveTimer_.stop();
    save();
}

void PsiCapsRegistry::saveData(const QByteArray &data)
{
    QSaveFile file(cacheFile_);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
        qWarning("Caps: Unable to save cache: %s", qPrintable(file.errorString()));
}

QByteArray PsiCapsRegistry::loadData()
{
    QFile file(cacheFile_);
    if (!file.exists())
        return {};
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning("Caps: Unable to open cache: %s", qPrintable(file.errorString()));
        return {};
    }
    return file.readAll();
}
