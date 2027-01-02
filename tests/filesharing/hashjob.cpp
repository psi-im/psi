/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "aesgcmurl.h"
#include "filesharingfilejob.h"
#include "iris/xmpp_file-sharing.h"
#include <QtCrypto>
#ifdef QCA_STATIC
#include <QtPlugin>
#ifdef Q_OS_WIN
Q_IMPORT_PLUGIN(qca_wincrypto)
#else
Q_IMPORT_PLUGIN(qca_ossl)
#endif
#endif

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>

class FileSharingFileJobTest final : public QObject {
    Q_OBJECT
    QCA::Initializer crypto;

private slots:
    void externalSaveVerifiesAllAnnouncedHashes()
    {
        const auto data = QByteArray("firstsecond");
        const auto primary = XMPP::Hash::from(XMPP::Hash::Sha256, data);
        const auto secondary = XMPP::Hash::from(XMPP::Hash::Sha1, data);
        for (bool valid : { true, false }) {
            FileSharingFileJob::StreamVerifier verifier;
            verifier.add({ primary, secondary });
            if (!valid)
                verifier.add({ XMPP::Hash::from(XMPP::Hash::Sha1, QByteArray("other")) });
            QVERIFY(verifier.update("first"));
            QVERIFY(verifier.update("second"));
            const auto hashes = verifier.finish();
            QCOMPARE(hashes.contains(primary), valid);
            QCOMPARE(hashes.contains(secondary), valid);
        }
    }

    void stagedForwardRejectsChangedBytes()
    {
        auto stage = std::make_shared<QTemporaryDir>();
        QFile file(stage->filePath("payload"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("other"), qint64(5));
        file.close();
        const auto hash = XMPP::Hash::from(XMPP::Hash::Sha256, QByteArray("right"));
        bool done = false;
        FileSharingFileJob::prepareCopy(file.fileName(), stage, 5, { hash }, this, [&](QString result) {
            QVERIFY(result.isEmpty());
            done = true;
        });
        QTRY_VERIFY(done);
    }

    void forwardSnapshotIsIndependentAndVerified()
    {
        QTemporaryDir dir;
        const QByteArray bytes(300000, 'x');
        QFile source(dir.filePath("original"));
        QVERIFY(source.open(QIODevice::WriteOnly));
        QCOMPARE(source.write(bytes), qint64(bytes.size()));
        source.close();
        const auto hash = XMPP::Hash::from(XMPP::Hash::Sha256, bytes);
        const auto wrong = XMPP::Hash::from(XMPP::Hash::Sha1, QByteArray("other"));
        for (int i = 0; i < 4; ++i) {
            auto stage = std::make_shared<QTemporaryDir>(dir.filePath("stage-XXXXXX"));
            QList<XMPP::Hash> expected { hash };
            if (i == 1)
                expected.append(wrong);
            if (i == 2)
                expected.clear();
            QString result;
            bool done = false;
            FileSharingFileJob::prepareCopy(source.fileName(), stage, bytes.size() + (i == 0), expected, this,
                                             [&](QString path) { result = path; done = true; });
            QTRY_VERIFY(done);
            QCOMPARE(!result.isEmpty(), i == 3);
            if (!result.isEmpty()) {
                QVERIFY(source.remove());
                QFile copy(result);
                QVERIFY(copy.open(QIODevice::ReadOnly));
                QCOMPARE(copy.readAll(), bytes);
            }
            const auto path = stage->path();
            stage.reset();
            QTRY_VERIFY(!QFileInfo::exists(path));
        }
    }

    void publicationHashesCoverAllChunks()
    {
        QBuffer source;
        QVERIFY(FileSharingFileJob::publicationHashes(source).isEmpty());
        source.setData(QByteArray(512 * 1024 + 17, 'x'));
        QVERIFY(source.open(QIODevice::ReadOnly));
        QList<qint64> progress;
        const auto hashes = FileSharingFileJob::publicationHashes(source, [&](qint64 bytes) { progress.append(bytes); });
        QCOMPARE(progress, QList<qint64>({ 256 * 1024, 512 * 1024, source.size() }));
        QCOMPARE(hashes.size(), 2);
        QVERIFY(hashes.first() == XMPP::Hash::from(XMPP::Hash::Sha256, source.data()));
        QVERIFY(hashes.last() == XMPP::Hash::from(XMPP::Hash::Sha1, source.data()));
        QVERIFY(source.atEnd());
    }

    void matroskaContentDetectionKeepsMediaKind()
    {
        using FileSharingFileJob::mediaTypeForName;
        const QString container = QStringLiteral("application/x-matroska");
        QCOMPARE(mediaTypeForName(container, "movie.MKV"), QStringLiteral("video/x-matroska"));
        QCOMPARE(mediaTypeForName(container, "music.mka"), QStringLiteral("audio/x-matroska"));
        QCOMPARE(mediaTypeForName(container, "unknown.bin"), container);
        QCOMPARE(mediaTypeForName("text/plain", "movie.mkv"), QStringLiteral("text/plain"));
    }

    void publicationRunsAsynchronouslyAndPreservesSource()
    {
        QTemporaryDir dir;
        QFile file(dir.filePath("movie.mkv"));
        const QByteArray data(512 * 1024 + 17, 'x');
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(data), qint64(data.size()));
        file.close();
        QObject receiver;
        bool done = false;
        FileSharingFileJob::hashPublication(QFileInfo(file), &receiver, [&](const QList<XMPP::Hash> &hashes) {
            done = true;
            QCOMPARE(QThread::currentThread(), receiver.thread());
            QCOMPARE(hashes.size(), 2);
            QVERIFY(hashes.first() == XMPP::Hash::from(XMPP::Hash::Sha256, data));
            QVERIFY(hashes.last() == XMPP::Hash::from(XMPP::Hash::Sha1, data));
        });
        QVERIFY(!done);
        QTRY_VERIFY(done);
        QVERIFY(file.exists());
        QFileInfo snapshot(file);
        QCOMPARE(snapshot.size(), qint64(data.size()));
        QVERIFY(file.resize(1));
        done = false;
        FileSharingFileJob::hashPublication(snapshot, &receiver, [&](const QList<XMPP::Hash> &hashes) {
            done = true;
            QVERIFY(hashes.isEmpty());
        });
        QTRY_VERIFY(done);
    }

    void encryptedUrlKeepsKeyLocalAndRejectsMalformedMaterial()
    {
        const QString material = QString(24, 'a') + QString(64, 'b');
        const QUrl    url("aesgcm://files.example.org/media.png#" + material);
        const auto    parsed = AesGcmUrl::parse(url);
        QVERIFY(parsed);
        QCOMPARE(parsed->transport, QUrl("https://files.example.org/media.png"));
        QCOMPARE(parsed->iv.size(), 12);
        QCOMPARE(parsed->key.size(), 32);
        QVERIFY(!AesGcmUrl::parse(QUrl("aesgcm://files.example.org/media.png")));
        QVERIFY(!AesGcmUrl::parse(QUrl("aesgcm://files.example.org/media.png#" + material + '0')));
        QVERIFY(!AesGcmUrl::parse(QUrl("aesgcm://files.example.org/media.png#" + material.left(87) + 'z')));
        QVERIFY(!AesGcmUrl::parse(QUrl("http://files.example.org/media.png#" + material)));
    }
    void outgoingStreamingAesGcmMatchesReceiverAndNeverExposesKeyInHttpUrl()
    {
        using namespace XMPP::StatelessFileSharing;
        const QByteArray original(1024 * 1024 + 17, 'p');
        QByteArray sourceBytes = original;
        QBuffer source(&sourceBytes);
        QVERIFY(source.open(QIODevice::ReadOnly));
        EncryptingDevice encrypted(&source, Cipher::Aes256Gcm);
        QVERIFY(encrypted.open(QIODevice::ReadOnly));
        const auto wireSize = encryptedSize(Cipher::Aes256Gcm, quint64(original.size()));
        QVERIFY(wireSize);
        QByteArray wire;
        while (!encrypted.atEnd()) {
            const auto chunk = encrypted.read(64 * 1024);
            QVERIFY2(!chunk.isEmpty(), "Encrypted stream stopped before the authentication tag");
            wire.append(chunk);
        }
        QVERIFY(encrypted.finished());
        QCOMPARE(quint64(wire.size()), *wireSize);
        QCOMPARE(encrypted.key().size(), 32);
        QCOMPARE(encrypted.iv().size(), 12);

        QUrl url(QStringLiteral("https://files.example.org/opaque.bin"));
        url.setScheme(QStringLiteral("aesgcm"));
        url.setFragment(QString::fromLatin1((encrypted.iv() + encrypted.key()).toHex()));
        const auto parsed = AesGcmUrl::parse(url);
        QVERIFY(parsed);
        QCOMPARE(parsed->transport, QUrl("https://files.example.org/opaque.bin"));
        QVERIFY(parsed->transport.fragment().isEmpty());
        QCOMPARE(parsed->transport.toString().contains(QString::fromLatin1(encrypted.key().toHex())), false);

        const auto recovered = decrypt(Cipher::Aes256Gcm, wire, parsed->key, parsed->iv);
        QVERIFY(recovered);
        QCOMPARE(*recovered, original);
        wire[wire.size() / 2] = char(wire.at(wire.size() / 2) ^ 1);
        QVERIFY(!decrypt(Cipher::Aes256Gcm, wire, parsed->key, parsed->iv));
    }

    void wholeDownloadsVerifyAllClaims_data()
    {
        QTest::addColumn<bool>("valid");
        QTest::newRow("verified") << true;
        QTest::newRow("mismatch") << false;
    }
    void wholeDownloadsVerifyAllClaims()
    {
        QFETCH(bool, valid);
        QTemporaryDir    dir;
        const auto       path = dir.filePath("download");
        const QByteArray payload("verified whole HTTP payload");
        QFile            file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(payload), qint64(payload.size()));
        file.close();
        QList<XMPP::Hash> claims { XMPP::Hash::from(XMPP::Hash::Sha512, valid ? payload : QByteArray("other")) };
        QObject           owner;
        bool              done = false;
        FileSharingFileJob::verifyTemporaryFile(
            path, claims, &owner, [&](QList<XMPP::Hash> hashes, MediaChunkError error) {
                QCOMPARE(error.isEmpty(), valid);
                if (valid) {
                    QVERIFY(hashes.contains(claims.first()));
                    QVERIFY(hashes.contains(XMPP::Hash::from(XMPP::Hash::Sha256, payload)));
                } else {
                    QCOMPARE(error.code(), MediaChunkError::IntegrityError);
                    QVERIFY(hashes.isEmpty());
                }
                done = true;
            });
        QTRY_VERIFY(done);
        QTRY_VERIFY(!QFileInfo::exists(path));
    }
    void authenticatedMediaNeverPublishesTamperedPlaintext_data()
    {
        QTest::addColumn<bool>("valid");
        QTest::newRow("verified") << true;
        QTest::newRow("bad-tag") << false;
    }
    void authenticatedMediaNeverPublishesTamperedPlaintext()
    {
        QFETCH(bool, valid);
        const QByteArray payload(1024 * 1024, 'x');
        const auto       encrypted
            = XMPP::StatelessFileSharing::encrypt(XMPP::StatelessFileSharing::Cipher::Aes256Gcm, payload);
        QVERIFY(encrypted);
        auto bytes = encrypted->data;
        if (!valid)
            bytes[bytes.size() - 1] = char(bytes.at(bytes.size() - 1) ^ 1);
        QTemporaryDir dir;
        const auto    path = dir.filePath("ciphertext");
        QFile         file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), qint64(bytes.size()));
        file.close();
        QObject owner;
        bool    done = false;
        QString plainPath;
        FileSharingFileJob::decryptTemporaryFile(path, encrypted->key, encrypted->iv, &owner,
                                                 [&](QString plain, MediaChunkError error) {
                                                     QCOMPARE(error.isEmpty(), valid);
                                                     plainPath = plain;
                                                     if (valid) {
                                                         QCOMPARE(QFileInfo(plain).absolutePath(), QFileInfo(path).absolutePath());
                                                         QFile result(plain);
                                                         QVERIFY(result.open(QIODevice::ReadOnly));
                                                         QCOMPARE(result.readAll(), payload);
                                                     } else {
                                                         QVERIFY(plain.isEmpty());
                                                         QCOMPARE(error.code(), MediaChunkError::IntegrityError);
                                                     }
                                                     done = true;
                                                 });
        QTRY_VERIFY(done);
        QTRY_VERIFY(!QFileInfo::exists(path));
        if (valid)
            QTRY_VERIFY(!QFileInfo::exists(plainPath));
    }
    void hashCompletesAsynchronouslyOnTheReceivingThread()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(QStringLiteral("download.tmp"));
        const QByteArray payload("an HTTP OOB download without sender hashes");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(payload), qint64(payload.size()));
        file.close();

        QObject receiver;
        bool completed = false;
        bool onGuiThread = false;
        XMPP::Hash result;
        const QString moved = dir.filePath(QStringLiteral("in-cache"));
        FileSharingFileJob::sha256TemporaryFile(path, &receiver, [&](XMPP::Hash hash) {
            completed = true;
            onGuiThread = QThread::currentThread() == QCoreApplication::instance()->thread();
            result = hash;
            QVERIFY(QFile::rename(path, moved));
        });
        QVERIFY(!completed); // No full-file read or callback on the initiating stack.
        QTRY_VERIFY_WITH_TIMEOUT(completed, 15000);
        QVERIFY(onGuiThread);
        QVERIFY(result.isValid());
        QCOMPARE(result.type(), XMPP::Hash::Sha256);
        QCOMPARE(result.data(), QCryptographicHash::hash(payload, QCryptographicHash::Sha256));
        QVERIFY(QFileInfo::exists(moved));
    }

    void failedHashCleansUpTemporaryFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(QStringLiteral("already-removed"));
        QObject receiver;
        bool completed = false;
        FileSharingFileJob::sha256TemporaryFile(path, &receiver, [&](XMPP::Hash hash) {
            QVERIFY(!hash.isValid());
            completed = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(completed, 15000);
        QVERIFY(!QFileInfo::exists(path));
    }

    void disappearingReceiverDoesNotLeavePartialPayloadBehind()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(QStringLiteral("big-download.tmp"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray chunk(1024 * 1024, 'd');
        for (int i = 0; i < 16; ++i)
            QCOMPARE(file.write(chunk), qint64(chunk.size()));
        file.close();

        auto *receiver = new QObject;
        bool callbackRan = false;
        FileSharingFileJob::sha256TemporaryFile(path, receiver, [&](XMPP::Hash) { callbackRan = true; });
        delete receiver;
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(path), 20000);
        QVERIFY(!callbackRan);
    }

    void bigFileHashesWithoutLoadingItIntoMemory()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(QStringLiteral("large.tmp"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray chunk(1024 * 1024, char(0x5c));
        QCryptographicHash reference(QCryptographicHash::Sha256);
        for (int i = 0; i < 32; ++i) {
            QCOMPARE(file.write(chunk), qint64(chunk.size()));
            reference.addData(chunk);
        }
        file.close();

        QObject receiver;
        bool done = false;
        XMPP::Hash actual;
        FileSharingFileJob::sha256TemporaryFile(path, &receiver, [&](XMPP::Hash hash) {
            actual = hash;
            done = true;
        });
        QVERIFY(!done);
        QTRY_VERIFY_WITH_TIMEOUT(done, 30000);
        QCOMPARE(actual.data(), reference.result());
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(path), 5000);
    }
};
QTEST_GUILESS_MAIN(FileSharingFileJobTest)
#include "hashjob.moc"
