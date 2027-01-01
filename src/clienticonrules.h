// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QMap>
#include <QSet>
#include <QStringList>
#include <algorithm>

namespace ClientIconRules {
struct Rule {
    QString     icon;
    QStringList required;
};
using Map = QMap<QString, QList<Rule>>;

// See docs/client-icons.md for the client_icons.txt format and worked examples.
inline Map parse(const QStringList &lines, const QSet<QString> &iconNames)
{
    Map rules;
    for (const auto &line : lines) {
        const auto text = line.trimmed();
        const auto icon = text.section(QLatin1Char(' '), 0, 0);
        if (icon.isEmpty() || !iconNames.contains(icon))
            continue;
        const auto alternatives = text.mid(icon.size()).split(QLatin1Char(','), Qt::SkipEmptyParts);
        for (const auto &alternative : alternatives) {
            const auto parts = alternative.trimmed().split(QLatin1Char('#'));
            if (!parts.first().isEmpty())
                rules[parts.first()].append(Rule { icon, parts.mid(1) });
        }
    }
    for (auto &list : rules) {
        std::stable_sort(list.begin(), list.end(),
                         [](const Rule &a, const Rule &b) { return a.required.size() > b.required.size(); });
    }
    return rules;
}

inline QString match(const Map &rules, const QString &name)
{
    if (name.isEmpty())
        return {};

    // A lexicographic neighbour can hide a shorter prefix (e.g. psi-im vs psi.org).
    auto it = rules.upperBound(name);
    while (it != rules.cbegin()) {
        --it;
        if (!it.key().startsWith(name.front()))
            break;
        if (!name.startsWith(it.key()))
            continue;

        for (const auto &rule : it.value()) {
            if (std::all_of(rule.required.cbegin(), rule.required.cend(),
                            [&](const QString &part) { return name.indexOf(part, it.key().size()) >= 0; }))
                return rule.icon;
        }
    }
    return {};
}
} // namespace ClientIconRules
