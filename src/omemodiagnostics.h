// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef OMEMODIAGNOSTICS_H
#define OMEMODIAGNOSTICS_H

#include <QDateTime>
#include <QStringList>

namespace PsiOmemo {
class Diagnostics {
public:
    static constexpr int MaxEntries = 50;
    static constexpr int MaxLength  = 2048;

    QString append(const QString &message)
    {
        const auto prefix = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss  "));
        const int limit = MaxLength - prefix.size();
        auto line = prefix + message.left(limit).simplified();
        if (message.size() > limit) {
            line.truncate(MaxLength - 1);
            line.append(QChar(0x2026));
        }
        if (entries_.size() == MaxEntries)
            entries_.removeFirst();
        entries_.append(line);
        return line;
    }

    const QStringList &entries() const { return entries_; }

private:
    QStringList entries_;
};
}

#endif
