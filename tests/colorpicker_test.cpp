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

// Colour picker tests: HSV/hex logic, neutral defaults, theme-driven style
// resolution, manifest/registry props, visibility toggles, presets and real
// Frame + input dispatch click/drag behaviour.

#include <bamboo/component/registry.hpp>
#include <bamboo/components/colorpicker/ColorPickerApi.hpp>
#include <bamboo/components/colorpicker/ColorPickerLogic.hpp>
#include <bamboo/components/colorpicker/ColorPickerSyntax.hpp>
#include <bamboo/core/app.hpp>
#include <bamboo/core/frame.hpp>
#include <bamboo/core/state.hpp>
#include <bamboo/ui/layout.hpp>
#include <bamboo/ui/theme.hpp>

#include "input/input.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace bamboo;
using namespace bamboo::colorpicker;

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        ++g_failures;
        std::printf("FAIL: %s\n", what);
    }
}

bool near(double a, double b, double eps = 1e-3) {
    return std::fabs(a - b) <= eps;
}

bool same_color(Color a, Color b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

class TestUi : public Ui {
public:
    TestUi() : m_theme(Theme::dark()) {}

    Theme& theme() override { return m_theme; }
    ComponentRegistry& components() override { return m_registry; }
    float scale() const override { return 1.0f; }
    float width() const override { return 1280.0f; }
    float height() const override { return 800.0f; }
    void request_repaint() override {}
    void show_overlay(std::string, const Props&, float, float) override {}
    void hide_overlay() override {}
    void set_clipboard_text(const std::string& text) override {
        clipboard = text;
        ++clipboard_calls;
    }
    void focus_edit(std::string key) override { focus_request = key; }

    void use_theme(const Theme& theme) {
        m_theme = theme;
        Theme::set(theme);
    }

    std::string clipboard{};
    int clipboard_calls = 0;
    std::string focus_request{};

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

bool has_key_prefix(const Frame& frame, std::string_view prefix) {
    for (NodeId id = 0; id < NodeId(frame.node_count()); ++id) {
        const std::string& key = frame.node(id).key;
        if (key.rfind(prefix, 0) == 0) return true;
    }
    return false;
}

Rect node_rect(const Frame& frame, NodeId id) {
    return id == kInvalidNode ? Rect{} : frame.node(id).rect;
}

void compute_frame(Frame& frame, float w = 420.0f, float h = 980.0f) {
    layout::compute(frame, frame.root(), w, h, 1.0f);
}

NodeId mount_picker(Frame& frame, TestUi& ui, uint32_t& gen, const ColorPickerProps& props,
                    float w = 420.0f, float h = 980.0f) {
    frame.begin(w, h, ++gen);
    detail::set_frame(&frame);
    Element root = colorpicker::build(ui, props);
    const NodeId root_id = root.id();
    // Column wrapper with items_start keeps the picker's intrinsic height
    // measurable (attaching directly to the row/stretch frame root would
    // stretch it to the full viewport height).
    Element col = div().flex_col().items_start();
    col.child(root);
    frame.append(frame.root(), col.id());
    layout::compute(frame, frame.root(), w, h, 1.0f);
    return root_id;
}

ColorPickerProps props_with_key(std::string key) {
    ColorPickerProps p;
    p.state_key = std::move(key);
    return p;
}

void test_logic() {
    // Normalisation and validation.
    check(logic::normalize_hex("#FFF") == "#ffffff", "normalize #RGB expands");
    check(logic::normalize_hex("  #AbCdEf  ") == "#abcdef", "normalize trims/lowercases");
    check(logic::normalize_hex("#12") == "", "normalize rejects short hex");
    check(logic::normalize_hex("123456") == "", "normalize requires #");
    check(logic::normalize_hex("#12345g") == "", "normalize rejects non-hex");
    check(logic::is_valid_hex("#abc") && logic::is_valid_hex("#ABCDEF") &&
              !logic::is_valid_hex("#abcd"),
          "is_valid_hex mirrors normalisation");

    logic::Rgb rgb_val{};
    check(logic::hex_to_rgb("#112233", rgb_val), "hex_to_rgb parses #rrggbb");
    check(near(rgb_val.r, 0x11 / 255.0) && near(rgb_val.g, 0x22 / 255.0) &&
              near(rgb_val.b, 0x33 / 255.0),
          "hex_to_rgb channel values");
    check(logic::rgb_to_hex(logic::Rgb{1.0, 0.5, 0.0}) == "#ff8000",
          "rgb_to_hex rounds channels");

    logic::Hsv hsv{};
    check(logic::hex_to_hsv("#ff0000", hsv), "hex_to_hsv red");
    check(near(hsv.h, 0.0) && near(hsv.s, 1.0) && near(hsv.v, 1.0), "red HSV values");
    check(logic::hsv_to_hex(logic::Hsv{120.0, 1.0, 1.0}) == "#00ff00", "hsv green");
    check(logic::hsv_to_hex(logic::Hsv{240.0, 1.0, 1.0}) == "#0000ff", "hsv blue");
    check(logic::hsv_to_hex(logic::Hsv{360.0, 1.0, 1.0}) == "#ff0000", "hue 360 is red");
    check(logic::hsv_to_hex(logic::Hsv{-60.0, 1.0, 1.0}) == "#ff00ff", "negative hue wraps");
    check(logic::hsv_to_hex(logic::Hsv{390.0, 1.0, 1.0}) == "#ff8000", "hue >360 wraps");
    check(near(logic::normalize_hue(360.0), 360.0), "normalize_hue keeps right stop");
    check(near(logic::normalize_hue(720.0), 0.0), "normalize_hue wraps 720");
    check(near(logic::normalize_hue(-90.0), 270.0), "normalize_hue wraps negative");

    for (const char* hex : {"#000000", "#ffffff", "#808080", "#123456", "#abcdef",
                            "#f00", "#0f8"}) {
        const std::string norm = logic::normalize_hex(hex);
        logic::Hsv h{};
        check(logic::hex_to_hsv(norm, h), "sample hex to hsv");
        check(logic::hsv_to_hex(h) == norm, "HSV/hex roundtrip");
    }

    // Neutral default presets: valid, curated, no Discord/Tailwind blues.
    const std::vector<std::string> defaults = logic::default_presets();
    check(defaults.size() >= 8, "default presets non-trivial");
    const std::vector<std::string> banned = {"#3b82f6", "#6366f1", "#0ea5e9", "#06b6d4",
                                             "#8b5cf6", "#a855f7", "#d946ef", "#ec4899",
                                             "#2563eb", "#1d4ed8"};
    for (const std::string& p : defaults) {
        check(logic::is_valid_hex(p), "default preset valid hex");
        for (const std::string& bad : banned) {
            check(p != bad, "default preset is not a Discord/Tailwind blue");
        }
    }
    check(std::find(defaults.begin(), defaults.end(), "#ffffff") != defaults.end() &&
              std::find(defaults.begin(), defaults.end(), "#000000") != defaults.end(),
          "default presets include neutral endpoints");

    const std::vector<std::string> parsed =
        logic::parse_presets_csv(" #fff , bogus, #112233 , #00FF00 ");
    check(parsed.size() == 3 && parsed[0] == "#ffffff" && parsed[1] == "#112233" &&
              parsed[2] == "#00ff00",
          "preset CSV parses, filters and preserves order");
    const std::vector<std::string> resolved =
        logic::resolve_presets({"#abc", "not-a-colour", "#000"});
    check(resolved.size() == 2 && resolved[0] == "#aabbcc" && resolved[1] == "#000000",
          "resolve_presets normalises and keeps order");
    check(logic::resolve_presets({"nope"}) == logic::default_presets(),
          "invalid custom presets fall back to neutral default");
    check(logic::resolve_presets({}) == logic::default_presets(),
          "empty presets fall back to neutral default");

    // Theme/hex colour resolution.
    const Theme dark = Theme::dark();
    Theme::set(dark);
    const Color fallback = rgb(0x123456);
    check(same_color(logic::resolve_color("", fallback), fallback), "empty colour fallback");
    check(same_color(logic::resolve_color("bogus", fallback), fallback),
          "invalid colour fallback");
    check(same_color(logic::resolve_color("bg", fallback), dark.bg), "theme token bg");
    check(same_color(logic::resolve_color("primary", fallback), dark.primary),
          "theme token primary");
    check(same_color(logic::resolve_color("transparent", fallback), colors::transparent),
          "transparent keyword");
    check(same_color(logic::resolve_color("#abc", fallback), rgb(0xaabbcc)),
          "#rgb expands");
    Color rgba{};
    check(logic::parse_hex_rgba("#11223344", rgba) && rgba.r == 0x11 && rgba.g == 0x22 &&
              rgba.b == 0x33 && rgba.a == 0x44,
          "#rrggbbaa keeps alpha");
    check(same_color(logic::resolve_color("#11223344", fallback),
                     Color{0x11, 0x22, 0x33, 0x44}),
          "resolve_color keeps alpha");
}

void test_style_resolution() {
    const Theme dark = Theme::dark();
    const Theme light = Theme::light();
    Theme::set(dark);
    const ColorPickerStyle s{};
    const logic::ResolvedStyle d = logic::resolve_style(s, dark, false);

    check(same_color(d.panel_background, dark.surface), "panel bg dark = theme.surface");
    check(same_color(d.panel_border_color, dark.border), "panel border = theme.border");
    check(near(d.panel_border_width, 1.0), "panel border width default 1");
    check(near(d.panel_radius, dark.radius_md), "panel radius = theme.radius_md");
    check(near(d.panel_padding, 14.0), "panel padding default 14");
    check(near(d.panel_gap, 11.0), "panel gap default 11");
    check(d.panel_shadow, "panel shadow default true");

    check(same_color(d.gradient_thumb_color, dark.fg), "field thumb = theme.fg");
    check(same_color(d.gradient_thumb_border_color, dark.surface),
          "field thumb border = theme.surface");
    check(near(d.gradient_height, 150.0), "gradient height default 150");
    check(near(d.gradient_radius, 10.0), "gradient radius default 10");
    check(near(d.gradient_thumb_size, 13.0), "gradient thumb default 13");
    check(near(d.gradient_thumb_radius, 6.5), "gradient thumb radius default size/2");
    check(near(d.gradient_thumb_border_width, 2.0), "gradient thumb border default 2");

    check(same_color(d.hue_track_background, dark.surface_alt),
          "hue track background = theme.surface_alt");
    check(same_color(d.hue_track_border_color, dark.border),
          "hue track border = theme.border");
    check(same_color(d.hue_thumb_color, dark.fg), "hue thumb = theme.fg");
    check(same_color(d.hue_thumb_border_color, dark.surface),
          "hue thumb border = theme.surface");
    check(near(d.hue_height, 20.0) && near(d.hue_track_height, 14.0) &&
              near(d.hue_track_radius, 7.0) && near(d.hue_thumb_width, 8.0) &&
              near(d.hue_thumb_height, 20.0) && near(d.hue_thumb_radius, 4.0),
          "hue slider geometry defaults");
    check(near(d.hue_track_border_width, 1.0) && near(d.hue_thumb_border_width, 1.0),
          "hue slider border defaults");

    check(same_color(d.alpha_track_background, dark.surface_alt),
          "alpha track background theme");
    check(same_color(d.alpha_checker_color_a, dark.surface) &&
              same_color(d.alpha_checker_color_b, dark.surface_alt),
          "alpha checker colours theme");
    check(same_color(d.alpha_thumb_color, dark.fg) &&
              same_color(d.alpha_thumb_border_color, dark.surface),
          "alpha thumb colours theme");
    check(near(d.alpha_height, 20.0) && near(d.alpha_track_height, 14.0) &&
              near(d.alpha_thumb_width, 8.0) && near(d.alpha_thumb_height, 20.0),
          "alpha slider geometry defaults");

    check(same_color(d.input_background, dark.surface_alt), "input bg theme");
    check(same_color(d.input_border_color, dark.border), "input border theme");
    check(same_color(d.input_text_color, dark.fg), "input text theme");
    check(same_color(d.input_prefix_color, dark.fg_muted), "input prefix theme");
    check(same_color(d.copy_icon_color, dark.fg_muted), "copy icon theme");
    check(same_color(d.copy_background, colors::transparent), "copy background default transparent");
    check(same_color(d.copy_hover_background, dark.surface_alt), "copy hover theme");
    check(near(d.input_height, 40.0) && near(d.input_padding_x, 10.0) &&
              near(d.input_gap, 8.0) && near(d.input_radius, 9.0) &&
              near(d.input_border_width, 1.5) && near(d.input_font_size, 13.0),
          "input geometry defaults");
    check(near(d.copy_icon_size, 18.0) && near(d.copy_radius, dark.radius_xs) &&
              near(d.copy_button_size, 28.0),
          "copy geometry defaults");

    check(same_color(d.preset_border_color, dark.border), "preset border theme");
    check(same_color(d.preset_active_border_color, dark.primary), "preset active border theme.primary");
    check(same_color(d.preset_hover_border_color, dark.fg_muted), "preset hover border theme");
    check(near(d.preset_swatch_size, 26.0) && near(d.preset_swatch_radius, 8.0) &&
              near(d.preset_gap, 8.0) && near(d.preset_border_width, 1.0) &&
              near(d.preset_active_border_width, 2.0) && d.preset_columns == 0,
          "preset geometry defaults");
    check(same_color(d.preview_border_color, dark.border), "preview border theme");
    check(near(d.preview_height, 36.0) && near(d.preview_radius, 9.0) &&
              near(d.preview_border_width, 1.0),
          "preview defaults");

    // Light theme adapts every theme-derived default instead of dark-only greys.
    const logic::ResolvedStyle l = logic::resolve_style(s, light, false);
    check(same_color(l.panel_background, light.surface) &&
              !same_color(l.panel_background, dark.surface),
          "light theme panel background adapts");
    check(same_color(l.panel_border_color, light.border), "light panel border adapts");
    check(same_color(l.input_background, light.surface_alt), "light input bg adapts");
    check(same_color(l.input_text_color, light.fg), "light input text adapts");
    check(same_color(l.preset_active_border_color, light.primary),
          "light active border adapts");
    ColorPickerStyle token_style;
    token_style.panel_background = "primary";
    const logic::ResolvedStyle lt = logic::resolve_style(token_style, light, false);
    check(same_color(lt.panel_background, light.primary),
          "resolve_style resolves tokens against the passed Theme");

    // Compact scales sentinel defaults; explicit style still wins.
    const logic::ResolvedStyle c = logic::resolve_style(s, dark, true);
    check(near(c.panel_padding, 8.0) && near(c.panel_gap, 5.0) &&
              near(c.panel_radius, dark.radius_sm),
          "compact panel defaults");
    check(near(c.gradient_height, 64.0) && near(c.gradient_thumb_size, 11.0),
          "compact gradient defaults");
    check(near(c.hue_height, 14.0) && near(c.hue_track_height, 10.0) &&
              near(c.hue_thumb_width, 6.0),
          "compact hue defaults");
    check(near(c.input_height, 26.0) && near(c.input_border_width, 1.0) &&
              near(c.input_font_size, 11.0) && near(c.copy_icon_size, 14.0) &&
              near(c.copy_button_size, 24.0),
          "compact input/copy defaults");
    check(near(c.preset_swatch_size, 20.0) && near(c.preset_swatch_radius, 5.0) &&
              near(c.preset_gap, 5.0) && near(c.preview_height, 24.0),
          "compact preset/preview defaults");

    ColorPickerStyle custom;
    custom.panel_background = "#112233";
    custom.panel_border_color = "primary";
    custom.panel_border_width = 3.0f;
    custom.panel_radius = 4.0f;
    custom.panel_padding = 20.0f;
    custom.panel_gap = 2.0f;
    custom.panel_shadow = false;
    custom.gradient_height = 100.0f;
    custom.gradient_thumb_color = "#FF0000";
    custom.gradient_thumb_radius = 2.0f;
    custom.hue_track_height = 6.0f;
    custom.hue_thumb_color = "danger";
    custom.alpha_track_height = 5.0f;
    custom.input_background = "#010203";
    custom.input_border_width = 0.0f;
    custom.preset_active_border_color = "#00ff00";
    custom.preset_columns = 4;
    custom.preview_height = 12.0f;
    const logic::ResolvedStyle r = logic::resolve_style(custom, dark, true);
    check(same_color(r.panel_background, rgb(0x112233)), "custom panel background parsed");
    check(same_color(r.panel_border_color, dark.primary), "custom theme token colour");
    check(near(r.panel_border_width, 3.0) && near(r.panel_radius, 4.0) &&
              near(r.panel_padding, 20.0) && near(r.panel_gap, 2.0),
          "explicit style overrides compact");
    check(!r.panel_shadow, "explicit shadow off");
    check(near(r.gradient_height, 100.0) && near(r.gradient_radius, 6.0),
          "gradient override wins, other sentinel stays compact");
    check(same_color(r.gradient_thumb_color, rgb(0xff0000)) &&
              near(r.gradient_thumb_radius, 2.0),
          "thumb colour/radius override");
    check(near(r.hue_track_height, 6.0) && same_color(r.hue_thumb_color, dark.danger),
          "hue overrides");
    check(same_color(r.alpha_track_background, dark.surface_alt) &&
              near(r.alpha_track_height, 5.0),
          "alpha override");
    check(same_color(r.input_background, rgb(0x010203)) && near(r.input_border_width, 0.0),
          "input overrides including zero border");
    check(same_color(r.preset_active_border_color, rgb(0x00ff00)) &&
              r.preset_columns == 4,
          "preset overrides");
    check(near(r.preview_height, 12.0), "preview override");

    ColorPickerStyle bad;
    bad.panel_background = "definitely-not-a-color";
    bad.panel_border_color = "#xyz";
    const logic::ResolvedStyle b = logic::resolve_style(bad, dark, false);
    check(same_color(b.panel_background, dark.surface) &&
              same_color(b.panel_border_color, dark.border),
          "invalid style colours fall back to theme");
}

void test_registry_and_helpers() {
    TestUi ui;
    ui.use_theme(Theme::dark());
    Frame frame;
    uint32_t gen = 0;
    ComponentRegistry& reg = ui.components();
    load_components(reg);

    const Manifest* man = reg.manifest("colorpicker");
    check(man != nullptr && man->id == "colorpicker", "colorpicker manifest registered");
    const Props d = reg.defaults("colorpicker");
    check(d.string("value") == "#808080", "manifest default value neutral #808080");
    check(d.number("width") == 280.0, "manifest width default 280");
    check(!d.boolean("show_alpha", true), "manifest show_alpha default false");
    check(d.boolean("show_presets", false), "manifest show_presets default true");
    check(!d.boolean("compact", true), "manifest compact default false");
    check(d.number("alpha") == 1.0, "manifest alpha default 1");
    check(d.string("state_key") == "colorpicker", "manifest state_key default");
    check(d.boolean("show_gradient", false), "manifest show_gradient default true");
    check(d.boolean("show_hue_slider", false), "manifest show_hue_slider default true");
    check(d.boolean("show_hex", false), "manifest show_hex default true");
    check(d.boolean("show_copy", false), "manifest show_copy default true");
    check(!d.boolean("show_preview", true), "manifest show_preview default false");
    check(!d.boolean("disabled", true), "manifest disabled default false");
    check(d.string("presets").empty(), "manifest presets default empty");
    check(d.string("panel_background").empty() && d.string("panel_border_color").empty(),
          "manifest panel colours default empty/theme");
    check(d.number("panel_border_width") == -1.0 && d.number("panel_radius") == -1.0 &&
              d.number("panel_padding") == -1.0 && d.number("panel_gap") == -1.0,
          "manifest panel numeric sentinels -1");
    check(d.boolean("panel_shadow", false), "manifest panel_shadow default true");
    check(d.number("preset_columns") == 0.0, "manifest preset_columns default 0");
    check(d.string("copy_background").empty() && d.number("copy_button_size") == -1.0,
          "manifest copy style defaults");
    check(d.number("alpha_track_height") == -1.0 && d.number("preview_height") == -1.0,
          "manifest alpha/preview sentinels");

    // Default registry creation uses theme-driven colours and fixed structure.
    frame.begin(420.0f, 980.0f, ++gen);
    detail::set_frame(&frame);
    Element root = reg.create("colorpicker", ui, Props{});
    frame.append(frame.root(), root.id());
    compute_frame(frame);
    const Theme dark = Theme::dark();
    NodeId root_id = find_key(frame, "colorpicker");
    check(root_id != kInvalidNode, "registry default root key");
    if (root_id != kInvalidNode) {
        const Node& rn = frame.node(root_id);
        check(same_color(rn.style.bg, dark.surface), "default panel bg is theme.surface");
        check(same_color(rn.style.border_color, dark.border), "default panel border theme.border");
        check(rn.style.shadows.count > 0, "default panel shadow present");
    }
    check(find_key(frame, "colorpicker.field") != kInvalidNode, "default gradient node present");
    check(find_key(frame, "colorpicker.hue") != kInvalidNode, "default hue node present");
    check(find_key(frame, "colorpicker.hex") != kInvalidNode, "default hex node present");
    check(find_key(frame, "colorpicker.copy") != kInvalidNode, "default copy node present");
    check(find_key(frame, "colorpicker.presets") != kInvalidNode, "default presets node present");
    check(find_key(frame, "colorpicker.alpha") == kInvalidNode, "alpha hidden by default");
    check(find_key(frame, "colorpicker.preview") == kInvalidNode, "preview hidden by default");
    check(find_key(frame, "colorpicker.preset.11") != kInvalidNode &&
              find_key(frame, "colorpicker.preset.12") == kInvalidNode,
          "default preset swatch count uses neutral palette");

    // Registry props: toggles, aliases, legacy string bool, presets, style.
    Props p;
    p.set("state_key", "regcp");
    p.set("value", "#000000");
    p.set("compact", true);
    p.set("show_preview", true);
    p.set("show_alpha", std::string("true")); // legacy string bool from old helper
    p.set("show_hex", false);
    p.set("presets", "#fff, nope, #000");
    p.set("panel_background", "#123456");
    p.set("panel_border_width", 2.0);
    p.set("panel_shadow", false);
    p.set("panel_padding", 10.0);
    p.set("hue_track_height", 6.0);
    p.set("copy_icon_color", "primary");
    p.set("preset_columns", 2);
    p.set("preset_active_border_color", "#00ff00");
    p.set("preview_height", 18.0);
    p.set("input_height", 30.0);

    frame.begin(420.0f, 980.0f, ++gen);
    detail::set_frame(&frame);
    root = reg.create("colorpicker", ui, p);
    frame.append(frame.root(), root.id());
    compute_frame(frame);
    root_id = find_key(frame, "regcp");
    check(root_id != kInvalidNode, "registry custom state_key root key");
    if (root_id != kInvalidNode) {
        const Node& rn = frame.node(root_id);
        check(same_color(rn.style.bg, rgb(0x123456)), "registry panel_background prop parsed");
        check(near(rn.style.border_width, 2.0), "registry panel_border_width prop parsed");
        check(same_color(rn.style.border_color, dark.border),
              "registry empty border colour falls back to theme");
        check(near(rn.style.padding.left, 10.0), "registry panel_padding prop parsed");
        check(rn.style.shadows.count == 0, "registry panel_shadow=false removes shadow");
    }
    check(find_key(frame, "regcp.preview") != kInvalidNode, "registry show_preview enabled");
    check(find_key(frame, "regcp.alpha") != kInvalidNode,
          "legacy string 'true' show_alpha parsed");
    check(find_key(frame, "regcp.hex") == kInvalidNode &&
              find_key(frame, "regcp.hex_row") == kInvalidNode,
          "registry show_hex=false hides input row");
    check(find_key(frame, "regcp.copy") != kInvalidNode, "copy stays with show_hex=false");
    check(find_key(frame, "regcp.preset.0") != kInvalidNode &&
              find_key(frame, "regcp.preset.1") != kInvalidNode &&
              find_key(frame, "regcp.preset.2") == kInvalidNode,
          "registry custom presets count");
    if (NodeId s0 = find_key(frame, "regcp.preset.0")) {
        check(same_color(frame.node(s0).style.bg, rgb(0xffffff)), "preset 0 keeps order");
    }
    if (NodeId s1 = find_key(frame, "regcp.preset.1")) {
        check(same_color(frame.node(s1).style.bg, rgb(0x000000)), "preset 1 skips invalid token");
        check(same_color(frame.node(s1).style.border_color, rgb(0x00ff00)),
              "active preset border override");
    }
    if (NodeId row = find_key(frame, "regcp.presets")) {
        check(frame.node(row).style.grid_cols.count == 2, "preset_columns prop parsed");
    }
    if (NodeId hue = find_key(frame, "regcp.hue")) {
        const Node& hn = frame.node(hue);
        check(!hn.children.empty() && near(node_rect(frame, hn.children[0]).h, 6.0),
              "hue_track_height prop parsed into track layout");
    }
    if (NodeId copy = find_key(frame, "regcp.copy")) {
        const Node& cn = frame.node(copy);
        check(!cn.children.empty() && frame.node(cn.children[0]).icon_tinted &&
                  same_color(frame.node(cn.children[0]).icon_tint, dark.primary),
              "copy_icon_color theme token parsed");
    }
    if (NodeId preview = find_key(frame, "regcp.preview")) {
        check(near(node_rect(frame, preview).h, 18.0f), "preview_height prop parsed");
        const Node& pn = frame.node(preview);
        check(pn.children.size() == 2 &&
                  frame.node(pn.children[0]).children.size() == 16,
              "preview renders checker + tint");
    }
    check(ui.state().get_string("regcp") == "#000000", "registry value seeds state");

    // Fluent helpers set real boolean props and selected reads state.
    Props start = colorpicker_start();
    check(start.string("value") == "#808080", "colorpicker_start neutral default");
    Props s = colorpicker_alpha(start);
    check(s.boolean("show_alpha", false) &&
              std::holds_alternative<bool>(s.values().at("show_alpha")),
          "colorpicker_alpha sets bool prop");
    s = colorpicker_presets(s, false);
    check(!s.boolean("show_presets", true) &&
              std::holds_alternative<bool>(s.values().at("show_presets")),
          "colorpicker_presets sets bool prop");
    s = colorpicker_gradient(s, false);
    s = colorpicker_hue_slider(s, false);
    s = colorpicker_hex(s, false);
    s = colorpicker_copy(s, false);
    s = colorpicker_preview(s, true);
    check(!s.boolean("show_gradient", true) && !s.boolean("show_hue_slider", true) &&
              !s.boolean("show_hex", true) && !s.boolean("show_copy", true) &&
              s.boolean("show_preview", false),
          "new fluent visibility helpers set bool props");
    s = colorpicker_preset_list(s, "#fff,#000");
    check(s.string("presets") == "#fff,#000", "colorpicker_preset_list sets CSV prop");

    // Helpers feed straight into the registry/component conversion.
    Props helper = colorpicker_presets(colorpicker_alpha(colorpicker_start("#336699")), false);
    helper.set("state_key", "helper");
    frame.begin(420.0f, 980.0f, ++gen);
    detail::set_frame(&frame);
    root = reg.create("colorpicker", ui, helper);
    frame.append(frame.root(), root.id());
    compute_frame(frame);
    check(find_key(frame, "helper.alpha") != kInvalidNode,
          "colorpicker_alpha helper enables alpha lane in registry");
    check(find_key(frame, "helper.presets") == kInvalidNode,
          "colorpicker_presets helper hides presets in registry");
    check(ui.state().get_string("helper") == "#336699",
          "colorpicker_start value seeds state through helpers");
    Props empty_key;
    empty_key.set("state_key", "");
    ui.state().set_string("colorpicker", "#ff0000");
    check(colorpicker_selected(ui, empty_key) == "#ff0000",
          "empty state_key selected reads default colorpicker state key");

    const Ui& const_ui = ui;
    Props sel;
    sel.set("state_key", "regcp");
    check(colorpicker_selected(const_ui, sel) == "#000000",
          "colorpicker_selected reads Ui::state() through const Ui");
    Props missing;
    missing.set("state_key", "missing_key");
    check(colorpicker_selected(const_ui, missing) == "#808080",
          "colorpicker_selected default fallback neutral");
    missing.set("value", "#ABC");
    check(colorpicker_selected(const_ui, missing) == "#aabbcc",
          "colorpicker_selected fallback normalises value prop");
}

void test_toggles_and_layout() {
    TestUi ui;
    ui.use_theme(Theme::dark());
    Frame frame;
    uint32_t gen = 0;

    ColorPickerProps base = props_with_key("tg");
    NodeId root = mount_picker(frame, ui, gen, base);
    const float default_height = node_rect(frame, root).h;
    check(find_key(frame, "tg.field") != kInvalidNode, "default field exists");
    check(find_key(frame, "tg.hue") != kInvalidNode, "default hue exists");
    check(find_key(frame, "tg.hex") != kInvalidNode, "default hex exists");
    check(find_key(frame, "tg.hex_row") != kInvalidNode, "default hex row exists");
    check(find_key(frame, "tg.copy") != kInvalidNode, "default copy exists");
    check(find_key(frame, "tg.presets") != kInvalidNode, "default presets exists");
    check(find_key(frame, "tg.alpha") == kInvalidNode, "alpha off by default");
    check(find_key(frame, "tg.preview") == kInvalidNode, "preview off by default");

    // Hue ramp: six laid-out segments, side-by-side, non-zero size.
    if (NodeId hue = find_key(frame, "tg.hue"); hue != kInvalidNode) {
        const Node& hn = frame.node(hue);
        check(hn.children.size() == 2, "hue lane has track + thumb");
        if (!hn.children.empty()) {
            const Node& track = frame.node(hn.children[0]);
            check(track.children.size() == 6, "hue ramp has six segments");
            for (size_t i = 0; i < track.children.size(); ++i) {
                const Rect sr = node_rect(frame, track.children[i]);
                check(sr.w > 0.0f && sr.h > 0.0f, "hue segment laid out");
                if (i > 0) {
                    const Rect prev = node_rect(frame, track.children[i - 1]);
                    check(sr.x > prev.x, "hue segments advance left to right");
                }
            }
        }
    }

    // Gradient off: no field node, other controls stay, no leftover gap.
    ColorPickerProps no_grad = base;
    no_grad.state_key = "tg_nograd";
    no_grad.show_gradient = false;
    root = mount_picker(frame, ui, gen, no_grad);
    check(find_key(frame, "tg_nograd.field") == kInvalidNode,
          "show_gradient=false removes field");
    check(find_key(frame, "tg_nograd.hue") != kInvalidNode &&
              find_key(frame, "tg_nograd.hex") != kInvalidNode &&
              find_key(frame, "tg_nograd.presets") != kInvalidNode,
          "show_gradient=false keeps other controls");
    check(node_rect(frame, root).h < default_height, "show_gradient=false shrinks panel");

    // Hue off.
    ColorPickerProps no_hue = base;
    no_hue.state_key = "tg_nohue";
    no_hue.show_hue_slider = false;
    root = mount_picker(frame, ui, gen, no_hue);
    check(find_key(frame, "tg_nohue.hue") == kInvalidNode,
          "show_hue_slider=false removes hue lane");
    check(find_key(frame, "tg_nohue.field") != kInvalidNode,
          "show_hue_slider=false keeps field");
    check(node_rect(frame, root).h < default_height, "show_hue_slider=false shrinks panel");

    // Alpha on, and independent from the hue slider.
    ColorPickerProps with_alpha = base;
    with_alpha.state_key = "tg_alpha";
    with_alpha.show_alpha = true;
    mount_picker(frame, ui, gen, with_alpha);
    check(find_key(frame, "tg_alpha.alpha") != kInvalidNode, "show_alpha adds alpha lane");
    ColorPickerProps alpha_only = base;
    alpha_only.state_key = "tg_alpha_only";
    alpha_only.show_hue_slider = false;
    alpha_only.show_alpha = true;
    mount_picker(frame, ui, gen, alpha_only);
    check(find_key(frame, "tg_alpha_only.alpha") != kInvalidNode &&
              find_key(frame, "tg_alpha_only.hue") == kInvalidNode,
          "alpha slider works independently of hue slider");

    // Presets off.
    ColorPickerProps no_presets = base;
    no_presets.state_key = "tg_nopresets";
    no_presets.show_presets = false;
    mount_picker(frame, ui, gen, no_presets);
    check(find_key(frame, "tg_nopresets.presets") == kInvalidNode &&
              !has_key_prefix(frame, "tg_nopresets.preset."),
          "show_presets=false removes swatches");

    // Hex off, copy stays standalone.
    ColorPickerProps no_hex = base;
    no_hex.state_key = "tg_nohex";
    no_hex.show_hex = false;
    mount_picker(frame, ui, gen, no_hex);
    check(find_key(frame, "tg_nohex.hex") == kInvalidNode &&
              find_key(frame, "tg_nohex.hex_row") == kInvalidNode,
          "show_hex=false removes hex field/row");
    check(find_key(frame, "tg_nohex.copy") != kInvalidNode,
          "show_hex=false keeps standalone copy button");

    // Both hex and copy off.
    ColorPickerProps no_hex_copy = no_hex;
    no_hex_copy.state_key = "tg_nohexcopy";
    no_hex_copy.show_copy = false;
    mount_picker(frame, ui, gen, no_hex_copy);
    check(find_key(frame, "tg_nohexcopy.copy") == kInvalidNode &&
              find_key(frame, "tg_nohexcopy.hex_row") == kInvalidNode,
          "show_copy=false removes copy affordance");

    // Preview on.
    ColorPickerProps preview = base;
    preview.state_key = "tg_preview";
    preview.show_preview = true;
    mount_picker(frame, ui, gen, preview);
    if (NodeId prev = find_key(frame, "tg_preview.preview"); prev != kInvalidNode) {
        check(frame.node(prev).rect.h > 0.0f, "preview strip laid out");
        const Node& pn = frame.node(prev);
        check(pn.children.size() == 2 &&
                  frame.node(pn.children[0]).children.size() == 16,
              "preview has checker + tint");
    } else {
        check(false, "show_preview adds preview strip");
    }

    // Everything off is a clean minimal panel (no empty lanes).
    ColorPickerProps none = base;
    none.state_key = "tg_none";
    none.show_gradient = false;
    none.show_hue_slider = false;
    none.show_alpha = false;
    none.show_hex = false;
    none.show_copy = false;
    none.show_presets = false;
    none.show_preview = false;
    root = mount_picker(frame, ui, gen, none);
    check(frame.node(root).children.empty(), "all controls off leaves empty panel");
    check(node_rect(frame, root).h < 50.0f, "all controls off has no dead vertical space");

    // Full typed style override + custom presets/columns.
    const Theme dark = Theme::dark();
    ColorPickerProps styled = props_with_key("styled");
    styled.width = 300;
    styled.value = "#112233";
    styled.show_alpha = true;
    styled.show_preview = true;
    styled.presets = {"#abc", "bogus", "#112233", "#00ff00"};
    styled.style.panel_background = "#101010";
    styled.style.panel_border_color = "primary";
    styled.style.panel_border_width = 2.0f;
    styled.style.panel_radius = 5.0f;
    styled.style.panel_padding = 10.0f;
    styled.style.panel_gap = 4.0f;
    styled.style.panel_shadow = false;
    styled.style.gradient_height = 80.0f;
    styled.style.gradient_thumb_size = 20.0f;
    styled.style.hue_height = 30.0f;
    styled.style.hue_track_height = 8.0f;
    styled.style.alpha_height = 28.0f;
    styled.style.alpha_track_height = 6.0f;
    styled.style.input_height = 32.0f;
    styled.style.input_background = "#202020";
    styled.style.input_border_color = "#303030";
    styled.style.input_border_width = 3.0f;
    styled.style.input_radius = 4.0f;
    styled.style.input_font_size = 15.0f;
    styled.style.preset_swatch_size = 30.0f;
    styled.style.preset_swatch_radius = 3.0f;
    styled.style.preset_gap = 4.0f;
    styled.style.preset_columns = 2;
    styled.style.preset_active_border_color = "#00ff00";
    styled.style.preview_height = 20.0f;
    root = mount_picker(frame, ui, gen, styled);
    if (root != kInvalidNode) {
        const Node& rn = frame.node(root);
        check(same_color(rn.style.bg, rgb(0x101010)), "typed style panel background");
        check(near(rn.style.border_width, 2.0f) &&
                  same_color(rn.style.border_color, dark.primary),
              "typed style panel border");
        check(near(rn.style.radius.tl, 5.0f) && near(rn.style.padding.left, 10.0f) &&
                  near(rn.style.gap, 4.0f) && rn.style.shadows.count == 0,
              "typed style panel geometry/shadow");
    }
    if (NodeId field = find_key(frame, "styled.field")) {
        check(near(node_rect(frame, field).h, 80.0f), "typed gradient height");
        NodeId thumb = find_key(frame, "styled.field_thumb");
        check(thumb != kInvalidNode && near(node_rect(frame, thumb).w, 20.0f),
              "typed gradient thumb size");
    }
    if (NodeId hue = find_key(frame, "styled.hue")) {
        check(near(node_rect(frame, hue).h, 30.0f), "typed hue lane height");
        const Node& hn = frame.node(hue);
        check(!hn.children.empty() && near(node_rect(frame, hn.children[0]).h, 8.0f),
              "typed hue track height");
    }
    if (NodeId alpha = find_key(frame, "styled.alpha")) {
        check(near(node_rect(frame, alpha).h, 28.0f), "typed alpha lane height");
        const Node& an = frame.node(alpha);
        check(!an.children.empty() && near(node_rect(frame, an.children[0]).h, 6.0f),
              "typed alpha track height");
        // Checker + gradient inside the track.
        check(an.children[0] != kInvalidNode && frame.node(an.children[0]).children.size() >= 2,
              "alpha track has checker + gradient");
    }
    if (NodeId row = find_key(frame, "styled.hex_row")) {
        check(near(node_rect(frame, row).h, 32.0f), "typed input height");
        const Node& rn = frame.node(row);
        check(same_color(rn.style.bg, rgb(0x202020)) &&
                  near(rn.style.border_width, 3.0f) &&
                  same_color(rn.style.border_color, rgb(0x303030)) &&
                  near(rn.style.radius.tl, 4.0f),
              "typed input background/border/radius");
    }
    if (NodeId hex = find_key(frame, "styled.hex")) {
        check(near(frame.node(hex).style.font_size, 15.0f), "typed input font size");
        check(same_color(frame.node(hex).style.text_color, dark.fg), "input text theme fallback");
    }
    if (NodeId presets = find_key(frame, "styled.presets")) {
        check(frame.node(presets).style.grid_cols.count == 2, "typed preset columns");
        check(frame.node(presets).children.size() == 3, "custom preset count/order");
        if (!frame.node(presets).children.empty()) {
            const Node& s0 = frame.node(frame.node(presets).children[0]);
            const Node& s1 = frame.node(frame.node(presets).children[1]);
            const Node& s2 = frame.node(frame.node(presets).children[2]);
            check(same_color(s0.style.bg, rgb(0xaabbcc)) &&
                      same_color(s1.style.bg, rgb(0x112233)) &&
                      same_color(s2.style.bg, rgb(0x00ff00)),
                  "custom preset order/colours");
            check(near(s0.style.radius.tl, 3.0f) &&
                      near(node_rect(frame, frame.node(presets).children[0]).h, 30.0f),
                  "preset swatch size/radius");
            check(near(s1.style.border_width, 2.0f) &&
                      same_color(s1.style.border_color, rgb(0x00ff00)),
                  "active preset border uses override");
        }
    }
    if (NodeId preview = find_key(frame, "styled.preview")) {
        check(near(node_rect(frame, preview).h, 20.0f), "typed preview height");
    }

    // Invalid style strings gracefully fall back to theme.
    ColorPickerProps invalid = props_with_key("invalid_style");
    invalid.style.panel_background = "not-a-colour";
    invalid.style.panel_border_color = "#12";
    root = mount_picker(frame, ui, gen, invalid);
    if (root != kInvalidNode) {
        check(same_color(frame.node(root).style.bg, dark.surface) &&
                  same_color(frame.node(root).style.border_color, dark.border),
              "invalid style colour props fall back to theme");
    }

    // Compact scaling via typed props, explicit override wins.
    ColorPickerProps compact = props_with_key("compact");
    compact.compact = true;
    compact.style.gradient_height = 90.0f;
    root = mount_picker(frame, ui, gen, compact);
    if (root != kInvalidNode) {
        check(near(frame.node(root).style.padding.left, 8.0f), "compact padding");
        check(near(frame.node(root).style.gap, 5.0f), "compact gap");
    }
    if (NodeId field = find_key(frame, "compact.field")) {
        check(near(node_rect(frame, field).h, 90.0f), "explicit style overrides compact height");
    }
    if (NodeId hue = find_key(frame, "compact.hue")) {
        check(near(node_rect(frame, hue).h, 14.0f), "compact hue lane scales");
    }
}

void test_interactions() {
    TestUi ui;
    ui.use_theme(Theme::dark());
    Frame frame;
    uint32_t gen = 0;
    const Theme dark = Theme::dark();

    // ── SV field: click corners, drag inside/outside, thumb alignment ─────
    ColorPickerProps sv = props_with_key("sv");
    sv.value = "#ff0000";
    sv.width = 300;
    mount_picker(frame, ui, gen, sv);
    NodeId field = find_key(frame, "sv.field");
    check(field != kInvalidNode, "SV field exists");
    if (field != kInvalidNode) {
        const Rect fr = node_rect(frame, field);
        const float content_w = fr.w;
        check(near(fr.w, 300.0 - 2.0 * (14.0 + 1.0), 0.05),
              "field width accounts for panel padding + border");
        check(near(fr.h, 150.0, 0.05), "field height default");

        // Anywhere on the field (including children overlays) resolves to field.
        NodeId thumb_id = find_key(frame, "sv.field_thumb");
        check(thumb_id != kInvalidNode, "SV thumb exists");
        if (thumb_id != kInvalidNode) {
            const Rect tr = node_rect(frame, thumb_id);
            const float tx = std::clamp(tr.x + tr.w * 0.5f, fr.x + 0.5f, fr.x + fr.w - 0.5f);
            const float ty = std::clamp(tr.y + tr.h * 0.5f, fr.y + 0.5f, fr.y + fr.h - 0.5f);
            check(input::draggable_at(frame, tx, ty) == field,
                  "SV thumb overlay resolves to field drag surface");
        }
        check(input::draggable_at(frame, fr.x + fr.w * 0.5f, fr.y + fr.h * 0.5f) == field,
              "SV gradient overlay resolves to field drag surface");

        // Press at top-left -> white (s=0, v=1), immediately on press.
        input::dispatch_drag(frame, field, fr.x, fr.y);
        check(ui.state().get_string("sv") == "#ffffff", "SV click top-left -> white");
        check(near(ui.state().get_float("sv.s"), 0.0) &&
                  near(ui.state().get_float("sv.v"), 1.0),
              "SV click top-left channels");

        // Drag to bottom-right -> black; hue survives grey/black.
        input::dispatch_drag(frame, field, fr.x + fr.w, fr.y + fr.h);
        check(ui.state().get_string("sv") == "#000000", "SV bottom-right -> black");
        check(near(ui.state().get_float("sv.h"), 0.0), "SV black preserves hue");

        // Mid point maps exactly to s=0.5, v=0.5.
        input::dispatch_drag(frame, field, fr.x + fr.w * 0.5f, fr.y + fr.h * 0.5f);
        check(near(ui.state().get_float("sv.s"), 0.5) &&
                  near(ui.state().get_float("sv.v"), 0.5),
              "SV mid click maps exact s/v");

        // Outside bounds clamps to edges.
        input::dispatch_drag(frame, field, fr.x + fr.w + 80.0f, fr.y - 80.0f);
        check(near(ui.state().get_float("sv.s"), 1.0) &&
                  near(ui.state().get_float("sv.v"), 1.0),
              "SV drag outside right/top clamps");
        input::dispatch_drag(frame, field, fr.x - 80.0f, fr.y + fr.h + 80.0f);
        check(near(ui.state().get_float("sv.s"), 0.0) &&
                  near(ui.state().get_float("sv.v"), 0.0),
              "SV drag outside left/bottom clamps");
    }

    // ── Hue slider: click/drag mapping, no wrap jump, thumb alignment ─────
    ColorPickerProps hue_props = props_with_key("hue");
    hue_props.value = "#ff0000";
    hue_props.width = 300;
    mount_picker(frame, ui, gen, hue_props);
    NodeId hue = find_key(frame, "hue.hue");
    check(hue != kInvalidNode, "hue lane exists");
    if (hue != kInvalidNode) {
        const Rect hr = node_rect(frame, hue);
        check(input::draggable_at(frame, hr.x + hr.w * 0.5f, hr.y + hr.h * 0.5f) == hue,
              "hue track/overlay resolves to hue drag surface");
        if (NodeId ht = find_key(frame, "hue.hue_thumb"); ht != kInvalidNode) {
            const Rect tr = node_rect(frame, ht);
            const float tx = std::clamp(tr.x + tr.w * 0.5f, hr.x + 0.5f, hr.x + hr.w - 0.5f);
            check(input::draggable_at(frame, tx, tr.y + tr.h * 0.5f) == hue,
                  "hue thumb overlay resolves to hue drag surface");
        }
        input::dispatch_drag(frame, hue, hr.x + hr.w * 0.25f, hr.y + hr.h * 0.5f);
        check(near(ui.state().get_float("hue.h"), 90.0, 0.05),
              "hue click 25% -> 90 degrees");
        check(ui.state().get_string("hue") == "#80ff00", "hue 90 + S/V 1 -> #80ff00");

        input::dispatch_drag(frame, hue, hr.x + hr.w * 0.5f, hr.y + hr.h * 0.5f);
        check(near(ui.state().get_float("hue.h"), 180.0, 0.05),
              "hue click 50% -> 180 degrees");
        check(ui.state().get_string("hue") == "#00ffff", "hue 180 -> cyan");

        // Right edge is 360 (red) and stays at the right end, no jump to 0.
        input::dispatch_drag(frame, hue, hr.x + hr.w, hr.y + hr.h * 0.5f);
        check(near(ui.state().get_float("hue.h"), 360.0, 0.05),
              "hue right edge is 360 end stop");
        check(ui.state().get_string("hue") == "#ff0000", "hue 360 -> red");

        // Rebuild from state: thumb centers match slider value/pointer exact.
        mount_picker(frame, ui, gen, hue_props);
        hue = find_key(frame, "hue.hue");
        const Rect hr2 = node_rect(frame, hue);
        if (NodeId ht = find_key(frame, "hue.hue_thumb"); ht != kInvalidNode) {
            const Rect tr = node_rect(frame, ht);
            check(near(tr.x + tr.w * 0.5f, hr2.x + hr2.w, 0.1),
                  "hue thumb center aligns with right edge at h=360");
        } else {
            check(false, "hue thumb exists after rebuild");
        }
        input::dispatch_drag(frame, hue, hr2.x + hr2.w * 0.5f, hr2.y + hr2.h * 0.5f);
        mount_picker(frame, ui, gen, hue_props);
        hue = find_key(frame, "hue.hue");
        const Rect hr3 = node_rect(frame, hue);
        if (NodeId ht = find_key(frame, "hue.hue_thumb"); ht != kInvalidNode) {
            const Rect tr = node_rect(frame, ht);
            check(near(tr.x + tr.w * 0.5f, hr3.x + hr3.w * 0.5f, 0.1),
                  "hue thumb center aligns with pointer at 50%");
        }
        // Outside bounds clamps.
        input::dispatch_drag(frame, hue, hr3.x - 100.0f, hr3.y);
        check(near(ui.state().get_float("hue.h"), 0.0, 0.05), "hue drag left clamps to 0");
        input::dispatch_drag(frame, hue, hr3.x + hr3.w + 100.0f, hr3.y);
        check(near(ui.state().get_float("hue.h"), 360.0, 0.05), "hue drag right clamps to 360");
    }

    // Hue survives black and grey; changing hue updates stored/field gradient.
    ColorPickerProps preserve = props_with_key("preserve");
    preserve.value = "#ff0000";
    preserve.width = 300;
    mount_picker(frame, ui, gen, preserve);
    NodeId pf = find_key(frame, "preserve.field");
    NodeId ph = find_key(frame, "preserve.hue");
    if (pf != kInvalidNode && ph != kInvalidNode) {
        const Rect pr = node_rect(frame, pf);
        const Rect phr = node_rect(frame, ph);
        input::dispatch_drag(frame, ph, phr.x + phr.w * 0.5f, phr.y + phr.h * 0.5f);
        check(near(ui.state().get_float("preserve.h"), 180.0, 0.05), "preserve hue set 180");
        const std::string hue_hex = ui.state().get_string("preserve");
        // Drag SV to black: hex black, hue stays 180.
        input::dispatch_drag(frame, pf, pr.x + pr.w * 0.2f, pr.y + pr.h);
        check(ui.state().get_string("preserve") == "#000000", "SV black after hue");
        check(near(ui.state().get_float("preserve.h"), 180.0, 0.05),
              "black preserves stored hue");
        // Rebuild: hue thumb stays mid, field gradient starts at hue 180.
        mount_picker(frame, ui, gen, preserve);
        NodeId nt = find_key(frame, "preserve.hue_thumb");
        NodeId nh = find_key(frame, "preserve.hue");
        check(nt != kInvalidNode && nh != kInvalidNode, "rebuilt preserve controls");
        if (nt != kInvalidNode && nh != kInvalidNode) {
            const Rect nr = node_rect(frame, nh);
            const Rect tr = node_rect(frame, nt);
            check(near(tr.x + tr.w * 0.5f, nr.x + nr.w * 0.5f, 0.1),
                  "hue thumb preserves 180 on black");
        }
        if (NodeId nf = find_key(frame, "preserve.field"); nf != kInvalidNode) {
            const Node& fn = frame.node(nf);
            if (!fn.children.empty()) {
                const Node& surface = frame.node(fn.children[0]);
                if (!surface.children.empty()) {
                    const Node& ramp = frame.node(surface.children[0]);
                    const Color expected = rgb(0x00ffff);
                    check(ramp.style.gradient.enabled &&
                              same_color(ramp.style.gradient.from, expected),
                          "field hue ramp uses preserved hue");
                }
            }
        }
        // Drag SV to top-left white: hue stays 180.
        mount_picker(frame, ui, gen, preserve);
        pf = find_key(frame, "preserve.field");
        const Rect wr = node_rect(frame, pf);
        input::dispatch_drag(frame, pf, wr.x, wr.y);
        check(ui.state().get_string("preserve") == "#ffffff", "SV top-left white");
        check(near(ui.state().get_float("preserve.h"), 180.0, 0.05),
              "white preserves stored hue");
    }

    // Grey stays grey when hue changes, but stored hue updates for later.
    ColorPickerProps grey = props_with_key("grey");
    grey.value = "#808080";
    grey.width = 300;
    mount_picker(frame, ui, gen, grey);
    NodeId gh = find_key(frame, "grey.hue");
    if (gh != kInvalidNode) {
        const Rect gr = node_rect(frame, gh);
        input::dispatch_drag(frame, gh, gr.x + gr.w * 0.5f, gr.y + gr.h * 0.5f);
        check(ui.state().get_string("grey") == "#808080", "grey hue drag keeps hex grey");
        check(near(ui.state().get_float("grey.h"), 180.0, 0.05), "grey stores picked hue");
        mount_picker(frame, ui, gen, grey);
        if (NodeId gt = find_key(frame, "grey.hue_thumb"); gt != kInvalidNode) {
            const Rect gr2 = node_rect(frame, find_key(frame, "grey.hue"));
            const Rect tr = node_rect(frame, gt);
            check(near(tr.x + tr.w * 0.5f, gr2.x + gr2.w * 0.5f, 0.1),
                  "grey keeps hue thumb position");
        }
    }

    // ── Alpha slider: state, mapping, clamp, thumb alignment, overlays ────
    ColorPickerProps ap = props_with_key("alpha");
    ap.value = "#336699";
    ap.width = 300;
    ap.show_alpha = true;
    ap.alpha = 0.4;
    mount_picker(frame, ui, gen, ap);
    check(near(ui.state().get_float("alpha.a"), 0.4), "alpha seeded from props.alpha");
    NodeId alpha = find_key(frame, "alpha.alpha");
    check(alpha != kInvalidNode, "alpha lane exists");
    if (alpha != kInvalidNode) {
        const Rect ar = node_rect(frame, alpha);
        if (NodeId at = find_key(frame, "alpha.alpha_thumb"); at != kInvalidNode) {
            const Rect tr = node_rect(frame, at);
            check(near(tr.x + tr.w * 0.5f, ar.x + ar.w * 0.4, 0.1),
                  "alpha thumb aligns with initial alpha");
            const float tx = std::clamp(tr.x + tr.w * 0.5f, ar.x + 0.5f, ar.x + ar.w - 0.5f);
            const float ty = std::clamp(tr.y + tr.h * 0.5f, ar.y + 0.5f, ar.y + ar.h - 0.5f);
            check(input::draggable_at(frame, tx, ty) == alpha,
                  "alpha thumb overlay resolves to alpha surface");
        }
        check(input::draggable_at(frame, ar.x + ar.w * 0.6f, ar.y + ar.h * 0.5f) == alpha,
              "alpha checker/gradient overlay resolves to alpha surface");
        input::dispatch_drag(frame, alpha, ar.x + ar.w * 0.25f, ar.y + ar.h * 0.5f);
        check(near(ui.state().get_float("alpha.a"), 0.25, 0.001),
              "alpha click 25% sets 0.25");
        input::dispatch_drag(frame, alpha, ar.x + ar.w + 60.0f, ar.y);
        check(near(ui.state().get_float("alpha.a"), 1.0), "alpha drag right clamps to 1");
        input::dispatch_drag(frame, alpha, ar.x - 60.0f, ar.y);
        check(near(ui.state().get_float("alpha.a"), 0.0), "alpha drag left clamps to 0");
        input::dispatch_drag(frame, alpha, ar.x + ar.w * 0.75f, ar.y);
        mount_picker(frame, ui, gen, ap);
        alpha = find_key(frame, "alpha.alpha");
        const Rect ar2 = node_rect(frame, alpha);
        NodeId at = find_key(frame, "alpha.alpha_thumb");
        check(at != kInvalidNode &&
                  near(node_rect(frame, at).x + node_rect(frame, at).w * 0.5f,
                       ar2.x + ar2.w * 0.75, 0.1),
              "alpha thumb tracks pointer after rebuild");
        // Dragging alpha did not alter RGB hex.
        check(ui.state().get_string("alpha") == "#336699", "alpha drag keeps RGB hex");
    }

    // ── Hex editing: partial/invalid ignored, valid commits, stable key ───
    ColorPickerProps hp = props_with_key("hex");
    hp.value = "#123456";
    hp.width = 300;
    mount_picker(frame, ui, gen, hp);
    NodeId hex_node = find_key(frame, "hex.hex");
    check(hex_node != kInvalidNode && frame.node(hex_node).editable,
          "hex editable node exists");
    if (hex_node != kInvalidNode) {
        check(frame.node(hex_node).text == "123456", "hex text shows digits only");
        check(frame.node(hex_node).edit_mirror_text,
              "hex editable opts into external text mirroring");
        {
            const Rect hr = node_rect(frame, hex_node);
            check(input::draggable_at(frame, hr.x + hr.w * 0.5f, hr.y + hr.h * 0.5f) ==
                      kInvalidNode,
                  "hex text is not hijacked by any drag surface");
            check(input::text_at(frame, hr.x + hr.w * 0.5f, hr.y + hr.h * 0.5f) == hex_node,
                  "hex editable resolves as editable text");
        }
        auto handler = frame.node(hex_node).on_text_change;
        check(static_cast<bool>(handler), "hex field has text change handler");
        if (handler) {
            handler("ff00");
            check(ui.state().get_string("hex") == "#123456", "partial hex ignored");
            handler("zzzzzz");
            check(ui.state().get_string("hex") == "#123456", "invalid hex ignored");
            handler("");
            check(ui.state().get_string("hex") == "#123456", "cleared hex ignored");
            handler("#12345678");
            check(ui.state().get_string("hex") == "#123456", "too-long hex ignored");
            handler("FF00AA");
            check(ui.state().get_string("hex") == "#ff00aa",
                  "six valid hex digits commit lowercase");
            logic::Hsv h{};
            logic::hex_to_hsv("#ff00aa", h);
            check(near(ui.state().get_float("hex.h"), h.h, 0.05) &&
                      near(ui.state().get_float("hex.s"), h.s, 0.001) &&
                      near(ui.state().get_float("hex.v"), h.v, 0.001),
                  "hex commit updates stored HSV");
            handler("#00ff00");
            check(ui.state().get_string("hex") == "#00ff00", "paste with # commits");
            handler("abcdef");
            check(ui.state().get_string("hex") == "#abcdef", "lowercase hex commits");
            handler(""); // stays
            check(ui.state().get_string("hex") == "#abcdef", "clear does not commit");
        }
        // Rebuild keeps editable key stable and mirrors state into node text.
        mount_picker(frame, ui, gen, hp);
        hex_node = find_key(frame, "hex.hex");
        check(hex_node != kInvalidNode && frame.node(hex_node).key == "hex.hex" &&
                  frame.node(hex_node).text == "abcdef",
              "hex editable key stable and mirrors committed colour");

        // Changing the value prop externally updates state + HSV.
        hp.value = "#1234AB";
        mount_picker(frame, ui, gen, hp);
        check(ui.state().get_string("hex") == "#1234ab",
              "changed value prop updates state");
        hex_node = find_key(frame, "hex.hex");
        check(hex_node != kInvalidNode && frame.node(hex_node).text == "1234ab",
              "changed value prop updates hex display");
        logic::Hsv h2{};
        logic::hex_to_hsv("#1234ab", h2);
        check(near(ui.state().get_float("hex.h"), h2.h, 0.05) &&
                  near(ui.state().get_float("hex.s"), h2.s, 0.001),
              "changed value prop updates HSV");

        // Fixed value prop yields to later user edits.
        if (handler) handler("112233");
        check(ui.state().get_string("hex") == "#112233", "hex edit after prop change");
        mount_picker(frame, ui, gen, hp); // hp.value is still "#1234AB"
        check(ui.state().get_string("hex") == "#112233",
              "unchanged value prop does not revert user edit");
        check(find_key(frame, "hex.hex") != kInvalidNode &&
                  frame.node(find_key(frame, "hex.hex")).text == "112233",
              "hex display keeps user edit");
    }
    // Clicking the hex row background focuses the editable key.
    if (NodeId row = find_key(frame, "hex.hex_row"); row != kInvalidNode) {
        const Rect rr = node_rect(frame, row);
        ui.focus_request.clear();
        const bool clicked = input::dispatch_click(frame, rr.x + 2.0f, rr.y + rr.h * 0.5f);
        check(clicked && ui.focus_request == "hex.hex",
              "clicking hex row background requests hex edit focus");
    }

    // ── Copy button actually copies current hex to clipboard ──────────────
    ColorPickerProps cp = props_with_key("copy");
    cp.value = "#a1b2c3";
    cp.width = 300;
    mount_picker(frame, ui, gen, cp);
    NodeId copy = find_key(frame, "copy.copy");
    check(copy != kInvalidNode, "copy button node exists");
    if (copy != kInvalidNode) {
        const Rect cr = node_rect(frame, copy);
        check(input::clickable_at(frame, cr.x + cr.w * 0.5f, cr.y + cr.h * 0.5f) == copy,
              "copy icon overlay resolves to copy button");
        ui.clipboard.clear();
        const int before = ui.clipboard_calls;
        const bool clicked = input::dispatch_click(frame, cr.x + cr.w * 0.5f,
                                                   cr.y + cr.h * 0.5f);
        check(clicked && ui.clipboard == "#a1b2c3" && ui.clipboard_calls == before + 1,
              "copy click writes current hex to clipboard");
        check(ui.state().get_string("copy") == "#a1b2c3",
              "copy click leaves colour unchanged");
        // After colour changes + rebuild, copy copies the new value.
        ui.state().set_string("copy", "#ff8800");
        mount_picker(frame, ui, gen, cp);
        copy = find_key(frame, "copy.copy");
        const Rect cr2 = node_rect(frame, copy);
        input::dispatch_click(frame, cr2.x + cr2.w * 0.5f, cr2.y + cr2.h * 0.5f);
        check(ui.clipboard == "#ff8800", "copy follows state after rebuild");
    }

    // ── Presets: click selects, active border updates after rebuild ───────
    ColorPickerProps pp = props_with_key("preset");
    pp.width = 300;
    pp.value = "#808080";
    pp.presets = {"#ff0000", "bogus", "#00ff00", "#0000ff"};
    mount_picker(frame, ui, gen, pp);
    NodeId sw1 = find_key(frame, "preset.preset.1");
    check(find_key(frame, "preset.preset.2") != kInvalidNode &&
              find_key(frame, "preset.preset.3") == kInvalidNode,
          "custom presets preserve order/skip invalid");
    if (sw1 != kInvalidNode) {
        const Rect sr = node_rect(frame, sw1);
        check(sr.w > 0.0f && sr.h > 0.0f, "preset swatch laid out in grid");
        const bool clicked = input::dispatch_click(frame, sr.x + sr.w * 0.5f,
                                                   sr.y + sr.h * 0.5f);
        check(clicked && ui.state().get_string("preset") == "#00ff00",
              "preset click commits swatch colour");
        mount_picker(frame, ui, gen, pp);
        sw1 = find_key(frame, "preset.preset.1");
        NodeId sw0 = find_key(frame, "preset.preset.0");
        if (sw1 != kInvalidNode && sw0 != kInvalidNode) {
            check(near(frame.node(sw1).style.border_width, 2.0f) &&
                      same_color(frame.node(sw1).style.border_color, dark.primary),
                  "active preset uses active border style");
            check(near(frame.node(sw0).style.border_width, 1.0f) &&
                      same_color(frame.node(sw0).style.border_color, dark.border),
                  "inactive preset uses normal border style");
        } else {
            check(false, "preset nodes after rebuild");
        }
    }

    // ── Multiple pickers with different state_key stay independent ────────
    frame.begin(900.0f, 980.0f, ++gen);
    detail::set_frame(&frame);
    ColorPickerProps left;
    left.state_key = "left";
    left.value = "#ff0000";
    left.width = 300;
    ColorPickerProps right;
    right.state_key = "right";
    right.value = "#00ff00";
    right.width = 300;
    Element row = div().flex().gap(20.0f).p(30.0f);
    row.child(colorpicker::build(ui, left)).child(colorpicker::build(ui, right));
    frame.append(frame.root(), row.id());
    layout::compute(frame, frame.root(), 900.0f, 980.0f, 1.0f);
    check(ui.state().get_string("left") == "#ff0000" &&
              ui.state().get_string("right") == "#00ff00",
          "independent pickers seed separate state");
    NodeId lf = find_key(frame, "left.field");
    NodeId rf = find_key(frame, "right.field");
    check(lf != kInvalidNode && rf != kInvalidNode, "both picker fields exist");
    if (lf != kInvalidNode && rf != kInvalidNode) {
        const Rect lr = node_rect(frame, lf);
        const Rect rr = node_rect(frame, rf);
        // Left picker is offset by row padding/gap; coordinates still map local.
        input::dispatch_drag(frame, lf, lr.x + lr.w * 0.25f, lr.y + lr.h * 0.2f);
        check(near(ui.state().get_float("left.s"), 0.25, 0.001) &&
                  near(ui.state().get_float("left.v"), 0.8, 0.001),
              "pick with parent offset maps local coordinates");
        check(ui.state().get_string("right") == "#00ff00" &&
                  near(ui.state().get_float("right.s"), 1.0),
              "dragging left picker leaves right picker untouched");
        const std::string left_hex = ui.state().get_string("left");
        input::dispatch_drag(frame, rf, rr.x + rr.w, rr.y + rr.h);
        check(ui.state().get_string("right") == "#000000" &&
                  ui.state().get_string("left") == left_hex,
              "dragging right picker leaves left picker untouched");
        Props lp;
        lp.set("state_key", "left");
        Props rp;
        rp.set("state_key", "right");
        check(colorpicker_selected(ui, lp) == left_hex &&
                  colorpicker_selected(ui, rp) == "#000000",
              "selected helper reads independent state keys");
        check(ui.state().get_float("left.s") > 0.0f &&
                  ui.state().get_float("left.v") > 0.0f,
              "left picker state preserved");
        check(ui.state().get_float("right.v") == 0.0f &&
                  ui.state().get_float("right.h") == 120.0f,
              "right picker state updated by right drag with hue preserved");
    }

    // ── Disabled picker does not react to clicks/drags ────────────────────
    ColorPickerProps disabled = props_with_key("disabled");
    disabled.value = "#123456";
    disabled.disabled = true;
    disabled.show_alpha = true;
    mount_picker(frame, ui, gen, disabled);
    check(find_key(frame, "disabled.field") != kInvalidNode &&
              input::draggable_at(frame, node_rect(frame, find_key(frame, "disabled.field")).x + 10,
                                  node_rect(frame, find_key(frame, "disabled.field")).y + 10) ==
                  kInvalidNode,
          "disabled field is not draggable");
    NodeId dhex = find_key(frame, "disabled.hex");
    check(dhex != kInvalidNode && !frame.node(dhex).editable, "disabled hex not editable");
    NodeId dcopy = find_key(frame, "disabled.copy");
    check(dcopy != kInvalidNode && !frame.node(dcopy).on_click,
          "disabled copy has no click handler");
    check(ui.state().get_string("disabled") == "#123456", "disabled state untouched");

    // ── Light theme renders theme-driven defaults in real nodes ───────────
    ui.use_theme(Theme::light());
    const Theme light = Theme::light();
    ColorPickerProps lt = props_with_key("light");
    lt.show_alpha = true;
    mount_picker(frame, ui, gen, lt);
    NodeId lroot = find_key(frame, "light");
    NodeId lrow = find_key(frame, "light.hex_row");
    check(lroot != kInvalidNode &&
              same_color(frame.node(lroot).style.bg, light.surface) &&
              same_color(frame.node(lroot).style.border_color, light.border),
          "light theme picker panel uses light theme tokens");
    check(lrow != kInvalidNode &&
              same_color(frame.node(lrow).style.bg, light.surface_alt) &&
              same_color(frame.node(lrow).style.border_color, light.border),
          "light theme input uses light theme tokens");
    if (NodeId lfield = find_key(frame, "light.field_thumb"); lfield != kInvalidNode) {
        check(same_color(frame.node(lfield).style.bg, light.fg),
              "light theme field thumb uses light fg");
    }
}

} // namespace
void test_extended_style_resolution() {
    const Theme dark = Theme::dark();
    Theme::set(dark);

    ColorPickerStyle s{};
    const logic::ResolvedStyle defaults = logic::resolve_style(s, dark, false);
    check(defaults.panel.has_shadow && defaults.panel.shadows.count == 1 &&
              near(defaults.panel.radius.tl, dark.radius_md) &&
              near(defaults.panel.corners.tl, -1.0f),
          "default panel resolved extended shadow/radius");
    check(defaults.gradient_thumb.has_shadow && defaults.gradient_thumb.shadows.count == 1 &&
              near(defaults.gradient_border_width, 0.0) &&
              near(defaults.copy_border_width, 0.0),
          "default thumb shadow and auto border width 0");

    s.panel.corners.tl = 14.0f;
    s.panel.corners.br = 2.0f;
    s.gradient_field.corners.tr = 3.0f;
    s.gradient_thumb.corners.bl = 0.0f;

    ShadowLayer inner;
    inner.dx = 1.0f; inner.dy = 2.0f; inner.blur = 5.0f; inner.spread = 1.0f;
    inner.color = rgb(0xff0000);
    ShadowLayer outer;
    outer.dx = -2.0f; outer.dy = 8.0f; outer.blur = 20.0f; outer.spread = -1.0f;
    outer.color = rgb(0x0000ff);
    ShadowLayer extra;
    extra.dx = 0.0f; extra.dy = 12.0f; extra.blur = 24.0f;
    s.panel.shadow_layers = std::vector<ShadowLayer>{inner, outer};
    s.gradient_thumb.shadow_layers =
        std::vector<ShadowLayer>{outer, inner, extra, extra, extra};

    ShadowLayer single;
    single.dx = 3.0f; single.dy = 4.0f; single.blur = 9.0f; single.spread = 2.0f;
    single.color = dark.primary;
    s.hue_track.shadow = single;
    s.preview.shadow_preset = ShadowPreset::Lg;
    s.input.shadow_preset = ShadowPreset::Off;

    s.panel.border_gradient = make_gradient("primary", "#ff0000", "success", 135.0f);
    s.gradient_field.border_gradient = make_gradient("#112233", "#445566", 90.0f);
    s.gradient_thumb.border_gradient =
        make_gradient("#000000", "#111111", "#222222", "#333333", 45.0f);
    s.preview.background_gradient = make_gradient("#000000", "#ffffff", 90.0f);
    s.copy.background_gradient = make_gradient("#112233", "#445566", 15.0f);

    BorderBeam beam;
    beam.width = 2.5f; beam.glow = 10.0f; beam.glow_strength = 0.7f;
    beam.speed = 1.5f; beam.angle = 30.0f; beam.softness = 0.6f; beam.beam = 0.4f;
    beam.from = rgb(0x123456); beam.to = rgb(0x654321);
    s.hue_thumb.beam = beam;
    s.copy.opacity = 0.4f;
    ClipPath clip;
    clip.kind = ClipPathKind::Circle;
    s.preview.clip_path = clip;

    const logic::ResolvedStyle r = logic::resolve_style(s, dark, false);
    check(near(r.panel.radius.tl, 14.0) && near(r.panel.radius.br, 2.0) &&
              near(r.panel.radius.tr, r.panel_radius) &&
              near(r.panel.radius.bl, r.panel_radius),
          "panel per-corner radii override while unset corners inherit");
    check(near(r.gradient_field.radius.tr, 3.0) &&
              near(r.gradient_field.radius.tl, r.gradient_radius),
          "field per-corner radius override");
    check(near(r.gradient_thumb.radius.bl, 0.0) &&
              near(r.gradient_thumb.radius.tl, r.gradient_thumb_radius),
          "thumb explicit zero corner radius wins over uniform");

    check(r.panel.has_shadow && r.panel.shadows.count == 2,
          "panel custom shadow stack resolved");
    check(near(r.panel.shadows.layers[0].dx, 1.0) &&
              near(r.panel.shadows.layers[0].dy, 2.0) &&
              near(r.panel.shadows.layers[0].blur, 5.0) &&
              near(r.panel.shadows.layers[0].spread, 1.0) &&
              same_color(r.panel.shadows.layers[0].color, rgb(0xff0000)) &&
              near(r.panel.shadows.layers[1].dx, -2.0) &&
              near(r.panel.shadows.layers[1].dy, 8.0) &&
              near(r.panel.shadows.layers[1].blur, 20.0) &&
              same_color(r.panel.shadows.layers[1].color, rgb(0x0000ff)),
          "panel multi-layer shadow fields preserved");
    check(r.gradient_thumb.shadows.count == 4 &&
              near(r.gradient_thumb.shadows.layers[3].dy, 12.0),
          "shadow stack clamps to kMaxShadowLayers (4)");
    check(r.hue_track.has_shadow && r.hue_track.shadows.count == 1 &&
              near(r.hue_track.shadows.layers[0].dx, 3.0) &&
              near(r.hue_track.shadows.layers[0].blur, 9.0) &&
              same_color(r.hue_track.shadows.layers[0].color, dark.primary),
          "single ShadowLayer convenience resolved");
    check(r.preview.shadows.count == 1 &&
              near(r.preview.shadows.layers[0].dy, dark.shadow_dy_lg) &&
              near(r.preview.shadows.layers[0].blur, dark.shadow_blur_lg),
          "shadow_preset Lg falls back to theme shadow tokens");
    check(r.input.has_shadow && r.input.shadows.count == 0,
          "shadow_preset Off disables shadow");

    check(r.panel.border_gradient.enabled && r.panel.border_gradient.stop_count == 3 &&
              near(r.panel.border_gradient.angle, 135.0f) &&
              same_color(r.panel.border_gradient.stops[0].color, dark.primary) &&
              same_color(r.panel.border_gradient.stops[1].color, rgb(0xff0000)) &&
              same_color(r.panel.border_gradient.stops[2].color, dark.success) &&
              near(r.panel.border_gradient.stops[1].position, 0.5f),
          "panel 3-stop border gradient stops/angle resolved");
    check(r.gradient_field.border_gradient.enabled &&
              r.gradient_field.border_gradient.stop_count == 2 &&
              near(r.gradient_field.border_gradient.angle, 90.0f) &&
              same_color(r.gradient_field.border_gradient.stops[0].color,
                         rgb(0x112233)) &&
              same_color(r.gradient_field.border_gradient.stops[1].color,
                         rgb(0x445566)) &&
              near(r.gradient_border_width, 1.0),
          "field 2-stop border gradient and auto border width");
    check(r.gradient_thumb.border_gradient.enabled &&
              r.gradient_thumb.border_gradient.stop_count == 4 &&
              near(r.gradient_thumb.border_gradient.stops[0].position, 0.0f) &&
              near(r.gradient_thumb.border_gradient.stops[1].position, 1.0f / 3.0f) &&
              near(r.gradient_thumb.border_gradient.stops[2].position, 2.0f / 3.0f) &&
              near(r.gradient_thumb.border_gradient.stops[3].position, 1.0f) &&
              near(r.gradient_thumb.border_gradient.angle, 45.0f),
          "4-stop border gradient auto positions and angle");
    check(r.preview.background_gradient.enabled &&
              r.preview.background_gradient.kind == GradientKind::Linear &&
              r.preview.background_gradient.stop_count == 2 &&
              near(r.preview.background_gradient.angle, 90.0f) &&
              same_color(r.preview.background_gradient.from, rgb(0x000000)) &&
              same_color(r.preview.background_gradient.to, rgb(0xffffff)),
          "background gradient resolved for preview");
    check(r.copy.background_gradient.enabled &&
              same_color(r.copy.background_gradient.from, rgb(0x112233)) &&
              same_color(r.copy.background_gradient.to, rgb(0x445566)),
          "copy background gradient resolved");
    check(r.hue_thumb.has_beam && near(r.hue_thumb.beam.width, 2.5) &&
              near(r.hue_thumb.beam.glow, 10.0) &&
              near(r.hue_thumb.beam.glow_strength, 0.7) &&
              near(r.hue_thumb.beam.speed, 1.5) &&
              near(r.hue_thumb.beam.angle, 30.0) &&
              near(r.hue_thumb.beam.softness, 0.6) &&
              near(r.hue_thumb.beam.beam, 0.4) &&
              same_color(r.hue_thumb.beam.from, rgb(0x123456)),
          "BorderBeam params resolved on hue thumb");
    check(r.copy.has_opacity && near(r.copy.opacity, 0.4) &&
              r.preview.has_clip_path &&
              r.preview.clip_path.kind == ClipPathKind::Circle,
          "PartStyle opacity and clip_path resolved");

    // Shadow precedence: stack > single > preset > legacy boolean.
    ColorPickerStyle prec{};
    prec.panel.shadow_preset = ShadowPreset::Off;
    prec.panel.shadow_layers = std::vector<ShadowLayer>{inner};
    logic::ResolvedStyle pr = logic::resolve_style(prec, dark, false);
    check(pr.panel.shadows.count == 1 && near(pr.panel.shadows.layers[0].dx, 1.0),
          "shadow_layers overrides shadow_preset");
    prec.panel.shadow_layers.reset();
    prec.panel.shadow = single;
    pr = logic::resolve_style(prec, dark, false);
    check(pr.panel.shadows.count == 1 && near(pr.panel.shadows.layers[0].dx, 3.0),
          "single shadow overrides shadow_preset");
    prec.panel.shadow.reset();
    pr = logic::resolve_style(prec, dark, false);
    check(pr.panel.has_shadow && pr.panel.shadows.count == 0,
          "shadow_preset Off overrides legacy panel_shadow=true");
    prec.panel.shadow_preset = ShadowPreset::Inherit;
    prec.panel_shadow = false;
    pr = logic::resolve_style(prec, dark, false);
    check(pr.panel.shadows.count == 0, "legacy panel_shadow=false disables default");
    prec.panel.shadow_layers = std::vector<ShadowLayer>{};
    pr = logic::resolve_style(prec, dark, false);
    check(pr.panel.shadows.count == 0, "engaged empty shadow_layers means no shadow");

    ColorPickerStyle compact_style{};
    const logic::ResolvedStyle cr = logic::resolve_style(compact_style, dark, true);
    check(cr.panel.shadows.count == 1 &&
              near(cr.panel.shadows.layers[0].dy, dark.shadow_dy_sm) &&
              near(cr.panel.shadows.layers[0].blur, dark.shadow_blur_sm),
          "compact legacy panel shadow uses theme shadow_sm");

    ColorPickerStyle no_thumb_shadow{};
    no_thumb_shadow.gradient_thumb_shadow = false;
    no_thumb_shadow.hue_thumb_shadow = false;
    no_thumb_shadow.alpha_thumb_shadow = false;
    const logic::ResolvedStyle nt =
        logic::resolve_style(no_thumb_shadow, dark, false);
    check(nt.gradient_thumb.shadows.count == 0 &&
              nt.hue_thumb.shadows.count == 0 &&
              nt.alpha_thumb.shadows.count == 0,
          "legacy thumb shadow booleans false disable shadows");

    // Invalid gradient stop colours are skipped; fewer than 2 valid stops
    // disables the gradient (solid border remains).
    ColorPickerStyle bad{};
    bad.panel.border_gradient = make_gradient("not-a-colour", "also-bad");
    bad.preview.border_gradient = make_gradient("primary", "bogus");
    bad.gradient_field.border_gradient = make_gradient("primary", "transparent");
    const logic::ResolvedStyle br = logic::resolve_style(bad, dark, false);
    check(!br.panel.border_gradient.enabled && !br.preview.border_gradient.enabled,
          "invalid border gradient stops disable gradient");
    check(br.gradient_field.border_gradient.enabled &&
              br.gradient_field.border_gradient.stop_count == 2 &&
              br.gradient_field.border_gradient.stops[1].color.a == 0 &&
              near(br.gradient_border_width, 1.0),
          "transparent gradient stop is valid; auto border width 1");

    ColorPickerStyle zero_width{};
    zero_width.gradient_field.border_gradient = make_gradient("#fff", "#000");
    zero_width.gradient_border_width = 0.0f;
    const logic::ResolvedStyle zw = logic::resolve_style(zero_width, dark, false);
    check(zw.gradient_field.border_gradient.enabled &&
              near(zw.gradient_border_width, 0.0),
          "explicit zero field border width overrides auto width");
}

void test_extended_registry_props() {
    TestUi ui;
    ui.use_theme(Theme::dark());
    const Theme dark = Theme::dark();
    Frame frame;
    uint32_t gen = 0;
    ComponentRegistry& reg = ui.components();
    load_components(reg);

    const Props d = reg.defaults("colorpicker");
    check(d.string("panel_shadow_preset").empty() &&
              d.number("panel_shadow_dy") == 6.0 &&
              d.number("panel_radius_tl") == -1.0 &&
              !d.boolean("panel_border_beam", true) &&
              d.number("panel_border_beam_width") == -1.0 &&
              d.string("gradient_thumb_shadow_color").empty() &&
              d.number("preset_hover_opacity") == -1.0,
          "new manifest style prop defaults");

    Props p;
    p.set("state_key", "ext");
    p.set("value", "#808080");
    p.set("show_alpha", true);
    p.set("show_preview", true);
    p.set("presets", "#ffffff, #808080");

    // Panel: per-corner radii, custom single shadow, border gradient,
    // background gradient, beam, opacity.
    p.set("panel_radius", 12.0);
    p.set("panel_radius_tl", 16.0);
    p.set("panel_radius_br", 4.0);
    p.set("panel_shadow_dx", 1.0);
    p.set("panel_shadow_dy", 3.0);
    p.set("panel_shadow_blur", 5.0);
    p.set("panel_shadow_spread", 2.0);
    p.set("panel_shadow_color", "primary");
    p.set("panel_border_gradient_from", "primary");
    p.set("panel_border_gradient_mid", "#ff0000");
    p.set("panel_border_gradient_to", "success");
    p.set("panel_border_gradient_angle", 55.0);
    p.set("panel_bg_gradient_from", "#000000");
    p.set("panel_bg_gradient_to", "#ffffff");
    p.set("panel_bg_gradient_angle", 90.0);
    p.set("panel_opacity", 0.9);
    p.set("panel_border_beam", true);
    p.set("panel_border_beam_width", 2.5);
    p.set("panel_border_beam_glow", 6.0);
    p.set("panel_border_beam_glow_strength", 0.8);
    p.set("panel_border_beam_speed", 1.2);
    p.set("panel_border_beam_angle", 45.0);
    p.set("panel_border_beam_softness", 0.5);
    p.set("panel_border_beam_beam", 0.6);
    p.set("panel_border_beam_from", "#ff0000");
    p.set("panel_border_beam_to", "primary");

    // Field: auto border width from gradient, corners, single custom shadow,
    // default beam via boolean.
    p.set("gradient_radius_tl", 2.0);
    p.set("gradient_shadow_blur", 7.0);
    p.set("gradient_shadow_dy", 2.0);
    p.set("gradient_border_gradient_from", "#112233");
    p.set("gradient_border_gradient_to", "#445566");
    p.set("gradient_border_gradient_angle", 20.0);
    p.set("gradient_border_beam", true);

    // Field thumb: preset fallback shadow + corners.
    p.set("gradient_thumb_shadow_preset", "lg");
    p.set("gradient_thumb_radius_tr", 3.0);

    // Hue track/thumb: preset, border gradient, invalid-colour custom shadow,
    // corners.
    p.set("hue_track_shadow_preset", "sm");
    p.set("hue_track_border_gradient_from", "primary");
    p.set("hue_track_border_gradient_to", "#00ff00");
    p.set("hue_track_radius_tl", 5.0);
    p.set("hue_thumb_shadow_dy", 1.0);
    p.set("hue_thumb_shadow_blur", 9.0);
    p.set("hue_thumb_shadow_color", "definitely-not-a-colour");
    p.set("hue_thumb_opacity", 0.85);

    // Alpha track/thumb: legacy boolean false removes default thumb shadow.
    p.set("alpha_track_shadow_preset", "md");
    p.set("alpha_track_radius_br", 1.0);
    p.set("alpha_thumb_shadow", false);

    // Input row: corners, preset shadow, border gradient, beam.
    p.set("input_radius_tl", 6.0);
    p.set("input_shadow_preset", "md");
    p.set("input_border_gradient_from", "#ffffff");
    p.set("input_border_gradient_mid", "#888888");
    p.set("input_border_gradient_to", "#000000");
    p.set("input_border_gradient_angle", 10.0);

    // Copy: auto border width from gradient, corners, shadow preset.
    p.set("copy_border_gradient_from", "primary");
    p.set("copy_border_gradient_to", "#00ff00");
    p.set("copy_radius_tr", 7.0);
    p.set("copy_shadow_preset", "sm");

    // Presets: base + hover + active overrides.
    p.set("preset_swatch_radius_tl", 9.0);
    p.set("preset_shadow_preset", "sm");
    p.set("preset_border_gradient_from", "#111111");
    p.set("preset_border_gradient_to", "#eeeeee");
    p.set("preset_hover_radius_tr", 2.0);
    p.set("preset_hover_border_gradient_from", "#ff0000");
    p.set("preset_hover_border_gradient_to", "#0000ff");
    p.set("preset_hover_shadow_dy", 2.0);
    p.set("preset_hover_shadow_blur", 4.0);
    p.set("preset_hover_border_beam", true);
    p.set("preset_active_radius_br", 3.0);
    p.set("preset_active_shadow_dy", 3.0);
    p.set("preset_active_shadow_blur", 6.0);
    p.set("preset_active_shadow_color", "#00ff00");
    p.set("preset_active_border_gradient_from", "success");
    p.set("preset_active_border_gradient_to", "#ffffff");

    // Preview: preset shadow, background gradient, opacity, invalid gradient
    // stops fall back to the solid border.
    p.set("preview_shadow_preset", "lg");
    p.set("preview_bg_gradient_from", "#123456");
    p.set("preview_bg_gradient_to", "#654321");
    p.set("preview_opacity", 0.5);
    p.set("preview_border_gradient_from", "primary");
    p.set("preview_border_gradient_to", "bogus");

    frame.begin(420.0f, 980.0f, ++gen);
    detail::set_frame(&frame);
    Element root = reg.create("colorpicker", ui, p);
    frame.append(frame.root(), root.id());
    compute_frame(frame);

    NodeId root_id = find_key(frame, "ext");
    check(root_id != kInvalidNode, "extended registry root exists");
    if (root_id != kInvalidNode) {
        const Style& st = frame.node(root_id).style;
        check(near(st.radius.tl, 16.0f) && near(st.radius.tr, 12.0f) &&
                  near(st.radius.br, 4.0f) && near(st.radius.bl, 12.0f),
              "manifest panel per-corner radii applied");
        check(st.shadows.count == 1 && near(st.shadows.layers[0].dx, 1.0f) &&
                  near(st.shadows.layers[0].dy, 3.0f) &&
                  near(st.shadows.layers[0].blur, 5.0f) &&
                  near(st.shadows.layers[0].spread, 2.0f) &&
                  same_color(st.shadows.layers[0].color, dark.primary),
              "manifest panel single custom shadow applied");
        check(st.border_gradient.enabled && st.border_gradient.stop_count == 3 &&
                  near(st.border_gradient.angle, 55.0f) &&
                  same_color(st.border_gradient.stops[0].color, dark.primary) &&
                  same_color(st.border_gradient.stops[1].color, rgb(0xff0000)) &&
                  same_color(st.border_gradient.stops[2].color, dark.success),
              "manifest panel 3-stop border gradient applied");
        check(st.gradient.enabled && st.gradient.stop_count == 2 &&
                  near(st.gradient.angle, 90.0f) &&
                  same_color(st.gradient.from, rgb(0x000000)) &&
                  same_color(st.gradient.to, rgb(0xffffff)),
              "manifest panel background gradient applied");
        check(st.effect.kind == EffectKind::BorderBeam &&
                  near(st.effect.border_beam.width, 2.5f) &&
                  near(st.effect.border_beam.glow, 6.0f) &&
                  near(st.effect.border_beam.glow_strength, 0.8f) &&
                  near(st.effect.border_beam.speed, 1.2f) &&
                  near(st.effect.border_beam.angle, 45.0f) &&
                  near(st.effect.border_beam.softness, 0.5f) &&
                  near(st.effect.border_beam.beam, 0.6f) &&
                  same_color(st.effect.border_beam.from, rgb(0xff0000)) &&
                  same_color(st.effect.border_beam.to, dark.primary),
              "manifest panel BorderBeam props applied");
        check(near(st.opacity, 0.9f), "manifest panel opacity applied");
    }

    if (NodeId field = find_key(frame, "ext.field"); field != kInvalidNode) {
        const Style& st = frame.node(field).style;
        check(near(st.radius.tl, 2.0f) && near(st.radius.tr, 10.0f),
              "manifest field corner radius applied");
        check(near(st.border_width, 1.0f), "field border gradient auto width 1");
        check(st.border_gradient.enabled && st.border_gradient.stop_count == 2 &&
                  near(st.border_gradient.angle, 20.0f) &&
                  same_color(st.border_gradient.stops[0].color, rgb(0x112233)) &&
                  same_color(st.border_gradient.stops[1].color, rgb(0x445566)),
              "manifest field border gradient applied");
        check(st.shadows.count == 1 && near(st.shadows.layers[0].blur, 7.0f) &&
                  near(st.shadows.layers[0].dy, 2.0f),
              "manifest field custom shadow applied");
        check(st.effect.kind == EffectKind::BorderBeam &&
                  near(st.effect.border_beam.width, 1.5f) &&
                  near(st.effect.border_beam.glow, 8.0f),
              "manifest beam boolean enables default BorderBeam");
    }
    if (NodeId thumb = find_key(frame, "ext.field_thumb"); thumb != kInvalidNode) {
        const Style& st = frame.node(thumb).style;
        check(st.shadows.count == 1 &&
                  near(st.shadows.layers[0].dy, dark.shadow_dy_lg) &&
                  near(st.radius.tr, 3.0f) &&
                  near(st.radius.tl, 6.5f),
              "manifest thumb shadow preset/corner applied");
    }
    if (NodeId hue = find_key(frame, "ext.hue"); hue != kInvalidNode) {
        const Node& hn = frame.node(hue);
        if (!hn.children.empty()) {
            const Style& track = frame.node(hn.children[0]).style;
            check(track.shadows.count == 1 &&
                      near(track.shadows.layers[0].dy, dark.shadow_dy_sm) &&
                      track.border_gradient.enabled &&
                      near(track.radius.tl, 5.0f),
                  "manifest hue track preset shadow/gradient/corner applied");
        }
        NodeId ht = find_key(frame, "ext.hue_thumb");
        check(ht != kInvalidNode &&
                  frame.node(ht).style.shadows.count == 1 &&
                  near(frame.node(ht).style.shadows.layers[0].blur, 9.0f) &&
                  frame.node(ht).style.shadows.layers[0].color.a == 0 &&
                  near(frame.node(ht).style.opacity, 0.85f),
              "manifest hue thumb invalid shadow colour falls back to theme/transparent");
    }
    if (NodeId alpha = find_key(frame, "ext.alpha"); alpha != kInvalidNode) {
        const Node& an = frame.node(alpha);
        if (!an.children.empty()) {
            check(frame.node(an.children[0]).style.shadows.count == 1 &&
                      near(frame.node(an.children[0]).style.radius.br, 1.0f),
                  "manifest alpha track preset shadow/corner applied");
        }
        NodeId at = find_key(frame, "ext.alpha_thumb");
        check(at != kInvalidNode && frame.node(at).style.shadows.count == 0,
              "manifest alpha_thumb_shadow=false removes thumb shadow");
    }
    if (NodeId row = find_key(frame, "ext.hex_row"); row != kInvalidNode) {
        const Style& st = frame.node(row).style;
        check(near(st.radius.tl, 6.0f) &&
                  st.shadows.count == 1 &&
                  near(st.shadows.layers[0].dy, dark.shadow_dy_md) &&
                  st.border_gradient.enabled &&
                  st.border_gradient.stop_count == 3,
              "manifest input row extended style applied");
    }
    if (NodeId copy = find_key(frame, "ext.copy"); copy != kInvalidNode) {
        const Style& st = frame.node(copy).style;
        check(near(st.border_width, 1.0f) && near(st.radius.tr, 7.0f) &&
                  st.border_gradient.enabled && st.shadows.count == 1 &&
                  near(st.shadows.layers[0].dy, dark.shadow_dy_sm),
              "manifest copy border gradient auto width/corners/shadow applied");
    }
    if (NodeId s0 = find_key(frame, "ext.preset.0"); s0 != kInvalidNode) {
        const Node& n0 = frame.node(s0);
        const Style& base = n0.style;
        check(near(base.radius.tl, 9.0f) && base.shadows.count == 1 &&
                  base.border_gradient.enabled &&
                  base.border_gradient.stop_count == 2,
              "manifest preset base style applied");
        check(n0.has_hover_style &&
                  near(n0.hover_style->radius.tr, 2.0f) &&
                  n0.hover_style->border_gradient.enabled &&
                  same_color(n0.hover_style->border_gradient.stops[0].color,
                             rgb(0xff0000)) &&
                  same_color(n0.hover_style->border_color, dark.fg_muted) &&
                  n0.hover_style->shadows.count == 1 &&
                  near(n0.hover_style->shadows.layers[0].blur, 4.0f) &&
                  n0.hover_style->effect.kind == EffectKind::BorderBeam,
              "manifest preset hover overrides layer on base style");
    }
    if (NodeId s1 = find_key(frame, "ext.preset.1"); s1 != kInvalidNode) {
        const Style& st = frame.node(s1).style;
        check(near(st.radius.tl, 9.0f) && near(st.radius.br, 3.0f) &&
                  st.border_gradient.enabled &&
                  same_color(st.border_gradient.stops[0].color, dark.success) &&
                  st.shadows.count == 1 &&
                  near(st.shadows.layers[0].dy, 3.0f) &&
                  near(st.shadows.layers[0].blur, 6.0f) &&
                  same_color(st.shadows.layers[0].color, rgb(0x00ff00)),
              "manifest preset active overrides layer on base style");
    }
    if (NodeId preview = find_key(frame, "ext.preview"); preview != kInvalidNode) {
        const Style& st = frame.node(preview).style;
        check(st.shadows.count == 1 &&
                  near(st.shadows.layers[0].dy, dark.shadow_dy_lg) &&
                  st.gradient.enabled && st.gradient.stop_count == 2 &&
                  near(st.opacity, 0.5f) &&
                  !st.border_gradient.enabled && near(st.border_width, 1.0f),
              "manifest preview extended style + invalid gradient fallback");
    }
}

void test_extended_rendering_and_chaining() {
    TestUi ui;
    ui.use_theme(Theme::dark());
    Frame frame;
    uint32_t gen = 0;
    const Theme dark = Theme::dark();

    ColorPickerProps props = props_with_key("ext_typed");
    props.width = 300;
    props.show_alpha = true;
    props.show_preview = true;

    ShadowLayer l1;
    l1.dx = 1.0f; l1.dy = 2.0f; l1.blur = 4.0f; l1.spread = 0.5f;
    l1.color = rgb(0xff0000);
    ShadowLayer l2;
    l2.dx = -3.0f; l2.dy = 7.0f; l2.blur = 16.0f; l2.spread = 1.0f;
    l2.color = rgb(0x0000ff);
    props.style.panel.shadow_layers = std::vector<ShadowLayer>{l1, l2};
    props.style.panel.corners.tl = 15.0f;
    props.style.panel.corners.br = 3.0f;
    props.style.panel.border_gradient = make_gradient("primary", "#ff00aa", 60.0f);
    props.style.panel.background_gradient = make_gradient("surface", "surface_alt", 90.0f);
    BorderBeam beam;
    beam.width = 3.0f; beam.glow = 14.0f; beam.speed = 0.75f;
    beam.from = dark.primary; beam.to = dark.success;
    props.style.panel.beam = beam;
    props.style.panel.opacity = 0.8f;

    props.style.gradient_field.corners.tr = 4.0f;
    props.style.gradient_field.border_gradient = make_gradient("#fff", "#000", 45.0f);
    props.style.gradient_thumb.shadow_layers = std::vector<ShadowLayer>{l2, l1};
    props.style.gradient_thumb.corners.tl = 2.0f;
    props.style.gradient_thumb.beam = beam;

    props.style.hue_track.shadow_preset = ShadowPreset::Lg;
    props.style.hue_track.corners.bl = 1.0f;
    props.style.hue_thumb.border_gradient = make_gradient("#f00", "#00f", 30.0f);
    props.style.alpha_track.shadow_preset = ShadowPreset::Sm;
    props.style.alpha_thumb.opacity = 0.7f;
    props.style.input.corners.tl = 7.0f;
    props.style.input.shadow = l1;
    props.style.input.beam = beam;
    props.style.copy.border_gradient = make_gradient("#112233", "#445566", 0.0f);
    props.style.copy.corners.br = 2.0f;
    props.style.preset.corners.tl = 5.0f;
    props.style.preset.shadow_preset = ShadowPreset::Md;
    props.style.preset_hover.border_gradient = make_gradient("#ff0000", "#0000ff", 90.0f);
    props.style.preset_hover.opacity = 0.9f;
    props.style.preset_active.shadow = l2;
    props.style.preset_active.corners.br = 1.0f;
    props.style.preview.shadow_preset = ShadowPreset::Lg;
    props.style.preview.clip_path = ClipPath{};

    NodeId root_id = mount_picker(frame, ui, gen, props);
    check(root_id != kInvalidNode, "typed extended picker built");
    if (root_id != kInvalidNode) {
        const Style& st = frame.node(root_id).style;
        check(near(st.radius.tl, 15.0f) && near(st.radius.tr, dark.radius_md) &&
                  near(st.radius.br, 3.0f),
              "typed panel per-corner radii applied to node");
        check(st.shadows.count == 2 && near(st.shadows.layers[0].dx, 1.0f) &&
                  same_color(st.shadows.layers[0].color, rgb(0xff0000)) &&
                  near(st.shadows.layers[1].dx, -3.0f) &&
                  same_color(st.shadows.layers[1].color, rgb(0x0000ff)),
              "typed panel multi-layer shadow stack applied");
        check(st.border_gradient.enabled && st.border_gradient.stop_count == 2 &&
                  near(st.border_gradient.angle, 60.0f) &&
                  same_color(st.border_gradient.stops[0].color, dark.primary),
              "typed panel border gradient applied");
        check(st.gradient.enabled && st.gradient.stop_count == 2 &&
                  same_color(st.gradient.from, dark.surface) &&
                  same_color(st.gradient.to, dark.surface_alt),
              "typed panel background gradient applied");
        check(st.effect.kind == EffectKind::BorderBeam &&
                  near(st.effect.border_beam.width, 3.0f) &&
                  near(st.effect.border_beam.glow, 14.0f) &&
                  near(st.effect.border_beam.speed, 0.75f) &&
                  same_color(st.effect.border_beam.from, dark.primary) &&
                  same_color(st.effect.border_beam.to, dark.success),
              "typed panel border beam applied");
        check(near(st.opacity, 0.8f), "typed panel opacity applied");
    }
    if (NodeId field = find_key(frame, "ext_typed.field"); field != kInvalidNode) {
        const Style& st = frame.node(field).style;
        check(near(st.radius.tr, 4.0f) &&
                  st.border_gradient.enabled &&
                  near(st.border_width, 1.0f),
              "typed field corner/border gradient applied");
    }
    if (NodeId thumb = find_key(frame, "ext_typed.field_thumb"); thumb != kInvalidNode) {
        const Style& st = frame.node(thumb).style;
        check(st.shadows.count == 2 &&
                  near(st.shadows.layers[0].dy, 7.0f) &&
                  same_color(st.shadows.layers[1].color, rgb(0xff0000)) &&
                  near(st.radius.tl, 2.0f) &&
                  st.effect.kind == EffectKind::BorderBeam,
              "typed field thumb shadow stack/corner/beam applied");
    }
    if (NodeId hue_thumb = find_key(frame, "ext_typed.hue_thumb"); hue_thumb != kInvalidNode) {
        check(frame.node(hue_thumb).style.border_gradient.enabled,
              "typed hue thumb border gradient applied");
    }
    if (NodeId input = find_key(frame, "ext_typed.hex_row"); input != kInvalidNode) {
        const Style& st = frame.node(input).style;
        check(near(st.radius.tl, 7.0f) && st.shadows.count == 1 &&
                  st.effect.kind == EffectKind::BorderBeam,
              "typed input corner/single shadow/beam applied");
    }
    if (NodeId copy = find_key(frame, "ext_typed.copy"); copy != kInvalidNode) {
        const Style& st = frame.node(copy).style;
        check(st.border_gradient.enabled && near(st.border_width, 1.0f) &&
                  near(st.radius.br, 2.0f),
              "typed copy border gradient/auto width/corner applied");
    }
    if (NodeId s0 = find_key(frame, "ext_typed.preset.0"); s0 != kInvalidNode) {
        const Node& n = frame.node(s0);
        check(near(n.style.radius.tl, 5.0f) && n.style.shadows.count == 1 &&
                  n.has_hover_style && n.hover_style->border_gradient.enabled &&
                  near(n.hover_style->opacity, 0.9f),
              "typed preset base/hover style applied");
    }

    // The returned Element is the real root node and remains chainable after
    // build(); caller calls always win over build-time styling.
    ColorPickerProps chain = props_with_key("ext_chain");
    chain.width = 300;
    chain.style.panel.corners.tl = 11.0f;
    chain.style.panel.shadow_layers = std::vector<ShadowLayer>{l1, l2};
    chain.style.panel.border_gradient = make_gradient("#ff0000", "#0000ff", 10.0f);
    chain.style.panel.beam = beam;

    frame.begin(420.0f, 980.0f, ++gen);
    detail::set_frame(&frame);
    Element root = colorpicker::build(ui, chain);
    const NodeId chain_root_id = root.id();
    ShadowLayer chain_shadow;
    chain_shadow.dy = 4.0f; chain_shadow.blur = 8.0f;
    BorderBeam chain_beam;
    chain_beam.width = 4.0f; chain_beam.glow = 2.0f; chain_beam.speed = 2.0f;
    root.rounded_tl(1.0f)
        .rounded_tr(2.0f)
        .rounded_br(3.0f)
        .rounded_bl(4.0f)
        .no_shadow()
        .shadow_add(chain_shadow)
        .border_gradient(rgb(0x00ff00), rgb(0x0000ff), 120.0f)
        .border_beam(chain_beam);
    Element col = div().flex_col().items_start();
    col.child(root);
    frame.append(frame.root(), col.id());
    layout::compute(frame, frame.root(), 420.0f, 980.0f, 1.0f);

    check(chain_root_id != kInvalidNode && find_key(frame, "ext_chain") == chain_root_id,
          "build returns the root Element handle");
    if (chain_root_id != kInvalidNode) {
        const Style& st = frame.node(chain_root_id).style;
        check(near(st.radius.tl, 1.0f) && near(st.radius.tr, 2.0f) &&
                  near(st.radius.br, 3.0f) && near(st.radius.bl, 4.0f),
              "caller chaining after build overrides per-corner radii");
        check(st.shadows.count == 1 &&
                  near(st.shadows.layers[0].dy, 4.0f) &&
                  near(st.shadows.layers[0].blur, 8.0f),
              "caller no_shadow + shadow_add after build overrides build stack");
        check(st.border_gradient.enabled && st.border_gradient.stop_count == 2 &&
                  near(st.border_gradient.angle, 120.0f) &&
                  same_color(st.border_gradient.stops[0].color, rgb(0x00ff00)),
              "caller border_gradient after build overrides panel border gradient");
        check(st.effect.kind == EffectKind::BorderBeam &&
                  near(st.effect.border_beam.width, 4.0f) &&
                  near(st.effect.border_beam.glow, 2.0f) &&
                  near(st.effect.border_beam.speed, 2.0f),
              "caller border_beam after build overrides panel beam");
    }
}

int main() {
    test_logic();
    test_style_resolution();
    test_extended_style_resolution();
    test_registry_and_helpers();
    test_extended_registry_props();
    test_toggles_and_layout();
    test_interactions();
    test_extended_rendering_and_chaining();
    detail::set_frame(nullptr);
    if (g_failures > 0) {
        std::printf("%d colorpicker test(s) failed\n", g_failures);
        return 1;
    }
    std::printf("colorpicker tests passed\n");
    return 0;
}
