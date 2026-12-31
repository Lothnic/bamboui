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

#pragma once

// Interactive move/resize for Wayland windows. GLFW 3.4 has no public call for
// xdg_toplevel.move/resize and does not expose the toplevel, the seat or the
// input serial they need, so glfw_wayland_shell.c is compiled into the vendored
// GLFW target. BAMBOO_GLFW_WAYLAND_SHELL is defined only when that happens.

typedef struct GLFWwindow GLFWwindow;
typedef struct GLFWmonitor GLFWmonitor;

#ifdef __cplusplus
extern "C" {
#endif

// Hand the current left-button gesture to the compositor. `edges` is a mask of
// 1=top 2=bottom 4=left 8=right (the xdg_toplevel.resize_edge values). Both
// return 0 when this is not a mapped Wayland window or the button is up. On
// success the compositor owns the pointer and never reports the release, so
// GLFW's cached left-button state is cleared here.
int bamboo_glfw_wayland_start_move(GLFWwindow* window);
int bamboo_glfw_wayland_start_resize(GLFWwindow* window, int edges);

// Monitor the window is shown on, or NULL when unknown. Wayland clients cannot
// read their position, so it cannot be derived from the window rectangle.
GLFWmonitor* bamboo_glfw_wayland_monitor(GLFWwindow* window);

#ifdef __cplusplus
}
#endif
