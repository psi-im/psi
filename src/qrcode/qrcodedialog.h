// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QString>

class QWidget;

namespace PsiQrCode {
void showDialog(QWidget *parent, const QString &title, const QString &description, const QString &payload);
}
