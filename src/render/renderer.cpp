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

#include "renderer.hpp"
#include "paint_bounds.hpp"

#include "bamboo_shaders.hpp"
#include "assets/embedded_assets.hpp"
#include "gpu/bridge.hpp"
#include <bamboo/canvas/Canvas2D.hpp>
#include <bamboo/native/NativeSurface.hpp>
#include "bamboo_shaders_spirv.hpp"

#include <bamboo/core/bench.hpp>
#include <bamboo/core/log.hpp>
#include <bamboo/ui/paint_visibility.hpp>
#include <bamboo/ui/scroll.hpp>
#include <algorithm>
#include <functional>
#include <cstdio>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>
#include <utility>
#include <cstdlib>
#if defined(__GLIBC__)
#include <malloc.h>
#endif
#if defined(__linux__)
#include <sys/mman.h>
#endif
#include <unordered_map>

namespace bamboo::render {

namespace {

constexpr uint64_t kRectStride = sizeof(float) * 112; // 28 vec4 (transform, clip-path, gradient stops)
constexpr uint64_t kGlyphStride = sizeof(float) * 32; // 8 vec4 (projected quad)
constexpr uint64_t kImageStride = sizeof(float) * 36; // 9 vec4 (projected quad)

wgpu::ShaderStage stages(wgpu::ShaderStage a, wgpu::ShaderStage b) {
    return wgpu::ShaderStage(uint32_t(a) | uint32_t(b));
}

// SPIR-V was produced by Tint at build time, so startup pays neither WGSL
// parsing nor Tint validation here.
wgpu::ShaderModule make_spirv(wgpu::Device device, const uint8_t* code, size_t bytes,
                              const char* label) {
    wgpu::ShaderSourceSPIRV spirv{};
    spirv.code = reinterpret_cast<const uint32_t*>(code);
    spirv.codeSize = uint32_t(bytes / sizeof(uint32_t));

    wgpu::ShaderModuleDescriptor desc{};
    desc.nextInChain = &spirv;
    desc.label = label;
    return device.CreateShaderModule(&desc);
}

void write_color(float* out, Color c, float opacity) {
    const float a = (float(c.a) / 255.0f) * opacity;
    out[0] = (float(c.r) / 255.0f) * a;
    out[1] = (float(c.g) / 255.0f) * a;
    out[2] = (float(c.b) / 255.0f) * a;
    out[3] = a;
}

void write_clip(float* out, const Rect& clip, bool has_clip) {
    if (!has_clip) {
        out[0] = out[1] = out[2] = out[3] = 0.0f;
        return;
    }
    out[0] = clip.x;
    out[1] = clip.y;
    out[2] = clip.w;
    out[3] = clip.h;
}

bool project_quad(float q0[4], float q1[4], float qw[4], const Rect& r, const Mat4& m) {
    const float xs[4] = {r.x, r.x + r.w, r.x + r.w, r.x};
    const float ys[4] = {r.y, r.y, r.y + r.h, r.y + r.h};
    float px[4], py[4], pw[4];
    for (int i = 0; i < 4; ++i) {
        const Point3 p = transform_point(m, xs[i], ys[i], 0.0f);
        if (p.w <= 0.0001f) return false;
        const float inv = 1.0f / p.w;
        px[i] = p.x * inv;
        py[i] = p.y * inv;
        pw[i] = p.w;
    }
    q0[0] = px[0]; q0[1] = py[0]; q0[2] = px[1]; q0[3] = py[1];
    q1[0] = px[2]; q1[1] = py[2]; q1[2] = px[3]; q1[3] = py[3];
    qw[0] = pw[0]; qw[1] = pw[1]; qw[2] = pw[2]; qw[3] = pw[3];
    return true;
}

void write_clip_path_fields(float box[4], float a[4], float b[4], float c[4],
                            float p0[4], float p1[4], float p2[4],
                            const ClipPath& path, const Rect& node_box) {
    a[0] = 0.0f;
    if (!path.enabled()) return;
    const ResolvedClipPath cp = resolve_clip_path(path, node_box.w, node_box.h);
    box[0] = node_box.x; box[1] = node_box.y; box[2] = node_box.w; box[3] = node_box.h;
    switch (cp.kind) {
    case ClipPathKind::None: a[0] = 0.0f; break;
    case ClipPathKind::Inset:
        a[0] = 1.0f;
        b[1] = cp.inset[3]; b[2] = cp.inset[0];
        b[3] = cp.inset[1]; c[0] = cp.inset[2];
        break;
    case ClipPathKind::Circle:
        a[0] = 2.0f;
        a[1] = cp.cx; a[2] = cp.cy; a[3] = cp.rx;
        b[0] = cp.rx;
        break;
    case ClipPathKind::Ellipse:
        a[0] = 3.0f;
        a[1] = cp.cx; a[2] = cp.cy; a[3] = cp.rx;
        b[0] = cp.ry;
        break;
    case ClipPathKind::Polygon: {
        a[0] = 4.0f;
        const int count = std::min(cp.point_count, 6);
        c[1] = float(count);
        const float pts[12] = {};
        (void)pts;
        float flat[12]{};
        for (int i = 0; i < count; ++i) {
            flat[i * 2] = cp.points[i * 2];
            flat[i * 2 + 1] = cp.points[i * 2 + 1];
        }
        p0[0] = flat[0]; p0[1] = flat[1]; p0[2] = flat[2]; p0[3] = flat[3];
        p1[0] = flat[4]; p1[1] = flat[5]; p1[2] = flat[6]; p1[3] = flat[7];
        p2[0] = flat[8]; p2[1] = flat[9]; p2[2] = flat[10]; p2[3] = flat[11];
        break;
    }
    }
}

void write_gradient_fields(float from[4], float to[4], float axis[4],
                           float mid0[4], float mid1[4], float pos[4], float info[4],
                           const Gradient& g, float alpha) {
    Color stops[4] = {};
    float positions[4] = {0.0f, 1.0f, 0.0f, 0.0f};
    int count = 2;
    if (g.stop_count >= 2 && g.stops[0].color.a + g.stops[1].color.a > 0) {
        count = std::min(g.stop_count, 4);
        for (int i = 0; i < count; ++i) {
            stops[i] = g.stops[i].color;
            positions[i] = g.stops[i].has_position ? g.stops[i].position
                                                    : float(i) / float(count - 1);
        }
    } else {
        stops[0] = g.from;
        stops[1] = g.to;
        positions[0] = 0.0f;
        positions[1] = 1.0f;
    }
    const bool radial = g.kind == GradientKind::Radial;
    Color q0 = stops[0], q1 = stops[count - 1], m0 = stops[count > 2 ? 1 : 0],
          m1 = stops[count > 3 ? 2 : count - 1];
    if (count == 3) {
        q1 = stops[2];
        m0 = stops[1];
        pos[0] = positions[0]; pos[1] = positions[1]; pos[2] = positions[2]; pos[3] = positions[2];
        // shader 3-stop path: p.x start, p.y mid, p.z end
    } else if (count == 4) {
        pos[0] = positions[0]; pos[1] = positions[1]; pos[2] = positions[2]; pos[3] = positions[3];
    } else {
        pos[0] = positions[0]; pos[1] = positions[1]; pos[2] = positions[1]; pos[3] = positions[1];
    }
    write_color(from, q0, alpha);
    write_color(to, q1, alpha);
    write_color(mid0, m0, alpha);
    write_color(mid1, m1, alpha);
    info[0] = radial ? 1.0f : 0.0f;
    info[1] = float(count);
    info[2] = 0.0f;
    info[3] = 0.0f;
    if (radial) {
        axis[0] = g.radial_cx / 100.0f;
        axis[1] = g.radial_cy / 100.0f;
        axis[2] = g.radial_rx / 100.0f;
        axis[3] = g.radial_ry / 100.0f;
    } else {
        const float rad = g.angle * 3.14159265358979323846f / 180.0f;
        axis[0] = std::cos(rad);
        axis[1] = std::sin(rad);
        // Keep the border-gradient axis (zw) intact.
    }
}

inline uint64_t mix64(uint64_t v) {
    v ^= v >> 30;
    v *= 0xbf58476d1ce4e5b9ull;
    v ^= v >> 27;
    v *= 0x94d049bb133111ebull;
    v ^= v >> 31;
    return v;
}

inline uint32_t float_bits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, sizeof(u));
    return u;
}

// Position term of the node hash: folded in by XOR so the paint-invariant
// part can be recovered (hash ^ pos_key) anywhere a snapshot entry is kept.
inline uint64_t pos_key(float x, float y, float scroll_x, float scroll_y) {
    return mix64(uint64_t(float_bits(x)) | (uint64_t(float_bits(y)) << 32)) ^
           mix64(uint64_t(float_bits(scroll_x)) | (uint64_t(float_bits(scroll_y)) << 32));
}

float snap_pixel(float value, float scale) {
    if (scale <= 0.0f) return value;
    return std::round(value * scale) / scale;
}

struct BezierPt {
    float x = 0.0f, y = 0.0f;
};

// Quadratic-bezier smoothing of a closed outline (Monaco/Innerta selection
// style): each sharp corner becomes a curve pulled within `radius` of the
// vertex. Vertex dedup mirrors the original selection code (0.1px on the
// input, exact on the smoothed outline) so near-duplicate corners do not
// deform the curve.
std::vector<BezierPt> bezier_outline(std::vector<BezierPt> verts, float radius) {
    {
        std::vector<BezierPt> cleaned;
        cleaned.reserve(verts.size());
        for (const auto& v : verts) {
            if (cleaned.empty()) { cleaned.push_back(v); continue; }
            float dx = cleaned.back().x - v.x, dy = cleaned.back().y - v.y;
            if (std::sqrt(dx * dx + dy * dy) > 0.1f) cleaned.push_back(v);
        }
        if (cleaned.size() > 1) {
            float dx = cleaned.back().x - cleaned.front().x;
            float dy = cleaned.back().y - cleaned.front().y;
            if (std::sqrt(dx * dx + dy * dy) <= 0.1f) cleaned.pop_back();
        }
        verts.swap(cleaned);
    }
    std::vector<BezierPt> poly;
    const size_t n = verts.size();
    if (n < 3) return poly;
    if (radius <= 0.0f) return verts;
    std::vector<BezierPt> startPoints(n), endPoints(n);
    for (size_t i = 0; i < n; ++i) {
        BezierPt v = verts[i];
        BezierPt prev = verts[(i + n - 1) % n];
        BezierPt next = verts[(i + 1) % n];
        float dx1 = prev.x - v.x, dy1 = prev.y - v.y;
        float len1 = std::sqrt(dx1 * dx1 + dy1 * dy1);
        float dx2 = next.x - v.x, dy2 = next.y - v.y;
        float len2 = std::sqrt(dx2 * dx2 + dy2 * dy2);
        float u1x = len1 > 0 ? dx1 / len1 : 0.0f;
        float u1y = len1 > 0 ? dy1 / len1 : 0.0f;
        float u2x = len2 > 0 ? dx2 / len2 : 0.0f;
        float u2y = len2 > 0 ? dy2 / len2 : 0.0f;
        float minLen = std::min(len1, len2);
        float limit = std::min(radius, minLen / 2.0f);
        startPoints[i] = {v.x + u1x * limit, v.y + u1y * limit};
        endPoints[i] = {v.x + u2x * limit, v.y + u2y * limit};
    }
    poly.reserve(n * 10);
    poly.push_back(endPoints[0]);
    auto addBezier = [&](BezierPt p0, BezierPt ctrl, BezierPt p1) {
        const int segs = 8;
        for (int s = 1; s <= segs; ++s) {
            float tt = float(s) / float(segs);
            float u = 1.0f - tt;
            float x = u * u * p0.x + 2.0f * u * tt * ctrl.x + tt * tt * p1.x;
            float y = u * u * p0.y + 2.0f * u * tt * ctrl.y + tt * tt * p1.y;
            poly.push_back({x, y});
        }
    };
    for (size_t i = 1; i < n; ++i) {
        poly.push_back(startPoints[i]);
        addBezier(startPoints[i], verts[i], endPoints[i]);
    }
    poly.push_back(startPoints[0]);
    addBezier(startPoints[0], verts[0], endPoints[0]);

    std::vector<BezierPt> cleaned;
    for (const auto& v : poly) {
        if (cleaned.empty()) { cleaned.push_back(v); continue; }
        float dx = cleaned.back().x - v.x, dy = cleaned.back().y - v.y;
        if (dx * dx + dy * dy > 1e-6f) cleaned.push_back(v);
    }
    if (cleaned.size() > 2) {
        float dx = cleaned.back().x - cleaned.front().x;
        float dy = cleaned.back().y - cleaned.front().y;
        if (dx * dx + dy * dy <= 1e-6f) cleaned.pop_back();
    }
    poly.swap(cleaned);
    return poly;
}

// Sutherland-Hodgman clip of a closed outline against an axis-aligned rect.
void clip_outline(std::vector<BezierPt>& poly, const Rect& clip) {
    if (poly.size() < 3) return;
    auto inside = [&](const BezierPt& pt, int edge) {
        switch (edge) {
            case 0: return pt.x >= clip.x;
            case 1: return pt.x <= clip.x + clip.w;
            case 2: return pt.y >= clip.y;
            default: return pt.y <= clip.y + clip.h;
        }
    };
    auto intersect = [&](const BezierPt& a, const BezierPt& b, int edge) {
        float tt = 0.0f;
        switch (edge) {
            case 0: tt = (clip.x - a.x) / (b.x - a.x); break;
            case 1: tt = (clip.x + clip.w - a.x) / (b.x - a.x); break;
            case 2: tt = (clip.y - a.y) / (b.y - a.y); break;
            default: tt = (clip.y + clip.h - a.y) / (b.y - a.y); break;
        }
        return BezierPt{a.x + (b.x - a.x) * tt, a.y + (b.y - a.y) * tt};
    };
    for (int edge = 0; edge < 4; ++edge) {
        std::vector<BezierPt> out;
        const size_t m = poly.size();
        for (size_t i = 0; i < m; ++i) {
            const BezierPt cur = poly[i];
            const BezierPt prev = poly[(i + m - 1) % m];
            const bool cur_in = inside(cur, edge);
            const bool prev_in = inside(prev, edge);
            if (cur_in != prev_in) out.push_back(intersect(prev, cur, edge));
            if (cur_in) out.push_back(cur);
        }
        poly.swap(out);
        if (poly.size() < 3) return;
    }
}

// Fills a closed outline (bezier-smoothed by `radius`, clipped to `clip`
// when set) with antialiased boundary triangles appended to `tris`
// (9 floats per vertex: position, straight RGBA, edge-mask triple).
void emit_filled_polygon(const std::vector<BezierPt>& verts, float radius,
                         float r, float g, float b, float a,
                         const Rect& clip, bool has_clip,
                         std::vector<float>& tris) {
    std::vector<BezierPt> poly = bezier_outline(verts, radius);
    if (std::getenv("BAMBOO_SEL_DEBUG")) {
        float mnx = 1e9f, mny = 1e9f, mxx = -1e9f, mxy = -1e9f;
        for (const auto& pt : poly) {
            mnx = std::min(mnx, pt.x); mny = std::min(mny, pt.y);
            mxx = std::max(mxx, pt.x); mxy = std::max(mxy, pt.y);
        }
        std::fprintf(stderr, "[selpoly] verts=%zu poly=%zu bbox=%.0f,%.0f %.0fx%.0f\n",
                     verts.size(), poly.size(), double(mnx), double(mny),
                     double(mxx - mnx), double(mxy - mny));
    }
    if (poly.size() < 3) return;
    if (has_clip) clip_outline(poly, clip);
    if (poly.size() < 3) return;
    std::vector<int> idx(poly.size());
    for (size_t i = 0; i < poly.size(); ++i) idx[i] = (int)i;
    auto cross = [&](const BezierPt& o, const BezierPt& aa, const BezierPt& bb) {
        return (aa.x - o.x) * (bb.y - o.y) - (aa.y - o.y) * (bb.x - o.x);
    };
    auto pointInTri = [&](const BezierPt& pt, const BezierPt& aa,
                          const BezierPt& bb, const BezierPt& cc) {
        float c1 = cross(aa, bb, pt);
        float c2 = cross(bb, cc, pt);
        float c3 = cross(cc, aa, pt);
        bool hasNeg = (c1 < 0) || (c2 < 0) || (c3 < 0);
        bool hasPos = (c1 > 0) || (c2 > 0) || (c3 > 0);
        return !(hasNeg && hasPos);
    };
    float sa = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
        size_t j = (i + 1) % poly.size();
        sa += poly[i].x * poly[j].y - poly[j].x * poly[i].y;
    }
    if (sa < 0) std::reverse(poly.begin(), poly.end());
    idx.resize(poly.size());
    for (size_t i = 0; i < poly.size(); ++i) idx[i] = (int)i;

    std::vector<std::array<BezierPt, 3>> collected;
    int guard = 0;
    const int maxGuard = (int)(poly.size() * poly.size() + 32);
    while (idx.size() > 3 && guard++ < maxGuard) {
        bool clipped = false;
        int nidx = (int)idx.size();
        for (int i = 0; i < nidx; ++i) {
            int i0 = idx[(i + nidx - 1) % nidx];
            int i1 = idx[i];
            int i2 = idx[(i + 1) % nidx];
            const BezierPt& pa = poly[i0];
            const BezierPt& pb = poly[i1];
            const BezierPt& pc = poly[i2];
            if (cross(pa, pb, pc) <= 1e-6f) continue;
            bool anyInside = false;
            for (int k = 0; k < nidx; ++k) {
                int ik = idx[k];
                if (ik == i0 || ik == i1 || ik == i2) continue;
                if (pointInTri(poly[ik], pa, pb, pc)) { anyInside = true; break; }
            }
            if (anyInside) continue;
            collected.push_back({pa, pb, pc});
            idx.erase(idx.begin() + i);
            clipped = true;
            break;
        }
        if (!clipped) {
            for (size_t i = 1; i + 1 < idx.size(); ++i) {
                collected.push_back({poly[idx[0]], poly[idx[i]], poly[idx[i + 1]]});
            }
            idx.clear();
            break;
        }
    }
    if (idx.size() == 3) {
        collected.push_back({poly[idx[0]], poly[idx[1]], poly[idx[2]]});
    }

    // Compute boundary edges: an edge is boundary if it appears in
    // exactly one collected triangle.
    auto edgeKey = [](const BezierPt& pa, const BezierPt& pb) {
        long long ax = (long long)(pa.x * 1000.0f), ay = (long long)(pa.y * 1000.0f);
        long long bx = (long long)(pb.x * 1000.0f), by = (long long)(pb.y * 1000.0f);
        if (ax > bx || (ax == bx && ay > by)) { std::swap(ax, bx); std::swap(ay, by); }
        return std::make_pair(std::make_pair(ax, ay), std::make_pair(bx, by));
    };
    std::map<std::pair<std::pair<long long, long long>, std::pair<long long, long long>>, int> edgeCount;
    for (const auto& tri : collected) {
        edgeCount[edgeKey(tri[0], tri[1])]++;
        edgeCount[edgeKey(tri[1], tri[2])]++;
        edgeCount[edgeKey(tri[2], tri[0])]++;
    }
    auto isBoundary = [&](const BezierPt& pa, const BezierPt& pb) {
        return edgeCount[edgeKey(pa, pb)] == 1;
    };

    // The tri pipeline blends (One, OneMinusSrcAlpha): RGB premultiplied.
    const float pr = r * a, pg = g * a, pb = b * a;
    for (const auto& tri : collected) {
        float m0 = isBoundary(tri[1], tri[2]) ? 1.0f : 0.0f;
        float m1 = isBoundary(tri[2], tri[0]) ? 1.0f : 0.0f;
        float m2 = isBoundary(tri[0], tri[1]) ? 1.0f : 0.0f;
        tris.push_back(tri[0].x); tris.push_back(tri[0].y); tris.push_back(pr); tris.push_back(pg); tris.push_back(pb); tris.push_back(a); tris.push_back(m0); tris.push_back(m1); tris.push_back(m2);
        tris.push_back(tri[1].x); tris.push_back(tri[1].y); tris.push_back(pr); tris.push_back(pg); tris.push_back(pb); tris.push_back(a); tris.push_back(m0); tris.push_back(m1); tris.push_back(m2);
        tris.push_back(tri[2].x); tris.push_back(tri[2].y); tris.push_back(pr); tris.push_back(pg); tris.push_back(pb); tris.push_back(a); tris.push_back(m0); tris.push_back(m1); tris.push_back(m2);
    }
}

wgpu::RenderPipeline make_pipeline(wgpu::Device device, wgpu::ShaderModule vertex,
                                   wgpu::ShaderModule fragment,
                                   wgpu::PipelineLayout layout, wgpu::TextureFormat format,
                                   bool blended, const char* label) {
    wgpu::BlendState blend{};
    blend.color.operation = wgpu::BlendOperation::Add;
    blend.color.srcFactor = wgpu::BlendFactor::One;
    blend.color.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
    blend.alpha.operation = wgpu::BlendOperation::Add;
    blend.alpha.srcFactor = wgpu::BlendFactor::One;
    blend.alpha.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;

    wgpu::ColorTargetState target{};
    target.format = format;
    // Opaque primitives write their colour directly: One/OneMinusSrcAlpha with
    // alpha 1 is the identity, so the blend unit can be skipped entirely.
    target.blend = blended ? &blend : nullptr;
    target.writeMask = wgpu::ColorWriteMask::All;

    wgpu::FragmentState fragment_state{};
    fragment_state.module = fragment;
    fragment_state.entryPoint = "fs_main";
    fragment_state.targetCount = 1;
    fragment_state.targets = &target;

    wgpu::RenderPipelineDescriptor desc{};
    desc.label = label;
    desc.layout = layout;
    desc.vertex.module = vertex;
    desc.vertex.entryPoint = "vs_main";
    desc.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    desc.multisample.count = 1;
    desc.fragment = &fragment_state;
    ++bench::counters().gpu_pipelines;
    return device.CreateRenderPipeline(&desc);
}

} // namespace

wgpu::BufferUsage buffer_usage(wgpu::BufferUsage a, wgpu::BufferUsage b) {
    return wgpu::BufferUsage(uint64_t(a) | uint64_t(b));
}

// SPIR-V blobs are generated at build time and available through
// BAMBOO_SPIRV=1. Measured with this Dawn build, the WGSL path is faster
// (SPIR-V is re-parsed and validated internally), so WGSL remains the default.
wgpu::ShaderModule make_wgsl(wgpu::Device device, const char* code, const char* label) {
    wgpu::ShaderSourceWGSL wgsl{};
    wgsl.code = code;
    wgpu::ShaderModuleDescriptor desc{};
    desc.nextInChain = &wgsl;
    desc.label = label;
    return device.CreateShaderModule(&desc);
}

namespace {

// True when the frame contains any enabled effect. Such frames always render
// the whole scene: a partial frame would let a backdrop effect read the
// retained texture instead of the real backdrop. Knowing this before the
// snapshot walk lets us skip the entire damage-tracking pass (DFS paths,
// per-node paint hashes, unordered_map churn) instead of paying for it and
// throwing the result away.
bool frame_has_custom_paint(const Frame& frame) {
    for (NodeId id = 0; id < frame.node_count(); ++id) {
        if (frame.node(id).custom_paint) return true;
    }
    return false;
}

bool frame_has_any_effect(const Frame& frame) {
    for (NodeId id = 0; id < frame.node_count(); ++id) {
        const Node& n = frame.node(id);
        if (n.style.effect.enabled()) return true;
        if (n.has_hover_style && n.hover_style->effect.enabled()) return true;
        if (n.style.scroll.enabled &&
            (n.style.scroll.thumb.liquid_glass || n.style.scroll.thumb.hover_liquid_glass ||
             n.style.scroll.track.liquid_glass)) {
            return true;
        }
    }
    return false;
}


// Keeps damage passes bounded without collapsing many disjoint changes into
// one full-screen bounding box: past `limit` rects, union each into a coarse
// viewport tile grid (at most 16 non-overlapping rects).
void cluster_damage_rects(std::vector<Rect>& rects, const Rect& bounds,
                          size_t limit = 40) {
    if (rects.size() <= limit) return;
    if (bounds.w <= 0.0f || bounds.h <= 0.0f) return;
    constexpr int kN = 8;
    Rect cells[kN * kN]{};
    bool used[kN * kN] = {};
    for (Rect r : rects) {
        const float x1 = std::max(bounds.x, r.x);
        const float y1 = std::max(bounds.y, r.y);
        const float x2 = std::min(bounds.x + bounds.w, r.x + r.w);
        const float y2 = std::min(bounds.y + bounds.h, r.y + r.h);
        if (x2 <= x1 || y2 <= y1) continue;
        int cx0 = int((x1 - bounds.x) / bounds.w * float(kN));
        int cy0 = int((y1 - bounds.y) / bounds.h * float(kN));
        int cx1 = int((x2 - bounds.x) / bounds.w * float(kN));
        int cy1 = int((y2 - bounds.y) / bounds.h * float(kN));
        cx0 = std::clamp(cx0, 0, kN - 1); cy0 = std::clamp(cy0, 0, kN - 1);
        cx1 = std::clamp(cx1, 0, kN - 1); cy1 = std::clamp(cy1, 0, kN - 1);
        for (int cy = cy0; cy <= cy1; ++cy) {
            for (int cx = cx0; cx <= cx1; ++cx) {
                const int idx = cy * kN + cx;
                if (!used[idx]) {
                    cells[idx] = r;
                    used[idx] = true;
                } else {
                    const Rect& a = cells[idx];
                    const float ux1 = std::min(a.x, r.x);
                    const float uy1 = std::min(a.y, r.y);
                    const float ux2 = std::max(a.x + a.w, r.x + r.w);
                    const float uy2 = std::max(a.y + a.h, r.y + r.h);
                    cells[idx] = Rect{ux1, uy1, ux2 - ux1, uy2 - uy1};
                }
            }
        }
    }
    rects.clear();
    for (int i = 0; i < kN * kN; ++i) {
        if (used[i]) rects.push_back(cells[i]);
    }
}

} // namespace

void Renderer::invalidate_frame_bind_groups() {
    m_rect_bind_group = wgpu::BindGroup();
    m_aa_bind_group = wgpu::BindGroup();
    m_text_bind_group = wgpu::BindGroup();
    m_image_bind_group = wgpu::BindGroup();
    m_tri_bind_group = wgpu::BindGroup();
    m_rect_bg_capacity = 0;
    m_text_bg_capacity = 0;
    m_image_bg_capacity = 0;
    m_image_bg_ready = false;
}

bool Renderer::init(wgpu::Device device, wgpu::Queue queue, wgpu::TextureFormat format,
                    wgpu::Instance instance) {
    m_instance = instance;
    m_device = device;
    m_queue = queue;
    m_format = format;
    m_allow_undefined_load =
        bool(device.HasFeature(wgpu::FeatureName::DawnAllowUndefinedLoadStoreOp));
    m_gpu = std::make_shared<bamboo::gpu::Device>(bamboo::gpu::bridge::wrap_wgpu_device(m_instance, device, queue, format));
    m_gpu_pipelines = m_gpu ? m_gpu->create_pipeline_cache() : nullptr;

    const bool use_spirv = std::getenv("BAMBOO_SPIRV") != nullptr;
    wgpu::ShaderModule rect_vs, rect_fs, text_vs, text_fs;
    wgpu::ShaderModule image_vs, image_fs, tri_vs, tri_fs;
    if (use_spirv) {
        // Tint emits one entry point per binary, so SPIR-V needs two modules.
        rect_vs = make_spirv(device, kRectVsSPIRV, sizeof(kRectVsSPIRV), "bamboo rect vs");
        rect_fs = make_spirv(device, kRectFsSPIRV, sizeof(kRectFsSPIRV), "bamboo rect fs");
        text_vs = make_spirv(device, kTextVsSPIRV, sizeof(kTextVsSPIRV), "bamboo text vs");
        text_fs = make_spirv(device, kTextFsSPIRV, sizeof(kTextFsSPIRV), "bamboo text fs");
        image_vs = make_spirv(device, kImageVsSPIRV, sizeof(kImageVsSPIRV), "bamboo image vs");
        image_fs = make_spirv(device, kImageFsSPIRV, sizeof(kImageFsSPIRV), "bamboo image fs");
        tri_vs = make_spirv(device, kTriVsSPIRV, sizeof(kTriVsSPIRV), "bamboo tri vs");
        tri_fs = make_spirv(device, kTriFsSPIRV, sizeof(kTriFsSPIRV), "bamboo tri fs");
        bench::counters().gpu_shader_modules += 8;
    } else {
        // WGSL modules carry both entry points: one compile per shader instead
        // of two. This is the default path and a measurable startup saving.
        rect_vs = rect_fs = make_wgsl(device, kRectWGSL, "bamboo rect");
        text_vs = text_fs = make_wgsl(device, kTextWGSL, "bamboo text");
        image_vs = image_fs = make_wgsl(device, kImageWGSL, "bamboo image");
        tri_vs = tri_fs = make_wgsl(device, kTriWGSL, "bamboo tri");
        bench::counters().gpu_shader_modules += 4;
    }
    m_rect_shader = rect_vs;
    m_text_shader = text_vs;
    m_image_shader = image_vs;
    m_tri_shader = tri_vs;

    // ── rect bind group layout ──────────────────────────────────────────────
    wgpu::BindGroupLayoutEntry rect_entries[2]{};
    rect_entries[0].binding = 0;
    rect_entries[0].visibility = stages(wgpu::ShaderStage::Vertex, wgpu::ShaderStage::Fragment);
    rect_entries[0].buffer.type = wgpu::BufferBindingType::Uniform;
    rect_entries[0].buffer.minBindingSize = 16;
    rect_entries[1].binding = 1;
    // Instance data is read by the vertex shader only: the fragment shader
    // receives the fields as flat varyings.
    // Clip-path geometry is read in the fragment shader only for nodes that
    // enable clip-path (guarded by a varying flag), so ordinary rects pay no
    // storage traffic while staying within WebGPU vertex-output limits.
    rect_entries[1].visibility = stages(wgpu::ShaderStage::Vertex, wgpu::ShaderStage::Fragment);
    rect_entries[1].buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;

    wgpu::BindGroupLayoutDescriptor rect_layout_desc{};
    rect_layout_desc.entryCount = 2;
    rect_layout_desc.entries = rect_entries;
    m_rect_layout = device.CreateBindGroupLayout(&rect_layout_desc);

    // ── text bind group layout ──────────────────────────────────────────────
    wgpu::BindGroupLayoutEntry text_entries[6]{};
    text_entries[0].binding = 0;
    text_entries[0].visibility = stages(wgpu::ShaderStage::Vertex, wgpu::ShaderStage::Fragment);
    text_entries[0].buffer.type = wgpu::BufferBindingType::Uniform;
    text_entries[0].buffer.minBindingSize = 16;
    text_entries[1].binding = 1;
    text_entries[1].visibility = wgpu::ShaderStage::Vertex;
    text_entries[1].buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
    text_entries[2].binding = 2;
    text_entries[2].visibility = wgpu::ShaderStage::Fragment;
    text_entries[2].texture.sampleType = wgpu::TextureSampleType::Float;
    text_entries[2].texture.viewDimension = wgpu::TextureViewDimension::e2D;
    text_entries[3].binding = 3;
    text_entries[3].visibility = wgpu::ShaderStage::Fragment;
    text_entries[3].sampler.type = wgpu::SamplerBindingType::Filtering;
    text_entries[4].binding = 4;
    text_entries[4].visibility = wgpu::ShaderStage::Fragment;
    text_entries[4].buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
    text_entries[5].binding = 5;
    text_entries[5].visibility = wgpu::ShaderStage::Fragment;
    text_entries[5].buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;

    wgpu::BindGroupLayoutDescriptor text_layout_desc{};
    text_layout_desc.entryCount = 6;
    text_layout_desc.entries = text_entries;
    m_text_layout = device.CreateBindGroupLayout(&text_layout_desc);

    // ── image (RGBA icon) bind group layout ─────────────────────────────────
    wgpu::BindGroupLayoutEntry image_entries[4]{};
    image_entries[0].binding = 0;
    image_entries[0].visibility = stages(wgpu::ShaderStage::Vertex, wgpu::ShaderStage::Fragment);
    image_entries[0].buffer.type = wgpu::BufferBindingType::Uniform;
    image_entries[0].buffer.minBindingSize = 16;
    image_entries[1].binding = 1;
    image_entries[1].visibility = wgpu::ShaderStage::Vertex;
    image_entries[1].buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
    image_entries[2].binding = 2;
    image_entries[2].visibility = wgpu::ShaderStage::Fragment;
    image_entries[2].texture.sampleType = wgpu::TextureSampleType::Float;
    image_entries[2].texture.viewDimension = wgpu::TextureViewDimension::e2D;
    image_entries[3].binding = 3;
    image_entries[3].visibility = wgpu::ShaderStage::Fragment;
    image_entries[3].sampler.type = wgpu::SamplerBindingType::Filtering;

    wgpu::BindGroupLayoutDescriptor image_layout_desc{};
    image_layout_desc.entryCount = 4;
    image_layout_desc.entries = image_entries;
    m_image_layout = device.CreateBindGroupLayout(&image_layout_desc);

    // ── pipeline layouts ────────────────────────────────────────────────────
    wgpu::PipelineLayoutDescriptor rect_pl{};
    rect_pl.bindGroupLayoutCount = 1;
    rect_pl.bindGroupLayouts = &m_rect_layout;
    m_rect_pipeline_layout = device.CreatePipelineLayout(&rect_pl);

    wgpu::PipelineLayoutDescriptor text_pl{};
    text_pl.bindGroupLayoutCount = 1;
    text_pl.bindGroupLayouts = &m_text_layout;
    m_text_pipeline_layout = device.CreatePipelineLayout(&text_pl);

    wgpu::PipelineLayoutDescriptor image_pl{};
    image_pl.bindGroupLayoutCount = 1;
    image_pl.bindGroupLayouts = &m_image_layout;
    m_image_pipeline_layout = device.CreatePipelineLayout(&image_pl);

    // tri bind group layout (uniform only)
    wgpu::BindGroupLayoutEntry tri_entry{};
    tri_entry.binding = 0;
    tri_entry.visibility = stages(wgpu::ShaderStage::Vertex, wgpu::ShaderStage::Fragment);
    tri_entry.buffer.type = wgpu::BufferBindingType::Uniform;
    tri_entry.buffer.minBindingSize = 16;
    wgpu::BindGroupLayoutDescriptor tri_bgl_desc{};
    tri_bgl_desc.entryCount = 1;
    tri_bgl_desc.entries = &tri_entry;
    m_tri_layout = device.CreateBindGroupLayout(&tri_bgl_desc);

    wgpu::PipelineLayoutDescriptor tri_pl{};
    tri_pl.bindGroupLayoutCount = 1;
    tri_pl.bindGroupLayouts = &m_tri_layout;
    m_tri_pipeline_layout = device.CreatePipelineLayout(&tri_pl);

    // Instanced analytic-AA shapes: shared WGSL contract (uniforms + storage).
    m_aa_shader = make_wgsl(device, bamboo::assets::builtin_instanced_shapes_wgsl().data(),
                            "bamboo instanced shapes");
    {
        wgpu::BindGroupLayoutEntry aa_entries[2]{};
        aa_entries[0].binding = 0;
        aa_entries[0].visibility = stages(wgpu::ShaderStage::Vertex, wgpu::ShaderStage::Fragment);
        aa_entries[0].buffer.type = wgpu::BufferBindingType::Uniform;
        aa_entries[0].buffer.minBindingSize = 16;
        aa_entries[1].binding = 1;
        aa_entries[1].visibility = stages(wgpu::ShaderStage::Vertex, wgpu::ShaderStage::Fragment);
        aa_entries[1].buffer.type = wgpu::BufferBindingType::ReadOnlyStorage;
        wgpu::BindGroupLayoutDescriptor aa_layout_desc{};
        aa_layout_desc.entryCount = 2;
        aa_layout_desc.entries = aa_entries;
        m_aa_layout = device.CreateBindGroupLayout(&aa_layout_desc);
        wgpu::PipelineLayoutDescriptor aa_pl{};
        aa_pl.bindGroupLayoutCount = 1;
        aa_pl.bindGroupLayouts = &m_aa_layout;
        wgpu::PipelineLayoutDescriptor keep{aa_pl};
        m_aa_pipeline_layout = device.CreatePipelineLayout(&keep);
        wgpu::BlendState aa_blend{};
        aa_blend.color.operation = wgpu::BlendOperation::Add;
        aa_blend.color.srcFactor = wgpu::BlendFactor::One;
        aa_blend.color.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
        aa_blend.alpha.operation = wgpu::BlendOperation::Add;
        aa_blend.alpha.srcFactor = wgpu::BlendFactor::One;
        aa_blend.alpha.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
        wgpu::ColorTargetState aa_target{};
        aa_target.format = format;
        aa_target.blend = &aa_blend;
        aa_target.writeMask = wgpu::ColorWriteMask::All;
        wgpu::FragmentState aa_fs{};
        aa_fs.module = m_aa_shader;
        aa_fs.entryPoint = "fs_main";
        aa_fs.targetCount = 1;
        aa_fs.targets = &aa_target;
        wgpu::RenderPipelineDescriptor aa_desc{};
        aa_desc.label = "bamboo instanced shapes pipeline";
        aa_desc.layout = m_aa_pipeline_layout;
        aa_desc.vertex.module = m_aa_shader;
        aa_desc.vertex.entryPoint = "vs_main";
        aa_desc.vertex.bufferCount = 0;
        aa_desc.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        aa_desc.multisample.count = 1;
        aa_desc.fragment = &aa_fs;
        m_aa_pipeline = device.CreateRenderPipeline(&aa_desc);
    }

    // tri pipeline (vertex buffer: pos float2 + color float4)
    {
        wgpu::VertexAttribute attrs[3]{};
        attrs[0].format = wgpu::VertexFormat::Float32x2;
        attrs[0].offset = 0;
        attrs[0].shaderLocation = 0;
        attrs[1].format = wgpu::VertexFormat::Float32x4;
        attrs[1].offset = 8;
        attrs[1].shaderLocation = 1;
        attrs[2].format = wgpu::VertexFormat::Float32x3;
        attrs[2].offset = 24;
        attrs[2].shaderLocation = 2;
        wgpu::VertexBufferLayout vbl{};
        vbl.arrayStride = 36;
        vbl.stepMode = wgpu::VertexStepMode::Vertex;
        vbl.attributeCount = 3;
        vbl.attributes = attrs;
        wgpu::BlendState blend{};
        blend.color.operation = wgpu::BlendOperation::Add;
        blend.color.srcFactor = wgpu::BlendFactor::One;
        blend.color.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
        blend.alpha.operation = wgpu::BlendOperation::Add;
        blend.alpha.srcFactor = wgpu::BlendFactor::One;
        blend.alpha.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
        wgpu::ColorTargetState target{};
        target.format = format;
        target.blend = &blend;
        target.writeMask = wgpu::ColorWriteMask::All;
        wgpu::FragmentState fs{};
        fs.module = tri_fs;
        fs.entryPoint = "fs_main";
        fs.targetCount = 1;
        fs.targets = &target;
        wgpu::RenderPipelineDescriptor desc{};
        desc.label = "bamboo tri pipeline";
        desc.layout = m_tri_pipeline_layout;
        desc.vertex.module = tri_vs;
        desc.vertex.entryPoint = "vs_main";
        desc.vertex.bufferCount = 1;
        desc.vertex.buffers = &vbl;
        desc.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        desc.multisample.count = 1;
        desc.fragment = &fs;
        m_tri_pipeline = device.CreateRenderPipeline(&desc);
    }


    m_rect_pipeline = make_pipeline(device, rect_vs, rect_fs, m_rect_pipeline_layout, format,
                                    true, "bamboo rect pipeline");
    m_rect_opaque_pipeline =
        make_pipeline(device, rect_vs, rect_fs, m_rect_pipeline_layout, format, false,
                      "bamboo rect opaque pipeline");
    m_text_pipeline = make_pipeline(device, text_vs, text_fs, m_text_pipeline_layout, format,
                                    true, "bamboo text pipeline");
    m_image_pipeline = make_pipeline(device, image_vs, image_fs, m_image_pipeline_layout,
                                     format, true, "bamboo image pipeline");

    // ── global uniform ──────────────────────────────────────────────────────
    wgpu::BufferDescriptor uniform_desc{};
    uniform_desc.label = "bamboo globals";
    uniform_desc.size = 16;
    uniform_desc.usage = buffer_usage(wgpu::BufferUsage::Uniform, wgpu::BufferUsage::CopyDst);
    m_uniform = device.CreateBuffer(&uniform_desc);

    // Placeholder buffers so bind groups are always valid.
    wgpu::BufferDescriptor dummy{};
    dummy.size = kRectStride;
    dummy.usage = buffer_usage(wgpu::BufferUsage::Storage, wgpu::BufferUsage::CopyDst);
    m_rect_buffer = device.CreateBuffer(&dummy);
    m_rect_capacity = dummy.size;

    dummy.size = kGlyphStride;
    m_glyph_buffer = device.CreateBuffer(&dummy);
    m_glyph_capacity = dummy.size;

    // Text gradients live in a small storage buffer indexed by glyph.
    wgpu::BufferDescriptor grad_desc{};
    grad_desc.label = "bamboo text gradients";
    grad_desc.size = 8192;
    grad_desc.usage = buffer_usage(wgpu::BufferUsage::Storage, wgpu::BufferUsage::CopyDst);
    m_text_gradient_buffer = device.CreateBuffer(&grad_desc);
    m_text_gradient_capacity = grad_desc.size;
    m_text_gradients.reserve(64u * 32u);
    wgpu::BufferDescriptor grad_stop_desc{};
    grad_stop_desc.label = "bamboo text gradient stops";
    grad_stop_desc.size = 8192;
    grad_stop_desc.usage = buffer_usage(wgpu::BufferUsage::Storage, wgpu::BufferUsage::CopyDst);
    m_text_gradient_stop_buffer = m_device.CreateBuffer(&grad_stop_desc);
    m_text_gradient_stop_capacity = grad_stop_desc.size;
    m_text_gradient_stops.reserve(64u * 128u);

    dummy.size = kImageStride;
    m_image_buffer = device.CreateBuffer(&dummy);
    m_image_capacity = dummy.size;

    dummy.size = 24 * 1024;
    dummy.usage = buffer_usage(wgpu::BufferUsage::Vertex, wgpu::BufferUsage::CopyDst);
    m_tri_buffer = device.CreateBuffer(&dummy);
    m_tri_capacity = dummy.size;
    bench::counters().gpu_buffers += 5;

    if (!m_atlas.init(device, queue, 2048)) {
        BAMBOO_ERROR("Renderer: glyph atlas init failed");
        return false;
    }
    // The icon atlas is created lazily by ensure_icon_atlas() on first use.
    if (!m_image_cache.init(device, queue)) {
        BAMBOO_ERROR("Renderer: image cache init failed");
        return false;
    }

    m_rects.reserve(2048);
    m_glyphs.reserve(4096);
    m_images.reserve(256);
    m_rasters.reserve(64);
    m_raster_images.reserve(64);

    // Effect pipelines (blur/vibrancy/grain/beam/pyramid/composite) are
    // created lazily by ensure_effect_pipelines() on the first effect or
    // partial-blit fallback, so a plain app start does not compile them.
    return bool(m_rect_pipeline) && bool(m_rect_opaque_pipeline) && bool(m_text_pipeline) &&
           bool(m_image_pipeline) && bool(m_tri_pipeline) && bool(m_aa_pipeline);
}

bool Renderer::ensure_icon_atlas() {
    if (m_icon_atlas_ready) return true;
    // 1024 instead of 2048: 4 MB of RGBA instead of 16 MB. If a heavy icon set
    // fills it, IconAtlas flushes and re-packs instead of growing.
    m_icon_atlas_ready = m_icon_atlas.init(m_device, m_queue, 1024);
    if (!m_icon_atlas_ready) {
        BAMBOO_ERROR("Renderer: icon atlas init failed");
    }
    // The image bind group binds the icon atlas view: rebuild it lazily.
    m_image_bind_group = wgpu::BindGroup();
    m_image_bg_ready = false;
    return m_icon_atlas_ready;
}

void Renderer::ensure_buffers(size_t rect_count, size_t glyph_count, size_t image_count,
                              size_t tri_vertex_count, size_t aa_instance_count) {
    const uint64_t rect_bytes = std::max<uint64_t>(kRectStride, rect_count * kRectStride);
    if (rect_bytes > m_rect_capacity) {
        uint64_t size = m_rect_capacity;
        while (size < rect_bytes) size *= 2;

        wgpu::BufferDescriptor desc{};
        desc.label = "bamboo rect instances";
        desc.size = size;
        desc.usage = buffer_usage(wgpu::BufferUsage::Storage, wgpu::BufferUsage::CopyDst);
        m_rect_buffer = m_device.CreateBuffer(&desc);
        m_rect_capacity = size;
        m_rect_bind_group = wgpu::BindGroup();
    }

    const uint64_t glyph_bytes = std::max<uint64_t>(kGlyphStride, glyph_count * kGlyphStride);
    if (glyph_bytes > m_glyph_capacity) {
        uint64_t size = m_glyph_capacity;
        while (size < glyph_bytes) size *= 2;

        wgpu::BufferDescriptor desc{};
        desc.label = "bamboo glyph instances";
        desc.size = size;
        desc.usage = buffer_usage(wgpu::BufferUsage::Storage, wgpu::BufferUsage::CopyDst);
        m_glyph_buffer = m_device.CreateBuffer(&desc);
        m_glyph_capacity = size;
        m_text_bind_group = wgpu::BindGroup();
    }

    const uint64_t image_bytes = std::max<uint64_t>(kImageStride, image_count * kImageStride);
    if (image_bytes > m_image_capacity) {
        uint64_t size = m_image_capacity;
        while (size < image_bytes) size *= 2;

        wgpu::BufferDescriptor desc{};
        desc.label = "bamboo image instances";
        desc.size = size;
        desc.usage = buffer_usage(wgpu::BufferUsage::Storage, wgpu::BufferUsage::CopyDst);
        m_image_buffer = m_device.CreateBuffer(&desc);
        m_image_capacity = size;
        m_image_bind_group = wgpu::BindGroup();
        m_image_bg_ready = false;
    }

    const uint64_t tri_bytes = std::max<uint64_t>(36, tri_vertex_count * 36);
    if (tri_bytes > m_tri_capacity) {
        uint64_t size = m_tri_capacity ? m_tri_capacity : 24 * 1024;
        while (size < tri_bytes) size *= 2;

        wgpu::BufferDescriptor desc{};
        desc.label = "bamboo tri vertices";
        desc.size = size;
        desc.usage = buffer_usage(wgpu::BufferUsage::Vertex, wgpu::BufferUsage::CopyDst);
        m_tri_buffer = m_device.CreateBuffer(&desc);
        m_tri_capacity = size;
    }

    const uint64_t aa_bytes = std::max<uint64_t>(
        bamboo::gpu::kAaInstanceBytes,
        uint64_t(aa_instance_count) * bamboo::gpu::kAaInstanceBytes);
    if (aa_instance_count > 0 && aa_bytes > m_aa_capacity) {
        uint64_t size = m_aa_capacity ? m_aa_capacity : 64u * bamboo::gpu::kAaInstanceBytes;
        while (size < aa_bytes) size *= 2;
        wgpu::BufferDescriptor desc{};
        desc.label = "bamboo instanced shapes";
        desc.size = size;
        desc.usage = buffer_usage(wgpu::BufferUsage::Storage, wgpu::BufferUsage::CopyDst);
        m_aa_buffer = m_device.CreateBuffer(&desc);
        m_aa_capacity = size;
        m_aa_bind_group = wgpu::BindGroup();
    }
}

bool Renderer::ensure_scene(uint32_t width, uint32_t height) {
    if (width == 0 || height == 0) return false;
    if (m_scene && m_scene_w == width && m_scene_h == height) return true;

    wgpu::TextureDescriptor desc{};
    desc.label = "bamboo scene";
    desc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding |
                 wgpu::TextureUsage::CopySrc | wgpu::TextureUsage::CopyDst;
    desc.dimension = wgpu::TextureDimension::e2D;
    desc.size = {width, height, 1};
    desc.format = m_format;
    desc.mipLevelCount = 1;
    desc.sampleCount = 1;
    m_scene = m_device.CreateTexture(&desc);
    if (!m_scene) return false;
    m_scene_view = m_scene.CreateView();
    m_scene_w = width;
    m_scene_h = height;
    // Blur scratch targets are sized to the effect region, not the scene
    // target, so they stay valid across resizes. They are pooled and capped
    // in acquire_blur_target(); resize no longer thrashes every texture.
    return true;
}

Renderer::BlurTarget& Renderer::acquire_blur_target(uint32_t w, uint32_t h, uint32_t down) {
    for (BlurTarget& target : m_blur_targets) {
        if (!target.in_use && target.w == w && target.h == h && target.down == down) {
            target.in_use = true;
            return target;
        }
    }
    // Bounded pool: animated or resizing effects can introduce a new region
    // size every frame. Keep a small working set and evict an unused target
    // instead of accumulating dozens of full-res texture bundles forever.
    constexpr size_t kMaxBlurTargets = 8;
    if (m_blur_targets.size() >= kMaxBlurTargets) {
        for (size_t i = 0; i < m_blur_targets.size(); ++i) {
            if (!m_blur_targets[i].in_use) {
                m_blur_targets.erase(m_blur_targets.begin() + std::ptrdiff_t(i));
                break;
            }
        }
    }

    BlurTarget target;
    target.w = w;
    target.h = h;
    target.down = down;
    target.in_use = true;
    wgpu::TextureDescriptor desc{};
    desc.label = "bamboo blur scratch";
    desc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding |
                 wgpu::TextureUsage::CopyDst | wgpu::TextureUsage::CopySrc;
    desc.dimension = wgpu::TextureDimension::e2D;
    desc.size = {w, h, 1};
    desc.format = m_format;
    desc.mipLevelCount = 1;
    desc.sampleCount = 1;
    target.a = m_device.CreateTexture(&desc);
    desc.size = {(w + down - 1) / down, (h + down - 1) / down, 1};
    target.b = m_device.CreateTexture(&desc);
    target.c = m_device.CreateTexture(&desc);
    target.a_view = target.a.CreateView();
    target.b_view = target.b.CreateView();
    target.c_view = target.c.CreateView();

    // Compute box-blur ping-pong pair, RGBA8 so it can be a storage texture.
    wgpu::TextureDescriptor storage_desc{};
    storage_desc.label = "bamboo box blur scratch";
    storage_desc.usage = wgpu::TextureUsage::StorageBinding | wgpu::TextureUsage::TextureBinding;
    storage_desc.dimension = wgpu::TextureDimension::e2D;
    storage_desc.size = desc.size;
    storage_desc.format = wgpu::TextureFormat::RGBA8Unorm;
    storage_desc.mipLevelCount = 1;
    storage_desc.sampleCount = 1;
    target.d = m_device.CreateTexture(&storage_desc);
    target.e = m_device.CreateTexture(&storage_desc);
    target.d_view = target.d.CreateView();
    target.e_view = target.e.CreateView();
    target.d_storage = target.d.CreateView();
    target.e_storage = target.e.CreateView();
    m_blur_targets.push_back(std::move(target));
    return m_blur_targets.back();
}

uint32_t Renderer::effect_param_slot() {
    // Uniform offsets must respect minUniformBufferOffsetAlignment (256).
    constexpr uint32_t kSlot = 256;
    const uint32_t offset = m_effect_param_slots * kSlot;
    ++m_effect_param_slots;
    return offset;
}

int Renderer::layer_slot(int index) {
    for (size_t i = 0; i < m_layers.size(); ++i) {
        if (m_layers[i].index == index) return int(i);
    }
    m_layers.emplace_back();
    m_layers.back().index = index;
    return int(m_layers.size() - 1);
}

// Two styles, mixed: what a hover transition actually paints. Colors, radii,
// border and opacity are the fields a hover style changes; the geometry
// transform below moves the result without touching layout.
Style blend_style(const Style& from, const Style& to, float t) {
    Style out = from;
    out.bg = mix(from.bg, to.bg, t);
    out.border_color = mix(from.border_color, to.border_color, t);
    out.border_gradient = mix(from.border_gradient, to.border_gradient, t);
    out.text_color = mix(from.text_color, to.text_color, t);
    out.opacity = from.opacity + (to.opacity - from.opacity) * t;
    out.border_width = from.border_width + (to.border_width - from.border_width) * t;
    out.radius.tl = from.radius.tl + (to.radius.tl - from.radius.tl) * t;
    out.radius.tr = from.radius.tr + (to.radius.tr - from.radius.tr) * t;
    out.radius.br = from.radius.br + (to.radius.br - from.radius.br) * t;
    out.radius.bl = from.radius.bl + (to.radius.bl - from.radius.bl) * t;
    out.anim_offset_x = from.anim_offset_x + (to.anim_offset_x - from.anim_offset_x) * t;
    out.anim_offset_y = from.anim_offset_y + (to.anim_offset_y - from.anim_offset_y) * t;
    out.anim_scale = from.anim_scale + (to.anim_scale - from.anim_scale) * t;
    out.anim_scale_x = from.anim_scale_x + (to.anim_scale_x - from.anim_scale_x) * t;
    out.anim_scale_y = from.anim_scale_y + (to.anim_scale_y - from.anim_scale_y) * t;
    out.anim_translate_pct_x =
        from.anim_translate_pct_x + (to.anim_translate_pct_x - from.anim_translate_pct_x) * t;
    out.anim_translate_pct_y =
        from.anim_translate_pct_y + (to.anim_translate_pct_y - from.anim_translate_pct_y) * t;
    out.anim_rotate_deg = from.anim_rotate_deg + (to.anim_rotate_deg - from.anim_rotate_deg) * t;
    out.anim_skew_x_deg = from.anim_skew_x_deg + (to.anim_skew_x_deg - from.anim_skew_x_deg) * t;
    out.anim_skew_y_deg = from.anim_skew_y_deg + (to.anim_skew_y_deg - from.anim_skew_y_deg) * t;
    out.anim_translate_z = from.anim_translate_z + (to.anim_translate_z - from.anim_translate_z) * t;
    out.anim_scale_z = from.anim_scale_z + (to.anim_scale_z - from.anim_scale_z) * t;
    out.anim_rotate_x_deg = from.anim_rotate_x_deg + (to.anim_rotate_x_deg - from.anim_rotate_x_deg) * t;
    out.anim_rotate_y_deg = from.anim_rotate_y_deg + (to.anim_rotate_y_deg - from.anim_rotate_y_deg) * t;
    out.anim_perspective_px = from.anim_perspective_px + (to.anim_perspective_px - from.anim_perspective_px) * t;
    out.filter = interpolate_filter_list(from.filter, to.filter, t);
    out.backdrop_filter = interpolate_filter_list(from.backdrop_filter, to.backdrop_filter, t);
    out.clip_path = interpolate_clip_path(from.clip_path, to.clip_path, t);
    if (from.gradient.enabled || to.gradient.enabled) {
        out.gradient = from.gradient;
        out.gradient.enabled = to.gradient.enabled;
        out.gradient.angle = from.gradient.angle + (to.gradient.angle - from.gradient.angle) * t;
        out.gradient.from = mix(from.gradient.from, to.gradient.from, t);
        out.gradient.to = mix(from.gradient.to, to.gradient.to, t);
        out.gradient.stop_count = from.gradient.stop_count == to.gradient.stop_count
                                      ? from.gradient.stop_count
                                      : std::min(from.gradient.stop_count, to.gradient.stop_count);
        for (int i = 0; i < out.gradient.stop_count; ++i) {
            out.gradient.stops[i].color =
                mix(from.gradient.stops[i].color, to.gradient.stops[i].color, t);
            out.gradient.stops[i].position =
                from.gradient.stops[i].position +
                (to.gradient.stops[i].position - from.gradient.stops[i].position) * t;
            out.gradient.stops[i].has_position = true;
        }
    }
    // Backdrop effects transition too (a glass that swells under the pointer).
    out.effect = mix(from.effect, to.effect, t);
    return out;
}

void Renderer::paint(const Frame& frame, NodeId id, float opacity, float scale,
                     double now_seconds, const Theme& theme, int layer, int inherited,
                     const Rect& clip, bool has_clip, float anim_dx, float anim_dy,
                     const Mat4* parent_xform) {
    if (has_clip && (clip.w <= 0.0f || clip.h <= 0.0f)) return;

    const Node& node = frame.node(id);
    const Style& style = node.style;
    // Hover animates between the two styles instead of swapping them; a
    // component that only declares hover_style gets the transition for free.
    const float hover_mix =
        node.has_hover_style ? std::clamp(node.hover_mix, 0.0f, 1.0f) : 0.0f;
    std::optional<Style> blended;
    const Style* hover_painted = nullptr;
    if (node.hover_transition && node.hover_transition->active) {
        hover_painted = &node.hover_transition->current;
    } else if (hover_mix >= 1.0f) {
        hover_painted = node.hover_style.get();
    } else if (hover_mix > 0.0f) {
        blended.emplace(blend_style(style, *node.hover_style, hover_mix));
        hover_painted = &*blended;
    }
    const Style& paint_style = hover_painted ? *hover_painted : style;

    // CSS 2D/3D transform path. When the node (or an ancestor) carries a
    // rotation/skew/3D transform we build a matrix and project instance quads;
    // otherwise the historical axis-aligned translate+scale fast path is used
    // byte-for-byte unchanged.
    const bool has_new_xform = style_has_paint_transform(paint_style);
    Mat4 node_xform = parent_xform ? *parent_xform : Mat4::identity();
    bool any_xform = parent_xform != nullptr;
    if (has_new_xform) {
        node_xform = node_xform * style_transform_matrix(
                                      paint_style, node.rect.x, node.rect.y,
                                      node.rect.w, node.rect.h);
        any_xform = true;
    }
    if (any_xform && (anim_dx != 0.0f || anim_dy != 0.0f)) {
        node_xform = Mat4::translate(anim_dx, anim_dy, 0.0f) * node_xform;
        anim_dx = 0.0f;
        anim_dy = 0.0f;
    }
    if (any_xform && mat4_is_identity(node_xform)) {
        any_xform = false;
        node_xform = Mat4::identity();
    }
    Rect box = node.rect;
    float css_dx = 0.0f;
    float css_dy = 0.0f;
    if (!any_xform) {
        const float scale_x = paint_style.anim_scale * paint_style.anim_scale_x;
        const float scale_y = paint_style.anim_scale * paint_style.anim_scale_y;
        if (scale_x > 0.0f && scale_y > 0.0f && (scale_x != 1.0f || scale_y != 1.0f)) {
            const float cx = box.x + box.w * 0.5f;
            const float cy = box.y + box.h * 0.5f;
            box.w *= scale_x;
            box.h *= scale_y;
            box.x = cx - box.w * 0.5f;
            box.y = cy - box.h * 0.5f;
        }
        css_dx = paint_style.anim_offset_x +
                 node.rect.w * paint_style.anim_translate_pct_x * 0.01f;
        css_dy = paint_style.anim_offset_y +
                 node.rect.h * paint_style.anim_translate_pct_y * 0.01f;
        box.x += anim_dx + css_dx;
        box.y += anim_dy + css_dy;
    }
    // Parent perspective applies to this subtree around the parent centre.
    Mat4 child_matrix = node_xform;
    bool child_xform_active = any_xform;
    if (paint_style.perspective > 0.0001f) {
        const float pcx = node.rect.x + node.rect.w * 0.5f;
        const float pcy = node.rect.y + node.rect.h * 0.5f;
        child_matrix = child_matrix *
                       Mat4::translate(pcx, pcy, 0.0f) *
                       Mat4::perspective(paint_style.perspective) *
                       Mat4::translate(-pcx, -pcy, 0.0f);
        child_xform_active = true;
    }
    // Visual bounds including shadow/beam overflow. Kept in sync with the
    // snapshot walk (renderer.hpp PrevEntry::sub_rect).
    const Rect paint_bounds = style_visual_bounds(box, paint_style);
    // Cull entire subtrees that fall outside the current clip: a long list
    // scrolls without painting (or walking) its off-screen rows.
    if (has_clip) {
        const Rect& r = node.rect;
        if (r.x + r.w <= clip.x || r.x >= clip.x + clip.w ||
            r.y + r.h <= clip.y || r.y >= clip.y + clip.h) {
            return;
        }
    }

    const float op = opacity * paint_style.opacity;
    if (op <= 0.001f) return;

    // A non-zero index opens a layer for this subtree. Descendants stay in it:
    // a child z-index lower than the layer that already encloses it cannot
    // escape below that layer's own background (CSS stacking contexts are
    // nested, not global). Only a higher index opens a new layer on top.
    int effective = inherited;
    if (style.index != 0) {
        if (layer >= 0 && style.index < inherited) {
            effective = inherited;
        } else {
            effective = style.index;
        }
    }
    const int slot = effective != inherited ? layer_slot(effective) : layer;
    auto& rects = slot < 0 ? m_rects : m_layers[slot].rects;
    auto& glyphs = slot < 0 ? m_glyphs : m_layers[slot].glyphs;
    auto& images = slot < 0 ? m_images : m_layers[slot].images;
    auto& tris = slot < 0 ? m_tris : m_layers[slot].tris;
    auto& aa = slot < 0 ? m_aa_instances : m_layers[slot].aa;
    auto& rasters = slot < 0 ? m_rasters : m_layers[slot].rasters;
    auto& raster_images = slot < 0 ? m_raster_images : m_layers[slot].raster_images;
    auto& blurs = slot < 0 ? m_base_blurs : m_layers[slot].blurs;

    // Anything whose box misses both the window and the inherited clip is not
    // painted at all. The vertex shader would cull it too; skipping it here
    // also keeps the instance buffers small while a long list scrolls.
    const Rect& limit = has_clip ? clip : frame.viewport();
    auto on_screen = [&](const Rect& r) {
        return r.w > 0.0f && r.h > 0.0f && r.x + r.w > limit.x &&
               r.x < limit.x + limit.w && r.y + r.h > limit.y &&
               r.y < limit.y + limit.h;
    };

    auto damage_intersects = [&](const Rect& r) {
        if (!m_partial) return true;
        for (const Rect& d : m_damage) {
            if (r.x < d.x + d.w && r.x + r.w > d.x && r.y < d.y + d.h &&
                r.y + r.h > d.y) {
                return true;
            }
        }
        return false;
    };

    auto fill = [&](Rect rect, Radius4 radius, Color color, Color border_color,
                    float border_width) {
        if (rect.w <= 0.0f || rect.h <= 0.0f) return;
        if (!color.visible() && !border_color.visible()) return;
        if (m_partial && !damage_intersects(rect)) return;
        RectInstance instance{};
        instance.rect[0] = rect.x;
        instance.rect[1] = rect.y;
        instance.rect[2] = rect.w;
        instance.rect[3] = rect.h;
        instance.radius[0] = radius.tl;
        instance.radius[1] = radius.tr;
        instance.radius[2] = radius.br;
        instance.radius[3] = radius.bl;
        instance.params[0] = border_width;
        write_color(instance.color, color, op);
        write_color(instance.border_color, border_color, op);
        write_clip(instance.clip, clip, has_clip);
        if (any_xform) {
            Rect qr{instance.rect[0], instance.rect[1], instance.rect[2], instance.rect[3]};
            instance.xform[0] = project_quad(instance.quad0, instance.quad1,
                                             instance.quadw, qr, node_xform) ? 1.0f : 0.0f;
        }
        if (paint_style.clip_path.enabled()) {
            write_clip_path_fields(instance.cp_box, instance.cp_a, instance.cp_b,
                                   instance.cp_c, instance.cp_p0, instance.cp_p1,
                                   instance.cp_p2, paint_style.clip_path, node.rect);
        }
        rects.push_back(instance);
    };

    auto apply_rect_xform = [&](RectInstance& instance) {
        if (!any_xform) return;
        const Rect qr{instance.rect[0], instance.rect[1], instance.rect[2], instance.rect[3]};
        instance.xform[0] = project_quad(instance.quad0, instance.quad1,
                                         instance.quadw, qr, node_xform) ? 1.0f : 0.0f;
    };
    auto apply_rect_clip = [&](RectInstance& instance) {
        if (!paint_style.clip_path.enabled()) return;
        write_clip_path_fields(instance.cp_box, instance.cp_a, instance.cp_b,
                               instance.cp_c, instance.cp_p0, instance.cp_p1,
                               instance.cp_p2, paint_style.clip_path, node.rect);
    };
    auto apply_glyph_xform = [&](GlyphInstance& instance) {
        if (!any_xform) return;
        const Rect qr{instance.rect[0], instance.rect[1], instance.rect[2], instance.rect[3]};
        if (project_quad(instance.quad0, instance.quad1, instance.quadw, qr, node_xform)) {
            instance.params[1] = 1.0f;
        }
    };
    auto apply_image_xform = [&](ImageInstance& instance) {
        if (!any_xform) return;
        const Rect qr{instance.rect[0], instance.rect[1], instance.rect[2], instance.rect[3]};
        instance.xform[0] = project_quad(instance.quad0, instance.quad1,
                                         instance.quadw, qr, node_xform) ? 1.0f : 0.0f;
    };

    // Partial frames: clear damaged rects in the retained texture before
    // any content (root call only; fill() gates itself by damage too).
    if (m_partial && !m_damage_cleared) {
        m_damage_cleared = true;
        if (!m_damage_full) {
            // A full-viewport opaque root background painted first already
            // overwrites every damaged pixel; the clear rect would be a
            // redundant full-damage fill pass.
            bool root_covers = false;
            {
                const Node& fr = frame.node(frame.root());
                if (fr.children.size() == 1) {
                    const Node& rn = frame.node(fr.children[0]);
                    const Style& rs = rn.style;
                    const Rect& rr = rn.rect;
                    const Rect& vp = frame.viewport();
                    const float max_rad = std::max(std::max(rs.radius.tl, rs.radius.tr),
                                                   std::max(rs.radius.br, rs.radius.bl));
                    root_covers = rr.x <= vp.x + 0.001f && rr.y <= vp.y + 0.001f &&
                                  rr.x + rr.w >= vp.x + vp.w - 0.001f &&
                                  rr.y + rr.h >= vp.y + vp.h - 0.001f &&
                                  rs.bg.a == 255 && !rs.gradient.enabled &&
                                  rs.border_width <= 0.0f && max_rad <= 0.0f &&
                                  rs.opacity >= 0.999f && !rn.has_hover_style;
                }
            }
            if (!root_covers) {
                for (const Rect& d : m_damage) {
                    fill(d, Radius4{}, theme.bg, colors::transparent, 0.0f);
                }
            }
        }
    }

    // Subtree memo for partial frames: an unchanged subtree (same sub_hash
    // at this path) whose box misses every damage rect keeps its retained
    // pixels, so the whole walk is skipped. If it intersects damage it must
    // repaint, because the damage-clear above already erased that area.
    if (m_partial && id < m_skip_gen.size() && m_skip_gen[id] == m_skip_valid_gen) {
        if (!damage_intersects(m_skip_bounds[id])) return;
    }

    // Leaf cull for partial frames: untouched leaves emit nothing. Use the
    // painted box (it carries the drag/anim offsets): `node.rect` is the
    // layout origin, so a node travelling on the drag layer would lose its
    // glyphs/icons as soon as the pointer leaves the original slot.
    if (m_partial && node.children.empty() && !damage_intersects(paint_bounds)) return;

    // Paint order across batches: a segment draws rects, triangles, glyphs and
    // icons, then raster images. A node painted after an image it overlaps
    // would land under it, so it opens a new segment first: a barrier with no
    // effect (kind None). Images that only sit side by side never pay for it.
    {
        Rect& area = slot < 0 ? m_base_raster_area : m_layers[slot].raster_area;
        bool& pending = slot < 0 ? m_base_raster_pending : m_layers[slot].raster_pending;
        if (pending && on_screen(box) && box.x < area.x + area.w && area.x < box.x + box.w &&
            box.y < area.y + area.h && area.y < box.y + box.h) {
            BlurOp split{};
            split.kind = EffectKind::None;
            split.rects = rects.size();
            split.glyphs = glyphs.size();
            split.images = images.size();
            split.rasters = rasters.size();
            split.tris = tris.size() / 9;
            split.aa = aa.size();
            blurs.push_back(split);
            pending = false;
            area = Rect{};
        }
    }

    // The surface this node lies on is its nearest painted ancestor; its own
    // background becomes the surface of its subtree (restored on return).
    struct SurfaceScope {
        Color& ref;
        Color saved;
        ~SurfaceScope() { ref = saved; }
    };
    const SurfaceScope surface_scope{m_paint_surface, m_paint_surface};

    // Backdrop effect: everything painted before this node is blurred and
    // blended back before the node's own content is drawn, which is exactly
    // CSS backdrop-filter semantics. The barrier records the current instance
    // counts so the encoder can split the batches at this point.
    // Grain and border beam are post-content effects: they run after the node
    // is painted (see the barrier before the scrollbars), so they must not
    // open a backdrop barrier here.
    const bool effective_legacy =
        paint_style.effect.enabled() && paint_style.filter.empty() &&
        paint_style.backdrop_filter.empty() &&
        paint_style.effect.kind != EffectKind::CustomPost;
    const bool grain_post =
        paint_style.effect.enabled() && paint_style.effect.kind == EffectKind::Grain;
    const bool beam_post =
        paint_style.effect.enabled() && paint_style.effect.kind == EffectKind::BorderBeam;
    if (effective_legacy && !grain_post && !beam_post && on_screen(box)) {
        const Rect visible = has_clip ? intersect_rect(box, clip) : box;
        if (visible.w > 0.0f && visible.h > 0.0f) {
            BlurOp op{};
            op.rect[0] = visible.x;
            op.rect[1] = visible.y;
            op.rect[2] = visible.w;
            op.rect[3] = visible.h;
            op.node[0] = box.x;
            op.node[1] = box.y;
            op.node[2] = box.w;
            op.node[3] = box.h;
            op.sigma = paint_style.effect.blur;
            op.kind = paint_style.effect.kind;
            op.radius[0] = paint_style.radius.tl;
            op.radius[1] = paint_style.radius.tr;
            op.radius[2] = paint_style.radius.br;
            op.radius[3] = paint_style.radius.bl;
            op.mask_top = paint_style.effect.mask_top;
            op.mask_bottom = paint_style.effect.mask_bottom;
            op.glass = paint_style.effect.glass;
            op.vibrancy = paint_style.effect.vibrancy;
            op.surface = m_paint_surface;
            if (op.kind == EffectKind::LiquidGlass && op.glass.cursor_light) {
                m_pointer_effects = true;
            }
            if (has_clip) {
                op.clip[0] = clip.x;
                op.clip[1] = clip.y;
                op.clip[2] = clip.w;
                op.clip[3] = clip.h;
            }
            op.rects = rects.size();
            op.glyphs = glyphs.size();
            op.images = images.size();
            op.rasters = rasters.size();
            op.tris = tris.size() / 9;
            op.aa = aa.size();
            op.node_id = id;
            bench::counters().blur_ops += 1;
            blurs.push_back(op);
        }
    }

    if (!paint_style.backdrop_filter.empty() && on_screen(box)) {
        const Rect visible = has_clip ? intersect_rect(box, clip) : box;
        if (visible.w > 0.0f && visible.h > 0.0f) {
            BlurOp op{};
            op.rect[0] = visible.x;
            op.rect[1] = visible.y;
            op.rect[2] = visible.w;
            op.rect[3] = visible.h;
            op.node[0] = box.x;
            op.node[1] = box.y;
            op.node[2] = box.w;
            op.node[3] = box.h;
            op.radius[0] = paint_style.radius.tl;
            op.radius[1] = paint_style.radius.tr;
            op.radius[2] = paint_style.radius.br;
            op.radius[3] = paint_style.radius.bl;
            op.mask_top = paint_style.effect.mask_top;
            op.mask_bottom = paint_style.effect.mask_bottom;
            op.kind = EffectKind::BackdropFilter;
            op.filter = paint_style.backdrop_filter;
            op.surface = m_paint_surface;
            if (has_clip) {
                op.clip[0] = clip.x;
                op.clip[1] = clip.y;
                op.clip[2] = clip.w;
                op.clip[3] = clip.h;
            }
            op.rects = rects.size();
            op.glyphs = glyphs.size();
            op.images = images.size();
            op.rasters = rasters.size();
            op.tris = tris.size() / 9;
            op.aa = aa.size();
            op.node_id = id;
            bench::counters().blur_ops += 1;
            blurs.push_back(op);
        }
    }

    {
        auto over = [](Color under, Color c) {
            return mix(under, Color{c.r, c.g, c.b, 255}, float(c.a) / 255.0f);
        };
        const bool gradient_as_text = paint_style.text_gradient && paint_style.gradient.enabled;
        if (paint_style.gradient.enabled && !gradient_as_text) {
            m_paint_surface = over(m_paint_surface,
                                   mix(paint_style.gradient.from, paint_style.gradient.to, 0.5f));
        } else if (paint_style.bg.visible()) {
            m_paint_surface = over(m_paint_surface, paint_style.bg);
        }
    }

    if (on_screen(box)) {
        // Text nodes may have a surface too (inputs rely on this). A gradient
        // counts as a background even when the flat colour is transparent.
        const bool gradient_painted = paint_style.gradient.enabled && !paint_style.text_gradient;
        const bool has_bg = paint_style.bg.visible() || gradient_painted;
        const bool has_border =
            paint_style.border_width > 0.0f &&
            (paint_style.border_color.visible() ||
             (paint_style.border_gradient.enabled &&
              paint_style.border_gradient.stop_count >= 2));

        // An opaque fill painted after the shadows hides them completely over
        // its own silhouette. Detect that case so the shadow quad can be cut
        // into strips around the covered interior (the shader still evaluates
        // every visible pixel exactly as before).
        const bool opaque_fill =
            (!m_partial || damage_intersects(box)) && op >= 0.999999f &&
            (gradient_painted
                 ? (paint_style.gradient.from.a == 255 && paint_style.gradient.to.a == 255)
                 : paint_style.bg.a == 255);
        const float max_fill_radius =
            std::max(std::max(paint_style.radius.tl, paint_style.radius.tr),
                     std::max(paint_style.radius.br, paint_style.radius.bl));
        // Conservative margin covers the fill's AA edge at any scale.
        const float hole_inset =
            max_fill_radius + 1.0f + 0.5f / std::max(scale, 0.001f);

        // One instance per layer (split into up to four geometry strips when
        // the fill hides its middle), far to near, before the node's own paint.
        // The silhouette is this node's rect and radii, so the shadow always
        // matches the shape the component draws.
        for (int i = 0; i < paint_style.shadows.count &&
                    (!m_partial || damage_intersects(paint_bounds)) && box.w > 0.0f &&
                            box.h > 0.0f;
             ++i) {
            const ShadowLayer& layer = paint_style.shadows.layers[i];
            const Color shadow = layer.color.visible() ? layer.color : theme.shadow_color;
            if (!shadow.visible()) continue;

            RectInstance instance{};
            const float shx = snap_pixel(box.x, scale);
            const float shy = snap_pixel(box.y, scale);
            const float shw = std::max(0.0f, snap_pixel(box.x + box.w, scale) - shx);
            const float shh = std::max(0.0f, snap_pixel(box.y + box.h, scale) - shy);
            instance.rect[0] = shx;
            instance.rect[1] = shy;
            instance.rect[2] = shw;
            instance.rect[3] = shh;
            float gx = 0.0f;
            float gy = 0.0f;
            shadow_growth(layer, gx, gy);
            const Radius4 radius = shadow_radius(paint_style.radius, gx < gy ? gx : gy);
            instance.radius[0] = radius.tl;
            instance.radius[1] = radius.tr;
            instance.radius[2] = radius.br;
            instance.radius[3] = radius.bl;
            const float blur = std::clamp(layer.blur, 0.0f, kMaxShadowBlur);
            instance.shadow[0] = blur;
            instance.shadow[1] = layer.spread;
            instance.shadow[2] = layer.spread_x;
            instance.shadow[3] = layer.spread_y;
            instance.shadow2[0] = layer.dx;
            instance.shadow2[1] = layer.dy;
            instance.shadow2[2] = std::max(0.0f, layer.intensity);
            instance.shadow2[3] = std::clamp(layer.opacity, 0.0f, 1.0f);
            instance.shape[0] = 4.0f; // shadow-only kind
            write_color(instance.shadow_color, shadow, op);
            write_clip(instance.clip, clip, has_clip);

            // Split into the four bands outside the node's box plus up to
            // four small corner squares inside it (where the rounded fill
            // leaves the shadow visible). On large panels this removes almost
            // all of the hidden interior while keeping the 1:1 pixel result.
            const bool can_split = opaque_fill && !any_xform &&
                                   shw > hole_inset * 2.0f &&
                                   shh > hole_inset * 2.0f;
            if (!can_split) {
                apply_rect_xform(instance);
                apply_rect_clip(instance);
                rects.push_back(instance);
                continue;
            }
            // Mirror the vertex shader's padded quad so the pieces tile it
            // exactly. A geometry clip (params xy + wh) trims each piece; the
            // shared edges use identical coordinates, so every pixel is still
            // rasterised once with the same interpolated world position.
            const float grow = std::max(std::max(gx, gy), 0.0f);
            const float pad = 2.0f + blur + std::fabs(layer.dx) +
                              std::fabs(layer.dy) + grow;
            const float qx0 = shx - pad;
            const float qy0 = shy - pad;
            const float qx1 = shx + shw + pad;
            const float qy1 = shy + shh + pad;
            auto emit = [&](float x, float y, float w, float h) {
                if (w <= 0.0f || h <= 0.0f) return;
                RectInstance piece = instance;
                piece.params[0] = x;
                piece.params[1] = y;
                piece.params[2] = w;
                piece.params[3] = h;
                rects.push_back(piece);
            };
            emit(qx0, qy0, qx1 - qx0, shy - qy0); // above the box
            emit(qx0, shy + shh, qx1 - qx0, qy1 - (shy + shh)); // below
            emit(qx0, shy, shx - qx0, shh); // left of the box
            emit(shx + shw, shy, qx1 - (shx + shw), shh); // right of the box
            if (max_fill_radius > 0.0f) {
                const float ci = hole_inset;
                emit(shx, shy, ci, ci); // top-left rounded cutout
                emit(shx + shw - ci, shy, ci, ci); // top-right
                emit(shx, shy + shh - ci, ci, ci); // bottom-left
                emit(shx + shw - ci, shy + shh - ci, ci, ci); // bottom-right
            }
        }

        if ((has_bg || has_border) && (!m_partial || damage_intersects(box))) {
            RectInstance instance{};
            const float sx = snap_pixel(box.x, scale);
            const float sy = snap_pixel(box.y, scale);
            const float ex = snap_pixel(box.x + box.w, scale);
            const float ey = snap_pixel(box.y + box.h, scale);
            instance.rect[0] = sx;
            instance.rect[1] = sy;
            instance.rect[2] = std::max(0.0f, ex - sx);
            instance.rect[3] = std::max(0.0f, ey - sy);
            instance.radius[0] = paint_style.radius.tl;
            instance.radius[1] = paint_style.radius.tr;
            instance.radius[2] = paint_style.radius.br;
            instance.radius[3] = paint_style.radius.bl;
            instance.params[0] = paint_style.border_width;
            // A plain rounded rect too can be a superellipse (Discord's
            // squircle): shape.y is free for kind 0.
            instance.shape[1] = paint_style.superellipse;
            write_color(instance.color, paint_style.bg, op);
            write_color(instance.border_color, paint_style.border_color, op);
            const BorderGradient& border_grad = paint_style.border_gradient;
            if (paint_style.border_width > 0.0f && border_grad.enabled &&
                border_grad.stop_count >= 2) {
                // Pack up to 4 RGBA stops into the four flat vec4 slots the rect
                // shader already carries for border_color + shadow fields (the
                // shadow fields are unused by shape kind 0). Unused stops fold
                // onto the nearest endpoint so the shader always evaluates four
                // stops at 0, p1, p2, 1 without branching on stop count.
                const int count = std::clamp(border_grad.stop_count, 2, 4);
                Color stops[4];
                float p1 = 0.0f;
                float p2 = 1.0f;
                if (count == 2) {
                    stops[0] = border_grad.stops[0].color;
                    stops[1] = stops[0];
                    stops[2] = border_grad.stops[1].color;
                    stops[3] = stops[2];
                } else if (count == 3) {
                    stops[0] = border_grad.stops[0].color;
                    stops[1] = border_grad.stops[1].color;
                    stops[2] = border_grad.stops[2].color;
                    stops[3] = stops[2];
                    p1 = std::clamp(border_grad.stops[1].position, 0.0f, 1.0f);
                    p2 = 1.0f;
                } else {
                    for (int i = 0; i < 4; ++i) stops[i] = border_grad.stops[i].color;
                    p1 = std::clamp(border_grad.stops[1].position, 0.0f, 1.0f);
                    p2 = std::clamp(border_grad.stops[2].position, p1, 1.0f);
                }
                write_color(instance.shadow, stops[0], op);
                write_color(instance.shadow2, stops[1], op);
                write_color(instance.shadow_color, stops[2], op);
                write_color(instance.border_color, stops[3], op);
                const float bg_rad =
                    border_grad.angle * 3.14159265358979323846f / 180.0f;
                instance.shape[2] = bg_rad;
                instance.grad_axis[2] = std::cos(bg_rad);
                instance.grad_axis[3] = std::sin(bg_rad);
                instance.params[3] = p1;
                // Marker > 0 enables the gradient in the shader (default 0 is
                // the flat border path); value stores p2 + 1.
                instance.shape[3] = 1.0f + p2;
            }
            const Gradient& grad = paint_style.gradient;
            if (grad.enabled && !paint_style.text_gradient) {
                write_gradient_fields(instance.grad_from, instance.grad_to,
                                      instance.grad_axis, instance.grad_mid0,
                                      instance.grad_mid1, instance.grad_pos,
                                      instance.grad_info, grad, op);
                const float grad_rad =
                    grad.angle * 3.14159265358979323846f / 180.0f;
                instance.params[1] = grad_rad;
                instance.params[2] = 1.0f;
                if (grad.kind == GradientKind::Linear) {
                    instance.grad_axis[0] = std::cos(grad_rad);
                    instance.grad_axis[1] = std::sin(grad_rad);
                }
            }
            write_clip(instance.clip, clip, has_clip);
            apply_rect_xform(instance);
            apply_rect_clip(instance);
            rects.push_back(instance);
        }
    }

    {
        // Analytic shapes ride the rect pipeline: the instance carries the
        // kind, the angle and the stroke width, and the fragment shader picks
        // the distance function. A line at 37° costs what a rect costs.
        const ShapePaint& paint_shape = node.shape_paint;
        const bool line = paint_shape.kind == ShapeKind::Line;
        const bool underline = paint_shape.kind == ShapeKind::Underline;
        const Color stroke = line ? colors::transparent : paint_shape.stroke;
        const Color body = line && !paint_shape.fill.visible() ? paint_shape.stroke
                                                               : paint_shape.fill;
        if (box.w > 0.0f && box.h > 0.0f &&
            (body.visible() || stroke.visible()) &&
            (!m_partial || damage_intersects(box))) {
            if (paint_shape.kind == ShapeKind::Polygon && !paint_shape.points.empty()) {
                // Freeform polygon: bezier-rounded outline triangulated to
                // the tri pipeline (same routine as bezier selection).
                std::vector<BezierPt> verts;
                verts.reserve(paint_shape.points.size());
                for (const auto& pt : paint_shape.points)
                    verts.push_back({box.x + pt[0], box.y + pt[1]});
                emit_filled_polygon(verts, paint_shape.corner_radius,
                                    body.r / 255.0f, body.g / 255.0f,
                                    body.b / 255.0f, (body.a / 255.0f) * op,
                                    clip, has_clip, tris);
            } else {
            RectInstance instance{};
            instance.rect[0] = box.x;
            instance.rect[1] = box.y;
            instance.rect[2] = box.w;
            instance.rect[3] = box.h;
            const bool stroke_only = line || underline;
            instance.radius[0] = stroke_only ? 0.0f : paint_style.radius.tl;
            instance.radius[1] = stroke_only ? 0.0f : paint_style.radius.tr;
            instance.radius[2] = stroke_only ? 0.0f : paint_style.radius.br;
            instance.radius[3] = stroke_only ? 0.0f : paint_style.radius.bl;
            instance.params[0] =
                (line || underline) ? 0.0f : paint_shape.thickness;
            instance.shape[0] = static_cast<float>(int(paint_shape.kind));
            // Underline uses shape.y as its stroke width; shape.w carries the
            // pattern (the public UnderlineStyle value).
            instance.shape[1] = line   ? paint_shape.thickness * 0.5f
                                : underline ? paint_shape.thickness
                                            : paint_style.superellipse;
            instance.shape[2] = paint_shape.angle * 3.14159265358979323846f / 180.0f;
            instance.shape[3] = static_cast<float>(paint_shape.sides);
            write_color(instance.color, body, op);
            write_color(instance.border_color, stroke, op);
            write_clip(instance.clip, clip, has_clip);
            apply_rect_xform(instance);
            apply_rect_clip(instance);
            rects.push_back(instance);
            }
        }
    }

    if (!node.paint_rects.empty() && box.w > 0.0f && box.h > 0.0f &&
        (!m_partial || damage_intersects(box))) {
        for (const RectPaint& pr : node.paint_rects) {
            if (pr.rect.w <= 0.0f || pr.rect.h <= 0.0f || !pr.color.visible()) continue;
            const Rect absolute{box.x + pr.rect.x, box.y + pr.rect.y, pr.rect.w, pr.rect.h};
            if (!on_screen(absolute)) continue;
            fill(absolute, Radius4{}, pr.color, colors::transparent, 0.0f);
        }
    }

    if (!node.icon_svg.empty()) {
        // First icon of the session creates the atlas; apps without icons
        // never allocate its 4 MB RGBA texture.
        ensure_icon_atlas();
        const float inner_x = box.x + paint_style.padding.left + paint_style.border_width;
        const float inner_y = box.y + paint_style.padding.top + paint_style.border_width;
        const float inner_w =
            std::max(0.0f, box.w - paint_style.padding.left - paint_style.padding.right -
                               paint_style.border_width * 2.0f);
        const float inner_h =
            std::max(0.0f, box.h - paint_style.padding.top - paint_style.padding.bottom -
                               paint_style.border_width * 2.0f);

        if (const IconAtlas::Entry* entry =
                m_icon_atlas.ensure(node.icon_svg, inner_w, inner_h, scale, node.icon_hash_a,
                                    node.icon_hash_b);
            entry && entry->w > 0.0f && entry->h > 0.0f) {
            // hover_style can lift an icon tint via Style::text_color; the
            // resolved paint_style already carries the blended hover value.
            const Color tint = paint_style.text_color.visible()
                                   ? paint_style.text_color
                                   : (node.icon_tinted ? node.icon_tint : colors::white);
            ImageInstance instance{};
            // A stretch icon fills its box; the sampler scales the atlas
            // texture (fine for smooth art like the theme swatches).
            const float draw_w = paint_style.icon_stretch ? inner_w : entry->w;
            const float draw_h = paint_style.icon_stretch ? inner_h : entry->h;
            // Icons are sampled with a linear filter. Place them on physical
            // pixel boundaries so the atlas texels map 1:1 to screen pixels.
            instance.rect[0] = snap_pixel(inner_x + (inner_w - draw_w) * 0.5f, scale);
            instance.rect[1] = snap_pixel(inner_y + (inner_h - draw_h) * 0.5f, scale);
            instance.rect[2] = draw_w;
            instance.rect[3] = draw_h;
            instance.uv[0] = entry->u0;
            instance.uv[1] = entry->v0;
            instance.uv[2] = entry->u1;
            instance.uv[3] = entry->v1;
            // Icons honor the node's corner radius like raster images do (a
            // full-width swatch needs the card's rounded top corners).
            instance.radius[0] = paint_style.radius.tl;
            instance.radius[1] = paint_style.radius.tr;
            instance.radius[2] = paint_style.radius.br;
            instance.radius[3] = paint_style.radius.bl;
            instance.tint[0] = float(tint.r) / 255.0f;
            instance.tint[1] = float(tint.g) / 255.0f;
            instance.tint[2] = float(tint.b) / 255.0f;
            instance.tint[3] = (float(tint.a) / 255.0f) * op;
            write_clip(instance.clip, clip, has_clip);
            apply_image_xform(instance);
            images.push_back(instance);
        }
    }

    if (!node.image_path.empty() || node.image_rgba) {
        const float inner_x = box.x + paint_style.padding.left + paint_style.border_width;
        const float inner_y = box.y + paint_style.padding.top + paint_style.border_width;
        const float inner_w =
            std::max(0.0f, box.w - paint_style.padding.left - paint_style.padding.right -
                               paint_style.border_width * 2.0f);
        const float inner_h =
            std::max(0.0f, box.h - paint_style.padding.top - paint_style.padding.bottom -
                               paint_style.border_width * 2.0f);
        const ImageCache::Entry* entry = nullptr;
        if (node.image_rgba && node.image_rgba_width > 0 && node.image_rgba_height > 0 &&
            node.image_rgba->size() >=
                size_t(node.image_rgba_width) * size_t(node.image_rgba_height) * 4u) {
            const std::string dyn_key = !node.image_key.empty() ? node.image_key
                                        : (!node.key.empty() ? node.key : std::string("dynamic"));
            entry = m_image_cache.ensure_dynamic(dyn_key, node.image_rgba->data(),
                                                 node.image_rgba_width, node.image_rgba_height,
                                                 node.image_generation);
        } else if (!node.image_path.empty()) {
            entry = m_image_cache.ensure(node.image_path);
        }
        const ImageCache::Frame* image_frame =
            entry ? m_image_cache.frame(*entry, now_seconds) : nullptr;
        if (image_frame && entry->width > 0 && entry->height > 0 && inner_w > 0.0f &&
            inner_h > 0.0f) {
            const float iw = float(entry->width);
            const float ih = float(entry->height);
            Rect draw{inner_x, inner_y, inner_w, inner_h};
            float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;

            if (node.image_fit == ImageFit::Contain) {
                const float fit = std::min(inner_w / iw, inner_h / ih);
                draw.w = iw * fit;
                draw.h = ih * fit;
                draw.x = inner_x + (inner_w - draw.w) * 0.5f;
                draw.y = inner_y + (inner_h - draw.h) * 0.5f;
            } else if (node.image_fit == ImageFit::Cover) {
                const float fit = std::max(inner_w / iw, inner_h / ih);
                const float visible_w = inner_w / fit;
                const float visible_h = inner_h / fit;
                u0 = (iw - visible_w) * 0.5f / iw;
                v0 = (ih - visible_h) * 0.5f / ih;
                u1 = 1.0f - u0;
                v1 = 1.0f - v0;
            }

            const float x0 = snap_pixel(draw.x, scale);
            const float y0 = snap_pixel(draw.y, scale);
            const float x1 = snap_pixel(draw.x + draw.w, scale);
            const float y1 = snap_pixel(draw.y + draw.h, scale);

            ImageInstance instance{};
            instance.rect[0] = x0;
            instance.rect[1] = y0;
            instance.rect[2] = std::max(0.0f, x1 - x0);
            instance.rect[3] = std::max(0.0f, y1 - y0);
            instance.uv[0] = u0;
            instance.uv[1] = v0;
            instance.uv[2] = u1;
            instance.uv[3] = v1;
            write_color(instance.tint, colors::white, op);
            const float image_inset = std::max(0.0f, paint_style.border_width);
            instance.radius[0] = std::max(0.0f, paint_style.radius.tl - image_inset);
            instance.radius[1] = std::max(0.0f, paint_style.radius.tr - image_inset);
            instance.radius[2] = std::max(0.0f, paint_style.radius.br - image_inset);
            instance.radius[3] = std::max(0.0f, paint_style.radius.bl - image_inset);
            write_clip(instance.clip, clip, has_clip);
            apply_image_xform(instance);
            rasters.push_back(instance);
            raster_images.push_back(image_frame);
            {
                Rect& area = slot < 0 ? m_base_raster_area : m_layers[slot].raster_area;
                bool& pending =
                    slot < 0 ? m_base_raster_pending : m_layers[slot].raster_pending;
                const Rect drawn{x0, y0, x1 - x0, y1 - y0};
                if (!pending) {
                    area = drawn;
                } else {
                    const float ax1 = std::max(area.x + area.w, drawn.x + drawn.w);
                    const float ay1 = std::max(area.y + area.h, drawn.y + drawn.h);
                    area.x = std::min(area.x, drawn.x);
                    area.y = std::min(area.y, drawn.y);
                    area.w = ax1 - area.x;
                    area.h = ay1 - area.y;
                }
                pending = true;
            }
            if (entry->animated()) {
                m_next_animation_time =
                    std::min(m_next_animation_time,
                             m_image_cache.next_frame_time(*entry, now_seconds));
            }
        }
    }

    if (node.kind == NodeKind::Text && (!node.text.empty() || node.editable)) {
        // Inline IME preedit: compose the display string so the composition is
        // drawn at the caret and pushes the following text instead of
        // overlapping it. Editable nodes from input/multilineinput have no
        // rich runs; surfaces (code editor) render their own preedit runs.
        const NodeImeState* ims =
            (node.editable && node.focused) ? node_ime(node) : nullptr;
        const bool has_preedit = ims && ims->preedit_visible &&
                                 !ims->preedit_text.empty() && node.runs.empty();
        std::string preedit_display{};
        std::string_view display_text = node.text;
        uint32_t display_caret = node.caret;
        uint32_t preedit_begin = 0;
        uint32_t preedit_end = 0;
        uint32_t preedit_insert_at = 0;
        if (has_preedit) {
            const uint32_t insert_at = std::min(node.caret, uint32_t(node.text.size()));
            preedit_insert_at = insert_at;
            preedit_display.reserve(node.text.size() + ims->preedit_text.size());
            preedit_display.append(node.text, 0, insert_at);
            preedit_begin = uint32_t(preedit_display.size());
            preedit_display += ims->preedit_text;
            preedit_end = uint32_t(preedit_display.size());
            preedit_display.append(node.text, insert_at, std::string::npos);
            display_text = preedit_display;
            const uint32_t pcursor =
                std::min(ims->preedit_cursor, uint32_t(ims->preedit_text.size()));
            display_caret = insert_at + pcursor;
        }
        txt::TextProps props =
            txt::props_from_style(style, node.resolved_font_size, display_text);
        if (!has_preedit) props.runs = node.runs;
        const float inner_w = std::max(
            0.0f, box.w - style.padding.left - style.padding.right - style.border_width * 2.0f);

        const txt::Layout& layout =
            cached_text(frame, id, node.font, props, display_text, inner_w);
        const float base_x = box.x + style.padding.left + style.border_width +
                             style.text_offset_x;
        const float base_y = box.y + style.padding.top + style.border_width +
                             style.text_offset_y;
        const Color text_color = paint_style.text_color.visible()
                                     ? paint_style.text_color
                                     : node.resolved_text_color;

        TextRun plain_run;
        plain_run.weight = props.weight;
        plain_run.weight_num = props.weight_num;
        auto run_at = [&](uint32_t index) -> const TextRun& {
            return index < props.runs.size() ? props.runs[index] : plain_run;
        };
        auto color_for = [&](const TextRun& run) {
            if (run.color.visible()) return run.color;
            if (run.link) return theme.primary;
            if (run.image) return theme.fg_muted;
            return text_color;
        };
        auto fill_rect = [&](float x, float y, float w, float h, Radius4 radius, Color color) {
            if (w <= 0.0f || h <= 0.0f || !color.visible()) return;
            if (m_partial && !damage_intersects(Rect{x, y, w, h})) return;
            RectInstance instance{};
            instance.rect[0] = x;
            instance.rect[1] = y;
            instance.rect[2] = w;
            instance.rect[3] = h;
            instance.radius[0] = radius.tl;
            instance.radius[1] = radius.tr;
            instance.radius[2] = radius.br;
            instance.radius[3] = radius.bl;
            instance.params[0] = 0.0f;
            write_color(instance.color, color, op);
            write_color(instance.border_color, colors::transparent, op);
            write_clip(instance.clip, clip, has_clip);
            apply_rect_xform(instance);
            apply_rect_clip(instance);
            rects.push_back(instance);
        };


        const TextSelection& selection = frame.selection();
        // ── Selection highlight as a single bezier-rounded polygon (Innerta style) ──
        struct SelBand { float left, right, top, bottom; };
        std::vector<SelBand> sel_bands;
        // Local byte range of a (possibly multi-node) selection on this
        // node: boundary nodes keep their covered slice, middle nodes are
        // covered whole (only when selectable, so editor glyphs under a
        // span treat their own selection model untouched).
        uint32_t sel_lo = 0, sel_hi = 0;
        bool in_selection = false;
        if (selection.active && !selection.empty() &&
            selection.anchor_node < frame.node_count() &&
            selection.focus_node < frame.node_count()) {
            const NodeId first = std::min(selection.anchor_node, selection.focus_node);
            const NodeId last = std::max(selection.anchor_node, selection.focus_node);
            if (id == first && id == last) {
                sel_lo = selection.start();
                sel_hi = selection.end();
                in_selection = true;
            } else if (id == first) {
                sel_lo = (selection.anchor_node == first) ? selection.anchor : selection.focus;
                sel_hi = UINT32_MAX;
                in_selection = true;
            } else if (id == last) {
                sel_lo = 0;
                sel_hi = (selection.anchor_node == last) ? selection.anchor : selection.focus;
                in_selection = true;
            } else if (id > first && id < last && node.text_selectable) {
                sel_lo = 0;
                sel_hi = UINT32_MAX;
                in_selection = true;
            }
            if (in_selection && has_preedit) {
                const uint32_t shift = uint32_t(ims->preedit_text.size());
                auto map_offset = [&](uint32_t offset) -> uint32_t {
                    if (offset == UINT32_MAX) return offset;
                    return offset > preedit_insert_at ? offset + shift : offset;
                };
                sel_lo = map_offset(sel_lo);
                if (sel_hi != UINT32_MAX) sel_hi = map_offset(sel_hi);
            }
        }
        if (in_selection) {
            for (size_t li = 0; li < layout.lines.size(); ++li) {
                const txt::Line& ln = layout.lines[li];
                if (ln.glyphs.empty()) continue;
                const uint32_t ls = ln.glyphs.front().byte;
                uint32_t le = layout.text_length;
                if (li + 1 < layout.lines.size() && !layout.lines[li + 1].glyphs.empty()) {
                    le = layout.lines[li + 1].glyphs.front().byte;
                }
                const uint32_t ss = sel_lo;
                const uint32_t se = sel_hi;
                if (!(se > ls && ss < le)) continue;
                auto bx = [&](uint32_t byte) {
                    for (const auto& g : ln.glyphs) if (g.byte >= byte) return g.x;
                    return ln.width;
                };
                float lrel = (ss <= ls) ? 0.0f : bx(ss);
                float rrel = (se >= le) ? ln.width : bx(se);
                if (rrel <= lrel) continue;
                float xoff = base_x;
                if (style.text_align == TextAlign::Center) xoff += (inner_w - ln.width) * 0.5f;
                else if (style.text_align == TextAlign::End) xoff += inner_w - ln.width;
                float top = base_y + float(li) * layout.line_height;
                sel_bands.push_back({ xoff + lrel, xoff + rrel, top, top + layout.line_height });
            }
        }

        if (!sel_bands.empty() && !node.selection_bezier) {
            // Normal selection (Rune): per-line rects with minimal 2px
            // corners and edges snapped to the device-pixel grid.
            Color sc = with_alpha(theme.primary, 0.15f);
            for (const auto& b : sel_bands) {
                const float x0 = snap_pixel(b.left, scale);
                const float y0 = snap_pixel(b.top, scale);
                fill_rect(x0, y0, snap_pixel(b.right, scale) - x0,
                          snap_pixel(b.bottom, scale) - y0,
                          Radius4{2.0f, 2.0f, 2.0f, 2.0f}, sc);
            }
            sel_bands.clear();
        }
        if (!sel_bands.empty() && node.selection_bezier && sel_bands.size() == 1) {
            Color sc = with_alpha(theme.primary, 0.15f);
            const auto& b = sel_bands[0];
            const float x0 = snap_pixel(b.left, scale);
            const float y0 = snap_pixel(b.top, scale);
            fill_rect(x0, y0, snap_pixel(b.right, scale) - x0,
                      snap_pixel(b.bottom, scale) - y0,
                      Radius4{4.0f, 4.0f, 4.0f, 4.0f}, sc);
            sel_bands.clear();
        }
        if (!sel_bands.empty()) {
            std::vector<BezierPt> verts;
            size_t N = sel_bands.size();
            for (size_t idx = 0; idx < N; ++idx) {
                if (idx == 0) verts.push_back({sel_bands[0].left, sel_bands[0].top});
                verts.push_back({sel_bands[idx].left, sel_bands[idx].bottom});
                if (idx + 1 < N) verts.push_back({sel_bands[idx + 1].left, sel_bands[idx].bottom});
            }
            for (size_t idx = N; idx > 0; --idx) {
                size_t iIdx = idx - 1;
                if (idx == N) verts.push_back({sel_bands[N - 1].right, sel_bands[N - 1].bottom});
                verts.push_back({sel_bands[iIdx].right, sel_bands[iIdx].top});
                if (iIdx > 0) verts.push_back({sel_bands[iIdx - 1].right, sel_bands[iIdx].top});
            }
            Color sc = with_alpha(theme.primary, 0.15f);
            emit_filled_polygon(verts, 4.0f, sc.r / 255.0f, sc.g / 255.0f,
                                sc.b / 255.0f, sc.a / 255.0f, clip, has_clip, tris);
        }
        const txt::CaretPosition caret_position = txt::caret_position(layout, display_caret);
        uint32_t text_grad_id = 0;
        if (paint_style.text_gradient && paint_style.gradient.enabled && !node.text.empty()) {
            const size_t base = m_text_gradients.size();
            m_text_gradients.resize(base + 32u, 0.0f);
            float* out = m_text_gradients.data() + base;
            out[0] = node.rect.x;
            out[1] = node.rect.y;
            out[2] = node.rect.w;
            out[3] = node.rect.h;
            const Gradient& tg = paint_style.gradient;
            const TextGradientStops* ext = paint_style.text_gradient_stops.get();
            if (ext && ext->count >= 2) {
                const int count = std::clamp(ext->count, 0, kMaxTextGradientStops);
                const size_t stop_base = m_text_gradient_stops.size();
                m_text_gradient_stops.resize(stop_base + size_t(count) * 8u, 0.0f);
                float* stops = m_text_gradient_stops.data() + stop_base;
                for (int i = 0; i < count; ++i) {
                    const GradientStop& st = ext->stops[i];
                    const float pos = st.has_position ? st.position : float(i) / float(count - 1);
                    write_color(stops + size_t(i) * 8u, st.color, op);
                    stops[size_t(i) * 8u + 4u] = pos;
                }
                write_gradient_fields(out + 4, out + 8, out + 28, out + 12, out + 16,
                                      out + 20, out + 24, tg, op);
                out[24 + 1] = 5.0f;
                out[24 + 2] = float(stop_base / 8u);
                out[24 + 3] = float(count);
                text_grad_id = uint32_t(base / 32u) + 1u;
                // Skip the legacy branch below.
            } else {
            const int stop_count = std::clamp(tg.stop_count, 0, kMaxGradientStops);
            if (stop_count >= 2) {
                const size_t stop_base = m_text_gradient_stops.size();
                m_text_gradient_stops.resize(stop_base + size_t(stop_count) * 8u, 0.0f);
                float* stops = m_text_gradient_stops.data() + stop_base;
                for (int i = 0; i < stop_count; ++i) {
                    const GradientStop& st = tg.stops[i];
                    const float pos = st.has_position ? st.position
                                                      : float(i) / float(stop_count - 1);
                    write_color(stops + size_t(i) * 8u, st.color, op);
                    stops[size_t(i) * 8u + 4u] = pos;
                }
                write_gradient_fields(out + 4, out + 8, out + 28, out + 12, out + 16,
                                      out + 20, out + 24, tg, op);
                // Multi-stop mode: info.y = 5, info.z = stop base, info.w = count.
                out[24 + 1] = 5.0f;
                out[24 + 2] = float(stop_base / 8u);
                out[24 + 3] = float(stop_count);
            } else {
                write_gradient_fields(out + 4, out + 8, out + 28, out + 12, out + 16,
                                      out + 20, out + 24, tg, op);
            }
            text_grad_id = uint32_t(base / 32u) + 1u;
            }
        }
        for (size_t i = 0; i < layout.lines.size(); ++i) {
            const txt::Line& line = layout.lines[i];
            float x = base_x;
            if (style.text_align == TextAlign::Center) {
                x += (inner_w - line.width) * 0.5f;
            } else if (style.text_align == TextAlign::End) {
                x += inner_w - line.width;
            }
            const float line_top = base_y + float(i) * layout.line_height;
            const float baseline = line_top + line.baseline;

            // Preedit background / selection / underline geometry for this line
            // (colors are theme tokens; no literal colors here).
            float preedit_x0 = 0.0f, preedit_x1 = 0.0f, preedit_sel_x0 = 0.0f,
                  preedit_sel_x1 = 0.0f;
            bool has_line_preedit = false;
            bool has_line_preedit_sel = false;
            if (has_preedit) {
                const uint32_t sel_begin =
                    ims->preedit_has_selection
                        ? preedit_begin + std::min(ims->preedit_selection_start,
                                                   uint32_t(ims->preedit_text.size()))
                        : 0;
                const uint32_t sel_end =
                    ims->preedit_has_selection
                        ? preedit_begin + std::min(ims->preedit_selection_end,
                                                   uint32_t(ims->preedit_text.size()))
                        : 0;
                for (const auto& glyph : line.glyphs) {
                    const float gx0 = x + glyph.x;
                    const float gx1 = gx0 + glyph.advance;
                    if (glyph.byte >= preedit_begin && glyph.byte < preedit_end) {
                        if (!has_line_preedit) preedit_x0 = gx0;
                        preedit_x1 = gx1;
                        has_line_preedit = true;
                    }
                    if (ims->preedit_has_selection && sel_end > sel_begin &&
                        glyph.byte >= sel_begin && glyph.byte < sel_end) {
                        if (!has_line_preedit_sel) preedit_sel_x0 = gx0;
                        preedit_sel_x1 = gx1;
                        has_line_preedit_sel = true;
                    }
                }
                if (has_line_preedit && theme.ime_preedit_background.visible()) {
                    fill_rect(preedit_x0, line_top, preedit_x1 - preedit_x0,
                              layout.line_height, Radius4{2.0f, 2.0f, 2.0f, 2.0f},
                              theme.ime_preedit_background);
                }
                if (has_line_preedit_sel && theme.ime_preedit_selection.visible()) {
                    fill_rect(preedit_sel_x0, line_top, preedit_sel_x1 - preedit_sel_x0,
                              layout.line_height, Radius4{2.0f, 2.0f, 2.0f, 2.0f},
                              theme.ime_preedit_selection);
                }
            }

            for (const auto& span : line.spans) {
                const TextRun& run = run_at(span.run);
                const Color color = color_for(run);
                // Solid run background: a terminal cell (square, full line
                // height) or any host that wants a rectangular highlight.
                if (run.background.visible()) {
                    const float radius = std::max(0.0f, run.background_radius);
                    fill_rect(x + span.x, line_top, span.width, layout.line_height,
                              Radius4{radius, radius, radius, radius}, run.background);
                }
                if (run.chip) {
                    const float h = std::max(0.0f, layout.line_height - 2.0f);
                    fill_rect(x + span.x, line_top + 1.0f, span.width + 4.0f, h,
                              Radius4{3.0f, 3.0f, 3.0f, 3.0f}, run.chip_color);
                }
                if (run.code && !run.chip && !run.background.visible()) {
                    const float h = std::max(0.0f, layout.line_height - 2.0f);
                    fill_rect(x + span.x, line_top + 1.0f, span.width, h,
                              Radius4{std::min(4.0f, h * 0.5f), std::min(4.0f, h * 0.5f),
                                      std::min(4.0f, h * 0.5f), std::min(4.0f, h * 0.5f)},
                              theme.surface_alt);
                }
                if ((run.link && !run.chip) || run.underline) {
                    fill_rect(x + span.x, baseline + 1.5f, span.width, 1.25f,
                              Radius4{0.5f, 0.5f, 0.5f, 0.5f}, color);
                }
                if (run.strikethrough) {
                    fill_rect(x + span.x, baseline - props.size * 0.32f, span.width, 1.25f,
                              Radius4{0.5f, 0.5f, 0.5f, 0.5f}, color);
                }
            }

            for (const auto& glyph : line.glyphs) {
                const TextRun& run = run_at(glyph.run);
                // Subpixel positioning (GPUI/Chromium): the pen x is split into
                // an integer device-pixel origin plus a fractional part
                // quantized to 4 variants. The glyph is rasterized for that
                // exact offset and blitted on the pixel grid, so advances stay
                // fractional and every stem keeps its true shape instead of
                // being snapped per glyph (uneven spacing) or resampled
                // (blur).
                constexpr int kBins = 4;
                const float device_x = (x + glyph.x) * scale;
                float origin_x = std::floor(device_x);
                int bin = int(std::lround((device_x - origin_x) * float(kBins)));
                if (bin >= kBins) { origin_x += 1.0f; bin = 0; }
                // A glyph shaped by a fallback face (Hebrew, Arabic) comes
                // from that face's atlas, not the run font's.
                const txt::FontId glyph_font =
                    glyph.font != txt::kInvalidFont ? glyph.font : node.font;
                const float glyph_weight = font_weight_value(run.weight, run.weight_num);
                const GlyphAtlas::Entry* entry = m_atlas.ensure(
                    glyph_font, glyph.glyph, props.size, scale, glyph_weight, run.italic,
                    float(bin) / float(kBins));
                if (!entry || entry->w <= 0.0f || entry->h <= 0.0f) continue;

                GlyphInstance instance{};
                // Bitmap origin is an integer device pixel; the subpixel shift
                // already lives inside the rasterized bitmap (bearing).
                instance.rect[0] = origin_x / scale + entry->bx;
                instance.rect[1] = snap_pixel(baseline - entry->by, scale);
                instance.rect[2] = entry->w;
                instance.rect[3] = entry->h;
                instance.uv[0] = entry->u0;
                instance.uv[1] = entry->v0;
                instance.uv[2] = entry->u1;
                instance.uv[3] = entry->v1;
                Color glyph_color = color_for(run);
                if (has_preedit && glyph.byte >= preedit_begin &&
                    glyph.byte < preedit_end && theme.ime_preedit.visible()) {
                    glyph_color = theme.ime_preedit;
                }
                write_color(instance.color, glyph_color, op);
                write_clip(instance.clip, clip, has_clip);
                instance.params[0] = entry->color ? 1.0f : 0.0f;
                if (text_grad_id != 0u) instance.params[2] = float(text_grad_id);
                apply_glyph_xform(instance);
                glyphs.push_back(instance);
            }

            if (has_preedit && has_line_preedit && ims->preedit_underline &&
                theme.ime_preedit_underline.visible()) {
                fill_rect(preedit_x0, baseline + 1.5f, preedit_x1 - preedit_x0, 1.5f,
                          Radius4{0.5f, 0.5f, 0.5f, 0.5f},
                          theme.ime_preedit_underline);
            }

            const Color caret_color =
                has_preedit && theme.ime_preedit.visible() ? theme.ime_preedit
                                                           : text_color;
            if (node.editable && node.focused && frame.caret_visible() &&
                i == caret_position.line) {
                const float caret_w = 1.0f;
                const float caret_h = std::max(1.0f, layout.line_height - 4.0f);
                const float caret_x = snap_pixel(x + caret_position.x, scale);
                const float caret_y = snap_pixel(line_top + 2.0f, scale);
                fill_rect(caret_x, caret_y, caret_w, caret_h, Radius4{}, caret_color);
            }
        }

        // An empty focused input has no lines, but still needs a visible caret.
        if (layout.lines.empty() && node.editable && node.focused && frame.caret_visible()) {
            const float caret_w = 1.0f;
            const float caret_h = std::max(1.0f, props.size * 1.2f - 4.0f);
            const float caret_x = snap_pixel(base_x, scale);
            const float caret_y = snap_pixel(base_y + 2.0f, scale);
            const Color caret_color =
                has_preedit && theme.ime_preedit.visible() ? theme.ime_preedit
                                                           : text_color;
            fill_rect(caret_x, caret_y, caret_w, caret_h, Radius4{}, caret_color);
        }
    }

    // Custom GPU surface (shader surface, Canvas2D, Scene3D): emit a barrier
    // right before children so content paints above it in exact tree order.
    if (node.custom_paint) {
        node.custom_paint->prepare(now_seconds);
        const Rect visible = has_clip ? intersect_rect(box, clip) : box;
        if (on_screen(box) && visible.w > 0.0f && visible.h > 0.0f &&
            (!m_partial || damage_intersects(box))) {
            if (node.custom_paint->kind() == CustomPaintKind::Canvas2D) {
                paint_canvas_batches(
                    static_cast<const canvas::Canvas2D&>(*node.custom_paint), box, node.rect,
                    paint_style, opacity * paint_style.opacity, any_xform, node_xform, clip,
                    has_clip, scale, now_seconds, rects, glyphs, images, rasters,
                    raster_images, tris, aa);
            } else if (node.custom_paint->failed()) {
                Color fill_c = theme.danger;
                fill_c.a = 80;
                fill(box, paint_style.radius, fill_c, theme.danger, 1.0f);
            } else if (node.custom_paint->kind() == CustomPaintKind::NativeSurface &&
                       static_cast<const native::NativeSurface&>(*node.custom_paint)
                               .primitives_canvas() != nullptr) {
                paint_canvas_batches(
                    *static_cast<const native::NativeSurface&>(*node.custom_paint)
                         .primitives_canvas(),
                    box, node.rect, paint_style, opacity * paint_style.opacity,
                    any_xform, node_xform, clip, has_clip, scale, now_seconds, rects,
                    glyphs, images, rasters, raster_images, tris, aa);
            } else {
                BlurOp op{};
                op.kind = EffectKind::CustomSurface;
                op.rect[0] = visible.x;
                op.rect[1] = visible.y;
                op.rect[2] = visible.w;
                op.rect[3] = visible.h;
                op.node[0] = box.x;
                op.node[1] = box.y;
                op.node[2] = box.w;
                op.node[3] = box.h;
                op.radius[0] = paint_style.radius.tl;
                op.radius[1] = paint_style.radius.tr;
                op.radius[2] = paint_style.radius.br;
                op.radius[3] = paint_style.radius.bl;
                if (has_clip) {
                    op.clip[0] = clip.x;
                    op.clip[1] = clip.y;
                    op.clip[2] = clip.w;
                    op.clip[3] = clip.h;
                }
                op.custom_source = node.custom_paint.get();
                op.custom_opacity = opacity * paint_style.opacity;
                op.custom_xform = node_xform;
                op.custom_has_xform = any_xform;
                op.custom_clip_path = paint_style.clip_path;
                op.custom_layout_rect = node.rect;
                op.custom_pointer = frame.pointer();
                op.custom_time = now_seconds;
                op.custom_theme[0] = theme.bg;
                op.custom_theme[1] = theme.surface;
                op.custom_theme[2] = theme.fg;
                op.custom_theme[3] = theme.primary;
                op.custom_error_color = theme.danger;
                if (node.custom_paint->uses_pointer()) m_pointer_effects = true;
                const float hz = node.custom_paint->paint_hz();
                if (node.custom_paint->animated() && hz > 0.0f) {
                    m_next_animation_time =
                        std::min(m_next_animation_time, now_seconds + 1.0 / double(hz));
                }
                op.rects = rects.size();
                op.glyphs = glyphs.size();
                op.images = images.size();
                op.rasters = rasters.size();
                op.tris = tris.size() / 9;
                op.aa = aa.size();
                op.node_id = id;
                bench::counters().blur_ops += 1;
                blurs.push_back(op);
            }
        }
    }

    Rect child_clip = clip;
    bool child_has_clip = has_clip;
    if (style.clip ||
        (style.scroll.enabled && (node.scroll_max > 0.0f || node.scroll_max_x > 0.0f))) {
        const float csx = snap_pixel(box.x, scale);
        const float csy = snap_pixel(box.y, scale);
        const float cex = snap_pixel(box.x + box.w, scale);
        const float cey = snap_pixel(box.y + box.h, scale);
        const Rect snapped_box{csx, csy, std::max(0.0f, cex - csx),
                               std::max(0.0f, cey - csy)};
        child_clip = has_clip ? intersect_rect(clip, snapped_box) : snapped_box;
        child_has_clip = true;
    }

    if (!child_has_clip || (child_clip.w > 0.0f && child_clip.h > 0.0f)) {
        bool layered_order = false;
        for (const NodeId child : node.children) {
            if (frame.node(child).style.index != 0) {
                layered_order = true;
                break;
            }
        }
        if (!layered_order) {
            for (const NodeId child : node.children) {
                // Skip subtrees that are entirely outside the (scrolled) clip
                // without even entering paint(): this is what keeps long lists
                // cheap while scrolling.
                if (child_has_clip) {
                    const Rect& cr = frame.node(child).rect;
                    if (cr.x + cr.w <= child_clip.x || cr.x >= child_clip.x + child_clip.w ||
                        cr.y + cr.h <= child_clip.y || cr.y >= child_clip.y + child_clip.h) {
                        continue;
                    }
                }
                paint(frame, child, op, scale, now_seconds, theme, slot, effective,
                      child_clip, child_has_clip, anim_dx + css_dx,
                      anim_dy + css_dy, child_xform_active ? &child_matrix : nullptr);
            }
        } else {
            // Siblings paint in ascending index order; equal indexes keep the
            // order the component declared them in.
            std::vector<NodeId> ordered(node.children);
            std::stable_sort(ordered.begin(), ordered.end(),
                             [&frame](NodeId a, NodeId b) {
                                 return frame.node(a).style.index <
                                        frame.node(b).style.index;
                             });
            for (const NodeId child : ordered) {
                if (child_has_clip) {
                    const Rect& cr = frame.node(child).rect;
                    if (cr.x + cr.w <= child_clip.x || cr.x >= child_clip.x + child_clip.w ||
                        cr.y + cr.h <= child_clip.y || cr.y >= child_clip.y + child_clip.h) {
                        continue;
                    }
                }
                paint(frame, child, op, scale, now_seconds, theme, slot, effective,
                      child_clip, child_has_clip, anim_dx + css_dx,
                      anim_dy + css_dy, child_xform_active ? &child_matrix : nullptr);
            }
        }
    }

    if (!paint_style.filter.empty() && on_screen(box)) {
        const Rect visible = has_clip ? intersect_rect(box, clip) : box;
        if (visible.w > 0.0f && visible.h > 0.0f) {
            BlurOp op{};
            op.rect[0] = visible.x;
            op.rect[1] = visible.y;
            op.rect[2] = visible.w;
            op.rect[3] = visible.h;
            op.node[0] = box.x;
            op.node[1] = box.y;
            op.node[2] = box.w;
            op.node[3] = box.h;
            op.radius[0] = paint_style.radius.tl;
            op.radius[1] = paint_style.radius.tr;
            op.radius[2] = paint_style.radius.br;
            op.radius[3] = paint_style.radius.bl;
            op.mask_top = paint_style.effect.mask_top;
            op.mask_bottom = paint_style.effect.mask_bottom;
            op.kind = EffectKind::ContentFilter;
            op.filter = paint_style.filter;
            op.surface = m_paint_surface;
            if (has_clip) {
                op.clip[0] = clip.x;
                op.clip[1] = clip.y;
                op.clip[2] = clip.w;
                op.clip[3] = clip.h;
            }
            op.rects = rects.size();
            op.glyphs = glyphs.size();
            op.images = images.size();
            op.rasters = rasters.size();
            op.tris = tris.size() / 9;
            op.aa = aa.size();
            op.node_id = id;
            bench::counters().blur_ops += 1;
            blurs.push_back(op);
        }
    }

    // Grain/dither post-content barrier: everything this node owns is already
    // in the scene (background, text, children), so capturing this region and
    // writing it back with noise reaches the node's own pixels. The barrier
    // sits before the scrollbars and before later siblings, which stay crisp.
    if (grain_post && on_screen(box)) {
        const Rect visible = has_clip ? intersect_rect(box, clip) : box;
        if (visible.w > 0.0f && visible.h > 0.0f) {
            BlurOp op{};
            op.rect[0] = visible.x;
            op.rect[1] = visible.y;
            op.rect[2] = visible.w;
            op.rect[3] = visible.h;
            op.node[0] = box.x;
            op.node[1] = box.y;
            op.node[2] = box.w;
            op.node[3] = box.h;
            op.kind = EffectKind::Grain;
            op.radius[0] = paint_style.radius.tl;
            op.radius[1] = paint_style.radius.tr;
            op.radius[2] = paint_style.radius.br;
            op.radius[3] = paint_style.radius.bl;
            op.mask_top = paint_style.effect.mask_top;
            op.mask_bottom = paint_style.effect.mask_bottom;
            op.grain = paint_style.effect.grain;
            op.grain_time = float(now_seconds) * op.grain.speed;
            op.surface = m_paint_surface;
            if (op.grain.speed > 0.0f) {
                // The host watches next_animation_time() and repaints; grain
                // runs at 30 Hz, enough for film noise and cheaper than the
                // display refresh.
                m_next_animation_time =
                    std::min(m_next_animation_time, now_seconds + 1.0 / 30.0);
            }
            if (has_clip) {
                op.clip[0] = clip.x;
                op.clip[1] = clip.y;
                op.clip[2] = clip.w;
                op.clip[3] = clip.h;
            }
            op.rects = rects.size();
            op.glyphs = glyphs.size();
            op.images = images.size();
            op.rasters = rasters.size();
            op.tris = tris.size() / 9;
            op.aa = aa.size();
            op.node_id = id;
            bench::counters().blur_ops += 1;
            blurs.push_back(op);
        }
    }

    // Border beam: a conic gradient + travelling arc over the node's outline,
    // plus an outer glow. No capture: the quad is expanded by the glow and
    // the shader masks the ring and the soft falloff. It sits before the
    // scrollbars and later siblings, like grain.
    if (beam_post && on_screen(box)) {
        BorderBeam beam = paint_style.effect.border_beam;
        if (!beam.from.visible()) beam.from = theme.primary;
        if (!beam.to.visible()) beam.to = mix(theme.primary, theme.fg, 0.55f);
        const float pad = std::max(0.0f, beam.width) +
                          std::max(0.0f, beam.glow) * 3.0f + 2.0f;
        const Rect grown{box.x - pad, box.y - pad, box.w + pad * 2.0f,
                         box.h + pad * 2.0f};
        const Rect visible = has_clip ? intersect_rect(grown, clip) : grown;
        if (visible.w > 0.0f && visible.h > 0.0f) {
            BlurOp op{};
            op.rect[0] = visible.x;
            op.rect[1] = visible.y;
            op.rect[2] = visible.w;
            op.rect[3] = visible.h;
            op.node[0] = box.x;
            op.node[1] = box.y;
            op.node[2] = box.w;
            op.node[3] = box.h;
            op.kind = EffectKind::BorderBeam;
            op.radius[0] = paint_style.radius.tl;
            op.radius[1] = paint_style.radius.tr;
            op.radius[2] = paint_style.radius.br;
            op.radius[3] = paint_style.radius.bl;
            op.border_beam = beam;
            op.beam_time = float(now_seconds);
            if (beam.speed > 0.0f) {
                // A moving beam wants a smoother cadence than grain's 30 Hz.
                // Ask slightly ahead of a 60 Hz refresh so the frame is
                // already encoded when the vblank arrives (FIFO then paces
                // exactly to the display instead of missing every Nth vblank).
                m_next_animation_time =
                    std::min(m_next_animation_time, now_seconds + 1.0 / 61.0);
            }
            if (has_clip) {
                op.clip[0] = clip.x;
                op.clip[1] = clip.y;
                op.clip[2] = clip.w;
                op.clip[3] = clip.h;
            }
            op.rects = rects.size();
            op.glyphs = glyphs.size();
            op.images = images.size();
            op.rasters = rasters.size();
            op.tris = tris.size() / 9;
            op.aa = aa.size();
            op.node_id = id;
            bench::counters().blur_ops += 1;
            blurs.push_back(op);
        }
    }

    // Data-driven post-process chain barrier (shaders/effects/<id>): post
    // content like grain, runs arbitrary ping-pong WGSL passes over the node.
    if (paint_style.effect.enabled() && paint_style.effect.kind == EffectKind::CustomPost &&
        on_screen(box)) {
        const Rect visible = has_clip ? intersect_rect(box, clip) : box;
        if (visible.w > 0.0f && visible.h > 0.0f) {
            BlurOp op{};
            op.rect[0] = visible.x;
            op.rect[1] = visible.y;
            op.rect[2] = visible.w;
            op.rect[3] = visible.h;
            op.node[0] = box.x;
            op.node[1] = box.y;
            op.node[2] = box.w;
            op.node[3] = box.h;
            op.kind = EffectKind::CustomPost;
            op.radius[0] = paint_style.radius.tl;
            op.radius[1] = paint_style.radius.tr;
            op.radius[2] = paint_style.radius.br;
            op.radius[3] = paint_style.radius.bl;
            op.mask_top = paint_style.effect.mask_top;
            op.mask_bottom = paint_style.effect.mask_bottom;
            op.surface = m_paint_surface;
            if (has_clip) {
                op.clip[0] = clip.x;
                op.clip[1] = clip.y;
                op.clip[2] = clip.w;
                op.clip[3] = clip.h;
            }
            std::snprintf(op.post_effect_id, sizeof(op.post_effect_id), "%s",
                          paint_style.effect.post_effect_id.c_str());
            for (int i = 0; i < 32; ++i) op.post_params[i] = paint_style.effect.post_params[i];
            op.custom_time = now_seconds;
            op.rects = rects.size();
            op.glyphs = glyphs.size();
            op.images = images.size();
            op.rasters = rasters.size();
            op.tris = tris.size() / 9;
            op.aa = aa.size();
            op.node_id = id;
            bench::counters().blur_ops += 1;
            blurs.push_back(op);
        }
    }

    // Scrollbars are painted after their content, but stay inside the ancestor
    // clip so a scrollbar can never escape a parent scrolling viewport.
    // Every visual choice comes from ScrollOptions / Theme tokens: flat color,
    // linear gradient, opacity, hover overrides and backdrop liquid glass.
    {
        const ScrollOptions& sc = style.scroll;
        struct ResolvedScrollPart {
            Color fill = colors::transparent;
            Gradient gradient{};
            float opacity = 1.0f;
            bool glass = false;
            LiquidGlass glass_params{};
        };
        auto resolve_track = [&]() -> ResolvedScrollPart {
            ResolvedScrollPart out;
            const ScrollbarStyle& st = sc.track;
            out.fill = st.color.visible() ? st.color : sc.track_color;
            out.gradient = st.gradient;
            out.opacity = st.opacity;
            out.glass = st.liquid_glass;
            out.glass_params = st.glass;
            if (!out.fill.visible() && !out.gradient.enabled && !out.glass) {
                out.fill = theme.scrollbar_track;
            }
            return out;
        };
        auto resolve_thumb = [&](bool hovered) -> ResolvedScrollPart {
            ResolvedScrollPart out;
            const ScrollbarStyle& st = sc.thumb;
            out.fill = st.color.visible()
                           ? st.color
                           : (sc.thumb_color.visible() ? sc.thumb_color
                                                      : colors::transparent);
            out.gradient = st.gradient;
            out.opacity = (hovered && st.hover_opacity >= 0.0f) ? st.hover_opacity
                                                                 : st.opacity;
            out.glass = st.liquid_glass;
            out.glass_params = st.glass;
            if (hovered) {
                if (st.hover_color.visible()) {
                    out.fill = st.hover_color;
                    if (!st.hover_gradient.enabled) out.gradient.enabled = false;
                }
                if (st.hover_gradient.enabled) out.gradient = st.hover_gradient;
                if (st.hover_liquid_glass) {
                    out.glass = true;
                    out.glass_params = st.hover_glass;
                }
            }
            if (!out.fill.visible() && !out.gradient.enabled && !out.glass) {
                out.fill = hovered && theme.scrollbar_thumb_hover.visible()
                               ? theme.scrollbar_thumb_hover
                               : theme.scrollbar_thumb;
            }
            return out;
        };
        auto paint_scroll_part = [&](Rect rect, Radius4 radius,
                                     const ResolvedScrollPart& part) {
            if (rect.w <= 0.0f || rect.h <= 0.0f) return;
            const float part_opacity = std::clamp(part.opacity, 0.0f, 1.0f);
            if (part_opacity <= 0.0f) return;

            if (part.glass) {
                const Rect active_clip = child_has_clip ? child_clip : clip;
                const bool active_has_clip = child_has_clip || has_clip;
                const Rect visible =
                    active_has_clip ? intersect_rect(rect, active_clip) : rect;
                if (visible.w > 0.0f && visible.h > 0.0f) {
                    BlurOp glass_op{};
                    glass_op.rect[0] = visible.x;
                    glass_op.rect[1] = visible.y;
                    glass_op.rect[2] = visible.w;
                    glass_op.rect[3] = visible.h;
                    glass_op.node[0] = rect.x;
                    glass_op.node[1] = rect.y;
                    glass_op.node[2] = rect.w;
                    glass_op.node[3] = rect.h;
                    glass_op.radius[0] = radius.tl;
                    glass_op.radius[1] = radius.tr;
                    glass_op.radius[2] = radius.br;
                    glass_op.radius[3] = radius.bl;
                    glass_op.kind = EffectKind::LiquidGlass;
                    glass_op.glass = part.glass_params;
                    glass_op.glass.opacity =
                        std::clamp(glass_op.glass.opacity, 0.0f, 1.0f) * part_opacity;
                    glass_op.surface = m_paint_surface;
                    if (active_has_clip) {
                        glass_op.clip[0] = active_clip.x;
                        glass_op.clip[1] = active_clip.y;
                        glass_op.clip[2] = active_clip.w;
                        glass_op.clip[3] = active_clip.h;
                    }
                    glass_op.rects = rects.size();
                    glass_op.glyphs = glyphs.size();
                    glass_op.images = images.size();
                    glass_op.rasters = rasters.size();
                    glass_op.tris = tris.size() / 9;
                    glass_op.aa = aa.size();
                    glass_op.node_id = id;
                    if (glass_op.glass.cursor_light) m_pointer_effects = true;
                    bench::counters().blur_ops += 1;
                    blurs.push_back(glass_op);
                }
            }

            const bool has_fill = part.fill.visible();
            const bool has_grad = part.gradient.enabled;
            if (!has_fill && !has_grad) return;
            if (m_partial && !damage_intersects(rect)) return;
            RectInstance instance{};
            instance.rect[0] = rect.x;
            instance.rect[1] = rect.y;
            instance.rect[2] = rect.w;
            instance.rect[3] = rect.h;
            instance.radius[0] = radius.tl;
            instance.radius[1] = radius.tr;
            instance.radius[2] = radius.br;
            instance.radius[3] = radius.bl;
            instance.params[0] = 0.0f;
            const float alpha = op * part_opacity;
            write_color(instance.color, has_grad ? colors::transparent : part.fill, alpha);
            if (has_grad) {
                write_color(instance.grad_from, part.gradient.from, alpha);
                write_color(instance.grad_to, part.gradient.to, alpha);
                const float part_rad =
                    part.gradient.angle * 3.14159265358979323846f / 180.0f;
                instance.params[1] = part_rad;
                instance.params[2] = 1.0f;
                instance.grad_axis[0] = std::cos(part_rad);
                instance.grad_axis[1] = std::sin(part_rad);
            }
            write_clip(instance.clip, clip, has_clip);
            rects.push_back(instance);
        };

        const bool reveal_hover =
            bamboo::scroll::resolve_reveal_on_container_hover(sc.reveal);
        if (sc.enabled && node.scrollbar_visible &&
            (sc.mode != ScrollbarMode::Hover || node.scrollbar_hovered) &&
            (!reveal_hover || node.scroll_container_hovered || node.scrollbar_hovered) &&
            node.scrollbar_track.h > 0.0f) {
            const Rect& track = node.scrollbar_track;
            const float max_w = std::max(1.0f, track.w);
            const float base_w = std::min(std::max(1.0f, sc.width), max_w);
            const float bar_w = std::min(node.scrollbar_hovered
                                             ? std::max(base_w, sc.hover_width)
                                             : base_w,
                                         max_w);
            const float x = sc.side == ScrollbarSide::Right
                                ? track.x + track.w - bar_w
                                : track.x;
            const float capsule = bar_w * 0.5f;
            const float track_radius = sc.radius < 0.0f
                                           ? capsule
                                           : std::min(sc.radius,
                                                      std::min(capsule, track.h * 0.5f));
            const float thumb_h = std::min(node.scrollbar_thumb.h, track.h);
            const float thumb_radius = sc.radius < 0.0f
                                           ? capsule
                                           : std::min(sc.radius,
                                                      std::min(capsule, thumb_h * 0.5f));
            paint_scroll_part(
                Rect{x, track.y, bar_w, track.h},
                Radius4{track_radius, track_radius, track_radius, track_radius},
                resolve_track());
            paint_scroll_part(
                Rect{x, node.scrollbar_thumb.y, bar_w, thumb_h},
                Radius4{thumb_radius, thumb_radius, thumb_radius, thumb_radius},
                resolve_thumb(node.scrollbar_hovered));
        }

        // The horizontal bar is the same capsule rotated ninety degrees, painted
        // in the lane the layout reserved at the bottom of the viewport.
        const bool reveal_hover_x =
            bamboo::scroll::resolve_reveal_on_container_hover(sc.reveal);
        if (sc.enabled && node.scrollbar_x_visible &&
            (bamboo::horizontal_scrollbar_mode(sc) != ScrollbarMode::Hover ||
             node.scrollbar_x_hovered) &&
            (!reveal_hover_x || node.scroll_container_hovered || node.scrollbar_x_hovered) &&
            node.scrollbar_x_track.w > 0.0f) {
            const Rect& track = node.scrollbar_x_track;
            const float max_h = std::max(1.0f, track.h);
            const float base_h = std::min(std::max(1.0f, sc.width), max_h);
            const float bar_h = std::min(node.scrollbar_x_hovered
                                             ? std::max(base_h, sc.hover_width)
                                             : base_h,
                                         max_h);
            const float y = track.y + track.h - bar_h;
            const float capsule = bar_h * 0.5f;
            const float track_radius = sc.radius < 0.0f
                                           ? capsule
                                           : std::min(sc.radius,
                                                      std::min(capsule, track.w * 0.5f));
            const float thumb_w = std::min(node.scrollbar_x_thumb.w, track.w);
            const float thumb_radius = sc.radius < 0.0f
                                           ? capsule
                                           : std::min(sc.radius,
                                                      std::min(capsule, thumb_w * 0.5f));
            paint_scroll_part(
                Rect{track.x, y, track.w, bar_h},
                Radius4{track_radius, track_radius, track_radius, track_radius},
                resolve_track());
            paint_scroll_part(
                Rect{node.scrollbar_x_thumb.x, y, thumb_w, bar_h},
                Radius4{thumb_radius, thumb_radius, thumb_radius, thumb_radius},
                resolve_thumb(node.scrollbar_x_hovered));
        }
    }
}

void Renderer::trim_memory() {
    invalidate_frame_bind_groups();
    m_custom_targets.clear();
    m_retained = wgpu::Texture();
    m_retained_view = wgpu::TextureView();
    m_retained_w = m_retained_h = 0;
    m_retained_valid = false;
    m_scene = wgpu::Texture();
    m_scene_view = wgpu::TextureView();
    m_scene_w = m_scene_h = 0;
    m_blur_targets.clear();
    m_blur_cache.clear();

    auto recreate = [&](wgpu::Buffer& buffer, uint64_t& capacity, uint64_t size,
                        wgpu::BufferUsage usage) {
        if (capacity <= size) return;
        wgpu::BufferDescriptor desc{};
        desc.size = size;
        desc.usage = buffer_usage(usage, wgpu::BufferUsage::CopyDst);
        buffer = m_device.CreateBuffer(&desc);
        capacity = size;
    };
    recreate(m_rect_buffer, m_rect_capacity, kRectStride, wgpu::BufferUsage::Storage);
    recreate(m_glyph_buffer, m_glyph_capacity, kGlyphStride, wgpu::BufferUsage::Storage);
    recreate(m_image_buffer, m_image_capacity, kImageStride, wgpu::BufferUsage::Storage);
    recreate(m_tri_buffer, m_tri_capacity, 24 * 1024, wgpu::BufferUsage::Vertex);
    recreate(m_aa_buffer, m_aa_capacity, 64u * bamboo::gpu::kAaInstanceBytes,
             wgpu::BufferUsage::Storage);
    m_aa_bind_group = wgpu::BindGroup();

    m_prev_snapshot.clear();
    m_prev_arena.clear();
    m_prev_global_hash = 0;
    m_image_cache.collect_garbage(0);
    m_atlas.release();
    m_icon_atlas.release();
    m_icon_atlas_ready = false;
#if defined(__linux__)
    // Release resident pages of driver/library mappings whose work is done
    // until next use (shader compiles, next frame after restore). These are
    // file-backed clean pages: the kernel faults them back from disk on
    // demand, so visuals are unaffected and idle PSS drops immediately.
    if (FILE* maps = std::fopen("/proc/self/maps", "r")) {
        char line[1024];
        while (std::fgets(line, sizeof(line), maps)) {
            unsigned long lo = 0, hi = 0;
            char perms[8] = {};
            if (std::sscanf(line, "%lx-%lx %7s", &lo, &hi, perms) != 3) continue;
            if (perms[1] == 'w') continue;
            if (!std::strstr(line, "libLLVM") && !std::strstr(line, "libvulkan") &&
                !std::strstr(line, "libnvidia") && !std::strstr(line, "libbamboo.so"))
                continue;
#ifdef MADV_PAGEOUT
            // PAGEOUT (not DONTNEED): clean file-backed pages are dropped and
            // re-faulted from the file on next access. DONTNEED would hand
            // back zero pages for private mappings, corrupting code/data.
            madvise(reinterpret_cast<void*>(lo), hi - lo, MADV_PAGEOUT);
#endif
        }
        std::fclose(maps);
    }
#endif
#if defined(__GLIBC__)
    malloc_trim(0);
#endif
}

void Renderer::prefetch_images(const Frame& frame) {
    std::unordered_set<std::string> seen;
    for (size_t i = 0; i < frame.node_count(); ++i) {
        const Node& node = frame.node(NodeId(i));
        if (node.image_path.empty()) continue;
        if (!seen.insert(node.image_path).second) continue;
        m_image_cache.prefetch(node.image_path);
    }
}

namespace {

template <class T>
void append_scalar(std::string& key, const T& value) {
    key.append(reinterpret_cast<const char*>(&value), sizeof(value));
}

void append_text(std::string& key, std::string_view text) {
    append_scalar(key, text.size());
    key.append(text.data(), text.size());
}

// Text shaping is the most expensive part of a rebuild. The per-node cache
// below only survives repaints: a rebuild bumps the frame generation and every
// label is shaped again even though its text and style did not change. This
// content cache keyed by the actual inputs keeps the result across rebuilds,
// so hover/selection/storage changes do not re-run HarfBuzz for the whole UI.
std::unordered_map<std::string, txt::Layout>& text_layout_cache() {
    static std::unordered_map<std::string, txt::Layout> cache;
    return cache;
}

std::string text_layout_key(uint32_t font, const txt::TextProps& props,
                            std::string_view text, float inner_w) {
    std::string key;
    key.reserve(64 + text.size());
    append_scalar(key, font);
    append_scalar(key, props.size);
    append_scalar(key, props.weight);
    append_scalar(key, props.weight_num);
    append_scalar(key, props.line_height);
    append_scalar(key, props.letter_spacing);
    append_scalar(key, props.cell_width);
    append_scalar(key, int(props.align));
    append_scalar(key, int(props.wrap));
    append_scalar(key, props.line_clamp);
    append_scalar(key, props.markdown);
    append_scalar(key, inner_w);
    append_text(key, text);
    append_scalar(key, props.runs.size());
    for (const TextRun& run : props.runs) {
        append_text(key, run.text);
        append_scalar(key, int(run.weight));
        append_scalar(key, run.weight_num);
        append_scalar(key, run.italic);
        append_text(key, run.font_family);
        append_scalar(key, run.code);
        append_scalar(key, run.link);
        append_scalar(key, run.image);
        append_scalar(key, run.chip);
        append_scalar(key, int(run.chip_color.r) << 24 | int(run.chip_color.g) << 16 |
                                int(run.chip_color.b) << 8 | int(run.chip_color.a));
        append_scalar(key, int(run.background.r) << 24 | int(run.background.g) << 16 |
                                int(run.background.b) << 8 | int(run.background.a));
        append_scalar(key, run.background_radius);
    }
    return key;
}

} // namespace

const txt::Layout& Renderer::cached_text(const Frame& frame, NodeId id, uint32_t font,
                                         const txt::TextProps& props, std::string_view text,
                                         float inner_w) {
    const size_t want = size_t(id) + 1;
    if (m_text_cache.size() < want) {
        m_text_cache.resize(std::max(want, m_text_cache.size() * 2));
    }
    // Both cache levels key by the RESOLVED face, not the node's inherited
    // font: a default-family switch (theme font) must re-shape even
    // fixed-width text, whose width does not change with the family.
    const int resolved_weight = int(std::lround(
        font_weight_value(props.weight, props.weight_num)));
    const uint32_t resolved =
        txt::font_for_family_or_default(props.font_family, resolved_weight, false);
    const uint32_t key_font = resolved != txt::kInvalidFont ? resolved : font;
    TextCacheEntry& entry = m_text_cache[id];
    if (entry.generation == frame.generation() && entry.width == inner_w &&
        entry.font == key_font && entry.text == text) {
        return entry.layout;
    }

    auto& cache = text_layout_cache();
    // Bounded: filenames and search results are unbounded, but the working set
    // of a window is not. Dropping the map is safe: entries here are copies,
    // the per-node cache owns the Layout references used by the paint pass.
    // Evict half (not all) past the cap: clearing turned every frame after
    // the working set crossed it into a full re-shape frame.
    if (cache.size() >= 16384) {
        size_t remaining = cache.size() / 2;
        for (auto it = cache.begin(); remaining > 0 && it != cache.end();) {
            it = cache.erase(it);
            --remaining;
        }
    }
    std::string key = text_layout_key(key_font, props, text, inner_w);
    auto found = cache.find(key);
    if (found == cache.end()) {
        found = cache.emplace(std::move(key), txt::layout(font, props, text, inner_w)).first;
    }
    entry.layout = found->second;
    entry.generation = frame.generation();
    entry.width = inner_w;
    entry.font = key_font;
    entry.text.assign(text);
    return entry.layout;
}

void Renderer::render(const Frame& frame, const Theme& theme, const wgpu::TextureView& view,
                      const wgpu::Texture& target_texture, float scale, double now_seconds,
                      bool allow_partial, const DamageHint* hint) {
    static const bool rlog = std::getenv("BAMBOO_RENDER_LOG") != nullptr;
    const auto rlog_t0 = std::chrono::steady_clock::now();
    auto rlog_mark = [&](const char* label) {
        if (!rlog) return;
        const auto now = std::chrono::steady_clock::now();
        std::fprintf(stderr, "[render] %s=%.2f ", label,
                     std::chrono::duration<double, std::milli>(now - rlog_t0).count());
    };
    // Keep cached raster textures within budget (LRU). Runs before the
    // paint walk, while no Entry pointers from a previous frame are live.
    m_image_cache.collect_garbage(64ull * 1024 * 1024);
    m_next_animation_time = std::numeric_limits<double>::infinity();
    if (!view) return;
    begin_custom_surface_frame();
    m_atlas.begin_frame();
    prefetch_images(frame);

    // Partial-frame damage by structural path (not recycled index): node
    // identity is the DFS path (sibling index or key), signatures fold
    // every paint input. Changed paths damage their whole subtree rects
    // (old and new). Conservative fallbacks to a full repaint: blur
    // anywhere, retained size change, global state change (viewport,
    // caret blink, font generation, theme bg/fg), structural churn, or
    // damage covering most of the viewport.
    // Effect frames always render the full scene. Detect that up front so we
    // do not build the per-node damage snapshot only to discard it.
    const bool frame_effects = frame_has_any_effect(frame);
    // Only a visible dynamic texture whose generation/size changed (or that
    // became visible / disappeared) forces a full repaint. Static or
    // off-screen DynamicTexture nodes keep the partial/retained path.
    const bool frame_has_dynamic =
        update_visible_dynamic(frame, m_prev_visible_dynamic, m_next_visible_dynamic);
    bool snapshot_built = false;
    uint64_t scene_hash = 1469598103934665603ull;
    auto scene_hash_mix = [&scene_hash](uint64_t v) {
        scene_hash ^= v + 0x9e3779b97f4a7c15ull + (scene_hash << 6) + (scene_hash >> 2);
    };
    {
        uint32_t vw_bits = 0, vh_bits = 0;
        const float vw = frame.viewport().w, vh = frame.viewport().h;
        std::memcpy(&vw_bits, &vw, 4);
        std::memcpy(&vh_bits, &vh, 4);
        scene_hash_mix(uint64_t(vw_bits) | (uint64_t(vh_bits) << 32));
        scene_hash_mix(uint64_t(theme.bg.r) | (uint64_t(theme.bg.g) << 8) |
                       (uint64_t(theme.bg.b) << 16) | (uint64_t(theme.bg.a) << 24));
    }
    auto& cur_snapshot = m_work_snapshot;
    auto& cur_arena = m_work_arena;
    cur_snapshot.clear();
    for (std::string& chunk : cur_arena) chunk.clear();
    size_t arena_chunk_index = 0;
    // Global inputs that invalidate any retained damage: viewport, font
    // generation, caret visibility and theme background/foreground/shadow.
    uint64_t global_hash = 0;
    {
        auto mixb = [&](const void* ptr, size_t len) {
            const uint8_t* b = static_cast<const uint8_t*>(ptr);
            for (size_t i = 0; i < len; ++i) {
                global_hash ^= b[i];
                global_hash *= 1099511628211ull;
            }
        };
        const float gvw = frame.viewport().w;
        const float gvh = frame.viewport().h;
        mixb(&gvw, sizeof(gvw));
        mixb(&gvh, sizeof(gvh));
        const uint64_t fgen = txt::font_generation();
        mixb(&fgen, sizeof(fgen));
        const uint8_t cv = frame.caret_visible() ? 1 : 0;
        mixb(&cv, sizeof(cv));
        mixb(&theme.bg.r, 1);
        mixb(&theme.bg.g, 1);
        mixb(&theme.bg.b, 1);
        mixb(&theme.bg.a, 1);
        mixb(&theme.fg.r, 1);
        mixb(&theme.fg.g, 1);
        mixb(&theme.fg.b, 1);
        mixb(&theme.fg.a, 1);
        mixb(&theme.shadow_color.r, 1);
        mixb(&theme.shadow_color.g, 1);
        mixb(&theme.shadow_color.b, 1);
        mixb(&theme.shadow_color.a, 1);
    }
    int full_reason = 0;
    const auto snap_begin = std::chrono::steady_clock::now();
    {
        // Partial frames are on by default (BAMBOO_PARTIAL=0 disables):
        // unchanged subtrees stay in the retained texture and only damaged
        // rects are repainted/scissored. Verified pixel-identical against
        // full rendering (offline harness + windowed A/B at 800p/1080p).
        static const bool partial_env = [] {
            const char* e = std::getenv("BAMBOO_PARTIAL");
            return !e || std::atoi(e) != 0;
        }();
        const bool partial_enabled = partial_env && allow_partial && !frame_has_dynamic;
        const bool explicit_hint =
            hint != nullptr && partial_enabled && !frame_effects &&
            !frame_has_custom_paint(frame);
        bool blur_scan = frame_effects;
        const uint32_t phys_w =
            uint32_t(std::lround(frame.viewport().w * scale));
        const uint32_t phys_h =
            uint32_t(std::lround(frame.viewport().h * scale));
        snapshot_built = partial_enabled && !explicit_hint;
        if (snapshot_built) {
            auto node_hash = [&theme](const Node& n, uint32_t sel_kind, uint32_t sel_a,
                                      uint32_t sel_b, uint64_t dyn) {
                // Field list mirrors every paint input that can change this
                // node's output; combines are one multiply-free step per
                // scalar (the old byte-wise FNV loop cost ~60 calls/node).
                uint64_t h = 1469598103934665603ull;
                auto combine = [&](uint64_t v) {
                    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
                };
                auto combinef = [&](float f) {
                    uint32_t u;
                    std::memcpy(&u, &f, sizeof(u));
                    combine(u);
                };
                auto combines = [&](std::string_view s) {
                    combine(s.size());
                    const uint8_t* ptr = reinterpret_cast<const uint8_t*>(s.data());
                    size_t len = s.size();
                    while (len >= 8) {
                        uint64_t w;
                        std::memcpy(&w, ptr, 8);
                        combine(w);
                        ptr += 8;
                        len -= 8;
                    }
                    uint64_t tail = 0;
                    for (size_t i = 0; i < len; ++i) tail = (tail << 8) | ptr[i];
                    combine(tail ^ (uint64_t(len) << 56));
                };
                auto combinec = [&](Color c) {
                    combine(uint64_t(c.r) | (uint64_t(c.g) << 8) |
                            (uint64_t(c.b) << 16) | (uint64_t(c.a) << 24));
                };
                auto combine_gradient = [&](const Gradient& g) {
                    combine(g.enabled ? 1 : 0);
                    if (!g.enabled) return;
                    combinec(g.from);
                    combinec(g.to);
                    combinef(g.angle);
                    combine(uint32_t(g.kind));
                    const int stops = std::clamp(g.stop_count, 0, kMaxGradientStops);
                    combine(uint32_t(stops));
                    for (int i = 0; i < stops; ++i) {
                        combinec(g.stops[i].color);
                        combinef(g.stops[i].position);
                        combine(g.stops[i].has_position ? 1 : 0);
                    }
                    if (g.kind == GradientKind::Radial) {
                        combinef(g.radial_cx); combinef(g.radial_cy);
                        combinef(g.radial_rx); combinef(g.radial_ry);
                    }
                };
                auto combine_filter = [&](const FilterList& fl) {
                    combine(uint32_t(std::max(0, fl.count)));
                    if (fl.count <= 0) return;
                    for (int i = 0; i < fl.count && i < kMaxFilterOps; ++i) {
                        const FilterOp& op = fl.ops[i];
                        combine(uint32_t(op.kind));
                        combinef(op.amount); combinef(op.dx); combinef(op.dy);
                        combinef(op.blur); combinec(op.color);
                    }
                };
                auto combine_clip_path = [&](const ClipPath& cp) {
                    combine(uint32_t(cp.kind));
                    if (cp.kind == ClipPathKind::None) return;
                    auto len = [&](const ClipLength& l) {
                        combinef(l.value); combine(l.percent ? 1 : 0);
                    };
                    for (int i = 0; i < 4; ++i) len(cp.inset[i]);
                    len(cp.cx); len(cp.cy); len(cp.rx); len(cp.ry);
                    combine(uint32_t(cp.point_count));
                    for (int i = 0; i < cp.point_count && i < kMaxClipPolygonPoints; ++i) {
                        len(cp.points[i].x); len(cp.points[i].y);
                    }
                };
                auto combine_shadows = [&](const ShadowStack& stack) {
                    combine(uint32_t(std::max(0, stack.count)));
                    const int count = std::min(stack.count, kMaxShadowLayers);
                    if (count <= 0) return;
                    for (int i = 0; i < count; ++i) {
                        const ShadowLayer& l = stack.layers[i];
                        combinef(l.dx);
                        combinef(l.dy);
                        combinef(l.blur);
                        combinef(l.spread);
                        combinec(l.color);
                        combinef(l.spread_x);
                        combinef(l.spread_y);
                        combinef(l.intensity);
                        combinef(l.opacity);
                    }
                };
                auto combine_border_gradient = [&](const BorderGradient& g) {
                    combine(g.enabled ? 1 : 0);
                    if (!g.enabled) return;
                    combinef(g.angle);
                    combine(uint32_t(std::clamp(g.stop_count, 0, 4)));
                    for (int i = 0; i < g.stop_count && i < 4; ++i) {
                        combinef(g.stops[i].position);
                        combinec(g.stops[i].color);
                    }
                };
                auto combine_glass = [&](const LiquidGlass& g) {
                    combinef(g.refraction);
                    combinef(g.magnify);
                    combinef(g.dispersion);
                    combinef(g.bend_curve);
                    combinef(g.bevel);
                    combinef(g.blur);
                    combinef(g.tint);
                    combinec(g.tint_color);
                    combinef(g.saturation);
                    combinef(g.rim);
                    combinef(g.fresnel);
                    combinef(g.light);
                    combinef(g.light_angle);
                    combine(g.cursor_light ? 1 : 0);
                    combinef(g.mirror);
                    combinef(g.shadow);
                    combinef(g.opacity);
                };
                combinec(theme.scrollbar_thumb);
                combinec(theme.scrollbar_thumb_hover);
                combinec(theme.scrollbar_track);
                combine(uint32_t(n.kind));
                combinef(n.rect.w);
                combinef(n.rect.h);
                combinec(n.style.bg);
                combine(n.style.text_gradient ? 1 : 0);
                combine_gradient(n.style.gradient);
                if (n.style.text_gradient_stops) {
                    combine(uint32_t(n.style.text_gradient_stops->count));
                    for (int i = 0; i < n.style.text_gradient_stops->count &&
                                    i < kMaxTextGradientStops; ++i) {
                        combinec(n.style.text_gradient_stops->stops[i].color);
                        combinef(n.style.text_gradient_stops->stops[i].position);
                    }
                }
                combinec(n.style.border_color);
                combinef(n.style.border_width);
                combine_border_gradient(n.style.border_gradient);
                combine_shadows(n.style.shadows);
                combinef(n.style.radius.tl);
                combinef(n.style.radius.tr);
                combinef(n.style.radius.br);
                combinef(n.style.radius.bl);
                combinef(n.style.opacity);
                combine(uint32_t(n.style.index));
                combine(n.style.clip ? 1 : 0);
                combinef(n.style.anim_offset_x);
                combinef(n.style.anim_offset_y);
                combinef(n.style.anim_scale);
                combinef(n.style.anim_scale_x);
                combinef(n.style.anim_scale_y);
                combinef(n.style.anim_translate_pct_x);
                combinef(n.style.anim_translate_pct_y);
                combinef(n.style.anim_rotate_deg);
                combinef(n.style.anim_skew_x_deg);
                combinef(n.style.anim_skew_y_deg);
                combinef(n.style.anim_translate_z);
                combinef(n.style.anim_scale_z);
                combinef(n.style.anim_rotate_x_deg);
                combinef(n.style.anim_rotate_y_deg);
                combinef(n.style.anim_perspective_px);
                combinef(n.style.perspective);
                combine(n.style.transform_matrix_valid ? 1 : 0);
                if (n.style.transform_matrix_valid) {
                    for (int i = 0; i < 16; ++i) combinef(n.style.transform_matrix.m[i]);
                }
                combine_filter(n.style.filter);
                combine_filter(n.style.backdrop_filter);
                combine_clip_path(n.style.clip_path);
                combines(n.style.font_family);
                combine(uint32_t(n.style.font_weight));
                combinef(n.style.font_weight_num);
                combinec(n.style.text_color);
                combines(n.text);
                combine(uint64_t(n.runs.size()));
                for (const TextRun& run : n.runs) {
                    combines(run.text);
                    combine(uint32_t(run.weight));
                    combinef(run.weight_num);
                    combine(run.italic ? 1 : 0);
                    combinec(run.color);
                    if (run.link) combines(run.href);
                }
                combines(n.image_path);
                if (n.image_rgba) {
                    combines(n.image_key);
                    combine(n.image_generation);
                    combine(uint32_t(n.image_rgba_width));
                    combine(uint32_t(n.image_rgba_height));
                }
                combines(n.icon_svg);
                combinec(n.icon_tint);
                combine(uint32_t(n.font));
                combinef(n.resolved_font_size);
                combinef(n.hover_mix);
                combine(n.hovered ? 1 : 0);
                if (n.has_hover_style) {
                    combinec(n.hover_style->bg);
                    combine_gradient(n.hover_style->gradient);
                    combinec(n.hover_style->border_color);
                    combinec(n.hover_style->text_color);
                    combinef(n.hover_style->opacity);
                    combine_border_gradient(n.hover_style->border_gradient);
                    combine_shadows(n.hover_style->shadows);
                }
                if (n.hover_transition && n.hover_transition->active) {
                    const Style& ts = n.hover_transition->current;
                    combinec(ts.bg);
                    combinec(ts.border_color);
                    combinec(ts.text_color);
                    combinef(ts.opacity);
                    combinef(ts.radius.tl);
                    combinef(ts.radius.tr);
                    combinef(ts.radius.br);
                    combinef(ts.radius.bl);
                    combine_shadows(ts.shadows);
                    combinef(ts.anim_offset_x);
                    combinef(ts.anim_offset_y);
                    combinef(ts.anim_scale);
                    combinef(ts.anim_scale_x);
                    combinef(ts.anim_scale_y);
                    combinef(ts.anim_translate_pct_x);
                    combinef(ts.anim_translate_pct_y);
                }
                combine(n.editable ? 1 : 0);
                combine(n.focused ? 1 : 0);
                combine(uint64_t(n.caret));
                if (const NodeImeState* ims = node_ime(n)) {
                    combines(ims->preedit_text);
                    combine(uint64_t(ims->preedit_cursor));
                    combine(ims->preedit_visible ? 1 : 0);
                    combine(ims->preedit_underline ? 1 : 0);
                    combine(ims->preedit_has_selection ? 1 : 0);
                    combine(uint64_t(ims->preedit_selection_start));
                    combine(uint64_t(ims->preedit_selection_end));
                }
                combines(n.key);
                combine(uint64_t(n.children.size()));
                combine(uint32_t(n.shape_paint.kind));
                combinef(n.shape_paint.thickness);
                combinef(n.shape_paint.angle);
                combine(uint32_t(n.shape_paint.sides));
                combinec(n.shape_paint.fill);
                combinec(n.shape_paint.stroke);
                // Freeform points are geometry: a changed outline (e.g. an
                // editor selection morphing under a scroll) must change the
                // signature, or damage/translation reuse stale pixels.
                combinef(n.shape_paint.corner_radius);
                combine(uint64_t(n.shape_paint.points.size()));
                for (const auto& pt : n.shape_paint.points) {
                    combinef(pt[0]);
                    combinef(pt[1]);
                }
                combine(n.selection_bezier ? 1 : 0);
                combinef(n.style.superellipse);
                combine(uint64_t(n.paint_rects.size()));
                for (const RectPaint& pr : n.paint_rects) {
                    combinef(pr.rect.x);
                    combinef(pr.rect.y);
                    combinef(pr.rect.w);
                    combinef(pr.rect.h);
                    combinec(pr.color);
                }
                combine(n.style.scroll.enabled ? 1 : 0);
                combine(n.scrollbar_visible ? 1 : 0);
                combine(n.scrollbar_hovered ? 1 : 0);
                combine(n.scrollbar_x_visible ? 1 : 0);
                combine(n.scrollbar_x_hovered ? 1 : 0);
                combine(n.scroll_container_hovered ? 1 : 0);
                if (n.style.scroll.enabled) {
                    const ScrollOptions& sc = n.style.scroll;
                    combinec(sc.thumb_color);
                    combinec(sc.track_color);
                    combinef(sc.width);
                    combinef(sc.hover_width);
                    combinef(sc.inset);
                    combinef(sc.radius);
                    combinef(sc.min_thumb);
                    combine(sc.reserve_space ? 1 : 0);
                    combine(uint32_t(sc.reveal));
                    auto combine_style = [&](const ScrollbarStyle& st, bool hover) {
                        combinec(st.color);
                        combine_gradient(st.gradient);
                        combinef(st.opacity);
                        combine(st.liquid_glass ? 1 : 0);
                        if (st.liquid_glass) combine_glass(st.glass);
                        if (hover) {
                            combinec(st.hover_color);
                            combine_gradient(st.hover_gradient);
                            combinef(st.hover_opacity);
                            combine(st.hover_liquid_glass ? 1 : 0);
                            if (st.hover_liquid_glass) combine_glass(st.hover_glass);
                        }
                    };
                    combine_style(sc.thumb, true);
                    combine_style(sc.track, false);
                }
                // Selection coverage is a paint input no node field carries
                // (read-only text keeps caret == 0 while selected): without
                // folding it in, damage never repaints a formed selection.
                combine(sel_kind);
                combine(sel_a);
                combine(sel_b);
                combine(dyn);
                // Position folded in last (see pos_key): the rest of the
                // hash is invariant under pure translation of this node.
                return h ^ pos_key(n.rect.x, n.rect.y, n.scroll_offset_x,
                                   n.scroll_offset);
            };

            const auto snapw_begin = std::chrono::steady_clock::now();
            const TextSelection& fsel = frame.selection();
            cur_snapshot.reserve(frame.node_count() * 2);
            auto arena_key = [&](const std::string& s) -> std::string_view {
                if (cur_arena.empty()) cur_arena.emplace_back();
                while (arena_chunk_index < cur_arena.size()) {
                    std::string& chunk = cur_arena[arena_chunk_index];
                    if (chunk.capacity() < 65536) chunk.reserve(65536);
                    if (chunk.size() + s.size() <= chunk.capacity()) {
                        const size_t off = chunk.size();
                        chunk.append(s);
                        return std::string_view{chunk.data() + off, s.size()};
                    }
                    ++arena_chunk_index;
                    if (arena_chunk_index >= cur_arena.size()) {
                        cur_arena.emplace_back();
                    }
                }
                std::string& chunk = cur_arena[arena_chunk_index];
                const size_t off = chunk.size();
                chunk.append(s);
                return std::string_view{chunk.data() + off, s.size()};
            };
            std::string& scratch = m_snapshot_scratch;
            scratch.clear();
            uint32_t dfs_counter = 0;
            auto walk = [&](auto&& self, NodeId id, float acc_dx, float acc_dy,
                            const Rect& clip, bool has_clip, Rect& out_bounds) -> uint64_t {
                    const uint32_t my_dfs = dfs_counter++;
                    const Node& n = frame.node(id);
                    // Any backdrop effect needs the whole scene: a partial
                    // frame only repaints damage and the effect would read the
                    // retained texture instead of the real backdrop.
                    if (n.style.effect.enabled() ||
                        (n.has_hover_style && n.hover_style->effect.enabled()) ||
                        (n.style.scroll.enabled &&
                         (n.style.scroll.thumb.liquid_glass ||
                          n.style.scroll.thumb.hover_liquid_glass ||
                          n.style.scroll.track.liquid_glass))) {
                        blur_scan = true;
                    }
                    const Style& snapshot_style =
                        (n.hover_transition && n.hover_transition->active)
                            ? n.hover_transition->current
                            : n.style;
                    Rect prect = n.rect;
                    const float snap_sx = snapshot_style.anim_scale * snapshot_style.anim_scale_x;
                    const float snap_sy = snapshot_style.anim_scale * snapshot_style.anim_scale_y;
                    if (snap_sx > 0.0f && snap_sy > 0.0f && (snap_sx != 1.0f || snap_sy != 1.0f)) {
                        const float cx = prect.x + prect.w * 0.5f;
                        const float cy = prect.y + prect.h * 0.5f;
                        prect.w *= snap_sx;
                        prect.h *= snap_sy;
                        prect.x = cx - prect.w * 0.5f;
                        prect.y = cy - prect.h * 0.5f;
                    }
                    const float snap_pct_dx =
                        n.rect.w * snapshot_style.anim_translate_pct_x * 0.01f;
                    const float snap_pct_dy =
                        n.rect.h * snapshot_style.anim_translate_pct_y * 0.01f;
                    prect.x += acc_dx + snapshot_style.anim_offset_x + snap_pct_dx;
                    prect.y += acc_dy + snapshot_style.anim_offset_y + snap_pct_dy;
                    // Painted bounds include shadow/beam overflow of this node
                    // and (below) its descendants, so partial damage and the
                    // skip-subtree test never clip glow halos at the layout box.
                    Rect visual = style_visual_bounds(prect, snapshot_style);
                    if (n.has_hover_style) {
                        visual = union_rect(visual,
                                            style_visual_bounds(prect, *n.hover_style));
                    }
                    Rect children_visual{};
                    bool has_children_visual = false;
                    // Mirror paint()'s child clip so the snapshot knows the
                    // effective visible region of every subtree.
                    Rect child_clip = clip;
                    bool child_has_clip = has_clip;
                    if (n.style.clip ||
                        (n.style.scroll.enabled &&
                         (n.scroll_max > 0.0f || n.scroll_max_x > 0.0f))) {
                        const float csx = snap_pixel(prect.x, scale);
                        const float csy = snap_pixel(prect.y, scale);
                        const float cex = snap_pixel(prect.x + prect.w, scale);
                        const float cey = snap_pixel(prect.y + prect.h, scale);
                        const Rect snapped_box{csx, csy, std::max(0.0f, cex - csx),
                                               std::max(0.0f, cey - csy)};
                        child_clip =
                            has_clip ? intersect_rect(clip, snapped_box) : snapped_box;
                        child_has_clip = true;
                    }
                    uint32_t sel_kind = 0, sel_a = 0, sel_b = 0;
                    if (fsel.active && !fsel.empty() &&
                        fsel.anchor_node < frame.node_count() &&
                        fsel.focus_node < frame.node_count()) {
                        const NodeId sfirst =
                            std::min(fsel.anchor_node, fsel.focus_node);
                        const NodeId slast = std::max(fsel.anchor_node, fsel.focus_node);
                        if (id == sfirst && id == slast) {
                            sel_kind = 1;
                            sel_a = fsel.start();
                            sel_b = fsel.end();
                        } else if (id == sfirst) {
                            sel_kind = 2;
                            sel_a = (fsel.anchor_node == sfirst) ? fsel.anchor : fsel.focus;
                        } else if (id == slast) {
                            sel_kind = 3;
                            sel_a = (fsel.anchor_node == slast) ? fsel.anchor : fsel.focus;
                        } else if (id > sfirst && id < slast && n.text_selectable) {
                            sel_kind = 4;
                        }
                    }
                    // Dynamic paint inputs that are not node fields: animated
                    // grain/beam time, animated GIF frame and pointer-driven
                    // glass light. Folding them into this node's hash turns
                    // those changes into precise per-node damage rects, so a
                    // partial frame repaints only the effect that moved.
                    uint64_t dyn = 0;
                    auto mix_dyn = [&dyn](uint64_t v) {
                        dyn ^= v + 0x9e3779b97f4a7c15ull + (dyn << 6) + (dyn >> 2);
                    };
                    auto fold_style_dyn = [&](const Style& st) {
                        const Effect& eff = st.effect;
                        if (!eff.enabled()) return;
                        if (eff.kind == EffectKind::BorderBeam && eff.border_beam.speed > 0.0f) {
                            mix_dyn(uint64_t(std::max(0.0, std::floor(now_seconds * 60.0))));
                        } else if (eff.kind == EffectKind::Grain && eff.grain.speed > 0.0f) {
                            mix_dyn(uint64_t(std::max(0.0, std::floor(now_seconds * 30.0))));
                        } else if (eff.kind == EffectKind::LiquidGlass && eff.glass.cursor_light) {
                            const Frame::Pointer& ptr = frame.pointer();
                            if (ptr.inside) {
                                mix_dyn(uint64_t(int64_t(std::llround(ptr.x * 2.0f))));
                                mix_dyn(uint64_t(int64_t(std::llround(ptr.y * 2.0f))));
                            }
                        }
                    };
                    fold_style_dyn(n.style);
                    if (n.has_hover_style) fold_style_dyn(*n.hover_style);
                    if (n.image_rgba) {
                        mix_dyn(n.image_generation * 0x2545F4914F6CDD1Dull +
                                uint64_t(uint32_t(n.image_rgba_width)) * 1099511628211ull +
                                uint64_t(uint32_t(n.image_rgba_height)));
                    }
                    if (n.custom_paint) {
                        n.custom_paint->prepare(now_seconds);
                        mix_dyn(n.custom_paint->content_signature(now_seconds));
                        if (n.custom_paint->uses_pointer()) {
                            const Frame::Pointer& cp = frame.pointer();
                            mix_dyn(cp.inside ? 0x51ull : 0x50ull);
                            mix_dyn(uint64_t(int64_t(std::llround(cp.x * 2.0f))));
                            mix_dyn(uint64_t(int64_t(std::llround(cp.y * 2.0f))));
                        }
                    }
                    if (!n.image_path.empty()) {
                        if (const ImageCache::Entry* img = m_image_cache.ensure(n.image_path);
                            img && img->animated()) {
                            if (const ImageCache::Frame* imgf =
                                    m_image_cache.frame(*img, now_seconds)) {
                                mix_dyn(uint64_t(imgf - img->frames.data()) + 0x51ed27ull);
                            }
                        }
                    }
                    const uint64_t self_hash =
                        node_hash(n, sel_kind, sel_a, sel_b, dyn);
                    scene_hash_mix(self_hash);
                    uint64_t sub_hash = self_hash;
                    const size_t base = scratch.size();
                    for (size_t i = 0; i < n.children.size(); ++i) {
                        const Node& ch = frame.node(n.children[i]);
                        scratch.push_back('/');
                        if (ch.key.empty()) {
                            scratch.append(std::to_string(i));
                        } else {
                            scratch.push_back('#');
                            scratch.append(ch.key);
                        }
                        Rect child_bounds;
                        const uint64_t child_sub = self(self, n.children[i],
                             acc_dx + snapshot_style.anim_offset_x + snap_pct_dx,
                             acc_dy + snapshot_style.anim_offset_y + snap_pct_dy,
                             child_clip, child_has_clip, child_bounds);
                        if (!has_children_visual) {
                            children_visual = child_bounds;
                            has_children_visual = true;
                        } else {
                            children_visual = union_rect(children_visual, child_bounds);
                        }
                        sub_hash ^= child_sub + 0x9e3779b97f4a7c15ull +
                                    (sub_hash << 6) + (sub_hash >> 2);
                        scratch.resize(base);
                    }
                    if (has_children_visual) {
                        // Descendants are clipped to this node's clip/scroll
                        // viewport; their unclipped overflow is not painted
                        // and must not bloat damage rects on scroll containers.
                        if (child_has_clip)
                            children_visual = intersect_rect(children_visual, child_clip);
                        visual = union_rect(visual, children_visual);
                    }
                    if (has_clip) visual = intersect_rect(visual, clip);
                    out_bounds = visual;
                    cur_snapshot.emplace(
                        arena_key(scratch),
                        PrevEntry{prect, visual, self_hash, 0, sub_hash, id, my_dfs,
                                  n.rect.x, n.rect.y, n.scroll_offset_x,
                                  n.scroll_offset, child_clip, child_has_clip});
                    return sub_hash;
                };
            Rect root_bounds;
            walk(walk, frame.root(), 0.0f, 0.0f, Rect{}, false, root_bounds);
            m_current_entries_dfs.clear();
            m_current_entries_dfs.reserve(cur_snapshot.size());
            m_current_entry_by_node.assign(frame.node_count(), nullptr);
            uint32_t max_dfs = 0;
            for (const auto& piece : cur_snapshot) {
                m_current_entries_dfs.push_back(&piece.second);
                max_dfs = std::max(max_dfs, piece.second.dfs_index);
            }
            std::sort(m_current_entries_dfs.begin(), m_current_entries_dfs.end(),
                      [](const PrevEntry* a, const PrevEntry* b) {
                          return a->dfs_index < b->dfs_index;
                      });
            for (const PrevEntry* e : m_current_entries_dfs) {
                if (e->node_id < m_current_entry_by_node.size())
                    m_current_entry_by_node[e->node_id] = e;
            }
            m_snapshot_active = true;
            bench::counters().snapshot_walk_ms +=
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - snapw_begin)
                    .count();
        }

        m_partial = false;
        m_translate_active = false;
        m_damage.clear();
        if (++m_skip_valid_gen == 0) {
            std::fill(m_skip_gen.begin(), m_skip_gen.end(), 0);
            m_skip_valid_gen = 1;
        }
        if (m_skip_gen.size() < frame.node_count()) {
            m_skip_gen.resize(frame.node_count(), 0);
            m_skip_bounds.resize(frame.node_count());
        }
        m_damage_full = false;
        m_damage_cleared = false;
        m_damage_union = Rect{};
        if (partial_enabled && theme.bg.a == 255 && phys_w > 0 && phys_h > 0) {
            if (!m_retained || m_retained_w != phys_w || m_retained_h != phys_h) {
                wgpu::TextureDescriptor desc{};
                desc.label = "bamboo retained frame";
                desc.usage = wgpu::TextureUsage::RenderAttachment |
                             wgpu::TextureUsage::TextureBinding |
                             wgpu::TextureUsage::CopyDst | wgpu::TextureUsage::CopySrc;
                desc.dimension = wgpu::TextureDimension::e2D;
                desc.size = {phys_w, phys_h, 1};
                desc.format = m_format;
                desc.mipLevelCount = 1;
                desc.sampleCount = 1;
                m_retained = m_device.CreateTexture(&desc);
                if (std::getenv("BAMBOO_DAMAGE_DEBUG")) {
                    std::fprintf(stderr, "[dmg] recreate retained %ux%u null=%d\n",
                                 phys_w, phys_h, m_retained ? 0 : 1);
                }
                m_retained_view = m_retained.CreateView();
                m_retained_w = phys_w;
                m_retained_h = phys_h;
                m_retained_valid = false;
            }
            const Rect full_rect{0.0f, 0.0f, frame.viewport().w, frame.viewport().h};
            if (explicit_hint) {
                // Explicit damage from retained updates: skip the snapshot walk
                // entirely. Still honour the same global-context and coverage
                // heuristics, plus a conservative full redraw for effect frames
                // (handled above by falling back to the snapshot path).
                bool requested_full = hint->full;
                bool full = requested_full || !m_retained_valid ||
                            global_hash != m_retained_global_hash;
                std::vector<Rect> changed;
                if (!full) {
                    for (Rect r : hint->rects) {
                        r.x -= 1.0f;
                        r.y -= 1.0f;
                        r.w += 2.0f;
                        r.h += 2.0f;
                        const float x1 = std::max(0.0f, r.x);
                        const float y1 = std::max(0.0f, r.y);
                        const float x2 = std::min(full_rect.w, r.x + r.w);
                        const float y2 = std::min(full_rect.h, r.y + r.h);
                        if (x2 > x1 && y2 > y1)
                            changed.push_back(Rect{x1, y1, x2 - x1, y2 - y1});
                    }
                    bool again = true;
                    while (again) {
                        again = false;
                        for (size_t i = 0; i < changed.size() && !again; ++i) {
                            for (size_t j = i + 1; j < changed.size(); ++j) {
                                const Rect& a = changed[i];
                                const Rect& b = changed[j];
                                if (a.x - 4.0f < b.x + b.w && b.x - 4.0f < a.x + a.w &&
                                    a.y - 4.0f < b.y + b.h && b.y - 4.0f < a.y + a.h) {
                                    changed[i] = union_rect(a, b);
                                    changed.erase(changed.begin() + long(j));
                                    again = true;
                                    break;
                                }
                            }
                        }
                    }
                    cluster_damage_rects(changed, full_rect, 40);
                    float area = 0.0f;
                    for (const Rect& r : changed) area += r.w * r.h;
                    const float total_area = std::max(1.0f, full_rect.w * full_rect.h);
                    if (area > 0.85f * total_area || changed.empty()) {
                        full = true;
                        requested_full = true;
                    }
                }
                if (requested_full) {
                    // Full-frame update: rendering straight to the target is
                    // cheaper than rendering into the retained texture and
                    // copying the whole frame afterwards. The retained texture
                    // is seeded lazily by the next partial frame.
                    m_partial = false;
                    m_damage.assign(1, full_rect);
                    m_damage_full = true;
                    m_damage_union = full_rect;
                } else if (full) {
                    m_damage.assign(1, full_rect);
                    m_damage_full = true;
                    m_damage_union = full_rect;
                    m_partial = true;
                } else {
                    m_damage = std::move(changed);
                    Rect u = m_damage.front();
                    for (const Rect& r : m_damage) u = union_rect(u, r);
                    m_damage_union = u;
                    m_partial = true;
                }
                if (std::getenv("BAMBOO_DAMAGE_DEBUG")) {
                    float area = 0.0f;
                    for (const Rect& r : m_damage) area += r.w * r.h;
                    std::fprintf(stderr,
                                 "[dmg] explicit partial=%d full=%d rects=%zu area=%.3fm\n",
                                 1, m_damage_full ? 1 : 0, m_damage.size(),
                                 double(area) / 1.0e6);
                }
            } else {
            if (!m_retained_valid) full_reason |= 1;
            if (global_hash != m_prev_global_hash) full_reason |= 2;
            if (m_prev_snapshot.empty()) full_reason |= 4;
            bool full = full_reason != 0;
            std::vector<Rect> changed;
            if (!full) {
                std::vector<std::string_view> changed_paths;
                const uint32_t gen = ++m_snapshot_gen;
                auto pi_of = [](const PrevEntry& e) {
                    return e.hash ^ pos_key(e.raw_x, e.raw_y, e.scroll_x, e.scroll_y);
                };
                // Scroll-translation candidate: a scroll container whose
                // paint is unchanged except scroll offset/position bits.
                const PrevEntry* cand = nullptr;
                const PrevEntry* cand_prev = nullptr;
                std::string_view cand_path;
                bool cand_multi = false;
                for (auto& [path, entry] : cur_snapshot) {
                    const auto it = m_prev_snapshot.find(path);
                    if (it == m_prev_snapshot.end()) {
                        changed_paths.push_back(path);
                    } else {
                        it->second.stamp = gen;
                        entry.prev_match = &it->second;
                        if (!cand_multi && pi_of(entry) == pi_of(it->second) &&
                            (entry.scroll_x != it->second.scroll_x ||
                             entry.scroll_y != it->second.scroll_y) &&
                            entry.rect.x == it->second.rect.x &&
                            entry.rect.y == it->second.rect.y &&
                            entry.rect.w == it->second.rect.w &&
                            entry.rect.h == it->second.rect.h &&
                            frame.node(entry.node_id).style.scroll.enabled) {
                            if (cand) {
                                cand_multi = true;
                            } else {
                                cand = &entry;
                                cand_prev = &it->second;
                                cand_path = path;
                            }
                        }
                        if (it->second.hash != entry.hash) {
                            changed_paths.push_back(path);
                        } else if (it->second.sub_hash == entry.sub_hash) {
                            if (entry.node_id < m_skip_gen.size()) {
                                m_skip_bounds[entry.node_id] = entry.sub_rect;
                                m_skip_gen[entry.node_id] = m_skip_valid_gen;
                            }
                        }
                    }
                }
                for (const auto& [path, entry] : m_prev_snapshot) {
                    if (entry.stamp != gen) changed_paths.push_back(path);
                }
                // Scroll-translated retained reuse: every change lives
                // under one scroll container whose content shifted by the
                // same integer device-pixel delta. Copy the retained
                // region shifted (via the scene texture) and repaint only
                // the exposed strips + scrollbar tracks. Any doubt aborts
                // to the regular damage path below.
                std::vector<Rect> translation_damage;
                // Changes outside the scrolling container (minimap rows,
                // scrollbar neighbors, overlays) do not invalidate the
                // translated copy; they become their own damage rects.
                std::vector<Rect> outside_damage;
                bool outside_merged = false;
                Rect outside_bounds{};
                auto add_outside_damage = [&](Rect r) {
                    if (r.w <= 0.0f || r.h <= 0.0f) return;
                    if (!outside_merged) {
                        if (outside_damage.size() < 8) {
                            outside_damage.push_back(r);
                        } else {
                            outside_merged = true;
                            outside_bounds = outside_damage.empty() ? r : outside_damage.front();
                            for (const Rect& prior : outside_damage) {
                                const float x1 = std::min(outside_bounds.x, prior.x);
                                const float y1 = std::min(outside_bounds.y, prior.y);
                                const float x2 = std::max(outside_bounds.x + outside_bounds.w,
                                                          prior.x + prior.w);
                                const float y2 = std::max(outside_bounds.y + outside_bounds.h,
                                                          prior.y + prior.h);
                                outside_bounds = Rect{x1, y1, x2 - x1, y2 - y1};
                            }
                            outside_damage.clear();
                            const float x1 = std::min(outside_bounds.x, r.x);
                            const float y1 = std::min(outside_bounds.y, r.y);
                            const float x2 = std::max(outside_bounds.x + outside_bounds.w,
                                                      r.x + r.w);
                            const float y2 = std::max(outside_bounds.y + outside_bounds.h,
                                                      r.y + r.h);
                            outside_bounds = Rect{x1, y1, x2 - x1, y2 - y1};
                        }
                    } else {
                        const float x1 = std::min(outside_bounds.x, r.x);
                        const float y1 = std::min(outside_bounds.y, r.y);
                        const float x2 = std::max(outside_bounds.x + outside_bounds.w,
                                                  r.x + r.w);
                        const float y2 = std::max(outside_bounds.y + outside_bounds.h,
                                                  r.y + r.h);
                        outside_bounds = Rect{x1, y1, x2 - x1, y2 - y1};
                    }
                };
                bool use_translation = false;
                bool translation_effects_clear = true;
                // Overlay/ancestor effects do not disable the scroll translation
                // fast path: only their painted output (and the ghost copy the
                // shifted retained texture leaves) needs its own damage rect.
                std::vector<Rect> effect_overlay_damage;
                if (frame_effects && cand && !cand_multi) {
                    const Rect region =
                        cand->has_child_clip ? cand->child_clip : cand->rect;
                    const Rect view_rect{0.0f, 0.0f, frame.viewport().w,
                                         frame.viewport().h};
                    const float ec_dx = cand_prev->scroll_x - cand->scroll_x;
                    const float ec_dy = cand_prev->scroll_y - cand->scroll_y;
                    for (NodeId nid = 0; nid < frame.node_count(); ++nid) {
                        const Node& nn = frame.node(nid);
                        float cap = 0.0f, out = 0.0f;
                        style_effect_pads(nn.style, nn.rect.h, cap, out);
                        if (nn.has_hover_style)
                            style_effect_pads(*nn.hover_style, nn.rect.h, cap, out);
                        if (nn.style.scroll.enabled &&
                            (nn.style.scroll.thumb.liquid_glass ||
                             nn.style.scroll.thumb.hover_liquid_glass ||
                             nn.style.scroll.track.liquid_glass)) {
                            cap = std::max(cap, 1.0f);
                        }
                        if (cap <= 0.0f && out <= 0.0f) continue;
                        const Rect r = nn.rect;
                        const bool overlaps =
                            r.x - cap < region.x + region.w &&
                            r.x + r.w + cap > region.x &&
                            r.y - cap < region.y + region.h &&
                            r.y + r.h + cap > region.y;
                        if (!overlaps) continue;
                        // Effects inside the scrolling content translate with
                        // the shifted copy exactly like any other painted node.
                        bool inside_scroll = false;
                        for (NodeId at = nn.parent; at != kInvalidNode &&
                                                    at < frame.node_count();
                             at = frame.node(at).parent) {
                            if (at == cand->node_id) { inside_scroll = true; break; }
                        }
                        if (inside_scroll) continue;
                        const float pad = std::max(0.0f, out);
                        const Rect raw{r.x - pad, r.y - pad, r.w + pad * 2.0f,
                                       r.h + pad * 2.0f};
                        const Rect out_r = intersect_rect(raw, view_rect);
                        if (out_r.w > 0.0f && out_r.h > 0.0f)
                            effect_overlay_damage.push_back(out_r);
                        const Rect ghost = intersect_rect(
                            Rect{raw.x + ec_dx, raw.y + ec_dy, raw.w, raw.h}, region);
                        if (ghost.w > 0.0f && ghost.h > 0.0f)
                            effect_overlay_damage.push_back(ghost);
                    }
                }
                if (translation_effects_clear && cand && !cand_multi &&
                    !changed_paths.empty() && scale > 0.0f &&
                    std::floor(scale) == scale) {
                    auto path_under = [](std::string_view pth, std::string_view anc) {
                        if (pth == anc) return true;
                        if (anc.empty()) return pth.size() > 1 && pth.front() == '/';
                        return pth.size() > anc.size() + 1 && pth[anc.size()] == '/' &&
                               pth.compare(0, anc.size(), anc) == 0;
                    };
                    auto inflate1 = [](Rect r) {
                        r.x -= 1.0f;
                        r.y -= 1.0f;
                        r.w += 2.0f;
                        r.h += 2.0f;
                        return r;
                    };
                    auto overlaps = [](const Rect& a, const Rect& b) {
                        return a.w > 0.0f && a.h > 0.0f && b.w > 0.0f && b.h > 0.0f &&
                               a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h &&
                               b.y < a.y + a.h;
                    };
                    const float cdx = cand_prev->scroll_x - cand->scroll_x;
                    const float cdy = cand_prev->scroll_y - cand->scroll_y;
                    const double sdx = double(cdx) * scale;
                    const double sdy = double(cdy) * scale;
                    const long long pdx = std::llround(sdx);
                    const long long pdy = std::llround(sdy);
                    bool ok = (cdx != 0.0f || cdy != 0.0f) &&
                              std::abs(sdx - double(pdx)) < 1e-3 &&
                              std::abs(sdy - double(pdy)) < 1e-3;
                    // Effect nodes paint their processed result into the frame;
                    // a shifted copy would re-apply the effect over already
                    // processed pixels when the node intersects an exposed strip.
                    // Fall back to the normal damage path while effects exist.
                    if (frame_effects) ok = false;
                    const Rect region =
                        cand->has_child_clip ? cand->child_clip : cand->rect;
                    // The scroll container's own offset delta is the exact
                    // uniform shift applied by set_scroll_offset(); nodes that
                    // did not move with it (fixed scrollbars, overlays) are
                    // added as local damage instead of aborting translation.
                    const float udx = cdx;
                    const float udy = cdy;
                    // Later painters overlapping the region are not copied
                    // blindly: their intersection is added to the damage
                    // repainted after the shifted copy lands.
                    std::vector<Rect> later_overlap = effect_overlay_damage;
                    // Entries painting before the container are covered by
                    // its background; only later painters (or any overlap
                    // under a translucent background) would be smeared.
                    const Node& cand_node = frame.node(cand->node_id);
                    const Style& cand_style = cand_node.style;
                    const bool cand_bg_opaque =
                        (cand_style.bg.a == 255 ||
                         (cand_style.gradient.enabled &&
                          cand_style.gradient.from.a == 255 &&
                          cand_style.gradient.to.a == 255)) &&
                        (!cand_node.has_hover_style || cand_node.hover_mix == 0.0f ||
                         cand_node.hover_style->bg.a == 255);
                    if (ok) {
                        for (const auto& [path, entry] : cur_snapshot) {
                            const bool under_c =
                                path != cand_path && path_under(path, cand_path);
                            if (!under_c) {
                                if (entry.node_id != cand->node_id &&
                                    overlaps(entry.sub_rect, region)) {
                                    if (entry.dfs_index > cand->dfs_index) {
                                        later_overlap.push_back(
                                            intersect_rect(entry.sub_rect, region));
                                        // The retained scene was copied by the
                                        // scroll delta. An overlay that stays
                                        // in window space (context menu, toast)
                                        // also left a copy of its old pixels at
                                        // rect + delta; clear that ghost too or
                                        // it survives until the gesture ends.
                                        const Rect ghost{
                                            entry.sub_rect.x + cdx,
                                            entry.sub_rect.y + cdy,
                                            entry.sub_rect.w, entry.sub_rect.h};
                                        later_overlap.push_back(
                                            intersect_rect(inflate1(ghost), region));
                                    } else if (!cand_bg_opaque) {
                                        ok = false;
                                        break;
                                    }
                                }
                                continue;
                            }
                            const PrevEntry* pit = entry.prev_match;
                            if (!pit) {
                                ok = false;
                                break;
                            }
                            const float dx = entry.rect.x - pit->rect.x;
                            const float dy = entry.rect.y - pit->rect.y;
                            const bool changed = pi_of(entry) != pi_of(*pit) ||
                                                 std::abs(dx - cdx) > 1e-4f ||
                                                 std::abs(dy - cdy) > 1e-4f;
                            if (changed) {
                                // Content changed under the uniform shift
                                // (hover, caret, a loop or a fixed overlay):
                                // repaint this descendant's new and
                                // shifted-old rects after the copy instead of
                                // aborting the whole translation.
                                later_overlap.push_back(
                                    intersect_rect(inflate1(entry.sub_rect), region));
                                const Rect prev_shifted{pit->sub_rect.x + cdx,
                                                        pit->sub_rect.y + cdy,
                                                        pit->sub_rect.w,
                                                        pit->sub_rect.h};
                                later_overlap.push_back(
                                    intersect_rect(inflate1(prev_shifted), region));
                            }
                        }
                    }
                    if (ok) {
                        for (const auto& [path, entry] : m_prev_snapshot) {
                            if (path != cand_path && path_under(path, cand_path) &&
                                !cur_snapshot.count(path)) {
                                ok = false;
                                break;
                            }
                        }
                    }
                    if (ok) {
                        for (const std::string_view cp : changed_paths) {
                            if (path_under(cp, cand_path)) continue;
                            const auto cit = cur_snapshot.find(cp);
                            if (cit == cur_snapshot.end()) {
                                ok = false;
                                break;
                            }
                            const PrevEntry& ce = cit->second;
                            add_outside_damage(inflate1(ce.sub_rect));
                            if (ce.prev_match) {
                                add_outside_damage(inflate1(ce.prev_match->sub_rect));
                            }
                        }
                    }
                    if (ok) {
                        const Style& cs = frame.node(cand->node_id).style;
                        // Rounded corners and border/shadow/gradient are the
                        // scroll container's own paint and stay fixed in
                        // window space, so a pixel-shifted copy of the region
                        // would displace them. Flat opaque boxes are the fast
                        // path; corners are small damage rects; richer chrome
                        // falls back to the normal damage path.
                        if (cs.border_width > 0.0f || cs.shadows.count > 0 ||
                            cs.gradient.enabled || cs.border_gradient.enabled) {
                            ok = false;
                        }
                    }
                    if (ok) {
                        const Rect shifted{region.x + udx, region.y + udy, region.w,
                                           region.h};
                        const Rect valid = intersect_rect(region, shifted);
                        if (valid.w <= 0.0f || valid.h <= 0.0f) {
                            ok = false;
                        } else {
                            auto push_r = [&](Rect r) {
                                if (r.w > 0.0f && r.h > 0.0f)
                                    translation_damage.push_back(r);
                            };
                            if (valid.x > region.x)
                                push_r({region.x, region.y, valid.x - region.x, region.h});
                            if (valid.x + valid.w < region.x + region.w)
                                push_r({valid.x + valid.w, region.y,
                                        region.x + region.w - (valid.x + valid.w),
                                        region.h});
                            if (valid.y > region.y)
                                push_r({valid.x, region.y, valid.w,
                                        valid.y - region.y});
                            if (valid.y + valid.h < region.y + region.h)
                                push_r({valid.x, valid.y + valid.h, valid.w,
                                        region.y + region.h - (valid.y + valid.h)});
                            const Node& cn = frame.node(cand->node_id);
                            const float corner_r = std::max(
                                std::max(cn.style.radius.tl, cn.style.radius.tr),
                                std::max(cn.style.radius.br, cn.style.radius.bl));
                            if (corner_r > 0.25f) {
                                // Edge strips cover both the fixed corners and
                                // any corner pixels the shifted copy dragged
                                // into the content (ghost corners). Two rects
                                // keep the damage/draw-pass count low.
                                const float cw = std::min(corner_r, region.w * 0.5f);
                                const float ch = std::min(corner_r, region.h * 0.5f);
                                if (std::fabs(udy) > 1e-4f) {
                                    push_r({region.x, region.y, cw, region.h});
                                    push_r({region.x + region.w - cw, region.y, cw,
                                            region.h});
                                }
                                if (std::fabs(udx) > 1e-4f) {
                                    push_r({region.x, region.y, region.w, ch});
                                    push_r({region.x, region.y + region.h - ch,
                                            region.w, ch});
                                }
                            }
                            if (cn.scrollbar_track.w > 0.0f &&
                                cn.scrollbar_track.h > 0.0f) {
                                translation_damage.push_back(cn.scrollbar_track);
                                // Scrollbars stay fixed in window space; the
                                // shifted copy drags their old pixels along
                                // with the content. Clear the shifted ghost
                                // as well as the real track or vertical
                                // scrolling smears the horizontal bar (and
                                // horizontal scrolling smears the vertical).
                                if (std::fabs(udx) > 1e-4f || std::fabs(udy) > 1e-4f) {
                                    Rect ghost{cn.scrollbar_track.x + udx,
                                               cn.scrollbar_track.y + udy,
                                               cn.scrollbar_track.w,
                                               cn.scrollbar_track.h};
                                    ghost = intersect_rect(inflate1(ghost), region);
                                    if (ghost.w > 0.0f && ghost.h > 0.0f)
                                        translation_damage.push_back(ghost);
                                }
                            }
                            if (cn.scrollbar_x_track.w > 0.0f &&
                                cn.scrollbar_x_track.h > 0.0f) {
                                translation_damage.push_back(cn.scrollbar_x_track);
                                if (std::fabs(udx) > 1e-4f || std::fabs(udy) > 1e-4f) {
                                    Rect ghost{cn.scrollbar_x_track.x + udx,
                                               cn.scrollbar_x_track.y + udy,
                                               cn.scrollbar_x_track.w,
                                               cn.scrollbar_x_track.h};
                                    ghost = intersect_rect(inflate1(ghost), region);
                                    if (ghost.w > 0.0f && ghost.h > 0.0f)
                                        translation_damage.push_back(ghost);
                                }
                            }
                            for (const Rect& r : later_overlap)
                                if (r.w > 0.0f && r.h > 0.0f)
                                    translation_damage.push_back(r);
                            if (outside_merged) {
                                push_r(outside_bounds);
                            } else {
                                for (const Rect& r : outside_damage) push_r(r);
                            }
                            float area = 0.0f;
                            for (const Rect& r : translation_damage) area += r.w * r.h;
                            const float total_area =
                                std::max(1.0f, frame.viewport().w * frame.viewport().h);
                            if (area > 0.85f * total_area) ok = false;
                        }
                    }
                    if (ok && ensure_scene(phys_w, phys_h)) {
                        const Rect shifted{region.x + udx, region.y + udy, region.w,
                                           region.h};
                        const Rect valid = intersect_rect(region, shifted);
                        const int64_t vx0 = int64_t(std::floor(valid.x * scale));
                        const int64_t vy0 = int64_t(std::floor(valid.y * scale));
                        const int64_t vx1 =
                            int64_t(std::ceil((valid.x + valid.w) * scale));
                        const int64_t vy1 =
                            int64_t(std::ceil((valid.y + valid.h) * scale));
                        const int64_t sx0 = vx0 - pdx, sy0 = vy0 - pdy;
                        const int64_t sx1 = vx1 - pdx, sy1 = vy1 - pdy;
                        if (vx0 >= 0 && vy0 >= 0 && vx1 <= int64_t(phys_w) &&
                            vy1 <= int64_t(phys_h) && sx0 >= 0 && sy0 >= 0 &&
                            sx1 <= int64_t(phys_w) && sy1 <= int64_t(phys_h) &&
                            vx1 > vx0 && vy1 > vy0) {
                            m_translate_active = true;
                            m_translate_src_x = uint32_t(sx0);
                            m_translate_src_y = uint32_t(sy0);
                            m_translate_dst_x = uint32_t(vx0);
                            m_translate_dst_y = uint32_t(vy0);
                            m_translate_w = uint32_t(vx1 - vx0);
                            m_translate_h = uint32_t(vy1 - vy0);
                            use_translation = true;
                            changed = translation_damage;
                            if (std::getenv("BAMBOO_DAMAGE_DEBUG")) {
                                std::fprintf(stderr,
                                             "[dmg] translate d=(%lld,%lld) valid=%lldx%lld exposed=%zu\n",
                                             pdx, pdy,
                                             static_cast<long long>(vx1 - vx0),
                                             static_cast<long long>(vy1 - vy0),
                                             translation_damage.size());
                            }
                        }
                    }
                }
                if (!use_translation) {
                    auto inflated = [&](Rect r) {
                        r.x -= 1.0f;
                        r.y -= 1.0f;
                        r.w += 2.0f;
                        r.h += 2.0f;
                        const float x1 = std::max(0.0f, r.x);
                        const float y1 = std::max(0.0f, r.y);
                        const float x2 = std::min(frame.viewport().w, r.x + r.w);
                        const float y2 = std::min(frame.viewport().h, r.y + r.h);
                        return Rect{x1, y1, std::max(0.0f, x2 - x1), std::max(0.0f, y2 - y1)};
                    };
                    auto unite = [](const Rect& a2, const Rect& b2) {
                        const float x1 = std::min(a2.x, b2.x);
                        const float y1 = std::min(a2.y, b2.y);
                        const float x2 = std::max(a2.x + a2.w, b2.x + b2.w);
                        const float y2 = std::max(a2.y + a2.h, b2.y + b2.h);
                        return Rect{x1, y1, x2 - x1, y2 - y1};
                    };
                    // Single pass over both snapshots: an entry is damaged
                    // when it or any ancestor is a changed path. Walking
                    // ancestor prefixes against a hash set is O(depth) per
                    // entry instead of rescanning both maps per change.
                    // Few changes: linear prefix scan beats hashing ancestor
                    // substrings into a set. Many changes: hash-set walk.
                    const bool small_changed = changed_paths.size() <= 32;
                    std::unordered_set<std::string_view> changed_set;
                    if (!small_changed)
                        changed_set.insert(changed_paths.begin(), changed_paths.end());
                    auto under_str = [](std::string_view pth, std::string_view anc) {
                        if (pth == anc) return true;
                        if (anc.empty()) return pth.size() > 1 && pth.front() == '/';
                        return pth.size() > anc.size() + 1 && pth[anc.size()] == '/' &&
                               pth.compare(0, anc.size(), anc) == 0;
                    };
                    auto damaged = [&](std::string_view pth) {
                        if (small_changed) {
                            for (const std::string_view cp : changed_paths)
                                if (under_str(pth, cp)) return true;
                            return false;
                        }
                        if (changed_set.count(pth)) return true;
                        size_t end = pth.size();
                        while (end > 0) {
                            size_t pos = end;
                            while (pos > 0 && pth[pos - 1] != '/') --pos;
                            if (pos == 0) break;
                            // Ancestor prefix pth[0, pos-1); root is "".
                            if (changed_set.count(pth.substr(0, pos - 1))) return true;
                            end = pos - 1;
                        }
                        return false;
                    };
                    std::vector<std::pair<Rect, uint32_t>> changed_sources;
                    changed_sources.reserve(64);
                    for (const auto& [pth, entry] : cur_snapshot) {
                        if (damaged(pth) && entry.sub_rect.w > 0.0f &&
                            entry.sub_rect.h > 0.0f) {
                            Rect r = inflated(entry.sub_rect);
                            changed.push_back(r);
                            changed_sources.emplace_back(r, entry.dfs_index);
                        }
                    }
                    for (const auto& [pth, entry] : m_prev_snapshot) {
                        if (damaged(pth) && entry.sub_rect.w > 0.0f &&
                            entry.sub_rect.h > 0.0f) {
                            Rect r = inflated(entry.sub_rect);
                            changed.push_back(r);
                            changed_sources.emplace_back(r, entry.dfs_index);
                        }
                    }
                    // Effects read a padded backdrop region and paint their own
                    // node (plus glass shadow) over it. If any changed rect
                    // intersects an effect's capture region, the whole effect
                    // output rect must be repainted (it is the only way to
                    // refresh the filtered backdrop without rebuilding the
                    // entire frame). Propagate until stable for nested effects.
                    if (frame_effects && !changed.empty()) {
                        auto rects_intersect = [](const Rect& a2, const Rect& b2) {
                            return a2.w > 0.0f && a2.h > 0.0f && b2.w > 0.0f &&
                                   b2.h > 0.0f && a2.x < b2.x + b2.w && a2.x + a2.w > b2.x &&
                                   a2.y < b2.y + b2.h && a2.y + a2.h > b2.y;
                        };
                        auto expand = [](Rect r, float pad) {
                            return Rect{r.x - pad, r.y - pad, r.w + pad * 2.0f,
                                        r.h + pad * 2.0f};
                        };
                        const Rect view_rect{0.0f, 0.0f, frame.viewport().w,
                                             frame.viewport().h};
                        for (int pass = 0; pass < 4; ++pass) {
                            bool added = false;
                            for (const auto& [pth, entry] : cur_snapshot) {
                                const Node& n = frame.node(entry.node_id);
                                float capture_pad = 0.0f;
                                float output_pad = 0.0f;
                                bool has_effect = false;
                                auto consider = [&](const Style& st) {
                                    if (!st.effect.enabled()) return;
                                    has_effect = true;
                                    style_effect_pads(st, entry.rect.h, capture_pad,
                                                      output_pad);
                                };
                                consider(n.style);
                                if (n.has_hover_style) consider(*n.hover_style);
                                if (!has_effect) continue;
                                const Rect node_rect = entry.rect;
                                const Rect capture =
                                    intersect_rect(expand(node_rect, capture_pad), view_rect);
                                if (capture.w <= 0.0f || capture.h <= 0.0f) continue;
                                // Only pixels painted BEFORE this effect (lower paint
                                // order) can change its backdrop. A later sibling
                                // animating elsewhere must not invalidate it.
                                bool touched = false;
                                for (const auto& [src_rect, src_dfs] : changed_sources) {
                                    if (src_dfs < entry.dfs_index &&
                                        rects_intersect(src_rect, capture)) {
                                        touched = true;
                                        break;
                                    }
                                }
                                if (!touched) continue;
                                Rect output =
                                    intersect_rect(expand(node_rect, output_pad), view_rect);
                                if (output.w <= 0.0f || output.h <= 0.0f) continue;
                                bool covered = false;
                                for (const Rect& d : changed) {
                                    if (d.x <= output.x && d.y <= output.y &&
                                        d.x + d.w >= output.x + output.w &&
                                        d.y + d.h >= output.y + output.h) {
                                        covered = true;
                                        break;
                                    }
                                }
                                if (!covered) {
                                    changed.push_back(output);
                                    changed_sources.emplace_back(output, entry.dfs_index);
                                    added = true;
                                }
                            }
                            if (!added) break;
                        }
                    }
                    // Pairwise merging restarts its scan per union (quadratic
                    // with vector erases in between); past a few dozen rects
                    // the union below is cheaper and just as correct: damage
                    // rects may over-cover an area, never under-cover it.
                    if (changed.size() <= 64) {
                        bool again = true;
                        while (again) {
                            again = false;
                            for (size_t i = 0; i < changed.size() && !again; ++i) {
                                for (size_t j = i + 1; j < changed.size(); ++j) {
                                    const Rect& a2 = changed[i];
                                    const Rect& b2 = changed[j];
                                    if (a2.x < b2.x + b2.w && b2.x < a2.x + a2.w &&
                                        a2.y < b2.y + b2.h && b2.y < a2.y + a2.h) {
                                        changed[i] = unite(a2, b2);
                                        changed.erase(changed.begin() + long(j));
                                        again = true;
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    cluster_damage_rects(changed, full_rect, 40);
                    float area = 0.0f;
                    for (const Rect& r : changed) area += r.w * r.h;
                    const float total_area =
                        std::max(1.0f, frame.viewport().w * frame.viewport().h);
                    if (area > 0.85f * total_area) {
                        full = true;
                        full_reason |= 16;
                    }
                }
            }
            if (full) {
                m_damage.assign(1, full_rect);
                m_damage_full = true;
                m_damage_union = full_rect;
            } else {
                std::vector<Rect> filtered;
                for (const Rect& r : changed) {
                    const Rect c = intersect_rect(r, full_rect);
                    if (c.w > 0.0f && c.h > 0.0f) filtered.push_back(c);
                }
                changed = filtered;
                m_damage = changed;
                m_damage_union = full_rect;
                if (!changed.empty()) {
                    Rect u = changed.front();
                    for (const Rect& r : changed) {
                        const float x1 = std::min(u.x, r.x);
                        const float y1 = std::min(u.y, r.y);
                        const float x2 = std::max(u.x + u.w, r.x + r.w);
                        const float y2 = std::max(u.y + u.h, r.y + r.h);
                        u = Rect{x1, y1, x2 - x1, y2 - y1};
                    }
                    m_damage_union = u;
                }
            }
            m_partial = true;
            }
        }
        if (std::getenv("BAMBOO_DAMAGE_DEBUG")) {
            static uint64_t dbg_frame = 0;
            float area = 0.0f;
            for (const Rect& r : m_damage) area += r.w * r.h;
            std::fprintf(stderr,
                         "[dmg] f=%llu partial=%d full=%d reason=%d rects=%zu area=%.3fm phys=%ux%u ret=%ux%u valid=%d nodes=%u vp=%.0fx%.0f update=%s\n",
                         static_cast<unsigned long long>(++dbg_frame),
                         m_partial ? 1 : 0, m_damage_full ? 1 : 0, full_reason, m_damage.size(),
                         double(area) / 1.0e6, phys_w, phys_h, m_retained_w,
                         m_retained_h, m_retained_valid ? 1 : 0,
                         unsigned(frame.node_count()), frame.viewport().w,
                         frame.viewport().h, update_mode_name(frame.update_mode()));
            for (size_t i = 0; i < m_damage.size() && i < 6; ++i) {
                const Rect& r = m_damage[i];
                std::fprintf(stderr, "[dmg]   rect%zu %.0f,%.0f %.0fx%.0f\n", i,
                             double(r.x), double(r.y), double(r.w), double(r.h));
            }
            std::fprintf(stderr, "[dmg]   union %.0f,%.0f %.0fx%.0f\n",
                         double(m_damage_union.x), double(m_damage_union.y),
                         double(m_damage_union.w), double(m_damage_union.h));
        }
        bench::counters().snapshot_ms +=
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - snap_begin)
                .count();
    }

    rlog_mark("snap");
    m_rects.clear();
    m_glyphs.clear();
    m_text_gradients.clear();
    m_text_gradient_stops.clear();
    m_tris.clear();
    m_aa_instances.clear();
    m_images.clear();
    m_rasters.clear();
    m_raster_images.clear();
    m_base_blurs.clear();
    m_layers.clear();
    const auto paint_begin = std::chrono::steady_clock::now();
    m_paint_surface = Color{theme.bg.r, theme.bg.g, theme.bg.b, 255};
    m_base_raster_area = Rect{};
    m_base_raster_pending = false;
    m_pointer = frame.pointer();
    m_pointer_effects = false;
    paint(frame, frame.root(), 1.0f, scale, now_seconds, theme, -1, 0, Rect{}, false);
    bench::counters().paint_ms +=
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - paint_begin)
            .count();

    // One batched upload for every glyph/icon discovered during this paint.
    m_atlas.flush();
    if (m_icon_atlas_ready) m_icon_atlas.flush();

    rlog_mark("paint");
    std::vector<size_t> order(m_layers.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return m_layers[a].index < m_layers[b].index;
    });

    size_t total_rects = m_rects.size();
    size_t total_glyphs = m_glyphs.size();
    size_t total_images = m_images.size() + m_rasters.size();
    size_t total_tri_vertices = m_tris.size() / 9;
    size_t total_aa = m_aa_instances.size();
    for (const Layer& layer : m_layers) {
        total_rects += layer.rects.size();
        total_glyphs += layer.glyphs.size();
        total_images += layer.images.size() + layer.rasters.size();
        total_tri_vertices += layer.tris.size() / 9;
        total_aa += layer.aa.size();
    }
    bench::counters().rects = total_rects;
    bench::counters().glyphs = total_glyphs;
    bench::counters().images = total_images;
    ensure_buffers(total_rects, total_glyphs, total_images, total_tri_vertices, total_aa);

    const float globals[4] = {frame.viewport().w, frame.viewport().h, 0.0f, 0.0f};
    m_queue.WriteBuffer(m_uniform, 0, globals, sizeof(globals));

    // Each paint group owns a contiguous slice of every instance buffer, so a
    // layer is drawn with one pass and the base keeps its usual batches.
    // Consecutive rects that are all plain opaque fills are drawn back to back
    // through the unblended pipeline; the run boundaries keep paint order, so
    // this can never reorder one instance against another.
    struct RectRun {
        size_t offset = 0;
        size_t count = 0;
        bool opaque = false;
    };
    struct Group {
        size_t rect_offset = 0, rect_count = 0;
        size_t glyph_offset = 0, glyph_count = 0;
        size_t icon_offset = 0, icon_count = 0;
        size_t raster_offset = 0, raster_count = 0;
        size_t tri_offset = 0, tri_count = 0;
        size_t aa_offset = 0, aa_count = 0;
        std::vector<BlurOp> blurs;
        std::vector<RectRun> runs;
        [[nodiscard]] bool empty() const {
            return rect_count == 0 && glyph_count == 0 && icon_count == 0 &&
                   raster_count == 0 && tri_count == 0 && aa_count == 0;
        }
    };
    std::vector<Group> groups;
    std::vector<const std::vector<ImageInstance>*> group_rasters;
    std::vector<const std::vector<const ImageCache::Frame*>*> group_raster_images;
    groups.reserve(1 + m_layers.size());
    group_rasters.reserve(1 + m_layers.size());
    group_raster_images.reserve(1 + m_layers.size());

    // Mirrors is_simple() in rect.wgsl: the shader only skips the SDF when the
    // instance is a plain fully opaque rectangle, and only that case may skip
    // blending without changing a pixel.
    auto is_opaque = [](const RectInstance& inst) {
        if (inst.shape[0] > 0.5f || inst.params[0] > 0.0f) return false;
        if (inst.params[2] > 0.0f) return false;
        if (inst.xform[0] > 0.5f || inst.cp_a[0] > 0.5f) return false;
        if (inst.color[3] < 0.999f) return false;
        return inst.radius[0] <= 0.0f && inst.radius[1] <= 0.0f &&
               inst.radius[2] <= 0.0f && inst.radius[3] <= 0.0f;
    };

    size_t rect_offset = 0;
    size_t glyph_offset = 0;
    size_t image_offset = 0;
    size_t tri_offset = 0;
    size_t aa_offset = 0;
    auto upload_group = [&](const std::vector<RectInstance>& rects,
                            const std::vector<GlyphInstance>& glyphs,
                            const std::vector<ImageInstance>& images,
                            const std::vector<ImageInstance>& rasters,
                            const std::vector<const ImageCache::Frame*>& raster_images,
                            const std::vector<float>& tris,
                            const bamboo::gpu::AaInstanceList& aa,
                            const std::vector<BlurOp>& blurs) {
        Group group{};
        group.blurs = blurs;
        group.rect_offset = rect_offset;
        group.rect_count = rects.size();
        group.glyph_offset = glyph_offset;
        group.glyph_count = glyphs.size();
        group.icon_offset = image_offset;
        group.icon_count = images.size();
        group.raster_offset = image_offset + images.size();
        group.raster_count = rasters.size();
        size_t i = 0;
        while (i < rects.size()) {
            const bool opaque = is_opaque(rects[i]);
            size_t j = i + 1;
            while (j < rects.size() && is_opaque(rects[j]) == opaque) ++j;
            group.runs.push_back(RectRun{rect_offset + i, j - i, opaque});
            i = j;
        }
        if (!rects.empty()) {
            m_queue.WriteBuffer(m_rect_buffer, rect_offset * kRectStride, rects.data(),
                                rects.size() * kRectStride);
        }
        if (!glyphs.empty()) {
            m_queue.WriteBuffer(m_glyph_buffer, glyph_offset * kGlyphStride, glyphs.data(),
                                glyphs.size() * kGlyphStride);
        }
        if (!images.empty()) {
            m_queue.WriteBuffer(m_image_buffer, image_offset * kImageStride, images.data(),
                                images.size() * kImageStride);
        }
        // Raster quads live in one contiguous slice, so a whole group of
        // images is a single upload instead of one write per picture.
        if (!rasters.empty()) {
            m_queue.WriteBuffer(m_image_buffer,
                                (image_offset + images.size()) * kImageStride,
                                rasters.data(), rasters.size() * kImageStride);
        }
        group.tri_offset = tri_offset;
        group.tri_count = tris.size() / 9;
        if (!tris.empty()) {
            m_queue.WriteBuffer(m_tri_buffer, tri_offset * 9 * sizeof(float),
                                tris.data(), tris.size() * sizeof(float));
        }
        group.aa_offset = aa_offset;
        group.aa_count = aa.size();
        if (!aa.empty()) {
            m_queue.WriteBuffer(m_aa_buffer, aa_offset * bamboo::gpu::kAaInstanceBytes,
                                aa.data(), aa.size() * bamboo::gpu::kAaInstanceBytes);
        }
        rect_offset += rects.size();
        glyph_offset += glyphs.size();
        image_offset += images.size() + rasters.size();
        tri_offset += tris.size() / 9;
        aa_offset += aa.size();
        groups.push_back(std::move(group));
        group_rasters.push_back(&rasters);
        group_raster_images.push_back(&raster_images);
    };

    upload_group(m_rects, m_glyphs, m_images, m_rasters, m_raster_images, m_tris,
                 m_aa_instances, m_base_blurs);
    for (const size_t slot : order) {
        const Layer& layer = m_layers[slot];
        upload_group(layer.rects, layer.glyphs, layer.images, layer.rasters,
                     layer.raster_images, layer.tris, layer.aa, layer.blurs);
    }

    // Persistent pipeline bind groups: recreate only after a backing buffer
    // grows, the atlas is recreated or the icon atlas becomes ready.
    if (!m_rect_bind_group || m_rect_bg_capacity != m_rect_capacity) {
        wgpu::BindGroupEntry rect_entries[2]{};
        rect_entries[0].binding = 0;
        rect_entries[0].buffer = m_uniform;
        rect_entries[0].size = 16;
        rect_entries[1].binding = 1;
        rect_entries[1].buffer = m_rect_buffer;
        rect_entries[1].size = m_rect_capacity;
        wgpu::BindGroupDescriptor desc{};
        desc.layout = m_rect_layout;
        desc.entryCount = 2;
        desc.entries = rect_entries;
        m_rect_bind_group = m_device.CreateBindGroup(&desc);
        m_rect_bg_capacity = m_rect_capacity;
    }
    if (m_aa_capacity > 0 && (!m_aa_bind_group || m_aa_bg_capacity != m_aa_capacity)) {
        wgpu::BindGroupEntry aa_entries[2]{};
        aa_entries[0].binding = 0;
        aa_entries[0].buffer = m_uniform;
        aa_entries[0].size = 16;
        aa_entries[1].binding = 1;
        aa_entries[1].buffer = m_aa_buffer;
        aa_entries[1].size = m_aa_capacity;
        wgpu::BindGroupDescriptor desc{};
        desc.layout = m_aa_layout;
        desc.entryCount = 2;
        desc.entries = aa_entries;
        m_aa_bind_group = m_device.CreateBindGroup(&desc);
        m_aa_bg_capacity = m_aa_capacity;
    }

    const uint64_t grad_bytes = std::max<uint64_t>(8192, m_text_gradients.size() * sizeof(float));
    bool grad_grew = false;
    if (grad_bytes > m_text_gradient_capacity) {
        uint64_t size = m_text_gradient_capacity;
        while (size < grad_bytes) size *= 2;
        wgpu::BufferDescriptor gd{};
        gd.label = "bamboo text gradients";
        gd.size = size;
        gd.usage = buffer_usage(wgpu::BufferUsage::Storage, wgpu::BufferUsage::CopyDst);
        m_text_gradient_buffer = m_device.CreateBuffer(&gd);
        m_text_gradient_capacity = size;
        grad_grew = true;
    }
    if (!m_text_gradients.empty()) {
        m_queue.WriteBuffer(m_text_gradient_buffer, 0, m_text_gradients.data(),
                            m_text_gradients.size() * sizeof(float));
    }
    const uint64_t grad_stop_bytes =
        std::max<uint64_t>(8192, m_text_gradient_stops.size() * sizeof(float));
    bool stop_grew = false;
    if (grad_stop_bytes > m_text_gradient_stop_capacity) {
        uint64_t size = m_text_gradient_stop_capacity;
        while (size < grad_stop_bytes) size *= 2;
        wgpu::BufferDescriptor gsd{};
        gsd.label = "bamboo text gradient stops";
        gsd.size = size;
        gsd.usage = buffer_usage(wgpu::BufferUsage::Storage, wgpu::BufferUsage::CopyDst);
        m_text_gradient_stop_buffer = m_device.CreateBuffer(&gsd);
        m_text_gradient_stop_capacity = size;
        stop_grew = true;
    }
    if (!m_text_gradient_stops.empty()) {
        m_queue.WriteBuffer(m_text_gradient_stop_buffer, 0, m_text_gradient_stops.data(),
                            m_text_gradient_stops.size() * sizeof(float));
    }
    if (!m_text_bind_group || m_text_bg_capacity != m_glyph_capacity || grad_grew ||
        stop_grew) {
        wgpu::BindGroupEntry text_entries[6]{};
        text_entries[0].binding = 0;
        text_entries[0].buffer = m_uniform;
        text_entries[0].size = 16;
        text_entries[1].binding = 1;
        text_entries[1].buffer = m_glyph_buffer;
        text_entries[1].size = m_glyph_capacity;
        text_entries[2].binding = 2;
        text_entries[2].textureView = m_atlas.view();
        text_entries[3].binding = 3;
        text_entries[3].sampler = m_atlas.sampler();
        text_entries[4].binding = 4;
        text_entries[4].buffer = m_text_gradient_buffer;
        text_entries[4].size = m_text_gradient_capacity;
        text_entries[5].binding = 5;
        text_entries[5].buffer = m_text_gradient_stop_buffer;
        text_entries[5].size = m_text_gradient_stop_capacity;
        wgpu::BindGroupDescriptor desc{};
        desc.layout = m_text_layout;
        desc.entryCount = 6;
        desc.entries = text_entries;
        m_text_bind_group = m_device.CreateBindGroup(&desc);
        m_text_bg_capacity = m_glyph_capacity;
    }

    // Only built when the icon atlas exists; every draw that uses it is
    // already gated on non-empty image lists, and painting an icon is what
    // makes the atlas ready.
    if (m_icon_atlas_ready &&
        (!m_image_bind_group || !m_image_bg_ready ||
         m_image_bg_capacity != m_image_capacity)) {
        wgpu::BindGroupEntry image_entries[4]{};
        image_entries[0].binding = 0;
        image_entries[0].buffer = m_uniform;
        image_entries[0].size = 16;
        image_entries[1].binding = 1;
        image_entries[1].buffer = m_image_buffer;
        image_entries[1].size = m_image_capacity;
        image_entries[2].binding = 2;
        image_entries[2].textureView = m_icon_atlas.view();
        image_entries[3].binding = 3;
        image_entries[3].sampler = m_icon_atlas.sampler();
        wgpu::BindGroupDescriptor desc{};
        desc.layout = m_image_layout;
        desc.entryCount = 4;
        desc.entries = image_entries;
        m_image_bind_group = m_device.CreateBindGroup(&desc);
        m_image_bg_capacity = m_image_capacity;
        m_image_bg_ready = true;
    }

    if (!m_tri_bind_group) {
        wgpu::BindGroupEntry tri_entries[1]{};
        tri_entries[0].binding = 0;
        tri_entries[0].buffer = m_uniform;
        tri_entries[0].size = 16;
        wgpu::BindGroupDescriptor desc{};
        desc.layout = m_tri_layout;
        desc.entryCount = 1;
        desc.entries = tri_entries;
        m_tri_bind_group = m_device.CreateBindGroup(&desc);
    }
    const wgpu::BindGroup& rect_bg = m_rect_bind_group;
    const wgpu::BindGroup& text_bg = m_text_bind_group;
    const wgpu::BindGroup& tri_bg = m_tri_bind_group;
    const wgpu::BindGroup& aa_bg = m_aa_bind_group;
    const wgpu::BindGroup& image_bg = m_image_bind_group;

    auto raster_bind_group = [&](const ImageCache::Frame& frame) {
        wgpu::BindGroupEntry entries[4]{};
        entries[0].binding = 0;
        entries[0].buffer = m_uniform;
        entries[0].size = 16;
        entries[1].binding = 1;
        entries[1].buffer = m_image_buffer;
        entries[1].size = m_image_capacity;
        entries[2].binding = 2;
        entries[2].textureView = frame.view;
        entries[3].binding = 3;
        entries[3].sampler = m_image_cache.sampler();

        wgpu::BindGroupDescriptor desc{};
        desc.layout = m_image_layout;
        desc.entryCount = 4;
        desc.entries = entries;
        return m_device.CreateBindGroup(&desc);
    };

    wgpu::CommandEncoder encoder = m_device.CreateCommandEncoder();

    // Scroll-translation reuse: bounce the valid retained region through
    // the scene texture (same-texture overlapping copies are not relied
    // on) and land it shifted; the paint passes below then repaint only
    // the exposed strips recorded in m_damage.
    if (m_partial && m_translate_active && m_scene && m_translate_w > 0 &&
        m_translate_h > 0) {
        wgpu::TexelCopyTextureInfo src{};
        src.texture = m_retained;
        src.origin = {m_translate_src_x, m_translate_src_y, 0};
        src.aspect = wgpu::TextureAspect::All;
        wgpu::TexelCopyTextureInfo dst{};
        dst.texture = m_scene;
        dst.aspect = wgpu::TextureAspect::All;
        wgpu::Extent3D ext{m_translate_w, m_translate_h, 1};
        encoder.CopyTextureToTexture(&src, &dst, &ext);
        src.texture = m_scene;
        src.origin = {0, 0, 0};
        dst.texture = m_retained;
        dst.origin = {m_translate_dst_x, m_translate_dst_y, 0};
        encoder.CopyTextureToTexture(&src, &dst, &ext);
    }

    // A blur barrier needs the frame as a texture: a render target cannot be
    // sampled while it is being written. Without barriers the frame keeps
    // rendering straight into the view, exactly as before.
    // Only barriers that run an effect need the scene target; paint-order
    // splits (kind None) draw straight to the frame like any segment.
    auto needs_scene_op = [](const BlurOp& op) {
        switch (op.kind) {
            case EffectKind::Blur:
            case EffectKind::Vibrancy:
            case EffectKind::LiquidGlass:
            case EffectKind::Grain:
            case EffectKind::ContentFilter:
            case EffectKind::BackdropFilter:
                return true;
            case EffectKind::BorderBeam:
            case EffectKind::CustomSurface:
            case EffectKind::CustomPost:
            case EffectKind::None:
            default:
                return false;
        }
    };
    auto needs_blur_cache_op = [](const BlurOp& op) {
        return op.kind == EffectKind::Blur || op.kind == EffectKind::Vibrancy;
    };
    auto ops_have = [](const std::vector<BlurOp>& ops, auto&& pred) {
        return std::any_of(ops.begin(), ops.end(), pred);
    };
    bool has_any_effect = false;
    bool has_scene_target = false;
    bool needs_blur_key = false;
    for (const BlurOp& op : m_base_blurs) {
        if (op.kind == EffectKind::None) continue;
        has_any_effect = true;
        has_scene_target = has_scene_target || needs_scene_op(op);
        needs_blur_key = needs_blur_key || needs_blur_cache_op(op);
    }
    for (const Layer& layer : m_layers) {
        for (const BlurOp& op : layer.blurs) {
            if (op.kind == EffectKind::None) continue;
            has_any_effect = true;
            has_scene_target = has_scene_target || needs_scene_op(op);
            needs_blur_key = needs_blur_key || needs_blur_cache_op(op);
        }
    }
    (void)ops_have;
    // BorderBeam is capture-free and draws straight onto the frame target.
    // Only effects that sample/copy the scene force m_scene + the final blit.
    if (needs_blur_key) {
        if (snapshot_built) {
            // The snapshot walk already folded every paint input (including
            // animated offsets, GIF frame index, pointer-driven glass light
            // and time tokens) into scene_hash in DFS paint order. Reusing
            // it removes a second full-tree byte walk every effect frame and
            // keeps the cache exact under paint-only motion.
            m_frame_key = scene_hash;
        } else {
            // Partial tracking disabled: fall back to a direct whole-tree
            // fingerprint so blur caching still has a valid key.
            uint64_t key = 0xcbf29ce484222325ull;
            auto fold = [&key](const void* data, size_t bytes) {
                const uint8_t* p = static_cast<const uint8_t*>(data);
                while (bytes >= 8) {
                    uint64_t w;
                    std::memcpy(&w, p, 8);
                    key ^= w;
                    key *= 0x100000001b3ull;
                    p += 8;
                    bytes -= 8;
                }
                if (bytes > 0) {
                    uint64_t tail = 0;
                    std::memcpy(&tail, p, bytes);
                    key ^= tail;
                    key *= 0x100000001b3ull;
                }
            };
            const float vw = frame.viewport().w;
            const float vh = frame.viewport().h;
            fold(&vw, sizeof(vw));
            fold(&vh, sizeof(vh));
            for (NodeId id = 0; id < frame.node_count(); ++id) {
                const Node& n = frame.node(id);
                fold(&n.rect, sizeof(n.rect));
                fold(&n.style.anim_offset_x, sizeof(n.style.anim_offset_x));
                fold(&n.style.anim_offset_y, sizeof(n.style.anim_offset_y));
                fold(&n.style.anim_scale, sizeof(n.style.anim_scale));
                fold(&n.style.anim_scale_x, sizeof(n.style.anim_scale_x));
                fold(&n.style.anim_scale_y, sizeof(n.style.anim_scale_y));
                fold(&n.style.anim_translate_pct_x, sizeof(n.style.anim_translate_pct_x));
                fold(&n.style.anim_translate_pct_y, sizeof(n.style.anim_translate_pct_y));
                fold(&n.style.anim_rotate_deg, sizeof(n.style.anim_rotate_deg));
                fold(&n.style.anim_rotate_x_deg, sizeof(n.style.anim_rotate_x_deg));
                fold(&n.style.anim_rotate_y_deg, sizeof(n.style.anim_rotate_y_deg));
                fold(&n.style.anim_translate_z, sizeof(n.style.anim_translate_z));
                fold(&n.style.anim_perspective_px, sizeof(n.style.anim_perspective_px));
                fold(&n.style.clip_path, sizeof(n.style.clip_path));
                fold(&n.style.filter, sizeof(n.style.filter));
                fold(&n.style.backdrop_filter, sizeof(n.style.backdrop_filter));
                fold(&n.style.gradient, sizeof(n.style.gradient));
                if (n.style.text_gradient_stops) {
                    const TextGradientStops& gs = *n.style.text_gradient_stops;
                    fold(&gs.count, sizeof(gs.count));
                    for (int i = 0; i < gs.count && i < kMaxTextGradientStops; ++i) {
                        fold(&gs.stops[i].color, sizeof(Color));
                        fold(&gs.stops[i].position, sizeof(float));
                    }
                }
                if (!n.text.empty()) fold(n.text.data(), n.text.size());
                for (const TextRun& run : n.runs)
                    if (!run.text.empty()) fold(run.text.data(), run.text.size());
                if (!n.image_path.empty()) fold(n.image_path.data(), n.image_path.size());
                if (n.image_rgba) {
                    if (!n.image_key.empty()) fold(n.image_key.data(), n.image_key.size());
                    fold(&n.image_generation, sizeof(n.image_generation));
                    fold(&n.image_rgba_width, sizeof(n.image_rgba_width));
                    fold(&n.image_rgba_height, sizeof(n.image_rgba_height));
                }
                if (!n.icon_svg.empty()) fold(n.icon_svg.data(), n.icon_svg.size());
            }
            m_frame_key = key;
        }
        m_blur_op_index = 0;
    }

    wgpu::TextureView target = view;
    wgpu::BindGroup globals_bg;
    if (has_any_effect || m_partial) {
        wgpu::BindGroupEntry globals_entry{};
        globals_entry.binding = 0;
        globals_entry.buffer = m_uniform;
        globals_entry.size = 16;
        wgpu::BindGroupDescriptor globals_desc{};
        globals_desc.layout = m_tri_layout;
        globals_desc.entryCount = 1;
        globals_desc.entries = &globals_entry;
        globals_bg = m_device.CreateBindGroup(&globals_desc);
    }
    const uint32_t phys_w = uint32_t(std::max(1L, std::lround(frame.viewport().w * scale)));
    const uint32_t phys_h = uint32_t(std::max(1L, std::lround(frame.viewport().h * scale)));
    m_target_w = phys_w;
    m_target_h = phys_h;
    if (m_partial) {
        target = m_retained_view;
        m_capture_source = m_retained;
        m_capture_view = m_retained_view;
        m_capture_w = phys_w;
        m_capture_h = phys_h;
    } else {
        // Effects render directly into the frame target. Backdrop effects
        // copy only their affected region out of the drawable instead of
        // rendering a full-size scene texture and blitting it back.
        target = view;
        m_capture_source = target_texture;
        // Sampling a swapchain/offscreen target directly needs TextureBinding;
        // otherwise the blur falls back to its scratch copy path.
        m_capture_view = (target_texture.GetUsage() & wgpu::TextureUsage::TextureBinding)
                             ? view
                             : wgpu::TextureView();
        m_capture_w = phys_w;
        m_capture_h = phys_h;
    }
    // Return every pooled scratch target to the pool before this frame's
    // effect barriers acquire them; otherwise partial frames never release
    // them and recreate/evict scratch textures every frame.
    for (BlurTarget& scratch : m_blur_targets) scratch.in_use = false;
    m_effect_target = target;
    if (has_any_effect || m_partial) {
        // Uniform slots per barrier: pyramid passes (downs + ups), the
        // separable pair or the box chain, plus composite and the final blit.
        // Reset every frame, including capture-free effects that do not use a
        // scene target (BorderBeam), otherwise their slots would grow forever.
        m_effect_param_slots = 0;
        if (m_effect_params_capacity < 256) {
            wgpu::BufferDescriptor pdesc{};
            pdesc.label = "bamboo effect params";
            pdesc.size = 512;
            pdesc.usage = buffer_usage(wgpu::BufferUsage::Uniform,
                                       wgpu::BufferUsage::CopyDst);
            m_effect_params = m_device.CreateBuffer(&pdesc);
            m_effect_params_capacity = pdesc.size;
        }
        size_t barriers = 0;
        if (has_any_effect) {
            barriers = m_base_blurs.size();
            for (const Layer& layer : m_layers) barriers += layer.blurs.size();
        }
        const uint64_t needed = (barriers * 16 + 2) * 256;
        if (needed > m_effect_params_capacity) {
            wgpu::BufferDescriptor desc{};
            desc.label = "bamboo effect params";
            desc.size = needed * 2;
            desc.usage = buffer_usage(wgpu::BufferUsage::Uniform, wgpu::BufferUsage::CopyDst);
            m_effect_params = m_device.CreateBuffer(&desc);
            m_effect_params_capacity = desc.size;
        }
    }

    // Draws the slice of a group between two blur barriers. Batching by
    // pipeline stays inside the slice; the barrier offsets keep the
    // backdrop/content order exact across a blur.
    auto draw_segment = [&](wgpu::RenderPassEncoder& pass, const Group& group,
                            const std::vector<const ImageCache::Frame*>& raster_images,
                            const BlurOp* from, const BlurOp* to) {
        const size_t r0 = group.rect_offset + (from ? from->rects : 0);
        const size_t r1 = group.rect_offset + (to ? to->rects : group.rect_count);
        const size_t g0 = group.glyph_offset + (from ? from->glyphs : 0);
        const size_t g1 = group.glyph_offset + (to ? to->glyphs : group.glyph_count);
        const size_t i0 = group.icon_offset + (from ? from->images : 0);
        const size_t i1 = group.icon_offset + (to ? to->images : group.icon_count);
        const size_t t0 = group.tri_offset + (from ? from->tris : 0);
        const size_t t1 = group.tri_offset + (to ? to->tris : group.tri_count);
        const size_t a0 = group.aa_offset + (from ? from->aa : 0);
        const size_t a1 = group.aa_offset + (to ? to->aa : group.aa_count);

        if (r1 > r0) {
            pass.SetBindGroup(0, rect_bg);
            for (const RectRun& run : group.runs) {
                const size_t begin = std::max(run.offset, r0);
                const size_t end = std::min(run.offset + run.count, r1);
                if (end <= begin) continue;
                pass.SetPipeline(run.opaque ? m_rect_opaque_pipeline : m_rect_pipeline);
                ++bench::counters().draw_calls;
                pass.Draw(6, uint32_t(end - begin), 0, uint32_t(begin));
            }
        }
        if (t1 > t0) {
            pass.SetPipeline(m_tri_pipeline);
            pass.SetBindGroup(0, tri_bg);
            pass.SetVertexBuffer(0, m_tri_buffer, t0 * 9 * sizeof(float));
            ++bench::counters().draw_calls;
            pass.Draw(uint32_t(t1 - t0), 1, 0, 0);
        }
        if (a1 > a0) {
            pass.SetPipeline(m_aa_pipeline);
            pass.SetBindGroup(0, aa_bg);
            ++bench::counters().draw_calls;
            pass.Draw(6, uint32_t(a1 - a0), 0, uint32_t(a0));
        }
        if (g1 > g0) {
            pass.SetPipeline(m_text_pipeline);
            pass.SetBindGroup(0, text_bg);
            ++bench::counters().draw_calls;
            pass.Draw(6, uint32_t(g1 - g0), 0, uint32_t(g0));
        }
        if (i1 > i0) {
            pass.SetPipeline(m_image_pipeline);
            pass.SetBindGroup(0, image_bg);
            ++bench::counters().draw_calls;
            pass.Draw(6, uint32_t(i1 - i0), 0, uint32_t(i0));
        }
        const size_t s0 = from ? from->rasters : 0;
        const size_t s1 = to ? to->rasters : group.raster_count;
        for (size_t i = s0; i < s1; ++i) {
            pass.SetPipeline(m_image_pipeline);
            pass.SetBindGroup(0, raster_bind_group(*raster_images[i]));
            ++bench::counters().draw_calls;
            pass.Draw(6, 1, 0, uint32_t(group.raster_offset + i));
        }
    };


    bool cleared = false;
    auto run_group = [&](const Group& group,
                         const std::vector<const ImageCache::Frame*>& raster_images) {
        size_t barrier = 0;
        for (;;) {
            const BlurOp* from = barrier > 0 ? &group.blurs[barrier - 1] : nullptr;
            const BlurOp* to = barrier < group.blurs.size() ? &group.blurs[barrier] : nullptr;
            bool has_draw = false;
            {
                const size_t r0 = from ? from->rects : 0;
                const size_t r1 = to ? to->rects : group.rect_count;
                const size_t g0 = from ? from->glyphs : 0;
                const size_t g1 = to ? to->glyphs : group.glyph_count;
                const size_t i0 = from ? from->images : 0;
                const size_t i1 = to ? to->images : group.icon_count;
                const size_t s0 = from ? from->rasters : 0;
                const size_t s1 = to ? to->rasters : group.raster_count;
                const size_t t0 = from ? from->tris : 0;
                const size_t t1 = to ? to->tris : group.tri_count;
                const size_t a0 = from ? from->aa : 0;
                const size_t a1 = to ? to->aa : group.aa_count;
                has_draw = r1 > r0 || g1 > g0 || i1 > i0 || s1 > s0 || t1 > t0 || a1 > a0;
            }
            // The very first pass always runs (even empty) to clear the target
            // before a blur can read it.
            if (has_draw || !cleared) {
                auto one_pass = [&](const Rect* scissor_rect) {
                    wgpu::RenderPassColorAttachment color{};
                    color.view = target;
                    color.loadOp = (!cleared && (!m_partial || m_damage_full))
                                           ? wgpu::LoadOp::Clear
                                           : wgpu::LoadOp::Load;
                    color.storeOp = wgpu::StoreOp::Store;
                    color.clearValue = {float(theme.bg.r) / 255.0f, float(theme.bg.g) / 255.0f,
                                        float(theme.bg.b) / 255.0f, float(theme.bg.a) / 255.0f};
                    wgpu::RenderPassDescriptor pass_desc{};
                    pass_desc.colorAttachmentCount = 1;
                    pass_desc.colorAttachments = &color;
                    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&pass_desc);
                    if (scissor_rect) {
                        const uint32_t sx = uint32_t(std::max(
                            0.0f, std::floor(scissor_rect->x * scale)));
                        const uint32_t sy = uint32_t(std::max(
                            0.0f, std::floor(scissor_rect->y * scale)));
                        const uint32_t ex = std::min(
                            m_retained_w,
                            uint32_t(std::ceil((scissor_rect->x + scissor_rect->w) * scale)));
                        const uint32_t ey = std::min(
                            m_retained_h,
                            uint32_t(std::ceil((scissor_rect->y + scissor_rect->h) * scale)));
                        if (ex > sx && ey > sy) {
                            pass.SetScissorRect(sx, sy, ex - sx, ey - sy);
                        } else {
                            // Degenerate or fully off-viewport damage rect:
                            // skip the pass entirely. Drawing unscissored
                            // would paint emitted container backgrounds (incl.
                            // the full-window root rect) over retained content
                            // that this frame does not repaint.
                            pass.End();
                            return;
                        }
                    }
                    draw_segment(pass, group, raster_images, from, to);
                    pass.End();
                };
                if (m_partial && !m_damage_full && !m_damage.empty()) {
                    // Scissor per damage rect, never the union: a container
                    // background emitted because it intersects one rect must
                    // not paint over undamaged content between rects.
                    for (const Rect& d : m_damage) one_pass(&d);
                } else {
                    one_pass(nullptr);
                }
                cleared = true;
            }
            if (!to) break;
            execute_effect_op(*to, encoder, globals_bg, scale);
            ++barrier;
        }
    };

    run_group(groups[0], *group_raster_images[0]);
    // Every index layer is a pass over the finished lower layers, in order.
    for (size_t g = 1; g < groups.size(); ++g) {
        if (groups[g].empty()) continue;
        run_group(groups[g], *group_raster_images[g]);
    }

    // Blit source: the retained frame after a partial redraw. When the
    // surface supports CopyDst the transfer is a direct texture copy; other
    // backends fall back to a fullscreen composite draw.
    const wgpu::TextureView* blit_source = nullptr;
    wgpu::LoadOp blit_load = wgpu::LoadOp::Clear;
    if (m_partial) {
        blit_source = &m_retained_view;
        blit_load = wgpu::LoadOp::Load;
    }
    if (blit_source) {
        // Surface textures support CopyDst on the Vulkan/Dawn path: a direct
        // texture copy is cheaper than a fullscreen sampled blit.
        if (target_texture && m_retained &&
            (target_texture.GetUsage() & wgpu::TextureUsage::CopyDst)) {
            wgpu::TexelCopyTextureInfo copy_src{};
            copy_src.texture = m_retained;
            copy_src.origin = {0, 0, 0};
            copy_src.aspect = wgpu::TextureAspect::All;
            wgpu::TexelCopyTextureInfo copy_dst{};
            copy_dst.texture = target_texture;
            copy_dst.origin = {0, 0, 0};
            copy_dst.aspect = wgpu::TextureAspect::All;
            wgpu::Extent3D extent{std::max<uint32_t>(1, m_retained_w),
                                  std::max<uint32_t>(1, m_retained_h), 1};
            encoder.CopyTextureToTexture(&copy_src, &copy_dst, &extent);
            blit_source = nullptr;
        }
    }
    if (blit_source) {
        ensure_effect_pipelines();
        // The source holds the whole frame: blit it onto the real target.
        const uint32_t slot = effect_param_slot();
        const float values[20] = {
            0.0f, 0.0f, frame.viewport().w, frame.viewport().h,
            0.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 1.0f,
            0.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 0.0f,
        };
        m_queue.WriteBuffer(m_effect_params, slot, values, sizeof(values));

        wgpu::BindGroupEntry entries[3]{};
        entries[0].binding = 0;
        entries[0].buffer = m_effect_params;
        entries[0].offset = slot;
        entries[0].size = 80;
        entries[1].binding = 1;
        entries[1].textureView = *blit_source;
        entries[2].binding = 2;
        entries[2].sampler = m_effect_sampler;
        wgpu::BindGroupDescriptor bg_desc{};
        bg_desc.layout = m_composite_layout;
        bg_desc.entryCount = 3;
        bg_desc.entries = entries;
        const wgpu::BindGroup bg = m_device.CreateBindGroup(&bg_desc);

        wgpu::RenderPassColorAttachment color{};
        color.view = view;
        color.loadOp = blit_load;
        color.storeOp = wgpu::StoreOp::Store;
        color.clearValue = {0.0f, 0.0f, 0.0f, 0.0f};
        wgpu::RenderPassDescriptor pass_desc{};
        pass_desc.colorAttachmentCount = 1;
        pass_desc.colorAttachments = &color;
        wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&pass_desc);
        pass.SetPipeline(m_blit_pipeline);
        pass.SetBindGroup(0, globals_bg);
        pass.SetBindGroup(1, bg);
        pass.Draw(6);
        pass.End();
    }

    rlog_mark("encode");
    wgpu::CommandBuffer commands = encoder.Finish();
    if (snapshot_built) {
        std::swap(m_prev_snapshot, m_work_snapshot);
        std::swap(m_prev_arena, m_work_arena);
        m_prev_global_hash = global_hash;
    } else {
        // Explicit-hint and effect frames do not maintain a damage snapshot.
        // Drop the previous one so the next snapshot frame takes the full
        // baseline path, and remember the retained texture's global context
        // so consecutive explicit frames can stay partial.
        m_prev_snapshot.clear();
        m_prev_arena.clear();
        m_prev_global_hash = 0;
    }
    if (m_partial) m_retained_global_hash = global_hash;
    m_prev_had_blur = has_scene_target;
    m_retained_valid = m_partial;
    // Never keep the swapchain texture/view alive across Present.
    m_effect_target = wgpu::TextureView();
    m_capture_source = wgpu::Texture();
    m_capture_view = wgpu::TextureView();
    const auto submit_t0 = std::chrono::steady_clock::now();
    m_queue.Submit(1, &commands);
    for (auto& shared : m_pending_native_shared_textures) {
        if (shared) shared->end_access();
    }
    m_pending_native_shared_textures.clear();
    for (NodeId id = 0; id < frame.node_count(); ++id) {
        const Node& node = frame.node(id);
        if (node.custom_paint) node.custom_paint->frame_complete(now_seconds);
    }
    m_snapshot_active = false;
    m_current_entries_dfs.clear();
    m_current_entry_by_node.clear();
    end_custom_surface_frame();
    if (rlog) {
        const auto submit_t1 = std::chrono::steady_clock::now();
        std::fprintf(stderr, "submit=%.2f total=%.2f\n",
                     std::chrono::duration<double, std::milli>(submit_t1 - submit_t0).count(),
                     std::chrono::duration<double, std::milli>(submit_t1 - rlog_t0).count());
    }

}
} // namespace bamboo::render
