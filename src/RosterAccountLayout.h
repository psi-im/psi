#pragma once

#include <QFontMetrics>
#include <QStyle>

struct RosterAccountLayout {
    QRect   name;
    QRect   lock;
    QRect   count;
    QString label;

    static RosterAccountLayout calculate(const QRect &area, Qt::LayoutDirection direction, const QFontMetrics &metrics,
                                         const QString &name, const QSize &lockSize, const QString &count)
    {
        constexpr int gap = 3;
        const int lockWidth = lockSize.isEmpty() ? 0 : lockSize.width();
        const int available = qMax(0, area.width() - (lockWidth ? lockWidth + gap : 0));
        const int countWidth = metrics.horizontalAdvance(count);
        // Drop the optional counter before it crowds out the account name.
        const int nameWidth = metrics.horizontalAdvance(name);
        const int minimum = qMin(nameWidth, metrics.horizontalAdvance(QStringLiteral("M…")));
        const bool showCount = available >= minimum + gap + countWidth;
        const int width = qMin(nameWidth, available - (showCount ? gap + countWidth : 0));
        const auto visual = [&](QRect rect) { return QStyle::visualRect(direction, area, rect); };

        RosterAccountLayout result;
        result.name = visual(QRect(area.topLeft(), QSize(width, area.height())));
        result.label = width == nameWidth ? name : metrics.elidedText(name, Qt::ElideRight, width);
        int x = area.left() + width;
        if (lockWidth && lockWidth <= area.width()) {
            if (width)
                x += gap;
            result.lock = visual(QRect(x, area.top() + (area.height() - lockSize.height()) / 2,
                                       lockWidth, lockSize.height()));
            x += lockWidth;
        }
        if (showCount)
            result.count = visual(QRect(x + gap, area.top(), countWidth, area.height()));
        return result;
    }
};
