// SPDX-License-Identifier: GPL-2.0-or-later
#include "qrcode.h"
#include <qrcodegen.hpp>

#include <algorithm>
#include <vector>

namespace {
QImage render(const QByteArray &data, int edge, bool utf8)
{
    using namespace qrcodegen;
    // Version 40 at medium error correction holds at most 2331 bytes.
    if (edge < 1 || edge > 4096 || data.isEmpty() || data.size() > 2331)
        return {};
    try {
        std::vector<QrSegment> segments;
        if (utf8 && std::any_of(data.cbegin(), data.cend(), [](unsigned char c) { return c >= 128; }))
            segments.push_back(QrSegment::makeEci(26)); // UTF-8
        segments.push_back(QrSegment::makeBytes(std::vector<std::uint8_t>(data.cbegin(), data.cend())));
        const auto qr = QrCode::encodeSegments(segments, QrCode::Ecc::MEDIUM);
        const int size = qr.getSize();
        const int scale = edge / (size + 8);
        if (!scale)
            return {};
        const int margin = (edge - size * scale) / 2;
        QImage image(edge, edge, QImage::Format_Grayscale8);
        if (image.isNull())
            return {};
        image.fill(255);
        for (int y = 0; y < size; ++y) {
            auto *row = image.scanLine(margin + y * scale);
            for (int x = 0; x < size; ++x)
                if (qr.getModule(x, y))
                    std::fill_n(row + margin + x * scale, scale, 0);
            for (int i = 1; i < scale; ++i)
                std::copy_n(row, edge, image.scanLine(margin + y * scale + i));
        }
        return image;
    } catch (const qrcodegen::data_too_long &) {
        return {};
    }
}
} // namespace

QImage PsiQrCode::fromBytes(const QByteArray &data, int edge) { return render(data, edge, false); }

QImage PsiQrCode::fromText(const QString &text, int edge)
{
    if (text.size() > 2331)
        return {};
    return render(text.toUtf8(), edge, true);
}
