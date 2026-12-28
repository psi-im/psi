// SPDX-License-Identifier: GPL-2.0-or-later
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QJsonObject>
#include <QPluginLoader>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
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
