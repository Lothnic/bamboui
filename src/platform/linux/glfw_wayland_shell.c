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

// Built as part of the vendored GLFW 3.4 target: it reads GLFW's private window
// state, so it must be compiled with the same sources and definitions.

#include "internal.h"

#include "xdg-shell-client-protocol.h"

#include "glfw_wayland_shell.h"

static struct xdg_toplevel* toplevel_of(_GLFWwindow* window)
{
    if (!window || _glfw.platform.platformID != GLFW_PLATFORM_WAYLAND)
        return NULL;
    if (window->wl.libdecor.frame)
        return libdecor_frame_get_xdg_toplevel(window->wl.libdecor.frame);
    return window->wl.xdg.toplevel;
}

static int can_start_gesture(const _GLFWwindow* window)
{
    return _glfw.wl.seat &&
           window->mouseButtons[GLFW_MOUSE_BUTTON_LEFT] == GLFW_PRESS;
}

static void finish_gesture(_GLFWwindow* window)
{
    window->mouseButtons[GLFW_MOUSE_BUTTON_LEFT] = GLFW_RELEASE;
    wl_display_flush(_glfw.wl.display);
}

int bamboo_glfw_wayland_start_move(GLFWwindow* handle)
{
    _GLFWwindow* window = (_GLFWwindow*) handle;
    struct xdg_toplevel* toplevel = toplevel_of(window);
    if (!toplevel || !can_start_gesture(window))
        return 0;

    xdg_toplevel_move(toplevel, _glfw.wl.seat, _glfw.wl.serial);
    finish_gesture(window);
    return 1;
}

int bamboo_glfw_wayland_start_resize(GLFWwindow* handle, int edges)
{
    _GLFWwindow* window = (_GLFWwindow*) handle;
    struct xdg_toplevel* toplevel = toplevel_of(window);
    if (!toplevel || edges <= 0 || !can_start_gesture(window))
        return 0;

    xdg_toplevel_resize(toplevel, _glfw.wl.seat, _glfw.wl.serial, (uint32_t) edges);
    finish_gesture(window);
    return 1;
}

GLFWmonitor* bamboo_glfw_wayland_monitor(GLFWwindow* handle)
{
    _GLFWwindow* window = (_GLFWwindow*) handle;
    if (!window || _glfw.platform.platformID != GLFW_PLATFORM_WAYLAND ||
        window->wl.outputScaleCount == 0)
        return NULL;

    // The last output entered is where the window was most recently moved to.
    struct wl_output* output =
        window->wl.outputScales[window->wl.outputScaleCount - 1].output;
    for (int i = 0; i < _glfw.monitorCount; i++)
    {
        if (_glfw.monitors[i]->wl.output == output)
            return (GLFWmonitor*) _glfw.monitors[i];
    }
    return NULL;
}
