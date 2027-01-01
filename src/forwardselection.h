// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QDateTime>
#include <QMetaType>
#include <QString>
#include <functional>

// The callback identifies a single revision in its original timeline. Never
// serialize it or look up a replacement by the (non-unique) wire ID.
struct ForwardSelection {
    QString messageId;
    QString sender;
    QString text;
    QDateTime timestamp;
    bool local = false;
    std::function<bool()> current;
    bool unstyled = false;
    QByteArray styles;
};
Q_DECLARE_METATYPE(ForwardSelection)
