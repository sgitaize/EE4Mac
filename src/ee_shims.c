/*
 * ee_shims.c - imports of Empire Earth, NeoEE and dreXmod that win32hle does
 * not answer (yet). Registered first (main.c), so these win over win32hle's.
 *
 * Most of the kernel32 ones are the startup of the MSVC 14 C runtime that
 * neoee.dll and dreXmod.dll link statically (SLists, Encode/DecodePointer,
 * the W variants). Where a call has an ANSI twin it is narrowed and chained
 * to win32hle's shim (chain()).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <pthread.h>
#include <unistd.h>
#include "win32hle.h"

#define ERROR_CALL_NOT_IMPLEMENTED 120u

void ee_GetProcAddress(void);                             /* main.c: over the lifted DLLs */
void ee_LoadLibraryExA(void);
void ee_LoadLibraryA(void);
void ee_FreeLibrary(void);                                /* main.c: unloads Miles' providers */

/* win32hle's shim of that name (the last registered), called with these args */
static uint32_t chain(const char *name, int n, const uint32_t *args) {
    const char *nm; uint32_t va, last = 0;
    for (int i = 0; hle_shim_at(i, &nm, &va); i++) if (!strcmp(nm, name)) last = va;
    return hle_call_guest(last, n, args);
}

/* a UTF-16 guest string as a Windows-1252 one in scratch (NULL stays 0); enough for paths and names */
static uint32_t narrow(uint32_t w) {
    if (!w) return 0;
    const uint16_t *s = hle_ptr(w);
    uint32_t n = 0;
    while (s[n]) n++;
    uint32_t a = hle_scratch(n + 1);
    char *d = hle_ptr(a);
    for (uint32_t i = 0; i < n; i++) d[i] = s[i] < 0x100 ? (char)s[i] : '?';
    return a;
}

static void ret1_0(void) { RET(1, 0); }
static void ret1_2(void) { RET(1, 2); }
static void ret0_0(void) { RET(0, 0); }

/* ---- kernel32: modules ---- */
static void k_LoadLibraryW(void) {
    uint32_t m = hle_scratch_mark(), a[1] = { narrow(A32(0)) };
    uint32_t r = chain("LoadLibraryA", 1, a);
    hle_scratch_release(m);
    RET(r, 1);
}
static void k_LoadLibraryExW(void) {
    uint32_t m = hle_scratch_mark(), a[1] = { narrow(A32(0)) };
    uint32_t r = chain("LoadLibraryA", 1, a);
    hle_scratch_release(m);
    RET(r, 3);
}
static void k_GetModuleHandleW(void) {
    uint32_t m = hle_scratch_mark(), a[1] = { narrow(A32(0)) };
    uint32_t r = chain("GetModuleHandleA", 1, a);
    hle_scratch_release(m);
    RET(r, 1);
}
/* (flags, name or address, HMODULE *): FROM_ADDRESS (4) asks which module holds an address */
static void k_GetModuleHandleExW(void) {
    uint32_t flags = A32(0), out = A32(2), h;
    if (flags & 4) {
        uint32_t a[1] = { 0 };
        h = chain("GetModuleHandleA", 1, a);                    /* the exe, unless a DLL holds it */
        uint32_t addr = A32(1);
        static const uint32_t k_bases[][2] = {                  /* the rebased DLLs (tools/lift_all.sh) */
            { 0x10000000u, 0x100E4000u }, { 0x10200000u, 0x10330000u }, { 0x10400000u, 0x10418000u },
            { 0x10440000u, 0x1045A000u }, { 0x10480000u, 0x10486000u }, { 0x10500000u, 0x1051D000u },
            { 0x10540000u, 0x1054A000u }, { 0x10580000u, 0x10598000u }, { 0x10600000u, 0x10678000u },
            { 0x10700000u, 0x107F5000u }, { 0x21100000u, 0x2115D000u }, { 0x30000000u, 0x30059000u },
            { 0x7C340000u, 0x7C396000u }, { 0x7C3A0000u, 0x7C41B000u }, { 0x10800000u, 0x10807000u },
            { 0x26F00000u, 0x26F2A000u } };
        for (size_t i = 0; i < sizeof k_bases / sizeof *k_bases; i++)
            if (addr >= k_bases[i][0] && addr < k_bases[i][1]) h = k_bases[i][0];
    } else {
        uint32_t m = hle_scratch_mark(), a[1] = { narrow(A32(1)) };
        h = chain("GetModuleHandleA", 1, a);
        hle_scratch_release(m);
    }
    if (out) MEM32(out) = h;
    RET(h != 0, 3);
}

/* ---- kernel32: MSVC 14 CRT startup ---- */
static void k_EncodePointer(void) { RET(A32(0), 1); }
static void k_InitializeCriticalSectionAndSpinCount(void) {
    uint32_t a[1] = { A32(0) };
    chain("InitializeCriticalSection", 1, a);
    RET(1, 2);
}
static void k_InitializeCriticalSectionEx(void) {
    uint32_t a[1] = { A32(0) };
    chain("InitializeCriticalSection", 1, a);
    RET(1, 3);
}
/* SLIST_HEADER: Next at 0, Depth (u16) at 4, Sequence (u16) at 6. All under the machine lock. */
static void k_InitializeSListHead(void) { MEM32(A32(0)) = 0, MEM32(A32(0) + 4) = 0; RETV(1); }
static void k_InterlockedPushEntrySList(void) {
    uint32_t h = A32(0), e = A32(1), old = MEM32(h);
    MEM32(e) = old, MEM32(h) = e;
    MEM16(h + 4)++, MEM16(h + 6)++;
    RET(old, 2);
}
static void k_InterlockedPopEntrySList(void) {
    uint32_t h = A32(0), e = MEM32(h);
    if (e) MEM32(h) = MEM32(e), MEM16(h + 4)--, MEM16(h + 6)++;
    RET(e, 1);
}
static void k_InterlockedFlushSList(void) {
    uint32_t h = A32(0), e = MEM32(h);
    MEM32(h) = 0, MEM16(h + 4) = 0;
    RET(e, 1);
}
static void k_QueryDepthSList(void) { RET(MEM16(A32(0) + 4), 1); }
static void k_GetStartupInfoW(void) {                         /* STARTUPINFOW, 68 bytes */
    uint8_t *si = APTR(0);
    memset(si, 0, 68);
    *(uint32_t *)si = 68;
    RETV(1);
}
/* OSVERSIONINFOW (276 bytes) / ...EXW (284): Windows 7 SP1, as dreXmod expects at least XP */
static void k_GetVersionExW(void) {
    uint8_t *v = APTR(0);
    uint32_t sz = *(uint32_t *)v;
    memset(v + 4, 0, sz > 4 ? sz - 4 : 0);
    *(uint32_t *)(v + 4) = 6, *(uint32_t *)(v + 8) = 1, *(uint32_t *)(v + 12) = 7601, *(uint32_t *)(v + 16) = 2;
    if (getenv("EE_WINVER_XP")) *(uint32_t *)(v + 4) = 5, *(uint32_t *)(v + 8) = 1, *(uint32_t *)(v + 12) = 2600;
    static const char sp[] = "Service Pack 1";
    for (int i = 0; sp[i]; i++) *(uint16_t *)(v + 20 + 2 * i) = (uint16_t)sp[i];
    if (sz >= 284) *(uint16_t *)(v + 276) = 1;                 /* wServicePackMajor */
    RET(1, 1);
}
static void k_GetNumaHighestNodeNumber(void) { if (A32(0)) MEM32(A32(0)) = 0; RET(1, 1); }
/* (buffer, &len): one processor, one core, one package, one NUMA node
 * (SYSTEM_LOGICAL_PROCESSOR_INFORMATION: mask, relationship, 16-byte union).
 * NeoEE's Concurrency Runtime gives up without it. */
#define ERROR_INSUFFICIENT_BUFFER 122u
static void k_GetLogicalProcessorInformation(void) {
    static const uint32_t rel[] = { 0 /* core */, 3 /* package */, 1 /* NUMA node */ };
    uint32_t need = 24u * 3u, buf = A32(0), pn = A32(1);
    if (!pn) RET(0, 2);
    if (!buf || MEM32(pn) < need) { MEM32(pn) = need; hle_set_last_error(ERROR_INSUFFICIENT_BUFFER); RET(0, 2); }
    memset(hle_ptr(buf), 0, need);
    for (int i = 0; i < 3; i++) MEM32(buf + 24u * (uint32_t)i) = 1, MEM32(buf + 24u * (uint32_t)i + 4) = rel[i];
    MEM32(pn) = need;
    RET(1, 2);
}
/* processor groups (Windows 7): the one group, the one processor */
static void k_GetThreadGroupAffinity(void) {                 /* (thread, GROUP_AFFINITY *: mask, group, reserved[3]) */
    memset(APTR(1), 0, 12);
    MEM32(A32(1)) = 1;
    RET(1, 2);
}
static void k_SetThreadGroupAffinity(void) {                 /* (thread, new, old) */
    if (A32(2)) memset(APTR(2), 0, 12), MEM32(A32(2)) = 1;
    RET(1, 3);
}
static void k_GetCurrentProcessorNumberEx(void) { memset(APTR(0), 0, 4); RETV(1); }   /* PROCESSOR_NUMBER: group 0, number 0 */
/* (relationship, buffer, &len): SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX records
 * (relationship, size, then the relationship's struct) for one processor:
 * a core and a package (PROCESSOR_RELATIONSHIP: flags, efficiency, reserved[20],
 * group count, GROUP_AFFINITY), a NUMA node (number, reserved[20], GROUP_AFFINITY)
 * and the group (max count, active count, reserved[20], PROCESSOR_GROUP_INFO) */
static void k_GetLogicalProcessorInformationEx(void) {
    uint32_t want = A32(0), buf = A32(1), pn = A32(2);
    static const uint32_t rels[] = { 0 /* core */, 3 /* package */, 1 /* NUMA */, 4 /* group */ };
    uint8_t tmp[4 * 80];
    uint32_t n = 0;
    memset(tmp, 0, sizeof tmp);
    for (int i = 0; i < 4; i++) {
        if (want != 0xFFFFu && want != rels[i]) continue;
        uint8_t *r = tmp + n;
        uint32_t size = rels[i] == 4 ? 8 + 24 + 44 : 8 + 24 + 12;
        *(uint32_t *)r = rels[i], *(uint32_t *)(r + 4) = size;
        if (rels[i] == 0 || rels[i] == 3) *(uint16_t *)(r + 30) = 1, *(uint32_t *)(r + 32) = 1;
        else if (rels[i] == 1) *(uint32_t *)(r + 32) = 1;    /* node 0, GROUP_AFFINITY after 20 reserved */
        else *(uint16_t *)(r + 8) = 1, *(uint16_t *)(r + 10) = 1, r[32] = 1, r[33] = 1, *(uint32_t *)(r + 72) = 1;   /* group: 1 of 1, 1 processor, mask 1 */
        n += size;
    }
    if (!pn) RET(0, 3);
    if (!buf || MEM32(pn) < n) { MEM32(pn) = n; hle_set_last_error(ERROR_INSUFFICIENT_BUFFER); RET(0, 3); }
    memcpy(hle_ptr(buf), tmp, n);
    MEM32(pn) = n;
    RET(1, 3);
}
static void k_SwitchToThread(void) { hle_yield(); RET(1, 0); }
static void k_CreateSemaphoreW(void) {                        /* (sa, initial, max, name) */
    uint32_t m = hle_scratch_mark(), a[4] = { A32(0), A32(1), A32(2), narrow(A32(3)) };
    uint32_t r = chain("CreateSemaphoreA", 4, a);
    hle_scratch_release(m);
    RET(r, 4);
}
static void k_CreateSemaphoreExW(void) {                      /* (sa, initial, max, name, flags, access) */
    uint32_t m = hle_scratch_mark(), a[4] = { A32(0), A32(1), A32(2), narrow(A32(3)) };
    uint32_t r = chain("CreateSemaphoreA", 4, a);
    hle_scratch_release(m);
    RET(r, 6);
}
static void k_CreateEventExW(void) {                          /* (sa, name, flags: 1 manual reset, 2 initially set, access) */
    uint32_t m = hle_scratch_mark(), a[4] = { A32(0), A32(2) & 1, (A32(2) >> 1) & 1, narrow(A32(1)) };
    uint32_t r = chain("CreateEventA", 4, a);
    hle_scratch_release(m);
    RET(r, 4);
}
static void k_FlushProcessWriteBuffers(void) { __sync_synchronize(); RETV(0); }   /* one machine runs the guest anyway */
static void k_GetTickCount64(void) { uint64_t t = hle_ticks_ms(); g_edx = (uint32_t)(t >> 32); RET((uint32_t)t, 0); }
static void k_CreateEventW(void) {                            /* (sa, manual, initial, name) */
    uint32_t m = hle_scratch_mark(), a[4] = { A32(0), A32(1), A32(2), narrow(A32(3)) };
    uint32_t r = chain("CreateEventA", 4, a);
    hle_scratch_release(m);
    RET(r, 4);
}
/* (h, LARGE_INTEGER dist (2 slots), PLARGE_INTEGER newpos, method) */
static void k_SetFilePointerEx(void) {
    uint32_t m = hle_scratch_mark(), hi = hle_scratch(4);
    MEM32(hi) = A32(2);
    uint32_t a[4] = { A32(0), A32(1), hi, A32(4) };
    uint32_t lo = chain("SetFilePointer", 4, a);
    uint32_t out = A32(3);
    if (out) MEM32(out) = lo, MEM32(out + 4) = MEM32(hi);
    hle_scratch_release(m);
    RET(lo != 0xFFFFFFFFu || MEM32(hi) != 0, 5);
}
/* (name, level, data, search op, filter, flags): FindExInfoStandard is FindFirstFileA's */
static void k_FindFirstFileExA(void) {
    uint32_t a[2] = { A32(0), A32(2) };
    RET(chain("FindFirstFileA", 2, a), 6);
}
/* (name, level, WIN32_FILE_ATTRIBUTE_DATA *): the first 36 bytes of a WIN32_FIND_DATAA */
static void k_GetFileAttributesExA(void) {
    uint32_t m = hle_scratch_mark(), fd = hle_scratch(320);
    uint32_t a[2] = { A32(0), fd };
    uint32_t h = chain("FindFirstFileA", 2, a);
    int ok = h != 0xFFFFFFFFu;
    if (ok) {
        memcpy(APTR(2), hle_ptr(fd), 36);
        uint32_t c[1] = { h };
        chain("FindClose", 1, c);
    }
    hle_scratch_release(m);
    RET(ok, 3);
}
/* (thread, creation, exit, kernel, user FILETIMEs): this process's CPU time as user time */
static void k_GetThreadTimes(void) {
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    uint64_t t = (uint64_t)ts.tv_sec * 10000000u + (uint64_t)ts.tv_nsec / 100u;
    for (int i = 1; i <= 3; i++) if (A32(i)) MEM32(A32(i)) = 0, MEM32(A32(i) + 4) = 0;
    if (A32(4)) MEM32(A32(4)) = (uint32_t)t, MEM32(A32(4) + 4) = (uint32_t)(t >> 32);
    RET(1, 5);
}
static void k_IsProcessorFeaturePresent(void) {
    uint32_t f = A32(0);                                       /* MMX(3), SSE(6), SSE2(10): what cpuid.c reports */
    RET(f == 3 || f == 6 || f == 10, 1);
}

/* ---- kernel32: resource enumeration ----
 * The resource directory: IMAGE_RESOURCE_DIRECTORY (16 bytes, named and id
 * counts at 12/14) + entries { u32 name (bit 31: offset of a counted UTF-16
 * string), u32 offset (bit 31: a subdirectory) }, offsets from the root. */
static uint32_t rsrc_root(uint32_t base) {
    uint32_t nt = MEM32(base + 0x3C);
    uint32_t rva = MEM32(base + nt + 24 + 96 + 2 * 8);
    return rva ? base + rva : 0;
}
static int rsrc_count(uint32_t dir) { return MEM16(dir + 12) + MEM16(dir + 14); }
/* does entry e's name match a resource name/type argument (an id below 64 KB, else an ANSI string)? */
static int rsrc_match(uint32_t root, uint32_t e, uint32_t want) {
    uint32_t n = MEM32(e);
    if (want < 0x10000u) return !(n & 0x80000000u) && n == want;
    if (!(n & 0x80000000u)) return 0;
    const char *w = hle_ptr(want);
    if (w[0] == '#') return 0;
    uint32_t str = root + (n & 0x7FFFFFFFu), len = MEM16(str);
    for (uint32_t i = 0; i < len; i++) {
        uint16_t c = MEM16(str + 2 + 2 * i);
        int a = c < 0x80 ? (c >= 'a' && c <= 'z' ? c - 32 : c) : c, b = (unsigned char)w[i];
        if (b >= 'a' && b <= 'z') b -= 32;
        if (a != b) return 0;
    }
    return w[len] == 0;
}
/* entry e's name as the enum callback gets it: the id, or an ANSI copy in scratch */
static uint32_t rsrc_name_arg(uint32_t root, uint32_t e) {
    uint32_t n = MEM32(e);
    if (!(n & 0x80000000u)) return n & 0xFFFFu;
    uint32_t str = root + (n & 0x7FFFFFFFu), len = MEM16(str), a = hle_scratch(len + 1);
    char *d = hle_ptr(a);
    for (uint32_t i = 0; i < len; i++) { uint16_t c = MEM16(str + 2 + 2 * i); d[i] = c < 0x100 ? (char)c : '?'; }
    return a;
}
static uint32_t rsrc_find(uint32_t root, uint32_t dir, uint32_t want) {
    for (int i = 0; i < rsrc_count(dir); i++) {
        uint32_t e = dir + 16 + 8 * (uint32_t)i;
        if (rsrc_match(root, e, want) && (MEM32(e + 4) & 0x80000000u)) return root + (MEM32(e + 4) & 0x7FFFFFFFu);
    }
    return 0;
}
static void k_EnumResourceNamesA(void) {                    /* (hModule, type, proc(hmod, type, name, lparam), lparam) */
    uint32_t h = A32(0) ? A32(0) : 0x400000u, type = A32(1), proc = A32(2), lp = A32(3);
    uint32_t root = rsrc_root(h), tdir = root ? rsrc_find(root, root, type) : 0;
    if (!tdir) { hle_set_last_error(1813); RET(0, 4); }       /* ERROR_RESOURCE_TYPE_NOT_FOUND */
    for (int i = 0; i < rsrc_count(tdir); i++) {
        uint32_t m = hle_scratch_mark();
        uint32_t a[4] = { h, type, rsrc_name_arg(root, tdir + 16 + 8 * (uint32_t)i), lp };
        uint32_t go = hle_call_guest(proc, 4, a);
        hle_scratch_release(m);
        if (!go) break;
    }
    RET(1, 4);
}
static void k_EnumResourceLanguagesA(void) {                /* (hModule, type, name, proc(hmod, type, name, lang, lparam), lparam) */
    uint32_t h = A32(0) ? A32(0) : 0x400000u, type = A32(1), name = A32(2), proc = A32(3), lp = A32(4);
    uint32_t root = rsrc_root(h), tdir = root ? rsrc_find(root, root, type) : 0;
    uint32_t ndir = tdir ? rsrc_find(root, tdir, name) : 0;
    if (!ndir) { hle_set_last_error(1814); RET(0, 5); }       /* ERROR_RESOURCE_NAME_NOT_FOUND */
    for (int i = 0; i < rsrc_count(ndir); i++) {
        uint32_t a[5] = { h, type, name, MEM32(ndir + 16 + 8 * (uint32_t)i) & 0xFFFFu, lp };
        if (!hle_call_guest(proc, 5, a)) break;
    }
    RET(1, 5);
}

/* ---- dinput: DirectInput 7 as win32hle's DirectInput 8 ----
 * IDirectInputA/2A and IDirectInputDevice2A/7A are prefixes of the 8A
 * interfaces (same slots, same structures), which is all Low-Level
 * Engine.dll uses: CreateDevice(GUID_SysMouse / GUID_SysKeyboard). */
static void di_DirectInputCreateA(void) {                    /* (hinst, version, &out, outer) */
    uint32_t a[5] = { A32(0), A32(1), 0, A32(2), A32(3) };
    RET(chain("DirectInput8Create", 5, a), 4);
}

/* LoadStringA as win32hle's; EE_STRTRACE=1: each id and what it gave, with the guest stack's code words */
int hle_load_string(uint32_t hmod, uint32_t id, char *buf, int n);
static void k_LoadStringA_tr(void) {
    int r = hle_load_string(A32(0), A32(1), ASTR(2), (int)A32(3));
    if (getenv("EE_STRTRACE")) {
        fprintf(stderr, "[str] %08X id %u -> '%s' in %08X:", A32(0), A32(1), ASTR(2), g_cur_func);
        for (uint32_t k = 0, m = 0; k < 0x400 && m < 12; k += 4) {
            uint32_t v = MEM32(g_esp + k);
            if ((v >= 0x401000u && v < 0x830000u) || (v >= 0x10200000u && v < 0x10300000u)) fprintf(stderr, " %08X", v), m++;
        }
        fprintf(stderr, "\n");
    }
    RET((uint32_t)r, 4);
}

/* ---- gdi32: text through win32hle's TextOutA ---- */
/* a window's DC draws on the game's picture (dx7.c) */
void ee_dx7_gdi_begin(void);
void ee_dx7_gdi_end(void);
static int is_windc(uint32_t dc);
/* ExtTextOutA(hdc, x, y, options, rect, str, count, dx): ETO_CLIPPED keeps the text inside
 * the rect (the UI's labels: Empire Earth's quality radio buttons carry string 1, the font
 * name "Arial", clipped away to nothing by their knob-sized rect). ETO_OPAQUE fills the rect
 * with the background colour first (win32hle's FillRect with a brush of it would be the
 * full answer; the renderer only clears behind its own text, so leaving it is close) */
static void g_ExtTextOutA(void) {
    if (!A32(5) || !A32(6)) RET(1, 8);
    if (getenv("EE_TEXTTRACE")) {
        uint32_t rc = A32(4);
        fprintf(stderr, "[text] dc %X (%d,%d) opt %X rect (%d,%d,%d,%d) '%.*s' in %08X\n", A32(0), (int)A32(1), (int)A32(2), A32(3),
                rc ? (int)MEM32(rc) : 0, rc ? (int)MEM32(rc + 4) : 0, rc ? (int)MEM32(rc + 8) : 0, rc ? (int)MEM32(rc + 12) : 0,
                (int)A32(6), ASTR(5), g_cur_func);
        { void ee_host_bt(const char *); ee_host_bt("text"); }
        const char *w = getenv("EE_TEXTSTACK");                          /* this text: the guest stack's code-looking words */
        if (w && (int)strlen(w) == (int)A32(6) && !strncmp(w, ASTR(5), A32(6))) {
            fprintf(stderr, "[text]   stack:");
            for (uint32_t k = 0, n = 0; k < 0x800 && n < 24; k += 4) {
                uint32_t v = MEM32(g_esp + k);
                if ((v >= 0x401000u && v < 0x830000u) || (v >= 0x10200000u && v < 0x10300000u)) fprintf(stderr, " %08X", v), n++;
            }
            fprintf(stderr, "\n");
        }
    }
    uint32_t a[5] = { A32(0), A32(1), A32(2), A32(5), A32(6) };
    int win = is_windc(a[0]);
    if (win) ee_dx7_gdi_begin();
    int clip = (A32(3) & 4) && A32(4);                           /* ETO_CLIPPED */
    /* A clip rect that is under 6 px wide in 1024x768 terms (only above 1024 columns) holds no text: the quality radio buttons'
     * labels ("Arial", rect left = right at 1024x768) get a rect a few px wide once the options dialog scales
     * itself up (base game 1..3 px at 2560, AoC 10 px at 1920 and 13 px at 2560), and a sliver of the "A" stayed visible
     * as "/" right of each knob. EE_CLIP_SLIVER=0: drawn as before. */
    if (clip) {
        static int on = -1;
        extern int ee_menu_w, ee_menu_req;               /* menus only: in-game counters may be one narrow digit */
        if (on < 0) on = !getenv("EE_CLIP_SLIVER") || atoi(getenv("EE_CLIP_SLIVER")) > 0;
        int w = (int)MEM32(A32(4) + 8) - (int)MEM32(A32(4));
        /* in game only the radio buttons' "Arial" (the options dialog opened from the game menu showed "," right of the knobs) */
        int arial = A32(6) == 5 && !strncmp(ASTR(5), "Arial", 5);
        if (on && (ee_menu_req || arial) && ee_menu_w > 1024 && w * 1024 < 6 * ee_menu_w) RET(1, 8);   /* under 6 px at 1024 */
    }
    if (clip) hle_gdi_clip_push(a[0], (int)MEM32(A32(4)), (int)MEM32(A32(4) + 4), (int)MEM32(A32(4) + 8), (int)MEM32(A32(4) + 12));
    uint32_t r = chain("TextOutA", 5, a);
    if (clip) hle_gdi_clip_pop(a[0]);
    if (win) ee_dx7_gdi_end();
    RET(r, 8);
}
/* a counted UTF-16 string, narrowed into scratch */
static uint32_t narrow_n(uint32_t w, uint32_t n) {
    uint32_t a = hle_scratch(n + 1);
    char *d = hle_ptr(a);
    const uint16_t *s = hle_ptr(w);
    for (uint32_t i = 0; i < n; i++) d[i] = s[i] < 0x100 ? (char)s[i] : '?';
    return a;
}
static void g_TextOutW(void) {                               /* (hdc, x, y, str, count) */
    uint32_t m = hle_scratch_mark(), a[5] = { A32(0), A32(1), A32(2), narrow_n(A32(3), A32(4)), A32(4) };
    uint32_t r = chain("TextOutA", 5, a);
    hle_scratch_release(m);
    RET(r, 5);
}
static void g_GetTextExtentPoint32W(void) {                  /* (hdc, str, count, SIZE *) */
    uint32_t m = hle_scratch_mark(), a[4] = { A32(0), narrow_n(A32(1), A32(2)), A32(2), A32(3) };
    uint32_t r = chain("GetTextExtentPoint32A", 4, a);
    hle_scratch_release(m);
    RET(r, 4);
}
static void g_GetCharWidthW(void) {                          /* (hdc, first, last, int *): each one's extent */
    uint32_t first = A32(1), last = A32(2), out = A32(3);
    for (uint32_t c = first; c <= last && last - first < 0x10000u; c++) {
        uint32_t m = hle_scratch_mark(), str = hle_scratch(2), sz = hle_scratch(8);
        MEM8(str) = c < 0x100 ? (uint8_t)c : '?';
        uint32_t a[4] = { A32(0), str, 1, sz };
        chain("GetTextExtentPoint32A", 4, a);
        MEM32(out + 4 * (c - first)) = MEM32(sz);
        hle_scratch_release(m);
    }
    RET(1, 4);
}

/* RaiseException(code, flags, n, args): 0x406D1388 is MSVC's "name this thread" for a
 * debugger (Miles names its mixer thread); with no debugger it is caught and ignored */
static void k_RaiseException(void) {
    if (A32(0) == 0x406D1388u) RETV(4);
    if (A32(0) == 0xE06D7363u && A32(2) >= 2 && A32(3)) {     /* a C++ throw: its object, for the log (an HRESULT is often in it) */
        uint32_t o = MEM32(A32(3) + 4);
        if (o) fprintf(stderr, "[ee] C++ throw, object %08X: %08X %08X %08X %08X %08X\n", o, MEM32(o), MEM32(o + 4), MEM32(o + 8), MEM32(o + 12), MEM32(o + 16));
        if (hle_guest_catching()) { fprintf(stderr, "[ee]   caught by the host's wrapper\n"); hle_guest_throw(); }
    }
    uint32_t a[4] = { A32(0), A32(1), A32(2), A32(3) };
    chain("RaiseException", 4, a);
    RETV(4);
}

/* CreateCursor (hinst, xhot, yhot, w, h, and, xor): the game draws its own
 * cursor, so the stand-in arrow will do */
static void k_CreateCursor(void) {
    uint32_t a[2] = { 0, 32512 };                              /* IDC_ARROW */
    RET(chain("LoadCursorA", 2, a), 7);
}

static void k_CreateIconIndirect(void) {                   /* (iconinfo) */
    uint32_t a[2] = { 0, 32512 };
    RET(chain("LoadCursorA", 2, a), 1);
}
static void k_DestroyCursor(void) { RET(1, 1); }             /* stand-ins: nothing to free */
static void k_LoadIconW(void) {                              /* (hinst, name): an id passes as is */
    uint32_t a[2] = { A32(0), A32(1) };
    if (a[1] >= 0x10000u) a[1] = narrow(a[1]);
    RET(chain("LoadIconA", 2, a), 2);
}
/* CreateDIBitmap (hdc, header, init, bits, info, usage): a DIB section, as
 * every bitmap here is, with the bits copied in on CBM_INIT */
static void k_CreateDIBitmap(void) {
    uint32_t *out = hle_alloc(4);
    uint32_t info = A32(4) ? A32(4) : A32(1);
    uint32_t a[6] = { A32(0), info, A32(5), hle_va(out), 0, 0 };
    uint32_t h = chain("CreateDIBSection", 6, a);
    const uint8_t *bh = APTR(1);
    if (h && (A32(2) & 4) && A32(3) && *out) {                 /* CBM_INIT */
        int32_t w = (int32_t)MEM32(A32(1) + 4), hh = (int32_t)MEM32(A32(1) + 8);
        uint32_t bpp = bh[14] | bh[15] << 8, stride = ((uint32_t)w * bpp + 31) / 32 * 4;
        memcpy(hle_ptr(*out), APTR(3), (size_t)stride * (size_t)(hh < 0 ? -hh : hh));
    }
    RET(h, 6);
}

/* a clip on a window DC: taken as asked */
static void k_IntersectClipRect(void) { RET(2, 5); }         /* SIMPLEREGION */
static void k_GetShortPathNameA(void) {                      /* (long, short, n): the same path */
    size_t len = strlen(ASTR(0));
    if (A32(1) && A32(2) > len) memcpy(APTR(1), ASTR(0), len + 1);
    RET(len + (A32(2) > len ? 0 : 1), 3);
}
static void k_GetKeyboardLayout(void) { RET(0x04070407u, 1); }   /* German */
static void k_GetWindowPlacement(void) {                     /* (hwnd, placement) */
    uint8_t *p = APTR(1);
    memset(p + 4, 0, 40);
    MEM32(A32(1) + 8) = 1;                                     /* SW_SHOWNORMAL */
    MEM32(A32(1) + 36) = 1024, MEM32(A32(1) + 40) = 768;
    RET(1, 2);
}
/* EnumDisplaySettingsA (device, mode, devmode): the modes the game offers */
static void k_EnumDisplaySettingsA(void) {
    static const int m[][2] = { { 800, 600 }, { 1024, 768 }, { 1280, 960 }, { 1280, 1024 }, { 1600, 1200 } };
    uint32_t i = A32(1), d = A32(2);
    int n = (int)(sizeof m / sizeof m[0]) * 2;
    if (i == 0xFFFFFFFFu || i == 0xFFFFFFFEu) i = 3;           /* current, registry: 1024x768x32 */
    if (i >= (uint32_t)n) RET(0, 3);
    MEM32(d + 40) = 0x001C0000u;                               /* dmFields: BITSPERPEL PELSWIDTH PELSHEIGHT */
    MEM32(d + 104) = i & 1 ? 32 : 16;                          /* dmBitsPerPel */
    MEM32(d + 108) = (uint32_t)m[i / 2][0], MEM32(d + 112) = (uint32_t)m[i / 2][1];
    MEM32(d + 120) = 60;                                       /* dmDisplayFrequency */
    RET(1, 3);
}
static void k_ChangeDisplaySettingsA(void) { RET(0, 2); }   /* DISP_CHANGE_SUCCESSFUL: DirectDraw sets the mode */
static void ret0_1(void) { RET(0, 1); }
static void ret0_2(void) { RET(0, 2); }
static void ret0_4(void) { RET(0, 4); }
static void ret0_7(void) { RET(0, 7); }

/* getaddrinfo (node, service, hints, &res): IPv4 answers from the host's
 * resolver, as guest addrinfo (flags, family, socktype, protocol, addrlen,
 * canonname, addr, next) each with its sockaddr_in behind it */
static void k_getaddrinfo(void) {
    struct addrinfo hints = { 0 }, *res = NULL;
    hints.ai_family = AF_INET;
    if (A32(2)) {
        hints.ai_flags = (int)(MEM32(A32(2)) & 0x3u);          /* AI_PASSIVE, AI_CANONNAME */
        hints.ai_socktype = (int)MEM32(A32(2) + 8), hints.ai_protocol = (int)MEM32(A32(2) + 12);
    }
    int r = getaddrinfo(A32(0) ? ASTR(0) : NULL, A32(1) ? ASTR(1) : NULL, &hints, &res);
    if (r) RET(11001u, 4);                                     /* WSAHOST_NOT_FOUND */
    uint32_t head = 0, *link = &head;
    for (struct addrinfo *a = res; a; a = a->ai_next) {
        if (a->ai_family != AF_INET) continue;
        uint8_t *g = hle_alloc(32 + 16);
        uint32_t va = hle_va(g);
        MEM32(va + 0) = 0, MEM32(va + 4) = 2 /* AF_INET */, MEM32(va + 8) = (uint32_t)a->ai_socktype;
        MEM32(va + 12) = (uint32_t)a->ai_protocol, MEM32(va + 16) = 16, MEM32(va + 20) = 0, MEM32(va + 24) = va + 32;
        const struct sockaddr_in *in = (const struct sockaddr_in *)a->ai_addr;
        g[32] = 2, g[33] = 0;                                  /* Windows' sockaddr_in: a 16-bit family */
        memcpy(g + 34, &in->sin_port, 2), memcpy(g + 36, &in->sin_addr, 4);
        *link = va, link = &MEM32(va + 28);
    }
    freeaddrinfo(res);
    MEM32(A32(3)) = head;
    RET(head ? 0u : 11001u, 4);
}
static void k_freeaddrinfo(void) {                           /* (res) */
    for (uint32_t a = A32(0); a; ) { uint32_t next = MEM32(a + 28); hle_free(hle_ptr(a)); a = next; }
    RETV(1);
}
static void ret50_2(void) { RET(50, 2); }                    /* ERROR_NOT_SUPPORTED: no adapter tables */
static void ret50_3(void) { RET(50, 3); }

/* the window DCs handed out: drawing on one later (the game keeps its DC
 * and writes its resource counts with ExtTextOutA) is bracketed too */
#define MAX_WINDC 16
static uint32_t g_windc[MAX_WINDC];
static int is_windc(uint32_t dc) { for (int i = 0; i < MAX_WINDC; i++) if (dc && g_windc[i] == dc) return 1; return 0; }
static void k_GetDC(void) {
    uint32_t a[1] = { A32(0) };
    ee_dx7_gdi_begin();
    uint32_t dc = chain("GetDC", 1, a);
    for (int i = 0; i < MAX_WINDC && !is_windc(dc); i++) if (!g_windc[i]) g_windc[i] = dc;
    RET(dc, 1);
}
static void k_BeginPaint(void) { uint32_t a[2] = { A32(0), A32(1) }; ee_dx7_gdi_begin(); RET(chain("BeginPaint", 2, a), 2); }
static void k_ReleaseDC(void) {
    uint32_t a[2] = { A32(0), A32(1) }, r = chain("ReleaseDC", 2, a);
    for (int i = 0; i < MAX_WINDC; i++) if (g_windc[i] == a[1]) g_windc[i] = 0;
    ee_dx7_gdi_end();
    RET(r, 2);
}
static void k_TextOutA(void) {                               /* (hdc, x, y, str, count) */
    uint32_t a[5] = { A32(0), A32(1), A32(2), A32(3), A32(4) };
    int win = is_windc(a[0]);
    if (win) ee_dx7_gdi_begin();
    uint32_t r = chain("TextOutA", 5, a);
    if (win) ee_dx7_gdi_end();
    RET(r, 5);
}
static void k_EndPaint(void) { uint32_t a[2] = { A32(0), A32(1) }; uint32_t r = chain("EndPaint", 2, a); ee_dx7_gdi_end(); RET(r, 2); }

/* Event tracing (advapi32): never on. NeoEE's Concurrency Runtime looks these
 * up and calls them as Windows 7 has them. */
static void k_RegisterTraceGuidsW(void) { if (A32(7)) MEM32(A32(7)) = 1, MEM32(A32(7) + 4) = 0; RET(0, 8); }   /* (cb, ctx, guid, n, regs, mof, res, &handle64) */
static void ret0_3(void) { RET(0, 3); }

/* RegisterWaitForSingleObject (&wait, object, callback, context, ms, flags):
 * a thread of its own (the pool's, on Windows) waits and calls
 * callback(context, timed_out) each time, once with WT_EXECUTEONLYONCE;
 * UnregisterWait(Ex) stops it at its next wake-up (it waits in slices). */
#define WT_EXECUTEONLYONCE 8u
#define WAIT_TIMEOUT_ 0x102u
#define MAX_RWAIT 64
static struct rwait { uint32_t obj, cb, ctx, ms, flags, tid, period; volatile int used, stop; } g_rwait[MAX_RWAIT];
static void *rwait_thread(void *p) {
    struct rwait *w = p;
    hle_thread_id_adopt(w->tid);
    mach_enter();
    uint32_t waited = 0;
    if (!w->obj) {                                            /* a timer: due, then every period */
        uint32_t next = hle_ticks_ms() + w->ms;
        while (!w->stop) {
            int32_t left = (int32_t)(next - hle_ticks_ms());
            if (left > 0) { hle_block_begin(); usleep((useconds_t)(left > 20 ? 20000 : left * 1000)); hle_block_end(); continue; }
            uint32_t a[2] = { w->ctx, 1 };
            hle_call_guest(w->cb, 2, a);
            if (!w->period || (w->flags & WT_EXECUTEONLYONCE)) break;
            next += w->period;
        }
        mach_leave();
        w->used = 0;
        return NULL;
    }
    while (!w->stop) {
        uint32_t slice = w->ms == 0xFFFFFFFFu || w->ms - waited > 50 ? 50 : w->ms - waited;
        uint32_t r = hle_wait(1, &w->obj, 0, slice);
        if (w->stop) break;
        if (r == WAIT_TIMEOUT_ && (w->ms == 0xFFFFFFFFu || (waited += slice) < w->ms)) continue;
        waited = 0;
        uint32_t a[2] = { w->ctx, r == WAIT_TIMEOUT_ };
        hle_call_guest(w->cb, 2, a);
        if (w->flags & WT_EXECUTEONLYONCE) break;
    }
    mach_leave();
    w->used = 0;
    return NULL;
}
static uint32_t rwait_start(uint32_t obj, uint32_t cb, uint32_t ctx, uint32_t ms, uint32_t period, uint32_t flags) {
    for (int i = 0; i < MAX_RWAIT; i++) {
        struct rwait *w = &g_rwait[i];
        if (w->used) continue;
        w->obj = obj, w->cb = cb, w->ctx = ctx, w->ms = ms, w->period = period, w->flags = flags;
        w->tid = hle_thread_id_new(), w->stop = 0, w->used = 1;
        pthread_t t;
        if (pthread_create(&t, NULL, rwait_thread, w) != 0) { w->used = 0; return 0; }
        pthread_detach(t);
        return 0x7A170000u + (uint32_t)i;
    }
    fprintf(stderr, "[ee] RegisterWaitForSingleObject/CreateTimerQueueTimer: all %d waiters in use\n", MAX_RWAIT);
    hle_set_last_error(8);                                    /* ERROR_NOT_ENOUGH_MEMORY */
    return 0;
}
static void k_RegisterWaitForSingleObject(void) {
    uint32_t h = A32(1) ? rwait_start(A32(1), A32(2), A32(3), A32(4), 0, A32(5)) : 0;
    if (!A32(1)) fprintf(stderr, "[ee] RegisterWaitForSingleObject without an object\n"), hle_set_last_error(6);
    if (h) MEM32(A32(0)) = h;
    RET(h != 0, 6);
}
/* timer queues: one queue (its handle only), each timer a waiter without an object */
static void k_CreateTimerQueue(void) { RET(0x7A160001u, 0); }
static void k_CreateTimerQueueTimer(void) {                  /* (&timer, queue, callback, param, due, period, flags) */
    uint32_t h = rwait_start(0, A32(2), A32(3), A32(4), A32(5), A32(6));
    if (h) MEM32(A32(0)) = h;
    RET(h != 0, 7);
}
static void k_ChangeTimerQueueTimer(void) {                  /* (queue, timer, due, period) */
    uint32_t h = A32(1);
    if (h - 0x7A170000u < MAX_RWAIT) g_rwait[h - 0x7A170000u].period = A32(3);   /* the due time is taken as it was */
    RET(1, 4);
}
static void k_DeleteTimerQueueTimer(void) {                  /* (queue, timer, completion event) */
    if (A32(1) - 0x7A170000u < MAX_RWAIT) g_rwait[A32(1) - 0x7A170000u].stop = 1;
    if (A32(2) && A32(2) != 0xFFFFFFFFu) hle_set_event(A32(2));
    RET(1, 3);
}
static void k_DeleteTimerQueueEx(void) { if (A32(1) && A32(1) != 0xFFFFFFFFu) hle_set_event(A32(1)); RET(1, 2); }
static void rwait_stop(uint32_t h) { if (h - 0x7A170000u < MAX_RWAIT) g_rwait[h - 0x7A170000u].stop = 1; }
static void k_UnregisterWait(void) { rwait_stop(A32(0)); RET(1, 1); }
static void k_UnregisterWaitEx(void) {                        /* (wait, completion event): INVALID_HANDLE_VALUE waits for a running callback */
    rwait_stop(A32(0));
    if (A32(1) && A32(1) != 0xFFFFFFFFu) hle_set_event(A32(1));
    RET(1, 2);
}

/* The Vista thread pool's timers, waits and work items (NeoEE's Concurrency
 * Runtime on Windows 7): each object a thread of its own that sleeps until it
 * is armed (SetThreadpoolTimer/Wait) or given work (SubmitThreadpoolWork), then
 * calls back as the pool would: timer (instance, context, timer), wait
 * (instance, context, wait, result), work (instance, context, work), with no
 * callback instance (0). Handles 0x7A18xxxx. */
enum { TP_TIMER = 1, TP_WAIT, TP_WORK };
#define MAX_TP 128
static struct tp { int kind; uint32_t cb, ctx, tid, obj, period; volatile uint32_t due; volatile int used, stop, armed, work, running; } g_tp[MAX_TP];
static struct tp *tp_of(uint32_t h) { return h - 0x7A180000u < MAX_TP && g_tp[h - 0x7A180000u].used ? &g_tp[h - 0x7A180000u] : NULL; }
static void *tp_thread(void *p) {
    struct tp *t = p;
    uint32_t self = 0x7A180000u + (uint32_t)(t - g_tp);
    hle_thread_id_adopt(t->tid);
    mach_enter();
    while (!t->stop) {
        uint32_t now = hle_ticks_ms();
        if (t->kind == TP_TIMER && t->armed && (int32_t)(now - t->due) >= 0) {
            if (t->period) t->due = now + t->period; else t->armed = 0;
            uint32_t a[3] = { 0, t->ctx, self };
            t->running = 1, hle_call_guest(t->cb, 3, a), t->running = 0;
            continue;
        }
        if (t->kind == TP_WAIT && t->armed) {
            int32_t left = t->due ? (int32_t)(t->due - now) : 20;
            uint32_t r = hle_wait(1, &t->obj, 0, left < 0 ? 0 : left > 20 ? 20 : (uint32_t)left);
            if (r == WAIT_TIMEOUT_ && (!t->due || (int32_t)(t->due - hle_ticks_ms()) > 0)) continue;
            t->armed = 0;
            uint32_t a[4] = { 0, t->ctx, self, r == WAIT_TIMEOUT_ ? WAIT_TIMEOUT_ : 0 };
            t->running = 1, hle_call_guest(t->cb, 4, a), t->running = 0;
            continue;
        }
        if (t->kind == TP_WORK && t->work > 0) {
            __sync_fetch_and_sub(&t->work, 1);
            uint32_t a[3] = { 0, t->ctx, self };
            t->running = 1, hle_call_guest(t->cb, 3, a), t->running = 0;
            continue;
        }
        hle_block_begin(); usleep(2000); hle_block_end();
    }
    mach_leave();
    t->used = 0;
    return NULL;
}
static uint32_t tp_new(int kind, uint32_t cb, uint32_t ctx) {
    for (int i = 0; i < MAX_TP; i++) {
        struct tp *t = &g_tp[i];
        if (t->used) continue;
        memset(t, 0, sizeof *t);
        t->kind = kind, t->cb = cb, t->ctx = ctx, t->tid = hle_thread_id_new(), t->used = 1;
        pthread_t th;
        if (pthread_create(&th, NULL, tp_thread, t) != 0) { t->used = 0; break; }
        pthread_detach(th);
        return 0x7A180000u + (uint32_t)i;
    }
    hle_set_last_error(8);
    return 0;
}
/* a FILETIME due time: negative relative (100 ns), positive absolute (from 1601) */
static uint32_t tp_due(uint32_t ft) {
    int64_t v;
    memcpy(&v, hle_ptr(ft), 8);
    if (v < 0) return hle_ticks_ms() + (uint32_t)(-v / 10000);
    int64_t unix100 = v - 116444736000000000LL;
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    int64_t now100 = (int64_t)ts.tv_sec * 10000000 + ts.tv_nsec / 100;
    int64_t ms = (unix100 - now100) / 10000;
    return hle_ticks_ms() + (uint32_t)(ms > 0 ? ms : 0);
}
static void k_CreateThreadpoolTimer(void) { RET(tp_new(TP_TIMER, A32(0), A32(1)), 3); }
static void k_CreateThreadpoolWait(void) { RET(tp_new(TP_WAIT, A32(0), A32(1)), 3); }
static void k_CreateThreadpoolWork(void) { RET(tp_new(TP_WORK, A32(0), A32(1)), 3); }
static void k_SetThreadpoolTimer(void) {                     /* (timer, &due or NULL, period, window) */
    struct tp *t = tp_of(A32(0));
    if (t) {
        if (!A32(1)) t->armed = 0;
        else t->period = A32(2), t->due = tp_due(A32(1)), t->armed = 1;
    }
    RETV(4);
}
static void k_SetThreadpoolWait(void) {                      /* (wait, handle or NULL, &timeout or NULL) */
    struct tp *t = tp_of(A32(0));
    if (t) {
        if (!A32(1)) t->armed = 0;
        else t->obj = A32(1), t->due = A32(2) ? tp_due(A32(2)) : 0, t->armed = 1;
    }
    RETV(3);
}
static void k_SubmitThreadpoolWork(void) { struct tp *t = tp_of(A32(0)); if (t) __sync_fetch_and_add(&t->work, 1); RETV(1); }
static void tp_drain(struct tp *t, int cancel) {             /* WaitFor...Callbacks: until none is running (and, unless cancelled, none pending) */
    if (cancel) t->armed = 0, t->work = 0;
    while (t->running || (!cancel && t->work > 0)) { hle_block_begin(); usleep(1000); hle_block_end(); }
}
static void k_WaitForThreadpoolCallbacks(void) { struct tp *t = tp_of(A32(0)); if (t) tp_drain(t, A32(1) != 0); RETV(2); }
static void k_CloseThreadpoolObject(void) { struct tp *t = tp_of(A32(0)); if (t) t->armed = 0, t->work = 0, t->stop = 1; RETV(1); }
static void k_IsThreadpoolTimerSet(void) { struct tp *t = tp_of(A32(0)); RET(t && t->armed, 1); }
static void k_FreeLibraryWhenCallbackReturns(void) { RETV(2); }   /* nothing is unloaded */

/* ---- the rest: answers that say "not there" ---- */
static void k_GetProfileStringA(void) {                      /* (app, key, default, buf, size): win.ini is empty */
    const char *def = A32(2) ? ASTR(2) : "";
    uint32_t n = A32(4);
    if (!n) RET(0, 5);
    size_t len = strlen(def);
    if (len >= n) len = n - 1;
    memcpy(APTR(3), def, len), ((char *)APTR(3))[len] = 0;
    RET(len, 5);
}
#define MMSYSERR_NODRIVER 6u
static void mm_nodriver1(void) { RET(MMSYSERR_NODRIVER, 1); }
static void mm_nodriver2(void) { RET(MMSYSERR_NODRIVER, 2); }
static void mm_nodriver3(void) { RET(MMSYSERR_NODRIVER, 3); }
static void mm_nodriver5(void) { RET(MMSYSERR_NODRIVER, 5); }
static void mm_mciSendCommandA(void) { RET(275u, 4); }       /* MCIERR_DEVICE_NOT_INSTALLED-ish: no CD audio */
static void u_GetWindowThreadProcessId(void) { if (A32(1)) MEM32(A32(1)) = 1; RET(1, 2); }

/* ---- msvcp60 (sxlrt233) ---- */
static void p_Lockit_assign(void) { RET(g_ecx, 1); }          /* std::_Lockit::operator=: it holds nothing */

const win32hle_shim ee_shims[] = {
    { "GetProcAddress",                         ee_GetProcAddress },
    { "LoadStringA",                            k_LoadStringA_tr },
    { "LoadLibraryA",                           ee_LoadLibraryA },
    { "LoadLibraryExA",                         ee_LoadLibraryExA },
    { "FreeLibrary",                            ee_FreeLibrary },
    { "LoadLibraryW",                           k_LoadLibraryW },
    { "LoadLibraryExW",                         k_LoadLibraryExW },
    { "GetModuleHandleW",                       k_GetModuleHandleW },
    { "GetModuleHandleExW",                     k_GetModuleHandleExW },
    { "EncodePointer",                          k_EncodePointer },
    { "DecodePointer",                          k_EncodePointer },
    { "InitializeCriticalSectionAndSpinCount",  k_InitializeCriticalSectionAndSpinCount },
    { "InitializeCriticalSectionEx",            k_InitializeCriticalSectionEx },
    { "InitializeSListHead",                    k_InitializeSListHead },
    { "InterlockedPushEntrySList",              k_InterlockedPushEntrySList },
    { "InterlockedPopEntrySList",               k_InterlockedPopEntrySList },
    { "InterlockedFlushSList",                  k_InterlockedFlushSList },
    { "QueryDepthSList",                        k_QueryDepthSList },
    { "GetStartupInfoW",                        k_GetStartupInfoW },
    { "GetVersionExW",                          k_GetVersionExW },
    { "GetNumaHighestNodeNumber",               k_GetNumaHighestNodeNumber },
    { "GetLogicalProcessorInformation",         k_GetLogicalProcessorInformation },
    { "SwitchToThread",                         k_SwitchToThread },
    { "GetThreadGroupAffinity",                 k_GetThreadGroupAffinity },
    { "SetThreadGroupAffinity",                 k_SetThreadGroupAffinity },
    { "GetCurrentProcessorNumberEx",            k_GetCurrentProcessorNumberEx },
    { "GetLogicalProcessorInformationEx",       k_GetLogicalProcessorInformationEx },
    { "CreateEventW",                           k_CreateEventW },
    { "CreateEventExW",                         k_CreateEventExW },
    { "CreateSemaphoreW",                       k_CreateSemaphoreW },
    { "CreateSemaphoreExW",                     k_CreateSemaphoreExW },
    { "FlushProcessWriteBuffers",               k_FlushProcessWriteBuffers },
    { "GetTickCount64",                         k_GetTickCount64 },
    { "SetFilePointerEx",                       k_SetFilePointerEx },
    { "FindFirstFileExA",                       k_FindFirstFileExA },
    { "GetFileAttributesExA",                   k_GetFileAttributesExA },
    { "IsProcessorFeaturePresent",              k_IsProcessorFeaturePresent },
    { "EnumResourceNamesA",                     k_EnumResourceNamesA },
    { "EnumResourceLanguagesA",                 k_EnumResourceLanguagesA },
    { "DirectInputCreateA",                     di_DirectInputCreateA },
    { "ExtTextOutA",                            g_ExtTextOutA },
    { "TextOutW",                               g_TextOutW },
    { "GetTextExtentPoint32W",                  g_GetTextExtentPoint32W },
    { "GetCharWidthW",                          g_GetCharWidthW },
    { "RaiseException",                         k_RaiseException },
    { "GetProfileStringA",                      k_GetProfileStringA },
    { "CreateCursor",                           k_CreateCursor },
    { "GetDC",                                  k_GetDC },
    { "BeginPaint",                             k_BeginPaint },
    { "ReleaseDC",                              k_ReleaseDC },
    { "TextOutA",                               k_TextOutA },
    { "EndPaint",                               k_EndPaint },
    { "CreateIconIndirect",                     k_CreateIconIndirect },
    { "DestroyCursor",                          k_DestroyCursor },
    { "DestroyIcon",                            k_DestroyCursor },
    { "LoadIconW",                              k_LoadIconW },
    { "CreateDIBitmap",                         k_CreateDIBitmap },
    { "IntersectClipRect",                      k_IntersectClipRect },
    { "GetDIBits",                              ret0_7 },
    { "ImmGetCompositionStringW",               ret0_4 },
    { "GetShortPathNameA",                      k_GetShortPathNameA },
    { "GetKeyboardLayout",                      k_GetKeyboardLayout },
    { "GetWindowPlacement",                     k_GetWindowPlacement },
    { "EnumDisplaySettingsA",                   k_EnumDisplaySettingsA },
    { "ChangeDisplaySettingsA",                 k_ChangeDisplaySettingsA },
    { "UnregisterClassA",                       ret1_2 },
    { "VirtualQueryEx",                         ret0_4 },
    { "GetThreadContext",                       ret0_2 },
    { "getaddrinfo",                            k_getaddrinfo },
    { "RegisterWaitForSingleObject",            k_RegisterWaitForSingleObject },
    { "UnregisterWait",                         k_UnregisterWait },
    { "UnregisterWaitEx",                       k_UnregisterWaitEx },
    { "CreateTimerQueue",                       k_CreateTimerQueue },
    { "CreateThreadpoolTimer",                  k_CreateThreadpoolTimer },
    { "CreateThreadpoolWait",                   k_CreateThreadpoolWait },
    { "CreateThreadpoolWork",                   k_CreateThreadpoolWork },
    { "SetThreadpoolTimer",                     k_SetThreadpoolTimer },
    { "SetThreadpoolWait",                      k_SetThreadpoolWait },
    { "SubmitThreadpoolWork",                   k_SubmitThreadpoolWork },
    { "WaitForThreadpoolTimerCallbacks",        k_WaitForThreadpoolCallbacks },
    { "WaitForThreadpoolWaitCallbacks",         k_WaitForThreadpoolCallbacks },
    { "WaitForThreadpoolWorkCallbacks",         k_WaitForThreadpoolCallbacks },
    { "CloseThreadpoolTimer",                   k_CloseThreadpoolObject },
    { "CloseThreadpoolWait",                    k_CloseThreadpoolObject },
    { "CloseThreadpoolWork",                    k_CloseThreadpoolObject },
    { "IsThreadpoolTimerSet",                   k_IsThreadpoolTimerSet },
    { "FreeLibraryWhenCallbackReturns",         k_FreeLibraryWhenCallbackReturns },
    { "CreateTimerQueueTimer",                  k_CreateTimerQueueTimer },
    { "ChangeTimerQueueTimer",                  k_ChangeTimerQueueTimer },
    { "DeleteTimerQueueTimer",                  k_DeleteTimerQueueTimer },
    { "DeleteTimerQueueEx",                     k_DeleteTimerQueueEx },
    { "RegisterTraceGuidsW",                    k_RegisterTraceGuidsW },
    { "UnregisterTraceGuids",                   ret0_2 },                  /* (handle64) */
    { "GetTraceLoggerHandle",                   ret0_1 },                  /* (buffer): none, last error set below */
    { "GetTraceEnableLevel",                    ret0_2 },                  /* (handle64) */
    { "GetTraceEnableFlags",                    ret0_2 },
    { "TraceEvent",                             ret0_3 },                  /* (handle64, header) */
    { "freeaddrinfo",                           k_freeaddrinfo },
    { "GetAdaptersInfo",                        ret50_2 },
    { "GetIpAddrTable",                         ret50_3 },
    { "GetBestRoute",                           ret50_3 },
    { "midiOutOpen",                            mm_nodriver5 },
    { "midiOutClose",                           mm_nodriver1 },
    { "midiOutReset",                           mm_nodriver1 },
    { "midiOutShortMsg",                        mm_nodriver2 },
    { "midiOutLongMsg",                         mm_nodriver3 },
    { "midiOutPrepareHeader",                   mm_nodriver3 },
    { "midiOutUnprepareHeader",                 mm_nodriver3 },
    { "auxGetNumDevs",                          ret0_0 },
    { "auxGetDevCapsA",                         mm_nodriver3 },
    { "auxGetVolume",                           mm_nodriver2 },
    { "auxSetVolume",                           mm_nodriver2 },
    { "mixerGetDevCapsA",                       mm_nodriver3 },
    { "mixerGetNumDevs",                        ret0_0 },
    { "mixerOpen",                              mm_nodriver5 },
    { "mciSendCommandA",                        mm_mciSendCommandA },
    { "GetWindowThreadProcessId",               u_GetWindowThreadProcessId },
    { "GetClassLongA",                          ret0_2 },
    { "IsClipboardFormatAvailable",             ret0_1 },
    { "GetThreadTimes",                         k_GetThreadTimes },
    { "IsDebuggerPresent",                      ret0_0 },
    { "AreFileApisANSI",                        ret1_0 },
    { "SetThreadAffinityMask",                  ret1_2 },
    { "GetCurrentProcessorNumber",              ret0_0 },
    { "??4_Lockit@std@@QAEAAV01@ABV01@@Z",      p_Lockit_assign },
    { 0, 0 }
};
