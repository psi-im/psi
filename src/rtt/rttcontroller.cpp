// SPDX-License-Identifier: GPL-2.0-or-later
#include "rttcontroller.h"

#include <QRandomGenerator>
#include <QStringList>

#include <algorithm>

namespace PsiRtt {
using namespace XMPP::Rtt;

Controller::Controller(Host host, QObject *parent) :
    QObject(parent), host_(std::move(host)), sender_(QRandomGenerator::global()->generate())
{
    share_ = new QAction(tr("Share text while typing (RTT)"), this);
    share_->setCheckable(true);
    share_->setObjectName(QStringLiteral("chat_rtt"));
    clock_.start();
    connect(share_, &QAction::toggled, this, [this](bool) {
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

void Controller::reset(bool revokeConsent)
{
    renewDelivery();
    retiredDelivery_.reset();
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

void Controller::committed()
{
    renewDelivery();
    finishDraft();
    // The ordinary final body supersedes the draft; do not enqueue a cancel
    // after it or retransmit the old composer contents during commit.
    sending_ = false;
    sender_.setEnabled(false);
    render();
}

std::function<bool()> Controller::deliveryGuard(bool cancellation) const
{
    const std::weak_ptr<bool> epoch = delivery_;
    const auto expected             = resolvedContext();
    return [this, epoch, expected, cancellation] {
        if (epoch.expired())
            return false;
        const auto current = resolvedContext();
        return (cancellation ? canSendControl(current) : (share_->isChecked() && canSend(current)))
            && current.peer == expected.peer && current.encrypted == expected.encrypted
            && current.encryptionMethod == expected.encryptionMethod && !transportFailed_;
    };
}

QString Controller::finalPeer() const
{
    const auto context = resolvedContext();
    return sending_ && !lastDraft_.isEmpty() && share_->isChecked() && canSend(context)
            && context.peer == peer_ && context.encrypted == encryptedPolicy_
            && context.encryptionMethod == encryptionMethod_
        ? peer_ : QString();
}

void Controller::retirePeer(const ChatContext &next)
{
    retiredDelivery_.reset();
    if (!sending_ || !host_.retire || !next.connected || peer_.isEmpty()
        || peer_.section(QLatin1Char('/'), 0, 0) != next.peer.section(QLatin1Char('/'), 0, 0)
        || next.encrypted != encryptedPolicy_ || next.encryptionMethod != encryptionMethod_)
        return;
    retiredDelivery_ = std::make_shared<bool>(true);
    const std::weak_ptr<bool> epoch = retiredDelivery_;
    const auto previous = peer_;
    host_.retire(previous, encryptionMethod_, [this, epoch, previous, next] {
        if (epoch.expired())
            return false;
        const auto current = resolvedContext();
        return current.connected && current.peer != previous
            && current.peer.section(QLatin1Char('/'), 0, 0) == previous.section(QLatin1Char('/'), 0, 0)
            && current.encrypted == next.encrypted && current.encryptionMethod == next.encryptionMethod;
        // The host checks full-content availability for the retired peer, not
        // the new resource (which may not support encrypted RTT at all).
    });
}

void Controller::deliveryFailed()
{
    renewDelivery();
    finishDraft();
    sending_         = false;
    transportFailed_ = true;
    poll();
}

void Controller::peerChanged(const QString &peer)
{
    // The host may normalize bare/full addressing around a final message.
    // Keep consent/capability when the resolved destination stays the same.
    if (peer == peer_)
        return;
    if (peer == peer_.section(QLatin1Char('/'), 0, 0)) {
        // Bare normalization can also resolve to a different priority resource.
        QTimer::singleShot(0, this, [this] { poll(); });
        return;
    }
    renewDelivery();
    if (peer.section(QLatin1Char('/'), 0, 0) != peer_.section(QLatin1Char('/'), 0, 0))
        reset();
    QTimer::singleShot(0, this, [this] { poll(); });
}

void Controller::poll()
{
    auto context = resolvedContext();
    // Graceful logout may update activity before the stream disconnects.
    if (!context.connected && (sending_ || !incoming_.empty() || !observed_.empty() || retiredDelivery_)) {
        reset(false);
        context = resolvedContext();
    }
    if (context.peer != peer_) {
        // Learning the live resource of a bare conversation must preserve
        // the capability/draft that established it. Consent belongs to the contact.
        const bool implicitPromotion
            = peer_ == context.peer.section(QLatin1Char('/'), 0, 0) && observed_.count(context.peer);
        if (!implicitPromotion) {
            if (!peer_.isEmpty()
                && peer_.section(QLatin1Char('/'), 0, 0) != context.peer.section(QLatin1Char('/'), 0, 0)) {
                reset();
            } else {
                renewDelivery();
                retirePeer(context);
                finishDraft();
                sending_ = false;
            }
        }
        peer_ = context.peer;
    }
    if (context.encrypted != encryptedPolicy_ || context.encryptedTransport != securePolicy_
        || context.encryptionMethod != encryptionMethod_) {
        renewDelivery();
        if (context.encrypted != encryptedPolicy_ || context.encryptionMethod != encryptionMethod_)
            retiredDelivery_.reset();
        finishDraft();
        sending_          = false;
        // Consent to encrypted live text never authorizes plaintext after a downgrade.
        if (encryptedPolicy_ && !context.encrypted) {
            updating_ = true;
            share_->setChecked(false);
            updating_ = false;
        }
        encryptedPolicy_  = context.encrypted;
        securePolicy_     = context.encryptedTransport;
        encryptionMethod_ = context.encryptionMethod;
    }
    const bool available = canSend(context) && !transportFailed_;
    const bool sendNow   = available && share_->isChecked();
    if (sendNow != sending_) {
        renewDelivery();
        finishDraft();
    }
    if (sendNow && !sending_) {
        if (!host_.send(peer_, { Event::Init, 0, {} })) {
            deliveryFailed();
            return;
        }
    } else if (!sendNow && sending_ && canSendControl(context) && !transportFailed_) {
        host_.send(peer_, { Event::Cancel, 0, {} });
    }
    sending_ = sendNow;
    // The checkbox is always a local choice, never a capability indicator.
    QString status = tr("Live text sharing is off. You can enable it at any time.");
    if (share_->isChecked()) {
        status = tr("Sharing live text. The contact chooses separately whether to share back.");
        if (!context.connected)
            status = tr("Sharing enabled; waiting for the account to connect.");
        else if (context.encrypted && !context.encryptedTransport)
            status = tr("Sharing enabled; the selected encryption method must protect extension content.");
        else if (transportFailed_)
            status
                = tr("Live text delivery paused. Check encryption and trust, then switch sharing off and on to retry.");
        else if (!context.eligible)
            status = tr("Sharing enabled; sending paused in this conversation mode.");
        else if (!context.peer.contains(QLatin1Char('/')))
            status = tr("Sharing enabled; waiting for the contact's active device.");
        else if (!available)
            status = tr("Sharing enabled; waiting for the contact's live text support.");
    }
    share_->setToolTip(tr("When enabled, the other participant can read unfinished text. "
                          "Psi remembers this choice for roster contacts.") + QLatin1Char('\n') + status);
    share_->setStatusTip(status);
    sender_.setEnabled(share_->isChecked() && available && (!context.encrypted || context.encryptedTransport));
    const std::int64_t now = clock_.elapsed();
    int wakeIn = 0;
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
                        deliveryFailed();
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

void Controller::receive(const QString &from, const std::optional<Packet> &packet, bool hasBody)
{
    if (packet && packet->event != Event::Unknown && observed_.size() < 8)
        observed_.insert(from);
    if (hasBody || (packet && packet->event == Event::Cancel)) {
        incoming_.erase(from);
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

void Controller::enableSharing(bool enabled)
{
    if (enabled)
        poll();
    share_->setChecked(enabled);
}

QString Controller::previewText() const
{
    QStringList lines;
    for (const auto &item : incoming_) {
        if (!item.second.receiver.text().empty())
            lines << item.first + QStringLiteral(": ") + qString(item.second.receiver.text())
                    + (item.second.receiver.synchronized() ? QString() : tr(" (waiting for refresh)"));
    }
    return lines.join(QLatin1Char('\n'));
}

bool Controller::sharing() const { return share_->isChecked(); }

bool Controller::sharingControlEnabled() const { return share_->isEnabled(); }

ChatContext Controller::resolvedContext() const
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

bool Controller::canSend(const ChatContext &c) const
{
    return c.eligible && canSendControl(c);
}

bool Controller::canSendControl(const ChatContext &c) const
{
    return c.connected && (!c.encrypted || c.encryptedTransport) && c.peer.contains(QLatin1Char('/'))
        && (c.supported || observed_.count(c.peer));
}

void Controller::render(const QString &localDraft)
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

void Controller::finishDraft()
{
    sender_.finish();
    lastDraft_.clear();
    lastDraftSent_ = -1;
}
} // namespace PsiRtt
