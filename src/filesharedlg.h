/*
 * filesharedlg.h - file sharing dialog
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

#ifndef FILESHAREDLG_H
#define FILESHAREDLG_H

#include "iris/jid/jid.h"
#include "iris/xmpp_reference.h"
#include "iris/xmpp_message.h"

#include <QDialog>
#include <QMap>
#include <QPointer>

class QAction;
class ChatEditProxy;
class FileSharingItem;
class MultiFileTransferModel;
class PsiAccount;
class QLabel;
class QMimeData;

namespace Ui {
class FileShareDlg;
}

namespace XMPP {
class Message;
}

class FileShareDlg : public QDialog {
    Q_OBJECT

public:
    // Publication builds ordinary messages. An encrypted result requires
    // end-to-end message encryption even if the chat selection has changed.
    using Callback = std::function<void(const QList<XMPP::Message> &, bool encrypted)>;
    struct EncryptionOptions {
        bool available;
        bool selected;
        bool standaloneEncryptedUrls;
        bool legacyFileExtension = false;
        bool omemoJingle = false;
        bool omemoRoom = false;
        constexpr EncryptionOptions(bool available = false, bool selected = false, bool standaloneEncryptedUrls = false) :
            available(available), selected(selected), standaloneEncryptedUrls(standaloneEncryptedUrls) { }
    };

    explicit FileShareDlg(PsiAccount *acc, const XMPP::Jid &myJid, const XMPP::Jid &recipient, const QList<FileSharingItem *> &items,
                          const Callback &callback, QWidget *parent = nullptr,
                          EncryptionOptions encryption = {}, ChatEditProxy *composer = nullptr);
    ~FileShareDlg();

    static void shareFiles(PsiAccount *acc, const XMPP::Jid &myJid, const XMPP::Jid &recipient, const Callback &callback, QWidget *parent,
                           EncryptionOptions encryption = {}, ChatEditProxy *composer = nullptr);
    static void shareFiles(PsiAccount *acc, const XMPP::Jid &myJid, const XMPP::Jid &recipient, const QMimeData *data, const Callback &callback,
                           QWidget *parent, EncryptionOptions encryption = {}, ChatEditProxy *composer = nullptr);
protected:
    void done(int result) override;

private slots:
    void publish();

private:
    void showImage(const QImage &img);
    void finish(bool confirmed = false);
    bool needsConfirmation() const;
    void updateSources(bool failed);

    QLabel *httpLabel_ = nullptr;
    QLabel *httpIcon_;
    QLabel *jingleIcon_;
    QLabel *jingleLabel_;
    QLabel *failure_;
    int attempts_ = 0;

    QPointer<ChatEditProxy> originComposer_;
    Ui::FileShareDlg        *ui;
    QPointer<PsiAccount>     account;
    XMPP::Jid                myJid;
    XMPP::Jid                recipient_;
    QImage                   image;
    MultiFileTransferModel  *filesModel;
    QMap<int, XMPP::Reference>   readyReferences;
    QMap<QString, int>           inlineImages_;
    QMap<int, QPointer<QAction>> insertActions_;
    EncryptionOptions encryptionOptions_;
    bool encryptedUpload_ = false;
    bool closed_ = false;
    Callback                 publishedCallback;
    int                      inProgressCount = 0;
    bool                     hasFailures     = false;
};

#endif // FILESHAREDLG_H
