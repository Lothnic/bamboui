---
title: "C++ API"
group: reference
order: 10
summary: "Map of the public headers in include/bamboo/: what each one includes, who consumes it, and why the umbrella header stays generic."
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

> 🌐 [Leer en español](../../es/reference/cpp-api.md)

# C++ API (reference)

The public surface lives in `include/bamboo/`. This page is the honest map
of that directory: if a header is not here, it is either internal
(`src/`) or does not exist.

## The umbrella

```cpp
#include <bamboo/bamboo.hpp>
using namespace bamboo;

Element view(Ui& ui) {
    return div().flex_col().gap_3().p_6()
        .child(ui.components().create("text", ui, Props{}.set("value", "Hola")));
}
```

`bamboo.hpp` includes the generic core (component, app, events, frame,
log, shortcuts, color, element, layout, signal, style, scroll, theme, units) and
**no concrete component**. Include a component's header only when you need its typed API or its logic, as the example does with
`<bamboo/components/slider/SliderApi.hpp>`.

## Core — `include/bamboo/core/`

| Header | Contents |
| --- | --- |
| `app.hpp` | `WindowOptions` (including `WindowOptions::app` of type `desktop::AppIdentity`), the `Ui` interface (theme, registry, scale, size, `pointer_position`/`held_modifiers`, repaint/bindings (`refresh_bindings`), editable and surface focus (`request_focus`/`surface_focused`/`focus_edit`), global keyboard hooks (`add_global_key_handler`/`remove_global_key_handler`, `focused_surface_key`, `text_input_focused`, `caret_visible`), `ime()` (host IME service), full clipboard (`can_*`/`get_clipboard_text`/`set_clipboard_text`), file dialog (`pick_file`), timers, window overlay, window controls, identity/icon (`set_window_icon`, `window_icon`, `app_identity`, `desktop_backend_name`), state, splits, scroll (`scroll_offset`/`scroll_offset_x`/`set_scroll_offset`/`set_scroll_offset_x`), and anim) and `App::run` (two overloads) plus `App::install_desktop_integration`/`remove_desktop_integration`. `request_paint`/`set_paint_update`/`find` are advanced/legacy escape hatches; bindings (`Element::bind_*` + `Signal`/`State`) are the recommended path. |
| `window_limits.hpp` | `WindowSizeLimits` (`min_width`/`min_height`/`max_width`/`max_height`; `0` = no limit), `WindowSizeLimits::defaults()`/`unlimited()`/`fixed()`, `normalized()`, `WindowSize`, `clamp_window_dimension` and `clamp_window_size`. |
| `embedded.hpp` | `Embedded`: attach/overlay/offscreen modes, tick/render, and host input forwarding. |
| `embedded_c.h` | (at the bamboo root) C ABI: opaque handles and helpers to build views without C++. |
| `frame.hpp` | `Frame`, `Node`, and `UpdateMode`: the per-frame arena, rects (with `kLayoutOverflowEpsilon`/`rect_overflows_parent` for diagnostics), text selection, link regions, per-node callbacks, `NodeImeState`/`ime_state` (optional preedit and IME hooks outside the inline footprint), `hover_style` (optional box, valid only while `has_hover_style` is set), the `layout_dirty` flag, pending bindings (`BindingSpec`: style/text/bounds + Signal/State sources), and the diagnostic update mode (`global`/`structural`/`layout-incremental`/`paint(bindings)`/`manual`, `update_mode_name`). `Frame::pointer()` gives the pointer position the host saw, for paint effects that use it (glass cursor light). You consume it via `Element`, rarely directly. |
| `events.hpp` | `PointerEvent` / `KeyEvent` for hosts that drive their own input. |
| `keyboard.hpp` | `KeyMod`, `KeyAction`, `GlobalKeyEvent`, `KeyResult`, `GlobalKeyHandler`: the global keyboard hook contract registered in `Ui`. |
| `state.hpp` | `State`: the host store (float/int/bool/string per key, with per-key change hooks and read tracking during `build()` for retained bindings). |
| `dragdrop.hpp` | `DropEvent`, `DragSession`, and the dragdrop:: read-only queries for the current gesture. |
| `shortcuts.hpp` | `Shortcut` (SelectAll/Copy/Cut/Paste) and the global policy in `shortcuts::`. |
| `hot.hpp` / `hot_module.hpp` | Reloadable module configuration and contract (symbols, ABI, phased reload state). |
| `inspector.hpp` | `inspect_tree`, `inspect_path_at`, and `inspect_update_mode` (frame update mode; `InspectOptions::show_update_mode` prepends it to the dump): textual frame readout without a window. |
| `bench.hpp` | `bench::Snapshot`/`Counters`: first-frame JSON for benchmarks. |
| `log.hpp` | Levels and `BAMBOO_TRACE/INFO/WARN/ERROR` macros, plus the single sink for the devtools mirror. |

## UI — `include/bamboo/ui/`

| Header | Contents |
| --- | --- |
| `element.hpp` | Fluent `Element` and the `div/row/col/text/spacer` primitives. The mutator reference is in [Element](element-api.md). |
| `layout.hpp` | Engine API: `layout::compute`, `resolve_inheritance`, `run_layout_hooks`, `relayout_subtree`, `relayout_dirty`, `relayout_animated_node`, `set_scroll_offset`, `step_scroll`. See [Layout](../guides/layout.md). |
| `transform.hpp` | `Mat4`, `Point3`, `transform_list_matrix`, `project_point`, and `style_transform_matrix` for 2D/3D transforms with CSS projection. |
| `filter.hpp` | `FilterList`, `parse_filter_list`, `interpolate_filter_list`, and `apply_filter_color`. |
| `clip_path.hpp` | `ClipPath`, `ResolvedClipPath`, `parse_clip_path`, `interpolate_clip_path`, and `clip_path_contains`. |
| `cursor.hpp` | `Cursor` (pointer shapes, `Auto` and `Hidden`) and `CursorSet` (set of shapes to forbid). Used with `Element::cursor` and `Element::disable_cursor(s)`. |
| `style.hpp` | `Style` (the per-node POD block) and the layout/paint enums: FlexDirection, Align, Justify, Display, GridTemplate and tracks, TextWrap, Gradient, Effect. |
| `theme.hpp` | `Theme` with the dark/light presets and global current()/set() access. |
| `color.hpp` | `Color`, rgb/rgba/oklch/with_alpha/mix, and colors::transparent/white/black. |
| `signal.hpp` | `SignalBase`, `Signal<T>`, and `SignalHook` (legacy global hook + source hook for the retained host). |
| `units.hpp` | `Length` (px/pct/auto/fit; `fit_length()`), `Edges`, `Radius4`, and kAuto. |
| `shadow.hpp` | `ShadowLayer/Stack`, elevation constants, and shadow geometry shared with the renderer. |
| `scroll.hpp` | `ScrollOptions` and the bar/axis/reveal enums, plus the global reveal default. |
| `text_run.hpp` | `TextRun`: a styled text span (weight, italic, code, link, chip) and a rectangular `background` for cells/highlights. |

## Component system — `include/bamboo/component/`

| Header | Contents |
| --- | --- |
| `props.hpp` | `Props`: the string/number/boolean bag distributed by the registry (fluent setters and fallback readers). |
| `manifest.hpp` | `Manifest/PropSpec` and `parse_manifest`. |
| `registry.hpp` | `ComponentRegistry`: install/update_manifest/register_builder/create/animation/defaults, and load_components (the generated table). Lazy registry: `install` stores manifest + C entry without parsing; the manifest is parsed on first use and the entry is only called on the first `create` for that id; `preload_parsed()` warms manifests after loading the app. |
| `entry.hpp` | The `BAMBOO_COMPONENT_ENTRY` macro that exports each component's C symbol. |

## Animations — `include/bamboo/anim/`

| Header | Contents |
| --- | --- |
| `AnimClip.hpp` | `Clip`, `Channel`, `parse_clip` (schema 1 and 2), and `Clip::css`/`is_css`. |
| `anim.hpp` | `Ui::anim()`: `Anim`, `AnimStep` (includes `play_css`, `css_local_ms`, `css_apply`, `css_spec`, fake clock, `active()`, `mix()`). |
| `Motion.hpp`, `Lift.hpp` | Paint-only helpers (`motion_hover/press/click/loop/enter/manual`) and `lift()`. |
| `Timing.hpp` | `TimingFunction`: CSS keywords, `cubic-bezier`, `steps`, `linear()`, legacy easings, and springs. |
| `CssProperties.hpp` | `CssProperty` registry, `CssValue`, transforms, CSS value parser, and interpolation/composition; bridge to `Style`. |
| `CssAnimation.hpp` | `Keyframe`, `AnimationSpec`, `CssAnimationData`, and `animation` shorthand parser. |
| `CssEffect.hpp` | CSS phase (`compute_css_phase`), keyframe sampling, and `apply_css_layers` for multiple animations per node. |
| `CssTransitions.hpp` | `TransitionList`, shorthand/longhand parsing, and `blend_transition_style`. |
| `CssLayout.hpp` | Layout/paint classification, `capture_css_layout_base`, `sample_css_layout_layers`, and `CssLengthContext` for `auto`. |
| `CssTimeline.hpp` | `TimelineSpec`, `scroll()/view()/animation-range` parsing, and `resolve_css_timeline_progress`. |
| `CssEvents.hpp` | `CssEventType`, `CssEvent`, `CssEventTracker`, and lifecycle callbacks. |
| `CssTransitionRuntime.hpp` | `CssTransitionRuntime` (general transitions keyed by stable key) and transition events. |
| `Flip.hpp` | `FlipTracker` and `FlipRun` for paint-only FLIP transitions. |
| `CssParser.hpp` | Real CSS → JSON schema 2 converter (`css_to_clip_json`). |

## Components — `include/bamboo/components/<id>/`

Each public folder mirrors a manifest. Usual pattern for a component:
`<X>Types.hpp` (its typed props), `<X>Api.hpp` (its typed build),
plus `<X>Syntax/Logic` when it exposes those helpers. Namespaces
do not always match the id — three cases to tattoo:

| Id | C++ namespace | Why |
| --- | --- | --- |
| switch | `bamboo::toggle` | switch is a C++ keyword |
| input | `bamboo::field` | Historical name for the text field |
| contextmenu | `bamboo::menu` | The panel and its rows live in menu:: |
| markdown | `bamboo::markdown` | `MarkdownApi.hpp` (view/outline/parse/Stream, extensions registry, edit transactions/reparse, export/search/security, anchors), `MarkdownTypes.hpp` (ViewProps, Parts, Labels, events, ImagePolicy, MarkdownExtension), and `MarkdownDocument.hpp` (model, options/limits). See [its page](../components/markdown.md). |

`code_editor` is the special case: besides Types and CodeSyntax it ships
`CodeEditorApi.hpp` (typed build `code_editor::build(ui, props)`, buffer,
zoom, symbols) and `SyntaxProvider.hpp` (the interface the host implements);
see its page. Text has no typed build: it is created by registry or with
the `text()` primitive, and `bamboo::txt::api` covers measurement (including the
family+weight overload) and font loading (`set_default_font`,
`load_font_file`, `scan_system_fonts`, `set_default_family`,
`load_google_fonts`).

`TextRun` includes `font_family` and `background/background_radius` since markdown arrived: any run
can request the monospace family (inline code, kbd) without changing the node's
font. It also includes `background` + `background_radius`: a
rectangular per-run background (radius 0 = square) used by terminal cells and
any rectangular highlight; the existing `chip` remains the rounded background
for mentions. The complete index, id by id, is in
[Component index](../components/README.md).

## IME — `include/bamboo/ime/`

| Header | Contents |
| --- | --- |
| `ImeTypes.hpp` | `ImeEvent`/`ImeEventType`, `ImePreedit`, `ImeSurroundingText`, `ImeRect`, `ImeKeyEvent`/`ImeKeyResult`, `ImeCandidateList`, `ImeCapabilities`, `ImeBackendState`, `ImeHostContext`. |
| `ImeConfig.hpp` | `ImeConfig` (`enabled`, `backend`, `auto_order`, `ibus`, `preedit`, `max_surrounding_chars`), `defaults::k*`, JSON parsing/validation, `from_file`, `apply_env`, `load_from_env`. |
| `ImeBackend.hpp` | `ImeBackend` contract and `ImeBackendRegistry` (`register_backend`, `create`, `resolve`, `available`, `names`). |
| `ImeService.hpp` | `ImeService`, `ImeClientCallbacks`: focus between clients, composition state machine, `process_key_event`, `poll`, `dispatch_event`, app callbacks (`set_on_event/commit/preedit/candidates`), state (`composing`, `preedit`, `preedit_for`, `candidates`). |
| `ImeText.hpp` | UTF-8 byte/character, `ImeEditableState`, `ime_editable_commit/delete_surrounding/undo/redo/surrounding`, `ImeEditHistory` (coalescing), application to the node (`ime_editable_apply_node`, `ime_apply_node_preedit`). |
| `ImeKeyMap.hpp` | `keyval_from_key`, `ibus_state_from_mods`, `keyval_is_printable`, `keyval_from_x11_display`. |
| `FakeImeBackend.hpp` | Deterministic test backend with preedit/commit/candidate injection and counters. |
| `IbusImeBackend.hpp` | Real IBus backend (optional GIO/D-Bus); `bus_address()`, `context_path()`. |
| `XimImeBackend.hpp` | Prepared XIM backend with `filter_x11_event`/`lookup_utf8`. |

`Ui::ime()` returns `bamboo::ime::ImeService*` (the `App::run` host creates it,
configures it from the environment, and starts it; headless `TestUi` instances
return `nullptr` unless they wire it). See [IME input](../guides/input-ime.md).

## App identity and desktop — `include/bamboo/platform/desktop/`

| Header | Contents |
| --- | --- |
| `AppIdentity.hpp` | `IconBitmap`, `AppIcon`, `DesktopAction`, `DesktopOptions`, `AppIdentity`, `WindowIdentityHints`, `defaults`, `valid_app_id`, `valid_icon_name`, `derive_wm_class`, `resolved_wm_class`, `resolved_icon_name`, `desktop_file_name`, `metainfo_file_name`, `window_identity_hints`, `embedded_app_identity`, `set_embedded_app_identity`. |
| `AppManifest.hpp` | `AppManifest`, `parse_app_manifest`, `load_app_manifest`, `load_manifest_icon` (strict parsing and master PNG loading). |
| `DesktopEntry.hpp` | `desktop_escape_string`, `desktop_exec_argument`, `desktop_exec_line`, `render_desktop_entry`, `render_metainfo_xml`, `render_win32_rc`, `render_info_plist`, `render_flatpak_manifest`, `render_snapcraft_yaml`, `version_tuple`. |
| `IconImage.hpp` | `decode_png_bitmap`, `load_png_bitmap_file`, `encode_png_bitmap`, `resize_icon_bitmap`, `build_ico`, `build_icns`, `icns_type_for_size`. |
| `IconTheme.hpp` | `XdgPaths`, `xdg_paths_from_env`, `xdg_data_home_from_env`, `xdg_data_dirs_from_env`, `PackagingEnvironment`, `detect_packaging_environment`, `DesktopInstallOptions`, `DesktopInstallResult`, `install_desktop_integration`, `remove_desktop_integration`, `hicolor_icon_relpaths`, `desktop_entry_is_managed`. |
| `Backend.hpp` | `WindowHandle`, `BackendResult`, `DesktopBackend`, `select_desktop_backend`, `apply_window_identity`, `apply_window_icon`, `set_test_desktop_backend`. |

`WindowOptions::app` is applied before and after creating the window; the full
guide (manifest, platform matrix, tooling, and pilots) is in
[App identity and window icon](../guides/app-icon-identity.md).

## Animation — `include/bamboo/anim/`

| Header | Contents |
| --- | --- |
| `anim.hpp` | `Anim` (step/play/hold/motion/mix/snap, poll_assets, active) and `AnimStep`: what a component consumes during build. |
| `AnimClip.hpp` | `anim::Clip/Channel` and parse_clip: the runtime form of a JSON clip. |
| `Lift.hpp` | `lift(ui, element, options)`, LiftTrigger, and LiftHandle. |
| `anim.hpp` | Also: `play_css` with `paint_only`, `set_event_callback`, and fake clock `set_clock`. |

## Devtools and JSON

| Header | Contents |
| --- | --- |
| `devtools/devtools.hpp` | open/close/toggle/attached/port, picker and selection, layout/overflow overlay (`layout_overlay`/`set_layout_overlay`), publish. |
| `json/json.hpp` | The minimal JSON reader shared by manifests and clips (no dependencies). |

`src/json/json.hpp` is the same piece on the implementation side:
the porter shares it as its only common file with the core.

## Internal modules of the retained engine

They are not part of the public surface, but they are the implementation of the default path: `src/core/retained.{hpp,cpp}` (change classification, retained scene, incremental layout, and keyed reconciliation), `src/core/bindings.{hpp,cpp}`
(`BindingEngine` and binding damage), and `src/render/paint_bounds.hpp` (visual bounds shared by damage and hit-test). See
[Retained updates and bindings](../guides/retained-updates.md).


## Public GPU, Canvas 2D, Scene 3D, and effects — `include/bamboo/gpu/`, `canvas/`, `scene3d/`, `effects/`

| Header | Contents |
| --- | --- |
| `gpu/GpuTypes.hpp`, `gpu/Descriptors.hpp` | Enums and descriptors (`TextureFormat`, `BufferUsage`, `TextureUsage`, `BlendMode`, `Topology`, `VertexFormat`, `DepthState`, `GpuLimits`, `BufferDesc`, `TextureDesc`, `SamplerDesc`, `ShaderDesc`, `BindGroupLayoutEntry/Desc`, `BindGroupEntry`, `PipelineDesc`, `ClearColor`, `RenderPassDesc`) and `parse_gpu_limits`/`load_gpu_limits_file`. |
| `gpu/Device.hpp` | `Device::create_headless*`, resources (`create_buffer/texture/sampler/view`, `compile_shader`, `create_bind_group_layout/bind_group`, `create_pipeline_cache`, `create_offscreen_target/resize`), `write_buffer/texture`, `read_pixels`, `create_command_encoder/submit`, and forward-declared `import_shared_texture` (include `SharedTexture.hpp`). |
| `gpu/SharedTexture.hpp` | Shared texture import: `SharedTextureKind`, `SharedFenceKind`, `SharedTextureDmaBufPlane`, `SharedFenceDesc`, `SharedTextureDesc`, `validate_shared_texture_desc`, `shared_texture_supported`, `shared_fence_supported`, `to_string`, `SharedTexture` (`valid/kind/width/height/format/premultiplied/texture/view/begin_access/end_access/in_access/error`). |
| `gpu/Resources.hpp` | Ref-counted wrappers `Buffer`, `Texture`, `TextureView`, `Sampler`, `ShaderModule` (valid/diagnostics/source_hash), `BindGroupLayout`, `BindGroup`, `Pipeline`. |
| `gpu/PipelineCache.hpp` | `PipelineCache::get_or_create`, `stats()`, `pipeline_key_hash()`. |
| `gpu/OffscreenTarget.hpp`, `gpu/CommandEncoder.hpp` | Reusable color+depth targets, `CommandEncoder::begin_render_pass`, `RenderPass` (`set_pipeline/bind_group/vertex_buffer/index_buffer/viewport/scissor/draw/draw_indexed/end`), `copy_texture`. |
| `gpu/InstancedShapes.hpp` | `AaColor`, `AaPoint`, `AaShapeOptions`, `AaShapeKind`, `AaGradient`, `AaGpuInstance` (public 240-byte layout shared with `shaders/instanced_shapes.wgsl`), `AaInstanceList` (CPU batch), `InstancedShapes` (GPU batch with `add_round_rect/add_ellipse/add_capsule/add_arc/add_polygon/add_triangle`, `set_last_clip`, `set_resolution`, `upload`, `draw`, `stats`), and constants `kAaMaxPolygonPoints`/`kAaMaxInstances`. Analytic SDF + `fwidth` coverage. |
| `canvas/Canvas2D.hpp` | `Canvas2D` (imperative API: state/transforms/clip/paths/primitives/gradients/text/images), `Paint`, `Gradient`, `Primitive`, `CanvasPaint` enums, `request_redraw/set_paint_hz/set_animation_callback`, and `CustomPaintSource`. |
| `canvas/CanvasPreset.hpp` | `CanvasPreset`, `CanvasPresetLibrary` (`library()`, `find()`, `presets()`, `poll_assets()`), `apply_preset()`. |
| `scene3d/Math3D.hpp` | `Vec2/Vec3/Vec4`, column-major `Mat4` (identity/translation/scale/rotations/perspective/orthographic/look_at/normal_matrix), `project_point`. |
| `scene3d/Mesh.hpp` | `Vertex`, `MeshData`, `mesh::quad/cube/plane/sphere/grid`, `mesh::from_obj`, `mesh::primitive`. |
| `scene3d/Scene3D.hpp` | `Camera`, `Light`, `Material` (Unlit/Lit/Custom + `fragment_wgsl`), `SceneObject` (`instances`), `Scene3D`. |
| `scene3d/SceneRenderer.hpp` | Low-level renderer on `bamboo::gpu`: `render(device, offscreen_target, scene, time, error)` with depth/pipeline cache/instancing. |
| `scene3d/SceneLibrary.hpp` | `load_scene_json`, `SceneLibrary` (`library()`, `find()`, `scenes()`, `poll_assets()`). |
| `effects/PostEffectLibrary.hpp` | `PostEffectManifest`, `parse_post_effect_manifest`, `PostEffectLibrary` (`library()`, `effects()`, `find()`, `poll_assets()`). |
| `effects/PostEffectChain.hpp` | `PostEffectChain` (`add/clear/set_number/set_color/plan/pass_count`), `make_post_effect()`; integration via `components/effects/EffectsApi.hpp::post_process()`. |
| `components/aurora/*` | `AuroraProps`, `aurora::build()` (React Bits Aurora). |
| `components/tilted_card/*` | `TiltedCardProps`, `TiltedCardState`, `build_with_state()`, `build()` (React Bits TiltedCard). |
| `components/shiny_text/*` | `ShinyTextProps`, `shinytext::build(props, Ui*)` (React Bits ShinyText). |
| `components/count_up/*` | `CountUpProps`, `CountUpState`, `format_count`, `sample_count`, `resolve_easing`, `build()` (React Bits CountUp). |
| `components/spotlight_card/*` | `SpotlightCardProps`, `SpotlightCardState`, `build_with_state()`, `build()` (React Bits SpotlightCard). |
| `components/shader_surface/*` | `ShaderSurfaceTypes.hpp` (manifest, `SurfaceEvent`, `PointerConfig`, `TimeConfig`, `ShaderSurfaceControls`), `ShaderSurfaceLibrary.hpp`, `ShaderSurfaceApi.hpp` (`ShaderSurfaceProps/State` with `click/pointer_move/pointer_down/pointer_up/drag/push_event`, `set_time_override/offset/speed`, `set_paused`, `restart_intro`, `reset_state`, `make_state`, `build`, `attach`, `parse_params_json`). |
| `components/canvas/CanvasApi.hpp` | `CanvasProps`, `canvas::build()`, `canvas::attach()`. |
| `components/scene3d/Scene3DApi.hpp` | `Scene3DProps`, `Scene3DState`, `make_state`, `scene3d::build()`, `scene3d::attach()`. |
| `native/native_surface_c.h` | Pure C ABI v1: `bamboo_native_plugin_query`, `bamboo_native_plugin_metadata`, `bamboo_native_plugin_api`, `bamboo_native_host_api`, `bamboo_native_gpu_api`, modes PIXELS/SHARED_TEXTURE/PRIMITIVES/GPU_COMMANDS, `bamboo_native_frame_request/frame`, shared texture/fence descriptors, primitive structs, input events, result enum and error buffer constants. |
| `native/NativeModule.hpp` | `bamboo::native::NativeSurfaceMode`, `ModuleMetadata`, `NativeModule::load/unload/valid/path/metadata/error/plugin_api`. |
| `native/NativeSurface.hpp` | `NativeSurfaceOptions`, `NativePixelFrameView`, `NativeSurface` (`create`, `prepare`, `frame_complete`, `content_signature`, `resize/set_scale/set_focus/set_visible/set_paused/set_paint_hz/set_repaint_callback/request_invalidate/fallback_to_pixels`, renderer accessors `pixel_frame/has_shared_texture/shared_texture/primitives_canvas/render_gpu`, input methods `pointer_move/pointer_button/pointer_down/pointer_up/wheel/key/char_input/ime_commit/ime_preedit`). |
| `components/native_surface/NativeSurfaceApi.hpp` | `NativeSurfaceProps`, `native_surface::build()`, `native_surface::attach()`. |
| `ui/custom_paint.hpp` | `CustomPaintKind` (`ShaderSurface`, `Canvas2D`, `Scene3D`, `NativeSurface`), `CustomPaintSource` (`kind`, `content_signature(now)`, `paint_hz`, `animated`, `uses_pointer`, `prepare(now)`, `frame_complete(now)`, `failed/error`). |

The namespaces of the ported components are `bamboo::aurora`, `bamboo::tiltedcard`, `bamboo::shinytext`, `bamboo::countup`, `bamboo::spotlightcard`, `bamboo::dotgrid`, `bamboo::particles`, and `bamboo::waves`; `canvas` is `bamboo::canvas` and `scene3d` is `bamboo::scene3d`.

## Next steps

- [Element reference](element-api.md) — every fluent mutator.
- [Component index](../components/README.md) — one header per component.
