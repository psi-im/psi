// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone process. No application plugins or crash filter are initialized here.
#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QHash>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <QtEndian>
#include <cstdio>
#include <sstream>

namespace {
constexpr int limit = 64 * 1024 * 1024;

QByteArray readFile(const QString &path, int maximum)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > maximum)
        return {};
    return file.read(maximum);
}

QString resolve(const QString &report, const QByteArray &packed, const QByteArray &digest)
{
    if (packed.size() < 5 || packed.size() > limit || qFromBigEndian<quint32>(packed.constData()) > 4 * limit
        || QCryptographicHash::hash(packed, QCryptographicHash::Sha256).toHex() != digest)
        return {};
    const auto data = qUncompress(packed);
    if (data.isEmpty())
        return {};
    auto rows = report.split('\n');
    const QRegularExpression frame(QStringLiteral("^(.+)\\+0x([a-f0-9]+)$"));
    QHash<QString, QList<QPair<int, quint64>>> frames;
    for (int i = 0; i < rows.size(); ++i) {
        const auto match = frame.match(rows.at(i));
        if (!match.hasMatch())
            continue;
        // Return addresses point past the call instruction.
        const auto pc = match.captured(2).toULongLong(nullptr, 16);
        const quint64 address = frames.isEmpty() || !pc ? pc : pc - 1;
        frames[match.captured(1).toLower()].append(qMakePair(i, address));
    }
    QList<QPair<int, quint64>> targets;
    int offset = 0;
    while (offset < data.size()) {
        const int end = data.indexOf('\n', offset);
        if (end < 0)
            return {};
        const char *line = data.constData() + offset;
        const int length = end - offset;
        offset = end + 1;
        if (length < 3)
            return {};
        if (*line == 'M') {
            targets = frames.value(QString::fromUtf8(line + 2, length - 2));
        } else if (!targets.isEmpty()) {
            std::istringstream stream(std::string(line + 2, length - 2));
            quint64 start, size;
            if (!(stream >> std::hex >> start >> size))
                return {};
            for (const auto &target : targets) {
                if (target.second >= start && target.second - start < size) {
                    const int pos = int(stream.tellg()) + 3;
                    if (pos >= length)
                        return {};
                    rows[target.first] += QStringLiteral("  ") + QString::fromUtf8(line + pos, length - pos);
                }
            }
        }
    }
    return rows.join('\n');
}
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() < 2)
        return 1;
    const auto report = QString::fromUtf8(readFile(args.at(1), 32768)).replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    if (!report.startsWith(QStringLiteral("Exception 0x")))
        return 1;
    const QRegularExpression metadata(QStringLiteral(
        "\\nSymbols (updates-nightly|[0-9][0-9a-zA-Z._-]{0,63}) ([0-9a-f]{64})\\n"));
    const auto match = metadata.match(report);
    const auto digest = match.captured(2).toLatin1();
    if (args.size() == 3) {
        const auto trace = resolve(report, readFile(args.at(2), limit), digest);
        if (trace.isEmpty())
            return 2;
        const auto bytes = trace.toUtf8();
        return fwrite(bytes.constData(), 1, bytes.size(), stdout) == size_t(bytes.size()) ? 0 : 3;
    }

    QDialog dialog;
    dialog.setWindowTitle(QObject::tr("Psi crash report"));
    dialog.resize(820, 480);
    auto *layout = new QVBoxLayout(&dialog);
    auto *status = new QLabel(&dialog);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *trace = new QPlainTextEdit(&dialog);
    trace->setReadOnly(true);
    trace->setLineWrapMode(QPlainTextEdit::NoWrap);
    trace->setPlainText(report);
    layout->addWidget(trace);
    auto *path = new QLabel(&dialog);
    path->setTextFormat(Qt::PlainText);
    path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    path->setText(args.at(1));
    layout->addWidget(path);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    auto *copy = buttons->addButton(QObject::tr("Copy stack trace"), QDialogButtonBox::ActionRole);
    QObject::connect(copy, &QPushButton::clicked, &dialog, [trace] { QApplication::clipboard()->setText(trace->toPlainText()); });
    status->setText(QObject::tr("Psi closed unexpectedly. The report stays on this computer."));
    if (!match.hasMatch())
        return dialog.exec();

    const auto cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    const auto cache = cacheDir + QStringLiteral("/last.sym");
    const auto display = [&](const QByteArray &bytes) {
        const auto decoded = resolve(report, bytes, digest);
        if (decoded.isEmpty())
            return false;
        trace->setPlainText(decoded);
        status->setText(QObject::tr("Symbols loaded. Modules without symbols retain their offsets. No report was uploaded."));
        return true;
    };
    if (!cacheDir.isEmpty() && display(readFile(cache, limit)))
        return dialog.exec();

    QNetworkAccessManager network;
    auto *load = buttons->addButton(QObject::tr("Open symbol map..."), QDialogButtonBox::ActionRole);
    const auto name = QStringLiteral("psi-symbols-%1.sym").arg(match.captured(2));
    QObject::connect(load, &QPushButton::clicked, &dialog, [&] {
        const auto file = QFileDialog::getOpenFileName(&dialog, QObject::tr("Open symbol map"), name, QStringLiteral("*.sym"));
        if (!file.isEmpty() && !display(readFile(file, limit)))
            status->setText(QObject::tr("Invalid or mismatched symbol map."));
    });
    if (!qEnvironmentVariableIsSet("PSI_CRASH_OFFLINE")) {
        status->setText(QObject::tr("Downloading matching symbols from GitHub. No crash data is sent."));
        const auto url = QStringLiteral("https://github.com/psi-im/psi/releases/download/%1/%2").arg(match.captured(1), name);
        QNetworkRequest request { QUrl(url) };
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        auto *reply = network.get(request);
        QTimer::singleShot(30000, reply, &QNetworkReply::abort);
        reply->setReadBufferSize(limit + 1);
        QObject::connect(reply, &QNetworkReply::readyRead, &dialog, [reply] {
            if (reply->bytesAvailable() > limit)
                reply->abort();
        });
        QObject::connect(reply, &QNetworkReply::finished, &dialog, [&, reply] {
            const auto bytes = reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray();
            if (!display(bytes)) {
                if (trace->toPlainText() == report)
                    status->setText(QObject::tr("Symbols unavailable. Copy the raw report or open the matching .sym file."));
                return;
            }
            if (!cacheDir.isEmpty() && QDir().mkpath(cacheDir)) {
                QSaveFile file(cache);
                if (file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size())
                    file.commit();
            }
        });
    }
    return dialog.exec();
}
