/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <QLoggingCategory>

namespace MucMetadata {
inline const QLoggingCategory &log()
{
    static const QLoggingCategory category("psi.muc.metadata", QtWarningMsg);
    return category;
}
}
