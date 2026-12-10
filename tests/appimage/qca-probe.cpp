// SPDX-License-Identifier: GPL-2.0-or-later
#include <QtCrypto>
#include <QCoreApplication>
#include <QDir>
#include <QDebug>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QString root = QDir(app.applicationDirPath() + QStringLiteral("/../..")).canonicalPath();
    const QString plugins = QDir(root + QStringLiteral("/usr/lib/x86_64-linux-gnu/qt6/plugins")).canonicalPath();
    if (root.isEmpty() || plugins.isEmpty())
        return 1;
    QCA::Initializer initializer;
    QCA::scanForPlugins();
    const auto paths = QCA::pluginPaths();
    if (!paths.contains(plugins))
        return 2;
    for (const auto &path : paths) {
        if (path != root && !path.startsWith(root + QLatin1Char('/'))) {
            qCritical() << "Host QCA plugin path:" << path;
            return 3;
        }
    }
    if (!QCA::isSupported("sha256,tls", QStringLiteral("qca-ossl"))
        || !QCA::findProvider(QStringLiteral("qca-cyrus-sasl"))) {
        qCritical().noquote() << QCA::pluginDiagnosticText();
        return 4;
    }
    qInfo().noquote() << QCA::pluginDiagnosticText();
    return 0;
}
