// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "EmojiSupport.h"

#include <QAbstractTextDocumentLayout>
#include <QEvent>
#include <QPointer>
#include <QSignalBlocker>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QtMath>

// The microphone and send arrow share one fixed-width slot in the editor.
class ComposerTextEdit : public QTextEdit {
public:
    explicit ComposerTextEdit(QWidget *parent = nullptr) : QTextEdit(parent)
    {
        setMinimumHeight(48);
        overflowTimer_.setSingleShot(true);
        connect(&overflowTimer_, &QTimer::timeout, this, [this] {
            if (autoResizeEnabled_ && height() < sizeHint().height())
                setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        });
        connect(document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged, this,
                &ComposerTextEdit::scheduleAutoResize);
    }

    // Prefilled XMPP links must preserve undo history and bypass auto-capitalization.
    void replaceDraft(const QString &text)
    {
        selectAll();
        {
            const QSignalBlocker blocker(document());
            insertPlainText(text);
        }
        moveCursor(QTextCursor::End);
        updateAction();
    }

    static QString defaultStyleSheet()
    {
        // QTextDocument already provides four pixels of padding on each side.
        return QStringLiteral("QTextEdit { margin: 0; padding: 3px 4px; background: palette(alternate-base);"
                              " color: palette(text); border: 1px solid transparent; border-radius: 10px; }"
                              "QTextEdit:focus:!read-only { border-color: palette(highlight); }");
    }

    void setAutoResizeEnabled(bool enabled)
    {
        if (autoResizeEnabled_ == enabled)
            return;
        autoResizeEnabled_ = enabled;
        overflowTimer_.stop();
        setWordWrapMode(enabled ? QTextOption::WrapAtWordBoundaryOrAnywhere : QTextOption::WordWrap);
        setVerticalScrollBarPolicy(enabled ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
        setHorizontalScrollBarPolicy(enabled ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
        setMinimumHeight(enabled ? 0 : 48);
        setMaximumHeight(enabled ? sizeHint().height() : QWIDGETSIZE_MAX);
        scheduleAutoResize();
        updateGeometry();
    }

    QSize minimumSizeHint() const override
    {
        QSize sh = QTextEdit::minimumSizeHint();
        if (autoResizeEnabled_) {
            // The document can round fractional line metrics differently from QFontMetrics.
            const int line = document()->isEmpty() ? qCeil(document()->size().height())
                                                   : fontMetrics().height() + qCeil(2 * document()->documentMargin());
            sh.setHeight(qMax(line + verticalInsets(), actionButton() ? actionButton()->height() : 0));
        }
        return sh;
    }

    QSize sizeHint() const override
    {
        if (!autoResizeEnabled_)
            return minimumSizeHint();

        QSize     sh     = QTextEdit::sizeHint();
        const int height = qCeil(document()->documentLayout()->documentSize().height());
        sh.setHeight(qMax(minimumSizeHint().height(), height + verticalInsets()));
        return sh;
    }

protected:
    void setSendButton(QToolButton *button)
    {
        sendButton_ = button;
        connect(this, &QTextEdit::textChanged, this, &ComposerTextEdit::updateAction);
        updateButtonGeometry();
        updateAction();
    }

    void setRecordButton(QToolButton *button)
    {
        recButton_ = button;
        if (button)
            connect(button, &QToolButton::released, this, &ComposerTextEdit::updateAction);
        updateButtonGeometry();
        updateAction();
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QTextEdit::resizeEvent(event);
        positionButton();
        scheduleAutoResize();
    }

    void changeEvent(QEvent *event) override
    {
        QTextEdit::changeEvent(event);
        if (event->type() == QEvent::FontChange || event->type() == QEvent::LayoutDirectionChange)
            updateButtonGeometry();
        if (event->type() == QEvent::StyleChange)
            scheduleAutoResize();
    }

    QPointer<QToolButton> recButton_;
    QPointer<QToolButton> sendButton_;

private:
    int verticalInsets() const
    {
        const auto margins = contentsMargins();
        return margins.top() + margins.bottom();
    }

    QToolButton *actionButton() const { return sendButton_ ? sendButton_.data() : recButton_.data(); }

    void updateAction()
    {
        // Keep a held recording button alive until it receives the release.
        const bool record = recButton_ && (!sendButton_ || document()->isEmpty() || recButton_->isDown());
        if (recButton_)
            recButton_->setVisible(record);
        if (sendButton_)
            sendButton_->setVisible(!record);
    }

    void updateButtonGeometry()
    {
        const int side = qRound(fontInfo().pixelSize() * EmojiSupport::InlineScale);
        for (auto *button : { recButton_.data(), sendButton_.data() }) {
            if (button) {
                button->setIconSize(QSize(side, side));
                button->setFixedSize(side + 4, side + 4);
            }
        }
        // Reserve the trailing edge without adding formatting or undo steps to the draft.
        const int inset = actionButton() ? actionButton()->width() : 0;
        setViewportMargins(isRightToLeft() ? inset : 0, 0, isRightToLeft() ? 0 : inset, 0);
        positionButton();
        scheduleAutoResize();
    }

    void positionButton()
    {
        auto *button = actionButton();
        if (!button)
            return;
        const QRect  area = viewport()->geometry();
        const int    x    = isRightToLeft() ? area.left() - button->width() : area.right() + 1;
        const QPoint pos(x, (height() - button->height()) / 2);
        if (recButton_)
            recButton_->move(pos);
        if (sendButton_)
            sendButton_->move(pos);
    }

    void scheduleAutoResize()
    {
        if (!autoResizeEnabled_ || autoResizePending_)
            return;
        // Document layout can change during a resize. Keep sizeHint() side-effect free.
        overflowTimer_.stop();
        autoResizePending_ = true;
        QTimer::singleShot(0, this, [this] {
            autoResizePending_ = false;
            if (!autoResizeEnabled_)
                return;
            const int desired = sizeHint().height();
            if (maximumHeight() != desired) {
                setMaximumHeight(desired);
                updateGeometry();
            }

            // Nested layouts may take several passes to grant the new height.
            // Defer only the scrollbar, never the resize or cursor scrolling.
            if (height() >= desired)
                setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            else if (verticalScrollBarPolicy() == Qt::ScrollBarAlwaysOff && !autoResizePending_)
                overflowTimer_.start(16);
        });
    }

    QTimer overflowTimer_;
    bool   autoResizeEnabled_ = false;
    bool   autoResizePending_ = false;
};
