// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <iris/xmpp_forwarding.h>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <limits>
#include <type_traits>

namespace MessageForward {
using Attachment = XMPP::Forwarding::Attachment;

// Stable, locale-independent projection for history and quote identity. Decimal
// strings preserve 64-bit file sizes even in Qt 5's double-backed JSON.
inline QJsonArray encodeAttachments(const QList<Attachment> &files)
{
    QJsonArray items;
    for (const auto &file : files) {
        QJsonObject item { { "name", file.name }, { "type", file.mediaType }, { "description", file.description } };
        if (file.size)
            item.insert("size", QString::number(*file.size));
        if (file.width)
            item.insert("width", QString::number(*file.width));
        if (file.height)
            item.insert("height", QString::number(*file.height));
        if (file.durationMs)
            item.insert("ms", QString::number(*file.durationMs));
        if (!file.amplitudes.isEmpty())
            item.insert("samples", QString::fromLatin1(file.amplitudes.toBase64()));
        items.append(item);
    }
    return items;
}

inline void restoreAttachments(XMPP::Message &source, const QJsonArray &items)
{
    if (items.isEmpty() || items.size() > XMPP::Forwarding::MaxAttachments)
        return;
    QList<Attachment> files;
    for (const auto &value : items) {
        const auto item = value.toObject();
        if (!item.value("name").isString() || !item.value("type").isString())
            continue;
        Attachment file;
        file.name = item.value("name").toString();
        file.mediaType = item.value("type").toString();
        file.description = item.value("description").toString();
        const auto number = [&](const char *key, auto &field) {
            const auto s = item.value(key).toString();
            if (s.isEmpty() || s.size() > 20)
                return;
            bool ok;
            const auto n = s.toULongLong(&ok);
            if (ok && n <= std::numeric_limits<typename std::decay_t<decltype(field)>::value_type>::max())
                field = n;
        };
        number("size", file.size);
        number("width", file.width);
        number("height", file.height);
        number("ms", file.durationMs);
        const auto data = item.value("samples").toString();
        if (data.size() <= 1368)
            file.amplitudes = QByteArray::fromBase64(data.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        files.append(file);
    }
    XMPP::Forwarding::setAttachments(source, files);
}

inline QString attachmentSummary(const Attachment &file)
{
    QStringList fields;
    fields << (file.name.isEmpty() ? QCoreApplication::translate("MessageForward", "File") : file.name);
    if (!file.mediaType.isEmpty())
        fields << file.mediaType;
    if (file.size)
        fields << QCoreApplication::translate("MessageForward", "%1 bytes").arg(*file.size);
    if (file.width && file.height)
        fields << QStringLiteral("%1 × %2").arg(*file.width).arg(*file.height);
    if (file.durationMs) {
        const auto seconds = *file.durationMs / 1000;
        fields << QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
    }
    if (!file.description.isEmpty() && file.description != file.name)
        fields << file.description;
    return QCoreApplication::translate("MessageForward", "%1 (download unavailable)").arg(fields.join(QStringLiteral(" · ")));
}
} // namespace MessageForward
