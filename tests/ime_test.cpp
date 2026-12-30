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

// IME support tests: data-driven config, backend registry/fallback, fake
// backend contract, composition state machine, text/undo helpers, editable
// field + code editor integration and a live IBus smoke (skipped if no bus).

#include <bamboo/component/registry.hpp>
#include <bamboo/components/code_editor/CodeEditorApi.hpp>
#include <bamboo/components/code_editor/CodeEditorTypes.hpp>
#include <bamboo/components/input/InputApi.hpp>
#include <bamboo/components/input/InputTypes.hpp>
#include <bamboo/components/multilineinput/MultiLineInputApi.hpp>
#include <bamboo/components/multilineinput/MultiLineInputTypes.hpp>
#include <bamboo/core/app.hpp>
#include <bamboo/core/frame.hpp>
#include <bamboo/ime/FakeImeBackend.hpp>
#include <bamboo/ime/IbusImeBackend.hpp>
#include <bamboo/ime/ImeBackend.hpp>
#include <bamboo/ime/ImeConfig.hpp>
#include <bamboo/ime/ImeKeyMap.hpp>
#include <bamboo/ime/ImeService.hpp>
#include <bamboo/ime/ImeText.hpp>
#include <bamboo/ime/XimImeBackend.hpp>
#include <bamboo/ui/element.hpp>
#include <bamboo/ui/theme.hpp>

#include "../components/code_editor/logic/editor_state.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
#include <unistd.h>
#endif

#if defined(_WIN32)
#define setenv(name, value, overwrite) _putenv_s((name), (value))
#define unsetenv(name) _putenv_s((name), "")
#endif

using namespace bamboo;

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        ++g_failures;
        std::printf("FAIL: %s\n", what);
    }
}

struct TestUi final : Ui {
    Theme theme_value = Theme::dark();
    ComponentRegistry registry;
    ime::ImeService* ime_service = nullptr;
    std::string focused_surface;
    int repaint_requests = 0;

    Theme& theme() override { return theme_value; }
    ComponentRegistry& components() override { return registry; }
    float scale() const override { return 1.0f; }
    float width() const override { return 640.0f; }
    float height() const override { return 400.0f; }
    void request_repaint() override { ++repaint_requests; }
    void show_overlay(std::string, const Props&, float, float) override {}
    void hide_overlay() override {}
    ime::ImeService* ime() override { return ime_service; }
    const ime::ImeService* ime() const override { return ime_service; }
    bool surface_focused(std::string_view key) const override {
        return focused_surface == key;
    }
};

NodeId find_node(const Frame& frame, NodeId id, const char* key) {
    const Node& node = frame.node(id);
    if (node.key == key) return id;
    for (const NodeId child : node.children) {
        if (const NodeId found = find_node(frame, child, key);
            found != kInvalidNode) {
            return found;
        }
    }
    return kInvalidNode;
}

NodeId find_text_containing(const Frame& frame, NodeId id, std::string_view text) {
    const Node& node = frame.node(id);
    if (node.kind == NodeKind::Text && std::string_view(node.text).find(text) !=
                                          std::string_view::npos) {
        return id;
    }
    for (const NodeId child : node.children) {
        if (const NodeId found = find_text_containing(frame, child, text);
            found != kInvalidNode) {
            return found;
        }
    }
    return kInvalidNode;
}

bool node_has_underlined_color_run(const Node& node, Color color) {
    for (const TextRun& run : node.runs) {
        if (run.underline && run.color.r == color.r && run.color.g == color.g &&
            run.color.b == color.b && run.color.a == color.a) {
            return true;
        }
    }
    return false;
}

// ── Config / registry ───────────────────────────────────────────────────────
void test_config() {
    ime::ImeConfig defaults = ime::ImeConfig::defaults();
    std::string error;
    check(defaults.validate(&error), "default config validates");
    check(defaults.enabled && defaults.backend == "auto", "default enabled/auto");
    check(defaults.ibus.connect_timeout_ms == ime::defaults::kIbusConnectTimeoutMs,
          "named default timeout is used");
    check(defaults.preedit.visible && defaults.preedit.underline,
          "preedit UI defaults visible+underline");

    ime::ImeConfig parsed;
    const std::string json = R"({
      "ime": {
        "enabled": false,
        "backend": "fake",
        "auto_order": ["ubuntu", "none"],
        "max_surrounding_chars": 120,
        "ibus": {
          "address": "unix:path=/tmp/ibus-test",
          "service_name": "org.example.IBus",
          "object_path": "/org/example/IBus",
          "client_name": "TestClient",
          "connect_timeout_ms": 321,
          "call_timeout_ms": 65
        },
        "preedit": {"visible": false, "underline": false}
      }
    })";
    check(ime::ImeConfig::from_json_text(json, parsed, &error),
          "JSON config with ime object parses");
    check(!parsed.enabled, "JSON enabled parsed");
    check(parsed.backend == "fake", "JSON backend parsed");
    check(parsed.auto_order.size() == 2 && parsed.auto_order[0] == "ubuntu",
          "JSON auto_order parsed");
    check(parsed.max_surrounding_chars == 120, "JSON max_surrounding_chars parsed");
    check(parsed.ibus.address == "unix:path=/tmp/ibus-test" &&
              parsed.ibus.service_name == "org.example.IBus" &&
              parsed.ibus.object_path == "/org/example/IBus" &&
              parsed.ibus.client_name == "TestClient",
          "JSON ibus strings parsed");
    check(parsed.ibus.connect_timeout_ms == 321 &&
              parsed.ibus.call_timeout_ms == 65,
          "JSON ibus timeouts parsed");
    check(!parsed.preedit.visible && !parsed.preedit.underline,
          "JSON preedit flags parsed");

    ime::ImeConfig direct;
    check(ime::ImeConfig::from_json_text(R"({"backend":"none"})", direct, &error) &&
              direct.backend == "none",
          "direct (non-wrapped) ime object parses");

    check(!ime::ImeConfig::from_json_text("{bad json", direct, &error) &&
              !error.empty(),
          "invalid JSON reports an error");
    check(!ime::ImeConfig::from_json_text(
              R"({"ime":{"enabled":"yes"}})", direct, &error) &&
              error.find("boolean") != std::string::npos,
          "wrong type reports a field error");
    check(!ime::ImeConfig::from_json_text(
              R"({"ime":{"bogus":1}})", direct, &error) &&
              error.find("unknown key") != std::string::npos,
          "unknown key rejected");
    check(!ime::ImeConfig::from_json_text(
              R"({"ime":{"ibus":{"call_timeout_ms":0}}})", direct, &error) &&
              error.find("timeout") != std::string::npos,
          "out-of-range timeout rejected");

    // Environment overrides (restore afterwards).
    ::setenv("BAMBOO_IME", "0", 1);
    ::setenv("BAMBOO_IME_BACKEND", "fake", 1);
    ::setenv("BAMBOO_IME_IBUS_ADDRESS", "unix:path=/tmp/env-ibus", 1);
    ::setenv("BAMBOO_IME_IBUS_CALL_TIMEOUT_MS", "77", 1);
    ::setenv("BAMBOO_IME_PREEDIT_UNDERLINE", "0", 1);
    ::setenv("BAMBOO_IME_AUTO_ORDER", "fake, none", 1);
    ime::ImeConfig env_cfg = ime::ImeConfig::defaults();
    check(env_cfg.apply_env(&error), "env config applies");
    check(!env_cfg.enabled && env_cfg.backend == "fake" &&
              env_cfg.ibus.address == "unix:path=/tmp/env-ibus" &&
              env_cfg.ibus.call_timeout_ms == 77 && !env_cfg.preedit.underline &&
              env_cfg.auto_order.size() == 2 && env_cfg.auto_order[0] == "fake",
          "env overrides parsed into fields");
    ::setenv("BAMBOO_IME", "maybe", 1);
    ime::ImeConfig bad_env = ime::ImeConfig::defaults();
    check(!bad_env.apply_env(&error) && error.find("BAMBOO_IME") != std::string::npos,
          "invalid bool env reports error");
    ::unsetenv("BAMBOO_IME");
    ::unsetenv("BAMBOO_IME_BACKEND");
    ::unsetenv("BAMBOO_IME_IBUS_ADDRESS");
    ::unsetenv("BAMBOO_IME_IBUS_CALL_TIMEOUT_MS");
    ::unsetenv("BAMBOO_IME_PREEDIT_UNDERLINE");
    ::unsetenv("BAMBOO_IME_AUTO_ORDER");

    // Registry names/creation/fallback.
    const std::vector<std::string> names = ime::ImeBackendRegistry::names();
    bool has_none = false, has_fake = false, has_ibus = false;
    for (const std::string& name : names) {
        if (name == "none") has_none = true;
        if (name == "fake") has_fake = true;
        if (name == "ibus") has_ibus = true;
    }
    check(has_none && has_fake && has_ibus, "built-in backends registered");
    check(ime::ImeBackendRegistry::available("none"), "none backend available");
    check(ime::ImeBackendRegistry::available("fake"), "fake backend available");
    check(!ime::ImeBackendRegistry::create("does_not_exist", ime::ImeConfig::defaults(),
                                           &error) &&
              error.find("unknown") != std::string::npos,
          "unknown backend fails with a clear error");

    ime::ImeConfig auto_cfg = ime::ImeConfig::defaults();
    auto_cfg.backend = "auto";
    auto_cfg.auto_order = {"does_not_exist", "fake", "none"};
    bool fallback = false;
    auto resolved = ime::ImeBackendRegistry::resolve(auto_cfg, &error, &fallback);
    check(resolved && resolved->name() == "fake" && !fallback,
          "auto skips unavailable entries and picks the next available backend");

    ime::ImeConfig unknown_cfg = ime::ImeConfig::defaults();
    unknown_cfg.backend = "bogus";
    unknown_cfg.auto_order = {"none"};
    error.clear();
    auto unknown = ime::ImeBackendRegistry::resolve(unknown_cfg, &error, &fallback);
    check(unknown && unknown->name() == "none" && fallback &&
              error.find("falling back") != std::string::npos,
          "unknown requested backend falls back to auto/none with error");

    // Service with enabled=false must not route keys or focus the backend.
    ime::ImeConfig off_cfg = ime::ImeConfig::defaults();
    off_cfg.enabled = false;
    ime::ImeService off_service(off_cfg);
    error.clear();
    check(off_service.start({}, &error), "disabled service starts with no-op backend");
    check(off_service.backend_name() == "none", "disabled service uses none backend");
    off_service.focus_client("field", {});
    ime::ImeKeyEvent key;
    key.key = 'A';
    key.action = 1;
    const ime::ImeKeyResult off_result = off_service.process_key_event(key);
    check(!off_result.handled && !off_result.suppress_text,
          "enable=false leaves key handling untouched");
    off_service.blur_client();
    off_service.stop();

    // Explicit unavailable backend at service level falls back cleanly.
    ime::ImeConfig bad_ibus = ime::ImeConfig::defaults();
    bad_ibus.backend = "ibus";
    bad_ibus.auto_order = {"none"};
    bad_ibus.ibus.address = "unix:path=/tmp/bamboo-ime-does-not-exist.sock";
    bad_ibus.ibus.connect_timeout_ms = 100;
    bad_ibus.ibus.call_timeout_ms = 100;
    ime::ImeService fallback_service(bad_ibus);
    error.clear();
    const bool fallback_ok = fallback_service.start({}, &error);
    check(fallback_ok && fallback_service.backend_name() == "none",
          "unreachable requested backend falls back to none");
    check(!error.empty(), "fallback reports diagnostic error");
    fallback_service.stop();
}

// ── Keymap ──────────────────────────────────────────────────────────────────
void test_keymap() {
    check(ime::keyval_from_key('A', 0) == 'a', "A maps to XK_a");
    check(ime::keyval_from_key('A', ime::kModShift) == 'A', "Shift+A maps to XK_A");
    check(ime::keyval_from_key(257, 0) == 0xFF0D, "Enter maps to XK_Return");
    check(ime::keyval_from_key(259, 0) == 0xFF08, "Backspace maps to XK_BackSpace");
    check(ime::keyval_from_key(262, 0) == 0xFF53, "Right maps to XK_Right");
    check(ime::keyval_from_key(263, 0) == 0xFF51, "Left maps to XK_Left");
    check(ime::keyval_from_key(265, 0) == 0xFF52, "Up maps to XK_Up");
    check(ime::keyval_from_key(264, 0) == 0xFF54, "Down maps to XK_Down");
    check(ime::ibus_state_from_mods(ime::kModShift | ime::kModControl |
                                    ime::kModAlt | ime::kModSuper) ==
              (ime::kIbusShiftMask | ime::kIbusControlMask | ime::kIbusMod1Mask |
               ime::kIbusSuperMask),
          "GLFW mods map to IBus modifier mask");
    check(ime::keyval_is_printable('a') && ime::keyval_is_printable(0x00E9) &&
              !ime::keyval_is_printable(0xFF0D),
          "printable keysym classification");
}

// ── Fake backend contract + state machine ───────────────────────────────────
void test_fake_service_contract() {
    ime::ImeConfig cfg = ime::ImeConfig::defaults();
    cfg.backend = "fake";
    ime::ImeService service(cfg);
    std::string error;
    check(service.start({}, &error), "fake service starts");
    auto* fake = service.fake_backend();
    check(fake != nullptr, "fake backend instance accessible");
    if (!fake) return;

    std::string got_commit;
    std::string got_preedit_text;
    uint32_t got_cursor = 999;
    bool got_selection = false;
    uint32_t got_sel_start = 0, got_sel_end = 0;
    int got_delete_offset = 0, got_delete_n = 0;
    int preedit_clears = 0;
    int resets = 0;
    bool forwarded = false;
    uint32_t fwd_keyval = 0, fwd_keycode = 0, fwd_state = 0;

    ime::ImeClientCallbacks callbacks;
    callbacks.on_preedit = [&](const ime::ImePreedit& p) {
        got_preedit_text = p.text;
        got_cursor = p.cursor;
        got_selection = p.has_selection;
        got_sel_start = p.selection_start;
        got_sel_end = p.selection_end;
    };
    callbacks.on_preedit_clear = [&] { ++preedit_clears; };
    callbacks.on_commit = [&](std::string_view text) { got_commit.assign(text); };
    callbacks.on_delete_surrounding = [&](int offset, int n) {
        got_delete_offset = offset;
        got_delete_n = n;
        return true;
    };
    callbacks.on_forward_key = [&](uint32_t keyval, uint32_t keycode, uint32_t state) {
        forwarded = true;
        fwd_keyval = keyval;
        fwd_keycode = keycode;
        fwd_state = state;
    };
    callbacks.on_reset = [&] { ++resets; };

    int event_count = 0;
    int app_preedit_events = 0;
    int app_commit_events = 0;
    int app_candidate_events = 0;
    service.set_on_event([&](const ime::ImeEvent&) { ++event_count; });
    service.set_on_preedit([&](const ime::ImePreedit&) { ++app_preedit_events; });
    service.set_on_commit([&](std::string_view) { ++app_commit_events; });
    service.set_on_candidates([&](const ime::ImeCandidateList&) {
        ++app_candidate_events;
    });

    service.focus_client("field", callbacks);
    check(service.active_client() == "field" && service.has_client(),
          "focus_client activates client");
    check(fake->focus_in_count() == 1, "focus_client calls backend FocusIn");
    const ime::ImeCapabilities caps = service.capabilities();
    check(caps.preedit && caps.commit && caps.surrounding_text && caps.cursor_rect &&
              caps.delete_surrounding && caps.forward_key && caps.focus,
          "capabilities expose the backend contract");

    ime::ImeRect rect{10.0f, 20.0f, 2.0f, 18.0f};
    service.set_cursor_rect(rect);
    check(fake->last_cursor_rect() == rect, "set_cursor_rect reaches backend");
    service.set_surrounding_text(ime::ImeSurroundingText{"hola", 4, 4});
    check(fake->last_surrounding_text().text == "hola" &&
              fake->last_surrounding_text().cursor == 4,
          "set_surrounding_text reaches backend");

    fake->emit_preedit_with_selection("nih", 2, 0, 1);
    check(service.poll(), "poll returns true on queued events");
    check(service.composing() && service.has_preedit(), "preedit marks composing");
    check(got_preedit_text == "nih" && got_cursor == 2 && got_selection &&
              got_sel_start == 0 && got_sel_end == 1,
          "preedit update delivers text/cursor/selection");
    check(service.preedit().text == "nih" && service.preedit_for("field") != nullptr &&
              service.preedit_for("other") == nullptr,
          "preedit state query is scoped to the active client");
    check(app_preedit_events >= 1 && event_count >= 1, "app preedit/event callbacks fire");

    ime::ImeCandidateList candidates;
    candidates.visible = true;
    candidates.cursor = 1;
    candidates.page_size = 5;
    candidates.candidates.push_back({"你", "1"});
    candidates.candidates.push_back({"尼", "2"});
    fake->emit_candidates(candidates);
    check(service.poll(), "candidates event polled");
    check(service.candidate_list_visible() && service.candidates().candidates.size() == 2 &&
              service.candidates().cursor == 1 && app_candidate_events >= 1,
          "candidate list updated and exposed");

    fake->emit_commit("你好");
    check(service.poll(), "commit event polled");
    check(got_commit == "你好" && app_commit_events == 1, "commit delivered to client/app");
    check(!service.composing() && service.preedit().text.empty() && preedit_clears >= 1,
          "commit clears active preedit");

    fake->emit_delete_surrounding(-2, 3);
    check(service.poll() && got_delete_offset == -2 && got_delete_n == 3,
          "delete_surrounding delivered");
    fake->emit_forward_key(0x61, 38, 1);
    check(service.poll() && forwarded && fwd_keyval == 0x61 && fwd_keycode == 38 &&
              fwd_state == 1,
          "forward_key delivered");
    fake->emit_reset();
    check(service.poll() && resets == 1, "reset event reaches client callback");

    fake->emit_candidates_clear();
    service.poll();
    check(!service.candidate_list_visible() && service.candidates().candidates.empty(),
          "candidates_clear empties state");

    // Key event path + fake key results.
    ime::ImeKeyEvent key;
    key.key = 'A';
    key.action = 1;
    key.mods = ime::kModShift;
    fake->enqueue_key_result(false);
    ime::ImeKeyResult result = service.process_key_event(key);
    check(!result.handled && !result.suppress_text, "unhandled key passes through");
    check(!fake->key_events().empty() && fake->key_events().back().keyval == 'A' &&
              fake->key_events().back().key == 'A',
          "service derives keysym and forwards key event");
    fake->enqueue_key_result(true);
    result = service.process_key_event(key);
    check(result.handled && result.suppress_text, "handled key is consumed with text suppression");

    // Composition rules.
    fake->emit_preedit("ni", 1);
    service.poll();
    check(service.composing(), "preedit active before composition rules");
    const int resets_before = fake->reset_count();
    ime::ImeKeyEvent escape;
    escape.key = 256; // Escape
    escape.action = 1;
    result = service.process_key_event(escape);
    check(result.handled && result.suppress_text && !service.composing() &&
              service.preedit().text.empty() && fake->reset_count() == resets_before + 1,
          "Escape cancels composition and is consumed");

    fake->emit_preedit("ni", 1);
    service.poll();
    fake->set_default_key_handled(false);
    ime::ImeKeyEvent printable;
    printable.key = 'N';
    printable.action = 1;
    result = service.process_key_event(printable);
    check(result.handled && result.suppress_text && service.composing(),
          "unhandled printable key during composition is dropped, not inserted raw");

    ime::ImeKeyEvent backspace;
    backspace.key = 259; // Backspace
    backspace.action = 1;
    result = service.process_key_event(backspace);
    check(!result.handled && !service.composing(),
          "unhandled Backspace cancels composition and passes to editor");

    fake->emit_preedit("ni", 1);
    service.poll();
    fake->enqueue_key_result(true);
    ime::ImeKeyEvent arrow;
    arrow.key = 263; // Left
    arrow.action = 1;
    result = service.process_key_event(arrow);
    check(result.handled && service.composing(),
          "engine-handled navigation key stays in composition");

    fake->emit_preedit("ni", 1);
    service.poll();
    const int focus_out_before = fake->focus_out_count();
    service.blur_client();
    check(!service.has_client() && !service.composing() &&
              service.preedit().text.empty() &&
              fake->focus_out_count() == focus_out_before + 1,
          "blur clears client/preedit and calls FocusOut");

    // Switching fields resets and refocuses.
    service.focus_client("fieldA", callbacks);
    fake->emit_preedit("ka", 0);
    service.poll();
    const int switch_resets = fake->reset_count();
    const int switch_focus_in = fake->focus_in_count();
    const int switch_focus_out = fake->focus_out_count();
    service.focus_client("fieldB", callbacks);
    check(service.active_client() == "fieldB" && !service.composing() &&
              fake->reset_count() == switch_resets + 1 &&
              fake->focus_out_count() == switch_focus_out + 1 &&
              fake->focus_in_count() == switch_focus_in + 1,
          "switching focused client resets composition and switches focus");
    service.stop();
    check(!service.started() && service.backend_state() == ime::ImeBackendState::Stopped,
          "service stops backend");
}

// ── Text helpers / undo / surrounding ───────────────────────────────────────
void test_text_helpers() {
    const std::string utf8 = "a\xC3\xA9z"; // a é z
    check(ime::utf8_char_count(utf8) == 3, "UTF-8 char count");
    check(ime::utf8_next_byte(utf8, 1) == 3 && ime::utf8_prev_byte(utf8, 3) == 1,
          "UTF-8 prev/next codepoint boundaries");
    check(ime::utf8_byte_to_char(utf8, 3) == 2 && ime::utf8_char_to_byte(utf8, 2) == 3,
          "UTF-8 byte/char offset conversion");

    ime::ImeEditableState state;
    state.text = "abc";
    state.caret = 3;
    state.anchor = 3;
    state.multiline = false;
    check(ime::ime_editable_commit(state, "X\nY") && state.text == "abcX Y" &&
              state.caret == 6,
          "single-line commit converts newline/tab to spaces");
    check(ime::ime_editable_undo(state) && state.text == "abc" && state.caret == 3,
          "commit supports undo");
    check(ime::ime_editable_redo(state) && state.text == "abcX Y" && state.caret == 6,
          "commit supports redo");

    // Selection replacement.
    state.text = "abcdef";
    state.caret = 4;
    state.anchor = 1;
    check(ime::ime_editable_commit(state, "Z") && state.text == "aZef" &&
              state.caret == 2 && !state.has_selection(),
          "commit replaces selection");
    // Overwrite mode.
    state.text = "abc";
    state.caret = 1;
    state.anchor = 1;
    state.overwrite = true;
    check(ime::ime_editable_commit(state, "X") && state.text == "aXc" &&
              state.caret == 2,
          "commit respects overwrite mode");
    state.overwrite = false;

    // Multi-line preserves newlines.
    ime::ImeEditableState multi;
    multi.multiline = true;
    check(ime::ime_editable_commit(multi, "a\nb") && multi.text == "a\nb",
          "multiline commit keeps newlines");

    // Coalescing.
    ime::ImeEditableState coalesced;
    coalesced.multiline = true;
    check(ime::ime_editable_commit(coalesced, "a", true, "ime") &&
              ime::ime_editable_commit(coalesced, "b", true, "ime") &&
              coalesced.text == "ab" && coalesced.history.undo_size() == 1,
          "consecutive coalesced commits share one undo step");
    check(ime::ime_editable_undo(coalesced) && coalesced.text.empty(),
          "coalesced undo restores the whole run");
    check(ime::ime_editable_redo(coalesced) && coalesced.text == "ab",
          "coalesced redo restores the whole run");

    // Delete surrounding (IBus character offsets).
    ime::ImeEditableState del;
    del.text = "abcdef";
    del.caret = 4; // after abcd
    del.anchor = 4;
    check(ime::ime_editable_delete_surrounding(del, -2, 2) && del.text == "abef" &&
              del.caret == 2,
          "delete_surrounding negative offset removes preceding characters");
    del.text = "a\xC3\xA9z"; // a é z
    del.caret = 1;
    del.anchor = 1;
    check(ime::ime_editable_delete_surrounding(del, 0, 1) && del.text == "az",
          "delete_surrounding positive offset deletes forward");

    // Surrounding text + truncation.
    ime::ImeEditableState surround;
    surround.text = "abcdefgh";
    surround.caret = 5;
    surround.anchor = 2;
    const ime::ImeSurroundingText full = ime::ime_editable_surrounding(surround, 0);
    check(full.text == "abcdefgh" && full.cursor == 5 && full.anchor == 2,
          "surrounding text preserves byte cursor/anchor");
    const ime::ImeSurroundingText cut = ime::ime_editable_surrounding(surround, 4);
    check(cut.text.size() <= 4 && cut.cursor <= cut.text.size() &&
              cut.anchor <= cut.text.size(),
          "surrounding text truncation keeps offsets in range");

    // Preedit state helper.
    ime::ImeEditableState edit;
    ime::ime_editable_apply_preedit(edit, ime::ImePreedit{"ni", 1, false, 0, 0, true});
    check(edit.has_preedit && edit.preedit.text == "ni" && edit.preedit.cursor == 1,
          "apply_preedit stores preedit");
    ime::ime_editable_clear_preedit(edit);
    check(!edit.has_preedit && edit.preedit.text.empty(), "clear_preedit clears state");
}

// ── Editable component integration (input / multilineinput) ────────────────
void test_editable_components() {
    TestUi ui;
    load_components(ui.components());
    Frame frame;
    frame.begin(640.0f, 400.0f, 1);
    detail::set_frame(&frame);

    Element input = ui.components().create(
        "input", ui,
        Props{}.set("name", "in1").set("value", "hola").set("ime_enabled", true));
    const NodeId input_node = find_node(frame, input.id(), "in1");
    check(input_node != kInvalidNode, "input component builds editable node keyed in1");
    if (input_node != kInvalidNode) {
        const Node& node = frame.node(input_node);
        check(node.editable && node.ime_enabled, "input editable and IME enabled by default");
        // Shared host integration path: apply preedit to the Frame node.
        ime::ImeEditableState state;
        state.text = "hola";
        state.caret = 2;
        state.anchor = 2;
        state.multiline = false;
        ime::ime_editable_apply_preedit(
            state, ime::ImePreedit{"ni", 1, true, 0, 1, true});
        ime::ime_editable_apply_node(state, frame.node(input_node), true, true);
        const NodeImeState* input_ime = node_ime(frame.node(input_node));
        check(input_ime && input_ime->preedit_visible &&
                  input_ime->preedit_text == "ni" &&
                  input_ime->preedit_cursor == 1 &&
                  input_ime->preedit_underline &&
                  frame.node(input_node).text == "hola" &&
                  frame.node(input_node).caret == 2,
              "preedit is mirrored into the editable tree node");
        check(input_ime && input_ime->preedit_has_selection &&
                  input_ime->preedit_selection_end == 1,
              "preedit selection is mirrored into the node");
        // Commit at caret inserts in place; undo/redo shared with AppState.
        check(ime::ime_editable_commit(state, "XY") && state.text == "hoXYla" &&
                  state.caret == 4,
              "commit inserts at caret in the editable state");
        ime::ime_editable_apply_node(state, frame.node(input_node), true, true);
        const NodeImeState* after_commit = node_ime(frame.node(input_node));
        check(frame.node(input_node).text == "hoXYla" &&
                  frame.node(input_node).caret == 4 &&
                  (!after_commit || !after_commit->preedit_visible),
              "node reflects committed text and cleared preedit");
        check(ime::ime_editable_undo(state) && state.text == "hola" && state.caret == 2,
              "editable undo restores pre-commit buffer");
        check(ime::ime_editable_redo(state) && state.text == "hoXYla",
              "editable redo restores commit");

        // Selection + overwrite via the same shared helpers.
        state.text = "abcdef";
        state.caret = 4;
        state.anchor = 1;
        check(ime::ime_editable_commit(state, "Z") && state.text == "aZef",
              "editable commit replaces selection");
        state.text = "abc";
        state.caret = 1;
        state.anchor = 1;
        state.overwrite = true;
        check(ime::ime_editable_commit(state, "X") && state.text == "aXc",
              "editable overwrite mode respected");
        // delete_surrounding on editable state.
        state.text = "abcdef";
        state.caret = 4;
        state.anchor = 4;
        state.overwrite = false;
        check(ime::ime_editable_delete_surrounding(state, -2, 2) &&
                  state.text == "abef",
              "editable delete_surrounding works");
    }

    Element disabled = ui.components().create(
        "input", ui,
        Props{}.set("name", "in_off").set("value", "x").set("ime_enabled", false));
    const NodeId disabled_node = find_node(frame, disabled.id(), "in_off");
    check(disabled_node != kInvalidNode && frame.node(disabled_node).editable &&
              !frame.node(disabled_node).ime_enabled,
          "input ime_enabled=false prop disables IME per field without breaking editing");

    Element multi = ui.components().create(
        "multilineinput", ui,
        Props{}.set("name", "multi1").set("value", "line").set("ime_enabled", true));
    const NodeId multi_node = find_node(frame, multi.id(), "multi1::text");
    check(multi_node != kInvalidNode, "multilineinput builds editable text node");
    if (multi_node != kInvalidNode) {
        const Node& node = frame.node(multi_node);
        check(node.editable && node.multiline && node.ime_enabled,
              "multilineinput editable/multiline/IME enabled");
        ime::ImeEditableState state;
        state.multiline = true;
        state.text = "line";
        state.caret = 4;
        state.anchor = 4;
        ime::ime_editable_apply_preedit(state, ime::ImePreedit{"ab", 1, false, 0, 0, true});
        ime::ime_editable_apply_node(state, frame.node(multi_node), true, true);
        const NodeImeState* multi_ime = node_ime(frame.node(multi_node));
        check(multi_ime && multi_ime->preedit_visible &&
                  multi_ime->preedit_text == "ab",
              "multiline preedit visible in node");
        check(ime::ime_editable_commit(state, "\nXY") && state.text == "line\nXY",
              "multiline commit preserves newline");
        ime::ime_editable_clear_preedit(state);
        ime::ime_editable_apply_node(state, frame.node(multi_node), true, true);
        const NodeImeState* multi_after = node_ime(frame.node(multi_node));
        check((!multi_after || !multi_after->preedit_visible) &&
                  frame.node(multi_node).text == "line\nXY",
              "multiline node shows committed multiline text and no preedit");
    }
    Element multi_off = ui.components().create(
        "multilineinput", ui,
        Props{}.set("name", "multi_off").set("ime_enabled", false));
    const NodeId multi_off_node =
        find_node(frame, multi_off.id(), "multi_off::text");
    check(multi_off_node != kInvalidNode &&
              !frame.node(multi_off_node).ime_enabled,
          "multilineinput ime_enabled=false prop disables IME");

    detail::set_frame(nullptr);
}

// ── Code editor IME integration ─────────────────────────────────────────────
void test_code_editor_integration() {
    ime::ImeConfig cfg = ime::ImeConfig::defaults();
    cfg.backend = "fake";
    ime::ImeService service(cfg);
    std::string error;
    check(service.start({}, &error), "fake service starts for code editor test");
    auto* fake = service.fake_backend();
    check(fake != nullptr, "fake backend available for code editor test");
    if (!fake) return;

    TestUi ui;
    ui.ime_service = &service;
    ui.focused_surface = "ed";
    Frame frame;
    frame.begin(640.0f, 400.0f, 2);
    detail::set_frame(&frame);

    code_editor::CodeEditorProps props;
    props.name = "ed";
    props.value = "abc";
    Element root = code_editor::build(ui, props);
    check(root.valid(), "code editor builds");
    const NodeId root_id = root.id();
    check(frame.node(root_id).ime_enabled, "code editor root IME enabled by default");
    const NodeImeState* editor_ime = node_ime(frame.node(root_id));
    check(editor_ime && editor_ime->on_commit &&
              editor_ime->on_delete_surrounding && editor_ime->on_reset &&
              editor_ime->on_cursor_rect && editor_ime->on_surrounding_text,
          "code editor registers IME surface hooks");

    service.focus_client("ed");
    fake->emit_preedit("ni", 1);
    check(service.poll() && service.preedit_for("ed") != nullptr,
          "preedit polled for code editor client");
    // Rebuild with preedit active: caret line renders the composition inline
    // with theme-colored underlined runs.
    frame.begin(640.0f, 400.0f, 3);
    detail::set_frame(&frame);
    root = code_editor::build(ui, props);
    const NodeId preedit_node = find_text_containing(frame, root.id(), "niabc");
    check(preedit_node != kInvalidNode, "code editor renders preedit inline in tree");
    if (preedit_node != kInvalidNode) {
        check(node_has_underlined_color_run(frame.node(preedit_node),
                                            ui.theme().ime_preedit),
              "code editor preedit run uses underline + Theme::ime_preedit token");
    }

    // Commit through the real surface hook (undo/redo supported).
    auto& state = code_editor::logic::editor_state_for("ed");
    state.selection.collapse(1); // between 'a' and 'b'
    node_ime(frame.node(root.id()))->on_commit("XY");
    check(code_editor::buffer_text("ed") == "aXYbc",
          "code editor on_ime_commit inserts at caret");
    check(code_editor::editor_undo(ui, "ed") &&
              code_editor::buffer_text("ed") == "abc",
          "code editor IME commit is undoable");
    check(code_editor::editor_redo(ui, "ed") &&
              code_editor::buffer_text("ed") == "aXYbc",
          "code editor IME commit is redoable");

    // Selection replacement.
    state.selection.set_range(0, uint32_t(state.buffer.size()));
    node_ime(frame.node(root.id()))->on_commit("Z");
    check(code_editor::buffer_text("ed") == "Z",
          "code editor IME commit respects active selection");

    // delete_surrounding at caret.
    code_editor::set_editor_text(ui, "ed", "abcdef");
    state.selection.collapse(4);
    check(node_ime(frame.node(root.id()))->on_delete_surrounding(-2, 2),
          "code editor on_ime_delete_surrounding succeeds");
    check(code_editor::buffer_text("ed") == "abef",
          "code editor delete_surrounding removes preceding characters");

    // Normal char typing still works without IME composition.
    code_editor::set_editor_text(ui, "ed", "abc");
    state.selection.collapse(3);
    frame.node(root.id()).on_char('d');
    check(code_editor::buffer_text("ed") == "abcd",
          "normal code editor typing works alongside IME hooks");

    // Cursor rect / surrounding text providers.
    float rx = 0.0f, ry = 0.0f, rw = 0.0f, rh = 0.0f;
    std::string surrounding;
    uint32_t cursor = 0, anchor = 0;
    check(node_ime(frame.node(root.id()))->on_surrounding_text(surrounding, cursor, anchor) &&
              surrounding == "abcd" && cursor == 4,
          "code editor supplies surrounding text");
    state.editor_rect_valid = true;
    state.editor_x = 10.0f;
    state.editor_y = 20.0f;
    state.editor_w = 300.0f;
    state.editor_h = 200.0f;
    check(node_ime(frame.node(root.id()))->on_cursor_rect(rx, ry, rw, rh) && rw > 0.0f &&
              rh > 0.0f,
          "code editor supplies caret cursor rect");

    // ime_enabled=false prop.
    code_editor::CodeEditorProps off_props;
    off_props.name = "ed_off";
    off_props.value = "abc";
    off_props.ime_enabled = false;
    Element off_root = code_editor::build(ui, off_props);
    check(!frame.node(off_root.id()).ime_enabled,
          "code editor ime_enabled=false prop is exposed on root");

    code_editor::close_editor("ed");
    code_editor::close_editor("ed_off");
    service.stop();
    detail::set_frame(nullptr);
}

// ── IBus bus file discovery (skipped without compile support) ───────────────
#if !defined(_WIN32)
// Sets (or unsets, with nullptr) a variable and restores it on scope exit.
class ScopedEnv {
public:
    ScopedEnv(const char* name, const char* value) : m_name(name) {
        if (const char* old = std::getenv(name)) {
            m_had_value = true;
            m_old = old;
        }
        if (value) ::setenv(name, value, 1);
        else ::unsetenv(name);
    }
    ~ScopedEnv() {
        if (m_had_value) ::setenv(m_name, m_old.c_str(), 1);
        else ::unsetenv(m_name);
    }
    ScopedEnv(const ScopedEnv&) = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;

private:
    const char* m_name;
    std::string m_old;
    bool m_had_value = false;
};

void test_ibus_discovery() {
    namespace fs = std::filesystem;
    {
        // An explicit address makes available() true iff IBus was compiled in.
        ScopedEnv address("BAMBOO_IME_IBUS_ADDRESS", "unix:path=/nonexistent");
        if (!ime::IbusImeBackend{}.available()) {
            std::printf("SKIP: ibus discovery (no gio-2.0 build)\n");
            return;
        }
    }
    const fs::path root =
        fs::temp_directory_path() / ("bamboo_ime_test_" + std::to_string(::getpid()));
    const fs::path bus_dir = root / "ibus" / "bus";
    const std::string config_home = root.string();
    ScopedEnv config_env("XDG_CONFIG_HOME", config_home.c_str());
    ScopedEnv address_env("IBUS_ADDRESS", nullptr);
    ScopedEnv bamboo_address_env("BAMBOO_IME_IBUS_ADDRESS", nullptr);

    const std::string live = std::to_string(::getpid());
    const std::string dead = "2147483646"; // above any Linux pid_max

    const auto reset = [&] {
        std::error_code ec;
        fs::remove_all(root, ec);
        fs::create_directories(bus_dir, ec);
    };
    const auto socket_for = [&](const std::string& display) {
        return "unix:path=" + (root / ("no-socket-" + display)).string();
    };
    const auto write_bus = [&](const std::string& display, const std::string& pid) {
        std::ofstream out(bus_dir / ("0123456789abcdef-unix-" + display));
        out << "# comment\nIBUS_ADDRESS=" << socket_for(display) << "\n";
        if (!pid.empty()) out << "IBUS_DAEMON_PID=" << pid << "\n";
    };
    // The sockets do not exist, so start() fails right after discovery and
    // bus_address() reports which file was picked.
    const auto discovered = [] {
        ime::IbusImeBackend backend;
        std::string error;
        (void)backend.start(ime::ImeConfig::defaults(), {}, &error);
        return backend.bus_address();
    };

    // Several live daemons, so that directory order cannot hide a mismatch.
    const auto write_live_set = [&] {
        for (const char* display : {"0", "1", "10", "wayland-0", "wayland-1", "wayland-10"}) {
            write_bus(display, live);
        }
    };
    reset();
    write_live_set();
    for (const char* display : {"wayland-0", "wayland-1", "wayland-10"}) {
        ScopedEnv wayland("WAYLAND_DISPLAY", display);
        ScopedEnv x11("DISPLAY", ":0");
        check(discovered() == socket_for(display),
              "IBus discovery matches the Wayland display's bus file");
    }
    for (const char* display : {"0", "1", "10"}) {
        const std::string x11_display = ":" + std::string(display) + ".0";
        ScopedEnv wayland("WAYLAND_DISPLAY", nullptr);
        ScopedEnv x11("DISPLAY", x11_display.c_str());
        check(discovered() == socket_for(display),
              "IBus discovery matches the X11 display's bus file exactly");
    }

    ScopedEnv wayland("WAYLAND_DISPLAY", "wayland-0");
    ScopedEnv x11("DISPLAY", ":0");

    // Under Wayland the daemon may only be registered for the X11 display.
    reset();
    write_bus("0", live);
    for (const char* display : {"7", "8", "9"}) write_bus(display, live);
    check(discovered() == socket_for("0"),
          "IBus discovery falls back from the Wayland to the X11 display");

    // Files left behind by dead daemons never win, not even for this display.
    reset();
    write_bus("wayland-0", dead);
    for (const char* display : {"1", "2", "3", "4"}) write_bus(display, dead);
    check(!ime::IbusImeBackend{}.available(),
          "IBus is unavailable when every bus file is stale");
    write_bus("5", live);
    check(discovered() == socket_for("5"),
          "IBus discovery skips stale bus files and uses the live daemon");

    // Without a PID there is no evidence that the daemon is gone.
    reset();
    write_bus("wayland-0", "");
    check(discovered() == socket_for("wayland-0"),
          "IBus discovery accepts a bus file without a daemon PID");

    std::error_code ec;
    fs::remove_all(root, ec);
}
#endif

// ── Live IBus smoke (skipped when no bus/compile support) ───────────────────
void test_ibus_smoke() {
    if (!ime::ImeBackendRegistry::available("ibus")) {
        std::printf("SKIP: ibus backend unavailable (no gio-2.0 build or no IBus bus)\n");
        return;
    }
    ime::ImeConfig cfg = ime::ImeConfig::defaults();
    cfg.backend = "ibus";
    cfg.ibus.client_name = "BambooUI-ime-test";
    cfg.ibus.connect_timeout_ms = 500;
    cfg.ibus.call_timeout_ms = 250;
    ime::ImeService service(cfg);
    std::string error;
    if (!service.start({}, &error)) {
        std::printf("SKIP: ibus runtime start failed: %s\n", error.c_str());
        return;
    }
    check(service.started() && service.backend_name() == "ibus",
          "IBus backend starts and reports active");
    auto* ibus = service.ibus_backend();
    check(ibus && !ibus->bus_address().empty() && !ibus->context_path().empty(),
          "IBus creates a real InputContext on the private bus");
    const std::string ibus_bus = ibus ? ibus->bus_address() : std::string{};
    const std::string ibus_context = ibus ? ibus->context_path() : std::string{};
    bool committed = false;
    bool preedited = false;
    ime::ImeClientCallbacks callbacks;
    callbacks.on_commit = [&](std::string_view) { committed = true; };
    callbacks.on_preedit = [&](const ime::ImePreedit&) { preedited = true; };
    service.focus_client("ibus_smoke", callbacks);
    service.set_cursor_rect(ime::ImeRect{100.0f, 120.0f, 1.0f, 18.0f});
    service.set_surrounding_text(ime::ImeSurroundingText{"hola", 4, 4});
    ime::ImeKeyEvent key;
    key.key = 257; // Enter (XK_Return)
    key.action = 1;
    key.keyval = 0xFF0D;
    (void)service.process_key_event(key);
    service.poll();
    (void)committed;
    (void)preedited;
    service.blur_client();
    service.stop();
    check(service.backend_state() == ime::ImeBackendState::Stopped,
          "IBus backend stops cleanly");
    std::printf("IBUS: bus=%s context=%s\n", ibus_bus.c_str(), ibus_context.c_str());
}

} // namespace

int main() {
    test_config();
    test_keymap();
    test_fake_service_contract();
    test_text_helpers();
    test_editable_components();
    test_code_editor_integration();
#if !defined(_WIN32)
    test_ibus_discovery();
#endif
    test_ibus_smoke();
    if (g_failures == 0) std::printf("all IME tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
