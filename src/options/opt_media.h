// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "avcall/mediadevices.h"
#include "optionstab.h"
#include <QPointer>
#include <memory>

class QComboBox;
class QCheckBox;
class QLabel;

class OptionsTabMedia : public OptionsTab {
    Q_OBJECT
public:
    explicit OptionsTabMedia(QObject *parent);
    QWidget *widget() override;
    void     applyOptions() override;
    void     restoreOptions() override;

private:
    struct Row {
        MediaDevices::Role      role;
        MediaDevices::Selection selection;
        QComboBox              *calls  = nullptr;
        QComboBox              *qt     = nullptr;
        QCheckBox              *linked = nullptr;
        bool                    dirty  = false;
    };
    Row rows_[3] { { MediaDevices::Microphone, { } }, { MediaDevices::Speakers, { } }, { MediaDevices::Camera, { } } };
    bool eventFilter(QObject *object, QEvent *event) override;
    std::shared_ptr<const void> mediaLease_;
    QPointer<QWidget> page_;
    QLabel *error_ = nullptr;
    void              refresh();
    void              populate(Row &row);
};
