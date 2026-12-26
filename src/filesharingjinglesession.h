#pragma once

#include "mediachunktypes.h"
#include <QObject>
#include <functional>
#include <memory>

namespace XMPP {
class Jid;
namespace Jingle {
    class Manager;
    namespace FileTransfer {
        class Application;
        class File;
    }
}
}

// Account-scoped Jingle downloads. Only negotiated BUNDLE transports are reused.
class FileSharingJingleSession : public QObject {
public:
    // Keep verified ranges reusable for slow playback, but release the
    // receipt before Iris's 30 s finalize deadline. A paused player cannot
    // rely on transport reuse beyond this interval.
    static constexpr int IdleBundleGraceMs = 20000;

    using Ready = std::function<void(XMPP::Jingle::FileTransfer::Application *)>;
    explicit FileSharingJingleSession(XMPP::Jingle::Manager *manager, QObject *parent = nullptr);
    ~FileSharingJingleSession() override;

    // Ready runs before prepare/initiate, allowing the consumer to install its
    // streaming callbacks. Cancellation never cancels another queued request.
    MediaChunkAbort request(const XMPP::Jid &peer, const XMPP::Jingle::FileTransfer::File &file, QObject *consumer,
                            Ready ready);

    // Storage has validated the entire file, possibly after an out-of-order read.
    void fileCompleted(const XMPP::Jingle::FileTransfer::File &file);

private:
    class Private;
    std::unique_ptr<Private> d;
};
