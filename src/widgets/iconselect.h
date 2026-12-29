/*
 * iconselect.h - class that allows user to select an PsiIcon from an Iconset
 * Copyright (C) 2003  Michail Pishchagin
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#ifndef ICONSELECT_H
#define ICONSELECT_H

#include <QMenu>

#include <functional>
#include <memory>

class Iconset;
class PsiIcon;
class QTextEdit;

class IconSelectPopup : public QMenu {
    Q_OBJECT

public:
    IconSelectPopup(QWidget *parent = nullptr);
    ~IconSelectPopup();

    void           setIconset(const Iconset &);
    const Iconset &iconset() const;
    void           setEmojiSortingEnabled(bool enabled);
    void restoreRanking(const QByteArray &data, const QStringList &legacyRecent);
    QByteArray rankingData() const;
    QStringList rankedReactions(int limit = 10) const;
    QPixmap reactionPixmap(const QString &emoji, const QSize &size) const;
    void recordUse(const QString &text);
    void popupForKeyboard(QTextEdit *editor);
    // An explicit one-shot destination; never emit composer selection signals
    // for a reaction, even if its originating chat has been destroyed.
    void popupForReaction(const QPoint &where, QObject *context, std::function<void(const QString &)> selected);

    // reimplemented
    void mousePressEvent(QMouseEvent *e) override;
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;
signals:
    void iconSelected(const PsiIcon *);
    void emoticonSelected(QString text, QString iconName);
    void textSelected(QString);
    void rankingChanged();

private:
    class Private;
    Private *d;
};

#endif // ICONSELECT_H
