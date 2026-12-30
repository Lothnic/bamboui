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

#include "bindings.hpp"

#include "../layout/layout.hpp"
#include "../render/paint_bounds.hpp"
#include "../text/text_internal.hpp"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace bamboo::bindings {
namespace {

bool rect_near(const Rect& a, const Rect& b) {
    return std::fabs(a.x - b.x) <= 1e-3f && std::fabs(a.y - b.y) <= 1e-3f &&
           std::fabs(a.w - b.w) <= 1e-3f && std::fabs(a.h - b.h) <= 1e-3f;
}

float text_inner_w(const Node& n) {
    const Style& s = n.style;
    float inner = n.rect.w - s.padding.left - s.padding.right - s.border_width * 2.0f;
    if (s.scroll.enabled && s.scroll.axis != ScrollAxis::Horizontal &&
        s.scroll.mode != ScrollbarMode::Hidden && s.scroll.reserve_space) {
        inner -= std::max(s.scroll.width, s.scroll.hover_width) + s.scroll.inset + 2.0f;
    }
    return std::max(0.0f, inner);
}

Rect subtree_visual_bounds(const Frame& frame, NodeId id) {
    const Node& n = frame.node(id);
    Rect out = render::style_visual_bounds(n.rect, n.style);
    if (n.has_hover_style) {
        out = render::union_rect(out, render::style_visual_bounds(n.rect, *n.hover_style));
    }
    for (NodeId child : n.children) {
        out = render::union_rect(out, subtree_visual_bounds(frame, child));
    }
    return out;
}

void append_damage(Update& u, const Rect& r) {
    if (r.w > 0.0f && r.h > 0.0f) u.damage.push_back(r);
}

void reduce_damage(const Frame& frame, Update& u) {
    if (u.damage.empty()) return;
    const Rect view{0.0f, 0.0f, frame.viewport().w, frame.viewport().h};
    for (Rect& r : u.damage) {
        r.x -= 1.0f;
        r.y -= 1.0f;
        r.w += 2.0f;
        r.h += 2.0f;
        r = render::intersect_rect(r, view);
    }
    u.damage.erase(std::remove_if(u.damage.begin(), u.damage.end(),
                                  [](const Rect& r) { return r.w <= 0.0f || r.h <= 0.0f; }),
                   u.damage.end());
    if (u.damage.empty()) return;
    // Merge overlapping (or within a couple of pixels) rects. Pairwise passes
    // are fine for the handful of hot bindings a frame usually changes.
    bool again = true;
    while (again) {
        again = false;
        for (size_t i = 0; i < u.damage.size() && !again; ++i) {
            for (size_t j = i + 1; j < u.damage.size(); ++j) {
                Rect a = u.damage[i];
                Rect b = u.damage[j];
                constexpr float slack = 4.0f;
                const bool close = a.x - slack < b.x + b.w && b.x - slack < a.x + a.w &&
                                   a.y - slack < b.y + b.h && b.y - slack < a.y + a.h;
                if (!close) continue;
                u.damage[i] = render::union_rect(a, b);
                u.damage.erase(u.damage.begin() + long(j));
                again = true;
                break;
            }
        }
    }
    if (u.damage.size() > 8) {
        Rect all = u.damage.front();
        for (const Rect& r : u.damage) all = render::union_rect(all, r);
        u.damage.assign(1, all);
    }
    float area = 0.0f;
    for (const Rect& r : u.damage) area += r.w * r.h;
    const float total = std::max(1.0f, view.w * view.h);
    if (area > 0.6f * total) u.full = true;
}

} // namespace

void BindingEngine::reset() {
    m_entries.clear();
    m_signal_index.clear();
    m_state_index.clear();
    m_bounds_nodes.clear();
}

void BindingEngine::install(Frame& frame) {
    reset();
    const auto& pending = frame.pending_bindings();
    m_entries.reserve(pending.size());
    for (const PendingBinding& pb : pending) {
        if (pb.node == kInvalidNode || pb.node >= frame.node_count()) continue;
        Entry e;
        e.node = pb.node;
        e.kind = pb.spec.kind;
        e.apply_style = pb.spec.apply_style;
        e.eval_text = pb.spec.eval_text;
        e.eval_bounds = pb.spec.eval_bounds;
        e.signals = pb.spec.signals;
        e.state_keys = pb.spec.state_keys;
        uint32_t depth = 0;
        for (NodeId cur = frame.node(pb.node).parent; cur != kInvalidNode;
             cur = frame.node(cur).parent) {
            ++depth;
            if (cur >= frame.node_count()) break;
        }
        e.depth = depth;
        m_entries.push_back(std::move(e));
    }
    // Ancestors before descendants matters for bounds callbacks (a pill then
    // its label), while equal-depth bindings keep registration order.
    auto rank = [](BindingKind k) {
        switch (k) {
            case BindingKind::Bounds: return 0;
            case BindingKind::Style: return 1;
            case BindingKind::Text: return 2;
        }
        return 3;
    };
    std::stable_sort(m_entries.begin(), m_entries.end(),
                     [&rank](const Entry& a, const Entry& b) {
                         if (a.depth != b.depth) return a.depth < b.depth;
                         return rank(a.kind) < rank(b.kind);
                     });
    for (size_t i = 0; i < m_entries.size(); ++i) {
        const Entry& e = m_entries[i];
        for (const SignalBase* s : e.signals) m_signal_index[s].push_back(i);
        for (const std::string& k : e.state_keys) m_state_index[k].push_back(i);
        if (e.kind == BindingKind::Bounds) m_bounds_nodes.insert(e.node);
    }
}

bool BindingEngine::has_signal(const SignalBase* signal) const {
    return signal && m_signal_index.find(signal) != m_signal_index.end();
}

bool BindingEngine::has_state_key(std::string_view key) const {
    return m_state_index.find(key) != m_state_index.end();
}

bool BindingEngine::ancestor_has_bounds(Frame& frame, NodeId id) const {
    for (NodeId cur = frame.node(id).parent; cur != kInvalidNode;
         cur = frame.node(cur).parent) {
        if (m_bounds_nodes.count(cur)) return true;
        if (cur >= frame.node_count()) break;
    }
    return false;
}

void BindingEngine::apply_entry(Frame& frame, const Entry& e, bool record_damage,
                                Update& update) {
    if (e.node >= frame.node_count()) return;
    Node& node = frame.node(e.node);
    switch (e.kind) {
        case BindingKind::Style: {
            if (!e.apply_style) return;
            const Style old_style = node.style;
            Style next = old_style;
            e.apply_style(next);
            const uint64_t old_full = retained::style_full_hash(old_style);
            const uint64_t new_full = retained::style_full_hash(next);
            if (old_full == new_full) return;
            const bool layout_changed =
                retained::layout_style_hash(old_style) != retained::layout_style_hash(next);
            node.style = std::move(next);
            update.changed = true;
            update.style_changed = true;
            if (layout_changed) update.layout_changed = true;
            if (record_damage && !layout_changed) {
                const Rect old_bounds = render::union_rect(
                    subtree_visual_bounds(frame, e.node),
                    render::style_visual_bounds(node.rect, old_style));
                // subtree_visual_bounds used the new style for the node itself;
                // widen with the old style at the node too so shrinking shadows
                // clear their previous pixels.
                append_damage(update, old_bounds);
                append_damage(update, subtree_visual_bounds(frame, e.node));
            }
            break;
        }
        case BindingKind::Text: {
            if (!e.eval_text) return;
            std::string value = e.eval_text();
            if (value == node.text) return;
            const Rect old_rect = node.rect;
            const Style old_style = node.style;
            const float old_h = node.measured_text_h;
            const int old_lines = node.text_lines;
            const float old_w = node.measured_text_w;
            node.text = std::move(value);
            node.measure_valid = false;
            node.text_layout_valid = false;
            bool layout_changed = false;
            bool has_links = false;
            for (const TextRun& run : node.runs) {
                if (run.link) { has_links = true; break; }
            }
            if (node.kind == NodeKind::Text && !has_links) {
                txt::TextProps props = txt::props_from_style(
                    node.style, node.resolved_font_size, node.text);
                props.runs = node.runs;
                bool constrained = node.style.width.is_definite();
                if (!constrained) {
                    for (NodeId cur = node.parent; cur != kInvalidNode;
                         cur = frame.node(cur).parent) {
                        if (m_bounds_nodes.count(cur)) { constrained = true; break; }
                        if (cur >= frame.node_count()) break;
                    }
                }
                if (!constrained) {
                    const NodeId parent = node.parent;
                    if (parent != kInvalidNode && parent < frame.node_count()) {
                        const Node& p = frame.node(parent);
                        Align align = p.style.align_items;
                        if (node.style.align_self != Align::Auto)
                            align = node.style.align_self;
                        const bool column_stretch =
                            p.style.display == Display::Flex &&
                            p.style.direction == FlexDirection::Column &&
                            (align == Align::Stretch || align == Align::Auto);
                        const bool block = p.style.display == Display::Block;
                        if (column_stretch || block) constrained = true;
                    }
                }
                const float measure_width =
                    constrained ? text_inner_w(node) : 100000000.0f;
                const txt::Metrics m =
                    txt::measure(node.font, props, node.text, measure_width);
                const bool same_height =
                    std::fabs(m.height - old_h) <= 0.02f && m.lines == old_lines;
                const bool width_changed = std::fabs(m.width - old_w) > 0.02f;
                if (!same_height || (width_changed && !constrained)) {
                    layout_changed = true;
                } else {
                    node.measured_text_w = m.width;
                    node.measured_text_h = m.height;
                    node.text_lines = m.lines;
                }
            } else if (node.kind == NodeKind::Text) {
                layout_changed = true;
            } else {
                layout_changed = true;
            }
            update.changed = true;
            if (layout_changed) update.layout_changed = true;
            if (record_damage && !layout_changed) {
                append_damage(update, render::style_visual_bounds(old_rect, old_style));
                append_damage(update, render::style_visual_bounds(node.rect, node.style));
            }
            break;
        }
        case BindingKind::Bounds: {
            if (!e.eval_bounds) return;
            const Rect old_rect = node.rect;
            const Rect parent = node.parent != kInvalidNode &&
                                        node.parent < frame.node_count()
                                    ? frame.node(node.parent).rect
                                    : Rect{};
            const Rect next = e.eval_bounds(old_rect, parent);
            if (rect_near(old_rect, next)) return;
            node.rect = next;
            update.changed = true;
            if (record_damage) {
                append_damage(update, render::style_visual_bounds(old_rect, node.style));
                append_damage(update, render::style_visual_bounds(next, node.style));
            }
            break;
        }
    }
}

Update BindingEngine::evaluate(Frame& frame, const SignalBase* signal,
                               const std::string_view* state_key, bool include_bounds,
                               bool record_damage) {
    static const bool binding_trace = std::getenv("BAMBOO_BINDING_TRACE") != nullptr;
    const auto trace_t0 = std::chrono::steady_clock::now();
    Update update;
    if (m_entries.empty()) return update;

    // Build the candidate list: a source filter uses the per-source index;
    // an unfiltered apply walks all entries in order.
    std::vector<size_t> indices;
    if (signal) {
        auto it = m_signal_index.find(signal);
        if (it == m_signal_index.end()) return update;
        indices = it->second;
    } else if (state_key) {
        auto it = m_state_index.find(*state_key);
        if (it == m_state_index.end()) return update;
        indices = it->second;
    } else {
        indices.resize(m_entries.size());
        for (size_t i = 0; i < indices.size(); ++i) indices[i] = i;
    }
    // Preserve ancestor-before-descendant evaluation order after filtering.
    if (signal || state_key) {
        std::sort(indices.begin(), indices.end());
    }
    double text_us = 0.0, bounds_us = 0.0, style_us = 0.0;
    size_t text_changed = 0, bounds_changed = 0;
    for (size_t idx : indices) {
        const Entry& e = m_entries[idx];
        if (e.kind == BindingKind::Bounds && !include_bounds) continue;
        const auto eb = binding_trace ? std::chrono::steady_clock::now()
                                      : std::chrono::steady_clock::time_point{};
        const bool was_changed = update.changed;
        const size_t old_damage = update.damage.size();
        apply_entry(frame, e, record_damage, update);
        if (binding_trace) {
            const double us = std::chrono::duration<double, std::micro>(
                                  std::chrono::steady_clock::now() - eb)
                                  .count();
            if (e.kind == BindingKind::Text) {
                text_us += us;
                if (update.damage.size() != old_damage || (update.changed && !was_changed))
                    ++text_changed;
            } else if (e.kind == BindingKind::Bounds) {
                bounds_us += us;
                if (update.damage.size() != old_damage || (update.changed && !was_changed))
                    ++bounds_changed;
            } else {
                style_us += us;
            }
        }
    }
    const auto trace_t1 = std::chrono::steady_clock::now();
    if (update.layout_changed) {
        // The app will run layout; damage rects from the partial pass are not
        // used and full/relayout rendering covers the change.
        update.damage.clear();
        update.full = false;
    } else if (record_damage) {
        reduce_damage(frame, update);
    }
    if (binding_trace) {
        const auto trace_t2 = std::chrono::steady_clock::now();
        const auto us = [](auto x, auto y) {
            return std::chrono::duration<double, std::micro>(y - x).count();
        };
        std::fprintf(stderr, "[bindings] apply=%.1fus reduce=%.1fus entries=%zu damage=%zu text=%.1fus(%zu) bounds=%.1fus(%zu) style=%.1fus\n",
                     us(trace_t0, trace_t1), us(trace_t1, trace_t2), indices.size(),
                     update.damage.size(), text_us, text_changed, bounds_us,
                     bounds_changed, style_us);
    }
    return update;
}

} // namespace bamboo::bindings
