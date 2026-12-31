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

#include "retained.hpp"

#include "../text/text_internal.hpp"
#include <bamboo/ui/theme.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <unordered_set>

namespace bamboo::retained {
namespace {

using Entry = RetainedScene::Entry;

struct Hasher {
    uint64_t h = 1469598103934665603ull;
    void mix(uint64_t v) {
        h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    }
    template <class T>
    void scalar(const T& v) {
        static_assert(sizeof(T) <= 8, "scalar too large");
        uint64_t bits = 0;
        std::memcpy(&bits, &v, sizeof(T));
        mix(bits);
    }
    void f(float v) {
        uint32_t bits = 0;
        std::memcpy(&bits, &v, 4);
        mix(bits);
    }
    void u8(uint8_t v) { mix(v); }
    void boolean(bool v) { mix(v ? 1u : 0u); }
    void str(std::string_view s) {
        mix(s.size());
        const unsigned char* p = reinterpret_cast<const unsigned char*>(s.data());
        size_t n = s.size();
        while (n >= 8) {
            uint64_t w = 0;
            std::memcpy(&w, p, 8);
            mix(w);
            p += 8;
            n -= 8;
        }
        uint64_t tail = 0;
        for (size_t i = 0; i < n; ++i) tail |= uint64_t(p[i]) << (i * 8);
        mix(tail ^ (uint64_t(n) << 56));
    }
    void color(Color c) {
        mix(uint64_t(c.r) | (uint64_t(c.g) << 8) | (uint64_t(c.b) << 16) |
            (uint64_t(c.a) << 24));
    }
    void len(const Length& l) {
        f(l.value);
        u8(uint8_t(l.unit));
    }
    void edges(const Edges& e) {
        f(e.top); f(e.right); f(e.bottom); f(e.left);
    }
    void radius(const Radius4& r) {
        f(r.tl); f(r.tr); f(r.br); f(r.bl);
    }
    void gradient(const Gradient& g) {
        color(g.from); color(g.to); f(g.angle); boolean(g.enabled);
        u8(uint8_t(g.kind));
        scalar(g.stop_count);
        for (int i = 0; i < kMaxGradientStops; ++i) {
            color(g.stops[i].color);
            f(g.stops[i].position);
            boolean(g.stops[i].has_position);
        }
        f(g.radial_cx); f(g.radial_cy); f(g.radial_rx); f(g.radial_ry);
        boolean(g.radial_percent);
    }
    void filter_list(const FilterList& l) {
        scalar(l.count);
        for (int i = 0; i < l.count && i < kMaxFilterOps; ++i) {
            const FilterOp& op = l.ops[i];
            u8(uint8_t(op.kind));
            f(op.amount); f(op.dx); f(op.dy); f(op.blur); color(op.color);
        }
    }
    void clip_path(const ClipPath& p) {
        auto len = [&](const ClipLength& l) { f(l.value); boolean(l.percent); };
        u8(uint8_t(p.kind));
        for (int i = 0; i < 4; ++i) len(p.inset[i]);
        len(p.cx); len(p.cy); len(p.rx); len(p.ry);
        scalar(p.point_count);
        for (int i = 0; i < p.point_count && i < kMaxClipPolygonPoints; ++i) {
            len(p.points[i].x); len(p.points[i].y);
        }
    }
    void border_gradient(const BorderGradient& g) {
        boolean(g.enabled);
        f(g.angle);
        scalar(g.stop_count);
        for (int i = 0; i < 4; ++i) {
            f(g.stops[i].position);
            color(g.stops[i].color);
        }
    }
    void shadows(const ShadowStack& s) {
        scalar(s.count);
        const int n = std::clamp(s.count, 0, kMaxShadowLayers);
        for (int i = 0; i < n; ++i) {
            const ShadowLayer& l = s.layers[i];
            f(l.dx); f(l.dy); f(l.blur); f(l.spread);
            color(l.color);
            f(l.spread_x); f(l.spread_y); f(l.intensity); f(l.opacity);
        }
    }
    void glass(const LiquidGlass& g) {
        f(g.refraction); f(g.magnify); f(g.dispersion); f(g.bend_curve);
        f(g.bevel); f(g.blur); f(g.tint); color(g.tint_color);
        f(g.saturation); f(g.rim); f(g.fresnel); f(g.light);
        f(g.light_angle); boolean(g.cursor_light); f(g.mirror);
        f(g.shadow); f(g.opacity);
    }
    void effect(const Effect& e) {
        u8(uint8_t(e.kind));
        f(e.blur); f(e.mask_top); f(e.mask_bottom);
        glass(e.glass);
        f(e.grain.intensity); f(e.grain.scale); f(e.grain.dither);
        f(e.grain.speed);
        const BorderBeam& b = e.border_beam;
        f(b.width); f(b.glow); f(b.glow_strength); f(b.speed); f(b.angle);
        f(b.softness); f(b.beam); color(b.from); color(b.to);
        const Vibrancy& v = e.vibrancy;
        f(v.saturation); f(v.brightness); f(v.contrast);
        color(v.tint); f(v.tint_opacity);
    }
    void scrollbar_style(const ScrollbarStyle& s, bool hover) {
        color(s.color);
        gradient(s.gradient);
        f(s.opacity);
        boolean(s.liquid_glass);
        glass(s.glass);
        if (hover) {
            color(s.hover_color);
            gradient(s.hover_gradient);
            f(s.hover_opacity);
            boolean(s.hover_liquid_glass);
            glass(s.hover_glass);
        }
    }
};

void hash_style_layout(Hasher& h, const Style& s) {
    // sizing
    h.len(s.width); h.len(s.height);
    h.len(s.min_w); h.len(s.min_h); h.len(s.max_w); h.len(s.max_h);
    h.len(s.flex_basis);
    h.f(s.aspect_ratio);
    h.f(s.grow); h.f(s.shrink);
    // spacing
    h.edges(s.padding); h.edges(s.margin);
    // flex / flow
    h.u8(uint8_t(s.direction)); h.u8(uint8_t(s.wrap));
    h.u8(uint8_t(s.align_items)); h.u8(uint8_t(s.align_self));
    h.u8(uint8_t(s.justify)); h.f(s.gap);
    h.f(s.row_gap); h.f(s.column_gap);
    h.u8(uint8_t(s.display)); h.u8(uint8_t(s.align_content));
    h.scalar(s.order);
    // grid
    // Only the tracks in use: most nodes have none, and this runs for every node
    // of a rebuilt tree.
    h.scalar(s.grid_cols.count); h.f(s.grid_cols.auto_fill);
    for (int i = 0; i < std::min(int(s.grid_cols.count), kMaxGridTracks); ++i) {
        h.u8(uint8_t(s.grid_cols.tracks[i].unit));
        h.f(s.grid_cols.tracks[i].value);
    }
    h.scalar(s.grid_rows.count); h.f(s.grid_rows.auto_fill);
    for (int i = 0; i < std::min(int(s.grid_rows.count), kMaxGridTracks); ++i) {
        h.u8(uint8_t(s.grid_rows.tracks[i].unit));
        h.f(s.grid_rows.tracks[i].value);
    }
    h.scalar(s.grid_column); h.scalar(s.grid_row);
    h.scalar(s.grid_column_span); h.scalar(s.grid_row_span);
    // position
    h.u8(uint8_t(s.position)); h.u8(uint8_t(s.overlap));
    h.f(s.top); h.f(s.right); h.f(s.bottom); h.f(s.left);
    h.f(s.translate_pct_x); h.f(s.translate_pct_y);
    h.f(s.border_width);
    // scroll geometry (also reserves gutters / builds scrollbar boxes)
    if (s.scroll.enabled) {
        h.boolean(s.scroll.enabled);
        h.u8(uint8_t(s.scroll.mode)); h.u8(uint8_t(s.scroll.mode_x));
        h.u8(uint8_t(s.scroll.side)); h.u8(uint8_t(s.scroll.axis));
        h.f(s.scroll.width); h.f(s.scroll.hover_width);
        h.f(s.scroll.inset); h.f(s.scroll.min_thumb);
        h.boolean(s.scroll.reserve_space);
        h.boolean(s.scroll.auto_bottom);
    } else {
        h.boolean(false);
    }
    // text shaping / layout
    h.f(s.font_size);
    h.scalar(uint16_t(s.font_weight));
    h.f(s.font_weight_num);
    h.str(s.font_family);
    h.f(s.letter_spacing); h.f(s.line_height); h.f(s.cell_width);
    h.u8(uint8_t(s.text_align)); h.u8(uint8_t(s.text_wrap));
    h.scalar(s.line_clamp);
}

void hash_style_full(Hasher& h, const Style& s) {
    hash_style_layout(h, s);
    // paint
    h.color(s.bg);
    h.gradient(s.gradient);
    if (s.text_gradient_stops) {
        h.scalar(s.text_gradient_stops->count);
        for (int i = 0; i < s.text_gradient_stops->count && i < kMaxTextGradientStops; ++i) {
            h.color(s.text_gradient_stops->stops[i].color);
            h.f(s.text_gradient_stops->stops[i].position);
            h.boolean(s.text_gradient_stops->stops[i].has_position);
        }
    } else {
        h.scalar(-1);
    }
    h.f(s.opacity);
    h.scalar(s.index);
    h.radius(s.radius);
    h.f(s.superellipse);
    h.color(s.border_color);
    h.border_gradient(s.border_gradient);
    h.shadows(s.shadows);
    h.f(s.anim_offset_x); h.f(s.anim_offset_y);
    h.f(s.anim_scale);
    h.f(s.anim_scale_x); h.f(s.anim_scale_y);
    h.f(s.anim_translate_pct_x); h.f(s.anim_translate_pct_y);
    h.f(s.anim_rotate_deg); h.f(s.anim_skew_x_deg); h.f(s.anim_skew_y_deg);
    h.f(s.anim_translate_z); h.f(s.anim_scale_z);
    h.f(s.anim_rotate_x_deg); h.f(s.anim_rotate_y_deg);
    h.f(s.anim_perspective_px); h.f(s.perspective);
    h.boolean(s.transform_matrix_valid);
    for (int i = 0; i < 16; ++i) h.f(s.transform_matrix.m[i]);
    h.filter_list(s.filter); h.filter_list(s.backdrop_filter);
    h.clip_path(s.clip_path);
    h.boolean(s.clip);
    h.boolean(s.icon_stretch);
    h.effect(s.effect);
    h.color(s.text_color);
    h.f(s.text_offset_x); h.f(s.text_offset_y);
    // scroll paint options
    if (s.scroll.enabled) {
        h.boolean(s.scroll.enabled);
        h.u8(uint8_t(s.scroll.reveal));
        h.color(s.scroll.thumb_color); h.color(s.scroll.track_color);
        h.scrollbar_style(s.scroll.thumb, true);
        h.scrollbar_style(s.scroll.track, false);
        h.u8(uint8_t(s.scroll.mode)); h.u8(uint8_t(s.scroll.mode_x));
        h.u8(uint8_t(s.scroll.side)); h.u8(uint8_t(s.scroll.axis));
        h.f(s.scroll.width); h.f(s.scroll.hover_width); h.f(s.scroll.inset);
        h.f(s.scroll.radius); h.f(s.scroll.min_thumb);
        h.boolean(s.scroll.reserve_space); h.boolean(s.scroll.auto_bottom);
    } else {
        h.boolean(false);
    }
}

uint64_t hash_runs(const std::vector<TextRun>& runs) {
    Hasher h;
    h.mix(runs.size());
    for (const TextRun& r : runs) {
        h.str(r.text);
        h.scalar(uint16_t(r.weight));
        h.f(r.weight_num);
        h.boolean(r.italic); h.boolean(r.underline); h.boolean(r.strikethrough);
        h.boolean(r.code); h.boolean(r.link); h.boolean(r.image); h.boolean(r.chip);
        h.color(r.chip_color); h.color(r.background); h.f(r.background_radius);
        h.color(r.color); h.str(r.href); h.str(r.font_family);
    }
    return h.h;
}

uint64_t hash_text(std::string_view text) {
    Hasher h;
    h.str(text);
    return h.h;
}

uint64_t hash_key(std::string_view key) {
    Hasher h;
    h.str(key);
    return h.h;
}

uint64_t node_layout_hash_impl(const Node& n, bool include_text) {
    Hasher h;
    hash_style_layout(h, n.style);
    h.u8(uint8_t(n.kind));
    h.mix(hash_runs(n.runs));
    h.boolean(n.resizable);
    h.boolean(n.resize_grip);
    h.boolean(n.splitter);
    h.boolean(n.split_style_panels);
    h.str(n.split_key);
    if (include_text && n.kind != NodeKind::Text) h.str(n.text);
    h.str(n.image_path);
    h.u8(uint8_t(n.image_fit));
    h.str(n.icon_svg);
    h.scalar(n.font);
    h.f(n.resolved_font_size);
    return h.h;
}

uint64_t node_layout_hash(const Node& n) {
    return node_layout_hash_impl(n, true);
}

float text_inner_width(const Node& n) {
    const Style& s = n.style;
    float inner = n.rect.w - s.padding.left - s.padding.right - s.border_width * 2.0f;
    if (s.scroll.enabled && s.scroll.axis != ScrollAxis::Horizontal &&
        s.scroll.mode != ScrollbarMode::Hidden && s.scroll.reserve_space) {
        inner -= std::max(s.scroll.width, s.scroll.hover_width) + s.scroll.inset + 2.0f;
    }
    if (s.scroll.enabled && s.scroll.axis != ScrollAxis::Vertical &&
        bamboo::horizontal_scrollbar_mode(s.scroll) != ScrollbarMode::Hidden &&
        s.scroll.reserve_space) {
        // height gutter does not shrink the text measure width
    }
    return std::max(0.0f, inner);
}

bool text_change_is_paint_only_fields(const Frame& frame, const Node& n,
                                      float prev_inner_w, float prev_w,
                                      float prev_h, int prev_lines) {
    if (n.kind != NodeKind::Text) return false;
    for (const TextRun& r : n.runs) {
        if (r.link) return false;
    }
    txt::TextProps props = txt::props_from_style(n.style, n.resolved_font_size, n.text);
    props.runs = n.runs;
    const txt::Metrics m = txt::measure(n.font, props, n.text, prev_inner_w);
    constexpr float eps = 0.02f;
    const bool same_height = std::fabs(m.height - prev_h) <= eps &&
                             m.lines == prev_lines;
    if (!same_height) return false;
    if (std::fabs(m.width - prev_w) <= eps) return true;
    // Width changed: safe only when the layout constrains this box's width, so
    // the intrinsic width cannot move ancestors/siblings. Parent column stretch
    // and block flow constrain the cross width; an explicit width does too.
    if (n.style.width.is_definite()) return true;
    if (n.parent != kInvalidNode && n.parent < frame.node_count()) {
        const Node& p = frame.node(n.parent);
        if (p.style.display == Display::Block) return true;
        if (p.style.display == Display::Flex &&
            p.style.direction == FlexDirection::Column) {
            Align align = p.style.align_items;
            if (n.style.align_self != Align::Auto) align = n.style.align_self;
            if (align == Align::Stretch || align == Align::Auto) return true;
        }
    }
    return false;
}

bool text_change_is_paint_only(const Frame& frame, NodeId id, const Node& n,
                                  const Entry& prev) {
    (void)id;
    return text_change_is_paint_only_fields(frame, n, prev.text_inner_w,
                                            prev.measured_text_w,
                                            prev.measured_text_h, prev.text_lines);
}

void refresh_text_layout(Frame& frame, NodeId id) {
    Node& n = frame.node(id);
    const Style& style = n.style;
    txt::TextProps props = txt::props_from_style(style, n.resolved_font_size, n.text);
    props.runs = n.runs;
    const float inner_w = std::max(
        0.0f, n.rect.w - style.padding.left - style.padding.right -
                  style.border_width * 2.0f);
    const txt::Layout& text_layout = txt::layout(n.font, props, n.text, inner_w);
    n.measured_text_w = text_layout.width;
    n.measured_text_h = text_layout.height;
    n.text_lines = int(text_layout.lines.size());
    n.text_last_line_h = text_layout.line_height;
    n.text_last_line_x = 0.0f;
    n.text_last_line_y = 0.0f;
    n.text_last_line_w = 0.0f;
    const float base_x = n.rect.x + style.padding.left + style.border_width +
                         style.text_offset_x;
    const float base_y = n.rect.y + style.padding.top + style.border_width +
                         style.text_offset_y;
    if (!text_layout.lines.empty()) {
        const txt::Line& last = text_layout.lines.back();
        float line_x = base_x - n.rect.x;
        if (style.text_align == TextAlign::Center) {
            line_x += (inner_w - last.width) * 0.5f;
        } else if (style.text_align == TextAlign::End) {
            line_x += inner_w - last.width;
        }
        n.text_last_line_x = line_x;
        n.text_last_line_w = last.width;
        n.text_last_line_y =
            (base_y - n.rect.y) +
            float(text_layout.lines.size() - 1) * text_layout.line_height;
    }
    n.baseline = style.padding.top + style.border_width +
                 (text_layout.lines.empty() ? 0.0f : text_layout.lines[0].baseline);
    n.text_layout_valid = false;
}

uint64_t mix_pair(uint64_t a, uint64_t b) {
    return a ^ (b + 0x9e3779b97f4a7c15ull + (a << 6) + (a >> 2));
}

uint64_t child_path(uint64_t parent_path, size_t index, const Node& child) {
    const uint64_t comp = child.key.empty()
                              ? (0x69647800000000ull ^ uint64_t(index))
                              : (0x6b65790000000000ull ^ hash_key(child.key));
    return mix_pair(parent_path, comp);
}

void apply_layout_data(Node& n, const Entry& e) {
    n.rect = e.rect;
    n.measured_text_w = e.measured_text_w;
    n.measured_text_h = e.measured_text_h;
    n.text_lines = e.text_lines;
    n.text_last_line_x = e.text_last_line_x;
    n.text_last_line_y = e.text_last_line_y;
    n.text_last_line_w = e.text_last_line_w;
    n.text_last_line_h = e.text_last_line_h;
    n.intrinsic_w = e.intrinsic_w;
    n.intrinsic_h = e.intrinsic_h;
    n.baseline = e.baseline;
    n.height_filled = e.height_filled;
    n.scroll_max = e.scroll_max;
    n.scroll_content_h = e.scroll_content_h;
    n.scroll_max_x = e.scroll_max_x;
    n.scroll_content_w = e.scroll_content_w;
    n.scrollbar_visible = e.scrollbar_visible;
    n.scrollbar_x_visible = e.scrollbar_x_visible;
    n.scrollbar_track = e.scrollbar_track;
    n.scrollbar_thumb = e.scrollbar_thumb;
    n.scrollbar_x_track = e.scrollbar_x_track;
    n.scrollbar_x_thumb = e.scrollbar_x_thumb;
    n.links = e.links;
    n.measure_valid = false;
    n.text_layout_valid = false;
    n.text_layout_gen = 0;
}

} // namespace

uint64_t layout_style_hash(const Style& style) {
    Hasher h;
    hash_style_layout(h, style);
    return h.h;
}

uint64_t style_full_hash(const Style& style) {
    Hasher h;
    hash_style_full(h, style);
    return h.h;
}

void RetainedScene::reset() {
    m_entries = {};
    m_context = LayoutContext{};
    m_valid = false;
    m_order.clear();
    m_hashes.clear();
    m_text_hashes.clear();
    m_path_hashes.clear();
    m_child_hashes.clear();
}

Analysis RetainedScene::analyze(Frame& frame, NodeId root, const LayoutContext& context) {
    Analysis out;
    m_order.clear();
    m_hashes.clear();
    m_text_hashes.clear();
    m_path_hashes.clear();
    m_child_hashes.clear();
    if (root == kInvalidNode) return out;

    auto walk = [&](auto&& self, NodeId id, uint64_t path_hash) -> void {
        const size_t idx = m_order.size();
        m_order.push_back(id);
        const Node& n = frame.node(id);
        m_hashes.push_back(node_layout_hash(n));
        m_text_hashes.push_back(hash_text(n.text));
        m_path_hashes.push_back(path_hash);
        m_child_hashes.push_back(0x9e3779b97f4a7c15ull);
        uint64_t child_sig = 0x9e3779b97f4a7c15ull;
        for (size_t i = 0; i < n.children.size(); ++i) {
            const NodeId cid = n.children[i];
            const uint64_t cpath = child_path(path_hash, i, frame.node(cid));
            child_sig = mix_pair(child_sig, cpath);
            self(self, cid, cpath);
        }
        m_child_hashes[idx] = child_sig;
    };
    const uint64_t root_path = 0x726f6f7400000000ull;
    walk(walk, root, root_path);

    if (!m_valid || !(context == m_context)) {
        out.change = ChangeClass::Global;
        out.mode = LayoutMode::Full;
        out.layout_dirty = m_order.size();
        return out;
    }

    bool structure_equal = m_order.size() == m_entries.size();
    if (structure_equal) {
        for (size_t i = 0; i < m_order.size(); ++i) {
            const Node& n = frame.node(m_order[i]);
            const Entry& p = m_entries[i];
            if (p.kind != uint8_t(n.kind) || p.child_count != n.children.size() ||
                p.key_hash != hash_key(n.key)) {
                structure_equal = false;
                break;
            }
        }
    }

    static const bool incremental_env = [] {
        const char* e = std::getenv("BAMBOO_LAYOUT_INCREMENTAL");
        return !e || std::atoi(e) != 0;
    }();

    if (!structure_equal) {
        // Keyed reconciliation: match nodes by persistent path identity (keys
        // or structural sibling index), reuse geometry for unchanged matched
        // nodes and relayout only the fixed box that contains the structural
        // change. Anything spanning an auto-sized boundary falls back to full.
        std::unordered_map<uint64_t, size_t> prev_by_path;
        prev_by_path.reserve(m_entries.size() * 2 + 1);
        for (size_t i = 0; i < m_entries.size(); ++i) {
            prev_by_path.emplace(m_entries[i].path_hash, i);
        }
        std::vector<int32_t> prev_idx(m_order.size(), -1);
        std::vector<uint8_t> dirty_flags(m_order.size(), 0);
        std::vector<NodeId> relaxed_text;
        bool scroll_changed = false;
        size_t paint_dirty = 0;
        for (size_t i = 0; i < m_order.size(); ++i) {
            const NodeId id = m_order[i];
            const Node& n = frame.node(id);
            const auto it = prev_by_path.find(m_path_hashes[i]);
            const int32_t pi = it == prev_by_path.end() ? -1 : int32_t(it->second);
            prev_idx[i] = pi;
            bool own_dirty = pi < 0;
            if (pi >= 0) {
                const Entry& p = m_entries[size_t(pi)];
                own_dirty = m_hashes[i] != p.layout_hash;
                if (!own_dirty && m_text_hashes[i] != p.text_hash) {
                    if (text_change_is_paint_only(frame, id, n, p)) {
                        ++paint_dirty;
                        relaxed_text.push_back(id);
                    } else {
                        own_dirty = true;
                    }
                }
                if (n.style.scroll.enabled &&
                    (n.scroll_offset != p.scroll_offset ||
                     n.scroll_offset_x != p.scroll_offset_x)) {
                    scroll_changed = true;
                    own_dirty = true;
                }
                if (m_child_hashes[i] != p.child_paths_hash) own_dirty = true;
            }
            dirty_flags[i] = own_dirty ? 1 : 0;
        }
        std::vector<int32_t> idx_by_id(frame.node_count(), -1);
        for (size_t i = 0; i < m_order.size(); ++i) idx_by_id[m_order[i]] = int32_t(i);
        // A structural change under a node alters that node's layout too,
        // unless the node itself is an unchanged fixed box: its outer box is
        // invariant, so the change cannot reach its parent.
        for (size_t i = m_order.size(); i-- > 0;) {
            if (!dirty_flags[i]) continue;
            const NodeId id = m_order[i];
            const Node& n = frame.node(id);
            const int32_t pi_self = prev_idx[i];
            const bool outer_invariant =
                pi_self >= 0 && m_hashes[i] == m_entries[size_t(pi_self)].layout_hash &&
                n.style.width.is_definite() && n.style.height.is_definite();
            if (outer_invariant) continue;
            const NodeId parent = n.parent;
            if (parent != kInvalidNode && parent < idx_by_id.size()) {
                const int32_t pi = idx_by_id[parent];
                if (pi >= 0) dirty_flags[size_t(pi)] = 1;
            }
        }
        std::vector<NodeId> dirty;
        for (size_t i = 0; i < m_order.size(); ++i) {
            if (dirty_flags[i]) dirty.push_back(m_order[i]);
        }
        bool incremental = incremental_env && !scroll_changed;
        std::vector<NodeId> roots;
        if (incremental) {
            for (NodeId dirty_id : dirty) {
                NodeId candidate = kInvalidNode;
                NodeId cur = dirty_id;
                while (cur != kInvalidNode && cur < frame.node_count()) {
                    const int32_t ci_signed = idx_by_id[cur];
                    if (ci_signed < 0) { cur = frame.node(cur).parent; continue; }
                    const size_t ci = size_t(ci_signed);
                    const int32_t pi = prev_idx[ci];
                    const Node& cn = frame.node(cur);
                    const bool fixed =
                        cn.style.width.is_definite() && cn.style.height.is_definite();
                    const bool unchanged_outer =
                        pi >= 0 && m_hashes[ci] == m_entries[size_t(pi)].layout_hash;
                    if (fixed && unchanged_outer) {
                        candidate = cur;
                        break;
                    }
                    if (cur == root) break;
                    cur = cn.parent;
                }
                if (candidate == kInvalidNode) {
                    incremental = false;
                    break;
                }
                roots.push_back(candidate);
            }
        }
        if (incremental && !roots.empty()) {
            auto order_pos = [&](NodeId id) -> int32_t {
                if (id >= idx_by_id.size()) return 0x7fffffff;
                const int32_t p = idx_by_id[id];
                return p < 0 ? 0x7fffffff : p;
            };
            std::sort(roots.begin(), roots.end(), [&](NodeId a, NodeId b) {
                return order_pos(a) < order_pos(b);
            });
            std::vector<NodeId> unique;
            for (NodeId r : roots) {
                bool covered = false;
                for (NodeId other : unique) {
                    for (NodeId cur = r; cur != kInvalidNode; cur = frame.node(cur).parent) {
                        if (cur == other) { covered = true; break; }
                        if (cur == root) break;
                    }
                    if (covered) break;
                }
                if (!covered) unique.push_back(r);
            }
            roots.swap(unique);
            if (roots.size() > 16) incremental = false;
        }
        if (incremental && !roots.empty()) {
            for (size_t i = 0; i < m_order.size(); ++i) {
                if (prev_idx[i] >= 0) {
                    apply_layout_data(frame.node(m_order[i]),
                                      m_entries[size_t(prev_idx[i])]);
                }
            }
            for (NodeId id : relaxed_text) refresh_text_layout(frame, id);
            out.change = ChangeClass::Structural;
            out.mode = LayoutMode::Incremental;
            out.relayout_roots = std::move(roots);
            out.layout_dirty = dirty.size();
            out.paint_dirty = paint_dirty;
            return out;
        }
        out.change = ChangeClass::Structural;
        out.mode = LayoutMode::Full;
        out.layout_dirty = m_order.size();
        return out;
    }

    std::vector<NodeId> dirty;
    std::vector<NodeId> relaxed_text;
    size_t paint_dirty = 0;
    bool scroll_changed = false;
    for (size_t i = 0; i < m_order.size(); ++i) {
        const NodeId id = m_order[i];
        const Node& n = frame.node(id);
        const Entry& p = m_entries[i];
        bool layout_changed = m_hashes[i] != p.layout_hash;
        if (!layout_changed && m_text_hashes[i] != p.text_hash) {
            if (text_change_is_paint_only(frame, id, n, p)) {
                ++paint_dirty;
                relaxed_text.push_back(id);
            } else {
                layout_changed = true;
            }
        }
        if (n.style.scroll.enabled &&
            (n.scroll_offset != p.scroll_offset ||
             n.scroll_offset_x != p.scroll_offset_x)) {
            scroll_changed = true;
            layout_changed = true;
        }
        if (layout_changed) dirty.push_back(id);
    }
    if (dirty.empty()) {
        for (size_t i = 0; i < m_order.size(); ++i) {
            apply_layout_data(frame.node(m_order[i]), m_entries[i]);
        }
        for (NodeId id : relaxed_text) refresh_text_layout(frame, id);
        out.change = paint_dirty ? ChangeClass::Paint : ChangeClass::Paint;
        out.mode = LayoutMode::Skip;
        out.paint_dirty = paint_dirty;
        return out;
    }

    bool incremental = incremental_env && !scroll_changed;
    std::vector<NodeId> roots;
    if (incremental) {
        std::vector<int32_t> at(frame.node_count(), -1);
        for (size_t i = 0; i < m_order.size(); ++i) at[m_order[i]] = int32_t(i);
        for (NodeId dirty_id : dirty) {
            NodeId candidate = kInvalidNode;
            NodeId cur = dirty_id;
            while (cur != kInvalidNode && cur < frame.node_count()) {
                const int32_t idx = at[cur];
                if (idx < 0) { cur = frame.node(cur).parent; continue; }
                const Node& cn = frame.node(cur);
                const Entry& pe = m_entries[size_t(idx)];
                const bool fixed =
                    cn.style.width.is_definite() && cn.style.height.is_definite();
                if (fixed && m_hashes[size_t(idx)] == pe.layout_hash) {
                    candidate = cur;
                    break;
                }
                if (cur == root) break;
                cur = cn.parent;
            }
            if (candidate == kInvalidNode) {
                incremental = false;
                break;
            }
            roots.push_back(candidate);
        }
    }
    if (incremental && !roots.empty()) {
        std::vector<int32_t> pos(frame.node_count(), 0x7fffffff);
        for (size_t i = 0; i < m_order.size(); ++i) pos[m_order[i]] = int32_t(i);
        std::sort(roots.begin(), roots.end(), [&](NodeId a, NodeId b) {
            return pos[a] < pos[b];
        });
        std::vector<NodeId> unique;
        for (NodeId r : roots) {
            bool covered = false;
            for (NodeId other : unique) {
                for (NodeId cur = r; cur != kInvalidNode; cur = frame.node(cur).parent) {
                    if (cur == other) { covered = true; break; }
                    if (cur == root) break;
                }
                if (covered) break;
            }
            if (!covered) unique.push_back(r);
        }
        roots.swap(unique);
        if (roots.size() > 16) incremental = false;
    }
    if (incremental && !roots.empty()) {
        for (size_t i = 0; i < m_order.size(); ++i) {
            apply_layout_data(frame.node(m_order[i]), m_entries[i]);
        }
        for (NodeId id : relaxed_text) refresh_text_layout(frame, id);
        out.change = ChangeClass::Layout;
        out.mode = LayoutMode::Incremental;
        out.relayout_roots = std::move(roots);
        out.layout_dirty = dirty.size();
        return out;
    }

    out.change = ChangeClass::Layout;
    out.mode = LayoutMode::Full;
    out.layout_dirty = dirty.size();
    out.paint_dirty = paint_dirty;
    return out;
}

void RetainedScene::finalize(const Frame& frame, NodeId root, const LayoutContext& context) {
    if (root == kInvalidNode) {
        m_entries.clear();
        m_valid = false;
        return;
    }
    std::vector<NodeId> order;
    std::vector<uint64_t> paths;
    std::vector<uint64_t> childs;
    order.reserve(m_order.capacity());
    paths.reserve(m_order.capacity());
    childs.reserve(m_order.capacity());
    auto walk = [&](auto&& self, NodeId id, uint64_t path_hash) -> void {
        const size_t idx = order.size();
        order.push_back(id);
        paths.push_back(path_hash);
        childs.push_back(0x9e3779b97f4a7c15ull);
        const Node& n = frame.node(id);
        uint64_t child_sig = 0x9e3779b97f4a7c15ull;
        for (size_t i = 0; i < n.children.size(); ++i) {
            const NodeId cid = n.children[i];
            const uint64_t cpath = child_path(path_hash, i, frame.node(cid));
            child_sig = mix_pair(child_sig, cpath);
            self(self, cid, cpath);
        }
        childs[idx] = child_sig;
    };
    walk(walk, root, 0x726f6f7400000000ull);

    // Keep memory bounded: a one-off huge tree does not pin its vector forever.
    if (m_entries.capacity() > 8192 && order.size() * 4 < m_entries.capacity()) {
        std::vector<Entry>().swap(m_entries);
    }
    m_entries.clear();
    m_entries.reserve(order.size());
    for (size_t idx = 0; idx < order.size(); ++idx) {
        const Node& n = frame.node(order[idx]);
        Entry e;
        e.key_hash = hash_key(n.key);
        e.path_hash = paths[idx];
        e.child_paths_hash = childs[idx];
        e.layout_hash = node_layout_hash(n);
        e.text_hash = hash_text(n.text);
        e.child_count = uint32_t(n.children.size());
        e.kind = uint8_t(n.kind);
        e.rect = n.rect;
        e.measured_text_w = n.measured_text_w;
        e.measured_text_h = n.measured_text_h;
        e.text_lines = n.text_lines;
        e.text_last_line_x = n.text_last_line_x;
        e.text_last_line_y = n.text_last_line_y;
        e.text_last_line_w = n.text_last_line_w;
        e.text_last_line_h = n.text_last_line_h;
        e.intrinsic_w = n.intrinsic_w;
        e.intrinsic_h = n.intrinsic_h;
        e.baseline = n.baseline;
        e.height_filled = n.height_filled;
        e.scrollbar_track = n.scrollbar_track;
        e.scrollbar_thumb = n.scrollbar_thumb;
        e.scrollbar_x_track = n.scrollbar_x_track;
        e.scrollbar_x_thumb = n.scrollbar_x_thumb;
        e.scroll_max = n.scroll_max;
        e.scroll_content_h = n.scroll_content_h;
        e.scroll_max_x = n.scroll_max_x;
        e.scroll_content_w = n.scroll_content_w;
        e.scrollbar_visible = n.scrollbar_visible;
        e.scrollbar_x_visible = n.scrollbar_x_visible;
        e.scroll_offset = n.scroll_offset;
        e.scroll_offset_x = n.scroll_offset_x;
        e.text_inner_w = text_inner_width(n);
        e.links = n.links;
        m_entries.push_back(std::move(e));
    }
    m_context = context;
    m_valid = true;
    m_order.clear();
    m_hashes.clear();
    m_text_hashes.clear();
    m_path_hashes.clear();
    m_child_hashes.clear();
}

namespace {

uint64_t audit_structure_hash(const Frame& frame, NodeId id) {
    const Node& n = frame.node(id);
    Hasher h;
    h.str(n.key);
    h.mix(uint64_t(n.parent == kInvalidNode ? 0xFFFFFFFFu : n.parent));
    h.mix(uint64_t(n.children.size()));
    for (NodeId c : n.children) {
        h.mix(uint64_t(c));
        if (c < frame.node_count()) h.str(frame.node(c).key);
    }
    return h.h;
}

uint64_t audit_issue_signature(uint64_t generation, NodeId id, uint64_t issue) {
    Hasher h;
    h.mix(generation);
    h.mix(id);
    h.mix(issue);
    return h.h;
}

bool audit_rect_near(const Rect& a, const Rect& b, float eps = 1e-3f) {
    return std::fabs(a.x - b.x) <= eps && std::fabs(a.y - b.y) <= eps &&
           std::fabs(a.w - b.w) <= eps && std::fabs(a.h - b.h) <= eps;
}

} // namespace

void PaintAudit::reset() {
    m_saved.clear();
    m_seen.clear();
    m_generation = 0;
    m_emitted = 0;
    m_valid = false;
}

void PaintAudit::capture(const Frame& frame, NodeId root, uint64_t generation) {
    if (generation != m_generation) {
        m_seen.clear();
        m_emitted = 0;
        m_generation = generation;
    }
    m_saved.clear();
    m_valid = false;
    if (root == kInvalidNode || root >= frame.node_count()) return;
    m_saved.assign(frame.node_count(), Saved{});
    std::vector<NodeId> stack;
    stack.push_back(root);
    while (!stack.empty()) {
        const NodeId id = stack.back();
        stack.pop_back();
        if (id >= frame.node_count() || m_saved[id].present) continue;
        const Node& n = frame.node(id);
        Saved sv;
        sv.present = true;
        sv.parent = n.parent;
        sv.layout_core_hash = node_layout_hash_impl(n, false);
        sv.text_hash = hash_text(n.text);
        sv.structure_hash = audit_structure_hash(frame, id);
        sv.child_count = uint32_t(n.children.size());
        sv.measured_text_w = n.measured_text_w;
        sv.measured_text_h = n.measured_text_h;
        sv.text_lines = n.text_lines;
        sv.text_inner_w = text_inner_width(n);
        sv.rect = n.rect;
        m_saved[id] = sv;
        for (auto it = n.children.rbegin(); it != n.children.rend(); ++it) {
            stack.push_back(*it);
        }
    }
    m_valid = true;
}

size_t PaintAudit::check(const Frame& frame, NodeId root, uint64_t generation,
                         bool emit) {
    (void)root;
    if (!m_valid) return 0;
    if (generation != m_generation) {
        m_seen.clear();
        m_emitted = 0;
        m_generation = generation;
    }
    size_t issues = 0;
    auto report = [&](NodeId id, uint64_t issue, std::string_view detail) {
        ++issues;
        const uint64_t sig = audit_issue_signature(generation, id, issue);
        for (uint64_t seen : m_seen) {
            if (seen == sig) return;
        }
        if (m_seen.size() < 256) m_seen.push_back(sig);
        if (!emit || m_emitted >= 64) return;
        ++m_emitted;
        if (id < frame.node_count()) {
            const Node& n = frame.node(id);
            std::fprintf(stderr, "[paint-audit] gen=%llu node=%u key=\"%s\": %.*s\n",
                         static_cast<unsigned long long>(generation), unsigned(id),
                         n.key.c_str(), int(detail.size()), detail.data());
        } else {
            std::fprintf(stderr, "[paint-audit] gen=%llu: %.*s\n",
                         static_cast<unsigned long long>(generation),
                         int(detail.size()), detail.data());
        }
    };

    if (frame.node_count() != m_saved.size()) {
        char msg[160];
        std::snprintf(msg, sizeof(msg),
                      "structural change: node count %zu -> %zu (manual paint-only must not alter the tree)",
                      m_saved.size(), frame.node_count());
        report(kInvalidNode, 0, msg);
    }
    const size_t limit = std::min<size_t>(m_saved.size(), frame.node_count());
    for (size_t i = 0; i < limit; ++i) {
        const NodeId id = NodeId(i);
        const Node& n = frame.node(id);
        const Saved& prev = m_saved[i];
        if (prev.present != true) continue;
        if (audit_structure_hash(frame, id) != prev.structure_hash) {
            report(id, 1,
                   "structural change (parent/children/key/order); paint-only callbacks must not edit the tree");
        }
        const bool layout_fields_changed =
            node_layout_hash_impl(n, false) != prev.layout_core_hash;
        if (layout_fields_changed) {
            report(id, 2,
                   "layout-affecting style/node fields changed (use a binding/default rebuild or request_repaint)");
        }
        if (hash_text(n.text) != prev.text_hash && !layout_fields_changed) {
            const bool safe_text = text_change_is_paint_only_fields(
                frame, n, prev.text_inner_w, prev.measured_text_w,
                prev.measured_text_h, prev.text_lines);
            if (!safe_text) {
                report(id, 3,
                       "text change alters metrics outside a constrained/fixed box (layout and hitboxes stay stale)");
            }
        }
        if (!audit_rect_near(prev.rect, n.rect)) {
            bool in_fixed = false;
            // A fixed leaf may resize/position itself; a leaf with definite
            // width+height is its own fixed box, otherwise it needs an
            // unchanged fixed-size ancestor (the viewport root is a wrapper,
            // not a content box, so it does not whitelist every change).
            if (n.children.empty() && n.style.width.is_definite() &&
                n.style.height.is_definite() && id != frame.root()) {
                in_fixed = true;
            }
            int guard = 0;
            for (NodeId cur = n.parent; !in_fixed && cur != kInvalidNode &&
                                             cur < frame.node_count() && guard++ < 256;
                 cur = frame.node(cur).parent) {
                if (cur == frame.root()) break;
                const Node& anc = frame.node(cur);
                if (!anc.style.width.is_definite() ||
                    !anc.style.height.is_definite()) {
                    continue;
                }
                if (cur >= m_saved.size() || !m_saved[cur].present) continue;
                const Saved& as = m_saved[cur];
                if (!audit_rect_near(as.rect, anc.rect, 0.5f)) continue;
                if (node_layout_hash_impl(anc, false) != as.layout_core_hash) continue;
                if (audit_structure_hash(frame, cur) != as.structure_hash) continue;
                constexpr float eps = 0.5f;
                if (n.rect.x >= anc.rect.x - eps && n.rect.y >= anc.rect.y - eps &&
                    n.rect.x + n.rect.w <= anc.rect.x + anc.rect.w + eps &&
                    n.rect.y + n.rect.h <= anc.rect.y + anc.rect.h + eps) {
                    in_fixed = true;
                    break;
                }
            }
            if (!in_fixed) {
                report(id, 4,
                       "geometry changed outside an unchanged fixed-size box (set_bounds/bind_bounds require a fixed box)");
            }
        }
    }
    return issues;
}

} // namespace bamboo::retained
