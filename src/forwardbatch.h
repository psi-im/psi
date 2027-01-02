// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QList>
#include <QMap>
#include <QString>

// One complete message per destination. Only public uploads made during this
// operation can be shared, and only within the same sending account.
template<typename Publication> class ForwardBatch {
public:
    void add(int account) { pending.append(account); }

    bool done() const { return index == pending.size(); }
    int destination() const { return index; }
    QMap<int, Publication> uploads() const { return copies.value(pending.at(index)); }
    int nextFile() const { return uploads().size(); }
    void published(const Publication &ref) { copies[pending.at(index)].insert(nextFile(), ref); }

    QString publicationError() const { return blocked.value(pending.at(index)); }
    void failPublication(const QString &error)
    {
        blocked.insert(pending.at(index), error);
        finish(error);
    }

    void finish(const QString &error = {})
    {
        if (error.isEmpty())
            pending[index] = -1;
        else
            failures.insert(index, error);
        advance();
    }

    const QMap<int, QString> &errors() const { return failures; }
    void retry()
    {
        blocked.clear();
        failures.clear();
        index = -1;
        advance();
    }

private:
    void advance()
    {
        do {
            ++index;
        } while (!done() && pending.at(index) < 0);
    }

    int index = 0;
    QList<int> pending;
    QMap<int, QString> blocked, failures;
    QMap<int, QMap<int, Publication>> copies;
};
