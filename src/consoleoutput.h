// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QObject>
#include <memory>

// GUI-thread subscriptions share one process-wide redirect. The last
// subscription restores the streams. No output is stored on disk.
class ConsoleOutput final : public QObject {
    Q_OBJECT
public:
    static std::shared_ptr<ConsoleOutput> acquire();
    ~ConsoleOutput() override;

signals:
    void lines(const QString &text);

private:
    ConsoleOutput();
    void drain();
    struct Private;
    std::unique_ptr<Private> d;
};
