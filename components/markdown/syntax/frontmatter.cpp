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

#include "frontmatter.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace bamboo::markdown::detail {

namespace {

// The result points into `s`, so it is only valid while the source text is.
std::string_view trim_view(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

std::string trim_copy(std::string_view s) { return std::string(trim_view(s)); }

bool starts_with(std::string_view s, std::string_view prefix) {
    return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

std::string strip_quotes(std::string_view value) {
    value = trim_view(value);
    if (value.size() >= 2 && ((value.front() == '"' && value.back() == '"') ||
                              (value.front() == '\'' && value.back() == '\''))) {
        std::string out;
        const char quote = value.front();
        for (size_t i = 1; i + 1 < value.size(); ++i) {
            if (value[i] == '\\' && i + 2 < value.size()) {
                const char n = value[++i];
                switch (n) {
                    case 'n': out.push_back('\n'); break;
                    case 't': out.push_back('\t'); break;
                    case 'r': out.push_back('\r'); break;
                    default: out.push_back(n); break;
                }
            } else if (value[i] == quote) {
                break;
            } else {
                out.push_back(value[i]);
            }
        }
        return out;
    }
    return std::string(value);
}

std::vector<std::string> split_inline_list(std::string_view value) {
    std::vector<std::string> out;
    value = trim_view(value);
    if (value.size() >= 2 && value.front() == '[' && value.back() == ']') {
        value = value.substr(1, value.size() - 2);
    } else if (value.size() >= 2 && value.front() == '(' && value.back() == ')') {
        value = value.substr(1, value.size() - 2);
    }
    size_t start = 0;
    bool in_quote = false;
    char quote = 0;
    int depth = 0;
    for (size_t i = 0; i <= value.size(); ++i) {
        const char c = i < value.size() ? value[i] : ',';
        if (in_quote) {
            if (c == '\\' && i + 1 < value.size()) ++i;
            else if (c == quote) in_quote = false;
            continue;
        }
        if (c == '"' || c == '\'') {
            in_quote = true;
            quote = c;
        } else if (c == '[' || c == '{') {
            ++depth;
        } else if (c == ']' || c == '}') {
            if (depth > 0) --depth;
        } else if (c == ',' && depth == 0) {
            const std::string part = trim_copy(value.substr(start, i - start));
            if (!part.empty()) out.push_back(strip_quotes(part));
            start = i + 1;
        }
    }
    return out;
}

bool parse_bool(std::string_view s, bool& out) {
    const std::string v = trim_copy(s);
    if (v == "true" || v == "True" || v == "TRUE" || v == "yes" || v == "on") {
        out = true;
        return true;
    }
    if (v == "false" || v == "False" || v == "FALSE" || v == "no" || v == "off") {
        out = false;
        return true;
    }
    return false;
}

bool parse_number(std::string_view s, double& out) {
    const std::string v = trim_copy(s);
    if (v.empty()) return false;
    char* end = nullptr;
    out = std::strtod(v.c_str(), &end);
    return end && *end == '\0';
}

bool looks_like_date(std::string_view s) {
    const std::string v = trim_copy(s);
    if (v.size() < 10) return false;
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    if (!(digit(v[0]) && digit(v[1]) && digit(v[2]) && digit(v[3]) && v[4] == '-' &&
          digit(v[5]) && digit(v[6]) && v[7] == '-' && digit(v[8]) && digit(v[9]))) {
        return false;
    }
    return v.size() == 10 || v[10] == 'T' || v[10] == ' ';
}

std::string value_to_display(const Property& p) {
    switch (p.type) {
        case PropertyType::List:
            return [&] {
                std::string out;
                for (size_t i = 0; i < p.list.size(); ++i) {
                    if (i) out += ", ";
                    out += p.list[i];
                }
                return out;
            }();
        case PropertyType::Object:
            return [&] {
                std::string out;
                bool first = true;
                for (const auto& [k, v] : p.object) {
                    if (!first) out += ", ";
                    first = false;
                    out += k + ": " + v;
                }
                return out;
            }();
        default:
            return p.value;
    }
}

void classify(Property& p, std::string_view raw) {
    const std::string trimmed = trim_copy(raw);
    if (trimmed.empty() || trimmed == "null" || trimmed == "~" || trimmed == "Null") {
        p.type = PropertyType::Null;
        p.value.clear();
        return;
    }
    if (!trimmed.empty() && (trimmed.front() == '[' || trimmed.front() == '{')) {
        if (trimmed.front() == '[') {
            p.type = PropertyType::List;
            p.list = split_inline_list(trimmed);
            p.value = value_to_display(p);
            return;
        }
        // Inline map {k: v, ...}
        p.type = PropertyType::Object;
        const std::string inner = trimmed.size() >= 2 ? trimmed.substr(1, trimmed.size() - 2) : trimmed;
        for (const std::string& part : split_inline_list(inner)) {
            const size_t colon = part.find(':');
            if (colon == std::string::npos) continue;
            p.object[trim_copy(part.substr(0, colon))] = trim_copy(part.substr(colon + 1));
        }
        p.value = value_to_display(p);
        return;
    }
    bool b = false;
    if (parse_bool(trimmed, b)) {
        p.type = PropertyType::Boolean;
        p.value = b ? "true" : "false";
        return;
    }
    double num = 0.0;
    if (parse_number(trimmed, num)) {
        p.type = PropertyType::Number;
        p.value = trimmed;
        return;
    }
    if (looks_like_date(trimmed)) {
        p.type = PropertyType::Date;
        p.value = trimmed;
        return;
    }
    p.type = PropertyType::String;
    p.value = strip_quotes(trimmed);
}

int leading_spaces(std::string_view s) {
    int n = 0;
    for (char c : s) {
        if (c == ' ') ++n;
        else if (c == '\t') n += 4 - (n % 4);
        else break;
    }
    return n;
}

size_t find_colon(std::string_view s, bool toml_equals) {
    bool in_quote = false;
    char quote = 0;
    int depth = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (in_quote) {
            if (c == '\\') ++i;
            else if (c == quote) in_quote = false;
            continue;
        }
        if (c == '"' || c == '\'') {
            in_quote = true;
            quote = c;
        } else if (c == '[' || c == '{') {
            ++depth;
        } else if (c == ']' || c == '}') {
            if (depth > 0) --depth;
        } else if (depth == 0 && ((toml_equals && c == '=') || (!toml_equals && c == ':'))) {
            return i;
        }
    }
    return std::string_view::npos;
}

void finish_property(FrontmatterData& out, Property p) {
    if (p.key == "tags" || p.key == "tag" || p.key == "Tags") {
        if (p.type == PropertyType::List) p.tags = p.list;
        else if (!p.value.empty()) p.tags = split_inline_list(p.value);
        if (p.tags.empty() && !p.value.empty()) p.tags.push_back(p.value);
    }
    if (p.value.empty() && p.type != PropertyType::String) p.value = value_to_display(p);
    const std::string display = p.value;
    out.properties.emplace_back(p.key, display);
    out.info.push_back(std::move(p));
}

void parse_yaml(const std::vector<Line>& lines, size_t begin, size_t end, FrontmatterData& out) {
    std::vector<Line> block;
    auto flush_block = [&](Property& prop, size_t& idx) {
        // Gather indented children: list items or nested key: value maps.
        bool has_list = false;
        bool has_map = false;
        std::vector<std::string> list;
        std::map<std::string, std::string, std::less<>> map;
        while (idx < block.size()) {
            const std::string_view t = trim_view(block[idx].text);
            if (t.empty() || t[0] == '#') {
                ++idx;
                continue;
            }
            const int indent = leading_spaces(block[idx].text);
            if (indent <= 0) break;
            if (starts_with(t, "- ") || t == "-") {
                has_list = true;
                std::string item = trim_copy(t.size() > 2 ? t.substr(2) : std::string_view{});
                if (item.size() >= 2 && ((item.front() == '"' && item.back() == '"') ||
                                         (item.front() == '\'' && item.back() == '\''))) {
                    item = strip_quotes(item);
                }
                list.push_back(item);
            } else {
                const size_t colon = find_colon(t, false);
                if (colon != std::string_view::npos) {
                    has_map = true;
                    std::string k = trim_copy(t.substr(0, colon));
                    std::string v = trim_copy(t.substr(colon + 1));
                    if (v.size() >= 2 && ((v.front() == '"' && v.back() == '"') ||
                                          (v.front() == '\'' && v.back() == '\''))) {
                        v = strip_quotes(v);
                    }
                    map[k] = v;
                }
            }
            ++idx;
        }
        if (has_list && !has_map) {
            prop.type = PropertyType::List;
            prop.list = std::move(list);
            prop.value = value_to_display(prop);
        } else if (has_map) {
            prop.type = PropertyType::Object;
            prop.object = std::move(map);
            if (!list.empty()) prop.list = std::move(list);
            prop.value = value_to_display(prop);
        } else {
            prop.type = PropertyType::String;
            prop.value.clear();
        }
    };

    for (size_t index = begin; index < end; ++index) block.push_back(lines[index]);
    size_t i = 0;
    i = 0;
    while (i < block.size()) {
        const Line& l = block[i];
        const std::string t = trim_copy(l.text);
        if (t.empty() || t[0] == '#') {
            ++i;
            continue;
        }
        if (leading_spaces(l.text) > 0) {
            ++i;
            continue; // stray indented line; consumed with its parent
        }
        const size_t colon = find_colon(l.text, false);
        if (colon == std::string_view::npos) {
            ++i;
            continue;
        }
        Property prop;
        const size_t first_non_ws = l.text.find_first_not_of(" \t");
        prop.key = trim_copy(std::string_view(l.text).substr(first_non_ws, colon - first_non_ws));
        prop.offset = l.offset + uint32_t(first_non_ws);
        std::string raw = trim_copy(std::string_view(l.text).substr(colon + 1));
        if (prop.key.empty()) {
            ++i;
            continue;
        }
        if (raw.empty()) {
            ++i;
            // Skip comments/blanks while gathering block scalar or children.
            flush_block(prop, i);
        } else if (raw == "|" || raw == ">") {
            const bool literal = raw == "|";
            std::string joined;
            ++i;
            while (i < block.size()) {
                const std::string& line = block[i].text;
                if (trim_copy(line).empty()) {
                    joined.push_back('\n');
                    ++i;
                    continue;
                }
                if (leading_spaces(line) <= 0) break;
                std::string part = line;
                size_t cut = 0;
                while (cut < part.size() && part[cut] == ' ') ++cut;
                part = part.substr(std::min<size_t>(cut, 2));
                if (!joined.empty() && (literal ? joined.back() != '\n' : joined.back() != ' ')) {
                    joined.push_back(literal ? '\n' : ' ');
                }
                joined += part;
                ++i;
            }
            prop.type = PropertyType::String;
            prop.value = joined;
        } else {
            classify(prop, raw);
            ++i;
        }
        finish_property(out, std::move(prop));
    }
}

void parse_toml(const std::vector<Line>& lines, size_t begin, size_t end, FrontmatterData& out) {
    std::string section;
    for (size_t index = begin; index < end; ++index) {
        const Line& line = lines[index];
        const std::string t = trim_copy(line.text);
        if (t.empty() || t[0] == '#') continue;
        if (t.front() == '[' && t.back() == ']') {
            section = trim_copy(std::string_view(t).substr(1, t.size() - 2));
            continue;
        }
        const size_t eq = find_colon(line.text, true);
        if (eq == std::string::npos) continue;
        const size_t first_non_ws = line.text.find_first_not_of(" \t");
        std::string key = trim_copy(std::string_view(line.text).substr(first_non_ws, eq - first_non_ws));
        if (key.empty()) continue;
        if (!section.empty()) key = section + "." + key;
        Property prop;
        prop.key = key;
        prop.offset = line.offset + uint32_t(first_non_ws);
        std::string raw = trim_copy(std::string_view(line.text).substr(eq + 1));
        classify(prop, raw);
        finish_property(out, std::move(prop));
    }
}

} // namespace

bool parse_frontmatter(const std::vector<Line>& lines, size_t begin, size_t end,
                       FrontmatterData& out) {
    if (begin > end || end > lines.size()) return false;
    for (size_t i = begin; i < end; ++i) {
        out.body += lines[i].text;
        if (i + 1 < end) out.body.push_back('\n');
    }
    if (out.toml) parse_toml(lines, begin, end, out);
    else parse_yaml(lines, begin, end, out);
    return true;
}

} // namespace bamboo::markdown::detail
