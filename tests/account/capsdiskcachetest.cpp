// SPDX-License-Identifier: GPL-2.0-or-later
#include "psicapsregsitry.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest/QtTest>

class CapsDiskCacheTest : public QObject {
    Q_OBJECT

private:
    static QString registerCaps(PsiCapsRegistry &registry, const QString &name)
    {
        XMPP::DiscoItem item;
        item.setNode(QStringLiteral("urn:psi:test:") + name);
        item.setFeatures(XMPP::Features(QStringList { QStringLiteral("urn:psi:feature:") + name }));
        const XMPP::CapsSpec spec(item);
        registry.registerCaps(spec, item);
        return spec.flatten();
    }

    static QByteArray contents(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

private slots:
    void batchesDiscoveriesAndFlushesOnDestruction()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("caps.xml"));
        QString first, second, third;
        {
            PsiCapsRegistry registry(path);
            first  = registerCaps(registry, QStringLiteral("first"));
            second = registerCaps(registry, QStringLiteral("second"));
            QVERIFY(!QFile::exists(path));

            // The first scheduled batch contains both discoveries.
            QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(path), 8000);
            const auto batch = contents(path);
            QVERIFY(batch.contains(first.toUtf8()));
            QVERIFY(batch.contains(second.toUtf8()));

            third = registerCaps(registry, QStringLiteral("third"));
            QCOMPARE(contents(path), batch);
        }
        const auto final = contents(path);
        QVERIFY(final.contains(first.toUtf8()));
        QVERIFY(final.contains(second.toUtf8()));
        QVERIFY(final.contains(third.toUtf8()));
        {
            PsiCapsRegistry registry(path);
            registry.load();
            QVERIFY(registry.isRegistered(first));
            QVERIFY(registry.isRegistered(second));
            QVERIFY(registry.isRegistered(third));
        }
    }

    void shortSessionStillPersists()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("caps.xml"));
        QString       node;
        {
            PsiCapsRegistry registry(path);
            node = registerCaps(registry, QStringLiteral("short"));
            QVERIFY(!QFile::exists(path));
        }
        QVERIFY(contents(path).contains(node.toUtf8()));
    }
};

QTEST_GUILESS_MAIN(CapsDiskCacheTest)
#include "capsdiskcachetest.moc"
