/*
 * dmusic.c - DirectMusic (the DirectX 7 interfaces) for Low-Level Engine.dll's
 * SEConductor, on GothicKit/dmusic (vendor/dmusic: segments, styles, bands and
 * DLS collections, rendered by its TinySoundFont synthesizer).
 *
 * What the conductor uses (SEConductor::InitializeConductor and friends):
 *   CoCreateInstance  DirectMusicLoader, DirectMusicComposer, DirectMusicPerformance
 *   loader            SetSearchDirectory, EnableCache, GetObject (a segment by file name)
 *   performance       Init (-> IDirectMusic), AddPort, AssignPChannelBlock,
 *                     SetNotificationHandle, AddNotificationType, SetGlobalParam
 *                     (AutoDownload, MasterGrooveLevel = the intensity), PlaySegment
 *                     (0x4000 primary, 0x4080 secondary, 0x4100 queued), Stop,
 *                     GetTime, GetSegmentState, CloseDown
 *   IDirectMusic      GetDefaultPort, CreatePort, EnumPort, Activate
 *   port              GetCaps, SetNumChannelGroups, Activate, QueryInterface(IKsControl)
 *   IKsControl        KsProperty: volume, effects (reverb on/off), Waves reverb
 *   composer          AutoTransition (TransitionTo: groove/fill/intro/break/end, at a measure)
 *   segment           Get/SetRepeats, SetParam(Download/Unload), GetParam(style, for motifs)
 *   segment state     GetSegment
 *
 * One library performance renders into an SDL audio device of its own (44100 Hz
 * stereo); its callback only calls the library, under g_mx, as do the shims.
 * Motifs (secondary segments) are not handed out: the engine (SEScore::
 * CreateSecondaryScores) makes them, but nothing ever plays them; notifications are never
 * signalled (the game sets no callbacks for them). gm.dls / gs.dls, which six of
 * the eight segments' bands name for single instruments, are Windows' (Roland's GS
 * sound set): EE_GMDLS=<file> names one, else Windows' gm.dls copied to
 * ~/Library/Application Support/EE4Mac/gm.dls, else macOS' own Roland GS set
 * (CoreAudio's gs_instruments.dls) stands in; EE_GMDLS= (empty): none.
 *
 * EE_DMTRACE=1 prints every call; EE_MUSIC_DUMP=<file.wav> writes what is rendered.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pthread.h>
#include <SDL.h>
#include "win32hle.h"
#include "_Internal.h"                                   /* vendor/dmusic/src: segment and queue internals */

#define S_OK            0u
#define S_FALSE         1u
#define E_NOTIMPL       0x80004001u
#define E_POINTER       0x80004003u
#define E_FAIL          0x80004005u
#define E_INVALIDARG    0x80070057u
#define DMUS_E_NOT_FOUND          0x88781191u
#define DMUS_E_LOADER_FAILEDOPEN  0x88781185u
#define DMUS_E_UNSUPPORTED_STREAM 0x88781182u

#define DMUS_SEGF_SECONDARY 0x0080u
#define DMUS_SEGF_QUEUE     0x0100u
#define DMUS_SEGF_GRID      0x0800u
#define DMUS_SEGF_BEAT      0x1000u
#define DMUS_SEGF_MEASURE   0x2000u
#define DMUS_COMPOSEF_IMMEDIATE 0x0004u
#define DMUS_COMPOSEF_GRID      0x0008u
#define DMUS_COMPOSEF_BEAT      0x0010u
#define DMUS_OBJ_FILENAME   0x0010u
#define DMUS_OBJ_FULLPATH   0x0040u

#define RATE 44100

static int g_trace;
#define TR(...) do { if (g_trace) fprintf(stderr, "[dmusic] " __VA_ARGS__); } while (0)

static const uint8_t k_iid_ks[16]      = { 0x85, 0x46, 0xF5, 0x28, 0xFD, 0x06, 0xD2, 0x11, 0xB2, 0x7A, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 };
static const uint8_t k_clsid_loader[16] = { 0x92, 0x28, 0xAC, 0xD2, 0x9B, 0xB3, 0xD1, 0x11, 0x87, 0x04, 0x00, 0x60, 0x08, 0x93, 0xB1, 0xBD };
static const uint8_t k_clsid_composer[16] = { 0x90, 0x28, 0xAC, 0xD2, 0x9B, 0xB3, 0xD1, 0x11, 0x87, 0x04, 0x00, 0x60, 0x08, 0x93, 0xB1, 0xBD };
static const uint8_t k_clsid_perf[16]  = { 0x81, 0x28, 0xAC, 0xD2, 0x9B, 0xB3, 0xD1, 0x11, 0x87, 0x04, 0x00, 0x60, 0x08, 0x93, 0xB1, 0xBD };
static const uint8_t k_clsid_synth[16] = { 0xD0, 0xB4, 0xC2, 0x58, 0xE7, 0x46, 0xD1, 0x11, 0x89, 0xAC, 0x00, 0xA0, 0xC9, 0x05, 0x41, 0x29 };
/* the d2ac28xx-b39b-11d1-8704-00600893b1bd family: first byte tells them apart */
static int dm_guid(const uint8_t *g, uint8_t lo) {
    static const uint8_t tail[15] = { 0x28, 0xAC, 0xD2, 0x9B, 0xB3, 0xD1, 0x11, 0x87, 0x04, 0x00, 0x60, 0x08, 0x93, 0xB1, 0xBD };
    return g && g[0] == lo && !memcmp(g + 1, tail, 15);
}
#define GUID_MasterGroove 0xB2                           /* GUID_PerfMasterGrooveLevel */
#define GUID_IDirectMusicStyle 0xA1
#define GUID_Download 0xA7
#define GUID_Unload 0xA8
#define CLSID_Segment 0x82
/* KSPROPERTY sets on the port */
static const uint8_t k_prop_volume[16]  = { 0x25, 0xAE, 0xDF, 0xFE, 0x6E, 0xE4, 0xD1, 0x11, 0xAA, 0xCE, 0x00, 0x00, 0xF8, 0x75, 0xAC, 0x12 };
static const uint8_t k_prop_waves[16]   = { 0x22, 0x56, 0xCB, 0x04, 0xE5, 0x32, 0xD2, 0x11, 0xAF, 0xA6, 0x00, 0xAA, 0x00, 0x24, 0xD8, 0xB6 };
static const uint8_t k_prop_effects[16] = { 0x11, 0xD6, 0xA8, 0xCD, 0x4A, 0x68, 0xD2, 0x11, 0x87, 0x1E, 0x00, 0x60, 0x08, 0x93, 0xB1, 0xBD };

/* ---- host state, all under g_mx ---- */
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static DmLoader *g_loader;
static DmPerformance *g_perf;
static SDL_AudioDeviceID g_dev;
static float g_gain = 1.0f;                              /* port volume, from hundredths of a dB */
/* TinySoundFont (with the concave velocity curve) plays 2.9 times (9.3 dB) louder than Windows' Microsoft
 * software synthesizer: the same notes (Pawns, all channels alike within 3 dB) measured against
 * dmsynth.dll with tools/dmref.c. EE_MUSIC_GAIN=<factor> another. */
static float g_synth_level = 0.34f;
static int32_t g_volume_cb, g_effects = 1;
static int g_master;                                     /* master groove level (the conductor's intensity) */
static char g_dir[600] = ".";                            /* the loader's search directory, a guest path */

#define MAX_SEG 64
typedef struct { DmSegment *sgt; uint32_t obj; } mseg;
static mseg g_seg[MAX_SEG];
static uint32_t g_cur_ss;                                /* the segment state of what plays (for GetSegmentState) */
static DmSegment *g_queued;                              /* DMUS_SEGF_QUEUE: after the current one ends */
static FILE *g_dump;
static uint32_t g_dump_bytes;

static uint32_t g_vt_loader, g_vt_perf, g_vt_comp, g_vt_dm, g_vt_port, g_vt_ks, g_vt_seg, g_vt_ss;

/* ---- files: the loader's resolver ---- */
static void *read_host(const char *p, size_t *len) {
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *b = n > 0 ? malloc((size_t)n) : NULL;       /* the library frees it (Dm_free = free) */
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) free(b), b = NULL;
    fclose(f);
    if (b) *len = (size_t)n;
    return b;
}
static const char k_macos_gs[] = "/System/Library/Components/CoreAudio.component/Contents/Resources/gs_instruments.dls";
static void *resolve(void *ctx, const char *name, size_t *len) {
    (void)ctx;
    char g[1200], h[1200];
    if (strchr(name, ':') || name[0] == '\\') snprintf(g, sizeof g, "%s", name);
    else snprintf(g, sizeof g, "%s%s%s", g_dir, g_dir[0] && !strchr("\\/", g_dir[strlen(g_dir) - 1]) ? "\\" : "", name);
    void *b = hle_host_path(g, h, sizeof h) ? read_host(h, len) : NULL;
    if (!b && (!strcasecmp(name, "gm.dls") || !strcasecmp(name, "gs.dls"))) {
        const char *e = getenv("EE_GMDLS");
        char u[1200];
        snprintf(u, sizeof u, "%s/Library/Application Support/EE4Mac/gm.dls", getenv("HOME") ? getenv("HOME") : "");
        const char *f = e ? e : u;
        if (!(b = read_host(f, len)) && !e) b = read_host(f = k_macos_gs, len);
        static int said;
        if (!said++) fprintf(stderr, "[dmusic] %s: %s\n", name, b ? f : "(none)");
    }
    TR("resolve %s -> %s\n", g, b ? h : "(none)");
    return b;
}
static FILE *g_notes;                                    /* EE_DMNOTES=<file>: every note, as tools/dmref.c lists Windows' */
static void dm_log(void *ctx, DmLogLevel lvl, const char *msg) {      /* each message once (curves it skips: every bar) */
    static uint32_t seen[128];
    static int nseen;
    (void)ctx, (void)lvl;
    if (lvl == DmLogLevel_TRACE) {
        const char *n = strstr(msg, "type=note-on channel="), *t = strstr(msg, "time="), *v = strstr(msg, "value="), *w = strstr(msg, "velocity=");
        if (g_notes && n && t && v && w) fprintf(g_notes, "%d note pchan=%d midi=%d vel=%d\n", atoi(t + 5), atoi(n + 21), atoi(v + 6), atoi(w + 9));
        return;
    }
    if (strstr(msg, "not fully parsed")) return;        /* chunks it skips, every segment */
    uint32_t h = 2166136261u;
    for (const char *c = msg; *c; c++) h = (h ^ (uint8_t)*c) * 16777619u;
    for (int i = 0; i < nseen; i++) if (seen[i] == h) return;
    if (nseen < 128) seen[nseen++] = h;
    fprintf(stderr, "[dmusic] lib: %s\n", msg);
}

/* Download what a segment needs, ignoring instruments that are not there:
 * DmSegment_download stops at the first band naming gm.dls. */
static void download(DmSegment *s) {
    for (size_t i = 0; i < s->messages.length; i++) {
        DmMessage *m = &s->messages.data[i];
        if (m->type == DmMessage_BAND) DmBand_download(m->band.band, g_loader);
        else if (m->type == DmMessage_STYLE && !m->style.style &&
                 DmLoader_getStyle(g_loader, &m->style.reference, &m->style.style) == DmResult_SUCCESS)
            for (size_t k = 0; k < m->style.style->bands.length; k++) DmBand_download(m->style.style->bands.data[k], g_loader);
    }
    s->downloaded = true;
}

/* ---- the master groove level (the conductor's intensity): the library adds it whenever it picks a pattern ---- */
static void set_master(int v) {                          /* under g_mx */
    g_master = v;
    if (g_perf) DmPerformance_setMasterGroove(g_perf, (int8_t)v);
}

/* ---- audio ---- */
static void dump_header(void) {
    uint8_t h[44];
    uint32_t v;
    memcpy(h, "RIFF", 4), v = 36 + g_dump_bytes, memcpy(h + 4, &v, 4), memcpy(h + 8, "WAVEfmt ", 8);
    v = 16, memcpy(h + 16, &v, 4);
    uint16_t w = 1; memcpy(h + 20, &w, 2); w = 2; memcpy(h + 22, &w, 2);
    v = RATE, memcpy(h + 24, &v, 4), v = RATE * 4, memcpy(h + 28, &v, 4);
    w = 4; memcpy(h + 32, &w, 2); w = 16; memcpy(h + 34, &w, 2);
    memcpy(h + 36, "data", 4), memcpy(h + 40, &g_dump_bytes, 4);
    long at = ftell(g_dump);
    fseek(g_dump, 0, SEEK_SET), fwrite(h, 1, 44, g_dump), fseek(g_dump, at, SEEK_SET), fflush(g_dump);
}
static void unqueue(void) { if (g_queued) DmSegment_release(g_queued), g_queued = NULL; }
/* after a render: the current segment is over (no loop came at its end) -> the queued one */
static void after_render(void) {
    DmPerformance *p = g_perf;
    if (g_queued && (!p->segment || p->time > p->segment_start + p->segment->length)) {
        DmPerformance_playSegment(p, g_queued, DmTiming_INSTANT);
        unqueue();
    }
}
#include "dm_reverb.h"                                  /* the synth's default reverb (also tools/dmrender.c) */
static void render(void *ud, Uint8 *stream, int len) {
    (void)ud;
    static float f[2 * 4096];
    int n = len / 2;                                     /* samples, both channels */
    int16_t *out = (int16_t *)stream;
    for (int at = 0; at < n;) {
        int k = n - at > 2 * 4096 ? 2 * 4096 : n - at;
        memset(f, 0, sizeof(float) * (size_t)k);
        pthread_mutex_lock(&g_mx);
        if (g_perf) DmPerformance_renderPcm(g_perf, f, (size_t)k, DmRender_FLOAT | DmRender_STEREO), after_render();
        float gain = g_gain * g_synth_level;
        pthread_mutex_unlock(&g_mx);
        if (g_effects) dm_reverb(f, k / 2, RATE);
        for (int i = 0; i < k; i++) {
            float v = f[i] * gain * 32767.0f;
            out[at + i] = (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v);
        }
        at += k;
    }
    if (g_dump) {
        static uint32_t last;
        fwrite(stream, 1, (size_t)len, g_dump), g_dump_bytes += (uint32_t)len;
        if (SDL_GetTicks() - last >= 1000) last = SDL_GetTicks(), dump_header();
    }
}
static void audio_open(void) {
    if (g_dev) return;
    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = RATE, want.format = AUDIO_S16SYS, want.channels = 2, want.samples = 2048, want.callback = render;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) g_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (!g_dev) { fprintf(stderr, "[dmusic] no audio device (%s): no music\n", SDL_GetError()); return; }
    const char *d = getenv("EE_MUSIC_DUMP");
    if (d && *d && (g_dump = fopen(d, "wb"))) dump_header();
    SDL_PauseAudioDevice(g_dev, 0);
    fprintf(stderr, "[dmusic] %s, %d Hz%s%s\n", SDL_GetCurrentAudioDriver(), have.freq, g_dump ? ", dump " : "", g_dump ? d : "");
}

/* ---- objects: vtable, refs, then a slot or a pointer at +8 ---- */
#define SLOT(o) MEM32((o) + 8)
#define NI(fn, name, argc) static void fn(void) { fprintf(stderr, "[dmusic] %s: not implemented\n", name); RET(E_NOTIMPL, argc); }
static void ok1(void) { RET(S_OK, 1); }
static void ok2(void) { RET(S_OK, 2); }
static void ok3(void) { RET(S_OK, 3); }
static void ok4(void) { RET(S_OK, 4); }

static mseg *seg_of(uint32_t obj) {
    uint32_t i = obj ? SLOT(obj) : MAX_SEG;
    return i < MAX_SEG && g_seg[i].obj == obj ? &g_seg[i] : NULL;
}
static DmSegment *sgt_of(uint32_t obj) { mseg *s = seg_of(obj); return s ? s->sgt : NULL; }
static void addref(uint32_t o) { if (o) MEM32(o + 4)++; }
static void release_obj(uint32_t o) {                     /* a Release from the host side */
    if (!o) return;
    uint32_t a[1] = { o };
    hle_call_guest(MEM32(MEM32(o) + 8), 1, a);
}

/* segment state: +8 the segment object (counted) */
static uint32_t new_ss(uint32_t seg) {
    uint32_t o = hle_com_new(g_vt_ss, 12);
    SLOT(o) = seg, addref(seg);
    return o;
}
static void ss_Release(void) {
    uint32_t self = A32(0), n = --MEM32(self + 4);
    if (!n) { uint32_t seg = SLOT(self); hle_com_free(self); release_obj(seg); }
    RET(n, 1);
}
static void ss_GetSegment(void) {                        /* (this, &seg): not counted, the conductor never releases it */
    if (A32(1)) MEM32(A32(1)) = SLOT(A32(0));
    RET(SLOT(A32(0)) ? S_OK : E_FAIL, 2);
}
static void ss_GetRepeats(void) { mseg *s = seg_of(SLOT(A32(0))); if (A32(1)) MEM32(A32(1)) = s ? s->sgt->repeats : 0; RET(S_OK, 2); }
static void ss_GetZero(void) { if (A32(1)) MEM32(A32(1)) = 0; RET(S_OK, 2); }
static void set_current(uint32_t ss) {                   /* takes the reference */
    uint32_t old = g_cur_ss;
    g_cur_ss = ss;
    release_obj(old);
}

/* segment */
static void sg_Release(void) {
    uint32_t self = A32(0), n = --MEM32(self + 4);
    if (!n) {
        mseg *s = seg_of(self);
        if (s) {
            TR("segment 0x%08X freed\n", self);
            pthread_mutex_lock(&g_mx);
            DmSegment_release(s->sgt);
            memset(s, 0, sizeof *s);
            pthread_mutex_unlock(&g_mx);
        }
        hle_com_free(self);
    }
    RET(n, 1);
}
static void sg_GetLength(void) { DmSegment *s = sgt_of(A32(0)); if (A32(1)) MEM32(A32(1)) = s ? s->length : 0; RET(S_OK, 2); }
static void sg_GetRepeats(void) { DmSegment *s = sgt_of(A32(0)); if (A32(1)) MEM32(A32(1)) = s ? s->repeats : 0; RET(S_OK, 2); }
static void sg_SetRepeats(void) {
    DmSegment *s = sgt_of(A32(0));
    TR("Segment::SetRepeats(0x%08X, %d)\n", A32(0), (int)A32(1));
    pthread_mutex_lock(&g_mx);
    if (s) s->repeats = A32(1);                         /* 0xFFFFFFFF: for ever */
    pthread_mutex_unlock(&g_mx);
    RET(S_OK, 2);
}
static void sg_GetDefaultResolution(void) { if (A32(1)) MEM32(A32(1)) = DMUS_SEGF_MEASURE; RET(S_OK, 2); }
static void sg_GetParam(void) {                          /* (this, guid, group, index, mt, &next, data) */
    const uint8_t *g = APTR(1);
    TR("Segment::GetParam(%02X..)\n", g ? g[0] : 0);
    RET(DMUS_E_NOT_FOUND, 7);                            /* no style handed out: no motifs */
}
static void sg_SetParam(void) {                          /* (this, guid, group, index, mt, data): Download/Unload */
    const uint8_t *g = APTR(1);
    TR("Segment::SetParam(%02X..)\n", g ? g[0] : 0);
    RET(S_OK, 6);
}
NI(ni_sg_SetLength, "IDirectMusicSegment::SetLength", 2)
NI(ni_sg_SetDefaultResolution, "IDirectMusicSegment::SetDefaultResolution", 2)
NI(ni_sg_GetTrack, "IDirectMusicSegment::GetTrack", 5)
NI(ni_sg_GetTrackGroup, "IDirectMusicSegment::GetTrackGroup", 3)
NI(ni_sg_InsertTrack, "IDirectMusicSegment::InsertTrack", 3)
NI(ni_sg_RemoveTrack, "IDirectMusicSegment::RemoveTrack", 2)
NI(ni_sg_InitPlay, "IDirectMusicSegment::InitPlay", 4)
NI(ni_sg_GetGraph, "IDirectMusicSegment::GetGraph", 2)
NI(ni_sg_SetGraph, "IDirectMusicSegment::SetGraph", 2)
NI(ni_sg_Clone, "IDirectMusicSegment::Clone", 4)
NI(ni_sg_GetLoopPoints, "IDirectMusicSegment::GetLoopPoints", 3)
NI(ni_sg_SetLoopPoints, "IDirectMusicSegment::SetLoopPoints", 3)
NI(ni_sg_GetStartPoint, "IDirectMusicSegment::GetStartPoint", 2)
NI(ni_sg_SetStartPoint, "IDirectMusicSegment::SetStartPoint", 2)

/* loader */
static void ld_SetSearchDirectory(void) {                /* (this, class, wpath, clear) */
    const uint16_t *w = APTR(2);
    size_t n = 0;
    for (; w && w[n] && n < sizeof g_dir - 1; n++) g_dir[n] = (char)(w[n] < 0x80 ? w[n] : '_');
    g_dir[n] = 0;
    TR("Loader::SetSearchDirectory(%s)\n", g_dir);
    RET(S_OK, 4);
}
static void ld_GetObject(void) {                         /* (this, DMUS_OBJECTDESC*, iid, &out) */
    uint32_t d = A32(1);
    uint8_t *desc = APTR(1);
    if (A32(3)) MEM32(A32(3)) = 0;
    if (!d || !A32(3)) RET(E_POINTER, 4);
    uint32_t valid = MEM32(d + 4);
    char name[264];
    const uint16_t *w = (const uint16_t *)(desc + 0x138);
    size_t n = 0;
    for (; w[n] && n < sizeof name - 1; n++) name[n] = (char)(w[n] < 0x80 ? w[n] : '_');
    name[n] = 0;
    if (!(valid & DMUS_OBJ_FILENAME) || !dm_guid(desc + 0x18, CLSID_Segment)) {
        fprintf(stderr, "[dmusic] Loader::GetObject: only segments by file name (valid 0x%X)\n", valid);
        RET(DMUS_E_UNSUPPORTED_STREAM, 4);
    }
    int slot = -1;
    for (int i = 0; i < MAX_SEG && slot < 0; i++) if (!g_seg[i].sgt) slot = i;
    DmSegment *s = NULL;
    DmResult r = slot < 0 ? DmResult_MEMORY_EXHAUSTED : DmLoader_getSegment(g_loader, name, &s);   /* loader only: no g_mx */
    if (r != DmResult_SUCCESS) {
        fprintf(stderr, "[dmusic] Loader::GetObject(%s): %d\n", name, r);
        RET(DMUS_E_LOADER_FAILEDOPEN, 4);
    }
    download(s);
    uint32_t o = hle_com_new(g_vt_seg, 12);
    SLOT(o) = (uint32_t)slot;
    pthread_mutex_lock(&g_mx);
    g_seg[slot].sgt = s, g_seg[slot].obj = o;
    size_t nc = 0;
    for (size_t i = 0; i < s->messages.length; i++)
        if (s->messages.data[i].type == DmMessage_COMMAND && s->messages.data[i].command.command == DmCommand_GROOVE) nc++;
    pthread_mutex_unlock(&g_mx);
    fprintf(stderr, "[dmusic] segment %s (%s): %u ticks, %zu messages, %zu grooves -> 0x%08X\n", name,
            s->info.unam ? s->info.unam : "?", s->length, s->messages.length, nc, o);
    MEM32(A32(3)) = o;
    RET(S_OK, 4);
}
static void ld_EnableCache(void) { RET(S_OK, 3); }
static void ld_ClearCache(void) { RET(S_OK, 2); }
NI(ni_ld_SetObject, "IDirectMusicLoader::SetObject", 2)
NI(ni_ld_ScanDirectory, "IDirectMusicLoader::ScanDirectory", 4)
NI(ni_ld_CacheObject, "IDirectMusicLoader::CacheObject", 2)
NI(ni_ld_ReleaseObject, "IDirectMusicLoader::ReleaseObject", 2)
NI(ni_ld_EnumObject, "IDirectMusicLoader::EnumObject", 4)

/* IKsControl (the port's): volume and reverb switch, kept */
static void ks_KsProperty(void) {                        /* (this, KSPROPERTY*, len, data, datalen, &returned) */
    const uint8_t *p = APTR(1);
    uint32_t flags = p ? MEM32(A32(1) + 20) : 0, data = A32(3), dlen = A32(4);
    int set = (flags & 2) != 0;
    int32_t *v = NULL;
    if (p && !memcmp(p, k_prop_volume, 16)) v = &g_volume_cb;
    else if (p && !memcmp(p, k_prop_effects, 16)) v = &g_effects;
    if (v && data && dlen >= 4) {
        if (set) *v = (int32_t)MEM32(data); else MEM32(data) = (uint32_t)*v;
        if (v == &g_volume_cb) {
            pthread_mutex_lock(&g_mx);
            g_gain = g_volume_cb <= -10000 ? 0.0f : powf(10.0f, (float)g_volume_cb / 2000.0f);
            pthread_mutex_unlock(&g_mx);
        }
        TR("KsProperty(%s %s) = %d\n", v == &g_volume_cb ? "volume" : "effects", set ? "set" : "get", *v);
    } else if (p && !memcmp(p, k_prop_waves, 16) && data && dlen >= 16) {   /* GUID_DMUS_PROP_WavesReverb: the conductor's SetReverbStyle */
        float *w = (float *)hle_ptr(data);
        pthread_mutex_lock(&g_mx);
        if (set) dm_reverb_params(w[0], w[1], w[2], w[3]);
        else w[0] = g_rv_in, w[1] = g_rv_mix, w[2] = g_rv_ms, w[3] = g_rv_hf;
        pthread_mutex_unlock(&g_mx);
        fprintf(stderr, "[dmusic] Waves reverb %s: in %g dB, mix %g dB, %g ms, HF ratio %g\n", set ? "set" : "get", w[0], w[1], w[2], w[3]);
    } else TR("KsProperty(%02X.., %s): ignored\n", p ? p[0] : 0, set ? "set" : "get");
    if (A32(5)) MEM32(A32(5)) = dlen;
    RET(S_OK, 6);
}
NI(ni_ks_KsMethod, "IKsControl::KsMethod", 6)
NI(ni_ks_KsEvent, "IKsControl::KsEvent", 6)

/* port: one synthesizer, as Microsoft's software one describes itself */
static void fill_caps(uint32_t c) {
    static const char desc[] = "Microsoft Synthesizer";
    memset(hle_ptr(c + 4), 0, 0x130);
    MEM32(c + 4) = 1;                                    /* DMUS_PC_DLS */
    memcpy(hle_ptr(c + 8), k_clsid_synth, 16);
    MEM32(c + 0x18) = 1;                                 /* DMUS_PC_OUTPUTCLASS */
    MEM32(c + 0x1C) = 1;                                 /* DMUS_PORT_USER_MODE_SYNTH */
    MEM32(c + 0x20) = 0xFFFFFFFFu;                       /* DMUS_PC_SYSTEMMEMORY */
    MEM32(c + 0x24) = 1000, MEM32(c + 0x28) = 1000, MEM32(c + 0x2C) = 2, MEM32(c + 0x30) = 1;
    for (int i = 0; desc[i]; i++) *(uint16_t *)hle_ptr(c + 0x34 + 2u * (uint32_t)i) = (uint16_t)desc[i];
}
static void pt_QueryInterface(void) {                    /* (this, iid, &out) */
    const uint8_t *iid = APTR(1);
    uint32_t o = A32(0);
    if (iid && !memcmp(iid, k_iid_ks, 16)) o = hle_com_new(g_vt_ks, 8);
    else addref(o);
    if (A32(2)) MEM32(A32(2)) = o;
    RET(S_OK, 3);
}
static void pt_GetCaps(void) { if (A32(1)) fill_caps(A32(1)); RET(S_OK, 2); }
static void pt_GetNumChannelGroups(void) { if (A32(1)) MEM32(A32(1)) = 1000; RET(S_OK, 2); }
NI(ni_pt_PlayBuffer, "IDirectMusicPort::PlayBuffer", 2)
NI(ni_pt_SetReadNotificationHandle, "IDirectMusicPort::SetReadNotificationHandle", 2)
NI(ni_pt_Read, "IDirectMusicPort::Read", 2)
NI(ni_pt_DownloadInstrument, "IDirectMusicPort::DownloadInstrument", 5)
NI(ni_pt_UnloadInstrument, "IDirectMusicPort::UnloadInstrument", 2)
NI(ni_pt_GetLatencyClock, "IDirectMusicPort::GetLatencyClock", 2)
NI(ni_pt_GetRunningStats, "IDirectMusicPort::GetRunningStats", 2)
NI(ni_pt_DeviceIoControl, "IDirectMusicPort::DeviceIoControl", 8)
NI(ni_pt_SetChannelPriority, "IDirectMusicPort::SetChannelPriority", 4)
NI(ni_pt_GetChannelPriority, "IDirectMusicPort::GetChannelPriority", 4)
NI(ni_pt_SetDirectSound, "IDirectMusicPort::SetDirectSound", 3)
NI(ni_pt_GetFormat, "IDirectMusicPort::GetFormat", 4)

/* IDirectMusic */
static void dm_EnumPort(void) {                          /* (this, index, caps) */
    if (A32(1) != 0) RET(S_FALSE, 3);
    if (A32(2)) fill_caps(A32(2));
    RET(S_OK, 3);
}
static void dm_CreatePort(void) {                        /* (this, clsid, params, &port, outer) */
    if (!A32(3)) RET(E_POINTER, 5);
    MEM32(A32(3)) = hle_com_new(g_vt_port, 8);
    TR("IDirectMusic::CreatePort -> 0x%08X\n", MEM32(A32(3)));
    RET(S_OK, 5);
}
static void dm_GetDefaultPort(void) { if (A32(1)) memcpy(APTR(1), k_clsid_synth, 16); RET(S_OK, 2); }
NI(ni_dm_CreateMusicBuffer, "IDirectMusic::CreateMusicBuffer", 4)
NI(ni_dm_EnumMasterClock, "IDirectMusic::EnumMasterClock", 3)
NI(ni_dm_GetMasterClock, "IDirectMusic::GetMasterClock", 3)
NI(ni_dm_SetMasterClock, "IDirectMusic::SetMasterClock", 2)

/* performance */
static DmTiming seg_timing(uint32_t f) {
    if (!g_perf->segment) return DmTiming_INSTANT;
    if (f & DMUS_SEGF_GRID) return DmTiming_GRID;
    if (f & DMUS_SEGF_BEAT) return DmTiming_BEAT;
    return DmTiming_MEASURE;                              /* DEFAULT, MEASURE, the segment's own resolution */
}
static void pf_Init(void) {                              /* (this, &IDirectMusic, dsound, hwnd) */
    TR("Performance::Init\n");
    pthread_mutex_lock(&g_mx);
    if (!g_perf && DmPerformance_create(&g_perf, RATE) != DmResult_SUCCESS) g_perf = NULL;
    if (g_perf) DmPerformance_setMasterGroove(g_perf, (int8_t)g_master);
    pthread_mutex_unlock(&g_mx);
    if (!g_perf) RET(E_FAIL, 4);
    if (A32(1) && !MEM32(A32(1))) MEM32(A32(1)) = hle_com_new(g_vt_dm, 8);
    else if (A32(1)) addref(MEM32(A32(1)));
    audio_open();
    RET(S_OK, 4);
}
static void pf_PlaySegment(void) {                       /* (this, seg, flags, start (i64), &state) */
    uint32_t seg = A32(1), flags = A32(2);
    DmSegment *s = sgt_of(seg);
    if (A32(5)) MEM32(A32(5)) = 0;
    if (!s || !g_perf) RET(s ? E_FAIL : E_POINTER, 6);
    fprintf(stderr, "[dmusic] PlaySegment(%s, 0x%X)\n", s->info.unam ? s->info.unam : "?", flags);
    if (flags & DMUS_SEGF_SECONDARY) RET(S_OK, 6);       /* motifs: not there */
    uint32_t ss = new_ss(seg);
    pthread_mutex_lock(&g_mx);
    DmResult r;
    if ((flags & DMUS_SEGF_QUEUE) && g_perf->segment) {
        unqueue(), g_queued = DmSegment_retain(s), r = DmResult_SUCCESS;
    } else {
        unqueue();
        r = DmPerformance_playSegment(g_perf, s, seg_timing(flags));
    }
    pthread_mutex_unlock(&g_mx);
    if (r != DmResult_SUCCESS) { release_obj(ss); RET(E_FAIL, 6); }
    if (A32(5)) addref(ss), MEM32(A32(5)) = ss;
    set_current(ss);
    RET(S_OK, 6);
}
static void pf_Stop(void) {                              /* (this, seg, state, mt, flags) */
    fprintf(stderr, "[dmusic] Stop(0x%08X, 0x%X)\n", A32(1), A32(4));
    pthread_mutex_lock(&g_mx);
    unqueue();
    if (g_perf) DmPerformance_playSegment(g_perf, NULL, A32(4) ? seg_timing(A32(4)) : DmTiming_INSTANT);
    pthread_mutex_unlock(&g_mx);
    set_current(0);
    RET(S_OK, 5);
}
static void pf_GetSegmentState(void) {                   /* (this, &state, mt) */
    if (!A32(1)) RET(E_POINTER, 3);
    MEM32(A32(1)) = g_cur_ss;
    if (!g_cur_ss) RET(DMUS_E_NOT_FOUND, 3);
    addref(g_cur_ss);
    RET(S_OK, 3);
}
static void pf_GetTime(void) {                           /* (this, &rt, &mt) */
    pthread_mutex_lock(&g_mx);
    uint32_t mt = g_perf ? g_perf->time : 0;
    pthread_mutex_unlock(&g_mx);
    if (A32(1)) { uint64_t rt = (uint64_t)SDL_GetTicks() * 10000u; memcpy(APTR(1), &rt, 8); }
    if (A32(2)) MEM32(A32(2)) = mt;
    RET(S_OK, 3);
}
static void pf_IsPlaying(void) {                         /* (this, seg, state) */
    pthread_mutex_lock(&g_mx);
    int on = g_perf && g_perf->segment && (!A32(1) || g_perf->segment == sgt_of(A32(1)));
    pthread_mutex_unlock(&g_mx);
    RET(on ? S_OK : S_FALSE, 3);
}
static void pf_GetNotificationPMsg(void) { if (A32(1)) MEM32(A32(1)) = 0; RET(S_FALSE, 2); }   /* never signalled */
static void pf_FreePMsg(void) { if (A32(1)) hle_free(APTR(1)); RET(S_OK, 2); }
static void pf_SetGlobalParam(void) {                    /* (this, guid, data, size) */
    const uint8_t *g = APTR(1);
    if (dm_guid(g, GUID_MasterGroove) && A32(2) && A32(3) >= 1) {
        int v = *(int8_t *)APTR(2);
        fprintf(stderr, "[dmusic] master groove level %d\n", v);
        pthread_mutex_lock(&g_mx);
        set_master(v);
        pthread_mutex_unlock(&g_mx);
    } else TR("Performance::SetGlobalParam(%02X.., %u)\n", g ? g[0] : 0, A32(3));
    RET(S_OK, 4);
}
static void pf_GetGlobalParam(void) {                    /* (this, guid, data, size) */
    if (dm_guid(APTR(1), GUID_MasterGroove) && A32(2) && A32(3) >= 1) { *(int8_t *)APTR(2) = (int8_t)g_master; RET(S_OK, 4); }
    RET(E_INVALIDARG, 4);
}
static void pf_CloseDown(void) {
    TR("Performance::CloseDown\n");
    pthread_mutex_lock(&g_mx);
    unqueue();
    if (g_perf) DmPerformance_playSegment(g_perf, NULL, DmTiming_INSTANT);
    pthread_mutex_unlock(&g_mx);
    set_current(0);
    RET(S_OK, 1);
}
NI(ni_pf_SendPMsg, "IDirectMusicPerformance::SendPMsg", 2)
NI(ni_pf_MusicToReferenceTime, "IDirectMusicPerformance::MusicToReferenceTime", 3)
NI(ni_pf_ReferenceToMusicTime, "IDirectMusicPerformance::ReferenceToMusicTime", 4)
NI(ni_pf_AllocPMsg, "IDirectMusicPerformance::AllocPMsg", 3)
NI(ni_pf_GetGraph, "IDirectMusicPerformance::GetGraph", 2)
NI(ni_pf_SetGraph, "IDirectMusicPerformance::SetGraph", 2)
NI(ni_pf_AssignPChannel, "IDirectMusicPerformance::AssignPChannel", 5)
NI(ni_pf_PChannelInfo, "IDirectMusicPerformance::PChannelInfo", 5)
NI(ni_pf_DownloadInstrument, "IDirectMusicPerformance::DownloadInstrument", 7)
NI(ni_pf_GetParam, "IDirectMusicPerformance::GetParam", 7)
NI(ni_pf_SetParam, "IDirectMusicPerformance::SetParam", 6)
NI(ni_pf_GetLatencyTime, "IDirectMusicPerformance::GetLatencyTime", 2)
NI(ni_pf_GetQueueTime, "IDirectMusicPerformance::GetQueueTime", 2)
NI(ni_pf_AdjustTime, "IDirectMusicPerformance::AdjustTime", 3)
NI(ni_pf_GetResolvedTime, "IDirectMusicPerformance::GetResolvedTime", 5)
NI(ni_pf_MIDIToMIDI, "IDirectMusicPerformance::MIDIToMIDI", 5)
NI(ni_pf_TimeToRhythm, "IDirectMusicPerformance::TimeToRhythm", 7)
NI(ni_pf_RhythmToTime, "IDirectMusicPerformance::RhythmToTime", 7)

/* composer: AutoTransition only */
static void cp_AutoTransition(void) {                    /* (this, perf, to, command, flags, chordmap, &trans, &toState, &transState) */
    uint32_t seg = A32(2), cmd = A32(3), flags = A32(4);
    DmSegment *s = sgt_of(seg);
    for (int i = 6; i <= 8; i++) if (A32(i)) MEM32(A32(i)) = 0;
    DmTiming t = flags & DMUS_COMPOSEF_IMMEDIATE ? DmTiming_INSTANT : flags & DMUS_COMPOSEF_GRID ? DmTiming_GRID
               : flags & DMUS_COMPOSEF_BEAT ? DmTiming_BEAT : DmTiming_MEASURE;
    fprintf(stderr, "[dmusic] AutoTransition(%s, command %u, 0x%X)\n", s ? (s->info.unam ? s->info.unam : "?") : "(end)", cmd, flags);
    pthread_mutex_lock(&g_mx);
    unqueue();
    DmResult r;
    if (!g_perf) r = DmResult_INVALID_STATE;
    else if (!s || !g_perf->segment) r = DmPerformance_playSegment(g_perf, s, g_perf->segment ? t : DmTiming_INSTANT);
    else if (!g_perf->style || !g_perf->band) r = DmPerformance_playSegment(g_perf, s, t);
    else {
        /* DMUS_COMMANDT_GROOVE.. ENDANDINTRO are DmEmbellishment_GROOVE.. END_AND_INTRO */
        DmEmbellishmentType e = cmd <= 5 ? (DmEmbellishmentType)(cmd + 1) : DmEmbellishment_NONE;
        r = DmPerformance_playTransition(g_perf, s, e, t);
        if (r != DmResult_SUCCESS) r = DmPerformance_playSegment(g_perf, s, t);
    }
    pthread_mutex_unlock(&g_mx);
    if (r != DmResult_SUCCESS) RET(E_FAIL, 9);
    uint32_t ss = s ? new_ss(seg) : 0;
    if (ss && A32(7)) addref(ss), MEM32(A32(7)) = ss;
    set_current(ss);
    RET(S_OK, 9);
}
NI(ni_cp_ComposeSegmentFromTemplate, "IDirectMusicComposer::ComposeSegmentFromTemplate", 6)
NI(ni_cp_ComposeSegmentFromShape, "IDirectMusicComposer::ComposeSegmentFromShape", 9)
NI(ni_cp_ComposeTransition, "IDirectMusicComposer::ComposeTransition", 8)
NI(ni_cp_ComposeTemplateFromShape, "IDirectMusicComposer::ComposeTemplateFromShape", 7)
NI(ni_cp_ChangeChordMap, "IDirectMusicComposer::ChangeChordMap", 4)

#define IUNK(cls, rel) { cls "::QueryInterface", hle_com_QueryInterface }, { cls "::AddRef", hle_com_AddRef }, { cls "::Release", rel }
static void vtables(void) {
    if (g_vt_perf) return;
    static const win32hle_shim ld[] = {
        IUNK("IDirectMusicLoader", hle_com_Release),
        { "IDirectMusicLoader::GetObject", ld_GetObject }, { "IDirectMusicLoader::SetObject", ni_ld_SetObject },
        { "IDirectMusicLoader::SetSearchDirectory", ld_SetSearchDirectory },
        { "IDirectMusicLoader::ScanDirectory", ni_ld_ScanDirectory }, { "IDirectMusicLoader::CacheObject", ni_ld_CacheObject },
        { "IDirectMusicLoader::ReleaseObject", ni_ld_ReleaseObject }, { "IDirectMusicLoader::ClearCache", ld_ClearCache },
        { "IDirectMusicLoader::EnableCache", ld_EnableCache }, { "IDirectMusicLoader::EnumObject", ni_ld_EnumObject }, { 0, 0 } };
    static const win32hle_shim pf[] = {
        IUNK("IDirectMusicPerformance", hle_com_Release),
        { "IDirectMusicPerformance::Init", pf_Init }, { "IDirectMusicPerformance::PlaySegment", pf_PlaySegment },
        { "IDirectMusicPerformance::Stop", pf_Stop }, { "IDirectMusicPerformance::GetSegmentState", pf_GetSegmentState },
        { "IDirectMusicPerformance::SetPrepareTime", ok2 }, { "IDirectMusicPerformance::GetPrepareTime", ok2 },
        { "IDirectMusicPerformance::SetBumperLength", ok2 }, { "IDirectMusicPerformance::GetBumperLength", ok2 },
        { "IDirectMusicPerformance::SendPMsg", ni_pf_SendPMsg },
        { "IDirectMusicPerformance::MusicToReferenceTime", ni_pf_MusicToReferenceTime },
        { "IDirectMusicPerformance::ReferenceToMusicTime", ni_pf_ReferenceToMusicTime },
        { "IDirectMusicPerformance::IsPlaying", pf_IsPlaying }, { "IDirectMusicPerformance::GetTime", pf_GetTime },
        { "IDirectMusicPerformance::AllocPMsg", ni_pf_AllocPMsg }, { "IDirectMusicPerformance::FreePMsg", pf_FreePMsg },
        { "IDirectMusicPerformance::GetGraph", ni_pf_GetGraph }, { "IDirectMusicPerformance::SetGraph", ni_pf_SetGraph },
        { "IDirectMusicPerformance::SetNotificationHandle", ok4 },
        { "IDirectMusicPerformance::GetNotificationPMsg", pf_GetNotificationPMsg },
        { "IDirectMusicPerformance::AddNotificationType", ok2 }, { "IDirectMusicPerformance::RemoveNotificationType", ok2 },
        { "IDirectMusicPerformance::AddPort", ok2 }, { "IDirectMusicPerformance::RemovePort", ok2 },
        { "IDirectMusicPerformance::AssignPChannelBlock", ok4 },
        { "IDirectMusicPerformance::AssignPChannel", ni_pf_AssignPChannel },
        { "IDirectMusicPerformance::PChannelInfo", ni_pf_PChannelInfo },
        { "IDirectMusicPerformance::DownloadInstrument", ni_pf_DownloadInstrument },
        { "IDirectMusicPerformance::Invalidate", ok3 },
        { "IDirectMusicPerformance::GetParam", ni_pf_GetParam }, { "IDirectMusicPerformance::SetParam", ni_pf_SetParam },
        { "IDirectMusicPerformance::GetGlobalParam", pf_GetGlobalParam },
        { "IDirectMusicPerformance::SetGlobalParam", pf_SetGlobalParam },
        { "IDirectMusicPerformance::GetLatencyTime", ni_pf_GetLatencyTime },
        { "IDirectMusicPerformance::GetQueueTime", ni_pf_GetQueueTime },
        { "IDirectMusicPerformance::AdjustTime", ni_pf_AdjustTime }, { "IDirectMusicPerformance::CloseDown", pf_CloseDown },
        { "IDirectMusicPerformance::GetResolvedTime", ni_pf_GetResolvedTime },
        { "IDirectMusicPerformance::MIDIToMIDI", ni_pf_MIDIToMIDI },
        { "IDirectMusicPerformance::TimeToRhythm", ni_pf_TimeToRhythm },
        { "IDirectMusicPerformance::RhythmToTime", ni_pf_RhythmToTime }, { 0, 0 } };
    static const win32hle_shim cp[] = {
        IUNK("IDirectMusicComposer", hle_com_Release),
        { "IDirectMusicComposer::ComposeSegmentFromTemplate", ni_cp_ComposeSegmentFromTemplate },
        { "IDirectMusicComposer::ComposeSegmentFromShape", ni_cp_ComposeSegmentFromShape },
        { "IDirectMusicComposer::ComposeTransition", ni_cp_ComposeTransition },
        { "IDirectMusicComposer::AutoTransition", cp_AutoTransition },
        { "IDirectMusicComposer::ComposeTemplateFromShape", ni_cp_ComposeTemplateFromShape },
        { "IDirectMusicComposer::ChangeChordMap", ni_cp_ChangeChordMap }, { 0, 0 } };
    static const win32hle_shim dm[] = {
        IUNK("IDirectMusic", hle_com_Release),
        { "IDirectMusic::EnumPort", dm_EnumPort }, { "IDirectMusic::CreateMusicBuffer", ni_dm_CreateMusicBuffer },
        { "IDirectMusic::CreatePort", dm_CreatePort }, { "IDirectMusic::EnumMasterClock", ni_dm_EnumMasterClock },
        { "IDirectMusic::GetMasterClock", ni_dm_GetMasterClock }, { "IDirectMusic::SetMasterClock", ni_dm_SetMasterClock },
        { "IDirectMusic::Activate", ok2 }, { "IDirectMusic::GetDefaultPort", dm_GetDefaultPort },
        { "IDirectMusic::SetDirectSound", ok3 }, { 0, 0 } };
    static const win32hle_shim pt[] = {
        { "IDirectMusicPort::QueryInterface", pt_QueryInterface }, { "IDirectMusicPort::AddRef", hle_com_AddRef },
        { "IDirectMusicPort::Release", hle_com_Release },
        { "IDirectMusicPort::PlayBuffer", ni_pt_PlayBuffer },
        { "IDirectMusicPort::SetReadNotificationHandle", ni_pt_SetReadNotificationHandle },
        { "IDirectMusicPort::Read", ni_pt_Read }, { "IDirectMusicPort::DownloadInstrument", ni_pt_DownloadInstrument },
        { "IDirectMusicPort::UnloadInstrument", ni_pt_UnloadInstrument },
        { "IDirectMusicPort::GetLatencyClock", ni_pt_GetLatencyClock },
        { "IDirectMusicPort::GetRunningStats", ni_pt_GetRunningStats }, { "IDirectMusicPort::Compact", ok1 },
        { "IDirectMusicPort::GetCaps", pt_GetCaps }, { "IDirectMusicPort::DeviceIoControl", ni_pt_DeviceIoControl },
        { "IDirectMusicPort::SetNumChannelGroups", ok2 }, { "IDirectMusicPort::GetNumChannelGroups", pt_GetNumChannelGroups },
        { "IDirectMusicPort::Activate", ok2 }, { "IDirectMusicPort::SetChannelPriority", ni_pt_SetChannelPriority },
        { "IDirectMusicPort::GetChannelPriority", ni_pt_GetChannelPriority },
        { "IDirectMusicPort::SetDirectSound", ni_pt_SetDirectSound }, { "IDirectMusicPort::GetFormat", ni_pt_GetFormat }, { 0, 0 } };
    static const win32hle_shim ks[] = {
        IUNK("IKsControl(dmusic)", hle_com_Release),
        { "IKsControl(dmusic)::KsProperty", ks_KsProperty }, { "IKsControl(dmusic)::KsMethod", ni_ks_KsMethod },
        { "IKsControl(dmusic)::KsEvent", ni_ks_KsEvent }, { 0, 0 } };
    static const win32hle_shim sg[] = {
        IUNK("IDirectMusicSegment", sg_Release),
        { "IDirectMusicSegment::GetLength", sg_GetLength }, { "IDirectMusicSegment::SetLength", ni_sg_SetLength },
        { "IDirectMusicSegment::GetRepeats", sg_GetRepeats }, { "IDirectMusicSegment::SetRepeats", sg_SetRepeats },
        { "IDirectMusicSegment::GetDefaultResolution", sg_GetDefaultResolution },
        { "IDirectMusicSegment::SetDefaultResolution", ni_sg_SetDefaultResolution },
        { "IDirectMusicSegment::GetTrack", ni_sg_GetTrack }, { "IDirectMusicSegment::GetTrackGroup", ni_sg_GetTrackGroup },
        { "IDirectMusicSegment::InsertTrack", ni_sg_InsertTrack }, { "IDirectMusicSegment::RemoveTrack", ni_sg_RemoveTrack },
        { "IDirectMusicSegment::InitPlay", ni_sg_InitPlay }, { "IDirectMusicSegment::GetGraph", ni_sg_GetGraph },
        { "IDirectMusicSegment::SetGraph", ni_sg_SetGraph }, { "IDirectMusicSegment::AddNotificationType", ok2 },
        { "IDirectMusicSegment::RemoveNotificationType", ok2 }, { "IDirectMusicSegment::GetParam", sg_GetParam },
        { "IDirectMusicSegment::SetParam", sg_SetParam }, { "IDirectMusicSegment::Clone", ni_sg_Clone },
        { "IDirectMusicSegment::SetStartPoint", ni_sg_SetStartPoint }, { "IDirectMusicSegment::GetStartPoint", ni_sg_GetStartPoint },
        { "IDirectMusicSegment::SetLoopPoints", ni_sg_SetLoopPoints }, { "IDirectMusicSegment::GetLoopPoints", ni_sg_GetLoopPoints },
        { "IDirectMusicSegment::SetPChannelsUsed", ok3 }, { 0, 0 } };
    static const win32hle_shim ss[] = {
        IUNK("IDirectMusicSegmentState", ss_Release),
        { "IDirectMusicSegmentState::GetRepeats", ss_GetRepeats }, { "IDirectMusicSegmentState::GetSegment", ss_GetSegment },
        { "IDirectMusicSegmentState::GetStartTime", ss_GetZero }, { "IDirectMusicSegmentState::GetSeek", ss_GetZero },
        { "IDirectMusicSegmentState::GetStartPoint", ss_GetZero }, { 0, 0 } };
    g_vt_loader = hle_com_vtable(ld), g_vt_perf = hle_com_vtable(pf), g_vt_comp = hle_com_vtable(cp);
    g_vt_dm = hle_com_vtable(dm), g_vt_port = hle_com_vtable(pt), g_vt_ks = hle_com_vtable(ks);
    g_vt_seg = hle_com_vtable(sg), g_vt_ss = hle_com_vtable(ss);
}

/* ---- CoCreateInstance ---- */
static uint32_t create(const uint32_t *vt, const char *what, uint32_t *out) {
    vtables();
    if (!g_loader) {
        g_trace = getenv("EE_DMTRACE") != NULL;
        if (getenv("EE_MUSIC_GAIN")) g_synth_level = (float)atof(getenv("EE_MUSIC_GAIN"));
        if (getenv("EE_DMNOTES")) g_notes = fopen(getenv("EE_DMNOTES"), "w"), setvbuf(g_notes, NULL, _IOLBF, 0);
        Dm_setLogger(g_notes ? DmLogLevel_TRACE : g_trace ? DmLogLevel_INFO : DmLogLevel_WARN, dm_log, NULL);
        if (DmLoader_create(&g_loader, DmLoader_DEFAULT) != DmResult_SUCCESS) { g_loader = NULL; return E_FAIL; }
        DmLoader_addResolver(g_loader, resolve, NULL);
    }
    *out = hle_com_new(*vt, 8);
    fprintf(stderr, "[dmusic] %s -> 0x%08X\n", what, *out);
    return S_OK;
}
static uint32_t new_loader(const uint8_t *iid, uint32_t *out) { (void)iid; return create(&g_vt_loader, "DirectMusicLoader", out); }
static uint32_t new_composer(const uint8_t *iid, uint32_t *out) { (void)iid; return create(&g_vt_comp, "DirectMusicComposer", out); }
static uint32_t new_perf(const uint8_t *iid, uint32_t *out) { (void)iid; return create(&g_vt_perf, "DirectMusicPerformance", out); }

void ee_dmusic_register(void) {
    hle_com_register_class(k_clsid_loader, new_loader);
    hle_com_register_class(k_clsid_composer, new_composer);
    hle_com_register_class(k_clsid_perf, new_perf);
}
