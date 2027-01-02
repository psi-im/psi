// Copyright (c) 2026 Sergei Ilinykh
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>

namespace Mattermost {

// Coordinates may be pixels or terminal lines. Positive means towards the tail.
// The host owns frame scheduling and applies relative deltas to its current
// anchor, so a prepend or height correction never becomes part of the velocity.
class ScrollMomentum {
public:
    using Time = std::int64_t;
    static Time nowMs()
    {
        using namespace std::chrono;
        return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
    }

    static constexpr int DurationMs = 126;
    struct Plan {
        int direction = 0;
        int screens = 1;
        int rows = 10;
    };

    void stop()
    {
        distance = applied = 0;
        speed = remaining = 0;
    }

    int pendingDelta() const { return distance - applied; }

    bool impulse(int delta, int low, int high, Time now = nowMs())
    {
        const int carry = pendingDelta();
        const double total = double(delta) + ((carry > 0) == (delta > 0) ? carry : 0);
        distance = int(std::clamp(total, double(low), double(high)));
        applied = 0;
        advance(0, now);
        return distance != 0;
    }

    int advance(double progress, Time now = nowMs())
    {
        // QScroller default OutQuad position curve and its linear velocity.
        const double t = 1 - std::clamp(progress, 0.0, 1.0);
        const int next = int(std::round(distance * (1 - t * t)));
        const int step = next - applied;
        applied = next;
        remaining = std::abs(double(distance) - applied);
        speed = distance * 2000.0 / DurationMs * t;
        sampled = now;
        return step;
    }

    // Flickable and precision trackpads already integrate native motion.
    void observe(double velocity, double deceleration, Time now = nowMs())
    {
        stop();
        sampled = now;
        speed = velocity;
        remaining = deceleration > 0 ? velocity * velocity / (2 * deceleration)
                                     : std::abs(velocity) * 0.25;
    }

    void recordLatency(Time elapsed)
    {
        if (elapsed >= 10)
            latency += (std::min<Time>(elapsed, 800) - latency) / 4;
    }

    Plan plan(int extent, int visible, Time now = nowMs()) const
    {
        if (extent <= 0 || visible <= 0 || !speed || now - sampled > 160)
            return {};
        const double travel = std::min(remaining, std::abs(speed) * (latency + 80) / 1000);
        const int screens = std::clamp(int(std::round(std::min(5.0, travel / extent))) + 1, 1, 6);
        return {speed < 0 ? -1 : 1, screens, std::clamp(std::min(visible, 100) * screens, 10, 100)};
    }

    // Expand transport only. Stop at the first cached island beyond the gap
    // so an older hole cannot take priority over a nearer missing run.
    template<class Range, class Available>
    static Range demand(Range desired, Range visible, int count, Plan p, Available ready)
    {
        if (!p.direction || p.screens <= 1 || !visible.isValid() || !desired.isValid())
            return desired;
        for (int i = visible.first; i <= visible.last; ++i)
            if (!ready(i))
                return desired;
        const int edge = p.direction < 0 ? visible.first : visible.last;
        int i = edge;
        int missing = 0;
        const int trigger = std::min(100, p.screens * visible.count());
        while (missing < p.rows) {
            i += p.direction;
            if (i < 0 || i >= count)
                break;
            if (ready(i)) {
                if (missing || std::abs(i - edge) >= trigger)
                    break;
                continue;
            }
            ++missing;
            desired.first = std::min(desired.first, i);
            desired.last = std::max(desired.last, i);
        }
        return desired;
    }

private:
    int distance = 0;
    int applied = 0;
    double speed = 0;
    double remaining = 0;
    double latency = 220;
    Time sampled = 0;
};

} // namespace Mattermost
