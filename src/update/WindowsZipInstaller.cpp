// Ported from MatterLeast Windows auto-update (with author permission).
#include "WindowsZipInstaller.h"

#include <QByteArray>
#include <algorithm>
#include "WindowsUpdateVersionPolicy.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QtGlobal>

#ifdef Q_OS_WIN
#include "tools/zip/minizip/unzip.h"
#include <limits>
#include <qt_windows.h>
#endif
#include <QSet>
#include <QStringList>
#include <QtEndian>

namespace PsiUpdater {
namespace {
#ifdef PSI_NIGHTLY_UPDATE
const auto archiveRoot = QStringLiteral("Psi+");
const auto executable = QStringLiteral("bin/psi-plus.exe");
#else
const auto archiveRoot = QStringLiteral("Psi");
const auto executable = QStringLiteral("bin/psi.exe");
#endif
constexpr qint64 MaxPackageBytes = 900LL * 1024 * 1024;
constexpr quint64 MaxUnpackedBytes = 3ULL * 1024 * 1024 * 1024;
constexpr int MaxFiles = 30000;
constexpr quint32 LocalHeader = 0x04034b50;
constexpr quint32 CentralHeader = 0x02014b50;
constexpr quint32 EndHeader = 0x06054b50;

quint16 word(const char* p) { return qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(p)); }
quint32 dword(const char* p) { return qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(p)); }

bool validWindowsPart(const QString& name)
{
    if (name.isEmpty() || name.size() > 240 || name == QLatin1String(".")
        || name == QLatin1String("..") || name.endsWith(QLatin1Char('.'))
        || name.endsWith(QLatin1Char(' '))) return false;
    for (const QChar ch : name) {
        if (ch.unicode() < 32 || QStringLiteral("<>:|?*\"\\").contains(ch)) return false;
    }
    const QString base = name.section(QLatin1Char('.'), 0, 0).toUpper();
    if (base == QLatin1String("CON") || base == QLatin1String("PRN")
        || base == QLatin1String("AUX") || base == QLatin1String("NUL"))
        return false;
    if (base.size() == 4
        && (base.startsWith(QLatin1String("COM")) || base.startsWith(QLatin1String("LPT")))
        && base[3].unicode() >= '1' && base[3].unicode() <= '9') return false;
    return true;
}

// Parse only the central ZIP directory. CPack's PowerShell-generated archives
// use this standard layout. ZIP64/multidisk/symlinks are intentionally refused.
bool auditZip(const QString& filename, QString* error)
{
    QFile file(filename);
    if (!file.open(QIODevice::ReadOnly) || file.size() < 22
        || file.size() > MaxPackageBytes) {
        *error = QStringLiteral("ZIP is unreadable or exceeds allowed size");
        return false;
    }
    const qint64 start = qMax<qint64>(0, file.size() - 65557);
    if (!file.seek(start)) return false;
    const QByteArray tail = file.readAll();
    int eocd = -1;
    for (int i = tail.size() - 22; i >= 0; --i) {
        if (dword(tail.constData() + i) == EndHeader
            && word(tail.constData() + i + 20) == tail.size() - i - 22) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0) {
        *error = QStringLiteral("ZIP directory is missing");
        return false;
    }
    const char* end = tail.constData() + eocd;
    const quint16 count = word(end + 10);
    const quint32 directorySize = dword(end + 12);
    const quint32 directoryOffset = dword(end + 16);
    if (word(end + 4) || word(end + 6) || word(end + 8) != count
        || count == 0 || count > MaxFiles || directorySize > 16 * 1024 * 1024
        || directoryOffset == 0xffffffffu || directorySize == 0xffffffffu
        || quint64(directoryOffset) + directorySize > quint64(file.size())) {
        *error = QStringLiteral("Unsupported ZIP directory");
        return false;
    }
    if (!file.seek(directoryOffset)) return false;
    const QByteArray directory = file.read(directorySize);
    if (directory.size() != qsizetype(directorySize)) return false;

    quint64 expanded = 0;
    QSet<QString> unique;
    bool launcher = false, application = false, updater = false;
    int pos = 0;
    for (int i = 0; i < count; ++i) {
        if (directory.size() - pos < 46 || dword(directory.constData() + pos) != CentralHeader) {
            *error = QStringLiteral("Malformed ZIP central directory");
            return false;
        }
        const char* row = directory.constData() + pos;
        const quint16 flags = word(row + 8);
        const quint16 method = word(row + 10);
        const quint32 uncompressed = dword(row + 24);
        const quint16 nameSize = word(row + 28), extraSize = word(row + 30),
                      commentSize = word(row + 32);
        const quint32 external = dword(row + 38);
        const quint32 localOffset = dword(row + 42);
        if ((flags & 1) || (method != 0 && method != 8)
            || uncompressed == 0xffffffffu || localOffset == 0xffffffffu
            || pos + 46 + nameSize + extraSize + commentSize > directory.size()) {
            *error = QStringLiteral("Unsafe ZIP entry or unsupported ZIP64/encryption");
            return false;
        }
        // The Unix file type is in the upper mode bits of external attributes.
        // Deny links and other special files even if bsdtar could create them.
        const quint32 type = (external >> 16) & 0170000;
        if (type != 0 && type != 0100000 && type != 0040000) {
            *error = QStringLiteral("ZIP contains a link or special file");
            return false;
        }
        const QByteArray encoded(row + 46, nameSize);
        const QString name = (flags & (1 << 11))
            ? QString::fromUtf8(encoded) : QString::fromLatin1(encoded);
        if (name.isEmpty() || name.contains(QChar::ReplacementCharacter)
            || name.startsWith(QLatin1Char('/')) || name.contains(QLatin1Char('\\'))) {
            *error = QStringLiteral("ZIP path encoding or separator rejected");
            return false;
        }
        const bool directoryEntry = name.endsWith(QLatin1Char('/'));
        const QString trimmed = directoryEntry ? name.left(name.size() - 1) : name;
        const QStringList parts = trimmed.split(QLatin1Char('/'), Qt::KeepEmptyParts);
        if (parts.isEmpty() || parts.first() != archiveRoot) {
            *error = QStringLiteral("Unexpected package root");
            return false;
        }
        for (const QString& part : parts) {
            if (!validWindowsPart(part)) {
                *error = QStringLiteral("Unsafe ZIP entry path: %1").arg(name);
                return false;
            }
        }
        const QString folded = trimmed.toCaseFolded();
        if (unique.contains(folded)) {
            *error = QStringLiteral("Duplicate ZIP path: %1").arg(name);
            return false;
        }
        unique.insert(folded);
        expanded += uncompressed;
        if (expanded > MaxUnpackedBytes) {
            *error = QStringLiteral("ZIP extraction size limit exceeded");
            return false;
        }
        if (name == archiveRoot + QStringLiteral("/PsiLauncher.exe")) launcher = true;
        if (name.endsWith(QStringLiteral("/Psi/") + executable)) application = true;
        if (name.endsWith(QLatin1String("/Psi/bin/PsiUpdater.exe"))) updater = true;
        pos += 46 + nameSize + extraSize + commentSize;
    }
    if (pos != directory.size() || !launcher || !application || !updater) {
        *error = QStringLiteral("Missing launcher/application/updater or trailing ZIP metadata");
        return false;
    }
    return true;
}

#ifdef Q_OS_WIN
// Use Psi's existing minizip dependency instead of adding another ZIP library.
// QFile callbacks preserve Unicode Windows paths. The independently audited
// central directory plus CRC-checked, bounded streaming extraction is retained.
bool extractAuditedZip(const QString& zipPath, const QString& stage, QString* error)
{
    QFile source(zipPath);
    zlib_filefunc64_def callbacks {};
    callbacks.opaque = &source;
    callbacks.zopen64_file = [](voidpf opaque, const void*, int) -> voidpf {
        auto* file = static_cast<QFile*>(opaque);
        return file->open(QIODevice::ReadOnly) ? file : nullptr;
    };
    callbacks.zread_file = [](voidpf, voidpf stream, void* data, uLong size) -> uLong {
        const auto read = static_cast<QFile*>(stream)->read(static_cast<char*>(data), size);
        return read > 0 ? uLong(read) : 0;
    };
    callbacks.zwrite_file = [](voidpf, voidpf, const void*, uLong) -> uLong { return 0; };
    callbacks.ztell64_file = [](voidpf, voidpf stream) -> ZPOS64_T {
        return ZPOS64_T(static_cast<QFile*>(stream)->pos());
    };
    callbacks.zseek64_file = [](voidpf, voidpf stream, ZPOS64_T offset, int origin) -> long {
        auto* file = static_cast<QFile*>(stream);
        qint64 base = 0;
        if (origin == ZLIB_FILEFUNC_SEEK_CUR) base = file->pos();
        else if (origin == ZLIB_FILEFUNC_SEEK_END) base = file->size();
        else if (origin != ZLIB_FILEFUNC_SEEK_SET) return -1;
        if (offset > ZPOS64_T(std::numeric_limits<qint64>::max() - base)) return -1;
        return file->seek(base + qint64(offset)) ? 0 : -1;
    };
    callbacks.zclose_file = [](voidpf, voidpf stream) -> int {
        static_cast<QFile*>(stream)->close();
        return 0;
    };
    callbacks.zerror_file = [](voidpf, voidpf stream) -> int {
        return static_cast<QFile*>(stream)->error() != QFileDevice::NoError;
    };
    unzFile zip = unzOpen2_64(nullptr, &callbacks);
    if (!zip) return (*error = QStringLiteral("Cannot initialize ZIP reader"), false);
    const auto fail = [&](const QString& why) {
        unzClose(zip);
        *error = why;
        return false;
    };
    unz_global_info64 global {};
    if (unzGetGlobalInfo64(zip, &global) != UNZ_OK || !global.number_entry
        || global.number_entry > MaxFiles || unzGoToFirstFile(zip) != UNZ_OK)
        return fail(QStringLiteral("Invalid ZIP entry count"));
    quint64 expanded = 0;
    QSet<QString> unique;
    QByteArray buffer(128 * 1024, '\0');
    for (quint64 i = 0; i < global.number_entry; ++i) {
        unz_file_info64 info {};
        if (unzGetCurrentFileInfo64(zip, &info, nullptr, 0, nullptr, 0, nullptr, 0) != UNZ_OK
            || !info.size_filename || info.size_filename > 4096)
            return fail(QStringLiteral("Cannot read ZIP entry"));
        QByteArray raw(int(info.size_filename) + 1, '\0');
        if (unzGetCurrentFileInfo64(zip, &info, raw.data(), uLong(raw.size()),
                                    nullptr, 0, nullptr, 0) != UNZ_OK)
            return fail(QStringLiteral("Cannot read ZIP entry name"));
        raw.chop(1);
        const QString name = (info.flag & (1 << 11)) ? QString::fromUtf8(raw) : QString::fromLatin1(raw);
        const bool directory = name.endsWith(QLatin1Char('/'));
        const QString path = directory ? name.chopped(1) : name;
        const QStringList parts = path.split(QLatin1Char('/'), Qt::KeepEmptyParts);
        const quint32 type = (info.external_fa >> 16) & 0170000;
        if (parts.isEmpty() || parts.first() != archiveRoot
            || name.contains(QChar::ReplacementCharacter) || raw.contains('\0')
            || (info.flag & 1) || (type && type != 0100000 && type != 0040000)
            || (info.compression_method != 0 && info.compression_method != 8)
            || std::any_of(parts.cbegin(), parts.cend(), [](const QString& part) { return !validWindowsPart(part); })
            || unique.contains(path.toCaseFolded())
            || info.uncompressed_size > MaxUnpackedBytes - expanded)
            return fail(QStringLiteral("Unsafe ZIP entry: %1").arg(name));
        unique.insert(path.toCaseFolded());
        expanded += info.uncompressed_size;
        const QString destination = QDir(stage).filePath(path);
        if (directory) {
            if (info.uncompressed_size || !QDir().mkpath(destination))
                return fail(QStringLiteral("Cannot create ZIP directory: %1").arg(name));
        } else {
            if (!QDir().mkpath(QFileInfo(destination).absolutePath()))
                return fail(QStringLiteral("Cannot create ZIP parent directory: %1").arg(name));
            QSaveFile output(destination);
            if (!output.open(QIODevice::WriteOnly) || unzOpenCurrentFile(zip) != UNZ_OK)
                return fail(QStringLiteral("Cannot open ZIP entry: %1").arg(name));
            quint64 written = 0;
            int n;
            bool ok = true;
            while ((n = unzReadCurrentFile(zip, buffer.data(), unsigned(buffer.size()))) > 0) {
                if (quint64(n) > info.uncompressed_size - written
                    || output.write(buffer.constData(), n) != n) {
                    ok = false;
                    break;
                }
                written += quint64(n);
            }
            const int crc = unzCloseCurrentFile(zip);
            if (!ok || n < 0 || written != info.uncompressed_size || crc != UNZ_OK || !output.commit())
                return fail(QStringLiteral("ZIP decompression/CRC failed: %1").arg(name));
        }
        if (i + 1 < global.number_entry && unzGoToNextFile(zip) != UNZ_OK)
            return fail(QStringLiteral("Truncated ZIP directory"));
    }
    unzClose(zip);
    return true;
}

#endif

bool subtreeWithoutLinks(const QString& root)
{
    // No symlinks or reparse points are allowed in the version payload.
    QDir dir(root);
    if (!dir.exists()) return false;
#ifdef Q_OS_WIN
    const DWORD attrs = GetFileAttributesW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(root).utf16()));
    if (attrs == INVALID_FILE_ATTRIBUTES || attrs & FILE_ATTRIBUTE_REPARSE_POINT) return false;
#endif
    const QFileInfoList entries = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot
                                                   | QDir::Hidden | QDir::System);
    for (const QFileInfo& entry : entries) {
        if (entry.isSymLink() || !entry.isReadable()) return false;
#ifdef Q_OS_WIN
        const DWORD childAttrs = GetFileAttributesW(
            reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(entry.absoluteFilePath()).utf16()));
        if (childAttrs == INVALID_FILE_ATTRIBUTES || childAttrs & FILE_ATTRIBUTE_REPARSE_POINT) return false;
#endif
        if (entry.isDir() && !subtreeWithoutLinks(entry.absoluteFilePath())) return false;
    }
    return true;
}
} // namespace

bool auditWindowsUpdateZip(const QString& zipPath, QString* error)
{
    return auditZip(zipPath, error);
}

bool prepareWindowsUpdateZip(const QString& zipPath, const QString& root,
                             const QString& identity, QString* error)
{
    const auto fail = [error](const QString& why) {
        if (error) *error = why;
        return false;
    };
    if (releaseVersion(identity).isNull()) return fail(QStringLiteral("Invalid update identity"));
    QString problem;
    if (!auditZip(zipPath, &problem)) return fail(problem);
    QDir installation(root);
    if (!installation.mkpath(QStringLiteral("staging"))) return fail(QStringLiteral("Cannot create staging"));
    QTemporaryDir scratch(installation.filePath(QStringLiteral("staging/extract-XXXXXX")));
    if (!scratch.isValid()) return fail(QStringLiteral("Cannot create update staging"));
    const QString stage = scratch.path();

#ifdef Q_OS_WIN
    QString extractionError;
    const bool extracted = extractAuditedZip(zipPath, stage, &extractionError);
    if (!extracted || !subtreeWithoutLinks(stage)) {
        QDir(stage).removeRecursively();
        return fail(extracted ? QStringLiteral("ZIP extraction contained a link or unsafe file type")
                              : extractionError);
    }
#else
    // Non-Windows tools and tests keep their previous extraction path.
    QProcess tar;
    tar.start(QStringLiteral("tar"), {QStringLiteral("-xf"), zipPath,
              QStringLiteral("-C"), stage});
    if (!tar.waitForStarted(10000) || !tar.waitForFinished(180000)
        || tar.exitStatus() != QProcess::NormalExit || tar.exitCode() != 0
        || !subtreeWithoutLinks(stage)) {
        QDir(stage).removeRecursively();
        return fail(QStringLiteral("ZIP extraction failed"));
    }
#endif

    const QString versions = QDir(stage).filePath(archiveRoot + QStringLiteral("/versions"));
    const QStringList dirs = QDir(versions).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (dirs.size() != 1 || dirs.first() != identity) {
        QDir(stage).removeRecursively();
        return fail(QStringLiteral("Update ZIP does not contain exactly one version"));
    }
    const QString runtime = QDir(versions).filePath(dirs.first() + QStringLiteral("/Psi"));
    if (!QFileInfo::exists(QDir(runtime).filePath(executable))
        || !QFileInfo::exists(QDir(runtime).filePath(QStringLiteral("bin/PsiUpdater.exe")))
        || !QFileInfo::exists(QDir(runtime).filePath(QStringLiteral("bin/Qt6Core.dll")))) {
        QDir(stage).removeRecursively();
        return fail(QStringLiteral("Update ZIP is missing mandatory application files"));
    }

    const QString versionsRoot = installation.filePath(QStringLiteral("versions"));
    if (!QDir().mkpath(versionsRoot)) return fail(QStringLiteral("Cannot prepare version directory"));
    const QString dest = QDir(versionsRoot).filePath(identity);
    const QString temporary = dest + QStringLiteral(".partial");
    if (QFileInfo::exists(dest)) {
        // An interrupted preparation may have published its directory but not
        // prepared.json. Rebuild only an inactive target from verified bytes.
        for (const QString& pointer : { QStringLiteral("current.version"),
                                        QStringLiteral("previous.version") }) {
            QFile file(installation.filePath(pointer));
            if (file.open(QIODevice::ReadOnly)
                && QString::fromUtf8(file.read(256)).trimmed() == identity)
                return fail(QStringLiteral("Cannot replace an active or rollback runtime"));
        }
        if (QFileInfo(dest).isSymLink() || !subtreeWithoutLinks(dest)
            || !QDir(dest).removeRecursively())
            return fail(QStringLiteral("Cannot replace interrupted version staging"));
    }
    if (QFileInfo::exists(temporary) && !QDir(temporary).removeRecursively())
        return fail(QStringLiteral("Interrupted version directory could not be removed"));
    if (!QDir().rename(runtime.left(runtime.size() - QStringLiteral("/Psi").size()), temporary)) {
        QDir(stage).removeRecursively();
        return fail(QStringLiteral("Cannot move version payload into install root"));
    }
    if (!QDir().rename(temporary, dest)) return fail(QStringLiteral("Cannot atomically finalize version"));
    QDir(stage).removeRecursively();
    return true;
}
} // namespace PsiUpdater
