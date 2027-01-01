// SPDX-License-Identifier: GPL-2.0-or-later
#include "diagnosticlog.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

DiagnosticLog::DiagnosticLog(const QString &path, qint64 limit) : file_(path), limit_(limit) { }

QString DiagnosticLog::accountFile(const QString &id)
{
    const auto hash = QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256);
    return QStringLiteral("xmpp-%1.log").arg(QString::fromLatin1(hash.toHex().left(16)));
}

bool DiagnosticLog::open()
{
    const QFileInfo info(file_);
    if (!QDir().mkpath(info.absolutePath()) || info.isSymLink() || (info.exists() && !info.isFile()))
        return false;
    if (!file_.open(QIODevice::WriteOnly | QIODevice::Append))
        return false;
#ifdef Q_OS_UNIX
    if (!file_.setPermissions(QFile::ReadOwner | QFile::WriteOwner)) {
        file_.close();
        return false;
    }
#endif
    return true;
}

bool DiagnosticLog::append(const QString &record)
{
    if (!file_.isOpen())
        return false;
    auto bytes = record.toUtf8();
    bytes.append('\n');
    if (bytes.size() > limit_)
        bytes = "[oversized record omitted]\n";
    if (file_.size() + bytes.size() > limit_) {
        file_.close();
        const auto path   = file_.fileName();
        const auto backup = path + QStringLiteral(".1");
        if ((QFile::exists(backup) && !QFile::remove(backup)) || !QFile::rename(path, backup) || !open())
            return false;
    }
    return file_.write(bytes) == bytes.size() && file_.flush();
}

// Persist structure only. Even IQ attributes and extension text can carry credentials.
QString DiagnosticLog::xmlSummary(const QString &xml)
{
    const auto omitted = QStringLiteral("[XML omitted, %1 characters]").arg(xml.size());
    if (xml.size() > 256 * 1024)
        return omitted;
    QXmlStreamReader reader(xml);
    reader.setNamespaceProcessing(false);
    QString          result;
    QXmlStreamWriter writer(&result);
    int              depth = 0;
    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        if (token == QXmlStreamReader::DTD)
            return omitted;
        if (token == QXmlStreamReader::StartElement) {
            if (++depth > 64)
                return omitted;
            writer.writeStartElement(reader.qualifiedName().toString());
            for (const auto &attr : reader.attributes()) {
                const auto                      key   = attr.qualifiedName().toString();
                const auto                      value = attr.value().toString();
                static const QRegularExpression type(
                    QStringLiteral("^(get|set|result|error|chat|groupchat|normal|headline|unavailable)$"));
                if (key == "type" && type.match(value).hasMatch())
                    writer.writeAttribute(key, value);
                else if (key == "xmlns"
                         && (value.startsWith("urn:xmpp:") || value.startsWith("jabber:")
                             || value.startsWith("http://jabber.org/protocol/")))
                    writer.writeAttribute(key, value);
                else
                    writer.writeAttribute(key, QStringLiteral("***"));
            }
        } else if (token == QXmlStreamReader::EndElement) {
            writer.writeEndElement();
            --depth;
        } else if (token == QXmlStreamReader::Characters && !reader.isWhitespace()) {
            writer.writeCharacters(QStringLiteral("***"));
        }
    }
    return reader.hasError() || result.isEmpty() ? omitted : result;
}

QString DiagnosticLog::applicationLine(const QString &line)
{
    static const QRegularExpression sensitive(
        QStringLiteral(R"((password|passwd|authorization|bearer |token|secret|cookie|://[^/\s]+:[^/\s]+@|<[!?/a-z]))"),
        QRegularExpression::CaseInsensitiveOption);
    return sensitive.match(line).hasMatch() ? QStringLiteral("[sensitive output omitted]") : line;
}
