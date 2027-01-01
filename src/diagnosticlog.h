// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QFile>

class DiagnosticLog {
public:
    explicit DiagnosticLog(const QString &path, qint64 limit = 5 * 1024 * 1024);
    bool           open();
    bool           append(const QString &record);
    static QString accountFile(const QString &id);
    static QString xmlSummary(const QString &xml);
    static QString applicationLine(const QString &line);

private:
    QFile        file_;
    const qint64 limit_;
};
