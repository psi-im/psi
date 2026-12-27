// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QByteArray>
#include <QImage>
#include <QString>

namespace PsiQrCode {
// Monochrome square image with integer modules and at least four white
// modules around the symbol. Returns a null image for empty/oversized input,
// invalid edges (outside 1..4096 px) or insufficient room for the symbol.
QImage fromBytes(const QByteArray &data, int edge = 320);
QImage fromText(const QString &text, int edge = 320);
} // namespace PsiQrCode
