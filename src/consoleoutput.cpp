// SPDX-License-Identifier: GPL-2.0-or-later
#include "consoleoutput.h"

#include <QMutex>
#include <QThread>
#include <QTimer>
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

// Readers must continue draining while the GUI is blocked, including when
// the GUI itself writes more than a pipe's capacity in one call.
struct Pending {
    QMutex mutex;
    QByteArray data;
    bool truncated = false;

    void append(const char *bytes, int length)
    {
        QMutexLocker lock(&mutex);
        if (length > maxPending) {
            bytes += length - maxPending;
            length = maxPending;
            truncated = true;
        }
        if (data.size() + length > maxPending) {
            data.remove(0, data.size() + length - maxPending);
            truncated = true;
        }
        data.append(bytes, length);
    }

    void take(QString &out, const QString &prefix)
    {
        QByteArray bytes;
        bool lost;
        {
            QMutexLocker lock(&mutex);
            bytes.swap(data);
            lost = truncated;
            truncated = false;
        }
        if (lost) {
            partial.clear();
            out += prefix + ConsoleOutput::tr("Earlier output omitted") + '\n';
        }
        // Console-style writes need not end with a newline. Allow a short
        // grace period for split writes (including partial UTF-8 sequences).
        if (!bytes.isEmpty())
            idleTicks = 0;
        else if (!partial.isEmpty() && ++idleTicks >= 5)
            partial += '\n';
        partial += bytes;
        int start = 0;
        while (start < partial.size()) {
            int end = partial.indexOf('\n', start);
            if (end < 0 && partial.size() - start < maxLine)
                break;
            const bool split = end < 0 || end - start > maxLine;
            if (split)
                end = start + maxLine;
            int size = end - start;
            if (size && partial.at(end - 1) == '\r')
                --size;
            const auto line = QByteArray::fromRawData(partial.constData() + start, size);
            auto text = QString::fromUtf8(line);
            if (text.contains(QChar::ReplacementCharacter))
                text = QString::fromLocal8Bit(line);
            out += prefix + text + '\n';
            start = end + (split ? 0 : 1);
        }
        partial.remove(0, start);
    }
    QByteArray partial;
    int idleTicks = 0;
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
            qtOutput->append(line.constData(), int(line.size()));
        previous = previousHandler;
    }
    if (previous)
        previous(type, context, message);
}
#endif

struct Stream {
    Pending pending;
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
            pending.append(buffer, n);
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
    Stream out, err;
    Pending qt;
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
        qtOutput = &state.qt;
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
    if (qtOutput == &d->qt) {
        qtOutput = nullptr;
        const auto current = qInstallMessageHandler(previousHandler);
        if (current != captureQt)
            qInstallMessageHandler(current);
    }
#endif
}

void ConsoleOutput::drain()
{
    std::fflush(stdout);
    std::fflush(stderr);
    QString batch;
    d->out.pending.take(batch, QStringLiteral("[stdout] "));
    d->err.pending.take(batch, QStringLiteral("[stderr] "));
    d->qt.take(batch, QStringLiteral("[Qt] "));
    if (!batch.isEmpty()) {
        batch.chop(1);
        emit lines(batch);
    }
}
