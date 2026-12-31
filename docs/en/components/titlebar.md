---
title: "Titlebar (titlebar)"
group: components
order: 230
summary: "Custom window title bar with minimize/maximize/close controls."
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

> 🌐 [Leer en español](../../es/components/titlebar.md)

# Titlebar — `titlebar`

Custom window title bar with minimize/maximize/close controls.

- Manifest: `components/titlebar/data/component.json` (id `titlebar`, version `0.1.0`)
- Typed API: `bamboo::titlebar::build(props, ui)`
- Header: `include/bamboo/components/titlebar/TitlebarApi.hpp`

## How it is created

For frameless windows (native_titlebar=false). render_left/render_center leave gaps for the app's own chrome.

Window dragging on Linux/X11 is delegated to the WM with `_NET_WM_MOVERESIZE` (EWMH) so that movement is handled by the window manager — edge snap, tiling, and maximize-on-drag-to-top included — instead of asking the server for positions with `glfwSetWindowPos`, which several WMs (Mutter among them) ignore for already mapped windows. If the WM does not act on the message, the core falls back to absolute manual positioning anchored at the grab point. On Wayland the compositor owns both gestures: the core hands it the press with `xdg_toplevel.move`/`resize` and there is no manual fallback, because clients cannot place their own windows. Edge resizing of a window with a custom titlebar (`native_titlebar=false`) follows the same path: it tries to delegate to the WM with `_NET_WM_MOVERESIZE` and, if the WM does not act, falls back to absolute manual geometry polled in the loop — also with the cursor outside the window, where position callbacks no longer arrive — restoring without a jump if the window was maximized.

Per-platform system icons: on Linux they resolve from the OS icon theme (`window-minimize/maximize/restore/close(-symbolic).svg`); on Windows they come from the OS font **Segoe MDL2 Assets** (E921/E922/E923/E8BB), as in Electron/DWM. Inline SVGs are only the final fallback.

Through the registry (manifest defaults + your props on top):

```cpp
Element el = ui.components().create("titlebar", ui, Props{});
```

## Manifest props

Table generated from `components/titlebar/data/component.json`: exact type and default from the manifest. An empty color string means the theme token the component sets for that prop.

| Prop | Type | Default |
| --- | --- | --- |
| `title` | string | `"BamboUI"` |
| `height` | number | `36` |
| `show_minimize` | boolean | `true` |
| `show_maximize` | boolean | `true` |
| `show_close` | boolean | `true` |

## Bound animations

- Role `enter` → clip `titlebar/enter/bar_slide` (automatic wiring by the registry).
- Role `btn_hover` → clip `titlebar/feedback/btn_hover` (consumed by the component/host with `ui.components().animation()`).

They are manifest data: changing them hot-reloads with the window open. Full catalog and inspiration in [Animation catalog](../guides/animations-catalog.md) and [animations guide](../guides/animations.md).

## Related

- [Component index](README.md)
- [Creating a component](creating-a-component.md)
- [Manifest reference](../reference/manifests.md)
