// SPDX-License-Identifier: MIT
#include "ImageGridLayout.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Psi {

ImageGridLayout::Result ImageGridLayout::calculate(
    const QVector<QSize>& images, const Options& options)
{
    Result result;
    const int count = int(images.size());
    if (count == 0 || options.maxWidth <= 0) return result;

    const int width = options.maxWidth;
    const int gap = std::max(0, options.spacing);
    const int maxHeight = std::max(1, options.maxRowHeight);
    const int minHeight = std::clamp(options.minItemHeight, 1, maxHeight);
    const int minWidth = std::clamp(options.minItemWidth, 1, width);
    const int target = std::clamp(options.targetRowHeight, minHeight, maxHeight);

    // Clamp the tile ratio, not the actual image: the renderer uses AspectFit.
    // Also ensure even a singleton is feasible in an unusually narrow viewport.
    const double minRatio = double(minWidth) / maxHeight;
    const double maxRatio = double(width) / minHeight;
    const double lower = std::clamp(0.5, minRatio, maxRatio);
    const double upper = std::clamp(2.5, minRatio, maxRatio);
    QVector<double> ratios;
    ratios.reserve(count);
    for (const QSize& size : images) {
        const double ratio = size.width() > 0 && size.height() > 0
            ? double(size.width()) / size.height() : 1.0;
        ratios.append(std::clamp(ratio, lower, upper));
    }

    struct Row {
        int next = 0;
        double height = 0;
    };
    QVector<Row> rows(count);
    QVector<double> cost(count + 1, std::numeric_limits<double>::infinity());
    cost[count] = 0;
    // Shortest path through all feasible consecutive rows. Stop when there
    // is no longer enough width for the minimum tile widths.
    for (int first = count - 1; first >= 0; --first) {
        double sum = 0;
        double smallest = std::numeric_limits<double>::infinity();
        for (int last = first; last < count; ++last) {
            const int k = last - first + 1;
            const double available = double(width) - double(k - 1) * gap;
            if (available < double(k) * minWidth) break;
            sum += ratios[last];
            smallest = std::min(smallest, ratios[last]);
            const double fullHeight = available / sum;
            const double required = std::max(double(minHeight), minWidth / smallest);
            if (fullHeight + 1e-8 < required || required > maxHeight + 1e-8) break;
            const bool final = last == count - 1;
            const double height = std::min(fullHeight,
                final ? std::max(double(target), required) : double(maxHeight));
            const double unused = std::max(0.0, available - height * sum);
            const double delta = height - target;
            const double score = delta * delta
                + (final ? 0.03 : 0.25) * unused * unused + cost[last + 1];
            if (score < cost[first]) {
                cost[first] = score;
                rows[first] = {last + 1, height};
            }
        }
    }

    int y = 0;
    for (int first = 0; first < count; first = rows[first].next) {
        const Row row = rows[first];
        const int height = int(std::lround(row.height));
        double edge = 0;
        int x = 0;
        for (int i = first; i < row.next; ++i) {
            edge += ratios[i] * row.height;
            // Round cumulative boundaries so a justified row fills its
            // width exactly without accumulating per-tile rounding errors.
            const int right = int(std::lround(edge)) + (i - first) * gap;
            result.items.append(QRect(x, y, right - x, height));
            result.size.setWidth(std::max(result.size.width(), right));
            x = right + gap;
        }
        y += height;
        if (row.next < count) y += gap;
    }
    result.size.setHeight(y);
    return result;
}

} // namespace Psi
