#pragma once

#include <QRegularExpression>
#include <QVersionNumber>

namespace PsiUpdater {

#ifdef PSI_NIGHTLY_UPDATE
inline constexpr char updateChannel[] = "nightly";
// Full-history master commit count orders builds independently of the display version.
inline QVersionNumber releaseVersion(const QString &tag)
{
    static const QRegularExpression nightly(QStringLiteral("^([1-9][0-9]{0,8})-[a-f0-9]{40}\\z"));
    const auto match = nightly.match(tag);
    return match.hasMatch() ? QVersionNumber(match.captured(1).toInt()) : QVersionNumber();
}
#else
inline constexpr char updateChannel[] = "stable";
// Only final releases starting with 2.0 participate in stable self-update.
inline QVersionNumber releaseVersion(const QString &tag)
{
    static const QRegularExpression finalTag(QStringLiteral(
        "^(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)(?:\\.(0|[1-9][0-9]*))?\\z"));
    const auto match = finalTag.match(tag);
    if (!match.hasMatch()) return {};
    bool majorOk, minorOk, patchOk = true;
    const int major = match.captured(1).toInt(&majorOk);
    const int minor = match.captured(2).toInt(&minorOk);
    const int patch = match.captured(3).isEmpty() ? 0 : match.captured(3).toInt(&patchOk);
    if (!majorOk || !minorOk || !patchOk || major < 2 || major > 65535 || minor > 65535 || patch > 65535)
        return {};
    return QVersionNumber(major, minor, patch);
}

#endif

inline bool newerRelease(const QString &installed, const QString &offered)
{
    const auto current = releaseVersion(installed);
    const auto available = releaseVersion(offered);
    return !current.isNull() && !available.isNull()
        && QVersionNumber::compare(available, current) > 0;
}
}
