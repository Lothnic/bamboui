---
title: "App identity and window icon"
group: guides
order: 53
summary: "BamboUI app identity and universal icon system: single app.bamboo.json manifest, C++ API (AppIdentity/AppIcon), X11/Wayland/Win32/macOS backends, CMake tooling bamboo_iconpack, XDG user integration, AppImage/Flatpak/Snap layouts and IconProbe and LuxuryCam pilots."
---

<!--
  Copyright 2026 BamboUI Contributors

  Licensed under the Apache License, Version 2.0 (the "License");
  you may not use this file except in compliance with the License.
  You may obtain a copy of the License at

      http://www.apache.org/licenses/LICENSE-2.0

  Unless required by applicable law or agreed to in writing, software
  distributed under the License is distributed on an "AS IS" BASIS,
  WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
  See the License for the specific language governing permissions and
  limitations under the License.

  SPDX-License-Identifier: Apache-2.0
-->

> 🌐 [Leer en español](../../es/guides/app-icon-identity.md)

# App identity and window icon

BamboUI separates the **application identity** from its **window icon** into
two cooperating layers: a **single manifest** (`assets/app.bamboo.json`) that
drives packaging artifacts and embedded metadata, and a **cross-platform
runtime** that applies that data to the native window before and after
creation. The model is hybrid, like VS Code, GTK, and Qt: the runtime alone is
not enough because on Linux the dock/taskbar icon comes from the identity
(`app_id`/`WM_CLASS` + installed `.desktop` + icon in the `hicolor` theme), not
from `_NET_WM_ICON`; and packaging alone is not enough because the window must
declare the same identity to the compositor.

## Hybrid model (runtime + packaging)

| Piece | Files | Responsibility |
| --- | --- | --- |
| Manifest | `assets/app.bamboo.json` (per app) | Single source of truth: id, strings, categories, MIME, actions, executable/args, sizes, and icons. |
| Parser/validation | `include/bamboo/platform/desktop/AppManifest.hpp`, `src/platform/desktop/manifest.cpp` | Strict JSON parsing with unknown keys rejected, named defaults, reverse-DNS id/wm_class/actions/MIME/size validation; checks square power-of-two PNG master. |
| Model and derivation | `include/bamboo/platform/desktop/AppIdentity.hpp`, `src/platform/desktop/app_identity.cpp` | `IconBitmap`, `AppIcon`, `DesktopAction`, `DesktopOptions`, `AppIdentity`; derives `<id>.desktop`, `Icon=`, `StartupWMClass`, `WM_CLASS`, `app_id`, AppUserModelID, and hicolor icons. |
| Pure renderers | `include/bamboo/platform/desktop/DesktopEntry.hpp`, `src/platform/desktop/desktop_entry.cpp` | `.desktop` (Desktop Entry spec with Exec escaping), `metainfo.xml` (basic AppStream), `win32/app.rc`, `Info.plist`, and Flatpak/Snap recipes. |
| Icon codecs | `include/bamboo/platform/desktop/IconImage.hpp`, `src/platform/desktop/icon_image.cpp` | PNG decode/encode (stb), Lanczos3 resize with premultiplied alpha, multi-size ICO and PNG-chunk ICNS containers. |
| Window backends | `include/bamboo/platform/desktop/Backend.hpp`, `src/platform/desktop/{backend,x11,wayland,win32}.cpp`, `macos.mm` | One backend per platform: X11 (`WM_CLASS`, `_GTK_APPLICATION_ID`, `_KDE_NET_WM_DESKTOP_FILE`, `_NET_WM_ICON`), Wayland (`app_id` via GLFW hint, honest `xdg_toplevel_icon_v1` limit), Win32 (`AppUserModelID`, `WM_SETICON`), macOS (`NSApp setApplicationIconImage:`). |
| XDG integration | `include/bamboo/platform/desktop/IconTheme.hpp`, `src/platform/desktop/icon_theme.cpp` | XDG paths, Flatpak/Snap/AppImage detection, atomic/idempotent writes with marker, removal, and best-effort cache refresh. |
| Build tooling | `cmake/BambooAppMetadata.cmake`, `tools/bamboo_iconpack.cpp`, `cmake/BambooInstallUser.cmake`, `cmake/BambooAppDir.cmake` | Validates at configure time, generates embedded C++ identity and staged artifacts, installs into a prefix or `$XDG_DATA_HOME`, and builds the AppDir layout. |
| BamboUI host | `include/bamboo/core/app.hpp`, `src/core/app.cpp` | Applies `WindowOptions.app` before `glfwCreateWindow`, applies identity/icon after creating the window, exposes `Ui::set_window_icon`/getters and `App::install_desktop_integration`/`remove_desktop_integration`. |
| Build tool | `bamboo_iconpack` target | CLI `validate`, `generate`, `install-user`, `remove-user`; links the same core as libbamboo so build and runtime never drift apart. |
| Pilots | `examples/icon_probe/`, LuxuryCam | Test bench with two icons and a real app with its own manifest/icon, both using `EMBED_RUNTIME_IDENTITY`. |

## Research and sources

| Source | What it contributes to the design |
| --- | --- |
| VS Code (`resources/linux/code.desktop`, `gulpfile.vscode.linux.ts`, `product.json`) | One metadata file generates `.desktop`, icons, `StartupWMClass`, `.ico`, `.icns`, Snap, and Flatpak. It is the reference model. |
| Electron (PR #49290 / issue #49285), electron-builder, electron-forge | The runtime only provides `BrowserWindow.icon` (`_NET_WM_ICON`/`WM_SETICON`, and in 2026 `xdg_toplevel_icon_v1` where available) and `app.setDesktopName`/`app_id`; the packager still writes `.desktop` and icons. Electron is not adopted. |
| freedesktop Desktop Entry, Icon Theme, and AppStream specs | `.desktop` keys and escaping, `Icon=`, `Actions=`, `StartupWMClass`; `hicolor/<N>x<N>/apps` paths and XML metainfo. |
| GNOME shell-tracker, KDE/GNOME/XFCE/Cinnamon/MATE | The matcher links windows to `.desktop` through `WM_CLASS` <-> `StartupWMClass` and `_GTK_APPLICATION_ID`/`_KDE_NET_WM_DESKTOP_FILE`; without `.desktop` or on mismatch a generic icon or duplicate entry appears. |
| Qt (`QGuiApplication::setDesktopFileName`), GTK (`gtk_window_set_icon_name`, `GtkApplication`) | On Wayland `app_id` must match `<app_id>.desktop` exactly; the theme icon resolves through `Icon=`. |
| Wayland `xdg_toplevel_icon_v1` (staging) | KWin/Labwc/Muffin advertise it; Mutter 51/Sway/Hyprland do not. It needs the `xdg_toplevel` object, which GLFW 3.4 does not expose (`glfwGetWaylandWindow` returns only `wl_surface`). |
| Flatpak/Snap/AppImage, `.deb`/`.rpm`/tarball | Each format has its own layout (`files/share/...`, `snap/gui`, `AppDir/.DirIcon`); in a tarball/dev checkout the user needs `.desktop` + icons in `~/.local/share`. |
| GLFW #2597 and GLFW 3.4 (`GLFW_X11_CLASS_NAME`, `GLFW_X11_INSTANCE_NAME`, `GLFW_WAYLAND_APP_ID`, `glfwSetWindowIcon`) | Hints are applied before creating the window; `glfwSetWindowIcon` covers `_NET_WM_ICON` on X11 and `WM_SETICON` on Win32, and returns `GLFW_FEATURE_UNAVAILABLE` on Wayland/macOS. |
| Microsoft `WM_SETICON`/AppUserModelIDs and Apple `CFBundleIconFile`/Dock tile | On Windows the taskbar icon depends on the `AppUserModelID` and `WM_SETICON`; on macOS it depends on the bundle and Dock tile (`NSApp setApplicationIconImage:`). |

## `app.bamboo.json` manifest

Each app declares its identity in a JSON file (the pilots use
`assets/app.bamboo.json`). The path is configurable per target in CMake.
Validation is strict: any unknown key fails with a message naming the field
and the manifest path.

| Field | Type | Required | Validation / use |
| --- | --- | --- | --- |
| `$schema` | string | No | Informational metadata; the type is validated and then ignored. |
| `id` | string | Yes | Reverse-DNS / D-Bus (`[A-Za-z_][A-Za-z0-9_-]*` separated by dots, at least two segments, <=255 chars, no `.desktop` suffix). Derives `<id>.desktop`, `Icon=`, `app_id`, `WM_CLASS`, `StartupWMClass`, and AppUserModelID. |
| `name` | string | Yes | Visible name (`Name=`); non-empty, no control characters. |
| `comment` | string | Yes | `Comment=` and AppStream `summary`; non-empty. |
| `generic_name` | string | No | `GenericName=` in the `.desktop`. |
| `categories` | string array | No | freedesktop categories (`[A-Za-z0-9-]+`); emitted semicolon-separated. |
| `mime_types` | string array | No | `type/subtype` entries without duplicates; `MimeType=` and AppStream `<mediatype>`. |
| `keywords` | string array | No | No `;` and no duplicates; `Keywords=` and AppStream `<keyword>`. |
| `exec` | string | No | `Exec=` binary/command; defaults to `name`. CMake can override it with `EXEC`. |
| `exec_args` | string array | No | Default arguments; field codes such as `%F`/`%U` are preserved and literal `%` is escaped as `%%`. |
| `actions` | object array | No | Each item `{id, name, args}`: unique `[A-Za-z0-9-]+` `id`, non-empty `name`, `args` array; emits `Actions=` and `[Desktop Action <id>]` groups. |
| `startup_notify` | bool | No | `StartupNotify=`; defaults to `false` (named default in `defaults`). |
| `terminal` | bool | No | `Terminal=`; defaults to `false`. |
| `version` | string | No | Version for AppStream, `Info.plist`, and `VERSIONINFO`; defaults to `"0.0.0"`. |
| `license` | string | No | Project license for metainfo (`<project_license>`) when present. |
| `homepage` | string | No | `http://` or `https://` URL for `<url type="homepage">`. |
| `developer_name` | string | No | AppStream `<developer_name>` and `.rc` `CompanyName`. |
| `wm_class` | string | No | Discouraged `WM_CLASS`/`StartupWMClass` override; defaults to the last segment of `id` (`com.scrakk.LuxuryCam` -> `LuxuryCam`). |
| `icon.master` | string | Yes | Safe relative PNG, square, power-of-two side (16..4096). Resize source. |
| `icon.svg` | string | No | Relative scalable SVG (must contain `<svg>`); installed at `hicolor/scalable/apps/<icon>.svg`. |
| `icon.symbolic` | string | No | Relative symbolic SVG; installed at `hicolor/symbolic/apps/<icon>-symbolic.svg` and used as scalable when `icon.svg` is missing. |
| `icon.sizes` | int array | No | hicolor sizes (8..4096, unique, <= master side); defaults to `16,24,32,48,64,128,256`. |
| `icon.name` | string | No | Theme name override (`[A-Za-z0-9_.-]`); defaults to `id`. |
| `install_user_desktop` | bool | No | When `true`, `App::run` calls `install_desktop_integration` at startup; defaults to `false` (packagers must not write to `$HOME`). |

```json
{
  "$schema": "https://bamboui.dev/schema/app.bamboo.json",
  "id": "com.scrakk.LuxuryCam",
  "name": "LuxuryCam",
  "comment": "Screen recorder for Linux with hardware-accelerated capture",
  "generic_name": "Screen Recorder",
  "categories": ["AudioVideo", "Recorder", "Video"],
  "mime_types": ["video/x-matroska"],
  "keywords": ["record", "screen", "capture"],
  "exec": "luxurycam_app",
  "exec_args": ["%F"],
  "actions": [
    { "id": "record", "name": "Start Recording", "args": ["--record"] }
  ],
  "startup_notify": false,
  "terminal": false,
  "version": "0.1.0",
  "developer_name": "scrakk",
  "icon": {
    "master": "app-icon.png",
    "svg": "app-icon.svg",
    "symbolic": "app-icon-symbolic.svg",
    "sizes": [16, 24, 32, 48, 64, 128, 256]
  }
}
```

Defaults live in `bamboo::desktop::defaults` (`AppIdentity.hpp`), not scattered
across the logic. The parser is in `src/platform/desktop/manifest.cpp` and is
used by both `bamboo_iconpack` and the runtime (fallback when an app does not
embed identity). `src/platform/desktop/desktop_entry.cpp` implements `Exec`
escaping: double quotes when reserved characters appear, escaping of `"`,
`` ` ``, `$`, and `\`, and `%%` for a literal `%`.

## Public C++ API

| Header | Contents |
| --- | --- |
| `include/bamboo/platform/desktop/AppIdentity.hpp` | `IconBitmap`, `AppIcon`, `DesktopAction`, `DesktopOptions`, `AppIdentity`, `WindowIdentityHints`, `defaults`, `valid_app_id`, `valid_icon_name`, `derive_wm_class`, `resolved_wm_class`, `resolved_icon_name`, `desktop_file_name`, `metainfo_file_name`, `window_identity_hints`, `embedded_app_identity`, `set_embedded_app_identity`. |
| `include/bamboo/platform/desktop/AppManifest.hpp` | `AppManifest`, `parse_app_manifest`, `load_app_manifest`, `load_manifest_icon`. |
| `include/bamboo/platform/desktop/DesktopEntry.hpp` | `desktop_escape_string`, `desktop_exec_argument`, `desktop_exec_line`, `render_desktop_entry`, `render_metainfo_xml`, `render_win32_rc`, `render_info_plist`, `render_flatpak_manifest`, `render_snapcraft_yaml`, `version_tuple`. |
| `include/bamboo/platform/desktop/IconImage.hpp` | `decode_png_bitmap`, `load_png_bitmap_file`, `encode_png_bitmap`, `resize_icon_bitmap`, `build_ico`, `build_icns`, `icns_type_for_size`. |
| `include/bamboo/platform/desktop/IconTheme.hpp` | `XdgPaths`, `xdg_paths_from_env`, `xdg_data_home_from_env`, `xdg_data_dirs_from_env`, `PackagingEnvironment`, `detect_packaging_environment`, `DesktopInstallOptions`, `DesktopInstallResult`, `install_desktop_integration`, `remove_desktop_integration`, `hicolor_icon_relpaths`, `desktop_entry_is_managed`. |
| `include/bamboo/platform/desktop/Backend.hpp` | `WindowHandle`, `BackendResult`, `DesktopBackend`, `select_desktop_backend`, `apply_window_identity`, `apply_window_icon`, `set_test_desktop_backend`. |
| `include/bamboo/core/app.hpp` | `WindowOptions::app`, `Ui::set_window_icon`, `Ui::window_icon`, `Ui::app_identity`, `Ui::desktop_backend_name`, `App::install_desktop_integration`, `App::remove_desktop_integration`. |

```cpp
#include <bamboo/bamboo.hpp>
#include <bamboo/components/button/ButtonApi.hpp>

#include <utility>

using namespace bamboo;

Element view(Ui& ui) {
    button::ButtonProps props;
    props.value = "Toggle icon";
    return button::build(props).on_click([&ui] {
        if (const desktop::AppIdentity* id = ui.app_identity()) {
            if (id->icon.bitmaps.size() > 1) {
                desktop::AppIcon alternate = id->icon;
                std::swap(alternate.bitmaps.front(), alternate.bitmaps.back());
                ui.set_window_icon(alternate); // UI thread; app_id unchanged
            }
        }
    });
}

int main() {
    WindowOptions options;
    options.title = "My App";
    const desktop::AppIdentity* id = desktop::embedded_app_identity();
    std::string error;
    if (id) {
        options.app = *id; // also accepts a runtime-loaded identity
        App::install_desktop_integration(*id, &error);
    }
    return App::run(options, Theme::dark(), view);
}
```

`WindowOptions::app` is applied **before** `glfwCreateWindow` through
`glfwWindowHintString` (`GLFW_X11_CLASS_NAME`, `GLFW_X11_INSTANCE_NAME`,
`GLFW_WAYLAND_APP_ID`) and **after** creation through the selected backend. If
`options.app.app_id` is empty, `App::run` uses the identity registered by the
`app_identity.generated.cpp` produced by `bamboo_app_metadata(... EMBED_RUNTIME_IDENTITY)`.
`Ui::set_window_icon` is only accepted on the UI thread and never changes
`app_id`/`WM_CLASS`; it returns `false` when the backend does not support it.
See also the [C++ API reference](../reference/cpp-api.md).

## Backends and platform matrix

All backends implement the same `DesktopBackend` contract (`matches`,
`apply_identity`, `apply_icon`) and are registered once in
`src/platform/desktop/backend.cpp`. `x11.cpp` resolves Xlib dynamically with
`dlopen("libX11.so.6")` (libbamboo does not link libX11); it writes `WM_CLASS`,
`_GTK_APPLICATION_ID` (UTF8_STRING), `_KDE_NET_WM_DESKTOP_FILE`, and
multi-scale `_NET_WM_ICON`. `wayland.cpp` documents the real GLFW 3.4 limit.
`win32.cpp` sits behind `#ifdef _WIN32` and `macos.mm` behind `#ifdef __APPLE__`.

| Platform / environment | Real mechanism | Main trap |
| --- | --- | --- |
| Linux X11 GNOME | `WM_CLASS` + `StartupWMClass` + `.desktop` + `hicolor` + `_GTK_APPLICATION_ID` | Without `.desktop` or with `WM_CLASS` differing from `StartupWMClass`, GNOME paints a generic icon or a duplicate window entry. |
| Linux X11 KDE Plasma | `WM_CLASS` + `_KDE_NET_WM_DESKTOP_FILE` + `StartupWMClass` | KDE prioritizes the desktop file named by `_KDE_NET_WM_DESKTOP_FILE`; when absent it falls back to `WM_CLASS`. |
| Linux X11 XFCE/Cinnamon/MATE | `WM_CLASS` <-> `StartupWMClass` + `.desktop` | Matchers are stricter about casing; that is why instance and class are emitted resolved from the manifest. |
| Native Wayland | `xdg_toplevel.set_app_id` from `GLFW_WAYLAND_APP_ID`; `.desktop` named exactly `<app_id>.desktop` | `app_id` must match exactly; GLFW 3.4 does not expose `xdg_toplevel`, so `xdg_toplevel_icon_v1` is not applied (Mutter 51/Sway/Hyprland do not ship it either). |
| Flatpak | Own layout in `/app/share`; `FLATPAK_ID` | `install_desktop_integration` does not write to `$HOME` (`skipped=true`) unless `allow_packaged`. |
| Snap | `snap/gui/<id>.desktop` + icon; `SNAP` | Same: nothing is written to `$HOME` inside the sandbox; staged artifacts are reused. |
| AppImage | `AppDir`: `.desktop`, `<icon>.png`, `.DirIcon`, `AppRun`, `usr/share/...`; `APPIMAGE` | The `bamboo_app_appdir` helper stages the layout; full library bundling is not done by BamboUI. |
| `.deb`/`.rpm` | `cmake --install --prefix /usr` installs `share/applications`, `share/icons/hicolor`, `share/metainfo` | Embedded identity must match the manifest used when packaging. |
| Tarball / running from build | `install-user` or `App::install_desktop_integration` into `$XDG_DATA_HOME` | In dev the binary is usually outside `PATH`: the manifest `exec` or `--exec` must point to the real command. |
| Windows | `SetCurrentProcessExplicitAppUserModelID(app_id)` + `WM_SETICON` big/small from `.ico`/bitmaps + `win32/app.rc` | The taskbar icon depends on the AppUserModelID and on the `.ico` being in the `.rc`; not compiled/tested on this Linux host. |
| macOS | `CFBundleIconFile`/`Info.plist` + `icon.icns` + `NSApp setApplicationIconImage:` | The bundle is the source of truth; Dawn macOS is not wired in this tree and was not compiled here. |

On X11 the window icon is written to `_NET_WM_ICON` as a packed `long` array
(Xlib format 32), matching `glfwSetWindowIcon`; on X11/Win32 the native GLFW
path is also used at initial creation and is never called on Wayland/macOS,
where GLFW returns `GLFW_FEATURE_UNAVAILABLE`. Legacy `WM_HINTS` is not used:
`_NET_WM_ICON` is the current EWMH standard.

## CMake tooling and artifacts

`cmake/BambooAppMetadata.cmake` validates the manifest at configure time with
`FATAL_ERROR` messages that include the target and path, defines the
`bamboo_iconpack` target, and exposes `bamboo_app_metadata`:

```cmake
include(${BAMBOO_ROOT}/cmake/BambooAppMetadata.cmake)

add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE bamboo)
bamboo_app_metadata(my_app
    MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/assets/app.bamboo.json"
    EMBED_RUNTIME_IDENTITY)
# Optional:
# bamboo_app_appdir(my_app OUTPUT_DIR "${CMAKE_BINARY_DIR}/AppDir/my_app")
bamboo_app_metadata_finalize_install_user()
```

| Option / target | What it does |
| --- | --- |
| `bamboo_app_metadata(<target> MANIFEST <path> [EMBED_RUNTIME_IDENTITY] [STAGING_DIR <dir>] [EXEC <cmd>])` | Generates artifacts under `<build>/appmeta/<target>/` (or `STAGING_DIR`); with `EMBED_RUNTIME_IDENTITY` adds `generated/app_identity.generated.cpp` and `.hpp` to the target to register `embedded_app_identity()`. |
| `bamboo_iconpack validate --manifest <path>` | Validates syntax, PNG master (square/power-of-two), sizes, and SVG; exits non-zero with a clear error. |
| `bamboo_iconpack generate ...` | Generates the staging tree and optionally the embedded C++ sources; used by the CMake custom command. |
| `bamboo_iconpack install-user ...` | Runs the user integration shared with the runtime (same `icon_theme.cpp` code). |
| `bamboo_iconpack remove-user --app-id <id>` | Removes managed files from `$XDG_DATA_HOME`. |
| `cmake --install build --prefix <p>` | Installs `share/applications`, `share/icons/hicolor`, and `share/metainfo` into the standard prefix. |
| `cmake --build build --target <target>_install_user` / `install-user` | Installs into `$XDG_DATA_HOME` without root; `cmake/BambooInstallUser.cmake` walks the registered targets. |
| `bamboo_app_appdir(<target> ...)` / `<target>_appdir` | Stages `AppDir`: `.desktop`, `<icon>.png`, `.DirIcon`, `AppRun`, `usr/bin/<exec>`, `usr/share/{applications,icons/hicolor,metainfo}`. |
| `packaging/flatpak/<id>.yml`, `packaging/snap/snapcraft.yaml`, `packaging/snap/gui/...` | Data-driven recipes reusing generated artifacts; `finish-args`/`plugs` are an editable starting point. |

Staging tree generated by `bamboo_iconpack generate`:

```text
<staging>/
  share/applications/<id>.desktop
  share/metainfo/<id>.metainfo.xml
  share/icons/hicolor/<N>x<N>/apps/<icon>.png
  share/icons/hicolor/scalable/apps/<icon>.svg
  share/icons/hicolor/symbolic/apps/<icon>-symbolic.svg
  icon.ico
  icon.icns
  win32/icon.ico
  win32/app.rc
  Info.plist
  packaging/flatpak/<id>.yml
  packaging/snap/snapcraft.yaml
  packaging/snap/gui/<id>.desktop
  packaging/snap/gui/<icon>.png
  generated/app_identity.generated.cpp
  generated/app_identity.generated.hpp
```

PNG is resized from the master with a Lanczos3 filter and premultiplied
alpha. The `.ico` includes sizes <=256 as PNG (falling back to the master when
the manifest declares none); the `.icns` uses PNG chunks (`icp4` 16, `icp5` 32,
`icp6` 64, `ic07` 128, `ic08` 256, `ic09` 512, `ic10` 1024). The `.desktop`
includes `Type=Application`, `Version=1.0`, `StartupWMClass`, `Terminal`,
`StartupNotify`, categories, MIME, keywords, actions, and `Exec=` with spec
quoting/escaping; the metainfo is a basic
`<component type="desktop-application">` with `launchable`, `provides`,
categories, keywords, license, and OARS `content_rating`.

## User integration (XDG)

`install_desktop_integration` writes atomically (tmp + rename) and
idempotently under `$XDG_DATA_HOME` (fallback `~/.local/share`):

- `applications/<id>.desktop` with `X-Bamboo-Managed=true`.
- `icons/hicolor/<N>x<N>/apps/<icon>.png` for every bitmap.
- `icons/hicolor/scalable/apps/<icon>.svg` and `symbolic/apps/<icon>-symbolic.svg` when SVGs exist.
- `metainfo/<id>.metainfo.xml` with a `BambooUI desktop integration (managed)` comment.
- Ownership state in `bamboo/desktop-integration/<id>.manifest`.

Before writing, it checks that any differing existing file is managed (marker
or state list); otherwise it fails with `refusing to overwrite unmanaged file`
unless `DesktopInstallOptions::force = true`. Reinstalling cleans stale icons
from a previous install. `remove_desktop_integration` removes only managed
files and is idempotent. Under `FLATPAK_ID`, `SNAP`, or `APPIMAGE` installation
and removal are a no-op (`skipped=true`) so `$HOME` is untouched inside the
package; `allow_packaged` forces it. After install/remove,
`update-desktop-database` and `gtk-update-icon-cache` are invoked best-effort
when present in `PATH` (`refresh_caches=false` disables them). XDG variables
and `FLATPAK_ID`/`SNAP`/`APPIMAGE` are listed in the
[environment variables reference](../reference/environment-variables.md).

## Pilots: IconProbe and LuxuryCam

`examples/icon_probe/` (`bamboo_icon_probe_example`) is the test bench:
manifest `examples/icon_probe/assets/app.bamboo.json`, master icon `icon.png`,
second icon `icon-alt.png` to toggle live through `Ui::set_window_icon`,
scalable and symbolic SVGs, and desktop actions. Its `main.cpp` uses the
embedded identity (`WindowOptions.app`), exposes buttons to toggle the icon and
install/remove user integration, and accepts `--install-desktop`,
`--remove-desktop`, and `--toggle-icon`.

LuxuryCam (`/home/julian/Documentos/Proyectos/LuxuryCam`) has its own
`assets/app.bamboo.json` (`com.scrakk.LuxuryCam`), a 1024x1024 master
`assets/app-icon.png`, `app-icon.svg`, and `app-icon-symbolic.svg`. Its CMake
includes `BambooAppMetadata.cmake` and calls
`bamboo_app_metadata(luxurycam_app MANIFEST ... EMBED_RUNTIME_IDENTITY)`;
`app/main.cpp` assigns
`options.app = *bamboo::desktop::embedded_app_identity()` before `App::run`.

Real verification commands used in this tree (Linux X11, `DISPLAY=:1`):

```bash
# Build + tests
cmake --build build -j2
ctest --test-dir build --output-on-failure

# Staging + user install
cmake --build build --target bamboo_icon_probe_example
./build/bamboo_icon_probe_example --install-desktop
cmake --build build --target install-user
ls "$HOME/.local/share/applications/dev.bamboui.IconProbe.desktop"
ls "$HOME/.local/share/icons/hicolor/256x256/apps/dev.bamboui.IconProbe.png"

# Window properties of a running app (own process, closed afterwards)
DISPLAY=:1 ./build/bamboo_icon_probe_example &
xprop -id "$(xdotool search --class IconProbe | head -1)" \
  WM_CLASS _NET_WM_ICON _GTK_APPLICATION_ID _KDE_NET_WM_DESKTOP_FILE
desktop-file-validate "$HOME/.local/share/applications/dev.bamboui.IconProbe.desktop"
```

On this machine (X11/Zorin GNOME 46, `DISPLAY=:1`) real verification gave:
`WM_CLASS(STRING) = "IconProbe", "IconProbe"` and `"LuxuryCam", "LuxuryCam"`;
`_GTK_APPLICATION_ID` with `dev.bamboui.IconProbe` and `com.scrakk.LuxuryCam`;
`_KDE_NET_WM_DESKTOP_FILE` with their respective `.desktop` files;
`_NET_WM_ICON` with 90190 CARDINAL items and sizes 16,24,32,48,64,128,256
(checked through `XGetWindowProperty`; `xprop` truncates its view at 62500
items); `.desktop` `StartupWMClass` matches `WM_CLASS`;
`desktop-file-validate` exits 0; `Gtk.IconTheme` and `Gio.DesktopAppInfo`
resolve `Icon=<id>` (with the binaries in `PATH`); and
`update-desktop-database` exits 0. Pressing `T` in IconProbe changes
`_NET_WM_ICON` live. On Wayland, GNOME Shell 50 reports the `app_id` set through
the `GLFW_WAYLAND_APP_ID` hint; the derivation matrix is covered by unit tests,
and the `xdg_toplevel_icon_v1` limit is documented above. `gtk-update-icon-cache` on `$XDG_DATA_HOME/icons/hicolor` cannot build
a cache because that user directory has no `index.theme`; the runtime only
invokes it when present (best-effort).

## Honest limits

- **Wayland**: `app_id` is set through the GLFW hint before creating the
  window; the optional `xdg_toplevel_icon_v1` window icon is not applied
  because GLFW 3.4 does not expose `xdg_toplevel` and Mutter 51/Sway/Hyprland
  do not support it. The dock icon relies on installed `.desktop` + `hicolor`
  files.
- **Windows/macOS**: the backends and generators (`.ico`, `.icns`, `.rc`,
  `Info.plist`) are implemented and tested at the text/byte level, but were
  not compiled or executed on this Linux host; macOS also has no wired Dawn
  backend in this tree (`#error` in `src/gpu/dawn/context.cpp`).
- **Packages**: Flatpak, Snap, and AppImage are delivered as a layout
  (`AppDir`) and data-driven recipes; no real `.flatpak`/`.snap`/`.AppImage`
  was built or signed.
- **Runtime icon**: `Ui::set_window_icon` changes `_NET_WM_ICON`/`WM_SETICON`
  on X11/Win32 and the Dock tile on macOS, but does not change
  `app_id`/`WM_CLASS` or rewrite the user's `.desktop`.
- **Manifest**: `id` requires at least two reverse-DNS segments; `icon.master`
  must be a square power-of-two PNG and declared sizes cannot exceed the
  master. Unknown keys are rejected.
- **No packaging**: a standalone binary without `.desktop`/icons installed in
  `~/.local/share` or the system prefix will not show the right icon in
  GNOME/KDE/XFCE docks; `_NET_WM_ICON` is only a complement/fallback.

## Tests

- `tests/app_identity_test.cpp` -> `bamboo_app_identity_tests` (ctest
  `app_identity`): manifest parsing/validation and clear errors, identity/hint
  derivation, `.desktop` golden (Exec quoting/escaping, actions, marker),
  metainfo/rc/plist/recipes, PNG/resize, ICO/ICNS, XDG/environment/packaging,
  install/remove/idempotence/ownership/stale cleanup, fake backend + `Ui`
  no-op, CMake-generated `embedded_app_identity`, `bamboo_iconpack` CLI, and
  ES/EN structural parity of this guide.
- `tests/app_metadata_test.cmake` (ctest `app_metadata_tool`): CLI
  `validate`/`generate`/`install-user`/`remove-user`, staging artifacts,
  `cmake --install` to a temporary prefix, `BambooInstallUser.cmake`,
  `BambooAppDir.cmake`, and the CMake configure error on an invalid manifest.

## Next steps

- [C++ API](../reference/cpp-api.md) — public headers and signatures.
- [Manifest reference](../reference/manifests.md) — `app.bamboo.json` and the other JSON formats.
- [Environment variables](../reference/environment-variables.md) — XDG and packaging detection.
- [Architecture overview](../architecture/overview.md) — where identity fits into startup.
- [Installation](../getting-started/install.md) — build, `cmake --install`, and `install-user`.
