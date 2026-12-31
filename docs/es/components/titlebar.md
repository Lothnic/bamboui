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

> 🌐 [Read in English](../../en/components/titlebar.md)

# Titlebar — `titlebar`

Custom window title bar with minimize/maximize/close controls.

- Manifiesto: `components/titlebar/data/component.json` (id `titlebar`, version `0.1.0`)
- API tipada: `bamboo::titlebar::build(props, ui)`
- Cabecera: `include/bamboo/components/titlebar/TitlebarApi.hpp`

## Cómo se crea

Para ventanas frameless (native_titlebar=false). render_left/render_center dejan huecos para el chrome propio de la app.

El arrastre de ventana en Linux/X11 se delega al WM con `_NET_WM_MOVERESIZE` (EWMH) para que el movimiento sea del gestor —snap a bordes, tiling y maximizar al arrastrar hacia arriba incluidos— en vez de pedirle posiciones al servidor con `glfwSetWindowPos`, que varios WM (Mutter entre ellos) ignoran para ventanas ya mapeadas. Si el WM no actúa sobre el mensaje, el core cae a un posicionamiento manual absoluto anclado en el punto de agarre. En Wayland el compositor es dueño de ambos gestos: el core le entrega la pulsación con `xdg_toplevel.move`/`resize` y no hay respaldo manual, porque los clientes no pueden colocar sus ventanas. El resize por los bordes de una ventana con titlebar propio (`native_titlebar=false`) sigue el mismo camino: intenta delegarlo al WM con `_NET_WM_MOVERESIZE` y, si el WM no actúa, cae a geometría manual absoluta poleada en el loop —también con el cursor fuera de la ventana, donde los callbacks de posición ya no llegan—, restaurando sin salto si la ventana estaba maximizada.

Iconos del sistema por plataforma: en Linux se resuelven del tema de iconos del OS (`window-minimize/maximize/restore/close(-symbolic).svg`); en Windows salen de la fuente del OS **Segoe MDL2 Assets** (E921/E922/E923/E8BB), como en Electron/DWM. Los SVG inline son solo fallback final.

Por el registro (defaults del manifiesto + tus props encima):

```cpp
Element el = ui.components().create("titlebar", ui, Props{});
```

## Props del manifiesto

Tabla generada desde `components/titlebar/data/component.json`: tipo y default exactos del manifiesto. Un color string vacío significa el token de tema que fije el componente para esa prop.

| Prop | Tipo | Default |
| --- | --- | --- |
| `title` | string | `"BamboUI"` |
| `height` | number | `36` |
| `show_minimize` | boolean | `true` |
| `show_maximize` | boolean | `true` |
| `show_close` | boolean | `true` |

## Animaciones enlazadas

- Rol `enter` → clip `titlebar/enter/bar_slide` (cableado automático por el registro).
- Rol `btn_hover` → clip `titlebar/feedback/btn_hover` (consumido por el componente/host con `ui.components().animation()`).

Son datos del manifiesto: cambiarlas recarga en caliente con la ventana abierta. Catálogo completo e inspiración en [Catálogo de animaciones](../guides/animations-catalog.md) y [guía de animaciones](../guides/animations.md).

## Relacionado

- [Índice de componentes](README.md)
- [Crear un componente](creating-a-component.md)
- [Referencia de manifiestos](../reference/manifests.md)
