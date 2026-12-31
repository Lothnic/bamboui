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

// Runtime performance contract tests: steady-state CSS sampling and motion
// polling must not allocate per node/frame, and the packed Node dropped the
// per-node paint capture into host side storage.

#include <bamboo/anim/AnimClip.hpp>
#include <bamboo/anim/CssEffect.hpp>
#include <bamboo/anim/anim.hpp>
#include <bamboo/core/frame.hpp>
#include <bamboo/ui/element.hpp>
#include <bamboo/ui/style.hpp>

#include "core/wait_pacer.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <new>
#include <sstream>
#include <string>
#include <string_view>

namespace {
bool g_counting = false;
size_t g_allocs = 0;
int g_failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        ++g_failures;
        std::printf("FAIL: %s\n", what);
    }
}

std::string read_file(const std::string& path) {
    std::ifstream stream(path, std::ios::binary);
    std::ostringstream out;
    out << stream.rdbuf();
    return out.str();
}

// Runs 60 Hz frames against an OS wait that returns `late` seconds late.
// `poll` is the time the last second spent polling, `missed` the number of its
// waits that ended after the deadline.
struct Pacing {
    double poll = 0.0;
    int missed = 0;
};

Pacing pace(bamboo::detail::WaitPacer& pacer, double late) {
    Pacing out;
    for (int frame = 0; frame < 180; ++frame) {
        const double timeout = 1.0 / 60.0;
        const double requested = pacer.wait_for(timeout);
        const double elapsed = requested + late;
        pacer.observe(requested, elapsed);
        if (frame < 120) continue;
        out.poll += std::max(0.0, timeout - elapsed);
        if (elapsed > timeout + 1e-9) ++out.missed;
    }
    return out;
}

// The loop polls between waking up and the deadline, so an early wake-up of
// 1 ms per frame alone costs 6% of a core. It must follow the measured delay.
void check_wait_pacer() {
    using bamboo::detail::WaitPacer;
    {
        WaitPacer pacer;
        check(pacer.wait_for(0.0005) == 0.0, "a new pacer keeps the full margin");
        const Pacing precise = pace(pacer, 0.00006);
        check(precise.missed == 0, "a precise timer keeps 60 Hz");
        check(precise.poll < 0.002, "a precise timer barely polls");
        const double before = pacer.margin();
        pacer.observe(0.010, 0.002);
        pacer.observe(0.0, 0.004);
        check(pacer.margin() == before, "an event wake-up or a poll is not a delay");
        // The delay grows, for example when the CPU enters deeper idle states.
        const Pacing slower = pace(pacer, 0.0004);
        check(slower.missed == 0, "the margin follows a growing delay");
        check(slower.poll < 0.01, "a slower timer polls no longer than it must");
    }
    WaitPacer pacer;
    pace(pacer, 0.02);
    check(pacer.margin() <= WaitPacer::kMaxMargin, "a stall cannot grow the margin");
}
} // namespace

void* operator new(size_t size) {
    if (g_counting) ++g_allocs;
    void* p = std::malloc(size ? size : 1);
    if (!p) throw std::bad_alloc();
    return p;
}
void* operator new[](size_t size) { return ::operator new(size); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }
void operator delete[](void* p, size_t) noexcept { std::free(p); }

int main() {
    using namespace bamboo;
    check_wait_pacer();
    std::string error;
    const std::string root = BAMBOO_SOURCE_DIR;
    auto filter_clip = anim::parse_clip(
        read_file(root + "/animations/global/css/filter_grade_cycle.json"), &error);
    auto pulse_clip = anim::parse_clip(
        read_file(root + "/animations/global/css/pulse_soft.json"), &error);
    check(filter_clip && filter_clip->css, "filter clip parses");
    check(pulse_clip && pulse_clip->css, "pulse clip parses");
    if (!filter_clip || !pulse_clip) return 1;

    Style style;
    style.bg = Color{20, 24, 30, 255};
    style.anim_offset_x = 1.0f;
    anim::CssLayer layer{filter_clip->css.get(), 450.0, false, nullptr};
    // Warm any lazily initialised tables outside the measured region.
    (void)anim::apply_css_layers_paint_only_into(std::span<const anim::CssLayer>(&layer, 1),
                                                 style);
    Style scratch = style;
    g_allocs = 0;
    g_counting = true;
    for (int i = 0; i < 30; ++i) {
        layer.local_time_ms = 120.0 + double(i) * 16.0;
        (void)anim::apply_css_layers_paint_only_into(
            std::span<const anim::CssLayer>(&layer, 1), style);
        anim::CssLayer pulse{pulse_clip->css.get(), 300.0 + double(i) * 20.0, false, nullptr};
        const anim::CssTimelineResult res = anim::apply_css_layers_paint_only(
            std::span<const anim::CssLayer>(&pulse, 1), scratch);
        scratch = res.style;
    }
    g_counting = false;
    const size_t paint_allocs = g_allocs;
    std::printf("css paint-only sampling allocs / 60 samples: %zu\n", paint_allocs);
    check(paint_allocs == 0, "apply_css_layers_paint_only_into + paint_only are alloc-free");

    // Motion runtime polling: sample a looping paint-only CSS clip every frame.
    Anim anim;
    anim.set_live(true);
    double now = 100.0;
    anim.set_clock([&now] { return now; });
    const AnimStep step =
        anim.motion("global", "perf", "global/css/filter_grade_cycle", true);
    check(!step.key().empty(), "paint-only CSS player created");
    anim.tick();
    (void)anim.sample(step.key());
    g_allocs = 0;
    g_counting = true;
    for (int i = 0; i < 60; ++i) {
        now += 1.0 / 60.0;
        anim.tick();
        const AnimStep frame = anim.sample(step.key());
        check(frame.clip() != nullptr, "frame sample has clip");
    }
    g_counting = false;
    const size_t motion_allocs = g_allocs;
    std::printf("motion poll allocs / 60 frames: %zu\n", motion_allocs);
    check(motion_allocs == 0, "motion tick + sample are alloc-free");

    // Recycled nodes keep their hover box, so rebuilding a hoverable list is
    // free, and a slot reused by a plain node must not look hoverable.
    Frame frame;
    detail::set_frame(&frame);
    Style hover;
    hover.bg = Color{1, 2, 3, 255};
    auto build = [&](bool hoverable) {
        frame.begin(100.0f, 100.0f, 1);
        for (int i = 0; i < 32; ++i) {
            Element el = div();
            if (hoverable) el.hover_style(hover);
        }
    };
    build(true);
    g_allocs = 0;
    g_counting = true;
    for (int i = 0; i < 60; ++i) build(true);
    g_counting = false;
    std::printf("hover rebuild allocs / 60 frames: %zu\n", g_allocs);
    check(g_allocs == 0, "rebuilding nodes with a hover style is alloc-free");
    const NodeId last = NodeId(frame.node_count() - 1);
    check(frame.node(last).has_hover_style && frame.node(last).hover_style->bg.b == 3,
          "hover style survives a rebuild");
    build(false);
    check(!frame.node(last).has_hover_style, "a recycled node drops its hover style");
    detail::set_frame(nullptr);

    std::printf("sizeof(Style)=%zu sizeof(Node)=%zu\n", sizeof(Style), sizeof(Node));
    // MSVC's std::function and containers are larger, so its Node is about 5800
    // bytes against 5024 on libstdc++. One more inline Style exceeds the bound.
    check(sizeof(Node) < 5900, "Node keeps paint capture and hover style out of its inline footprint");

    if (g_failures == 0) {
        std::printf("perf pacing tests: all checks passed\n");
        return 0;
    }
    std::printf("perf pacing tests: %d failure(s)\n", g_failures);
    return 1;
}
