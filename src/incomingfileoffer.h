/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QPointer>
#include <functional>
#include <iris/jingle-ft.h>
#include <iris/jingle-session.h>

// Keep the exact contents presented to the user. Session::accept prepares the
// whole session, so a partially withdrawn or replaced offer cannot be accepted.
class IncomingFileOffer {
public:
    using Application = XMPP::Jingle::FileTransfer::Application;
    enum class Result { Selected, Cancelled, Withdrawn };

    explicit IncomingFileOffer(XMPP::Jingle::Session *session) : session_(session)
    {
        for (auto *content : session->contentList()) {
            if (content->creator() == XMPP::Jingle::Origin::Initiator) {
                if (auto *file = qobject_cast<Application *>(content))
                    files_.append(file);
            }
        }
    }

    const QList<QPointer<Application>> &files() const { return files_; }

    bool pending() const
    {
        using namespace XMPP::Jingle;
        if (!session_ || session_->role() != Origin::Responder || session_->state() != State::Created
            || files_.isEmpty() || session_->contentList().size() != files_.size())
            return false;
        for (const auto &file : files_) {
            if (!file || file->state() >= State::Finishing
                || session_->content(file->contentName(), file->creator()) != file.data())
                return false;
        }
        return true;
    }

    void open(QFileDialog *picker, QObject *context, std::function<void(Result, const QString &)> done) const
    {
        if (!pending()) {
            picker->deleteLater();
            done(Result::Withdrawn, {});
            return;
        }

        picker->setAttribute(Qt::WA_DeleteOnClose);
        const auto withdraw = [picker] {
            if (picker->isVisible())
                picker->reject();
        };
        QObject::connect(session_.data(), &XMPP::Jingle::Session::terminated, picker, withdraw);
        QObject::connect(session_.data(), &QObject::destroyed, picker, withdraw);
        for (const auto &file : files_) {
            QObject::connect(file.data(), &QObject::destroyed, picker, withdraw);
            QObject::connect(file.data(), &Application::stateChanged, picker, [withdraw](XMPP::Jingle::State state) {
                if (state >= XMPP::Jingle::State::Finishing)
                    withdraw();
            });
        }
        QObject::connect(picker, &QDialog::finished, context, [offer = *this, picker, done](int result) {
            // A native picker can finish after termination but before deferred deletion.
            if (!offer.pending()) {
                done(Result::Withdrawn, {});
                return;
            }
            const auto path = result == QDialog::Accepted ? picker->selectedFiles().value(0) : QString();
            const auto dir = offer.files_.size() > 1 ? path : QFileInfo(path).absolutePath();
            if (path.isEmpty() || !QDir(dir).exists())
                done(Result::Cancelled, {});
            else
                done(Result::Selected, path);
        });
        picker->open();
    }

private:
    QPointer<XMPP::Jingle::Session> session_;
    QList<QPointer<Application>>    files_;
};
