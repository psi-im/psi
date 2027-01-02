/*
 * chateditproxy.cpp - chat editor and reply context
 * Copyright (C) 2007  Michail Pishchagin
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

#include "chateditproxy.h"
#include "coloropt.h"
#include "chattimestamp.h"

#include "msgmle.h"
#include "psioptions.h"
#include "widgets/MessagePreview.h"
#include "iris/xmpp_message.h"

#include <QApplication>
#include <QKeyEvent>
#include <QVBoxLayout>
#include <QTimer>
#include <climits>

static const QLatin1String expandingLineEdit("options.ui.chat.use-expanding-line-edit");

ChatEditProxy::ChatEditProxy(QWidget *parent) : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    const auto quoteColor = ColorOpt::instance()->color(QStringLiteral("options.ui.look.colors.messages.quote"));
    replyPreview_ = new MessagePreview(quoteColor, quoteColor, this);
    replyPreview_->setLinkColor(ColorOpt::instance()->color(QStringLiteral("options.ui.look.colors.messages.link")));
    replyPreview_->setObjectName(QStringLiteral("composerReplyPreview"));
    replyPreview_->setClosable(true);
    layout->addWidget(replyPreview_);
    replyPreview_->hide();
    connect(replyPreview_, &MessagePreview::dismissed, this, [this] {
        if (textEdit_->isCorrection())
            textEdit_->cancelCorrection();
        else
            clearReply();
        textEdit_->setFocus();
    });
    connect(ColorOpt::instance(), &ColorOpt::changed, this, [this](const QString &option) {
        if (option == QLatin1String("options.ui.look.colors.messages.quote")) {
            const auto color = ColorOpt::instance()->color(option);
            replyPreview_->setColors(color, color);
        } else if (option == QLatin1String("options.ui.look.colors.messages.link")) {
            replyPreview_->setLinkColor(ColorOpt::instance()->color(option));
        }
    });

    replyTimestampTimer_ = new QTimer(this);
    replyTimestampTimer_->setSingleShot(true);
    replyTimestampTimer_->setTimerType(Qt::CoarseTimer);
    connect(replyTimestampTimer_, &QTimer::timeout, this, &ChatEditProxy::refreshReplyTimestamp);
    // Resizing changes layout policy, not the editor or its document.
    textEdit_ = new ChatEdit(this);
    layout->addWidget(textEdit_);
    connect(textEdit_, &ChatEdit::correctionChanged, this, [this](const QString &original) {
        if (!textEdit_->isCorrection()) {
            qApp->removeEventFilter(this);
            refreshReplyPreview();
            return;
        }
        // Keep the draft's pending reply available if the edit is cancelled.
        replyTimestampTimer_->stop();
        replyPreview_->setTimestamp({});
        replyPreview_->setDismissToolTip(tr("Cancel editing"));
        replyPreview_->setContent(tr("Editing message"), original);
        replyPreview_->show();
        qApp->installEventFilter(this);
    });
    connect(PsiOptions::instance(), &PsiOptions::optionChanged, this, &ChatEditProxy::optionsChanged);
    optionsChanged(expandingLineEdit);
    optionsChanged(QStringLiteral("options.ui.chat.css"));
}

bool ChatEditProxy::eventFilter(QObject *target, QEvent *event)
{
    // Claim Escape before the tab's close action, even with focus in the log.
    if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress)
        return false;
    auto *key = static_cast<QKeyEvent *>(event);
    if (key->key() != Qt::Key_Escape || key->modifiers() != Qt::NoModifier || !isVisible()
        || QApplication::activePopupWidget())
        return false;
    auto *widget = qobject_cast<QWidget *>(target);
    if (!widget || widget->window() != window())
        return false;
    key->accept();
    if (event->type() == QEvent::KeyPress) {
        textEdit_->cancelCorrection();
        textEdit_->setFocus();
    }
    return true;
}

void ChatEditProxy::setPlainQuotes(bool enabled)
{
    plainQuotes_ = enabled;
    if (!textEdit_->isCorrection())
        refreshReplyPreview();
}

void ChatEditProxy::setReply(const ChatReply &reply)
{
    if (!reply.isValid())
        return;
    textEdit_->cancelCorrection();
    ++replyRevision_;
    reply_ = reply;
    refreshReplyPreview();
    textEdit_->setFocus();
}

void ChatEditProxy::clearReply()
{
    ++replyRevision_;
    reply_ = {};
    if (!textEdit_->isCorrection())
        refreshReplyPreview();
}

void ChatEditProxy::refreshReplyPreview()
{
    if (!reply_.isValid()) {
        replyTimestampTimer_->stop();
        replyPreview_->setTimestamp({});
        replyPreview_->hide();
        return;
    }
    replyPreview_->setDismissToolTip(tr("Cancel reply"));
    const auto title = plainQuotes_ ? reply_.author
        : reply_.author.isEmpty() ? tr("Reply") : tr("Reply to %1").arg(reply_.author);
    replyPreview_->setContent(title, reply_.text, plainQuotes_);
    replyPreview_->show();
    refreshReplyTimestamp();
}

// Insert selected message text as an XEP-0393 quote. A selection quote is
// plain body text, not an XEP-0461 reply, so drop any pending reply to keep
// the outgoing message unambiguous.
void ChatEditProxy::insertAsQuote(const QString &text)
{
    clearReply();
    chatEdit()->insertAsQuote(text);
}

void ChatEditProxy::refreshReplyTimestamp()
{
    replyTimestampTimer_->stop();
    if (textEdit_->isCorrection())
        return;
    const auto mode = ChatTimestamp::fromOption(
        PsiOptions::instance()->getOption(QString::fromLatin1(ChatTimestamp::OptionKey)).toString());
    replyPreview_->setTimestamp(ChatTimestamp::format(reply_.timestamp, mode),
                                ChatTimestamp::full(reply_.timestamp));
    if (reply_.timestamp.isValid() && mode == ChatTimestamp::Mode::Relative && replyPreview_->isVisible()) {
        const auto delay = ChatTimestamp::nextChangeMs(reply_.timestamp);
        if (delay > 0)
            replyTimestampTimer_->start(int(qMin<qint64>(delay, INT_MAX)));
    }
}

void ChatEditProxy::applyReply(XMPP::Message &message)
{
    const auto reply = message.replaceId().isEmpty() ? reply_ : sentReplies_.value(message.replaceId());
    applyMessageReply(message, reply);
    if (!message.id().isEmpty()) {
        if (sentReplies_.size() >= 128)
            sentReplies_.erase(sentReplies_.begin());
        sentReplies_.insert(message.id(), reply);
    }
}

void ChatEditProxy::setFileSharingEnabled(bool enabled)
{
    textEdit_->setFileSharingEnabled(enabled);
}

void ChatEditProxy::optionsChanged(const QString &option)
{
    if (option == QLatin1String(ChatTimestamp::OptionKey))
        refreshReplyTimestamp();
    if (option == QLatin1String("options.ui.chat.css")) {
        const auto css = PsiOptions::instance()->getOption(option).toString();
        textEdit_->setStyleSheet(css.isEmpty() ? ChatEdit::defaultStyleSheet() : QString());
    }
    if (option == expandingLineEdit)
        textEdit_->setAutoResizeEnabled(PsiOptions::instance()->getOption(expandingLineEdit).toBool());
}
