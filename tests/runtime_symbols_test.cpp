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

// libbamboo.so must not replace C++ runtime functions of the host process. The
// dynamic linker searches it before libstdc++, so a runtime symbol exported by
// mistake breaks this executable and every other library loaded next to it.

#include <bamboo/ui/theme.hpp>

#include <cstddef>
#include <cstdio>
#include <new>

namespace {

int g_failures = 0;

void check(bool condition, const char* message) {
    if (condition) return;
    std::printf("FAIL: %s\n", message);
    std::fflush(stdout); // a broken runtime may crash before a normal exit
    ++g_failures;
}

struct Base {
    virtual ~Base() = default;
};
struct Derived : Base {
    int value = 7;
};
struct Other : Base {};

// Read through volatile so the optimizer cannot resolve the casts and the
// allocation size at compile time.
Derived* to_derived(Base* object) {
    Base* volatile opaque = object;
    return dynamic_cast<Derived*>(opaque);
}

bool invalid_array_size_throws() {
    volatile std::ptrdiff_t size = -1;
    try {
        int* volatile data = new int[size];
        delete[] data;
    } catch (const std::bad_alloc&) {
        return true;
    }
    return false;
}

} // namespace

int main() {
    // References the library, so that --as-needed keeps it loaded.
    (void)bamboo::Theme::current();

    Derived derived;
    Other other;
    check(to_derived(&derived) == &derived, "dynamic_cast finds the derived object");
    check(to_derived(&other) == nullptr, "dynamic_cast rejects an unrelated type");
    check(invalid_array_size_throws(), "new[] with an invalid size throws");

    if (g_failures == 0) std::printf("all runtime symbol tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
