#include "../../src/update/WindowsUpdateVersionPolicy.h"
#include "../../src/update/WindowsZipInstaller.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QProcess>
#include <QDebug>

using namespace PsiUpdater;
int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    if (!newerRelease("2.0", "2.0.1")
        || !newerRelease("2.0.1", "2.1")
        || newerRelease("2.1", "2.0")
        || newerRelease("1.6", "2.0")
        || newerRelease("2.0", "2.1_rc1")
        || newerRelease("2.0", "2.0.0")
        || newerRelease("2.0", "2.0")
        || newerRelease("2.0", "../3.0")
        || !releaseVersion("1.6_b2").isNull()
        || !releaseVersion("2.0.65536").isNull())
        return 1;
    if (app.arguments().size() != 3) return 2;
    QTemporaryDir root;
    if (!root.isValid()) return 3;
    QString error;
    if (!prepareWindowsUpdateZip(app.arguments()[1], root.path(), "8.1", &error)) {
        qCritical() << error;
        return 4;
    }
    if (!QFile::exists(root.filePath("versions/8.1/Psi/bin/psi.exe"))) return 5;
    if (prepareWindowsUpdateZip(app.arguments()[2], root.path(), "8.2", &error)) return 6;
    if (QFile::exists(root.filePath("versions/8.2/Psi/bin/psi.exe"))) return 7;
    if (prepareWindowsUpdateZip(app.arguments()[1], root.path(), "8.3", &error)) return 8;
    return 0;
}
