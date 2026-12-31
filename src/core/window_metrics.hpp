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

#include <cmath>

namespace bamboo::detail {

struct WindowMetrics {
    float width = 1.0f;  // logical size the UI is laid out in
    float height = 1.0f;
    float scale = 1.0f;  // framebuffer pixels per logical unit
};

// Logical size and pixel density of a window. The invariant is that
// logical * scale rounds back to the framebuffer on both axes: the renderer
// sizes its targets that way, and a target one pixel larger than the surface is
// rejected by the GPU.
//
// With a fractional scale the compositor truncates the framebuffer, so neither
// the window size (427 * 1.5 = 640.5 for 640 pixels) nor the width ratio
// (961 / 641 = 1.4992) is exact. The reported content scale is, when it explains
// the framebuffer; X11 and Windows report one that does not, because there the
// window size is already in pixels, and keep using the ratio.
inline WindowMetrics window_metrics(int window_w, int window_h, int fb_w, int fb_h,
                                    float content_scale) {
    WindowMetrics m;
    m.width = float(window_w > 0 ? window_w : 1);
    m.height = float(window_h > 0 ? window_h : 1);
    if (window_w <= 0 || window_h <= 0 || fb_w <= 0 || fb_h <= 0) {
        // Minimized windows can report no framebuffer: keep the last known DPI.
        m.scale = content_scale > 0.0f ? content_scale : 1.0f;
        return m;
    }
    const auto explains = [&](int window, int fb) {
        return std::fabs(float(window) * content_scale - float(fb)) < 1.0f;
    };
    m.scale = content_scale > 0.0f && explains(window_w, fb_w) &&
                      explains(window_h, fb_h)
                  ? content_scale
                  : float(fb_w) / float(window_w);
    m.width = float(fb_w) / m.scale;
    m.height = float(fb_h) / m.scale;
    return m;
}

} // namespace bamboo::detail
