#include "fileidentity.h"
#include "filesourceselector.h"
#include "mediachunkcache.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <thread>

namespace {
QByteArray pattern(quint64 offset, quint64 size)
{
    QByteArray out(int(size), '\0');
    for (int i = 0; i < out.size(); ++i)
        out[i] = char((offset + quint64(i)) % 251);
    return out;
}
using Completion = MediaChunkCache::Completion;
struct Pending {
    quint64    offset, length;
    Completion done;
};
}

class ChunkCacheTest : public QObject {
    Q_OBJECT
private slots:
    void persistedChecksumAliasesUseOnePayload_data()
    {
        QTest::addColumn<bool>("complete");
        QTest::addColumn<bool>("legacyScope");
        QTest::newRow("complete") << true << false;
        QTest::newRow("partial") << false << false;
        QTest::newRow("legacy-complete") << true << true;
        QTest::newRow("legacy-partial") << false << true;
    }
    void persistedChecksumAliasesUseOnePayload()
    {
        QFETCH(bool, complete);
        QFETCH(bool, legacyScope);
        QTemporaryDir           directory;
        const auto              bytes = pattern(0, 64);
        const MediaFileChecksum primary { 0, 64, "sha-256",
                                          QCryptographicHash::hash(bytes, QCryptographicHash::Sha256) };
        const MediaFileChecksum alias { 0, 64, "sha-512", QCryptographicHash::hash(bytes, QCryptographicHash::Sha512) };
        const auto              primarySource
            = FileIdentity::source("account", "sha-256+" + QString::fromLatin1(primary.digest.toHex()));
        const auto aliasSource
            = FileIdentity::source("account", "sha-512+" + QString::fromLatin1(alias.digest.toHex()));
        const auto metadata = legacyScope ? QVariantMap() : QVariantMap { { "account", "account" } };
        {
            MediaChunkCache original(directory.path(), nullptr, 16);
            original.configure(primarySource, 64, { primary, alias }, metadata);
            int finished = 0;
            original.storeBytes(primarySource, 64, 0, complete ? bytes : bytes.left(16),
                                [&](QByteArray, MediaChunkError error) {
                                    QVERIFY(error.isEmpty());
                                    ++finished;
                                });
            QTRY_COMPARE(finished, 1);
            original.checkpoint([&](QByteArray, MediaChunkError error) {
                QVERIFY(error.isEmpty());
                ++finished;
            });
            QTRY_COMPARE(finished, 2);
        }
        MediaChunkCache restored(directory.path(), nullptr, 16);
        const auto      source = restored.resolveSource(aliasSource, "account", 64, { alias });
        QCOMPARE(source, primarySource);
        const auto other
            = FileIdentity::source("other-account", "sha-512+" + QString::fromLatin1(alias.digest.toHex()));
        QCOMPARE(restored.resolveSource(other, "other-account", 64, { alias }), other);
        QCOMPARE(restored.resolveSource(aliasSource, "account", 63, { alias }), aliasSource);
        auto unknown      = primary;
        unknown.algorithm = "other";
        QCOMPARE(restored.resolveSource(aliasSource, "account", 64, { alias, unknown }), aliasSource);
        // Complete images can be opened immediately, before the worker's
        // restored snapshots arrive on the GUI thread.
        const auto local = restored.localFile(source, 64);
        QCOMPARE(!local.isEmpty(), complete);
        if (complete) {
            QFile file(local);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), bytes);
        }
        restored.configure(source, 64, { alias }, { { "account", "account" } });
        QTRY_VERIFY(!restored.fileState(source, 64).path.isEmpty());
        int             fetched = 0, finished = 0;
        QByteArray      read;
        MediaChunkError failure;
        QVERIFY(restored.read(
            source, 64, 8, 8, "account",
            [&](quint64, quint64, Completion done) -> MediaChunkCache::Abort {
                ++fetched;
                done({}, QStringLiteral("Network must not be used"));
                return {};
            },
            [&](QByteArray data, MediaChunkError error) {
                read    = data;
                failure = error;
                ++finished;
            }));
        QTRY_COMPARE(finished, 1);
        QVERIFY2(failure.isEmpty(), qPrintable(failure.message()));
        QCOMPARE(read, bytes.mid(8, 8));
        QCOMPARE(fetched, 0);
        QCOMPARE(QDir(directory.path()).entryList({ "*.data" }, QDir::Files).size(), 1);
        if (complete) {
            QFile file(local);
            QVERIFY(file.open(QIODevice::Append));
            QCOMPARE(file.write("changed"), qint64(7));
            file.close();
            QVERIFY(restored.localFile(source, 64).isEmpty());
        }
    }

    void completePathRejectsNewUnverifiedClaimImmediately()
    {
        QTemporaryDir           directory;
        const auto              bytes = pattern(0, 64);
        const MediaFileChecksum primary { 0, 64, "sha-256",
                                          QCryptographicHash::hash(bytes, QCryptographicHash::Sha256) };
        const auto source = FileIdentity::source("account", "sha-256+" + QString::fromLatin1(primary.digest.toHex()));
        {
            MediaChunkCache original(directory.path(), nullptr, 16);
            original.configure(source, 64, { primary }, { { "account", "account" } });
            int finished = 0;
            original.storeBytes(source, 64, 0, bytes, [&](QByteArray, MediaChunkError error) {
                QVERIFY(error.isEmpty());
                ++finished;
            });
            QTRY_COMPARE(finished, 1);
        }
        MediaChunkCache restored(directory.path(), nullptr, 16);
        QVERIFY(!restored.localFile(source, 64).isEmpty());
        const MediaFileChecksum unverified { 0, 64, "sha-512",
                                             QCryptographicHash::hash("different", QCryptographicHash::Sha512) };
        restored.configure(source, 64, { primary, unverified }, { { "account", "account" } });
        // This must fail synchronously, before either the restored snapshot or
        // the worker's verification result has reached the GUI thread.
        QVERIFY(restored.localFile(source, 64).isEmpty());
    }

    void memoryHitsDoNotWaitForNetworkCapacity()
    {
        QTemporaryDir     directory;
        MediaChunkCache   cache(directory.path(), nullptr, 8);
        int               delivered = 0, hotFetches = 0, cancelled = 0;
        QList<Completion> held;
        auto              hotFetch = [&](quint64 offset, quint64 length, Completion done) -> MediaChunkCache::Abort {
            ++hotFetches;
            done(pattern(offset, length), {});
            return {};
        };
        auto hotDone = [&](QByteArray bytes, MediaChunkError error) {
            QVERIFY(error.isEmpty());
            QCOMPARE(bytes, pattern(0, 8));
            ++delivered;
        };
        QVERIFY(cache.read("hot", 8, 0, 8, "lane", hotFetch, hotDone));
        QTRY_COMPARE(delivered, 1);
        for (int i = 0; i < MediaChunkCache::MaxActiveFetches; ++i) {
            QVERIFY(cache.read(
                QStringLiteral("slow-%1").arg(i), 8, 0, 8, "lane",
                [&](quint64, quint64, Completion done) -> MediaChunkCache::Abort {
                    held.append(std::move(done));
                    return {};
                },
                [&](QByteArray, MediaChunkError) { ++cancelled; }));
        }
        QTRY_COMPARE(held.size(), MediaChunkCache::MaxActiveFetches);
        QVERIFY(cache.read("hot", 8, 0, 8, "lane", hotFetch, hotDone));
        QCOMPARE(delivered, 1);
        QTRY_COMPARE(delivered, 2);
        QCOMPARE(hotFetches, 1);
        QCOMPARE(cancelled, 0);
        cache.shutdown();
        QCOMPARE(cancelled, MediaChunkCache::MaxActiveFetches);
        held.clear();
    }
    void sourcePriorityUsesUriSchemesAndPreservesSenderOrder()
    {
        const QStringList sources {
            "cid:sha1+hash@example.org", "httpx://invalid.example.org/file", "xmpp:alice@example.org/desktop?jingle-ft",
            "ftp://example.org/file",    "HTTPS://example.org/first",        "https://example.org/second",
            "https-impostor:file"
        };
        auto        ordered = FileSourceSelector::prioritized(sources);
        QStringList consumed;
        while (!ordered.isEmpty())
            consumed.append(ordered.takeLast());
        QCOMPARE(consumed, QStringList({ sources.at(4), sources.at(5), sources.at(2), sources.at(3), sources.at(0) }));
        QVERIFY(FileSourceSelector::prioritized({ "https-impostor:file" }).isEmpty());
    }

    void privateJingleCannotFallBackToPlaintext()
    {
        const QString uri = "xmpp:alice@example.org/pc?jingle;id=psi-omemo-0123456789abcdef0123456789abcdef";
        const auto selected = FileSourceSelector::prioritized(
            { "https://example.org/plain", uri, "xmpp:alice@example.org/pc?jingle-ft" });
        QCOMPARE(selected, QStringList { uri });
    }

    void threeSourcesWriteOneSharedPayload()
    {
        QTemporaryDir      directory;
        MediaChunkCache    cache(directory.path(), nullptr, 128);
        FileSourceSelector selector;
        const QStringList  sources { "first", "second", "third" };
        QStringList        chosen;
        QList<Completion>  pending;
        const auto         data = pattern(0, 384);
        cache.configure("file", 384,
                        { { 0, 384, "sha-256", QCryptographicHash::hash(data, QCryptographicHash::Sha256) } });
        auto fetch = [&](quint64 offset, quint64 length, Completion done) -> MediaChunkCache::Abort {
            const auto source = selector.acquire(sources);
            chosen.append(source);
            pending.append([=, &selector](QByteArray, MediaChunkError) {
                selector.release(source, length, 10, true, false);
                done(pattern(offset, length), {});
            });
            return {};
        };
        int completed = 0;
        for (quint64 offset : { 0, 128, 256 })
            cache.read("file", 384, offset, 1, "account", fetch, [&](QByteArray, MediaChunkError error) {
                QVERIFY(error.isEmpty());
                ++completed;
            });
        QTRY_COMPARE(pending.size(), 3);
        QCOMPARE(chosen, sources); // All three start before any source finishes.
        QCOMPARE(completed, 0);
        for (const auto &done : pending)
            done({}, {});
        QTRY_COMPARE(completed, 3);
        const auto state = cache.fileState("file", 384);
        QVERIFY(state.complete);
        QVERIFY(cache.isCompleteFile(state.path));
        QCOMPARE(QDir(directory.path()).entryList({ "*.data" }, QDir::Files).size(), 1);
        QFile payload(state.path);
        QVERIFY(payload.open(QIODevice::ReadOnly));
        QCOMPARE(payload.readAll(), data);
    }
    void failedRangeResumesOnlyMissingBytes()
    {
        QTemporaryDir   directory;
        MediaChunkCache cache(directory.path(), nullptr, 128);
        const auto      all = pattern(0, 256);
        cache.configure(
            "file", 256,
            { { 64, 128, "sha-256", QCryptographicHash::hash(all.mid(64, 128), QCryptographicHash::Sha256) } });
        QList<QPair<quint64, quint64>> requested;
        bool                           corrupted = false;
        auto fetch = [&](quint64 offset, quint64 length, Completion done) -> MediaChunkCache::Abort {
            requested.append({ offset, length });
            auto bytes = pattern(offset, length);
            if (!corrupted && offset == 128) {
                bytes[0]  = 'x';
                corrupted = true;
            }
            done(bytes, {});
            return {};
        };
        int  completed = 0;
        auto good      = [&](QByteArray bytes, MediaChunkError error) {
            QVERIFY(error.isEmpty());
            QVERIFY(!bytes.isEmpty());
            ++completed;
        };
        auto bad = [&](QByteArray bytes, MediaChunkError error) {
            QVERIFY(bytes.isEmpty());
            QCOMPARE(error.code(), MediaChunkError::IntegrityError);
            ++completed;
        };
        cache.read("file", 256, 0, 5, "account", fetch, good);
        QTRY_COMPARE(completed, 1);
        cache.read("file", 256, 128, 5, "account", fetch, bad);
        QTRY_COMPARE(completed, 2);
        cache.read("file", 256, 0, 5, "account", fetch, bad);
        QTRY_COMPARE(completed, 3);
        QCOMPARE(requested.size(), 2); // No automatic retry, including previously buffered data.
        cache.resume("file", 256);
        // An explicit fill repairs the missing part of the checksum span.
        // Reading the intact prefix alone must not cause that download.
        cache.ensure("file", 256, 0, 128, "account", fetch, [&](QByteArray bytes, MediaChunkError error) {
            QVERIFY(error.isEmpty());
            QVERIFY(bytes.isEmpty());
            ++completed;
        });
        QTRY_COMPARE(completed, 4);
        cache.read("file", 256, 128, 5, "account", fetch, good);
        QTRY_COMPARE(completed, 5);
        QCOMPARE(requested, (QList<QPair<quint64, quint64>> { { 0, 128 }, { 128, 128 }, { 64, 64 }, { 128, 64 } }));
        const auto state = cache.fileState("file", 256);
        QVERIFY(state.complete);
        QFile file(state.path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), all);
    }

    void availabilityTracksVerifiedChunksAndEviction()
    {
        QTemporaryDir dir(QDir::currentPath() + "/chunks-XXXXXX");
        const quint64 chunk = 4 * 1024 * 1024;
        // One resource stays in one payload file, even as RAM chunks turn over.
        MediaChunkCache cache(dir.path(), nullptr, chunk, 0);
        QSignalSpy      changed(&cache, &MediaChunkCache::rangesChanged);
        auto            fetch = [](quint64, quint64 size, Completion done) -> MediaChunkCache::Abort {
            done(QByteArray(int(size), 'a'), {});
            return {};
        };
        const quint64 size = chunk * 8;
        for (const auto index : { 0, 2, 3, 4, 5 }) {
            bool done = false;
            cache.read("source", size, quint64(index) * chunk, 1, "lane", fetch,
                       [&](QByteArray bytes, MediaChunkError error) {
                           QVERIFY(error.isEmpty());
                           QCOMPARE(bytes.size(), 1);
                           done = true;
                       });
            QTRY_VERIFY(done);
        }
        QCOMPARE(cache.cachedRanges("source", size),
                 (MediaChunkCache::Ranges { { 0, chunk }, { chunk * 2, chunk * 4 } }));
        QVERIFY(cache.cachedRanges("other-account", size).isEmpty());
        QVERIFY(cache.cachedRanges("source", size + 1).isEmpty());
        QTRY_VERIFY(changed.count() > 0);
        // Failure must never paint an unavailable chunk as cached.
        bool failed = false;
        cache.read(
            "source", size, chunk * 7, 1, "lane",
            [](quint64, quint64, Completion done) -> MediaChunkCache::Abort {
                done({}, QStringLiteral("offline"));
                return {};
            },
            [&](QByteArray, MediaChunkError error) { failed = !error.isEmpty(); });
        QTRY_VERIFY(failed);
        QCOMPARE(cache.cachedRanges("source", size),
                 (MediaChunkCache::Ranges { { 0, chunk }, { chunk * 2, chunk * 4 } }));
    }
    void cancellingQueuedMemoryHitSettlesOnce()
    {
        QTemporaryDir   dir(QDir::currentPath() + "/chunks-XXXXXX");
        MediaChunkCache cache(dir.path(), nullptr, 128);
        int             delivered = 0, canceled = 0;
        auto            fetch = [](quint64 offset, quint64 size, Completion done) -> MediaChunkCache::Abort {
            done(pattern(offset, size), {});
            return {};
        };
        cache.read("source", 1000, 0, 5, "lane", fetch, [&](QByteArray, MediaChunkError error) {
            QVERIFY(error.isEmpty());
            ++delivered;
        });
        QTRY_COMPARE(delivered, 1);
        for (int i = 0; i < 1000; ++i) {
            auto ticket = cache.read("source", 1000, 0, 5, "lane", fetch, [&](QByteArray bytes, MediaChunkError error) {
                QVERIFY(bytes.isEmpty());
                QCOMPARE(error.code(), MediaChunkError::Cancelled);
                ++canceled;
            });
            QVERIFY(cache.cancel(ticket));
        }
        QTest::qWait(10);
        QCOMPARE(canceled, 1000);
        QCOMPARE(delivered, 1);
    }
    void workerCompletionAfterOwnerDestructionIsIgnored()
    {
        QTemporaryDir      dir(QDir::currentPath() + "/chunks-XXXXXX");
        auto               cache = new MediaChunkCache(dir.path(), nullptr, 128);
        Completion         complete;
        int                failures = 0;
        auto               lifetime = std::make_shared<int>(1);
        std::weak_ptr<int> weak     = lifetime;
        auto               fetch    = [&](quint64, quint64, Completion done) -> MediaChunkCache::Abort {
            complete = done;
            return [done, lifetime] { done({}, { MediaChunkError::Cancelled, QStringLiteral("aborted") }); };
        };
        cache->read("source", 1000, 0, 5, "lane", fetch, [&](QByteArray, MediaChunkError error) {
            QVERIFY(!error.isEmpty());
            ++failures;
        });
        QTRY_VERIFY(bool(complete));
        lifetime.reset();
        delete cache;
        std::thread worker([done = std::move(complete)] { done(pattern(0, 128), {}); });
        worker.join();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QTest::qWait(10);
        QCOMPARE(failures, 1);
        QVERIFY(weak.expired()); // An abort capturing completion must not form a cycle.
    }
    void admissionIsBoundedAndCancelledBeforeDiskMiss()
    {
        QTemporaryDir   dir(QDir::currentPath() + "/chunks-XXXXXX");
        MediaChunkCache cache(dir.path(), nullptr, 128);
        int             starts = 0, callbacks = 0;
        auto            fetch = [&](quint64, quint64, Completion) -> MediaChunkCache::Abort {
            ++starts;
            return {};
        };
        QList<quint64> tickets;
        for (int i = 0; i < MediaChunkCache::MaxRequests; ++i) {
            auto ticket = cache.read("source", 1000, 0, 5, "lane", fetch, [&](QByteArray, MediaChunkError error) {
                QCOMPARE(error.code(), MediaChunkError::Cancelled);
                ++callbacks;
            });
            QVERIFY(ticket);
            tickets.append(ticket);
        }
        for (int i = 0; i < 10000; ++i)
            QCOMPARE(cache.read("source", 1000, 0, 5, "lane", fetch,
                                [](QByteArray, MediaChunkError) { QFAIL("Rejected request retained a callback"); }),
                     quint64(0));
        for (auto ticket : tickets)
            QVERIFY(cache.cancel(ticket));
        QCOMPARE(callbacks, MediaChunkCache::MaxRequests);
        QTest::qWait(20);
        QCOMPARE(starts, 0);
    }

    void unavailableDiskDoesNotAdvertiseDownloadedRanges()
    {
        QTemporaryDir dir(QDir::currentPath() + "/chunks-XXXXXX");
        QFile         blocker(dir.filePath("not-a-directory"));
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        blocker.close();
        MediaChunkCache cache(blocker.fileName(), nullptr, 128);
        int             starts = 0, delivered = 0;
        auto            fetch = [&](quint64 offset, quint64 size, Completion done) -> MediaChunkCache::Abort {
            ++starts;
            done(pattern(offset, size), {});
            return {};
        };
        for (int i = 1; i <= 2; ++i) {
            cache.ensure("source", 1000, 1, 5, "lane", fetch, [&](QByteArray bytes, MediaChunkError error) {
                QVERIFY(!error.isEmpty());
                QVERIFY(bytes.isEmpty());
                ++delivered;
            });
            QTRY_COMPARE(delivered, i);
        }
        QCOMPARE(starts, 1); // RAM reuse cannot turn an explicit fill into durable success.
        QCOMPARE(cache.diskBytes(), quint64(0));
        QVERIFY(cache.cachedRanges("source", 1000).isEmpty());
    }

    void sharedReadsAndIndependentCancellation()
    {
        QTemporaryDir dir(QDir::currentPath() + "/chunks-XXXXXX");
        int           starts = 0, aborts = 0, deliveries = 0, canceled = 0;
        Pending       pending;
        auto          fetch = [&](quint64 offset, quint64 length, Completion done) {
            ++starts;
            pending = { offset, length, std::move(done) };
            return [&] { ++aborts; };
        };
        MediaChunkCache cache(dir.path(), nullptr, 128);
        const auto      a
            = cache.read("account:A:hash", 1000, 3, 7, "A", fetch, [&](QByteArray bytes, MediaChunkError error) {
                  QVERIFY(bytes.isEmpty());
                  QVERIFY(!error.isEmpty());
                  ++canceled;
              });
        cache.read("account:A:hash", 1000, 50, 12, "A", fetch, [&](QByteArray bytes, MediaChunkError error) {
            QVERIFY(error.isEmpty());
            QCOMPARE(bytes, pattern(50, 12));
            ++deliveries;
        });
        QTRY_COMPARE(starts, 1);
        QVERIFY(cache.cancel(a));
        QCOMPARE(canceled, 1);
        QCOMPARE(aborts, 0);
        pending.done(pattern(pending.offset, pending.length), {});
        QTRY_COMPARE(deliveries, 1);
        cache.read("account:A:hash", 1000, 1, 5, "A", fetch, [&](QByteArray bytes, MediaChunkError error) {
            QVERIFY(error.isEmpty());
            QCOMPARE(bytes, pattern(1, 5));
            ++deliveries;
        });
        QCOMPARE(deliveries, 1); // Hits must not reenter the caller synchronously.
        QTRY_COMPARE(deliveries, 2);
        QCOMPARE(starts, 1);
    }

    void persistenceIdentityAndCorruption()
    {
        QTemporaryDir dir(QDir::currentPath() + "/chunks-XXXXXX");
        int           starts = 0, delivered = 0;
        auto          fetch = [&](quint64 offset, quint64 length, Completion done) -> MediaChunkCache::Abort {
            ++starts;
            done(pattern(offset, length), {});
            return {};
        };
        auto done = [&](QByteArray bytes, MediaChunkError error) {
            QVERIFY(error.isEmpty());
            QCOMPARE(bytes, pattern(7, 10));
            ++delivered;
        };
        {
            MediaChunkCache cache(dir.path(), nullptr, 128);
            cache.configure(
                "account:A:hash", 1000,
                { { 0, 128, "sha-256", QCryptographicHash::hash(pattern(0, 128), QCryptographicHash::Sha256) } });
            cache.read("account:A:hash", 1000, 7, 10, "A", fetch, done);
            QTRY_COMPARE(delivered, 1);
            QCOMPARE(starts, 1);
            QCOMPARE(cache.diskBytes(), quint64(128));
        }
        {
            MediaChunkCache cache(dir.path(), nullptr, 128);
            cache.read("account:A:hash", 1000, 7, 10, "A", fetch, done);
            QTRY_COMPARE(delivered, 2);
            QCOMPARE(starts, 1);
        }
        auto files = QDir(dir.path()).entryList({ "*.data" }, QDir::Files);
        QCOMPARE(files.size(), 1);
        QFile file(dir.filePath(files.first()));
        QVERIFY(file.open(QIODevice::ReadWrite));
        const auto raw = file.readAll();
        QCOMPARE(raw, pattern(0, 128)); // Payload has no private container header.
        QVERIFY(file.seek(75));
        QCOMPARE(file.write("bad", 3), qint64(3));
        QVERIFY(file.flush());
        QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(2), QFileDevice::FileModificationTime));
        file.close();
        {
            MediaChunkCache cache(dir.path(), nullptr, 128);
            cache.read("account:A:hash", 1000, 7, 10, "A", fetch, [&](QByteArray bytes, MediaChunkError error) {
                QVERIFY(bytes.isEmpty());
                QCOMPARE(error.code(), MediaChunkError::IntegrityError);
                ++delivered;
            });
            QTRY_COMPARE(delivered, 3);
            QCOMPARE(starts, 1); // An integrity failure cannot silently retry.
            cache.resume("account:A:hash", 1000);
            cache.read("account:A:hash", 1000, 7, 10, "A", fetch, done);
            QTRY_COMPARE(delivered, 4);
            QCOMPARE(starts, 2);
            cache.read("account:B:hash", 1000, 7, 10, "B", fetch, done);
            QTRY_COMPARE(delivered, 5);
            QCOMPARE(starts, 3);
            cache.read("account:A:hash", 1001, 7, 10, "A", fetch, done);
            QTRY_COMPARE(delivered, 6);
            QCOMPARE(starts, 4);
        }
        {
            MediaChunkCache cache(dir.path(), nullptr, 256);
            cache.read("account:A:hash", 1000, 7, 10, "A", fetch, done);
            QTRY_COMPARE(delivered, 7);
            QCOMPARE(starts, 4); // Changing network geometry does not refetch resident bytes.
        }
    }

    void quotaAndFailureRetry()
    {
        QTemporaryDir dir(QDir::currentPath() + "/chunks-XXXXXX");
        int           starts = 0, delivered = 0;
        bool          shortRead = true;
        auto          fetch     = [&](quint64 offset, quint64 length, Completion done) -> MediaChunkCache::Abort {
            ++starts;
            done(pattern(offset, shortRead ? length - 1 : length), {});
            return {};
        };
        {
            MediaChunkCache cache(dir.path(), nullptr, 128, 400);
            cache.read("source", 1024, 0, 5, "lane", fetch, [&](QByteArray bytes, MediaChunkError error) {
                QVERIFY(bytes.isEmpty());
                QVERIFY(!error.isEmpty());
                ++delivered;
            });
            QTRY_COMPARE(delivered, 1);
            QCOMPARE(cache.diskBytes(), quint64(0));
            shortRead = false;
            for (const quint64 offset : { 0, 128, 256, 0 }) {
                const auto next = delivered + 1;
                cache.read("source", 1024, offset, 5, "lane", fetch,
                           [&, offset](QByteArray bytes, MediaChunkError error) {
                               QVERIFY(error.isEmpty());
                               QCOMPARE(bytes, pattern(offset, 5));
                               ++delivered;
                           });
                QTRY_COMPARE(delivered, next);
                QVERIFY(cache.diskBytes() <= 400);
            }
            QCOMPARE(starts, 4);
            cache.read("other", 1024, 0, 5, "lane", fetch, [&](QByteArray, MediaChunkError error) {
                QVERIFY(error.isEmpty());
                ++delivered;
            });
            QTRY_COMPARE(delivered, 6);
            QVERIFY(cache.cachedRanges("source", 1024).isEmpty()); // Evict whole resources.
        }
        MediaChunkCache reopened(dir.path(), nullptr, 128, 400);
        reopened.read("source", 1024, 0, 5, "lane", fetch, [&](QByteArray bytes, MediaChunkError error) {
            QVERIFY(error.isEmpty());
            QCOMPARE(bytes, pattern(0, 5));
            ++delivered;
        });
        QTRY_COMPARE(delivered, 7);
        QCOMPARE(starts, 6); // Reopening proves that resource eviction actually happened.
    }

    void completionFromWorkerAndDuplicateCompletion()
    {
        QTemporaryDir dir(QDir::currentPath() + "/chunks-XXXXXX");
        Completion    complete;
        int           delivered = 0;
        auto          fetch     = [&](quint64, quint64, Completion done) -> MediaChunkCache::Abort {
            complete = std::move(done);
            return {};
        };
        MediaChunkCache cache(dir.path(), nullptr, 128);
        auto            done = [&](QByteArray bytes, MediaChunkError error) {
            QCOMPARE(QThread::currentThread(), qApp->thread());
            QVERIFY(error.isEmpty());
            QCOMPARE(bytes, pattern(0, 5));
            ++delivered;
        };
        cache.read("source", 1024, 0, 5, "lane", fetch, done);
        QTRY_VERIFY(bool(complete));
        std::thread worker([complete] { complete(pattern(0, 128), {}); });
        worker.join();
        QTRY_COMPARE(delivered, 1);
        complete(QByteArray(128, 'x'), {});
        cache.read("source", 1024, 0, 5, "lane", fetch, done);
        QTRY_COMPARE(delivered, 2); // A duplicate callback must not poison the cache.
    }

    void shutdownAndLateCompletion()
    {
        QTemporaryDir dir(QDir::currentPath() + "/chunks-XXXXXX");
        int           aborts = 0, failures = 0;
        Completion    pending;
        auto          fetch = [&](quint64, quint64, Completion done) {
            pending = std::move(done);
            return [&] { ++aborts; };
        };
        MediaChunkCache cache(dir.path(), nullptr, 128);
        cache.read("source", 1000, 0, 5, "lane", fetch, [&](QByteArray bytes, MediaChunkError error) {
            QVERIFY(bytes.isEmpty());
            QVERIFY(!error.isEmpty());
            ++failures;
        });
        QTRY_VERIFY(bool(pending));
        cache.shutdown();
        QCOMPARE(aborts, 1);
        QCOMPARE(failures, 1);
        pending(pattern(0, 128), {});
        QTest::qWait(10);
        QCOMPARE(failures, 1);
        QCOMPARE(cache.diskBytes(), quint64(0));
    }

    void aviIndexReplayUsesThreeChunkFetches()
    {
        QTemporaryDir dir(QDir::currentPath() + "/chunks-XXXXXX");
        int           starts = 0, delivered = 0;
        auto          fetch = [&](quint64 offset, quint64 length, Completion done) -> MediaChunkCache::Abort {
            ++starts;
            done(pattern(offset, length), {});
            return {};
        };
        MediaChunkCache cache(dir.path());
        // Offsets from the reported mpv/AVI index traversal, including the jump
        // between tiny superindex entries and 64 KiB subindexes near EOF.
        const QList<quint64> offsets
            = { 0ULL,    2339063896ULL, 260ULL,  2339129464ULL, 276ULL,  2339195032ULL, 292ULL,  2339260600ULL,
                308ULL,  2339326168ULL, 324ULL,  2339391736ULL, 340ULL,  2339457304ULL, 356ULL,  2339522872ULL,
                372ULL,  2339588440ULL, 388ULL,  2339654008ULL, 404ULL,  2339719576ULL, 420ULL,  2339785144ULL,
                436ULL,  2339850712ULL, 452ULL,  2339916280ULL, 468ULL,  2339981848ULL, 484ULL,  2340047416ULL,
                500ULL,  2340112984ULL, 516ULL,  2340178552ULL, 532ULL,  2340244120ULL, 548ULL,  2340309688ULL,
                564ULL,  2340375256ULL, 580ULL,  2340387768ULL, 4502ULL, 2340453336ULL, 4518ULL, 2340518904ULL,
                4534ULL, 2340584472ULL, 4550ULL, 2340650040ULL, 4566ULL, 2340715608ULL, 4582ULL, 2340781176ULL,
                4598ULL, 2340846744ULL, 4614ULL, 2340912312ULL, 4630ULL, 2340977880ULL, 4646ULL, 2341043448ULL,
                4662ULL, 2341109016ULL, 4678ULL };
        for (const auto offset : offsets) {
            const int next = delivered + 1;
            cache.read("account:movie-sha1", 2343036928ULL, offset, 16, "account", fetch,
                       [&, offset](QByteArray bytes, MediaChunkError error) {
                           QVERIFY(error.isEmpty());
                           QCOMPARE(bytes, pattern(offset, 16));
                           ++delivered;
                       });
            QTRY_COMPARE(delivered, next);
        }
        QCOMPARE(delivered, 67);
        QCOMPARE(starts, 3);
    }
};
QTEST_GUILESS_MAIN(ChunkCacheTest)
#include "chunkcache.moc"
