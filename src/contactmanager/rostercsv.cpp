/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "rostercsv.h"

namespace RosterCsv {
namespace {
// Quoting alone does not prevent spreadsheets from evaluating a formula.
// Double a literal leading apostrophe so the escape is reversible.
bool needsPrefix(const QString &s)
{
    if (s.startsWith('\''))
        return true;
    for (auto ch : s) {
        if (!ch.isSpace())
            return QStringLiteral("=+-@").contains(ch);
    }
    return false;
}

void appendRow(QByteArray &data, const QStringList &row)
{
    bool first = true;
    for (auto field : row) {
        if (!first)
            data += ',';
        first = false;
        if (needsPrefix(field))
            field.prepend('\'');
        data += '"';
        data += field.replace(QLatin1Char('"'), QStringLiteral("\"\"")).toUtf8();
        data += '"';
    }
    data += "\r\n";
}
}

QByteArray encode(const QList<Contact> &contacts)
{
    int columns = 0;
    for (const auto &contact : contacts)
        columns = qMax(columns, int(contact.groups.size()));
    QStringList header { QStringLiteral("JID"), QStringLiteral("Name") };
    for (int i = 1; i <= columns; ++i)
        header.append(QStringLiteral("Group %1").arg(i));

    QByteArray data("\xef\xbb\xbf");
    appendRow(data, header);
    for (const auto &contact : contacts) {
        QStringList row { contact.jid, contact.name };
        row.append(contact.groups);
        while (row.size() < header.size())
            row.append(QString());
        appendRow(data, row);
    }
    return data;
}

std::optional<QList<Contact>> decode(QByteArray data)
{
    if (data.startsWith("\xef\xbb\xbf"))
        data.remove(0, 3);
    const QString text = QString::fromUtf8(data);
    if (text.toUtf8() != data || text.contains(QChar::Null))
        return std::nullopt;

    QList<Contact> contacts;
    int jid = -1, name = -1, columns = 0;
    QList<int> groups;
    QStringList row;
    QString field;
    enum class State { Start, Plain, Quoted, AfterQuote };
    State state = State::Start;
    // The extra newline flushes a final record without a line terminator.
    for (qsizetype i = 0; i <= text.size(); ++i) {
        const QChar ch = i == text.size() ? QChar('\n') : text.at(i);
        if (state == State::Quoted) {
            if (ch == '"')
                state = State::AfterQuote;
            else
                field += ch;
            continue;
        }
        if (ch == '"') {
            if (state == State::Plain)
                return std::nullopt;
            if (state == State::AfterQuote)
                field += ch;
            state = State::Quoted;
            continue;
        }
        if (ch != ',' && ch != '\r' && ch != '\n') {
            if (state == State::AfterQuote)
                return std::nullopt;
            state = State::Plain;
            field += ch;
            continue;
        }
        if (row.isEmpty() && state == State::Start && ch != ',')
            continue;
        if (field.startsWith('\'') && needsPrefix(field.mid(1)))
            field.remove(0, 1);
        row.append(field);
        field.clear();
        state = State::Start;
        if (ch == ',')
            continue;

        if (!columns) {
            columns = int(row.size());
            for (int col = 0; col < columns; ++col) {
                const auto key = row.at(col).trimmed().toLower();
                if (key == QLatin1String("jid") && jid < 0)
                    jid = col;
                else if ((key == QLatin1String("name") || key == QLatin1String("nick")) && name < 0)
                    name = col;
                else if (key == QLatin1String("group") || (key.startsWith(QLatin1String("group ")) && key.mid(6).toInt() > 0))
                    groups.append(col);
                else
                    return std::nullopt;
            }
            if (jid < 0)
                return std::nullopt;
        } else {
            if (row.size() != columns || row.at(jid).trimmed().isEmpty())
                return std::nullopt;
            Contact contact { row.at(jid).trimmed(), row.value(name), {} };
            for (int col : groups)
                if (!row.at(col).isEmpty())
                    contact.groups.append(row.at(col));
            contacts.append(contact);
        }
        row.clear();
    }
    if (state == State::Quoted || !columns)
        return std::nullopt;
    return contacts;
}
}
