// SPDX-License-Identifier: GPL-2.0-or-later
#include "consoleoutput.h"

#include <QDateTime>
#include <QMutex>
#include <array>
#include <deque>
#include <QThread>
#include <QTimer>
#include <QXmlStreamReader>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#ifdef Q_OS_WIN
#include <io.h>
#include <qt_windows.h>
#else
#include <poll.h>
#include <unistd.h>
#endif

namespace {
constexpr int maxPending = 256 * 1024;
constexpr int maxLine = 8192;

// Assign timestamps while holding the same lock for every source. The GUI
// drains batches, but their order is the order of observation by the readers.
struct Pending {
    enum Source { Out, Err, QtLog };
    struct Line {
        qint64 time;
        Source source;
        QByteArray bytes;
    };
    struct Fragment {
        QByteArray bytes;
        qint64 lastWrite = 0;
    };
    QMutex mutex;
    std::array<Fragment, 3> fragments;
    std::deque<Line> records;
    int total = 0;
    bool truncated = false;

    void finish(Source source, qint64 now)
    {
        auto &bytes = fragments[source].bytes;
        if (bytes.endsWith('\r'))
            bytes.chop(1);
        total += int(bytes.size());
        records.push_back({ now, source, std::move(bytes) });
        bytes.clear();
        while (total > maxPending || records.size() > 5000) {
            total -= int(records.front().bytes.size());
            records.pop_front();
            truncated = true;
        }
    }

    void append(Source source, const char *bytes, int length)
    {
        QMutexLocker lock(&mutex);
        const auto now = QDateTime::currentMSecsSinceEpoch();
        auto &fragment = fragments[source];
        fragment.lastWrite = now;
        // Qt supplies one complete diagnostic per callback. Pipe reads
        // can contain any number of unrelated stdout/stderr lines.
        for (int i = 0; i < length; ++i) {
            if (bytes[i] == '\n' && (source != QtLog || i == length - 1)) {
                finish(source, now);
            } else {
                if (fragment.bytes.size() >= maxLine)
                    finish(source, now);
                fragment.bytes.append(bytes[i]);
            }
        }
    }

    QStringList take()
    {
        std::deque<Line> batch;
        bool lost;
        {
            QMutexLocker lock(&mutex);
            const auto now = QDateTime::currentMSecsSinceEpoch();
            // A write can span several reads, or have no final newline.
            for (auto source : { Out, Err, QtLog }) {
                const auto &part = fragments[source];
                if (!part.bytes.isEmpty() && now - part.lastWrite >= 500)
                    finish(source, now);
            }
            batch.swap(records);
            total = 0;
            lost = truncated;
            truncated = false;
        }

        QStringList result;
        if (lost && !batch.empty())
            result.append(ConsoleOutput::formatRecord(batch.front().time, QStringLiteral("console"),
                                                       ConsoleOutput::tr("Earlier output omitted")));
        for (const auto &line : batch) {
            const auto source = line.source == Out ? QStringLiteral("stdout")
                : line.source == Err ? QStringLiteral("stderr") : QStringLiteral("Qt");
            auto text = QString::fromUtf8(line.bytes);
            if (text.contains(QChar::ReplacementCharacter))
                text = QString::fromLocal8Bit(line.bytes);
            result.append(ConsoleOutput::formatRecord(line.time, source, std::move(text)));
        }
        return result;
    }
};

#ifdef Q_OS_WIN
// Windowed builds normally send Qt diagnostics to the debugger instead
// of stderr. Never touch a widget on the thread which issued the message.
QMutex handlerMutex;
Pending *qtOutput = nullptr;
QtMessageHandler previousHandler = nullptr;
void captureQt(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    const auto line = qFormatLogMessage(type, context, message).toUtf8() + '\n';
    QtMessageHandler previous;
    {
        QMutexLocker lock(&handlerMutex);
        if (qtOutput)
            qtOutput->append(Pending::QtLog, line.constData(), int(line.size()));
        previous = previousHandler;
    }
    if (previous)
        previous(type, context, message);
}
#endif

struct Stream {
    Pending &pending;
    explicit Stream(Pending &queue) : pending(queue) { }
    int target = -1, saved = -1, reader = -1;
    std::unique_ptr<QThread> thread;
    std::atomic<bool> stopping { false };
    FILE *file = nullptr;
#ifdef Q_OS_WIN
    DWORD channel = 0;
    HANDLE original = nullptr;
    bool detached = false;
#endif

    bool start(FILE *stream)
    {
        file = stream;
        int ends[2];
#ifdef Q_OS_WIN
        channel = stream == stdout ? STD_OUTPUT_HANDLE : STD_ERROR_HANDLE;
        original = GetStdHandle(channel);
        detached = !original || original == INVALID_HANDLE_VALUE;
        // MSVC gives GUI applications a special -2 descriptor. Give the CRT
        // a real stream first, without opening a console window.
        if (_fileno(stream) < 0) {
            if (!std::freopen("NUL", "w", stream))
                return false;
            std::setvbuf(stream, nullptr, _IONBF, 0);
        }
        std::fflush(stream);
        target = _fileno(stream);
        saved = _dup(target);
        if (saved < 0 || _pipe(ends, 16384, _O_BINARY | _O_NOINHERIT))
            return false;
        reader = ends[0];
        const int result = _dup2(ends[1], target);
        _close(ends[1]);
        if (result < 0)
            return false;
        if (!SetStdHandle(channel, reinterpret_cast<HANDLE>(_get_osfhandle(target)))) {
            _dup2(saved, target);
            return false;
        }
#else
        std::fflush(stream);
        target = fileno(stream);
        saved = fcntl(target, F_DUPFD_CLOEXEC, 3);
        if (saved < 0 || pipe(ends))
            return false;
        reader = ends[0];
        fcntl(reader, F_SETFD, FD_CLOEXEC);
        const int result = dup2(ends[1], target);
        close(ends[1]);
        if (result < 0)
            return false;
#endif
        thread.reset(QThread::create([this] { readLoop(); }));
        thread->start();
        return true;
    }

    void readLoop()
    {
        char buffer[8192];
        for (;;) {
#ifdef Q_OS_WIN
            DWORD available = 0;
            if (!PeekNamedPipe(reinterpret_cast<HANDLE>(_get_osfhandle(reader)), nullptr, 0, nullptr, &available, nullptr))
                break;
            if (!available) {
                if (stopping)
                    break;
                QThread::msleep(15);
                continue;
            }
            int n = _read(reader, buffer, qMin<DWORD>(available, sizeof buffer));
#else
            pollfd fd { reader, POLLIN, 0 };
            const int result = poll(&fd, 1, 50);
            if (result < 0 && errno == EINTR)
                continue;
            if (result < 0 || (!result && stopping))
                break;
            if (!result)
                continue;
            int n = int(read(reader, buffer, sizeof buffer));
            if (n < 0 && errno == EINTR)
                continue;
#endif
            if (n <= 0)
                break;
            pending.append(file == stdout ? Pending::Out : Pending::Err, buffer, n);
            // Tee the raw bytes to the original terminal or redirected file.
            int offset = 0;
            while (offset < n) {
#ifdef Q_OS_WIN
                DWORD count = 0;
                if (detached || !WriteFile(reinterpret_cast<HANDLE>(_get_osfhandle(saved)), buffer + offset,
                                           DWORD(n - offset), &count, nullptr) || !count)
                    break;
#else
                const auto count = write(saved, buffer + offset, n - offset);
                if (count < 0 && errno == EINTR)
                    continue;
                if (count <= 0)
                    break;
#endif
                offset += int(count);
            }
        }
    }

    ~Stream()
    {
        if (thread) {
            std::fflush(file);
#ifdef Q_OS_WIN
            _dup2(saved, target);
            SetStdHandle(channel, detached ? original : reinterpret_cast<HANDLE>(_get_osfhandle(target)));
#else
            while (dup2(saved, target) < 0 && errno == EINTR) { }
#endif
            stopping = true;
            thread->wait();
        }
#ifdef Q_OS_WIN
        if (reader >= 0)
            _close(reader);
        if (saved >= 0)
            _close(saved);
#else
        if (reader >= 0)
            close(reader);
        if (saved >= 0)
            close(saved);
#endif
    }
};
} // namespace

struct ConsoleOutput::Private {
    Pending pending;
    Stream out { pending }, err { pending };
    QTimer timer;
};

ConsoleOutput::ConsoleOutput() : d(new Private) { }

std::shared_ptr<ConsoleOutput> ConsoleOutput::acquire()
{
    static std::weak_ptr<ConsoleOutput> session;
    if (auto live = session.lock())
        return live;
    auto capture = std::shared_ptr<ConsoleOutput>(new ConsoleOutput);
    auto &state = *capture->d;
    if (!state.out.start(stdout) || !state.err.start(stderr))
        return {};
#ifdef Q_OS_WIN
    if (!qEnvironmentVariableIntValue("QT_FORCE_STDERR_LOGGING") && !GetConsoleWindow()) {
        QMutexLocker lock(&handlerMutex);
        qtOutput = &state.pending;
        previousHandler = qInstallMessageHandler(captureQt);
    }
#endif
    connect(&state.timer, &QTimer::timeout, capture.get(), &ConsoleOutput::drain);
    state.timer.start(100);
    session = capture;
    return capture;
}

ConsoleOutput::~ConsoleOutput()
{
#ifdef Q_OS_WIN
    QMutexLocker lock(&handlerMutex);
    if (qtOutput == &d->pending) {
        qtOutput = nullptr;
        const auto current = qInstallMessageHandler(previousHandler);
        if (current != captureQt)
            qInstallMessageHandler(current);
    }
#endif
}

namespace {
QString timestamp(qint64 time)
{
    return QDateTime::fromMSecsSinceEpoch(time).toString(QStringLiteral("[yyyy-MM-dd HH:mm:ss.zzz] "));
}

void normalizeLines(QString &text)
{
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace('\r', '\n');
    if (text.endsWith('\n'))
        text.chop(1);
}

// Iris saves elements with zero indentation. Use token boundaries to add
// whitespace between tags without reserializing attributes or text.
QString indentXml(const QString &text)
{
    QXmlStreamReader reader(text);
    reader.setNamespaceProcessing(false); // Prefixes may be declared on the stream.
    QString result;
    int depth = 0;
    int copied = 0;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isDTD())
            return text;
        if (reader.isStartElement())
            ++depth;
        else if (reader.isEndElement())
            --depth;
        else
            continue;

        const int end = int(reader.characterOffset());
        if (end < 2 || end >= text.size() || text.at(end - 1) != '>')
            continue;
        // An empty element produces two events at the same offset.
        if (reader.isStartElement() && text.at(end - 2) == '/')
            continue;
        const int next = end + (text.at(end) == '\n' ? 1 : 0);
        if (next + 1 >= text.size() || text.at(next) != '<')
            continue; // Already indented, or character data.
        const bool closing = text.at(next + 1) == '/';
        if (closing && reader.isStartElement())
            continue;
        result += QStringView(text).mid(copied, end - copied);
        result += '\n';
        result += QString(2 * qBound(0, depth - int(closing), 64), ' ');
        copied = next;
    }
    if (reader.hasError() || !copied)
        return text;
    result += QStringView(text).mid(copied);
    return result;
}
}

QString ConsoleOutput::formatXml(qint64 time, bool incoming, QString text)
{
    normalizeLines(text);
    text = indentXml(text);
    const auto indent = QStringLiteral("\n  ");
    return timestamp(time) + (incoming ? QStringLiteral("XML IN") : QStringLiteral("XML OUT"))
        + indent + text.replace('\n', indent);
}

QString ConsoleOutput::formatRecord(qint64 time, const QString &source, QString text)
{
    const auto prefix = timestamp(time) + '[' + source + QStringLiteral("] ");
    normalizeLines(text);
    return prefix + text.replace('\n', '\n' + prefix);
}

// appendPlainText already starts a new block between batches. Leave one
// empty block after each multiline record and reuse it before the next.
QString ConsoleOutput::formatBatch(const QStringList &records, bool previousLineHasText)
{
    QString result;
    for (const auto &record : records) {
        const bool multiline = record.contains('\n');
        if (!result.isEmpty())
            result += '\n';
        if (multiline && previousLineHasText)
            result += '\n';
        result += record;
        if (multiline)
            result += '\n';
        previousLineHasText = !multiline;
    }
    return result;
}

void ConsoleOutput::drain()
{
    std::fflush(stdout);
    std::fflush(stderr);
    const auto batch = d->pending.take();
    if (!batch.isEmpty())
        emit records(batch);
}
