// SPDX-License-Identifier: GPL-2.0-or-later
#include "rttchatwidget.h"

#include <QRandomGenerator>
#include <QVBoxLayout>

#include <algorithm>

namespace PsiRtt {
using namespace XMPP::Rtt;

ChatWidget::ChatWidget(Host host, QWidget *parent) :
    QWidget(parent), host_(std::move(host)), sender_(QRandomGenerator::global()->generate())
{
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    share_ = new QCheckBox(tr("Share text while typing (RTT)"), this);
    share_->setToolTip(
        tr("When enabled, the other participant can read unfinished text. "
           "You can enable this before the contact is ready. Sending waits for a connected, "
           "supported device. Encrypted sharing requires OMEMO 2; legacy OMEMO and OpenPGP pause sharing."));
    box->addWidget(share_);
    status_ = new QLabel(this);
    status_->setWordWrap(true);
    box->addWidget(status_);
    clock_.start();
    connect(share_, &QCheckBox::toggled, this, [this](bool) {
        if (updating_)
            return;
        transportFailed_ = false;
        renewDelivery();
        poll();
    });
    timer_.setSingleShot(true);
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
    poll();
}

void ChatWidget::reset(bool revokeConsent)
{
    renewDelivery();
    transportFailed_ = false;
    if (revokeConsent) {
        updating_ = true;
        share_->setChecked(false);
        updating_ = false;
    }
    sending_ = false;
    sender_.setEnabled(false);
    finishDraft();
    timer_.stop();
    incoming_.clear();
    observed_.clear();
    if (host_.preview)
        host_.preview({});
}

void ChatWidget::committed()
{
    renewDelivery();
    finishDraft();
    render();
}

std::function<bool()> ChatWidget::deliveryGuard() const
{
    const std::weak_ptr<bool> epoch    = delivery_;
    const auto                expected = resolvedContext();
    return [this, epoch, expected] {
        if (epoch.expired())
            return false;
        const auto current = resolvedContext();
        return canSend(current) && current.peer == expected.peer && current.encrypted == expected.encrypted
            && current.encryptionMethod == expected.encryptionMethod && !transportFailed_;
    };
}

void ChatWidget::deliveryFailed()
{
    renewDelivery();
    finishDraft();
    sending_         = false;
    transportFailed_ = true;
    poll();
}

void ChatWidget::peerChanged(const QString &peer)
{
    // The host may normalize bare/full addressing around a final message.
    // Keep consent/capability when the resolved destination stays the same.
    if (peer == peer_ || peer == peer_.section(QLatin1Char('/'), 0, 0))
        return;
    reset(peer.section(QLatin1Char('/'), 0, 0) != peer_.section(QLatin1Char('/'), 0, 0));
    QTimer::singleShot(0, this, [this] { poll(); });
}

void ChatWidget::poll()
{
    const auto context = resolvedContext();
    // Graceful logout may update account activity without a disconnected signal.
    if (!context.connected && (sending_ || !incoming_.empty() || !observed_.empty()))
        reset(false);
    if (encryptedPolicy_ && !context.encrypted && share_->isChecked()) {
        // A downgrade cannot authorize plaintext delivery of an encrypted draft.
        updating_ = true;
        share_->setChecked(false);
        updating_ = false;
    }
    if (context.encrypted != encryptedPolicy_ || context.encryptedTransport != securePolicy_
        || context.encryptionMethod != encryptionMethod_) {
        renewDelivery();
        finishDraft();
        sending_          = false;
        encryptedPolicy_  = context.encrypted;
        securePolicy_     = context.encryptedTransport;
        encryptionMethod_ = context.encryptionMethod;
    }
    if (context.peer != peer_) {
        // Learning the live resource of a bare conversation must preserve
        // the capability/draft that established it. Consent belongs to the contact.
        const bool implicitPromotion
            = peer_ == context.peer.section(QLatin1Char('/'), 0, 0) && observed_.count(context.peer);
        if (!implicitPromotion)
            reset(!peer_.isEmpty()
                  && peer_.section(QLatin1Char('/'), 0, 0) != context.peer.section(QLatin1Char('/'), 0, 0));
        peer_ = context.peer;
    }
    const bool available = canSend(context) && !transportFailed_;
    const bool sendNow   = available && share_->isChecked();
    if (sendNow != sending_) {
        renewDelivery();
        finishDraft();
    }
    if (sendNow && !sending_)
        host_.send(peer_, { Event::Init, 0, {} });
    else if (!sendNow && sending_ && available)
        host_.send(peer_, { Event::Cancel, 0, {} });
    sending_ = sendNow;
    // The checkbox is always a local choice, never a capability indicator.
    QString status = tr("Live text sharing is off. You can enable it at any time.");
    if (share_->isChecked()) {
        status = tr("Sharing live text. The contact chooses separately whether to share back.");
        if (!context.connected)
            status = tr("Sharing enabled; waiting for the account to connect.");
        else if (context.encrypted && !context.encryptedTransport)
            status = tr("Sharing enabled; encrypted live text requires OMEMO 2.");
        else if (transportFailed_)
            status
                = tr("Live text delivery paused. Check encryption and trust, then switch sharing off and on to retry.");
        else if (!context.peer.contains(QLatin1Char('/')))
            status = tr("Sharing enabled; select a device to share live text.");
        else if (!context.eligible)
            status = tr("Sharing enabled; sending paused in this conversation mode.");
        else if (!available)
            status = tr("Sharing enabled; waiting for the contact's live text support.");
    }
    status_->setText(status);
    status_->setVisible(share_->isChecked());
    sender_.setEnabled(share_->isChecked() && available && (!context.encrypted || context.encryptedTransport));
    const auto now    = clock_.elapsed();
    int        wakeIn = 0;
    const auto draft = context.connected && context.eligible && share_->isChecked() && (sendNow || host_.preview)
        ? host_.draft()
        : QString();
    if (sendNow) {
        // Same preprocessing as the host's final body. Normalize line ends
        // before computing code-point positions, as required by XEP-0301 4.8.
        auto text = draft;
        text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
        text = text.normalized(QString::NormalizationForm_C);
        if (text != lastDraft_) {
            const auto remaining = lastDraftSent_ + SendInterval - now;
            if (lastDraftSent_ >= 0 && remaining > 0) {
                wakeIn = int(remaining);
            } else {
                if (const auto packet = sender_.update(codePoints(text), now)) {
                    if (!host_.send(peer_, *packet)) {
                        reset(false);
                        return;
                    }
                    lastDraftSent_ = now;
                }
                lastDraft_ = text;
            }
        }
    }
    for (auto it = incoming_.begin(); it != incoming_.end();) {
        auto      &state       = it->second;
        const auto untilExpiry = state.updated + 30000 - now;
        if (untilExpiry <= 0) {
            it = incoming_.erase(it);
            continue;
        }
        state.receiver.advance(now);
        const auto untilPlayback = state.playbackUntil - now;
        const int  next          = int(untilPlayback > 0 ? qMin(untilPlayback, std::int64_t(100)) : untilExpiry);
        wakeIn                   = wakeIn > 0 ? qMin(wakeIn, next) : next;
        ++it;
    }
    if (wakeIn > 0)
        timer_.start(wakeIn);
    else
        timer_.stop();
    render(draft.left(32768));
}

void ChatWidget::receive(const QString &from, const std::optional<Packet> &packet, bool hasBody)
{
    if (packet && packet->event != Event::Unknown && observed_.size() < 8)
        observed_.insert(from);
    if (hasBody || (packet && packet->event == Event::Cancel)) {
        if (!incoming_.erase(from) && !packet)
            return;
    } else if (packet && packet->event != Event::Unknown && packet->event != Event::Init
               && (incoming_.count(from) || incoming_.size() < 8)) {
        auto &state       = incoming_[from];
        state.updated     = clock_.elapsed();
        const auto result = state.receiver.receive(*packet, state.updated);
        if (result == Result::Applied
            && std::any_of(packet->actions.cbegin(), packet->actions.cend(),
                           [](const Action &action) { return action.kind == Kind::Wait && action.count > 0; }))
            state.playbackUntil = state.updated + SendInterval;
    }
    poll();
}

void ChatWidget::enableSharing(bool enabled)
{
    if (enabled)
        poll();
    share_->setChecked(enabled);
}

QString ChatWidget::previewText() const
{
    QStringList lines;
    for (const auto &item : incoming_) {
        if (!item.second.receiver.text().empty())
            lines << item.first + QStringLiteral(": ") + qString(item.second.receiver.text())
                    + (item.second.receiver.synchronized() ? QString() : tr(" (waiting for refresh)"));
    }
    return lines.join(QLatin1Char('\n'));
}

bool ChatWidget::sharing() const { return share_->isChecked(); }

bool ChatWidget::sharingControlEnabled() const { return share_->isEnabled(); }

ChatContext ChatWidget::resolvedContext() const
{
    auto context = host_.context();
    if (!context.peer.contains(QLatin1Char('/'))) {
        const auto prefix = context.peer + QLatin1Char('/');
        if (peer_.startsWith(prefix) && observed_.count(peer_))
            context.peer = peer_;
        else
            for (const auto &candidate : observed_) {
                if (candidate.startsWith(prefix)) {
                    context.peer = candidate;
                    break;
                }
            }
    }
    return context;
}

bool ChatWidget::canSend(const ChatContext &c) const
{
    return c.connected && c.eligible && (!c.encrypted || c.encryptedTransport) && c.peer.contains(QLatin1Char('/'))
        && (c.supported || observed_.count(c.peer));
}

void ChatWidget::render(const QString &localDraft)
{
    if (!host_.preview)
        return;
    std::vector<Draft> drafts;
    for (const auto &item : incoming_) {
        if (!item.second.receiver.text().empty())
            drafts.push_back(
                { item.first, qString(item.second.receiver.text()), false, item.second.receiver.synchronized() });
    }
    if (!localDraft.isEmpty())
        drafts.push_back({ {}, localDraft, true, true });
    host_.preview(drafts);
}

void ChatWidget::finishDraft()
{
    sender_.finish();
    lastDraft_.clear();
    lastDraftSent_ = -1;
}
} // namespace PsiRtt
