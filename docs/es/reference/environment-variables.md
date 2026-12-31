---
title: "Variables de entorno"
group: reference
order: 40
summary: "Cada BAMBOO_* que el runtime o CMake lee de verdad y en qué fichero: diagnóstico, benchmarks, devtools, iconos, blur y opciones de build."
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

> 🌐 [Read in English](../../en/reference/environment-variables.md)

# Variables de entorno

Dos familias distintas conviven bajo el mismo prefijo y no hay que mezclarlas:
**variables de entorno del proceso** (las lee el binario con getenv en tiempo
de ejecución) y **variables de caché de CMake** (las lee la configuración en
tiempo de build). Ambas listas salen de buscar los nombres en el árbol.

## Runtime (getenv)

### Diagnóstico y trazas

| Variable | Dónde | Qué hace |
| --- | --- | --- |
| `BAMBOO_CLICK_TRACE` | `src/core/app.cpp`, `src/input/input.cpp` | Forense de clicks: cada press/release se loguea con la rama de despacho. |
| `BAMBOO_FRAME_LOG` | `src/core/app.cpp` | Línea `[frame] t/dt/cpu/nodes/gen` por frame y `[render] wall/cpu` por render; útil para pacing de scroll y rebuilds. |
| `BAMBOO_FPS_LOG` | `src/core/app.cpp` | Cada ~60 frames presentados imprime `[fps]`: fps sostenido, ms medio y promedios de text/paint/blur/present/snap/draws/textcalls. |
| `BAMBOO_REBUILD_TRACE` | `src/core/app.cpp` | Línea `[rebuild] gen/nodes/build/layout/scroll/mode/class/roots/dirty` por reconstrucción del árbol (`mode=skip/incremental/full`, `class=paint/layout/structural/global`). |
| `BAMBOO_UPDATE_TRACE` | `src/core/app.cpp` | Línea `[update] bindings/resolve/damage/layout` por tick de bindings retenidos. |
| `BAMBOO_BINDING_TRACE` | `src/core/bindings.cpp` | Desglose por tipo (apply/reduce, text/bounds/style) de la evaluación de bindings. |
| `BAMBOO_DAMAGE_DEBUG` | `src/render/renderer.cpp` | Vuelca por frame si el render fue parcial/full, motivo, rects de daño, área cubierta y `update=<modo>`. |
| `BAMBOO_RENDER_LOG` | `src/render/renderer.cpp` | Tiempos del render por fase (snap/paint/encode/submit/total). |
| `BAMBOO_SCROLL_TRACE` | `src/core/app.cpp`, `src/gpu/dawn/context.cpp` | Traza de wheel, pasos suaves y resumen de frame de scroll (draw/paint/blur/draws). |
| `BAMBOO_SCROLL_DEBUG` | `src/core/embedded.cpp` | Dump de scroll en modo embebido. |
| `BAMBOO_LAYOUT_DEBUG` | `src/layout/layout.cpp` | Diagnóstico de overflow flex: `0` lo apaga, `1` avisa `[overflow]` cuando queda desborde real tras el shrink, `2` añade detalle por ítem y overflows que resolvió el shrink. Sin variable: nivel `1` en builds debug (`!NDEBUG`) y `0` en release. Se cachea en el primer uso. |
| `BAMBOO_INSPECT` | `src/core/embedded.cpp` | Dump del árbol colocado en modo embebido. |
| `BAMBOO_ICON_DUMP` | `src/render/icon_atlas.cpp` | Vuelca el atlas de iconos a disco para inspeccionarlo. |

### Retenido, layout y render parcial

| Variable | Dónde | Qué hace |
| --- | --- | --- |
| `BAMBOO_PAINT_AUDIT` | `src/core/app.cpp`, `src/core/embedded.cpp`, `src/core/retained.cpp` | `1` activa la auditoría debug del escape hatch manual `Ui::set_paint_update`: avisa `[paint-audit]` si el callback cambia campos de layout, estructura, métricas de texto fuera de caja restringida o geometría fuera de una caja fija compatible. Apagado no cuesta en régimen; ver [guía de decisión](../guides/paint-only-guide.md). |
| `BAMBOO_PARTIAL` | `src/render/renderer.cpp` | `0` desactiva el render parcial y el daño explícito: redraw completo directo (verificación A/B). |
| `BAMBOO_LAYOUT_INCREMENTAL` | `src/core/retained.cpp` | `0` desactiva el relayout incremental de cajas fijas. |
| `BAMBOO_LAYOUT_REUSE` | `src/core/app.cpp` | `0` fuerza layout completo en cada rebuild aunque la escena retenida diga skip/incremental. |

El modo de update del frame (`global`, `structural`, `layout-incremental`,
`paint(bindings)`, `manual`) se ve en devtools/inspector y en
`BAMBOO_DAMAGE_DEBUG`; no requiere variable nueva. Las tres categorías de
benchmark (default automático, paint-only manual estático, legacy rebuild) y
el checklist de seguridad están en
[la guía de decisión](../guides/paint-only-guide.md).

### Benchmarks

| Variable | Dónde | Qué hace |
| --- | --- | --- |
| `BAMBOO_BENCH` | `src/core/bench.cpp` | Emite el JSON de arranque del primer frame a stderr. |
| `BAMBOO_BENCH_OUT` | `src/core/bench.cpp` | Fichero al que se añade la misma línea. |
| `BAMBOO_SPIRV` | `src/render/renderer.cpp` | Usa los shaders SPIR-V horneados en vez de compilar WGSL con Tint en el arranque. |

### Backend de ventana

| Variable | Dónde | Qué hace |
| --- | --- | --- |
| `BAMBOO_WINDOW_BACKEND` | `src/core/app.cpp` | Solo Linux. `auto` (por defecto) sigue la sesión: Wayland nativo si es una sesión Wayland, X11 en caso contrario o si no se puede conectar con Wayland. `x11` fuerza X11/XWayland, por ejemplo para una app que necesita `Ui::x11_window()`, o para mantener las ventanas dentro de `xvfb-run` desde un escritorio Wayland. `wayland` fuerza Wayland. |

### Adaptador GPU y cachés

| Variable | Dónde | Qué hace |
| --- | --- | --- |
| `BAMBOO_PIPELINE_CACHE` | `src/gpu/dawn/context.cpp` | `0`, `off` o `false` desactiva la caché de pipelines en disco de Dawn. Activada por defecto para que los arranques en caliente reutilicen pipelines compilados. |
| `BAMBOO_PIPELINE_CACHE_DIR` | `src/gpu/dawn/context.cpp` | Directorio de las entradas por pipeline (por defecto: `$XDG_CACHE_HOME/bamboo/dawn-cache` o `~/.cache/bamboo/dawn-cache` en Linux; `%LOCALAPPDATA%\bamboo\dawn-cache` en Windows). Cada entrada se escribe en un temporal y se reemplaza atómicamente. |
| `BAMBOO_VULKAN_ICD` | `src/gpu/dawn/vulkan_icd.cpp` | Solo Linux. Sobrescribe el filtrado de ICD Vulkan por GPU de pantalla: `0`/`off` lo desactiva; cualquier otro valor no vacío se usa como lista de manifiestos (`:`-separados) para este arranque. |
| `BAMBOO_GPU_ADAPTER` | `src/gpu/dawn/adapter_select.cpp` | Solo Windows. Subcadena sin distinguir mayúsculas de la descripción del adaptador DXGI a fijar (por ejemplo `NVIDIA`, o `Basic Render` para WARP). Un nombre sin coincidencia falla en vez de elegir otra GPU. `WGPU_ADAPTER_NAME` se acepta como alias de respaldo. |
| `BAMBOO_GPU_POWER` | `src/gpu/dawn/adapter_select.cpp` | Solo Windows. `high` (o `high-performance`) prefiere el adaptador DXGI de alto rendimiento, `low` (o `low-power`) el de menor consumo, y `none`/`auto` mantiene la selección automática. Sin override, BamboUI toma la GPU hardware que maneja la pantalla principal, luego cualquier adaptador hardware y solo cae a WARP si no existe hardware; el LUID DXGI elegido se pide a Dawn para no sondear adaptadores ajenos. `WGPU_POWER_PREF` se acepta como alias de respaldo. |

### Devtools

| Variable | Dónde | Qué hace |
| --- | --- | --- |
| `BAMBOO_DEVTOOLS` | `src/devtools/devtools.cpp` | «1» abre el inspector al arrancar la app (lo lee App::run). |
| `BAMBOO_DEVTOOLS_BIN` | `src/devtools/devtools.cpp` | Ruta explícita del binario bamboo_devtools (si no, junto al ejecutable de la app). |
| `BAMBOO_DEVTOOLS_LAYOUT_OVERLAY` | `src/devtools/devtools.cpp` | Distinto de `0` activa el overlay de rects de layout y resaltado de overflow al abrir devtools; luego se puede togglear desde la API o el comando `overlay` del protocolo (ver [Devtools](../guides/devtools.md)). |

### IME (`bamboo::ime`)

| Variable | Dónde | Qué hace |
| --- | --- | --- |
| `BAMBOO_IME_CONFIG` | `src/ime/config.cpp` | Ruta de un JSON de configuración IME (`{"ime": {...}}` o el objeto directo). Se carga antes de los overrides de entorno. |
| `BAMBOO_IME` | `src/ime/config.cpp` | Interruptor maestro (`1/true/on/yes` vs `0/false/off/no`). `false` usa backend `none` y no toca el teclado normal. |
| `BAMBOO_IME_BACKEND` | `src/ime/config.cpp` | Backend: `auto`, `ibus`, `xim`, `fake`, `none` (y `windows`/`macos` en su plataforma). |
| `BAMBOO_IME_AUTO_ORDER` | `src/ime/config.cpp` | Lista separada por comas/vacío del orden de auto-detección (`auto_order`). |
| `BAMBOO_IME_IBUS_ADDRESS` | `src/ime/config.cpp` | Dirección D-Bus explícita del bus privado IBus. |
| `BAMBOO_IME_IBUS_SERVICE_NAME` / `BAMBOO_IME_IBUS_OBJECT_PATH` / `BAMBOO_IME_IBUS_CLIENT_NAME` | `src/ime/config.cpp` | Nombre de servicio, ruta raíz y `client_name` de `CreateInputContext`. |
| `BAMBOO_IME_IBUS_CONNECT_TIMEOUT_MS` / `BAMBOO_IME_IBUS_CALL_TIMEOUT_MS` | `src/ime/config.cpp` | Timeouts de conexión/llamadas D-Bus (1..10000). |
| `BAMBOO_IME_PREEDIT_VISIBLE` / `BAMBOO_IME_PREEDIT_UNDERLINE` | `src/ime/config.cpp` | Visibilidad del preedit inline y subrayado. |
| `BAMBOO_IME_MAX_SURROUNDING_CHARS` | `src/ime/config.cpp` | Tamaño máximo (caracteres) del texto circundante enviado al IME; `0` = sin límite. |
| `BAMBOO_IME_TRACE` | `src/ime/ibus_backend.cpp` | Distinto de vacío imprime en nivel trace cada señal IBus recibida (útil con `BAMBOO_IME_TRACE=1`). |
| `BAMBOO_IME_XIM_FORCE` | `src/ime/xim_backend.cpp` | Fuerza el backend XIM fuera de `auto`; requiere `DISPLAY` y un host que llame a `filter_x11_event`/`lookup_utf8` (GLFW no lo engancha). |

IBus descubre su bus privado leyendo también `IBUS_ADDRESS` del entorno y los
ficheros de `~/.config/ibus/bus/` (variables externas al toolkit). Prefiere el
fichero de `WAYLAND_DISPLAY`, después el de `DISPLAY`, y omite los ficheros cuyo
daemon ya no está en ejecución. Detalle en
[Entrada IME](../guides/input-ime.md).

### Ejemplos / apps

Leídas en `examples/effects_lab/main.cpp`: `BAMBOO_VSYNC` (`0`/otro valor
desactiva o activa vsync; la app lo activa por defecto), `BAMBOO_LAB_W` y
`BAMBOO_LAB_H` (ancho/alto lógico de la ventana, default 1600×1000).

### Iconos

| Variable | Dónde | Qué hace |
| --- | --- | --- |
| `BAMBOO_NODE_MODULES` | `src/icons/icon_pack.cpp` | Raíz node_modules alternativa para el descubrimiento del pack de iconos. |

### Identidad de app e integración de escritorio (XDG)

| Variable | Dónde | Qué hace |
| --- | --- | --- |
| `XDG_DATA_HOME` | `src/platform/desktop/icon_theme.cpp` | Raíz de la integración de usuario (`applications/`, `icons/hicolor/`, `metainfo/`, estado `bamboo/desktop-integration/`); fallback `~/.local/share` si falta o no es absoluta. |
| `XDG_DATA_DIRS` | `src/platform/desktop/icon_theme.cpp` | Lista separada por `:` de directorios de datos; fallback `/usr/local/share:/usr/share`. |
| `XDG_CONFIG_HOME` | `src/platform/desktop/icon_theme.cpp` | Expuesto en `XdgPaths`; fallback `~/.config`. |
| `XDG_CACHE_HOME` | `src/platform/desktop/icon_theme.cpp` | Expuesto en `XdgPaths`; fallback `~/.cache`. |
| `FLATPAK_ID` | `src/platform/desktop/icon_theme.cpp` | Detecta Flatpak; `install_desktop_integration`/`remove_desktop_integration` no escriben en `$HOME` (`skipped=true`) salvo `allow_packaged`. |
| `SNAP` | `src/platform/desktop/icon_theme.cpp` | Detecta Snap con el mismo comportamiento de no-op sobre `$HOME`. |
| `APPIMAGE` | `src/platform/desktop/icon_theme.cpp` | Detecta AppImage ejecutándose desde un AppDir montado. |

Detalle en [Identidad de app e icono de ventana](../guides/app-icon-identity.md).

### Blur (efectos)

Leídas en `src/render/effects/blur/blur_effect.cpp` para afinar la ruta
de desenfoque sin recompilar: `BAMBOO_BLUR_BOX` (fuerza caja),
`BAMBOO_BLUR_BOX_GPU` (caja en GPU), `BAMBOO_BLUR_CACHE` (tamaño de
caché de texturas scratch) y `BAMBOO_BLUR_DOWN` (factor de downsample,
con su valor como número). Son perillas de diagnóstico del backend, no
configuración de app.

## Build (caché de CMake, -D…)

| Variable | Default | Dónde | Qué hace |
| --- | --- | --- | --- |
| `BAMBOO_DAWN_MODE` | local | `cmake/Dependencies.cmake` | Origen de Dawn: local / system / download (con tag y URL fijados en BAMBOO_DAWN_TAG / BAMBOO_DAWN_URL y raíz en BAMBOO_DAWN_ROOT). |
| `BAMBOO_HOT` | ON | `cmake/BambooHot.cmake` | Construye la vista como módulo recargable y vigila fuentes. |
| `BAMBOO_HOT_REPL` | ON | `cmake/BambooHot.cmake` | Permite el compilador en proceso vía Clang (opcional si no están sus dev files). |
| `BAMBOO_HOT_DEBOUNCE_MS` | 25 | `cmake/BambooHot.cmake` | Periodo de silencio tras la última edición antes de compilar. |
| `BAMBOO_CLANG_ROOT` | vacío | `cmake/BambooHot.cmake` | Raíz de una instalación LLVM/Clang para el REPL (o la variable de entorno habitual de Clang). |
| `BAMBOO_VENDOR_DEPS` | ON | `cmake/BambooVendored.cmake` | Compila GLFW y HarfBuzz dentro de libbamboo.so en vez de depender de las .so del sistema. |
| `BAMBOO_WAYLAND` | ON | `cmake/BambooVendored.cmake` | Solo Linux. Compila el backend de ventana Wayland nativo junto a X11. Necesita `wayland-scanner` y los archivos de desarrollo de libwayland/libxkbcommon; sin ellos CMake avisa y compila solo para X11. |
| `BAMBOO_IME_IBUS` | ON | `CMakeLists.txt` | Backend IBus opcional vía `pkg-config gio-2.0`; con `OFF` o sin la lib el resto compila y `ibus` informa no disponible. |
| `BAMBOO_SHARED` | ON | `CMakeLists.txt` | Se conserva por compatibilidad: BamboUI siempre construye la librería compartida. |
| `BAMBOO_WISE_PAGE` | ruta del example wise | `CMakeLists.txt` | Página generada del ejemplo de porte con hot-reload F5; solo afecta a ese ejemplo opt-in. |

## Siguientes pasos

- [Benchmarks](../guides/benchmarks.md) — BAMBOO_BENCH en uso.
- [Devtools](../guides/devtools.md) — BAMBOO_DEVTOOLS en uso.
