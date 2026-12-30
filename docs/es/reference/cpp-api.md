---
title: "API C++"
group: reference
order: 10
summary: "Mapa de las cabeceras públicas de include/bamboo/: qué incluye cada una, quién la consume y por qué el umbrella header se queda genérico."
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

> 🌐 [Read in English](../../en/reference/cpp-api.md)

# API C++ (referencia)

La superficie pública vive en `include/bamboo/`. Esta página es el mapa
honesto de ese directorio: si una cabecera no está aquí, o es interna
(`src/`) o no existe.

## El umbrella

```cpp
#include <bamboo/bamboo.hpp>
using namespace bamboo;

Element view(Ui& ui) {
    return div().flex_col().gap_3().p_6()
        .child(ui.components().create("text", ui, Props{}.set("value", "Hola")));
}
```

`bamboo.hpp` incluye el core genérico (componente, app, eventos, frame,
log, atajos, color, elemento, layout, señal, estilo, scroll, tema, unidades) y **a
ningún componente concreto**. Incluye la cabecera de un componente solo cuando
necesitas su API tipada o su lógica, como hace el ejemplo con
`<bamboo/components/slider/SliderApi.hpp>`.

## Core — `include/bamboo/core/`

| Cabecera | Contenido |
| --- | --- |
| `app.hpp` | `WindowOptions` (incluye `WindowOptions::app` de tipo `desktop::AppIdentity`), la interfaz `Ui` (tema, registro, escala, tamaño, `pointer_position`/`held_modifiers`, repaint/bindings (`refresh_bindings`), foco de editables y de superficies (`request_focus`/`surface_focused`/`focus_edit`), hooks globales de teclado (`add_global_key_handler`/`remove_global_key_handler`, `focused_surface_key`, `text_input_focused`, `caret_visible`), `ime()` (servicio IME del host), portapapeles completo (`can_*`/`get_clipboard_text`/`set_clipboard_text`), diálogo de fichero (`pick_file`), temporizadores, overlay de ventana, controles de ventana, identidad/icono (`set_window_icon`, `window_icon`, `app_identity`, `desktop_backend_name`), estado, splits, scroll (`scroll_offset`/`scroll_offset_x`/`set_scroll_offset`/`set_scroll_offset_x`) y anim) y `App::run` (dos sobrecargas) más `App::install_desktop_integration`/`remove_desktop_integration`. `request_paint`/`set_paint_update`/`find` son escape hatch avanzado/legacy; los bindings (`Element::bind_*` + `Signal`/`State`) son el camino recomendado. |
| `window_limits.hpp` | `WindowSizeLimits` (`min_width`/`min_height`/`max_width`/`max_height`; `0` = sin límite), `WindowSizeLimits::defaults()`/`unlimited()`/`fixed()`, `normalized()`, `WindowSize`, `clamp_window_dimension` y `clamp_window_size`. |
| `embedded.hpp` | `Embedded`: modos attach/overlay/offscreen, tick/render y reenvío de input del host. |
| `embedded_c.h` | (en la raíz de bamboo) ABI C: handles opacos y helpers de construcción de vistas sin C++. |
| `frame.hpp` | `Frame`, `Node` y `UpdateMode`: la arena por frame, rects (con `kLayoutOverflowEpsilon`/`rect_overflows_parent` para diagnóstico), selección de texto, regiones de enlace, callbacks por nodo, `NodeImeState`/`ime_state` (preedit y hooks IME opcionales fuera del footprint inline), `hover_style` (caja opcional, válida solo mientras `has_hover_style` esté activo), flag `layout_dirty`, bindings pendientes (`BindingSpec`: style/text/bounds + fuentes Signal/State) y el modo de update diagnóstico (`global`/`structural`/`layout-incremental`/`paint(bindings)`/`manual`, `update_mode_name`). `Frame::pointer()` da la posición del puntero que vio el host, para efectos de paint que la usan (luz de cursor del cristal). Lo consumes vía `Element`, rara vez directo. |
| `events.hpp` | `PointerEvent` / `KeyEvent` para hosts que conducen su propio input. |
| `keyboard.hpp` | `KeyMod`, `KeyAction`, `GlobalKeyEvent`, `KeyResult`, `GlobalKeyHandler`: el contrato del hook de teclado global que se registra en `Ui`. |
| `state.hpp` | `State`: el almacén del host (float/int/bool/string por clave, con hook de cambio por clave y tracking de lecturas durante `build()` para bindings retenidos). |
| `dragdrop.hpp` | `DropEvent`, `DragSession` y las consultas dragdrop:: de solo lectura del gesto en curso. |
| `shortcuts.hpp` | `Shortcut` (SelectAll/Copy/Cut/Paste) y la política global en `shortcuts::`. |
| `hot.hpp` / `hot_module.hpp` | Configuración y contrato del módulo recargable (símbolos, ABI, estado de recarga por fases). |
| `inspector.hpp` | `inspect_tree`, `inspect_path_at` e `inspect_update_mode` (modo de update del frame; `InspectOptions::show_update_mode` lo antepone al dump): lectura textual del frame sin ventana. |
| `bench.hpp` | `bench::Snapshot`/`Counters`: el JSON del primer frame para benchmarks. |
| `log.hpp` | Niveles y macros `BAMBOO_TRACE/INFO/WARN/ERROR`, más el sink único para el espejo de devtools. |

## UI — `include/bamboo/ui/`

| Cabecera | Contenido |
| --- | --- |
| `element.hpp` | `Element` fluido y las primitivas `div/row/col/text/spacer`. La referencia de mutadores está en [Element](element-api.md). |
| `layout.hpp` | API del motor: `layout::compute`, `resolve_inheritance`, `run_layout_hooks`, `relayout_subtree`, `relayout_dirty`, `relayout_animated_node`, `set_scroll_offset`, `step_scroll`. Ver [Layout](../guides/layout.md). |
| `transform.hpp` | `Mat4`, `Point3`, `transform_list_matrix`, `project_point` y `style_transform_matrix` para transform 2D/3D con proyección CSS. |
| `filter.hpp` | `FilterList`, `parse_filter_list`, `interpolate_filter_list` y `apply_filter_color`. |
| `clip_path.hpp` | `ClipPath`, `ResolvedClipPath`, `parse_clip_path`, `interpolate_clip_path` y `clip_path_contains`. |
| `cursor.hpp` | `Cursor` (formas del puntero, `Auto` y `Hidden`) y `CursorSet` (conjunto de formas para prohibir). Se usan con `Element::cursor` y `Element::disable_cursor(s)`. |
| `style.hpp` | `Style` (el bloque POD por nodo) y los enums de layout/pintura: FlexDirection, Align, Justify, Display, GridTemplate y tracks, TextWrap, Gradient, Effect. |
| `theme.hpp` | `Theme` con los presets dark/light y el acceso global current()/set(). |
| `color.hpp` | `Color`, rgb/rgba/oklch/with_alpha/mix y colors::transparent/white/black. |
| `signal.hpp` | `SignalBase`, `Signal<T>` y `SignalHook` (hook global legacy + hook con fuente para el host retenido). |
| `units.hpp` | `Length` (px/pct/auto/fit; `fit_length()`), `Edges`, `Radius4` y kAuto. |
| `shadow.hpp` | `ShadowLayer/Stack`, constantes de cota y geometría de sombra compartida con el renderer. |
| `scroll.hpp` | `ScrollOptions` y los enums de barra/eje/reveal, más el default global de reveal. |
| `text_run.hpp` | `TextRun`: un tramo de texto con estilo (peso, cursiva, código, enlace, chip) y `background` rectangular para celdas/resaltados. |

## Sistema de componentes — `include/bamboo/component/`

| Cabecera | Contenido |
| --- | --- |
| `props.hpp` | `Props`: la bolsa string/number/boolean que el registro distribuye (setters fluidos y lectores con fallback). |
| `manifest.hpp` | `Manifest/PropSpec` y `parse_manifest`. |
| `registry.hpp` | `ComponentRegistry`: install/update_manifest/register_builder/create/animation/defaults, y load_components (la tabla generada). Registro perezoso: `install` guarda manifiesto + entry C sin parsear; el manifiesto se parsea en su primer uso y el entry solo se llama en el primer `create` de ese id; `preload_parsed()` calienta los manifiestos tras cargar la app. |
| `entry.hpp` | El macro `BAMBOO_COMPONENT_ENTRY` que exporta el símbolo C de cada componente. |

## Animaciones — `include/bamboo/anim/`

| Cabecera | Contenido |
| --- | --- |
| `AnimClip.hpp` | `Clip`, `Channel`, `parse_clip` (schema 1 y 2) y `Clip::css`/`is_css`. |
| `anim.hpp` | `Ui::anim()`: `Anim`, `AnimStep` (incluye `play_css`, `css_local_ms`, `css_apply`, `css_spec`, reloj falso, `active()`, `mix()`). |
| `Motion.hpp`, `Lift.hpp` | Helpers paint-only (`motion_hover/press/click/loop/enter/manual`) y `lift()`. |
| `Timing.hpp` | `TimingFunction`: keywords CSS, `cubic-bezier`, `steps`, `linear()`, easings legacy y springs. |
| `CssProperties.hpp` | Registro `CssProperty`, `CssValue`, transforms, parser de valores CSS e interpolación/composición; puente a `Style`. |
| `CssAnimation.hpp` | `Keyframe`, `AnimationSpec`, `CssAnimationData` y parser de shorthand `animation`. |
| `CssEffect.hpp` | Fase CSS (`compute_css_phase`), muestreo de keyframes y `apply_css_layers` para múltiples animaciones por nodo. |
| `CssTransitions.hpp` | `TransitionList`, parseo shorthand/longhands y `blend_transition_style`. |
| `CssLayout.hpp` | Clasificación layout/paint, `capture_css_layout_base`, `sample_css_layout_layers` y `CssLengthContext` para `auto`. |
| `CssTimeline.hpp` | `TimelineSpec`, parseo `scroll()/view()/animation-range` y `resolve_css_timeline_progress`. |
| `CssEvents.hpp` | `CssEventType`, `CssEvent`, `CssEventTracker` y callbacks de ciclo de vida. |
| `CssTransitionRuntime.hpp` | `CssTransitionRuntime` (transiciones generales por clave estable) y eventos de transición. |
| `Flip.hpp` | `FlipTracker` y `FlipRun` para transiciones FLIP paint-only. |
| `CssParser.hpp` | Convertidor CSS real → JSON schema 2 (`css_to_clip_json`). |

## Componentes — `include/bamboo/components/<id>/`

Cada carpeta pública refleja un manifiesto. Patrón habitual de un componente:
`<X>Types.hpp` (sus props tipadas), `<X>Api.hpp` (su build tipado),
más `<X>Syntax/Logic` cuando expone esos ayudantes. Los namespaces
no siempre coinciden con el id — tres casos a tatuarse:

| Id | Namespace C++ | Por qué |
| --- | --- | --- |
| switch | `bamboo::toggle` | switch es palabra clave en C++ |
| input | `bamboo::field` | Nombre histórico del campo de texto |
| contextmenu | `bamboo::menu` | El panel y sus filas viven en menu:: |
| markdown | `bamboo::markdown` | `MarkdownApi.hpp` (view/outline/parse/Stream, registro de extensiones, transacciones/reparse de edición, exportación/búsqueda/seguridad, anclas), `MarkdownTypes.hpp` (ViewProps, Parts, Labels, eventos, ImagePolicy, MarkdownExtension) y `MarkdownDocument.hpp` (modelo, opciones/límites). Ver [su página](../components/markdown.md). |

`code_editor` es el caso especial: además de Types y CodeSyntax trae
`CodeEditorApi.hpp` (build tipado `code_editor::build(ui, props)`, buffer,
zoom, símbolos) y `SyntaxProvider.hpp` (la interfaz que el host implementa);
ver su página. El texto no tiene build tipado: se crea por registro o con
la primitiva `text()`, y `bamboo::txt::api` cubre medición (incluida la
sobrecarga por familia+peso) y carga de fuentes (`set_default_font`,
`load_font_file`, `scan_system_fonts`, `set_default_family`,
`load_google_fonts`).

`TextRun` incorpora `font_family` y `background/background_radius` desde la llegada de markdown: cualquier run
puede pedir la familia monoespaciada (código inline, kbd) sin cambiar la del
nodo. También incorpora `background` + `background_radius`: un fondo
rectangular por run (radio 0 = cuadrado) que usan las celdas de terminal y
cualquier resaltado rectangular; el `chip` existente sigue siendo el fondo
redondeado de menciones. El índice completo, id a id, está en
[Índice de componentes](../components/README.md).

## IME — `include/bamboo/ime/`

| Cabecera | Contenido |
| --- | --- |
| `ImeTypes.hpp` | `ImeEvent`/`ImeEventType`, `ImePreedit`, `ImeSurroundingText`, `ImeRect`, `ImeKeyEvent`/`ImeKeyResult`, `ImeCandidateList`, `ImeCapabilities`, `ImeBackendState`, `ImeHostContext`. |
| `ImeConfig.hpp` | `ImeConfig` (`enabled`, `backend`, `auto_order`, `ibus`, `preedit`, `max_surrounding_chars`), `defaults::k*`, parseo/validación JSON, `from_file`, `apply_env`, `load_from_env`. |
| `ImeBackend.hpp` | Contrato `ImeBackend` y `ImeBackendRegistry` (`register_backend`, `create`, `resolve`, `available`, `names`). |
| `ImeService.hpp` | `ImeService`, `ImeClientCallbacks`: foco entre clientes, máquina de estados de composición, `process_key_event`, `poll`, `dispatch_event`, callbacks de app (`set_on_event/commit/preedit/candidates`), estado (`composing`, `preedit`, `preedit_for`, `candidates`). |
| `ImeText.hpp` | UTF-8 byte/carácter, `ImeEditableState`, `ime_editable_commit/delete_surrounding/undo/redo/surrounding`, `ImeEditHistory` (coalescing), aplicación al nodo (`ime_editable_apply_node`, `ime_apply_node_preedit`). |
| `ImeKeyMap.hpp` | `keyval_from_key`, `ibus_state_from_mods`, `keyval_is_printable`, `keyval_from_x11_display`. |
| `FakeImeBackend.hpp` | Backend determinista de test con inyección de preedit/commit/candidatos y contadores. |
| `IbusImeBackend.hpp` | Backend IBus real (GIO/D-Bus opcional); `bus_address()`, `context_path()`. |
| `XimImeBackend.hpp` | Backend XIM preparado con `filter_x11_event`/`lookup_utf8`. |

`Ui::ime()` devuelve `bamboo::ime::ImeService*` (el host `App::run` lo crea,
configura desde entorno y arranca; los `TestUi` headless devuelven `nullptr`
salvo que lo conecten). Ver [Entrada IME](../guides/input-ime.md).

## Identidad de app y escritorio — `include/bamboo/platform/desktop/`

| Cabecera | Contenido |
| --- | --- |
| `AppIdentity.hpp` | `IconBitmap`, `AppIcon`, `DesktopAction`, `DesktopOptions`, `AppIdentity`, `WindowIdentityHints`, `defaults`, `valid_app_id`, `valid_icon_name`, `derive_wm_class`, `resolved_wm_class`, `resolved_icon_name`, `desktop_file_name`, `metainfo_file_name`, `window_identity_hints`, `embedded_app_identity`, `set_embedded_app_identity`. |
| `AppManifest.hpp` | `AppManifest`, `parse_app_manifest`, `load_app_manifest`, `load_manifest_icon` (parseo estricto y carga del PNG master). |
| `DesktopEntry.hpp` | `desktop_escape_string`, `desktop_exec_argument`, `desktop_exec_line`, `render_desktop_entry`, `render_metainfo_xml`, `render_win32_rc`, `render_info_plist`, `render_flatpak_manifest`, `render_snapcraft_yaml`, `version_tuple`. |
| `IconImage.hpp` | `decode_png_bitmap`, `load_png_bitmap_file`, `encode_png_bitmap`, `resize_icon_bitmap`, `build_ico`, `build_icns`, `icns_type_for_size`. |
| `IconTheme.hpp` | `XdgPaths`, `xdg_paths_from_env`, `xdg_data_home_from_env`, `xdg_data_dirs_from_env`, `PackagingEnvironment`, `detect_packaging_environment`, `DesktopInstallOptions`, `DesktopInstallResult`, `install_desktop_integration`, `remove_desktop_integration`, `hicolor_icon_relpaths`, `desktop_entry_is_managed`. |
| `Backend.hpp` | `WindowHandle`, `BackendResult`, `DesktopBackend`, `select_desktop_backend`, `apply_window_identity`, `apply_window_icon`, `set_test_desktop_backend`. |

`WindowOptions::app` se aplica antes y después de crear la ventana; la guía
completa (manifiesto, matriz de plataformas, tooling y pilotos) está en
[Identidad de app e icono de ventana](../guides/app-icon-identity.md).

## Animación — `include/bamboo/anim/`

| Cabecera | Contenido |
| --- | --- |
| `anim.hpp` | `Anim` (step/play/hold/motion/mix/snap, poll_assets, active) y `AnimStep`: lo que un componente consume durante el build. |
| `AnimClip.hpp` | `anim::Clip/Channel` y parse_clip: la forma en runtime de un clip JSON. |
| `Lift.hpp` | `lift(ui, element, opciones)`, LiftTrigger y LiftHandle. |
| `anim.hpp` | Además: `play_css` con `paint_only`, `set_event_callback` y reloj falso `set_clock`. |

## Devtools y JSON

| Cabecera | Contenido |
| --- | --- |
| `devtools/devtools.hpp` | open/close/toggle/attached/port, picker y selección, overlay de layout/overflow (`layout_overlay`/`set_layout_overlay`), publish. |
| `json/json.hpp` | El lector JSON mínimo compartido por manifiestos y clips (sin dependencias). |

`src/json/json.hpp` es la misma pieza en el lado de implementación:
el porter la comparte como único fichero común con el core.

## Módulos internos del motor retenido

No forman parte de la superficie pública, pero son la implementación del camino
por defecto: `src/core/retained.{hpp,cpp}` (clasificación de cambios, escena
retenida, layout incremental y reconciliación keyed), `src/core/bindings.{hpp,cpp}`
(`BindingEngine` y daño de bindings) y `src/render/paint_bounds.hpp` (límites
visuales compartidos para daño y hit-test). Ver
[Actualizaciones retenidas y bindings](../guides/retained-updates.md).


## GPU pública, Canvas 2D, Scene 3D y efectos — `include/bamboo/gpu/`, `canvas/`, `scene3d/`, `effects/`

| Cabecera | Contenido |
| --- | --- |
| `gpu/GpuTypes.hpp`, `gpu/Descriptors.hpp` | Enums y descriptores (`TextureFormat`, `BufferUsage`, `TextureUsage`, `BlendMode`, `Topology`, `VertexFormat`, `DepthState`, `GpuLimits`, `BufferDesc`, `TextureDesc`, `SamplerDesc`, `ShaderDesc`, `BindGroupLayoutEntry/Desc`, `BindGroupEntry`, `PipelineDesc`, `ClearColor`, `RenderPassDesc`) y `parse_gpu_limits`/`load_gpu_limits_file`. |
| `gpu/Device.hpp` | `Device::create_headless*`, recursos (`create_buffer/texture/sampler/view`, `compile_shader`, `create_bind_group_layout/bind_group`, `create_pipeline_cache`, `create_offscreen_target/resize`), `write_buffer/texture`, `read_pixels`, `create_command_encoder/submit` e `import_shared_texture` declarado por adelantado (incluir `SharedTexture.hpp`). |
| `gpu/SharedTexture.hpp` | Importación de texturas compartidas: `SharedTextureKind`, `SharedFenceKind`, `SharedTextureDmaBufPlane`, `SharedFenceDesc`, `SharedTextureDesc`, `validate_shared_texture_desc`, `shared_texture_supported`, `shared_fence_supported`, `to_string`, `SharedTexture` (`valid/kind/width/height/format/premultiplied/texture/view/begin_access/end_access/in_access/error`). |
| `gpu/Resources.hpp` | Wrappers ref-counted `Buffer`, `Texture`, `TextureView`, `Sampler`, `ShaderModule` (valid/diagnostics/source_hash), `BindGroupLayout`, `BindGroup`, `Pipeline`. |
| `gpu/PipelineCache.hpp` | `PipelineCache::get_or_create`, `stats()`, `pipeline_key_hash()`. |
| `gpu/OffscreenTarget.hpp`, `gpu/CommandEncoder.hpp` | Targets color+depth reutilizables, `CommandEncoder::begin_render_pass`, `RenderPass` (`set_pipeline/bind_group/vertex_buffer/index_buffer/viewport/scissor/draw/draw_indexed/end`), `copy_texture`. |
| `gpu/InstancedShapes.hpp` | `AaColor`, `AaPoint`, `AaShapeOptions`, `AaShapeKind`, `AaGradient`, `AaGpuInstance` (layout público de 240 bytes compartido con `shaders/instanced_shapes.wgsl`), `AaInstanceList` (batch CPU), `InstancedShapes` (batch GPU con `add_round_rect/add_ellipse/add_capsule/add_arc/add_polygon/add_triangle`, `set_last_clip`, `set_resolution`, `upload`, `draw`, `stats`) y constantes `kAaMaxPolygonPoints`/`kAaMaxInstances`. Cobertura analítica SDF + `fwidth`. |
| `canvas/Canvas2D.hpp` | `Canvas2D` (API imperativa: state/transforms/clip/paths/primitivas/gradientes/texto/imágenes), `Paint`, `Gradient`, `Primitive`, `CanvasPaint` enums, `request_redraw/set_paint_hz/set_animation_callback` y `CustomPaintSource`. |
| `canvas/CanvasPreset.hpp` | `CanvasPreset`, `CanvasPresetLibrary` (`library()`, `find()`, `presets()`, `poll_assets()`), `apply_preset()`. |
| `scene3d/Math3D.hpp` | `Vec2/Vec3/Vec4`, `Mat4` column-major (identity/translation/scale/rotations/perspective/orthographic/look_at/normal_matrix), `project_point`. |
| `scene3d/Mesh.hpp` | `Vertex`, `MeshData`, `mesh::quad/cube/plane/sphere/grid`, `mesh::from_obj`, `mesh::primitive`. |
| `scene3d/Scene3D.hpp` | `Camera`, `Light`, `Material` (Unlit/Lit/Custom + `fragment_wgsl`), `SceneObject` (`instances`), `Scene3D`. |
| `scene3d/SceneRenderer.hpp` | Renderer de bajo nivel sobre `bamboo::gpu`: `render(device, offscreen_target, scene, time, error)` con depth/pipeline cache/instancing. |
| `scene3d/SceneLibrary.hpp` | `load_scene_json`, `SceneLibrary` (`library()`, `find()`, `scenes()`, `poll_assets()`). |
| `effects/PostEffectLibrary.hpp` | `PostEffectManifest`, `parse_post_effect_manifest`, `PostEffectLibrary` (`library()`, `effects()`, `find()`, `poll_assets()`). |
| `effects/PostEffectChain.hpp` | `PostEffectChain` (`add/clear/set_number/set_color/plan/pass_count`), `make_post_effect()`; integración vía `components/effects/EffectsApi.hpp::post_process()`. |
| `components/aurora/*` | `AuroraProps`, `aurora::build()` (React Bits Aurora). |
| `components/tilted_card/*` | `TiltedCardProps`, `TiltedCardState`, `build_with_state()`, `build()` (React Bits TiltedCard). |
| `components/shiny_text/*` | `ShinyTextProps`, `shinytext::build(props, Ui*)` (React Bits ShinyText). |
| `components/count_up/*` | `CountUpProps`, `CountUpState`, `format_count`, `sample_count`, `resolve_easing`, `build()` (React Bits CountUp). |
| `components/spotlight_card/*` | `SpotlightCardProps`, `SpotlightCardState`, `build_with_state()`, `build()` (React Bits SpotlightCard). |
| `components/shader_surface/*` | `ShaderSurfaceTypes.hpp` (manifiesto, `SurfaceEvent`, `PointerConfig`, `TimeConfig`, `ShaderSurfaceControls`), `ShaderSurfaceLibrary.hpp`, `ShaderSurfaceApi.hpp` (`ShaderSurfaceProps/State` con `click/pointer_move/pointer_down/pointer_up/drag/push_event`, `set_time_override/offset/speed`, `set_paused`, `restart_intro`, `reset_state`, `make_state`, `build`, `attach`, `parse_params_json`). |
| `components/canvas/CanvasApi.hpp` | `CanvasProps`, `canvas::build()`, `canvas::attach()`. |
| `components/scene3d/Scene3DApi.hpp` | `Scene3DProps`, `Scene3DState`, `make_state`, `scene3d::build()`, `scene3d::attach()`. |
| `native/native_surface_c.h` | ABI C pura v1: `bamboo_native_plugin_query`, `bamboo_native_plugin_metadata`, `bamboo_native_plugin_api`, `bamboo_native_host_api`, `bamboo_native_gpu_api`, modos PIXELS/SHARED_TEXTURE/PRIMITIVES/GPU_COMMANDS, `bamboo_native_frame_request/frame`, descriptores de textura/fence compartidos, primitivas, eventos de entrada, enum de resultado y constantes de buffer de error. |
| `native/NativeModule.hpp` | `bamboo::native::NativeSurfaceMode`, `ModuleMetadata`, `NativeModule::load/unload/valid/path/metadata/error/plugin_api`. |
| `native/NativeSurface.hpp` | `NativeSurfaceOptions`, `NativePixelFrameView`, `NativeSurface` (`create`, `prepare`, `frame_complete`, `content_signature`, `resize/set_scale/set_focus/set_visible/set_paused/set_paint_hz/set_repaint_callback/request_invalidate/fallback_to_pixels`, accesos de renderer `pixel_frame/has_shared_texture/shared_texture/primitives_canvas/render_gpu`, métodos de entrada `pointer_move/pointer_button/pointer_down/pointer_up/wheel/key/char_input/ime_commit/ime_preedit`). |
| `components/native_surface/NativeSurfaceApi.hpp` | `NativeSurfaceProps`, `native_surface::build()`, `native_surface::attach()`. |
| `ui/custom_paint.hpp` | `CustomPaintKind` (`ShaderSurface`, `Canvas2D`, `Scene3D`, `NativeSurface`), `CustomPaintSource` (`kind`, `content_signature(now)`, `paint_hz`, `animated`, `uses_pointer`, `prepare(now)`, `frame_complete(now)`, `failed/error`). |

Los namespaces de los componentes portados son `bamboo::aurora`, `bamboo::tiltedcard`, `bamboo::shinytext`, `bamboo::countup`, `bamboo::spotlightcard`, `bamboo::dotgrid`, `bamboo::particles` y `bamboo::waves`; `canvas` es `bamboo::canvas` y `scene3d` `bamboo::scene3d`.

## Siguientes pasos

- [Referencia de Element](element-api.md) — cada mutador fluido.
- [Índice de componentes](../components/README.md) — cabecera por componente.
