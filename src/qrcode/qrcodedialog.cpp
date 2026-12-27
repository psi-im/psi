// SPDX-License-Identifier: GPL-2.0-or-later
#include "qrcodedialog.h"
#include "qrcode.h"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
class QrCodeDialog final : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(QrCodeDialog)
public:
    using QDialog::QDialog;
};
} // namespace

void PsiQrCode::showDialog(QWidget *parent, const QString &title, const QString &description, const QString &payload)
{
    QrCodeDialog dialog(parent);
    dialog.setWindowTitle(title);
    const auto ratio = dialog.devicePixelRatioF();
    auto image = fromText(payload, qRound(288 * ratio));
    if (image.isNull()) {
        QMessageBox::warning(parent, title, QrCodeDialog::tr("Cannot generate a QR code for this content."));
        return;
    }
    auto *layout = new QVBoxLayout(&dialog);
    auto *caption = new QLabel(&dialog);
    caption->setTextFormat(Qt::PlainText);
    caption->setWordWrap(true);
    caption->setText(description);
    caption->setAlignment(Qt::AlignCenter);
    layout->addWidget(caption);
    auto *code = new QLabel(&dialog);
    image.setDevicePixelRatio(ratio);
    code->setPixmap(QPixmap::fromImage(image));
    layout->addWidget(code, 0, Qt::AlignHCenter);
    auto *text = new QLineEdit(payload, &dialog);
    text->setReadOnly(true);
    text->setCursorPosition(0);
    layout->addWidget(text);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto *copyImage = buttons->addButton(QrCodeDialog::tr("Copy image"), QDialogButtonBox::ActionRole);
    auto *copyText = buttons->addButton(QrCodeDialog::tr("Copy text"), QDialogButtonBox::ActionRole);
    QObject::connect(copyImage, &QPushButton::clicked, &dialog, [payload] {
        QApplication::clipboard()->setImage(fromText(payload, 1024));
    });
    QObject::connect(copyText, &QPushButton::clicked, &dialog, [payload] { QApplication::clipboard()->setText(payload); });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec();
}
