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

// Text layout smoke tests. Pure CPU: no window, no GPU, no font if the
// fallback resolves to an empty run.

#include <bamboo/component/registry.hpp>
#include <bamboo/core/app.hpp>
#include <bamboo/core/inspector.hpp>
#include <bamboo/components/base/BaseApi.hpp>
#include <bamboo/components/button/ButtonApi.hpp>
#include <bamboo/components/button/ButtonLogic.hpp>
#include <bamboo/components/input/InputApi.hpp>
#include <bamboo/components/checkbox/CheckboxApi.hpp>
#include <bamboo/components/containers/ContainersApi.hpp>
#include <bamboo/components/icon/IconApi.hpp>
#include <bamboo/components/checkbox/CheckboxLogic.hpp>
#include <bamboo/components/switch/SwitchApi.hpp>
#include <bamboo/components/switch/SwitchLogic.hpp>
#include <bamboo/components/contextmenu/ContextMenuApi.hpp>
#include <bamboo/components/contextmenu/ContextMenuLogic.hpp>
#include <bamboo/components/select/SelectApi.hpp>
#include <bamboo/components/select/SelectLogic.hpp>
#include <bamboo/components/icon/IconPack.hpp>
#include <bamboo/components/scroll/ScrollApi.hpp>
#include <bamboo/components/shadow/ShadowProps.hpp>
#include <bamboo/components/slider/SliderApi.hpp>
#include <bamboo/components/slider/SliderLogic.hpp>
#include <bamboo/components/text/TextApi.hpp>
#include <bamboo/components/text/TextMarkdown.hpp>
#include <bamboo/components/tooltip/TooltipApi.hpp>

#include "component/watch.hpp"
#include "input/input.hpp"
#include "layout/layout.hpp"
#include "text/text_internal.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <thread>

namespace {

int g_failures = 0;

void check(bool condition, const char* label) {
    if (condition) {
        std::printf("  ok   %s\n", label);
    } else {
        std::printf("  FAIL %s\n", label);
        ++g_failures;
    }
}

int g_lazy_entry_calls = 0;

void lazy_fake_entry(bamboo::ComponentRegistry& registry) {
    ++g_lazy_entry_calls;
    registry.register_builder(
        "lazyfake", [](bamboo::Ui&, const bamboo::Props&) { return bamboo::div(); });
}

struct TestUi final : bamboo::Ui {
    bamboo::Theme theme_value = bamboo::Theme::dark();
    bamboo::ComponentRegistry registry;
    bool overlay_visible = false;
    std::string overlay_component;
    bamboo::Props overlay_props;
    float overlay_x = 0.0f;
    float overlay_y = 0.0f;
    uint64_t next_timer = 1;
    std::map<uint64_t, std::function<void()>> timers;

    bamboo::Theme& theme() override { return theme_value; }
    bamboo::ComponentRegistry& components() override { return registry; }
    float scale() const override { return 1.0f; }
    float width() const override { return 400.0f; }
    float height() const override { return 100.0f; }
    void request_repaint() override {}
    uint64_t schedule_after(float, std::function<void()> callback) override {
        const uint64_t id = next_timer++;
        timers[id] = std::move(callback);
        return id;
    }
    void cancel_scheduled(uint64_t id) override { timers.erase(id); }
    void run_scheduled() {
        auto pending = std::move(timers);
        timers.clear();
        for (auto& entry : pending) {
            if (entry.second) entry.second();
        }
    }
    void show_overlay(std::string component, const bamboo::Props& props, float x,
                      float y) override {
        overlay_visible = true;
        overlay_component = std::move(component);
        overlay_props = props;
        overlay_x = x;
        overlay_y = y;
    }
    void hide_overlay() override { overlay_visible = false; }
};

} // namespace

int main() {
    using namespace bamboo::txt;
    using namespace bamboo::txt::api;

    std::printf("text_break\n");

    bamboo::ComponentRegistry components;
    bamboo::load_components(components);
    check(components.size() >= 1, "component folders are discovered");
    check(components.has("text"), "text component is registered");
    check(components.has("base"), "base component is registered");
    check(components.has("button"), "button component is registered");
    check(components.defaults("button").string("align") == "center",
          "button label is centered by default");
    check(components.defaults("button").boolean("border", false),
          "button border is enabled by default");
    check(components.defaults("button").number("radius") == -1.0,
          "button corners ask the theme by default");
    check(!components.defaults("button").boolean("compact", true),
          "buttons are not compact by default");

    bamboo::Frame button_frame;
    button_frame.begin(400.0f, 200.0f, 10);
    bamboo::detail::set_frame(&button_frame);
    bamboo::button::ButtonProps normal_button;
    bamboo::button::ButtonProps compact_button;
    compact_button.compact = true;
    compact_button.size = 17.0f;
    bamboo::button::ButtonProps compact_twenty_four;
    compact_twenty_four.compact = true;
    compact_twenty_four.height = 24.0f;
    bamboo::button::ButtonProps borderless_rounded;
    borderless_rounded.compact = true;
    borderless_rounded.border = false;
    borderless_rounded.radius = 8.0f;
    const bamboo::Element normal_button_node = bamboo::button::build(normal_button);
    const bamboo::Element compact_button_node = bamboo::button::build(compact_button);
    const bamboo::Element compact_twenty_four_node =
        bamboo::button::build(compact_twenty_four);
    const bamboo::Element borderless_rounded_node =
        bamboo::button::build(borderless_rounded);
    check(normal_button_node.style().height.value == 40.0f,
          "button uses its normal height by default");
    check(compact_button_node.style().height.value == 28.0f,
          "compact button reduces its height");
    check(compact_button_node.style().font_size == 17.0f,
          "compact button keeps the requested font size");
    check(compact_button_node.style().padding.left == 10.0f,
          "compact button reduces horizontal padding");
    check(compact_twenty_four_node.style().height.value == 24.0f,
          "compact height can be reduced further without touching the font");
    check(compact_twenty_four_node.style().font_size == 15.0f,
          "compact height keeps the default font size");
    check(borderless_rounded_node.style().border_width == 0.0f &&
              borderless_rounded_node.style().border_color.a == 0,
          "border=false removes the outline from a rounded button");
    check(borderless_rounded_node.style().radius.tl == 8.0f,
          "a borderless button keeps its rounded corners");
    bamboo::detail::set_frame(nullptr);
    check(components.has("containers"), "containers component is registered");
    check(components.defaults("containers").number("radius_tl") == -1.0,
          "containers corners inherit the uniform radius by default");
    check(components.has("scroll"), "scroll component is registered");
    check(components.defaults("scroll").boolean("scroll", false),
          "scroll is enabled by default");
    check(components.defaults("scroll").string("scrollbar") == "auto",
          "scrollbar is automatic by default");
    check(components.defaults("scroll").number("scrollbar_width") == 4.0,
          "scrollbar is thin by default");
    check(components.defaults("input").boolean("scroll", false),
          "input scrolls by default");
    check(components.defaults("input").string("scroll_axis") == "both",
          "input scrolls on both axes by default");
    check(components.defaults("input").string("scrollbar") == "auto" &&
              components.defaults("input").string("scrollbar_x") == "hidden",
          "input shows vertical bars automatically and hides the horizontal bar");
    check(!components.defaults("input").boolean("scrollbar_reserve", true),
          "input scrollbars are overlays by default");
    check(components.defaults("base").boolean("scroll", false),
          "base scrolls by default");
    check(components.defaults("containers").boolean("scroll", false),
          "containers scroll by default");
    check(components.has("slider"), "slider component is registered");
    check(components.defaults("slider").number("max") == 100.0,
          "slider defaults come from the manifest");
    check(components.defaults("slider").number("width") == 240.0,
          "slider width has a manifest default");
    check(components.defaults("slider").string("shape") == "oval",
          "sliders are oval by default");
    check(components.defaults("slider").number("radius") == -1.0,
          "slider cube radius asks the theme by default");
    bamboo::slider::SliderProps slider_props;
    slider_props.value = 125.0f;
    slider_props.max = 50.0f;
    slider_props.step = 10.0f;
    const auto resolved_slider = bamboo::slider::logic::resolve(slider_props);
    check(resolved_slider.value == 50.0f, "slider clamps its value to the range");
    check(bamboo::slider::logic::fraction(resolved_slider) == 1.0f,
          "slider maps its value to a normalized fraction");
    check(bamboo::slider::logic::value_at(resolved_slider, 0.44f) == 20.0f,
          "slider snaps to its step");
    check(components.has("tooltip"), "tooltip component is registered");
    check(components.defaults("tooltip").boolean("border", false),
          "tooltip border is enabled by default");
    check(!components.defaults("tooltip").boolean("compact", true),
          "tooltip is not compact by default");
    check(components.defaults("tooltip").number("radius") == 8.0,
          "tooltip has a default radius");
    check(components.defaults("tooltip").number("radius_tl") == -1.0,
          "tooltip corners inherit the uniform radius by default");
    check(components.defaults("tooltip").number("delay") == 0.4,
          "tooltip has a hover delay by default");
    const bamboo::Manifest* manifest = components.manifest("text");
    check(manifest && manifest->name == "Text", "manifest metadata is loaded");
    check(components.defaults("text").string("weight") == "regular",
          "string defaults come from the manifest");
    check(components.defaults("text").number("size") == 15.0,
          "number defaults come from the manifest");
    check(components.defaults("base").number("padding") == 32.0,
          "base defaults come from the manifest");
    check(components.defaults("text").boolean("markdown", false),
          "markdown is enabled by default");

    const auto strong = markdown::parse("Hola **Mundo**");
    check(strong.size() == 2 && strong[0].text == "Hola " && strong[1].text == "Mundo",
          "strong splits into runs");
    check(strong.size() == 2 && strong[1].weight == bamboo::FontWeight::Bold,
          "strong sets the bold weight");

    const auto emphasis = markdown::parse("*Hola*");
    check(emphasis.size() == 1 && emphasis[0].italic, "emphasis sets italic");

    const auto both = markdown::parse("***Hola***");
    check(both.size() == 1 && both[0].italic && both[0].weight == bamboo::FontWeight::Bold,
          "strong + emphasis combine");

    const auto decorations = markdown::parse("~~viejo~~ y `code`");
    check(decorations.size() == 3 && decorations[0].strikethrough, "strikethrough is parsed");
    check(decorations.size() == 3 && decorations[2].code, "inline code is parsed");

    const auto link = markdown::parse("[Bamboo](https://bamboo.dev)");
    check(link.size() == 1 && link[0].link && link[0].underline &&
              link[0].href == "https://bamboo.dev",
          "links keep their destination");

    const auto escaped = markdown::parse("\\*literal\\*");
    check(escaped.size() == 1 && escaped[0].text == "*literal*", "backslash escapes work");

    const auto reference = markdown::parse("[texto][ref]\n\n[ref]: https://bamboo.dev");
    check(!reference.empty() && reference[0].link &&
              reference[0].href == "https://bamboo.dev",
          "reference links resolve");

    const auto nested = markdown::parse("**negrita *cursiva***");
    check(nested.size() == 2 && nested[0].weight == bamboo::FontWeight::Bold &&
              !nested[0].italic && nested[1].weight == bamboo::FontWeight::Bold &&
              nested[1].italic,
          "nested strong + emphasis close correctly");

    const auto image = markdown::parse("![texto alt](https://bamboo.dev/a.png)");
    check(image.size() == 1 && image[0].image &&
              image[0].href == "https://bamboo.dev/a.png" && image[0].text == "texto alt",
          "images keep alt text and destination");

    const auto autolink = markdown::parse("mira <https://bamboo.dev>");
    check(autolink.size() == 2 && autolink[1].link && autolink[1].text == "https://bamboo.dev",
          "angle-bracket autolinks work");

    const auto bare = markdown::parse("mira https://bamboo.dev.");
    check(bare.size() >= 2 && bare[1].link && bare[1].text == "https://bamboo.dev",
          "bare URLs trim trailing punctuation");

    const auto entity = markdown::parse("A &amp; B");
    check(entity.size() == 1 && entity[0].text == "A & B", "entities decode");

    const auto underscores = markdown::parse("__fuerte__ y _énfasis_");
    check(underscores.size() == 3 && underscores[0].weight == bamboo::FontWeight::Bold &&
              underscores[2].italic,
          "underscore emphasis works");

    const auto hard_break = markdown::parse("arriba\\\nabajo");
    check(hard_break.size() == 1 && hard_break[0].text == "arriba\nabajo",
          "backslash newline is a hard break");

    // Link runs must also become clickable regions in window coordinates.
    bamboo::Frame frame;
    frame.begin(400.0f, 100.0f, 1);
    bamboo::detail::set_frame(&frame);
    bamboo::Element root = bamboo::div().size_full();
    bamboo::Element linked = bamboo::text("[Bamboo](https://bamboo.dev)")
                                 .text_runs(markdown::parse("[Bamboo](https://bamboo.dev)"));
    root.child(linked);
    frame.append(frame.root(), root.id());
    bamboo::layout::compute(frame, frame.root(), 400.0f, 100.0f, 1.0f);
    const auto& regions = frame.node(linked.id()).links;
    check(regions.size() == 1 && regions[0].href == "https://bamboo.dev" &&
              regions[0].rect.w > 0.0f && regions[0].rect.h > 0.0f,
          "layout exposes link hit boxes");
    const bamboo::Rect& hit = regions[0].rect;
    check(bamboo::input::link_at(frame, hit.x + 1.0f, hit.y + 1.0f) != nullptr,
          "hovering a link run is detected");
    check(bamboo::input::link_at(frame, 399.0f, 99.0f) == nullptr,
          "hovering outside the link uses the default cursor");
    bamboo::detail::set_frame(nullptr);

    // Tooltip paint: fixed size, custom border and per-corner radii.
    bamboo::Frame tip_frame;
    tip_frame.begin(400.0f, 100.0f, 2);
    bamboo::detail::set_frame(&tip_frame);
    bamboo::tooltip::TooltipProps tooltip_props;
    tooltip_props.value = "Tip";
    tooltip_props.width = 200.0f;
    tooltip_props.height = 60.0f;
    tooltip_props.border_width = 2.0f;
    tooltip_props.radius = 12.0f;
    tooltip_props.radius_tl = 0.0f;
    tooltip_props.radius_br = 0.0f;
    bamboo::Element tip = bamboo::tooltip::build(tooltip_props);
    bamboo::Element tip_root = bamboo::div().size_full();
    tip_root.child(tip);
    tip_frame.append(tip_frame.root(), tip_root.id());
    bamboo::layout::compute(tip_frame, tip_frame.root(), 400.0f, 100.0f, 1.0f);
    const bamboo::Node& tip_node = tip_frame.node(tip.id());
    check(tip_node.style.border_width == 2.0f, "tooltip border width is applied");
    check(tip_node.style.bg.a == 255, "tooltip background is opaque");
    check(tip_node.style.radius.tl == 0.0f && tip_node.style.radius.tr == 12.0f &&
              tip_node.style.radius.br == 0.0f && tip_node.style.radius.bl == 12.0f,
          "tooltip supports independent corner radii");
    check(tip_node.rect.w == 200.0f && tip_node.rect.h == 60.0f,
          "tooltip width and height are applied");
    check(tip_node.children.size() == 1 &&
              tip_frame.node(tip_node.children[0]).text == "Tip",
          "tooltip renders its label");
    bamboo::detail::set_frame(nullptr);

    // Hover attachment: the target becomes hoverable, shows the tooltip below
    // itself, and hides it again on leave.
    bamboo::Frame hover_frame;
    hover_frame.begin(400.0f, 100.0f, 3);
    bamboo::detail::set_frame(&hover_frame);
    bamboo::Element hover_target = bamboo::div().w(bamboo::px(80.0f)).h(bamboo::px(20.0f));
    bamboo::Element hover_root = bamboo::div().size_full();
    hover_root.child(hover_target);
    hover_frame.append(hover_frame.root(), hover_root.id());
    bamboo::layout::compute(hover_frame, hover_frame.root(), 400.0f, 100.0f, 1.0f);

    TestUi hover_ui;
    bamboo::tooltip::TooltipProps hover_props;
    hover_props.value = "Tip";
    hover_props.delay = 0.25f;
    bamboo::tooltip::attach(hover_ui, hover_target, hover_props, 5.0f, 7.0f);
    check(bamboo::input::hover_at(hover_frame, 10.0f, 10.0f) == hover_target.id(),
          "tooltip target is detected by hover");
    hover_frame.node(hover_target.id()).on_hover_enter();
    check(!hover_ui.overlay_visible, "hover enter waits for the configured delay");
    hover_ui.run_scheduled();
    check(hover_ui.overlay_visible && hover_ui.overlay_component == "tooltip",
          "delayed hover shows the tooltip overlay");
    check(hover_ui.overlay_x == 5.0f && hover_ui.overlay_y == 27.0f,
          "attached tooltip is offset from the target");
    check(hover_ui.overlay_props.string("value") == "Tip",
          "attached tooltip forwards its content");
    hover_frame.node(hover_target.id()).on_hover_leave();
    check(!hover_ui.overlay_visible, "hover leave hides the tooltip overlay");
    hover_frame.node(hover_target.id()).on_hover_enter();
    hover_frame.node(hover_target.id()).on_hover_leave();
    hover_ui.run_scheduled();
    check(!hover_ui.overlay_visible && hover_ui.timers.empty(),
          "hover leave cancels a pending tooltip delay");
    bamboo::detail::set_frame(nullptr);

    // Icon packs: scan a node_modules-shaped tree and resolve package aliases.
    const std::filesystem::path icon_root =
        std::filesystem::temp_directory_path() / "bamboo_icon_pack_test";
    std::error_code icon_ec;
    std::filesystem::remove_all(icon_root, icon_ec);
    const std::filesystem::path modules = icon_root / "node_modules";
    const std::filesystem::path lucide = modules / "lucide-static" / "icons";
    std::filesystem::create_directories(lucide, icon_ec);
    {
        std::ofstream out(lucide / "house.svg");
        out << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\"><path d=\"M3 12 12 3l9 9\"/></svg>";
    }

    bamboo::icons::IconPack pack;
    check(pack.load_node_modules(modules.string()) == 1,
          "icon package scan finds svg files");
    const std::size_t icon_count = pack.size();
    check(pack.find("lucide:house") != nullptr, "package-prefixed icon names resolve");
    check(pack.find("house") != nullptr && pack.find("House") != nullptr,
          "bare icon names are case-insensitive");
    check(pack.size() == icon_count,
          "explicit node_modules discovery is not repeated by find()");
    check(!bamboo::icons::read_svg((lucide / "house.svg").string()).empty(),
          "direct icon asset reads skip package discovery");

    bamboo::Frame direct_icon_frame;
    direct_icon_frame.begin(100.0f, 100.0f, 3);
    bamboo::detail::set_frame(&direct_icon_frame);
    bamboo::icon::IconProps direct_icon_props;
    direct_icon_props.name.clear();
    direct_icon_props.path = (lucide / "house.svg").string();
    bamboo::Element direct_icon = bamboo::icon::build(direct_icon_props);
    check(direct_icon_frame.node(direct_icon.id()).icon_svg.find("<svg") == 0,
          "icon props can load a direct asset");
    bamboo::detail::set_frame(nullptr);
    std::filesystem::remove_all(icon_root, icon_ec);

    bamboo::Frame icon_frame;
    icon_frame.begin(200.0f, 100.0f, 4);
    bamboo::detail::set_frame(&icon_frame);
    bamboo::icon::IconProps icon_props;
    icon_props.name = "<svg viewBox=\"0 0 24 24\"><circle cx=\"12\" cy=\"12\" r=\"8\"/></svg>";
    icon_props.size = 24.0f;
    icon_props.color = "#ff0000";
    bamboo::Element icon_node = bamboo::icon::build(icon_props);
    const bamboo::Node& icon_data = icon_frame.node(icon_node.id());
    check(icon_data.icon_svg.find("<svg") == 0, "icon nodes carry their svg");
    check(icon_data.style.width.value == 24.0f && icon_data.style.height.value == 24.0f,
          "icon size applies to both axes");
    check(icon_data.icon_tinted && icon_data.icon_tint.r == 255 && icon_data.icon_tint.g == 0,
          "icon tint applies");
    bamboo::detail::set_frame(nullptr);

    // Checkbox: a square box with a replaceable SVG tick and a configurable
    // corner radius, plus the example card the docs show.
    check(components.has("checkbox"), "checkbox component is registered");
    check(!components.defaults("checkbox").boolean("checked", true),
          "checkboxes start unchecked");
    check(components.defaults("checkbox").number("size") == 18.0,
          "checkbox box size has a manifest default");
    check(components.defaults("checkbox").number("radius") == -1.0,
          "checkbox corners ask the theme by default");
    check(components.defaults("checkbox").string("check").empty(),
          "the tick defaults to the built-in svg");

    bamboo::Frame check_frame;
    check_frame.begin(260.0f, 140.0f, 14);
    bamboo::detail::set_frame(&check_frame);
    const bamboo::Theme& check_theme = bamboo::Theme::current();

    bool reported = false;
    int reports = 0;
    bamboo::checkbox::CheckboxProps unchecked_props;
    unchecked_props.on_change = [&reported, &reports](bool next) {
        reported = next;
        ++reports;
    };
    bamboo::Element unchecked_box = bamboo::checkbox::build(unchecked_props);
    const bamboo::Node& unchecked_node = check_frame.node(unchecked_box.id());
    check(unchecked_node.children.empty(), "an unchecked box paints no tick");
    check(unchecked_node.style.width.value == 18.0f &&
              unchecked_node.style.height.value == 18.0f,
          "checkbox is a square by default");
    check(unchecked_node.style.radius.tl == check_theme.radius_xs,
          "checkbox corners start at the theme xs radius");
    check(unchecked_node.style.bg.r == check_theme.surface.r &&
              unchecked_node.style.bg.g == check_theme.surface.g,
          "checkbox uses the surface background by default");
    check(unchecked_node.style.border_width == 1.0f,
          "checkbox keeps a hairline border");
    check(unchecked_node.on_click != nullptr, "checkbox reports clicks");

    bool checked_reported = true;
    bamboo::checkbox::CheckboxProps checked_props;
    checked_props.checked = true;
    checked_props.radius = 9.0f;
    checked_props.check_color = "#00ff00";
    checked_props.on_change = [&checked_reported](bool next) { checked_reported = next; };
    bamboo::Element checked_box = bamboo::checkbox::build(checked_props);
    const bamboo::Node& checked_node = check_frame.node(checked_box.id());
    check(checked_node.style.radius.tl == 9.0f, "radius rounds the box corners");
    check(checked_node.children.size() == 1, "a checked box paints one tick");
    check(checked_node.children.size() == 1 &&
              check_frame.node(checked_node.children.front()).icon_svg.find("<svg") == 0,
          "the tick is a default svg");
    check(checked_node.children.size() == 1 &&
              check_frame.node(checked_node.children.front()).icon_tinted &&
              check_frame.node(checked_node.children.front()).icon_tint.r == 0 &&
              check_frame.node(checked_node.children.front()).icon_tint.g == 255,
          "check_color tints the tick");

    const std::string raw_tick =
        "<svg viewBox=\"0 0 24 24\"><rect x=\"5\" y=\"5\" width=\"14\" height=\"14\"/></svg>";
    bamboo::checkbox::CheckboxProps raw_props;
    raw_props.checked = true;
    raw_props.check = raw_tick;
    bamboo::Element raw_box = bamboo::checkbox::build(raw_props);
    const bamboo::Node& raw_node = check_frame.node(raw_box.id());
    check(raw_node.children.size() == 1 &&
              check_frame.node(raw_node.children.front()).icon_svg == raw_tick,
          "a raw svg replaces the tick");

    check(bamboo::checkbox::check_svg("") ==
              std::string(bamboo::checkbox::logic::default_check_svg()),
          "an empty check falls back to the built-in tick");
    const std::string pack_tick =
        "<svg viewBox=\"0 0 24 24\"><circle cx=\"12\" cy=\"12\" r=\"7\"/></svg>";
    bamboo::icons::IconPack::instance().add("bamboo_test_tick", pack_tick);
    check(bamboo::checkbox::check_svg("bamboo_test_tick") == pack_tick,
          "icon-pack names replace the tick");

    bamboo::checkbox::CheckboxProps clamped_props;
    clamped_props.radius = 40.0f;
    check(bamboo::checkbox::build(clamped_props).style().radius.tl == 9.0f,
          "radius is clamped to half the box");

    bamboo::checkbox::CheckboxProps scaled_props;
    scaled_props.checked = true;
    scaled_props.size = 20.0f;
    scaled_props.check_scale = 0.5f;
    bamboo::Element scaled_box = bamboo::checkbox::build(scaled_props);
    const bamboo::Node& scaled_node = check_frame.node(scaled_box.id());
    check(scaled_node.children.size() == 1 &&
              check_frame.node(scaled_node.children.front()).style.width.value == 10.0f,
          "check_scale sizes the tick relative to the box");

    bamboo::checkbox::CheckboxProps explicit_size_props;
    explicit_size_props.checked = true;
    explicit_size_props.check_size = 15.0f;
    explicit_size_props.check_scale = 0.25f;
    bamboo::Element explicit_size_box = bamboo::checkbox::build(explicit_size_props);
    const bamboo::Node& explicit_size_node = check_frame.node(explicit_size_box.id());
    check(explicit_size_node.children.size() == 1 &&
              check_frame.node(explicit_size_node.children.front()).style.width.value == 15.0f,
          "check_size wins over check_scale");

    bamboo::checkbox::CheckboxProps disabled_props;
    disabled_props.disabled = true;
    bamboo::Element disabled_box = bamboo::checkbox::build(disabled_props);
    check(check_frame.node(disabled_box.id()).on_click == nullptr,
          "disabled boxes ignore clicks");
    check(disabled_box.style().opacity < 1.0f, "disabled boxes are dimmed");

    // Nodes lives in the frame arena, so re-query by id instead of holding a
    // reference across the builds above.
    check_frame.node(unchecked_box.id()).on_click();
    check(reports == 1 && reported, "clicking an unchecked box reports true");
    check_frame.node(checked_box.id()).on_click();
    check(!checked_reported, "clicking a checked box reports false");

    // Example card: the four variants a docs page would show side by side.
    bamboo::Element checkbox_card = bamboo::div()
                                        .flex()
                                        .items_center()
                                        .gap(12.0f)
                                        .p(14.0f)
                                        .w(bamboo::px(240.0f))
                                        .h(bamboo::px(64.0f))
                                        .bg(check_theme.surface_alt)
                                        .rounded(12.0f)
                                        .border(1.0f, check_theme.border);
    bamboo::checkbox::CheckboxProps card_unchecked;
    bamboo::checkbox::CheckboxProps card_checked;
    card_checked.checked = true;
    bamboo::checkbox::CheckboxProps card_rounded;
    card_rounded.checked = true;
    card_rounded.radius = 9.0f;
    card_rounded.background = "#00ff00";
    card_rounded.check_color = "#000000";
    bamboo::checkbox::CheckboxProps card_custom;
    card_custom.checked = true;
    card_custom.size = 22.0f;
    card_custom.radius = 4.0f;
    card_custom.check = "bamboo_test_tick";
    bamboo::Element card_first = bamboo::checkbox::build(card_unchecked);
    bamboo::Element card_second = bamboo::checkbox::build(card_checked);
    bamboo::Element card_third = bamboo::checkbox::build(card_rounded);
    bamboo::Element card_fourth = bamboo::checkbox::build(card_custom);
    checkbox_card.child(card_first)
        .child(card_second)
        .child(card_third)
        .child(card_fourth);
    check_frame.append(check_frame.root(), checkbox_card.id());
    bamboo::layout::compute(check_frame, check_frame.root(), 260.0f, 140.0f, 1.0f);

    check(checkbox_card.rect().w == 240.0f && checkbox_card.rect().h == 64.0f,
          "the checkbox card lays out");
    check(check_frame.node(card_first.id()).rect.w == 18.0f &&
              check_frame.node(card_first.id()).rect.h == 18.0f,
          "square boxes keep their size inside a row");
    check(check_frame.node(card_second.id()).rect.x >
              check_frame.node(card_first.id()).rect.x &&
              check_frame.node(card_fourth.id()).rect.x >
                  check_frame.node(card_third.id()).rect.x,
          "card variants line up in a row");
    check(check_frame.node(card_fourth.id()).rect.w == 22.0f,
          "the card can show a larger box");
    const bamboo::Node& card_tick =
        check_frame.node(check_frame.node(card_second.id()).children.front());
    check(card_tick.rect.w == 12.0f && card_tick.rect.h == 12.0f,
          "the tick scales with the box");
    check(card_tick.rect.x == check_frame.node(card_second.id()).rect.x + 3.0f &&
              card_tick.rect.y == check_frame.node(card_second.id()).rect.y + 3.0f,
          "the tick sits centered in the box");
    check(checkbox_card.style().radius.tl == 12.0f,
          "the card keeps its own rounded surface");
    bamboo::detail::set_frame(nullptr);

    // Switch: a track with a sliding thumb. The id is "switch", but its C++
    // surface lives under `toggle` because `switch` is a keyword.
    check(components.has("switch"), "switch component is registered");
    check(!components.defaults("switch").boolean("checked", true), "switches start off");
    check(components.defaults("switch").number("width") == 40.0 &&
              components.defaults("switch").number("height") == 22.0,
          "the switch track has a manifest size");
    check(components.defaults("switch").number("radius") == -1.0,
          "switch corners are automatic by default");
    check(components.defaults("switch").string("thumb").empty(),
          "the thumb starts with no content");

    bamboo::Frame switch_frame;
    switch_frame.begin(320.0f, 140.0f, 15);
    bamboo::detail::set_frame(&switch_frame);
    const bamboo::Theme& switch_theme = bamboo::Theme::current();

    bool switch_reported = false;
    int switch_reports = 0;
    bamboo::toggle::SwitchProps off_props;
    off_props.on_change = [&switch_reported, &switch_reports](bool next) {
        switch_reported = next;
        ++switch_reports;
    };
    bamboo::Element off_switch = bamboo::toggle::build(off_props);

    bool on_reported = true;
    bamboo::toggle::SwitchProps on_props;
    on_props.checked = true;
    on_props.on_change = [&on_reported](bool next) { on_reported = next; };
    bamboo::Element on_switch = bamboo::toggle::build(on_props);

    switch_frame.append(switch_frame.root(), off_switch.id());
    switch_frame.append(switch_frame.root(), on_switch.id());
    bamboo::layout::compute(switch_frame, switch_frame.root(), 320.0f, 140.0f, 1.0f);

    const bamboo::Node& off_node = switch_frame.node(off_switch.id());
    check(off_node.rect.w == 40.0f && off_node.rect.h == 22.0f,
          "switch uses the manifest track size");
    check(off_node.style.radius.tl == 11.0f, "a switch is a pill by default");
    check(off_node.style.bg.r == switch_theme.surface_alt.r &&
              off_node.style.bg.g == switch_theme.surface_alt.g,
          "an off switch uses the muted track");
    check(off_node.children.size() == 1, "the switch has a thumb");

    const bamboo::Node& off_thumb = switch_frame.node(off_node.children.front());
    check(off_thumb.rect.w == 18.0f && off_thumb.rect.h == 18.0f,
          "the thumb fills the track height minus the inset");
    check(off_thumb.rect.x == off_node.rect.x + 2.0f &&
              off_thumb.rect.y == off_node.rect.y + 2.0f,
          "an off thumb sits at the start of the track");
    check(off_thumb.style.radius.tl == 9.0f, "the thumb is a circle by default");
    check(off_thumb.style.bg.r == switch_theme.fg.r &&
              off_thumb.style.bg.g == switch_theme.fg.g,
          "the thumb uses the foreground color");

    const bamboo::Node& on_node = switch_frame.node(on_switch.id());
    const bamboo::Node& on_thumb = switch_frame.node(on_node.children.front());
    check(on_node.style.bg.r == switch_theme.primary.r &&
              on_node.style.bg.g == switch_theme.primary.g,
          "a checked switch fills the track with the primary color");
    check(on_thumb.rect.x == on_node.rect.x + 20.0f,
          "a checked thumb slides to the end of the track");
    check(on_thumb.style.bg.r == switch_theme.primary_fg.r,
          "a checked thumb uses the primary foreground color");

    bamboo::toggle::SwitchProps square_props;
    square_props.radius = 0.0f;
    square_props.thumb_radius = 0.0f;
    bamboo::Element square_switch = bamboo::toggle::build(square_props);
    check(square_switch.style().radius.tl == 0.0f &&
              switch_frame.node(square_switch.id()).children.size() == 1 &&
              switch_frame
                      .node(switch_frame.node(square_switch.id()).children.front())
                      .style.radius.tl == 0.0f,
          "radius 0 keeps the track and the thumb square");

    bamboo::toggle::SwitchProps clamp_props;
    clamp_props.radius = 40.0f;
    clamp_props.thumb_radius = 99.0f;
    bamboo::Element clamp_switch = bamboo::toggle::build(clamp_props);
    const bamboo::Node& clamp_node = switch_frame.node(clamp_switch.id());
    check(clamp_node.style.radius.tl == 11.0f,
          "track radius is clamped to half the height");
    check(clamp_node.children.size() == 1 &&
              switch_frame.node(clamp_node.children.front()).style.radius.tl == 9.0f,
          "thumb radius is clamped to half the thumb");

    // A bordered track paints its border inside the box, so the thumb must be
    // laid out against the inner area; otherwise it slides down into the
    // bottom border (and right into the end border when checked).
    {
        bamboo::Frame border_frame;
        border_frame.begin(160.0f, 80.0f, 16);
        bamboo::detail::set_frame(&border_frame);
        bamboo::toggle::SwitchProps border_props;
        border_props.checked = true;
        border_props.width = 46.0f;
        border_props.height = 24.0f;
        border_props.border_width = 2.0f;
        bamboo::Element border_switch = bamboo::toggle::build(border_props);
        border_frame.append(border_frame.root(), border_switch.id());
        bamboo::layout::compute(border_frame, border_frame.root(), 160.0f, 80.0f, 1.0f);
        const bamboo::Node& border_node = border_frame.node(border_switch.id());
        check(border_node.children.size() == 1, "bordered switch keeps its thumb");
        const bamboo::Node& border_thumb =
            border_frame.node(border_node.children.front());
        check(border_thumb.rect.w == 16.0f && border_thumb.rect.h == 16.0f,
              "bordered switch thumb fits inside the border and inset");
        check(border_thumb.rect.y == border_node.rect.y + 4.0f &&
                  border_thumb.rect.y + border_thumb.rect.h ==
                      border_node.rect.y + border_node.rect.h - 4.0f,
              "bordered switch thumb is centered vertically and clear of the border");
        check(border_thumb.rect.x + border_thumb.rect.w ==
                  border_node.rect.x + border_node.rect.w - 4.0f,
              "checked bordered switch thumb clears the trailing border");
        bamboo::detail::set_frame(&switch_frame);
    }

    const std::string raw_thumb =
        "<svg viewBox=\"0 0 24 24\"><circle cx=\"12\" cy=\"12\" r=\"7\"/></svg>";
    bamboo::toggle::SwitchProps svg_props;
    svg_props.checked = true;
    svg_props.thumb = raw_thumb;
    svg_props.thumb_content_size = 9.0f;
    bamboo::Element svg_switch = bamboo::toggle::build(svg_props);
    const bamboo::Node& svg_node = switch_frame.node(svg_switch.id());
    const bamboo::Node& svg_thumb = switch_frame.node(svg_node.children.front());
    check(svg_thumb.children.size() == 1 &&
              switch_frame.node(svg_thumb.children.front()).icon_svg == raw_thumb,
          "a raw svg goes inside the thumb");
    check(svg_thumb.children.size() == 1 &&
              switch_frame.node(svg_thumb.children.front()).style.width.value == 9.0f,
          "thumb_content_size sizes that svg");

    const std::string pack_thumb =
        "<svg viewBox=\"0 0 24 24\"><rect x=\"6\" y=\"6\" width=\"12\" height=\"12\"/></svg>";
    bamboo::icons::IconPack::instance().add("bamboo_test_thumb", pack_thumb);
    check(bamboo::toggle::thumb_svg("bamboo_test_thumb") == pack_thumb,
          "icon-pack names fill the thumb");
    check(bamboo::toggle::thumb_svg("").empty(), "an empty thumb stays plain");

    bamboo::toggle::SwitchProps element_props;
    element_props.checked = true;
    bamboo::Element dot =
        bamboo::div().w(bamboo::px(10.0f)).h(bamboo::px(10.0f)).rounded(2.0f);
    bamboo::Element element_switch = bamboo::toggle::build(element_props, dot);
    const bamboo::Node& element_thumb =
        switch_frame.node(switch_frame.node(element_switch.id()).children.front());
    check(element_thumb.children.size() == 1 &&
              switch_frame.node(element_thumb.children.front()).style.width.value == 10.0f,
          "any element can live inside the thumb");

    bamboo::toggle::SwitchProps switch_disabled_props;
    switch_disabled_props.disabled = true;
    bamboo::Element switch_disabled = bamboo::toggle::build(switch_disabled_props);
    check(switch_frame.node(switch_disabled.id()).on_click == nullptr,
          "disabled switches ignore clicks");
    check(switch_disabled.style().opacity < 1.0f, "disabled switches are dimmed");

    switch_frame.node(off_switch.id()).on_click();
    check(switch_reports == 1 && switch_reported, "clicking an off switch reports true");
    switch_frame.node(on_switch.id()).on_click();
    check(!on_reported, "clicking an on switch reports false");

    // Example card: three switches side by side, the last one square with a
    // rounded thumb and a package icon inside it.
    bamboo::Element switch_card = bamboo::div()
                                      .flex()
                                      .items_center()
                                      .gap(12.0f)
                                      .p(14.0f)
                                      .w(bamboo::px(240.0f))
                                      .h(bamboo::px(64.0f))
                                      .bg(switch_theme.surface_alt)
                                      .rounded(12.0f)
                                      .border(1.0f, switch_theme.border);
    bamboo::toggle::SwitchProps card_off;
    bamboo::toggle::SwitchProps card_on;
    card_on.checked = true;
    bamboo::toggle::SwitchProps card_square;
    card_square.checked = true;
    card_square.radius = 0.0f;
    card_square.thumb_radius = 3.0f;
    card_square.thumb = "bamboo_test_thumb";
    bamboo::Element card_switch_first = bamboo::toggle::build(card_off);
    bamboo::Element card_switch_second = bamboo::toggle::build(card_on);
    bamboo::Element card_switch_third = bamboo::toggle::build(card_square);
    switch_card.child(card_switch_first)
        .child(card_switch_second)
        .child(card_switch_third);
    switch_frame.append(switch_frame.root(), switch_card.id());
    bamboo::layout::compute(switch_frame, switch_frame.root(), 320.0f, 140.0f, 1.0f);

    check(switch_card.rect().w == 240.0f && switch_card.rect().h == 64.0f,
          "the switch card lays out");
    check(switch_frame.node(card_switch_first.id()).rect.w == 40.0f &&
              switch_frame.node(card_switch_first.id()).rect.h == 22.0f,
          "card switches keep their track size");
    check(switch_frame.node(card_switch_second.id()).rect.x >
                  switch_frame.node(card_switch_first.id()).rect.x &&
              switch_frame.node(card_switch_third.id()).rect.x >
                  switch_frame.node(card_switch_second.id()).rect.x,
          "card switches line up in a row");
    const bamboo::Node& card_thumb = switch_frame.node(
        switch_frame.node(card_switch_third.id()).children.front());
    check(card_thumb.rect.x == switch_frame.node(card_switch_third.id()).rect.x + 20.0f,
          "the card shows the thumb at the end when checked");
    check(card_thumb.style.radius.tl == 3.0f,
          "the card shows a rounded, non-circular thumb");
    bamboo::detail::set_frame(nullptr);

    // Context menu: configurable panel chrome, and every row is drawn by the
    // button component, so rows take outlines and an SVG wherever it goes.
    check(components.has("contextmenu"), "contextmenu component is registered");
    check(components.has("select"), "select component is registered");
    check(!components.defaults("contextmenu").boolean("item_border", true),
          "menu rows are borderless by default");
    check(components.defaults("contextmenu").number("radius") == -1.0,
          "the menu panel asks the theme for its radius by default");
    check(components.defaults("contextmenu").number("item_height") == 32.0,
          "menu rows have a default height");
    check(components.defaults("select").number("height") == 40.0,
          "the select trigger is button-sized");

    bamboo::Frame menu_frame;
    menu_frame.begin(360.0f, 240.0f, 16);
    bamboo::detail::set_frame(&menu_frame);

    const std::string row_icon =
        "<svg viewBox=\"0 0 24 24\"><circle cx=\"12\" cy=\"12\" r=\"6\"/></svg>";

    int row_clicks = 0;
    bamboo::menu::MenuItem first_row_item;
    first_row_item.label = "Abrir";
    first_row_item.value = "open";
    first_row_item.icon = row_icon;
    first_row_item.icon_position = "start";
    first_row_item.on_select = [&row_clicks] { ++row_clicks; };

    bamboo::menu::MenuItem second_row_item;
    second_row_item.label = "Compartir";
    second_row_item.value = "share";
    second_row_item.icon = "bamboo_test_thumb";
    second_row_item.icon_position = "end";

    bamboo::menu::MenuItem third_row_item;
    third_row_item.label = "Eliminar";
    third_row_item.value = "delete";
    third_row_item.enabled = false;
    third_row_item.border_width = 2.0f;
    third_row_item.radius = 0.0f;

    bamboo::menu::ContextMenuProps menu_props;
    menu_props.width = 220.0f;
    menu_props.padding = 6.0f;
    menu_props.gap = 4.0f;
    menu_props.radius = 14.0f;
    menu_props.radius_br = 0.0f;
    menu_props.border_width = 3.0f;
    menu_props.item_height = 34.0f;
    menu_props.item_padding = 6.0f;
    menu_props.item_border = true;
    menu_props.item_border_width = 1.0f;
    menu_props.items = {first_row_item, second_row_item, third_row_item};

    bamboo::Element panel = bamboo::menu::build(menu_props);
    menu_frame.append(menu_frame.root(), panel.id());
    bamboo::layout::compute(menu_frame, menu_frame.root(), 360.0f, 240.0f, 1.0f);

    check(panel.rect().w == 220.0f, "the menu keeps its configured width");
    check(panel.style().border_width == 3.0f, "the menu outline keeps a custom width");
    check(panel.style().radius.tl == 14.0f && panel.style().radius.br == 0.0f,
          "menu corners accept per-corner radii");
    check(menu_frame.node(panel.id()).children.size() == 3, "one row per item");

    const bamboo::Node& open_row =
        menu_frame.node(menu_frame.node(panel.id()).children.at(0));
    check(open_row.rect.h == 34.0f && open_row.rect.w == 202.0f,
          "rows fill the panel content box");
    check(open_row.children.size() == 2, "the icon is a sibling of the button");
    check(menu_frame.node(open_row.children.at(0)).style.border_width == 1.0f &&
              menu_frame.node(open_row.children.at(0)).style.radius.tl == 6.0f,
          "rows are buttons, outline and radius included");
    check(menu_frame.node(open_row.children.at(0)).style.padding.left == 6.0f + 14.0f + 8.0f,
          "a start icon reserves room in the button padding");
    check(menu_frame.node(open_row.children.at(0)).style.padding.right == 6.0f,
          "a start icon leaves the label flush with the trailing padding");

    const bamboo::Node& open_icon = menu_frame.node(open_row.children.at(1));
    check(open_icon.style.position == bamboo::PositionMode::Absolute,
          "the icon is positioned inside the row");
    check(open_icon.rect.x == open_row.rect.x + 6.0f &&
              open_icon.rect.y == open_row.rect.y + (34.0f - 14.0f) * 0.5f,
          "a start icon sits at the row's leading edge");
    check(open_icon.icon_svg == row_icon, "the row keeps the raw svg");

    const bamboo::Node& share_row =
        menu_frame.node(menu_frame.node(panel.id()).children.at(1));
    const bamboo::Node& share_icon = menu_frame.node(share_row.children.at(1));
    check(share_icon.rect.x == share_row.rect.x + share_row.rect.w - 6.0f - 14.0f,
          "an end icon sits at the trailing edge");
    check(menu_frame.node(share_row.children.at(0)).style.padding.left == 6.0f &&
              menu_frame.node(share_row.children.at(0)).style.padding.right == 6.0f + 14.0f + 8.0f,
          "an end icon indents only its own edge, never the label's");
    check(share_icon.icon_svg == pack_thumb, "row icons resolve icon-pack names");

    const bamboo::Node& gone_row =
        menu_frame.node(menu_frame.node(panel.id()).children.at(2));
    check(gone_row.on_click == nullptr, "disabled rows ignore clicks");
    check(gone_row.style.opacity < 1.0f, "disabled rows are dimmed");
    check(menu_frame.node(gone_row.children.at(0)).style.border_width == 2.0f &&
              menu_frame.node(gone_row.children.at(0)).style.radius.tl == 0.0f,
          "a row can override the button outline and radius");

    menu_frame.node(menu_frame.node(panel.id()).children.at(0)).on_click();
    check(row_clicks == 1, "clicking a row runs its handler");
    check(bamboo::menu::icon_svg("").empty(), "an empty icon stays empty");

    // Shortcut hints and separators: the hint reserves trailing room and the
    // separator keeps its own hairline row instead of a button.
    bamboo::menu::ContextMenuProps extra_props;
    extra_props.width = 200.0f;
    extra_props.padding = 4.0f;
    extra_props.gap = 2.0f;
    extra_props.item_height = 30.0f;
    extra_props.item_padding = 6.0f;
    extra_props.item_shortcut_size = 11.0f;

    bamboo::menu::MenuItem hint_item;
    hint_item.label = "Guardar";
    hint_item.shortcut = "Ctrl+S";
    extra_props.items.push_back(hint_item);

    bamboo::menu::MenuItem divider;
    divider.separator = true;
    extra_props.items.push_back(divider);

    bamboo::menu::MenuItem close_item;
    close_item.label = "Cerrar";
    extra_props.items.push_back(close_item);

    bamboo::Element extra_panel = bamboo::menu::build(extra_props);
    menu_frame.append(menu_frame.root(), extra_panel.id());
    bamboo::layout::compute(menu_frame, menu_frame.root(), 360.0f, 240.0f, 1.0f);

    const bamboo::Node& extra_panel_node = menu_frame.node(extra_panel.id());
    check(extra_panel_node.children.size() == 3,
          "a separator is one row, not a button");

    const bamboo::Node& hint_row = menu_frame.node(extra_panel_node.children.at(0));
    const bamboo::Node& divider_node =
        menu_frame.node(extra_panel_node.children.at(1));
    const bamboo::Node& close_row = menu_frame.node(extra_panel_node.children.at(2));
    check(hint_row.rect.h == extra_props.item_height,
          "the first row keeps the configured height");
    check(divider_node.rect.y == hint_row.rect.y + extra_props.item_height + extra_props.gap &&
              divider_node.rect.h == 9.0f,
          "a separator keeps its own hairline row between rows");
    check(close_row.rect.y == divider_node.rect.y + 9.0f + extra_props.gap,
          "the next row follows the separator plus the gap");
    check(hint_row.children.size() == 2,
          "a shortcut adds its hint next to the button");
    const bamboo::Node& hint_button = menu_frame.node(hint_row.children.at(0));
    check(hint_button.style.padding.right >= extra_props.item_padding + 8.0f,
          "a shortcut reserves room at the trailing edge");
    const bamboo::Node& hint_text =
        menu_frame.node(menu_frame.node(hint_row.children.at(1)).children.at(0));
    check(hint_text.text == "Ctrl+S" && hint_text.style.font_size == 11.0f,
          "the shortcut keeps its own size at the row's end");
    check(hint_text.rect.x + hint_text.rect.w <=
              hint_row.rect.x + hint_row.rect.w - extra_props.item_padding + 1.0f,
          "the shortcut ends inside the row padding");

    // Shadows: a stack in the style, presets from the theme and one shared
    // props helper, so no component owns a shadow color.
    bamboo::Element shade = bamboo::div();
    shade.shadow_sm();
    check(shade.style().shadows.count == 1 &&
              shade.style().shadows.layers[0].blur ==
                  bamboo::Theme::current().shadow_blur_sm,
          "shadow_sm takes its blur from the theme");
    check(shade.style().shadows.layers[0].dy == bamboo::Theme::current().shadow_dy_sm,
          "shadow_sm takes its offset from the theme");
    check(shade.style().shadows.layers[0].color.a == 0,
          "a preset leaves the color implicit for the theme");

    for (int i = 0; i < 6; ++i) shade.shadow_add(bamboo::ShadowLayer{});
    check(shade.style().shadows.count == bamboo::kMaxShadowLayers,
          "a shadow stack stops at the layer cap");
    shade.no_shadow();
    check(shade.style().shadows.count == 0, "no_shadow clears the stack");

    shade.shadow(
        bamboo::ShadowLayer{2.0f, 3.0f, 9.0f, 1.0f, bamboo::rgba(0xFF0000, 90)});
    check(shade.style().shadows.layers[0].dx == 2.0f &&
              shade.style().shadows.layers[0].spread == 1.0f,
          "a layer keeps its offset and spread");
    check(bamboo::shadow_padding(shade.style().shadows.layers[0]) ==
              2.0f + 9.0f + 2.0f + 3.0f + 1.0f,
          "the quad grows to hold blur, offset and spread");
    const bamboo::Radius4 spread_radius =
        bamboo::shadow_radius(bamboo::Radius4{10.0f, 4.0f, 0.0f, 8.0f}, -6.0f);
    check(spread_radius.tl == 4.0f && spread_radius.tr == 0.0f &&
              spread_radius.bl == 2.0f,
          "spread moves every corner the same way");

    // Direction is per axis: a lateral shadow is spread_x without spread_y.
    bamboo::ShadowLayer lateral;
    lateral.dy = 0.0f;
    lateral.spread_x = 10.0f;
    lateral.spread_y = -4.0f;
    float lateral_x = 0.0f;
    float lateral_y = 0.0f;
    bamboo::shadow_growth(lateral, lateral_x, lateral_y);
    check(lateral_x == 10.0f && lateral_y == -4.0f,
          "dispersion per axis keeps sides and top/bottom separate");
    check(bamboo::shadow_padding(lateral) == 2.0f + 14.0f + 0.0f + 0.0f + 10.0f,
          "the quad grows by the widest axis only");

    // Hover elevation copies the base paint instead of clearing it.
    bamboo::Element lift =
        bamboo::div().bg(bamboo::Theme::current().surface).rounded(9.0f);
    lift.shadow_hover(
        bamboo::ShadowLayer{0.0f, 8.0f, 18.0f, 0.0f, bamboo::rgba(0x000000, 120)});
    const bamboo::Node& lift_node = bamboo::detail::frame().node(lift.id());
    check(lift_node.has_hover_style && lift_node.hover_style->shadows.count == 1 &&
              lift_node.hover_style->bg.r == bamboo::Theme::current().surface.r &&
              lift_node.hover_style->radius.tl == 9.0f,
          "shadow_hover keeps the rest of the paint");

    // The props helper: presets, sentinels and color parsing.
    bamboo::shadow::ShadowProps plain;
    plain.enabled = true; // no preset -> md
    bamboo::Element plain_el = bamboo::div();
    bamboo::shadow::apply(plain_el, plain);
    check(plain_el.style().shadows.count == 1 &&
              plain_el.style().shadows.layers[0].blur ==
                  bamboo::Theme::current().shadow_blur_md,
          "shadow on without a preset falls back to md");

    bamboo::shadow::ShadowProps custom;
    custom.preset = "lg";
    custom.dx = 3.0f;
    custom.spread = -1.0f;
    custom.color = "#112233";
    bamboo::Element custom_el = bamboo::div();
    bamboo::shadow::apply(custom_el, custom);
    const bamboo::ShadowLayer& custom_layer = custom_el.style().shadows.layers[0];
    check(custom_layer.dx == 3.0f && custom_layer.spread == -1.0f &&
              custom_layer.blur == bamboo::Theme::current().shadow_blur_lg,
          "an explicit key overrides its preset");
    check(custom_layer.color.r == 0x11 && custom_layer.color.b == 0x33,
          "a shadow color parses like every other component color");

    bamboo::shadow::ShadowProps tuned;
    tuned.enabled = true;
    tuned.spread_x = 4.0f;
    tuned.spread_y = -2.0f;
    tuned.intensity = 1.6f;
    tuned.opacity = 0.45f;
    bamboo::Element tuned_el = bamboo::div();
    bamboo::shadow::apply(tuned_el, tuned);
    const bamboo::ShadowLayer& tuned_layer = tuned_el.style().shadows.layers[0];
    check(tuned_layer.spread_x == 4.0f && tuned_layer.spread_y == -2.0f,
          "the helper carries direction per axis");
    check(tuned_layer.intensity == 1.6f && tuned_layer.opacity == 0.45f,
          "the helper carries intensity and opacity");

    bamboo::shadow::ShadowProps lifted;
    lifted.enabled = true;
    lifted.dx = -3.0f;
    lifted.dy = -8.0f;
    bamboo::Element lifted_el = bamboo::div();
    bamboo::shadow::apply(lifted_el, lifted);
    const bamboo::ShadowLayer& lifted_layer = lifted_el.style().shadows.layers[0];
    check(lifted_layer.dx == -3.0f && lifted_layer.dy == -8.0f,
          "negative offsets keep their direction instead of falling back");

    bamboo::shadow::ShadowProps off;
    bamboo::Element off_el = bamboo::div();
    bamboo::shadow::apply(off_el, off);
    check(off_el.style().shadows.count == 0, "shadow off paints nothing");

    // Every component that accepts a shadow speaks the same keys, and the pair
    // to_props/from_props round-trips them.
    bamboo::menu::ContextMenuProps lit = menu_props;
    lit.shadow.preset = "lg";
    lit.shadow.spread = -0.5f;
    const bamboo::shadow::ShadowProps round =
        bamboo::shadow::from_props(bamboo::menu::to_props(lit));
    check(round.preset == "lg" && round.spread == -0.5f,
          "a component round-trips its shadow keys through Props");

    for (const char* id : {"button", "input", "tooltip", "select", "contextmenu"}) {
        const bamboo::Props& keys = components.defaults(id);
        check(!keys.boolean("shadow", true) &&
                  keys.string("shadow_preset", "?") == "none" &&
                  keys.number("shadow_dx", 0.0) == -1.0 &&
                  keys.number("shadow_spread_x", 1.0) == 0.0 &&
                  keys.number("shadow_intensity", 0.0) == 1.0 &&
                  keys.number("shadow_opacity", 0.0) == 1.0 &&
                  keys.string("shadow_color", "?") == "",
              (std::string("the shadow keys stay aligned in ") + id).c_str());
    }

    // Select: a button that deploys the same menu, with its own chrome.
    TestUi select_ui;
    bamboo::select::SelectProps select_props;
    select_props.name = "device";
    select_props.placeholder = "Elige";
    select_props.width = 200.0f;
    select_props.chevron = row_icon;
    select_props.selected_background = "#303030";

    bamboo::menu::MenuItem wifi_option;
    wifi_option.label = "Wi-Fi";
    wifi_option.value = "wifi";
    bamboo::menu::MenuItem bluetooth_option;
    bluetooth_option.label = "Bluetooth";
    bluetooth_option.value = "bt";
    select_props.menu.items = {wifi_option, bluetooth_option};

    std::string chosen;
    select_props.on_change = [&chosen](std::string value) { chosen = value; };

    check(bamboo::select::open_key(select_props) == "device.open",
          "the open flag is namespaced by the select name");

    bamboo::Element closed_select = bamboo::select::build(select_ui, select_props);
    menu_frame.append(menu_frame.root(), closed_select.id());
    bamboo::layout::compute(menu_frame, menu_frame.root(), 360.0f, 240.0f, 1.0f);

    check(menu_frame.node(closed_select.id()).children.size() == 1,
          "a closed select only shows its trigger");
    check(menu_frame.node(menu_frame.node(closed_select.id()).children.front())
                  .children.size() == 2,
          "the trigger holds the button and the chevron");

    menu_frame.node(menu_frame.node(menu_frame.node(closed_select.id()).children.front())
                        .children.at(0))
        .on_click();
    check(select_ui.state().get_bool("device.open", false),
          "clicking the trigger opens the menu");

    bamboo::Element open_select = bamboo::select::build(select_ui, select_props);
    menu_frame.append(menu_frame.root(), open_select.id());
    bamboo::layout::compute(menu_frame, menu_frame.root(), 360.0f, 240.0f, 1.0f);
    const bamboo::Rect open_select_rect = open_select.rect();

    check(menu_frame.node(open_select.id()).children.size() == 2,
          "an open select adds the panel");
    const bamboo::Node& open_panel =
        menu_frame.node(menu_frame.node(open_select.id()).children.at(1));
    check(open_panel.style.index == bamboo::kOverlayIndex &&
              open_panel.style.position == bamboo::PositionMode::Absolute,
          "the panel paints as an overlay under the trigger");
    check(open_panel.rect.y == open_select_rect.y + 40.0f + 6.0f,
          "the panel opens below the trigger");
    check(open_panel.children.size() == 2, "the panel lists every option");

    select_props.value = "bt";
    bamboo::Element selected_select = bamboo::select::build(select_ui, select_props);
    // A column with align start keeps the trigger at its content height, so the
    // panel really hangs outside the trigger's box, like it does inside a card.
    bamboo::Element select_holder = bamboo::div().flex_col().items_start();
    menu_frame.append(menu_frame.root(), select_holder.id());
    menu_frame.append(select_holder.id(), selected_select.id());
    bamboo::layout::compute(menu_frame, menu_frame.root(), 360.0f, 240.0f, 1.0f);
    const bamboo::Rect selected_root = selected_select.rect();

    const bamboo::Node& selected_panel =
        menu_frame.node(menu_frame.node(selected_select.id()).children.at(1));
    const bamboo::Node& selected_row = menu_frame.node(selected_panel.children.at(1));
    check(menu_frame.node(selected_row.children.at(0)).style.bg.r == 0x30 &&
              menu_frame.node(selected_row.children.at(0)).style.bg.g == 0x30,
          "the current option is highlighted");

    // The panel hangs below the trigger, outside its own box. It still has to
    // own hover and clicks, or the rows answer nothing and the page behind
    // reacts instead.
    const bamboo::Rect first_row = menu_frame.node(selected_panel.children.at(0)).rect;
    check(selected_panel.rect.y >= selected_root.y + selected_root.h,
          "the open panel sits outside the trigger's own box");
    check(bamboo::input::hover_at(menu_frame, first_row.x + 6.0f, first_row.y + 6.0f) !=
              bamboo::kInvalidNode,
          "the panel answers hover outside the trigger's box");
    check(bamboo::input::dispatch_click(menu_frame, first_row.x + 6.0f,
                                        first_row.y + 6.0f),
          "a click on the panel is consumed by its row");
    check(!select_ui.state().get_bool("device.open", true),
          "choosing an option closes the menu");
    check(chosen == "wifi", "the chosen row reports its value");

    // Right click: the owner receives the press in its own local space, which
    // is what lets a menu open under the pointer.
    float press_x = -1.0f;
    float press_y = -1.0f;
    bamboo::Element zone = bamboo::div()
                               .w(bamboo::px(120.0f))
                               .h(bamboo::px(80.0f))
                               .shrink(0.0f);
    zone.on_right_click([&press_x, &press_y](float x, float y) {
        press_x = x;
        press_y = y;
    });
    menu_frame.append(menu_frame.root(), zone.id());
    bamboo::layout::compute(menu_frame, menu_frame.root(), 360.0f, 240.0f, 1.0f);

    const bamboo::Rect zone_rect = zone.rect();
    check(bamboo::input::dispatch_right_click(menu_frame, zone_rect.x + 10.0f,
                                              zone_rect.y + 20.0f),
          "a right press reaches the zone handler");
    check(press_x == 10.0f && press_y == 20.0f,
          "the handler receives local coordinates");
    check(!bamboo::input::dispatch_right_click(menu_frame, 359.0f, 239.0f),
          "a right press outside every handler is ignored");

    // Index decides who gets the pointer, not tree order: an overlay declared
    // before a base sibling still wins, because it paints above it.
    bamboo::Frame stack_frame;
    stack_frame.begin(200.0f, 120.0f, 991);
    bamboo::detail::set_frame(&stack_frame);

    int front_hits = 0;
    int back_hits = 0;
    bamboo::Element front = bamboo::div()
                                .absolute()
                                .left(0.0f)
                                .top(0.0f)
                                .w(bamboo::px(100.0f))
                                .h(bamboo::px(60.0f))
                                .index(1000);
    front.on_click([&front_hits] { ++front_hits; });
    stack_frame.append(stack_frame.root(), front.id());
    bamboo::Element back = bamboo::div()
                               .absolute()
                               .left(0.0f)
                               .top(0.0f)
                               .w(bamboo::px(100.0f))
                               .h(bamboo::px(60.0f));
    back.on_click([&back_hits] { ++back_hits; });
    stack_frame.append(stack_frame.root(), back.id());
    bamboo::layout::compute(stack_frame, stack_frame.root(), 200.0f, 120.0f, 1.0f);

    check(bamboo::input::clickable_at(stack_frame, 10.0f, 10.0f) == front.id(),
          "a higher index wins the pointer over a later base sibling");
    bamboo::input::dispatch_click(stack_frame, 10.0f, 10.0f);
    check(front_hits == 1 && back_hits == 0,
          "the click runs the overlay handler only");

    // An outside press dismisses an overlay without consuming the click that
    // lands next, and a press inside it leaves it alone.
    int dismissals = 0;
    bamboo::Element popover = bamboo::div()
                                  .absolute()
                                  .left(10.0f)
                                  .top(10.0f)
                                  .w(bamboo::px(60.0f))
                                  .h(bamboo::px(40.0f))
                                  .index(1000);
    popover.on_click_outside([&dismissals] { ++dismissals; });
    stack_frame.append(stack_frame.root(), popover.id());
    bamboo::layout::compute(stack_frame, stack_frame.root(), 200.0f, 120.0f, 1.0f);

    check(!bamboo::input::dispatch_click_outside(stack_frame, 20.0f, 20.0f),
          "a press inside the overlay is not an outside press");
    check(dismissals == 0, "a press inside the overlay keeps it open");
    check(bamboo::input::dispatch_click_outside(stack_frame, 180.0f, 100.0f),
          "a press elsewhere dismisses the overlay");
    check(dismissals == 1, "the overlay closes exactly once");

    bamboo::detail::set_frame(nullptr);

    bamboo::Frame slider_frame;
    slider_frame.begin(400.0f, 100.0f, 5);
    bamboo::detail::set_frame(&slider_frame);
    float changed_value = -1.0f;
    bamboo::slider::SliderProps drag_props;
    drag_props.width = 200.0f;
    drag_props.max = 100.0f;
    drag_props.step = 10.0f;
    drag_props.on_change = [&changed_value](float value) { changed_value = value; };
    bamboo::Element drag_slider = bamboo::slider::build(drag_props);
    slider_frame.append(slider_frame.root(), drag_slider.id());
    bamboo::layout::compute(slider_frame, slider_frame.root(), 400.0f, 100.0f, 1.0f);
    check(bamboo::input::draggable_at(slider_frame, drag_slider.rect().x + 10.0f,
                                      drag_slider.rect().y + 10.0f) == drag_slider.id(),
          "slider exposes a draggable hit area");
    bamboo::input::dispatch_drag(slider_frame, drag_slider.id(),
                                 drag_slider.rect().x + drag_slider.rect().w * 0.75f,
                                 drag_slider.rect().y + drag_slider.rect().h * 0.5f);
    check(changed_value == 80.0f, "slider drag reports a stepped value");

    bamboo::Frame vertical_frame;
    vertical_frame.begin(200.0f, 320.0f, 6);
    bamboo::detail::set_frame(&vertical_frame);
    float vertical_value = -1.0f;
    bamboo::slider::SliderProps vertical_props;
    vertical_props.width = 28.0f;
    vertical_props.height = 200.0f;
    vertical_props.max = 100.0f;
    vertical_props.step = 10.0f;
    vertical_props.orientation = bamboo::slider::SliderOrientation::Vertical;
    vertical_props.on_change = [&vertical_value](float value) { vertical_value = value; };
    bamboo::Element vertical_slider = bamboo::slider::build(vertical_props);
    vertical_frame.append(vertical_frame.root(), vertical_slider.id());
    bamboo::layout::compute(vertical_frame, vertical_frame.root(), 200.0f, 320.0f, 1.0f);
    check(bamboo::input::draggable_at(vertical_frame, vertical_slider.rect().x + 14.0f,
                                      vertical_slider.rect().y + 100.0f) == vertical_slider.id(),
          "vertical slider exposes a draggable hit area");
    bamboo::input::dispatch_drag(vertical_frame, vertical_slider.id(),
                                 vertical_slider.rect().x + 14.0f,
                                 vertical_slider.rect().y + vertical_slider.rect().h * 0.25f);
    check(vertical_value == 80.0f, "vertical slider maps bottom-to-top to its value");
    bamboo::detail::set_frame(&slider_frame);

    bamboo::slider::SliderProps cube_props;
    cube_props.width = 180.0f;
    cube_props.height = 32.0f;
    cube_props.track_height = 6.0f;
    cube_props.thumb_size = 18.0f;
    cube_props.shape = bamboo::slider::SliderShape::Cube;
    cube_props.radius = 3.0f;
    const auto resolved_cube = bamboo::slider::logic::resolve(cube_props);
    check(resolved_cube.width == 180.0f && resolved_cube.radius == 3.0f,
          "slider width and cube radius are resolved");
    bamboo::Element cube_slider = bamboo::slider::build(cube_props);
    slider_frame.append(slider_frame.root(), cube_slider.id());
    const bamboo::Node& cube_root = slider_frame.node(cube_slider.id());
    check(cube_root.style.width.value == 180.0f, "slider width applies to the control");
    check(cube_root.children.size() == 2, "slider builds a track and a thumb");
    if (cube_root.children.size() == 2) {
        check(slider_frame.node(cube_root.children[0]).style.radius.tl == 3.0f,
              "cube mode applies the radius to the track");
        check(slider_frame.node(cube_root.children[1]).style.radius.tl == 3.0f,
              "cube mode applies the radius to the thumb");
    }

    bamboo::slider::SliderProps oval_props;
    oval_props.track_height = 6.0f;
    oval_props.thumb_size = 18.0f;
    oval_props.shape = bamboo::slider::SliderShape::Oval;
    oval_props.radius = 0.0f;
    bamboo::Element oval_slider = bamboo::slider::build(oval_props);
    slider_frame.append(slider_frame.root(), oval_slider.id());
    const bamboo::Node& oval_root = slider_frame.node(oval_slider.id());
    if (oval_root.children.size() == 2) {
        check(slider_frame.node(oval_root.children[0]).style.radius.tl == 3.0f,
              "oval mode rounds the track fully");
        check(slider_frame.node(oval_root.children[1]).style.radius.tl == 9.0f,
              "oval mode rounds the thumb fully");
    }
    bamboo::detail::set_frame(nullptr);

    // A control inside a draggable surface opts out of the ancestor drag: the
    // titlebar uses this so its buttons/selectors keep their own gestures.
    bamboo::Frame drag_frame;
    drag_frame.begin(200.0f, 60.0f, 8);
    bamboo::detail::set_frame(&drag_frame);
    bamboo::Element strip = bamboo::div().flex().items_center()
                                .w(bamboo::px(200.0f)).h(bamboo::px(40.0f));
    strip.drag_item("window");
    bamboo::Element drag_control = bamboo::div().w(bamboo::px(40.0f)).h(bamboo::px(30.0f));
    drag_control.ignore_drag();
    bamboo::Element drag_child = bamboo::div().w(bamboo::px(20.0f)).h(bamboo::px(20.0f));
    drag_control.child(drag_child);
    strip.child(drag_control);
    bamboo::Element drag_empty = bamboo::div().grow(1.0f).h(bamboo::px(30.0f));
    strip.child(drag_empty);
    drag_frame.append(drag_frame.root(), strip.id());
    bamboo::layout::compute(drag_frame, drag_frame.root(), 200.0f, 60.0f, 1.0f);
    const bamboo::Rect control_rect = drag_control.rect();
    const bamboo::Rect child_rect = drag_child.rect();
    const bamboo::Rect empty_rect = drag_empty.rect();
    check(bamboo::input::drag_source_at(drag_frame, control_rect.x + 5.0f,
                                        control_rect.y + 5.0f) == bamboo::kInvalidNode,
          "ignore_drag excludes the control itself from the ancestor drag");
    check(bamboo::input::drag_source_at(drag_frame, child_rect.x + 2.0f,
                                        child_rect.y + 2.0f) == bamboo::kInvalidNode,
          "ignore_drag excludes the whole subtree from the ancestor drag");
    check(bamboo::input::drag_source_at(drag_frame, empty_rect.x + 5.0f,
                                        empty_rect.y + 5.0f) == strip.id(),
          "empty draggable space still starts the drag");
    bamboo::detail::set_frame(nullptr);

    const bamboo::scroll::ScrollProps custom_scroll = bamboo::scroll::from_props(
        bamboo::Props{}
            .set("scroll", false)
            .set("scrollbar", "hover")
            .set("scrollbar_side", "left")
            .set("scrollbar_width", 6.0)
            .set("scrollbar_hover_width", 10.0)
            .set("scrollbar_color", "#ffffff")
            .set("scrollbar_hover_color", "#ff000080")
            .set("scrollbar_opacity", 0.5)
            .set("scrollbar_hover_opacity", 0.9)
            .set("scrollbar_gradient_from", "#112233")
            .set("scrollbar_gradient_to", "#44556680")
            .set("scrollbar_gradient_angle", 90.0)
            .set("scrollbar_liquid_glass", true)
            .set("scrollbar_glass_tint", 0.35)
            .set("scrollbar_glass_opacity", 0.8)
            .set("scrollbar_track_color", "#101010")
            .set("scrollbar_track_gradient_from", "#000000")
            .set("scrollbar_track_gradient_to", "#222222")
            .set("scroll_key", "panel"));
    check(!custom_scroll.enabled && custom_scroll.mode == bamboo::ScrollbarMode::Hover &&
              custom_scroll.side == bamboo::ScrollbarSide::Left &&
              custom_scroll.width == 6.0f && custom_scroll.hover_width == 10.0f &&
              custom_scroll.thumb_color.r == 255 && custom_scroll.key == "panel",
          "scroll options parse from registry props");
    check(custom_scroll.thumb.color.r == 255 && custom_scroll.thumb.hover_color.r == 255 &&
              custom_scroll.thumb.hover_color.a == 128 &&
              custom_scroll.thumb.opacity == 0.5f &&
              custom_scroll.thumb.hover_opacity == 0.9f &&
              custom_scroll.thumb.gradient.enabled &&
              custom_scroll.thumb.gradient.angle == 90.0f &&
              custom_scroll.thumb.gradient.to.a == 128 &&
              custom_scroll.thumb.liquid_glass &&
              custom_scroll.thumb.glass.tint == 0.35f &&
              custom_scroll.thumb.glass.opacity == 0.8f &&
              custom_scroll.track.color.r == 16 &&
              custom_scroll.track.gradient.enabled,
          "scroll appearance parses color, opacity, gradient and glass");

    bamboo::Frame scroll_frame;
    scroll_frame.begin(200.0f, 100.0f, 7);
    bamboo::detail::set_frame(&scroll_frame);
    bamboo::Element area = bamboo::div()
                               .flex_col()
                               .w(bamboo::px(120.0f))
                               .h(bamboo::px(80.0f))
                               .scroll_enabled()
                               .scroll_key("test");
    area.child(bamboo::div().h(bamboo::px(60.0f)).shrink(0.0f));
    area.child(bamboo::div().h(bamboo::px(60.0f)).shrink(0.0f));
    scroll_frame.append(scroll_frame.root(), area.id());
    bamboo::layout::compute(scroll_frame, scroll_frame.root(), 200.0f, 100.0f, 1.0f);
    const bamboo::Node& area_node = scroll_frame.node(area.id());
    check(area_node.scroll_max == 40.0f, "scroll max reflects overflowing content");
    check(area_node.scroll_content_h == 120.0f, "scroll keeps the natural content height");
    check(area_node.scrollbar_visible, "scrollbar appears automatically on overflow");
    check(area_node.scrollbar_thumb.h > 0.0f &&
              area_node.scrollbar_thumb.h < area_node.scrollbar_track.h,
          "scrollbar thumb is proportional to the viewport");
    const bamboo::Rect& first_area_child = scroll_frame.node(area_node.children.front()).rect;
    check(first_area_child.x + first_area_child.w < area_node.scrollbar_track.x,
          "scrollbar reserves a gutter outside the content");
    check(bamboo::input::scroll_at(scroll_frame, 10.0f, 10.0f) == area.id(),
          "wheel hit-test finds the scroll viewport");
    check(bamboo::input::scrollbar_at(scroll_frame, 117.0f, 10.0f) == area.id(),
          "scrollbar lane has a hit area");
    check(bamboo::input::scrollbar_thumb_at(scroll_frame, 117.0f, 10.0f) == area.id(),
          "scrollbar thumb has a drag hit area");
    const bamboo::NodeId first_child = area_node.children.front();
    const float first_y = scroll_frame.node(first_child).rect.y;
    scroll_frame.node(area.id()).scroll_offset = 20.0f;
    bamboo::layout::compute(scroll_frame, scroll_frame.root(), 200.0f, 100.0f, 1.0f);
    check(scroll_frame.node(first_child).rect.y == first_y - 20.0f,
          "scroll offset shifts the content");

    bamboo::Frame collision_frame;
    collision_frame.begin(200.0f, 200.0f, 9);
    bamboo::detail::set_frame(&collision_frame);
    bamboo::Element collision_parent =
        bamboo::div().flex_col().w(bamboo::px(120.0f)).h(bamboo::px(160.0f));
    bamboo::Element collision_first = bamboo::div().h(bamboo::px(40.0f));
    collision_first.style().margin.bottom = -20.0f;
    bamboo::Element collision_second = bamboo::div().h(bamboo::px(40.0f));
    collision_parent.child(collision_first).child(collision_second);
    collision_frame.append(collision_frame.root(), collision_parent.id());
    bamboo::layout::compute(collision_frame, collision_frame.root(), 200.0f, 200.0f, 1.0f);
    check(collision_frame.node(collision_second.id()).rect.y == 40.0f,
          "flow children do not overlap by default");

    bamboo::Element overlap_parent =
        bamboo::div().flex_col().w(bamboo::px(120.0f)).h(bamboo::px(160.0f));
    bamboo::Element allowed_first = bamboo::div().h(bamboo::px(40.0f)).allow_overlap();
    allowed_first.style().margin.bottom = -20.0f;
    bamboo::Element allowed_second = bamboo::div().h(bamboo::px(40.0f));
    overlap_parent.child(allowed_first).child(allowed_second);
    collision_frame.append(collision_frame.root(), overlap_parent.id());
    bamboo::layout::compute(collision_frame, collision_frame.root(), 200.0f, 200.0f, 1.0f);
    check(collision_frame.node(allowed_second.id()).rect.y == 20.0f,
          "components can opt into overlap");
    bamboo::detail::set_frame(nullptr);

    bamboo::Frame wrap_frame;
    wrap_frame.begin(240.0f, 220.0f, 11);
    bamboo::detail::set_frame(&wrap_frame);
    bamboo::Element wrap_row = bamboo::div()
                                   .flex()
                                   .wrap()
                                   .gap(4.0f)
                                   .w(bamboo::px(120.0f))
                                   .h(bamboo::px(160.0f))
                                   .shrink(0.0f);
    bamboo::Element wrap_a = bamboo::div().w(bamboo::px(50.0f)).h(bamboo::px(30.0f));
    bamboo::Element wrap_b = bamboo::div().w(bamboo::px(50.0f)).h(bamboo::px(30.0f));
    bamboo::Element wrap_c = bamboo::div().w(bamboo::px(50.0f)).h(bamboo::px(30.0f));
    wrap_row.child(wrap_a).child(wrap_b).child(wrap_c);
    wrap_frame.append(wrap_frame.root(), wrap_row.id());
    bamboo::layout::compute(wrap_frame, wrap_frame.root(), 240.0f, 220.0f, 1.0f);
    check(wrap_row.style().wrap == bamboo::FlexWrap::Wrap,
          "wrap sets the flex wrap mode");
    check(wrap_frame.node(wrap_b.id()).rect.x == 54.0f &&
              wrap_frame.node(wrap_c.id()).rect.x == 0.0f,
          "row wrap breaks onto the next line");
    check(wrap_frame.node(wrap_c.id()).rect.y == 34.0f,
          "row wrap advances by the line height and gap");

    bamboo::Element wrap_col = bamboo::div()
                                   .flex_col()
                                   .wrap()
                                   .gap(4.0f)
                                   .w(bamboo::px(160.0f))
                                   .h(bamboo::px(100.0f))
                                   .shrink(0.0f);
    bamboo::Element col_a = bamboo::div().w(bamboo::px(40.0f)).h(bamboo::px(46.0f));
    bamboo::Element col_b = bamboo::div().w(bamboo::px(40.0f)).h(bamboo::px(46.0f));
    bamboo::Element col_c = bamboo::div().w(bamboo::px(40.0f)).h(bamboo::px(46.0f));
    wrap_col.child(col_a).child(col_b).child(col_c);
    wrap_frame.append(wrap_frame.root(), wrap_col.id());
    bamboo::layout::compute(wrap_frame, wrap_frame.root(), 240.0f, 220.0f, 1.0f);
    check(wrap_frame.node(col_a.id()).rect.y == 0.0f &&
              wrap_frame.node(col_b.id()).rect.y == 50.0f,
          "column wrap fills the first column");
    check(wrap_frame.node(col_c.id()).rect.x == 164.0f,
          "column wrap advances to the next column");
    bamboo::detail::set_frame(nullptr);

    // Paint order is an engine index, not a fixed list of layers: the highest
    // index under the pointer wins even when it comes first in the tree.
    bamboo::Frame layer_frame;
    layer_frame.begin(300.0f, 200.0f, 12);
    bamboo::detail::set_frame(&layer_frame);
    bamboo::Element layer_root = bamboo::div().size_full();
    bamboo::Element top_card = bamboo::div()
                                   .absolute()
                                   .left(10.0f)
                                   .top(10.0f)
                                   .w(bamboo::px(120.0f))
                                   .h(bamboo::px(80.0f))
                                   .index(9);
    bamboo::Element bottom_card = bamboo::div()
                                      .absolute()
                                      .left(10.0f)
                                      .top(10.0f)
                                      .w(bamboo::px(120.0f))
                                      .h(bamboo::px(80.0f));
    layer_root.child(top_card).child(bottom_card);
    layer_frame.append(layer_frame.root(), layer_root.id());
    bamboo::layout::compute(layer_frame, layer_frame.root(), 300.0f, 200.0f, 1.0f);
    check(top_card.style().index == 9, "style carries an explicit paint index");
    check(bamboo::input::hit_test(layer_frame, 20.0f, 20.0f) == top_card.id(),
          "the highest index wins hit-testing over tree order");
    bamboo::detail::set_frame(nullptr);

    // User-resized boxes stay inside a parent with a definite size and stay
    // free on axes the parent sizes from its content.
    bamboo::Frame resize_frame;
    resize_frame.begin(400.0f, 300.0f, 13);
    bamboo::detail::set_frame(&resize_frame);
    bamboo::Element sized_card =
        bamboo::div().flex_col().w(bamboo::px(200.0f)).h(bamboo::px(120.0f)).p(10.0f);
    bamboo::Element sized_field =
        bamboo::div().resizable().w(bamboo::px(500.0f)).h(bamboo::px(300.0f));
    sized_card.child(sized_field);
    resize_frame.append(resize_frame.root(), sized_card.id());
    bamboo::Element flow_card =
        bamboo::div().flex_col().w(bamboo::px(200.0f)).p(10.0f);
    bamboo::Element flow_field =
        bamboo::div().resizable().w(bamboo::px(90.0f)).h(bamboo::px(300.0f));
    flow_card.child(flow_field);
    resize_frame.append(resize_frame.root(), flow_card.id());
    bamboo::layout::compute(resize_frame, resize_frame.root(), 400.0f, 300.0f, 1.0f);
    check(resize_frame.node(sized_field.id()).rect.w == 180.0f,
          "resizing stops at a definite parent width");
    check(resize_frame.node(sized_field.id()).rect.h == 100.0f,
          "resizing stops at a definite parent height");
    check(resize_frame.node(flow_field.id()).rect.h == 300.0f,
          "an auto-height parent still lets the box grow");
    bamboo::detail::set_frame(nullptr);

    bamboo::Frame standalone_scroll;
    standalone_scroll.begin(300.0f, 200.0f, 8);
    bamboo::detail::set_frame(&standalone_scroll);
    bamboo::scroll::ScrollProps viewport;
    viewport.viewport_width = 140.0f;
    viewport.viewport_height = 90.0f;
    bamboo::Element scroll_component = bamboo::scroll::build(viewport);
    check(scroll_component.style().width.value == 140.0f &&
              scroll_component.style().height.value == 90.0f &&
              scroll_component.style().scroll.enabled,
          "standalone scroll component applies viewport options");

    bamboo::Element styled_scroll = bamboo::div()
                                        .scroll_enabled()
                                        .scrollbar_width(7.0f, 11.0f)
                                        .scrollbar_radius(3.0f)
                                        .scrollbar_opacity(0.7f, 0.95f)
                                        .scrollbar_color(bamboo::rgba(0x336699, 200),
                                                         bamboo::rgba(0x66ccff, 255))
                                        .scrollbar_gradient(bamboo::rgba(0x112233, 255),
                                                            bamboo::rgba(0x445566, 128),
                                                            45.0f)
                                        .scrollbar_liquid_glass();
    const bamboo::ScrollOptions& styled = styled_scroll.style().scroll;
    check(styled.width == 7.0f && styled.hover_width == 11.0f &&
              styled.radius == 3.0f && styled.thumb.opacity == 0.7f &&
              styled.thumb.hover_opacity == 0.95f &&
              styled.thumb.hover_color.g == 204 &&
              styled.thumb.gradient.enabled && styled.thumb.gradient.angle == 45.0f &&
              styled.thumb.liquid_glass,
          "element scrollbar customization API sets all visual fields");

    bamboo::base::BaseProps base_props;
    const bamboo::Element base_node = bamboo::base::build(base_props);
    base_props.scroll.enabled = false;
    const bamboo::Element base_no_scroll = bamboo::base::build(base_props);
    check(base_node.style().scroll.enabled, "base enables scroll by default");
    check(!base_no_scroll.style().scroll.enabled, "base can disable scroll");

    bamboo::containers::ContainersProps container_props;
    const bamboo::Element container_node = bamboo::containers::build(container_props);
    container_props.scroll.enabled = false;
    const bamboo::Element container_no_scroll = bamboo::containers::build(container_props);
    check(container_node.style().scroll.enabled, "containers enable scroll by default");
    check(!container_no_scroll.style().scroll.enabled, "containers can disable scroll");
    bamboo::detail::set_frame(nullptr);

    TextProps caret_props;
    caret_props.value = "Hello";
    caret_props.size = 15.0f;
    const Layout caret_layout = layout(default_font(), caret_props, "Hello", 400.0f);
    bool snapped = !caret_layout.lines.empty();
    if (snapped) {
        for (const auto& glyph : caret_layout.lines.front().glyphs) {
            if (caret_at(default_font(), caret_props, "Hello", 400.0f, glyph.x + 1.0f) !=
                glyph.byte) {
                snapped = false;
            }
        }
    }
    check(snapped, "selection snaps to character boundaries");

    // Typed spaces must be laid out as real glyphs: an editable field needs a
    // caret stop for every space, including consecutive and trailing ones.
    TextProps space_props;
    space_props.value = "hola  mundo ";
    space_props.size = 15.0f;
    const Layout space_layout = layout(default_font(), space_props, "hola  mundo ", 400.0f);
    bool space_stops = false;
    if (!space_layout.lines.empty()) {
        const auto& glyphs = space_layout.lines.front().glyphs;
        space_stops = glyphs.size() >= space_props.value.size() &&
                      glyphs[4].byte == 4 && glyphs[5].byte == 5 &&
                      glyphs.back().byte == space_props.value.size() - 1 &&
                      caret_position(space_layout, 5).x > caret_position(space_layout, 4).x;
    }
    check(space_stops, "spaces get their own glyph and caret stop");

    TextProps rich_caret;
    rich_caret.value = "**Bold**\nSecond";
    rich_caret.size = 15.0f;
    rich_caret.runs = markdown::parse(rich_caret.value, rich_caret.weight);
    const Layout rich_layout = layout(default_font(), rich_caret, rich_caret.value, 400.0f);
    check(rich_layout.lines.size() == 2, "rich text keeps its visual lines");

    TextProps centered_caret;
    centered_caret.value = "BamboUI";
    centered_caret.size = 15.0f;
    centered_caret.align = bamboo::TextAlign::Center;
    const Layout centered_layout =
        layout(default_font(), centered_caret, centered_caret.value, 400.0f);
    const float centered_start =
        centered_layout.lines.empty()
            ? 0.0f
            : (400.0f - centered_layout.lines.front().width) * 0.5f;
    check(caret_at(default_font(), centered_caret, centered_caret.value, 400.0f,
                   centered_start + 1.0f) == 0,
          "centered text accepts a caret at its first character");
    check(!centered_layout.lines.empty() &&
              caret_at(default_font(), centered_caret, centered_caret.value, 400.0f,
                       centered_start + centered_layout.lines.front().width - 1.0f) > 0,
          "centered text produces a non-empty selection range");
    if (rich_layout.lines.size() == 2 && !rich_layout.lines[1].glyphs.empty()) {
        const uint32_t second_line_byte = rich_layout.lines[1].glyphs.front().byte;
        check(second_line_byte > 0, "selection offsets continue across rich-text runs");
        check(caret_at(default_font(), rich_caret, rich_caret.value, 400.0f, 0.0f,
                       rich_layout.line_height * 1.1f) == second_line_byte,
              "caret lands on the requested rich-text line");
    }

    const Metrics empty = measure("", 15.0f);
    check(empty.width <= 0.01f, "empty string has no width");
    check(empty.height <= 0.01f, "empty string has no height");

    const Metrics single = measure("Hello", 15.0f);
    check(single.width > 0.0f, "single word has width");
    check(single.lines == 1, "single word is one line");

    const Metrics hard = measure("Hello\nWorld", 15.0f);
    check(hard.lines == 2, "newline starts a new line");

    const Metrics plain_run = measure("Hola Mundo", 15.0f);
    const Metrics rich_run = measure("Hola **Mundo**", 15.0f);
    check(std::fabs(rich_run.width - plain_run.width) < 1.0f,
          "styled spaces are not doubled");

    const Metrics wrapped = measure("The quick brown fox jumps over the lazy dog", 15.0f, 120.0f);
    check(wrapped.lines > 1, "long sentence wraps");
    check(wrapped.width <= 121.0f, "wrapped width respects the limit");
    check(wrapped.height >= 15.0f, "wrapped height grows with lines");

    const Metrics narrow = measure("Supercalifragilisticexpialidocious", 15.0f, 40.0f);
    check(narrow.width <= 41.0f, "single overlong word is clipped to width");

    const Metrics wide = measure("Hi", 15.0f, 400.0f);
    check(wide.lines == 1, "short text on a wide line stays on one line");

    // ── Animations: clips are data, players are per component instance ──────
    {
        std::string error;
        const auto dense = bamboo::anim::parse_clip(
            R"({"schema":1,"id":"global/loop/pulse","tick_rate":4,
                 "channels":{"t":{"frames":[0,0.5,1]},"scale":{"frames":[1,1.2,1]}}})",
            &error);
        check(dense.has_value(), "a dense clip parses");
        check(dense && std::fabs(dense->duration - 0.5f) < 0.001f,
              "duration derives from frames and tick rate");
        check(dense && std::fabs(dense->sample("scale", 0.5f) - 1.2f) < 0.01f,
              "channels sample between frames");
        check(dense && std::fabs(dense->eased(0.25f) - 0.25f) < 0.01f,
              "the t channel is the applied curve");

        const auto baked = bamboo::anim::parse_clip(
            R"({"schema":1,"id":"switch/state/test","tick_rate":120,
                 "keys":[{"at":0,"values":{"t":0}},
                         {"at":100,"values":{"t":1},"ease":"out_cubic"}]})",
            &error);
        check(baked.has_value(), "a keyframe clip bakes at load");
        check(baked && baked->channel("t") && baked->channel("t")->frames.size() > 2,
              "baking produces a dense table");
        check(baked && baked->eased(0.5f) > 0.5f, "easing shapes the baked curve");
        check(baked && std::fabs(baked->duration - 0.1f) < 0.02f, "keys derive the duration");
        check(!bamboo::anim::parse_clip(R"({"schema":1,"id":"nope"})", &error),
              "a clip without channels is rejected");

        TestUi anim_ui;
        check(anim_ui.anim().clip("global/feedback/hover") != nullptr,
              "the shipped hover clip is embedded");
        check(anim_ui.anim().clip("switch/state/thumb") != nullptr,
              "a component clip is embedded with the component");
        check(anim_ui.anim().step("switch", "state", 1.0f).t() == 1.0f,
              "a headless runtime lands on the target");

        const auto manifest = bamboo::parse_manifest(
            R"({"id":"animdemo","animations":{"state":"switch/state/thumb"}})");
        check(manifest && manifest->animations.size() == 1,
              "a manifest binds a component role to a clip");

        anim_ui.anim().set_live(true);
        const double start = anim_ui.anim().now();
        check(anim_ui.anim().mix("global/feedback/hover", 0.0f, 1.0f, start) < 0.05f,
              "a transition starts at its from value");
        std::this_thread::sleep_for(std::chrono::milliseconds(220));
        check(std::fabs(anim_ui.anim().mix("global/feedback/hover", 0.0f, 1.0f, start) - 1.0f) <
                  0.001f,
              "a transition ends at its to value");

        // A state clip is sampled at build time, so the runtime has to say when
        // one is still travelling: the host rebuilds while this is true.
        bamboo::Anim state_anim;
        state_anim.attach(components);
        state_anim.set_live(true);
        state_anim.begin_build();
        check(std::fabs(state_anim.step("switch", "state", 0.0f).t()) < 0.001f &&
                  !state_anim.active(),
              "a clip seen for the first time is already settled");
        state_anim.begin_build();
        check(std::fabs(state_anim.step("switch", "state", 1.0f).t()) < 0.001f,
              "a retargeted clip starts where it was");
        check(state_anim.active(), "a retargeted clip is playing");
        std::this_thread::sleep_for(std::chrono::milliseconds(220));
        state_anim.begin_build();
        check(std::fabs(state_anim.step("switch", "state", 1.0f).t() - 1.0f) < 0.001f,
              "the thumb lands on the target at the end of the clip");
        state_anim.tick();
        check(!state_anim.active(), "a finished clip stops asking for rebuilds");

        // End to end: a live switch consumes the clip on consecutive builds and
        // the thumb is at a different place in each one.
        TestUi switch_anim_ui;
        switch_anim_ui.anim().attach(components);
        switch_anim_ui.anim().set_live(true);
        bamboo::Frame clip_frame;
        clip_frame.begin(120.0f, 60.0f, 21);
        bamboo::detail::set_frame(&clip_frame);

        const auto build_clip_switch = [&](bool checked) {
            switch_anim_ui.anim().begin_build();
            bamboo::toggle::SwitchProps props;
            props.checked = checked;
            bamboo::Element el = bamboo::toggle::build(props, switch_anim_ui);
            clip_frame.append(clip_frame.root(), el.id());
            bamboo::layout::compute(clip_frame, clip_frame.root(), 120.0f, 60.0f, 1.0f);
            const float root_x = clip_frame.node(el.id()).rect.x;
            return clip_frame.node(clip_frame.node(el.id()).children.front()).rect.x - root_x;
        };

        const float clip_start = build_clip_switch(false);
        const float clip_retarget = build_clip_switch(true);
        check(clip_retarget == clip_start, "a toggled switch starts from the off position");
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        const float clip_mid = build_clip_switch(true);
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        const float clip_end = build_clip_switch(true);
        check(clip_mid > clip_start && clip_mid < clip_end,
              "the thumb is mid-flight while the clip plays");
        check(clip_end > clip_start, "the thumb lands on the on position");

        // Same chain for the checkbox: the tick fades in, stays for the whole
        // reverse trip and is gone only once the clip has finished.
        TestUi box_anim_ui;
        box_anim_ui.anim().attach(components);
        box_anim_ui.anim().set_live(true);
        bamboo::Frame box_frame;
        box_frame.begin(60.0f, 60.0f, 22);
        bamboo::detail::set_frame(&box_frame);

        const auto build_clip_box = [&](bool checked) {
            box_anim_ui.anim().begin_build();
            bamboo::checkbox::CheckboxProps props;
            props.checked = checked;
            bamboo::Element el = bamboo::checkbox::build(props, box_anim_ui);
            box_frame.append(box_frame.root(), el.id());
            bamboo::layout::compute(box_frame, box_frame.root(), 60.0f, 60.0f, 1.0f);
            const bamboo::Node& node = box_frame.node(el.id());
            if (node.children.empty()) return -1.0f;
            return box_frame.node(node.children.front()).style.opacity;
        };

        check(build_clip_box(false) < 0.0f, "an unchecked box paints no tick");
        check(build_clip_box(true) == 0.0f, "a newly checked box starts hidden");
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        const float box_mid = build_clip_box(true);
        check(box_mid > 0.0f && box_mid < 1.0f, "the tick fades in while the clip plays");
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        check(build_clip_box(true) > 0.99f, "the tick is fully opaque at the end");
        check(build_clip_box(false) > 0.0f, "unchecking keeps the tick while it fades out");
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        check(build_clip_box(false) < 0.0f, "an unchecked box drops the tick after the clip");
        bamboo::detail::set_frame(nullptr);

        // ── Timing, looping, validation and hot reload ──────────────────────
        const auto stretched = bamboo::anim::parse_clip(
            R"({"schema":1,"id":"global/loop/stretch","tick_rate":4,
                 "duration_ms":800,
                 "channels":{"t":{"frames":[0,0.5,1]},"scale":{"frames":[1,1.2,1]}}})",
            &error);
        check(stretched && std::fabs(stretched->duration - 0.8f) < 0.001f,
              "duration_ms overrides a dense clip's derived length");
        check(stretched && std::fabs(stretched->sample("scale", 0.5f) - 1.2f) < 0.01f,
              "dense frames keep their shape over the explicit duration");

        const auto keyed = bamboo::anim::parse_clip(
            R"({"schema":1,"id":"switch/state/stretch","tick_rate":120,
                 "duration_ms":400,
                 "keys":[{"at":0,"values":{"t":0}},
                         {"at":100,"values":{"t":1},"ease":"out_cubic"}]})",
            &error);
        check(keyed && std::fabs(keyed->duration - 0.4f) < 0.001f,
              "duration_ms stretches the key timeline");
        check(keyed && keyed->eased(0.5f) > 0.5f &&
                  std::fabs(keyed->eased(1.0f) - 1.0f) < 0.01f,
              "stretched keys keep their easing and endpoint");

        // Scope and target are enforced at runtime, not only documented.
        bamboo::Anim scope_anim;
        scope_anim.attach(components);
        scope_anim.set_live(true);
        scope_anim.begin_build();
        const bamboo::AnimStep denied =
            scope_anim.play("button", "state", "switch/state/thumb", 1.0f);
        check(denied.t() == 1.0f && denied.key().empty() && scope_anim.players() == 0,
              "a clip owned by another component is rejected");

        // hold() lets the code own the target, which is the base for actions.
        bamboo::Anim hold_anim;
        hold_anim.attach(components);
        hold_anim.set_live(true);
        hold_anim.begin_build();
        const bamboo::AnimStep held =
            hold_anim.hold("switch", "state", "switch/state/thumb");
        check(!held.key().empty() && held.t() == 0.0f, "hold starts a player at rest");
        hold_anim.set_target(held.key(), 1.0f);
        check(hold_anim.active(), "set_target starts the held clip");
        std::this_thread::sleep_for(std::chrono::milliseconds(220));
        const bamboo::AnimStep held_end = hold_anim.sample(held.key());
        check(held_end.t() > 0.99f && !held_end.playing(),
              "a held clip settles on its target");

        // The lift is data too: the clip stores the final transform and the
        // helper multiplies it by the curve, so it works in both directions.
        const bamboo::anim::Clip* lift_clip = hold_anim.clip("global/feedback/lift");
        check(lift_clip && std::fabs(lift_clip->sample("offset_y", 0.5f) + 8.0f) < 0.01f &&
                  std::fabs(lift_clip->sample("scale", 0.5f) - 1.03f) < 0.001f,
              "the lift clip carries the final offset and scale");
        hold_anim.begin_build();
        const bamboo::AnimStep lift_step =
            hold_anim.motion(std::string_view{}, "lift", "global/feedback/lift");
        check(!lift_step.key().empty() && lift_step.t() == 0.0f,
              "a paint-only motion starts at rest");
        hold_anim.set_target(lift_step.key(), 1.0f);
        std::this_thread::sleep_for(std::chrono::milliseconds(220));
        const bamboo::AnimStep lifted = hold_anim.sample(lift_step.key());
        check(lifted.t() > 0.99f && std::fabs(lifted.channel("offset_y") + 8.0f) < 0.01f,
              "the motion sample exposes the lift channels");

        // Looping is opt-in on both sides, and a JSON edit reloads in place.
        const std::filesystem::path temp_dir =
            std::filesystem::temp_directory_path() / "bamboo_anim_reload_test";
        std::error_code fs_error;
        std::filesystem::remove_all(temp_dir, fs_error);
        std::filesystem::create_directories(temp_dir / "animations", fs_error);
        const std::filesystem::path loop_file = temp_dir / "animations" / "testloop.json";
        const std::filesystem::path reload_file =
            temp_dir / "animations" / "testreload.json";
        const auto write_file = [](const std::filesystem::path& path, const char* text) {
            std::ofstream stream(path, std::ios::binary | std::ios::trunc);
            stream << text;
        };

        write_file(loop_file,
                   R"({"schema":1,"id":"global/feedback/testloop","scope":"global",
                        "target":"*","role":"feedback","tick_rate":120,"loop":true,
                        "duration_ms":120,"keys":[{"at":0,"values":{"t":0}},
                        {"at":120,"values":{"t":1}}]})");
        write_file(reload_file,
                   R"({"schema":1,"id":"global/feedback/testreload","scope":"global",
                        "target":"*","role":"feedback","tick_rate":60,
                        "channels":{"t":{"frames":[0,1]}}})");

        bamboo::Anim disk_anim;
        disk_anim.set_asset_root((temp_dir / "animations").string());
        disk_anim.attach(components);
        disk_anim.set_live(true);

        const bamboo::anim::Clip* looped = disk_anim.clip("global/feedback/testloop");
        check(looped && looped->loop, "a disk clip can declare looping");

        disk_anim.begin_build();
        const bamboo::AnimStep loop_start =
            disk_anim.play("button", "pulse", "global/feedback/testloop", 0.0f, true);
        check(!loop_start.key().empty() && loop_start.t() < 0.01f && loop_start.playing(),
              "a loop requested by code starts at its beginning");
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        check(disk_anim.sample(loop_start.key()).playing(),
              "a looping clip keeps playing past its duration");

        check(disk_anim.poll_assets(true) == false,
              "an unchanged asset tree does not reload");
        write_file(reload_file,
                   R"({"schema":1,"id":"global/feedback/testreload","scope":"global",
                        "target":"*","role":"feedback","tick_rate":60,
                        "channels":{"t":{"frames":[0,0]}}})");
        check(disk_anim.poll_assets(true), "poll_assets notices a same-size rewrite");
        const bamboo::anim::Clip* rewritten =
            disk_anim.clip("global/feedback/testreload");
        check(rewritten && rewritten->sample("t", 1.0f) < 0.01f,
              "an edited clip replaces the previous one without a restart");

        write_file(reload_file, "{ this is not json");
        check(disk_anim.poll_assets(true), "poll_assets sees a broken write");
        const bamboo::anim::Clip* survived =
            disk_anim.clip("global/feedback/testreload");
        check(survived && survived->sample("t", 1.0f) < 0.01f,
              "a malformed edit keeps the last good clip");
        std::filesystem::remove_all(temp_dir, fs_error);
    }

    // ── Component manifests reload as data ─────────────────────────────────
    {
        const std::filesystem::path manifests =
            std::filesystem::temp_directory_path() / "bamboo_manifest_reload_test";
        std::error_code manifest_error;
        std::filesystem::remove_all(manifests, manifest_error);
        std::filesystem::create_directories(manifests / "probe" / "data", manifest_error);
        const std::filesystem::path manifest_path =
            manifests / "probe" / "data" / "component.json";
        const auto write_manifest = [](const std::filesystem::path& path, const char* text) {
            std::ofstream stream(path, std::ios::binary | std::ios::trunc);
            stream << text;
        };
        write_manifest(manifest_path,
                       R"({"schema":1,"id":"probe","name":"Probe","version":"1.0.0",
                            "props":{"label":{"type":"string","default":"first"}},
                            "animations":{"state":"switch/state/thumb"}})");

        bamboo::ComponentRegistry registry;
        const bool installed = registry.install(
            R"({"id":"probe","version":"0.0.0",
                 "props":{"label":{"type":"string","default":"embedded"}}})",
            [](bamboo::ComponentRegistry& self) {
                self.register_builder("probe", [](bamboo::Ui&, const bamboo::Props&) {
                    return bamboo::Element{};
                });
            });
        check(installed && registry.has("probe"), "a probe component installs");

        bamboo::ManifestWatcher watcher;
        watcher.set_root(manifests.string());
        watcher.attach(registry);
        check(!watcher.poll(true), "the first manifest poll records the baseline");
        check(registry.defaults("probe").string("label") == "embedded" &&
                  registry.animation("probe", "state").empty(),
              "the baseline does not apply the disk copy");

        check(watcher.poll(true) == false, "an unchanged manifest does not reload");
        write_manifest(manifest_path,
                       R"({"schema":1,"id":"probe","name":"Probe","version":"1.1.0",
                            "props":{"label":{"type":"string","default":"disk"}},
                            "animations":{"state":"switch/state/thumb"}})");
        check(watcher.poll(true), "an edited manifest is noticed");
        check(registry.defaults("probe").string("label") == "disk",
              "an edited manifest updates the props defaults");
        check(registry.animation("probe", "state") == "switch/state/thumb",
              "an edited manifest updates the role binding");
        const bamboo::Manifest* updated = registry.manifest("probe");
        check(updated && updated->version == "1.1.0", "the manifest version follows the file");

        write_manifest(manifest_path, "{ half written");
        check(!watcher.poll(true), "a malformed manifest is not applied");
        check(registry.defaults("probe").string("label") == "disk",
              "a malformed manifest keeps the last good one");

        // A manifest cannot rename itself into another component's builder.
        write_manifest(manifest_path,
                       R"({"id":"other","props":{"label":{"type":"string","default":"x"}}})");
        check(!watcher.poll(true), "a manifest whose id differs from its folder is rejected");
        check(registry.defaults("probe").string("label") == "disk",
              "the mismatched manifest leaves the component intact");

        std::filesystem::remove_all(manifests, manifest_error);
    }

    // Smooth scrolling: a wheel gesture moves a target and the host eases the
    // viewport toward it by shifting already-laid-out rects. Layout and text
    // are not touched after the first compute.
    {
        bamboo::Frame frame;
        frame.begin(400.0f, 300.0f, 23);
        bamboo::detail::set_frame(&frame);
        bamboo::Element root = bamboo::div().flex_col().size_full();
        bamboo::Element scroller = bamboo::div().flex_col().grow(1.0f)
                                       .basis(bamboo::px(0.0f))
                                       .scroll_enabled(true).scroll_key("smooth");
        for (int i = 0; i < 50; ++i) {
            bamboo::Element row = bamboo::div().h(bamboo::px(20.0f)).shrink(0.0f);
            row.on_click([]() {});
            row.on_hover_enter([]() {});
            scroller.child(row);
        }
        const bamboo::NodeId scroller_id = scroller.id();
        root.child(scroller);
        frame.append(frame.root(), root.id());
        bamboo::layout::compute(frame, frame.root(), 400.0f, 300.0f, 1.0f);
        check(frame.node(scroller_id).scroll_max > 0.0f,
              "a long list gets a scroll range");

        // Prime the input bounds index before any scrolling happens: it must
        // be rebuilt when rects shift, or hit-testing keeps answering for the
        // rows that used to be under the pointer.
        const bamboo::NodeId row5 = frame.node(scroller_id).children[5];
        const bamboo::NodeId row10 = frame.node(scroller_id).children[10];
        check(bamboo::input::clickable_at(frame, 200.0f, 110.0f) == row5 &&
                  bamboo::input::hover_at(frame, 200.0f, 110.0f) == row5,
              "before scrolling the pointer hits the row it is over");

        const bamboo::NodeId first_row = frame.node(scroller_id).children.front();
        const float row_y0 = frame.node(first_row).rect.y;
        uint64_t measures = 0;
        for (bamboo::NodeId id = 0; id < frame.node_count(); ++id) {
            measures += frame.node(id).measure_calls;
        }

        bamboo::Node& scroll = frame.node(scroller_id);
        const float start = scroll.scroll_offset;
        scroll.scroll_animating = true;
        scroll.scroll_target = start + 96.0f < scroll.scroll_max
                                   ? start + 96.0f
                                   : scroll.scroll_max;
        float previous = start;
        bool monotonic = true;
        bool integral = true;
        bool still = true;
        int steps = 0;
        while (still && steps < 240) {
            still = bamboo::layout::step_scroll(frame, 1.0f / 60.0f);
            const float now = frame.node(scroller_id).scroll_offset;
            if (now < previous - 0.01f) monotonic = false;
            if (std::abs(now - std::round(now)) > 0.01f) integral = false;
            previous = now;
            ++steps;
        }
        check(monotonic, "a wheel gesture scrolls in one direction");
        check(integral,
              "the glide stays on whole pixels so retained frames translate");
        check(steps > 4, "the offset is eased across frames instead of jumping once");
        check(!still, "the smooth scroll animation ends");
        check(std::abs(frame.node(scroller_id).scroll_offset -
                       frame.node(scroller_id).scroll_target) < 0.01f,
              "the smooth scroll lands exactly on its target");
        // 96px of travel: the pixel at y=110 now shows the row that started
        // at y=206. Hover and clicks must follow the rows, not the stale
        // bounds the index was built with.
        check(bamboo::input::clickable_at(frame, 200.0f, 110.0f) == row10 &&
                  bamboo::input::hover_at(frame, 200.0f, 110.0f) == row10,
              "hover and clicks follow the rows after scrolling");
        const float travelled =
            frame.node(scroller_id).scroll_offset - start;
        check(std::abs((row_y0 - frame.node(first_row).rect.y) - travelled) < 0.01f,
              "rows shift one-to-one with the viewport offset");

        uint64_t measures_after = 0;
        for (bamboo::NodeId id = 0; id < frame.node_count(); ++id) {
            measures_after += frame.node(id).measure_calls;
        }
        check(measures == measures_after,
              "scrolling never re-measures text or re-runs layout");

        // Hit-testing reads the same rects painting does, so it must follow a
        // scroll: the point that showed row N now shows the row 100px below it.
        bamboo::layout::set_scroll_offset(frame, scroller_id, 0.0f);
        const auto path_at_100 = bamboo::inspect_path_at(frame, 200.0f, 100.0f);
        const auto path_at_200 = bamboo::inspect_path_at(frame, 200.0f, 200.0f);
        bamboo::layout::set_scroll_offset(frame, scroller_id, 100.0f);
        const auto path_after =
            bamboo::inspect_path_at(frame, 200.0f, 100.0f);
        check(!path_at_200.empty() && path_after == path_at_200,
              "hit-testing follows the scrolled rows");
        check(path_at_100 != path_at_200,
              "the pixel under the pointer really changed rows");

        // A later reflow (resize, splitter) must keep the scrolled position
        // instead of snapping back to the top.
        bamboo::layout::compute(frame, frame.root(), 400.0f, 300.0f, 1.0f);
        check(std::abs(frame.node(scroller_id).scroll_offset - 100.0f) < 0.01f &&
                  std::abs(frame.node(first_row).rect.y - (row_y0 - 100.0f)) < 0.01f,
              "a reflow keeps the scrolled position");

        // High-refresh displays ease in smaller per-frame deltas; the
        // whole-pixel quantizer must still advance and settle instead of
        // rounding every tail step back onto the same pixel.
        bool high_refresh_ok = true;
        for (float hz : {75.0f, 144.0f, 240.0f}) {
            bamboo::layout::set_scroll_offset(frame, scroller_id, 0.0f);
            bamboo::Node& hs = frame.node(scroller_id);
            hs.scroll_animating = true;
            hs.scroll_target = 96.0f;
            float prev = hs.scroll_offset;
            bool mono = true;
            bool st = true;
            int count = 0;
            while (st && count < 600) {
                st = bamboo::layout::step_scroll(frame, 1.0f / hz);
                const float cur = frame.node(scroller_id).scroll_offset;
                if (cur < prev - 0.01f) mono = false;
                prev = cur;
                ++count;
            }
            if (st || !mono || std::abs(prev - 96.0f) > 0.01f) {
                high_refresh_ok = false;
            }
        }
        check(high_refresh_ok,
              "the whole-pixel glide settles on high-refresh displays");

        // Nested viewports: a child scroller moves its content, not the rows
        // around it.
        bamboo::Frame nested;
        nested.begin(400.0f, 300.0f, 24);
        bamboo::detail::set_frame(&nested);
        bamboo::Element nroot = bamboo::div().flex_col().size_full();
        bamboo::Element outer = bamboo::div().flex_col().grow(1.0f)
                                    .basis(bamboo::px(0.0f)).scroll_enabled(true)
                                    .scroll_key("outer");
        for (int i = 0; i < 5; ++i) {
            outer.child(bamboo::div().h(bamboo::px(20.0f)).shrink(0.0f));
        }
        bamboo::Element inner = bamboo::div().flex_col().h(bamboo::px(100.0f))
                                    .shrink(0.0f).scroll_enabled(true)
                                    .scroll_key("inner");
        for (int i = 0; i < 20; ++i) {
            inner.child(bamboo::div().h(bamboo::px(10.0f)).shrink(0.0f));
        }
        const bamboo::NodeId inner_id = inner.id();
        const bamboo::NodeId outer_id = outer.id();
        outer.child(inner);
        nroot.child(outer);
        bamboo::layout::compute(nested, nroot.id(), 400.0f, 300.0f, 1.0f);
        const bamboo::NodeId outer_row = nested.node(outer_id).children.front();
        const bamboo::NodeId inner_row = nested.node(inner_id).children.front();
        const float outer_row_y = nested.node(outer_row).rect.y;
        const float inner_row_y = nested.node(inner_row).rect.y;
        bamboo::Node& inside = nested.node(inner_id);
        inside.scroll_animating = true;
        inside.scroll_target = 50.0f;
        bool nested_still = true;
        int nested_steps = 0;
        while (nested_still && nested_steps < 240) {
            nested_still = bamboo::layout::step_scroll(nested, 1.0f / 60.0f);
            ++nested_steps;
        }
        check(std::abs(nested.node(inner_row).rect.y -
                       (inner_row_y - nested.node(inner_id).scroll_offset)) < 0.01f,
              "the nested viewport moves its own content");
        check(std::abs(nested.node(outer_row).rect.y - outer_row_y) < 0.01f,
              "the nested viewport leaves the outer rows alone");
    }

    // Input: real scroll viewport around editable text. Horizontal overflow
    // follows the caret with no horizontal bar by default, vertical overflow
    // renders a real BamboUI scrollbar, and scroll can be disabled/changed via
    // the shared ScrollProps API.
    {
        auto find_scroll_child = [](const bamboo::Frame& f, bamboo::NodeId root) {
            for (const bamboo::NodeId child : f.node(root).children) {
                if (f.node(child).style.scroll.enabled) return child;
            }
            return bamboo::kInvalidNode;
        };

        bamboo::Frame long_frame;
        long_frame.begin(400.0f, 200.0f, 424201);
        bamboo::detail::set_frame(&long_frame);
        bamboo::field::InputProps long_props;
        long_props.name = "long_input";
        long_props.value =
            "abcdefghijklmnopqrstuvwxyz0123456789abcdefghijklmnopqrstuvwxyz0123456789";
        long_props.width = 120.0f;
        long_props.height = 32.0f;
        long_props.size = 14.0f;
        bamboo::Element long_input = bamboo::field::build(long_props);
        long_frame.append(long_frame.root(), long_input.id());
        bamboo::layout::compute(long_frame, long_frame.root(), 400.0f, 200.0f, 1.0f);
        const bamboo::NodeId viewport_id =
            find_scroll_child(long_frame, long_input.id());
        check(viewport_id != bamboo::kInvalidNode,
              "input wraps its editor in a real scroll viewport");
        if (viewport_id != bamboo::kInvalidNode) {
            const bamboo::Node& viewport = long_frame.node(viewport_id);
            check(viewport.style.scroll.axis == bamboo::ScrollAxis::Both &&
                      viewport.style.scroll.mode == bamboo::ScrollbarMode::Auto &&
                      viewport.style.scroll.mode_x == bamboo::ScrollbarMode::Hidden &&
                      !viewport.style.scroll.reserve_space,
                  "input defaults: horizontal auto, hidden x bar, auto y bar");
            check(viewport.scroll_max_x > 0.0f,
                  "input content wider than the field gets horizontal scroll range");
            check(!viewport.scrollbar_x_visible,
                  "input horizontal scrollbar stays hidden by default");
            check(viewport.scroll_content_h <= viewport.rect.h + 0.05f,
                  "a fitting input line does not trigger vertical overflow");
            check(!viewport.children.empty(), "input viewport owns the editable editor");
            if (!viewport.children.empty()) {
                const bamboo::Node& editor = long_frame.node(viewport.children.front());
                check(editor.editable && editor.key == "long_input" &&
                          editor.style.text_wrap == bamboo::TextWrap::NoWrap &&
                          editor.style.line_clamp == 0,
                      "input editor keeps its full editable text key and no ellipsis clamp");
            }
        }
        bamboo::detail::set_frame(nullptr);

        bamboo::Frame vertical_frame;
        vertical_frame.begin(400.0f, 200.0f, 424202);
        bamboo::detail::set_frame(&vertical_frame);
        bamboo::field::InputProps vertical_props;
        vertical_props.name = "vertical_input";
        vertical_props.value = "primera linea\nsegunda linea\ntercera linea\ncuarta linea";
        vertical_props.width = 160.0f;
        vertical_props.height = 30.0f;
        vertical_props.size = 15.0f;
        bamboo::Element vertical_input = bamboo::field::build(vertical_props);
        vertical_frame.append(vertical_frame.root(), vertical_input.id());
        bamboo::layout::compute(vertical_frame, vertical_frame.root(), 400.0f, 200.0f, 1.0f);
        const bamboo::NodeId vertical_vp_id =
            find_scroll_child(vertical_frame, vertical_input.id());
        check(vertical_vp_id != bamboo::kInvalidNode,
              "vertical input still builds a scroll viewport");
        if (vertical_vp_id != bamboo::kInvalidNode) {
            const bamboo::Node& viewport = vertical_frame.node(vertical_vp_id);
            check(viewport.scroll_max > 0.0f,
                  "input content taller than the field gets vertical scroll range");
            check(viewport.scrollbar_visible,
                  "vertical overflow shows a real BamboUI scrollbar");
            check(viewport.scrollbar_thumb.h > 0.0f &&
                      viewport.scrollbar_thumb.h < viewport.scrollbar_track.h,
                  "input vertical scrollbar has a proportional thumb");
        }
        bamboo::detail::set_frame(nullptr);

        bamboo::Frame xbar_frame;
        xbar_frame.begin(400.0f, 200.0f, 424203);
        bamboo::detail::set_frame(&xbar_frame);
        bamboo::field::InputProps xbar_props = long_props;
        xbar_props.name = "xbar_input";
        xbar_props.scroll.mode_x = bamboo::ScrollbarMode::Auto;
        bamboo::Element xbar_input = bamboo::field::build(xbar_props);
        xbar_frame.append(xbar_frame.root(), xbar_input.id());
        bamboo::layout::compute(xbar_frame, xbar_frame.root(), 400.0f, 200.0f, 1.0f);
        const bamboo::NodeId xbar_vp_id = find_scroll_child(xbar_frame, xbar_input.id());
        check(xbar_vp_id != bamboo::kInvalidNode &&
                  xbar_frame.node(xbar_vp_id).scrollbar_x_visible,
              "input horizontal bar can be enabled with scroll mode_x");
        bamboo::detail::set_frame(nullptr);

        bamboo::Frame off_frame;
        off_frame.begin(400.0f, 200.0f, 424204);
        bamboo::detail::set_frame(&off_frame);
        bamboo::field::InputProps off_props = long_props;
        off_props.name = "off_input";
        off_props.scroll.enabled = false;
        bamboo::Element off_input = bamboo::field::build(off_props);
        off_frame.append(off_frame.root(), off_input.id());
        bamboo::layout::compute(off_frame, off_frame.root(), 400.0f, 200.0f, 1.0f);
        const bamboo::NodeId off_vp_id = find_scroll_child(off_frame, off_input.id());
        check(off_vp_id == bamboo::kInvalidNode,
              "scroll.enabled = false disables the input scroll viewport");
        if (!off_frame.node(off_input.id()).children.empty()) {
            const bamboo::Node& viewport =
                off_frame.node(off_frame.node(off_input.id()).children.front());
            check(viewport.style.scroll.enabled == false &&
                      viewport.scroll_max_x == 0.0f && !viewport.scrollbar_visible,
                  "disabled input scroll clips instead of scrolling");
        }
        bamboo::detail::set_frame(nullptr);

        const bamboo::scroll::ScrollProps parsed = bamboo::scroll::from_props(
            bamboo::Props{}
                .set("scrollbar", "always")
                .set("scrollbar_x", "auto")
                .set("scroll_axis", "both"));
        check(parsed.mode == bamboo::ScrollbarMode::Always &&
                  parsed.mode_x == bamboo::ScrollbarMode::Auto &&
                  parsed.axis == bamboo::ScrollAxis::Both,
              "scroll props parse per-axis bar mode and axis");
    }

    // Lazy component load: install() stores the manifest without calling
    // the C entry; the first create() of that id calls it exactly once.
    {
        bamboo::Frame frame;
        frame.begin(200.0f, 100.0f, 777001);
        bamboo::detail::set_frame(&frame);
        bamboo::ComponentRegistry reg;
        const bool ok = reg.install(
            "lazyfake",
            R"({"id":"lazyfake","name":"LazyFake","version":"0.1.0","entry":"lazyfake","props":{}})",
            &lazy_fake_entry);
        check(ok && g_lazy_entry_calls == 0 && reg.has("lazyfake") &&
                  reg.manifest("lazyfake") != nullptr &&
                  reg.defaults("lazyfake").values().empty(),
              "install registers the manifest without calling the entry");
        reg.preload_parsed();
        check(g_lazy_entry_calls == 0,
              "preload_parsed parses manifests without calling entries");
        TestUi lazy_ui;
        bamboo::Element first = reg.create("lazyfake", lazy_ui);
        check(first.valid() && g_lazy_entry_calls == 1,
              "first create loads the component entry once");
        bamboo::Element second = reg.create("lazyfake", lazy_ui);
        check(second.valid() && g_lazy_entry_calls == 1,
              "second create reuses the loaded builder");
        bamboo::ComponentRegistry bad;
        const bool ok_bad = bad.install("badfake", "not json", &lazy_fake_entry);
        check(ok_bad && bad.has("badfake") && bad.manifest("badfake") == nullptr &&
                  g_lazy_entry_calls == 1,
              "a malformed manifest installs unparsed and fails only at first use");
        check(!bad.create("badfake", lazy_ui).valid() && g_lazy_entry_calls == 1,
              "create on a malformed manifest returns invalid without calling the entry");
        bamboo::detail::set_frame(nullptr);
    }

    // Node recycling: a rebuilt frame reuses slots, and no handler from the
    // previous incarnation may survive. A leaked on_click_outside (the settings
    // panel's slot recycled into an explorer row after a theme change) made
    // every press in the app get swallowed as an outside dismiss, forever.
    {
        bamboo::Frame frame;
        frame.begin(400.0f, 300.0f, 31);
        bamboo::detail::set_frame(&frame);
        bamboo::Element first = bamboo::div().size_full();
        first.on_click_outside([]() {});
        first.on_right_click([](float, float) {});
        first.on_drag_xy([](float, float) {});
        const bamboo::NodeId recycled = first.id();
        frame.begin(400.0f, 300.0f, 32);
        bamboo::detail::set_frame(&frame);
        bamboo::Element second = bamboo::div().size_full();
        check(second.id() == recycled, "the next build recycles the same slot");
        const bamboo::Node& node = frame.node(second.id());
        check(!node.on_click_outside && !node.on_right_click && !node.on_drag_xy,
              "recycled nodes do not inherit the previous build's handlers");
        check(!bamboo::input::dispatch_click_outside(frame, 200.0f, 200.0f),
              "a recycled node cannot swallow presses as an outside dismiss");
    }

    if (g_failures == 0) {
        std::printf("all text tests passed\n");
        return 0;
    }
    std::printf("%d text test(s) failed\n", g_failures);
    return 1;
}
