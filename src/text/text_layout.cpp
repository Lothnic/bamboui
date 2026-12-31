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

#include "text_internal.hpp"

#include <bamboo/ui/element.hpp>

#include <unicode/ubidi.h>
#include <unicode/uchar.h>
#include <unicode/ubrk.h>
#include <unicode/ustring.h>
#include <unicode/utf16.h>
#include <unicode/utf8.h>

#include <bamboo/core/bench.hpp>

#include <cstdio>
#include <cstdlib>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace bamboo::txt {

namespace {

constexpr const char* kEllipsis = "\xE2\x80\xA6"; // U+2026

// Sub-pixel slack for the "does this word fit" tests. Intrinsic widths are
// computed by summing the same advances that wrapping later re-sums in a
// different order, so an exact fit can land a few ULPs above the line box and
// wrap a line that measured as fitting.
constexpr float kFitEpsilon = 0.01f;

struct Chunk {
    std::string text{}; // owned: items outlive the caller's runs in the cache
    uint32_t run = 0;
    uint32_t offset = 0; // byte offset inside the run text
};

struct Item {
    enum class Kind { Word, Space, Newline };

    Kind kind = Kind::Word;
    std::vector<Chunk> chunks{};
    uint32_t run = 0;
    uint32_t byte = 0;
};

struct PreparedChunk {
    uint32_t run = 0;
    uint32_t offset = 0;
    ShapedRun shaped{};
    float width = 0.0f;
};

// Opening an iterator loads and copies ICU's line-break rules, which costs far
// more than breaking a label. An animated text is a new string every frame, so
// one iterator per thread is kept and only gets new text.
UBreakIterator* line_breaker() {
    struct Closer {
        void operator()(UBreakIterator* breaker) const { ubrk_close(breaker); }
    };
    thread_local const std::unique_ptr<UBreakIterator, Closer> breaker = [] {
        UErrorCode status = U_ZERO_ERROR;
        UBreakIterator* opened = ubrk_open(UBRK_LINE, nullptr, nullptr, 0, &status);
        if (U_FAILURE(status) && opened) {
            ubrk_close(opened);
            opened = nullptr;
        }
        return std::unique_ptr<UBreakIterator, Closer>(opened);
    }();
    return breaker.get();
}

// Splits the paragraph into the wrapper's items (word / whitespace /
// newline) using UAX #14 break opportunities from ICU, so CJK, hyphens and
// zero-width spaces wrap exactly like a browser. Runs keep their own byte
// ranges: an item can carry chunks from several runs (inline code inside a
// word), and each chunk stays a view into its run's text.
std::vector<Item> tokenize(const std::vector<TextRun>& runs,
                           const std::vector<uint32_t>& run_base) {
    std::vector<Item> items;
    std::vector<Chunk> word;

    auto flush_word = [&] {
        if (word.empty()) return;
        Item item;
        item.kind = Item::Kind::Word;
        item.chunks = std::move(word);
        items.push_back(std::move(item));
        word.clear();
    };

    std::string joined;
    for (const TextRun& run : runs) joined += run.text;
    if (joined.empty()) return items;

    // Byte -> (run, run-local offset).
    std::vector<uint32_t> run_of(joined.size(), 0);
    std::vector<uint32_t> local_of(joined.size(), 0);
    for (size_t run = 0; run < runs.size(); ++run) {
        for (size_t i = 0; i < runs[run].text.size(); ++i) {
            run_of[run_base[run] + i] = uint32_t(run);
            local_of[run_base[run] + i] = uint32_t(i);
        }
    }

    // ICU break iterators read UTF-16; map their indices back to UTF-8 bytes.
    std::vector<bool> can_break(joined.size() + 1, false);
    {
        UErrorCode status = U_ZERO_ERROR;
        int32_t u16_len = 0;
        u_strFromUTF8(nullptr, 0, &u16_len, joined.data(), int32_t(joined.size()), &status);
        std::vector<UChar> u16(size_t(std::max(u16_len, 0)) + 1);
        status = U_ZERO_ERROR;
        u_strFromUTF8(u16.data(), u16_len + 1, nullptr, joined.data(), int32_t(joined.size()),
                      &status);
        if (U_SUCCESS(status)) {
            std::vector<int32_t> u16_to_u8(size_t(u16_len) + 1, 0);
            int32_t u8 = 0;
            for (int32_t i = 0; i < u16_len;) {
                u16_to_u8[size_t(i)] = u8;
                UChar32 c = 0;
                U16_GET(u16.data(), 0, i, u16_len, c);
                u8 += U8_LENGTH(c);
                i += U16_LENGTH(c);
            }
            u16_to_u8[size_t(u16_len)] = int32_t(joined.size());

            status = U_ZERO_ERROR;
            UBreakIterator* breaker = line_breaker();
            if (breaker) ubrk_setText(breaker, u16.data(), u16_len, &status);
            if (breaker && U_SUCCESS(status)) {
                for (int32_t pos = ubrk_first(breaker); pos != UBRK_DONE;
                     pos = ubrk_next(breaker)) {
                    can_break[size_t(u16_to_u8[size_t(pos)])] = true;
                }
            }
        }
    }

    for (size_t i = 0; i < joined.size();) {
        const char c = joined[i];
        if (c == '\r') {
            ++i;
            continue;
        }
        if (c == '\n') {
            flush_word();
            Item item;
            item.kind = Item::Kind::Newline;
            item.run = run_of[i];
            item.byte = run_base[item.run] + local_of[i];
            items.push_back(std::move(item));
            ++i;
            continue;
        }
        if (c == ' ' || c == '\t') {
            flush_word();
            // Keep every whitespace character with its own byte offset:
            // editable fields need one caret stop per typed space, and
            // collapsing them makes typed spaces vanish from the display.
            Item item;
            item.kind = Item::Kind::Space;
            item.run = run_of[i];
            item.byte = run_base[item.run] + local_of[i];
            items.push_back(std::move(item));
            ++i;
            continue;
        }

        if (!word.empty() && can_break[i]) flush_word();

        const uint32_t run = run_of[i];
        const uint32_t local = local_of[i];
        if (word.empty() || word.back().run != run ||
            word.back().offset + word.back().text.size() != local) {
            flush_word();
            Chunk chunk;
            chunk.text.push_back(c);
            chunk.run = run;
            chunk.offset = local;
            word.push_back(chunk);
        } else {
            Chunk& last = word.back();
            last.text.push_back(c);
        }
        ++i;
    }
    flush_word();
    return items;
}

// Width-independent itemization cache (the GPUI split: shaping/tokenizing
// is a function of text+font only; line breaking per width stays in
// layout_uncached). Tokenizing runs ICU break iteration, so repeating it
// for every candidate width a flex pass proposes dominated miss cost.
std::unordered_map<std::string, std::vector<Item>>& tokenize_cache() {
    static std::unordered_map<std::string, std::vector<Item>> cache;
    return cache;
}

const std::vector<Item>& tokenize_cached(const std::vector<TextRun>& runs,
                                         const std::vector<uint32_t>& run_base) {
    std::string key;
    key.reserve(64);
    auto num = [&key](uint64_t v) { key.append(reinterpret_cast<const char*>(&v), sizeof(v)); };
    num(runs.size());
    for (const TextRun& run : runs) {
        num(run.text.size());
        key.append(run.text);
    }
    auto& cache = tokenize_cache();
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    std::vector<Item> items = tokenize(runs, run_base);
    if (cache.size() >= 8192) {
        size_t remaining = cache.size() / 2;
        for (auto it = cache.begin(); remaining > 0 && it != cache.end();) {
            it = cache.erase(it);
            --remaining;
        }
    }
    auto [result, inserted] = cache.emplace(std::move(key), std::move(items));
    (void)inserted;
    return result->second;
}

} // namespace

namespace {

// True when the text has codepoints from RTL scripts (Hebrew, Arabic, and the
// presentation forms). Cheap pre-check so Latin lines never touch ubidi.
bool has_rtl(std::string_view text) {
    int32_t i = 0;
    const int32_t len = int32_t(text.size());
    while (i < len) {
        UChar32 cp = 0;
        U8_NEXT(text.data(), i, len, cp);
        if (cp < 0) return false;
        if ((cp >= 0x0590 && cp <= 0x08FF) || (cp >= 0xFB1D && cp <= 0xFDFF) ||
            (cp >= 0xFE70 && cp <= 0xFEFF)) {
            return true;
        }
    }
    return false;
}

// UBA reordering of one line's glyphs. The glyphs are stored in logical order
// with their logical byte offsets; ubidi gives the embedding levels and the
// glyphs are re-placed left to right in visual order (runs reversed per level,
// then reversed again for each descending level - rule L2).
void apply_bidi(Line& line, std::string_view text) {
    if (line.glyphs.empty() || !has_rtl(text)) return;

    UErrorCode status = U_ZERO_ERROR;
    int32_t u16_len = 0;
    u_strFromUTF8(nullptr, 0, &u16_len, text.data(), int32_t(text.size()), &status);
    std::vector<UChar> u16(size_t(std::max(u16_len, 0)) + 1);
    status = U_ZERO_ERROR;
    u_strFromUTF8(u16.data(), u16_len + 1, nullptr, text.data(), int32_t(text.size()), &status);
    if (U_FAILURE(status)) return;

    UBiDi* bidi = ubidi_openSized(u16_len, 0, &status);
    if (U_FAILURE(status) || !bidi) {
        if (bidi) ubidi_close(bidi);
        return;
    }
    ubidi_setPara(bidi, u16.data(), u16_len, UBIDI_DEFAULT_LTR, nullptr, &status);
    const UBiDiLevel* levels = U_SUCCESS(status) ? ubidi_getLevels(bidi, &status) : nullptr;
    if (U_FAILURE(status) || !levels) {
        ubidi_close(bidi);
        return;
    }

    // UTF-8 byte offset -> UTF-16 index (ubidi levels are per UTF-16 code unit).
    std::vector<int32_t> u8_to_u16(text.size() + 1, 0);
    {
        int32_t i8 = 0;
        int32_t i16 = 0;
        while (i8 < int32_t(text.size())) {
            u8_to_u16[size_t(i8)] = i16;
            UChar32 cp = 0;
            U8_NEXT(text.data(), i8, int32_t(text.size()), cp);
            i16 += cp < 0 ? 1 : U16_LENGTH(cp);
        }
        u8_to_u16[text.size()] = u16_len;
    }

    std::vector<uint8_t> glyph_level(line.glyphs.size(), 0);
    int max_level = 0;
    int min_odd = 255;
    for (size_t i = 0; i < line.glyphs.size(); ++i) {
        const uint32_t byte = std::min<uint32_t>(line.glyphs[i].byte, uint32_t(text.size()));
        const int32_t index16 = u8_to_u16[byte];
        const uint8_t level = index16 < u16_len ? levels[index16] : 0;
        glyph_level[i] = level;
        max_level = std::max(max_level, int(level));
        if (level & 1) min_odd = std::min(min_odd, int(level));
    }
    ubidi_close(bidi);
    if (max_level == 0) return;

    std::vector<size_t> order(line.glyphs.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    for (int level = max_level; level >= std::max(1, min_odd); --level) {
        size_t i = 0;
        while (i < order.size()) {
            if (glyph_level[order[i]] < level) {
                ++i;
                continue;
            }
            size_t j = i;
            while (j < order.size() && glyph_level[order[j]] >= level) ++j;
            std::reverse(order.begin() + ptrdiff_t(i), order.begin() + ptrdiff_t(j));
            i = j;
        }
    }

    std::vector<PlacedGlyph> visual;
    visual.reserve(order.size());
    float x = 0.0f;
    for (const size_t index : order) {
        PlacedGlyph glyph = line.glyphs[index];
        glyph.x = x;
        x += glyph.advance;
        visual.push_back(glyph);
    }
    line.glyphs = std::move(visual);
}

} // namespace

FontId resolve_run_font(FontId id, const TextProps& props, const TextRun* run);

// Width-independent prepared chunks: shaping each item's chunks is a
// function of (text, runs, font, size, letter spacing) only - the wrap
// width belongs to line breaking, which layout_uncached does per call
// from these. This is the GPUI split (shaped glyphs cached, wrapping
// separate) adapted to this layouter: resize/flex passes with new widths
// no longer re-shape or re-resolve fonts per chunk.
struct PreparedDoc {
    std::vector<std::vector<PreparedChunk>> per_item;
    std::vector<float> item_widths;
};

std::pair<std::vector<PreparedChunk>, float> prepare_item_chunks(
    const Item& item, FontId id, const TextProps& props,
    const std::vector<TextRun>& runs, float px, float letter_spacing) {
    std::vector<PreparedChunk> prepared;
    prepared.reserve(item.chunks.size());
    float total = 0.0f;
    for (const Chunk& chunk : item.chunks) {
        PreparedChunk pc;
        pc.run = chunk.run;
        pc.offset = chunk.offset;
        const TextRun* run = chunk.run < runs.size() ? &runs[chunk.run] : nullptr;
        const FontId run_id = resolve_run_font(id, props, run);
        const float run_weight =
            font_weight_value(run ? run->weight : props.weight,
                              run ? run->weight_num : props.weight_num);
        pc.shaped = shape(run_id, px, chunk.text, run_weight);
        // Glyphs shaped by a resolved family face must rasterize from
        // that face, not from the node's default font: stamp the run
        // font onto glyphs the shaper marked as "primary". Always stamp:
        // layout() already resolved `id`, so comparing against it would
        // miss the family substitution entirely.
        for (ShapedGlyph& g : pc.shaped.glyphs) {
            if (g.font == kInvalidFont) g.font = run_id;
        }
        pc.width = pc.shaped.width;
        if (letter_spacing != 0.0f && pc.shaped.glyphs.size() > 1) {
            pc.width += letter_spacing * float(pc.shaped.glyphs.size() - 1);
        }
        total += pc.width;
        prepared.push_back(std::move(pc));
    }
    return {std::move(prepared), total};
}

const PreparedDoc& prepared_doc_cached(const std::vector<Item>& items,
                                       const std::vector<TextRun>& runs, FontId id,
                                       const TextProps& props, float px,
                                       float letter_spacing) {
    static std::unordered_map<std::string, PreparedDoc> cache;
    std::string key;
    key.reserve(96);
    auto num = [&key](uint64_t v) { key.append(reinterpret_cast<const char*>(&v), sizeof(v)); };
    num(runs.size());
    for (const TextRun& run : runs) {
        num(run.text.size());
        key.append(run.text);
        num(uint64_t(run.weight));
        num(std::bit_cast<uint32_t>(run.weight_num));
        num(run.italic ? 1 : 0);
        num(run.font_family.size());
        key.append(run.font_family);
    }
    num(uint64_t(id));
    num(uint64_t(props.weight));
    num(std::bit_cast<uint32_t>(props.weight_num));
    const uint32_t px_bits = std::bit_cast<uint32_t>(px);
    num(px_bits);
    const uint32_t ls_bits = std::bit_cast<uint32_t>(letter_spacing);
    num(ls_bits);
    num(props.font_family.size());
    key.append(props.font_family);
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    PreparedDoc doc;
    doc.per_item.reserve(items.size());
    doc.item_widths.reserve(items.size());
    for (const Item& item : items) {
        if (item.kind == Item::Kind::Word) {
            auto [prepared, total] =
                prepare_item_chunks(item, id, props, runs, px, letter_spacing);
            doc.per_item.push_back(std::move(prepared));
            doc.item_widths.push_back(total);
        } else {
            doc.per_item.emplace_back();
            doc.item_widths.push_back(0.0f);
        }
    }
    if (cache.size() >= 4096) {
        size_t remaining = cache.size() / 2;
        for (auto it = cache.begin(); remaining > 0 && it != cache.end();) {
            it = cache.erase(it);
            --remaining;
        }
    }
    auto [result, inserted] = cache.emplace(std::move(key), std::move(doc));
    (void)inserted;
    return result->second;
}

namespace {

// ── Cell mode (terminals) ────────────────────────────────────────────────────
// A terminal grid is not a paragraph: every cluster starts at an exact column
// and wide clusters occupy two. The rules mirror libvterm 0.3.3 (the parser
// the terminal component vendors), so the text drawn here lands on the same
// columns the screen buffer reserved:
//   · combining marks / format chars (Mn, Me, Cf, ZWJ, VS) are zero width;
//   · East Asian Wide/Fullwidth and Emoji_Presentation are two columns;
//   · everything else (including East Asian Ambiguous) is one;
//   · a one-column cluster containing VS16 becomes two (TR51).
bool cell_zero_width(UChar32 cp) {
    const int8_t category = u_charType(cp);
    if (category == U_NON_SPACING_MARK || category == U_ENCLOSING_MARK ||
        (category == U_FORMAT_CHAR && cp != 0x00AD)) {
        // libvterm's table excludes the soft hyphen (U+00AD), which it treats
        // as a normal one-column character; match that or a line containing
        // one shifts a column.
        return true;
    }
    if (cp >= 0x1160 && cp <= 0x11FF) return true;
    if (cp >= 0x200B && cp <= 0x200F) return true;
    if (cp >= 0xFE00 && cp <= 0xFE0F) return true;
    if (cp >= 0xE0100 && cp <= 0xE01EF) return true;
    return false;
}

int cell_columns(UChar32 cp) {
    if (cp <= 0) return 0;
    if (cell_zero_width(cp)) return 0;
    const int8_t category = u_charType(cp);
    if (category == U_CONTROL_CHAR || category == U_LINE_SEPARATOR ||
        category == U_PARAGRAPH_SEPARATOR) {
        return 0;
    }
    const int32_t width = u_getIntPropertyValue(cp, UCHAR_EAST_ASIAN_WIDTH);
    if (width == U_EA_WIDE || width == U_EA_FULLWIDTH) return 2;
    if (u_hasBinaryProperty(cp, UCHAR_EMOJI_PRESENTATION)) return 2;
    return 1;
}

} // namespace

Layout layout_cells_uncached(FontId id, const TextProps& props, std::string_view utf8) {
    Layout out;
    if (id == kInvalidFont) return out;

    const std::vector<TextRun>* runs = &props.runs;
    std::vector<TextRun> fallback;
    if (runs->empty()) {
        if (utf8.empty()) return out;
        TextRun run;
        run.text.assign(utf8);
        run.weight = props.weight;
        run.weight_num = props.weight_num;
        fallback.push_back(std::move(run));
        runs = &fallback;
    }

    std::vector<uint32_t> run_base(runs->size() + 1, 0);
    for (size_t i = 0; i < runs->size(); ++i) {
        run_base[i + 1] = run_base[i] + uint32_t((*runs)[i].text.size());
    }
    out.text_length = run_base.back();

    const float px = props.size > 0.0f ? props.size : 15.0f;
    const FontMetrics fm = font_metrics(id, px);
    const float line_h = px * (props.line_height > 0.0f ? props.line_height : 1.3f);
    const float cell_w = props.cell_width;
    out.line_height = line_h;

    Line current;
    current.baseline = fm.ascent;
    uint32_t line_start = 0;
    float column = 0.0f;

    auto finish_line = [&](uint32_t end_byte) {
        current.width = column * cell_w;
        current.start = line_start;
        current.end = end_byte;
        out.lines.push_back(std::move(current));
        current = Line{};
        current.baseline = fm.ascent;
        line_start = end_byte;
        column = 0.0f;
    };

    for (size_t run_index = 0; run_index < runs->size(); ++run_index) {
        const TextRun& run = (*runs)[run_index];
        if (run.text.empty()) continue;
        const FontId run_id = resolve_run_font(id, props, &run);
        const float run_weight = font_weight_value(run.weight, run.weight_num);
        const ShapedRun shaped = shape_cells(run_id, px, run.text, run_weight);

        size_t glyph_index = 0;
        const int32_t length = int32_t(run.text.size());
        int32_t i = 0;
        while (i < length) {
            if (run.text[size_t(i)] == '\n') {
                finish_line(run_base[run_index] + uint32_t(i + 1));
                ++i;
                continue;
            }

            const int32_t start = i;
            UChar32 cp = 0;
            U8_NEXT(run.text.data(), i, length, cp);
            int columns = cell_columns(cp);
            bool emoji_presentation = cp == 0xFE0F;

            // A cell owns its base plus every zero-width codepoint that follows
            // it (combining marks, variation selectors, ZWJ). A following
            // visible codepoint starts the next cell, exactly like libvterm.
            while (i < length) {
                int32_t probe = i;
                UChar32 next = 0;
                U8_NEXT(run.text.data(), probe, length, next);
                if (!cell_zero_width(next)) break;
                if (next == 0xFE0F) emoji_presentation = true;
                i = probe;
            }
            if (columns == 1 && emoji_presentation) columns = 2;
            const int32_t end = i;

            size_t first_glyph = glyph_index;
            while (glyph_index < shaped.glyphs.size() &&
                   int32_t(shaped.glyphs[glyph_index].cluster) < end) {
                ++glyph_index;
            }

            const float x = column * cell_w;
            if (glyph_index > first_glyph) {
                const float base_x = shaped.glyphs[first_glyph].x;
                for (size_t g = first_glyph; g < glyph_index; ++g) {
                    const ShapedGlyph& glyph = shaped.glyphs[g];
                    current.glyphs.push_back(
                        PlacedGlyph{glyph.glyph, x + (glyph.x - base_x), glyph.advance,
                                    uint32_t(run_index),
                                    run_base[run_index] + uint32_t(start), glyph.font});
                }
            }

            const float span_w = float(columns) * cell_w;
            if (span_w > 0.0f) {
                const uint32_t run_u = uint32_t(run_index);
                if (!current.spans.empty() && current.spans.back().run == run_u &&
                    std::fabs((current.spans.back().x + current.spans.back().width) - x) <
                        0.01f) {
                    current.spans.back().width += span_w;
                } else {
                    current.spans.push_back(LineSpan{x, span_w, run_u});
                }
            }
            column += float(columns);
        }
    }

    if (!current.glyphs.empty() || out.lines.empty()) finish_line(out.text_length);

    float max_line = 0.0f;
    for (const auto& line : out.lines) max_line = std::max(max_line, line.width);
    out.width = max_line;
    out.height = float(out.lines.size()) * line_h;
    return out;
}

Layout layout_uncached(FontId id, const TextProps& props, std::string_view utf8,
                       float max_width) {
    if (props.cell_width > 0.0f) return layout_cells_uncached(id, props, utf8);

    Layout out;
    if (id == kInvalidFont) return out;

    // CSS text-wrap:balance. Greedy wrapping fills line 1 as far as it can;
    // balance narrows the wrap width to the smallest one that keeps the same
    // line count, which equalizes the lines (Wise uses it on display headings).
    if (props.wrap == TextWrap::Balance && max_width > 0.0f && props.line_clamp == 0) {
        TextProps probe = props;
        probe.wrap = TextWrap::Wrap;
        Layout greedy = layout(id, probe, utf8, max_width);
        if (greedy.lines.size() > 1) {
            float lo = 0.0f;
            float hi = max_width;
            for (int step = 0; step < 16; ++step) {
                const float mid = (lo + hi) * 0.5f;
                Layout trial = layout(id, probe, utf8, mid);
                if (trial.lines.size() <= greedy.lines.size()) hi = mid;
                else lo = mid;
            }
            return layout(id, probe, utf8, hi);
        }
        return greedy;
    }

    const std::vector<TextRun>* runs = &props.runs;
    std::vector<TextRun> fallback;
    if (runs->empty()) {
        if (utf8.empty()) return out;
        TextRun run;
        run.text.assign(utf8);
        run.weight = props.weight;
        run.weight_num = props.weight_num;
        fallback.push_back(std::move(run));
        runs = &fallback;
    }

    // Selection offsets are visual: they run across every rich-text fragment,
    // not per fragment. This keeps line 2+ selectable after a markdown run ends.
    std::vector<uint32_t> run_base(runs->size() + 1, 0);
    for (size_t i = 0; i < runs->size(); ++i) {
        run_base[i + 1] = run_base[i] + uint32_t((*runs)[i].text.size());
    }
    out.text_length = run_base.back();

    const float px = props.size > 0.0f ? props.size : 15.0f;
    const FontMetrics fm = font_metrics(id, px);
    const float line_h = px * (props.line_height > 0.0f ? props.line_height : 1.3f);
    out.line_height = line_h;

    const bool single_line = props.wrap != TextWrap::Wrap || max_width <= 0.0f;
    const int max_lines = props.line_clamp > 0 ? props.line_clamp : (single_line ? 1 : 4096);
    const bool want_ellipsis = props.wrap == TextWrap::Ellipsis || props.line_clamp > 0;

    const float base_weight = font_weight_value(props.weight, props.weight_num);
    const ShapedRun space_shaped = shape(id, px, " ", base_weight);
    const float ellipsis_w = shape(id, px, kEllipsis, base_weight).width;
    const float letter_spacing = props.letter_spacing;

    auto make_line = [&] {
        Line line;
        line.baseline = fm.ascent;
        return line;
    };

    Line current = make_line();
    uint32_t line_start = 0;
    float pen = 0.0f;
    bool first_word = true;
    bool truncated = false;

    auto add_span = [&](float x, float width, uint32_t run) {
        if (width <= 0.0f) return;
        if (!current.spans.empty() && current.spans.back().run == run &&
            std::fabs((current.spans.back().x + current.spans.back().width) - x) < 0.01f) {
            current.spans.back().width += width;
            return;
        }
        current.spans.push_back(LineSpan{x, width, run});
    };

    auto finish_line = [&](uint32_t end_byte) {
        current.width = pen;
        current.start = line_start;
        current.end = end_byte;
        apply_bidi(current, utf8);
        out.lines.push_back(std::move(current));
        current = make_line();
        line_start = end_byte;
        pen = 0.0f;
        first_word = true;
    };


    auto place_prepared = [&](const std::vector<PreparedChunk>& prepared) {
        for (const PreparedChunk& pc : prepared) {
            const size_t count = pc.shaped.glyphs.size();
            for (size_t gi = 0; gi < count; ++gi) {
                const ShapedGlyph& g = pc.shaped.glyphs[gi];
                const float add = g.advance + (gi + 1 < count ? letter_spacing : 0.0f);
                const float x = pen;
                current.glyphs.push_back(PlacedGlyph{g.glyph, pen, g.advance, pc.run,
                                                   run_base[pc.run] + pc.offset + g.cluster,
                                                   g.font});
                pen += add;
                add_span(x, add, pc.run);
            }
        }
    };

    auto break_word = [&](const std::vector<PreparedChunk>& prepared) {
        for (const PreparedChunk& pc : prepared) {
            const size_t count = pc.shaped.glyphs.size();
            for (size_t gi = 0; gi < count; ++gi) {
                const ShapedGlyph& g = pc.shaped.glyphs[gi];
                const float add = g.advance + (gi + 1 < count ? letter_spacing : 0.0f);
                if (!single_line && pen + add > max_width + kFitEpsilon && !current.glyphs.empty()) {
                    // Una palabra mas ancha que la linea se corta por glifos,
                    // pero nunca mas alla del clamp: la ultima linea permitida
                    // se queda con lo que entra y los tres puntos.
                    if (int(out.lines.size()) + 1 >= max_lines) {
                        truncated = true;
                        return;
                    }
                    finish_line(run_base[pc.run] + pc.offset + g.cluster);
                }
                const float x = pen;
                current.glyphs.push_back(PlacedGlyph{g.glyph, pen, g.advance, pc.run,
                                                   run_base[pc.run] + pc.offset + g.cluster,
                                                   g.font});
                pen += add;
                add_span(x, add, pc.run);
            }
        }
        first_word = false;
    };

    const std::vector<Item>& items = tokenize_cached(*runs, run_base);
    const PreparedDoc& prepared_doc =
        prepared_doc_cached(items, *runs, id, props, px, letter_spacing);
    for (size_t item_index = 0; item_index < items.size(); ++item_index) {
        const Item& item = items[item_index];
        if (item.kind == Item::Kind::Newline) {
            finish_line(item.byte + 1u);
            continue;
        }

        if (item.kind == Item::Kind::Space) {
            // Place a real glyph so the byte is selectable and the caret has a
            // stop. Whitespace at a wrap boundary moves to the next line.
            if (space_shaped.glyphs.empty()) continue;
            const ShapedGlyph& g = space_shaped.glyphs.front();
            const float add = g.advance;
            if (!single_line && pen + add > max_width + kFitEpsilon && !current.glyphs.empty()) {
                finish_line(item.byte);
            }
            const float x = pen;
            current.glyphs.push_back(PlacedGlyph{g.glyph, pen, add, item.run, item.byte, g.font});
            pen += add;
            add_span(x, add, item.run);
            continue;
        }

        const std::vector<PreparedChunk>& prepared = prepared_doc.per_item[item_index];
        const float advance = prepared_doc.item_widths[item_index];
        const bool fits = single_line || (pen + advance) <= max_width + kFitEpsilon;

        if (!fits) {
            // A single word wider than the line: break it by glyph so it can
            // never overflow the box.
            if (first_word && advance > max_width + kFitEpsilon) {
                break_word(prepared);
                // Si el corte choco con el clamp no queda nada mas que poner.
                if (truncated) break;
                continue;
            }
            if (int(out.lines.size()) + 1 >= max_lines) {
                truncated = true;
                break;
            }
            uint32_t next_byte = out.text_length;
            if (!prepared.empty()) {
                next_byte = run_base[prepared.front().run] + prepared.front().offset;
            }
            finish_line(next_byte);
        }

        place_prepared(prepared);
        first_word = false;
    }

    if (!current.glyphs.empty() || out.lines.empty()) finish_line(out.text_length);

    const bool overflows = max_width > 0.0f && out.lines.size() == 1 &&
                           out.lines[0].width > max_width + kFitEpsilon;
    if (want_ellipsis && !truncated && overflows) truncated = true;
    if (want_ellipsis && !truncated && out.lines.size() > size_t(max_lines)) truncated = true;

    if (want_ellipsis && truncated && !out.lines.empty() && max_width > 0.0f) {
        Line& line = out.lines.back();
        float width = line.width;
        if (line.glyphs.empty()) width = 0.0f;

        while (!line.glyphs.empty()) {
            const float end = line.glyphs.back().x + line.glyphs.back().advance;
            if (end + ellipsis_w <= max_width) break;
            line.glyphs.pop_back();
            width = line.glyphs.empty() ? 0.0f : line.glyphs.back().x + line.glyphs.back().advance;
        }
        if (line.glyphs.empty()) width = 0.0f;

        // Keep decorations inside the trimmed line.
        for (LineSpan& span : line.spans) {
            if (span.x >= width) {
                span.width = 0.0f;
            } else if (span.x + span.width > width) {
                span.width = width - span.x;
            }
        }
        line.spans.erase(std::remove_if(line.spans.begin(), line.spans.end(),
                                        [](const LineSpan& span) { return span.width <= 0.0f; }),
                         line.spans.end());

        const ShapedRun dots = shape(id, px, kEllipsis,
                                     font_weight_value(props.weight, props.weight_num));
        float x = width;
        uint32_t run_index = 0;
        for (const auto& g : dots.glyphs) {
            line.glyphs.push_back(PlacedGlyph{g.glyph, x, g.advance, run_index, 0, g.font});
            x += g.advance;
        }
        line.width = x;
    }

    float max_line = 0.0f;
    for (const auto& line : out.lines) max_line = std::max(max_line, line.width);
    out.width = max_line;
    out.height = float(out.lines.size()) * line_h;
    return out;
}

namespace {

// Content-keyed layout cache: shaping is the expensive part of every rebuild
// (the layout pass measures every text node), and identical inputs recur
// constantly across frames. Bounded like the renderer's own cache.
std::string layout_cache_key(FontId id, const TextProps& props, std::string_view utf8,
                             float max_width) {
    std::string key;
    key.reserve(128 + utf8.size());
    auto num = [&key](uint64_t v) { key.append(reinterpret_cast<const char*>(&v), sizeof(v)); };
    auto flt = [&](float f) { num(std::bit_cast<uint32_t>(f)); };
    num(id);
    flt(props.size);
    num(uint64_t(props.weight));
    flt(props.weight_num);
    flt(props.line_height);
    flt(props.letter_spacing);
    flt(props.cell_width);
    num(uint64_t(props.align));
    num(uint64_t(props.wrap));
    num(uint64_t(props.line_clamp));
    num(props.markdown ? 1 : 0);
    flt(max_width);
    num(props.runs.size());
    for (const TextRun& run : props.runs) {
        key.append(run.text);
        num(uint64_t(run.weight));
        flt(run.weight_num);
        num(run.italic ? 1 : 0);
        num(run.underline ? 1 : 0);
        num(run.strikethrough ? 1 : 0);
        num(run.code ? 1 : 0);
        num(run.link ? 1 : 0);
        num(run.image ? 1 : 0);
        num(run.chip ? 1 : 0);
        num(uint64_t(run.chip_color.r) << 24 | uint64_t(run.chip_color.g) << 16 |
                uint64_t(run.chip_color.b) << 8 | uint64_t(run.chip_color.a));
        num(uint64_t(run.color.r) << 24 | uint64_t(run.color.g) << 16 |
                uint64_t(run.color.b) << 8 | uint64_t(run.color.a));
        num(uint64_t(run.background.r) << 24 | uint64_t(run.background.g) << 16 |
                uint64_t(run.background.b) << 8 | uint64_t(run.background.a));
        flt(run.background_radius);
        key.append(run.href);
        num(run.font_family.size());
        key.append(run.font_family);
    }
    key.append(utf8);
    return key;
}

std::unordered_map<std::string, Layout>& layout_cache() {
    static std::unordered_map<std::string, Layout> cache;
    return cache;
}

} // namespace


FontId resolve_run_font(FontId id, const TextProps& props, const TextRun* run) {
    const float precise = run ? font_weight_value(run->weight, run->weight_num)
                              : font_weight_value(props.weight, props.weight_num);
    const int weight = int(std::lround(precise));
    const bool italic = run ? run->italic : false;
    const std::string_view family =
        run && !run->font_family.empty() ? std::string_view(run->font_family)
                                         : std::string_view(props.font_family);
    const FontId found = font_for_family_or_default(family, weight, italic);
    return found != kInvalidFont ? found : id;
}


const Layout& layout(FontId id, const TextProps& props, std::string_view utf8,
                     float max_width) {
    const FontId requested = id;
    id = resolve_run_font(id, props, nullptr);
    auto& cache = layout_cache();
    std::string key = layout_cache_key(id, props, utf8, max_width);
    if (auto found = cache.find(key); found != cache.end()) return found->second;
    Layout result = layout_uncached(id, props, utf8, max_width);
    // Glyphs the shaper marked as "primary" (family-resolved base face,
    // including the placed space glyph) must rasterize from that face, not
    // from the node's default font.
    if (id != requested) {
        for (Line& line : result.lines) {
            for (PlacedGlyph& glyph : line.glyphs) {
                if (glyph.font == kInvalidFont) glyph.font = id;
            }
        }
    }
    // Evict half instead of clearing all: the working set (every label at
    // every measure-pass width) exceeds any small cap, and a full clear
    // turns the next frame into a re-shape-everything frame.
    if (cache.size() >= 16384) {
        size_t remaining = cache.size() / 2;
        for (auto it = cache.begin(); remaining > 0 && it != cache.end();) {
            it = cache.erase(it);
            --remaining;
        }
    }
    auto [it, inserted] = cache.emplace(std::move(key), std::move(result));
    (void)inserted;
    return it->second;
}

Metrics measure(FontId id, const TextProps& props, std::string_view utf8, float max_width) {
    const auto start = std::chrono::steady_clock::now();
    const Layout& result = layout(id, props, utf8, max_width);
    bench::counters().text_ms +=
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    ++bench::counters().text_calls;
    Metrics m;
    m.width = result.width;
    m.height = result.height;
    m.lines = int(result.lines.size());
    return m;
}

CaretPosition caret_position(const Layout& result, uint32_t byte) {
    CaretPosition out;
    if (result.lines.empty()) return out;

    size_t index = result.lines.size() - 1;
    for (size_t i = 0; i < result.lines.size(); ++i) {
        if (byte < result.lines[i].end || i + 1 == result.lines.size()) {
            index = i;
            break;
        }
    }

    const Line& line = result.lines[index];
    float x = line.width;
    for (const PlacedGlyph& glyph : line.glyphs) {
        if (glyph.byte >= byte) {
            x = glyph.x;
            break;
        }
    }
    out.line = index;
    out.x = x;
    out.y = float(index) * result.line_height;
    return out;
}

float caret_x(const Layout& result, uint32_t byte) {
    for (const Line& line : result.lines) {
        for (const PlacedGlyph& glyph : line.glyphs) {
            if (glyph.byte >= byte) return glyph.x;
        }
    }
    if (result.lines.empty()) return 0.0f;
    return result.lines.back().width;
}

uint32_t caret_at(FontId id, const TextProps& props, std::string_view utf8, float max_width,
                  float x, float y) {
    const Layout result = layout(id, props, utf8, max_width);
    if (result.lines.empty()) return 0;

    size_t index = 0;
    if (y > 0.0f && result.line_height > 0.0f) {
        index = size_t(y / result.line_height);
        if (index >= result.lines.size()) index = result.lines.size() - 1;
    }

    const Line& line = result.lines[index];
    // `x` is relative to the text box; centered/end-aligned lines start at an
    // offset inside it. Without subtracting it, clicks on a centered title map
    // past the end of the line and produce an empty selection.
    float line_x = x;
    if (props.align == TextAlign::Center) {
        line_x -= std::max(0.0f, (max_width - line.width) * 0.5f);
    } else if (props.align == TextAlign::End) {
        line_x -= std::max(0.0f, max_width - line.width);
    }
    for (const PlacedGlyph& glyph : line.glyphs) {
        if (line_x < glyph.x + glyph.advance * 0.5f) return glyph.byte;
    }

    // End of this visual line: the first cluster of the next line. For the
    // final line this is the end of the source text.
    if (index + 1 < result.lines.size() && !result.lines[index + 1].glyphs.empty()) {
        return result.lines[index + 1].glyphs.front().byte;
    }
    return result.text_length;
}

TextProps props_from_style(const Style& style, float resolved_size, std::string_view utf8) {
    TextProps props;
    props.value.assign(utf8);
    props.size = resolved_size > 0.0f ? resolved_size : 15.0f;
    props.weight = style.font_weight;
    props.weight_num = style.font_weight_num;
    props.font_family = style.font_family;
    props.line_height = style.line_height > 0.0f ? style.line_height : 1.3f;
    props.letter_spacing = style.letter_spacing;
    props.cell_width = style.cell_width;
    props.align = style.text_align;
    props.wrap = style.text_wrap;
    props.line_clamp = style.line_clamp;
    return props;
}

} // namespace bamboo::txt

namespace bamboo {

float measure_text_width(std::string_view text, float size, FontWeight weight) {
    Style style;
    style.font_weight = weight;
    txt::TextProps props = txt::props_from_style(style, size, text);
    return txt::layout(txt::default_font(), props, text, 1.0e9f).width;
}

} // namespace bamboo
