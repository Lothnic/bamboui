---
title: "Instalación"
group: start
order: 10
summary: "Requisitos reales del build, modos de Dawn, cómo compilar los ejemplos y cómo instalar libbamboo para enlazarla desde otra app."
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

> 🌐 [Read in English](../../en/getting-started/install.md)

# Instalación

BamboUI se compila con CMake y produce **una** librería compartida: `libbamboo.so`. Todo lo que necesita (Dawn, GLFW, HarfBuzz, el atlas de glifos horneado y la fuente Inter) va dentro, así que una app consumidora solo enlaza contra esa librería. Así está declarado en `CMakeLists.txt`.

## Requisitos

| Pieza | Por qué |
| --- | --- |
| CMake ≥ 3.22 | `cmake_minimum_required(VERSION 3.22)` en `CMakeLists.txt`. |
| Ninja (recomendado) | El README del repo lo usa; cualquier generador funciona, pero el hot-reload invoca directamente la herramienta del generador. |
| Compilador C++20 | `CMAKE_CXX_STANDARD 20` con `CXX_STANDARD_REQUIRED ON`. |
| GLFW 3 | Ventana. Puede venir vendorizado/encontrado en build time (ver `cmake/Dependencies.cmake`). |
| HarfBuzz + FreeType | Shaping y rasterizado de texto. |
| ICU (`icu-uc`, `icu-i18n`) | Segmentación Unicode, breaks de línea y bidi. |
| Dawn (WebGPU) | El renderer. Ver «Dawn» abajo. |
| Python 3 (opcional) | Solo para el target `bench` (`tools/bench.py`). |

Opcionales, detectados en silencio si existen (ver `cmake/Dependencies.cmake`):

- **libwebp / libtiff** — decodificadores extra salvo que se fuerce vendorizado. PNG/JPEG/SVG funcionan con los decodificadores incorporados.
- **Archivos de desarrollo de libwayland y libxkbcommon** (`libwayland-dev` y `libxkbcommon-dev` en Debian/Ubuntu) — compilan el backend de ventana Wayland nativo junto a X11 (`BAMBOO_WAYLAND`, activo por defecto). Sin ellos CMake avisa y compila solo para X11, así que en un escritorio Wayland las ventanas pasan por XWayland. No hacen falta para ejecutar una app.
- **Clang/LLVM de desarrollo** — habilita el REPL de hot-reload en proceso (`BAMBOO_HOT_REPL`). Sin él, el hot-reload sigue funcionando por la vía lenta (build del módulo + swap).

## Compilar

El driver del repo elige la plataforma y evita repetir los flags de CMake:

```bash
./build.sh --linux          # libbamboo.so nativo      -> build/
./build.sh --windows        # bamboo.dll cross-MSVC    -> build-win-msvc/
./build.sh --both           # las dos
./build.sh --linux --test   # compila y corre las suites headless
./build.sh --windows --test # compila y corre bamboo_tests.exe en Wine
```

El modo manual sigue disponible:

```bash
cmake -S . -B build -G Ninja
cmake --build build -j8
```

Con esto quedan en `build/`, entre otros:

| Binario | Qué es |
| --- | --- |
| `bamboo_text_example` | La galería de componentes de `examples/text/` (una card por componente). |
| `bamboo_discord_example` | Réplica de Discord en `examples/discord_example/`. |
| `bamboo_border_resize_example` | El borde entre paneles convertido en resize (`examples/border_resize/`). |
| `bamboo_layout_system_example` | Target condicional: CMake solo lo añade si existe `examples/layout_system/app/main.cpp` (guardado con `if(EXISTS…)`); esa carpeta **no está en este árbol**, así que un build desde cero no lo produce (puede quedar un binario previo en la raíz). |
| `bamboo_devtools` | El inspector: es una app BamboUI más (`apps/devtools/`). |
| `libbamboo.so` | La librería. |

Cada ejemplo copia `assets/` junto a su ejecutable en un paso `POST_BUILD`, porque las imágenes de ejemplo se referencian por ruta relativa. Tu app puede no necesitar assets en disco: la fuente y el atlas van embebidos en la librería.

### Windows nativo (MSVC en Windows)

`build-windows.ps1` compila el mismo árbol de forma nativa en Windows con MSVC
y Ninja, usando vcpkg para las dependencias (sin pkg-config, xwin ni Wine).
Requisitos:

- **Visual Studio 2022 Build Tools** con el workload de C++
  (`Microsoft.VisualStudio.Workload.VCTools`).
- **CMake ≥ 3.22** y **Ninja** en el `PATH`.
- **vcpkg** clonado en `.win-deps/vcpkg` (o `BAMBOO_VCPKG_ROOT`):

  ```powershell
  git clone https://github.com/microsoft/vcpkg .win-deps/vcpkg
  .\.win-deps\vcpkg\bootstrap-vcpkg.bat
  .\.win-deps\vcpkg\vcpkg.exe install icu glfw3 freetype "harfbuzz[freetype]" libwebp tiff --triplet x64-windows-static-md
  ```

- **Dawn para Windows**: el asset `…-windows-latest-Release.tar.gz` de
  `BAMBOO_DAWN_TAG`, extraído en `third_party/dawn-win` (o `BAMBOO_DAWN_ROOT`).
- **tree-sitter** runtime y gramática C++ en `third_party/tree-sitter` y
  `third_party/tree-sitter-cpp` (o `BAMBOO_TREESITTER_ROOT`); si faltan, CMake
  descarga los archivos fijados v0.25.10 / v0.23.4 dentro del build tree.
- **Runtime VC++** (`VCRUNTIME140.dll`, `MSVCP140.dll`) en la máquina que corre
  los binarios, o copiado junto al `.exe`.

```powershell
.\build-windows.ps1                 # bamboo.dll + todos los ejemplos -> build-win-msvc/
.\build-windows.ps1 -Clean
.\build-windows.ps1 -Target bamboo_text_example bamboo_gpu_showcase_example
.\build-windows.ps1 -Tests          # corre ctest
```

Todas las dependencias se alinean a **`/MD`** (`MultiThreadedDLL`), igual que el
Dawn prebuildeado de Windows. El backend D3D12 de Dawn carga `dxcompiler.dll`,
`dxil.dll` y `d3dcompiler_47.dll` en runtime; el build las copia desde el
Windows SDK instalado junto a `bamboo.dll` cuando están disponibles, así que
mantenlas junto a los ejecutables (o en `PATH`) al desplegar en otra máquina.
Las fuentes y el atlas horneado se embeben como recursos Win32 `RT_RCDATA` en
vez de blobs GNU `.s/.incbin`; la superficie pública de la DLL la exporta CMake
automáticamente. El hot-reload en Windows nativo usa el build system del
sistema (Ninja) y vigila archivos por sondeo de mtime; el REPL en proceso con
Clang sigue siendo solo Linux.

El backend D3D12 elige el adaptador por DXGI con la misma política de GPU de
pantalla que Linux: prefiere la GPU hardware que maneja la pantalla principal,
pide su LUID a Dawn sin sondear adaptadores ajenos y solo cae a WARP si no hay
hardware (ver `BAMBOO_GPU_ADAPTER` / `BAMBOO_GPU_POWER` en
[variables de entorno](../reference/environment-variables.md)). La caché de
pipelines de Dawn en disco está activa por defecto en
`%LOCALAPPDATA%\bamboo\dawn-cache` (`BAMBOO_PIPELINE_CACHE=0` la desactiva,
`BAMBOO_PIPELINE_CACHE_DIR` cambia la carpeta).

### Windows desde Linux

`--windows` usa el toolchain MSVC cross (`clang --target=x86_64-windows-msvc`
+ xwin SDK). Requiere:

- `.win-deps/toolchain/LLVM-23.1.7-Linux-X64/bin/clang` y `clang++`, más el
  SDK xwin en `.win-deps/` (dependencias de máquina, no versionadas).
- Dawn estático para Windows en `third_party/dawn-win/`.
- FreeType/zlib/ICU MSVC en `.win-deps/deps-msvc/`.

Los artefactos quedan en `build-win-msvc/bamboo.dll`, `bamboo.lib` y
`bamboo_treesitter.lib`. El script falla con un mensaje explícito si falta el
toolchain o Dawn para Windows.

## Dawn: de dónde sale WebGPU

La caché `BAMBOO_DAWN_MODE` decide el origen, por este orden (`cmake/Dependencies.cmake`):

- `local` (default) — `third_party/dawn`. Si no está, CMake pasa solo a descargar.
- `download` — descarga el prebuilt fijado (`BAMBOO_DAWN_TAG` / `BAMBOO_DAWN_URL`) la primera vez.
- `system` — `find_package(Dawn)` del sistema.

```bash
cmake -S . -B build -DBAMBOO_DAWN_MODE=system
cmake -S . -B build -DBAMBOO_DAWN_MODE=download
```

Dawn apunta a Vulkan, D3D12, Metal y navegador según el README; en este árbol la vía probada y presente es Linux + Vulkan.

## Instalar para enlazar desde otra app

```bash
cmake --install build --prefix /ruta/bambo
# tu app compila con: -I/ruta/bambo/include -L/ruta/bambo/lib -lbamboo
```

Eso deja exactamente cabeceras + `libbamboo.so` (+ el `.pc` generado desde `cmake/bamboo.pc.in`). No hay assets que copiar: la fuente Inter y el atlas de glifos están horneados dentro de la librería (ver [Renderer](../architecture/renderer.md)).

Si tu app no usa CMake, enlaza la librería y añade `include/` (y el directorio de generados del build, si compilas contra el árbol sin instalar).

### Metadatos de app e integración de escritorio

Una app con identidad propia declara `assets/app.bamboo.json` y llama a
`bamboo_app_metadata(<target> MANIFEST ... EMBED_RUNTIME_IDENTITY)` tras
`include(cmake/BambooAppMetadata.cmake)`. Eso genera y, con
`cmake --install`, instala `.desktop`, iconos hicolor y metainfo en el prefijo
estándar; para desarrollo sin root, `install-user` escribe en
`$XDG_DATA_HOME` (`~/.local/share`). El CLI `build/bamboo_iconpack` permite
`validate`, `generate`, `install-user` y `remove-user`. Ver
[Identidad de app e icono de ventana](../guides/app-icon-identity.md).

```bash
cmake --build build --target bamboo_icon_probe_example
cmake --build build --target install-user   # $XDG_DATA_HOME, no root
./build/bamboo_icon_probe_example --install-desktop
desktop-file-validate "$HOME/.local/share/applications/dev.bamboui.IconProbe.desktop"
```

## Límites

- La plataforma de referencia es **Linux** (X11/Wayland). Windows nativo (MSVC +
  Ninja + vcpkg, Dawn D3D12) también compila y ejecuta los ejemplos. El REPL en
  proceso con Clang, el transporte loopback de devtools y las suites de
  integración de escritorio XDG siguen orientados a Linux.

## Windows (cross-compile desde Linux)

BamboUI compila y enlaza `bamboo.dll` en Windows con el target **MSVC ABI**
(clang en modo MSVC + `lld-link`), que es el mismo que consume una app
hecha con Visual Studio. MinGW/GCC **no** sirve para esta vía: el Dawn
prebuildeado de Windows es una librería estática MSVC y su ABI (mangling
+ SEH) no mezcla con GCC.

Piezas necesarias en disco (fuera del árbol, bajo `.win-deps/`):

- **Dawn de Windows**: mismo tag que el de Linux
  (`BAMBOO_DAWN_TAG`, ver `cmake/Dependencies.cmake`), asset
  `…-windows-latest-Release.tar.gz`, extraído en `third_party/dawn-win/`.
  Trae `lib/webgpu_dawn.lib` (estático, runtime `/MD`).
- **SDK de Windows + CRT**: splat de [xwin](https://github.com/Jake-Shadle/xwin)
  (`xwin-sdk/`). Los headers se consumen vía un espejo case-insensitive
  (`xwin-sdk-ci/`): el SDK usa mayúsculas canónicas (`Windows.h`) y hosts
  Linux son case-sensitive, así que hace falta la variante en minúscula
  enlazada para cada header.
- **FreeType y zlib MSVC** en `.win-deps/deps-msvc/` (mismo ABI y runtime).
- **ICU MSVC**: se compila con su `configure` apuntando al toolchain
  MSVC (`--host=x86_64-windows-msvc --with-cross-build=<host-build>`),
  con datos estáticos. Queda en `.win-deps/deps-msvc/`.
- **LLVM ≥ 19** (los headers del STL actual exigen Clang 19+ para el modo
  MSVC; se usó el tarball oficial 23.1.7 en `.win-deps/toolchain/`).

Todo va alineado a **`/MD`** (`MultiThreadedDLL`), que es el runtime del
prebuildeado de Dawn: mezclar `/MT` con `/MD` rompe el enlace con
`/failifmismatch: RuntimeLibrary`.

Comandos (desde la raíz del repo):

```bash
CL=$PWD/.win-deps/toolchain/LLVM-23.1.7-Linux-X64/bin
export PATH=$CL:$PATH
export PKG_CONFIG_LIBDIR=$PWD/.win-deps/deps-msvc/lib/pkgconfig:$HOME/vcpkg/installed/x64-mingw-static/lib/pkgconfig
cmake -S . -B build-win-msvc \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/windows-msvc.cmake \
    -DCMAKE_C_COMPILER=$CL/clang -DCMAKE_CXX_COMPILER=$CL/clang++ \
    -DBAMBOO_DAWN_ROOT=$PWD/third_party/dawn-win -DBAMBOO_DAWN_MODE=local \
    -DPKG_CONFIG_EXECUTABLE=/usr/bin/pkg-config
cmake --build build-win-msvc -j4 --target bamboo bamboo_tests
WINEPREFIX=/tmp/winepref wine build-win-msvc/bamboo_tests.exe
```

Notas de plataforma:

- La DLL **exporta todo** vía `bamboo_exports_msvc.def` (generado desde
  los símbolos `T` de los objetos). No hay anotaciones `dllexport` en el
  código; cuando se publique una DLL de Windows hay que curar un `.def`
  público en vez del automático.
- `BAMBOO_HOT_REPL` queda OFF por defecto en el cross MSVC (sin clang
  enlazado); el hot-reload funciona por la vía de build del sistema.
- Los iconos de ventana del titlebar custom salen de la fuente del OS
  (**Segoe MDL2 Assets**: minimizar E921, maximizar E922, restaurar
  E923, cerrar E8BB), sin SVGs hardcodeados — igual que Electron/DWM.
  En Linux ese mismo componente sigue usando los iconos del tema del
  sistema (`find_system_icon`) y los SVGs solo como último fallback.
- Runtime necesario al correr: `MSVCP140.dll`/`VCRUNTIME140.dll` +
  familia (en un Windows sin redistributable hay que desplegarlas junto
  al exe, como hace el paquete de scrakk).

Verificado: `bamboo_tests.exe` pasa bajo Wine, y `scrakk-studio-n.exe`
compilado contra esta DLL arranca en la VM Windows 11 IoT LTSC del host
(en QEMU, `~/VMs/win11-iot`).

## Siguientes pasos

- [Quick start](quickstart.md) — la primera ventana.
- [Setup de desarrollo](../contributing/setup.md) — tests y benchmarks.
