// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef PSI_RTT_CHAT_WIDGET_H
#define PSI_RTT_CHAT_WIDGET_H
#include "rttxml.h"
#include <QCheckBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QPlainTextEdit>
#include <QRandomGenerator>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>
#include <map>
#include <set>

namespace PsiRtt {
struct ChatContext {
    QString peer; // Full destination JID, resolved by the host.
    bool connected = false;
    bool encrypted = false;
    bool supported = false;
    bool eligible = false; // Direct chat, not MUC, correction or command input.
};
// Used by the actual ChatDlg, as well as the integration/interop test driver.
// The host supplies account policy and the normal, guarded message send path.
class ChatWidget : public QWidget {
public:
    struct Host {
        std::function<ChatContext()> context;
        std::function<QString()> draft;
        std::function<bool(const QString &, const Packet &)> send;
    };
    explicit ChatWidget(Host host, QWidget *parent = nullptr) :
        QWidget(parent), host_(std::move(host)), sender_(QRandomGenerator::global()->generate())
    {
        auto *box = new QVBoxLayout(this); box->setContentsMargins(0, 0, 0, 0);
        share_ = new QCheckBox(tr("Share text while typing (RTT)"), this);
        share_->setToolTip(tr("When enabled, the other participant can read unfinished text. "
                             "Not available for encrypted chats, group chats or message corrections."));
        box->addWidget(share_);
        status_ = new QLabel(this); status_->setWordWrap(true); box->addWidget(status_);
        preview_ = new QPlainTextEdit(this); preview_->setReadOnly(true); preview_->setMaximumHeight(96);
        preview_->setAccessibleName(tr("Incoming live text, not yet sent"));
        preview_->hide(); box->addWidget(preview_);
        clock_.start();
        connect(share_, &QCheckBox::toggled, this, [this](bool on) {
            if (updating_) return;
            const auto context = host_.context();
            if (context.peer != peer_ || !canSend(context)) { reset(); return; }
            sender_.setPolicy(on, true, false);
            host_.send(peer_, { on ? Event::Init : Event::Cancel, 0, {} });
        });
        timer_.setInterval(100);
        connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
        timer_.start(); poll();
    }
    void reset()
    {
        updating_ = true; share_->setChecked(false); updating_ = false;
        sender_.setPolicy(false, false, false); sender_.finish();
        incoming_.clear(); observed_.clear(); preview_->clear(); preview_->hide();
    }
    void committed() { sender_.finish(); }
    void poll()
    {
        const auto context = host_.context();
        if (context.peer != peer_) { reset(); peer_ = context.peer; }
        const bool available = canSend(context);
        if (!available && share_->isChecked()) reset();
        share_->setEnabled(available);
        status_->setText(available ? tr("Live text is optional. Only final messages enter history.")
                                  : tr("Live text sharing unavailable: waiting for an eligible, unencrypted RTT peer."));
        sender_.setPolicy(share_->isChecked(), available, context.encrypted);
        if (available && share_->isChecked()) {
            // Same preprocessing as the host's final body. Normalize line ends
            // before computing code-point positions, as required by XEP-0301 4.8.
            auto text = host_.draft(); text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
            text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
            text = text.normalized(QString::NormalizationForm_C);
            const auto packet = sender_.update(codePoints(text), clock_.elapsed());
            if (packet && !host_.send(peer_, *packet)) reset();
        }
        for (auto it = incoming_.begin(); it != incoming_.end();) {
            if (clock_.elapsed() - it->second.updated > 30000) it = incoming_.erase(it);
            else ++it;
        }
        render();
    }
    // Account routing has already excluded archive, delayed, encrypted, forwarded,
    // MUC and self traffic. Each remote resource retains independent sequence state.
    void receive(const QString &from, const std::optional<Packet> &packet, bool hasBody)
    {
        if (packet) {
            if (!incoming_.count(from) && incoming_.size() >= 8) return;
            if (packet->event != Event::Unknown && observed_.size() < 8) observed_.insert(from);
            auto &state = incoming_[from];
            state.updated = clock_.elapsed();
            state.receiver.receive(*packet);
            if (packet->event == Event::Cancel && from == peer_) {
                updating_ = true; share_->setChecked(false); updating_ = false;
                sender_.setPolicy(false, false, false); sender_.finish();
            }
        }
        if (hasBody) incoming_.erase(from);
        render();
    }
    void enableSharing(bool enabled) { if (enabled) poll(); share_->setChecked(enabled); }
    QString previewText() const { return preview_->toPlainText(); }
    bool sharing() const { return share_->isChecked(); }
private:
    bool canSend(const ChatContext &c) const
    {
        return c.connected && c.eligible && !c.encrypted && c.peer.contains(QLatin1Char('/'))
            && (c.supported || observed_.count(c.peer));
    }
    void render()
    {
        QStringList lines;
        for (const auto &item : incoming_) {
            if (!item.second.receiver.text().empty())
                lines << item.first + QStringLiteral(": ") + qString(item.second.receiver.text())
                    + (item.second.receiver.synchronized() ? QString() : tr(" (waiting for refresh)"));
        }
        const auto text = lines.join(QLatin1Char('\n'));
        if (text != preview_->toPlainText()) preview_->setPlainText(text);
        preview_->setVisible(!text.isEmpty());
    }
    struct Incoming { Receiver receiver; std::int64_t updated = 0; };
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
};
} // namespace PsiRtt
#endif
