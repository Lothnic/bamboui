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

#include <cstdint>
#include <string>
#include <vector>

namespace bamboo::ime {

// Public, backend-agnostic IME vocabulary. Backends translate their native
// protocol (IBus D-Bus, XIM, IMM32, NSTextInputClient) into these values; the
// service and the widgets never parse a platform protocol directly.

enum class ImeEventType : uint8_t {
    PreeditUpdate,
    PreeditClear,
    Commit,
    DeleteSurroundingText,
    ForwardKey,
    Reset,
    CapabilitiesChanged,
    CandidatesUpdate,
    CandidatesClear,
    Enable,
    Disable,
    FocusIn,
    FocusOut,
    StateChanged,
};

enum class ImeBackendState : uint8_t { Stopped, Starting, Active, Unavailable, Failed };

struct ImeCapabilities {
    bool preedit = false;
    bool commit = false;
    bool surrounding_text = false;
    bool cursor_rect = false;
    bool delete_surrounding = false;
    bool forward_key = false;
    bool candidates = false;
    bool focus = false;

    [[nodiscard]] uint32_t mask() const {
        uint32_t out = 0;
        if (preedit) out |= 1u << 0;
        if (commit) out |= 1u << 1;
        if (surrounding_text) out |= 1u << 2;
        if (cursor_rect) out |= 1u << 3;
        if (delete_surrounding) out |= 1u << 4;
        if (forward_key) out |= 1u << 5;
        if (candidates) out |= 1u << 6;
        if (focus) out |= 1u << 7;
        return out;
    }

    static ImeCapabilities from_mask(uint32_t m) {
        ImeCapabilities c;
        c.preedit = (m & (1u << 0)) != 0;
        c.commit = (m & (1u << 1)) != 0;
        c.surrounding_text = (m & (1u << 2)) != 0;
        c.cursor_rect = (m & (1u << 3)) != 0;
        c.delete_surrounding = (m & (1u << 4)) != 0;
        c.forward_key = (m & (1u << 5)) != 0;
        c.candidates = (m & (1u << 6)) != 0;
        c.focus = (m & (1u << 7)) != 0;
        return c;
    }
};

// Inline composition text. `cursor`, `selection_start` and `selection_end`
// are UTF-8 BYTE offsets inside `text` (negative / out of range is clamped by
// consumers). Backends convert their native character offsets when needed.
struct ImePreedit {
    std::string text{};
    uint32_t cursor = 0;
    bool has_selection = false;
    uint32_t selection_start = 0;
    uint32_t selection_end = 0;
    bool visible = true;

    [[nodiscard]] bool empty() const { return !visible || text.empty(); }
};

// Window-space logical rectangle. For IBus the backend forwards it as cursor
// location; hosts with physical screen coordinates add their window origin.
struct ImeRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    [[nodiscard]] bool operator==(const ImeRect& other) const {
        return x == other.x && y == other.y && w == other.w && h == other.h;
    }
};

// Text around the caret. `cursor` and `anchor` are UTF-8 BYTE offsets into
// `text`, natural for C++ std::string. Backends translate to character offsets.
struct ImeSurroundingText {
    std::string text{};
    uint32_t cursor = 0;
    uint32_t anchor = 0;
};

// GLFW-compatible key event (key/action/mods use GLFW numbering so the host can
// forward them directly). `keyval` is an X11 keysym when available; 0 asks the
// service/backend to derive it from `key` + `mods` through ime::keyval_for_key().
struct ImeKeyEvent {
    int key = 0;
    int scancode = 0;
    int action = 1; // 1 = press, 3 = repeat (GLFW)
    int mods = 0;
    uint32_t keyval = 0;
    uint32_t codepoint = 0;
    bool is_char = false;
};

struct ImeKeyResult {
    bool handled = false;
    bool suppress_text = false;
};

struct ImeCandidate {
    std::string text{};
    std::string label{};
};

struct ImeCandidateList {
    std::vector<ImeCandidate> candidates{};
    uint32_t cursor = 0;
    uint32_t page_size = 0;
    bool visible = false;
};

// One backend/service event. Most fields are unused for a given type; keeping
// a single value type makes queues, fake injection and app callbacks simple.
struct ImeEvent {
    ImeEventType type = ImeEventType::Reset;
    ImePreedit preedit{};
    std::string text{};
    int offset = 0;
    int n_chars = 0;
    uint32_t keyval = 0;
    uint32_t keycode = 0;
    uint32_t state = 0;
    ImeCandidateList candidates{};
    ImeCapabilities capabilities{};
    ImeBackendState backend_state = ImeBackendState::Stopped;

    static ImeEvent preedit_update(ImePreedit p) {
        ImeEvent e;
        e.type = ImeEventType::PreeditUpdate;
        e.preedit = std::move(p);
        return e;
    }
    static ImeEvent preedit_clear() {
        ImeEvent e;
        e.type = ImeEventType::PreeditClear;
        return e;
    }
    static ImeEvent commit(std::string text) {
        ImeEvent e;
        e.type = ImeEventType::Commit;
        e.text = std::move(text);
        return e;
    }
    static ImeEvent delete_surrounding(int offset_chars, int n_chars) {
        ImeEvent e;
        e.type = ImeEventType::DeleteSurroundingText;
        e.offset = offset_chars;
        e.n_chars = n_chars;
        return e;
    }
    static ImeEvent forward_key(uint32_t keyval, uint32_t keycode, uint32_t state) {
        ImeEvent e;
        e.type = ImeEventType::ForwardKey;
        e.keyval = keyval;
        e.keycode = keycode;
        e.state = state;
        return e;
    }
    static ImeEvent reset_event() {
        ImeEvent e;
        e.type = ImeEventType::Reset;
        return e;
    }
    static ImeEvent candidates_update(ImeCandidateList list) {
        ImeEvent e;
        e.type = ImeEventType::CandidatesUpdate;
        e.candidates = std::move(list);
        return e;
    }
    static ImeEvent candidates_clear() {
        ImeEvent e;
        e.type = ImeEventType::CandidatesClear;
        return e;
    }
};

// Host bridges supplied by the app: display/window handles are opaque so the
// public header stays platform-neutral.
struct ImeHostContext {
    void* x11_display = nullptr;
    unsigned long long x11_window = 0;
    void* win32_hwnd = nullptr;
    void* ns_view = nullptr;
    bool wayland = false; // cursor rects are relative to the window
};

} // namespace bamboo::ime
