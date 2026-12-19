#pragma once

#include <QRegularExpression>
#include <QVersionNumber>

namespace PsiUpdater {

// Match the supported public release tags and the ordering used by
// cmake/modules/psi-release-version.cmake (including the 1.6 release train).
inline QVersionNumber releaseVersion(const QString &tag)
{
    static const QRegularExpression finalTag(QStringLiteral(
        "^(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)(?:\\.(0|[1-9][0-9]*))?$"));
    static const QRegularExpression previewTag(QStringLiteral("^1\\.6_(b|rc)([1-9][0-9]*)$"));
    auto match = finalTag.match(tag);
    if (match.hasMatch()) {
        bool majorOk, minorOk, patchOk = true;
        const int major = match.captured(1).toInt(&majorOk);
        const int minor = match.captured(2).toInt(&minorOk);
        int patch = match.captured(3).isEmpty() ? 0 : match.captured(3).toInt(&patchOk);
        if (!majorOk || !minorOk || !patchOk || major > 65535 || minor > 65535 || patch > 65535)
            return {};
        if (major == 1 && minor == 6) {
            if (patch > 65335) return {};
            patch += 200;
        }
        return QVersionNumber(major, minor, patch);
    }
    match = previewTag.match(tag);
    if (!match.hasMatch()) return {};
    bool ok;
    const int serial = match.captured(2).toInt(&ok);
    const bool rc = match.captured(1) == QLatin1String("rc");
    if (!ok || serial > (rc ? 100 : 99)) return {};
    return QVersionNumber(1, 6, serial + (rc ? 99 : 0));
}

inline bool newerRelease(const QString &installed, const QString &offered, bool preview)
{
    const auto current = releaseVersion(installed);
    const auto available = releaseVersion(offered);
    return !current.isNull() && !available.isNull()
        && (preview || !offered.contains(QLatin1Char('_')))
        && QVersionNumber::compare(available, current) > 0;
}
}
