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
    if (!newerRelease("1.6_b2", "1.6_rc1", true)
        || !newerRelease("1.6_rc1", "1.6", true)
        || newerRelease("1.6", "1.6_rc2", true)
        || newerRelease("1.5", "1.6_rc1", false)
        || newerRelease("1.6", "1.6.0", false)
        || newerRelease("2.0", "2.0", false)
        || newerRelease("2.0", "../3.0", true))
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
