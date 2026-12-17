/*
 * main.c - ee-recomp host: maps Empire Earth.exe and every DLL lifted with it
 * at its (rebased) VA, binds each import to the export of the DLL it names,
 * the C runtime's (msvcrt.dll, msvcp60.dll) to ee_fastcrt.c/ee_crt.c, else to
 * a win32hle shim, else to a self-naming stub; runs the DLLs' entry points,
 * then the exe's.
 *
 * The game loads most of its DLLs itself (LoadLibraryA). They are mapped here
 * up front, so LoadLibraryA finds them by name; GetProcAddress on them is
 * answered from their export tables (ee_GetProcAddress).
 *
 * neoee.dll and dreXmod.dll patch the game's code at run time. A static lift
 * does not see such writes, so the code sections are compared with the files
 * after the DllMains and at exit (EE_PATCHES=1 lists every changed range,
 * EE_PATCHDUMP=<dir> writes the patched images for a second lift).
 *
 * Game folder: $EE_GAME, else ~/Games/EmpireEarth (~/Games/EmpireEarth-AoC for EE_AOC); it becomes drive C: and the
 * current directory. Rebased DLLs and the code-marked exe come from $EE_BUILD/dlls.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/stat.h>
#include <signal.h>
#include <execinfo.h>
#include "win32hle.h"
#include "pe_loader.h"
#include "host.h"

extern const win32hle_shim ee_shims_base[];
extern const win32hle_shim ee_wide[];
extern const win32hle_shim ee_shims[];
extern const win32hle_shim ee_dx7[];
void ee_dmusic_register(void);                            /* dmusic.c */

/* The game: the base game, or The Art of Conquest (built as build/eeaoc with
 * EE_AOC from build/aoc's lifts). The packed NeoEE exe beside the unpacked
 * one we lift keeps the import slots and the .neoee page TCP Protocol's hook
 * uses (neoee_exe_pages); AoC's hook also wants names in the exe's code padding. */
static const struct {
    const char *exe, *dir, *user, *key, *title;
    uint32_t iat_page, iat_free, iat_gpa, iat_lla, neoee_page, cursor;
} k_game =
#ifdef EE_AOC
    { "EE-AOC.exe", "EmpireEarth-AoC", "EE4Mac/aoc", "Software\\Mad Doc Software\\EE-AOC", "Empire Earth: The Art of Conquest",
      0xB53000u, 0xB531A8u, 0xB53244u, 0xB532E8u, 0xF86000u, 0x931924u };
#else
    { "Empire Earth.exe", "EmpireEarth", "EE4Mac/ee", "Software\\SSSI\\Empire Earth", "Empire Earth",
      0xB2F000u, 0xB2F1A8u, 0xB2F244u, 0xB2F2E8u, 0xF6F000u, 0x9197A8u };
#endif
const uint32_t ee_cursor_obj = k_game.cursor;              /* the pointer to the exe's cursor object (ee_script.c) */

enum { FROM_GAME, FROM_BUILD };
/* In load order: each one's imports are mapped when its entry runs. `as` is the
 * name the guest knows it by (the import's DLL name), `file` the one on disk;
 * `noentry`: 1 mapped, but its DllMain is not run; 2 it runs on the first
 * LoadLibrary (a Miles provider: its DllMain registers under
 * RIB_provider_library_handle(), which Miles sets only inside
 * RIB_load_provider_library, around that LoadLibrary). */
static const struct { const char *as, *file; int from, noentry; } k_dlls[] = {
    { "sxlrt233.dll",         "sxlrt233.dll",         FROM_GAME },
    { "Low-Level Engine.dll", "Low-Level Engine.dll", FROM_BUILD },
    { "Mss32.dll",            "Mss32.dll",            FROM_GAME },
    { "Miles Sound System Mixer.dll", "Miles Sound System Mixer.dll", FROM_BUILD },   /* Miles loads it */
    { "Mp3dec.asi",           "redist/win32/Mp3dec.asi", FROM_GAME, 2 },   /* Miles' MP3 provider */
    { "binkw32.dll",          "binkw32.dll",          FROM_GAME },
    { "Language.dll",         "Language.dll",         FROM_BUILD },
    { "Default.dll",          "Default.dll",          FROM_BUILD },
    { "TCP Protocol.dll",     "TCP Protocol.dll",     FROM_BUILD },
    { "DX7HRDisplay.dll",     "DX7HRDisplay.dll",     FROM_BUILD },
    { "DX7HRTnLDisplay.dll",  "DX7HRTnLDisplay.dll",  FROM_BUILD },
    { "DX7HRGame.dll",        "DX7HRGame.dll",        FROM_BUILD, 1 },   /* patches the system's d3dim700.dll; win32hle answers D3D itself */
    { "neoee.dll",            "neoee.dll",            FROM_BUILD },
    { "dreXmod.dll",          "dreXmod.dll",          FROM_BUILD },
};
#define NDLL (int)(sizeof k_dlls / sizeof k_dlls[0])
#ifndef NATIVE_MAX_W
#define NATIVE_MAX_W 6144                                 /* EE_RES default: native pixels up to this wide (headless-measured, STATUS) */
#endif
#define NIMG (NDLL + 1)                                   /* the exe last */

static pe_image g_img[NIMG];
static char     g_host[NIMG][1100];                       /* the file each was mapped from */
static const char *img_name(int i) { return i < NDLL ? k_dlls[i].as : k_game.exe; }

/* ---- exports ---- */
typedef struct {
    uint32_t Characteristics, TimeDateStamp;
    uint16_t MajorVersion, MinorVersion;
    uint32_t Name, Base, NumberOfFunctions, NumberOfNames;
    uint32_t AddressOfFunctions, AddressOfNames, AddressOfNameOrdinals;
} pe_export_dir;

static uint32_t resolve_in(const char *dll, const char *name, uint32_t ord);

static int find_img(const char *dll) {
    for (int i = 0; i < NIMG; i++)
        if (g_img[i].base && (!strcasecmp(img_name(i), dll) || !strcasecmp(k_dlls[i < NDLL ? i : 0].file, dll)))
            return i;
    return -1;
}
static int img_at(uint32_t base) {
    for (int i = 0; i < NIMG; i++) if (g_img[i].base && g_img[i].base == base) return i;
    return -1;
}

/* An export's VA, following a forwarder ("DLL.func" or "DLL.#N"). */
static uint32_t export_va(uint32_t base, uint32_t dir_rva, uint32_t dir_size, uint32_t rva) {
    if (!rva) return 0;
    if (rva >= dir_rva && rva < dir_rva + dir_size) {
        const char *fwd = (const char *)hle_ptr(base + rva);
        const char *dot = strchr(fwd, '.');
        if (!dot) return 0;
        char dll[80];
        snprintf(dll, sizeof dll, "%.*s.dll", (int)(dot - fwd), fwd);
        return dot[1] == '#' ? resolve_in(dll, NULL, (uint32_t)atoi(dot + 2)) : resolve_in(dll, dot + 1, 0);
    }
    return base + rva;
}

static const pe_export_dir *exports(uint32_t base, uint32_t *rva, uint32_t *size) {
    const uint8_t *h = hle_ptr(base);
    uint32_t nt = *(const uint32_t *)(h + 0x3C);
    *rva  = *(const uint32_t *)(h + nt + 24 + 96);
    *size = *(const uint32_t *)(h + nt + 24 + 100);
    return *rva ? (const pe_export_dir *)hle_ptr(base + *rva) : NULL;
}

static uint32_t by_name(uint32_t base, const char *name) {
    uint32_t drva, dsize;
    const pe_export_dir *e = exports(base, &drva, &dsize);
    if (!e) return 0;
    const uint32_t *names = hle_ptr(base + e->AddressOfNames);
    const uint16_t *ords  = hle_ptr(base + e->AddressOfNameOrdinals);
    const uint32_t *funcs = hle_ptr(base + e->AddressOfFunctions);
    uint32_t lo = 0, hi = e->NumberOfNames;               /* names are sorted */
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        int c = strcmp(name, (const char *)hle_ptr(base + names[mid]));
        if (!c) return export_va(base, drva, dsize, funcs[ords[mid]]);
        if (c < 0) hi = mid; else lo = mid + 1;
    }
    return 0;
}

static uint32_t by_ordinal(uint32_t base, uint32_t ord) {
    uint32_t drva, dsize;
    const pe_export_dir *e = exports(base, &drva, &dsize);
    if (!e || ord < e->Base || ord - e->Base >= e->NumberOfFunctions) return 0;
    const uint32_t *funcs = hle_ptr(base + e->AddressOfFunctions);
    return export_va(base, drva, dsize, funcs[ord - e->Base]);
}

/* A system DLL's import by ordinal, as win32hle names it ("dll#N"); Winsock 2
 * kept Winsock 1.1's ordinals except where k_ws2 says (taken from em4-recomp). */
static uint32_t system_ordinal(const char *dll, uint32_t ord) {
    char nm[96];
    size_t k = 0;
    for (; dll[k] && k < 80; k++) nm[k] = (char)(dll[k] >= 'A' && dll[k] <= 'Z' ? dll[k] + 32 : dll[k]);
    snprintf(nm + k, sizeof nm - k, "#%u", ord);
    uint32_t va = hle_resolve(nm);
    if (!va && !strncmp(nm, "ws2_32.dll#", 11)) {
        char alias[48];
        snprintf(alias, sizeof alias, "wsock32.dll#%u", ord);
        if ((va = hle_resolve(alias))) return va;
        static const struct { uint32_t ord; const char *name; } k_ws2[] = {
            { 1, "accept" }, { 18, "select" }, { 22, "shutdown" }, { 51, "gethostbyaddr" },
            { 55, "getservbyname" }, { 56, "getservbyport" }, { 151, "__WSAFDIsSet" } };
        for (size_t i = 0; i < sizeof k_ws2 / sizeof *k_ws2; i++)
            if (k_ws2[i].ord == ord && (va = hle_resolve(k_ws2[i].name))) return va;
    }
    return va;
}

/* dll!name (or dll#ord when name is NULL): a lifted DLL's export, else a shim. 0 if neither. */
void ee_fastcrt_register(void);
uint32_t ee_fastcrt_resolve(const char *name);
void ee_crt_register(void);
uint32_t ee_crt_resolve(const char *name);

static uint32_t resolve_in(const char *dll, const char *name, uint32_t ord) {
    /* the C runtime, native: printf, strings and math (ee_fastcrt.c), the rest (ee_crt.c);
     * nothing else answers these names (0: the bind's stub names the gap) */
    int msvcrt = !strcasecmp(dll, "msvcrt.dll");
    if (msvcrt || !strcasecmp(dll, "msvcp60.dll")) {
        uint32_t va = name && msvcrt ? ee_fastcrt_resolve(name) : 0;
        return va ? va : name ? ee_crt_resolve(name) : 0;
    }
    int i = find_img(dll);
    if (i >= 0) {
        uint32_t va = name ? by_name(g_img[i].base, name) : by_ordinal(g_img[i].base, ord);
        if (va) return va;
    }
    return name ? hle_resolve(name) : system_ordinal(dll, ord);
}

/* Bind one image's IAT. The stub names outlive the bind (strdup). */
static int bind(const pe_image *img, const char *who) {
    if (!img->import_rva) return 0;
    int missing = 0;
    typedef struct { uint32_t OriginalFirstThunk, TimeDateStamp, ForwarderChain, Name, FirstThunk; } desc_t;
    for (const desc_t *d = hle_ptr(img->base + img->import_rva); d->Name; d++) {
        const char *dll = hle_ptr(img->base + d->Name);
        uint32_t *ilt = hle_ptr(img->base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        uint32_t *iat = hle_ptr(img->base + d->FirstThunk);
        for (; *ilt; ilt++, iat++) {
            int byord = (*ilt & 0x80000000u) != 0;
            const char *name = byord ? NULL : (const char *)hle_ptr(img->base + *ilt + 2);
            uint32_t va = resolve_in(dll, name, *ilt & 0xFFFFu);
            if (!va) {
                char nm[200];
                if (byord) snprintf(nm, sizeof nm, "%s#%u", dll, *ilt & 0xFFFFu);
                else snprintf(nm, sizeof nm, "%s!%s", dll, name);
                fprintf(stderr, "[ee] %s: stub %s\n", who, nm);
                va = hle_resolve_or_stub(strdup(nm));
                missing++;
            }
            *iat = va;
        }
    }
    return missing;
}

/* ---- GetProcAddress / LoadLibrary over the lifted DLLs ---- */

/* The win32hle shim of that name registered after ours (module.c's), to chain to. */
static uint32_t chained(const char *name) {
    const char *n; uint32_t va, last = 0;
    for (int i = 0; hle_shim_at(i, &n, &va); i++) if (!strcmp(n, name)) last = va;
    return last;
}

/* EE_AILERR=1: SPIMActivateMixer (the sound plug-in's start) through a wrapper that
 * prints its result and Miles' last error */
static uint32_t g_spim_activate;
static void dbg_spim_activate(void) {
    uint32_t none[1], r = hle_call_guest(g_spim_activate, 0, none);
    uint32_t e = hle_call_guest(0x21102B60u, 0, none);  /* _AIL_last_error@0 */
    fprintf(stderr, "[ee] SPIMActivateMixer -> %u, AIL_last_error \"%s\"\n", r, e ? (const char *)hle_ptr(e) : "");
    RET(r, 0);
}
static const win32hle_shim k_dbg[] = { { "ee.dbg_spim_activate", dbg_spim_activate }, { 0, 0 } };

/* NeoEE's punch_hole (SOCKET) and get_peer, cdecl, from TCP Protocol's hook:
 * without a NeoEE lobby session they throw and catch their own C++
 * exceptions, which lifted code cannot. A throw comes back here instead
 * (hle_call_guest_catch); punch_hole then does what its catch(...) does, the
 * plain game port: SO_REUSEADDR and bind to 0.0.0.0:33334. get_peer gives the
 * port to connect to (host order; the hook leaves it on the stack for htons,
 * where the original 2001 DLL had push 0x8236), so its fallback is 33334 too.
 * Without a lobby session they always end there, after 5 s (punch_hole asks the
 * NeoEE server, then UPnP), and the throw cut short leaves NeoEE in a state that
 * broke the next game (abort(), or a jump into data). So by default they are not
 * called at all, only their fallback; EE_NEOEE_PUNCH=1 calls them. */
static uint32_t g_punch_hole, g_get_peer;
static int neoee_punch(void) { static int on = -1; if (on < 0) on = getenv("EE_NEOEE_PUNCH") != NULL; return on; }
static void ee_punch_hole(void) {
    int thrown = 1;
    uint32_t a[4] = { A32(0), A32(1), A32(2), A32(3) };          /* cdecl: extra ones are harmless */
    uint32_t r = neoee_punch() ? hle_call_guest_catch(g_punch_hole, 4, a, &thrown) : 0;
    if (thrown) {
        uint32_t s = A32(0), *one = hle_alloc(4);
        uint8_t *sa = hle_alloc(16);
        *one = 1;
        sa[0] = 2, sa[2] = 33334 >> 8, sa[3] = 33334 & 0xFF;     /* AF_INET, port (network order), INADDR_ANY */
        uint32_t so[5] = { s, 0xFFFFu, 4u, hle_va(one), 4u };    /* SOL_SOCKET, SO_REUSEADDR */
        uint32_t bi[3] = { s, hle_va(sa), 16u };
        uint32_t r1 = hle_call_guest(hle_resolve("setsockopt"), 5, so), r2 = hle_call_guest(hle_resolve("bind"), 3, bi);
        fprintf(stderr, "[ee] NeoEE punch_hole %s: the game port 33334 (setsockopt %d, bind %d)\n",
                neoee_punch() ? "gave up" : "skipped", (int)r1, (int)r2);
        hle_free(one), hle_free(sa);
        r = 0;
    }
    RET(r, 0);
}
static void ee_get_peer(void) {
    int thrown = 1;
    uint32_t a[6] = { A32(0), A32(1), A32(2), A32(3), A32(4), A32(5) };
    uint32_t r = neoee_punch() ? hle_call_guest_catch(g_get_peer, 6, a, &thrown) : 0;
    if (thrown) fprintf(stderr, "[ee] NeoEE get_peer %s: the game port 33334\n", neoee_punch() ? "gave up" : "skipped"), r = 33334;
    RET(r, 0);
}
static const win32hle_shim k_neoee[] = { { "ee.punch_hole", ee_punch_hole }, { "ee.get_peer", ee_get_peer }, { 0, 0 } };

void ee_GetProcAddress(void) {                            /* (hModule, name or ordinal) */
    uint32_t h = A32(0), n = A32(1);
    int i = img_at(h);
    if (i >= 0) {
        uint32_t va = n < 0x10000u ? by_ordinal(h, n) : by_name(h, (const char *)hle_ptr(n));
        if (va && n >= 0x10000u && getenv("EE_AILERR") && !strcmp((const char *)hle_ptr(n), "SPIMActivateMixer")) {
            static int reg;
            if (!reg) win32hle_register(k_dbg), reg = 1;
            g_spim_activate = va, va = hle_resolve("ee.dbg_spim_activate");
        }
        if (va && n >= 0x10000u && !strcasecmp(img_name(i), "neoee.dll")) {
            const char *nm = (const char *)hle_ptr(n);
            int ph = !strcmp(nm, "punch_hole"), gp = !strcmp(nm, "get_peer");
            static int reg;
            if ((ph || gp) && !reg) win32hle_register(k_neoee), reg = 1;
            if (ph) g_punch_hole = va, va = hle_resolve("ee.punch_hole");
            if (gp) g_get_peer = va, va = hle_resolve("ee.get_peer");
        }
        if (!va && n >= 0x10000u) va = hle_resolve((const char *)hle_ptr(n));   /* a shim of that name */
        if (!va) {
            fprintf(stderr, "[ee] GetProcAddress(%s, %s%s): not exported\n", img_name(i),
                    n < 0x10000u ? "#" : "", n < 0x10000u ? "" : (const char *)hle_ptr(n));
            hle_set_last_error(127);                      /* ERROR_PROC_NOT_FOUND */
        }
        RET(va, 2);
    }
    uint32_t args[2] = { h, n };
    RET(hle_call_guest(chained("GetProcAddress"), 2, args), 2);
}

/* A DLL in the game folder that is not lifted (Miles' filters and 3D providers,
 * dgVoodoo's D3DImm.dll, the Discord and stats plug-ins) is "not found": mapped
 * without its code, as win32hle would, it would only fill the module table and
 * crash once called. Lifted and system DLLs go on to win32hle's LoadLibraryA. */
static char g_game[1024];
/* noentry-2 DLLs: how often loaded, and their writable sections as before the first DllMain
 * (imports bound), so a load after the last FreeLibrary starts from a fresh image */
static int g_loads[NIMG];
static struct { int n; uint32_t va[8], size[8]; uint8_t *copy[8]; } g_wsnap[NIMG];
static void wsnap_take(int idx) {
    uint32_t base = g_img[idx].base, nt = base + MEM32(base + 0x3C);
    uint32_t nsec = MEM16(nt + 6), sec = nt + 24 + MEM16(nt + 20);
    for (uint32_t s = 0; s < nsec && g_wsnap[idx].n < 8; s++, sec += 40) {
        uint32_t vs = MEM32(sec + 8), rva = MEM32(sec + 12), ch = MEM32(sec + 36);
        if (!(ch & 0x80000000u) || !vs) continue;        /* IMAGE_SCN_MEM_WRITE */
        int k = g_wsnap[idx].n++;
        g_wsnap[idx].va[k] = base + rva, g_wsnap[idx].size[k] = vs;
        g_wsnap[idx].copy[k] = malloc(vs);
        memcpy(g_wsnap[idx].copy[k], hle_ptr(base + rva), vs);
    }
}
static void wsnap_restore(int idx) {
    for (int k = 0; k < g_wsnap[idx].n; k++) memcpy(hle_ptr(g_wsnap[idx].va[k]), g_wsnap[idx].copy[k], g_wsnap[idx].size[k]);
}

static uint32_t load_library(uint32_t name_va) {
    const char *name = name_va ? (const char *)hle_ptr(name_va) : NULL;
    int idx = -1;
    if (name) {
        const char *b = name + strlen(name);
        while (b > name && b[-1] != '\\' && b[-1] != '/' && b[-1] != ':') b--;
        idx = find_img(b);
        int lifted = idx >= 0;
        char host[1400];
        snprintf(host, sizeof host, "%s/%s", g_game, b);
        for (char *p = host + strlen(g_game); *p; p++) if (*p == '\\') *p = '/';
        if (!lifted && access(host, F_OK) == 0) {
            if (win32hle_trace) fprintf(stderr, "[ee] LoadLibrary(%s): not lifted, not found\n", name);
            hle_set_last_error(126);                      /* ERROR_MOD_NOT_FOUND */
            return 0;
        }
        if (!lifted && strcasestr(name, "redist")) { hle_set_last_error(126); return 0; }   /* Miles' filters and providers */
    }
    uint32_t args[1] = { name_va };
    uint32_t h = hle_call_guest(chained("LoadLibraryA"), 1, args);
    if (h && idx >= 0 && idx < NDLL && k_dlls[idx].noentry == 2 && g_loads[idx]++ == 0) {
        if (g_wsnap[idx].n) wsnap_restore(idx); else wsnap_take(idx);
        uint32_t a[3] = { g_img[idx].base, 1 /* DLL_PROCESS_ATTACH */, 0 };
        uint32_t ok = hle_call_guest(g_img[idx].entry, 3, a);
        fprintf(stderr, "[ee] %s DllMain (on LoadLibrary) -> %u\n", k_dlls[idx].as, ok);
    }
    return h;
}
void ee_LoadLibraryA(void) { RET(load_library(A32(0)), 1); }
/* LoadLibraryExA(name, hFile, flags): the flags (as data file, altered search path) change nothing here */
void ee_LoadLibraryExA(void) { RET(load_library(A32(0)), 3); }

/* FreeLibrary: the last one of a noentry-2 DLL unloads it as Windows would (DLL_PROCESS_DETACH;
 * the next LoadLibrary starts it from its first state, wsnap). */
void ee_FreeLibrary(void) {
    uint32_t h = A32(0);
    for (int i = 0; i < NDLL; i++)
        if (k_dlls[i].noentry == 2 && g_img[i].base == h && g_loads[i] && --g_loads[i] == 0) {
            uint32_t a[3] = { h, 0 /* DLL_PROCESS_DETACH */, 0 };
            uint32_t ok = hle_call_guest(g_img[i].entry, 3, a);
            fprintf(stderr, "[ee] %s DllMain (on FreeLibrary) -> %u\n", k_dlls[i].as, ok);
        }
    uint32_t args[1] = { h };
    RET(hle_call_guest(chained("FreeLibrary"), 1, args), 1);
}

/* ---- run-time code patches ---- */
static void check_patches(const char *when) {
    const char *list = getenv("EE_PATCHES"), *dump = getenv("EE_PATCHDUMP");
    for (int m = 0; m < NIMG; m++) {
        if (!g_img[m].base) continue;
        FILE *f = fopen(g_host[m], "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        long fn = ftell(f);
        fseek(f, 0, SEEK_SET);
        uint8_t *file = malloc((size_t)fn);
        if (!file || fread(file, 1, (size_t)fn, f) != (size_t)fn) { fclose(f); free(file); continue; }
        fclose(f);
        uint32_t nt = *(uint32_t *)(file + 0x3C);
        uint16_t nsec = *(uint16_t *)(file + nt + 6);
        uint8_t *sec = file + nt + 24 + *(uint16_t *)(file + nt + 20);
        int ranges = 0, bytes = 0;
        for (int s = 0; s < nsec; s++, sec += 40) {
            uint32_t vs = *(uint32_t *)(sec + 8), rva = *(uint32_t *)(sec + 12);
            uint32_t rawn = *(uint32_t *)(sec + 16), raw = *(uint32_t *)(sec + 20), ch = *(uint32_t *)(sec + 36);
            if (!(ch & 0x20000000u) && (!list || (ch & 0x80000000u))) continue;   /* executable sections (EE_PATCHES also read-only data: constants patched at run time) */
            uint32_t n = vs < rawn ? vs : rawn;
            const uint8_t *mem = hle_ptr(g_img[m].base + rva);
            for (uint32_t k = 0; k < n; k++) {
                if (mem[k] == file[raw + k]) continue;
                uint32_t e = k;
                while (e < n && (mem[e] != file[raw + e] || (e + 1 < n && mem[e + 1] != file[raw + e + 1]))) e++;
                if (list) fprintf(stderr, "[ee]   %s patched 0x%08X..0x%08X (%u bytes)\n",
                                  img_name(m), g_img[m].base + rva + k, g_img[m].base + rva + e, e - k);
                ranges++, bytes += (int)(e - k);
                if (dump) memcpy(file + raw + k, mem + k, e - k);
                k = e;
            }
        }
        if (ranges) {
            fprintf(stderr, "[ee] %s: %s has %d patched code ranges, %d bytes\n", when, img_name(m), ranges, bytes);
            if (dump) {
                char out[1300];
                mkdir(dump, 0755);
                snprintf(out, sizeof out, "%s/%s", dump, strrchr(g_host[m], '/') + 1);
                FILE *o = fopen(out, "wb");
                if (o) fwrite(file, 1, (size_t)fn, o), fclose(o), fprintf(stderr, "[ee]   -> %s\n", out);
            }
        }
        free(file);
    }
}
static void check_patches_at_exit(void) {
    if (getenv("EE_DXM_DUMP")) {                          /* dreXmod's data (camera settings, pointers into the exe's globals) */
        const uint32_t b = 0x10700000u - 0x10000000u;
        for (uint32_t a = 0x100e3e30u; a < 0x100e3e50u; a += 4) fprintf(stderr, "[dxm] cfg %08X = %08X (%g)\n", a, MEM32(a + b), *(float *)&MEM32(a + b));
        { static const uint32_t ex[] = { 0x9183C8, 0x82C5C4, 0x82C700, 0x82C704, 0x91328C, 0x913284, 0x918D2C, 0x918D30, 0x918D34, 0x918D38, 0x918D40, 0x918DC4, 0x91986C };
          for (unsigned i = 0; i < sizeof ex / sizeof *ex; i++) fprintf(stderr, "[dxm] exe %08X = %08X (%g)\n", ex[i], MEM32(ex[i]), *(float *)&MEM32(ex[i])); }
        for (uint32_t a = 0x100e87a0u; a < 0x100e8840u; a += 4) {
            uint32_t v = MEM32(a + b);
            fprintf(stderr, "[dxm] var %08X = %08X", a, v);
            if (v >= 0x400000u && v < 0x1000000u) fprintf(stderr, "  -> %08X (%g)", MEM32(v), *(float *)&MEM32(v));
            fprintf(stderr, "\n");
        }
    }
    check_patches("at exit");
    if (getenv("EE_AILERR")) {                            /* Miles' last error (AIL_last_error, Mss32.dll) */
        uint32_t none[1], s = hle_call_guest(0x21102B60u, 0, none);
        fprintf(stderr, "[ee] AIL_last_error: %s\n", s ? (const char *)hle_ptr(s) : "(none)");
    }
}

/* NeoEE's TCP Protocol.dll is patched for the packed 2022 exe: its hook calls
 * LoadLibraryA/GetProcAddress/FreeLibrary through that exe's import slots
 * (0xB2F2E8/0xB2F244/0xB2F1A8) and keeps its names and state in the exe's
 * .neoee section (0xF6F000). The 2017 exe we lift has neither, so both pages
 * are made here: the slots point at the shims, .neoee is read from the packed
 * exe beside it. */
static void neoee_exe_pages(const char *game) {
#ifdef EE_AOC
    /* AoC's hook takes the names from the packed exe's code, where NeoEE wrote them
     * into padding (NOPs in the unpacked exe we lift): neoee.dll, punch_hole, get_peer */
    static const struct { uint32_t va; const char *s; } k_names[] = { { 0x7C2E13u, "neoee.dll" }, { 0x7C30F2u, "punch_hole" }, { 0x7C3375u, "get_peer" } };
    for (int i = 0; i < 3; i++) {
        uint8_t *p = hle_ptr(k_names[i].va);
        size_t n = strlen(k_names[i].s) + 1, k = 0;
        while (k < n && p[k] == 0x90) k++;
        if (k == n) memcpy(p, k_names[i].s, n);
        else fprintf(stderr, "[ee] 0x%08X is not padding: %s not written\n", k_names[i].va, k_names[i].s);
    }
#endif
    if (!hle_vm_reserve(k_game.iat_page, 0x1000u) || !hle_vm_reserve(k_game.neoee_page, 0x1000u)) {
        fprintf(stderr, "[ee] the packed exe's pages are taken\n");
        return;
    }
    MEM32(k_game.iat_free) = hle_resolve("FreeLibrary");
    MEM32(k_game.iat_gpa) = hle_resolve("GetProcAddress");
    MEM32(k_game.iat_lla) = hle_resolve("LoadLibraryA");
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", game, k_game.exe);
    FILE *f = fopen(path, "rb");
    uint8_t h[0x1000];
    size_t n = f ? fread(h, 1, sizeof h, f) : 0;
    uint32_t pe = n >= 0x40 ? *(uint32_t *)(h + 0x3C) : 0;
    if (pe && pe + 0x18 < n) {
        unsigned ns = *(uint16_t *)(h + pe + 6), opt = *(uint16_t *)(h + pe + 20);
        for (unsigned i = 0; i < ns; i++) {
            const uint8_t *sh = h + pe + 24 + opt + 40 * i;
            if (sh + 40 > h + n || memcmp(sh, ".neoee", 7)) continue;
            uint32_t va = *(uint32_t *)(sh + 12), raw = *(uint32_t *)(sh + 20), sz = *(uint32_t *)(sh + 16);
            if (va + 0x400000u == k_game.neoee_page && sz <= 0x1000u && !fseek(f, (long)raw, SEEK_SET) &&
                fread(hle_ptr(k_game.neoee_page), 1, sz, f) == sz) {
                fclose(f);
                return;
            }
        }
    }
    if (f) fclose(f);
    fprintf(stderr, "[ee] %s: no .neoee section, NeoEE's TCP hook will fail\n", path);
}

/* a crash's host backtrace on stderr (the lifted functions are named
 * sub_<VA>), as macOS throttles its own reports */
static void crash_trace(int sig, siginfo_t *si, void *uc) {
    void *fr[48];
    int n = backtrace(fr, 48);
    uintptr_t off = (uintptr_t)si->si_addr - (uintptr_t)g_mem_base;    /* the guest VA, if it is one */
    (void)uc;
    if (off >> 32) fprintf(stderr, "[ee] signal %d at host %p, host backtrace:\n", sig, si->si_addr);
    else fprintf(stderr, "[ee] signal %d at guest 0x%08X, host backtrace:\n", sig, (unsigned)off);
    backtrace_symbols_fd(fr, n, 2);
    signal(sig, SIG_DFL);
    raise(sig);
}

static int map_module(const char *host, const char *guest_name, pe_image *img, int main_image) {
    if (recomp_pe_map(host, img) != 0) return 1;
    if (img->base != img->image_base) {
        fprintf(stderr, "[ee] %s not at its base 0x%08X: the lift would be wrong\n", host, img->image_base);
        return 1;
    }
    char guest[300];
    snprintf(guest, sizeof guest, "C:\\%s", guest_name);
    hle_module_add(guest, img->base, img->resource_rva, img->resource_size, main_image);
    /* implicit TLS (IMAGE_DIRECTORY_ENTRY_TLS): NeoEE's and dreXmod's MSVC 14
     * thread-safe statics keep their epoch in it */
    const uint8_t *h = hle_ptr(img->base);
    uint32_t nt = *(const uint32_t *)(h + 0x3C);
    uint32_t tls = *(const uint32_t *)(h + nt + 24 + 96 + 9 * 8);
    if (tls) {
        const uint32_t *d = hle_ptr(img->base + tls);              /* start, end, &index, callbacks, zerofill (VAs) */
        hle_tls_register(d[0], d[1], d[2], d[4]);
        if (d[3] && MEM32(d[3])) fprintf(stderr, "[ee] %s: TLS callbacks not run\n", guest_name);
    }
    return 0;
}

static void user_dir(char *out, size_t n) {
    const char *env = getenv("EE_USER");
    if (env && *env) snprintf(out, n, "%s", env);
    else snprintf(out, n, "%s/Library/Application Support/%s", getenv("HOME") ? getenv("HOME") : ".", k_game.user);
    for (char *p = out + 1; *p; p++)                      /* every level: without it the overlay is off, writes go to the game */
        if (*p == '/') *p = 0, mkdir(out, 0755), *p = '/';
    mkdir(out, 0755);
}

void ee_script_start(const char *path, void (*inner_pump)(void));
int ee_mouse_follow(int x, int y, int *dx, int *dy);
int ee_dx7_display_pixels(int *w, int *h);              /* dx7.c */
int ee_menu_w, ee_menu_h;                                 /* the menus' resolution (src/fix/ee.c): the game's */

/* Music (DirectMusic, dmusic.c) as the game has it; EE_NOMUSIC=1 off. Before dmusic.c, and after an
 * EE_NOMUSIC run, it is off in the saved registry: without the marker set it is switched on once. */
static void music_setting(const char *reg, const char **keys, int nkeys) {
    int nomusic = getenv("EE_NOMUSIC") && atoi(getenv("EE_NOMUSIC")), marked = 0;
    char line[512];
    FILE *f = fopen(reg, "r");
    while (f && !marked && fgets(line, sizeof line, f)) marked = strstr(line, "\\ee-recomp Music=dword:0x1") != NULL;
    if (f) fclose(f);
    if (marked && !nomusic) return;
    for (int k = 0; k < nkeys; k++) hle_reg_set_dword(0x80000001u, keys[k], "Music Enabled", !nomusic);
    hle_reg_set_dword(0x80000001u, keys[0], "ee-recomp Music", !nomusic);
}

int main(int argc, char **argv) {
    const char *home = getenv("HOME") ? getenv("HOME") : ".";
    char game[1024], build[1024], user[1100];
    /* NULL reads as zeros unless asked not to (HLE_NULL_READ=0), as in em4-recomp: the sound
     * plug-in reads a sample whose wave data did not load (SPIMSetChannelSample) */
    setenv("HLE_NULL_READ", "1", 0);
    /* Waits on events/semaphores/mutexes without the machine, woken by the object (win32hle HLE_WAIT_PEEK, STATUS 23.11.):
     * 14-30 % less CPU at a frame cap, network sync unchanged. HLE_WAIT_PEEK=0: the old polling. */
    setenv("HLE_WAIT_PEEK", "1", 0);
    /* the game's cursor follows the Mac's pointer (ee_script.c); EE_MOUSE_RELATIVE=1: the
     * old way, relative motion, the Mac's points times 4 (HLE_MOUSE_SCALE) as the game moves
     * its cursor a pixel per 4 mickeys */
    if (getenv("EE_MOUSE_RELATIVE")) setenv("HLE_MOUSE_SCALE", "4", 0);
    else hle_dinput_mouse_hook = ee_mouse_follow;
    if (!getenv("EE_NOCRASHTRACE")) {
        struct sigaction sa = { 0 };
        sa.sa_sigaction = crash_trace, sa.sa_flags = SA_SIGINFO;
        sigaction(SIGBUS, &sa, NULL), sigaction(SIGSEGV, &sa, NULL);
    }
    const char *env = getenv("EE_GAME");
    snprintf(game, sizeof game, "%s", env && *env ? env : "");
    if (!game[0]) snprintf(game, sizeof game, "%s/Games/%s", home, k_game.dir);
#ifndef EE_AOC
    { extern void ee_camera_load(const char *); ee_camera_load(game); }   /* dreXmod.config <Camera> (src/ee_camera.c) */
#endif
    env = getenv("EE_BUILD");
    if (env && *env) snprintf(build, sizeof build, "%s", env);
#ifdef EE_AOC
    else if (!realpath("build/aoc", build)) snprintf(build, sizeof build, "build/aoc");
#else
    else if (!realpath("build", build)) snprintf(build, sizeof build, "build");
#endif
    user_dir(user, sizeof user);
    if (chdir(game) != 0) { perror(game); return 66; }
    snprintf(g_game, sizeof g_game, "%s", game);
    hle_set_drive('C', game);
    hle_set_overlay(game, user);
    fprintf(stderr, "[ee] game %s, user %s\n", game, user);

    /* The registry: defaults first, then what the game saved (<user>/registry.txt, written on every change). */
    char opts[200];
    snprintf(opts, sizeof opts, "%s\\Game Options", k_game.key);
    const char *k_keys[] = { k_game.key, opts };
    static char reg[1200];
    snprintf(reg, sizeof reg, "%s/registry.txt", user);
    hle_reg_load(reg);
#ifdef EE_AOC
    /* The Art of Conquest wants the base game installed and reads its data
     * from there (textures such as "Convert Pointer.tga" are only in the base
     * game's data.ssa): the base game is drive D:, and its key says so (AoC has
     * a registry of its own here; set after loading it, so a saved value does
     * not win). $EE_BASEGAME, else ~/Games/EmpireEarth. */
    {
        char base[1024];
        const char *b = getenv("EE_BASEGAME");
        if (b && *b) snprintf(base, sizeof base, "%s", b); else snprintf(base, sizeof base, "%s/Games/EmpireEarth", home);
        hle_set_drive('D', base);
        hle_reg_set_string(0x80000001u, "Software\\SSSI\\Empire Earth", "Installed From Volume", "D:");
        hle_reg_set_string(0x80000001u, "Software\\SSSI\\Empire Earth", "Installed From Directory", "\\");
    }
#endif
    music_setting(reg, k_keys, 2);

    win32hle_register(ee_shims);                          /* ahead of win32hle's own */
    win32hle_register(ee_dx7);                            /* DirectX 7 on OpenGL (dx7.c) */
    ee_dmusic_register();                                 /* DirectMusic's classes (dmusic.c) */
    win32hle_register(ee_shims_base);
    win32hle_register(ee_wide);
    ee_fastcrt_register();
    ee_crt_register();
    recomp_host_init();
    /* the window's drawable has the display's pixels (Retina); dx7.c scales the game's picture into
     * it, the window and the mouse stay in points. EE_HIDPI=0: a drawable in points, as before */
    if (!getenv("EE_HIDPI") || atoi(getenv("EE_HIDPI")) > 0) setenv("HLE_GL_HIGHDPI", "1", 0);
    hle_screen_open_gl(k_game.title, getenv("EE_WINDOW") == NULL, getenv("EE_HEADLESS") != NULL);
    {   /* The game's resolution is the display's, set over the saved one on every start: its pixels
         * (Retina: twice the points, sharp; the menus' fonts scale with it, dx7.c x_CreateFontA) up to EE_NATIVE_MAX
         * wide (default NATIVE_MAX_W, see STATUS "Bildschirmwahl"), above that half of them (exact at any factor, unlike
         * the points), headless the SDL desktop mode (as em4-recomp's EM4_AUTORES).
         * EE_WINDOW=1 without EE_RES: a window of 90 % of the display (points), its aspect kept.
         * EE_RES=<w>x<h> another, EE_RES=points the points, EE_RES=native the pixels (also above the limit), EE_RES=0 the saved one */
        int w = 0, h = 0;
        const char *r = getenv("EE_RES");
        int want_native = r && !strcmp(r, "native");
        if (!r || !*r || want_native) {                          /* dx7.c's mode list offers it (ee_menu_w/h) */
            if (getenv("EE_WINDOW") && !want_native) {
                int dw, dh;
                if (hle_screen_desktop(&dw, &dh) && dw > 0 && dh > 0) {
                    w = (int)(dw * 0.9) & ~1, h = (int)((double)w * dh / dw + 0.5) & ~1;
                    fprintf(stderr, "[ee] window %dx%d points of the display's %dx%d\n", w, h, dw, dh);
                }
            }
            if (!w && !ee_dx7_display_pixels(&w, &h)) w = h = 0, hle_screen_desktop(&w, &h);
            else if (!w) {
                int lim = getenv("EE_NATIVE_MAX") ? atoi(getenv("EE_NATIVE_MAX")) : NATIVE_MAX_W;
                if (!want_native && lim > 0 && w > lim) {
                    fprintf(stderr, "[ee] display %dx%d pixels is above EE_NATIVE_MAX %d: half of it\n", w, h, lim);
                    w = (w / 2) & ~1, h = (h / 2) & ~1;
                }
            }
        } else if (!strcmp(r, "points")) hle_screen_desktop(&w, &h);
        else sscanf(r, "%dx%d", &w, &h);
        if (w >= 640 && h >= 480) {
            ee_menu_w = w, ee_menu_h = h;
            hle_reg_set_dword(0x80000001u, k_game.key, "Game Window Width", (uint32_t)w);
            hle_reg_set_dword(0x80000001u, k_game.key, "Game Window Height", (uint32_t)h);
            fprintf(stderr, "[ee] resolution %dx%d%s\n", w, h, r && *r ? " (EE_RES)" : " (display)");
        }
    }
    if (getenv("EE_SCRIPT")) ee_script_start(getenv("EE_SCRIPT"), hle_screen_pump);   /* an absolute path: the cwd is the game's */

    static char cmdline[1024];
    int at = snprintf(cmdline, sizeof cmdline, "\"C:\\%s\"", k_game.exe);
    for (int i = 1; i < argc && at < (int)sizeof cmdline; i++)
        at += snprintf(cmdline + at, sizeof cmdline - (size_t)at, " %s", argv[i]);
    hle_set_command_line(cmdline);
    win32hle_trace = getenv("EE_TRACE") != NULL;          /* every import call */

    for (int i = 0; i < NIMG; i++) {
        if (i == NDLL) snprintf(g_host[i], sizeof g_host[i], "%s/dlls/%s", build, k_game.exe);
        else if (k_dlls[i].from == FROM_BUILD) snprintf(g_host[i], sizeof g_host[i], "%s/dlls/%s", build, k_dlls[i].file);
        else snprintf(g_host[i], sizeof g_host[i], "%s/%s", game, k_dlls[i].file);
        if (map_module(g_host[i], img_name(i), &g_img[i], i == NDLL)) return 2;
    }
    hle_set_module_path(g_host[NDLL]);

    int missing = 0;
    for (int i = 0; i < NIMG; i++) missing += bind(&g_img[i], img_name(i));
    neoee_exe_pages(game);
    fprintf(stderr, "[ee] %d imports left to stubs\n", missing);

    for (int i = 0; i < NDLL; i++) {
        uint32_t args[3] = { g_img[i].base, 1 /* DLL_PROCESS_ATTACH */, 0 };
        if (k_dlls[i].noentry) continue;
        uint32_t ok = g_img[i].entry != g_img[i].base ? hle_call_guest(g_img[i].entry, 3, args) : 1;
        fprintf(stderr, "[ee] %s DllMain -> %u\n", k_dlls[i].as, ok);
        if (!ok) return 3;
    }
    check_patches("after DllMain");

    atexit(check_patches_at_exit);
    if (getenv("EE_STOP_AFTER_INIT")) return 0;

    uint32_t none[1];
    return (int)hle_call_guest(g_img[NDLL].entry, 0, none);
}
