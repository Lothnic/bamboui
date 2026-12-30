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

/* Out-of-line SSE intrinsic definitions for linking GCC-built objects
 * (the MinGW-built ICU static libs) into an MSVC-ABI binary. GCC emits
 * external calls to these names in some objects; MSVC headers only provide
 * inlines, so without this file the link fails. Weak symbols, so they never
 * override a strong definition at static link time. That does not hold for
 * ELF shared libraries, where the first one loaded wins: only the MSVC-ABI
 * cross build may compile this file (see CMakeLists.txt). Implemented with
 * GCC vector types, which pass in xmm registers identically under the
 * Windows x64 ABI. */
#include <stdint.h>
#include <string.h>
#include <math.h>

typedef char v16qi __attribute__((vector_size(16)));
typedef short v8hi __attribute__((vector_size(16)));
typedef int v4si __attribute__((vector_size(16)));
typedef long long v2di __attribute__((vector_size(16)));

#define WEAK __attribute__((weak))

WEAK v16qi _mm_set1_epi8(char a) { return (v16qi){a, a, a, a, a, a, a, a, a, a, a, a, a, a, a, a}; }
WEAK v8hi _mm_set1_epi16(short a) { return (v8hi){a, a, a, a, a, a, a, a}; }
WEAK v4si _mm_set1_epi32(int a) { return (v4si){a, a, a, a}; }
WEAK v8hi _mm_setr_epi16(short e0, short e1, short e2, short e3, short e4, short e5, short e6, short e7) {
    return (v8hi){e0, e1, e2, e3, e4, e5, e6, e7};
}
WEAK v2di _mm_setzero_si128(void) { return (v2di){0, 0}; }
WEAK v2di _mm_load_si128(const v2di* p) { return *p; }
WEAK void _mm_storel_epi64(v2di* p, v2di a) { memcpy(p, &a, 8); }
WEAK v8hi _mm_add_epi16(v8hi a, v8hi b) { return a + b; }
WEAK v4si _mm_add_epi32(v4si a, v4si b) { return a + b; }
WEAK v8hi _mm_sub_epi16(v8hi a, v8hi b) { return a - b; }
WEAK v4si _mm_sub_epi32(v4si a, v4si b) { return a - b; }
WEAK v4si _mm_madd_epi16(v8hi a, v8hi b) {
    v4si r;
    for (int i = 0; i < 4; ++i)
        r[i] = (int)a[2 * i] * (int)b[2 * i] + (int)a[2 * i + 1] * (int)b[2 * i + 1];
    return r;
}
WEAK v4si _mm_srai_epi32(v4si a, int count) {
    v4si r;
    const unsigned shift = (unsigned)count & 31u;
    for (int i = 0; i < 4; ++i) r[i] = a[i] >> shift;
    return r;
}
WEAK v4si _mm_shuffle_epi32(v4si a, int imm) {
    v4si r;
    for (int i = 0; i < 4; ++i) r[i] = a[(imm >> (2 * i)) & 3];
    return r;
}
WEAK v16qi _mm_unpacklo_epi8(v16qi a, v16qi b) {
    v16qi r;
    for (int i = 0; i < 8; ++i) { r[2 * i] = a[i]; r[2 * i + 1] = b[i]; }
    return r;
}
WEAK v16qi _mm_unpackhi_epi8(v16qi a, v16qi b) {
    v16qi r;
    for (int i = 0; i < 8; ++i) { r[2 * i] = a[i + 8]; r[2 * i + 1] = b[i + 8]; }
    return r;
}
WEAK v8hi _mm_unpacklo_epi16(v8hi a, v8hi b) {
    v8hi r;
    for (int i = 0; i < 4; ++i) { r[2 * i] = a[i]; r[2 * i + 1] = b[i]; }
    return r;
}
WEAK v8hi _mm_unpackhi_epi16(v8hi a, v8hi b) {
    v8hi r;
    for (int i = 0; i < 4; ++i) { r[2 * i] = a[i + 4]; r[2 * i + 1] = b[i + 4]; }
    return r;
}
static short clamp16(int v) { return (short)(v < -32768 ? -32768 : (v > 32767 ? 32767 : v)); }
static unsigned char clampu8(int v) { return (unsigned char)(v < 0 ? 0 : (v > 255 ? 255 : v)); }
WEAK v8hi _mm_packs_epi32(v4si a, v4si b) {
    v8hi r;
    for (int i = 0; i < 4; ++i) r[i] = clamp16(a[i]);
    for (int i = 0; i < 4; ++i) r[i + 4] = clamp16(b[i]);
    return r;
}
WEAK v16qi _mm_packus_epi16(v8hi a, v8hi b) {
    v16qi r;
    for (int i = 0; i < 8; ++i) r[i] = clampu8(a[i]);
    for (int i = 0; i < 8; ++i) r[i + 8] = clampu8(b[i]);
    return r;
}
WEAK v2di _mm_loadl_epi64(const v2di* p) { long long lo; memcpy(&lo, p, 8); return (v2di){lo, 0}; }
WEAK v2di _mm_xor_si128(v2di a, v2di b) { return a ^ b; }
WEAK v8hi _mm_srli_epi16(v8hi a, int count) { v8hi r; const unsigned s = (unsigned)count & 15u; for (int i = 0; i < 8; ++i) r[i] = (short)(((unsigned short)a[i]) >> s); return r; }
WEAK v8hi _mm_srai_epi16(v8hi a, int count) { v8hi r; const unsigned s = (unsigned)count & 15u; for (int i = 0; i < 8; ++i) r[i] = (short)(a[i] >> s); return r; }
WEAK v8hi _mm_slli_epi16(v8hi a, int count) { v8hi r; const unsigned s = (unsigned)count & 15u; for (int i = 0; i < 8; ++i) r[i] = (short)(a[i] << s); return r; }
WEAK v8hi _mm_mulhi_epi16(v8hi a, v8hi b) { v8hi r; for (int i = 0; i < 8; ++i) r[i] = (short)(((int)a[i] * (int)b[i]) >> 16); return r; }
WEAK void _mm_storeu_si128(v2di* p, v2di a) { memcpy(p, &a, 16); }
WEAK v2di _mm_slli_si128(v2di a, int count) { unsigned char bs[16], rs[16] = {0}; memcpy(bs, &a, 16); const int s = count & 15; for (int i = 15; i >= s; --i) rs[i] = bs[i - s]; v2di r; memcpy(&r, rs, 16); return r; }
WEAK v2di _mm_srli_si128(v2di a, int count) { unsigned char bs[16], rs[16] = {0}; memcpy(bs, &a, 16); const int s = count & 15; for (int i = 0; i + s < 16; ++i) rs[i] = bs[i + s]; v2di r; memcpy(&r, rs, 16); return r; }
WEAK v8hi _mm_insert_epi16(v8hi a, int value, int idx) { a[idx & 7] = (short)value; return a; }

/* MSVC CRT data symbol referenced by MinGW-built libstdc++ objects;
 * absent from both MinGW and UCRT import libs. 1 = MT already initialized. */
WEAK v2di _mm_add_epi64(v2di a, v2di b) { return a + b; }
WEAK v2di _mm_slli_epi64(v2di a, int count) { v2di r; const unsigned s = (unsigned)count & 63u; r[0] = a[0] << s; r[1] = a[1] << s; return r; }
WEAK void _mm_store_si128(v2di* p, v2di a) { memcpy(p, &a, 16); }

WEAK int _CRT_MT = 1;

/* ── MSVC EH / UCRT gaps from MinGW-built libstdc++ objects ────────────
 * These are referenced by the GCC libstdc++ archives linked for ICU.
 * The personality handler is never invoked for MSVC-compiled code in
 * this binary (its own frames use __CxxFrameHandler4 from vcruntime);
 * the routing stubs only satisfy the linker for GCC frames, whose
 * unwinding would need the full GCC EH runtime anyway (not supported:
 * ICU is used through its C API and never throws across the boundary). */
WEAK int __gxx_personality_seh0(void) { return 0; }
WEAK void _Unwind_Resume(void* ex) { (void)ex; }
WEAK void __cxa_throw_bad_array_new_length(void) {}
WEAK void* __dynamic_cast(const void* sub, const void* sup_type, const void* dst_type, long signed_type) { (void)sub; (void)sup_type; (void)dst_type; (void)signed_type; return 0; }
WEAK void* __emutls_get_address(void* control) { return control ? *(void**)control : 0; }

/* STL algorithm helpers referenced by the MSVC-built Dawn static lib
 * (tint templates instantiated there). The splat has no lib carrying
 * them; these are the plain element-wise algorithms on raw storage. */
static int cmp_bytes(const void* a, const void* b, unsigned elem_size, int want_max) {
    const unsigned char* x = (const unsigned char*)a;
    const unsigned char* y = (const unsigned char*)b;
    for (unsigned i = 0; i < elem_size; ++i) {
        if (x[i] != y[i]) return want_max ? (x[i] > y[i] ? 1 : -1) : (x[i] < y[i] ? 1 : -1);
    }
    return 0;
}
static const void* extreme_elem(const void* first, const void* last, unsigned elem_size, int init_to_first, int want_max) {
    const unsigned char* f = (const unsigned char*)first;
    const unsigned char* l = (const unsigned char*)last;
    const unsigned char* best = f;
    if (!init_to_first && f < l) best = f + elem_size;
    for (const unsigned char* p = best + elem_size; p < l; p += elem_size)
        if (cmp_bytes(p, best, elem_size, want_max) > 0) best = p;
    return best;
}
WEAK const void* __std_max_element_4u(const void* first, const void* last, unsigned elem_size) { return extreme_elem(first, last, elem_size, 0, 1); }
WEAK const void* __std_min_element_4u(const void* first, const void* last, unsigned elem_size) { return extreme_elem(first, last, elem_size, 0, 0); }
WEAK const void* __std_min_element_8u(const void* first, const void* last, unsigned elem_size) { return extreme_elem(first, last, elem_size, 0, 0); }
WEAK void* __std_rotate(void* first, void* middle, void* last, unsigned elem_size) {
    (void)elem_size;
    unsigned char* f = (unsigned char*)first;
    unsigned char* m = (unsigned char*)middle;
    unsigned char* l = (unsigned char*)last;
    if (m <= f || m >= l) return first;
    unsigned char tmp[64];
    /* Left-rotate in place via three reversals on bytes groups. */
    const unsigned es = elem_size;
    for (unsigned phase = 0; phase < 3; ++phase) {
        unsigned char* a = phase == 0 ? f : (phase == 1 ? m : f);
        unsigned char* b = phase == 0 ? m : (phase == 1 ? l : l);
        unsigned char* c = phase == 2 ? m : b;
        (void)c;
        unsigned char* lo = a;
        unsigned char* hi = (phase == 2 ? m : b) - es;
        while (lo < hi) {
            memcpy(tmp, lo, es < sizeof(tmp) ? es : sizeof(tmp));
            memcpy(lo, hi, es < sizeof(tmp) ? es : sizeof(tmp));
            memcpy(hi, tmp, es < sizeof(tmp) ? es : sizeof(tmp));
            lo += es; hi -= es;
        }
    }
    return first;
}
static void* unique_impl(void* first, void* last, unsigned elem_size) {
    unsigned char* f = (unsigned char*)first;
    unsigned char* l = (unsigned char*)last;
    if (f >= l) return first;
    unsigned char* out = f + elem_size;
    for (unsigned char* p = f + elem_size; p < l; p += elem_size) {
        if (memcmp(p, out - elem_size, elem_size) != 0) {
            memcpy(out, p, elem_size);
            out += elem_size;
        }
    }
    return out;
}
WEAK void* __std_unique_4(void* first, void* last, unsigned elem_size) { return unique_impl(first, last, elem_size); }
WEAK void* __std_unique_8(void* first, void* last, unsigned elem_size) { return unique_impl(first, last, elem_size); }

#if defined(_WIN32)
/* UCRT spellings differ from the MinGW names libstdc++ objects use;
 * forward the three the link actually needed. The stdio helpers are
 * reached via __imp_ pointers owned by the MSVC CRT import library,
 * so they resolve without shims. */

WEAK long long llround(double x) { return (long long)(x >= 0.0 ? x + 0.5 : x - 0.5); }
WEAK long lround(double x) { return (long)llround(x); }
WEAK long lroundf(float x) { return (long)llround((double)x); }
WEAK int CompareObjectHandles(void* a, void* b) { return a == b; }

/* ICU data datum: udata.o references it through the dllimport pointer
 * (__imp_icudt79_dat); the static data archive defines the plain
 * symbol. Alias the import pointer onto it (weak: a real import lib
 * would win if one ever appears). */
extern char icudt79_dat[];
__attribute__((weak)) char* __imp_icudt79_dat = icudt79_dat;
WEAK long _timezone = 0;
#endif

