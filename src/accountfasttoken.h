// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "common.h"
#include <iris/xmpp_clientstream.h>
#include <QCoreApplication>
#include <QTimer>
#include <QUuid>
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
#include <qt5keychain/keychain.h>
#else
#include <qt6keychain/keychain.h>
#endif

// One instance per ClientStream. Iris owns the opaque credential and its
// lifetime. The account decides whether secrets may survive this process.
class AccountFastToken final : public QObject {
public:
    static QString key(const QString &id, const QString &jid)
    {
        return QUuid(id).toString(QUuid::WithoutBraces) + QLatin1Char('/') + jid;
    }

    static void forget(const QString &key)
    {
        if (isKeychainEnabled())
            start(new QKeychain::DeletePasswordJob(service(), QCoreApplication::instance()), key);
    }

    AccountFastToken(XMPP::ClientStream *stream, const QString &key) : QObject(stream), stream_(stream), key_(key)
    {
        connect(stream, &XMPP::ClientStream::fastTokenChanged, this, [this] {
            if (!active_ || !isKeychainEnabled())
                return;
            if (stream_->fastToken().isEmpty()) {
                pending_ = false;
                allowed_ = false;
                forget(key_);
                return;
            }
            pending_ = true;
            saveIfAllowed();
        });
    }

    void invalidate()
    {
        if (!active_)
            return;
        active_ = false;
        stream_->setFastUserAgent(QUuid());
        forget(key_);
    }

    void passwordSaved()
    {
        allowed_ = true;
        saveIfAllowed();
    }

    // Run once, after certificate approval. Quiet SM recovery must use the
    // live stream's credential and must never reload a rejected token.
    template <typename Continue> void restore(Continue proceed)
    {
        if (started_ || !active_ || !isKeychainEnabled()) {
            proceed();
            return;
        }
        started_ = true;
        auto *job = new QKeychain::ReadPasswordJob(service(), this);
        auto *deadline = new QTimer(this);
        deadline->setSingleShot(true);
        connect(deadline, &QTimer::timeout, this, proceed);
        connect(job, &QKeychain::Job::finished, this, [this, job, deadline, proceed] {
            if (!deadline->isActive())
                return;
            deadline->stop();
            if (active_ && isKeychainEnabled() && job->error() == QKeychain::NoError) {
                allowed_ = stream_->restoreFastToken(job->binaryData());
                if (!allowed_)
                    forget(key_);
            }
            proceed();
        });
        deadline->start(2000);
        start(job, key_);
    }

private:
    static QString service() { return QStringLiteral("psi-xmpp-fast"); }

    static void start(QKeychain::Job *job, const QString &key)
    {
        job->setInsecureFallback(false);
        job->setKey(key);
        job->setAutoDelete(true);
        job->start();
    }

    void saveIfAllowed()
    {
        if (!active_ || !allowed_ || !pending_ || !isKeychainEnabled())
            return;
        pending_ = false;
        auto *job = new QKeychain::WritePasswordJob(service(), QCoreApplication::instance());
        job->setBinaryData(stream_->fastToken());
        start(job, key_);
    }

    XMPP::ClientStream *stream_;
    const QString       key_;
    bool                started_ = false;
    bool                active_  = true;
    bool                allowed_ = false;
    bool                pending_ = false;
};
