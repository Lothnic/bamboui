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
#include <bamboo/anim/CssLayout.hpp>
#include <bamboo/anim/anim.hpp>
#include <bamboo/core/dragdrop.hpp>
#include <bamboo/core/log.hpp>
#include <bamboo/core/frame.hpp>
#include <bamboo/core/shortcuts.hpp>
#include <bamboo/ui/style.hpp>
#include <bamboo/ui/scroll.hpp>
#include <bamboo/ui/theme.hpp>
#include <algorithm>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bamboo {

// Fluent, value-type element handle. Every mutator writes through to the
// frame arena immediately, so a chain like
//
//   div().flex_col().gap_3().child(text("hi"))
//
// never allocates and never leaves dangling references.
class Element {
public:
    constexpr Element() = default;
    explicit constexpr Element(NodeId id) : m_id(id) {}

    [[nodiscard]] constexpr NodeId id() const { return m_id; }
    [[nodiscard]] constexpr bool valid() const { return m_id != kInvalidNode; }
    [[nodiscard]] Rect rect() const { return detail::frame().node(m_id).rect; }

    // ── flex ───────────────────────────────────────────────────────────────
    Element& flex() { st().direction = FlexDirection::Row; return *this; }
    Element& flex_row() { return flex(); }
    Element& flex_col() { st().direction = FlexDirection::Column; return *this; }
    Element& grow(float v = 1.0f) { st().grow = v; return *this; }
    Element& shrink(float v = 1.0f) { st().shrink = v; return *this; }
    Element& basis(Length v) { st().flex_basis = v; return *this; }
    // Wraps flow children onto new lines when the main axis runs out of room.
    Element& wrap() { st().wrap = FlexWrap::Wrap; return *this; }
    Element& nowrap() { st().wrap = FlexWrap::NoWrap; return *this; }

    Element& items(Align a) { st().align_items = a; return *this; }
    Element& items_start() { return items(Align::Start); }
    Element& items_center() { return items(Align::Center); }
    Element& items_end() { return items(Align::End); }
    Element& items_stretch() { return items(Align::Stretch); }
    Element& items_baseline() { return items(Align::Baseline); }

    Element& justify(Justify j) { st().justify = j; return *this; }
    Element& justify_start() { return justify(Justify::Start); }
    Element& justify_center() { return justify(Justify::Center); }
    Element& justify_end() { return justify(Justify::End); }
    Element& justify_between() { return justify(Justify::SpaceBetween); }

    // ── layout mode ────────────────────────────────────────────────────────
    // CSS block flow: children stack vertically and fill the width.
    Element& block() { st().display = Display::Block; return *this; }
    Element& grid() { st().display = Display::Grid; return *this; }
    // n equal columns / rows.
    Element& grid_cols(int n) { st().grid_cols = equal_tracks(n); return *this; }
    Element& grid_rows(int n) { st().grid_rows = equal_tracks(n); return *this; }
    Element& grid_cols(GridTemplate t) { st().grid_cols = t; return *this; }
    Element& grid_rows(GridTemplate t) { st().grid_rows = t; return *this; }
    // repeat(auto-fill, minmax(min_width, 1fr)): as many equal columns as fit.
    Element& grid_auto_fill(float min_width) {
        st().grid_cols = GridTemplate{};
        st().grid_cols.auto_fill = min_width;
        return *this;
    }
    Element& grid_col(int c) { st().grid_column = c; return *this; }
    Element& grid_row(int r) { st().grid_row = r; return *this; }
    Element& grid_span(int cols, int rows = 1) {
        st().grid_column_span = cols > 0 ? cols : 1;
        st().grid_row_span = rows > 0 ? rows : 1;
        return *this;
    }
    Element& order(int v) { st().order = v; return *this; }
    Element& align_content(AlignContent a) { st().align_content = a; return *this; }
    // Auto margins (margin(kAuto)) absorb the free space of the main axis.
    Element& margin_auto_x() { st().margin.left = kAuto; st().margin.right = kAuto; return *this; }
    Element& margin_auto_y() { st().margin.top = kAuto; st().margin.bottom = kAuto; return *this; }

    Element& gap(float v) { st().gap = v; return *this; }
    Element& gap_1() { return gap(4.0f); }
    Element& gap_2() { return gap(8.0f); }
    Element& gap_3() { return gap(12.0f); }
    Element& gap_4() { return gap(16.0f); }
    Element& gap_5() { return gap(20.0f); }
    Element& gap_6() { return gap(24.0f); }

    // ── sizing ─────────────────────────────────────────────────────────────
    Element& w(Length v) { st().width = v; return *this; }
    Element& h(Length v) { st().height = v; return *this; }
    Element& size(Length w_, Length h_) { st().width = w_; st().height = h_; return *this; }
    Element& size_full() { st().width = pct(100.0f); st().height = pct(100.0f); return *this; }
    // width / height; 0 disables.
    Element& aspect_ratio(float value) { st().aspect_ratio = value; return *this; }
    Element& full_width() { st().width = pct(100.0f); return *this; }
    Element& min_w(Length v) { st().min_w = v; return *this; }
    Element& min_h(Length v) { st().min_h = v; return *this; }
    Element& max_w(Length v) { st().max_w = v; return *this; }
    Element& max_h(Length v) { st().max_h = v; return *this; }
    // Explicit shrink-to-content intent (Length::Fit): measures from the
    // node's own content and is not stretched by the parent's cross axis.
    Element& fit_content() {
        st().width = fit_length();
        st().height = fit_length();
        return *this;
    }
    Element& fit_width() { st().width = fit_length(); return *this; }
    Element& fit_height() { st().height = fit_length(); return *this; }

    // ── spacing ────────────────────────────────────────────────────────────
    Element& p(float v) { st().padding = all(v); return *this; }
    Element& px(float v) { st().padding.left = v; st().padding.right = v; return *this; }
    Element& py(float v) { st().padding.top = v; st().padding.bottom = v; return *this; }
    Element& pt(float v) { st().padding.top = v; return *this; }
    Element& pr(float v) { st().padding.right = v; return *this; }
    Element& pb(float v) { st().padding.bottom = v; return *this; }
    Element& pl(float v) { st().padding.left = v; return *this; }

    Element& p_1() { return p(4.0f); }
    Element& p_2() { return p(8.0f); }
    Element& p_3() { return p(12.0f); }
    Element& p_4() { return p(16.0f); }
    Element& p_5() { return p(20.0f); }
    Element& p_6() { return p(24.0f); }
    Element& p_8() { return p(32.0f); }

    Element& m(float v) { st().margin = all(v); return *this; }
    Element& mx(float v) { st().margin.left = v; st().margin.right = v; return *this; }
    Element& my(float v) { st().margin.top = v; st().margin.bottom = v; return *this; }

    // ── position ───────────────────────────────────────────────────────────
    Element& absolute() { st().position = PositionMode::Absolute; return *this; }
    // Layout components do not overlap by default. Opt in for badges, overlays
    // or any deliberate collision.
    Element& allow_overlap(bool value = true) {
        st().overlap = value ? Overlap::Allow : Overlap::Avoid;
        return *this;
    }
    Element& top(float v) { st().top = v; return *this; }
    Element& right(float v) { st().right = v; return *this; }
    Element& bottom(float v) { st().bottom = v; return *this; }
    Element& left(float v) { st().left = v; return *this; }

    // ── paint ──────────────────────────────────────────────────────────────
    Element& bg(Color c) { st().bg = c; return *this; }
    // Paints a linear ramp across this node's box instead of a flat fill. The
    // angle is in degrees: 0 is left to right, 90 is top to bottom. Both stops
    // keep their own alpha, so `bg_gradient(fg, transparent)` fades out.
    Element& bg_gradient(Color from, Color to, float angle = 0.0f) {
        Style& s = st();
        s.gradient.from = from;
        s.gradient.to = to;
        s.gradient.angle = angle;
        s.gradient.enabled = true;
        return *this;
    }
    Element& opacity(float v) { st().opacity = v; return *this; }

    // CSS background-clip:text: fills glyphs with the style gradient instead
    // of text_color. Accepts a ready Gradient (up to 4 stops, linear/radial)
    // so animated gradients from CSS clips drive text directly.
    Element& text_gradient(const Gradient& gradient) {
        st().text_gradient = true;
        st().gradient = gradient;
        return *this;
    }
    Element& text_gradient(Color from, Color to, float angle = 0.0f) {
        Gradient g;
        g.from = from; g.to = to; g.angle = angle; g.enabled = true;
        return text_gradient(g);
    }
    Element& disable_text_gradient() {
        st().text_gradient = false;
        return *this;
    }

    // Attaches a GPU custom paint source (shader surface, Canvas2D, Scene3D)
    // that paints this node's box. The renderer composes it with the node's
    // Style (opacity, transform, clip-path, radius, filters) and tracks local
    // damage from the source signature.
    Element& custom_paint(std::shared_ptr<const CustomPaintSource> source) {
        detail::frame().node(m_id).custom_paint = std::move(source);
        return *this;
    }

    // Backdrop effect (see components/effects). `blur` is the gaussian sigma.
    Element& effect(Effect value) { st().effect = value; return *this; }
    Element& blur(float sigma) {
        st().effect.kind = EffectKind::Blur;
        st().effect.blur = sigma;
        return *this;
    }
    Element& blur_mask(float top, float bottom) {
        st().effect.mask_top = top;
        st().effect.mask_bottom = bottom;
        return *this;
    }
    // Liquid glass over what is painted behind (see components/effects). Keep
    // the element's own background transparent so the glass shows; the mask
    // set by blur_mask applies to it too.
    Element& liquid_glass(const LiquidGlass& glass = {}) {
        st().effect.kind = EffectKind::LiquidGlass;
        st().effect.blur = glass.blur;
        st().effect.glass = glass;
        return *this;
    }
    // Chrome grain + dithering over this element's painted content: its own
    // background, text and children. Post-content (later siblings are not
    // affected), clipped to the node's rounded box. intensity 0..1, scale is
    // the noise cell in logical px, dither 0..1 adds ordered dithering, speed
    // animates the noise (cycles/s). See components/effects.
    Element& grain(const Grain& params = {}) {
        st().effect.kind = EffectKind::Grain;
        st().effect.grain = params;
        return *this;
    }
    Element& grain(float intensity, float scale = 1.0f, float dither = 0.0f,
                   float speed = 0.0f) {
        return grain(Grain{intensity, scale, dither, speed});
    }

    // Vibrancy/material: the backdrop is blurred and then graded (saturation,
    // brightness, contrast) and tinted. Same backdrop semantics as blur():
    // everything painted behind the element is filtered and blended back
    // before its own content. Keep the element background transparent or
    // translucent so the material shows.
    Element& vibrancy(float sigma, const Vibrancy& params = {}) {
        st().effect.kind = EffectKind::Vibrancy;
        st().effect.blur = sigma;
        st().effect.vibrancy = params;
        return *this;
    }

    // Animated gradient border + glow along this element's outline. Like
    // grain, it paints over the element's own content and respects its
    // rounded corners and clip; unlike grain it does not capture anything,
    // so it is cheap. Colors left transparent come from the theme.
    Element& border_beam(const BorderBeam& params = {}) {
        st().effect.kind = EffectKind::BorderBeam;
        st().effect.border_beam = params;
        return *this;
    }

    // Paints this subtree on its own layer above the base tree. Higher numbers
    // sit on top; 0 keeps the normal tree order.
    Element& index(int v) { st().index = v; return *this; }

    Element& rounded(float r) { st().radius = Radius4{r, r, r, r}; return *this; }
    Element& rounded_full() { return rounded(9999.0f); }
    Element& rounded_sm() { return rounded(Theme::current().radius_sm); }
    Element& rounded_md() { return rounded(Theme::current().radius_md); }
    Element& rounded_lg() { return rounded(Theme::current().radius_lg); }
    Element& rounded_xl() { return rounded(Theme::current().radius_xl); }
    Element& rounded_tl(float r) { st().radius.tl = r; return *this; }
    Element& rounded_tr(float r) { st().radius.tr = r; return *this; }
    Element& rounded_br(float r) { st().radius.br = r; return *this; }
    Element& rounded_bl(float r) { st().radius.bl = r; return *this; }

    Element& border(float width, Color c) {
        st().border_width = width;
        st().border_color = c;
        return *this;
    }
    Element& border_color(Color c) { st().border_color = c; return *this; }

    // Progressive border color + opacity/transparency. A linear RGBA ramp
    // across this element's own box; angle matches bg_gradient (0 left→right,
    // 90 top→bottom). Stops include alpha, so borders can fade in/out or
    // change hue progressively. The border width stays uniform.
    Element& border_gradient(Color from, Color to, float angle = 0.0f) {
        Style& s = st();
        s.border_gradient = BorderGradient{};
        s.border_gradient.enabled = true;
        s.border_gradient.angle = angle;
        s.border_gradient.stop_count = 2;
        s.border_gradient.stops[0] = {0.0f, from};
        s.border_gradient.stops[1] = {1.0f, to};
        return *this;
    }
    Element& border_gradient(Color from, Color mid, Color to, float angle = 0.0f) {
        Style& s = st();
        s.border_gradient = BorderGradient{};
        s.border_gradient.enabled = true;
        s.border_gradient.angle = angle;
        s.border_gradient.stop_count = 3;
        s.border_gradient.stops[0] = {0.0f, from};
        s.border_gradient.stops[1] = {0.5f, mid};
        s.border_gradient.stops[2] = {1.0f, to};
        return *this;
    }
    Element& border_gradient(std::initializer_list<BorderGradientStop> stops,
                             float angle = 0.0f) {
        Style& s = st();
        BorderGradient g;
        g.angle = angle;
        int n = 0;
        for (const BorderGradientStop& stop : stops) {
            if (n >= 4) break;
            g.stops[n++] = stop;
        }
        for (int i = 1; i < n; ++i) {
            BorderGradientStop key = g.stops[i];
            int j = i - 1;
            while (j >= 0 && g.stops[j].position > key.position) {
                g.stops[j + 1] = g.stops[j];
                --j;
            }
            g.stops[j + 1] = key;
        }
        if (n >= 2) {
            g.stops[0].position = 0.0f;
            g.stops[n - 1].position = 1.0f;
            for (int i = 1; i < n - 1; ++i) {
                g.stops[i].position = std::clamp(g.stops[i].position, 0.0f, 1.0f);
            }
            g.stop_count = n;
            g.enabled = true;
        }
        s.border_gradient = g;
        return *this;
    }
    Element& border_gradient(const BorderGradient& gradient) {
        st().border_gradient = gradient;
        return *this;
    }
    Element& clear_border_gradient() {
        st().border_gradient = BorderGradient{};
        return *this;
    }
    // ── shadows ────────────────────────────────────────────────────────────
    // The paint is derived from this node's own box and radii; the layer only
    // says how far, how soft and what color. A transparent color keeps the
    // theme's token, so no component owns a shadow hex.
    Element& shadow(const ShadowLayer& layer) {
        ShadowStack& stack = st().shadows;
        stack.layers[0] = layer;
        stack.count = 1;
        return *this;
    }
    // Layers stack far to near, up to kMaxShadowLayers. Extra ones are ignored.
    Element& shadow_add(const ShadowLayer& layer) {
        ShadowStack& stack = st().shadows;
        if (stack.count >= kMaxShadowLayers) return *this;
        stack.layers[stack.count++] = layer;
        return *this;
    }
    Element& shadow_stack(std::initializer_list<ShadowLayer> layers) {
        ShadowStack& stack = st().shadows;
        stack.count = 0;
        for (const ShadowLayer& layer : layers) {
            if (stack.count >= kMaxShadowLayers) break;
            stack.layers[stack.count++] = layer;
        }
        return *this;
    }
    Element& no_shadow() {
        st().shadows.count = 0;
        return *this;
    }
    // Compatibilidad: la firma anterior de una sola capa.
    Element& shadow(float blur, float dy, Color c) {
        return shadow(ShadowLayer{0.0f, dy, blur, 0.0f, c});
    }
    // Presets: los tamaños salen del tema, el color queda implícito para que
    // cambiar de tema repinte sin reconstruir.
    Element& shadow_sm() {
        const Theme& theme = Theme::current();
        return shadow(ShadowLayer{0.0f, theme.shadow_dy_sm, theme.shadow_blur_sm, 0.0f,
                                  colors::transparent});
    }
    Element& shadow_md() {
        const Theme& theme = Theme::current();
        return shadow(ShadowLayer{0.0f, theme.shadow_dy_md, theme.shadow_blur_md, 0.0f,
                                  colors::transparent});
    }
    Element& shadow_lg() {
        const Theme& theme = Theme::current();
        return shadow(ShadowLayer{0.0f, theme.shadow_dy_lg, theme.shadow_blur_lg, 0.0f,
                                  colors::transparent});
    }
    // Elevation on hover: copies the current paint so only the shadow changes.
    Element& shadow_hover(const ShadowLayer& layer) {
        Style hover = st();
        hover.shadows.layers[0] = layer;
        hover.shadows.count = 1;
        return hover_style(hover);
    }
    // Paint-only motion: the whole subtree shifts, this node's own paint also
    // scales about its center. Neither reflows nor moves a hit region.
    Element& anim_offset(float x, float y) {
        st().anim_offset_x = x;
        st().anim_offset_y = y;
        return *this;
    }
    Element& anim_scale(float s) { st().anim_scale = s; return *this; }
    // Paint-only action motion from the animation runtime. Stores the player
    // key on this node; the core samples it every frame (opacity / offset /
    // scale) without scheduling a rebuild. Applying the first sample here
    // keeps the node correct on the frame it is created.
    Element& motion(const AnimStep& step) {
        if (step.key().empty()) return *this;
        Node& n = detail::frame().node(m_id);
        n.motion_key = step.key();
        if (step.clip()) n.motion_clip = step.clip()->id;
        if (step.clip() && step.clip()->is_css() && step.clip()->css &&
            anim::css_animation_has_layout(*step.clip()->css)) {
            n.motion_layout_hint = true;
            detail::frame().note_layout_motion();
        }
        if (step.clip()) {
            const float op = step.clip()->direct
                                 ? step.clip()->sample("opacity", step.phase(), -1.0f)
                                 : step.clip()->sample("opacity", step.t(), -1.0f);
            if (op >= 0.0f) st().opacity = op;
        }
        return *this;
    }

    // Opt-in smooth hover: the core interpolates style -> hover_style with
    // this clip's curve instead of snapping. Without it hover stays instant.
    // FLIP / layout transition: the node opts into paint-only animation of
    // layout changes under a stable key. The host captures its old rect before
    // rebuild, lays out normally and animates the difference with translate +
    // scale without per-frame layout.
    Element& layout_transition(std::string key, double duration_ms = 300.0,
                               anim::TimingFunction timing = anim::TimingFunction::ease()) {
        Node& n = detail::frame().node(m_id);
        n.layout_transition_key = std::move(key);
        n.layout_transition_duration_ms = duration_ms;
        n.layout_transition_timing = std::move(timing);
        detail::frame().note_layout_transition();
        return *this;
    }
    // Lifecycle event callback (animationstart/iteration/end/cancel and
    // transitionrun/end/cancel) with timestamps from the host clock.
    Element& on_animation_event(std::function<void(const anim::CssEvent&)> fn) {
        detail::frame().node(m_id).animation_event_cb = std::move(fn);
        return *this;
    }

    Element& hover_transition(std::string clip_id) {
        detail::frame().node(m_id).hover_clip = std::move(clip_id);
        return *this;
    }

    // Opt-in CSS transitions (shorthand or longhand declarations, comma lists).
    // When the node also has a hover style, changing hover state blends the
    // affected properties with their own duration/timing/delay instead of the
    // instant snap. Default hover behaviour is unchanged when not called.
    Element& transition(std::string css) {
        Node& n = detail::frame().node(m_id);
        n.transition_css = std::move(css);
        if (n.transition_css.empty() || n.transition_css == "none") {
            n.transitions.reset();
            return *this;
        }
        std::string error;
        auto parsed = anim::parse_transition_css(n.transition_css, &error);
        if (!parsed) {
            BAMBOO_WARN("anim: invalid transition on node: %s", error.c_str());
            n.transitions.reset();
            return *this;
        }
        n.transitions = std::make_shared<const anim::TransitionList>(std::move(*parsed));
        return *this;
    }

    Element& clip() { st().clip = true; return *this; }

    // ── text style surface (generic: any node may render text) ─────────────────
    // Named scales and presets belong to the component that owns them.
    Element& text_size(float v) { st().font_size = v; return *this; }
    Element& text_color(Color c) { st().text_color = c; return *this; }
    Element& text_runs(std::vector<TextRun> runs) {
        detail::frame().node(m_id).runs = std::move(runs);
        return *this;
    }
    // Paints an analytic shape inscribed in this node's box: a rounded rect, a
    // line at any angle, a triangle/polygon or an ellipse, each with its own
    // stroke width. One SDF instance, same cost as a plain rect.
    Element& shape(const ShapePaint& paint) {
        detail::frame().node(m_id).shape_paint = paint;
        return *this;
    }

    // Lightweight colored rectangles in node-box-local logical px. Painted as
    // one batch through the normal paint walk (theme tokens, opacity, clips,
    // damage scissoring and retained translation all still apply), without
    // creating a child Element per rect.
    Element& paint_rects(std::vector<RectPaint> rects) {
        detail::frame().node(m_id).paint_rects = std::move(rects);
        return *this;
    }

    // Fills an arbitrary closed polygon (points in node-box-local logical
    // px) with bezier-rounded corners - the Monaco-style selection blob.
    Element& polygon_points(std::vector<std::pair<float, float>> points, Color fill,
                            float corner_radius = 0.0f) {
        ShapePaint paint;
        paint.kind = ShapeKind::Polygon;
        paint.fill = fill;
        paint.corner_radius = corner_radius;
        paint.points.reserve(points.size());
        for (const auto& pt : points) paint.points.push_back({pt.first, pt.second});
        detail::frame().node(m_id).shape_paint = paint;
        return *this;
    }

    // Attaches a monochrome SVG rendered inside this node's box.
    // Draws the icon stretched over the node box (ignore its natural aspect).
    Element& icon_stretch() { st().icon_stretch = true; return *this; }

    Element& icon_svg(std::string svg) {
        Node& n = detail::frame().node(m_id);
        n.icon_svg = std::move(svg);
        // Hash it once here: hashing it in the renderer cost two passes over
        // every icon's source on every frame.
        uint64_t a = 0xCBF29CE484222325ull, b = 0x27D4EB2F165667C5ull;
        for (const char c : n.icon_svg) {
            a ^= uint8_t(c);
            a *= 0x100000001B3ull;
            b ^= uint8_t(c);
            b *= 0x100000001B3ull;
        }
        n.icon_hash_a = a;
        n.icon_hash_b = b;
        return *this;
    }
    Element& image_path(std::string path) {
        detail::frame().node(m_id).image_path = std::move(path);
        return *this;
    }
    // Attaches a host-owned RGBA8 frame. The renderer uploads it into a
    // persistent texture keyed by image_key (or the node key) only when the
    // generation changes, so a 60 fps producer thread never re-creates
    // textures or pays a full upload for static frames.
    Element& image_rgba(std::shared_ptr<const std::vector<uint8_t>> rgba, int width,
                        int height, uint64_t generation) {
        Node& n = detail::frame().node(m_id);
        n.image_rgba = std::move(rgba);
        n.image_rgba_width = width;
        n.image_rgba_height = height;
        n.image_generation = generation;
        return *this;
    }
    Element& image_key(std::string key) {
        detail::frame().node(m_id).image_key = std::move(key);
        return *this;
    }
    Element& image_fit(ImageFit fit) {
        detail::frame().node(m_id).image_fit = fit;
        return *this;
    }
    Element& icon_tint(Color c) {
        Node& n = detail::frame().node(m_id);
        n.icon_tint = c;
        n.icon_tinted = true;
        return *this;
    }

    Element& editable(bool value = true) {
        detail::frame().node(m_id).editable = value;
        return *this;
    }
    // Editable fields that display externally owned state (not an uncontrolled
    // buffer) mirror their built text into the edit buffer while unfocused, so
    // external updates and invalid partial input reset cleanly without
    // changing the key (which would drop focus while typing).
    Element& edit_mirror_text(bool value = true) {
        detail::frame().node(m_id).edit_mirror_text = value;
        return *this;
    }
    Element& multiline(bool value = true) {
        detail::frame().node(m_id).multiline = value;
        return *this;
    }
    Element& selection_bezier(bool value = true) {
        detail::frame().node(m_id).selection_bezier = value;
        return *this;
    }
    Element& text_placeholder(bool value = true) {
        detail::frame().node(m_id).text_placeholder = value;
        return *this;
    }

    // ── IME (Input Method Editor) integration ───────────────────────────────
    // Per-field opt-out: components default to true so the host service can
    // route composition/commit here. Setting false leaves normal typing intact.
    Element& ime_enabled(bool value = true) {
        detail::frame().node(m_id).ime_enabled = value;
        return *this;
    }
    // Inline preedit overlay consumed by the text renderer (editable nodes and
    // tests). `cursor` is a UTF-8 byte offset inside `text`.
    Element& ime_preedit(std::string_view text, uint32_t cursor = 0,
                         bool underline = true) {
        Node& n = detail::frame().node(m_id);
        NodeImeState& ims = ensure_node_ime(n);
        ims.preedit_text = std::string(text);
        ims.preedit_cursor = std::min(cursor, uint32_t(ims.preedit_text.size()));
        ims.preedit_visible = !ims.preedit_text.empty();
        ims.preedit_underline = underline;
        if (!ims.preedit_visible) {
            ims.preedit_text.clear();
            ims.preedit_cursor = 0;
        }
        return *this;
    }
    Element& clear_ime_preedit() {
        Node& n = detail::frame().node(m_id);
        if (!n.ime_state) return *this;
        NodeImeState& ims = *n.ime_state;
        ims.preedit_text.clear();
        ims.preedit_cursor = 0;
        ims.preedit_has_selection = false;
        ims.preedit_selection_start = 0;
        ims.preedit_selection_end = 0;
        ims.preedit_visible = false;
        ims.preedit_underline = false;
        return *this;
    }
    // Surface IME hooks (focusable components own their buffer/selection).
    Element& on_ime_commit(std::function<void(std::string_view)> fn) {
        ensure_node_ime(detail::frame().node(m_id)).on_commit = std::move(fn);
        return *this;
    }
    Element& on_ime_delete_surrounding(std::function<bool(int, int)> fn) {
        ensure_node_ime(detail::frame().node(m_id)).on_delete_surrounding =
            std::move(fn);
        return *this;
    }
    Element& on_ime_reset(std::function<void()> fn) {
        ensure_node_ime(detail::frame().node(m_id)).on_reset = std::move(fn);
        return *this;
    }
    Element& on_ime_cursor_rect(std::function<bool(float&, float&, float&, float&)> fn) {
        ensure_node_ime(detail::frame().node(m_id)).on_cursor_rect = std::move(fn);
        return *this;
    }
    Element& on_ime_surrounding_text(
        std::function<bool(std::string&, uint32_t&, uint32_t&)> fn) {
        ensure_node_ime(detail::frame().node(m_id)).on_surrounding_text =
            std::move(fn);
        return *this;
    }

    // User-resizable boxes. The grip is normally an absolute child placed in a
    // corner; dragging it updates the nearest resizable parent.
    Element& resizable(bool value = true) {
        detail::frame().node(m_id).resizable = value;
        return *this;
    }
    Element& resize_grip(bool value = true) {
        detail::frame().node(m_id).resize_grip = value;
        return *this;
    }
    Element& resize_key(std::string_view key) {
        detail::frame().node(m_id).resize_key.assign(key);
        return *this;
    }
    Element& resize_limits(float min_w_, float min_h_) {
        Node& n = detail::frame().node(m_id);
        n.resize_min_w = min_w_;
        n.resize_min_h = min_h_;
        return *this;
    }

    // Split bar between two flow siblings. The bar keeps its own thickness and
    // the host gives the two adjacent siblings the remaining main-axis space.
    Element& splitter(FlexDirection axis) {
        Node& n = detail::frame().node(m_id);
        n.splitter = true;
        n.split_axis = axis;
        return *this;
    }
    Element& split_ratio(float v) {
        detail::frame().node(m_id).split_ratio = v;
        return *this;
    }
    Element& split_limits(float min_a, float min_b) {
        Node& n = detail::frame().node(m_id);
        n.split_min_a = min_a;
        n.split_min_b = min_b;
        return *this;
    }
    Element& split_radius(float r) {
        detail::frame().node(m_id).split_radius = r;
        return *this;
    }
    Element& split_style_panels(bool v) {
        detail::frame().node(m_id).split_style_panels = v;
        return *this;
    }
    Element& split_key(std::string_view key) {
        detail::frame().node(m_id).split_key.assign(key);
        return *this;
    }
    Element& font_weight(FontWeight w_) {
        Style& s = st();
        s.font_weight = w_;
        s.font_weight_num = 0.0f;
        return *this;
    }
    // Precise numeric weight (CSS 1..1000: 425, 500, 550, 600...). Keeps
    // font_weight rounded for code that reads the enum field.
    Element& font_weight_num(float w_) {
        if (!(w_ > 0.0f)) w_ = 400.0f;
        if (w_ < 1.0f) w_ = 1.0f;
        else if (w_ > 1000.0f) w_ = 1000.0f;
        Style& s = st();
        s.font_weight_num = w_;
        s.font_weight = font_weight_from(w_);
        return *this;
    }
    // Numeric overload: .font_weight(425) / .font_weight(550.5f).
    Element& font_weight(float w_) { return font_weight_num(w_); }
    Element& font_family(std::string_view name) { st().font_family = std::string(name); return *this; }
    Element& letter_spacing(float v) { st().letter_spacing = v; return *this; }
    Element& leading(float v) { st().line_height = v; return *this; }
    // Fixed character grid: every cluster occupies 1 or 2 columns of this
    // width and glyphs snap to column * width. 0 = normal paragraph text.
    // The terminal builds one row per text node with this set.
    Element& cell_grid(float width) { st().cell_width = width; return *this; }
    // Discord's squircle: the rect SDF's corners take a power-norm of this
    // exponent instead of a circle (4 is Discord's). Needs rounded(half size).
    Element& superellipse(float power) { st().superellipse = power; return *this; }
    Element& text_align(TextAlign a) { st().text_align = a; return *this; }
    Element& text_wrap(TextWrap w_) { st().text_wrap = w_; return *this; }
        Element& line_clamp(int lines) {
        st().line_clamp = lines;
        return *this;
    }

    // Text selection is on by default; chrome labels turn it off so a click
    // there never starts a selection or shows the I-beam.
    Element& text_selectable(bool value = true) {
        detail::frame().node(m_id).text_selectable = value;
        return *this;
    }

    // Pointer cursor over this subtree. `cursor(shape)` forces one shape (the
    // nearest ancestor that forces one wins); Cursor::Auto gives the choice
    // back to the host. `disable_cursor` removes shapes the host would pick
    // here: a disabled shape falls back to the arrow, and with the arrow
    // disabled too the pointer is hidden. Disabled shapes add up down the
    // tree; a forced shape is still subject to them.
    Element& cursor(Cursor shape) {
        detail::frame().node(m_id).cursor = shape;
        return *this;
    }
    Element& disable_cursor(Cursor shape) {
        detail::frame().node(m_id).cursor_disabled.add(shape);
        return *this;
    }
    Element& disable_cursors(CursorSet shapes) {
        Node& n = detail::frame().node(m_id);
        n.cursor_disabled = n.cursor_disabled | shapes;
        return *this;
    }
    Element& disable_all_cursors() { return disable_cursors(CursorSet::all()); }

    // Pointer events opt-out: the node still lays out and paints, but hit
    // testing skips it. Its children keep their own behaviour, so a container
    // can be transparent to the pointer while its cards stay interactive.
    Element& ignore_pointer(bool value = true) {
        detail::frame().node(m_id).pointer_events_none = value;
        return *this;
    }
    // Drag-source opt-out for this node and its subtree. A press that lands
    // here never starts an ancestor's drag_item/drag surface, which is how a
    // button or selector placed inside the draggable titlebar keeps its own
    // click and text/pointer gestures.
    Element& ignore_drag(bool value = true) {
        detail::frame().node(m_id).ignore_drag = value;
        return *this;
    }
    // Texto en una sola linea: lo que no entra se corta con "..." en vez de
    // bajar a la linea siguiente. Es el modo que quieren las filas, los titulos
    // y cualquier texto que no puede cambiar de alto.
    Element& ellipsis() {
        st().text_wrap = TextWrap::Ellipsis;
        st().line_clamp = 1;
        return *this;
    }
    Element& translate_pct(float x, float y) {
        st().translate_pct_x = x;
        st().translate_pct_y = y;
        return *this;
    }
    Element& text_offset(float x, float y) {
        st().text_offset_x = x;
        st().text_offset_y = y;
        return *this;
    }

    // Alternate paint used while the node is hovered. Copy the current style
    // first so unrelated fields keep their base values.
    Element& hover_style(const Style& s) {
        Node& n = detail::frame().node(m_id);
        n.has_hover_style = true;
        if (n.hover_style) *n.hover_style = s;
        else n.hover_style = std::make_unique<Style>(s);
        return *this;
    }

    // ── composition ────────────────────────────────────────────────────────
    Element& child(Element&& c) {
        if (c.m_id != kInvalidNode) detail::frame().append(m_id, c.m_id);
        return *this;
    }
    Element& child(const Element& c) {
        if (c.m_id != kInvalidNode) detail::frame().append(m_id, c.m_id);
        return *this;
    }

    template <class F>
    Element& when(bool condition, F&& fn) {
        if (condition) fn(*this);
        return *this;
    }

    Element& on_click(std::function<void()> fn) {
        detail::frame().node(m_id).on_click = std::move(fn);
        return *this;
    }
    // Intercepts clicks on inline links (TextRun::link) anywhere in this
    // subtree. The nearest ancestor with a handler sees the href first;
    // returning true handles it, false passes it up and finally to the
    // system URL opener.
    Element& on_link(std::function<bool(std::string_view href)> fn) {
        detail::frame().node(m_id).on_link = std::move(fn);
        return *this;
    }
    // Raw wheel handler for this subtree. Returning true consumes the event;
    // false lets the nearest scroll container handle it. Receives dx, dy.
    Element& on_wheel(std::function<bool(float, float)> fn) {
        detail::frame().node(m_id).on_wheel = std::move(fn);
        return *this;
    }
    // Final box after layout. Called once per laid-out frame; do not rebuild
    // here, only store the size / request a repaint for the next frame.
    Element& on_layout(std::function<void(Rect)> fn) {
        detail::frame().node(m_id).on_layout = std::move(fn);
        return *this;
    }
    // Scroll offset changed in place (smooth wheel glide / thumb drag).
    // Receives y, x, max_y, max_x. Used by followers like the editor minimap
    // to move existing nodes without rebuilding the tree every scroll frame.
    // The handler must not rebuild the frame; it runs without a copy.
    Element& on_scroll(std::function<void(float, float, float, float)> fn) {
        detail::frame().node(m_id).on_scroll = std::move(fn);
        return *this;
    }

    // Pointer position inside this element when the right button goes down.
    Element& on_right_click(std::function<void(float, float)> fn) {
        detail::frame().node(m_id).on_right_click = std::move(fn);
        return *this;
    }

    // Runs when a pointer press lands outside this element's subtree. Overlays
    // use it to close themselves when you click anywhere else.
    Element& on_click_outside(std::function<void()> fn) {
        detail::frame().node(m_id).on_click_outside = std::move(fn);
        return *this;
    }

    Element& on_drag(std::function<void(float)> fn) {
        Node& n = detail::frame().node(m_id);
        n.on_drag = std::move(fn);
        n.draggable = bool(n.on_drag);
        return *this;
    }
    // Drag lifecycle paired with on_drag: begin when a press starts the
    // gesture, end when it is released (or recovered after focus loss). Both
    // receive the same normalized local coordinate as on_drag.
    Element& on_drag_begin(std::function<void(float)> fn) {
        Node& n = detail::frame().node(m_id);
        if (!n.drag_hooks) n.drag_hooks = std::make_unique<NodeDragHooks>();
        n.drag_hooks->on_drag_begin = std::move(fn);
        return *this;
    }
    Element& on_drag_end(std::function<void(float)> fn) {
        Node& n = detail::frame().node(m_id);
        if (!n.drag_hooks) n.drag_hooks = std::make_unique<NodeDragHooks>();
        n.drag_hooks->on_drag_end = std::move(fn);
        return *this;
    }
    // Double-click on this node or a descendant. The host detects the
    // double-click window; input::dispatch_double_click invokes it directly in
    // tests/headless tools.
    Element& on_double_click(std::function<void()> fn) {
        Node& n = detail::frame().node(m_id);
        if (!n.drag_hooks) n.drag_hooks = std::make_unique<NodeDragHooks>();
        n.drag_hooks->on_double_click = std::move(fn);
        return *this;
    }
    Element& drag_vertical(bool value = true) {
        detail::frame().node(m_id).drag_vertical = value;
        return *this;
    }
    // Drag surface that needs both axes: local normalized (x, y) with the
    // origin at the top-left. The press itself arrives here too, so a 2D pad
    // can jump straight to the point that was clicked.
    Element& on_drag_xy(std::function<void(float, float)> fn) {
        Node& n = detail::frame().node(m_id);
        n.on_drag_xy = std::move(fn);
        n.draggable = bool(n.on_drag_xy);
        return *this;
    }
    // ── drag & drop ────────────────────────────────────────────────────────
    // Any node can be picked up: a button, a card, a whole container. `key` is
    // the payload identity a drop target receives; `group` (optional) ties
    // several items together, and grabbing one of them moves them all. A node
    // can be a source and a target at the same time, so A can be dropped on B
    // and B on A.
    Element& drag_item(std::string key, std::string group = {}) {
        Node& n = detail::frame().node(m_id);
        n.drag_item = true;
        n.drag_key = std::move(key);
        n.drag_group = std::move(group);
        return *this;
    }

    // Axis the picked-up node travels along: `Free` follows the pointer in
    // both axes, the other two keep the grabbed point under the cursor while
    // sliding along one axis, clamped to the nearest `drag_bounds` ancestor.
    Element& drag_axis(DragAxis axis) {
        detail::frame().node(m_id).drag_axis = axis;
        return *this;
    }

    // Marks this node as the box a one-axis drag is clamped to: the pill
    // stops at its edges instead of leaving the strip lane.
    Element& drag_bounds(bool value = true) {
        detail::frame().node(m_id).drag_bounds = value;
        return *this;
    }

    // Accepts items dropped on this node. `accepts` is "*" (or empty) for any
    // payload, or a comma separated list of item keys and group names.
    Element& drop_target(std::string accepts = "*",
                         std::function<void(const DropEvent&)> on_drop = {}) {
        Node& n = detail::frame().node(m_id);
        n.drop_target = true;
        n.drop_accept = std::move(accepts);
        n.on_drop = std::move(on_drop);
        return *this;
    }

    // Handler only: keeps whatever `drop_target` already configured.
    Element& on_drop(std::function<void(const DropEvent&)> fn) {
        detail::frame().node(m_id).on_drop = std::move(fn);
        return *this;
    }

    Element& on_drag_start(std::function<void()> fn) {
        detail::frame().node(m_id).on_drag_start = std::move(fn);
        return *this;
    }

    // Reports the full UTF-8 buffer when an editable node changes. The host
    // invokes it before the next build, so it is safe to update app state here.
    Element& on_text_change(std::function<void(const std::string&)> fn) {
        detail::frame().node(m_id).on_text_change = std::move(fn);
        return *this;
    }

    // Enter while this node (or a descendant, e.g. a text field's editor) is
    // focused. Returning true from a handler is not needed: it consumes Enter
    // instead of inserting a newline.
    Element& on_enter(std::function<void()> fn) {
        detail::frame().node(m_id).on_enter = std::move(fn);
        return *this;
    }
    // Escape pressed while this node (or a descendant) has keyboard focus.
    Element& on_escape(std::function<void()> fn) {
        detail::frame().node(m_id).on_escape = std::move(fn);
        return *this;
    }

    // Marks this node as a focusable surface for components that behave like
    // full apps (own buffer, own selection, own keyboard model). A press on
    // the node or a descendant focuses it (by key()); key/char events are
    // offered to on_key/on_char first, and only unconsumed events reach the
    // host's text-edit fields. The node needs a key() to survive rebuilds.
    Element& focusable(bool value = true) {
        detail::frame().node(m_id).focusable = value;
        return *this;
    }
    // Key event for a focused surface: GLFW key/action/mods. Return true to
    // consume (the host's editing fields and window shortcuts are skipped).
    Element& on_key(std::function<bool(int key, int action, int mods)> fn) {
        detail::frame().node(m_id).on_key = std::move(fn);
        return *this;
    }
    // Character event (committed text) for a focused surface. Return true to
    // consume.
    Element& on_char(std::function<bool(unsigned int codepoint)> fn) {
        detail::frame().node(m_id).on_char = std::move(fn);
        return *this;
    }
    // Pointer press on this surface (local px). Implies a capture: move/up
    // keep coming here until release, and the release click is consumed.
    Element& on_pointer_down(std::function<void(float, float)> fn) {
        detail::frame().node(m_id).on_pointer_down = std::move(fn);
        return *this;
    }
    Element& on_pointer_move(std::function<void(float, float)> fn) {
        detail::frame().node(m_id).on_pointer_move = std::move(fn);
        return *this;
    }
    Element& on_pointer_up(std::function<void(float, float)> fn) {
        detail::frame().node(m_id).on_pointer_up = std::move(fn);
        return *this;
    }
    // Raw secondary pointer buttons (right, middle, extra) hit-testing this
    // node or a descendant. GLFW button/action/mod values; local px. Return
    // true to consume before core context-menu/autoscroll handling.
    Element& on_pointer_button(
        std::function<bool(int button, int action, int mods, float x, float y)> fn) {
        detail::frame().node(m_id).on_pointer_button = std::move(fn);
        return *this;
    }

    // Scroll behavior. Base and containers enable this from their own props;
    // any layout node can opt in when it needs a clipped scrolling viewport.
    Element& scroll_enabled(bool value = true) {
        st().scroll.enabled = value;
        return *this;
    }
    Element& scroll_options(const ScrollOptions& options) {
        st().scroll = options;
        return *this;
    }
    // Scrollbar customization: width/geometry, radius, transparency, solid
    // colors, linear gradients and liquid glass, all per-viewport.
    Element& scrollbar_width(float width, float hover_width = -1.0f) {
        ScrollOptions& sc = st().scroll;
        sc.width = width;
        if (hover_width >= 0.0f) sc.hover_width = hover_width;
        return *this;
    }
    Element& scrollbar_radius(float radius) {
        st().scroll.radius = radius;
        return *this;
    }
    Element& scrollbar_inset(float inset) {
        st().scroll.inset = inset;
        return *this;
    }
    Element& scrollbar_min_thumb(float min_thumb) {
        st().scroll.min_thumb = min_thumb;
        return *this;
    }
    Element& scrollbar_style(const ScrollbarStyle& thumb,
                             const ScrollbarStyle& track = {}) {
        st().scroll.thumb = thumb;
        st().scroll.track = track;
        return *this;
    }
    Element& scrollbar_color(Color color, Color hover = colors::transparent) {
        ScrollOptions& sc = st().scroll;
        sc.thumb.color = color;
        sc.thumb_color = color;
        if (hover.visible()) sc.thumb.hover_color = hover;
        return *this;
    }
    Element& scrollbar_hover_color(Color color) {
        st().scroll.thumb.hover_color = color;
        return *this;
    }
    Element& scrollbar_opacity(float opacity, float hover_opacity = -1.0f) {
        ScrollOptions& sc = st().scroll;
        sc.thumb.opacity = opacity;
        sc.track.opacity = opacity;
        if (hover_opacity >= 0.0f) sc.thumb.hover_opacity = hover_opacity;
        return *this;
    }
    Element& scrollbar_gradient(Color from, Color to, float angle = 0.0f) {
        ScrollbarStyle& style = st().scroll.thumb;
        style.gradient = Gradient{from, to, angle, true};
        return *this;
    }
    Element& scrollbar_hover_gradient(Color from, Color to, float angle = 0.0f) {
        st().scroll.thumb.hover_gradient = Gradient{from, to, angle, true};
        return *this;
    }
    Element& scrollbar_liquid_glass(const LiquidGlass& glass = {}) {
        ScrollbarStyle& style = st().scroll.thumb;
        style.liquid_glass = true;
        style.glass = glass;
        return *this;
    }
    Element& scrollbar_track_color(Color color) {
        ScrollOptions& sc = st().scroll;
        sc.track.color = color;
        sc.track_color = color;
        return *this;
    }
    Element& scrollbar_track_gradient(Color from, Color to, float angle = 0.0f) {
        st().scroll.track.gradient = Gradient{from, to, angle, true};
        return *this;
    }
    Element& scrollbar_track_liquid_glass(const LiquidGlass& glass = {}) {
        ScrollbarStyle& style = st().scroll.track;
        style.liquid_glass = true;
        style.glass = glass;
        return *this;
    }
    Element& scroll_reveal(ScrollbarReveal reveal) {
        st().scroll.reveal = reveal;
        return *this;
    }
    Element& scroll_reveal_on_hover(bool value = true) {
        st().scroll.reveal = value ? ScrollbarReveal::OnContainerHover
                                    : ScrollbarReveal::Visible;
        return *this;
    }
    Element& scroll_key(std::string_view key) {
        detail::frame().node(m_id).scroll_key.assign(key);
        return *this;
    }
    Element& virtualized(bool value = true) {
        detail::frame().node(m_id).virtualized = value;
        return *this;
    }
    Element& virtual_row_height(float value) {
        detail::frame().node(m_id).virtual_row_height = value;
        return *this;
    }
    Element& virtual_overscan_rows(float value) {
        detail::frame().node(m_id).virtual_overscan_rows = value;
        return *this;
    }

    // Per-node shortcut policy. The host still consults the global
    // bamboo::shortcuts policy, so either layer can disable a binding.
    Element& shortcut_enabled(Shortcut shortcut, bool value = true) {
        Node& n = detail::frame().node(m_id);
        if (value) {
            n.disabled_shortcuts &= ~shortcut_mask(shortcut);
        } else {
            n.disabled_shortcuts |= shortcut_mask(shortcut);
        }
        return *this;
    }
    Element& disable_shortcut(Shortcut shortcut) {
        return shortcut_enabled(shortcut, false);
    }
    Element& shortcuts_enabled(bool value) {
        Node& n = detail::frame().node(m_id);
        n.disabled_shortcuts = value ? 0 : (shortcut_mask(Shortcut::SelectAll) |
                                            shortcut_mask(Shortcut::Copy) |
                                            shortcut_mask(Shortcut::Cut) |
                                            shortcut_mask(Shortcut::Paste));
        return *this;
    }

    // Pointer moved over this node (window-space converted to local x/y).
    // Fires for every motion while the node is in the hover chain.
    Element& on_hover_move(std::function<void(float, float)> fn) {
        detail::frame().node(m_id).on_hover_move = std::move(fn);
        return *this;
    }
    Element& on_hover_enter(std::function<void()> fn) {
        detail::frame().node(m_id).on_hover_enter = std::move(fn);
        return *this;
    }

    Element& on_hover_leave(std::function<void()> fn) {
        detail::frame().node(m_id).on_hover_leave = std::move(fn);
        return *this;
    }

    Element& key(std::string_view k) {
        detail::frame().node(m_id).key.assign(k);
        return *this;
    }

    // Marks this node's subtree dirty for layout::relayout_dirty(). The dirty
    // node must sit inside a box with definite width and height (itself or an
    // ancestor); otherwise relayout_dirty() returns false and full layout is
    // required. Cleared after relayout or a complete layout::compute().
    Element& layout_dirty(bool dirty = true) {
        detail::frame().node(m_id).layout_dirty = dirty;
        return *this;
    }

    // ── retained bindings (live values) — RECOMMENDED DEFAULT ─────────────
    // Declarative hot values evaluated in place on the retained tree without
    // rebuilding or re-laying out. Bindings are re-created by every build and
    // take effect immediately; when a dependency changes (a Signal write or a
    // State key write that the view did not read during build) the engine
    // applies the callback, diffs the node and repaints only the damage.
    //
    // Normal apps use these for labels, counters, progress bars and animated
    // values; the automatic engine chooses paint-only, retained geometry,
    // incremental layout or full layout as needed. The manual
    // set_paint_update/request_paint/find/text_value/set_bounds path below is
    // an advanced escape hatch for profiled hot paths with static layout.
    //
    // bind_style mutates a copy of the node Style; layout-affecting fields
    // (width/height/font/gap/...) automatically trigger a layout pass instead
    // of a paint-only update. bind_text updates text: if the shaped metrics
    // (height/line count, or intrinsic width for an auto-width box) change it
    // falls back to layout, otherwise it is paint-only. bind_bounds is an
    // explicit retained-geometry override (progress fills, bars, pills inside a
    // fixed container): the callback receives the current node box and the
    // parent box and must keep the result inside the parent when it wants a
    // paint-only update. The classic Ui::set_paint_update/request_paint pair
    // stays available only as an advanced/legacy escape hatch for static-
    // layout hot paths (see BAMBOO_PAINT_AUDIT).
    Element& bind_style(std::function<void(Style&)> fn,
                        std::initializer_list<const SignalBase*> signals = {},
                        std::initializer_list<std::string_view> state_keys = {}) {
        BindingSpec spec;
        spec.kind = BindingKind::Style;
        spec.apply_style = std::move(fn);
        assign_binding_deps(spec, signals, state_keys);
        detail::frame().add_binding(m_id, std::move(spec));
        return *this;
    }
    Element& bind_bg(std::function<Color()> fn,
                     std::initializer_list<const SignalBase*> signals = {},
                     std::initializer_list<std::string_view> state_keys = {}) {
        return bind_style([fn = std::move(fn)](Style& s) { s.bg = fn(); }, signals,
                          state_keys);
    }
    Element& bind_opacity(std::function<float()> fn,
                          std::initializer_list<const SignalBase*> signals = {},
                          std::initializer_list<std::string_view> state_keys = {}) {
        return bind_style([fn = std::move(fn)](Style& s) { s.opacity = fn(); }, signals,
                          state_keys);
    }
    Element& bind_text_color(std::function<Color()> fn,
                             std::initializer_list<const SignalBase*> signals = {},
                             std::initializer_list<std::string_view> state_keys = {}) {
        return bind_style([fn = std::move(fn)](Style& s) { s.text_color = fn(); }, signals,
                          state_keys);
    }
    Element& bind_border_color(std::function<Color()> fn,
                               std::initializer_list<const SignalBase*> signals = {},
                               std::initializer_list<std::string_view> state_keys = {}) {
        return bind_style([fn = std::move(fn)](Style& s) { s.border_color = fn(); }, signals,
                          state_keys);
    }
    Element& bind_text(std::function<std::string()> fn,
                       std::initializer_list<const SignalBase*> signals = {},
                       std::initializer_list<std::string_view> state_keys = {}) {
        BindingSpec spec;
        spec.kind = BindingKind::Text;
        spec.eval_text = std::move(fn);
        assign_binding_deps(spec, signals, state_keys);
        detail::frame().add_binding(m_id, std::move(spec));
        return *this;
    }
    Element& bind_bounds(
        std::function<Rect(const Rect& current, const Rect& parent)> fn,
        std::initializer_list<const SignalBase*> signals = {},
        std::initializer_list<std::string_view> state_keys = {}) {
        BindingSpec spec;
        spec.kind = BindingKind::Bounds;
        spec.eval_bounds = std::move(fn);
        assign_binding_deps(spec, signals, state_keys);
        detail::frame().add_binding(m_id, std::move(spec));
        return *this;
    }

    // ADVANCED/LEGACY paint-only helpers (pair with Ui::set_paint_update and
    // Ui::find): only for hot paths with static layout; prefer bind_text() /
    // bind_bounds(). Replace the text of a plain label or override a node's
    // painted box in place inside a fixed box. Layout and hit testing are not
    // updated; use request_repaint()/bindings when structure, sizes, text
    // metrics or children must change. The renderer re-measures changed text
    // on paint. BAMBOO_PAINT_AUDIT=1 warns on layout-affecting or unfixed-box
    // mutations.
    Element& text_value(std::string_view value) {
        detail::frame().node(m_id).text.assign(value);
        return *this;
    }
    Element& set_bounds(Rect r) {
        detail::frame().node(m_id).rect = r;
        return *this;
    }

    [[nodiscard]] Style& style() { return st(); }
    [[nodiscard]] const Style& style() const { return detail::frame().node(m_id).style; }

private:
    static void assign_binding_deps(
        BindingSpec& spec, std::initializer_list<const SignalBase*> signals,
        std::initializer_list<std::string_view> state_keys) {
        spec.signals.assign(signals.begin(), signals.end());
        for (std::string_view key : state_keys) spec.state_keys.emplace_back(key);
    }
    Style& st() { return detail::frame().node(m_id).style; }

    NodeId m_id = kInvalidNode;
};

// ── Primitives ──────────────────────────────────────────────────────────────
inline Element div() { return Element(detail::frame().create(NodeKind::Container)); }
inline Element row() { return div().flex(); }
inline Element col() { return div().flex_col(); }
inline Element text(std::string_view value) {
    return Element(detail::frame().create(NodeKind::Text, value));
}
inline Element spacer() { return div().grow(); }

// Width of a single-line plain label with the default font, matching the
// layout used by text(...) nodes. Useful inside bind_bounds() callbacks (or
// the advanced manual paint-only escape hatch) that resize a pill/card around
// changing text without a full rebuild.
float measure_text_width(std::string_view text, float size,
                         FontWeight weight = FontWeight::Regular);

} // namespace bamboo
