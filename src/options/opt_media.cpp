// SPDX-License-Identifier: GPL-2.0-or-later
#include "opt_media.h"
#include "avcall/mediadevicewatcher.h"
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QEvent>
#include <QHash>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QMediaDevices>
#endif

using namespace MediaDevices;

OptionsTabMedia::OptionsTabMedia(QObject *parent) :
    OptionsTab(parent, "avcall", "", tr("Multimedia"), tr("Choose devices for calls, playback and recording"),
               "psi/avcall")
{
}

QWidget *OptionsTabMedia::widget()
{
    if (page_)
        return nullptr;
    page_        = new QWidget;
    auto *layout = new QGridLayout(page_);
    auto *hint   = new QLabel(tr("Linked devices follow your selection in either column. If there is no unique match, "
                                 "the other column uses its default. Unlink to choose devices separately."),
                              page_);
    hint->setWordWrap(true);
    layout->addWidget(hint, 0, 0, 1, 4);
    layout->addWidget(new QLabel(tr("Calls (PsiMedia)")), 1, 1);
    layout->addWidget(new QLabel(tr("Qt Multimedia")), 1, 2);
    int i = 2;
    for (auto &r : rows_) {
        const auto label = r.role == Microphone ? tr("Microphone") : r.role == Speakers ? tr("Speakers") : tr("Camera");
        layout->addWidget(new QLabel(label), i, 0);
        r.calls  = new QComboBox;
        r.qt     = new QComboBox;
        r.linked = new QCheckBox(tr("Link"));
        layout->addWidget(r.calls, i, 1);
        layout->addWidget(r.qt, i, 2);
        layout->addWidget(r.linked, i++, 3);
        for (auto *box : { r.calls, r.qt }) {
            box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            box->setMinimumContentsLength(12);
            box->setAccessibleName(label + " " + (box == r.calls ? tr("Calls") : tr("Qt Multimedia")));
            connect(box, QOverload<int>::of(&QComboBox::activated), this, [this, &r, box](int) {
                auto &s                           = r.selection;
                (box == r.calls ? s.calls : s.qt) = box->currentData().toByteArray();
                if (!s.separate)
                    (box == r.calls ? s.qt : s.calls).clear();
                r.dirty = true;
                populate(r);
            });
        }
        connect(r.linked, &QCheckBox::clicked, this, [this, &r](bool linked) {
            r.selection.separate = !linked;
            if (linked && !r.selection.calls.isEmpty())
                r.selection.qt.clear();
            r.dirty = true;
            populate(r);
        });
    }
    layout->setColumnStretch(1, 1);
    layout->setColumnStretch(2, 1);
    auto *reload = new QPushButton(tr("Refresh devices"));
    layout->addWidget(reload, i, 0, 1, 4, Qt::AlignRight);
    error_ = new QLabel(page_);
    error_->setWordWrap(true);
    error_->hide();
    layout->addWidget(error_, i + 1, 0, 1, 4);
    layout->setRowStretch(i + 2, 1);
    page_->installEventFilter(this);
    connect(page_, &QObject::destroyed, this, [this] { mediaLease_.reset(); });
    connect(reload, &QPushButton::clicked, this, &OptionsTabMedia::refresh);
    auto *watcher = MediaDeviceWatcher::instance();
    connect(watcher, &MediaDeviceWatcher::capabilitiesChanged, this, &OptionsTabMedia::refresh);
    connect(watcher, &MediaDeviceWatcher::updated, this, &OptionsTabMedia::refresh);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    auto *devices = new QMediaDevices(page_);
    connect(devices, &QMediaDevices::audioInputsChanged, this, &OptionsTabMedia::refresh);
    connect(devices, &QMediaDevices::audioOutputsChanged, this, &OptionsTabMedia::refresh);
    connect(devices, &QMediaDevices::videoInputsChanged, this, &OptionsTabMedia::refresh);
#endif
    return page_;
}

bool OptionsTabMedia::eventFilter(QObject *object, QEvent *event)
{
    if (object == page_) {
        if (event->type() == QEvent::Show) {
            auto watcher = MediaDeviceWatcher::instance();
            mediaLease_ = watcher->acquire();
            error_->setText(tr("PsiMedia could not start. Check GStreamer and its plugins."));
            error_->setVisible(!mediaLease_ && watcher->backendEnabled());
            refresh();
        } else if (event->type() == QEvent::Hide) {
            mediaLease_.reset();
        }
    }
    return OptionsTab::eventFilter(object, event);
}

void OptionsTabMedia::populate(Row &r)
{
    const auto calls       = callDevices(r.role);
    const auto qt          = qtDevices(r.role);
    r.selection            = resolve(r.selection, calls, qt);
    const auto          &s = r.selection;
    const QSignalBlocker block(r.linked);
    r.linked->setChecked(!s.separate);
    auto fill = [this](QComboBox *box, const Devices &list, const QByteArray &id, bool missing) {
        const QSignalBlocker block(box);
        box->clear();
        box->addItem(missing ? tr("No match (default)") : tr("Default"), QByteArray());
        QHash<QString, int> counts, indices;
        for (const auto &dev : list)
            ++counts[dev.name];
        for (const auto &dev : list) {
            if (dev.id.isEmpty())
                continue;
            const QString name
                = counts.value(dev.name) > 1 ? tr("%1 (%2)").arg(dev.name).arg(++indices[dev.name]) : dev.name;
            box->addItem(name, dev.id);
            box->setItemData(box->count() - 1, QString::fromUtf8(dev.id), Qt::ToolTipRole);
        }
        if (!id.isEmpty() && box->findData(id) == -1)
            box->addItem(tr("Unavailable"), id);
        box->setCurrentIndex(id.isEmpty() ? 0 : box->findData(id));
        box->setToolTip(box->currentText() + "\n" + QString::fromUtf8(id));
        box->setEnabled(box->count() > 1);
    };
    fill(r.calls, calls, s.calls, !s.separate && s.calls.isEmpty() && !s.qt.isEmpty());
    fill(r.qt, qt, s.qt, !s.separate && s.qt.isEmpty() && !s.calls.isEmpty());
}

void OptionsTabMedia::refresh()
{
    if (!page_ || !page_->isVisible())
        return;
    for (auto &r : rows_) {
        if (!r.dirty)
            r.selection = preference(r.role);
        populate(r);
    }
}

void OptionsTabMedia::restoreOptions()
{
    for (auto &r : rows_)
        r.dirty = false;
    refresh();
}

void OptionsTabMedia::applyOptions()
{
    bool changed = false;
    for (auto &r : rows_) {
        if (r.dirty) {
            save(r.role, r.selection);
            r.dirty = false;
            changed = true;
        }
    }
    if (changed)
        MediaDeviceWatcher::instance()->selectDevices(QString::fromUtf8(preference(Microphone).calls),
                                                      QString::fromUtf8(preference(Speakers).calls),
                                                      QString::fromUtf8(preference(Camera).calls));
}
