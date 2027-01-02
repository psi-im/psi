/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "iris/xmpp_hash.h"
#include "mediachunktypes.h"

#include <QString>
#include <functional>
#include <memory>
#include <vector>

class QFileInfo;
class QTemporaryDir;
class QObject;
class QIODevice;

// Hash a completed, uniquely owned download off the UI thread. The temporary
// file is removed after the callback unless the caller moved it into FileCache.
// If the receiver dies before the callback, the worker retains cleanup ownership
// until its last read finishes. Never block on the hashing worker in a destructor.
namespace FileSharingFileJob {
// Whole-file checks for both streaming exports and temporary files.
class StreamVerifier {
public:
    StreamVerifier();
    void add(const QList<XMPP::Hash> &expected);
    bool update(const QByteArray &block);
    QList<XMPP::Hash> finish();

private:
    QList<XMPP::Hash> expected_;
    std::vector<std::unique_ptr<XMPP::StreamHash>> hashes_;
};

// Compute the primary hash and the compatibility hash in one pass.
QList<XMPP::Hash> publicationHashes(QIODevice &source, const std::function<void(qint64)> &progress = {});

// Keep container-level Matroska detection from masking the track type.
QString mediaTypeForName(const QString &type, const QString &name);
void hashPublication(const QFileInfo &source, QObject *receiver, std::function<void(QList<XMPP::Hash>)> complete,
                     std::function<void(int)> progress = {});

// Return a verified snapshot path, or an empty string on failure.
void prepareCopy(const QString &source, const std::shared_ptr<QTemporaryDir> &directory, quint64 size,
                 const QList<XMPP::Hash> &expected, QObject *receiver, std::function<void(QString)> complete);

using Completion = std::function<void(XMPP::Hash)>;

void sha256TemporaryFile(const QString &path, QObject *receiver, Completion complete);
void verifyTemporaryFile(const QString &path, const QList<XMPP::Hash> &expected, QObject *receiver,
                         std::function<void(QList<XMPP::Hash>, MediaChunkError)> complete);
// Consumes the ciphertext temporary file. The authenticated plaintext path is
// valid during the callback; move it into owned storage there to retain it.
void decryptTemporaryFile(const QString &path, const QByteArray &key, const QByteArray &iv, QObject *receiver,
                          std::function<void(const QString &, MediaChunkError)> complete);
}
