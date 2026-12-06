// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef PSI_RTT_CHAT_WIDGET_H
#define PSI_RTT_CHAT_WIDGET_H
#include "rttsession.h"
#include <QCheckBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QPlainTextEdit>
#include <QRandomGenerator>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace PsiRtt {
struct Draft {
    QString peer, text;
    bool local = false;
    bool synchronized = true;
};
struct ChatContext {
    QString peer; // Preferred full JID, or bare JID until implicit discovery.
    bool connected = false;
    bool encrypted = false;
    bool supported = false;
    bool eligible = false; // Direct chat, not MUC, correction or command input.
    bool encryptedTransport = false; // Host guarantees OMEMO 2 / SCE, never legacy.
};
// Used by the actual ChatDlg, as well as the integration/interop test driver.
// The host supplies account policy and the normal, guarded message send path.
class ChatWidget : public QWidget {
public:
    struct Host {
        std::function<ChatContext()> context;
        std::function<QString()> draft;
        std::function<bool(const QString &, const Packet &)> send;
        std::function<void(const std::vector<Draft> &)> preview;
        std::function<void()> invalidate;
    };
    explicit ChatWidget(Host host, QWidget *parent = nullptr) :
        QWidget(parent), host_(std::move(host)), sender_(QRandomGenerator::global()->generate())
    {
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
        auto *box = new QVBoxLayout(this); box->setContentsMargins(0, 0, 0, 0);
        share_ = new QCheckBox(tr("Share text while typing (RTT)"), this);
        share_->setToolTip(tr("When enabled, the other participant can read unfinished text. "
                             "You can enable this before the contact is ready. Sending waits for a connected, "
                             "supported device. Encrypted sharing requires OMEMO 2; legacy OMEMO and OpenPGP pause sharing."));
        box->addWidget(share_);
        status_ = new QLabel(this); status_->setWordWrap(true); box->addWidget(status_);
        preview_ = new QPlainTextEdit(this); preview_->setReadOnly(true); preview_->setMaximumHeight(96);
        preview_->setAccessibleName(tr("Incoming live text, not yet sent"));
        preview_->hide(); box->addWidget(preview_);
        clock_.start();
        connect(share_, &QCheckBox::toggled, this, [this](bool) {
            if (updating_) return;
            transportFailed_ = false;
            renewDelivery();
            poll();
        });
        timer_.setInterval(100);
        connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
        timer_.start(); poll();
    }
    void reset(bool revokeConsent = true)
    {
        renewDelivery();
        transportFailed_ = false;
        if (revokeConsent) {
            updating_ = true; share_->setChecked(false); updating_ = false;
        }
        sending_ = false;
        sender_.setEnabled(false);
        sender_.finish();
        incoming_.clear(); observed_.clear(); preview_->clear(); preview_->hide();
        if (host_.preview) host_.preview({});
    }
    void committed() { renewDelivery(); sender_.finish(); render(false); }
    // Queued encryption is allowed only for this consent epoch, contact/resource
    // and transport policy. Re-enabling sharing cannot revive an earlier draft.
    std::function<bool()> deliveryGuard() const
    {
        const std::weak_ptr<bool> epoch = delivery_;
        const auto expected = resolvedContext();
        return [this, epoch, expected] {
            if (epoch.expired()) return false;
            const auto current = resolvedContext();
            return canSend(current) && current.peer == expected.peer
                && current.encrypted == expected.encrypted && !transportFailed_;
        };
    }
    void deliveryFailed()
    {
        renewDelivery(); sender_.finish(); sending_ = false; transportFailed_ = true;
        poll();
    }
    void peerChanged(const QString &peer)
    {
        // The host may normalize bare/full addressing around a final message.
        // Keep consent/capability when the resolved destination stays the same.
        if (peer == peer_ || peer == peer_.section(QLatin1Char('/'), 0, 0)) return;
        reset(peer.section(QLatin1Char('/'), 0, 0) != peer_.section(QLatin1Char('/'), 0, 0));
    }
    void poll()
    {
        const auto context = resolvedContext();
        if (context.encrypted != encryptedPolicy_ || context.encryptedTransport != securePolicy_) {
            renewDelivery(); sender_.finish(); sending_ = false;
            encryptedPolicy_ = context.encrypted; securePolicy_ = context.encryptedTransport;
        }
        if (context.peer != peer_) {
            // Learning the live resource of a bare conversation must preserve
            // the capability/draft that established it. Consent belongs to the contact.
            const bool implicitPromotion = peer_ == context.peer.section(QLatin1Char('/'), 0, 0)
                && observed_.count(context.peer);
            if (!implicitPromotion) reset(!peer_.isEmpty()
                && peer_.section(QLatin1Char('/'), 0, 0) != context.peer.section(QLatin1Char('/'), 0, 0));
            peer_ = context.peer;
        }
        const bool available = canSend(context) && !transportFailed_;
        const bool sendNow = available && share_->isChecked();
        if (sendNow != sending_) renewDelivery();
        if (sendNow && !sending_) host_.send(peer_, { Event::Init, 0, {} });
        else if (!sendNow && sending_ && available) host_.send(peer_, { Event::Cancel, 0, {} });
        sending_ = sendNow;
        // The checkbox is always a local choice, never a capability indicator.
        QString status = tr("Live text sharing is off. You can enable it at any time.");
        if (share_->isChecked()) {
            status = tr("Sharing live text. The contact chooses separately whether to share back.");
            if (!context.connected) status = tr("Sharing enabled; waiting for the account to connect.");
            else if (context.encrypted && !context.encryptedTransport)
                status = tr("Sharing enabled; encrypted live text requires OMEMO 2.");
            else if (transportFailed_)
                status = tr("Live text delivery paused. Check encryption and trust, then switch sharing off and on to retry.");
            else if (!context.eligible) status = tr("Sharing enabled; sending paused in this conversation mode.");
            else if (!context.peer.contains(QLatin1Char('/'))) status = tr("Sharing enabled; waiting for the contact's active device.");
            else if (!available) status = tr("Sharing enabled; waiting for the contact's live text support.");
        }
        status_->setText(status);
        sender_.setEnabled(share_->isChecked() && available && (!context.encrypted || context.encryptedTransport));
        if (available && share_->isChecked()) {
            // Same preprocessing as the host's final body. Normalize line ends
            // before computing code-point positions, as required by XEP-0301 4.8.
            auto text = host_.draft(); text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
            text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
            text = text.normalized(QString::NormalizationForm_C);
            const auto packet = sender_.update(codePoints(text), clock_.elapsed());
            if (packet && !host_.send(peer_, *packet)) reset(false);
        }
        for (auto it = incoming_.begin(); it != incoming_.end();) {
            if (clock_.elapsed() - it->second.updated > 30000) it = incoming_.erase(it);
            else { it->second.receiver.advance(clock_.elapsed()); ++it; }
        }
        render();
    }
    // Account routing has already authenticated encrypted payloads and excluded
    // archive, delayed, forwarded, MUC and self traffic. Each remote resource
    // retains independent sequence state.
    void receive(const QString &from, const std::optional<Packet> &packet, bool hasBody)
    {
        if (packet && packet->event != Event::Unknown) {
            if (!incoming_.count(from) && incoming_.size() >= 8) return;
            if (packet->event != Event::Unknown && observed_.size() < 8) observed_.insert(from);
            auto &state = incoming_[from];
            state.updated = clock_.elapsed();
            state.receiver.receive(*packet, state.updated);
        }
        if (hasBody) incoming_.erase(from);
        render();
    }
    void enableSharing(bool enabled) { if (enabled) poll(); share_->setChecked(enabled); }
    QString previewText() const { return preview_->toPlainText(); }
    bool sharing() const { return share_->isChecked(); }
    bool sharingControlEnabled() const { return share_->isEnabled(); }
private:
    ChatContext resolvedContext() const
    {
        auto context = host_.context();
        if (!context.peer.contains(QLatin1Char('/'))) {
            const auto prefix = context.peer + QLatin1Char('/');
            if (peer_.startsWith(prefix) && observed_.count(peer_)) context.peer = peer_;
            else for (const auto &candidate : observed_) {
                if (candidate.startsWith(prefix)) { context.peer = candidate; break; }
            }
        }
        return context;
    }
    bool canSend(const ChatContext &c) const
    {
        return c.connected && c.eligible && (!c.encrypted || c.encryptedTransport) && c.peer.contains(QLatin1Char('/'))
            && (c.supported || observed_.count(c.peer));
    }
    void render(bool includeLocal = true)
    {
        QStringList lines;
        std::vector<Draft> drafts;
        for (const auto &item : incoming_) {
            if (!item.second.receiver.text().empty()) {
                lines << item.first + QStringLiteral(": ") + qString(item.second.receiver.text())
                    + (item.second.receiver.synchronized() ? QString() : tr(" (waiting for refresh)"));
                drafts.push_back({ item.first, qString(item.second.receiver.text()), false,
                                   item.second.receiver.synchronized() });
            }
        }
        if (includeLocal && share_->isChecked()) {
            const auto context = host_.context();
            const auto text = host_.draft().left(32768);
            if (context.eligible && !text.isEmpty()) drafts.push_back({ {}, text, true, true });
        }
        if (host_.preview) {
            preview_->hide();
            host_.preview(drafts);
            return;
        }
        const auto text = lines.join(QLatin1Char('\n'));
        if (text != preview_->toPlainText()) preview_->setPlainText(text);
        preview_->setVisible(!text.isEmpty());
    }
    struct Incoming { PlaybackReceiver receiver; std::int64_t updated = 0; };
    void renewDelivery()
    {
        delivery_ = std::make_shared<bool>(true);
        if (host_.invalidate) host_.invalidate();
    }
    std::shared_ptr<bool> delivery_ = std::make_shared<bool>(true);
    Host host_;
    Sender sender_;
    QString peer_;
    std::map<QString, Incoming> incoming_;
    std::set<QString> observed_;
    QCheckBox *share_;
    QLabel *status_;
    QPlainTextEdit *preview_;
    QElapsedTimer clock_;
    QTimer timer_;
    bool updating_ = false;
    bool sending_ = false;
    bool transportFailed_ = false;
    bool encryptedPolicy_ = false, securePolicy_ = false;
};
} // namespace PsiRtt
#endif
