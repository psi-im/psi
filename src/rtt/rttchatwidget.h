// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef PSI_RTT_CHAT_WIDGET_H
#define PSI_RTT_CHAT_WIDGET_H
#include "rttsendqueue.h"
#include <QCheckBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <iris/xmpp_rtt.h>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace PsiRtt {
struct Draft {
    QString peer, text;
    bool    local        = false;
    bool    synchronized = true;
};
struct ChatContext {
    QString peer; // Preferred full JID, or bare JID until implicit discovery.
    bool    connected          = false;
    bool    encrypted          = false;
    bool    supported          = false;
    bool    eligible           = false; // Direct chat, not MUC, correction or command input.
    bool    encryptedTransport = false; // Host guarantees full-content encryption.
    QString encryptionMethod;
};
// Used by the actual ChatDlg, as well as the integration/interop test driver.
// The host supplies account policy and the normal, guarded message send path.
class ChatWidget : public QWidget {
public:
    struct Host {
        std::function<ChatContext()>                                    context;
        std::function<QString()>                                        draft;
        std::function<bool(const QString &, const XMPP::Rtt::Packet &)> send;
        std::function<void(const std::vector<Draft> &)>                 preview;
        std::function<void()>                                           invalidate;
        // Best-effort cancellation of an old resource, independent of the new draft queue.
        std::function<void(const QString &, const QString &, DeliveryGuard)> retire;
    };
    explicit ChatWidget(Host host, QWidget *parent = nullptr);
    void reset(bool revokeConsent = true);
    void committed();
    // Queued encryption is allowed only for this consent epoch, contact/resource
    // and transport policy. Re-enabling sharing cannot revive an earlier draft.
    std::function<bool()> deliveryGuard(bool cancellation = false) const;
    QString               finalPeer() const;
    void                  deliveryFailed();
    void                  peerChanged(const QString &peer);
    void                  poll();
    // Account routing has already authenticated encrypted payloads and excluded
    // archive, delayed, forwarded, MUC and self traffic. Each remote resource
    // retains independent sequence state.
    void    receive(const QString &from, const std::optional<XMPP::Rtt::Packet> &packet, bool hasBody);
    void    enableSharing(bool enabled);
    QString previewText() const;
    bool    sharing() const;
    bool    sharingControlEnabled() const;

private:
    ChatContext resolvedContext() const;
    bool        canSend(const ChatContext &c) const;
    bool        canSendControl(const ChatContext &c) const;
    void        retirePeer(const ChatContext &next);
    void        render(const QString &localDraft = {});
    void        finishDraft();
    struct Incoming {
        XMPP::Rtt::PlaybackReceiver receiver;
        std::int64_t                updated       = 0;
        std::int64_t                playbackUntil = 0;
    };
    void renewDelivery()
    {
        delivery_ = std::make_shared<bool>(true);
        if (host_.invalidate)
            host_.invalidate();
    }
    std::shared_ptr<bool>       delivery_ = std::make_shared<bool>(true);
    std::shared_ptr<bool>       retiredDelivery_;
    Host                        host_;
    XMPP::Rtt::Sender           sender_;
    QString                     peer_;
    std::map<QString, Incoming> incoming_;
    std::set<QString>           observed_;
    QCheckBox                  *share_;
    QLabel                     *status_;
    QString                     lastDraft_;
    std::int64_t                lastDraftSent_ = -1;
    QElapsedTimer               clock_;
    QTimer                      timer_;
    bool                        updating_        = false;
    bool                        sending_         = false;
    bool                        transportFailed_ = false;
    bool                        encryptedPolicy_ = false, securePolicy_ = false;
    QString                     encryptionMethod_;
};
} // namespace PsiRtt
#endif
