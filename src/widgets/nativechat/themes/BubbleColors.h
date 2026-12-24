/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <QPalette>

namespace BubbleColors {
inline QColor mix(const QColor &from, const QColor &to, qreal amount)
{
    return QColor::fromRgbF(from.redF() + (to.redF() - from.redF()) * amount,
                            from.greenF() + (to.greenF() - from.greenF()) * amount,
                            from.blueF() + (to.blueF() - from.blueF()) * amount);
}

inline QColor fill(const QPalette &colors, bool own)
{
    const QColor base  = colors.color(QPalette::Base);
    const bool   light = base.lightness() >= 128;
    if (own)
        return mix(base, colors.color(QPalette::Highlight), light ? 0.25 : 0.20);
    return light ? mix(base, QColor(255, 255, 247), 0.40) : mix(base, colors.color(QPalette::Text), 0.07);
}
}
