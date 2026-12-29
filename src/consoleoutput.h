// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QObject>
#include <QStringList>
#include <memory>

// GUI-thread subscriptions share one process-wide redirect. The last
// subscription restores the streams. No output is stored on disk.
class ConsoleOutput final : public QObject {
    Q_OBJECT
public:
    static std::shared_ptr<ConsoleOutput> acquire();
    ~ConsoleOutput() override;

    // Publish complete lines already observed before an XML or UI event.
    void drain();
    static QString formatXml(qint64 time, bool incoming, QString text);
    static QString formatRecord(qint64 time, const QString &source, QString text);

    static QString formatBatch(const QStringList &records, bool previousLineHasText);

signals:
    void records(const QStringList &records);

private:
    ConsoleOutput();
    struct Private;
    std::unique_ptr<Private> d;
};
