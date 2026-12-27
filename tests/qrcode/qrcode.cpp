// SPDX-License-Identifier: GPL-2.0-or-later
#include "qrcode/qrcode.h"
#include "omemoverificationuri.h"

#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

class QrCodeTest : public QObject {
    Q_OBJECT
private slots:
    void modules()
    {
        const auto image = PsiQrCode::fromText("A", 290);
        QCOMPARE(image.size(), QSize(290, 290));
        // Version 1 is 21x21. The four-module quiet zone is 40 pixels here.
        for (int y = 0; y < 290; ++y) {
            for (int x = 0; x < 290; ++x) {
                const auto pixel = image.constScanLine(y)[x];
                QVERIFY(pixel == 0 || pixel == 255);
                QCOMPARE(pixel, image.constScanLine(y / 10 * 10)[x / 10 * 10]);
                if (x < 40 || y < 40 || x >= 250 || y >= 250)
                    QCOMPARE(int(pixel), 255);
            }
        }
        QCOMPARE(int(image.constScanLine(40)[40]), 0);
        QCOMPARE(int(image.constScanLine(50)[50]), 255);
        QCOMPARE(int(image.constScanLine(60)[60]), 0);
    }

    void limits()
    {
        QVERIFY(PsiQrCode::fromText({}).isNull());
        QVERIFY(PsiQrCode::fromText("test", 28).isNull());
        QVERIFY(PsiQrCode::fromText("test", 4097).isNull());
        QVERIFY(PsiQrCode::fromBytes(QByteArray(2332, 'x')).isNull());
        QVERIFY(!PsiQrCode::fromBytes(QByteArray(2331, 'x')).isNull());
        QVERIFY(PsiQrCode::fromBytes(QByteArray("a\0b", 3)) != PsiQrCode::fromBytes("a"));
    }

    void fingerprint()
    {
        const QByteArray key(32, char(0xab));
        QCOMPARE(PsiOmemo::verificationUri("a+b@example.org", 123, key),
                 QString("xmpp:a%2Bb@example.org?omemo-sid-123=") + QString("ab").repeated(32));
        QVERIFY(PsiOmemo::verificationUri("a@example.org/phone", 123, key).isEmpty());
        QVERIFY(PsiOmemo::verificationUri("a@example.org", 0, key).isEmpty());
        QVERIFY(PsiOmemo::verificationUri("a@example.org", 123, key.left(31)).isEmpty());
    }

    void decode()
    {
        const auto decoder = QStandardPaths::findExecutable("zbarimg");
        if (decoder.isEmpty())
            QSKIP("Independent decoder is installed in Ubuntu CI");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("code.png");
        for (const auto &payload : { QString::fromUtf8("Привет, мир!"), QString("https://example.org/a?b=c"),
                                     PsiOmemo::verificationUri("alice@example.org", 42, QByteArray(32, char(0xfe))) }) {
            QVERIFY(PsiQrCode::fromText(payload, 317).save(path));
            QProcess process;
            process.start(decoder, QStringList { "--quiet", "--raw", path });
            QVERIFY(process.waitForFinished(5000));
            QCOMPARE(process.exitCode(), 0);
            QCOMPARE(process.readAllStandardOutput(), payload.toUtf8() + '\n');
        }
    }
};
QTEST_GUILESS_MAIN(QrCodeTest)
#include "qrcode.moc"
