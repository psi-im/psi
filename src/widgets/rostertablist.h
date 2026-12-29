// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QListWidget>
#include <QMouseEvent>
#include <QSignalBlocker>
#include <QTabBar>

// A second view of the live tab bar. Tab order, selection and close policy
// remain owned by the tab widget, including changes made via shortcuts.
class RosterTabList final : public QListWidget {
    Q_OBJECT
public:
    explicit RosterTabList(QTabBar *bar, QWidget *parent) : QListWidget(parent), bar_(bar)
    {
        setObjectName(QStringLiteral("rosterTabs"));
        setAccessibleName(tr("Open chats"));
        setUniformItemSizes(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setTextElideMode(Qt::ElideRight);
        setContextMenuPolicy(Qt::CustomContextMenu);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        connect(this, &QListWidget::currentRowChanged, bar, [bar](int row) {
            if (row >= 0 && row < bar->count())
                bar->setCurrentIndex(row);
        });
        connect(bar, &QTabBar::currentChanged, this, &RosterTabList::syncSelection);
        connect(bar, &QTabBar::tabMoved, this, &RosterTabList::syncTabs);
        connect(bar, &QObject::destroyed, this, [this]() {
            bar_ = nullptr;
            hide();
        });
        hide();
    }

    void setActive(bool active)
    {
        active_ = active;
        syncTabs();
    }

    void syncTabs()
    {
        const QSignalBlocker guard(this);
        const int rows = active_ && bar_ ? bar_->count() : 0;
        while (count() > rows)
            delete takeItem(count() - 1);
        while (count() < rows)
            addItem(QString());
        for (int row = 0; row < rows; ++row)
            syncTab(row);
        setVisible(rows > 0);
        if (rows) {
            updateHeight();
            syncSelection();
        }
    }

    void syncTab(int row)
    {
        if (!bar_ || !item(row) || row >= bar_->count())
            return;
        auto *entry = item(row);
        QString label = bar_->tabData(row).toString();
        if (label.isEmpty())
            label = bar_->tabText(row);
        label.replace(QStringLiteral("&&"), QStringLiteral("&"));
        entry->setText(label);
        entry->setToolTip(QStringLiteral("<qt>%1</qt>").arg(label.toHtmlEscaped()));
        entry->setIcon(bar_->tabIcon(row));
        const auto color = bar_->tabTextColor(row);
        entry->setForeground(color.isValid() ? QBrush(color) : QBrush());
    }

signals:
    void middleClicked(int row);

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton)
            QListWidget::mousePressEvent(event);
        else
            event->accept();
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::MiddleButton) {
            const int row = indexAt(event->pos()).row();
            if (row >= 0)
                emit middleClicked(row);
            return;
        }
        QListWidget::mouseReleaseEvent(event);
    }

    void changeEvent(QEvent *event) override
    {
        QListWidget::changeEvent(event);
        if (count() && (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange))
            updateHeight();
    }

private:
    void syncSelection()
    {
        if (!active_ || !bar_ || bar_->count() != count())
            return;
        const QSignalBlocker guard(this);
        setCurrentRow(bar_->currentIndex());
        if (currentItem())
            scrollToItem(currentItem());
    }

    void updateHeight()
    {
        setMaximumHeight(count() * qMax(sizeHintForRow(0), fontMetrics().height()) + 2 * frameWidth());
    }

    QTabBar *bar_;
    bool active_ = false;
};
