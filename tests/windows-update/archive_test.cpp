// Adapted from MatterLeast's Windows ZIP and version policy tests.
#include "../../src/update/WindowsUpdateVersionPolicy.h"
#include "../../src/update/WindowsZipInstaller.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QDebug>

using namespace PsiUpdater;
int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
#ifdef PSI_NIGHTLY_UPDATE
    const QString suffix = QStringLiteral("-") + QString(40, QLatin1Char('a'));
    const auto oldId = QStringLiteral("99") + suffix;
    const auto newId = QStringLiteral("100") + suffix;
    if (!newerRelease(oldId, newId) || newerRelease(newId, oldId)
        || newerRelease(oldId, oldId) || !releaseVersion(QStringLiteral("2.1")).isNull()
        || !releaseVersion(QStringLiteral("100-../bad")).isNull()) return 1;
    if (app.arguments().size() != 3) return 2;
    const auto identity = app.arguments().at(2);
    QTemporaryDir root;
    QString error;
    if (!root.isValid() || !prepareWindowsUpdateZip(app.arguments().at(1), root.path(), identity, &error)) {
        qCritical() << "Nightly ZIP staging failed" << error;
        return 3;
    }
    return QFile::exists(root.filePath(QStringLiteral("versions/%1/Psi/bin/psi-plus.exe").arg(identity))) ? 0 : 4;
#else
    if (!newerRelease("2.0", "2.0.1")
        || !newerRelease("2.0.1", "2.1")
        || newerRelease("2.1", "2.0")
        || newerRelease("1.6", "2.0")
        || newerRelease("1.6_rc3", "2.0")
        || newerRelease("2.0", "2.1_rc1")
        || newerRelease("2.0", "2.0.0")
        || newerRelease("2.0", "2.0")
        || newerRelease("2.0", "../3.0")
        || !releaseVersion("1.6_b2").isNull()
        || !releaseVersion("2.0.65536").isNull()) return 1;
    if (app.arguments().size() != 2) return 2;
    const QDir fixtures(app.arguments()[1]);
    QTemporaryDir root;
    if (!root.isValid()) return 3;
    QString error;
    const auto valid = fixtures.filePath("valid.zip");
    if (!auditWindowsUpdateZip(valid, &error)
        || !prepareWindowsUpdateZip(valid, root.path(), "8.1", &error)) {
        qCritical() << error;
        return 4;
    }
    if (!QFile::exists(root.filePath("versions/8.1/Psi/bin/psi.exe"))
        || !QFile::exists(root.filePath("versions/8.1/Psi/bin/Qt6Core.dll"))) return 5;
    for (const QString name : { QStringLiteral("traversal"), QStringLiteral("case-collision"),
             QStringLiteral("reserved"), QStringLiteral("symlink"), QStringLiteral("encrypted"),
             QStringLiteral("oversized"), QStringLiteral("truncated"),
             QStringLiteral("bad-crc"), QStringLiteral("wrong-version") }) {
        const auto archive = fixtures.filePath(name + ".zip");
        if (!QFile::exists(archive)) return 6;
        const bool auditOnly = name != "wrong-version" && name != "bad-crc";
        error.clear();
        if ((auditOnly && auditWindowsUpdateZip(archive, &error))
            || prepareWindowsUpdateZip(archive, root.path(), "8.2", &error)
            || QFile::exists(root.filePath("versions/8.2"))
            || QFile::exists(root.filePath("escaped.txt"))) {
            qCritical() << "Unsafe ZIP accepted or left a partial version:" << name;
            return 7;
        }
        qInfo() << "Rejected:" << name << error;
    }
    // Reject an identity different from the verified payload.
    if (prepareWindowsUpdateZip(valid, root.path(), "8.3", &error)) return 8;
    // An inactive interrupted installation can be rebuilt, but the active or
    // rollback runtime must never be overwritten.
    if (!prepareWindowsUpdateZip(valid, root.path(), "8.1", &error)) return 9;
    QFile pointer(root.filePath("current.version"));
    if (!pointer.open(QIODevice::WriteOnly) || pointer.write("8.1") != 3) return 10;
    pointer.close();
    if (prepareWindowsUpdateZip(valid, root.path(), "8.1", &error)) return 11;
    if (!QFile::exists(root.filePath("versions/8.1/Psi/bin/psi.exe"))) return 12;
    return 0;
#endif
}
