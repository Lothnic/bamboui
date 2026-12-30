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

// Slider tests: value/range logic, formatting/ticks, theme/style resolution,
// manifest/registry state integration, stable keys, geometry alignment, pointer
// drag/click/rebuild, keyboard/wheel/double-click/disabled, styles and chaining.

#include <bamboo/component/registry.hpp>
#include <bamboo/components/slider/SliderApi.hpp>
#include <bamboo/components/slider/SliderLogic.hpp>
#include <bamboo/components/slider/SliderSyntax.hpp>
#include <bamboo/core/app.hpp>
#include <bamboo/core/frame.hpp>
#include <bamboo/core/state.hpp>
#include <bamboo/ui/layout.hpp>
#include <bamboo/ui/theme.hpp>

#if defined(__has_include) && __has_include(<GLFW/glfw3.h>)
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#else
// GLFW key/action/mod constants are part of the public callback contract; keep
// the test buildable on native Windows runners without GLFW headers installed.
#define GLFW_KEY_TAB 258
#define GLFW_KEY_RIGHT 262
#define GLFW_KEY_LEFT 263
#define GLFW_KEY_PAGE_UP 266
#define GLFW_KEY_PAGE_DOWN 267
#define GLFW_KEY_HOME 268
#define GLFW_KEY_END 269
#define GLFW_KEY_A 65
#define GLFW_PRESS 1
#define GLFW_REPEAT 2
#define GLFW_MOD_SHIFT 0x0001
#endif

#include "input/input.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

using namespace bamboo;
using namespace bamboo::slider;

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        ++g_failures;
        std::printf("FAIL: %s\n", what);
    }
}

bool near(double a, double b, double eps = 1e-3) { return std::fabs(a - b) <= eps; }

bool same_color(Color a, Color b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

class TestUi : public Ui {
public:
    TestUi() : m_theme(Theme::dark()) {}

    Theme& theme() override { return m_theme; }
    ComponentRegistry& components() override { return m_registry; }
    float scale() const override { return 1.0f; }
    float width() const override { return 1000.0f; }
    float height() const override { return 600.0f; }
    void request_repaint() override {}
    void show_overlay(std::string, const Props&, float, float) override {}
    void hide_overlay() override {}

    void use_theme(const Theme& theme) {
        m_theme = theme;
        Theme::set(theme);
    }

    void request_focus(std::string key) override { focused_key = std::move(key); }
    bool surface_focused(std::string_view key) const override {
        return !focused_key.empty() && focused_key == key;
    }

    std::string focused_key{};

private:
    Theme m_theme;
    ComponentRegistry m_registry;
};

NodeId find_key(const Frame& frame, std::string_view key) {
    for (NodeId id = 0; id < NodeId(frame.node_count()); ++id) {
        if (frame.node(id).key == key) return id;
    }
    return kInvalidNode;
}

Rect node_rect(const Frame& frame, NodeId id) {
    return id == kInvalidNode ? Rect{} : frame.node(id).rect;
}

NodeId mount(Frame& frame, TestUi& ui, uint32_t& gen, const SliderProps& props,
             const SliderProps* second = nullptr, float w = 500.0f, float h = 300.0f) {
    frame.begin(w, h, ++gen);
    detail::set_frame(&frame);
    Element col = div().flex_col().items_start();
    Element root = slider::build(props, ui);
    const NodeId first = root.id();
    col.child(root);
    if (second) col.child(slider::build(*second, ui));
    frame.append(frame.root(), col.id());
    layout::compute(frame, frame.root(), w, h, 1.0f);
    return first;
}

NodeId mount_no_ui(Frame& frame, TestUi& ui, uint32_t& gen, const SliderProps& props,
                   float w = 500.0f, float h = 300.0f) {
    (void)ui;
    frame.begin(w, h, ++gen);
    detail::set_frame(&frame);
    Element col = div().flex_col().items_start();
    Element root = slider::build(props);
    const NodeId id = root.id();
    col.child(root);
    frame.append(frame.root(), col.id());
    layout::compute(frame, frame.root(), w, h, 1.0f);
    return id;
}

struct CallLog {
    int starts = 0;
    int changes = 0;
    int ends = 0;
    int commits = 0;
    std::vector<float> start_values;
    std::vector<float> change_values;
    std::vector<float> end_values;
    std::vector<float> commit_values;
    std::vector<std::pair<float, float>> range_starts;
    std::vector<std::pair<float, float>> range_changes;
    std::vector<std::pair<float, float>> range_ends;
    std::vector<std::pair<float, float>> range_commits;
};

void wire_callbacks(SliderProps& p, CallLog& log) {
    p.on_change_start = [&log](float v) {
        ++log.starts;
        log.start_values.push_back(v);
    };
    p.on_change = [&log](float v) {
        ++log.changes;
        log.change_values.push_back(v);
    };
    p.on_change_end = [&log](float v) {
        ++log.ends;
        log.end_values.push_back(v);
    };
    p.on_commit = [&log](float v) {
        ++log.commits;
        log.commit_values.push_back(v);
    };
}

void wire_range_callbacks(SliderProps& p, CallLog& log) {
    p.on_range_change_start = [&log](float a, float b) {
        ++log.starts;
        log.range_starts.emplace_back(a, b);
    };
    p.on_range_change = [&log](float a, float b) {
        ++log.changes;
        log.range_changes.emplace_back(a, b);
    };
    p.on_range_change_end = [&log](float a, float b) {
        ++log.ends;
        log.range_ends.emplace_back(a, b);
    };
    p.on_range_commit = [&log](float a, float b) {
        ++log.commits;
        log.range_commits.emplace_back(a, b);
    };
}

void test_logic_values() {
    SliderProps p;
    p.value = 125.0f;
    p.max = 50.0f;
    p.step = 10.0f;
    const SliderProps resolved = logic::resolve(p);
    check(resolved.value == 50.0f, "resolve clamps value to max");
    check(logic::fraction(resolved) == 1.0f, "fraction at max == 1");
    check(logic::value_at(resolved, 0.44f) == 20.0f, "value_at snaps to step (existing)");

    SliderProps swapped;
    swapped.min = 100.0f;
    swapped.max = 0.0f;
    swapped.value = 30.0f;
    const SliderProps sres = logic::resolve(swapped);
    check(sres.min == 0.0f && sres.max == 100.0f && sres.value == 30.0f,
          "resolve swaps min > max and keeps value");
    SliderProps equal;
    equal.min = 5.0f;
    equal.max = 5.0f;
    equal.value = 5.0f;
    const SliderProps eres = logic::resolve(equal);
    check(eres.min == 5.0f && eres.max == 6.0f, "resolve expands min == max safely");

    SliderProps compact;
    compact.compact = true;
    const SliderProps cres = logic::resolve(compact);
    check(cres.width == 180.0f && cres.height == 22.0f &&
              cres.track_height == 3.0f && cres.thumb_size == 12.0f,
          "compact scales legacy default geometry");
    check(logic::resolve(cres).width == 180.0f, "compact resolve is idempotent");

    SliderProps neg;
    neg.min = -100.0f;
    neg.max = -50.0f;
    neg.value = -75.0f;
    neg.step = 5.0f;
    const SliderProps nres = logic::resolve(neg);
    check(near(logic::fraction(nres), 0.5f), "negative range fraction");
    check(logic::value_at(nres, 0.5f) == -75.0f, "negative range value_at");
    check(logic::snap_value(nres, -62.3f) == -60.0f, "negative range snap");
    check(logic::value_at(nres, 0.0f) == -100.0f && logic::value_at(nres, 1.0f) == -50.0f,
          "range endpoints reachable");

    SliderProps cont;
    cont.min = 0.0f;
    cont.max = 1.0f;
    cont.step = 0.0f;
    const SliderProps contres = logic::resolve(cont);
    check(near(logic::pointer_value(contres, 0.5f), 0.5f, 1e-4f),
          "continuous step=0 maps pointer without snapping");
    check(near(logic::value_at(contres, 0.3f), 0.3f),
          "continuous value_at preserves fraction");

    SliderProps fine;
    fine.min = 0.0f;
    fine.max = 1.0f;
    fine.step = 0.1f;
    const SliderProps fines = logic::resolve(fine);
    check(near(logic::snap_value(fines, 0.34f), 0.3f, 1e-5f),
          "float step precision snaps to 0.3");
    check(near(logic::value_at(fines, 0.44f), 0.4f, 1e-5f), "float step value_at");
    check(near(logic::step_value(fines, 0.3f, 1), 0.4f, 1e-5f),
          "step_value moves one grid step");
    check(near(logic::step_value(fines, 0.0f, -1), 0.0f), "step_value clamps min");
    check(near(logic::step_value(fines, 1.0f, 1), 1.0f), "step_value clamps max");

    SliderProps g;
    g.width = 200.0f;
    g.height = 28.0f;
    g.thumb_size = 16.0f;
    g.step = 0.0f;
    const SliderProps gs = logic::resolve(g);
    check(near(logic::pointer_fraction(gs, 8.0f / 200.0f), 0.0f, 1e-4f),
          "pointer at min thumb centre maps to min fraction");
    check(near(logic::pointer_fraction(gs, 192.0f / 200.0f), 1.0f, 1e-4f),
          "pointer at max thumb centre maps to max fraction");
    check(near(logic::visual_fraction(gs, 0.0f), 8.0f / 200.0f, 1e-4f),
          "min thumb centre axis fraction includes inset");
    check(near(logic::visual_fraction(gs, 50.0f), 0.5f, 1e-4f),
          "mid thumb centre at midpoint");
    check(near(logic::visual_fraction(gs, 50.0f) * 200.0f, 100.0f, 1e-3f),
          "visual fraction converts to centre px");

    SliderProps inv = gs;
    inv.inverted = true;
    check(near(logic::visual_fraction(inv, 0.0f), 192.0f / 200.0f, 1e-4f),
          "inverted horizontal puts min at right");
    check(near(logic::pointer_fraction(inv, 8.0f / 200.0f), 1.0f, 1e-4f),
          "inverted horizontal left edge maps to max");
    SliderProps rtl = gs;
    rtl.rtl = true;
    check(near(logic::visual_fraction(rtl, 0.0f), 192.0f / 200.0f, 1e-4f),
          "rtl horizontal puts min at right");
    SliderProps invrtl = rtl;
    invrtl.inverted = true;
    check(near(logic::visual_fraction(invrtl, 0.0f), 8.0f / 200.0f, 1e-4f),
          "rtl + inverted cancels back to LTR");
    SliderProps vert = gs;
    vert.orientation = SliderOrientation::Vertical;
    vert.width = 28.0f;
    vert.height = 200.0f;
    vert = logic::resolve(vert);
    check(near(logic::visual_fraction(vert, 0.0f), 192.0f / 200.0f, 1e-4f),
          "vertical min at bottom (thumb centre)");
    check(near(logic::visual_fraction(vert, 100.0f), 8.0f / 200.0f, 1e-4f),
          "vertical max at top (thumb centre)");
    check(near(logic::pointer_fraction(vert, 1.0f - 54.0f / 200.0f), 0.75f, 1e-3f),
          "vertical pointer maps thumb centre to matching fraction");
    SliderProps vinv = vert;
    vinv.inverted = true;
    check(near(logic::visual_fraction(vinv, 0.0f), 8.0f / 200.0f, 1e-4f),
          "inverted vertical puts min at top");
    check(near(logic::pointer_fraction(vinv, 1.0f - 146.0f / 200.0f), 0.75f, 1e-3f),
          "inverted vertical pointer flips");
}

void test_logic_range() {
    SliderProps p;
    p.range = true;
    p.min = 0.0f;
    p.max = 100.0f;
    p.step = 10.0f;
    p.min_separation = 10.0f;
    p.value = 80.0f;
    p.upper_value = 20.0f;
    const SliderProps r = logic::resolve(p);
    check(r.value == 20.0f && r.upper_value == 80.0f, "range resolve swaps crossing props");

    SliderProps pinched = p;
    pinched.value = 45.0f;
    pinched.upper_value = 50.0f;
    const SliderProps pr = logic::resolve(pinched);
    check(pr.upper_value - pr.value >= 10.0f - 1e-3f, "range resolve enforces min separation");

    logic::SliderRange cur{20.0f, 80.0f};
    auto low = logic::set_range_lower(r, cur, 95.0f);
    check(low.lower <= 70.0f + 1e-3f && low.upper == 80.0f,
          "set_range_lower cannot cross upper - separation");
    check(near(low.lower, 70.0f, 1e-3f), "set_range_lower aligns block to step grid");
    auto high = logic::set_range_upper(r, cur, 5.0f);
    check(high.upper >= 30.0f - 1e-3f && high.lower == 20.0f,
          "set_range_upper cannot cross lower + separation");
    check(near(high.upper, 30.0f, 1e-3f), "set_range_upper aligns block to step grid");
    auto same = logic::set_range_lower(r, cur, 20.0f);
    check(same.lower == 20.0f && same.upper == 80.0f, "range unchanged result");

    SliderProps z = r;
    z.min_separation = 0.0f;
    auto collapsed = logic::set_range_lower(z, cur, 80.0f);
    check(collapsed.lower == 80.0f && collapsed.upper == 80.0f,
          "zero separation allows thumbs to meet");

    SliderProps defaults = p;
    defaults.range = false;
    check(logic::reset_value(defaults) == 50.0f, "single default reset is midpoint");
    SliderProps custom = defaults;
    custom.reset_value = 75.0f;
    check(logic::reset_value(custom) == 75.0f, "single custom reset_value");
    SliderProps rr = r;
    const logic::SliderRange rrreset = logic::reset_range(rr);
    check(rrreset.lower == 0.0f && rrreset.upper == 100.0f, "range default reset full range");
    rr.reset_value = 10.0f;
    rr.reset_upper_value = 90.0f;
    const logic::SliderRange rrc = logic::reset_range(rr);
    check(rrc.lower == 10.0f && rrc.upper == 90.0f, "range custom reset values");
}

void test_logic_format_ticks() {
    SliderProps p;
    p.min = 0.0f;
    p.max = 1.0f;
    p.step = 0.1f;
    check(logic::value_decimals(p) == 1, "auto decimals from step 0.1");
    check(logic::format_value(p, 0.3f) == "0.3", "auto format trims trailing zeros");
    p.prefix = "$";
    p.suffix = " USD";
    check(logic::format_value(p, 0.5f) == "$0.5 USD", "prefix/suffix wrap formatted value");
    p.decimals = 2;
    check(logic::format_value(p, 0.5f) == "$0.50 USD", "explicit decimals preserved");
    p.decimals = -1;
    p.value_format = "%.1f%%";
    check(logic::format_value(p, 0.25f).find('%') != std::string::npos &&
              logic::format_value(p, 0.25f).find("$") == 0,
          "printf style value_format used");
    p.value_format.clear();
    p.prefix.clear();
    p.suffix.clear();
    p.format_value = [](float v) { return std::string("V=") + std::to_string(int(v * 10)); };
    check(logic::format_value(p, 0.4f) == "V=4", "typed formatter callback wins");

    SliderProps ints;
    ints.min = 0.0f;
    ints.max = 100.0f;
    ints.step = 1.0f;
    check(logic::format_value(ints, 42.0f) == "42", "integer step formats without decimals");
    ints.decimals = 0;
    check(logic::format_value(ints, 42.4f) == "42", "explicit decimals=0 rounds");

    const auto parsed = logic::parse_ticks_csv("0:Min, 50 = Mid, 100, , bad");
    check(parsed.size() == 3, "ticks CSV parses values and labels");
    check(parsed[0].value == 0.0f && parsed[0].label == "Min", "tick label after colon");
    check(parsed[1].value == 50.0f && parsed[1].label == "Mid", "tick label after equals");
    check(parsed[2].value == 100.0f && parsed[2].label.empty(), "tick without label");
    check(logic::format_tick_label(ints, parsed[0]) == "Min", "explicit tick label wins");
    check(logic::format_tick_label(ints, parsed[2]) == "100", "tick label formats value");

    SliderProps t;
    t.min = 0.0f;
    t.max = 10.0f;
    t.show_ticks = true;
    auto autos = logic::resolve_ticks(t);
    check(autos.size() == 5, "show_ticks auto generates 5 ticks");
    check(autos.front().value == 0.0f && autos.back().value == 10.0f,
          "auto ticks include endpoints");
    t.tick_count = 3;
    autos = logic::resolve_ticks(t);
    check(autos.size() == 3 && near(autos[1].value, 5.0f), "tick_count controls auto marks");
    t.ticks = {SliderTick{2.0f, "a"}, SliderTick{8.0f, "b"}};
    t.show_ticks = false;
    auto custom = logic::resolve_ticks(t);
    check(custom.size() == 2 && custom[1].label == "b",
          "custom ticks draw even when show_ticks is false");
}

void test_style_resolution() {
    const Theme dark = Theme::dark();
    const Theme light = Theme::light();
    const SliderStyle s{};
    const logic::ResolvedStyle d = logic::resolve_style(s, dark, false);
    check(same_color(d.track.base.background, dark.surface_alt),
          "track default background = theme.surface_alt");
    check(same_color(d.track.base.border_color, dark.border),
          "track default border = theme.border");
    check(near(d.track.base.border_width, 0.0f), "track border width default 0");
    check(same_color(d.fill.base.background, dark.primary),
          "fill default background = theme.primary");
    check(same_color(d.thumb.base.background, dark.fg), "thumb default background = theme.fg");
    check(same_color(d.thumb.base.border_color, dark.border),
          "thumb default border = theme.border");
    check(near(d.thumb.base.border_width, 1.0f), "thumb default border width 1");
    check(d.thumb.hover.has_border_color &&
              same_color(d.thumb.hover.border_color, dark.primary),
          "thumb hover default border = theme.primary");
    check(d.thumb.press.has_background &&
              same_color(d.thumb.press.background, dark.primary),
          "thumb press default background = theme.primary");
    check(d.focus_ring.base.has_border_color &&
              same_color(d.focus_ring.base.border_color, dark.primary),
          "focus ring default color = theme.primary");
    check(near(d.focus_ring.base.border_width, 2.0f) && near(d.focus_ring_offset, 3.0f),
          "focus ring default width/offset");
    check(near(d.disabled_opacity, 0.55f), "disabled opacity default 0.55");
    check(same_color(d.label.base.text_color, dark.fg), "label text theme.fg");
    check(same_color(d.description.base.text_color, dark.fg_muted),
          "description text theme.fg_muted");
    check(same_color(d.value.base.text_color, dark.fg), "value readout theme.fg");
    check(same_color(d.bubble.base.background, dark.surface), "bubble bg theme.surface");
    check(same_color(d.bubble.base.border_color, dark.border), "bubble border theme.border");
    check(same_color(d.bubble.base.text_color, dark.fg), "bubble text theme.fg");
    check(same_color(d.ticks.base.background, dark.fg_muted), "ticks theme.fg_muted");
    check(same_color(d.tick_labels.base.text_color, dark.fg_muted),
          "tick labels theme.fg_muted");

    const logic::ResolvedStyle oval =
        logic::resolve_style(s, dark, false, 6.0f, 18.0f, SliderShape::Oval, -1.0f);
    check(near(oval.track.base.radius.tl, 3.0f) && near(oval.thumb.base.radius.tl, 9.0f),
          "oval radii track/thumb = half size");
    const logic::ResolvedStyle cube =
        logic::resolve_style(s, dark, false, 6.0f, 18.0f, SliderShape::Cube, 3.0f);
    check(near(cube.track.base.radius.tl, 3.0f) && near(cube.thumb.base.radius.tl, 3.0f),
          "cube radii use explicit radius");

    const logic::ResolvedStyle l = logic::resolve_style(s, light, false);
    check(same_color(l.track.base.background, light.surface_alt) &&
              !same_color(l.track.base.background, dark.surface_alt),
          "light track background adapts");
    check(same_color(l.thumb.base.background, light.fg) &&
              !same_color(l.thumb.base.background, dark.fg),
          "light thumb background adapts");
    check(same_color(l.fill.base.background, light.primary), "light fill primary token");
    check(same_color(l.bubble.base.background, light.surface), "light bubble surface");

    const logic::ResolvedStyle c = logic::resolve_style(s, dark, true);
    check(near(c.label_font_size, 11.0f) && near(c.description_font_size, 10.0f) &&
              near(c.value_font_size, 11.0f) && near(c.tick_label_font_size, 9.0f) &&
              near(c.bubble_font_size, 10.0f) && near(c.bubble_padding_x, 6.0f) &&
              near(c.bubble_padding_y, 3.0f) && near(c.tick_length, 4.0f) &&
              near(c.focus_ring_offset, 2.0f) && near(c.focus_ring_width, 1.5f),
          "compact scales text/tick/bubble/focus defaults");

    SliderStyle custom;
    custom.track_background = "#112233";
    custom.track_border_color = "primary";
    custom.track_border_width = 2.0f;
    custom.track_radius = 4.0f;
    custom.fill_background = "success";
    custom.thumb_background = "#ff0000";
    custom.thumb_hover_background = "primary";
    custom.thumb_hover_border_color = "danger";
    custom.thumb_press_background = "#000000";
    custom.thumb_press_border_color = "success";
    custom.thumb_border_width = 3.0f;
    custom.thumb_radius = 5.0f;
    custom.focus_ring_border_color = "fg_muted";
    custom.focus_ring_width = 4.0f;
    custom.focus_ring_offset = 2.0f;
    custom.focus_ring_radius = 9.0f;
    custom.disabled_opacity = 0.4f;
    custom.bubble_padding_x = 12.0f;
    custom.bubble_padding_y = 7.0f;
    custom.bubble_font_size = 15.0f;
    custom.tick_thickness = 3.0f;
    custom.tick_length = 8.0f;
    custom.label_font_size = 17.0f;
    custom.description_font_size = 14.0f;
    custom.value_font_size = 16.0f;
    const logic::ResolvedStyle r = logic::resolve_style(custom, dark, false);
    check(same_color(r.track.base.background, rgb(0x112233)) &&
              same_color(r.track.base.border_color, dark.primary) &&
              near(r.track.base.border_width, 2.0f) && near(r.track.base.radius.tl, 4.0f),
          "custom track flat fields resolve");
    check(same_color(r.fill.base.background, dark.success), "custom fill token resolves");
    check(same_color(r.thumb.base.background, rgb(0xff0000)) &&
              near(r.thumb.base.radius.tl, 5.0f) && near(r.thumb.base.border_width, 3.0f),
          "custom thumb flat fields resolve");
    check(same_color(r.thumb.hover.background, dark.primary) &&
              same_color(r.thumb.hover.border_color, dark.danger),
          "custom thumb hover fields resolve");
    check(same_color(r.thumb.press.background, rgb(0x000000)) &&
              same_color(r.thumb.press.border_color, dark.success),
          "custom thumb press fields resolve");
    check(same_color(r.focus_ring.base.border_color, dark.fg_muted) &&
              near(r.focus_ring.base.border_width, 4.0f) &&
              near(r.focus_ring.base.radius.tl, 9.0f),
          "custom focus ring fields resolve");
    check(near(r.disabled_opacity, 0.4f) && near(r.bubble_padding_x, 12.0f) &&
              near(r.bubble_padding_y, 7.0f) && near(r.bubble_font_size, 15.0f) &&
              near(r.tick_thickness, 3.0f) && near(r.tick_length, 8.0f) &&
              near(r.label_font_size, 17.0f) && near(r.description_font_size, 14.0f) &&
              near(r.value_font_size, 16.0f) && near(r.focus_ring_offset, 2.0f),
          "custom sizing fields resolve");

    SliderStyle bad;
    bad.track_background = "nope";
    bad.thumb_background = "#xyz";
    bad.bubble_background = "unknown-token";
    const logic::ResolvedStyle br = logic::resolve_style(bad, dark, false);
    check(same_color(br.track.base.background, dark.surface_alt) &&
              same_color(br.thumb.base.background, dark.fg) &&
              same_color(br.bubble.base.background, dark.surface),
          "invalid style colours fall back to theme");
    check(same_color(logic::resolve_color("#abc", colors::black, dark), rgb(0xaabbcc)) &&
              same_color(logic::resolve_color("primary", colors::black, light), light.primary) &&
              same_color(logic::resolve_color("none", colors::black, dark),
                         colors::transparent),
          "resolve_color hex/theme/transparent");

    SliderStyle ext;
    ext.thumb.corners = CornerRadii{1.0f, 2.0f, 3.0f, 4.0f};
    ext.thumb.shadow_layers = std::vector<ShadowLayer>{
        ShadowLayer{0.0f, 8.0f, 24.0f, -2.0f, colors::transparent},
        ShadowLayer{0.0f, 2.0f, 4.0f, 0.0f, rgb(0x000000)}};
    ext.thumb.border_gradient = make_gradient("primary", "success", 90.0f);
    ext.thumb.background_gradient = make_gradient("fg", "fg_muted", 180.0f);
    BorderBeam beam;
    beam.width = 2.5f;
    beam.glow = 10.0f;
    beam.speed = 0.5f;
    ext.thumb.beam = beam;
    ext.thumb.opacity = 0.85f;
    ext.thumb.clip_path = parse_clip_path("circle(50% at 50% 50%)");
    ext.thumb.hover.background = "primary";
    ext.thumb.hover.opacity = 0.9f;
    ext.thumb.disabled.background = "surface_alt";
    ext.thumb.disabled.opacity = 0.5f;
    ext.thumb.focus.shadow_preset = ShadowPreset::Lg;
    ext.track.shadow = ShadowLayer{1.0f, 2.0f, 3.0f, 4.0f, colors::transparent};
    ext.track.shadow_preset = ShadowPreset::Md;
    ext.fill.shadow_preset = ShadowPreset::Off;
    ext.bubble.clip_path = parse_clip_path("inset(2px 4px 6px 8px)");
    ext.thumb_upper.background = "danger";
    const logic::ResolvedStyle er = logic::resolve_style(ext, dark, false, 4.0f, 16.0f);
    check(near(er.thumb.base.radius.tl, 1.0f) && near(er.thumb.base.radius.tr, 2.0f) &&
              near(er.thumb.base.radius.br, 3.0f) && near(er.thumb.base.radius.bl, 4.0f),
          "per-corner radii resolve");
    check(er.thumb.base.has_shadow && er.thumb.base.shadows.count == 2,
          "multi-layer shadow stack resolves");
    check(er.thumb.base.has_border_gradient && er.thumb.base.border_gradient.enabled &&
              er.thumb.base.border_gradient.stop_count == 2 &&
              near(er.thumb.base.border_gradient.angle, 90.0f),
          "border gradient resolves");
    check(er.thumb.base.has_background_gradient && er.thumb.base.background_gradient.enabled &&
              er.thumb.base.background_gradient.stop_count == 2,
          "background gradient resolves");
    check(er.thumb.base.has_beam && near(er.thumb.base.beam.width, 2.5f) &&
              near(er.thumb.base.beam.glow, 10.0f),
          "BorderBeam resolves");
    check(er.thumb.base.has_opacity && near(er.thumb.base.opacity, 0.85f),
          "part opacity resolves");
    check(er.thumb.base.has_clip_path && er.thumb.base.clip_path.kind == ClipPathKind::Circle,
          "part clip_path resolves");
    check(er.thumb.hover.has_background && same_color(er.thumb.hover.background, dark.primary) &&
              er.thumb.hover.has_opacity && near(er.thumb.hover.opacity, 0.9f),
          "hover state override resolves");
    check(er.thumb.disabled.has_background &&
              same_color(er.thumb.disabled.background, dark.surface_alt) &&
              near(er.thumb.disabled.opacity, 0.5f),
          "disabled state override resolves");
    check(er.thumb.focus.has_shadow && er.thumb.focus.shadows.count == 1,
          "focus shadow preset resolves");
    check(er.track.base.has_shadow && er.track.base.shadows.count == 1 &&
              near(er.track.base.shadows.layers[0].dx, 1.0f),
          "single shadow overrides preset");
    check(er.fill.base.has_shadow && er.fill.base.shadows.count == 0,
          "shadow_preset Off clears base shadow");
    check(same_color(er.thumb_upper.base.background, dark.danger) &&
              er.thumb_upper.hover.has_border_color &&
              same_color(er.thumb_upper.hover.border_color, dark.primary),
          "thumb_upper inherits thumb states and overrides base");
    check(er.bubble.base.has_clip_path && er.bubble.base.clip_path.kind == ClipPathKind::Inset,
          "bubble clip path resolves");
}

void test_build_geometry_and_styles() {
    TestUi ui;
    ui.use_theme(Theme::dark());
    Frame frame;
    uint32_t gen = 0;

    SliderProps p;
    p.min = 0.0f;
    p.max = 100.0f;
    p.width = 200.0f;
    p.height = 28.0f;
    p.track_height = 4.0f;
    p.thumb_size = 16.0f;
    p.state_key = "geom";
    NodeId root = mount(frame, ui, gen, p);
    check(frame.node(root).key == "geom", "root key uses state_key");
    check(frame.node(root).children.size() == 2,
          "default single slider root keeps track + thumb children");
    const NodeId track = find_key(frame, "geom.track");
    const NodeId thumb = find_key(frame, "geom.thumb");
    const NodeId fill = find_key(frame, "geom.fill");
    const NodeId ring = find_key(frame, "geom.thumb.focus_ring");
    check(track != kInvalidNode && thumb != kInvalidNode && fill != kInvalidNode &&
              ring != kInvalidNode,
          "stable part keys exist for track/fill/thumb/focus ring");
    const Rect rr = node_rect(frame, root);
    const Rect tr = node_rect(frame, track);
    const Rect thr = node_rect(frame, thumb);
    check(near(rr.w, 200.0f) && near(rr.h, 28.0f), "root rect matches props size");
    check(near(tr.x, 8.0f) && near(tr.w, 184.0f), "track inset spans between thumb centres");
    check(near(thr.x, 0.0f), "thumb at min is flush to left edge");
    check(near(thr.x + thr.w * 0.5f, tr.x), "thumb centre aligns with track start at min");
    check(near(node_rect(frame, fill).w, 0.0f), "fill width is zero at min");

    p.value = 100.0f;
    root = mount(frame, ui, gen, p);
    const Rect tr2 = node_rect(frame, find_key(frame, "geom.track"));
    const Rect thr2 = node_rect(frame, find_key(frame, "geom.thumb"));
    const Rect fill2 = node_rect(frame, find_key(frame, "geom.fill"));
    check(near(thr2.x + thr2.w, 200.0f), "thumb at max is flush to right edge");
    check(near(thr2.x + thr2.w * 0.5f, tr2.x + tr2.w),
          "thumb centre aligns with track end at max");
    check(near(fill2.x + fill2.w, tr2.x + tr2.w) && near(fill2.w, tr2.w),
          "fill reaches track end at max");

    p.value = 50.0f;
    root = mount(frame, ui, gen, p);
    const Rect tr3 = node_rect(frame, find_key(frame, "geom.track"));
    const Rect thr3 = node_rect(frame, find_key(frame, "geom.thumb"));
    const Rect fill3 = node_rect(frame, find_key(frame, "geom.fill"));
    check(near(thr3.x + thr3.w * 0.5f, tr3.x + tr3.w * 0.5f),
          "mid thumb centre aligns with track midpoint");
    check(near(fill3.x, tr3.x) && near(fill3.w, tr3.w * 0.5f),
          "fill covers half track at midpoint");

    p.value = 25.0f;
    p.inverted = true;
    root = mount(frame, ui, gen, p);
    const Rect tr4 = node_rect(frame, find_key(frame, "geom.track"));
    const Rect thr4 = node_rect(frame, find_key(frame, "geom.thumb"));
    const Rect fill4 = node_rect(frame, find_key(frame, "geom.fill"));
    check(near(thr4.x + thr4.w * 0.5f, tr4.x + tr4.w * 0.75f),
          "inverted thumb is mirrored (75% from left)");
    check(near(fill4.x, tr4.x + tr4.w * 0.75f) &&
              near(fill4.x + fill4.w, tr4.x + tr4.w) && near(fill4.w, tr4.w * 0.25f),
          "inverted fill grows from right/min side to thumb");

    SliderProps v;
    v.orientation = SliderOrientation::Vertical;
    v.width = 28.0f;
    v.height = 200.0f;
    v.thumb_size = 16.0f;
    v.track_height = 4.0f;
    v.state_key = "vgeom";
    v.value = 50.0f;
    root = mount(frame, ui, gen, v);
    const Rect vrr = node_rect(frame, root);
    const Rect vtr = node_rect(frame, find_key(frame, "vgeom.track"));
    const Rect vth = node_rect(frame, find_key(frame, "vgeom.thumb"));
    check(near(vrr.w, 28.0f) && near(vrr.h, 200.0f), "vertical root size");
    check(near(vtr.y, 8.0f) && near(vtr.h, 184.0f), "vertical track inset Y travel");
    check(near(vth.y + vth.h * 0.5f, 100.0f), "vertical mid thumb centre");
    check(near(vth.x + vth.w * 0.5f, 14.0f), "vertical thumb cross-axis centered");

    SliderProps cube;
    cube.width = 180.0f;
    cube.height = 32.0f;
    cube.track_height = 6.0f;
    cube.thumb_size = 18.0f;
    cube.shape = SliderShape::Cube;
    cube.radius = 3.0f;
    root = mount(frame, ui, gen, cube);
    const Node& croot = frame.node(root);
    check(croot.children.size() == 2, "cube slider root children");
    check(near(frame.node(croot.children[0]).style.radius.tl, 3.0f) &&
              near(frame.node(croot.children[1]).style.radius.tl, 3.0f),
          "cube mode applies radius to track and thumb");
    SliderProps oval = cube;
    oval.shape = SliderShape::Oval;
    oval.radius = 0.0f;
    root = mount(frame, ui, gen, oval);
    const Node& oroot = frame.node(root);
    check(near(frame.node(oroot.children[0]).style.radius.tl, 3.0f) &&
              near(frame.node(oroot.children[1]).style.radius.tl, 9.0f),
          "oval mode rounds track/thumb fully");

    SliderProps sp;
    sp.state_key = "styled";
    sp.thumb_size = 16.0f;
    sp.track_height = 4.0f;
    sp.style.track_background = "#102030";
    sp.style.track_border_color = "primary";
    sp.style.track_border_width = 2.0f;
    sp.style.track.corners = CornerRadii{1.0f, 2.0f, 3.0f, 4.0f};
    sp.style.fill.background_gradient = make_gradient("primary", "success", 45.0f);
    sp.style.thumb.shadow_layers = std::vector<ShadowLayer>{
        ShadowLayer{0, 4, 10, 0, colors::transparent},
        ShadowLayer{0, 1, 2, 0, rgb(0x000000)}};
    sp.style.thumb.border_gradient = make_gradient("primary", "danger", 90.0f);
    sp.style.thumb.beam = BorderBeam{};
    sp.style.thumb.clip_path = parse_clip_path("circle(50% at 50% 50%)");
    sp.style.thumb.hover.background = "primary";
    root = mount(frame, ui, gen, sp);
    const Style& tstyle = frame.node(find_key(frame, "styled.track")).style;
    check(same_color(tstyle.bg, rgb(0x102030)) &&
              same_color(tstyle.border_color, Theme::current().primary) &&
              near(tstyle.border_width, 2.0f) && near(tstyle.radius.tl, 1.0f) &&
              near(tstyle.radius.tr, 2.0f) && near(tstyle.radius.br, 3.0f) &&
              near(tstyle.radius.bl, 4.0f),
          "built track applies flat colors/border/per-corner radii");
    const Style& fstyle = frame.node(find_key(frame, "styled.fill")).style;
    check(fstyle.gradient.enabled && fstyle.gradient.stop_count == 2,
          "built fill applies background gradient");
    const Node& thnode = frame.node(find_key(frame, "styled.thumb"));
    check(thnode.style.shadows.count == 2, "built thumb applies shadow stack");
    check(thnode.style.border_gradient.enabled && thnode.style.border_gradient.stop_count == 2,
          "built thumb applies border gradient");
    check(thnode.style.effect.kind == EffectKind::BorderBeam &&
              thnode.style.effect.border_beam.width > 0.0f,
          "built thumb applies BorderBeam");
    check(thnode.style.clip_path.kind == ClipPathKind::Circle,
          "built thumb applies clip_path");
    check(thnode.has_hover_style &&
              same_color(thnode.hover_style->bg, Theme::current().primary),
          "built thumb attaches hover_style from PartStyle::hover");

    SliderProps chain;
    chain.state_key = "chain";
    frame.begin(500.0f, 300.0f, ++gen);
    detail::set_frame(&frame);
    Element col = div().flex_col().items_start();
    Element chain_el = slider::build(chain, ui);
    chain_el.rounded(13.0f).border(3.0f, rgb(0xff00ff))
        .shadow_add(ShadowLayer{0, 3, 5, 0, rgb(0x010203)});
    col.child(chain_el);
    frame.append(frame.root(), col.id());
    layout::compute(frame, frame.root(), 500.0f, 300.0f, 1.0f);
    const Node& chained = frame.node(chain_el.id());
    check(near(chained.style.radius.tl, 13.0f) && near(chained.style.border_width, 3.0f) &&
              same_color(chained.style.border_color, rgb(0xff00ff)) &&
              chained.style.shadows.count >= 1,
          "returned root supports Element chaining");
}

void test_labels_ticks_bubble_format() {
    TestUi ui;
    ui.use_theme(Theme::dark());
    Frame frame;
    uint32_t gen = 0;
    SliderProps p;
    p.state_key = "decor";
    p.value = 40.0f;
    p.min = 0.0f;
    p.max = 100.0f;
    p.step = 5.0f;
    p.width = 200.0f;
    p.label = "Volume";
    p.description = "Master output";
    p.show_value = true;
    p.show_value_bubble = true;
    p.prefix = "$";
    p.suffix = " dB";
    p.decimals = 1;
    p.show_ticks = true;
    p.tick_count = 3;
    p.show_tick_labels = true;
    p.ticks = {SliderTick{0.0f, "Min"}, SliderTick{50.0f}, SliderTick{100.0f, "Max"}};
    const NodeId root = mount(frame, ui, gen, p);
    const Rect rr = node_rect(frame, root);
    check(rr.h > p.height, "labels/ticks/bubble expand root height");
    const NodeId label = find_key(frame, "decor.label");
    const NodeId desc = find_key(frame, "decor.description");
    const NodeId value = find_key(frame, "decor.value");
    const NodeId bubble = find_key(frame, "decor.bubble");
    const NodeId bubble_text = find_key(frame, "decor.bubble.text");
    const NodeId ticks = find_key(frame, "decor.ticks");
    check(label != kInvalidNode && frame.node(label).text == "Volume", "label node renders text");
    check(desc != kInvalidNode && frame.node(desc).text == "Master output",
          "description node renders text");
    check(value != kInvalidNode && frame.node(value).text == "$40.0 dB",
          "value readout uses formatting prefix/suffix/decimals");
    check(bubble != kInvalidNode && bubble_text != kInvalidNode &&
              frame.node(bubble_text).text == "$40.0 dB",
          "value bubble renders formatted value");
    check(ticks != kInvalidNode && find_key(frame, "decor.tick.0") != kInvalidNode &&
              find_key(frame, "decor.tick.2") != kInvalidNode,
          "tick marks created with stable keys");
    const NodeId tl0 = find_key(frame, "decor.tick_label.0");
    const NodeId tl1 = find_key(frame, "decor.tick_label.1");
    check(tl0 != kInvalidNode && frame.node(tl0).text == "Min" &&
              tl1 != kInvalidNode && frame.node(tl1).text == "$50.0 dB",
          "explicit tick labels and formatted fallback labels render");

    const Rect tro = node_rect(frame, find_key(frame, "decor.track"));
    check(input::draggable_at(frame, tro.x + tro.w * 0.5f, tro.y + tro.h * 0.5f) == root,
          "clicking track/fill resolves draggable to root");
    const Rect br = node_rect(frame, bubble);
    check(input::draggable_at(frame, br.x + br.w * 0.5f, br.y + br.h * 0.5f) == root,
          "clicking value bubble resolves draggable to root");
    const Rect lr = node_rect(frame, label);
    check(input::draggable_at(frame, lr.x + lr.w * 0.5f, lr.y + lr.h * 0.5f) == root,
          "clicking label resolves draggable to root");
    const Rect tkr = node_rect(frame, ticks);
    check(input::draggable_at(frame, tkr.x + tkr.w * 0.5f, tkr.y + tkr.h * 0.5f) == root,
          "clicking ticks resolves draggable to root");

    SliderProps rp;
    rp.state_key = "rdecor";
    rp.range = true;
    rp.value = 20.0f;
    rp.upper_value = 80.0f;
    rp.show_value = true;
    rp.show_value_bubble = true;
    rp.show_ticks = true;
    rp.tick_count = 3;
    const NodeId rroot = mount(frame, ui, gen, rp);
    const NodeId rv = find_key(frame, "rdecor.value");
    check(rv != kInvalidNode && frame.node(rv).text.find("20") != std::string::npos &&
              frame.node(rv).text.find("80") != std::string::npos,
          "range readout shows both values");
    const NodeId rvt = find_key(frame, "rdecor.bubble.text");
    check(rvt != kInvalidNode && frame.node(rvt).text.find("20") != std::string::npos &&
              frame.node(rvt).text.find("80") != std::string::npos,
          "range bubble shows both values");
    check(frame.node(rroot).children.size() >= 3, "range root has track + two thumbs");
    check(find_key(frame, "rdecor.thumb") != kInvalidNode &&
              find_key(frame, "rdecor.thumb_upper") != kInvalidNode,
          "range thumbs have distinct stable keys");
}

void test_registry_state_and_manifest() {
    TestUi ui;
    ui.use_theme(Theme::dark());
    ComponentRegistry& reg = ui.components();
    load_components(reg);
    const Manifest* man = reg.manifest("slider");
    check(man != nullptr && man->id == "slider", "slider manifest registered");
    const Props d = reg.defaults("slider");
    check(d.number("max") == 100.0 && d.number("width") == 240.0 &&
              d.string("shape") == "oval" && d.number("radius") == -1.0,
          "legacy manifest defaults unchanged");
    check(d.string("state_key") == "slider" && !d.boolean("range", true) &&
              d.number("upper_value") == 100.0 && d.number("min_separation") == 0.0 &&
              !d.boolean("inverted", true) && !d.boolean("rtl", true) &&
              !d.boolean("compact", true),
          "new range/direction manifest defaults");
    check(!d.boolean("show_ticks", true) && d.string("ticks").empty() &&
              d.number("tick_count") == 0.0 && !d.boolean("show_tick_labels", true) &&
              !d.boolean("show_value", true) && !d.boolean("show_value_bubble", true) &&
              d.string("label").empty() && d.string("description").empty() &&
              d.string("aria_label").empty(),
          "new display manifest defaults");
    check(d.number("decimals") == -1.0 && d.string("value_format").empty() &&
              d.string("prefix").empty() && d.string("suffix").empty() &&
              d.string("reset_value").empty() && d.string("reset_upper_value").empty() &&
              d.boolean("reset_on_double_click", false) &&
              d.boolean("wheel_enabled", false) && d.number("wheel_step") == 0.0 &&
              d.number("page_step") == 0.0 && d.boolean("focusable", false),
          "new format/reset/wheel/keyboard manifest defaults");
    check(d.number("track_border_width") == -1.0 && d.string("track_background").empty() &&
              d.string("thumb_hover_border_color").empty() &&
              d.number("focus_ring_width") == -1.0 && d.number("tick_thickness") == -1.0 &&
              d.number("bubble_gap") == -1.0 && d.number("disabled_opacity") == -1.0 &&
              d.string("track_border_beam_from").empty() &&
              d.string("bubble_shadow_preset").empty(),
          "new style manifest defaults");

    Frame frame;
    uint32_t gen = 0;
    frame.begin(500.0f, 300.0f, ++gen);
    detail::set_frame(&frame);
    Props rp;
    rp.set("state_key", "vol")
        .set("value", 25.0)
        .set("step", 5.0)
        .set("label", "Volume")
        .set("show_ticks", true)
        .set("ticks", "0:0,50:Half,100:100")
        .set("show_tick_labels", true)
        .set("show_value", true)
        .set("show_value_bubble", true)
        .set("decimals", 0)
        .set("prefix", "v=")
        .set("thumb_background", "#112233")
        .set("track_background", "surface")
        .set("track_border_beam", true)
        .set("thumb_radius_tl", 2.0)
        .set("bubble_bg_gradient_from", "primary")
        .set("bubble_bg_gradient_to", "success")
        .set("bubble_radius_tl", 6.0);
    Element root = reg.create("slider", ui, rp);
    Element col = div().flex_col().items_start();
    col.child(root);
    frame.append(frame.root(), col.id());
    layout::compute(frame, frame.root(), 500.0f, 300.0f, 1.0f);
    check(near(ui.state().get_float("vol", -1.0f), 25.0f),
          "registry slider seeds state from value prop");
    check(find_key(frame, "vol.label") != kInvalidNode &&
              frame.node(find_key(frame, "vol.label")).text == "Volume",
          "registry manifest label applied");
    check(find_key(frame, "vol.tick_label.1") != kInvalidNode &&
              frame.node(find_key(frame, "vol.tick_label.1")).text == "Half",
          "registry manifest ticks/labels parsed");
    const NodeId volroot = find_key(frame, "vol");
    check(volroot != kInvalidNode && find_key(frame, "vol.value") != kInvalidNode &&
              frame.node(find_key(frame, "vol.value")).text == "v=25",
          "registry manifest formatting props applied");
    const NodeId vol_thumb = find_key(frame, "vol.thumb");
    check(vol_thumb != kInvalidNode &&
              same_color(frame.node(vol_thumb).style.bg, rgb(0x112233)) &&
              near(frame.node(vol_thumb).style.radius.tl, 2.0f),
          "registry flat thumb style + corner parsed");
    const NodeId vol_track = find_key(frame, "vol.track");
    check(vol_track != kInvalidNode &&
              frame.node(vol_track).style.effect.kind == EffectKind::BorderBeam &&
              same_color(frame.node(vol_track).style.bg, Theme::dark().surface),
          "registry flat track background + beam parsed");
    check(find_key(frame, "vol.bubble") != kInvalidNode &&
              frame.node(find_key(frame, "vol.bubble")).style.gradient.enabled,
          "registry extended part gradient parsed");

    const Rect vr = node_rect(frame, volroot);
    input::dispatch_drag(frame, volroot, vr.x + vr.w * 0.7f, vr.y + vr.h * 0.5f);
    const float after_drag = ui.state().get_float("vol", -1.0f);
    check(after_drag > 50.0f && near(after_drag, 70.0f, 5.0f),
          "registry slider drag updates host state");

    frame.begin(500.0f, 300.0f, ++gen);
    detail::set_frame(&frame);
    Element root2 = reg.create("slider", ui, rp);
    Element col2 = div().flex_col().items_start();
    col2.child(root2);
    frame.append(frame.root(), col2.id());
    layout::compute(frame, frame.root(), 500.0f, 300.0f, 1.0f);
    check(near(ui.state().get_float("vol", -1.0f), after_drag, 1e-3f),
          "registry rebuild keeps user state when prop unchanged");
    check(near(slider::slider_state_value(ui, "vol", 0.0f), after_drag, 1e-3f),
          "slider_state_value reads host state");

    Props rp2 = rp;
    rp2.set("value", 80.0);
    frame.begin(500.0f, 300.0f, ++gen);
    detail::set_frame(&frame);
    Element root3 = reg.create("slider", ui, rp2);
    Element col3 = div().flex_col().items_start();
    col3.child(root3);
    frame.append(frame.root(), col3.id());
    layout::compute(frame, frame.root(), 500.0f, 300.0f, 1.0f);
    check(near(ui.state().get_float("vol", -1.0f), 80.0f),
          "changed value prop updates state");

    Props range_props;
    range_props.set("state_key", "band")
        .set("range", true)
        .set("value", 20.0)
        .set("upper_value", 70.0)
        .set("min", 0.0)
        .set("max", 100.0)
        .set("step", 10.0);
    frame.begin(500.0f, 300.0f, ++gen);
    detail::set_frame(&frame);
    Element rroot = reg.create("slider", ui, range_props);
    Element rcol = div().flex_col().items_start();
    rcol.child(rroot);
    frame.append(frame.root(), rcol.id());
    layout::compute(frame, frame.root(), 500.0f, 300.0f, 1.0f);
    check(near(ui.state().get_float("band", -1.0f), 20.0f) &&
              near(ui.state().get_float("band.upper", -1.0f), 70.0f),
          "registry range seeds lower/upper in state");
    const NodeId rrid = find_key(frame, "band");
    const Rect rrect = node_rect(frame, rrid);
    input::dispatch_drag(frame, rrid, rrect.x + rrect.w * 0.9f, rrect.y + rrect.h * 0.5f);
    const float low_after = ui.state().get_float("band", -1.0f);
    const float high_after = ui.state().get_float("band.upper", -1.0f);
    check(near(low_after, 20.0f) && high_after > 70.0f,
          "range registry drag moves nearest (upper) thumb only");
    const auto pair = slider::slider_state_range(ui, "band", 0.0f, 100.0f);
    check(near(pair.first, low_after) && near(pair.second, high_after),
          "slider_state_range reads range state helper");
}

void test_stable_keys_collision() {
    TestUi ui;
    ui.use_theme(Theme::dark());
    Frame frame;
    uint32_t gen = 0;
    SliderProps a;
    SliderProps b;
    frame.begin(500.0f, 300.0f, ++gen);
    detail::set_frame(&frame);
    Element col = div().flex_col().items_start();
    Element ea = slider::build(a, ui);
    Element eb = slider::build(b, ui);
    col.child(ea);
    col.child(eb);
    frame.append(frame.root(), col.id());
    layout::compute(frame, frame.root(), 500.0f, 300.0f, 1.0f);
    check(frame.node(ea.id()).key == "slider", "first default slider root key is slider");
    check(frame.node(eb.id()).key == "slider.1",
          "second default slider root key is disambiguated");
    check(find_key(frame, "slider.track") != kInvalidNode &&
              find_key(frame, "slider.1.track") != kInvalidNode &&
              find_key(frame, "slider.1.thumb") != kInvalidNode,
          "disambiguated sliders have unique part keys");

    SliderProps c;
    c.state_key = "alpha";
    c.key = "explicit";
    SliderProps dd;
    dd.state_key = "beta";
    frame.begin(500.0f, 300.0f, ++gen);
    detail::set_frame(&frame);
    Element col2 = div().flex_col().items_start();
    Element ec = slider::build(c, ui);
    Element ed = slider::build(dd, ui);
    col2.child(ec);
    col2.child(ed);
    frame.append(frame.root(), col2.id());
    layout::compute(frame, frame.root(), 500.0f, 300.0f, 1.0f);
    check(frame.node(ec.id()).key == "explicit" &&
              find_key(frame, "explicit.fill") != kInvalidNode,
          "explicit key overrides derived node key");
    check(frame.node(ed.id()).key == "beta" &&
              find_key(frame, "beta.thumb") != kInvalidNode,
          "state_key drives root/part keys when key is empty");
}

void test_pointer_lifecycle_single() {
    TestUi ui;
    ui.use_theme(Theme::dark());
    Frame frame;
    uint32_t gen = 0;
    SliderProps p;
    p.state_key = "drag";
    p.width = 200.0f;
    p.value = 40.0f;
    p.min = 0.0f;
    p.max = 100.0f;
    p.step = 10.0f;
    CallLog log;
    wire_callbacks(p, log);
    const NodeId root = mount(frame, ui, gen, p);
    const Rect rr = node_rect(frame, root);
    const float y = rr.y + rr.h * 0.5f;

    input::dispatch_drag_begin(frame, root, rr.x + rr.w * 0.75f, y);
    check(log.starts == 1 && log.start_values.back() == 40.0f,
          "drag begin fires start with pre-change value");
    check(log.changes == 0, "drag begin alone does not emit change");
    input::dispatch_drag(frame, root, rr.x + rr.w * 0.75f, y);
    check(log.changes == 1 && log.change_values.back() == 80.0f,
          "drag press jumps to stepped value");
    input::dispatch_drag(frame, root, rr.x + rr.w * 0.75f, y);
    check(log.changes == 1, "duplicate drag coordinate does not duplicate change");
    input::dispatch_drag(frame, root, rr.x + rr.w * 0.6f, y);
    check(log.changes == 2 && log.change_values.back() == 60.0f,
          "drag move emits next change");
    input::dispatch_drag(frame, root, rr.x + rr.w * 0.6f, y);
    input::dispatch_drag_end(frame, root, rr.x + rr.w * 0.6f, y);
    check(log.ends == 1 && log.commits == 1 && log.end_values.back() == 60.0f &&
              log.commit_values.back() == 60.0f,
          "drag end emits end/commit once with final value");
    check(near(ui.state().get_float("drag", -1.0f), 60.0f),
          "drag end leaves state at final value");

    SliderProps tp;
    tp.state_key = "thumbdrag";
    tp.width = 200.0f;
    tp.value = 40.0f;
    tp.step = 1.0f;
    const NodeId troot = mount(frame, ui, gen, tp);
    const Rect trr = node_rect(frame, troot);
    const Rect thr = node_rect(frame, find_key(frame, "thumbdrag.thumb"));
    const float press_x = thr.x + thr.w * 0.5f + 4.0f;
    input::dispatch_drag_begin(frame, troot, press_x, trr.y + trr.h * 0.5f);
    input::dispatch_drag(frame, troot, press_x, trr.y + trr.h * 0.5f);
    input::dispatch_drag_end(frame, troot, press_x, trr.y + trr.h * 0.5f);
    check(near(ui.state().get_float("thumbdrag", -1.0f), 40.0f, 0.5f),
          "pressing thumb off-centre does not jump");

    // Standalone dispatch_drag remains a complete one-shot interaction.
    SliderProps sp;
    sp.state_key = "oneshot";
    sp.width = 200.0f;
    sp.value = 0.0f;
    sp.step = 10.0f;
    CallLog slog;
    wire_callbacks(sp, slog);
    const NodeId sroot = mount(frame, ui, gen, sp);
    const Rect srr = node_rect(frame, sroot);
    input::dispatch_drag(frame, sroot, srr.x + srr.w * 0.75f, srr.y + srr.h * 0.5f);
    check(slog.starts == 1 && slog.changes == 1 && slog.ends == 1 && slog.commits == 1 &&
              slog.change_values.back() == 80.0f,
          "standalone dispatch_drag fires start/change/end/commit once");

    // Clamping outside bounds.
    input::dispatch_drag_begin(frame, sroot, srr.x - 50.0f, srr.y + srr.h * 0.5f);
    input::dispatch_drag(frame, sroot, srr.x - 50.0f, srr.y + srr.h * 0.5f);
    input::dispatch_drag(frame, sroot, srr.x + srr.w + 80.0f, srr.y + srr.h * 0.5f);
    input::dispatch_drag_end(frame, sroot, srr.x + srr.w + 80.0f, srr.y + srr.h * 0.5f);
    check(near(ui.state().get_float("oneshot", -1.0f), 100.0f), "drag clamps to max outside track");
}

void test_pointer_range_rebuild() {
    TestUi ui;
    ui.use_theme(Theme::dark());
    Frame frame;
    uint32_t gen = 0;
    SliderProps p;
    p.state_key = "range";
    p.range = true;
    p.value = 20.0f;
    p.upper_value = 80.0f;
    p.min = 0.0f;
    p.max = 100.0f;
    p.step = 10.0f;
    p.min_separation = 10.0f;
    p.width = 200.0f;
    CallLog log;
    wire_range_callbacks(p, log);
    p.on_change = [&log](float v) { ++log.changes; log.change_values.push_back(v); };
    const NodeId root = mount(frame, ui, gen, p);
    const Rect rr = node_rect(frame, root);
    const Rect tr = node_rect(frame, find_key(frame, "range.track"));
    const Rect thlo = node_rect(frame, find_key(frame, "range.thumb"));
    const Rect thhi = node_rect(frame, find_key(frame, "range.thumb_upper"));
    const Rect fill = node_rect(frame, find_key(frame, "range.fill"));
    check(near(thlo.x + thlo.w * 0.5f, tr.x + tr.w * 0.2f) &&
              near(thhi.x + thhi.w * 0.5f, tr.x + tr.w * 0.8f),
          "range thumbs positioned 20%/80% along track");
    check(near(fill.x, tr.x + tr.w * 0.2f) && near(fill.w, tr.w * 0.6f),
          "range fill spans between thumbs");

    // Drag upper from 80% to 90%: only upper moves; nearest thumb chosen.
    const float x90 = tr.x + tr.w * 0.9f;
    input::dispatch_drag_begin(frame, root, x90, rr.y + rr.h * 0.5f);
    input::dispatch_drag(frame, root, x90, rr.y + rr.h * 0.5f);
    input::dispatch_drag_end(frame, root, x90, rr.y + rr.h * 0.5f);
    const auto cur1 = slider_state_range(ui, "range", 0.0f, 100.0f);
    check(near(cur1.first, 20.0f) && near(cur1.second, 90.0f),
          "dragging near upper thumb moves upper only");
    check(log.starts == 1 && log.changes == 1 && log.ends == 1 && log.commits == 1,
          "range callbacks fire start/change/end/commit once");
    check(log.range_changes.size() == 1 && near(log.range_changes[0].second, 90.0f),
          "range callback receives lower/upper pair");
    check(log.change_values.empty(),
          "range callback replaces single on_change when both provided");

    // Drag lower across upper with min_separation: clamped at upper - sep.
    const float xEnd = tr.x + tr.w;
    input::dispatch_drag_begin(frame, root, tr.x + 4.0f, rr.y + rr.h * 0.5f);
    input::dispatch_drag(frame, root, xEnd, rr.y + rr.h * 0.5f);
    input::dispatch_drag_end(frame, root, xEnd, rr.y + rr.h * 0.5f);
    const auto cur2 = slider_state_range(ui, "range", 0.0f, 100.0f);
    check(near(cur2.first, 80.0f) && near(cur2.second, 90.0f),
          "lower thumb clamps at upper - min_separation");
    const Rect fill2 = node_rect(frame, find_key(frame, "range.fill"));
    check(fill2.w <= node_rect(frame, find_key(frame, "range.track")).w + 1e-3f,
          "range fill stays within track");

    // Rebuild mid-drag keeps pointer interaction alive via stable key/state.
    SliderProps md;
    md.state_key = "middrag";
    md.width = 200.0f;
    md.value = 20.0f;
    md.step = 10.0f;
    CallLog mlog;
    wire_callbacks(md, mlog);
    NodeId mroot = mount(frame, ui, gen, md);
    Rect mrr = node_rect(frame, mroot);
    input::dispatch_drag_begin(frame, mroot, mrr.x + mrr.w * 0.5f, mrr.y + mrr.h * 0.5f);
    input::dispatch_drag(frame, mroot, mrr.x + mrr.w * 0.5f, mrr.y + mrr.h * 0.5f);
    check(near(ui.state().get_float("middrag", -1.0f), 50.0f),
          "mid-drag value updated before rebuild");
    // Simulate host rebuild with same state key during active dragging state.
    mroot = mount(frame, ui, gen, md);
    mrr = node_rect(frame, mroot);
    input::dispatch_drag(frame, mroot, mrr.x + mrr.w * 0.75f, mrr.y + mrr.h * 0.5f);
    input::dispatch_drag_end(frame, mroot, mrr.x + mrr.w * 0.75f, mrr.y + mrr.h * 0.5f);
    check(mlog.starts == 1, "mid-drag rebuild does not duplicate start callback");
    check(mlog.ends == 1 && mlog.commits == 1,
          "mid-drag rebuild still ends/commits once on release");
    check(near(ui.state().get_float("middrag", -1.0f), 80.0f),
          "mid-drag drag resumes after rebuild to final value");

    // Range callbacks absent -> fallback to single on_change(lower).
    SliderProps fb;
    fb.state_key = "rfallback";
    fb.range = true;
    fb.value = 20.0f;
    fb.upper_value = 80.0f;
    fb.step = 10.0f;
    fb.width = 200.0f;
    float last = -1.0f;
    int calls = 0;
    fb.on_change = [&](float v) { last = v; ++calls; };
    const NodeId froot = mount(frame, ui, gen, fb);
    const Rect frr = node_rect(frame, froot);
    input::dispatch_drag_begin(frame, froot, frr.x + frr.w * 0.1f, frr.y + frr.h * 0.5f);
    input::dispatch_drag(frame, froot, frr.x + frr.w * 0.45f, frr.y + frr.h * 0.5f);
    input::dispatch_drag_end(frame, froot, frr.x + frr.w * 0.45f, frr.y + frr.h * 0.5f);
    check(calls == 1 && near(last, ui.state().get_float("rfallback", -1.0f)),
          "range mode falls back to single on_change(lower) when range callback absent");
}

void test_keyboard_wheel_double_click_disabled_focus() {
    TestUi ui;
    ui.use_theme(Theme::dark());
    Frame frame;
    uint32_t gen = 0;

    SliderProps k;
    k.state_key = "keys";
    k.value = 40.0f;
    k.min = 0.0f;
    k.max = 100.0f;
    k.step = 1.0f;
    CallLog klog;
    wire_callbacks(k, klog);
    NodeId root = mount(frame, ui, gen, k);
    check(frame.node(root).focusable, "slider root is focusable by default");
    check(frame.node(root).key == "keys", "focusable slider has stable key");
    const NodeId key_thumb = find_key(frame, "keys.thumb");
    check(key_thumb != kInvalidNode && frame.node(key_thumb).focusable &&
              frame.node(key_thumb).key == "keys.thumb",
          "thumb is a focusable surface with a stable key");
    auto key = frame.node(root).on_key;
    check(static_cast<bool>(key), "slider root has key handler");
    if (key) {
        check(!key(GLFW_KEY_A, GLFW_PRESS, 0), "unhandled key returns false");
        check(key(GLFW_KEY_RIGHT, GLFW_PRESS, 0), "Right arrow handled");
        check(near(ui.state().get_float("keys", -1.0f), 41.0f), "Right arrow increments step");
        check(klog.starts == 1 && klog.changes == 1 && klog.ends == 1 && klog.commits == 1 &&
                  klog.start_values.back() == 40.0f && klog.change_values.back() == 41.0f,
              "keyboard step fires lifecycle callbacks");
        check(key(GLFW_KEY_RIGHT, GLFW_REPEAT, 0), "repeat Right arrow handled");
        check(near(ui.state().get_float("keys", -1.0f), 42.0f), "Right arrow repeat steps");
        check(key(GLFW_KEY_RIGHT, GLFW_PRESS, GLFW_MOD_SHIFT),
              "Shift+Right handled");
        check(near(ui.state().get_float("keys", -1.0f), 52.0f),
              "Shift+Right coarse 10x step");
        check(key(GLFW_KEY_LEFT, GLFW_PRESS, 0), "Left arrow handled");
        check(near(ui.state().get_float("keys", -1.0f), 51.0f), "Left arrow decrements");
        check(key(GLFW_KEY_PAGE_UP, GLFW_PRESS, 0), "PageUp handled");
        check(near(ui.state().get_float("keys", -1.0f), 61.0f),
              "PageUp default 10x step (stepped)");
        check(key(GLFW_KEY_PAGE_DOWN, GLFW_PRESS, 0), "PageDown handled");
        check(near(ui.state().get_float("keys", -1.0f), 51.0f), "PageDown decrements page");
        check(key(GLFW_KEY_HOME, GLFW_PRESS, 0) &&
                  near(ui.state().get_float("keys", -1.0f), 0.0f),
              "Home goes to min");
        check(key(GLFW_KEY_END, GLFW_PRESS, 0) &&
                  near(ui.state().get_float("keys", -1.0f), 100.0f),
              "End goes to max");
    }
    check(frame.node(root).on_wheel && frame.node(root).on_wheel(0.0f, 0.0f),
          "wheel handler present and consumes");
    const int before_wheel = klog.changes;
    frame.node(root).on_wheel(0.0f, -1.0f);
    check(near(ui.state().get_float("keys", -1.0f), 99.0f),
          "wheel down decrements by step");
    check(klog.changes == before_wheel + 1, "wheel emits one change");
    frame.node(root).on_wheel(0.0f, 1.0f);
    check(near(ui.state().get_float("keys", -1.0f), 100.0f), "wheel up increments");
    frame.node(root).on_wheel(0.0f, 1.0f);
    check(near(ui.state().get_float("keys", -1.0f), 100.0f), "wheel clamps max");
    frame.node(root).on_wheel(0.0f, 0.0f);
    check(klog.changes == before_wheel + 2, "zero wheel does not emit change");

    // Range keyboard: Tab switches active thumb; constraints respected.
    SliderProps rk;
    rk.state_key = "rkeys";
    rk.range = true;
    rk.value = 20.0f;
    rk.upper_value = 80.0f;
    rk.min = 0.0f;
    rk.max = 100.0f;
    rk.step = 5.0f;
    rk.min_separation = 10.0f;
    const NodeId rroot = mount(frame, ui, gen, rk);
    auto rkey = frame.node(rroot).on_key;
    check(static_cast<bool>(rkey), "range slider root has key handler");
    check(frame.node(find_key(frame, "rkeys.thumb")).focusable &&
              frame.node(find_key(frame, "rkeys.thumb_upper")).focusable,
          "both range thumbs are focusable surfaces");
    if (rkey) {
        check(rkey(GLFW_KEY_TAB, GLFW_PRESS, 0), "Tab switches active range thumb");
        check(rkey(GLFW_KEY_RIGHT, GLFW_PRESS, 0), "Right adjusts active upper thumb");
        auto cur = slider_state_range(ui, "rkeys", 0.0f, 100.0f);
        check(near(cur.first, 20.0f) && near(cur.second, 85.0f),
              "Tab+Right moves upper thumb");
        check(rkey(GLFW_KEY_TAB, GLFW_PRESS, 0), "Tab switches back to lower");
        check(rkey(GLFW_KEY_END, GLFW_PRESS, 0), "End on lower clamps to upper - sep");
        cur = slider_state_range(ui, "rkeys", 0.0f, 100.0f);
        check(near(cur.first, 75.0f) && near(cur.second, 85.0f),
              "range lower End respects min separation");
        check(rkey(GLFW_KEY_HOME, GLFW_PRESS, 0) &&
                  near(ui.state().get_float("rkeys", -1.0f), 0.0f),
              "range lower Home goes to min");
    }

    // Continuous slider wheel + keyboard use 1% range defaults.
    SliderProps cont;
    cont.state_key = "cont";
    cont.value = 0.5f;
    cont.min = 0.0f;
    cont.max = 1.0f;
    cont.step = 0.0f;
    cont.wheel_step = 0.25f;
    root = mount(frame, ui, gen, cont);
    frame.node(root).on_wheel(0.0f, 1.0f);
    check(near(ui.state().get_float("cont", -1.0f), 0.75f, 1e-4f),
          "continuous wheel respects wheel_step");
    auto ckey = frame.node(root).on_key;
    if (ckey) {
        ckey(GLFW_KEY_RIGHT, GLFW_PRESS, 0);
        check(near(ui.state().get_float("cont", -1.0f), 0.76f, 1e-4f),
              "continuous arrow steps 1% range");
    }

    // Double-click reset single default midpoint + custom reset.
    SliderProps dbl;
    dbl.state_key = "dbl";
    dbl.value = 10.0f;
    dbl.min = 0.0f;
    dbl.max = 100.0f;
    dbl.step = 10.0f;
    CallLog dlog;
    wire_callbacks(dbl, dlog);
    root = mount(frame, ui, gen, dbl);
    const Rect dr = node_rect(frame, root);
    check(input::dispatch_double_click(frame, dr.x + dr.w * 0.5f, dr.y + dr.h * 0.5f),
          "dispatch_double_click finds slider handler");
    check(near(ui.state().get_float("dbl", -1.0f), 50.0f),
          "double-click resets to midpoint by default");
    check(dlog.starts == 1 && dlog.changes == 1 && dlog.ends == 1 && dlog.commits == 1,
          "double-click reset fires lifecycle callbacks once");
    SliderProps dbl2 = dbl;
    dbl2.state_key = "dbl2";
    dbl2.value = 10.0f;
    dbl2.reset_value = 75.0f;
    root = mount(frame, ui, gen, dbl2);
    const Rect dr2 = node_rect(frame, root);
    input::dispatch_double_click(frame, dr2.x + dr2.w * 0.5f, dr2.y + dr2.h * 0.5f);
    check(near(ui.state().get_float("dbl2", -1.0f), 75.0f),
          "double-click resets to custom reset_value");
    SliderProps dbl3 = dbl;
    dbl3.state_key = "dbl3";
    dbl3.reset_on_double_click = false;
    root = mount(frame, ui, gen, dbl3);
    const Rect dr3 = node_rect(frame, root);
    check(!input::dispatch_double_click(frame, dr3.x + dr3.w * 0.5f, dr3.y + dr3.h * 0.5f),
          "reset_on_double_click=false disables reset");
    check(near(ui.state().get_float("dbl3", -1.0f), 10.0f),
          "reset_on_double_click=false leaves state unchanged");

    // Range double-click reset default/full and custom.
    SliderProps rd;
    rd.state_key = "rdbl";
    rd.range = true;
    rd.value = 20.0f;
    rd.upper_value = 70.0f;
    root = mount(frame, ui, gen, rd);
    const Rect rdr = node_rect(frame, root);
    input::dispatch_double_click(frame, rdr.x + rdr.w * 0.5f, rdr.y + rdr.h * 0.5f);
    auto rcur = slider_state_range(ui, "rdbl", -1.0f, -1.0f);
    check(near(rcur.first, 0.0f) && near(rcur.second, 100.0f),
          "range double-click resets full range by default");
    rd.state_key = "rdbl2";
    rd.value = 20.0f;
    rd.upper_value = 70.0f;
    rd.reset_value = 30.0f;
    rd.reset_upper_value = 90.0f;
    root = mount(frame, ui, gen, rd);
    const Rect rdr2 = node_rect(frame, root);
    input::dispatch_double_click(frame, rdr2.x + rdr2.w * 0.5f, rdr2.y + rdr2.h * 0.5f);
    rcur = slider_state_range(ui, "rdbl2", -1.0f, -1.0f);
    check(near(rcur.first, 30.0f) && near(rcur.second, 90.0f),
          "range double-click uses custom reset values");

    // Disabled blocks all interaction, dims and uses disabled opacity token.
    SliderProps dis;
    dis.state_key = "disabled";
    dis.value = 30.0f;
    dis.disabled = true;
    dis.width = 200.0f;
    int disabled_changes = 0;
    dis.on_change = [&](float) { ++disabled_changes; };
    root = mount(frame, ui, gen, dis);
    const Node& dn = frame.node(root);
    check(!dn.focusable && !dn.on_drag && !dn.drag_hooks && !dn.on_key && !dn.on_wheel,
          "disabled slider drops pointer/keyboard/wheel/double-click handlers");
    check(near(dn.style.opacity, 0.55f, 1e-3f), "disabled slider dims with default opacity");
    check(dn.cursor == Cursor::Arrow, "disabled slider shows arrow cursor not hand");
    const Rect disrr = node_rect(frame, root);
    check(input::draggable_at(frame, disrr.x + disrr.w * 0.5f, disrr.y + disrr.h * 0.5f) ==
              kInvalidNode,
          "disabled slider is not draggable");
    input::dispatch_drag_begin(frame, root, disrr.x + disrr.w * 0.5f, disrr.y + disrr.h * 0.5f);
    input::dispatch_drag(frame, root, disrr.x + disrr.w * 0.5f, disrr.y + disrr.h * 0.5f);
    input::dispatch_drag_end(frame, root, disrr.x + disrr.w * 0.5f, disrr.y + disrr.h * 0.5f);
    check(disabled_changes == 0 && near(ui.state().get_float("disabled", -1.0f), 30.0f),
          "disabled slider ignores pointer dispatch");
    check(!input::dispatch_double_click(frame, disrr.x + disrr.w * 0.5f,
                                        disrr.y + disrr.h * 0.5f),
          "disabled slider ignores double-click");
    check(frame.node(root).style.opacity == dn.style.opacity, "opacity read stable");
    SliderProps dis2 = dis;
    dis2.state_key = "disabled2";
    dis2.width = 200.0f;
    dis2.style.disabled_opacity = 0.3f;
    dis2.style.thumb.disabled.background = "danger";
    root = mount(frame, ui, gen, dis2);
    const NodeId dis_thumb = find_key(frame, "disabled2.thumb");
    check(near(frame.node(root).style.opacity, 0.3f) &&
              same_color(frame.node(dis_thumb).style.bg, Theme::current().danger),
          "disabled uses custom opacity and per-part disabled style");

    // Focus ring + focus style require Ui::surface_focused; press style uses state.
    SliderProps fp;
    fp.state_key = "focus";
    fp.value = 50.0f;
    fp.style.thumb.focus.background = "danger";
    ui.focused_key = "focus";
    root = mount(frame, ui, gen, fp);
    const NodeId fring = find_key(frame, "focus.thumb.focus_ring");
    check(fring != kInvalidNode && frame.node(fring).style.opacity > 0.5f,
          "focused slider shows focus ring");
    check(same_color(frame.node(find_key(frame, "focus.thumb")).style.bg,
                     Theme::current().danger),
          "focused thumb applies PartStyle::focus");
    // Focusing the thumb surface key itself also shows its ring/focus style.
    ui.focused_key = "focus.thumb";
    root = mount(frame, ui, gen, fp);
    const NodeId thumb_ring2 = find_key(frame, "focus.thumb.focus_ring");
    check(thumb_ring2 != kInvalidNode && frame.node(thumb_ring2).style.opacity > 0.5f,
          "focusing thumb surface key shows its focus ring");
    check(same_color(frame.node(find_key(frame, "focus.thumb")).style.bg,
                     Theme::current().danger),
          "focusing thumb surface key applies thumb focus style");
    ui.focused_key.clear();
    root = mount(frame, ui, gen, fp);
    check(find_key(frame, "focus.thumb.focus_ring") != kInvalidNode &&
              frame.node(find_key(frame, "focus.thumb.focus_ring")).style.opacity == 0.0f,
          "unfocused slider hides focus ring");
    check(same_color(frame.node(find_key(frame, "focus.thumb")).style.bg,
                     Theme::current().fg),
          "unfocused thumb returns to base style");
    const Rect frr = node_rect(frame, root);
    input::dispatch_drag_begin(frame, root, frr.x + frr.w * 0.5f, frr.y + frr.h * 0.5f);
    root = mount(frame, ui, gen, fp);
    check(same_color(frame.node(find_key(frame, "focus.thumb")).style.bg,
                     Theme::current().primary),
          "pressed thumb applies default press background on rebuild");
    input::dispatch_drag_end(frame, root, frr.x + frr.w * 0.5f, frr.y + frr.h * 0.5f);
    root = mount(frame, ui, gen, fp);
    check(same_color(frame.node(find_key(frame, "focus.thumb")).style.bg,
                     Theme::current().fg),
          "released thumb returns to base background");

    // Theme switch changes built defaults.
    ui.use_theme(Theme::light());
    SliderProps lightp;
    lightp.state_key = "light";
    root = mount(frame, ui, gen, lightp);
    check(same_color(frame.node(find_key(frame, "light.track")).style.bg,
                     Theme::light().surface_alt),
          "built slider follows light theme tokens");
    check(same_color(frame.node(find_key(frame, "light.fill")).style.bg,
                     Theme::light().primary),
          "built fill follows light theme primary");
}

void test_no_ui_build_and_edges() {
    TestUi ui;
    ui.use_theme(Theme::dark());
    Frame frame;
    uint32_t gen = 0;
    float changed = -1.0f;
    SliderProps p;
    p.value = 20.0f;
    p.width = 160.0f;
    p.height = 24.0f;
    p.step = 0.0f;
    p.on_change = [&](float v) { changed = v; };
    const NodeId root = mount_no_ui(frame, ui, gen, p);
    check(root != kInvalidNode && frame.node(root).on_drag, "build(props) stays draggable");
    const Rect rr = node_rect(frame, root);
    input::dispatch_drag(frame, root, rr.x + rr.w * 0.5f, rr.y + rr.h * 0.5f);
    check(near(changed, 50.0f, 1e-2f), "build(props) drag reports continuous value");

    // Small/degenerate sizes and min==max don't produce NaN.
    SliderProps weird;
    weird.width = 1.0f;
    weird.height = 1.0f;
    weird.track_height = 10.0f;
    weird.thumb_size = 99.0f;
    weird.min = 5.0f;
    weird.max = 5.0f;
    weird.value = 5.0f;
    weird.state_key = "weird";
    const NodeId wroot = mount(frame, ui, gen, weird);
    const Node& wn = frame.node(wroot);
    check(std::isfinite(wn.style.width.value) && std::isfinite(wn.style.height.value) &&
              wn.rect.w >= 1.0f && wn.rect.h >= 1.0f,
          "degenerate geometry stays finite and positive");
    check(near(ui.state().get_float("weird", -1.0f), 5.0f),
          "min==max slider preserves value in state");

    // Compact defaults propagated through build.
    SliderProps cp;
    cp.compact = true;
    cp.state_key = "compact";
    const NodeId croot = mount(frame, ui, gen, cp);
    check(near(frame.node(croot).rect.w, 180.0f) && near(frame.node(croot).rect.h, 22.0f),
          "compact slider renders compact default geometry");
    const NodeId cfill = find_key(frame, "compact.fill");
    const NodeId ctrack = find_key(frame, "compact.track");
    check(cfill != kInvalidNode && ctrack != kInvalidNode &&
              near(frame.node(ctrack).rect.w, 180.0f - 12.0f),
          "compact track uses compact thumb inset");
}

} // namespace

int main() {
    test_logic_values();
    test_logic_range();
    test_logic_format_ticks();
    test_style_resolution();
    test_build_geometry_and_styles();
    test_labels_ticks_bubble_format();
    test_registry_state_and_manifest();
    test_stable_keys_collision();
    test_pointer_lifecycle_single();
    test_pointer_range_rebuild();
    test_keyboard_wheel_double_click_disabled_focus();
    test_no_ui_build_and_edges();
    if (g_failures == 0) {
        std::printf("slider tests: all checks passed\n");
        return 0;
    }
    std::printf("slider tests: %d failure(s)\n", g_failures);
    return 1;
}
