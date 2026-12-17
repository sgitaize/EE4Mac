/*
 * ee_trace.c - function-entry tracing for lifts built with -DRECOMP_TRACE
 * (make TRACE_IMAGES="mss32 mssmixer"): RECOMP_ENTER calls recomp_trace_enter.
 *
 *   EE_FIRSTHIT=<lo>:<hi>   the first entry to each function in [lo, hi) (hex), with its first three args
 *   EE_ARGTRACE=<va>,...    every entry to these functions (hex), with the first four args;
 *                           <va>/<n> also prints arg n (1-4) as a string,
 *                           <va>* the dwords args 1 and 2 point to (out-parameters, references),
 *                           <va>@<off>[@<off>...] dwords of the object arg 1 points to (hex offsets)
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "recomp_types.h"
#include "win32hle.h"

static int g_init;
static uint32_t g_lo, g_hi, g_at[16], g_str[16], g_off[16][8];
static int g_deref[16], g_noff[16];
static int g_at_n;
static uint8_t *g_seen;
void recomp_trace_enter(uint32_t va) {
    if (!g_init) {
        g_init = 1;
        const char *f = getenv("EE_FIRSTHIT"), *a = getenv("EE_ARGTRACE");
        if (f && sscanf(f, "%x:%x", &g_lo, &g_hi) == 2 && g_hi > g_lo) g_seen = calloc((g_hi - g_lo) / 8 + 1, 1);
        for (const char *p = a; p && *p && g_at_n < 16; p = strchr(p, ',') ? strchr(p, ',') + 1 : NULL)
        {
            char *e;
            g_at[g_at_n] = (uint32_t)strtoul(p, &e, 16);
            g_str[g_at_n] = *e == '/' ? (uint32_t)atoi(e + 1) : 0;
            g_deref[g_at_n] = *e == '*';
            while (*e == '@' && g_noff[g_at_n] < 8) g_off[g_at_n][g_noff[g_at_n]++] = (uint32_t)strtoul(e + 1, &e, 16);
            g_at_n++;
        }
    }
    if (g_seen && va >= g_lo && va < g_hi && !(g_seen[(va - g_lo) >> 3] & (1u << ((va - g_lo) & 7)))) {
        g_seen[(va - g_lo) >> 3] |= (uint8_t)(1u << ((va - g_lo) & 7));
        fprintf(stderr, "[first] %08X (%08X %08X %08X)\n", va, MEM32(g_esp + 4), MEM32(g_esp + 8), MEM32(g_esp + 12));
    }
    for (int i = 0; i < g_at_n; i++)
        if (g_at[i] == va)
        {
            uint32_t s = g_str[i] ? MEM32(g_esp + 4 * g_str[i]) : 0;
            fprintf(stderr, "[args] %08X %08X %08X %08X %08X%s%.80s%s\n", va, MEM32(g_esp + 4), MEM32(g_esp + 8), MEM32(g_esp + 12),
                    MEM32(g_esp + 16), s ? " \"" : "", s ? (const char *)hle_ptr(s) : "", s ? "\"" : "");
            if (g_deref[i])
                fprintf(stderr, "[args] %08X *1=%08X *2=%08X\n", va, MEM32(MEM32(g_esp + 4)), MEM32(MEM32(g_esp + 8)));
            for (int k = 0; k < g_noff[i]; k++)
                fprintf(stderr, "%s+%X=%08X%s", k ? " " : "[args] obj ", g_off[i][k], MEM32(MEM32(g_esp + 4) + g_off[i][k]),
                        k == g_noff[i] - 1 ? "\n" : "");
        }
}
