---
title: "Identidad de aplicación e icono de ventana"
group: guides
order: 53
summary: "Sistema de identidad de app e icono universal de BamboUI: manifiesto único app.bamboo.json, API C++ (AppIdentity/AppIcon), backends X11/Wayland/Win32/macOS, tooling CMake bamboo_iconpack, integración XDG de usuario, layouts AppImage/Flatpak/Snap y pilotos IconProbe y LuxuryCam."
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

> 🌐 [Read in English](../../en/guides/app-icon-identity.md)

# Identidad de aplicación e icono de ventana

BamboUI separa la **identidad de la aplicación** de su **icono de ventana** en
dos capas que cooperan: un **manifiesto único** (`assets/app.bamboo.json`) que
gobierna los artefactos de empaquetado y los metadatos embebidos, y un
**runtime multiplataforma** que aplica esos datos a la ventana nativa antes y
después de crearla. El modelo es híbrido, como VS Code, GTK y Qt: el runtime
solo no basta porque en Linux el icono del dock/barra de tareas sale de la
identidad (`app_id`/`WM_CLASS` + `.desktop` instalado + icono en el tema
`hicolor`), no de `_NET_WM_ICON`; y el empaquetado solo tampoco basta porque
la ventana debe declarar la misma identidad al compositor.

## Modelo híbrido (runtime + packaging)

| Pieza | Ficheros | Responsabilidad |
| --- | --- | --- |
| Manifiesto | `assets/app.bamboo.json` (por app) | Origen único de verdad: id, textos, categorías, MIME, acciones, ejecutable y args, tamaños e iconos. |
| Parser/validación | `include/bamboo/platform/desktop/AppManifest.hpp`, `src/platform/desktop/manifest.cpp` | Parseo JSON estricto con claves desconocidas rechazadas, defaults nombrados, validación de id reverse-DNS, wm_class, actions, MIME y tamaños; comprueba PNG cuadrado y potencia de dos. |
| Modelo y derivación | `include/bamboo/platform/desktop/AppIdentity.hpp`, `src/platform/desktop/app_identity.cpp` | `IconBitmap`, `AppIcon`, `DesktopAction`, `DesktopOptions`, `AppIdentity`; deriva `<id>.desktop`, `Icon=`, `StartupWMClass`, `WM_CLASS`, `app_id`, AppUserModelID e iconos hicolor. |
| Renderizadores puros | `include/bamboo/platform/desktop/DesktopEntry.hpp`, `src/platform/desktop/desktop_entry.cpp` | `.desktop` (Desktop Entry spec con escapado de Exec), `metainfo.xml` (AppStream básico), `win32/app.rc`, `Info.plist` y recetas Flatpak/Snap. |
| Códecs de icono | `include/bamboo/platform/desktop/IconImage.hpp`, `src/platform/desktop/icon_image.cpp` | PNG decode/encode (stb), redimensionado Lanczos3 con alfa premultiplicado, contenedores ICO multiescala e ICNS de chunks PNG. |
| Backends de ventana | `include/bamboo/platform/desktop/Backend.hpp`, `src/platform/desktop/{backend,x11,wayland,win32}.cpp`, `macos.mm` | Un backend por plataforma: X11 (`WM_CLASS`, `_GTK_APPLICATION_ID`, `_KDE_NET_WM_DESKTOP_FILE`, `_NET_WM_ICON`), Wayland (`app_id` por hint GLFW, límite honesto de `xdg_toplevel_icon_v1`), Win32 (`AppUserModelID`, `WM_SETICON`), macOS (`NSApp setApplicationIconImage:`). |
| Integración XDG | `include/bamboo/platform/desktop/IconTheme.hpp`, `src/platform/desktop/icon_theme.cpp` | Rutas XDG, detección Flatpak/Snap/AppImage, escritura atómica/idempotente con marcador, remove y refresco best-effort de cachés. |
| Tooling de build | `cmake/BambooAppMetadata.cmake`, `tools/bamboo_iconpack.cpp`, `cmake/BambooInstallUser.cmake`, `cmake/BambooAppDir.cmake` | Valida en configure, genera identidad C++ embebida y staging de artefactos, instala en prefijo o en `$XDG_DATA_HOME`, y monta el layout AppDir. |
| Host BamboUI | `include/bamboo/core/app.hpp`, `src/core/app.cpp` | Aplica `WindowOptions.app` antes de `glfwCreateWindow`, aplica identidad/icono tras crear la ventana, expone `Ui::set_window_icon`/getters y `App::install_desktop_integration`/`remove_desktop_integration`. |
| Herramienta build | target `bamboo_iconpack` | CLI `validate`, `generate`, `install-user`, `remove-user`; enlaza el mismo núcleo que libbamboo para que build y runtime no diverjan. |
| Pilotos | `examples/icon_probe/`, LuxuryCam | Banco de pruebas con dos iconos y app real con manifiesto/icono propios, ambos con `EMBED_RUNTIME_IDENTITY`. |

## Investigación y fuentes

| Fuente | Qué aporta al diseño |
| --- | --- |
| VS Code (`resources/linux/code.desktop`, `gulpfile.vscode.linux.ts`, `product.json`) | Un único metadato genera `.desktop`, iconos, `StartupWMClass`, `.ico`, `.icns`, Snap y Flatpak. Es el modelo de referencia. |
| Electron (PR #49290 / issue #49285), electron-builder, electron-forge | El runtime solo pone `BrowserWindow.icon` (`_NET_WM_ICON`/`WM_SETICON`, y en 2026 `xdg_toplevel_icon_v1` donde exista) y `app.setDesktopName`/`app_id`; el empaquetador sigue escribiendo `.desktop` e iconos. No se adopta Electron. |
| Especificaciones freedesktop Desktop Entry, Icon Theme y AppStream | Claves y escapado de `.desktop`, `Icon=`, `Actions=`, `StartupWMClass`; rutas `hicolor/<N>x<N>/apps` y metainfo XML. |
| GNOME shell-tracker, KDE/GNOME/XFCE/Cinnamon/MATE | El matcher asocia ventanas con `.desktop` por `WM_CLASS` ↔ `StartupWMClass` y `_GTK_APPLICATION_ID`/`_KDE_NET_WM_DESKTOP_FILE`; sin `.desktop` o con mismatch aparece icono genérico o entrada duplicada. |
| Qt (`QGuiApplication::setDesktopFileName`), GTK (`gtk_window_set_icon_name`, `GtkApplication`) | En Wayland `app_id` debe coincidir exactamente con `<app_id>.desktop`; el icono del tema se resuelve por `Icon=`. |
| Wayland `xdg_toplevel_icon_v1` (staging) | KWin/Labwc/Muffin lo anuncian; Mutter 51/Sway/Hyprland no. Requiere el objeto `xdg_toplevel`, que GLFW 3.4 no expone (`glfwGetWaylandWindow` solo da `wl_surface`). |
| Flatpak/Snap/AppImage, `.deb`/`.rpm`/tarball | Cada formato tiene layout propio (`files/share/...`, `snap/gui`, `AppDir/.DirIcon`); en tarball/dev el usuario necesita `.desktop` + iconos en `~/.local/share`. |
| GLFW #2597 y GLFW 3.4 (`GLFW_X11_CLASS_NAME`, `GLFW_X11_INSTANCE_NAME`, `GLFW_WAYLAND_APP_ID`, `glfwSetWindowIcon`) | Los hints se aplican antes de crear la ventana; `glfwSetWindowIcon` cubre `_NET_WM_ICON` en X11 y `WM_SETICON` en Win32, y devuelve `GLFW_FEATURE_UNAVAILABLE` en Wayland/macOS. |
| Microsoft `WM_SETICON`/AppUserModelIDs y Apple `CFBundleIconFile`/Dock tile | En Windows el icono de barra de tareas depende del `AppUserModelID` y de `WM_SETICON`; en macOS del bundle y del Dock tile (`NSApp setApplicationIconImage:`). |

## Manifiesto `app.bamboo.json`

Cada app declara su identidad en un JSON (los pilotos usan
`assets/app.bamboo.json`). La ruta es configurable por target en CMake. La
validación es estricta: cualquier clave desconocida falla con un mensaje que
nombra el campo y la ruta del manifiesto.

| Campo | Tipo | Requerido | Validación / uso |
| --- | --- | --- | --- |
| `$schema` | string | No | Metadato informativo; se valida el tipo y se ignora. |
| `id` | string | Sí | Reverse-DNS / D-Bus (`[A-Za-z_][A-Za-z0-9_-]*` separados por puntos, al menos dos segmentos, ≤255 chars, sin sufijo `.desktop`). Deriva `<id>.desktop`, `Icon=`, `app_id`, `WM_CLASS`, `StartupWMClass` y AppUserModelID. |
| `name` | string | Sí | Nombre visible (`Name=`); no vacío, sin caracteres de control. |
| `comment` | string | Sí | `Comment=` y `summary` AppStream; no vacío. |
| `generic_name` | string | No | `GenericName=` en el `.desktop`. |
| `categories` | array de string | No | Categorías freedesktop (`[A-Za-z0-9-]+`); se emiten separadas por `;`. |
| `mime_types` | array de string | No | Tipos `type/subtype` sin duplicados; `MimeType=` y `<mediatype>` AppStream. |
| `keywords` | array de string | No | Sin `;` ni duplicados; `Keywords=` y `<keyword>` AppStream. |
| `exec` | string | No | Binario/comando de `Exec=`; default `name`. CMake permite override con `EXEC`. |
| `exec_args` | array de string | No | Argumentos por defecto; códigos de campo como `%F`/`%U` se preservan y los `%` literales se escapan como `%%`. |
| `actions` | array de objeto | No | Cada uno `{id, name, args}`: `id` `[A-Za-z0-9-]+` único, `name` no vacío, `args` array; genera `Actions=` y grupos `[Desktop Action <id>]`. |
| `startup_notify` | bool | No | `StartupNotify=`; default `false` (default nombrado en `defaults`). |
| `terminal` | bool | No | `Terminal=`; default `false`. |
| `version` | string | No | Versión para AppStream, `Info.plist` y `VERSIONINFO`; default `"0.0.0"`. |
| `license` | string | No | Licencia del proyecto para metainfo (`<project_license>`) si existe. |
| `homepage` | string | No | URL `http://` o `https://` para `<url type="homepage">`. |
| `developer_name` | string | No | `<developer_name>` AppStream y `CompanyName` en `.rc`. |
| `wm_class` | string | No | Override desaconsejado de `WM_CLASS`/`StartupWMClass`; por defecto último segmento del `id` (`com.scrakk.LuxuryCam` → `LuxuryCam`). |
| `icon.master` | string | Sí | PNG relativo seguro, cuadrado y de lado potencia de dos (16..4096). Fuente para redimensionar. |
| `icon.svg` | string | No | SVG escalable relativo (debe contener `<svg>`); se instala en `hicolor/scalable/apps/<icon>.svg`. |
| `icon.symbolic` | string | No | SVG simbólico relativo; se instala en `hicolor/symbolic/apps/<icon>-symbolic.svg` y sirve de escalable si falta `icon.svg`. |
| `icon.sizes` | array de int | No | Tamaños hicolor (8..4096, sin duplicados, ≤ lado del master); default `16,24,32,48,64,128,256`. |
| `icon.name` | string | No | Override del nombre de tema (`[A-Za-z0-9_.-]`); default = `id`. |
| `install_user_desktop` | bool | No | Si `true`, `App::run` invoca `install_desktop_integration` al arrancar; default `false` (los empaquetadores no deben escribir en `$HOME`). |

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

Los defaults viven en `bamboo::desktop::defaults` (`AppIdentity.hpp`), no
repartidos por la lógica. El parser está en `src/platform/desktop/manifest.cpp`
y se usa tanto en `bamboo_iconpack` como en runtime (fallback si una app no
embebe identidad). `src/platform/desktop/desktop_entry.cpp` implementa el
escapado de `Exec`: comillas dobles si hay caracteres reservados, escape de
`"`, `` ` ``, `$` y `\`, y `%%` para `%` literal.

## API C++ pública

| Cabecera | Contenido |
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

`WindowOptions::app` se aplica **antes** de `glfwCreateWindow` mediante
`glfwWindowHintString` (`GLFW_X11_CLASS_NAME`, `GLFW_X11_INSTANCE_NAME`,
`GLFW_WAYLAND_APP_ID`) y **después** con el backend seleccionado. Si
`options.app.app_id` está vacío, `App::run` usa la identidad registrada por el
`app_identity.generated.cpp` que genera `bamboo_app_metadata(... EMBED_RUNTIME_IDENTITY)`.
`Ui::set_window_icon` solo se acepta en el hilo UI y nunca modifica
`app_id`/`WM_CLASS`; devuelve `false` si el backend no lo soporta. Ver también
la [referencia de API C++](../reference/cpp-api.md).

## Backends y matriz de plataforma

Todos los backends implementan el mismo contrato `DesktopBackend`
(`matches`, `apply_identity`, `apply_icon`) y se registran una sola vez en
`src/platform/desktop/backend.cpp`. `x11.cpp` resuelve Xlib dinámicamente con
`dlopen("libX11.so.6")` (libbamboo no enlaza libX11); escribe `WM_CLASS`,
`_GTK_APPLICATION_ID` (UTF8_STRING), `_KDE_NET_WM_DESKTOP_FILE` y
`_NET_WM_ICON` multiescala. `wayland.cpp` documenta el límite real de GLFW 3.4.
`win32.cpp` queda tras `#ifdef _WIN32` y `macos.mm` tras `#ifdef __APPLE__`.

| Plataforma / entorno | Mecanismo real | Trampa principal |
| --- | --- | --- |
| Linux X11 GNOME | `WM_CLASS` + `StartupWMClass` + `.desktop` + `hicolor` + `_GTK_APPLICATION_ID` | Sin `.desktop` o con `WM_CLASS` distinto de `StartupWMClass`, GNOME pinta icono genérico o ventana duplicada. |
| Linux X11 KDE Plasma | `WM_CLASS` + `_KDE_NET_WM_DESKTOP_FILE` + `StartupWMClass` | KDE prioriza el desktop file de `_KDE_NET_WM_DESKTOP_FILE`; si falta, cae a `WM_CLASS`. |
| Linux X11 XFCE/Cinnamon/MATE | `WM_CLASS` ↔ `StartupWMClass` + `.desktop` | Matchers más estrictos con el casing; por eso instancia y clase se emiten resueltas desde el manifiesto. |
| Wayland nativo | `xdg_toplevel.set_app_id` desde `GLFW_WAYLAND_APP_ID`; `.desktop` con nombre exacto `<app_id>.desktop` | `app_id` debe coincidir exactamente; GLFW 3.4 no expone `xdg_toplevel`, así que `xdg_toplevel_icon_v1` no se aplica (Mutter 51/Sway/Hyprland tampoco lo traen). |
| Flatpak | Layout propio en `/app/share`; `FLATPAK_ID` | `install_desktop_integration` no escribe en `$HOME` (`skipped=true`) salvo `allow_packaged`. |
| Snap | `snap/gui/<id>.desktop` + icono; `SNAP` | Igual: no se escribe en `$HOME` dentro del sandbox; se reusan los artefactos del staging. |
| AppImage | `AppDir`: `.desktop`, `<icon>.png`, `.DirIcon`, `AppRun`, `usr/share/...`; `APPIMAGE` | El helper `bamboo_app_appdir` monta el layout; el empaquetado completo de librerías no lo hace BamboUI. |
| `.deb`/`.rpm` | `cmake --install --prefix /usr` instala `share/applications`, `share/icons/hicolor`, `share/metainfo` | La identidad embebida debe coincidir con el manifiesto usado al empaquetar. |
| Tarball / ejecución desde build | `install-user` o `App::install_desktop_integration` en `$XDG_DATA_HOME` | En dev el binario suele estar fuera del `PATH`: `exec` del manifiesto o `--exec` deben apuntar al comando real. |
| Windows | `SetCurrentProcessExplicitAppUserModelID(app_id)` + `WM_SETICON` big/small desde `.ico`/bitmaps + `win32/app.rc` | El icono de la barra de tareas depende del AppUserModelID y de que el `.ico` esté en el `.rc`; no compilado/probado en este host Linux. |
| macOS | `CFBundleIconFile`/`Info.plist` + `icon.icns` + `NSApp setApplicationIconImage:` | El bundle es la fuente de verdad; Dawn macOS no está cableado en este árbol y no se compiló aquí. |

El icono de ventana en X11 se escribe en `_NET_WM_ICON` como array de `long`
empaquetado (formato 32 de Xlib), igual que `glfwSetWindowIcon`; en X11/Win32
se usa además la ruta nativa de GLFW en la creación inicial y nunca se llama en
Wayland/macOS, donde GLFW devuelve `GLFW_FEATURE_UNAVAILABLE`. `WM_HINTS`
legado no se usa: `_NET_WM_ICON` es el estándar EWMH vigente.

## Tooling CMake y artefactos

`cmake/BambooAppMetadata.cmake` valida el manifiesto en configure con errores
`FATAL_ERROR` que incluyen target y ruta, define el target `bamboo_iconpack` y
expone `bamboo_app_metadata`:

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

| Opción / target | Qué hace |
| --- | --- |
| `bamboo_app_metadata(<target> MANIFEST <path> [EMBED_RUNTIME_IDENTITY] [STAGING_DIR <dir>] [EXEC <cmd>])` | Genera artefactos en `<build>/appmeta/<target>/` (o `STAGING_DIR`); con `EMBED_RUNTIME_IDENTITY` añade `generated/app_identity.generated.cpp` y `.hpp` al target para registrar `embedded_app_identity()`. |
| `bamboo_iconpack validate --manifest <path>` | Valida sintaxis, PNG master (cuadrado/potencia de dos), tamaños y SVG; exit != 0 con error claro. |
| `bamboo_iconpack generate ...` | Genera staging y, opcionalmente, las fuentes C++ embebidas; usado por el custom command de CMake. |
| `bamboo_iconpack install-user ...` | Ejecuta la integración de usuario compartida con el runtime (mismo código de `icon_theme.cpp`). |
| `bamboo_iconpack remove-user --app-id <id>` | Elimina los ficheros gestionados de `$XDG_DATA_HOME`. |
| `cmake --install build --prefix <p>` | Instala `share/applications`, `share/icons/hicolor`, `share/metainfo` en el prefijo estándar. |
| `cmake --build build --target <target>_install_user` / `install-user` | Instala en `$XDG_DATA_HOME` sin root; `cmake/BambooInstallUser.cmake` recorre los targets registrados. |
| `bamboo_app_appdir(<target> ...)` / `<target>_appdir` | Monta `AppDir`: `.desktop`, `<icon>.png`, `.DirIcon`, `AppRun`, `usr/bin/<exec>`, `usr/share/{applications,icons/hicolor,metainfo}`. |
| `packaging/flatpak/<id>.yml`, `packaging/snap/snapcraft.yaml`, `packaging/snap/gui/...` | Recetas data-driven que reutilizan los artefactos generados; los `finish-args`/`plugs` son punto de partida editable. |

Árbol de staging generado por `bamboo_iconpack generate`:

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

El PNG se redimensiona desde el master con filtro Lanczos3 y alfa
premultiplicado. El `.ico` incluye los tamaños ≤256 como PNG (con fallback al
master si el manifiesto no declara ninguno); el `.icns` usa chunks PNG
(`icp4` 16, `icp5` 32, `icp6` 64, `ic07` 128, `ic08` 256, `ic09` 512, `ic10`
1024). El `.desktop` incluye `Type=Application`, `Version=1.0`,
`StartupWMClass`, `Terminal`, `StartupNotify`, categorías, MIME, keywords,
acciones y `Exec=` con quoting/escapado de la especificación; el metainfo es un
`<component type="desktop-application">` básico con `launchable`, `provides`,
categorías, keywords, licencia y `content_rating` OARS.

## Integración de usuario (XDG)

`install_desktop_integration` escribe de forma atómica (tmp + rename) e
idempotente bajo `$XDG_DATA_HOME` (fallback `~/.local/share`):

- `applications/<id>.desktop` con `X-Bamboo-Managed=true`.
- `icons/hicolor/<N>x<N>/apps/<icon>.png` para cada bitmap.
- `icons/hicolor/scalable/apps/<icon>.svg` y `symbolic/apps/<icon>-symbolic.svg` si hay SVG.
- `metainfo/<id>.metainfo.xml` con comentario `BambooUI desktop integration (managed)`.
- Estado de propiedad en `bamboo/desktop-integration/<id>.manifest`.

Antes de escribir, comprueba que un fichero existente distinto sea gestionado
(marcador o lista de estado); si no, falla con `refusing to overwrite unmanaged
file` salvo `DesktopInstallOptions::force = true`. Reinstalar limpia iconos
obsoletos de una instalación anterior. `remove_desktop_integration` elimina solo
lo gestionado y es idempotente. En `FLATPAK_ID`, `SNAP` o `APPIMAGE` la
instalación/eliminación es un no-op (`skipped=true`) para no tocar `$HOME`
dentro del paquete; `allow_packaged` lo fuerza. Tras instalar/eliminar se
invocan best-effort `update-desktop-database` y `gtk-update-icon-cache` si
existen en `PATH` (`refresh_caches=false` los desactiva). Las variables XDG y
`FLATPAK_ID`/`SNAP`/`APPIMAGE` están en la
[referencia de variables de entorno](../reference/environment-variables.md).

## Pilotos: IconProbe y LuxuryCam

`examples/icon_probe/` (`bamboo_icon_probe_example`) es el banco de pruebas:
manifiesto `examples/icon_probe/assets/app.bamboo.json`, icono master
`icon.png`, segundo icono `icon-alt.png` para alternar en vivo con
`Ui::set_window_icon`, SVG escalable y simbólico, y acciones de escritorio. Su
`main.cpp` usa la identidad embebida (`WindowOptions.app`), expone botones para
alternar icono y para instalar/eliminar integración de usuario, y acepta
`--install-desktop`, `--remove-desktop` y `--toggle-icon`.

LuxuryCam (`/home/julian/Documentos/Proyectos/LuxuryCam`) tiene su propio
`assets/app.bamboo.json` (`com.scrakk.LuxuryCam`), master 1024×1024
`assets/app-icon.png`, `app-icon.svg` y `app-icon-symbolic.svg`. Su CMake
incluye `BambooAppMetadata.cmake` y llama a `bamboo_app_metadata(luxurycam_app
MANIFEST ... EMBED_RUNTIME_IDENTITY)`; `app/main.cpp` asigna
`options.app = *bamboo::desktop::embedded_app_identity()` antes de `App::run`.

Comandos de verificación real usados en este árbol (Linux X11, `DISPLAY=:1`):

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

En esta máquina (X11/Zorin GNOME 46, `DISPLAY=:1`) la verificación real dio:
`WM_CLASS(STRING) = "IconProbe", "IconProbe"` y `"LuxuryCam", "LuxuryCam"`;
`_GTK_APPLICATION_ID` con `dev.bamboui.IconProbe` y `com.scrakk.LuxuryCam`;
`_KDE_NET_WM_DESKTOP_FILE` con sus respectivos `.desktop`; `_NET_WM_ICON` con
90190 elementos CARDINAL y escalas 16,24,32,48,64,128,256 (comprobado con
`XGetWindowProperty`; `xprop` trunca su vista a 62500 elementos);
`StartupWMClass` del `.desktop` coincide con `WM_CLASS`;
`desktop-file-validate` devuelve 0; `Gtk.IconTheme` y `Gio.DesktopAppInfo`
resuelven `Icon=<id>` (con los binarios en `PATH`); y `update-desktop-database`
devuelve 0. Pulsar `T` en IconProbe cambia `_NET_WM_ICON` en caliente. En
Wayland, GNOME Shell 50 informa del `app_id` fijado con el hint
`GLFW_WAYLAND_APP_ID`; la matriz de derivación está cubierta por tests
unitarios, y el límite de `xdg_toplevel_icon_v1` está documentado arriba.
`gtk-update-icon-cache` sobre `$XDG_DATA_HOME/icons/hicolor` no genera caché
porque ese directorio de usuario no tiene `index.theme`; el runtime solo lo
invoca si existe (best-effort).

## Límites honestos

- **Wayland**: `app_id` se fija por hint GLFW antes de crear la ventana; el
  icono de ventana opcional `xdg_toplevel_icon_v1` no se aplica porque GLFW 3.4
  no expone `xdg_toplevel` y Mutter 51/Sway/Hyprland no lo soportan. El icono
  del dock depende de `.desktop` + `hicolor` instalados.
- **Windows/macOS**: los backends y generadores (`.ico`, `.icns`, `.rc`,
  `Info.plist`) están implementados y testeados en texto/bytes, pero no se
  compilaron ni ejecutaron en este host Linux; macOS además no tiene Dawn
  cableado en este árbol (`#error` en `src/gpu/dawn/context.cpp`).
- **Empaques**: Flatpak, Snap y AppImage se entregan como layout (`AppDir`) y
  recetas data-driven; no se construyó un `.flatpak`/`.snap`/`.AppImage` real
  ni se firmó nada.
- **Icono en runtime**: `Ui::set_window_icon` cambia `_NET_WM_ICON`/`WM_SETICON`
  en X11/Win32 y el Dock tile en macOS, pero no cambia `app_id`/`WM_CLASS` ni
  reescribe el `.desktop` del usuario.
- **Manifiesto**: `id` exige al menos dos segmentos reverse-DNS; `icon.master`
  debe ser PNG cuadrado de lado potencia de dos y los tamaños declarados no
  pueden superar el master. No se aceptan claves desconocidas.
- **Sin empaquetado**: un binario suelto sin `.desktop`/iconos instalados en
  `~/.local/share` o en el prefijo del sistema no tendrá icono correcto en
  docks GNOME/KDE/XFCE; `_NET_WM_ICON` es solo complemento/fallback.

## Pruebas

- `tests/app_identity_test.cpp` → `bamboo_app_identity_tests` (ctest
  `app_identity`): parseo/validación y errores claros del manifiesto,
  derivación de identidad/hints, golden de `.desktop` (quoting/escapado de
  Exec, acciones, marcador), metainfo/rc/plist/recetas, PNG/redimensionado,
  ICO/ICNS, XDG/entorno/empaquetado, instalación/eliminación/idempotencia/
  ownership/limpieza de obsoletos, backend fake + no-op de `Ui`,
  `embedded_app_identity` generada por CMake, CLI `bamboo_iconpack` y paridad
  estructural ES/EN de esta guía.
- `tests/app_metadata_test.cmake` (ctest `app_metadata_tool`): CLI
  `validate`/`generate`/`install-user`/`remove-user`, artefactos de staging,
  `cmake --install` a prefijo temporal, `BambooInstallUser.cmake`,
  `BambooAppDir.cmake` y error de configuración CMake con manifiesto inválido.

## Siguientes pasos

- [API C++](../reference/cpp-api.md) — cabeceras públicas y firmas.
- [Referencia de manifiestos](../reference/manifests.md) — `app.bamboo.json` y el resto de JSON.
- [Variables de entorno](../reference/environment-variables.md) — XDG y detección de empaquetado.
- [Resumen de arquitectura](../architecture/overview.md) — dónde encaja la identidad en el arranque.
- [Instalación](../getting-started/install.md) — build, `cmake --install` y `install-user`.
