// SPDX-License-Identifier: GPL-2.0-or-later
#include <QCoreApplication>
#include <QImage>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QPluginLoader>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    // Exercise both halves of Qt's JPEG ABI before loading any Psi plugins.
    QImage avatar(48, 48, QImage::Format_RGB32);
    avatar.fill(Qt::red);
    const auto path = QStringLiteral("avatar-test.jpg");
    QFile file(path);
    if (!avatar.save(path, "JPEG") || !file.open(QIODevice::ReadOnly)
        || QImage::fromData(file.readAll()).size() != avatar.size()) {
        qCritical() << "Packaged Qt JPEG round trip failed";
        return 1;
    }
    qInfo() << "Qt JPEG avatar round trip passed";
    const QDir plugins(QCoreApplication::applicationDirPath() + QStringLiteral("/plugins"));
    const auto files = plugins.entryList({ QStringLiteral("*.dll") }, QDir::Files);
    bool foundMedia = false;
    for (const auto &file : files) {
        QPluginLoader loader(plugins.absoluteFilePath(file));
        if (!loader.load()) {
            qCritical() << file << loader.errorString();
            return 1;
        }
        if (loader.metaData().value(QStringLiteral("IID")).toString() == QLatin1String("org.psi-im.PsiMediaPlugin"))
            foundMedia = true;
        qInfo() << "Loaded" << file;
    }
    if (!foundMedia) {
        qCritical() << "No PsiMedia plugin in" << plugins.absolutePath();
        return 1;
    }
    return 0;
}
