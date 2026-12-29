/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <QAction>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QTextCursor>
#include <QTimer>
#include <functional>
#include <utility>

// Only explicit selection gestures should replace the clipboard. In particular,
// appending console records and temporary selections in PsiTextView must not.
template <typename Editor> class EditorSelectionCopy final : public QObject {
public:
    EditorSelectionCopy(Editor *editor, std::function<bool()> enabled)
        : QObject(editor), editor_(editor), enabled_(std::move(enabled))
    {
        editor->installEventFilter(this);
        editor->viewport()->installEventFilter(this);
    }

private:
    bool eventFilter(QObject *target, QEvent *event) override
    {
        if (target == editor_ && event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->matches(QKeySequence::SelectAll) && enabled_()) {
                editor_->selectAll();
                copySelection();
                return true;
            }
        }
        if (target != editor_->viewport())
            return false;
        if (event->type() == QEvent::MouseButtonRelease
            && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton && enabled_()) {
            // Let the editor finalize or collapse the selection first.
            QTimer::singleShot(0, this, [this] { copySelection(); });
        } else if (event->type() == QEvent::ContextMenu && enabled_()) {
            auto *context = static_cast<QContextMenuEvent *>(event);
            auto *menu = editor_->createStandardContextMenu(context->pos());
            if (!menu)
                return false;
            // PsiTextView may select the clicked paragraph while building the menu.
            // Hook only Qt's Select All action, after the editor's own handler.
            if (auto *action = menu->template findChild<QAction *>(QStringLiteral("select-all")))
                connect(action, &QAction::triggered, this, [this] { copySelection(); });
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->popup(context->globalPos());
            return true;
        }
        return false;
    }

    void copySelection()
    {
        if (editor_->textCursor().hasSelection() && enabled_())
            editor_->copy();
    }

    Editor               *editor_;
    std::function<bool()> enabled_;
};
