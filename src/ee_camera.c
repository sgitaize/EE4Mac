/*
 * ee_camera.c - dreXmod's camera settings (dreXmod.config <Camera>: Zoom MaxZ/FOV/Fog/Style, Rotation Pitch)
 * for the lifted exe. dreXmod hooks (detours into the exe's code, which lifted code does not see) the camera
 * reset 0x58E26B+6 and, once, patches the operand of the initial pitch (0x515689 fld [0x82C5C4] -> a variable);
 * both only write the exe's camera globals, so here the same writes are made from an override of 0x58E26B
 * (src/fix/ee.c) and once at start. Decoded from dreXmod.dll 3.4 (0x10019AF0 and 0x10019960; checked
 * against the values it leaves in memory when its patch thread runs: EE_DXM_THREAD / EE_DXM_DUMP):
 *   0x82C700 (rdata, zoom-out limit, stock -20.5)   = -MaxZ * 0.99      0x82C704 (fog, stock 35) = Fog * 0.99
 *   0x91328C (field of view, stock 0.5236)           = FOV * 0.99        0x918DC4 (zoom style)    = Style
 *   0x913284 = pitch rad = -min(|Pitch|, 88) deg     0x82C5C4 (initial pitch, stock -30 deg) = the same
 *   0x918D2C..38 = the quaternion of (pitch rad, 0, pi/4)   0x918D40 = 0x82C700
 * dreXmod's second hook (0x58F4E7, the flag 0x91986C := 1 path) restores the stock values for that mode;
 * it sits in the middle of a lifted function and is not reproduced (that mode keeps the custom values).
 * EE_CAMERA=0 switches it off (the stock camera); the base game only (the AoC exe has other addresses).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "recomp_types.h"
#include "win32hle.h"

static int g_on, g_style;
static float g_maxz, g_fov, g_fog, g_pitch;

static int tag_float(const char *s, const char *tag, float *out) {
    char open[32];
    snprintf(open, sizeof open, "<%s>", tag);
    const char *p = strstr(s, open);
    if (!p) return 0;
    *out = (float)atof(p + strlen(open));
    return 1;
}
void ee_camera_load(const char *gamedir) {
    const char *e = getenv("EE_CAMERA");
    if ((e && atoi(e) == 0 && *e) || !gamedir) return;
    char path[1400];
    snprintf(path, sizeof path, "%s/dreXmod.config", gamedir);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    static char buf[65536];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    char *c = strstr(buf, "<Camera>"), *ce = c ? strstr(c, "</Camera>") : NULL;
    if (!c || !ce) return;
    *ce = 0;
    float en = 0, st = 0;
    if (!tag_float(c, "Enabled", &en) || en == 0) return;
    if (!tag_float(c, "MaxZ", &g_maxz) || !tag_float(c, "FOV", &g_fov) || !tag_float(c, "Fog", &g_fog) ||
        !tag_float(c, "Style", &st) || !tag_float(c, "Pitch", &g_pitch)) return;
    g_style = (int)st;
    g_on = g_pitch != 0;                                 /* dreXmod: a zero pitch leaves the camera alone */
    if (g_on) fprintf(stderr, "[camera] dreXmod: MaxZ %g FOV %g Fog %g Style %d Pitch %g\n", g_maxz, g_fov, g_fog, g_style, g_pitch);
}
static float *F(uint32_t va) { return (float *)hle_ptr(va); }
void ee_camera_apply(void) {
    if (!g_on) return;
    if (getenv("EE_CAMERA_TRACE")) fprintf(stderr, "[camera] apply (FOV was %g, style %d)\n", *F(0x91328C), *(int32_t *)hle_ptr(0x918DC4));
    float p = fabsf(g_pitch) < 88.f ? fabsf(g_pitch) : 88.f;
    float rad = (float)((double)p * -0.017453292519943295);
    *F(0x82C700) = g_maxz * -0.99f;
    *F(0x91328C) = g_fov * 0.99f;
    *F(0x82C704) = g_fog * 0.99f;
    *(int32_t *)hle_ptr(0x918DC4) = g_style;
    *F(0x913284) = rad;
    *F(0x82C5C4) = rad;                                   /* dreXmod's operand patch: the initial pitch = this variable */
    /* quaternion of the angles (rad, 0, pi/4), each times 0.5 as dreXmod's 0x10019960 */
    double a = (double)rad * 0.5, c = 0.7853981852531433 * 0.5;
    double fa = sin(a), ga = cos(a), fb = 0, gb = 1, fc = sin(c), gc = cos(c);
    double x7 = fc * fb, x6 = gc * gb, x3 = fc * gb, x4 = gc * fb;
    double w = x6 * fa - x7 * ga;
    double x1 = x4 * ga + x3 * fa, z = x3 * ga - x4 * fa, y = x7 * fa + x6 * ga;
    double o[4] = { w, x1, z, y };
    float q[4] = { (float)o[0], (float)o[1], (float)o[2], (float)o[3] };
    float n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    q[0] /= n, q[1] /= n, q[2] /= n, q[3] /= n;
    *F(0x918D2C) = q[0], *F(0x918D30) = q[1], *F(0x918D34) = q[2], *F(0x918D38) = q[3];
    *F(0x918D40) = *F(0x82C700);
}
