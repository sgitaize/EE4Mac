/*
 * ee_wide.c - wide kernel32 calls (taken over from em4-recomp, where Em4.exe made them through MSLU), done
 * the way unicows.dll does them on Windows 9x: each UTF-16 string argument is
 * narrowed to Windows-1252 in this thread's scratch, its stack slot is pointed
 * at the copy, and the ANSI shim runs on the same frame (same stdcall purge).
 * Out strings come back through a scratch buffer and are widened.
 */
#include <stdint.h>
#include <string.h>
#include "win32hle.h"

#define MAX_PATH 260
#define ERROR_INSUFFICIENT_BUFFER 122u

static const uint16_t k_cp1252_hi[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178 };

static uint8_t narrow_ch(uint16_t w) {
    if (w < 0x80 || (w >= 0xA0 && w < 0x100)) return (uint8_t)w;
    for (int i = 0; i < 32; i++) if (k_cp1252_hi[i] == w) return (uint8_t)(0x80 + i);
    return '?';
}
static uint16_t wide_ch(uint8_t c) { return c >= 0x80 && c < 0xA0 ? k_cp1252_hi[c - 0x80] : c; }

/* Narrow the wide string in argument slot i in place (NULL stays NULL). */
static void narrow_arg(int i) {
    uint32_t w = A32(i);
    if (!w) return;
    const uint16_t *s = hle_ptr(w);
    uint32_t n = 0;
    while (s[n]) n++;
    uint32_t a = hle_scratch(n + 1);
    uint8_t *d = hle_ptr(a);
    for (uint32_t k = 0; k < n; k++) d[k] = narrow_ch(s[k]);
    d[n] = 0;
    MEM32(g_esp + 4u + 4u * (uint32_t)i) = a;
}

static void widen(uint16_t *dst, const char *src, uint32_t n) {
    uint32_t k = 0;
    for (; k + 1 < n && src[k]; k++) dst[k] = wide_ch((uint8_t)src[k]);
    if (n) dst[k] = 0;
}

/* Run the ANSI shim on the current frame; it pops it and sets g_eax. */
static void call_ansi(const char *name) {
    uint32_t va = hle_resolve(name);
    recomp_func_t f = va ? recomp_lookup_import(va) : NULL;
    if (!f) hle_fatal("ee_wide: no %s", name);
    f();
}

/* Strings in, nothing out: narrow the listed slots, hand over. */
#define FORWARD(wname, aname, ...)                                   \
    static void w_##wname(void) {                                    \
        static const int slots[] = { __VA_ARGS__ };                  \
        uint32_t mark = hle_scratch_mark();                          \
        for (size_t k = 0; k < sizeof slots / sizeof *slots; k++)    \
            narrow_arg(slots[k]);                                    \
        call_ansi(aname);                                            \
        hle_scratch_release(mark);                                   \
    }
FORWARD(CreateDirectoryW,     "CreateDirectoryA",     0)
FORWARD(CreateFileW,          "CreateFileA",          0)
FORWARD(DeleteFileW,          "DeleteFileA",          0)
FORWARD(RemoveDirectoryW,     "RemoveDirectoryA",     0)
FORWARD(SetCurrentDirectoryW, "SetCurrentDirectoryA", 0)
FORWARD(GetDriveTypeW,        "GetDriveTypeA",        0)
FORWARD(GetFileAttributesW,   "GetFileAttributesA",   0)
FORWARD(SetFileAttributesW,   "SetFileAttributesA",   0)
FORWARD(CopyFileW,            "CopyFileA",            0, 1)
FORWARD(MoveFileW,            "MoveFileA",            0, 1)
FORWARD(CreateMutexW,         "CreateMutexA",         2)
FORWARD(OpenMutexW,           "OpenMutexA",           2)

/* GetModuleFileNameW(hModule, buf, size): the ANSI answer, widened. */
static void w_GetModuleFileNameW(void) {
    uint32_t buf = A32(1), size = A32(2);
    uint32_t mark = hle_scratch_mark();
    uint32_t a = hle_scratch(MAX_PATH + 1);
    MEM32(g_esp + 8) = a;
    MEM32(g_esp + 12) = MAX_PATH + 1;
    call_ansi("GetModuleFileNameA");
    if (g_eax && buf && size) {
        uint32_t n = g_eax < size ? g_eax : size - 1;
        widen(hle_ptr(buf), hle_ptr(a), n + 1);
        g_eax = n;
    }
    hle_scratch_release(mark);
}

/* WIN32_FIND_DATA: 44 bytes of attributes, times and sizes alike in both,
 * then cFileName[260] and cAlternateFileName[14] in chars or WCHARs. */
#define FIND_FIXED 44
static void find_widen(uint32_t w, uint32_t a) {
    memcpy(hle_ptr(w), hle_ptr(a), FIND_FIXED);
    widen(hle_ptr(w + FIND_FIXED), hle_ptr(a + FIND_FIXED), MAX_PATH);
    widen(hle_ptr(w + FIND_FIXED + 2 * MAX_PATH), hle_ptr(a + FIND_FIXED + MAX_PATH), 14);
}

static void w_FindFirstFileW(void) {                  /* (name, WIN32_FIND_DATAW *) */
    uint32_t data = A32(1);
    uint32_t mark = hle_scratch_mark();
    uint32_t a = hle_scratch(FIND_FIXED + MAX_PATH + 14);
    narrow_arg(0);
    MEM32(g_esp + 8) = a;
    call_ansi("FindFirstFileA");
    if (g_eax != 0xFFFFFFFFu && data) find_widen(data, a);
    hle_scratch_release(mark);
}

static void w_FindNextFileW(void) {                   /* (handle, WIN32_FIND_DATAW *) */
    uint32_t data = A32(1);
    uint32_t mark = hle_scratch_mark();
    uint32_t a = hle_scratch(FIND_FIXED + MAX_PATH + 14);
    MEM32(g_esp + 8) = a;
    call_ansi("FindNextFileA");
    if (g_eax && data) find_widen(data, a);
    hle_scratch_release(mark);
}

FORWARD(GetFileAttributesExW, "GetFileAttributesExA", 0)
FORWARD(MessageBoxW,          "MessageBoxA",          1, 2)

/* The same with an out string: slot `out` (WCHARs, size in slot `size`) gets
 * a scratch buffer for the ANSI call, widened afterwards; eax is a length. */
static void call_ansi_out(const char *aname, int out, int size) {
    uint32_t buf = A32(out), n = A32(size);
    uint32_t a = hle_scratch(n + 1);
    MEM32(g_esp + 4u + 4u * (uint32_t)out) = a;
    call_ansi(aname);
    if (buf && n) widen(hle_ptr(buf), hle_ptr(a), n);
}
static void w_GetEnvironmentVariableW(void) {               /* (name, buf, size) */
    uint32_t mark = hle_scratch_mark();
    narrow_arg(0);
    call_ansi_out("GetEnvironmentVariableA", 1, 2);
    hle_scratch_release(mark);
}
static void w_GetVolumeInformationW(void) {                 /* (root, name, nsize, &serial, &maxlen, &flags, fs, fssize) */
    uint32_t mark = hle_scratch_mark(), name = A32(1), nn = A32(2), fs = A32(6), nf = A32(7);
    uint32_t a1 = hle_scratch(nn + 1), a2 = hle_scratch(nf + 1);
    narrow_arg(0);
    MEM32(g_esp + 8) = name ? a1 : 0, MEM32(g_esp + 28) = fs ? a2 : 0;
    call_ansi("GetVolumeInformationA");
    if (g_eax && name && nn) widen(hle_ptr(name), hle_ptr(a1), nn);
    if (g_eax && fs && nf) widen(hle_ptr(fs), hle_ptr(a2), nf);
    hle_scratch_release(mark);
}
static void w_FindFirstFileExW(void) {                      /* (name, level, WIN32_FIND_DATAW *, op, filter, flags) */
    uint32_t data = A32(2);
    uint32_t mark = hle_scratch_mark();
    uint32_t a = hle_scratch(FIND_FIXED + MAX_PATH + 14);
    narrow_arg(0);
    MEM32(g_esp + 12) = a;
    call_ansi("FindFirstFileExA");
    if (g_eax != 0xFFFFFFFFu && data) find_widen(data, a);
    hle_scratch_release(mark);
}
static void w_MoveFileExW(void) {                           /* (from, to, flags): MOVEFILE_REPLACE_EXISTING replaces */
    uint32_t mark = hle_scratch_mark(), flags = A32(2);
    narrow_arg(0), narrow_arg(1);
    if (flags & 1) { uint32_t a[1] = { A32(1) }; hle_call_guest(hle_resolve("DeleteFileA"), 1, a); }
    uint32_t a[2] = { A32(0), A32(1) };
    uint32_t r = hle_call_guest(hle_resolve("MoveFileA"), 2, a);
    hle_scratch_release(mark);
    RET(r, 3);
}
static void w_DrawTextW(void) {                             /* (hdc, text, count, rect, format) */
    uint32_t mark = hle_scratch_mark(), w = A32(1);
    int32_t n = (int32_t)A32(2);
    if (w) {
        const uint16_t *src = hle_ptr(w);
        if (n < 0) { n = 0; while (src[n]) n++; }
        uint32_t a = hle_scratch((uint32_t)n + 1);
        uint8_t *d = hle_ptr(a);
        for (int32_t k = 0; k < n; k++) d[k] = narrow_ch(src[k]);
        d[n] = 0;
        MEM32(g_esp + 8) = a, MEM32(g_esp + 12) = (uint32_t)n;
    }
    call_ansi("DrawTextA");
    hle_scratch_release(mark);
}
/* CharLowerW/CharUpperW (string or, with a zero high word, one character): in place */
static uint16_t lower_w(uint16_t c) { return (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7) ? (uint16_t)(c + 32) : c; }
static uint16_t upper_w(uint16_t c) { return (c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7) ? (uint16_t)(c - 32) : c; }
static void char_case(int up) {
    uint32_t p = A32(0);
    if (p < 0x10000u) RET(up ? upper_w((uint16_t)p) : lower_w((uint16_t)p), 1);
    for (uint16_t *s = hle_ptr(p); *s; s++) *s = up ? upper_w(*s) : lower_w(*s);
    RET(p, 1);
}
static void w_CharLowerW(void) { char_case(0); }
static void w_CharUpperW(void) { char_case(1); }
/* LOGFONT: 28 bytes alike, then the face name in chars or WCHARs (32) */
static void w_CreateFontIndirectW(void) {
    uint32_t mark = hle_scratch_mark(), lw = A32(0), la = hle_scratch(60);
    memcpy(hle_ptr(la), hle_ptr(lw), 28);
    const uint16_t *f = hle_ptr(lw + 28);
    uint8_t *d = hle_ptr(la + 28);
    for (int k = 0; k < 32; k++) d[k] = narrow_ch(f[k]);
    d[31] = 0;
    MEM32(g_esp + 4) = la;
    call_ansi("CreateFontIndirectA");
    hle_scratch_release(mark);
}
static void w_GetObjectW(void) {                            /* (h, size, buf): a font's LOGFONTW, else as GetObjectA */
    uint32_t h = A32(0), size = A32(1), buf = A32(2);
    if (size != 92 || !buf) { call_ansi("GetObjectA"); return; }
    uint32_t mark = hle_scratch_mark(), la = hle_scratch(60);
    uint32_t a[3] = { h, 60, la };
    uint32_t r = hle_call_guest(hle_resolve("GetObjectA"), 3, a);
    memcpy(hle_ptr(buf), hle_ptr(la), 28);
    widen(hle_ptr(buf + 28), hle_ptr(la + 28), 32);
    hle_scratch_release(mark);
    RET(r ? 92 : 0, 3);
}
/* TEXTMETRIC: 44 bytes of LONGs, then first/last/default/break char (bytes in A, WCHARs in W), then 5 bytes */
static void w_GetTextMetricsW(void) {
    uint32_t mark = hle_scratch_mark(), tw = A32(1), ta = hle_scratch(60);
    MEM32(g_esp + 8) = ta;
    call_ansi("GetTextMetricsA");
    if (g_eax && tw) {
        const uint8_t *a = hle_ptr(ta);
        uint8_t *w = hle_ptr(tw);
        memcpy(w, a, 44);
        for (int k = 0; k < 4; k++) *(uint16_t *)(w + 44 + 2 * k) = wide_ch(a[44 + k]);
        memcpy(w + 52, a + 48, 5);
    }
    hle_scratch_release(mark);
}
/* DEVMODEW: the names in WCHARs, so what follows dmDeviceName moves 32 bytes, what follows dmFormName 64 */
static void w_EnumDisplaySettingsW(void) {                  /* (device, mode, DEVMODEW *) */
    uint32_t mark = hle_scratch_mark(), dw = A32(2), da = hle_scratch(160);
    uint32_t a[3] = { 0, A32(1), da };
    uint32_t r = hle_call_guest(hle_resolve("EnumDisplaySettingsA"), 3, a);
    if (r && dw) {
        const uint8_t *s = hle_ptr(da);
        uint8_t *d = hle_ptr(dw);
        memset(d + 64, 0, 156);
        memcpy(d + 64, s + 32, 38);                        /* dmSpecVersion .. dmCollate */
        *(uint16_t *)(d + 68) = 220;                        /* dmSize */
        memcpy(d + 166, s + 102, 22);                       /* dmLogPixels .. dmDisplayFrequency */
    }
    hle_scratch_release(mark);
    RET(r, 3);
}

const win32hle_shim ee_wide[] = {
    { "GetFileAttributesExW", w_GetFileAttributesExW },
    { "MessageBoxW",          w_MessageBoxW },
    { "GetEnvironmentVariableW", w_GetEnvironmentVariableW },
    { "GetVolumeInformationW", w_GetVolumeInformationW },
    { "FindFirstFileExW",     w_FindFirstFileExW },
    { "MoveFileExW",          w_MoveFileExW },
    { "DrawTextW",            w_DrawTextW },
    { "CharLowerW",           w_CharLowerW },
    { "CharUpperW",           w_CharUpperW },
    { "CreateFontIndirectW",  w_CreateFontIndirectW },
    { "GetObjectW",           w_GetObjectW },
    { "GetTextMetricsW",      w_GetTextMetricsW },
    { "EnumDisplaySettingsW", w_EnumDisplaySettingsW },
    { "CreateDirectoryW",     w_CreateDirectoryW },
    { "CreateFileW",          w_CreateFileW },
    { "DeleteFileW",          w_DeleteFileW },
    { "RemoveDirectoryW",     w_RemoveDirectoryW },
    { "SetCurrentDirectoryW", w_SetCurrentDirectoryW },
    { "GetDriveTypeW",        w_GetDriveTypeW },
    { "GetFileAttributesW",   w_GetFileAttributesW },
    { "SetFileAttributesW",   w_SetFileAttributesW },
    { "CopyFileW",            w_CopyFileW },
    { "MoveFileW",            w_MoveFileW },
    { "CreateMutexW",         w_CreateMutexW },
    { "OpenMutexW",           w_OpenMutexW },
    { "GetModuleFileNameW",   w_GetModuleFileNameW },
    { "FindFirstFileW",       w_FindFirstFileW },
    { "FindNextFileW",        w_FindNextFileW },
    { 0, 0 }
};
