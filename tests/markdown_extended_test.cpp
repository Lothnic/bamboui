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

// Extended markdown suite: exact offsets/tabs, tables, details, entities,
// Unicode, frontmatter, extensions, streaming differential, editing
// transactions, export/search/security and P2 extensions.

#include "markdown_test_util.hpp"

#include <bamboo/components/markdown/MarkdownApi.hpp>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace {

using namespace bamboo;
using namespace bamboo::markdown;

std::vector<BlockKind> top_kinds(const Document& doc) {
    std::vector<BlockKind> kinds;
    for (const Block& b : doc.blocks) kinds.push_back(b.kind);
    return kinds;
}

const Block* find_top(const Document& doc, BlockKind kind) {
    for (const Block& b : doc.blocks) {
        if (b.kind == kind) return &b;
    }
    return nullptr;
}

bool doc_equal_for_stream(const Document& a, const Document& b) {
    if (a.blocks.size() != b.blocks.size()) return false;
    if (a.plain_text() != b.plain_text()) return false;
    if (a.properties != b.properties) return false;
    if (a.footnotes.size() != b.footnotes.size()) return false;
    for (size_t i = 0; i < a.footnotes.size(); ++i) {
        if (a.footnotes[i].label != b.footnotes[i].label ||
            a.footnotes[i].number != b.footnotes[i].number) return false;
        Document fa, fb;
        fa.blocks = a.footnotes[i].blocks;
        fb.blocks = b.footnotes[i].blocks;
        if (fa.plain_text() != fb.plain_text()) return false;
    }
    const auto ha = a.headings();
    const auto hb = b.headings();
    if (ha.size() != hb.size()) return false;
    for (size_t i = 0; i < ha.size(); ++i) {
        if (ha[i].level != hb[i].level || ha[i].text != hb[i].text || ha[i].id != hb[i].id) {
            return false;
        }
    }
    for (size_t i = 0; i < a.blocks.size(); ++i) {
        if (a.blocks[i].kind != b.blocks[i].kind ||
            a.blocks[i].range.begin != b.blocks[i].range.begin ||
            a.blocks[i].range.end != b.blocks[i].range.end) return false;
    }
    return true;
}

} // namespace

int main() {
    using namespace bamboo::markdown;
    using mdtest::TestUi;
    using mdtest::check;
    using mdtest::raw_slice;
    using mdtest::contains;

    // ── Exact offsets / tabs ────────────────────────────────────────────────
    {
        std::string src = "-\t[ ] item\n";
        Document doc = parse(src);
        check(doc.blocks.size() == 1 &&
                  doc.blocks[0].kind == BlockKind::List &&
                  doc.blocks[0].children.size() == 1,
              "tab task list parses");
        if (!doc.blocks.empty() && !doc.blocks[0].children.empty()) {
            const Block& item = doc.blocks[0].children[0];
            check(item.task == 0 && item.task_offset == 3, "tab task offset is exact");
            std::string mutated = src;
            check(toggle_task(mutated, item.task_offset, true) && mutated == "-\t[x] item\n",
                  "toggle_task works after leading tab");
            check(!item.children.empty() &&
                      raw_slice(src, item.children[0].range) == "item",
                  "tab list item paragraph range is exact");
        }
    }
    {
        std::string src = "```\n\ta\tb\n```\n";
        Document doc = parse(src);
        check(doc.blocks.size() == 1 && doc.blocks[0].kind == BlockKind::CodeBlock,
              "tabbed fenced code parses");
        if (!doc.blocks.empty()) {
            check(doc.blocks[0].text == "\ta\tb", "tabs inside fenced code stay intact");
            check(raw_slice(src, doc.blocks[0].range) == "```\n\ta\tb\n```",
                  "fence source range is exact with tabs");
        }
    }
    {
        std::string src = "  hello **bold**\n";
        Document doc = parse(src);
        check(doc.blocks.size() == 1 && doc.blocks[0].kind == BlockKind::Paragraph,
              "indented paragraph parses");
        if (!doc.blocks.empty()) {
            check(!doc.blocks[0].inlines.empty() &&
                      raw_slice(src, doc.blocks[0].inlines[0].range) == "hello ",
                  "paragraph text offset is exact after leading spaces");
            bool found_bold = false;
            for (const Inline& in : doc.blocks[0].inlines) {
                if (in.kind == InlineKind::Strong) {
                    found_bold = true;
                    check(raw_slice(src, in.range) == "**bold**",
                          "strong inline range is exact");
                }
            }
            check(found_bold, "strong inline present");
        }
    }
    {
        std::string src = "#\tHeading\n";
        Document doc = parse(src);
        check(doc.blocks.size() == 1 && doc.blocks[0].kind == BlockKind::Heading &&
                  doc.blocks[0].inlines.size() == 1 &&
                  raw_slice(src, doc.blocks[0].inlines[0].range) == "Heading",
              "heading body offset is exact after tab");
    }
    {
        std::string src = "# Title {#custom-id .cls1 .cls2}\n";
        Document doc = parse(src);
        check(doc.blocks.size() == 1 && doc.blocks[0].kind == BlockKind::Heading &&
                  doc.blocks[0].id == "custom-id" &&
                  doc.blocks[0].classes.size() == 2 &&
                  plain_text(doc.blocks[0].inlines) == "Title",
              "heading attributes parse id and classes");
    }
    {
        std::string src = "Paragraph text ^my-block\n";
        Document doc = parse(src);
        check(doc.blocks.size() == 1 && doc.blocks[0].kind == BlockKind::Paragraph &&
                  doc.blocks[0].block_id == "my-block" &&
                  doc.blocks[0].text == "Paragraph text",
              "trailing block id is stripped and stored");
    }

    {
        std::string src = "- a\n\tcontinuation **bold**\n";
        Document doc = parse(src);
        check(doc.blocks.size() == 1 && !doc.blocks[0].children.empty() &&
                  !doc.blocks[0].children[0].children.empty(),
              "tab continuation inside list parses");
        if (!doc.blocks.empty() && !doc.blocks[0].children.empty() &&
            !doc.blocks[0].children[0].children.empty()) {
            const Block& p = doc.blocks[0].children[0].children[0];
            check(p.text == "a\ncontinuation **bold**",
                  "tab continuation text is clean");
            bool strong_exact = false;
            for (const Inline& in : p.inlines) {
                if (in.kind == InlineKind::Strong &&
                    raw_slice(src, in.range) == "**bold**") {
                    strong_exact = true;
                }
            }
            check(strong_exact, "inline offsets stay exact after tab continuation");
        }
    }

    // ── Tables: code spans, escapes, ranges, missing/extra cells ────────────
    {
        std::string src =
            "| ``a|b`` | x |\n"
            "| --- | :--: |\n"
            "| a \\| b | a \\| b |\n"
            "| only |\n"
            "| extra1 | extra2 | extra3 |\n";
        Document doc = parse(src);
        check(doc.blocks.size() == 1 && doc.blocks[0].kind == BlockKind::Table,
              "robust table parses");
        if (!doc.blocks.empty() && doc.blocks[0].kind == BlockKind::Table) {
            const Block& t = doc.blocks[0];
            check(t.aligns.size() == 2 && t.aligns[0] == markdown::Align::None &&
                      t.aligns[1] == markdown::Align::Center,
                  "table alignment parses");
            check(t.rows.size() == 4, "table rows include missing/extra rows");
            if (t.rows.size() == 4) {
                check(plain_text(t.rows[0][0].content) == "a|b",
                      "table code span with pipe stays one cell");
                check(raw_slice(src, t.rows[0][0].range) == "``a|b``",
                      "table cell range is exact for code span");
                check(plain_text(t.rows[1][0].content) == "a | b",
                      "escaped pipe decodes in table cell");
                check(raw_slice(src, t.rows[1][0].range) == "a \\| b",
                      "table cell range includes escaped pipe");
                check(t.rows[1][0].range.begin != t.rows[1][1].range.begin &&
                          raw_slice(src, t.rows[1][1].range) == "a \\| b",
                      "repeated table cells get distinct exact ranges");
                check(t.rows[2].size() == 2 && plain_text(t.rows[2][1].content).empty(),
                      "missing table cells are padded");
                check(t.rows[3].size() == 2 &&
                          plain_text(t.rows[3][0].content) == "extra1" &&
                          plain_text(t.rows[3][1].content) == "extra2",
                      "extra table cells are truncated to column count");
            }
        }
        check(parse("| a | b |\n| --- | --- |\n| 1 | 2 |\nTable: Caption\n").blocks[0]
                      .caption == "Caption",
              "table caption parses");
    }

    // ── Lists ───────────────────────────────────────────────────────────────
    {
        Document doc = parse("0. zero\n1. one\n");
        check(doc.blocks.size() == 1 && doc.blocks[0].kind == BlockKind::List &&
                  doc.blocks[0].ordered && doc.blocks[0].start == 0 &&
                  doc.blocks[0].children.size() == 2,
              "ordered list start=0 parses");
        Document big = parse("123456789. item\n");
        check(big.blocks.size() == 1 && big.blocks[0].start == 123456789,
              "large ordered marker parses");
        TestUi ui;
        Frame frame;
        frame.begin(600.0f, 400.0f, 1);
        detail::set_frame(&frame);
        ViewProps p;
        p.source = "0. zero\n1. one\n";
        p.key = "list0";
        Element root = view(ui, p);
        std::string text;
        mdtest::gather_text(frame, root.id(), text);
        check(mdtest::contains(text, "0.") && mdtest::contains(text, "1."),
              "ordered list start=0 renders 0");
        detail::set_frame(nullptr);
    }
    {
        TestUi ui;
        Frame frame;
        frame.begin(500.0f, 400.0f, 2);
        detail::set_frame(&frame);
        ViewProps p;
        p.source = "- a\n  - b\n    - c\n";
        p.key = "cycle";
        Element root = view(ui, p);
        std::string text;
        mdtest::gather_text(frame, root.id(), text);
        check(mdtest::contains(text, "\u2022") && mdtest::contains(text, "\u25E6") &&
                  mdtest::contains(text, "\u25AA"),
              "bullet markers cycle by nesting level");
        detail::set_frame(nullptr);
    }

    // ── Details parser ──────────────────────────────────────────────────────
    {
        Document doc = parse(
            "<DETAILS OPEN class=\"x\">\n"
            "<SUMMARY>Same</SUMMARY>Body on same line\n"
            "</DETAILS>\n");
        check(doc.blocks.size() == 1 && doc.blocks[0].kind == BlockKind::Details,
              "case-insensitive details parses");
        if (!doc.blocks.empty() && doc.blocks[0].kind == BlockKind::Details) {
            check(doc.blocks[0].fold == 1, "details open attribute is parsed");
            check(plain_text(doc.blocks[0].inlines) == "Same",
                  "case-insensitive summary parses");
            Document child;
            child.blocks = doc.blocks[0].children;
            check(mdtest::contains(child.plain_text(), "Body on same line"),
                  "same-line details body parses");
        }
        Document nested = parse(
            "<details><summary>Outer</summary>\n"
            "<details open><summary>Inner</summary>\nInside\n</details>\n"
            "</details>\n");
        check(nested.blocks.size() == 1 && nested.blocks[0].kind == BlockKind::Details &&
                  !nested.blocks[0].children.empty(),
              "nested details parse");
        Document malformed = parse("<details><summary>Oops\n\nNext paragraph\n");
        check(!malformed.blocks.empty() && malformed.blocks[0].kind == BlockKind::Html,
              "malformed details falls back to safe HTML block");
        Options shallow;
        shallow.max_depth = 1;
        Document limited = parse(
            "<details><summary>Outer</summary>\n"
            "<details><summary>Inner</summary>\nDeep\n</details>\n"
            "</details>\n",
            shallow);
        check(!limited.blocks.empty(), "max_depth applies to nested details");
    }

    // ── Entities / Unicode / slugs ──────────────────────────────────────────
    {
        const auto inl = parse_inline("&#xD800; &#x110000; &Aacute; &NotEqualTilde; &frac34;");
        const std::string text = plain_text(inl);
        check(text.find("\xEF\xBF\xBD") != std::string::npos,
              "numeric surrogate becomes U+FFFD");
        check(mdtest::contains(text, "Á") && mdtest::contains(text, "¾"),
              "HTML5 named entities decode");
        check(!mdtest::contains(text, "NotEqualTilde"),
              "broad HTML5 entity table covers rare names");
        check(parse_inline("&#0;").size() >= 1 &&
                  plain_text(parse_inline("&#0;")) == "\xEF\xBF\xBD",
              "NUL numeric reference becomes U+FFFD");

        Document ref = parse("[x][ÄÖ]\n\n[äö]: /u\n");
        bool linked = false;
        if (!ref.blocks.empty()) {
            for (const Inline& in : ref.blocks[0].inlines) {
                if (in.kind == InlineKind::Link && in.href == "/u") linked = true;
            }
        }
        check(linked, "reference labels use Unicode case folding");

        Document greek = parse("[x][Σ]\n\n[ς]: /g\n");
        bool greek_linked = false;
        if (!greek.blocks.empty()) {
            for (const Inline& in : greek.blocks[0].inlines) {
                if (in.kind == InlineKind::Link && in.href == "/g") greek_linked = true;
            }
        }
        check(greek_linked, "reference labels use full Unicode case folding");

        check(slug("Café, World!") == "café-world", "slug lowercases Unicode");
        check(slug("日本語 テスト") == "日本語-テスト", "slug keeps CJK");
        Document dup = parse("# A\n\n# A\n");
        const auto hs = dup.headings();
        check(hs.size() == 2 && hs[0].id == "a" && hs[1].id == "a-1",
              "duplicate heading ids are deduped");
    }

    // ── Frontmatter typed properties, TOML, BOM, tags ───────────────────────
    {
        Document doc = parse(
            "---\n"
            "title: Release\n"
            "count: 3\n"
            "draft: true\n"
            "date: 2024-01-02\n"
            "tags: [ui, engine]\n"
            "meta: {a: 1, b: two}\n"
            "items:\n"
            "  - one\n"
            "  - two\n"
            "---\n"
            "\nBody\n");
        check(doc.blocks.size() == 2 && doc.blocks[0].kind == BlockKind::Frontmatter,
              "YAML frontmatter parses");
        auto prop = [&](std::string_view key) -> const Property* {
            for (const Property& p : doc.property_info) {
                if (p.key == key) return &p;
            }
            return nullptr;
        };
        check(prop("title") && prop("title")->type == PropertyType::String &&
                  prop("title")->value == "Release",
              "frontmatter string property");
        check(prop("count") && prop("count")->type == PropertyType::Number,
              "frontmatter number property");
        check(prop("draft") && prop("draft")->type == PropertyType::Boolean,
              "frontmatter bool property");
        check(prop("date") && prop("date")->type == PropertyType::Date,
              "frontmatter date property");
        check(prop("tags") && prop("tags")->type == PropertyType::List &&
                  prop("tags")->list.size() == 2 && prop("tags")->tags.size() == 2,
              "frontmatter tags list");
        check(prop("meta") && prop("meta")->type == PropertyType::Object &&
                  prop("meta")->object.size() == 2,
              "frontmatter inline object");
        check(prop("items") && prop("items")->type == PropertyType::List &&
                  prop("items")->list.size() == 2,
              "frontmatter nested list");
        const std::vector<std::string> tags = doc.tags();
        check(std::find(tags.begin(), tags.end(), "ui") != tags.end(),
              "Document::tags exposes frontmatter tags");

        // Values too long for the small-string buffer live on the heap, where
        // a view into a destroyed temporary reads freed memory.
        const Document long_doc = parse(
            "---\n"
            "title: \"A quoted title that is long\"\n"
            "tags: [user-interface-toolkit, \"rendering engine internals\"]\n"
            "meta: {author: Ada Lovelace the First, reviewer: Rear Admiral Grace Hopper}\n"
            "items:\n"
            "  - the first long list item\n"
            "  - \"the second long list item\"\n"
            "people:\n"
            "  author: Ada Lovelace the First\n"
            "---\n"
            "\nBody\n");
        const std::vector<std::pair<std::string, std::string>> expected{
            {"title", "A quoted title that is long"},
            {"tags", "user-interface-toolkit, rendering engine internals"},
            {"meta", "author: Ada Lovelace the First, reviewer: Rear Admiral Grace Hopper"},
            {"items", "the first long list item, the second long list item"},
            {"people", "author: Ada Lovelace the First"},
        };
        check(long_doc.properties == expected, "frontmatter keeps values longer than SSO");

        Document toml = parse("+++\ntitle = \"T\"\ncount = 4\ntags = [\"a\", \"b\"]\n+++\nBody\n");
        check(toml.blocks.size() >= 2 && toml.blocks[0].kind == BlockKind::Frontmatter &&
                  toml.properties.size() == 3,
              "TOML frontmatter parses");
        Document bom = parse(std::string("\xEF\xBB\xBF---\ntitle: BOM\n---\nBody\n"));
        check(bom.properties.size() >= 1 && bom.properties[0].second == "BOM",
              "BOM frontmatter parses");
    }

    // ── Extension API ───────────────────────────────────────────────────────
    {
        MarkdownExtension ext;
        ext.name = "test-ext";
        ext.inline_rules.push_back(InlineRule{
            "at", [](std::string_view s, size_t pos, const InlineRuleContext&, Inline& out,
                     size_t& consumed) {
                if (s.substr(pos, 2) != "@@") return false;
                out.kind = InlineKind::Strong;
                Inline child;
                child.kind = InlineKind::Text;
                child.text = "ext";
                out.children.push_back(child);
                consumed = 2;
                return true;
            }});
        ext.block_rules.push_back(BlockRule{
            "bang", [](std::string_view line, uint32_t off, const BlockRuleContext&,
                       std::vector<Block>& out, size_t& consumed) {
                if (line.rfind("!!!", 0) != 0) return false;
                Block b;
                b.kind = BlockKind::Paragraph;
                b.range = {off, off + uint32_t(line.size())};
                b.text = "EXT BLOCK";
                b.content_offset = off;
                out.push_back(b);
                consumed = 1;
                return true;
            }});
        ext.emoji["mytag"] = "★";
        ext.postprocessors.push_back([](Document& doc) {
            doc.properties.emplace_back("ext", "yes");
        });
        register_extension(ext);
        Document doc = parse("@@ hit\n\n!!!\n\n:star: :mytag:");
        register_extension(MarkdownExtension{}); // no-op
        clear_extensions();
        check(doc.blocks.size() == 3 && doc.blocks[1].kind == BlockKind::Paragraph &&
                  doc.blocks[1].text == "EXT BLOCK",
              "extension block rule runs");
        bool strong = false;
        if (!doc.blocks.empty()) {
            for (const Inline& in : doc.blocks[0].inlines) {
                if (in.kind == InlineKind::Strong && mdtest::contains(plain_text(in.children), "ext")) {
                    strong = true;
                }
            }
        }
        check(strong, "extension inline rule runs");
        check(doc.blocks.size() >= 3 &&
                  mdtest::contains(plain_text(doc.blocks[2].inlines), "★"),
              "extension emoji override applies");
        check(!doc.properties.empty() && doc.properties.back().first == "ext",
              "extension postprocessor runs");
        // Local view extension
        MarkdownExtension local;
        local.inline_rules.push_back(InlineRule{
            "dollar", [](std::string_view s, size_t pos, const InlineRuleContext&, Inline& out,
                         size_t& consumed) {
                if (s.substr(pos, 2) != "$$") return false;
                out.kind = InlineKind::Text;
                out.text = "LOCAL";
                consumed = 2;
                return true;
            }});
        Document local_doc = parse("text $$ x", Options{}, {local});
        check(!local_doc.blocks.empty() &&
                  mdtest::contains(plain_text(local_doc.blocks[0].inlines), "LOCAL"),
              "ViewProps/local extension parse overload works");
    }

    // ── Math syntax ─────────────────────────────────────────────────────────
    {
        const auto inl = parse_inline("\\(x^2\\)");
        check(inl.size() == 1 && inl[0].kind == InlineKind::Math &&
                  plain_text(inl) == "x²",
              "inline \\(...\\) math parses");
        Document doc = parse("\\[\n\\frac{a}{b}\n\\]\n");
        check(doc.blocks.size() == 1 && doc.blocks[0].kind == BlockKind::MathBlock &&
                  mdtest::contains(doc.blocks[0].text, "\\frac"),
              "block \\[...\\] math parses");
        check(tex_has_structure("\\frac{a}{b}") && !tex_has_structure("x^2"),
              "tex_has_structure detects layouts");
    }

    // ── Stream differential chunk-by-chunk ──────────────────────────────────
    {
        const std::vector<std::string> patterns = {
            "---\ntitle: T\n---\n\n# H\n\npara **bold**",
            "```cpp\nint x = 1;\n```\n\nafter",
            "``code`` and `x\n\ny",
            "- [ ] a\n- [x] b\n\n1. c\n2. d",
            "[ref]: https://e.com \"T\"\n\n[x][ref] and [^1]\n\n[^1]: note",
            "$$\nx^2\n$$\n\n| a | b |\n| - | - |\n| 1 | 2 |",
            "> [!tip]+ Title\n> body\n\n<details open><summary>S</summary>Body</details>",
        };
        for (const std::string& pattern : patterns) {
            Stream stream;
            std::string prefix;
            for (char c : pattern) {
                prefix += c;
                stream.append(std::string_view(&c, 1));
                const std::string repaired = repair_stream(prefix);
                Document expected = parse(repaired);
                auto actual = stream.document();
                if (!actual || !doc_equal_for_stream(*actual, expected)) {
                    check(false, "stream differential matches parse(repair_stream) at every byte");
                    std::printf("  pattern prefix mismatch at %zu: [%s]\n", prefix.size(),
                                prefix.c_str());
                    break;
                }
            }
        }
        Stream snapshot_stream;
        snapshot_stream.append("First paragraph");
        auto old_doc = snapshot_stream.document();
        const size_t old_count = old_doc->blocks.size();
        const std::string old_text = old_doc->plain_text();
        snapshot_stream.append("\n\nSecond paragraph");
        check(old_doc->blocks.size() == old_count && old_doc->plain_text() == old_text,
              "old stream snapshot stays immutable");
        check(snapshot_stream.document()->blocks.size() == 2,
              "stream grows after snapshot");
    }
    {
        Stream stream;
        stream.append("---\n");
        stream.append("title: Late\n");
        stream.append("---\n# H\n");
        auto doc = stream.document();
        check(doc && doc->properties.size() == 1 && doc->properties[0].second == "Late" &&
                  doc->headings().size() == 1,
              "frontmatter arriving late reparses correctly");
    }
    {
        check(repair_stream("``code") == "``code``", "repair closes backtick run by length");
        check(repair_stream("```js\nx") == "```js\nx", "open fence keeps code untouched");
        check(repair_stream("~~~js\nx") == "~~~js\nx", "open tilde fence untouched");
        check(repair_stream("==hi") == "==hi==", "repair closes highlight");
        check(repair_stream("a [t](http://x").back() == ')', "repair closes partial link");
        check(repair_stream("**bold `code") == "**bold `code`**",
              "repair closes nested markers in reverse order");
        check(repair_stream("~~s ==h") == "~~s ==h==~~",
              "repair closes highlight before strikethrough");
        const std::string fm = repair_stream("---\ntitle: x");
        Document fm_doc = parse(fm);
        check(!fm_doc.properties.empty() && fm_doc.properties[0].second == "x",
              "repair closes open frontmatter");
    }

    // ── Editing transactions and incremental reparse ───────────────────────
    {
        std::string source = "abcdef";
        EditTransaction tx;
        tx.edits.push_back(Edit{1, 3, "X"});
        tx.edits.push_back(Edit{4, 5, "Y"});
        check(apply_transaction(source, tx) && source == "aXdYf", "transaction applies back-to-front");
        std::string unchanged = "abcdef";
        EditTransaction overlap;
        overlap.edits.push_back(Edit{1, 4, "A"});
        overlap.edits.push_back(Edit{2, 3, "B"});
        check(!apply_transaction(unchanged, overlap) && unchanged == "abcdef",
              "overlapping transaction is rejected atomically");
        check(!apply_edit(unchanged, Edit{9, 10, "x"}), "out-of-range edit rejected");

        const std::string old_src = "# H\n\nAlpha\n\nBeta\n\nGamma";
        Document previous = parse(old_src);
        const size_t pos = old_src.find("Beta");
        std::string new_src = old_src;
        Edit e{uint32_t(pos), uint32_t(pos + 4), "Delta"};
        apply_edit(new_src, e);
        Document inc = reparse(previous, new_src, e);
        Document full = parse(new_src);
        check(inc.blocks.size() == full.blocks.size() &&
                  inc.plain_text() == full.plain_text(),
              "incremental reparse matches full parse");
        for (const Block& b : previous.blocks) {
            if (b.kind == BlockKind::Paragraph && mdtest::contains(b.text, "Gamma")) {
                check(delete_block_edit(b).begin == b.range.begin &&
                          delete_block_edit(b).end == b.range.end,
                      "delete_block_edit covers the block range");
            }
        }
        check(split_block_edit(previous.blocks[0], 2).text == "\n\n",
              "split_block_edit inserts separator");
    }

    // ── Callout semantics ───────────────────────────────────────────────────
    {
        Options gfm_only;
        gfm_only.obsidian = false;
        gfm_only.gfm = true;
        Document gh = parse("> [!NOTE]\n> Body\n", gfm_only);
        check(gh.blocks.size() == 1 && gh.blocks[0].kind == BlockKind::Callout &&
                  gh.blocks[0].info == "note" && gh.blocks[0].fold == 0,
              "GitHub alert callout in GFM mode");
        Document gh_bad = parse("> [!custom]\n> Body\n", gfm_only);
        check(!gh_bad.blocks.empty() && gh_bad.blocks[0].kind == BlockKind::Quote,
              "GFM mode rejects non-GitHub alert types");
        Document obs = parse("> [!custom]- Title  \n> Body\n");
        check(obs.blocks.size() == 1 && obs.blocks[0].kind == BlockKind::Callout &&
                  obs.blocks[0].info == "custom" && obs.blocks[0].fold == -1 &&
                  obs.blocks[0].text == "Title" &&
                  !obs.blocks[0].inlines.empty() &&
                  raw_slice("> [!custom]- Title  \n> Body\n", obs.blocks[0].inlines[0].range) == "Title",
              "Obsidian callout fold/title offsets ignore trailing spaces");
    }

    // ── Containers, definition lists, TOC, inline footnotes ─────────────────
    {
        Document doc = parse("::: warning Careful\nBody **b**\n:::\n");
        check(doc.blocks.size() == 1 && doc.blocks[0].kind == BlockKind::Container &&
                  doc.blocks[0].info == "warning" &&
                  doc.blocks[0].text == "Careful" &&
                  !doc.blocks[0].children.empty(),
              "::: container parses");
        Document def = parse("Term\n: Definition **x**\n: Second\n");
        check(def.blocks.size() == 1 && def.blocks[0].kind == BlockKind::Definition &&
                  plain_text(def.blocks[0].inlines) == "Term" &&
                  def.blocks[0].children.size() == 2,
              "definition list parses");
        Options opt;
        opt.toc = true;
        Document toc = parse("[TOC]\n\n# A\n", opt);
        check(toc.blocks.size() >= 2 && toc.blocks[0].kind == BlockKind::Toc,
              "[TOC] creates a Toc block");
        Document fn = parse("A ^[inline *note*] B[^dup]\n\n[^dup]: one\n[^dup]: two\n");
        check(fn.footnotes.size() == 2, "inline footnote and deduped definition exist");
        bool inline_body = false, dup_body = false;
        for (const Footnote& f : fn.footnotes) {
            Document body;
            body.blocks = f.blocks;
            if (f.label == "inline-1" && mdtest::contains(body.plain_text(), "inline note")) {
                inline_body = true;
            }
            if (f.label == "dup" && body.plain_text() == "one") dup_body = true;
        }
        check(inline_body && dup_body, "inline footnotes and duplicate defs handled");
    }

    // ── Export / search / security ──────────────────────────────────────────
    {
        const char* src =
            "# Title\n\nHello world and world.\n\n| A | B |\n| - | - |\n| 1 | 2 |\n\n"
            "- [x] done\n\n```cpp\nint x;\n```\n\n<script>alert(1)</script>\n\n"
            "Ref[^n]\n\n[^n]: Footnote body\n";
        Document doc = parse(src);
        const std::string md = to_markdown(doc);
        check(mdtest::contains(md, "# Title") && mdtest::contains(md, "| A | B |") &&
                  mdtest::contains(md, "[^n]:"),
              "to_markdown exports headings/tables/footnotes");
        const std::string html = to_html(doc);
        check(mdtest::contains(html, "<h1 id=\"title\">") &&
                  mdtest::contains(html, "<table>") &&
                  mdtest::contains(html, "&lt;script&gt;") &&
                  mdtest::contains(html, "class=\"footnotes\""),
              "to_html escapes raw HTML and exports structure");
        check(export_document(doc, OutputFormat::Plain) == doc.plain_text(),
              "export_document Plain matches plain_text");
        check(mdtest::contains(doc.plain_text(), "Footnote body"),
              "Document::plain_text includes footnotes");

        SearchOptions so;
        auto matches = search(doc, "world");
        check(matches.size() == 2 && matches[0].block_index == 1,
              "search finds all matches in paragraph");
        auto words = search(doc, "worl", SearchOptions{false, true, 100});
        check(words.empty(), "search whole_word skips partial words");
        auto specific = search(doc, "World", SearchOptions{true, false, 100});
        check(specific.empty(), "search case_sensitive respects case");

        SecurityOptions policy;
        check(is_safe_url("https://example.com", policy), "https url allowed");
        check(!is_safe_url("javascript:alert(1)", policy), "javascript url rejected");
        check(!is_safe_url("data:text/html,<b>x</b>", policy), "data url rejected for links");
        policy.allow_data_links = true;
        check(is_safe_url("data:text/plain,hi", policy), "data url configurable");
        policy.allow_external_links = false;
        check(!is_safe_url("https://example.com", policy), "external links can be disabled");
        SecurityOptions s;
        check(resolve_sandbox_path("/vault/notes", "../secret", s).empty(),
              "sandbox rejects traversal escape");
        check(resolve_sandbox_path("/vault/notes", "img/../a.png", s) == "/vault/notes/a.png",
              "sandbox normalizes internal traversal");
        check(resolve_sandbox_path("", "../x", s).empty(), "sandbox rejects relative escape");
        check(resolve_sandbox_path("", "a/../b", s) == "b", "sandbox normalizes relative");
    }

    // ── Smart punctuation / email / emoji ───────────────────────────────────
    {
        Options opt;
        opt.smart_punctuation = true;
        Document doc = parse("a -- b --- c ... \"q\"", opt);
        const std::string text = plain_text(doc.blocks[0].inlines);
        check(mdtest::contains(text, "–") && mdtest::contains(text, "—") &&
                  mdtest::contains(text, "…") && mdtest::contains(text, "“q”"),
              "smart punctuation transforms text");
        Document plain = parse("a -- b ...");
        check(plain_text(plain.blocks[0].inlines) == "a -- b ...",
              "smart punctuation off by default");
        Document email = parse("mail foo@example.com now");
        bool mailto = false;
        for (const Inline& in : email.blocks[0].inlines) {
            if (in.kind == InlineKind::Link && in.href == "mailto:foo@example.com") mailto = true;
        }
        check(mailto, "bare email autolinks");
        check(plain_text(parse_inline(":tada: :mytag:")).find("🎉") != std::string::npos,
              "emoji table covers common shortcodes");
    }

    if (mdtest::g_failures == 0) std::printf("all extended markdown tests passed\n");
    return mdtest::g_failures == 0 ? 0 : 1;
}
