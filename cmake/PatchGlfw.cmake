# Copyright 2026 BamboUI Contributors
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# SPDX-License-Identifier: Apache-2.0

# Run by FetchContent in the unpacked GLFW 3.4 tree (cmake -P).
#
# GLFW drops the position that comes with wl_pointer.enter, so until the pointer
# moves a press is reported at the previous position, (0, 0) at first. After a
# compositor move or resize the pointer always comes back through enter, and
# the next press would land in the wrong place.

set(_file "src/wl_window.c")
file(READ "${_file}" _source)

set(_before "        _glfwInputCursorEnter(window, GLFW_TRUE);
    }
    else
    {
        if (window->wl.fallback.decorations)
            window->wl.fallback.focus = surface;")
set(_after "        _glfwInputCursorEnter(window, GLFW_TRUE);
        pointerHandleMotion(userData, pointer, 0, sx, sy); // bamboo: enter position
    }
    else
    {
        if (window->wl.fallback.decorations)
            window->wl.fallback.focus = surface;")
set(_anchor "static void pointerHandleEnter(")
set(_declaration "static void pointerHandleMotion(void*, struct wl_pointer*, uint32_t,
                                wl_fixed_t, wl_fixed_t);

")

string(FIND "${_source}" "// bamboo: enter position" _patched)
if(NOT _patched EQUAL -1)
    return()
endif()
foreach(_text IN ITEMS _before _anchor)
    string(FIND "${_source}" "${${_text}}" _found)
    if(_found EQUAL -1)
        message(FATAL_ERROR "PatchGlfw: ${_file} does not match GLFW 3.4")
    endif()
endforeach()
string(REPLACE "${_before}" "${_after}" _source "${_source}")
string(REPLACE "${_anchor}" "${_declaration}${_anchor}" _source "${_source}")
file(WRITE "${_file}" "${_source}")
