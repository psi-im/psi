// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef PSI_RTT_SEND_QUEUE_H
#define PSI_RTT_SEND_QUEUE_H
#include <QString>
#include <deque>
#include <functional>
#include <iris/xmpp_rtt.h>
#include <memory>

namespace PsiRtt {
// Serialize asynchronous encryption without retaining a history of drafts.
// The transport must test the supplied guard immediately before network send.
// Completion means delivered or discarded, never a request to retry plaintext.
class SendQueue : public std::enable_shared_from_this<SendQueue> {
public:
    using Guard = std::function<bool()>;
    using Done  = std::function<void(bool)>;
    using Start = std::function<void(const QString &, const XMPP::Rtt::Packet &, Guard, Done)>;
    SendQueue(Start start, std::function<std::int64_t()> clock, std::function<void()> failed) :
        start_(std::move(start)), clock_(std::move(clock)), failed_(std::move(failed))
    {
    }

    bool enqueue(const QString &peer, const XMPP::Rtt::Packet &packet, Guard allowed)
    {
        if (!allowed() || pending_.size() >= 8) {
            invalidate();
            return false;
        }
        pending_.push_back({ peer, packet, std::move(allowed), clock_(), epoch_ });
        pump();
        return true;
    }
    void invalidate()
    {
        ++epoch_;
        pending_.clear();
    }

private:
    struct Request {
        QString           peer;
        XMPP::Rtt::Packet packet;
        Guard             allowed;
        std::int64_t      created;
        std::uint64_t     epoch;
    };
    void pump()
    {
        if (pumping_)
            return;
        pumping_ = true;
        while (!busy_ && !pending_.empty()) {
            auto request = std::move(pending_.front());
            pending_.pop_front();
            if (!request.allowed() || clock_() - request.created > 2000) {
                invalidate();
                failed_();
                break;
            }
            busy_            = true;
            const auto weak  = weak_from_this();
            const auto guard = [weak, request] {
                const auto self = weak.lock();
                return self && self->epoch_ == request.epoch && request.allowed()
                    && self->clock_() - request.created <= 2000;
            };
            start_(request.peer, request.packet, guard, [weak, epoch = request.epoch](bool ok) {
                if (const auto self = weak.lock()) {
                    self->busy_ = false;
                    if (!ok && self->epoch_ == epoch) {
                        self->invalidate();
                        self->failed_();
                    }
                    self->pump();
                }
            });
        }
        pumping_ = false;
    }
    Start                         start_;
    std::function<std::int64_t()> clock_;
    std::function<void()>         failed_;
    std::deque<Request>           pending_;
    std::uint64_t                 epoch_ = 0;
    bool                          busy_ = false, pumping_ = false;
};
}
#endif
