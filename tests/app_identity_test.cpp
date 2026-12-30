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

// App identity + desktop/window icon tests: manifest parsing/validation,
// derived identity, golden .desktop/metainfo/rc/plist, icon codecs/containers,
// XDG user install/remove/ownership/package detection, backend registry/test
// seam, CLI tool artifacts, embedded runtime identity and ES/EN docs parity.

#include <bamboo/platform/desktop/AppIdentity.hpp>
#include <bamboo/platform/desktop/AppManifest.hpp>
#include <bamboo/platform/desktop/Backend.hpp>
#include <bamboo/platform/desktop/DesktopEntry.hpp>
#include <bamboo/platform/desktop/IconImage.hpp>
#include <bamboo/platform/desktop/IconTheme.hpp>
#include <bamboo/core/app.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

using namespace bamboo;
using namespace bamboo::desktop;

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        ++g_failures;
        std::printf("FAIL: %s\n", what);
    }
}

void check_contains(const std::string& haystack, std::string_view needle,
                    const char* what) {
    const bool ok = haystack.find(needle) != std::string::npos;
    if (!ok) {
        ++g_failures;
        std::printf("FAIL: %s (missing '%.*s')\n", what, int(needle.size()), needle.data());
    }
}

void check_fails(const std::string& text, std::string_view expected, const char* what) {
    AppManifest manifest;
    std::string error;
    const bool ok = parse_app_manifest(text, "/tmp", manifest, &error);
    if (ok) {
        ++g_failures;
        std::printf("FAIL: %s (unexpected success)\n", what);
        return;
    }
    if (error.find(expected) == std::string::npos) {
        ++g_failures;
        std::printf("FAIL: %s (error '%s' lacks '%.*s')\n", what, error.c_str(),
                    int(expected.size()), expected.data());
    }
}

std::filesystem::path unique_temp_dir(const char* tag) {
#if defined(_WIN32)
    const int pid = _getpid();
#else
    const int pid = int(::getpid());
#endif
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::filesystem::temp_directory_path() /
           ("bamboo_" + std::string(tag) + "_" + std::to_string(pid) + "_" +
            std::to_string(stamp));
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    std::ostringstream ss;
    ss << file.rdbuf();
    return ss.str();
}

bool write_text(const std::filesystem::path& path, const std::string& text) {
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    file.write(text.data(), std::streamsize(text.size()));
    return bool(file);
}

class EnvGuard {
public:
    explicit EnvGuard(std::initializer_list<const char*> names) {
        for (const char* name : names) {
            const char* v = std::getenv(name);
            m_saved.emplace_back(name, v ? std::optional<std::string>(v) : std::nullopt);
        }
    }
    ~EnvGuard() {
        for (const auto& [name, value] : m_saved) {
            if (value) set_env(name.c_str(), value->c_str());
            else unset_env(name.c_str());
        }
    }
    static void set_env(const char* name, const std::string& value) {
        set_env(name, value.c_str());
    }
    static void set_env(const char* name, const std::filesystem::path& value) {
        set_env(name, value.string());
    }
    static void set_env(const char* name, const char* value) {
#if defined(_WIN32)
        _putenv_s(name, value);
#else
        setenv(name, value, 1);
#endif
    }
    static void unset_env(const char* name) {
#if defined(_WIN32)
        _putenv_s(name, "");
#else
        unsetenv(name);
#endif
    }

private:
    std::vector<std::pair<std::string, std::optional<std::string>>> m_saved;
};

std::string minimal_manifest_json() {
    return R"JSON({
  "id": "com.example.TestApp",
  "name": "Test App",
  "comment": "A test application",
  "icon": { "master": "icon.png" }
})JSON";
}

AppIdentity sample_identity() {
    AppIdentity id;
    id.app_id = "com.example.TestApp";
    id.wm_class = "TestApp";
    id.icon.name = "com.example.TestApp";
    id.icon.svg = "<svg xmlns=\"http://www.w3.org/2000/svg\"><rect width=\"16\" height=\"16\"/></svg>";
    id.icon.symbolic_svg = "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\"><circle cx=\"12\" cy=\"12\" r=\"4\"/></svg>";
    for (int size : {16, 32}) {
        IconBitmap b;
        b.width = size;
        b.height = size;
        b.rgba.assign(std::size_t(size) * std::size_t(size) * 4u, 0);
        for (std::size_t i = 0; i < b.rgba.size(); i += 4) {
            b.rgba[i + 0] = std::uint8_t(size);
            b.rgba[i + 1] = 120;
            b.rgba[i + 2] = 40;
            b.rgba[i + 3] = 255;
        }
        id.icon.bitmaps.push_back(std::move(b));
    }
    DesktopOptions& d = id.desktop;
    d.name = "Test App";
    d.comment = "A test application";
    d.generic_name = "Tester";
    d.categories = {"Utility", "Development"};
    d.mime_types = {"application/x-test", "text/plain"};
    d.keywords = {"test", "identity"};
    d.exec = "test-app";
    d.exec_args = {"%F"};
    d.actions.push_back({"new-window", "New Window", {"--new-window"}});
    d.version = "1.2.3";
    d.license = "MIT";
    d.homepage = "https://example.com/test";
    d.developer_name = "Example";
    return id;
}

void test_manifest_parsing() {
    const std::filesystem::path source = BAMBOO_SOURCE_DIR;
    const std::string probe_manifest =
        (source / "examples/icon_probe/assets/app.bamboo.json").string();
    AppManifest manifest;
    std::string error;
    check(load_app_manifest(probe_manifest, manifest, &error),
          "load IconProbe manifest");
    if (!error.empty()) std::printf("  manifest error: %s\n", error.c_str());
    check(manifest.identity.app_id == "dev.bamboui.IconProbe", "manifest app_id");
    check(manifest.identity.wm_class == "IconProbe", "derived wm_class from last segment");
    check(resolved_icon_name(manifest.identity) == "dev.bamboui.IconProbe",
          "derived icon name");
    check(manifest.identity.desktop.exec == "bamboo_icon_probe_example",
          "manifest exec");
    check(manifest.icon_sizes.size() == 7, "manifest icon sizes count");
    check(std::is_sorted(manifest.icon_sizes.begin(), manifest.icon_sizes.end()),
          "icon sizes sorted");
    check(load_manifest_icon(manifest, manifest.identity, &error),
          "decode IconProbe master/icons");
    check(manifest.identity.icon.bitmaps.size() == manifest.icon_sizes.size(),
          "bitmaps match sizes");
    check(!manifest.identity.icon.svg.empty(), "scalable svg loaded");
    check(!manifest.identity.icon.symbolic_svg.empty(), "symbolic svg loaded");

    // Derivation helpers.
    check(valid_app_id("com.example.App"), "valid app id");
    check(!valid_app_id("com.example.App.desktop"), "reject .desktop suffix");
    check(valid_app_id("com.example"), "two segment id allowed");
    check(!valid_app_id("single"), "reject single segment");
    check(!valid_app_id("com.1bad.App"), "reject digit segment");
    check(!valid_app_id("com.exa mple.App"), "reject space in id");
    check(derive_wm_class("com.scrakk.LuxuryCam") == "LuxuryCam", "derive wm class");
    check(desktop_file_name("com.scrakk.LuxuryCam") == "com.scrakk.LuxuryCam.desktop",
          "desktop file name");
    check(metainfo_file_name("com.scrakk.LuxuryCam") == "com.scrakk.LuxuryCam.metainfo.xml",
          "metainfo file name");
    const WindowIdentityHints hints = window_identity_hints(sample_identity());
    check(hints.x11_class_name == "TestApp" && hints.x11_instance_name == "TestApp",
          "x11 hints");
    check(hints.wayland_app_id == "com.example.TestApp", "wayland app id hint");
    check(hints.win32_app_user_model_id == "com.example.TestApp", "win32 AUMID hint");
    check(hints.desktop_file == "com.example.TestApp.desktop", "hints desktop file");
    check(hints.icon_name == "com.example.TestApp", "hints icon name");

    // Validation failures with clear errors.
    check_fails(R"({"name":"X","comment":"c","icon":{"master":"i.png"}})", "id",
                "missing id");
    check_fails(R"({"id":"com.example.App.desktop","name":"X","comment":"c","icon":{"master":"i.png"}})",
                "desktop", "id .desktop suffix");
    check_fails(R"({"id":"com.example.App","comment":"c","icon":{"master":"i.png"}})",
                "name", "missing name");
    check_fails(R"({"id":"com.example.App","name":"X","icon":{"master":"i.png"}})",
                "comment", "missing comment");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","bogus":1,"icon":{"master":"i.png"}})",
                "unknown field", "unknown top-level field");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c"})", "icon",
                "missing icon block");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","icon":{}})",
                "master", "missing icon.master");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","icon":{"master":"/abs.png"}})",
                "relative", "absolute icon path");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","icon":{"master":"../i.png"}})",
                "..", "parent traversal icon path");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","icon":{"master":"i.jpg"}})",
                "png", "non-png master");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","icon":{"master":"i.png","sizes":[]}})",
                "sizes", "empty sizes");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","icon":{"master":"i.png","sizes":[16,16]}})",
                "duplicate", "duplicate sizes");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","icon":{"master":"i.png","sizes":[16,17.5]}})",
                "integer", "non-integer size");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","icon":{"master":"i.png","sizes":[99999]}})",
                "range", "out of range size");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","mime_types":["bad"] ,"icon":{"master":"i.png"}})",
                "mime type", "invalid mime");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","mime_types":["a/b","a/b"],"icon":{"master":"i.png"}})",
                "duplicate", "duplicate mime");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","keywords":["a;b"],"icon":{"master":"i.png"}})",
                "';'", "keyword semicolon");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","wm_class":"bad class","icon":{"master":"i.png"}})",
                "wm_class", "invalid wm_class");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","startup_notify":"yes","icon":{"master":"i.png"}})",
                "boolean", "invalid boolean");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","actions":[{"id":"a b","name":"A"}],"icon":{"master":"i.png"}})",
                "actions[0]", "invalid action id");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","actions":[{"id":"a","name":"A"},{"id":"a","name":"B"}],"icon":{"master":"i.png"}})",
                "duplicate action", "duplicate action id");
    check_fails(R"({"id":"com.example.App","name":"X","comment":"c","homepage":"ftp://x","icon":{"master":"i.png"}})",
                "homepage", "invalid homepage");

    // Icon name + wm_class overrides.
    AppManifest custom;
    check(parse_app_manifest(R"({
      "id": "com.example.Override",
      "name": "Override",
      "comment": "c",
      "wm_class": "CustomWM",
      "icon": {"master": "i.png", "name": "custom-icon", "sizes": [16]}
    })",
                             "/tmp", custom, &error),
          "parse overrides");
    check(custom.identity.wm_class == "CustomWM", "wm_class override");
    check(custom.identity.icon.name == "custom-icon", "icon name override");
    check(resolved_icon_name(custom.identity) == "custom-icon", "resolved icon override");

    // Non-square master / non-power-of-two / larger than master.
    const std::filesystem::path tmp = unique_temp_dir("manifest_icons");
    std::filesystem::create_directories(tmp);
    {
        IconBitmap rect;
        rect.width = 48;
        rect.height = 32;
        rect.rgba.assign(48u * 32u * 4u, 255);
        std::vector<std::uint8_t> png;
        check(encode_png_bitmap(rect, png), "encode non-square png");
        write_text(tmp / "rect.png", std::string(png.begin(), png.end()));
        AppManifest m;
        check(parse_app_manifest(
                  R"({"id":"com.example.A","name":"A","comment":"c","icon":{"master":"rect.png","sizes":[16]}})",
                  tmp.string(), m, &error),
              "parse non-square manifest");
        check(!load_manifest_icon(m, m.identity, &error), "reject non-square master");
        check(error.find("square") != std::string::npos, "non-square error message");

        IconBitmap odd;
        odd.width = 48;
        odd.height = 48;
        odd.rgba.assign(48u * 48u * 4u, 255);
        png.clear();
        check(encode_png_bitmap(odd, png), "encode odd png");
        write_text(tmp / "odd.png", std::string(png.begin(), png.end()));
        check(parse_app_manifest(
                  R"({"id":"com.example.A","name":"A","comment":"c","icon":{"master":"odd.png","sizes":[16]}})",
                  tmp.string(), m, &error),
              "parse odd master manifest");
        check(!load_manifest_icon(m, m.identity, &error), "reject non-power-of-two master");
        check(error.find("power of two") != std::string::npos, "power-of-two error message");

        IconBitmap big;
        big.width = 64;
        big.height = 64;
        big.rgba.assign(64u * 64u * 4u, 255);
        png.clear();
        check(encode_png_bitmap(big, png), "encode 64 png");
        write_text(tmp / "big.png", std::string(png.begin(), png.end()));
        check(parse_app_manifest(
                  R"({"id":"com.example.A","name":"A","comment":"c","icon":{"master":"big.png","sizes":[128]}})",
                  tmp.string(), m, &error),
              "parse oversized manifest");
        check(!load_manifest_icon(m, m.identity, &error), "reject size > master");
        check(error.find("larger than the master") != std::string::npos,
              "size > master error message");
    }
    std::filesystem::remove_all(tmp);
}

void test_desktop_entry_golden() {
    check(desktop_exec_argument("%F") == "%F", "field code %F preserved");
    check(desktop_exec_argument("%%") == "%%", "literal %% preserved");
    check(desktop_exec_argument("100%") == "100%%", "literal trailing % escaped");
    check(desktop_exec_argument("%z") == "%%z", "unknown % escaped");
    check(desktop_exec_argument("hello world") == "\"hello world\"", "space quoted");
    check(desktop_exec_argument("") == "\"\"", "empty arg quoted");
    check(desktop_exec_argument("a\"b") == "\"a\\\"b\"", "quote escaped");
    check(desktop_exec_argument("a$b") == "\"a\\$b\"", "dollar escaped");
    check(desktop_exec_argument("a\\b") == "\"a\\\\b\"", "backslash quoted/escaped");
    check(desktop_exec_argument("--out=%u") == "--out=%u", "field code in arg preserved");

    AppIdentity identity = sample_identity();
    identity.desktop.name = "Test \\ App";
    identity.desktop.exec = "my app";
    identity.desktop.exec_args = {"--title=Hello World", "%F", "100%", "a\"b$c"};
    identity.desktop.actions.push_back({"quit", "Quit", {"--quit"}});
    identity.desktop.startup_notify = true;
    const std::string desktop = render_desktop_entry(identity, false);
    check_contains(desktop, "[Desktop Entry]\n", "desktop header");
    check_contains(desktop, "Type=Application\n", "desktop type");
    check_contains(desktop, "Version=1.0\n", "desktop spec version");
    check_contains(desktop, "Name=Test \\\\ App\n", "desktop escaped name");
    check_contains(desktop, "Comment=A test application\n", "desktop comment");
    check_contains(desktop, "GenericName=Tester\n", "desktop generic name");
    check_contains(desktop, "Exec=\"my app\" \"--title=Hello World\" %F 100%% \"a\\\"b\\$c\"\n",
                   "desktop Exec quoting + field codes");
    check_contains(desktop, "Icon=com.example.TestApp\n", "desktop Icon");
    check_contains(desktop, "Terminal=false\n", "desktop Terminal");
    check_contains(desktop, "StartupNotify=true\n", "desktop StartupNotify");
    check_contains(desktop, "StartupWMClass=TestApp\n", "desktop StartupWMClass");
    check_contains(desktop, "Categories=Utility;Development;\n", "desktop Categories");
    check_contains(desktop, "MimeType=application/x-test;text/plain;\n", "desktop MimeType");
    check_contains(desktop, "Keywords=test;identity;\n", "desktop Keywords");
    check_contains(desktop, "Actions=new-window;quit;\n", "desktop Actions");
    check_contains(desktop, "[Desktop Action new-window]\nName=New Window\nExec=\"my app\" --new-window\n",
                   "desktop action group");
    check_contains(desktop, "[Desktop Action quit]\nName=Quit\nExec=\"my app\" --quit\n",
                   "desktop second action");
    check(desktop.find("X-Bamboo-Managed") == std::string::npos,
          "staged desktop has no managed marker");
    const std::string managed = render_desktop_entry(identity, true);
    check(desktop_entry_is_managed(managed), "managed desktop marker detected");
    check(!desktop_entry_is_managed(desktop), "unmanaged desktop not detected");

    const std::string metainfo = render_metainfo_xml(identity, true);
    check_contains(metainfo, "<component type=\"desktop-application\">", "metainfo root");
    check_contains(metainfo, "<id>com.example.TestApp</id>", "metainfo id");
    check_contains(metainfo, "<launchable type=\"desktop-id\">com.example.TestApp.desktop</launchable>",
                   "metainfo launchable");
    check_contains(metainfo, "<icon type=\"stock\">com.example.TestApp</icon>", "metainfo icon");
    check_contains(metainfo, "<binary>my app</binary>", "metainfo binary basename");
    check_contains(metainfo, "<mediatype>application/x-test</mediatype>", "metainfo mediatype");
    check_contains(metainfo, "<category>Utility</category>", "metainfo category");
    check_contains(metainfo, "BambooUI desktop integration (managed)", "metainfo marker");
    check_contains(render_metainfo_xml(identity, false), "<id>com.example.TestApp</id>",
                   "metainfo unmanaged content");

    check(version_tuple("1.2.3") == "1,2,3,0", "version tuple");
    check(version_tuple("0.1.0-beta") == "0,1,0,0", "version tuple suffix");

    const std::string rc = render_win32_rc(identity, "..\\icon.ico");
    check_contains(rc, "#include <winver.h>", "rc header");
    check_contains(rc, "1 ICON \"..\\\\icon.ico\"", "rc icon path escaped");
    check_contains(rc, " FILEVERSION 1,2,3,0", "rc file version");
    check_contains(rc, "VALUE \"ProductName\", \"Test \\\\ App\"", "rc product name");

    const std::string plist = render_info_plist(identity);
    check_contains(plist, "<key>CFBundleIdentifier</key>\n  <string>com.example.TestApp</string>",
                   "plist bundle id");
    check_contains(plist, "<key>CFBundleIconFile</key>\n  <string>icon.icns</string>",
                   "plist icon file");
    check_contains(plist, "<key>CFBundleExecutable</key>\n  <string>my app</string>",
                   "plist executable");
    check_contains(plist, "<string>1.2.3</string>", "plist version");

    const std::string flatpak = render_flatpak_manifest(identity);
    check_contains(flatpak, "app-id: 'com.example.TestApp'", "flatpak app id");
    check_contains(flatpak, "command: 'my app'", "flatpak command");
    check_contains(flatpak, "--socket=wayland", "flatpak wayland finish-arg");
    const std::string snap = render_snapcraft_yaml(identity);
    check_contains(snap, "name: 'com-example-testapp'", "snap sanitized name");
    check_contains(snap, "desktop: snap/gui/com.example.TestApp.desktop", "snap desktop path");
}

void test_icon_codecs() {
    IconBitmap bitmap;
    bitmap.width = 32;
    bitmap.height = 32;
    bitmap.rgba.resize(32u * 32u * 4u);
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            std::uint8_t* p = bitmap.rgba.data() + (std::size_t(y) * 32u + std::size_t(x)) * 4u;
            p[0] = std::uint8_t(x * 8);
            p[1] = std::uint8_t(y * 8);
            p[2] = 200;
            p[3] = 255;
        }
    }
    check(bitmap.valid(), "sample bitmap valid");
    std::vector<std::uint8_t> png;
    std::string error;
    check(encode_png_bitmap(bitmap, png, &error), "encode png");
    check(png.size() > 8 && png[0] == 0x89 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G',
          "PNG magic bytes");
    IconBitmap decoded;
    check(decode_png_bitmap(png.data(), png.size(), decoded, &error), "decode png");
    check(decoded.width == 32 && decoded.height == 32 && decoded.rgba == bitmap.rgba,
          "PNG roundtrip pixels");
    check(!decode_png_bitmap(nullptr, 0, decoded, &error), "decode empty png fails");
    check(error.find("empty") != std::string::npos, "empty png error");

    IconBitmap small = resize_icon_bitmap(bitmap, 16, &error);
    check(small.valid() && small.width == 16 && small.height == 16, "resize 16");
    IconBitmap equal = resize_icon_bitmap(bitmap, 32, &error);
    check(equal.rgba == bitmap.rgba, "resize same size returns copy");
    IconBitmap bad;
    check(!resize_icon_bitmap(bad, 16, &error).valid(), "resize invalid source fails");

    std::vector<std::uint8_t> png16;
    check(encode_png_bitmap(small, png16, &error), "encode 16 png");
    IcoEntry e16{16, 16, png16};
    IcoEntry e32{32, 32, png};
    std::vector<std::uint8_t> ico = build_ico({e16, e32}, &error);
    check(ico.size() > 6 && ico[0] == 0 && ico[1] == 0 && ico[2] == 1 && ico[3] == 0,
          "ICO header");
    check(ico[4] == 2 && ico[5] == 0, "ICO count");
    check(ico[6] == 16 && ico[7] == 16, "ICO first dimension");
    const std::uint32_t off16 = std::uint32_t(ico[18]) | (std::uint32_t(ico[19]) << 8) |
                                (std::uint32_t(ico[20]) << 16) | (std::uint32_t(ico[21]) << 24);
    check(off16 + 8 <= ico.size() && ico[off16] == 0x89 && ico[off16 + 1] == 'P',
          "ICO PNG payload at offset");
    check(build_ico({}, &error).empty(), "ICO empty fails");
    check(!error.empty(), "ICO empty error");

    check(std::string(icns_type_for_size(16)) == "icp4", "icns type 16");
    check(std::string(icns_type_for_size(256)) == "ic08", "icns type 256");
    check(icns_type_for_size(24) == nullptr, "icns unknown size null");
    IcnsEntry i16{};
    std::memcpy(i16.type, "icp4", 4);
    i16.png = png16;
    IcnsEntry i32{};
    std::memcpy(i32.type, "icp5", 4);
    i32.png = png;
    std::vector<std::uint8_t> icns = build_icns({i16, i32}, &error);
    check(icns.size() >= 8 && std::memcmp(icns.data(), "icns", 4) == 0, "ICNS magic");
    const std::size_t total = (std::size_t(icns[4]) << 24) | (std::size_t(icns[5]) << 16) |
                              (std::size_t(icns[6]) << 8) | std::size_t(icns[7]);
    check(total == icns.size(), "ICNS total size field");
    check(std::memcmp(icns.data() + 8, "icp4", 4) == 0, "ICNS first chunk type");
    check(build_icns({}, &error).empty(), "ICNS empty fails");
}

void test_xdg_and_install() {
    EnvGuard env({"XDG_DATA_HOME", "XDG_DATA_DIRS", "HOME", "XDG_CONFIG_HOME",
                  "XDG_CACHE_HOME", "FLATPAK_ID", "SNAP", "APPIMAGE"});
    EnvGuard::unset_env("XDG_DATA_HOME");
    EnvGuard::set_env("HOME", "/home/testhome");
    EnvGuard::unset_env("XDG_DATA_DIRS");
    EnvGuard::unset_env("XDG_CONFIG_HOME");
    EnvGuard::unset_env("XDG_CACHE_HOME");
    // Compared as paths: Windows joins the fallback with a backslash.
    const std::filesystem::path default_data_home = "/home/testhome/.local/share";
    check(std::filesystem::path(xdg_data_home_from_env()) == default_data_home,
          "XDG_DATA_HOME fallback");
    check(xdg_data_dirs_from_env() ==
              std::vector<std::string>({"/usr/local/share", "/usr/share"}),
          "XDG_DATA_DIRS fallback");
    EnvGuard::set_env("XDG_DATA_HOME", "relative/ignored");
    check(std::filesystem::path(xdg_data_home_from_env()) == default_data_home,
          "relative XDG_DATA_HOME ignored");
#if !defined(_WIN32)
    // The list is POSIX-only: these entries have no drive letter, so they are
    // not absolute on Windows, and ':' would split one that did.
    EnvGuard::set_env("XDG_DATA_DIRS", "/opt/share::/usr/share");
    check(xdg_data_dirs_from_env() ==
              std::vector<std::string>({"/opt/share", "/usr/share"}),
          "XDG_DATA_DIRS custom split");
#endif
    const XdgPaths paths = xdg_paths_from_env();
    check(std::filesystem::path(paths.config_home) == "/home/testhome/.config",
          "XDG_CONFIG_HOME fallback");
    check(std::filesystem::path(paths.cache_home) == "/home/testhome/.cache",
          "XDG_CACHE_HOME fallback");

    EnvGuard::unset_env("FLATPAK_ID");
    EnvGuard::unset_env("SNAP");
    EnvGuard::unset_env("APPIMAGE");
    check(detect_packaging_environment() == PackagingEnvironment::None,
          "packaging none");
    EnvGuard::set_env("FLATPAK_ID", "com.example.TestApp");
    check(detect_packaging_environment() == PackagingEnvironment::Flatpak,
          "packaging flatpak");
    check(std::string(packaging_environment_name(detect_packaging_environment())) == "flatpak",
          "packaging name flatpak");
    check(packaging_environment_detail().find("com.example.TestApp") != std::string::npos,
          "packaging detail");
    EnvGuard::set_env("SNAP", "/snap/test");
    EnvGuard::unset_env("FLATPAK_ID");
    check(detect_packaging_environment() == PackagingEnvironment::Snap, "packaging snap");
    EnvGuard::unset_env("SNAP");
    EnvGuard::set_env("APPIMAGE", "/tmp/Test.AppImage");
    check(detect_packaging_environment() == PackagingEnvironment::AppImage,
          "packaging appimage");
    EnvGuard::unset_env("APPIMAGE");

    const std::filesystem::path tmp = unique_temp_dir("install");
    const std::filesystem::path data_home = tmp / "data";
    EnvGuard::set_env("XDG_DATA_HOME", data_home);
    const AppIdentity identity = sample_identity();
    const std::vector<std::string> relpaths = hicolor_icon_relpaths(identity);
    check(relpaths.size() == 4, "hicolor relpaths count (2 png + scalable + symbolic)");

    DesktopInstallOptions options;
    options.refresh_caches = false;
    DesktopInstallResult result = install_desktop_integration(identity, options);
    if (!result.ok) std::printf("  install error: %s\n", result.message.c_str());
    check(result.ok, "install_desktop_integration ok");
    const auto desktop_path = data_home / "applications/com.example.TestApp.desktop";
    check(std::filesystem::exists(desktop_path), "installed desktop file");
    check(desktop_entry_is_managed(read_file(desktop_path)), "installed desktop marker");
    check(std::filesystem::exists(data_home / "icons/hicolor/16x16/apps/com.example.TestApp.png"),
          "installed 16 png");
    check(std::filesystem::exists(data_home / "icons/hicolor/32x32/apps/com.example.TestApp.png"),
          "installed 32 png");
    check(std::filesystem::exists(data_home / "icons/hicolor/scalable/apps/com.example.TestApp.svg"),
          "installed scalable svg");
    check(std::filesystem::exists(data_home / "icons/hicolor/symbolic/apps/com.example.TestApp-symbolic.svg"),
          "installed symbolic svg");
    const auto meta_path = data_home / "metainfo/com.example.TestApp.metainfo.xml";
    check(std::filesystem::exists(meta_path), "installed metainfo");
    check(read_file(meta_path).find("BambooUI desktop integration (managed)") != std::string::npos,
          "installed metainfo marker");
    const auto state_path = data_home / "bamboo/desktop-integration/com.example.TestApp.manifest";
    check(std::filesystem::exists(state_path), "installed state manifest");
    check(read_file(state_path).find("icons/hicolor/32x32/apps/com.example.TestApp.png") !=
              std::string::npos,
          "state manifest lists installed icon");
    check(std::filesystem::exists(data_home / "icons/hicolor/32x32/apps/com.example.TestApp.png"),
          "installed png survives");

    // Idempotent second install.
    result = install_desktop_integration(identity, options);
    check(result.ok, "idempotent reinstall");
    check(std::filesystem::exists(desktop_path), "desktop still exists after reinstall");

    // Stale icon cleanup when sizes shrink.
    AppIdentity smaller = identity;
    smaller.icon.bitmaps.resize(1);
    result = install_desktop_integration(smaller, options);
    check(result.ok, "reinstall with fewer sizes");
    check(std::filesystem::exists(data_home / "icons/hicolor/16x16/apps/com.example.TestApp.png"),
          "16 png kept");
    check(!std::filesystem::exists(data_home / "icons/hicolor/32x32/apps/com.example.TestApp.png"),
          "stale 32 png removed");

    // Ownership refusal on a foreign desktop file.
    const std::filesystem::path other_home = tmp / "other";
    EnvGuard::set_env("XDG_DATA_HOME", other_home);
    std::filesystem::create_directories(other_home / "applications");
    write_text(other_home / "applications/com.example.TestApp.desktop",
               "[Desktop Entry]\nType=Application\nName=Foreign\n");
    result = install_desktop_integration(identity, options);
    check(!result.ok, "refuse overwriting unmanaged desktop");
    check(result.message.find("unmanaged") != std::string::npos, "unmanaged error text");
    options.force = true;
    result = install_desktop_integration(identity, options);
    check(result.ok, "force overwrites unmanaged desktop");
    options.force = false;
    result = remove_desktop_integration("com.example.TestApp", options);
    check(result.ok, "remove_desktop_integration ok");
    check(!std::filesystem::exists(other_home / "applications/com.example.TestApp.desktop"),
          "desktop removed");
    check(!std::filesystem::exists(other_home / "icons/hicolor/16x16/apps/com.example.TestApp.png"),
          "icon removed");
    check(!std::filesystem::exists(other_home / "metainfo/com.example.TestApp.metainfo.xml"),
          "metainfo removed");
    check(!std::filesystem::exists(other_home / "bamboo/desktop-integration/com.example.TestApp.manifest"),
          "state manifest removed");
    result = remove_desktop_integration("com.example.TestApp", options);
    check(result.ok, "second remove idempotent");
    result = remove_desktop_integration("bad id", options);
    check(!result.ok && result.message.find("invalid app_id") != std::string::npos,
          "remove rejects invalid id");

    // Unmanaged icon refusal with existing .desktop managed but foreign png.
    const std::filesystem::path foreign_home = tmp / "foreign_png";
    EnvGuard::set_env("XDG_DATA_HOME", foreign_home);
    result = install_desktop_integration(identity, options);
    check(result.ok, "install foreign-png base");
    write_text(foreign_home / "icons/hicolor/16x16/apps/com.example.TestApp.png", "not a png");
    // State manifest still lists it, so a normal reinstall may overwrite it.
    result = install_desktop_integration(identity, options);
    check(result.ok, "reinstall overwrites managed slot png");

    // Packaging env suppresses $HOME writes.
    const std::filesystem::path packaged_home = tmp / "packaged";
    EnvGuard::set_env("XDG_DATA_HOME", packaged_home);
    EnvGuard::set_env("FLATPAK_ID", "com.example.TestApp");
    result = install_desktop_integration(identity, options);
    check(result.ok && result.skipped, "flatpak install skipped");
    check(result.message.find("flatpak") != std::string::npos, "flatpak skip message");
    check(!std::filesystem::exists(packaged_home / "applications/com.example.TestApp.desktop"),
          "flatpak writes nothing to $HOME");
    result = remove_desktop_integration("com.example.TestApp", options);
    check(result.ok && result.skipped, "flatpak remove skipped");
    DesktopInstallOptions force_packaged = options;
    force_packaged.allow_packaged = true;
    result = install_desktop_integration(identity, force_packaged);
    check(result.ok && !result.skipped, "allow_packaged writes explicitly");
    EnvGuard::unset_env("FLATPAK_ID");

    // App:: static runtime wrappers.
    const std::filesystem::path app_home = tmp / "app_home";
    EnvGuard::set_env("XDG_DATA_HOME", app_home);
    std::string app_error;
    check(App::install_desktop_integration(identity, &app_error),
          "App::install_desktop_integration ok");
    check(std::filesystem::exists(app_home / "applications/com.example.TestApp.desktop"),
          "App wrapper installed desktop");
    check(App::remove_desktop_integration(identity.app_id, &app_error),
          "App::remove_desktop_integration ok");
    check(!std::filesystem::exists(app_home / "applications/com.example.TestApp.desktop"),
          "App wrapper removed desktop");
    check(!App::remove_desktop_integration("bad id", &app_error) && !app_error.empty(),
          "App wrapper reports invalid id error");

    std::filesystem::remove_all(tmp);
}

void test_backends() {
    class FakeBackend final : public DesktopBackend {
    public:
        mutable int identity_calls = 0;
        mutable int icon_calls = 0;
        std::string_view name() const override { return "fake"; }
        bool matches(const WindowHandle& window) const override {
            return window.glfw_window != nullptr;
        }
        BackendResult apply_identity(const AppIdentity& identity,
                                     const WindowHandle& window) const override {
            ++identity_calls;
            return {true, true, "fake", "identity:" + identity.app_id};
        }
        BackendResult apply_icon(const AppIcon& icon,
                                 const WindowHandle& window) const override {
            ++icon_calls;
            return {true, true, "fake", "icon:" + icon.name};
        }
    };

    WindowHandle handle;
    handle.glfw_window = reinterpret_cast<void*>(std::uintptr_t(0x1234));
    const AppIdentity identity = sample_identity();
    AppIcon icon = identity.icon;
    set_test_desktop_backend(std::make_unique<FakeBackend>());
    BackendResult r = apply_window_identity(identity, handle);
    check(r.ok && r.backend == "fake" && r.detail == "identity:com.example.TestApp",
          "fake backend identity dispatch");
    r = apply_window_icon(icon, handle);
    check(r.ok && r.backend == "fake" && r.detail == "icon:com.example.TestApp",
          "fake backend icon dispatch");
    set_test_desktop_backend(nullptr);
    r = apply_window_identity(identity, WindowHandle{});
    check(!r.ok && !r.supported && r.backend == "none", "no backend matched");

    prepare_process_identity(identity);
#if defined(__linux__)
    // Real Wayland backend: app_id is applied by the GLFW hint, icon reports
    // the honest xdg_toplevel_icon_v1 limit without touching the pointers.
    WindowHandle wayland;
    wayland.wayland = true;
    wayland.wayland_display = reinterpret_cast<void*>(std::uintptr_t(0x1));
    wayland.wayland_surface = reinterpret_cast<void*>(std::uintptr_t(0x2));
    r = apply_window_identity(identity, wayland);
    check(r.ok && r.backend == "wayland" && r.detail.find(identity.app_id) != std::string::npos,
          "wayland backend identity dispatch");
    r = apply_window_icon(icon, wayland);
    check(!r.ok && !r.supported && r.backend == "wayland" &&
              r.detail.find("xdg_toplevel_icon_v1") != std::string::npos,
          "wayland backend honest icon limit");
#endif

    // Ui::set_window_icon default is a safe no-op returning false.
    struct TestUi final : Ui {
        Theme t = Theme::dark();
        ComponentRegistry reg;
        Theme& theme() override { return t; }
        ComponentRegistry& components() override { return reg; }
        float scale() const override { return 1.0f; }
        float width() const override { return 100.0f; }
        float height() const override { return 100.0f; }
        void request_repaint() override {}
        void show_overlay(std::string, const Props&, float, float) override {}
        void hide_overlay() override {}
    } ui;
    check(!ui.set_window_icon(icon), "default Ui::set_window_icon false");
    check(ui.window_icon() == nullptr, "default Ui::window_icon null");
    check(ui.app_identity() == nullptr, "default Ui::app_identity null");
    WindowOptions options;
    check(options.app.app_id.empty(), "WindowOptions default app empty");
}

void test_embedded_identity() {
    const AppIdentity* identity = embedded_app_identity();
    check(identity != nullptr, "embedded identity registered by generated cpp");
    if (!identity) return;
    check(identity->app_id == "dev.bamboui.IconProbe", "embedded app id");
    check(identity->wm_class == "IconProbe", "embedded wm_class");
    check(identity->desktop.name == "IconProbe", "embedded name");
    check(identity->desktop.exec == "bamboo_icon_probe_example", "embedded exec");
    check(identity->desktop.actions.size() == 1, "embedded actions");
    check(identity->icon.bitmaps.size() == 7, "embedded icon bitmaps decoded");
    check(!identity->icon.bitmaps.empty() && identity->icon.bitmaps.front().width == 16 &&
              identity->icon.bitmaps.back().width == 256,
          "embedded icon sizes sorted");
    check(!identity->icon.svg.empty(), "embedded svg content");
    check(identity->icon.name == "dev.bamboui.IconProbe", "embedded icon name");
}

int run_tool(const std::string& command, std::string* output) {
    const std::filesystem::path out_file = unique_temp_dir("tool_out");
    std::string full = command + " > \"" + out_file.string() + "\" 2>&1";
#if defined(_WIN32)
    // cmd /c drops the first and last quote of a command that starts with one,
    // which would break the quoted tool path. An outer pair absorbs that.
    full = "\"" + full + "\"";
#endif
    const int rc = std::system(full.c_str());
    if (output) *output = read_file(out_file);
    std::error_code ec;
    std::filesystem::remove(out_file, ec);
    return rc;
}

void test_cli_tool() {
#if defined(BAMBOO_ICONPACK_TOOL)
    const std::string tool = BAMBOO_ICONPACK_TOOL;
    const std::filesystem::path source = BAMBOO_SOURCE_DIR;
    const std::string manifest =
        (source / "examples/icon_probe/assets/app.bamboo.json").string();
    const std::filesystem::path tmp = unique_temp_dir("cli");
    std::filesystem::create_directories(tmp);
    std::string out;

    int rc = run_tool("\"" + tool + "\" validate --manifest \"" + manifest + "\"", &out);
    check(rc == 0 && out.find("valid: dev.bamboui.IconProbe") != std::string::npos,
          "CLI validate valid manifest");

    const auto bad_manifest = tmp / "bad.json";
    write_text(bad_manifest, R"({"id":"bad","name":"X","comment":"c","icon":{"master":"i.png"}})");
    rc = run_tool("\"" + tool + "\" validate --manifest \"" + bad_manifest.string() + "\"", &out);
    check(rc != 0 && out.find("id") != std::string::npos, "CLI validate invalid manifest");

    const auto stage = tmp / "stage";
    const auto gen_cpp = tmp / "gen/app_identity.generated.cpp";
    const auto gen_hpp = tmp / "gen/app_identity.generated.hpp";
    rc = run_tool("\"" + tool + "\" generate --manifest \"" + manifest +
                      "\" --staging \"" + stage.string() + "\" --generated-cpp \"" +
                      gen_cpp.string() + "\" --generated-header \"" + gen_hpp.string() +
                      "\" --exec test-exec",
                  &out);
    if (rc != 0) std::printf("  CLI generate error: %s\n", out.c_str());
    check(rc == 0, "CLI generate ok");
    const std::string desktop = read_file(stage / "share/applications/dev.bamboui.IconProbe.desktop");
    check_contains(desktop, "[Desktop Entry]", "CLI staged desktop");
    check_contains(desktop, "Exec=test-exec %F", "CLI --exec override");
    check_contains(desktop, "StartupWMClass=IconProbe", "CLI StartupWMClass");
    check_contains(desktop, "Icon=dev.bamboui.IconProbe", "CLI Icon");
    check(std::filesystem::exists(stage / "share/metainfo/dev.bamboui.IconProbe.metainfo.xml"),
          "CLI metainfo");
    check(std::filesystem::exists(stage / "share/icons/hicolor/256x256/apps/dev.bamboui.IconProbe.png"),
          "CLI 256 png");
    check(std::filesystem::exists(stage / "share/icons/hicolor/scalable/apps/dev.bamboui.IconProbe.svg"),
          "CLI scalable svg");
    check(std::filesystem::exists(stage / "share/icons/hicolor/symbolic/apps/dev.bamboui.IconProbe-symbolic.svg"),
          "CLI symbolic svg");
    check(std::filesystem::exists(stage / "icon.ico"), "CLI ico");
    check(std::filesystem::exists(stage / "icon.icns"), "CLI icns");
    const std::string rc_text = read_file(stage / "win32/app.rc");
    check_contains(rc_text, "1 ICON \"icon.ico\"", "CLI rc");
    const std::string plist = read_file(stage / "Info.plist");
    check_contains(plist, "dev.bamboui.IconProbe", "CLI plist");
    check(std::filesystem::exists(stage / "packaging/flatpak/dev.bamboui.IconProbe.yml"),
          "CLI flatpak recipe");
    check(std::filesystem::exists(stage / "packaging/snap/snapcraft.yaml"), "CLI snap recipe");
    check(std::filesystem::exists(stage / "packaging/snap/gui/dev.bamboui.IconProbe.desktop"),
          "CLI snap gui desktop");
    check(std::filesystem::exists(gen_cpp) && std::filesystem::exists(gen_hpp),
          "CLI generated identity files");
    const std::string header = read_file(gen_hpp);
    check_contains(header, "kAppId = \"dev.bamboui.IconProbe\"", "generated header app id");
    check_contains(header, "kWmClass = \"IconProbe\"", "generated header wm class");

    // install-user / remove-user through the CLI with a temp XDG_DATA_HOME.
    const auto user_home = tmp / "userdata";
    rc = run_tool("\"" + tool + "\" install-user --manifest \"" + manifest +
                      "\" --xdg-data-home \"" + user_home.string() + "\" --no-cache",
                  &out);
    check(rc == 0, "CLI install-user ok");
    check(std::filesystem::exists(user_home / "applications/dev.bamboui.IconProbe.desktop"),
          "CLI install-user desktop");
    check(desktop_entry_is_managed(
              read_file(user_home / "applications/dev.bamboui.IconProbe.desktop")),
          "CLI install-user desktop marker");
    check(std::filesystem::exists(user_home / "icons/hicolor/48x48/apps/dev.bamboui.IconProbe.png"),
          "CLI install-user png");
    rc = run_tool("\"" + tool + "\" remove-user --app-id dev.bamboui.IconProbe --xdg-data-home \"" +
                      user_home.string() + "\" --no-cache",
                  &out);
    check(rc == 0, "CLI remove-user ok");
    check(!std::filesystem::exists(user_home / "applications/dev.bamboui.IconProbe.desktop"),
          "CLI remove-user removed desktop");

    // CMake-generated staging from the real target also exists in the build tree.
    const std::filesystem::path cmake_stage = BAMBOO_APPMETA_TEST_STAGING;
    check(std::filesystem::exists(cmake_stage / "share/applications/dev.bamboui.IconProbe.desktop"),
          "CMake generated staging desktop exists");

    std::filesystem::remove_all(tmp);
#endif
}

void test_docs_parity() {
    const std::filesystem::path source = BAMBOO_SOURCE_DIR;
    const auto es_path = source / "docs/es/guides/app-icon-identity.md";
    const auto en_path = source / "docs/en/guides/app-icon-identity.md";
    check(std::filesystem::exists(es_path), "ES app-icon-identity guide exists");
    check(std::filesystem::exists(en_path), "EN app-icon-identity guide exists");
    if (!std::filesystem::exists(es_path) || !std::filesystem::exists(en_path)) return;
    const std::string es = read_file(es_path);
    const std::string en = read_file(en_path);
    check_contains(es, "> 🌐 [Read in English](../../en/guides/app-icon-identity.md)",
                   "ES guide language switcher");
    check_contains(en, "> 🌐 [Leer en español](../../es/guides/app-icon-identity.md)",
                   "EN guide language switcher");
    auto count_lines = [](const std::string& text, const std::function<bool(const std::string&)>& pred) {
        int n = 0;
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (pred(line)) ++n;
        }
        return n;
    };
    const int es_headings = count_lines(es, [](const std::string& l) {
        return !l.empty() && l[0] == '#';
    });
    const int en_headings = count_lines(en, [](const std::string& l) {
        return !l.empty() && l[0] == '#';
    });
    check(es_headings == en_headings && es_headings > 5, "docs heading parity");
    const int es_tables = count_lines(es, [](const std::string& l) {
        return l.find('|') != std::string::npos && !l.empty() && l.front() == '|';
    });
    const int en_tables = count_lines(en, [](const std::string& l) {
        return l.find('|') != std::string::npos && !l.empty() && l.front() == '|';
    });
    check(es_tables == en_tables && es_tables > 10, "docs table row parity");
    auto count_fences = [&](const std::string& text) {
        return count_lines(text, [](const std::string& l) {
            return l.rfind("```", 0) == 0;
        });
    };
    check(count_fences(es) == count_fences(en) && count_fences(es) >= 6,
          "docs code fence parity");
    auto count_links = [](const std::string& text) {
        int n = 0;
        for (std::size_t pos = 0; (pos = text.find("](", pos)) != std::string::npos; ++pos) ++n;
        return n;
    };
    check(count_links(es) == count_links(en) && count_links(es) > 4, "docs link parity");
    const char* required_docs[][2] = {
        {"docs/es/README.md", "docs/en/README.md"},
        {"docs/es/reference/cpp-api.md", "docs/en/reference/cpp-api.md"},
        {"docs/es/reference/manifests.md", "docs/en/reference/manifests.md"},
        {"docs/es/reference/environment-variables.md", "docs/en/reference/environment-variables.md"},
        {"docs/es/architecture/overview.md", "docs/en/architecture/overview.md"},
        {"docs/es/guides/input-ime.md", "docs/en/guides/input-ime.md"},
    };
    for (const auto& pair : required_docs) {
        check(std::filesystem::exists(source / pair[0]) &&
                  std::filesystem::exists(source / pair[1]),
              "docs mirror pair exists");
    }
    const std::string root_readme = read_file(source / "README.md");
    check_contains(root_readme, "docs/en/guides/app-icon-identity.md",
                   "root README links EN guide");
    check_contains(root_readme, "docs/es/guides/app-icon-identity.md",
                   "root README links ES guide");
}

} // namespace

int main() {
    test_manifest_parsing();
    test_desktop_entry_golden();
    test_icon_codecs();
    test_xdg_and_install();
    test_backends();
    test_embedded_identity();
    test_cli_tool();
    test_docs_parity();
    if (g_failures > 0) {
        std::printf("app_identity: %d FAILURES\n", g_failures);
        return 1;
    }
    std::printf("app_identity: all checks passed\n");
    return 0;
}
