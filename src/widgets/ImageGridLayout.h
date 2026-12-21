// SPDX-License-Identifier: MIT
#pragma once

#include <QRect>
#include <QSize>
#include <QVector>

namespace Psi {

class ImageGridLayout
{
public:
    struct Options {
        int maxWidth = 600;
        int targetRowHeight = 160;
        int minItemWidth = 96;
        int minItemHeight = 96;
        int maxRowHeight = 320;
        int spacing = 4;
    };
    struct Result {
        QVector<QRect> items;
        QSize size {0, 0};
    };

    // All coordinates are logical pixels; items keep their input order.
    // Extreme aspect ratios are fitted inside the returned clickable tiles.
    static Result calculate(const QVector<QSize>& images, const Options& options);
};

} // namespace Psi
