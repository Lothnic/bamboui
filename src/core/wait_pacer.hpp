// Copyright 2026 BamboUI Contributors
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <algorithm>

namespace bamboo::detail {

// A timed OS wait returns late, by tens of microseconds on one machine and by
// half a millisecond on another. Frame deadlines are relative to the previous
// frame, so that delay would lower the frame rate. The event loop therefore
// wakes early and polls until the deadline, which costs CPU for as long as it
// lasts. This class measures the real delay and keeps the early wake-up that
// short.
class WaitPacer {
public:
    static constexpr double kMinMargin = 0.00005;
    static constexpr double kMaxMargin = 0.0010;

    // Seconds to ask the OS for when the next deadline is `timeout` away.
    // Zero means poll: the deadline is closer than the OS can wake up for.
    [[nodiscard]] double wait_for(double timeout) const {
        return timeout > m_margin ? timeout - m_margin : 0.0;
    }

    // Reports a finished wait. One that ended early was woken by an event and
    // says nothing about the delay.
    void observe(double requested, double elapsed) {
        if (requested <= 0.0 || elapsed < requested) return;
        // The headroom covers jitter, and lets a steady delay be met exactly.
        const double late = std::min((elapsed - requested) * 1.25, kMaxMargin);
        // Rise fast and fall slowly: a late frame is worse than a short poll.
        m_margin += (late - m_margin) * (late > m_margin ? 0.25 : 0.05);
        m_margin = std::clamp(m_margin, kMinMargin, kMaxMargin);
    }

    [[nodiscard]] double margin() const { return m_margin; }

private:
    double m_margin = kMaxMargin; // safe until the first waits are measured
};

} // namespace bamboo::detail
