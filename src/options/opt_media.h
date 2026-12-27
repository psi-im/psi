// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "avcall/mediadevices.h"
#include "optionstab.h"
#include <QPointer>

class QComboBox;
class QCheckBox;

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
    QPointer<QWidget> page_;
    void              refresh();
    void              populate(Row &row);
};
