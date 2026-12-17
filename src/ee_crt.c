/*
 * ee_crt.c - the C runtime the game's images import (msvcrt.dll, and
 * msvcp60.dll's 17 for sxlrt233), answered natively. Before, the lift of
 * msvcr71/msvcp71 from Emergency 4 stood in for them; neither may ship, and
 * nobody has Emergency 4. Together with ee_fastcrt.c (printf, strings, math,
 * number parsing, as since November) this is every import the base game and
 * The Art of Conquest make (main.c resolve_in(): fastcrt first, then here).
 * neoee.dll and dreXmod.dll carry a static MSVC 14 CRT of their own.
 *
 * What it keeps of Microsoft's: the layouts the guest sees (FILE and _iob,
 * whose _flag feof()/ferror() read inline, struct tm, struct _stat, lconv,
 * the RTTI records __RTDynamicCast walks, std::exception), the rules (text
 * mode turns \r\n into \n and stops at Ctrl-Z, rand's LCG per thread, the
 * abstract _controlfp bits), and the calling conventions (cdecl, thiscall for
 * the C++ members, stdcall for _CxxThrowException and __CxxLongjmpUnwind).
 * Everything is written here from those specifications; no Microsoft or Wine
 * code. Guest SEH/C++ unwinding is not here, as it was not with the lifted
 * msvcr71 (win32hle has none): a throw goes to RaiseException (ee_shims.c),
 * the frame handlers are never asked, longjmp ends the run with a message.
 *
 * Locale: "C" until setlocale. A language win32hle could serve (code page
 * 1252: English, German, French, ...) gives the Windows-1252 character
 * classes, as on Windows; others fail and leave "C". The multibyte code page
 * is 1252 (single byte, win32hle's GetACP), conversions are Latin-1.
 *
 * Files: host stdio in binary under the guest's FILE, paths through
 * hle_host_path / hle_host_path_for_write (drives, case, the user overlay),
 * as CreateFileA does.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <ctype.h>
#include <math.h>
#include <time.h>
#include <errno.h>
#include <sys/stat.h>
#include <utime.h>
#include "win32hle.h"

size_t ee_guest_vformat(char *out, size_t cap, const char *fmt, uint32_t args);   /* ee_fastcrt.c */

/* ---- helpers ---- */
static uint32_t gmalloc(uint32_t n, int zero) { void *p = hle_heap_alloc(n ? n : 1, zero); return p ? hle_va(p) : 0; }
static void gfree(uint32_t va) { if (va && hle_heap_ok(hle_ptr(va))) hle_heap_free(hle_ptr(va)); }
static uint32_t gstrdup(const char *s) { uint32_t n = (uint32_t)strlen(s) + 1, va = gmalloc(n, 0); if (va) memcpy(hle_ptr(va), s, n); return va; }
static uint32_t api(const char *name, int n, const uint32_t *a) { return hle_call_guest(hle_resolve(name), n, a); }
static int trace(void) { static int on = -1; if (on < 0) on = getenv("EE_CRTTRACE") != NULL; return on; }

/* errno, rand's seed, strtok's place, gmtime's and asctime's buffers: per thread (guest threads are host threads) */
static __thread uint32_t t_errno, t_tm, t_asc, t_strtok;
static __thread uint32_t t_seed = 1;
static uint32_t errno_va(void) { if (!t_errno) t_errno = gmalloc(4, 1); return t_errno; }
static void set_errno(int e) { MEM32(errno_va()) = (uint32_t)e; }

/* ---- data the guest imports ---- */
#define NIOB 20                                    /* _IOB_ENTRIES, FILE is 32 bytes */
static uint32_t g_iob, g_acmdln, g_mbcurmax, g_adjust_fdiv, g_timezone, g_fmode, g_commode;
static uint32_t g_argc, g_argv, g_envp, g_badcast_vt, g_lockit_cs, g_lconv;
static uint32_t g_newh;                            /* _set_new_handler */
static int g_inited;
static void crt_init(void);

/* ---- character classes ---- */
enum { UP = 1, LO = 2, DI = 4, SP = 8, PU = 0x10, CT = 0x20, BL = 0x40, HX = 0x80, AL = 0x100 };
static uint16_t g_ct_c[256], g_ct_1252[256], g_ct_l1[256];
static const uint16_t *g_ctype = g_ct_c;          /* LC_CTYPE's */
static uint16_t ct1252(int c) {                    /* as win32hle's GetStringTypeA (kernel32_crt.c) */
    uint16_t t = 0;
    if (c < 0x20 || c == 0x7F) t |= CT;
    if (c == ' ' || c == '\t') t |= BL;
    if ((c >= 9 && c <= 13) || c == ' ') t |= SP;
    if (c >= '0' && c <= '9') t |= DI | HX;
    if ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) t |= HX;
    if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7) || c == 0x8A || c == 0x8C || c == 0x8E || c == 0x9F)
        t |= UP | AL;
    else if ((c >= 'a' && c <= 'z') || (c >= 0xDF && c != 0xF7) || c == 0x9A || c == 0x9C || c == 0x9E || c == 0x83 || c == 0xAA || c == 0xB5 || c == 0xBA)
        t |= LO | AL;
    else if (c > 0x20 && c != 0x7F && !(t & DI) && c != 0x81 && c != 0x8D && c != 0x8F && c != 0x90 && c != 0x9D)
        t |= PU;
    if (c == 0xA0) t = SP | BL;
    return t;
}
static void ctype_init(void) {
    for (int c = 0; c < 256; c++) {
        g_ct_1252[c] = ct1252(c);
        g_ct_c[c] = c < 128 ? g_ct_1252[c] : 0;
        /* Unicode's Latin-1 for the wide classes (iswctype): C1 controls, no 1252 letters at 0x80-0x9F */
        g_ct_l1[c] = c < 128 ? g_ct_1252[c] : c < 0xA0 ? CT : g_ct_1252[c];
    }
}
static int lower1252(int c) {
    if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7)) return c + 32;
    if (c == 0x8A || c == 0x8C || c == 0x8E) return c + 16;
    if (c == 0x9F) return 0xFF;
    return c;
}
static int upper1252(int c) {
    if ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7)) return c - 32;
    if (c == 0x9A || c == 0x9C || c == 0x9E) return c - 16;
    if (c == 0xFF) return 0x9F;
    return c;
}
static int ct_is(int c, int mask) { return c >= 0 && c < 256 ? g_ctype[c] & mask : c < -1 && c >= -128 ? g_ctype[c & 0xFF] & mask : 0; }
static void c_isalpha(void)  { RET(ct_is((int)A32(0), AL | UP | LO), 0); }
static void c_isalnum(void)  { RET(ct_is((int)A32(0), AL | UP | LO | DI), 0); }
static void c_isdigit(void)  { RET(ct_is((int)A32(0), DI), 0); }
static void c_isspace(void)  { RET(ct_is((int)A32(0), SP), 0); }
static void c_isxdigit(void) { RET(ct_is((int)A32(0), HX), 0); }
static void c_iswctype(void) { uint32_t w = A32(0) & 0xFFFF, m = A32(1) & 0xFFFF; RET(w < 256 ? g_ct_l1[w] & m : 0, 0); }
static int clower(int c) { return g_ctype == g_ct_c ? (c >= 'A' && c <= 'Z' ? c + 32 : c) : lower1252(c); }
static int cupper(int c) { return g_ctype == g_ct_c ? (c >= 'a' && c <= 'z' ? c - 32 : c) : upper1252(c); }
static void c_towlower(void) {
    uint32_t w = A32(0) & 0xFFFF;
    if (w < 128 || (g_ctype != g_ct_c && w < 256)) w = (w >= 'A' && w <= 'Z') || (w >= 0xC0 && w <= 0xDE && w != 0xD7) ? w + 32 : w;
    RET(w, 0);
}
static void c_towupper(void) {
    uint32_t w = A32(0) & 0xFFFF;
    if (w < 128 || (g_ctype != g_ct_c && w < 256)) w = (w >= 'a' && w <= 'z') || (w >= 0xE0 && w <= 0xFE && w != 0xF7) ? w - 32 : w;
    RET(w, 0);
}

/* ---- locale ---- */
enum { LC_ALL_, LC_COLLATE_, LC_CTYPE_, LC_MONETARY_, LC_NUMERIC_, LC_TIME_, NCAT };
static char g_lc[NCAT][96] = { "C", "C", "C", "C", "C", "C" };
static uint32_t g_lc_id[NCAT];                     /* the LCID (0: "C"), what msvcp60's _Hand is */
static uint32_t g_lc_buf;                          /* setlocale's answer, guest */
static const struct { const char *name, *full, *abbr; uint32_t lcid; } k_langs[] = {   /* code page 1252 */
    { "english", "English_United States", "enu", 0x409 }, { "american", "English_United States", "usa", 0x409 },
    { "german", "German_Germany", "deu", 0x407 },        { "french", "French_France", "fra", 0x40C },
    { "spanish", "Spanish_Spain", "esp", 0xC0A },        { "italian", "Italian_Italy", "ita", 0x410 },
    { "dutch", "Dutch_Netherlands", "nld", 0x413 },      { "portuguese", "Portuguese_Brazil", "ptb", 0x416 },
    { "swedish", "Swedish_Sweden", "sve", 0x41D },       { "danish", "Danish_Denmark", "dan", 0x406 },
    { "norwegian", "Norwegian (Bokmal)_Norway", "nor", 0x414 }, { "finnish", "Finnish_Finland", "fin", 0x40B },
    { "icelandic", "Icelandic_Iceland", "isl", 0x40F },  { "english-uk", "English_United Kingdom", "eng", 0x809 },
};
/* one category's name for a locale string; 0 when it is not one we serve */
static int locale_parse(const char *s, char *out, size_t n, uint32_t *lcid) {
    if (!strcmp(s, "C")) { snprintf(out, n, "C"); *lcid = 0; return 1; }
    if (!*s) s = "English_United States.1252";     /* the user's default: win32hle's 0x409 */
    char lang[64];
    size_t k = strcspn(s, "_.");
    snprintf(lang, sizeof lang, "%.*s", (int)(k < sizeof lang ? k : sizeof lang - 1), s);
    const char *dot = strchr(s, '.');
    if (dot && strcmp(dot + 1, "1252") && strcasecmp(dot + 1, "ACP")) return 0;
    for (size_t i = 0; i < sizeof k_langs / sizeof *k_langs; i++)
        if (!strcasecmp(lang, k_langs[i].name) || !strcasecmp(lang, k_langs[i].abbr) ||
            !strncasecmp(s, k_langs[i].full, strlen(k_langs[i].full))) {
            snprintf(out, n, "%s.1252", k_langs[i].full);
            *lcid = k_langs[i].lcid;
            return 1;
        }
    return 0;
}
static void locale_apply(void) { g_ctype = g_lc_id[LC_CTYPE_] ? g_ct_1252 : g_ct_c; }
static const char *locale_all(char *buf, size_t n) {
    int same = 1;
    for (int c = 2; c < NCAT; c++) same &= !strcmp(g_lc[c], g_lc[1]);
    if (same) { snprintf(buf, n, "%s", g_lc[1]); return buf; }
    snprintf(buf, n, "LC_COLLATE=%s;LC_CTYPE=%s;LC_MONETARY=%s;LC_NUMERIC=%s;LC_TIME=%s", g_lc[1], g_lc[2], g_lc[3], g_lc[4], g_lc[5]);
    return buf;
}
static void c_setlocale(void) {                    /* (category, locale) */
    int cat = (int)A32(0);
    const char *loc = ASTR(1);
    char all[512];
    if (!g_lc_buf) g_lc_buf = gmalloc(512, 1);
    if (cat < 0 || cat >= NCAT) RET(0, 0);
    if (loc) {
        if (cat == LC_ALL_ && !strncmp(loc, "LC_", 3)) {   /* a composite, as setlocale(LC_ALL, NULL) gives it */
            static const char *k_names[] = { 0, "LC_COLLATE=", "LC_CTYPE=", "LC_MONETARY=", "LC_NUMERIC=", "LC_TIME=" };
            for (int c = 1; c < NCAT; c++) {
                const char *p = strstr(loc, k_names[c]);
                if (!p) continue;
                char one[96];
                p += strlen(k_names[c]);
                snprintf(one, sizeof one, "%.*s", (int)strcspn(p, ";"), p);
                if (!locale_parse(one, g_lc[c], sizeof g_lc[c], &g_lc_id[c])) RET(0, 0);
            }
        } else {
            char name[96];
            uint32_t id;
            if (!locale_parse(loc, name, sizeof name, &id)) {
                if (trace() || cat == LC_ALL_) fprintf(stderr, "[crt] setlocale(%d, \"%s\"): not served, stays\n", cat, loc);
                RET(0, 0);
            }
            for (int c = cat == LC_ALL_ ? 1 : cat; c <= (cat == LC_ALL_ ? NCAT - 1 : cat); c++)
                snprintf(g_lc[c], sizeof g_lc[c], "%s", name), g_lc_id[c] = id;
        }
        locale_apply();
        if (trace()) fprintf(stderr, "[crt] setlocale(%d, \"%s\") -> %s\n", cat, loc, locale_all(all, sizeof all));
    }
    snprintf((char *)hle_ptr(g_lc_buf), 512, "%s", cat == LC_ALL_ ? locale_all(all, sizeof all) : g_lc[cat]);
    RET(g_lc_buf, 0);
}
static void c_localeconv(void) { RET(g_lconv, 0); }

/* ---- heap, new/delete ---- */
static void c_malloc(void)  { uint32_t va = gmalloc(A32(0), 0); if (!va) set_errno(ENOMEM); RET(va, 0); }
static void c_calloc(void) {
    uint64_t n = (uint64_t)A32(0) * A32(1);
    uint32_t va = n <= 0xFFFFFFE0u ? gmalloc((uint32_t)n, 1) : 0;
    if (!va) set_errno(ENOMEM);
    RET(va, 0);
}
/* free/delete are void, but code reads their eax: AoC's sound start-up (EE-AOC.exe 0x543557) returns
 * "bool" as whatever an FSFileSpec destructor left there, i.e. its operator delete's. msvcr71's free
 * ends with HeapFree's result (1), and NULL returns at once with eax 0: the same here. */
static void c_free(void) { uint32_t p = A32(0); gfree(p); RET(p ? 1 : 0, 0); }
static void c_realloc(void) {                      /* (p, n): NULL p mallocs, 0 n frees */
    uint32_t p = A32(0), n = A32(1);
    if (!p) RET(gmalloc(n, 0), 0);
    if (!n) { gfree(p); RET(0, 0); }
    if (!hle_heap_ok(hle_ptr(p))) {                /* not ours: copy what we can (the old size is not known) */
        fprintf(stderr, "[crt] realloc of a block the heap did not hand out: %08X\n", p);
        RET(0, 0);
    }
    void *q = hle_heap_realloc(hle_ptr(p), n, 0);
    if (!q) set_errno(ENOMEM);
    RET(q ? hle_va(q) : 0, 0);
}
static int call_newh(uint32_t n) { if (!g_newh) return 0; uint32_t a[1] = { n }; return (int)hle_call_guest(g_newh, 1, a); }
static void c_new(void) {                          /* operator new(size): the new handler until it gives up */
    uint32_t n = A32(0), va;
    while (!(va = gmalloc(n, 0)) && call_newh(n)) {}
    RET(va, 0);
}
static void c_callnewh(void) { RET(call_newh(A32(0)) ? 1 : 0, 0); }
static void c_set_new_handler(void) { uint32_t old = g_newh; g_newh = A32(0); RET(old, 0); }

/* ---- process: startup, exit ---- */
#define MAXONEXIT 1024
static uint32_t g_onexit[MAXONEXIT];
static int g_nonexit, g_exiting;
static void flush_all(void);
static void c_initterm(void) {                     /* (begin, end): every non-NULL function pointer between */
    uint32_t none[1];
    for (uint32_t p = A32(0), e = A32(1); p < e; p += 4)
        if (MEM32(p)) hle_call_guest(MEM32(p), 0, none);
    RET(0, 0);
}
static void c_onexit(void) {
    uint32_t f = A32(0);
    if (g_nonexit >= MAXONEXIT) RET(0, 0);
    g_onexit[g_nonexit++] = f;
    RET(f, 0);
}
static void c_dllonexit(void) {                    /* (func, &begin, &end): a DLL's own table, grown as it fills */
    uint32_t f = A32(0), pb = A32(1), pe = A32(2), b = MEM32(pb), e = MEM32(pe);
    uint32_t used = e - b, cap = b && hle_heap_ok(hle_ptr(b)) ? hle_heap_size(hle_ptr(b)) & ~3u : used;
    if (!b || used + 4 > cap) {
        void *q = b && hle_heap_ok(hle_ptr(b)) ? hle_heap_realloc(hle_ptr(b), cap + (cap > 64 ? cap : 64), 0)
                                                 : hle_heap_alloc(used + 64, 0);
        if (!q) RET(0, 0);
        if (b && !hle_heap_ok(hle_ptr(b))) memcpy(q, hle_ptr(b), used);
        b = hle_va(q), e = b + used;
        MEM32(pb) = b;
    }
    MEM32(e) = f;
    MEM32(pe) = e + 4;
    RET(f, 0);
}
static void do_exit(uint32_t code, int run) {
    if (run && !g_exiting++) {
        uint32_t none[1];
        while (g_nonexit > 0) hle_call_guest(g_onexit[--g_nonexit], 0, none);   /* last registered first */
        flush_all();
    }
    uint32_t a[1] = { code };
    api("ExitProcess", 1, a);
    hle_exit((int)code);
}
static void c_exit(void)  { do_exit(A32(0), 1); }
static void c__exit(void) { do_exit(A32(0), 0); }
static void c_abort(void) {
    fprintf(stderr, "[crt] abort(): This application has requested the Runtime to terminate it in an unusual way.\n");
    do_exit(3, 0);
}
static void c_purecall(void) { fprintf(stderr, "[crt] R6025 pure virtual function call (from 0x%08X)\n", MEM32(g_esp)); do_exit(255, 0); }
static void c_terminate(void) { fprintf(stderr, "[crt] terminate()\n"); c_abort(); }
static void c_set_app_type(void) { RET(0, 0); }
static void c_setusermatherr(void) { RET(0, 0); }
static void c_p_fmode(void) { RET(g_fmode, 0); }
static void c_p_commode(void) { RET(g_commode, 0); }
static void c_getmainargs(void) {                  /* (&argc, &argv, &envp, dowildcard, &startinfo) */
    if (A32(0)) MEM32(A32(0)) = g_argc;
    if (A32(1)) MEM32(A32(1)) = g_argv;
    if (A32(2)) MEM32(A32(2)) = g_envp;
    RET(0, 0);
}
static void c_getenv(void) {                       /* case-insensitive, as Windows' environment */
    const char *n = ASTR(0);
    size_t k = n ? strlen(n) : 0;
    for (uint32_t p = g_envp; k && MEM32(p); p += 4) {
        const char *e = (const char *)hle_ptr(MEM32(p));
        if (!strncasecmp(e, n, k) && e[k] == '=') RET(MEM32(p) + (uint32_t)k + 1, 0);
    }
    RET(0, 0);
}
static void c_errno(void) { RET(errno_va(), 0); }

/* x87 control word <-> _controlfp's abstract bits (_EM_*, _RC_*, _PC_*, _IC_*) */
static uint32_t cw_abs(uint16_t cw) {
    uint32_t a = 0;
    if (cw & 1) a |= 0x10;                         /* IM -> _EM_INVALID */
    if (cw & 2) a |= 0x80000;                      /* DM -> _EM_DENORMAL */
    if (cw & 4) a |= 0x8;                          /* ZM -> _EM_ZERODIVIDE */
    if (cw & 8) a |= 0x4;                          /* OM -> _EM_OVERFLOW */
    if (cw & 0x10) a |= 0x2;                       /* UM -> _EM_UNDERFLOW */
    if (cw & 0x20) a |= 0x1;                       /* PM -> _EM_INEXACT */
    a |= (uint32_t)((cw >> 10) & 3) << 8;          /* RC: near 0, down 0x100, up 0x200, chop 0x300 */
    switch ((cw >> 8) & 3) { case 0: a |= 0x20000; break; case 2: a |= 0x10000; break; default: break; }   /* _PC_24/_PC_53/_PC_64 */
    if (cw & 0x1000) a |= 0x40000;                 /* _IC_AFFINE */
    return a;
}
static uint16_t abs_cw(uint32_t a, uint16_t old) {
    uint16_t cw = old & 0xE0C0;                     /* reserved bits as they were */
    if (a & 0x10) cw |= 1;
    if (a & 0x80000) cw |= 2;
    if (a & 0x8) cw |= 4;
    if (a & 0x4) cw |= 8;
    if (a & 0x2) cw |= 0x10;
    if (a & 0x1) cw |= 0x20;
    cw |= (uint16_t)(((a >> 8) & 3) << 10);
    cw |= (a & 0x20000) ? 0 : (a & 0x10000) ? 0x200 : 0x300;
    if (a & 0x40000) cw |= 0x1000;
    return cw;
}
static void c_controlfp(void) {                    /* (new, mask): _EM_DENORMAL stays as it is */
    uint32_t mask = A32(1) & ~0x80000u, cur = cw_abs(g_fpu_cw);
    uint32_t a = (cur & ~mask) | (A32(0) & mask);
    g_fpu_cw = abs_cw(a, g_fpu_cw);
    RET(cw_abs(g_fpu_cw), 0);
}
static void c_finite(void) { double d; memcpy(&d, hle_ptr(g_esp + 4), 8); RET(isfinite(d) ? 1 : 0, 0); }

/* ---- threads ---- */
static void c_beginthreadex(void) {                /* (security, stack, start, arg, flags, &tid): CreateThread's */
    uint32_t m = hle_scratch_mark(), tid = A32(5) ? A32(5) : hle_scratch(4);
    uint32_t a[6] = { A32(0), A32(1), A32(2), A32(3), A32(4), tid };
    uint32_t h = api("CreateThread", 6, a);
    hle_scratch_release(m);
    if (!h) set_errno(EAGAIN);
    RET(h, 0);
}
static void c_endthreadex(void) { uint32_t a[1] = { A32(0) }; api("ExitThread", 1, a); RET(0, 0); }

/* ---- rand: Microsoft's LCG, per thread ---- */
static void c_srand(void) { t_seed = A32(0); RET(1, 0); }   /* void, but msvcr71 leaves its per-thread data pointer in eax: nonzero */
static void c_rand(void) { t_seed = t_seed * 214013u + 2531011u; RET((t_seed >> 16) & 0x7FFF, 0); }

/* ---- strings not in ee_fastcrt.c ---- */
static void c_strdup(void) { RET(ASTR(0) ? gstrdup(ASTR(0)) : 0, 0); }
static void c_strcspn(void) { RET(strcspn(ASTR(0), ASTR(1)), 0); }
static void c_strspn(void) { RET(strspn(ASTR(0), ASTR(1)), 0); }
static void c_strtok(void) {                       /* (s, delims), the place kept per thread */
    uint32_t s = A32(0) ? A32(0) : t_strtok;
    const char *d = ASTR(1);
    if (!s) RET(0, 0);
    char *p = (char *)hle_ptr(s);
    p += strspn(p, d);
    if (!*p) { t_strtok = hle_va(p); RET(0, 0); }
    char *e = p + strcspn(p, d);
    if (*e) *e++ = 0;
    t_strtok = hle_va(e);
    RET(hle_va(p), 0);
}
static void c_itoa(void) {                         /* (value, buf, radix): signed in base 10 only */
    uint32_t v = A32(0), r = A32(2);
    char tmp[40], *o = ASTR(1);
    int neg = r == 10 && (int32_t)v < 0, n = 0;
    if (neg) v = (uint32_t)-(int64_t)(int32_t)v;
    if (r < 2 || r > 36) r = 10;
    do { uint32_t d = v % r; tmp[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v /= r; } while (v);
    if (neg) *o++ = '-';
    while (n) *o++ = tmp[--n];
    *o = 0;
    RET(A32(1), 0);
}
static void c_splitpath(void) {                    /* (path, drive, dir, fname, ext) */
    const char *p = ASTR(0);
    char *dr = ASTR(1), *di = ASTR(2), *fn = ASTR(3), *ex = ASTR(4);
    if (p[0] && p[1] == ':') { if (dr) snprintf(dr, 3, "%.2s", p); p += 2; } else if (dr) *dr = 0;
    const char *last = NULL, *dot = NULL;
    for (const char *q = p; *q; q++) { if (*q == '/' || *q == '\\') last = q + 1; }
    const char *name = last ? last : p;
    for (const char *q = name; *q; q++) if (*q == '.') dot = q;
    if (!dot) dot = name + strlen(name);
    if (di) snprintf(di, 256, "%.*s", (int)(name - p), p);
    if (fn) snprintf(fn, 256, "%.*s", (int)(dot - name), name);
    if (ex) snprintf(ex, 256, "%s", dot);
    RET(0, 0);
}
static uint32_t wlen(uint32_t w) { uint32_t n = 0; while (MEM16(w + 2 * n)) n++; return n; }
static void c_wcslen(void) { RET(wlen(A32(0)), 0); }
static void c_wcscpy(void) { uint32_t d = A32(0), s = A32(1), n = wlen(s); memmove(hle_ptr(d), hle_ptr(s), 2 * (n + 1)); RET(d, 0); }
static void c_wcscmp(void) {
    uint32_t a = A32(0), b = A32(1);
    for (;; a += 2, b += 2) {
        uint16_t x = MEM16(a), y = MEM16(b);
        if (x != y) RET(x < y ? 0xFFFFFFFFu : 1u, 0);
        if (!x) RET(0, 0);
    }
}
static void c_wcstombs(void) {                     /* (dst, src, n): Latin-1; a character past 255 fails */
    uint32_t d = A32(0), s = A32(1), n = A32(2), k = 0;
    for (;; k++, s += 2) {
        uint16_t w = MEM16(s);
        if (w > 255) { set_errno(42); RET(0xFFFFFFFFu, 0); }          /* EILSEQ */
        if (d && k >= n) break;
        if (d) MEM8(d + k) = (uint8_t)w;
        if (!w) break;
    }
    RET(k, 0);
}
static void c_mbstowcs(void) {                     /* (dst, src, n) */
    uint32_t d = A32(0), s = A32(1), n = A32(2), k = 0;
    for (;; k++) {
        uint8_t c = MEM8(s + k);
        if (d && k >= n) break;
        if (d) MEM16(d + 2 * k) = c;
        if (!c) break;
    }
    RET(k, 0);
}

/* the multibyte functions: code page 1252 has no lead bytes, so they are the byte ones;
 * their case folds as LC_CTYPE's (msvcr71 hands SBCS ones to _stricmp/_strlwr) */
static int fold_cmp(const uint8_t *a, const uint8_t *b, size_t n) {
    for (; n; n--, a++, b++) {
        int x = clower(*a), y = clower(*b);
        if (x != y) return x < y ? -1 : 1;
        if (!*a) return 0;
    }
    return 0;
}
static void c_mbschr(void) { char *p = strchr(ASTR(0), (int)(A32(1) & 0xFF)); RET(p ? hle_va(p) : 0, 0); }
static void c_mbscmp(void) { int r = strcmp(ASTR(0), ASTR(1)); RET(r < 0 ? -1 : r > 0, 0); }
static void c_mbsncmp(void) { int r = strncmp(ASTR(0), ASTR(1), A32(2)); RET(r < 0 ? -1 : r > 0, 0); }
static void c_mbsicmp(void) { RET(fold_cmp(APTR(0), APTR(1), (size_t)-1), 0); }
static void c_mbsnbicmp(void) { RET(fold_cmp(APTR(0), APTR(1), A32(2)), 0); }
static void c_mbsinc(void) { RET(A32(0) + 1, 0); }
static void c_mbsdec(void) { RET(A32(1) > A32(0) ? A32(1) - 1 : 0, 0); }
static void c_mbsninc(void) { RET(A32(0) ? A32(0) + (uint32_t)strnlen(ASTR(0), A32(1)) : 0, 0); }   /* stops at the end, like msvcrt */
static void c_mbslen(void) { RET(strlen(ASTR(0)), 0); }
static void c_mbsnbcnt(void) { size_t l = strnlen(ASTR(0), A32(1)); RET(l, 0); }   /* also _mbsnccnt */
static void c_mbslwr(void) { for (uint8_t *p = APTR(0); p && *p; p++) *p = (uint8_t)clower(*p); RET(A32(0), 0); }
static void c_mbsupr(void) { for (uint8_t *p = APTR(0); p && *p; p++) *p = (uint8_t)cupper(*p); RET(A32(0), 0); }
static void c_mbsnbcat(void) { strncat(ASTR(0), ASTR(1), A32(2)); RET(A32(0), 0); }
static void c_mbsncpy(void) { strncpy(ASTR(0), ASTR(1), A32(2)); RET(A32(0), 0); }
static void c_ismbblead(void) { RET(0, 0); }
static void c_ismbcdigit(void) { uint32_t c = A32(0); RET(c < 256 && (g_ctype[c] & DI) ? 1 : 0, 0); }
static void c_ismbcspace(void) { uint32_t c = A32(0); RET(c < 256 && (g_ctype[c] & SP) ? 1 : 0, 0); }

/* ---- time ---- */
static const char *k_wday[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
static const char *k_mon[] = { "January", "February", "March", "April", "May", "June", "July", "August",
                               "September", "October", "November", "December" };
static void tm_out(uint32_t va, const struct tm *t) {
    int32_t v[9] = { t->tm_sec, t->tm_min, t->tm_hour, t->tm_mday, t->tm_mon, t->tm_year, t->tm_wday, t->tm_yday, t->tm_isdst > 0 };
    memcpy(hle_ptr(va), v, 36);
}
static void tm_in(uint32_t va, struct tm *t) {
    int32_t v[9];
    memcpy(v, hle_ptr(va), 36);
    memset(t, 0, sizeof *t);
    t->tm_sec = v[0], t->tm_min = v[1], t->tm_hour = v[2], t->tm_mday = v[3], t->tm_mon = v[4], t->tm_year = v[5];
    t->tm_wday = v[6], t->tm_yday = v[7], t->tm_isdst = v[8];
}
static void c_time(void) {
    uint32_t t = (uint32_t)time(NULL);
    if (A32(0)) MEM32(A32(0)) = t;
    RET(t, 0);
}
static void tm_common(int local) {                 /* (const time_t *): NULL before 1970, as Microsoft's */
    int32_t v = A32(0) ? (int32_t)MEM32(A32(0)) : -1;
    if (v < 0) RET(0, 0);
    time_t t = v;
    struct tm r;
    if (!(local ? localtime_r(&t, &r) : gmtime_r(&t, &r))) RET(0, 0);
    if (!t_tm) t_tm = gmalloc(36, 1);
    tm_out(t_tm, &r);
    RET(t_tm, 0);
}
static void c_localtime(void) { tm_common(1); }
static void c_gmtime(void) { tm_common(0); }
static void c_mktime(void) {
    struct tm t;
    tm_in(A32(0), &t);
    time_t r = mktime(&t);
    if (r == (time_t)-1 || r < 0 || r > 0x7FFFFFFF) RET(0xFFFFFFFFu, 0);
    tm_out(A32(0), &t);
    RET((uint32_t)r, 0);
}
static void c_asctime(void) {
    struct tm t;
    tm_in(A32(0), &t);
    if (!t_asc) t_asc = gmalloc(32, 1);
    snprintf((char *)hle_ptr(t_asc), 26, "%.3s %.3s %02d %02d:%02d:%02d %d\n", k_wday[(unsigned)t.tm_wday % 7],
             k_mon[(unsigned)t.tm_mon % 12], t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, t.tm_year + 1900);
    RET(t_asc, 0);
}
/* names for strftime: the "C" locale's, or a _Gettnames block */
typedef struct { const char *wa[7], *w[7], *ma[12], *m[12], *ampm[2], *sdate, *ldate, *time; } tnames;
static void tn_default(tnames *n) {
    static const char *wa[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static const char *ma[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    for (int i = 0; i < 7; i++) n->wa[i] = wa[i], n->w[i] = k_wday[i];
    for (int i = 0; i < 12; i++) n->ma[i] = ma[i], n->m[i] = k_mon[i];
    n->ampm[0] = "AM", n->ampm[1] = "PM", n->sdate = "MM/dd/yy", n->ldate = "dddd, MMMM dd, yyyy", n->time = "HH:mm:ss";
}
static void tn_guest(tnames *n, uint32_t va) {
    const char **f = &n->wa[0];
    for (int i = 0; i < 46; i++) f[i] = (const char *)hle_ptr(MEM32(va + 4 * (uint32_t)i));
}
static size_t ftime(char *out, size_t max, const char *fmt, const struct tm *t, const tnames *n) {
    size_t k = 0;
    char tmp[128];
#define PUTS(s) do { const char *_s = (s); while (*_s) { if (k + 1 >= max) return 0; out[k++] = *_s++; } } while (0)
    for (; *fmt; fmt++) {
        if (*fmt != '%') { if (k + 1 >= max) return 0; out[k++] = *fmt; continue; }
        fmt++;
        int alt = *fmt == '#';
        if (alt) fmt++;
        int h12 = t->tm_hour % 12 ? t->tm_hour % 12 : 12;
        switch (*fmt) {
        case 'a': PUTS(n->wa[(unsigned)t->tm_wday % 7]); break;
        case 'A': PUTS(n->w[(unsigned)t->tm_wday % 7]); break;
        case 'b': PUTS(n->ma[(unsigned)t->tm_mon % 12]); break;
        case 'B': PUTS(n->m[(unsigned)t->tm_mon % 12]); break;
        case 'c':
            if (alt) snprintf(tmp, sizeof tmp, "%s, %s %d, %d %02d:%02d:%02d", n->w[(unsigned)t->tm_wday % 7], n->m[(unsigned)t->tm_mon % 12],
                              t->tm_mday, t->tm_year + 1900, t->tm_hour, t->tm_min, t->tm_sec);
            else snprintf(tmp, sizeof tmp, "%02d/%02d/%02d %02d:%02d:%02d", t->tm_mon + 1, t->tm_mday, t->tm_year % 100, t->tm_hour, t->tm_min, t->tm_sec);
            PUTS(tmp); break;
        case 'd': snprintf(tmp, sizeof tmp, alt ? "%d" : "%02d", t->tm_mday); PUTS(tmp); break;
        case 'H': snprintf(tmp, sizeof tmp, alt ? "%d" : "%02d", t->tm_hour); PUTS(tmp); break;
        case 'I': snprintf(tmp, sizeof tmp, alt ? "%d" : "%02d", h12); PUTS(tmp); break;
        case 'j': snprintf(tmp, sizeof tmp, alt ? "%d" : "%03d", t->tm_yday + 1); PUTS(tmp); break;
        case 'm': snprintf(tmp, sizeof tmp, alt ? "%d" : "%02d", t->tm_mon + 1); PUTS(tmp); break;
        case 'M': snprintf(tmp, sizeof tmp, alt ? "%d" : "%02d", t->tm_min); PUTS(tmp); break;
        case 'p': PUTS(n->ampm[t->tm_hour >= 12]); break;
        case 'S': snprintf(tmp, sizeof tmp, alt ? "%d" : "%02d", t->tm_sec); PUTS(tmp); break;
        case 'U': snprintf(tmp, sizeof tmp, alt ? "%d" : "%02d", (t->tm_yday + 7 - t->tm_wday) / 7); PUTS(tmp); break;
        case 'w': snprintf(tmp, sizeof tmp, "%d", t->tm_wday); PUTS(tmp); break;
        case 'W': snprintf(tmp, sizeof tmp, alt ? "%d" : "%02d", (t->tm_yday + 7 - (t->tm_wday + 6) % 7) / 7); PUTS(tmp); break;
        case 'x':
            if (alt) snprintf(tmp, sizeof tmp, "%s, %s %d, %d", n->w[(unsigned)t->tm_wday % 7], n->m[(unsigned)t->tm_mon % 12], t->tm_mday, t->tm_year + 1900);
            else snprintf(tmp, sizeof tmp, "%02d/%02d/%02d", t->tm_mon + 1, t->tm_mday, t->tm_year % 100);
            PUTS(tmp); break;
        case 'X': snprintf(tmp, sizeof tmp, "%02d:%02d:%02d", t->tm_hour, t->tm_min, t->tm_sec); PUTS(tmp); break;
        case 'y': snprintf(tmp, sizeof tmp, alt ? "%d" : "%02d", t->tm_year % 100); PUTS(tmp); break;
        case 'Y': snprintf(tmp, sizeof tmp, "%d", t->tm_year + 1900); PUTS(tmp); break;
        case 'z': case 'Z': { time_t now = time(NULL); struct tm l; localtime_r(&now, &l); PUTS(l.tm_zone ? l.tm_zone : ""); break; }
        case '%': PUTS("%"); break;
        case 0: fmt--; break;
        default: break;
        }
    }
#undef PUTS
    out[k] = 0;
    return k;
}
static void c_strftime(void) {                     /* (buf, max, fmt, tm) */
    struct tm t; tnames n;
    tm_in(A32(3), &t);
    tn_default(&n);
    RET(A32(1) ? ftime(ASTR(0), A32(1), ASTR(2), &t, &n) : 0, 0);
}
static void c_Strftime(void) {                     /* (buf, max, fmt, tm, tnames) */
    struct tm t; tnames n;
    tm_in(A32(3), &t);
    if (A32(4)) tn_guest(&n, A32(4)); else tn_default(&n);
    RET(A32(1) ? ftime(ASTR(0), A32(1), ASTR(2), &t, &n) : 0, 0);
}
static void c_Gettnames(void) {                    /* a malloc'd __lc_time_data: 46 pointers, lcid, caltype, refcount, the strings */
    tnames n;
    tn_default(&n);
    const char **f = &n.wa[0];
    uint32_t size = 46 * 4 + 12;
    for (int i = 0; i < 46; i++) size += (uint32_t)strlen(f[i]) + 1;
    uint32_t va = gmalloc(size, 1), s = va + 46 * 4 + 12;
    for (int i = 0; i < 46; i++) {
        MEM32(va + 4 * (uint32_t)i) = s;
        memcpy(hle_ptr(s), f[i], strlen(f[i]) + 1);
        s += (uint32_t)strlen(f[i]) + 1;
    }
    MEM32(va + 46 * 4) = 0x409, MEM32(va + 46 * 4 + 4) = 1, MEM32(va + 46 * 4 + 8) = 0;
    RET(va, 0);
}
static void names_list(int months) {               /* ":Sun:Sunday:Mon:Monday..." */
    tnames n;
    char buf[512];
    size_t k = 0;
    tn_default(&n);
    for (int i = 0; i < (months ? 12 : 7); i++)
        k += (size_t)snprintf(buf + k, sizeof buf - k, ":%s:%s", months ? n.ma[i] : n.wa[i], months ? n.m[i] : n.w[i]);
    RET(gstrdup(buf), 0);
}
static void c_Getdays(void) { names_list(0); }
static void c_Getmonths(void) { names_list(1); }

/* ---- files ----
 * The guest's FILE (32 bytes: _ptr _cnt _base _flag _file _charbuf _bufsiz _tmpfname)
 * keeps only _flag current (feof/ferror are macros on it) and _file, our slot. */
enum { IOREAD = 1, IOWRT = 2, IOEOF = 0x10, IOERR = 0x20, IORW = 0x80 };
#define NFILE 512
typedef struct { uint32_t va; FILE *f; int text, ungot, lastw, append; } cfile;
static cfile g_file[NFILE];
static int g_ungot_none = -2;
static cfile *file_of(uint32_t va) {
    if (!va) return NULL;
    uint32_t i = MEM32(va + 16);
    if (i < NFILE && g_file[i].va == va && g_file[i].f) return &g_file[i];
    for (int k = 0; k < NFILE; k++) if (g_file[k].va == va && g_file[k].f) return &g_file[k];
    return NULL;
}
static void fl_set(cfile *c, uint32_t bits)   { MEM32(c->va + 12) |= bits; }
static void fl_clear(cfile *c, uint32_t bits) { MEM32(c->va + 12) &= ~bits; }
static void to_read(cfile *c)  { if (c->lastw == 1) fflush(c->f), fseek(c->f, 0, SEEK_CUR); c->lastw = 0; }
static void to_write(cfile *c) {
    if (c->lastw == 0 && c->f != stdout && c->f != stderr) fseek(c->f, c->ungot != g_ungot_none ? -1 : 0, SEEK_CUR);
    c->ungot = g_ungot_none, c->lastw = 1;
}
/* one character as the guest reads it: text mode turns \r\n into \n, Ctrl-Z ends the file */
static int f_getc(cfile *c) {
    if (c->ungot != g_ungot_none) { int u = c->ungot; c->ungot = g_ungot_none; return u; }
    if (!c->f || c->f == stdout || c->f == stderr) { fl_set(c, IOEOF); return EOF; }
    to_read(c);
    int ch = getc(c->f);
    if (ch == EOF) { fl_set(c, ferror(c->f) ? IOERR : IOEOF); clearerr(c->f); return EOF; }
    if (c->text) {
        if (ch == 0x1A) { ungetc(ch, c->f); fl_set(c, IOEOF); return EOF; }
        if (ch == '\r') {
            int d = getc(c->f);
            if (d == '\n') return '\n';
            if (d != EOF) ungetc(d, c->f); else clearerr(c->f);
        }
    }
    return ch;
}
static int f_ungetc(cfile *c, int ch) {
    if (ch == EOF || c->ungot != g_ungot_none) return EOF;
    c->ungot = ch & 0xFF;
    fl_clear(c, IOEOF);
    return ch & 0xFF;
}
static int f_putc(cfile *c, int ch) {
    if (!c->f) { fl_set(c, IOERR); return EOF; }
    to_write(c);
    if (c->text && ch == '\n' && putc('\r', c->f) == EOF) { fl_set(c, IOERR); return EOF; }
    if (putc(ch, c->f) == EOF) { fl_set(c, IOERR); return EOF; }
    return ch & 0xFF;
}
static size_t f_write(cfile *c, const uint8_t *p, size_t n) {
    if (!c->f) { fl_set(c, IOERR); return 0; }
    to_write(c);
    if (!c->text) { size_t w = fwrite(p, 1, n, c->f); if (w < n) fl_set(c, IOERR); return w; }
    size_t done = 0;
    while (done < n) {
        const uint8_t *nl = memchr(p + done, '\n', n - done);
        size_t run = nl ? (size_t)(nl - (p + done)) : n - done;
        if (run && fwrite(p + done, 1, run, c->f) < run) { fl_set(c, IOERR); return done; }
        done += run;
        if (nl) { if (fwrite("\r\n", 1, 2, c->f) < 2) { fl_set(c, IOERR); return done; } done++; }
    }
    return done;
}
static int32_t f_tell(cfile *c) {
    if (!c->f) return -1;
    long t = ftell(c->f);
    if (t < 0) return -1;
    return (int32_t)(t - (c->ungot != g_ungot_none ? 1 : 0));
}
static void flush_all(void) { for (int i = 0; i < NFILE; i++) if (g_file[i].f) fflush(g_file[i].f); }
static int slot_new(void) { for (int i = 3; i < NFILE; i++) if (!g_file[i].va && !g_file[i].f) return i; return -1; }

static uint32_t f_open(const char *name, const char *mode, FILE *(*open_host)(const char *, const char *)) {
    int rd = 0, wr = 0, ap = 0, plus = 0, bin = 0, text = 0;
    for (const char *m = mode; *m; m++)
        switch (*m) { case 'r': rd = 1; break; case 'w': wr = 1; break; case 'a': ap = 1; break; case '+': plus = 1; break;
                      case 'b': bin = 1; break; case 't': text = 1; break; default: break; }
    if (rd + wr + ap != 1) { set_errno(EINVAL); return 0; }
    int slot = slot_new();
    if (slot < 0) { set_errno(24); return 0; }    /* EMFILE */
    char path[1100];
    FILE *f = NULL;
    if (open_host) f = open_host(NULL, NULL);
    else {
        if (rd && !plus) hle_host_path(name, path, sizeof path);
        else hle_host_path_for_write(name, path, sizeof path, ap || rd);
        struct stat st;
        if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) { set_errno(EACCES); return 0; }
        char hm[4] = { rd ? 'r' : wr ? 'w' : 'a', 'b', plus ? '+' : 0, 0 };
        f = fopen(path, hm);
        if (hle_filetrace()) fprintf(stderr, "[file] fopen \"%s\" \"%s\" -> %s %s\n", name, mode, path, f ? "ok" : strerror(errno));
        if (!f) { set_errno(errno == ENOENT ? ENOENT : errno == EEXIST ? EEXIST : errno == EINVAL ? EINVAL : EACCES); return 0; }
        if (!rd || plus) hle_path_changed();
    }
    if (!f) { set_errno(EACCES); return 0; }
    uint32_t va = gmalloc(32, 1);
    cfile *c = &g_file[slot];
    c->va = va, c->f = f, c->ungot = g_ungot_none, c->lastw = -1, c->append = ap;
    c->text = text || (!bin && !(MEM32(g_fmode) & 0x8000u));          /* _O_BINARY in _fmode: binary by default */
    MEM32(va + 12) = plus ? IORW : rd ? IOREAD : IOWRT;
    MEM32(va + 16) = (uint32_t)slot;
    return va;
}
static void c_fopen(void) { RET(f_open(ASTR(0), ASTR(1), NULL), 0); }
static FILE *host_tmpfile(const char *a, const char *b) { (void)a, (void)b; return tmpfile(); }
static void c_tmpfile(void) { RET(f_open("", "w+b", host_tmpfile), 0); }
static void c_fclose(void) {
    cfile *c = file_of(A32(0));
    if (!c) { set_errno(EINVAL); RET(0xFFFFFFFFu, 0); }
    int r = 0;
    if (c->f == stdout || c->f == stderr) fflush(c->f);
    else r = fclose(c->f);
    uint32_t va = c->va;
    int iob = va >= g_iob && va < g_iob + 32 * NIOB;
    if (!iob) { memset(c, 0, sizeof *c); gfree(va); }
    else c->f = NULL, MEM32(va + 12) = 0;
    RET(r ? 0xFFFFFFFFu : 0, 0);
}
static void c_fflush(void) {
    if (!A32(0)) { flush_all(); RET(0, 0); }
    cfile *c = file_of(A32(0));
    if (c && c->lastw == 1) fflush(c->f);
    RET(0, 0);
}
static void c_setvbuf(void) { RET(file_of(A32(0)) ? 0 : 0xFFFFFFFFu, 0); }
static void c_fgetc(void) { cfile *c = file_of(A32(0)); RET(c ? (uint32_t)f_getc(c) : 0xFFFFFFFFu, 0); }
static void c_getw(void) {
    cfile *c = file_of(A32(0));
    uint32_t v = 0;
    for (int i = 0; c && i < 4; i++) { int ch = f_getc(c); if (ch == EOF) RET(0xFFFFFFFFu, 0); v |= (uint32_t)ch << (8 * i); }
    RET(c ? v : 0xFFFFFFFFu, 0);
}
static void c_putw(void) {
    cfile *c = file_of(A32(1));
    uint32_t v = A32(0);
    for (int i = 0; c && i < 4; i++) if (f_putc(c, (int)((v >> (8 * i)) & 0xFF)) == EOF) RET(0xFFFFFFFFu, 0);
    RET(c ? v : 0xFFFFFFFFu, 0);
}
static void c_ungetc(void) { cfile *c = file_of(A32(1)); RET(c ? (uint32_t)f_ungetc(c, (int)A32(0)) : 0xFFFFFFFFu, 0); }
static void c_fgetwc(void) { cfile *c = file_of(A32(0)); int ch = c ? f_getc(c) : EOF; RET(ch == EOF ? 0xFFFFu : (uint32_t)ch, 0); }
static void c_ungetwc(void) {
    uint32_t w = A32(0) & 0xFFFF;
    cfile *c = file_of(A32(1));
    RET(c && w != 0xFFFF && w < 256 && f_ungetc(c, (int)w) != EOF ? w : 0xFFFFu, 0);
}
static void c_fputc(void) { cfile *c = file_of(A32(1)); RET(c ? (uint32_t)f_putc(c, (int)(A32(0) & 0xFF)) : 0xFFFFFFFFu, 0); }
static void c_fputwc(void) {
    uint32_t w = A32(0) & 0xFFFF;
    cfile *c = file_of(A32(1));
    if (!c || w > 255) { if (w > 255) set_errno(42); RET(0xFFFFu, 0); }
    RET(f_putc(c, (int)w) == EOF ? 0xFFFFu : w, 0);
}
static void c_fgets(void) {                        /* (buf, n, fp) */
    char *b = ASTR(0);
    int n = (int)A32(1), k = 0;
    cfile *c = file_of(A32(2));
    if (!c || n <= 0) RET(0, 0);
    while (k < n - 1) {
        int ch = f_getc(c);
        if (ch == EOF) break;
        b[k++] = (char)ch;
        if (ch == '\n') break;
    }
    if (!k) RET(0, 0);
    b[k] = 0;
    RET(A32(0), 0);
}
static void c_fputs(void) { cfile *c = file_of(A32(1)); const char *s = ASTR(0); size_t n = strlen(s); RET(c && f_write(c, (const uint8_t *)s, n) == n ? 0 : 0xFFFFFFFFu, 0); }
static void c_fread(void) {                        /* (buf, size, count, fp) */
    uint32_t size = A32(1), count = A32(2);
    cfile *c = file_of(A32(3));
    uint64_t total = (uint64_t)size * count;
    if (!c || !total || total > 0x7FFFFFFFu) RET(0, 0);
    uint8_t *p = APTR(0);
    size_t got = 0;
    if (!c->text && c->ungot == g_ungot_none && c->f && c->f != stdout && c->f != stderr) {
        to_read(c);
        got = fread(p, 1, (size_t)total, c->f);
        if (got < total) { fl_set(c, ferror(c->f) ? IOERR : IOEOF); clearerr(c->f); }
    } else {
        while (got < total) { int ch = f_getc(c); if (ch == EOF) break; p[got++] = (uint8_t)ch; }
    }
    RET((uint32_t)(got / size), 0);
}
static void c_fwrite(void) {                       /* (buf, size, count, fp) */
    uint32_t size = A32(1), count = A32(2);
    cfile *c = file_of(A32(3));
    uint64_t total = (uint64_t)size * count;
    if (!c || !total || total > 0x7FFFFFFFu) RET(0, 0);
    RET((uint32_t)(f_write(c, APTR(0), (size_t)total) / size), 0);
}
static int f_seek(cfile *c, int32_t off, int whence) {
    if (!c || !c->f || c->f == stdout || c->f == stderr || whence < 0 || whence > 2) { set_errno(EINVAL); return -1; }
    if (whence == SEEK_CUR && c->ungot != g_ungot_none) off -= 1;
    if (c->lastw == 1) fflush(c->f);
    c->ungot = g_ungot_none, c->lastw = -1;
    if (fseek(c->f, off, whence)) { set_errno(EINVAL); return -1; }
    fl_clear(c, IOEOF);
    if (MEM32(c->va + 12) & IORW) fl_clear(c, IOREAD | IOWRT);
    return 0;
}
static void c_fseek(void) { RET((uint32_t)f_seek(file_of(A32(0)), (int32_t)A32(1), (int)A32(2)), 0); }
static void c_ftell(void) { cfile *c = file_of(A32(0)); RET(c ? (uint32_t)f_tell(c) : 0xFFFFFFFFu, 0); }
static void c_rewind(void) { cfile *c = file_of(A32(0)); if (c) f_seek(c, 0, SEEK_SET), fl_clear(c, IOERR); RET(0, 0); }
static void c_fgetpos(void) {                      /* fpos_t is 64-bit */
    cfile *c = file_of(A32(0));
    int32_t t = c ? f_tell(c) : -1;
    if (t < 0) RET(0xFFFFFFFFu, 0);
    MEM32(A32(1)) = (uint32_t)t, MEM32(A32(1) + 4) = 0;
    RET(0, 0);
}
static void c_fsetpos(void) { RET((uint32_t)f_seek(file_of(A32(0)), (int32_t)MEM32(A32(1)), SEEK_SET), 0); }

static int vfmt_to(cfile *c, const char *fmt, uint32_t args) {
    char small[4096];
    size_t n = ee_guest_vformat(small, sizeof small, fmt, args);
    char *buf = small;
    if (n >= sizeof small) {
        buf = malloc(n + 1);
        if (!buf) return -1;
        ee_guest_vformat(buf, n + 1, fmt, args);
    }
    size_t w = c ? f_write(c, (const uint8_t *)buf, n) : 0;
    if (buf != small) free(buf);
    return c && w == n ? (int)n : -1;
}
static void c_fprintf(void) { RET((uint32_t)vfmt_to(file_of(A32(0)), ASTR(1), g_esp + 12), 0); }
static void c_printf(void) { RET((uint32_t)vfmt_to(file_of(g_iob + 32), ASTR(0), g_esp + 8), 0); }

/* fscanf: Microsoft's conversions over the stream, a character at a time */
static int scan_stream(cfile *c, const char *f, uint32_t ap) {
    int n = 0, any = 0, ch;
    for (; *f; ) {
        if (isspace((unsigned char)*f)) {
            while (isspace((unsigned char)*f)) f++;
            while ((ch = f_getc(c)) != EOF && isspace(ch)) {}
            f_ungetc(c, ch);
            continue;
        }
        if (*f != '%' || f[1] == '%') {
            if (*f == '%') f++;
            ch = f_getc(c);
            if (ch == EOF) return any || n ? n : -1;
            if (ch != (unsigned char)*f) { f_ungetc(c, ch); return n; }
            f++;
            continue;
        }
        f++;
        int skip = 0, width = 0, size = 0;
        if (*f == '*') skip = 1, f++;
        while (isdigit((unsigned char)*f)) width = width * 10 + (*f++ - '0');
        if (*f == 'h') size = 1, f++;
        else if (*f == 'l') { size = 2, f++; if (*f == 'l') size = 3, f++; }
        else if (*f == 'L') size = 2, f++;
        else if (f[0] == 'I' && f[1] == '6' && f[2] == '4') size = 3, f += 3;
        char conv = *f++;
        if (!conv) break;
        if (conv == 'n') { if (!skip) MEM32(MEM32(ap)) = 0, ap += 4; continue; }   /* count not kept for streams */
        if (conv != 'c' && conv != '[') {
            while ((ch = f_getc(c)) != EOF && isspace(ch)) {}
            if (ch == EOF) return any || n ? n : -1;
            f_ungetc(c, ch);
        }
        int lim = width > 0 ? width : conv == 'c' ? 1 : 0x7FFFFFFF;
        char tmp[512];
        int k = 0;
        any = 1;
        if (strchr("diouxXeEfgG", conv)) {
            int fl = strchr("eEfgG", conv) != NULL, base = conv == 'o' ? 8 : conv == 'x' || conv == 'X' ? 16 : conv == 'i' ? 0 : 10;
            int seen_dot = 0, seen_e = 0, digits = 0;
            while (k < lim && k < (int)sizeof tmp - 1 && (ch = f_getc(c)) != EOF) {
                int ok = 0;
                if ((ch == '+' || ch == '-') && (k == 0 || (fl && (tmp[k - 1] == 'e' || tmp[k - 1] == 'E')))) ok = 1;
                else if (fl) {
                    if (isdigit(ch)) ok = 1, digits++;
                    else if (ch == '.' && !seen_dot && !seen_e) ok = seen_dot = 1;
                    else if ((ch == 'e' || ch == 'E') && digits && !seen_e) ok = seen_e = 1;
                } else {
                    int sgn = k && (tmp[0] == '+' || tmp[0] == '-');
                    if (base == 0 && k == sgn) { if (isdigit(ch)) { ok = 1; base = ch == '0' ? 8 : 10; digits++; } }
                    else if ((base == 16 || base == 8) && k == sgn + 1 && tmp[sgn] == '0' && (ch == 'x' || ch == 'X') && conv != 'o' && conv != 'd' && conv != 'u')
                        ok = 1, base = 16, digits = 0;
                    else if (base == 16 ? isxdigit(ch) : base == 8 ? (ch >= '0' && ch <= '7') : isdigit(ch)) ok = 1, digits++;
                }
                if (!ok) { f_ungetc(c, ch); break; }
                tmp[k++] = (char)ch;
            }
            tmp[k] = 0;
            if (!digits) return n;
            if (skip) continue;
            uint32_t dst = MEM32(ap); ap += 4;
            if (fl) {
                double v = strtod(tmp, NULL);
                if (size >= 2) memcpy(hle_ptr(dst), &v, 8); else { float fv = (float)v; memcpy(hle_ptr(dst), &fv, 4); }
            } else {
                long long v = conv == 'd' || conv == 'i' ? strtoll(tmp, NULL, base ? base : 10) : (long long)strtoull(tmp, NULL, base ? base : 10);
                if (size == 1) MEM16(dst) = (uint16_t)v; else if (size == 3) memcpy(hle_ptr(dst), &v, 8); else MEM32(dst) = (uint32_t)v;
            }
            n++;
        } else if (conv == 's' || conv == 'c' || conv == '[') {
            const char *set = NULL; size_t setn = 0; int neg = 0;
            if (conv == '[') {
                if (*f == '^') neg = 1, f++;
                set = f;
                if (*f == ']') f++;
                while (*f && *f != ']') f++;
                setn = (size_t)(f - set);
                if (*f) f++;
            }
            uint32_t dst = skip ? 0 : MEM32(ap);
            int got = 0;
            while (got < lim && (ch = f_getc(c)) != EOF) {
                if (conv == 's' && isspace(ch)) { f_ungetc(c, ch); break; }
                if (conv == '[' && (memchr(set, ch, setn) != NULL) == neg) { f_ungetc(c, ch); break; }
                if (dst) MEM8(dst + (uint32_t)got) = (uint8_t)ch;
                got++;
            }
            if (!got) return n ? n : (ch == EOF ? -1 : 0);
            if (dst) { if (conv != 'c') MEM8(dst + (uint32_t)got) = 0; ap += 4; n++; }
        } else break;
    }
    return n;
}
static void c_fscanf(void) { cfile *c = file_of(A32(0)); RET(c ? (uint32_t)scan_stream(c, ASTR(1), g_esp + 12) : 0xFFFFFFFFu, 0); }

/* ---- file system ---- */
static void c_remove(void) {                       /* DeleteFileA's: the overlay as there */
    uint32_t a[1] = { A32(0) };
    if (api("DeleteFileA", 1, a)) RET(0, 0);
    set_errno(ENOENT);
    RET(0xFFFFFFFFu, 0);
}
static void c_fullpath(void) {                     /* (buf, path, max): GetFullPathNameA's */
    uint32_t buf = A32(0), max = A32(2);
    if (!buf) buf = gmalloc(max = 260, 1);
    uint32_t a[4] = { A32(1), max, buf, 0 };
    uint32_t n = api("GetFullPathNameA", 4, a);
    if (!n || n >= max) { if (!A32(0)) gfree(buf); set_errno(ERANGE); RET(0, 0); }
    RET(buf, 0);
}
static void c_stat(void) {                         /* (path, struct _stat *) */
    const char *g = ASTR(0);
    char path[1100];
    struct stat st;
    size_t l = strlen(g);
    if (!l || strpbrk(g, "*?") || ((g[l - 1] == '\\' || g[l - 1] == '/') && !(l == 3 && g[1] == ':')) ||
        !hle_host_path(g, path, sizeof path) || stat(path, &st)) { set_errno(ENOENT); RET(0xFFFFFFFFu, 0); }
    uint8_t *o = APTR(1);
    memset(o, 0, 36);
    uint32_t drive = g[1] == ':' ? (uint32_t)((g[0] | 0x20) - 'a') : 2;
    uint16_t mode = S_ISDIR(st.st_mode) ? 0x4000 | 0x40 : 0x8000;
    mode |= 0x100 | ((st.st_mode & S_IWUSR) ? 0x80 : 0);
    const char *ext = strrchr(g, '.');
    if (ext && (!strcasecmp(ext, ".exe") || !strcasecmp(ext, ".bat") || !strcasecmp(ext, ".com") || !strcasecmp(ext, ".cmd"))) mode |= 0x40;
    mode |= (uint16_t)(((mode & 0x1C0) >> 3) | ((mode & 0x1C0) >> 6));
    uint32_t v;
    memcpy(o + 0, &drive, 4);                       /* st_dev */
    memcpy(o + 6, &mode, 2);                        /* st_mode (st_ino at 4 stays 0) */
    uint16_t one = 1; memcpy(o + 8, &one, 2);       /* st_nlink */
    memcpy(o + 16, &drive, 4);                      /* st_rdev */
    v = S_ISDIR(st.st_mode) ? 0 : (uint32_t)st.st_size; memcpy(o + 20, &v, 4);
    v = (uint32_t)st.st_atime; memcpy(o + 24, &v, 4);
    v = (uint32_t)st.st_mtime; memcpy(o + 28, &v, 4);
    v = (uint32_t)st.st_mtime; memcpy(o + 32, &v, 4);   /* Windows' creation time: the change time */
    RET(0, 0);
}
static void c_chmod(void) {                        /* (path, mode): only the read-only bit, which the host keeps */
    char path[1100];
    if (!hle_host_path(ASTR(0), path, sizeof path)) { set_errno(ENOENT); RET(0xFFFFFFFFu, 0); }
    RET(0, 0);
}
static void c_utime(void) {                        /* (path, struct _utimbuf *: actime, modtime) */
    char path[1100];
    if (!hle_host_path(ASTR(0), path, sizeof path)) { set_errno(ENOENT); RET(0xFFFFFFFFu, 0); }
    hle_host_path_for_write(ASTR(0), path, sizeof path, 1);
    struct utimbuf u, *pu = NULL;
    if (A32(1)) u.actime = (time_t)(int32_t)MEM32(A32(1)), u.modtime = (time_t)(int32_t)MEM32(A32(1) + 4), pu = &u;
    RET(utime(path, pu) ? 0xFFFFFFFFu : 0, 0);
}

/* ---- C++: RTTI, type_info, exceptions ----
 * RTTI as MSVC lays it out: the vftable's [-1] is the complete object locator
 * {sig, offset, cdOffset, TypeDescriptor*, ClassHierarchyDescriptor*}; the CHD
 * {sig, attributes, nbases, BaseClassDescriptor**}; a BCD {TypeDescriptor*,
 * ncontained, PMD {mdisp, pdisp, vdisp}, attributes}; a TypeDescriptor
 * {vftable, spare, ".?AV...@@"}. */
static int type_eq(uint32_t a, uint32_t b) { return a == b || (a && b && !strcmp((const char *)hle_ptr(a + 8), (const char *)hle_ptr(b + 8))); }
static uint32_t pmd_offset(uint32_t obj, uint32_t bcd) {
    int32_t mdisp = (int32_t)MEM32(bcd + 8), pdisp = (int32_t)MEM32(bcd + 12), vdisp = (int32_t)MEM32(bcd + 16);
    int32_t off = mdisp;
    if (pdisp >= 0) off += (int32_t)MEM32(MEM32(obj + (uint32_t)pdisp) + (uint32_t)vdisp) + pdisp;
    return (uint32_t)off;
}
static void c_RTDynamicCast(void) {                /* (inptr, VfDelta, SrcType, TargetType, isReference) */
    uint32_t in = A32(0), target = A32(3);
    if (!in) RET(0, 0);
    uint32_t col = MEM32(MEM32(in) - 4);
    uint32_t obj = in - MEM32(col + 4);
    if (MEM32(col + 8)) obj += MEM32(in - MEM32(col + 8));
    uint32_t chd = MEM32(col + 16), nb = MEM32(chd + 8), arr = MEM32(chd + 12), found = 0, first = 0;
    for (uint32_t i = 0; i < nb; i++) {
        uint32_t bcd = MEM32(arr + 4 * i);
        if (!type_eq(MEM32(bcd), target)) continue;
        if (!first) first = bcd;
        if (!(MEM32(bcd + 20) & 3)) { found = bcd; break; }   /* not BCD_NOTVISIBLE/BCD_AMBIGUOUS */
    }
    if (!found && !(MEM32(chd + 4) & 1)) found = first;     /* single inheritance: the one there is */
    if (found) RET(obj + pmd_offset(obj, found), 0);
    if (A32(4)) {
        fprintf(stderr, "[crt] dynamic_cast to %s& failed: std::bad_cast\n", (const char *)hle_ptr(target + 8));
        uint32_t a[4] = { 0xE06D7363u, 1, 0, 0 };
        api("RaiseException", 4, a);
    }
    RET(0, 0);
}
/* ".?AVName@Space@@" -> "class Space::Name"; templates and simple types as undname shows them */
static const char *und_name(const char *p, char *out, size_t n, char back[][96], int *nback);
static const char *und_type(const char *p, char *out, size_t n, char back[][96], int *nback) {
    static const struct { char c; const char *s; } k_prim[] = {
        { 'C', "signed char" }, { 'D', "char" }, { 'E', "unsigned char" }, { 'F', "short" }, { 'G', "unsigned short" },
        { 'H', "int" }, { 'I', "unsigned int" }, { 'J', "long" }, { 'K', "unsigned long" }, { 'M', "float" },
        { 'N', "double" }, { 'O', "long double" }, { 'X', "void" } };
    if (*p == '_' && (p[1] == 'J' || p[1] == 'K' || p[1] == 'N' || p[1] == 'W')) {
        snprintf(out, n, "%s", p[1] == 'J' ? "__int64" : p[1] == 'K' ? "unsigned __int64" : p[1] == 'N' ? "bool" : "wchar_t");
        return p + 2;
    }
    for (size_t i = 0; i < sizeof k_prim / sizeof *k_prim; i++) if (*p == k_prim[i].c) { snprintf(out, n, "%s", k_prim[i].s); return p + 1; }
    if (*p == 'P' || *p == 'Q' || *p == 'A') {                     /* pointer/reference + cv */
        char in[256];
        int ref = *p == 'A';
        p += 2;
        if (!(p = und_type(p, in, sizeof in, back, nback))) return NULL;
        snprintf(out, n, "%s %c", in, ref ? '&' : '*');
        return p;
    }
    if (*p == 'V' || *p == 'U' || (*p == 'W' && p[1] == '4')) {
        const char *kind = *p == 'V' ? "class" : *p == 'U' ? "struct" : "enum";
        p += *p == 'W' ? 2 : 1;
        char nm[256];
        if (!(p = und_name(p, nm, sizeof nm, back, nback))) return NULL;
        snprintf(out, n, "%s %s", kind, nm);
        return p;
    }
    if (*p == '$' && p[1] == '0') {                                /* an integer constant */
        p += 2;
        int neg = *p == '?';
        if (neg) p++;
        long v = 0;
        if (*p >= '0' && *p <= '9') v = *p++ - '0' + 1;
        else { while (*p && *p != '@') v = v * 16 + (*p++ - 'A'); if (*p) p++; }
        snprintf(out, n, "%ld", neg ? -v : v);
        return p;
    }
    return NULL;
}
static const char *und_name(const char *p, char *out, size_t n, char back[][96], int *nback) {
    char parts[8][256];
    int np = 0;
    while (*p && *p != '@' && np < 8) {
        if (*p >= '0' && *p <= '9') { snprintf(parts[np++], 256, "%s", *p - '0' < *nback ? back[*p - '0'] : "?"); p++; continue; }
        if (p[0] == '?' && p[1] == '$') {                         /* a template: name, arguments, @ */
            char tb[10][96];
            int ntb = 0;
            const char *e = strchr(p + 2, '@');
            if (!e) return NULL;
            char tn[256], args[512] = "";
            snprintf(tn, sizeof tn, "%.*s", (int)(e - (p + 2)), p + 2);
            if (ntb < 10) snprintf(tb[ntb++], 96, "%s", tn);
            p = e + 1;
            while (*p && *p != '@') {
                char a[256];
                if (!(p = und_type(p, a, sizeof a, tb, &ntb))) return NULL;
                size_t al = strlen(args);
                snprintf(args + al, sizeof args - al, "%s%s", al ? "," : "", a);
            }
            if (*p) p++;
            size_t al = strlen(args);
            snprintf(parts[np], 256, "%s<%s%s>", tn, args, al && args[al - 1] == '>' ? " " : "");
            if (*nback < 10) snprintf(back[(*nback)++], 96, "%s", parts[np]);
            np++;
            continue;
        }
        const char *e = strchr(p, '@');
        if (!e) return NULL;
        snprintf(parts[np], 256, "%.*s", (int)(e - p), p);
        if (*nback < 10) snprintf(back[(*nback)++], 96, "%s", parts[np]);
        np++;
        p = e + 1;
    }
    if (*p == '@') p++;
    size_t k = 0;
    out[0] = 0;
    for (int i = np - 1; i >= 0 && k < n; i--) k += (size_t)snprintf(out + k, n - k, "%s%s", parts[i], i ? "::" : "");
    return p;
}
static uint32_t ti_name(uint32_t ti) {            /* type_info {vftable, _m_data, _m_d_name}: the name made once */
    if (!MEM32(ti + 4)) {
        const char *d = (const char *)hle_ptr(ti + 8);
        char out[512], back[10][96];
        int nb = 0;
        const char *e = d[0] == '.' && d[1] == '?' && d[2] == 'A' ? und_type(d + 3, out, sizeof out, back, &nb) : NULL;
        MEM32(ti + 4) = gstrdup(e ? out : d);
    }
    return MEM32(ti + 4);
}
static void c_type_info_name(void) { RET(ti_name(g_ecx), 0); }   /* thiscall */
static void c_type_info_dtor(void) { uint32_t ti = g_ecx; gfree(MEM32(ti + 4)); MEM32(ti + 4) = 0; RET(0, 0); }
static void c_CxxThrowException(void) {            /* stdcall (object, ThrowInfo): RaiseException as Microsoft's does */
    uint32_t m = hle_scratch_mark(), p = hle_scratch(12);
    MEM32(p) = 0x19930520u, MEM32(p + 4) = A32(0), MEM32(p + 8) = A32(1);
    uint32_t a[4] = { 0xE06D7363u, 1, 3, p };
    api("RaiseException", 4, a);
    hle_scratch_release(m);
    RET(0, 2);
}
/* SEH and C++ frame handlers: win32hle dispatches no guest exceptions, so they are never asked */
static void c_frame_handler(void) {
    fprintf(stderr, "[crt] an exception handler was called (from 0x%08X): guest exceptions are not handled\n", MEM32(g_esp));
    RET(1, 0);                                       /* ExceptionContinueSearch */
}
static void c_XcptFilter(void) { RET(0, 0); }       /* EXCEPTION_CONTINUE_SEARCH */
static void c_CxxLongjmpUnwind(void) { RET(0, 1); }
static void c_setjmp3(void) {                      /* (jmp_buf, count, ...): the registers, for the record */
    uint32_t b = A32(0);
    MEM32(b + 0) = g_ebp, MEM32(b + 4) = g_ebx, MEM32(b + 8) = g_edi, MEM32(b + 12) = g_esi;
    MEM32(b + 16) = g_esp + 4, MEM32(b + 20) = MEM32(g_esp), MEM32(b + 24) = MEM32(g_fs_base);
    MEM32(b + 28) = 0xFFFFFFFFu, MEM32(b + 32) = 0x56433230u;   /* 'VC20' */
    RET(0, 0);
}
static void c_longjmp(void) {
    fprintf(stderr, "[crt] longjmp to 0x%08X (value %d): lifted code cannot resume there\n", MEM32(A32(0) + 20), (int)A32(1));
    c_abort();
}

/* ---- msvcp60 (sxlrt233, STLport): locale records, the lock, bad_cast ---- */
static void p_Getctype(void) {                     /* hidden return: {LCID, code page, table (malloc'd, freed by the caller), delfl} */
    uint32_t r = A32(0), t = gmalloc(512, 0);
    MEM32(r) = g_lc_id[LC_CTYPE_], MEM32(r + 4) = g_lc_id[LC_CTYPE_] ? 1252 : 0;
    if (t) memcpy(hle_ptr(t), g_ctype, 512);
    MEM32(r + 8) = t, MEM32(r + 12) = t != 0;
    RET(r, 0);
}
static void p_Getcvt(void) { g_edx = g_lc_id[LC_CTYPE_] ? 1252 : 0; RET(g_lc_id[LC_CTYPE_], 0); }
static void p_Getcoll(void) { g_edx = g_lc_id[LC_COLLATE_] ? 1252 : 0; RET(g_lc_id[LC_COLLATE_], 0); }
static void p_Tolower(void) {                      /* (c, const _Ctypevec *) */
    int c = (int)A32(0);
    uint32_t v = A32(1);
    if (c < 0 || c > 255) RET((uint32_t)c, 0);
    RET((uint32_t)(v && MEM32(v) ? lower1252(c) : (c >= 'A' && c <= 'Z' ? c + 32 : c)), 0);
}
static void p_Toupper(void) {
    int c = (int)A32(0);
    uint32_t v = A32(1);
    if (c < 0 || c > 255) RET((uint32_t)c, 0);
    RET((uint32_t)(v && MEM32(v) ? upper1252(c) : (c >= 'a' && c <= 'z' ? c - 32 : c)), 0);
}
static void p_Strcoll(void) {                      /* (s1, e1, s2, e2, coll): byte order, as CompareStringA here */
    uint32_t n1 = A32(1) - A32(0), n2 = A32(3) - A32(2), n = n1 < n2 ? n1 : n2;
    int r = memcmp(APTR(0), APTR(2), n);
    RET((uint32_t)(r < 0 ? -1 : r > 0 ? 1 : n1 < n2 ? -1 : n1 > n2), 0);
}
static void p_Strxfrm(void) {                      /* (d, dend, s, send, coll): the "C" transform, a copy */
    uint32_t n = A32(3) - A32(2);
    if (n <= A32(1) - A32(0)) memcpy(APTR(0), APTR(2), n);
    RET(n, 0);
}
static void p_Mbrtowc(void) {                      /* (wchar_t *pwc, s, n, state, cvt) */
    uint32_t pwc = A32(0), s = A32(1);
    if (!s || !A32(2)) RET(0, 0);
    uint8_t c = MEM8(s);
    if (pwc) MEM16(pwc) = c;
    RET(c ? 1 : 0, 0);
}
static void p_Wcrtomb(void) {                      /* (s, wchar_t, state, cvt) */
    uint32_t w = A32(1) & 0xFFFF;
    if (w > 255) { set_errno(42); RET(0xFFFFFFFFu, 0); }
    MEM8(A32(0)) = (uint8_t)w;
    RET(1, 0);
}
static void p_btowc(void) { int c = (int)A32(0); RET(c == EOF ? 0xFFFFu : (uint32_t)(c & 0xFF), 0); }
static void p_wctob(void) { uint32_t w = A32(0) & 0xFFFF; RET(w < 256 ? w : 0xFFFFFFFFu, 0); }
static void p_Lockit_ctor(void) { hle_enter_cs(g_lockit_cs); RET(g_ecx, 0); }   /* VC6's: one lock for all */
static void p_Lockit_dtor(void) { hle_leave_cs(g_lockit_cs); RET(0, 0); }
static void p_Lockit_assign(void) { RET(g_ecx, 1); }
/* std::bad_cast : std::exception {vftable, _m_what, _m_doFree} */
static void p_badcast_ctor(void) {
    uint32_t t = g_ecx;
    MEM32(t) = g_badcast_vt;
    MEM32(t + 4) = A32(0) ? gstrdup(ASTR(0)) : 0, MEM32(t + 8) = A32(0) != 0;
    RET(t, 1);
}
static void badcast_dtor(uint32_t t) { if (MEM32(t + 8)) gfree(MEM32(t + 4)); MEM32(t + 4) = 0, MEM32(t + 8) = 0; }
static void p_badcast_dtor(void) { badcast_dtor(g_ecx); RET(0, 0); }
static void p_exc_sdd(void) { uint32_t t = g_ecx; badcast_dtor(t); if (A32(0) & 1) gfree(t); RET(t, 1); }   /* scalar deleting destructor */
static void p_exc_what(void) {
    static uint32_t unknown;
    uint32_t t = g_ecx;
    if (!unknown) unknown = gstrdup("Unknown exception");
    RET(MEM32(t + 4) ? MEM32(t + 4) : unknown, 0);
}

typedef struct { const char *name; recomp_func_t fn; uint32_t *data; } crt_entry;
static const crt_entry k_crt[] = {
    /* data */
    { "_iob", NULL, &g_iob }, { "_acmdln", NULL, &g_acmdln }, { "__mb_cur_max", NULL, &g_mbcurmax },
    { "_adjust_fdiv", NULL, &g_adjust_fdiv }, { "_timezone", NULL, &g_timezone },
    { "??_7bad_cast@std@@6B@", NULL, &g_badcast_vt },
    /* startup, exit */
    { "__set_app_type", c_set_app_type }, { "__setusermatherr", c_setusermatherr }, { "__p__fmode", c_p_fmode },
    { "__p__commode", c_p_commode }, { "__getmainargs", c_getmainargs }, { "_initterm", c_initterm },
    { "_onexit", c_onexit }, { "__dllonexit", c_dllonexit }, { "exit", c_exit }, { "_exit", c__exit },
    { "abort", c_abort }, { "_purecall", c_purecall }, { "?terminate@@YAXXZ", c_terminate },
    { "_controlfp", c_controlfp }, { "_errno", c_errno }, { "getenv", c_getenv }, { "_finite", c_finite },
    { "_beginthreadex", c_beginthreadex }, { "_endthreadex", c_endthreadex },
    /* heap */
    { "malloc", c_malloc }, { "calloc", c_calloc }, { "realloc", c_realloc }, { "free", c_free },
    { "??2@YAPAXI@Z", c_new }, { "??3@YAXPAX@Z", c_free }, { "_callnewh", c_callnewh },
    { "?_set_new_handler@@YAP6AHI@ZP6AHI@Z@Z", c_set_new_handler },
    /* characters, locale */
    { "isalpha", c_isalpha }, { "isalnum", c_isalnum }, { "isdigit", c_isdigit }, { "isspace", c_isspace },
    { "isxdigit", c_isxdigit }, { "iswctype", c_iswctype }, { "towlower", c_towlower }, { "towupper", c_towupper },
    { "setlocale", c_setlocale }, { "localeconv", c_localeconv },
    { "rand", c_rand }, { "srand", c_srand },
    /* strings */
    { "_strdup", c_strdup }, { "strcspn", c_strcspn }, { "strspn", c_strspn }, { "strtok", c_strtok }, { "_itoa", c_itoa },
    { "_splitpath", c_splitpath }, { "wcslen", c_wcslen }, { "wcscpy", c_wcscpy }, { "wcscmp", c_wcscmp },
    { "wcstombs", c_wcstombs }, { "mbstowcs", c_mbstowcs },
    { "_mbschr", c_mbschr }, { "_mbscmp", c_mbscmp }, { "_mbsncmp", c_mbsncmp }, { "_mbsnbcmp", c_mbsncmp },
    { "_mbsicmp", c_mbsicmp }, { "_mbsnbicmp", c_mbsnbicmp }, { "_mbsinc", c_mbsinc }, { "_mbsdec", c_mbsdec },
    { "_mbsninc", c_mbsninc }, { "_mbslen", c_mbslen }, { "_mbsnbcnt", c_mbsnbcnt }, { "_mbsnccnt", c_mbsnbcnt },
    { "_mbslwr", c_mbslwr }, { "_mbsupr", c_mbsupr }, { "_mbsnbcat", c_mbsnbcat }, { "_mbsncpy", c_mbsncpy },
    { "_ismbblead", c_ismbblead }, { "_ismbcdigit", c_ismbcdigit }, { "_ismbcspace", c_ismbcspace },
    /* time */
    { "time", c_time }, { "localtime", c_localtime }, { "gmtime", c_gmtime }, { "mktime", c_mktime },
    { "asctime", c_asctime }, { "strftime", c_strftime }, { "_Strftime", c_Strftime },
    { "_Gettnames", c_Gettnames }, { "_Getdays", c_Getdays }, { "_Getmonths", c_Getmonths },
    /* stdio */
    { "fopen", c_fopen }, { "fclose", c_fclose }, { "fflush", c_fflush }, { "setvbuf", c_setvbuf },
    { "fgetc", c_fgetc }, { "fgets", c_fgets }, { "fgetwc", c_fgetwc }, { "ungetc", c_ungetc }, { "ungetwc", c_ungetwc },
    { "fputc", c_fputc }, { "fputs", c_fputs }, { "fputwc", c_fputwc }, { "fread", c_fread }, { "fwrite", c_fwrite },
    { "fseek", c_fseek }, { "ftell", c_ftell }, { "rewind", c_rewind }, { "fgetpos", c_fgetpos }, { "fsetpos", c_fsetpos },
    { "_getw", c_getw }, { "_putw", c_putw }, { "fprintf", c_fprintf }, { "printf", c_printf }, { "fscanf", c_fscanf },
    { "tmpfile", c_tmpfile }, { "remove", c_remove }, { "_fullpath", c_fullpath }, { "_stat", c_stat },
    { "_chmod", c_chmod }, { "_utime", c_utime },
    /* C++ */
    { "__RTDynamicCast", c_RTDynamicCast }, { "?name@type_info@@QBEPBDXZ", c_type_info_name },
    { "??1type_info@@UAE@XZ", c_type_info_dtor }, { "_CxxThrowException", c_CxxThrowException },
    { "__CxxFrameHandler", c_frame_handler }, { "_except_handler3", c_frame_handler }, { "_XcptFilter", c_XcptFilter },
    { "__CxxLongjmpUnwind", c_CxxLongjmpUnwind }, { "_setjmp3", c_setjmp3 }, { "longjmp", c_longjmp },
    /* msvcp60 */
    { "_Getctype", p_Getctype }, { "_Getcvt", p_Getcvt }, { "_Getcoll", p_Getcoll }, { "_Tolower", p_Tolower },
    { "_Toupper", p_Toupper }, { "_Strcoll", p_Strcoll }, { "_Strxfrm", p_Strxfrm }, { "_Mbrtowc", p_Mbrtowc },
    { "_Wcrtomb", p_Wcrtomb }, { "btowc", p_btowc }, { "wctob", p_wctob },
    { "??0_Lockit@std@@QAE@XZ", p_Lockit_ctor }, { "??1_Lockit@std@@QAE@XZ", p_Lockit_dtor },
    { "??4_Lockit@std@@QAEAAV01@ABV01@@Z", p_Lockit_assign },
    { "??0bad_cast@std@@QAE@PBD@Z", p_badcast_ctor }, { "??1bad_cast@std@@UAE@XZ", p_badcast_dtor },
    { "crt.exception_sdd", p_exc_sdd }, { "crt.exception_what", p_exc_what },
};
#define NCRT (sizeof k_crt / sizeof *k_crt)
static win32hle_shim g_shims[NCRT + 1];
static char g_names[NCRT][48];

/* EE_CRTTRACE=2: each shim's first call; =3: every call with its first three arguments and eax
 * (trampolines, one per table slot, at most 256) */
static unsigned char g_called[NCRT];
static int g_trall;
static void crt_first(size_t i) {
    if (g_trall) {
        fprintf(stderr, "[crt] %s(%08X %08X %08X)", k_crt[i].name, A32(0), A32(1), A32(2));
        k_crt[i].fn();
        fprintf(stderr, " -> %08X\n", g_eax);
        return;
    }
    if (i < NCRT && !g_called[i]) { g_called[i] = 1; fprintf(stderr, "[crt] first %s\n", k_crt[i].name); }
    k_crt[i].fn();
}
#define T(i) static void tr_##i(void) { crt_first(i); }
T(0) T(1) T(2) T(3) T(4) T(5) T(6) T(7)
T(8) T(9) T(10) T(11) T(12) T(13) T(14) T(15)
T(16) T(17) T(18) T(19) T(20) T(21) T(22) T(23)
T(24) T(25) T(26) T(27) T(28) T(29) T(30) T(31)
T(32) T(33) T(34) T(35) T(36) T(37) T(38) T(39)
T(40) T(41) T(42) T(43) T(44) T(45) T(46) T(47)
T(48) T(49) T(50) T(51) T(52) T(53) T(54) T(55)
T(56) T(57) T(58) T(59) T(60) T(61) T(62) T(63)
T(64) T(65) T(66) T(67) T(68) T(69) T(70) T(71)
T(72) T(73) T(74) T(75) T(76) T(77) T(78) T(79)
T(80) T(81) T(82) T(83) T(84) T(85) T(86) T(87)
T(88) T(89) T(90) T(91) T(92) T(93) T(94) T(95)
T(96) T(97) T(98) T(99) T(100) T(101) T(102) T(103)
T(104) T(105) T(106) T(107) T(108) T(109) T(110) T(111)
T(112) T(113) T(114) T(115) T(116) T(117) T(118) T(119)
T(120) T(121) T(122) T(123) T(124) T(125) T(126) T(127)
T(128) T(129) T(130) T(131) T(132) T(133) T(134) T(135)
T(136) T(137) T(138) T(139) T(140) T(141) T(142) T(143)
T(144) T(145) T(146) T(147) T(148) T(149) T(150) T(151)
T(152) T(153) T(154) T(155) T(156) T(157) T(158) T(159)
T(160) T(161) T(162) T(163) T(164) T(165) T(166) T(167)
T(168) T(169) T(170) T(171) T(172) T(173) T(174) T(175)
T(176) T(177) T(178) T(179) T(180) T(181) T(182) T(183)
T(184) T(185) T(186) T(187) T(188) T(189) T(190) T(191)
T(192) T(193) T(194) T(195) T(196) T(197) T(198) T(199)
T(200) T(201) T(202) T(203) T(204) T(205) T(206) T(207)
T(208) T(209) T(210) T(211) T(212) T(213) T(214) T(215)
T(216) T(217) T(218) T(219) T(220) T(221) T(222) T(223)
T(224) T(225) T(226) T(227) T(228) T(229) T(230) T(231)
T(232) T(233) T(234) T(235) T(236) T(237) T(238) T(239)
T(240) T(241) T(242) T(243) T(244) T(245) T(246) T(247)
T(248) T(249) T(250) T(251) T(252) T(253) T(254) T(255)
#undef T
static void (*const k_tramp[256])(void) = {
    tr_0, tr_1, tr_2, tr_3, tr_4, tr_5, tr_6, tr_7,
    tr_8, tr_9, tr_10, tr_11, tr_12, tr_13, tr_14, tr_15,
    tr_16, tr_17, tr_18, tr_19, tr_20, tr_21, tr_22, tr_23,
    tr_24, tr_25, tr_26, tr_27, tr_28, tr_29, tr_30, tr_31,
    tr_32, tr_33, tr_34, tr_35, tr_36, tr_37, tr_38, tr_39,
    tr_40, tr_41, tr_42, tr_43, tr_44, tr_45, tr_46, tr_47,
    tr_48, tr_49, tr_50, tr_51, tr_52, tr_53, tr_54, tr_55,
    tr_56, tr_57, tr_58, tr_59, tr_60, tr_61, tr_62, tr_63,
    tr_64, tr_65, tr_66, tr_67, tr_68, tr_69, tr_70, tr_71,
    tr_72, tr_73, tr_74, tr_75, tr_76, tr_77, tr_78, tr_79,
    tr_80, tr_81, tr_82, tr_83, tr_84, tr_85, tr_86, tr_87,
    tr_88, tr_89, tr_90, tr_91, tr_92, tr_93, tr_94, tr_95,
    tr_96, tr_97, tr_98, tr_99, tr_100, tr_101, tr_102, tr_103,
    tr_104, tr_105, tr_106, tr_107, tr_108, tr_109, tr_110, tr_111,
    tr_112, tr_113, tr_114, tr_115, tr_116, tr_117, tr_118, tr_119,
    tr_120, tr_121, tr_122, tr_123, tr_124, tr_125, tr_126, tr_127,
    tr_128, tr_129, tr_130, tr_131, tr_132, tr_133, tr_134, tr_135,
    tr_136, tr_137, tr_138, tr_139, tr_140, tr_141, tr_142, tr_143,
    tr_144, tr_145, tr_146, tr_147, tr_148, tr_149, tr_150, tr_151,
    tr_152, tr_153, tr_154, tr_155, tr_156, tr_157, tr_158, tr_159,
    tr_160, tr_161, tr_162, tr_163, tr_164, tr_165, tr_166, tr_167,
    tr_168, tr_169, tr_170, tr_171, tr_172, tr_173, tr_174, tr_175,
    tr_176, tr_177, tr_178, tr_179, tr_180, tr_181, tr_182, tr_183,
    tr_184, tr_185, tr_186, tr_187, tr_188, tr_189, tr_190, tr_191,
    tr_192, tr_193, tr_194, tr_195, tr_196, tr_197, tr_198, tr_199,
    tr_200, tr_201, tr_202, tr_203, tr_204, tr_205, tr_206, tr_207,
    tr_208, tr_209, tr_210, tr_211, tr_212, tr_213, tr_214, tr_215,
    tr_216, tr_217, tr_218, tr_219, tr_220, tr_221, tr_222, tr_223,
    tr_224, tr_225, tr_226, tr_227, tr_228, tr_229, tr_230, tr_231,
    tr_232, tr_233, tr_234, tr_235, tr_236, tr_237, tr_238, tr_239,
    tr_240, tr_241, tr_242, tr_243, tr_244, tr_245, tr_246, tr_247,
    tr_248, tr_249, tr_250, tr_251, tr_252, tr_253, tr_254, tr_255,
};

void ee_crt_register(void) {
    size_t n = 0;
    const char *t = getenv("EE_CRTTRACE");
    _Static_assert(NCRT <= 256, "more shims than trampolines");
    int tr = t && atoi(t) >= 2;
    g_trall = t && atoi(t) >= 3;
    for (size_t i = 0; i < NCRT; i++) {
        if (!k_crt[i].fn) continue;
        snprintf(g_names[n], sizeof g_names[n], "crt!%s", k_crt[i].name);
        g_shims[n].name = g_names[n], g_shims[n].fn = tr ? k_tramp[i] : k_crt[i].fn, n++;
    }
    win32hle_register(g_shims);
}

/* Microsoft's command-line rules: quotes group, 2n backslashes before a quote are n and the
 * quote counts, 2n+1 are n and a literal quote; the program name ends at its closing quote */
static int split_args(const char *s, char *buf, int *starts) {
    int argc = 0, k = 0;
    if (*s == '"') { s++; starts[argc++] = k; while (*s && *s != '"') buf[k++] = *s++; if (*s) s++; }
    else { starts[argc++] = k; while (*s && *s != ' ' && *s != '\t') buf[k++] = *s++; }
    buf[k++] = 0;
    for (;;) {
        while (*s == ' ' || *s == '\t') s++;
        if (!*s || argc >= 63) break;
        starts[argc++] = k;
        int q = 0;
        while (*s && (q || (*s != ' ' && *s != '\t'))) {
            if (*s == '\\') {
                int bs = 0;
                while (*s == '\\') s++, bs++;
                if (*s == '"') {
                    for (int i = 0; i < bs / 2; i++) buf[k++] = '\\';
                    if (bs % 2) buf[k++] = '"', s++;          /* an even run leaves the quote to the next turn */
                } else for (int i = 0; i < bs; i++) buf[k++] = '\\';
                continue;
            }
            if (*s == '"') { if (q && s[1] == '"') buf[k++] = '"', s += 2; else q = !q, s++; continue; }
            buf[k++] = *s++;
        }
        buf[k++] = 0;
    }
    return argc;
}

static void crt_init(void) {
    if (g_inited) return;
    g_inited = 1;
    ctype_init();
    uint32_t none[1];
    g_iob = gmalloc(32 * NIOB, 1);
    for (int i = 0; i < 3; i++) {
        cfile *c = &g_file[i];
        c->va = g_iob + 32u * (uint32_t)i, c->f = i == 0 ? NULL : i == 1 ? stdout : stderr;
        c->ungot = g_ungot_none, c->lastw = i ? 1 : 0;
        MEM32(c->va + 12) = i ? IOWRT : IOREAD, MEM32(c->va + 16) = (uint32_t)i;
    }
    g_fmode = gmalloc(4, 1), g_commode = gmalloc(4, 1);
    g_mbcurmax = gmalloc(4, 1), MEM32(g_mbcurmax) = 1;
    g_adjust_fdiv = gmalloc(4, 1);
    tzset();
    g_timezone = gmalloc(4, 1), MEM32(g_timezone) = (uint32_t)(int32_t)timezone;
    /* the command line (main.c sets it) and the environment, from kernel32 as Windows' CRT takes them */
    uint32_t cmd = hle_call_guest(hle_resolve("GetCommandLineA"), 0, none);
    g_acmdln = gmalloc(4, 1), MEM32(g_acmdln) = cmd;
    {
        const char *s = cmd ? (const char *)hle_ptr(cmd) : "";
        size_t l = strlen(s);
        char *buf = malloc(2 * l + 130);
        int starts[64], argc = split_args(s, buf, starts);
        size_t total = 0;
        for (int i = 0; i < argc; i++) total += strlen(buf + starts[i]) + 1;
        uint32_t arr = gmalloc(4u * (uint32_t)(argc + 1), 1), str = gmalloc((uint32_t)total, 0);
        for (int i = 0; i < argc; i++) {
            size_t sl = strlen(buf + starts[i]) + 1;
            memcpy(hle_ptr(str), buf + starts[i], sl);
            MEM32(arr + 4u * (uint32_t)i) = str, str += (uint32_t)sl;
        }
        free(buf);
        g_argc = (uint32_t)argc, g_argv = arr;
    }
    {
        uint32_t env = hle_call_guest(hle_resolve("GetEnvironmentStringsA"), 0, none), n = 0;
        for (uint32_t p = env; p && MEM8(p); p += (uint32_t)strlen((const char *)hle_ptr(p)) + 1) n++;
        g_envp = gmalloc(4 * (n + 1), 1);
        n = 0;
        for (uint32_t p = env; p && MEM8(p); p += (uint32_t)strlen((const char *)hle_ptr(p)) + 1)
            if (MEM8(p) != '=') MEM32(g_envp + 4 * n++) = p;                 /* "=C:=C:\" entries are not variables */
    }
    /* std::bad_cast's vftable: [-1] no locator, the scalar deleting destructor, what() */
    uint32_t vt = gmalloc(12, 1);
    MEM32(vt + 4) = hle_resolve("crt!crt.exception_sdd"), MEM32(vt + 8) = hle_resolve("crt!crt.exception_what");
    g_badcast_vt = vt + 4;
    g_lockit_cs = gmalloc(64, 1);
    { uint32_t a[1] = { g_lockit_cs }; hle_call_guest(hle_resolve("InitializeCriticalSection"), 1, a); }
    /* lconv of the "C" locale: ten strings, eight CHAR_MAX bytes */
    g_lconv = gmalloc(64, 1);
    uint32_t dot = gstrdup("."), empty = gstrdup("");
    MEM32(g_lconv) = dot;
    for (int i = 1; i < 10; i++) MEM32(g_lconv + 4u * (uint32_t)i) = empty;
    memset(hle_ptr(g_lconv + 40), 127, 8);
}

/* An msvcrt.dll/msvcp60.dll import: a shim's VA, or the data's; 0 when there is none */
static void crt_selftest(void);
uint32_t ee_crt_resolve(const char *name) {
    static int tested;
    crt_init();
    if (!tested++ && getenv("EE_CRTSELFTEST")) crt_selftest();
    for (size_t i = 0; i < NCRT; i++) {
        if (strcmp(k_crt[i].name, name)) continue;
        if (k_crt[i].data) return *k_crt[i].data;
        char key[64];
        snprintf(key, sizeof key, "crt!%s", name);
        return hle_resolve(key);
    }
    return 0;
}

/* ---- EE_CRTSELFTEST=1: the shims through their guest ABI, at the first bind; prints and exits ---- */
static int st_fail;
static uint32_t st_call(const char *name, int n, const uint32_t *a) {
    char key[64];
    snprintf(key, sizeof key, "crt!%s", name);
    uint32_t va = hle_resolve(key);
    if (!va) { snprintf(key, sizeof key, "fastcrt!%s", name); va = hle_resolve(key); }
    if (!va) { fprintf(stderr, "[crt-test] no shim %s\n", name); st_fail++; return 0; }
    return hle_call_guest(va, n, a);
}
#define CHECK(c, ...) do { if (!(c)) { st_fail++; fprintf(stderr, "[crt-test] FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
static void crt_selftest(void) {
    uint32_t name = gstrdup("C:\\crt_selftest.txt"), w = gstrdup("w"), r = gstrdup("r"), rb = gstrdup("rb");
    uint32_t buf = gmalloc(256, 1);
    /* text mode: \n is written as \r\n */
    uint32_t a2[2] = { name, w };
    uint32_t f = st_call("fopen", 2, a2);
    CHECK(f, "fopen w");
    uint32_t s1[2] = { gstrdup("a b\nline2\n"), f };
    st_call("fputs", 2, s1);
    double d = 1.5; uint32_t dd[2]; memcpy(dd, &d, 8);
    uint32_t pf[6] = { f, gstrdup("%d %s %.2f\n"), 42, gstrdup("xy"), dd[0], dd[1] };
    CHECK(st_call("fprintf", 6, pf) == 11, "fprintf count");
    uint32_t pw[2] = { 0x12345678u, f };
    st_call("_putw", 2, pw);
    uint32_t c1[1] = { f };
    st_call("fclose", 1, c1);
    char host[1100];
    hle_host_path("C:\\crt_selftest.txt", host, sizeof host);
    FILE *hf = fopen(host, "rb");
    char raw[64] = { 0 };
    size_t rn = hf ? fread(raw, 1, sizeof raw, hf) : 0;
    if (hf) fclose(hf);
    CHECK(rn == 28 && !memcmp(raw, "a b\r\nline2\r\n42 xy 1.50\r\n\x78\x56\x34\x12", 28), "file bytes (%zu): %.*s", rn, (int)rn, raw);
    /* reading back */
    uint32_t ar[2] = { name, r };
    f = st_call("fopen", 2, ar);
    uint32_t g[3] = { buf, 256, f };
    CHECK(st_call("fgets", 3, g) == buf && !strcmp((char *)hle_ptr(buf), "a b\n"), "fgets: %s", (char *)hle_ptr(buf));
    uint32_t t1[1] = { f };
    CHECK(st_call("ftell", 1, t1) == 5, "ftell after a CRLF line: %u", st_call("ftell", 1, t1));
    uint32_t iv = gmalloc(4, 1), fv = gmalloc(8, 1), sv = gmalloc(32, 1);
    uint32_t sc1[3] = { f, gstrdup("%s"), sv };
    CHECK(st_call("fscanf", 3, sc1) == 1 && !strcmp((char *)hle_ptr(sv), "line2"), "fscanf %%s: %s", (char *)hle_ptr(sv));
    uint32_t sc2[5] = { f, gstrdup(" %d %s %lf"), iv, sv, fv };
    double got = 0;
    uint32_t n2 = st_call("fscanf", 5, sc2);
    memcpy(&got, hle_ptr(fv), 8);
    CHECK(n2 == 3 && MEM32(iv) == 42 && !strcmp((char *)hle_ptr(sv), "xy") && got == 1.5, "fscanf %%d %%s %%lf: %u %u %s %g", n2, MEM32(iv), (char *)hle_ptr(sv), got);
    CHECK(st_call("fgetc", 1, t1) == '\n', "fgetc newline");
    CHECK(st_call("_getw", 1, t1) == 0x12345678u, "_getw");
    CHECK(!(MEM32(f + 12) & IOEOF), "no EOF yet");
    CHECK(st_call("fgetc", 1, t1) == 0xFFFFFFFFu && (MEM32(f + 12) & IOEOF), "EOF flag (feof is inline)");
    uint32_t sk[3] = { f, 0, 0 };
    st_call("fseek", 3, sk);
    CHECK(!(MEM32(f + 12) & IOEOF) && st_call("fgetc", 1, t1) == 'a', "fseek clears EOF");
    uint32_t ug[2] = { 'Z', f };
    st_call("ungetc", 2, ug);
    CHECK(st_call("ftell", 1, t1) == 0 && st_call("fgetc", 1, t1) == 'Z', "ungetc");
    st_call("fclose", 1, t1);
    uint32_t ab[2] = { name, rb };
    f = st_call("fopen", 2, ab);
    t1[0] = f;
    uint32_t fr[4] = { buf, 1, 5, f };
    CHECK(st_call("fread", 4, fr) == 5 && !memcmp(hle_ptr(buf), "a b\r\n", 5), "binary fread");
    st_call("fclose", 1, t1);
    uint32_t rm[1] = { name };
    CHECK(st_call("remove", 1, rm) == 0, "remove");
    CHECK(st_call("fopen", 2, ar) == 0 && MEM32(errno_va()) == ENOENT, "fopen of a missing file: errno %u", MEM32(errno_va()));
    /* free/delete leave eax as msvcr71 does (AoC's sound start-up reads it): 1, NULL 0 */
    uint32_t fb[1] = { gmalloc(8, 0) }, fz[1] = { 0 };
    CHECK(st_call("??3@YAXPAX@Z", 1, fb) == 1 && st_call("free", 1, fz) == 0, "free's eax");
    /* rand: Microsoft's sequence for seed 1 */
    uint32_t one[1] = { 1 };
    st_call("srand", 1, one);
    uint32_t r1 = st_call("rand", 0, one), r2 = st_call("rand", 0, one), r3 = st_call("rand", 0, one);
    CHECK(r1 == 41 && r2 == 18467 && r3 == 6334, "rand %u %u %u", r1, r2, r3);
    /* _controlfp: chop and back */
    uint16_t cw0 = g_fpu_cw;
    uint32_t cf[2] = { 0x300, 0x300 };
    uint32_t ret = st_call("_controlfp", 2, cf);
    CHECK(ret == 0x9031F, "_controlfp chop: %08X", ret);             /* (hle_call_guest restores the cw after) */
    uint32_t cf2[2] = { 0x20000, 0x30000 };
    ret = st_call("_controlfp", 2, cf2);
    CHECK(ret == 0xA001F, "_controlfp _PC_24: %08X", ret);
    g_fpu_cw = cw0;
    uint32_t cf3[2] = { 0, 0 };
    CHECK(st_call("_controlfp", 2, cf3) == 0x9001F, "_controlfp of 0x027F: %08X", st_call("_controlfp", 2, cf3));
    /* type_info::name */
    uint32_t ti = gmalloc(64, 1);
    strcpy((char *)hle_ptr(ti + 8), ".?AV?$UMemoryPool@VEEDoppelganger@@@@");
    uint32_t nm = ti_name(ti);
    CHECK(nm && !strcmp((char *)hle_ptr(nm), "class UMemoryPool<class EEDoppelganger>"), "type_info::name: %s", nm ? (char *)hle_ptr(nm) : "");
    strcpy((char *)hle_ptr(ti + 8), ".?AVlength_error@std@@");
    MEM32(ti + 4) = 0;
    nm = ti_name(ti);
    CHECK(nm && !strcmp((char *)hle_ptr(nm), "class std::length_error"), "type_info::name: %s", nm ? (char *)hle_ptr(nm) : "");
    /* strings */
    uint32_t tk = gstrdup("  a,b;;c "), dl = gstrdup(" ,;");
    uint32_t sa[2] = { tk, dl }, sb[2] = { 0, dl };
    uint32_t x1 = st_call("strtok", 2, sa), x2 = st_call("strtok", 2, sb), x3 = st_call("strtok", 2, sb), x4 = st_call("strtok", 2, sb);
    CHECK(x1 && x2 && x3 && !x4 && !strcmp(hle_ptr(x1), "a") && !strcmp(hle_ptr(x2), "b") && !strcmp(hle_ptr(x3), "c"), "strtok");
    uint32_t it[3] = { (uint32_t)-1234, buf, 10 };
    st_call("_itoa", 3, it);
    CHECK(!strcmp(hle_ptr(buf), "-1234"), "_itoa: %s", (char *)hle_ptr(buf));
    uint32_t dr = gmalloc(8, 1), di = gmalloc(256, 1), fn = gmalloc(256, 1), ex = gmalloc(256, 1);
    uint32_t sp[5] = { gstrdup("C:\\Games\\EE\\data.ssa"), dr, di, fn, ex };
    st_call("_splitpath", 5, sp);
    CHECK(!strcmp(hle_ptr(dr), "C:") && !strcmp(hle_ptr(di), "\\Games\\EE\\") && !strcmp(hle_ptr(fn), "data") && !strcmp(hle_ptr(ex), ".ssa"), "_splitpath");
    /* locale: C, then German with Windows-1252 classes */
    uint32_t c_e4[1] = { 0xE4 };
    CHECK(!st_call("isalpha", 1, c_e4), "isalpha(0xE4) in C");
    uint32_t sl[2] = { 0, gstrdup("German") };
    uint32_t ln = st_call("setlocale", 2, sl);
    CHECK(ln && !strcmp(hle_ptr(ln), "German_Germany.1252") && st_call("isalpha", 1, c_e4), "setlocale German: %s", ln ? (char *)hle_ptr(ln) : "NULL");
    uint32_t sl2[2] = { 4, gstrdup("English") }, sl3[2] = { 0, 0 };
    st_call("setlocale", 2, sl2);
    ln = st_call("setlocale", 2, sl3);
    CHECK(ln && strstr(hle_ptr(ln), "LC_NUMERIC=English_United States.1252"), "setlocale composite: %s", ln ? (char *)hle_ptr(ln) : "NULL");
    uint32_t sl4[2] = { 0, gstrdup("C") };
    st_call("setlocale", 2, sl4);
    CHECK(!st_call("isalpha", 1, c_e4), "back to C");
    uint32_t sl5[2] = { 0, gstrdup("Chinese") };
    CHECK(!st_call("setlocale", 2, sl5), "Chinese not served");
    /* time */
    uint32_t tv = gmalloc(4, 1); MEM32(tv) = 1000000000u;
    uint32_t tt[1] = { tv };
    uint32_t tmv = st_call("gmtime", 1, tt);
    CHECK(tmv && MEM32(tmv + 20) == 101 && MEM32(tmv + 16) == 8 && MEM32(tmv + 12) == 9 && MEM32(tmv + 8) == 1, "gmtime");
    uint32_t as[1] = { tmv };
    uint32_t asc = st_call("asctime", 1, as);
    CHECK(asc && !strcmp(hle_ptr(asc), "Sun Sep 09 01:46:40 2001\n"), "asctime: %s", asc ? (char *)hle_ptr(asc) : "");
    tmv = st_call("localtime", 1, tt);
    uint32_t mk[1] = { tmv };
    CHECK(st_call("mktime", 1, mk) == 1000000000u, "mktime(localtime)");
    /* wide */
    uint32_t wb = gmalloc(16, 1); MEM16(wb) = 'h', MEM16(wb + 2) = 0xE9, MEM16(wb + 4) = 0;
    uint32_t wm[3] = { buf, wb, 16 };
    CHECK(st_call("wcstombs", 3, wm) == 2 && !strcmp(hle_ptr(buf), "h\xE9"), "wcstombs");
    uint32_t gm[5] = { gmalloc(4, 0), gmalloc(4, 0), gmalloc(4, 0), 0, gmalloc(4, 0) };
    st_call("__getmainargs", 5, gm);
    CHECK((int32_t)MEM32(gm[0]) >= 1 && strstr(hle_ptr(MEM32(MEM32(gm[1]))), ".exe"), "__getmainargs: %u %s", MEM32(gm[0]), (char *)hle_ptr(MEM32(MEM32(gm[1]))));
    fprintf(stderr, "[crt-test] %s (%d failed)\n", st_fail ? "FAILED" : "all passed", st_fail);
    exit(st_fail ? 1 : 0);
}
