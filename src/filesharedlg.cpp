/*
 * filesharedlg.cpp - file sharing dialog
 * Copyright (C) 2019  Sergey Ilinykh
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#include "filesharedlg.h"
#include "iconset.h"


#include "chateditproxy.h"
#include "msgmle.h"
#include "filesharingmanager.h"
#include "filesharingpublication.h"
#include "messagefileshares.h"
#include "fileutil.h"
#include "iris/httpfileupload.h"
#include "iris/xmpp_caps.h"
#include "iris/xmpp_client.h"
#include "iris/xmpp_message.h"
#include "iris/xmpp_file-sharing.h"
#include "multifiletransferdelegate.h"
#include "multifiletransferitem.h"
#include "multifiletransfermodel.h"
#include "psiaccount.h"
#include "psicon.h"
#include "psioptions.h"
#include "shortcutmanager.h"
#include "textutil.h"
#include "ui_filesharedlg.h"
#include "videothumbnailgenerator.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QStyle>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QUrl>
#include <QTextDocumentFragment>


FileShareDlg::FileShareDlg(PsiAccount *acc, const XMPP::Jid &myJid, const XMPP::Jid &recipient, const QList<FileSharingItem *> &items,
                           const Callback &callback, QWidget *parent, EncryptionOptions encryption, ChatEditProxy *composer) :
    QDialog(parent), originComposer_(composer), ui(new Ui::FileShareDlg), account(acc), myJid(myJid),
    recipient_(recipient), encryptionOptions_(encryption), publishedCallback(callback)
{
    setAttribute(Qt::WA_DeleteOnClose);
    ui->setupUi(this);
    if (account && account->client() && !recipient_.resource().isEmpty())
        account->client()->capsManager()->requestCaps(recipient_);
    setWindowIcon(IconsetFactory::icon("psi/share_file").icon());
    ui->composer->setFileSharingEnabled(false);
    if (originComposer_) {
        // Prevent a second send from consuming the draft while this dialog owns it.
        setWindowModality(Qt::WindowModal);
        auto *source = originComposer_->chatEdit();
        QTextCursor cursor(source->document());
        cursor.select(QTextCursor::Document);
        ui->composer->chatEdit()->textCursor().insertFragment(QTextDocumentFragment(cursor));
        source->clear();
    }
    ui->composer->chatEdit()->setFocus();
    // Missing cipher support must not hide a selected protection requirement
    // and accidentally route the file through the plaintext publisher.
    ui->cb_encrypt->setVisible(encryptionOptions_.available || encryptionOptions_.selected);
    ui->cb_encrypt->setChecked(encryptionOptions_.selected);
    auto *sources = new QHBoxLayout;
    httpIcon_ = new QLabel(this);
    jingleIcon_ = new QLabel(this);
    jingleLabel_ = new QLabel(this);
    sources->addWidget(httpIcon_);
    httpLabel_ = new QLabel(QStringLiteral("HTTP Upload"), this);
    sources->addWidget(httpLabel_);
    sources->addSpacing(12);
    sources->addWidget(jingleIcon_);
    sources->addWidget(jingleLabel_);
    sources->addStretch();
    auto *layout = ui->verticalLayout_2;
    layout->insertLayout(layout->indexOf(ui->buttonBox), sources);
    failure_ = new QLabel(this);
    failure_->setObjectName(QStringLiteral("shareFailure"));
    failure_->setTextFormat(Qt::PlainText);
    failure_->setWordWrap(true);
    failure_->hide();
    layout->insertWidget(layout->indexOf(ui->buttonBox), failure_);
    connect(ui->cb_encrypt, &QCheckBox::toggled, this, [this] { updateSources(false); });
    updateSources(false);
    ui->pixmapRatioLabel->hide();
    ui->lv_files->hide();
    filesModel = new MultiFileTransferModel(this);
    filesModel->setAddEnabled(false); // we can reenable it if ever implemented in this dialog
    ui->lv_files->setModel(filesModel);
    ui->lv_files->setItemDelegate(new MultiFileTransferDelegate(this));

    auto shareBtn = ui->buttonBox->button(QDialogButtonBox::Apply);
    shareBtn->setDefault(true);
    shareBtn->setText(tr("Share"));
    connect(shareBtn, &QPushButton::clicked, this, &FileShareDlg::publish);
    // Use the same configurable send action as personal and group chats.
    auto *send = new QAction(ui->composer);
    ui->composer->addAction(send);
    send->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    send->setAutoRepeat(false);
    const auto updateShortcuts = [send] {
        send->setShortcuts(ShortcutManager::instance()->shortcuts("chat.send"));
    };
    updateShortcuts();
    connect(PsiOptions::instance(), &PsiOptions::optionChanged, send, [updateShortcuts](const QString &option) {
        if (option == QLatin1String("options.shortcuts.chat.send"))
            updateShortcuts();
    });
    connect(send, &QAction::triggered, shareBtn, &QPushButton::click);

    for (auto const &pi : items) {
        QFileInfo fi(pi->fileName());
        auto      tr = filesModel->addTransfer(MultiFileTransferModel::Outgoing, pi->displayName(), quint64(fi.size()));
        tr->setThumbnail(pi->thumbnail(QSize(64, 64)));
        tr->setProperty("publisher", QVariant::fromValue<FileSharingItem *>(pi));
    }

    QImage preview;
    if (items.count() > 1 || (preview = items[0]->preview(this->screen()->geometry().size() / 2)).isNull()) {
        ui->lv_files->show();
        ui->pixmapRatioLabel->hide();
    } else {
        showImage(preview);
    }
}

void FileShareDlg::showImage(const QImage &img)
{
    auto pix = QPixmap::fromImage(img);
    const auto maximum = screen()->availableGeometry().size() / 2;
    if (pix.size().boundedTo(maximum) != pix.size())
        pix = pix.scaled(maximum, Qt::KeepAspectRatio, Qt::SmoothTransformation);

    ui->pixmapRatioLabel->setPixmap(pix);
    ui->lv_files->hide();
    ui->pixmapRatioLabel->show();

    // Let the preview and caption determine the initial dialog size rather
    // than keeping the large file-list geometry for a small image.
    layout()->activate();
    const auto preferred = sizeHint();
    resize(qMax(360, preferred.width()), preferred.height());
}

bool FileShareDlg::needsConfirmation() const
{
    // Only an explicitly addressed resource can warrant a warning.
    if (recipient_.resource().isEmpty() || readyReferences.isEmpty() || !account || !account->client())
        return false;
    auto *client = account->client();
    const auto peer = client->capsManager()->features(recipient_);
    const auto profiles = client->jingleManager()->availableTransportProfiles(fileShareTransportFeatures());
    for (const auto &reference : readyReferences) {
        if (fileShareNeedsConfirmation(recipient_, reference.mediaSharing().sources, peer, profiles))
            return true;
    }
    return false;
}

void FileShareDlg::updateSources(bool failed)
{
    const bool protectedShare = encryptionOptions_.selected
        || (encryptionOptions_.available && ui->cb_encrypt->isChecked());
    const auto draw = [this](QLabel *label, QStyle::StandardPixmap icon, bool available, bool crossed) {
        const int size = style()->pixelMetric(QStyle::PM_SmallIconSize);
        auto pixmap = style()->standardIcon(icon).pixmap(size, size, available ? QIcon::Normal : QIcon::Disabled);
        if (crossed && !pixmap.isNull()) {
            QPainter painter(&pixmap);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(QColor(220, 45, 45), 2, Qt::SolidLine, Qt::RoundCap));
            painter.drawLine(1, int(pixmap.height() / pixmap.devicePixelRatio()) - 1,
                             int(pixmap.width() / pixmap.devicePixelRatio()) - 1, 1);
        }
        label->setPixmap(pixmap);
    };
    auto *client = account ? account->client() : nullptr;
    auto *upload = client ? client->httpFileUploadManager() : nullptr;
    const bool http = upload && upload->discoveryStatus() != XMPP::HttpFileUploadManager::DiscoNotFound;
    const bool jingle = client && client->jingleManager()
        && client->jingleManager()->isRegisteredApplication(XMPP::Jingle::FileTransfer::NS);
    const auto source = [&](QLabel *icon, QLabel *label, QStyle::StandardPixmap pixmap, const QString &reason) {
        const bool enabled = reason.isEmpty();
        draw(icon, pixmap, enabled, failed && enabled);
        label->setEnabled(enabled);
        icon->setToolTip(reason);
        label->setToolTip(reason);
    };
    source(httpIcon_, httpLabel_, QStyle::SP_DriveNetIcon,
           http ? QString() : tr("No HTTP Upload service was discovered for this account."));
    jingleLabel_->setText(QStringLiteral("Jingle"));
    QString reason;
    if (!jingle)
        reason = tr("Jingle file transfer is not available for this account.");
    else if (protectedShare && !encryptionOptions_.omemoJingle && !encryptionOptions_.omemoRoom)
        reason = tr("Encrypted Jingle requires OMEMO in a direct chat or a supported group chat.");
    source(jingleIcon_, jingleLabel_, QStyle::SP_ComputerIcon, reason);
}

void FileShareDlg::publish()
{
    // The checkbox requires protection; clearing it is not a request for plaintext.
    // HTTP chooses its key delivery from the chat context at publication time.
    encryptedUpload_ = encryptionOptions_.selected
        || (encryptionOptions_.available && ui->cb_encrypt->isChecked());
    failure_->hide();
    failure_->clear();
    ++attempts_;
    updateSources(false);
    ui->buttonBox->button(QDialogButtonBox::Apply)->setDisabled(true);
    ui->cb_encrypt->setDisabled(true); // Retry must use the same transfer security mode.
    QList<QPair<QPointer<FileSharingItem>, QPointer<MultiFileTransferItem>>> pending;
    filesModel->forEachTransfer([this, &pending](MultiFileTransferItem *item) {
        auto *publisher = item->property("publisher").value<FileSharingItem *>();
        if (item->property("shared").toBool())
            return;
        item->setState(MultiFileTransferModel::Active);
        ++inProgressCount;
        pending.append({ publisher, item });
        QObject::disconnect(publisher, nullptr, this, nullptr);
        connect(publisher, &FileSharingItem::hashingProgress, this,
                [this, item = QPointer<MultiFileTransferItem>(item)](int percent) {
                    if (!item || closed_)
                        return;
                    if (percent >= 0 && ui->lv_files->isHidden()) {
                        ui->pixmapRatioLabel->hide();
                        ui->lv_files->show();
                    }
                    item->setHashingPercent(percent);
                });
        connect(publisher, &FileSharingItem::logChanged, this,
                [publisher, item = QPointer<MultiFileTransferItem>(item)]() {
                    if (item)
                        item->setInfo(TextUtil::plain2rich(publisher->log().join('\n')));
                });
    });

    const auto mode = !encryptedUpload_ ? FileSharingItem::PublicationMode::Plain
        : encryptionOptions_.legacyFileExtension ? FileSharingItem::PublicationMode::Aes256GcmWithExtension
                                                  : FileSharingItem::PublicationMode::Aes256Gcm;
    const QPointer<FileShareDlg> guard(this);
    // Count all attempts before any synchronous completion is possible.
    for (const auto &entry : std::as_const(pending)) {
        if (!guard)
            return;
        const auto publisher = entry.first;
        const auto item = entry.second;
        auto done = [this, item](const XMPP::Reference &reference, const QString &error) {
            if (closed_)
                return;
            const bool success = reference.isValid() && reference.mediaSharing().isValid();
            if (success)
                readyReferences.append(reference);
            else {
                hasFailures = true;
                if (failure_->text().isEmpty())
                    failure_->setText(error.isEmpty() ? tr("No usable file source") : error);
            }
            if (item) {
                if (success) {
                    item->setSuccess();
                    item->setProperty("shared", true);
                    if (item->fullSize())
                        item->setCurrentSize(*item->fullSize());
                } else {
                    item->setInfo(TextUtil::plain2rich(error));
                    item->setFailure(error);
                }
            }
            if (!--inProgressCount)
                finish();
        };
        auto start = [guard, publisher, item, mode, jid = myJid, done](QByteArray jpeg = {}) {
            if (!guard || guard->closed_)
                return;
            if (!publisher) {
                done({}, tr("The file is unavailable for sharing"));
                return;
            }
            if (!jpeg.isEmpty())
                publisher->setVideoThumbnailJpeg(std::move(jpeg));
            publisher->publish(jid, mode, guard, done, [item](size_t bytes) {
                if (item && item->fullSize())
                    item->setCurrentSize(qMin<quint64>(bytes, *item->fullSize()));
            }, guard->encryptionOptions_.omemoJingle ? guard->recipient_ : XMPP::Jid(),
               guard->encryptionOptions_.omemoRoom);
        };
        // BoB is a plaintext source; encrypted attempts do not publish it.
        if (!encryptedUpload_ && publisher && publisher->mimeType().startsWith(QLatin1String("video/"))
            && !publisher->localFilePath().isEmpty())
            VideoThumbnailGenerator::start(publisher->localFilePath(), this, start);
        else
            start();
    }
    if (pending.isEmpty() && !closed_)
        finish();
}

FileShareDlg::~FileShareDlg() { delete ui; }

void FileShareDlg::done(int result)
{
    if (closed_)
        return;
    closed_ = true;
    if (result != QDialog::Accepted && originComposer_) {
        auto *caption = ui->composer->chatEdit();
        auto *target = originComposer_->chatEdit();
        if (!caption->document()->isEmpty()) {
            QTextCursor source(caption->document());
            source.select(QTextCursor::Document);
            QTextCursor destination(target->document());
            destination.movePosition(QTextCursor::End);
            if (!target->document()->isEmpty())
                destination.insertBlock();
            destination.insertFragment(QTextDocumentFragment(source));
            target->setTextCursor(destination);
            caption->clear();
        }
        target->setFocus();
    }
    QDialog::done(result);
}

void FileShareDlg::finish(bool confirmed)
{
    if (!confirmed && needsConfirmation()) {
        // Keep the prepared references and caption until the user decides.
        // Confirm the entire batch once, without starting another upload.
        auto *box = new QMessageBox(QMessageBox::Warning, tr("Share Files"),
                                    tr("Some files are available only via Jingle. The current client of %1 may "
                                       "not be able to download them. Another client may still work.")
                                        .arg(recipient_.full()),
                                    QMessageBox::Cancel, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setTextFormat(Qt::PlainText);
        auto *share = box->addButton(tr("Share anyway"), QMessageBox::AcceptRole);
        box->setDefaultButton(QMessageBox::Cancel);
        connect(box, &QDialog::finished, this, [this, box, share](int) {
            if (closed_)
                return;
            if (box->clickedButton() == share)
                finish(true);
            else
                reject();
        });
        box->open();
        return;
    }
    QList<Reference> references;
    const auto caption = ui->composer->chatEdit()->getTextToSend();
    QString desc = caption;

    const auto appendReference = [&references, &desc](Reference r, const QString &text) {
        if (!r.isValid())
            return;
        const QString refText = desc.isEmpty() ? text : QStringLiteral(" ") + text;
        r.setRange(desc.size(), desc.size() + refText.size() - 1);
        desc += refText;
        references.append(r);
    };
    for (const auto &ref : std::as_const(readyReferences)) {
        const auto uri = QUrl(ref.uri());
        const auto file = ref.mediaSharing().file;
        const auto scheme = uri.scheme();
        const bool simple = encryptedUpload_ || scheme == QLatin1String("http")
            || scheme == QLatin1String("https") || scheme == QLatin1String("ftp");
        const QString text = simple
            ? ref.uri()
            : QLatin1String("SIMS(") + file.mediaType() + ", "
                + (file.size() ? (QString::number(*file.size()) + "B, ") : "stream ")
                + tr("requires compliant client") + ")";
        appendReference(ref, text);
    }
    readyReferences.clear();
    const QPointer<FileShareDlg> guard(this);
    if (!references.isEmpty()) {
        // A partial success consumes the caption once, not again on retry or cancel.
        ui->composer->chatEdit()->clear();
        if (originComposer_)
            originComposer_->chatEdit()->resetCorrection();
        QList<Message> messages;
        if (encryptedUpload_ && encryptionOptions_.standaloneEncryptedUrls) {
            // XEP-0454 receivers may require exactly one encrypted URL per
            // message. The caption is a separate ordinary encrypted message.
            if (!caption.isEmpty()) {
                Message text;
                text.setBody(caption);
                messages.append(text);
            }
            for (auto ref : std::as_const(references)) {
                Message file;
                const auto fallback = MessageFileShares::jingleFallback(ref);
                const auto url = fallback.isEmpty() ? ref.uri() : fallback;
                ref.setRange(0, url.size() - 1);
                file.setBody(url);
                file.setReferences({ ref });
                const auto sharing = MessageFileShares::encryptedSharing(ref);
                if (sharing.isValid()) {
                    file.addFileSharing(sharing);
                    file.setFallbacks({ { XMPP::StatelessFileSharing::NS, { { 0, int(url.size()) } }, {} } });
                }
                messages.append(file);
            }
        } else {
            Message message;
            message.setBody(desc);
            message.setReferences(references);
            if (encryptedUpload_) {
                QList<Message::FallbackRange> ranges;
                for (const auto &ref : std::as_const(references)) {
                    const auto sharing = MessageFileShares::encryptedSharing(ref);
                    if (sharing.isValid()) {
                        message.addFileSharing(sharing);
                        // Reference offsets are inclusive UTF-16; XEP-0428 uses
                        // exclusive Unicode code point offsets.
                        ranges.append({ int(desc.left(ref.begin()).toUcs4().size()),
                                        int(desc.left(ref.end() + 1).toUcs4().size()) });
                    }
                }
                if (!ranges.isEmpty())
                    message.setFallbacks({ { XMPP::StatelessFileSharing::NS, ranges, {} } });
            }
            message.setUrlList(fileSharingHttpUrls(references));
            messages.append(message);
        }
        publishedCallback(messages, encryptedUpload_);
    }
    if (!guard || closed_)
        return;
    if (!hasFailures)
        accept();
    else {
        updateSources(true);
        // Server diagnostics can include private URLs. Keep those in the dialog.
        const char *reason = encryptedUpload_ ? "no usable encrypted source"
            : "no usable HTTP or Jingle source";
        qWarning("File sharing failed on attempt %d (%s)", attempts_, reason);
        if (attempts_ > 1)
            failure_->setText(tr("Attempt %1 failed. %2").arg(attempts_).arg(failure_->text()));
        failure_->show();
        auto *retry = ui->buttonBox->button(QDialogButtonBox::Apply);
        retry->setText(tr("Retry"));
        retry->setEnabled(true);
        hasFailures = false;
    }
}

void FileShareDlg::shareFiles(PsiAccount *acc, const XMPP::Jid &myJid, const XMPP::Jid &recipient, const Callback &callback, QWidget *parent,
                             EncryptionOptions encryption, ChatEditProxy *composer)
{
    QStringList files  = FileUtil::getOpenFileNames(parent, FileShareDlg::tr("Share Files — Open Files"));
    auto        itList = acc->psi()->fileSharingManager()->fromFilesList(files, acc);
    if (!itList.count())
        return;

    auto dlg = new FileShareDlg(acc, myJid, recipient, itList, callback, parent, encryption, composer);
    dlg->show();
}

void FileShareDlg::shareFiles(PsiAccount *acc, const XMPP::Jid &myJid, const XMPP::Jid &recipient, const QMimeData *data, const Callback &callback,
                              QWidget *parent, EncryptionOptions encryption, ChatEditProxy *composer)
{
    auto items = acc->psi()->fileSharingManager()->createFromMimeData(data, acc);
    if (items.isEmpty())
        return;
    auto dlg = new FileShareDlg(acc, myJid, recipient, items, callback, parent, encryption, composer);
    dlg->show();
}
