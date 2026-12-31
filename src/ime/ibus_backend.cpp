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

#include <bamboo/ime/IbusImeBackend.hpp>

#include <bamboo/core/log.hpp>
#include <bamboo/ime/ImeKeyMap.hpp>
#include <bamboo/ime/ImeText.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(BAMBOO_HAVE_IBUS)
#include <cerrno>
#include <csignal>
#include <gio/gio.h>
#endif

namespace bamboo::ime {

#if defined(BAMBOO_HAVE_IBUS)

namespace {

constexpr uint32_t kIbusCapPreedit = 1u << 0;
constexpr uint32_t kIbusCapLookupTable = 1u << 2;
constexpr uint32_t kIbusCapFocus = 1u << 3;
constexpr uint32_t kIbusCapSurrounding = 1u << 5;
constexpr const char* kInputContextInterface = "org.freedesktop.IBus.InputContext";
constexpr const char* kBusInterface = "org.freedesktop.IBus";
constexpr const char* kServiceInterface = "org.freedesktop.IBus.Service";
constexpr const char* kInputContextPrefix = "/org/freedesktop/IBus/InputContext_";

// False only when the daemon that wrote the bus file is known to be gone.
bool daemon_alive(const std::string& pid_text) {
    const long pid = std::strtol(pid_text.c_str(), nullptr, 10);
    if (pid <= 0) return true;
    return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno != ESRCH;
}

// Address stored in an IBus bus file. Empty if the file has none or if it was
// left behind by a daemon that no longer runs (IBus never cleans them up).
std::string read_bus_address_from_file(const std::filesystem::path& file) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) return {};
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    constexpr std::string_view address_key = "IBUS_ADDRESS=";
    constexpr std::string_view pid_key = "IBUS_DAEMON_PID=";
    std::string address;
    std::string pid;
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.rfind(address_key, 0) == 0) {
            address = line.substr(address_key.size());
        } else if (line.rfind(pid_key, 0) == 0) {
            pid = line.substr(pid_key.size());
        }
    }
    return daemon_alive(pid) ? address : std::string{};
}

std::string ibus_bus_dir() {
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
        return std::string(xdg) + "/ibus/bus";
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        return std::string(home) + "/.config/ibus/bus";
    }
    return {};
}

// Bus files are named "<machine-id>-unix-<display>", where <display> is
// WAYLAND_DISPLAY verbatim ("wayland-0") or the X11 display number ("0").
// Returns the name endings to look for, best match first.
std::vector<std::string> bus_file_suffixes() {
    std::vector<std::string> suffixes;
    if (const char* wayland = std::getenv("WAYLAND_DISPLAY"); wayland && *wayland) {
        std::string name(wayland);
        while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) name.pop_back();
        if (!name.empty()) suffixes.push_back("-unix-" + name);
    }
    if (const char* display = std::getenv("DISPLAY"); display && *display) {
        std::string d(display);
        const size_t colon = d.rfind(':');
        std::string number = colon == std::string::npos ? d : d.substr(colon + 1);
        const size_t dot = number.find('.');
        if (dot != std::string::npos) number = number.substr(0, dot);
        if (!number.empty()) suffixes.push_back("-unix-" + number);
    }
    return suffixes;
}

std::string discover_bus_address(const ImeConfig& config, bool allow_session_fallback) {
    if (!config.ibus.address.empty()) return config.ibus.address;
    if (const char* env = std::getenv("IBUS_ADDRESS"); env && *env) return env;
    const std::string dir = ibus_bus_dir();
    if (!dir.empty()) {
        std::error_code ec;
        std::filesystem::directory_iterator it(dir, ec);
        const std::vector<std::string> suffixes = bus_file_suffixes();
        // Lower rank is better; suffixes.size() means "any other live daemon".
        size_t best_rank = suffixes.size() + 1;
        std::string best;
        for (; !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
            const std::string name = it->path().filename().string();
            const size_t rank = size_t(
                std::find_if(suffixes.begin(), suffixes.end(),
                             [&](const std::string& suffix) { return name.ends_with(suffix); }) -
                suffixes.begin());
            if (rank >= best_rank) continue;
            std::string address = read_bus_address_from_file(it->path());
            if (address.empty()) continue;
            best_rank = rank;
            best = std::move(address);
        }
        if (!best.empty()) return best;
    }
    if (!allow_session_fallback) return {};
    // Last resort: the session bus (some setups expose org.freedesktop.IBus
    // there instead of a private bus file).
    GError* error = nullptr;
    gchar* address = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    std::string out;
    if (address) {
        out = address;
        g_free(address);
    }
    if (error) g_error_free(error);
    return out;
}

// Unwraps GVariant payloads for IBus serialized objects (IBusText is
// ("IBusText", a{sv}, "text", variant attrs)).
std::string variant_text(GVariant* value) {
    if (!value) return {};
    if (g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
        GVariant* child = g_variant_get_variant(value);
        std::string out = variant_text(child);
        if (child) g_variant_unref(child);
        return out;
    }
    if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING) ||
        g_variant_is_of_type(value, G_VARIANT_TYPE_OBJECT_PATH)) {
        return std::string(g_variant_get_string(value, nullptr));
    }
    if (g_variant_is_container(value)) {
        if (g_variant_is_of_type(value, G_VARIANT_TYPE_TUPLE)) {
            const gsize n = g_variant_n_children(value);
            if (n >= 3) {
                GVariant* c0 = g_variant_get_child_value(value, 0);
                if (g_variant_is_of_type(c0, G_VARIANT_TYPE_STRING) &&
                    g_strcmp0(g_variant_get_string(c0, nullptr), "IBusText") == 0) {
                    GVariant* c2 = g_variant_get_child_value(value, 2);
                    std::string out = variant_text(c2);
                    g_variant_unref(c2);
                    g_variant_unref(c0);
                    return out;
                }
                g_variant_unref(c0);
            }
            for (gsize i = 0; i < n; ++i) {
                GVariant* child = g_variant_get_child_value(value, i);
                std::string candidate = variant_text(child);
                if (child) g_variant_unref(child);
                if (!candidate.empty()) return candidate;
            }
        } else if (g_variant_is_of_type(value, G_VARIANT_TYPE_ARRAY)) {
            const gsize n = g_variant_n_children(value);
            for (gsize i = 0; i < n; ++i) {
                GVariant* child = g_variant_get_child_value(value, i);
                std::string candidate = variant_text(child);
                if (child) g_variant_unref(child);
                if (!candidate.empty()) return candidate;
            }
        }
    }
    return {};
}

GVariant* unwrap_variant(GVariant* value) {
    GVariant* current = value ? g_variant_ref(value) : nullptr;
    while (current && g_variant_is_of_type(current, G_VARIANT_TYPE_VARIANT)) {
        GVariant* inner = g_variant_get_variant(current);
        g_variant_unref(current);
        current = inner;
    }
    return current;
}

// Serialized IBusText variant ("IBusText", a{sv}, "text", IBusAttrList).
// IBus 1.5.29 crashes the daemon when SetSurroundingText is called on a
// focused context with a plain string variant, so we always send IBusText.
GVariant* make_ibus_text_variant(const std::string& text) {
    GVariantBuilder attr_list_dict;
    g_variant_builder_init(&attr_list_dict, G_VARIANT_TYPE("a{sv}"));
    GVariantBuilder attr_list_variants;
    g_variant_builder_init(&attr_list_variants, G_VARIANT_TYPE("av"));
    GVariantBuilder attr_list;
    g_variant_builder_init(&attr_list, G_VARIANT_TYPE("(sa{sv}av)"));
    g_variant_builder_add(&attr_list, "s", "IBusAttrList");
    g_variant_builder_add_value(&attr_list, g_variant_builder_end(&attr_list_dict));
    g_variant_builder_add_value(&attr_list, g_variant_builder_end(&attr_list_variants));
    GVariant* attrlist = g_variant_ref_sink(g_variant_builder_end(&attr_list));

    GVariantBuilder text_attrs;
    g_variant_builder_init(&text_attrs, G_VARIANT_TYPE("a{sv}"));
    GVariant* text_variant = g_variant_ref_sink(g_variant_new(
        "(s@a{sv}sv)", "IBusText", g_variant_builder_end(&text_attrs), text.c_str(),
        attrlist));
    g_variant_unref(attrlist);
    return text_variant;
}

uint32_t preedit_cursor_to_bytes(const std::string& text, uint32_t cursor_chars) {
    const uint32_t chars = utf8_char_count(text);
    if (cursor_chars <= chars) return utf8_char_to_byte(text, cursor_chars);
    return std::min(cursor_chars, uint32_t(text.size()));
}

ImeCandidateList parse_lookup_table(GVariant* raw_table, bool visible) {
    ImeCandidateList out;
    GVariant* table = unwrap_variant(raw_table);
    if (!table) return out;
    if (g_variant_is_of_type(table, G_VARIANT_TYPE_TUPLE) &&
        g_variant_n_children(table) >= 8) {
        const gsize n = g_variant_n_children(table);
        GVariant* c0 = g_variant_get_child_value(table, 0);
        const bool is_table = g_variant_is_of_type(c0, G_VARIANT_TYPE_STRING) &&
                              g_strcmp0(g_variant_get_string(c0, nullptr),
                                        "IBusLookupTable") == 0;
        g_variant_unref(c0);
        if (!is_table) {
            g_variant_unref(table);
            return out;
        }
        GVariant* page = g_variant_get_child_value(table, 2);
        GVariant* cursor = g_variant_get_child_value(table, 3);
        out.page_size = g_variant_get_uint32(page);
        out.cursor = g_variant_get_uint32(cursor);
        g_variant_unref(page);
        g_variant_unref(cursor);
        GVariant* candidates = g_variant_get_child_value(table, 7);
        const gsize count = g_variant_n_children(candidates);
        std::vector<std::string> labels;
        if (n >= 9) {
            GVariant* labels_v = g_variant_get_child_value(table, 8);
            const gsize label_count = g_variant_n_children(labels_v);
            labels.reserve(label_count);
            for (gsize i = 0; i < label_count; ++i) {
                GVariant* item = g_variant_get_child_value(labels_v, i);
                labels.push_back(variant_text(item));
                if (item) g_variant_unref(item);
            }
            g_variant_unref(labels_v);
        }
        for (gsize i = 0; i < count; ++i) {
            GVariant* item = g_variant_get_child_value(candidates, i);
            ImeCandidate cand;
            cand.text = variant_text(item);
            if (i < labels.size()) cand.label = labels[i];
            if (item) g_variant_unref(item);
            if (!cand.text.empty()) out.candidates.push_back(std::move(cand));
        }
        g_variant_unref(candidates);
        out.visible = visible && !out.candidates.empty();
    }
    g_variant_unref(table);
    return out;
}

} // namespace

struct IbusImeBackend::Impl {
    ImeConfig config{};
    ImeHostContext host{};
    std::string address{};
    std::string context_path{};
    GDBusConnection* connection = nullptr;
    GMainContext* context = nullptr;
    GMainLoop* loop = nullptr;
    guint subscription = 0;
    std::thread worker{};
    std::mutex mutex{};
    std::condition_variable cv{};
    bool ready = false;
    bool setup_ok = false;
    std::string setup_error{};
    bool stop_requested = false;
    std::vector<ImeEvent> queue{};
    std::atomic<bool> started{false};
    std::atomic<ImeBackendState> state{ImeBackendState::Stopped};
    ImeCapabilities capabilities{};
    WakeCallback wake{};
    // Worker-thread-only preedit cache used by ShowPreeditText/HidePreeditText.
    std::string last_preedit_text{};
    uint32_t last_preedit_cursor = 0;
    // UI-thread-only context caches.
    ImeRect last_rect{};
    bool has_rect = false;

    void enqueue(ImeEvent event) {
        WakeCallback wake_copy;
        {
            std::lock_guard<std::mutex> lock(mutex);
            queue.push_back(std::move(event));
            wake_copy = wake;
        }
        if (wake_copy) wake_copy();
    }

    GVariant* call(const char* interface_name, const char* method, GVariant* params,
                   const GVariantType* reply_type, int timeout_ms) {
        if (!connection || context_path.empty()) return nullptr;
        GError* error = nullptr;
        GVariant* reply = g_dbus_connection_call_sync(
            connection, config.ibus.service_name.c_str(), context_path.c_str(),
            interface_name, method, params, reply_type, G_DBUS_CALL_FLAGS_NONE,
            timeout_ms, nullptr, &error);
        if (error) {
            BAMBOO_TRACE("ime/ibus: %s failed: %s", method, error->message);
            g_error_free(error);
            return nullptr;
        }
        return reply;
    }

    static void on_signal(GDBusConnection*, const gchar*, const gchar*,
                          const gchar*, const gchar* signal_name, GVariant* parameters,
                          gpointer user_data) {
        auto* impl = static_cast<Impl*>(user_data);
        if (!impl || !signal_name || !parameters) return;
        const bool trace = std::getenv("BAMBOO_IME_TRACE") != nullptr;
        if (trace) {
            gchar* printed = g_variant_print(parameters, true);
            BAMBOO_TRACE("ime/ibus: signal %s %s", signal_name,
                         printed ? printed : "?");
            if (printed) g_free(printed);
        }
        if (std::strcmp(signal_name, "CommitText") == 0) {
            if (g_variant_n_children(parameters) >= 1) {
                GVariant* payload = g_variant_get_child_value(parameters, 0);
                std::string text = variant_text(payload);
                g_variant_unref(payload);
                if (!text.empty()) impl->enqueue(ImeEvent::commit(std::move(text)));
            }
        } else if (std::strcmp(signal_name, "UpdatePreeditText") == 0 ||
                   std::strcmp(signal_name, "UpdatePreeditTextWithMode") == 0) {
            const gsize n = g_variant_n_children(parameters);
            if (n >= 2) {
                GVariant* payload = g_variant_get_child_value(parameters, 0);
                std::string text = variant_text(payload);
                g_variant_unref(payload);
                uint32_t cursor_chars = 0;
                bool visible = true;
                GVariant* cursor_v = g_variant_get_child_value(parameters, 1);
                if (g_variant_is_of_type(cursor_v, G_VARIANT_TYPE_UINT32)) {
                    cursor_chars = g_variant_get_uint32(cursor_v);
                }
                g_variant_unref(cursor_v);
                if (n >= 3) {
                    GVariant* visible_v = g_variant_get_child_value(parameters, 2);
                    if (g_variant_is_of_type(visible_v, G_VARIANT_TYPE_BOOLEAN)) {
                        visible = g_variant_get_boolean(visible_v);
                    }
                    g_variant_unref(visible_v);
                }
                const uint32_t cursor = preedit_cursor_to_bytes(text, cursor_chars);
                impl->last_preedit_text = text;
                impl->last_preedit_cursor = cursor;
                if (visible && !text.empty()) {
                    ImePreedit preedit;
                    preedit.text = std::move(text);
                    preedit.cursor = cursor;
                    preedit.visible = true;
                    impl->enqueue(ImeEvent::preedit_update(std::move(preedit)));
                } else {
                    impl->enqueue(ImeEvent::preedit_clear());
                }
            }
        } else if (std::strcmp(signal_name, "ShowPreeditText") == 0) {
            if (!impl->last_preedit_text.empty()) {
                ImePreedit preedit;
                preedit.text = impl->last_preedit_text;
                preedit.cursor = impl->last_preedit_cursor;
                preedit.visible = true;
                impl->enqueue(ImeEvent::preedit_update(std::move(preedit)));
            }
        } else if (std::strcmp(signal_name, "HidePreeditText") == 0) {
            impl->enqueue(ImeEvent::preedit_clear());
        } else if (std::strcmp(signal_name, "DeleteSurroundingText") == 0) {
            if (g_variant_n_children(parameters) >= 2) {
                GVariant* off_v = g_variant_get_child_value(parameters, 0);
                GVariant* n_v = g_variant_get_child_value(parameters, 1);
                int offset = 0;
                int n_chars = 0;
                if (g_variant_is_of_type(off_v, G_VARIANT_TYPE_INT32)) {
                    offset = g_variant_get_int32(off_v);
                } else if (g_variant_is_of_type(off_v, G_VARIANT_TYPE_UINT32)) {
                    offset = int(g_variant_get_uint32(off_v));
                }
                if (g_variant_is_of_type(n_v, G_VARIANT_TYPE_UINT32)) {
                    n_chars = int(g_variant_get_uint32(n_v));
                } else if (g_variant_is_of_type(n_v, G_VARIANT_TYPE_INT32)) {
                    n_chars = g_variant_get_int32(n_v);
                }
                g_variant_unref(off_v);
                g_variant_unref(n_v);
                if (n_chars > 0) {
                    impl->enqueue(ImeEvent::delete_surrounding(offset, n_chars));
                }
            }
        } else if (std::strcmp(signal_name, "ForwardKeyEvent") == 0) {
            if (g_variant_n_children(parameters) >= 3) {
                GVariant* kv = g_variant_get_child_value(parameters, 0);
                GVariant* kc = g_variant_get_child_value(parameters, 1);
                GVariant* st = g_variant_get_child_value(parameters, 2);
                const uint32_t keyval = g_variant_get_uint32(kv);
                const uint32_t keycode = g_variant_get_uint32(kc);
                const uint32_t state = g_variant_get_uint32(st);
                g_variant_unref(kv);
                g_variant_unref(kc);
                g_variant_unref(st);
                impl->enqueue(ImeEvent::forward_key(keyval, keycode, state));
            }
        } else if (std::strcmp(signal_name, "UpdateLookupTable") == 0) {
            if (g_variant_n_children(parameters) >= 1) {
                GVariant* table = g_variant_get_child_value(parameters, 0);
                bool visible = true;
                if (g_variant_n_children(parameters) >= 2) {
                    GVariant* v = g_variant_get_child_value(parameters, 1);
                    if (g_variant_is_of_type(v, G_VARIANT_TYPE_BOOLEAN)) {
                        visible = g_variant_get_boolean(v);
                    }
                    g_variant_unref(v);
                }
                ImeCandidateList list = parse_lookup_table(table, visible);
                g_variant_unref(table);
                if (list.visible) {
                    impl->enqueue(ImeEvent::candidates_update(std::move(list)));
                } else {
                    impl->enqueue(ImeEvent::candidates_clear());
                }
            }
        } else if (std::strcmp(signal_name, "HideLookupTable") == 0) {
            impl->enqueue(ImeEvent::candidates_clear());
        }
    }

    void worker_main() {
        GMainContext* ctx = g_main_context_new();
        g_main_context_push_thread_default(ctx);
        context = ctx;

        GError* error = nullptr;
        connection = g_dbus_connection_new_for_address_sync(
            address.c_str(),
            GDBusConnectionFlags(G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                                 G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
            nullptr, nullptr, &error);
        if (!connection) {
            setup_error = error && error->message ? error->message : "connect failed";
            if (error) g_error_free(error);
            finish_setup(false);
            return;
        }

        GVariant* reply = g_dbus_connection_call_sync(
            connection, config.ibus.service_name.c_str(),
            config.ibus.object_path.c_str(), kBusInterface, "CreateInputContext",
            g_variant_new("(s)", config.ibus.client_name.c_str()),
            G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE,
            config.ibus.connect_timeout_ms, nullptr, &error);
        if (!reply) {
            setup_error = error && error->message ? error->message
                                                  : "CreateInputContext failed";
            if (error) g_error_free(error);
            cleanup_connection();
            finish_setup(false);
            return;
        }
        const gchar* path = nullptr;
        g_variant_get(reply, "(&o)", &path);
        context_path = path ? path : "";
        g_variant_unref(reply);

        // Advertise focus + preedit + lookup table + surrounding text before
        // FocusIn (IBus rejects FocusIn without the FOCUS capability).
        const uint32_t caps_mask =
            kIbusCapPreedit | kIbusCapLookupTable | kIbusCapFocus | kIbusCapSurrounding;
        GVariant* caps_reply = call(kInputContextInterface, "SetCapabilities",
                                    g_variant_new("(u)", caps_mask), nullptr,
                                    config.ibus.call_timeout_ms);
        if (caps_reply) g_variant_unref(caps_reply);

        subscription = g_dbus_connection_signal_subscribe(
            connection, config.ibus.service_name.c_str(), kInputContextInterface,
            nullptr, context_path.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
            &Impl::on_signal, this, nullptr);

        loop = g_main_loop_new(ctx, FALSE);
        {
            std::lock_guard<std::mutex> lock(mutex);
            ready = true;
            setup_ok = true;
        }
        cv.notify_all();
        g_main_loop_run(loop);
        cleanup_connection();
        {
            std::lock_guard<std::mutex> lock(mutex);
            ready = false;
        }
        g_main_context_pop_thread_default(ctx);
        g_main_context_unref(ctx);
        context = nullptr;
    }

    void finish_setup(bool ok) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            ready = true;
            setup_ok = ok;
        }
        cv.notify_all();
        if (!ok && context) {
            g_main_context_pop_thread_default(context);
            g_main_context_unref(context);
            context = nullptr;
        }
    }

    void cleanup_connection() {
        if (connection && subscription) {
            g_dbus_connection_signal_unsubscribe(connection, subscription);
            subscription = 0;
        }
        if (loop) {
            g_main_loop_unref(loop);
            loop = nullptr;
        }
        if (connection) {
            g_object_unref(connection);
            connection = nullptr;
        }
    }

    static gboolean quit_loop_cb(gpointer data) {
        if (GMainLoop* loop_ptr = static_cast<GMainLoop*>(data)) {
            g_main_loop_quit(loop_ptr);
        }
        return G_SOURCE_REMOVE;
    }
};

#else

struct IbusImeBackend::Impl {
    bool started = false;
    ImeBackendState state = ImeBackendState::Stopped;
    ImeCapabilities capabilities{};
    std::string address{};
    std::string context_path{};
};

#endif

IbusImeBackend::IbusImeBackend() : m_impl(std::make_unique<Impl>()) {}

IbusImeBackend::~IbusImeBackend() { stop(); }

bool IbusImeBackend::available() const {
#if defined(BAMBOO_HAVE_IBUS)
    ImeConfig config = ImeConfig::defaults();
    if (const char* env = std::getenv("BAMBOO_IME_IBUS_ADDRESS"); env && *env) {
        config.ibus.address = env;
    }
    return !discover_bus_address(config, false).empty();
#else
    return false;
#endif
}

bool IbusImeBackend::start(const ImeConfig& config, const ImeHostContext& host,
                           std::string* error) {
#if defined(BAMBOO_HAVE_IBUS)
    if (m_impl->started.load()) stop();
    Impl& impl = *m_impl;
    impl.config = config;
    impl.host = host;
    impl.address = discover_bus_address(config, true);
    if (impl.address.empty()) {
        if (error) *error = "IBus bus address not found (IBUS_ADDRESS / ~/.config/ibus/bus)";
        impl.state = ImeBackendState::Unavailable;
        return false;
    }
    impl.capabilities = ImeCapabilities{};
    impl.capabilities.preedit = true;
    impl.capabilities.commit = true;
    impl.capabilities.surrounding_text = true;
    impl.capabilities.cursor_rect = true;
    impl.capabilities.delete_surrounding = true;
    impl.capabilities.forward_key = true;
    impl.capabilities.candidates = true;
    impl.capabilities.focus = true;
    impl.last_preedit_text.clear();
    impl.last_preedit_cursor = 0;
    impl.has_rect = false;
    {
        std::lock_guard<std::mutex> lock(impl.mutex);
        impl.ready = false;
        impl.setup_ok = false;
        impl.setup_error.clear();
        impl.queue.clear();
    }
    impl.state = ImeBackendState::Starting;
    impl.worker = std::thread([&impl] { impl.worker_main(); });
    {
        std::unique_lock<std::mutex> lock(impl.mutex);
        const auto timeout =
            std::chrono::milliseconds(config.ibus.connect_timeout_ms + 2000);
        impl.cv.wait_for(lock, timeout, [&impl] { return impl.ready; });
        if (!impl.ready) {
            lock.unlock();
            if (error) *error = "timed out connecting to IBus";
            // Ask the worker to bail out if it ever gets a loop; join may wait
            // for the GDBus connect timeout but bad addresses fail quickly.
            if (impl.worker.joinable()) impl.worker.join();
            impl.state = ImeBackendState::Failed;
            return false;
        }
        if (!impl.setup_ok) {
            const std::string message = impl.setup_error;
            lock.unlock();
            if (impl.worker.joinable()) impl.worker.join();
            if (error) *error = "IBus: " + message;
            impl.state = ImeBackendState::Failed;
            return false;
        }
    }
    impl.started.store(true);
    impl.state = ImeBackendState::Active;
    if (error) error->clear();
    (void)host;
    return true;
#else
    (void)config;
    (void)host;
    if (error) {
        *error = "IBus backend was not compiled (gio-2.0 missing at configure time)";
    }
    m_impl->state = ImeBackendState::Unavailable;
    return false;
#endif
}

void IbusImeBackend::stop() {
#if defined(BAMBOO_HAVE_IBUS)
    Impl& impl = *m_impl;
    if (!impl.started.exchange(false)) {
        if (impl.worker.joinable()) impl.worker.join();
        impl.state = ImeBackendState::Stopped;
        return;
    }
    if (impl.connection && !impl.context_path.empty()) {
        GError* error = nullptr;
        GVariant* reply = g_dbus_connection_call_sync(
            impl.connection, impl.config.ibus.service_name.c_str(),
            impl.context_path.c_str(), kServiceInterface, "Destroy", nullptr, nullptr,
            G_DBUS_CALL_FLAGS_NONE, impl.config.ibus.call_timeout_ms, nullptr,
            &error);
        if (reply) g_variant_unref(reply);
        if (error) g_error_free(error);
    }
    if (impl.context) {
        g_main_context_invoke(impl.context, &Impl::quit_loop_cb, impl.loop);
    }
    if (impl.worker.joinable()) impl.worker.join();
    {
        std::lock_guard<std::mutex> lock(impl.mutex);
        impl.queue.clear();
    }
    impl.context_path.clear();
    impl.state = ImeBackendState::Stopped;
#else
    m_impl->started = false;
    m_impl->state = ImeBackendState::Stopped;
#endif
}

bool IbusImeBackend::started() const {
#if defined(BAMBOO_HAVE_IBUS)
    return m_impl->started.load();
#else
    return m_impl->started;
#endif
}

ImeBackendState IbusImeBackend::state() const {
#if defined(BAMBOO_HAVE_IBUS)
    return m_impl->state.load();
#else
    return m_impl->state;
#endif
}
ImeCapabilities IbusImeBackend::capabilities() const { return m_impl->capabilities; }

std::string IbusImeBackend::bus_address() const {
#if defined(BAMBOO_HAVE_IBUS)
    return m_impl->address;
#else
    return {};
#endif
}

std::string IbusImeBackend::context_path() const {
#if defined(BAMBOO_HAVE_IBUS)
    return m_impl->context_path;
#else
    return {};
#endif
}

void IbusImeBackend::focus_in() {
#if defined(BAMBOO_HAVE_IBUS)
    Impl& impl = *m_impl;
    if (!impl.started.load()) return;
    if (GVariant* reply = impl.call(kInputContextInterface, "FocusIn", nullptr, nullptr,
                                    impl.config.ibus.call_timeout_ms)) {
        g_variant_unref(reply);
    }
    if (impl.has_rect) {
        set_cursor_rect(impl.last_rect);
    }
#endif
}

void IbusImeBackend::focus_out() {
#if defined(BAMBOO_HAVE_IBUS)
    Impl& impl = *m_impl;
    if (!impl.started.load()) return;
    if (GVariant* reply = impl.call(kInputContextInterface, "FocusOut", nullptr, nullptr,
                                    impl.config.ibus.call_timeout_ms)) {
        g_variant_unref(reply);
    }
#endif
}

void IbusImeBackend::reset() {
#if defined(BAMBOO_HAVE_IBUS)
    Impl& impl = *m_impl;
    if (!impl.started.load()) return;
    if (GVariant* reply = impl.call(kInputContextInterface, "Reset", nullptr, nullptr,
                                    impl.config.ibus.call_timeout_ms)) {
        g_variant_unref(reply);
    }
#endif
}

bool IbusImeBackend::process_key_event(const ImeKeyEvent& event) {
#if defined(BAMBOO_HAVE_IBUS)
    Impl& impl = *m_impl;
    if (!impl.started.load()) return false;
    if (event.action != 1 && event.action != 3) return false;
    uint32_t keyval = event.keyval;
    if (keyval == 0) keyval = keyval_from_key(event.key, event.mods);
    const uint32_t keycode = event.scancode > 0 ? uint32_t(event.scancode) : 0u;
    const uint32_t state = ibus_state_from_mods(event.mods);
    GVariant* reply = impl.call(
        kInputContextInterface, "ProcessKeyEvent",
        g_variant_new("(uuu)", keyval, keycode, state), G_VARIANT_TYPE("(b)"),
        impl.config.ibus.call_timeout_ms);
    if (!reply) return false;
    gboolean handled = FALSE;
    g_variant_get(reply, "(b)", &handled);
    g_variant_unref(reply);
    return handled != FALSE;
#else
    (void)event;
    return false;
#endif
}

void IbusImeBackend::set_cursor_rect(const ImeRect& rect) {
#if defined(BAMBOO_HAVE_IBUS)
    Impl& impl = *m_impl;
    if (impl.has_rect && impl.last_rect == rect) return;
    impl.last_rect = rect;
    impl.has_rect = true;
    if (!impl.started.load()) return;
    const int x = int((rect.x >= 0.0f ? rect.x + 0.5f : rect.x - 0.5f));
    const int y = int((rect.y >= 0.0f ? rect.y + 0.5f : rect.y - 0.5f));
    const int w = std::max(1, int((rect.w >= 0.0f ? rect.w + 0.5f : rect.w - 0.5f)));
    const int h = std::max(1, int((rect.h >= 0.0f ? rect.h + 0.5f : rect.h - 0.5f)));
    const char* method =
        impl.host.wayland ? "SetCursorLocationRelative" : "SetCursorLocation";
    if (GVariant* reply = impl.call(kInputContextInterface, method,
                                    g_variant_new("(iiii)", x, y, w, h), nullptr,
                                    impl.config.ibus.call_timeout_ms)) {
        g_variant_unref(reply);
    }
#else
    (void)rect;
#endif
}

void IbusImeBackend::set_surrounding_text(const ImeSurroundingText& text) {
#if defined(BAMBOO_HAVE_IBUS)
    Impl& impl = *m_impl;
    if (!impl.started.load()) return;
    const uint32_t cursor_chars = utf8_byte_to_char(text.text, text.cursor);
    const uint32_t anchor_chars = utf8_byte_to_char(text.text, text.anchor);
    GVariant* text_variant = make_ibus_text_variant(text.text);
    GVariant* params = g_variant_new("(vuu)", text_variant, cursor_chars, anchor_chars);
    g_variant_unref(text_variant);
    if (GVariant* reply = impl.call(
            kInputContextInterface, "SetSurroundingText", params, nullptr,
            impl.config.ibus.call_timeout_ms)) {
        g_variant_unref(reply);
    }
#else
    (void)text;
#endif
}

void IbusImeBackend::set_capabilities(const ImeCapabilities& capabilities) {
#if defined(BAMBOO_HAVE_IBUS)
    Impl& impl = *m_impl;
    impl.capabilities = capabilities;
    if (!impl.started.load()) return;
    uint32_t mask = 0;
    if (capabilities.preedit) mask |= kIbusCapPreedit;
    if (capabilities.candidates) mask |= kIbusCapLookupTable;
    if (capabilities.focus) mask |= kIbusCapFocus;
    if (capabilities.surrounding_text) mask |= kIbusCapSurrounding;
    if (mask == 0) mask = kIbusCapFocus;
    if (GVariant* reply = impl.call(kInputContextInterface, "SetCapabilities",
                                    g_variant_new("(u)", mask), nullptr,
                                    impl.config.ibus.call_timeout_ms)) {
        g_variant_unref(reply);
    }
#else
    m_impl->capabilities = capabilities;
#endif
}

void IbusImeBackend::poll(std::vector<ImeEvent>& out) {
#if defined(BAMBOO_HAVE_IBUS)
    Impl& impl = *m_impl;
    std::lock_guard<std::mutex> lock(impl.mutex);
    out.insert(out.end(), std::make_move_iterator(impl.queue.begin()),
               std::make_move_iterator(impl.queue.end()));
    impl.queue.clear();
#else
    (void)out;
#endif
}

void IbusImeBackend::set_wake_callback(WakeCallback callback) {
#if defined(BAMBOO_HAVE_IBUS)
    Impl& impl = *m_impl;
    std::lock_guard<std::mutex> lock(impl.mutex);
    impl.wake = std::move(callback);
#else
    (void)callback;
#endif
}

} // namespace bamboo::ime
