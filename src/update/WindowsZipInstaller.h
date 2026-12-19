// Ported from MatterLeast Windows auto-update (with author permission).
#pragma once

#include <QString>

namespace PsiUpdater {
// Validate ZIP central directory before streamed minizip extraction, and extract
// only into a disposable directory. Symlinks, traversals, absolute names,
// duplicate case-insensitive paths, encrypted entries and zip bombs are denied.
bool auditWindowsUpdateZip(const QString& zipPath, QString* error);
bool prepareWindowsUpdateZip(const QString& zipPath, const QString& root,
                             const QString& identity, QString* error);
}
