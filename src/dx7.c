/*
 * dx7.c - DirectX 7 for Empire Earth's renderer DLLs (DX7HRDisplay.dll,
 * DX7HRTnLDisplay.dll): DirectDrawCreateEx / DirectDrawEnumerateExA,
 * IDirectDraw7, IDirectDrawSurface7, IDirect3D7, IDirect3DDevice7 and
 * IDirect3DVertexBuffer7, drawn with OpenGL (the legacy fixed-function
 * context macOS offers, as em4-recomp's Vision engine uses).
 *
 * win32hle's ddraw.c/d3d.c stop at DirectX 6 and draw in software; this is
 * a module of its own, beside them (other names: IDirectDraw7::...).
 *
 * Surfaces keep their pixels in guest memory (Lock hands them out). A
 * surface Direct3D renders into also gets a framebuffer object; whichever
 * side was written last holds the picture (gpu_newer / cpu_newer) and the
 * other is brought up to date when it is used: a Lock or GetDC reads the
 * FBO back, the next draw uploads what the CPU wrote. Blt and colour fills
 * onto such a surface are drawn on the GPU.
 *
 * The FBO is stored top-down: GL row 0 is the picture's top row, so a
 * readback is the surface's memory order. Projection flips y to match;
 * the window gets it flipped back when presented. Direct3D's culling then
 * maps as: D3DCULL_CCW culls what GL computes as clockwise (GL_BACK with
 * GL_CCW front faces).
 *
 * EE_D3DTRACE=1 prints every call; EE_SHOT=<file.ppm> writes the presented
 * frame every 2 s.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#include <SDL.h>
#include <OpenGL/gl.h>
#include <OpenGL/glext.h>
#include <time.h>
#include "win32hle.h"

static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

#define DD_OK                0u
#define DDERR_INVALIDPARAMS  0x80070057u
#define DDERR_UNSUPPORTED    0x80004001u
#define DDERR_NOTFOUND       0x887600FFu
#define DDERR_NOCOLORKEY     0x887600D7u
#define DDERR_NOPALETTEATTACHED 0x8876023Cu
#define DDERR_NOCLIPPERATTACHED 0x88760082u
#define E_NOINTERFACE        0x80004002u
#define DDENUMRET_OK         1u

#define DDSD_CAPS            0x00000001u
#define DDSD_HEIGHT          0x00000002u
#define DDSD_WIDTH           0x00000004u
#define DDSD_PITCH           0x00000008u
#define DDSD_BACKBUFFERCOUNT 0x00000020u
#define DDSD_ZBUFFERBITDEPTH 0x00000040u
#define DDSD_LPSURFACE       0x00000800u
#define DDSD_PIXELFORMAT     0x00001000u
#define DDSD_CKSRCBLT        0x00010000u
#define DDSD_MIPMAPCOUNT     0x00020000u
#define DDSD_REFRESHRATE     0x00040000u
#define DDSCAPS_BACKBUFFER   0x00000004u
#define DDSCAPS_COMPLEX      0x00000008u
#define DDSCAPS_FLIP         0x00000010u
#define DDSCAPS_FRONTBUFFER  0x00000020u
#define DDSCAPS_OFFSCREENPLAIN 0x00000040u
#define DDSCAPS_PRIMARYSURFACE 0x00000200u
#define DDSCAPS_SYSTEMMEMORY 0x00000800u
#define DDSCAPS_TEXTURE      0x00001000u
#define DDSCAPS_3DDEVICE     0x00002000u
#define DDSCAPS_VIDEOMEMORY  0x00004000u
#define DDSCAPS_VISIBLE      0x00008000u
#define DDSCAPS_ZBUFFER      0x00020000u
#define DDSCAPS_MIPMAP       0x00400000u
#define DDSCAPS_LOCALVIDMEM  0x10000000u
#define DDPF_ALPHAPIXELS     0x00000001u
#define DDPF_PALETTEINDEXED8 0x00000020u
#define DDPF_RGB             0x00000040u
#define DDPF_ZBUFFER         0x00000400u
#define DDBLT_COLORFILL      0x00000400u
#define DDBLT_KEYSRC         0x00008000u
#define DDBLT_KEYSRCOVERRIDE 0x00010000u
#define DDBLTFAST_SRCCOLORKEY 0x00000001u
#define DDCKEY_SRCBLT        0x00000008u

static int g_trace = -1;
static int trace(void) { if (g_trace < 0) g_trace = getenv("EE_D3DTRACE") != NULL; return g_trace; }
#define T(...) do { if (trace()) fprintf(stderr, "[dx7] " __VA_ARGS__); } while (0)

static float F(uint32_t bits) { float f; memcpy(&f, &bits, 4); return f; }
static float MF(uint32_t va) { return F(MEM32(va)); }

/* ================================================================ surfaces */
typedef struct dsurf {
    uint32_t self;
    int w, h, bpp, pitch;
    uint8_t *px;                                /* guest memory */
    uint32_t caps, caps2;
    uint32_t pf_flags, rmask, gmask, bmask, amask;
    int ck_on; uint32_t ck_lo, ck_hi;
    int primary, locks;
    struct dsurf *back, *zbuf, *mip;            /* flip chain, attached depth, next mip level */
    int mip_count;
    uint32_t gen;                               /* bumped when the CPU pixels change */
    uint32_t palette, clipper;
    /* GL */
    GLuint tex; uint32_t tex_gen; int tex_keyed;   /* as a texture, uploaded from px */
    int tex_w, tex_h, tex_levels;               /* its storage: the same again is a sub-image update (no reallocation) */
    GLuint fbo, color, depth;                   /* as a render target */
    int gpu_newer, cpu_newer;
    /* GDI on a render target (the game's texts, every frame) brings over only what it touches
     * (hle_gdi_touch_hook): these rectangles of px are newer than the FBO, the rest of px may be
     * stale (gpu_newer). Uploaded before the FBO is used, see part_flush. */
    int gpu_copy;                               /* an FBO only to hold pieces of a picture on the GPU (do_blt) */
#define NPART 48
    int npart;
    int part[NPART][4];                         /* l, t, r, b */
} dsurf_t;

#define MAXSURF 8192
static dsurf_t *g_surf[MAXSURF];
static uint32_t g_vt_dd7, g_vt_sf7, g_vt_d3d7, g_vt_dev7, g_vt_vb7, g_vt_clip7, g_vt_pal7, g_vt_gamma;
static uint32_t g_dd7, g_d3d7, g_dev7;
static int g_mode_w = 1024, g_mode_h = 768, g_mode_bpp = 16;
static dsurf_t *g_primary;

static dsurf_t *SF(uint32_t obj) {
    if (!obj || MEM32(obj) != g_vt_sf7) return NULL;
    uint32_t i = MEM32(obj + 8);
    return i < MAXSURF ? g_surf[i] : NULL;
}

static void masks_for(int bpp, uint32_t *r, uint32_t *g, uint32_t *b) {
    if (bpp == 16) *r = 0xF800, *g = 0x07E0, *b = 0x001F;
    else if (bpp >= 24) *r = 0xFF0000, *g = 0x00FF00, *b = 0x0000FF;
    else *r = *g = *b = 0;
}

/* ---- GL context ---- */
static SDL_GLContext g_ctx;
static SDL_Window *g_win;
static int g_has_window;
/* The context goes with whichever thread draws (Empire Earth's engine has its own); one
 * thread at a time runs guest code (the machine lock), so moving it is safe. */
static pthread_t g_ctx_thread;
static void gl_up(void) {
    if (g_ctx) {
        if (!pthread_equal(g_ctx_thread, pthread_self())) SDL_GL_MakeCurrent(g_win, g_ctx), g_ctx_thread = pthread_self();
        return;
    }
    g_win = hle_screen_gl_window();
    g_has_window = g_win != NULL;
    if (!g_win) {                               /* headless: a hidden window carries the context */
        SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
        if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) hle_fatal("[dx7] SDL video: %s", SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
        SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        g_win = SDL_CreateWindow("dx7", 0, 0, 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
        if (!g_win) hle_fatal("[dx7] hidden GL window: %s", SDL_GetError());
    }
    g_ctx = SDL_GL_CreateContext(g_win);
    if (!g_ctx) hle_fatal("[dx7] GL context: %s", SDL_GetError());
    g_ctx_thread = pthread_self();
    SDL_GL_SetSwapInterval(getenv("HLE_NOVSYNC") ? 0 : 1);
    fprintf(stderr, "[dx7] %s / %s / %s%s\n", (const char *)glGetString(GL_VENDOR), (const char *)glGetString(GL_RENDERER),
            (const char *)glGetString(GL_VERSION), g_has_window ? "" : " (headless)");
}

/* ---- pixel conversion ---- */
static inline uint32_t get_raw(const dsurf_t *s, const uint8_t *row, int x) {
    switch (s->bpp) {
    case 16: return ((const uint16_t *)row)[x];
    case 32: return ((const uint32_t *)row)[x];
    case 24: return (uint32_t)(row[3 * x] | row[3 * x + 1] << 8 | row[3 * x + 2] << 16);
    default: return row[x];
    }
}
static inline uint32_t ch_get(uint32_t v, uint32_t mask) {   /* a channel scaled to 0..255 */
    if (!mask) return 255;
    int sh = __builtin_ctz(mask);
    uint32_t m = mask >> sh, c = (v & mask) >> sh;
    return m == 255 ? c : (c * 255 + m / 2) / m;
}
static inline uint32_t ch_put(uint32_t c8, uint32_t mask) {
    if (!mask) return 0;
    int sh = __builtin_ctz(mask);
    uint32_t m = mask >> sh;
    return ((c8 * m + 127) / 255) << sh;
}
/* The surface (one level) as RGBA8 rows, top-down; keyed pixels get alpha 0. */
/* the bits a colour key compares: the colour's, not a 32-bit pixel's unused
 * top byte (Empire Earth's cursor images have 0xFF there, the key 0x000000FF) */
static uint32_t key_bits(const dsurf_t *s) { return s->bpp == 8 || s->amask ? 0xFFFFFFFFu : s->rmask | s->gmask | s->bmask; }
static void to_rgba_rect(const dsurf_t *s, uint8_t *out, int keyed, int x0, int y0, int w, int h) {
    uint32_t pal[256];
    int indexed = s->bpp == 8;
    if (indexed) {
        for (int i = 0; i < 256; i++) pal[i] = s->palette ? MEM32(MEM32(s->palette + 8) + 4u * (uint32_t)i) : (uint32_t)(i * 0x010101u);
    }
    uint32_t kb = key_bits(s), lo = s->ck_lo & kb, hi = (s->ck_hi < s->ck_lo ? s->ck_lo : s->ck_hi) & kb;
    if (!indexed && s->bpp == 16) {                  /* 16 bits: through a table of all 65536 pixels (cached per format) */
        static struct { uint32_t *t, r, g, b, a; } c[4];
        static int next;
        uint32_t *lut = NULL;
        for (int i = 0; i < 4 && !lut; i++)
            if (c[i].t && c[i].r == s->rmask && c[i].g == s->gmask && c[i].b == s->bmask && c[i].a == s->amask) lut = c[i].t;
        if (!lut) {
            int i = next++ & 3;
            if (!c[i].t) c[i].t = malloc(65536 * sizeof *c[i].t);
            c[i].r = s->rmask, c[i].g = s->gmask, c[i].b = s->bmask, c[i].a = s->amask, lut = c[i].t;
            for (uint32_t v = 0; v < 65536; v++)
                lut[v] = ch_get(v, s->rmask) | ch_get(v, s->gmask) << 8 | ch_get(v, s->bmask) << 16 | ch_get(v, s->amask) << 24;
        }
        for (int y = 0; y < h; y++) {
            const uint16_t *row = (const uint16_t *)(s->px + (size_t)(y0 + y) * (size_t)s->pitch) + x0;
            uint32_t *o = (uint32_t *)(out + (size_t)y * (size_t)w * 4);
            if (!keyed) for (int x = 0; x < w; x++) o[x] = lut[row[x]];
            else for (int x = 0; x < w; x++) { uint32_t v = row[x], k = v & kb; o[x] = k >= lo && k <= hi ? 0 : lut[v]; }
        }
        return;
    }
    if (0) {
        for (int y = 0; y < h; y++) {
            const uint16_t *row = (const uint16_t *)(s->px + (size_t)(y0 + y) * (size_t)s->pitch) + x0;
            uint8_t *o = out + (size_t)y * (size_t)w * 4;
            for (int x = 0; x < w; x++, o += 4) {
                uint32_t v = row[x], r = v >> 11, g = (v >> 5) & 63, b = v & 31;
                o[0] = (uint8_t)((r * 527 + 23) >> 6), o[1] = (uint8_t)((g * 259 + 33) >> 6), o[2] = (uint8_t)((b * 527 + 23) >> 6), o[3] = 255;
            }
        }
        return;
    }
    for (int y = 0; y < h; y++) {
        const uint8_t *row = s->px + (size_t)(y0 + y) * (size_t)s->pitch;
        uint8_t *o = out + (size_t)y * (size_t)w * 4;
        for (int xx = 0; xx < w; xx++, o += 4) {
            int x = x0 + xx;
            uint32_t v = get_raw(s, row, x);
            if (keyed && (v & kb) >= lo && (v & kb) <= hi) { o[0] = o[1] = o[2] = o[3] = 0; continue; }
            if (indexed) { uint32_t p = pal[v & 255]; o[0] = (uint8_t)p, o[1] = (uint8_t)(p >> 8), o[2] = (uint8_t)(p >> 16), o[3] = 255; continue; }
            o[0] = (uint8_t)ch_get(v, s->rmask), o[1] = (uint8_t)ch_get(v, s->gmask), o[2] = (uint8_t)ch_get(v, s->bmask);
            o[3] = s->amask ? (uint8_t)ch_get(v, s->amask) : 255;
        }
    }
}
static void to_rgba(const dsurf_t *s, uint8_t *out, int keyed) { to_rgba_rect(s, out, keyed, 0, 0, s->w, s->h); }
static void from_rgba_rect(dsurf_t *s, const uint8_t *in, int x0, int y0, int w, int h) {
    if (s->bpp == 16 && s->rmask == 0xF800 && s->gmask == 0x07E0 && s->bmask == 0x001F && !s->amask) {   /* the common case, fast */
        for (int y = 0; y < h; y++) {
            uint16_t *row = (uint16_t *)(s->px + (size_t)(y0 + y) * (size_t)s->pitch) + x0;
            const uint8_t *p = in + (size_t)y * (size_t)w * 4;
            for (int x = 0; x < w; x++, p += 4)
                row[x] = (uint16_t)(((p[0] * 31 + 127) / 255) << 11 | ((p[1] * 63 + 127) / 255) << 5 | ((p[2] * 31 + 127) / 255));
        }
        return;
    }
    for (int y = 0; y < h; y++) {
        uint8_t *row = s->px + (size_t)(y0 + y) * (size_t)s->pitch;
        const uint8_t *p = in + (size_t)y * (size_t)w * 4;
        for (int xx = 0; xx < w; xx++, p += 4) {
            int x = x0 + xx;
            uint32_t v = ch_put(p[0], s->rmask) | ch_put(p[1], s->gmask) | ch_put(p[2], s->bmask) | ch_put(p[3], s->amask);
            if (s->bpp == 16) ((uint16_t *)row)[x] = (uint16_t)v;
            else if (s->bpp == 32) ((uint32_t *)row)[x] = v;
            else if (s->bpp == 24) row[3 * x] = (uint8_t)v, row[3 * x + 1] = (uint8_t)(v >> 8), row[3 * x + 2] = (uint8_t)(v >> 16);
        }
    }
}
static void from_rgba(dsurf_t *s, const uint8_t *in) { from_rgba_rect(s, in, 0, 0, s->w, s->h); }

/* EE_DX7STAT=1: per 10 s, how many pixels went between the CPU and the GPU and why */
static struct { unsigned rb, rbpx, rbp, rbppx, up, uppx, tx, txpx, gdi, draws, pres, txgpu; double tx_ms; } g_dst;

static __thread double t_sleep_ms;                  /* x_Sleep: this thread's sleeping since its last frame */
static __thread unsigned t_sleep_n, t_sleep_max;

/* ---- render-target sync ---- */
static void rt_make(dsurf_t *s) {
    if (s->fbo) return;
    gl_up();
    glGenTextures(1, &s->color);
    glBindTexture(GL_TEXTURE_2D, s->color);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, s->w, s->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenRenderbuffersEXT(1, &s->depth);
    glBindRenderbufferEXT(GL_RENDERBUFFER_EXT, s->depth);
    glRenderbufferStorageEXT(GL_RENDERBUFFER_EXT, GL_DEPTH24_STENCIL8_EXT, s->w, s->h);
    glGenFramebuffersEXT(1, &s->fbo);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, s->fbo);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, s->color, 0);
    glFramebufferRenderbufferEXT(GL_FRAMEBUFFER_EXT, GL_DEPTH_ATTACHMENT_EXT, GL_RENDERBUFFER_EXT, s->depth);
    glFramebufferRenderbufferEXT(GL_FRAMEBUFFER_EXT, GL_STENCIL_ATTACHMENT_EXT, GL_RENDERBUFFER_EXT, s->depth);
    if (glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) != GL_FRAMEBUFFER_COMPLETE_EXT)
        hle_fatal("[dx7] render target %dx%d: framebuffer incomplete", s->w, s->h);
    glClearColor(0, 0, 0, 0);
    glClearDepth(1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    s->cpu_newer = 1, s->gpu_newer = 0;
    T("render target 0x%08X %dx%d\n", s->self, s->w, s->h);
}
/* the GDI-touched rectangles of px into the FBO */
static void part_flush(dsurf_t *s) {
    if (!s->npart) return;
    int n = s->npart;
    s->npart = 0;
    if (!s->fbo || s->cpu_newer) return;            /* all of px goes up anyway */
    gl_up();
    glBindTexture(GL_TEXTURE_2D, s->color);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (int i = 0; i < n; i++) {
        int l = s->part[i][0], t = s->part[i][1], w = s->part[i][2] - l, h = s->part[i][3] - t;
        uint8_t *buf = malloc((size_t)w * (size_t)h * 4);
        to_rgba_rect(s, buf, 0, l, t, w, h);
        glTexSubImage2D(GL_TEXTURE_2D, 0, l, t, w, h, GL_RGBA, GL_UNSIGNED_BYTE, buf);
        free(buf);
        g_dst.up++, g_dst.uppx += (unsigned)(w * h);
    }
}
static void rt_to_cpu(dsurf_t *s) {                 /* the FBO's picture into the surface's memory */
    part_flush(s);
    if (!s->fbo || !s->gpu_newer) return;
    gl_up();
    uint8_t *buf = malloc((size_t)s->w * (size_t)s->h * 4);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, s->fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, s->w, s->h, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    from_rgba(s, buf);
    free(buf);
    g_dst.rb++, g_dst.rbpx += (unsigned)(s->w * s->h);
    s->gpu_newer = 0;
    s->gen++;
}
static void cpu_to_rt(dsurf_t *s) {                 /* what the CPU wrote into the FBO */
    if (!s->cpu_newer) { part_flush(s); return; }
    s->npart = 0;
    if (!s->fbo) return;
    gl_up();
    uint8_t *buf = malloc((size_t)s->w * (size_t)s->h * 4);
    to_rgba(s, buf, 0);
    for (size_t i = 3; i < (size_t)s->w * (size_t)s->h * 4; i += 4) buf[i] = 255;
    glBindTexture(GL_TEXTURE_2D, s->color);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, s->w, s->h, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    free(buf);
    g_dst.up++, g_dst.uppx += (unsigned)(s->w * s->h);
    s->cpu_newer = 0;
}
/* the CPU is about to write the surface's memory */
static void cpu_write(dsurf_t *s) { rt_to_cpu(s); s->gen++; if (s->fbo) s->cpu_newer = 1; }

/* GDI is about to read or write this rectangle of a surface's pixels (gdidc.c's
 * hle_gdi_touch_hook): read back that much if the FBO is newer, and remember it
 * as newer in px. Rectangles that overlap one already noted go up first. */
static dsurf_t *g_touch_last;
static void draw_state_reset(void);
/* GDI's text on a surface whose picture is on the GPU (the resource bar, every frame): blended
 * there with its coverage as alpha, as gdidc.c's TextOut mixes it, instead of reading the
 * rectangle back (which waits for the GPU to finish the frame). EE_GDI_TEXT_GPU=0: off. */
static GLuint g_text_tex;
static int gdi_text(const uint8_t *px, int x, int y, int iw, int ih, const uint8_t *ink, uint32_t fg, uint32_t bg,
                    int opaque, int cl, int ct, int cr, int cb) {
    static int on = -1;
    if (on < 0) on = !getenv("EE_GDI_TEXT_GPU") || atoi(getenv("EE_GDI_TEXT_GPU")) > 0;
    if (!on || iw <= 0 || ih <= 0) return 0;
    dsurf_t *s = g_touch_last && g_touch_last->px == px ? g_touch_last : NULL;
    for (int i = 1; !s && i < MAXSURF; i++) if (g_surf[i] && g_surf[i]->px == px) s = g_surf[i];
    if (!s || !s->fbo || s->cpu_newer) return 0;          /* the CPU side is the picture: GDI draws there */
    g_touch_last = s;
    /* the rectangle on the surface, clipped */
    int l = x > cl ? x : cl, t = y > ct ? y : ct, r = x + iw < cr ? x + iw : cr, b = y + ih < cb ? y + ih : cb;
    if (l >= r || t >= b) return 1;
    gl_up();
    part_flush(s);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, s->fbo);
    draw_state_reset();
    glViewport(0, 0, s->w, s->h);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, s->w, 0, s->h, -1, 1);   /* GL y = the picture's row */
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glColorMask(1, 1, 1, 1);
    glEnable(GL_SCISSOR_TEST);
    glScissor(l, t, r - l, b - t);
    if (opaque) {
        glClearColor((bg & 255) / 255.f, ((bg >> 8) & 255) / 255.f, ((bg >> 16) & 255) / 255.f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    uint8_t *rgba = malloc((size_t)iw * (size_t)ih * 4);
    for (int i = 0; i < iw * ih; i++)
        rgba[4 * i] = (uint8_t)fg, rgba[4 * i + 1] = (uint8_t)(fg >> 8), rgba[4 * i + 2] = (uint8_t)(fg >> 16), rgba[4 * i + 3] = ink[i];
    if (!g_text_tex) glGenTextures(1, &g_text_tex);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, g_text_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, iw, ih, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    free(rgba);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);   /* the picture's alpha stays */
    glColor4f(1, 1, 1, 1);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2i(x, y);
    glTexCoord2f(1, 0); glVertex2i(x + iw, y);
    glTexCoord2f(1, 1); glVertex2i(x + iw, y + ih);
    glTexCoord2f(0, 1); glVertex2i(x, y + ih);
    glEnd();
    glBlendFunc(GL_ONE, GL_ZERO);
    draw_state_reset();
    s->gpu_newer = 1;
    s->gen++;
    g_dst.txgpu++;
    return 1;
}
static int g_gdi_part = -1;                         /* EE_GDI_FULL=1: whole-surface readback around GDI, as before */
static int gdi_part(void) { if (g_gdi_part < 0) g_gdi_part = getenv("EE_GDI_FULL") == NULL; return g_gdi_part; }
static void gdi_touch(const uint8_t *px, int l, int t, int r, int b) {
    static int gt = -1;
    if (gt < 0) gt = getenv("EE_GDITRACE") != NULL;
    if (gt) fprintf(stderr, "[gdi] px=%p (%d,%d,%d,%d) %dx%d\n", (const void *)px, l, t, r, b, r - l, b - t);
    dsurf_t *s = g_touch_last && g_touch_last->px == px ? g_touch_last : NULL;
    for (int i = 1; !s && i < MAXSURF; i++) if (g_surf[i] && g_surf[i]->px == px) s = g_surf[i];
    if (!s) return;
    g_touch_last = s;
    s->gen++;
    if (!s->fbo || s->cpu_newer) return;            /* px is the newer side already, all of it */
    for (int i = 0; i < s->npart; i++) {
        int *q = s->part[i];
        if (l >= q[0] && t >= q[1] && r <= q[2] && b <= q[3]) return;   /* inside one: px is current there */
        if (l < q[2] && r > q[0] && t < q[3] && b > q[1]) { part_flush(s); break; }
    }
    if (s->npart == NPART) part_flush(s);
    if (s->gpu_newer) {
        gl_up();
        int w = r - l, h = b - t;
        uint8_t *buf = malloc((size_t)w * (size_t)h * 4);
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, s->fbo);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(l, t, w, h, GL_RGBA, GL_UNSIGNED_BYTE, buf);
        from_rgba_rect(s, buf, l, t, w, h);
        free(buf);
        g_dst.rbp++, g_dst.rbppx += (unsigned)(w * h);
    }
    int *q = s->part[s->npart++];
    q[0] = l, q[1] = t, q[2] = r, q[3] = b;
}

/* ---- textures ---- */
static GLuint g_white;
static GLuint tex_of(dsurf_t *s, int keyed) {
    if (s->fbo && s->gpu_newer && keyed && s->gpu_copy) rt_to_cpu(s);   /* a copy held on the GPU, now keyed: from px */
    if (s->fbo && s->gpu_newer) { part_flush(s); return s->color; }   /* rendered into: use it as is */
    if (s->tex && s->tex_gen == s->gen && s->tex_keyed == keyed) return s->tex;
    double t0 = now_s();
    if (!s->tex) glGenTextures(1, &s->tex), s->tex_w = s->tex_h = s->tex_levels = 0;
    glBindTexture(GL_TEXTURE_2D, s->tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    int levels = 0;
    for (dsurf_t *m = s; m; m = m->mip) levels++;
    int same = s->tex_w == s->w && s->tex_h == s->h && s->tex_levels == levels;   /* re-specifying flushes the GL context */
    int level = 0;
    for (dsurf_t *m = s; m; m = m->mip, level++) {
        uint8_t *buf = malloc((size_t)m->w * (size_t)m->h * 4);
        m->ck_on = s->ck_on, m->ck_lo = s->ck_lo, m->ck_hi = s->ck_hi;
        to_rgba(m, buf, keyed);
        if (level == 0 && getenv("EE_TEXDUMP")) {     /* debugging: what a texture holds, colour and alpha side by side */
            char fn[1200];
            snprintf(fn, sizeof fn, "%s/t%05d_%dx%d_%d_%X_%X_%X_%X.ppm", getenv("EE_TEXDUMP"), (int)MEM32(s->self + 8), m->w, m->h, m->bpp,
                     m->amask, m->rmask, m->gmask, m->bmask);
            FILE *f = fopen(fn, "wb");
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", m->w * 2, m->h);
                for (int y = 0; y < m->h; y++) {
                    for (int x = 0; x < m->w; x++) fwrite(buf + 4 * ((size_t)y * m->w + x), 1, 3, f);
                    for (int x = 0; x < m->w; x++) { uint8_t a = buf[4 * ((size_t)y * m->w + x) + 3]; uint8_t g[3] = { a, a, a }; fwrite(g, 1, 3, f); }
                }
                fclose(f);
            }
        }
        if (same) glTexSubImage2D(GL_TEXTURE_2D, level, 0, 0, m->w, m->h, GL_RGBA, GL_UNSIGNED_BYTE, buf);
        else glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA8, m->w, m->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf);
        free(buf);
        g_dst.tx++, g_dst.txpx += (unsigned)(m->w * m->h);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, level - 1);
    s->tex_w = s->w, s->tex_h = s->h, s->tex_levels = levels;
    g_dst.tx_ms += (now_s() - t0) * 1e3;
    s->tex_gen = s->gen, s->tex_keyed = keyed;
    return s->tex;
}

/* ---- presenting ---- */
static void write_ppm(const char *file, dsurf_t *s) {
    uint8_t *buf = malloc((size_t)s->w * (size_t)s->h * 4);
    part_flush(s);
    if (s->fbo && !s->cpu_newer) {
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, s->fbo);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, s->w, s->h, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    } else to_rgba(s, buf, 0);
    FILE *f = fopen(file, "wb");
    if (f) {
        fprintf(f, "P6\n%d %d\n255\n", s->w, s->h);
        for (size_t i = 0; i < (size_t)s->w * (size_t)s->h; i++) fwrite(buf + 4 * i, 1, 3, f);
        fclose(f);
    }
    free(buf);
}
static char g_shot_req[1024];
/* the script's shot: the next presented frame */
void ee_dx7_request_shot(const char *path) { snprintf(g_shot_req, sizeof g_shot_req, "%s", path); }
/* the script's shot when nothing was presented meanwhile (a GDI window's still picture) */
void ee_dx7_shot_pending(void) {
    if (!g_shot_req[0] || !g_primary) return;
    gl_up();
    dsurf_t *t = g_primary->back ? g_primary->back : g_primary;
    write_ppm(g_shot_req, t);
    fprintf(stderr, "[shot] %s (not presented)\n", g_shot_req);
    g_shot_req[0] = 0;
}
/* Always in the log: the frame rate every 10 s and each gap over 100 ms between two pictures
 * ("[fps] hitch"), the player's stutters. EE_FPS=1: every second, with the swap's wait;
 * EE_FPSCAP=<n> (headless, tests): at most n a second, as VSync would. */
void hle_lockstat_self(double *wait_ms, double *max_wait_ms, unsigned *takes, unsigned *yields);
static struct { double late_max, take_max; unsigned late2, take2, nosleep; } g_pace;   /* frame_pace, for EE_DX7STAT */
static void fps_count(uint32_t t0) {
    static int fps = -1, n, cap, n10;
    static uint32_t since, swap_ms, last, prev, since10, worst;
    if (fps < 0) fps = getenv("EE_FPS") != NULL;
    {
        uint32_t t = hle_ticks_ms(), gap = prev ? t - prev : 0;
        if (gap > worst) worst = gap;
        static unsigned g20, g33;                        /* EE_DX7STAT: gaps over 20 / 33 ms per 10 s */
        if (prev && gap > 20) g20++;
        if (prev && gap > 33) g33++;
        if (gap > 100 && prev) fprintf(stderr, "[fps] hitch %u ms\n", gap);
        static int st1 = -1;                             /* EE_DX7STAT: what a slow frame (> 40 ms) did here */
        static __typeof__(g_dst) at;
        if (st1 < 0) st1 = getenv("EE_DX7STAT") != NULL;
        double lw = 0, lmax = 0; unsigned ltk = 0, lyd = 0;
        if (st1) hle_lockstat_self(&lw, &lmax, &ltk, &lyd);   /* HLE_LOCKSTAT=1: this thread's waits for the machine */
        if (st1 && gap > 40 && prev)
            fprintf(stderr, "[dx7stat] slow frame %u ms: textures %u (%.0f kpx, %.1f ms), readbacks %u+%u, uploads %u, gdi %u, draws %u, "
                    "slept %.1f ms in %u Sleep (longest asked %u ms), machine wait %.1f ms in %u takes, %u yields (tid %X)\n", gap,
                    g_dst.tx - at.tx, (g_dst.txpx - at.txpx) / 1e3, g_dst.tx_ms - at.tx_ms, g_dst.rb - at.rb, g_dst.rbp - at.rbp,
                    g_dst.up - at.up, g_dst.gdi - at.gdi, g_dst.draws - at.draws, t_sleep_ms, t_sleep_n, t_sleep_max, lw, ltk, lyd, hle_thread_id());
        t_sleep_ms = 0, t_sleep_n = 0, t_sleep_max = 0;
        at = g_dst;
        prev = t, n10++;
        if (!since10) since10 = t;
        if (t - since10 >= 10000) {
            fprintf(stderr, "[fps] %.0f a second over 10 s, longest gap %u ms\n", n10 * 1000.0 / (t - since10), worst);
            static int st = -1;
            if (st < 0) st = getenv("EE_DX7STAT") != NULL;
            if (st) fprintf(stderr, "[dx7stat] per frame: readback %.2f (%.0f kpx), piece %.2f (%.1f kpx), upload %.2f (%.0f kpx), "
                            "textures %.2f (%.1f kpx), gdi %.2f, gpu texts %.2f, draws %.1f\n",
                            (double)g_dst.rb / n10, g_dst.rbpx / 1e3 / n10, (double)g_dst.rbp / n10, g_dst.rbppx / 1e3 / n10,
                            (double)g_dst.up / n10, g_dst.uppx / 1e3 / n10, (double)g_dst.tx / n10, g_dst.txpx / 1e3 / n10,
                            (double)g_dst.gdi / n10, (double)g_dst.txgpu / n10, (double)g_dst.draws / n10);
            if (st) fprintf(stderr, "[dx7stat] texture uploads %.1f ms over 10 s, gaps > 20 ms %u, > 33 ms %u\n", g_dst.tx_ms, g20, g33);
            if (st) fprintf(stderr, "[dx7stat] pacing: %u frames without a wait, sleep late > 2 ms %u (max %.1f ms), machine back > 2 ms %u (max %.1f ms)\n",
                            g_pace.nosleep, g_pace.late2, g_pace.late_max * 1e3, g_pace.take2, g_pace.take_max * 1e3);
            memset(&g_pace, 0, sizeof g_pace);
            g20 = g33 = 0;
            memset(&g_dst, 0, sizeof g_dst), memset(&at, 0, sizeof at);
            n10 = 0, worst = 0, since10 = t;
        }
    }
    (void)cap, (void)last;
    if (fps) {
        uint32_t t = hle_ticks_ms();
        n++, swap_ms += t - t0;
        if (t - since >= 1000) fprintf(stderr, "[fps] %d, swap %u ms\n", n, swap_ms), n = 0, swap_ms = 0, since = t;
    }
}

/* Frame pacing: with the IOSurface layer (dx7_layer.c) nothing waits for the display, so the
 * frames are spaced here, at the display's refresh rate; EE_FPSCAP=<n> another rate (also
 * headless, for tests), EE_FPSCAP=0 none. The wait gives the guest lock up, so the game's
 * other threads run meanwhile (a swap that waits for VSync would hold it). */
#include <time.h>
#include <pthread.h>
#include <pthread/qos.h>
GLuint ee_layer_fbo(SDL_Window *w, int dw, int dh);
int ee_layer_swap(void);
/* EE_PACE_RT (default on, 0 = off): for the pacing sleep only, the thread is a time-constraint (real-time) thread, whose timers fire on
 * time; otherwise macOS coalesced the wake-up by up to ~6-7 ms (measured here even at nice 0 and QoS user-interactive:
 * 2 of 3 sleeps of 14 ms > 2 ms late), and at 60 fps every eighth to twelfth frame came 22 ms after the one before
 * (a missed refresh). Back to the standard policy before the game runs again (a busy real-time thread gets demoted). */
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
static void pace_rt(int on, double period) {
    if (on) {
        static double ms2abs;
        if (!ms2abs) { mach_timebase_info_data_t tb; mach_timebase_info(&tb); ms2abs = 1e6 * tb.denom / tb.numer; }
        thread_time_constraint_policy_data_t p = { (uint32_t)(period * 1e3 * ms2abs), (uint32_t)(0.5 * ms2abs), (uint32_t)(1 * ms2abs), 1 };
        kern_return_t r = thread_policy_set(mach_thread_self(), THREAD_TIME_CONSTRAINT_POLICY, (thread_policy_t)&p, THREAD_TIME_CONSTRAINT_POLICY_COUNT);
        static int said;
        if (!said++) fprintf(stderr, "[dx7] EE_PACE_RT: pacing sleep as a time-constraint thread (%s)\n", r == KERN_SUCCESS ? "ok" : "refused");
    } else {
        thread_standard_policy_data_t p = { 0 };
        thread_policy_set(mach_thread_self(), THREAD_STANDARD_POLICY, (thread_policy_t)&p, THREAD_STANDARD_POLICY_COUNT);
    }
}
static void frame_pace(int paced_by_us) {
    static int cap = -2;
    static double next;
    if (cap == -2) cap = getenv("EE_FPSCAP") && *getenv("EE_FPSCAP") ? atoi(getenv("EE_FPSCAP")) : -1;
    int fps = cap;
    if (fps < 0) {
        if (!paced_by_us) return;
        SDL_DisplayMode m;
        static int hz;
        if (!hz) hz = g_win && SDL_GetWindowDisplayMode(g_win, &m) == 0 && m.refresh_rate >= 30 ? m.refresh_rate : 60;
        fps = hz;
    }
    if (fps <= 0) return;
    static int qos = -1;                                 /* EE_PACE_QOS=1: the presenting thread "user interactive" (smallest timer slack) */
    if (qos < 0) {
        qos = getenv("EE_PACE_QOS") && atoi(getenv("EE_PACE_QOS")) > 0;
        if (qos) { int r = pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0); fprintf(stderr, "[dx7] pacing thread QoS user-interactive: %s\n", r ? "refused" : "ok"); }
    }
    static int rt = -1;
    if (rt < 0) rt = !getenv("EE_PACE_RT") || atoi(getenv("EE_PACE_RT")) > 0;   /* default on; EE_PACE_RT=0: plain nanosleep */
    double period = 1.0 / fps, now = now_s();
    if (next == 0 || now - next > period) next = now;     /* behind by more than a frame: start over */
    next += period;
    if (next - now > 0.0003) {
        hle_block_begin();
        if (rt) pace_rt(1, period);
        double left;
        while ((left = next - now_s()) > 0.0002) {
            struct timespec ts = { 0, (long)((left > 0.002 ? left - 0.001 : left) * 1e9) };
            nanosleep(&ts, NULL);
        }
        double t1 = now_s();
        if (rt) pace_rt(0, period);
        hle_block_end();
        double t2 = now_s();
        /* EE_DX7STAT: how late the sleep ended, how long taking the machine back took */
        if (t1 - next > g_pace.late_max) g_pace.late_max = t1 - next;
        if (t1 - next > 0.002) g_pace.late2++;
        if (t2 - t1 > g_pace.take_max) g_pace.take_max = t2 - t1;
        if (t2 - t1 > 0.002) g_pace.take2++;
    } else g_pace.nosleep++;
}
/* ---- black flashes (player: "every now and then short black bars") ----
 * Always on (EE_BLACKCHECK=0 off): every shown picture is shrunk to 128x72 on the GPU and read back a frame late
 * through two pixel buffers (no stall). A frame whose share of pure-black probe pixels jumps by 15 points or more
 * over the frame before (or that has new black bands at an edge) is logged as "[black]" with the path that showed it
 * (flip, gdi = a window DC's text shown without a Flip, blt/unlock/releasedc = windowed primary), the time since
 * the last Flip, the bands in screen pixels, the window's drawable size and the letterbox; the end of the
 * flash too. Unexplored map is black as well but does not jump from one frame to the next. Besides: a change of
 * the letterbox ("[present]") and a full IOSurface ring are logged. EE_BLACKCHECK=2: every frame's numbers. */
static const char *g_present_why = "flip";
#define BP_W 128
#define BP_H 72
static struct { int on, init, cur, have[2], fw[2], fh[2], ox[2], oy[2], dw[2], dh[2]; GLuint fbo, rb, pbo[2]; const char *why[2];
                uint32_t gap[2], t[2]; double prev_frac, base_frac, flash_frac; int prev_top, prev_bot, prev_left, prev_right, flash, flash_n; uint32_t flash_t0; } g_bp;
static void black_scan(const uint8_t *px, int *top, int *bot, int *left, int *right, double *frac) {
    int nb = 0;
    #define BLK(x, y) (px[((y) * BP_W + (x)) * 4] < 3 && px[((y) * BP_W + (x)) * 4 + 1] < 3 && px[((y) * BP_W + (x)) * 4 + 2] < 3)
    for (int y = 0; y < BP_H; y++) for (int x = 0; x < BP_W; x++) nb += BLK(x, y);
    *frac = nb / (double)(BP_W * BP_H);
    /* rows are bottom-up (GL): row 0 is the picture's bottom */
    int r;
    for (r = 0; r < BP_H; r++) { int all = 1; for (int x = 0; x < BP_W && all; x++) all = BLK(x, BP_H - 1 - r); if (!all) break; } *top = r;
    for (r = 0; r < BP_H; r++) { int all = 1; for (int x = 0; x < BP_W && all; x++) all = BLK(x, r); if (!all) break; } *bot = r;
    for (r = 0; r < BP_W; r++) { int all = 1; for (int y = 0; y < BP_H && all; y++) all = BLK(r, y); if (!all) break; } *left = r;
    for (r = 0; r < BP_W; r++) { int all = 1; for (int y = 0; y < BP_H && all; y++) all = BLK(BP_W - 1 - r, y); if (!all) break; } *right = r;
    #undef BLK
}
static void black_probe(GLuint wfb, int dw, int dh, int ox, int oy, int fw, int fh, uint32_t gap) {
    if (!g_bp.init) {
        g_bp.init = 1;
        const char *e = getenv("EE_BLACKCHECK");
        g_bp.on = e && *e ? atoi(e) : 1;
        if (!g_bp.on) return;
        glGenFramebuffersEXT(1, &g_bp.fbo); glGenRenderbuffersEXT(1, &g_bp.rb);
        glBindRenderbufferEXT(GL_RENDERBUFFER_EXT, g_bp.rb);
        glRenderbufferStorageEXT(GL_RENDERBUFFER_EXT, GL_RGBA8, BP_W, BP_H);
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, g_bp.fbo);
        glFramebufferRenderbufferEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_RENDERBUFFER_EXT, g_bp.rb);
        if (glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) != GL_FRAMEBUFFER_COMPLETE_EXT) { g_bp.on = 0; fprintf(stderr, "[black] probe FBO incomplete: off\n"); }
        glGenBuffers(2, g_bp.pbo);
        for (int i = 0; i < 2; i++) {
            glBindBuffer(GL_PIXEL_PACK_BUFFER, g_bp.pbo[i]);
            glBufferData(GL_PIXEL_PACK_BUFFER, BP_W * BP_H * 4, NULL, GL_STREAM_READ);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, wfb);
        fprintf(stderr, "[black] flash check on (EE_BLACKCHECK=0 off, 2 every frame)\n");
    }
    if (!g_bp.on) return;
    int i = g_bp.cur;
    /* this frame: shrink what the window shows (all of it, bars included) into the probe, read into pbo[i] */
    glBindFramebufferEXT(GL_READ_FRAMEBUFFER_EXT, wfb);
    glBindFramebufferEXT(GL_DRAW_FRAMEBUFFER_EXT, g_bp.fbo);
    glBlitFramebufferEXT(0, 0, dw, dh, 0, 0, BP_W, BP_H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebufferEXT(GL_READ_FRAMEBUFFER_EXT, g_bp.fbo);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, g_bp.pbo[i]);
    glReadPixels(0, 0, BP_W, BP_H, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    g_bp.have[i] = 1, g_bp.why[i] = g_present_why, g_bp.gap[i] = gap, g_bp.t[i] = hle_ticks_ms();
    g_bp.dw[i] = dw, g_bp.dh[i] = dh, g_bp.ox[i] = ox, g_bp.oy[i] = oy, g_bp.fw[i] = fw, g_bp.fh[i] = fh;
    /* the frame before: its pixels are there by now */
    int j = i ^ 1;
    if (g_bp.have[j]) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, g_bp.pbo[j]);
        const uint8_t *px = glMapBuffer(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY);
        if (px) {
            int top, bot, left, right; double frac;
            black_scan(px, &top, &bot, &left, &right, &frac);
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
            int sy = g_bp.dh[j] / BP_H + 1, sx = g_bp.dw[j] / BP_W + 1;   /* one probe pixel in screen pixels (about) */
            int bands = top > g_bp.prev_top + 1 || bot > g_bp.prev_bot + 1 || left > g_bp.prev_left + 1 || right > g_bp.prev_right + 1;
            static int scans;
            int jump = scans++ > 0 && (frac - g_bp.prev_frac >= 0.15 || (bands && (top + bot + left + right) * 1.0 >= 4));
            if (g_bp.on >= 2) fprintf(stderr, "[black] t=%u %s black %.0f%% bands top %d bottom %d left %d right %d (probe px)\n", g_bp.t[j], g_bp.why[j], frac * 100, top, bot, left, right);
            if (jump && !g_bp.flash) {
                static int n; static uint32_t win0;
                if (g_bp.t[j] - win0 > 10000) win0 = g_bp.t[j], n = 0;
                if (n++ < 20)                            /* at most 20 per 10 s */
                    fprintf(stderr, "[black] flash t=%u via %s, %u ms since the last Flip: black %.0f%% (before %.0f%%), bands ~top %d bottom %d left %d right %d px; "
                            "drawable %dx%d, picture %dx%d at %d,%d\n", g_bp.t[j], g_bp.why[j], g_bp.gap[j], frac * 100, g_bp.prev_frac * 100,
                            top * sy, bot * sy, left * sx, right * sx, g_bp.dw[j], g_bp.dh[j], g_bp.fw[j], g_bp.fh[j], g_bp.ox[j], g_bp.oy[j]);
                g_bp.flash = 1, g_bp.flash_n = 0, g_bp.flash_t0 = g_bp.t[j], g_bp.base_frac = g_bp.prev_frac, g_bp.flash_frac = frac;
                g_bp.prev_top = top, g_bp.prev_bot = bot, g_bp.prev_left = left, g_bp.prev_right = right;   /* the flash's own level */
            } else if (g_bp.flash) {
                g_bp.flash_n++;
                if (frac <= g_bp.base_frac + 0.05 || frac <= g_bp.flash_frac - 0.15 || g_bp.flash_n > 600) {
                    fprintf(stderr, g_bp.flash_n <= 600 ? "[black] flash over after %d frames, %u ms\n" : "[black] still black after %d frames (%u ms): a dark scene, not a flash\n",
                            g_bp.flash_n, g_bp.t[j] - g_bp.flash_t0);
                    g_bp.flash = 0;
                }
            }
            if (!g_bp.flash) g_bp.prev_top = top, g_bp.prev_bot = bot, g_bp.prev_left = left, g_bp.prev_right = right;
            g_bp.prev_frac = frac;
        }
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    g_bp.cur = j;
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, wfb);
}
volatile uint32_t hle_present_tid;                      /* the thread presenting (diagnostics: HLE_WAITSTAT builds) */
static uint32_t g_last_flip;
static void present(dsurf_t *s) {
    hle_present_tid = hle_thread_id();
    hle_frames++;                                   /* wsock32.c's network watchdog: frames still come */
    gl_up();
    rt_make(s);
    cpu_to_rt(s);
    if (g_shot_req[0]) write_ppm(g_shot_req, s), fprintf(stderr, "[shot] %s\n", g_shot_req), g_shot_req[0] = 0;
    static uint32_t last_shot;
    const char *shot = getenv("EE_SHOT");
    if (shot && hle_ticks_ms() - last_shot >= 2000) write_ppm(shot, s), last_shot = hle_ticks_ms();
    if (!g_has_window) { s->gpu_newer = 1; frame_pace(0); fps_count(hle_ticks_ms()); return; }
    int dw, dh;
    SDL_GL_GetDrawableSize(g_win, &dw, &dh);
    GLuint wfb = ee_layer_fbo(g_win, dw, dh);               /* 0: SDL's window framebuffer */
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, wfb);
    glColorMask(1, 1, 1, 1);
    glClearColor(0, 0, 0, 1);
    double sx = (double)dw / s->w, sy = (double)dh / s->h, sc = sx < sy ? sx : sy;
    int ow = (int)(s->w * sc + 0.5), oh = (int)(s->h * sc + 0.5), ox = (dw - ow) / 2, oy = (dh - oh) / 2;
    /* Only the letterbox is cleared, not the whole drawable: the layer's IOSurface may still be on screen (all of the
     * ring held by the compositor, "[present] all ... IOSurfaces still held"), and a full clear before the blit could
     * then be seen as a black frame or black band. EE_PRESENT_CLEAR=1: the whole drawable as before. */
    static int full_clear = -1;
    if (full_clear < 0) full_clear = getenv("EE_PRESENT_CLEAR") && atoi(getenv("EE_PRESENT_CLEAR")) > 0;
    if (full_clear) { glDisable(GL_SCISSOR_TEST); glClear(GL_COLOR_BUFFER_BIT); }
    else if (ox > 0 || oy > 0 || ow < dw || oh < dh) {
        int r[4][4] = { { 0, 0, dw, oy }, { 0, oy + oh, dw, dh - oy - oh }, { 0, oy, ox, oh }, { ox + ow, oy, dw - ox - ow, oh } };
        glEnable(GL_SCISSOR_TEST);
        for (int i = 0; i < 4; i++) if (r[i][2] > 0 && r[i][3] > 0) glScissor(r[i][0], r[i][1], r[i][2], r[i][3]), glClear(GL_COLOR_BUFFER_BIT);
    }
    glDisable(GL_SCISSOR_TEST);
    glBindFramebufferEXT(GL_READ_FRAMEBUFFER_EXT, s->fbo);
    glBindFramebufferEXT(GL_DRAW_FRAMEBUFFER_EXT, wfb);
    glBlitFramebufferEXT(0, 0, s->w, s->h, ox, oy + oh, ox + ow, oy, GL_COLOR_BUFFER_BIT,   /* top-down -> the window's bottom-up */
                         ow == s->w && oh == s->h ? GL_NEAREST : GL_LINEAR);
    {   /* the letterbox (black bars around the picture) changed: say so, with the drawable and the picture */
        static int lw, lh, lpw, lph;
        if (dw != lw || dh != lh || s->w != lpw || s->h != lph) {
            fprintf(stderr, "[present] t=%u drawable %dx%d, picture %dx%d -> shown %dx%d at %d,%d%s\n", hle_ticks_ms(), dw, dh, s->w, s->h, ow, oh, ox, oy,
                    ox > 0 || oy > 0 ? " (black bars)" : "");
            lw = dw, lh = dh, lpw = s->w, lph = s->h;
        }
    }
    black_probe(wfb, dw, dh, ox, oy, s->w, s->h, g_last_flip ? hle_ticks_ms() - g_last_flip : 0);
    g_present_why = "flip";
    uint32_t t0 = hle_ticks_ms();
    int layered = ee_layer_swap();
    if (!layered) SDL_GL_SwapWindow(g_win);
    s->gpu_newer = 1;
    frame_pace(layered);
    fps_count(t0);
}

/* the display's size in pixels (Retina: the points times the backing scale; main.c's EE_RES=native) */
int ee_dx7_display_pixels(int *w, int *h) {
    int dw, dh;
    if (!hle_screen_desktop(&dw, &dh)) return 0;
    SDL_Window *win = hle_screen_gl_window();
    double sc = 1;
    if (win) {
        int ww, wh, pw, ph;
        SDL_GetWindowSize(win, &ww, &wh);
        SDL_GL_GetDrawableSize(win, &pw, &ph);
        if (ww > 0 && pw > 0) sc = (double)pw / ww;
    }
    *w = (int)(dw * sc + 0.5), *h = (int)(dh * sc + 0.5);
    return 1;
}
/* a window point (SDL's, in points) -> the game's pixels, letterboxed as present() shows it */
int ee_dx7_to_game(int x, int y, float *gx, float *gy) {
    dsurf_t *p = g_primary;
    int ww, wh;
    if (!p || p->w <= 0 || p->h <= 0) return 0;
    if (g_has_window) SDL_GetWindowSize(g_win, &ww, &wh);
    else ww = p->w, wh = p->h;                           /* headless (a script's pointer): 1:1 */
    if (ww <= 0 || wh <= 0) return 0;
    double sx = (double)ww / p->w, sy = (double)wh / p->h, sc = sx < sy ? sx : sy;
    /* the picture's first point is 0, its last the game's bound (w, h): Empire Earth scrolls
     * only with its cursor right on the edge (x <= 0, x >= w), as a Windows mouse gets there */
    double aw = p->w * sc - 1, ah = p->h * sc - 1;
    double fx = (x - (ww - p->w * sc) / 2) * p->w / (aw > 1 ? aw : 1), fy = (y - (wh - p->h * sc) / 2) * p->h / (ah > 1 ? ah : 1);
    *gx = (float)(fx < 0 ? 0 : fx > p->w ? p->w : fx);
    *gy = (float)(fy < 0 ? 0 : fy > p->h ? p->h : fy);
    return 1;
}

/* A window's GDI drawing (a GetDC/BeginPaint DC of a window over the
 * full-screen game: Empire Earth's GDI dialogs) goes where it does in
 * exclusive mode, onto the picture on screen, and is shown after each blit. */
static void gdi_present(void) {
    dsurf_t *p = g_primary;
    if (!p) return;
    dsurf_t *t = p->back ? p->back : p;
    if (!gdi_part()) { t->gen++; if (t->fbo) t->cpu_newer = 1, t->gpu_newer = 0; }
    /* the back buffer, shown without a Flip: if the game is only slow (a long frame), it may be half drawn */
    static uint32_t said_t; static unsigned said_n;
    uint32_t now = hle_ticks_ms();
    if (g_last_flip && now - g_last_flip < 5000) {
        said_n++;
        if (now - said_t >= 2000) {
            fprintf(stderr, "[present] t=%u window-DC text shown from the back buffer without a Flip (%u ms since the last), %u times\n", now, now - g_last_flip, said_n);
            said_t = now, said_n = 0;
        }
    }
    g_present_why = "gdi";
    present(t);
}
/* Around a window DC (ee_shims.c's GetDC/BeginPaint ... ReleaseDC/EndPaint):
 * the picture is read back first, so GDI draws onto what is on screen (the
 * game's resource counts and chat are TextOutA on its window), and what it
 * drew is the newer side afterwards. */
static int g_gdi_open;
void ee_dx7_gdi_begin(void) {
    dsurf_t *p = g_primary;
    if (!p || g_gdi_open++) return;
    g_dst.gdi++;
    if (gdi_part()) return;                                  /* gdi_touch brings over what GDI touches */
    gl_up();
    cpu_write(p->back ? p->back : p);
}
void ee_dx7_gdi_end(void) {
    if (!g_gdi_open || --g_gdi_open || !g_primary) return;
    if (getenv("EE_GDIDUMP")) {                              /* debugging: the CPU side after a window DC */
        dsurf_t *t = g_primary->back ? g_primary->back : g_primary;
        int keep = t->cpu_newer; t->cpu_newer = 1;
        write_ppm(getenv("EE_GDIDUMP"), t);
        t->cpu_newer = keep;
    }
    if (hle_ticks_ms() - g_last_flip < 200) {                /* the game is flipping: the next Flip shows it */
        dsurf_t *t = g_primary->back ? g_primary->back : g_primary;
        if (!gdi_part()) { t->gen++; if (t->fbo) t->cpu_newer = 1, t->gpu_newer = 0; }
    } else gdi_present();
}

/* ---- blits ---- */
static void draw_state_reset(void);
/* src (or a fill colour) onto an FBO surface, drawn as a quad */
static void gpu_blit(dsurf_t *d, int dl, int dt, int dr, int db, dsurf_t *s, int sl, int st, int sr, int sb, int keyed, int fill, uint32_t color) {
    gl_up();
    rt_make(d);
    cpu_to_rt(d);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, d->fbo);
    draw_state_reset();
    glViewport(0, 0, d->w, d->h);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, d->w, 0, d->h, -1, 1);   /* GL y = the picture's row */
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    if (fill) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(dl, dt, dr - dl, db - dt);
        uint32_t r = ch_get(color, d->rmask), g = ch_get(color, d->gmask), b = ch_get(color, d->bmask);
        glClearColor(r / 255.f, g / 255.f, b / 255.f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
    } else {
        GLuint t = tex_of(s, keyed);
        glActiveTexture(GL_TEXTURE0);
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        if (keyed) { glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER, 0); }
        float u0 = (float)sl / s->w, u1 = (float)sr / s->w, v0 = (float)st / s->h, v1 = (float)sb / s->h;
        glColor4f(1, 1, 1, 1);
        glBegin(GL_QUADS);
        glTexCoord2f(u0, v0); glVertex2i(dl, dt);
        glTexCoord2f(u1, v0); glVertex2i(dr, dt);
        glTexCoord2f(u1, v1); glVertex2i(dr, db);
        glTexCoord2f(u0, v1); glVertex2i(dl, db);
        glEnd();
        glDisable(GL_ALPHA_TEST);
        glDisable(GL_TEXTURE_2D);
    }
    d->gpu_newer = 1;
    draw_state_reset();
}
static inline void put_raw(dsurf_t *s, uint8_t *row, int x, uint32_t v) {
    if (s->bpp == 16) ((uint16_t *)row)[x] = (uint16_t)v;
    else if (s->bpp == 32) ((uint32_t *)row)[x] = v;
    else if (s->bpp == 8) row[x] = (uint8_t)v;
    else row[3 * x] = (uint8_t)v, row[3 * x + 1] = (uint8_t)(v >> 8), row[3 * x + 2] = (uint8_t)(v >> 16);
}
static void cpu_blit(dsurf_t *d, int dl, int dt, int dr, int db, dsurf_t *s, int sl, int st, int sr, int sb, int keyed, uint32_t lo, uint32_t hi) {
    int dw = dr - dl, dh = db - dt, sw = sr - sl, sh = sb - st;
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;
    /* a small piece of a rendered picture (the cursor's save-under, every
     * frame): read back that piece only, the FBO stays the current side */
    if (s->fbo && s->gpu_newer && s != d && sl >= 0 && st >= 0 && sr <= s->w && sb <= s->h && (long)sw * sh * 4 < (long)s->w * s->h) {
        gl_up();
        part_flush(s);
        uint8_t *rgba = malloc((size_t)sw * (size_t)sh * 4);
        dsurf_t piece = *s;
        piece.w = sw, piece.h = sh, piece.pitch = sw * (s->bpp / 8), piece.fbo = 0;
        piece.px = malloc((size_t)piece.pitch * (size_t)sh);
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, s->fbo);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(sl, st, sw, sh, GL_RGBA, GL_UNSIGNED_BYTE, rgba);   /* top-down: row st is the piece's top */
        g_dst.rbp++, g_dst.rbppx += (unsigned)(sw * sh);
        from_rgba(&piece, rgba);
        free(rgba);
        cpu_blit(d, dl, dt, dr, db, &piece, 0, 0, sw, sh, keyed, lo, hi);
        free(piece.px);
        return;
    }
    rt_to_cpu(s);
    cpu_write(d);
    uint8_t *copy = NULL;
    const uint8_t *spx = s->px;
    if (s == d) { copy = malloc((size_t)s->pitch * (size_t)s->h); memcpy(copy, s->px, (size_t)s->pitch * (size_t)s->h); spx = copy; }
    uint32_t kb = key_bits(s);
    lo &= kb, hi &= kb;
    for (int y = 0; y < dh; y++) {
        int ty = dt + y, sy = st + (int)((long)y * sh / dh);
        if (ty < 0 || ty >= d->h || sy < 0 || sy >= s->h) continue;
        uint8_t *drow = d->px + (size_t)ty * (size_t)d->pitch;
        const uint8_t *srow = spx + (size_t)sy * (size_t)s->pitch;
        for (int x = 0; x < dw; x++) {
            int tx = dl + x, sx = sl + (int)((long)x * sw / dw);
            if (tx < 0 || tx >= d->w || sx < 0 || sx >= s->w) continue;
            uint32_t v = get_raw(s, srow, sx);
            if (keyed && (v & kb) >= lo && (v & kb) <= hi) continue;
            if (s->bpp != d->bpp) {                     /* convert through RGBA */
                uint32_t r = ch_get(v, s->rmask), g = ch_get(v, s->gmask), b = ch_get(v, s->bmask);
                v = ch_put(r, d->rmask) | ch_put(g, d->gmask) | ch_put(b, d->bmask);
            }
            put_raw(d, drow, tx, v);
        }
    }
    free(copy);
}
static void cpu_fill(dsurf_t *d, int l, int t, int r, int b, uint32_t c) {
    cpu_write(d);
    if (l < 0) l = 0;
    if (t < 0) t = 0;
    if (r > d->w) r = d->w;
    if (b > d->h) b = d->h;
    for (int y = t; y < b; y++) for (int x = l; x < r; x++) put_raw(d, d->px + (size_t)y * (size_t)d->pitch, x, c);
}

/* ---- surface creation ---- */
static uint32_t new_surface(int w, int h, int bpp, uint32_t caps) {
    int id = -1;
    for (int i = 1; i < MAXSURF; i++) if (!g_surf[i]) { id = i; break; }
    if (id < 0) hle_fatal("[dx7] too many surfaces");
    dsurf_t *s = calloc(1, sizeof *s);
    s->w = w, s->h = h, s->bpp = bpp, s->caps = caps;
    s->pitch = ((w * (bpp / 8)) + 3) & ~3;
    if (s->pitch == 0) s->pitch = (w + 3) & ~3;
    s->px = hle_alloc((uint32_t)s->pitch * (uint32_t)h + 4096);
    if (!s->px) hle_fatal("[dx7] no guest memory for a %dx%d surface", w, h);
    masks_for(bpp, &s->rmask, &s->gmask, &s->bmask);
    s->gen = 1;
    uint32_t o = hle_com_new(g_vt_sf7, 12);
    MEM32(o + 8) = (uint32_t)id;
    s->self = o;
    g_surf[id] = s;
    return o;
}
static void free_surface(dsurf_t *s) {
    if (g_primary == s) g_primary = NULL, hle_gdi_window_surface(NULL, 0, 0, 0, 0);
    if (s->mip) { dsurf_t *m = s->mip; s->mip = NULL; uint32_t mo = m->self; free_surface(m); hle_com_free(mo); }
    if (s->tex || s->fbo) gl_up();
    if (s->tex) glDeleteTextures(1, &s->tex);
    if (s->fbo) glDeleteFramebuffersEXT(1, &s->fbo), glDeleteTextures(1, &s->color), glDeleteRenderbuffersEXT(1, &s->depth);
    g_surf[MEM32(s->self + 8)] = NULL;
    hle_free(s->px);
    free(s);
}

static void put_pf(uint32_t pf, const dsurf_t *s) {
    memset(hle_ptr(pf), 0, 32);
    MEM32(pf) = 32;
    if (s->pf_flags & DDPF_ZBUFFER) {
        MEM32(pf + 4) = DDPF_ZBUFFER, MEM32(pf + 12) = (uint32_t)s->bpp;
        MEM32(pf + 20) = s->bpp == 16 ? 0xFFFFu : s->bpp == 24 ? 0xFFFFFFu : 0xFFFFFF00u;
        return;
    }
    MEM32(pf + 4) = s->bpp == 8 ? DDPF_RGB | DDPF_PALETTEINDEXED8 : DDPF_RGB | (s->amask ? DDPF_ALPHAPIXELS : 0);
    MEM32(pf + 12) = (uint32_t)s->bpp;
    MEM32(pf + 16) = s->rmask, MEM32(pf + 20) = s->gmask, MEM32(pf + 24) = s->bmask, MEM32(pf + 28) = s->amask;
}
static void put_desc(uint32_t d, dsurf_t *s) {          /* DDSURFACEDESC2 (124) */
    uint32_t size = MEM32(d) >= 124 ? 124 : MEM32(d) >= 108 ? MEM32(d) : 124;
    memset(hle_ptr(d + 4), 0, size - 4);
    MEM32(d) = size;
    MEM32(d + 4) = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT | DDSD_LPSURFACE;
    MEM32(d + 8) = (uint32_t)s->h, MEM32(d + 12) = (uint32_t)s->w, MEM32(d + 16) = (uint32_t)s->pitch;
    MEM32(d + 36) = hle_va(s->px);
    if (s->ck_on) MEM32(d + 4) |= DDSD_CKSRCBLT, MEM32(d + 64) = s->ck_lo, MEM32(d + 68) = s->ck_hi;
    put_pf(d + 72, s);
    MEM32(d + 104) = s->caps;
    if (size >= 124) MEM32(d + 108) = s->caps2;
    if (s->mip_count) MEM32(d + 4) |= DDSD_MIPMAPCOUNT, MEM32(d + 24) = (uint32_t)s->mip_count;
}

/* ================================================================ IDirectDraw7 */
static void dd_QueryInterface(void) {                   /* (this, iid, &out) */
    const uint8_t *iid = APTR(1);
    uint32_t d1 = *(const uint32_t *)iid;
    char g[40];
    hle_guid_string(iid, g);
    T("IDirectDraw7::QueryInterface %s\n", g);
    if (d1 == 0x15E65EC0u || d1 == 0) { MEM32(A32(2)) = g_dd7, MEM32(g_dd7 + 4)++; RET(DD_OK, 3); }
    if (d1 == 0xF5049E77u) { MEM32(A32(2)) = g_d3d7, MEM32(g_d3d7 + 4)++; RET(DD_OK, 3); }   /* IDirect3D7 */
    fprintf(stderr, "[dx7] IDirectDraw7::QueryInterface(%s): not served\n", g);
    MEM32(A32(2)) = 0;
    RET(E_NOINTERFACE, 3);
}
static void dd_Release(void) { uint32_t n = MEM32(A32(0) + 4) ? --MEM32(A32(0) + 4) : 0; RET(n, 1); }
static void dd_ok1(void) { RET(DD_OK, 1); }
static void dd_CreateClipper(void) { MEM32(A32(2)) = hle_com_new(g_vt_clip7, 12); RET(DD_OK, 4); }
static void dd_CreatePalette(void) {                    /* (this, flags, entries, &out, outer) */
    uint32_t o = hle_com_new(g_vt_pal7, 12), p = hle_va(hle_alloc(1024));
    if (A32(2)) memcpy(hle_ptr(p), APTR(2), 1024);
    MEM32(o + 8) = p;
    MEM32(A32(3)) = o;
    RET(DD_OK, 5);
}
static void dd_CreateSurface(void) {                    /* (this, &DDSURFACEDESC2, &out, outer) */
    uint32_t d = A32(1), fl = MEM32(d + 4), caps = fl & DDSD_CAPS ? MEM32(d + 104) : 0;
    uint32_t caps2 = fl & DDSD_CAPS ? MEM32(d + 108) : 0;
    int primary = (caps & DDSCAPS_PRIMARYSURFACE) != 0;
    int w = primary ? g_mode_w : (int)MEM32(d + 12), h = primary ? g_mode_h : (int)MEM32(d + 8);
    int bpp = g_mode_bpp;
    uint32_t pf = d + 72;
    if (!primary && (fl & DDSD_PIXELFORMAT)) bpp = (int)MEM32(pf + 12);
    if (caps & DDSCAPS_ZBUFFER) bpp = fl & DDSD_PIXELFORMAT ? (int)MEM32(pf + 12) : (fl & DDSD_ZBUFFERBITDEPTH) ? (int)MEM32(d + 24) : 16;
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192 || (bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32)) {
        fprintf(stderr, "[dx7] CreateSurface %dx%d %d bpp: no\n", w, h, bpp);
        RET(DDERR_INVALIDPARAMS, 4);
    }
    caps &= ~DDSCAPS_SYSTEMMEMORY;
    if (!(caps & DDSCAPS_VIDEOMEMORY)) caps |= DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM;
    if (primary) caps |= DDSCAPS_VISIBLE | DDSCAPS_FRONTBUFFER;
    uint32_t o = new_surface(w, h, bpp, caps);
    dsurf_t *s = SF(o);
    s->caps2 = caps2, s->primary = primary;
    if (caps & DDSCAPS_ZBUFFER) s->pf_flags = DDPF_ZBUFFER, s->rmask = s->gmask = s->bmask = 0;
    else if (!primary && (fl & DDSD_PIXELFORMAT)) {
        s->pf_flags = MEM32(pf + 4);
        if (!(s->pf_flags & DDPF_PALETTEINDEXED8))
            s->rmask = MEM32(pf + 16), s->gmask = MEM32(pf + 20), s->bmask = MEM32(pf + 24),
            s->amask = s->pf_flags & DDPF_ALPHAPIXELS ? MEM32(pf + 28) : 0;
    }
    if ((fl & DDSD_MIPMAPCOUNT) && (caps & DDSCAPS_MIPMAP) && MEM32(d + 24) > 1) {
        dsurf_t *prev = s;
        s->mip_count = (int)MEM32(d + 24);
        for (int k = 1, mw = w, mh = h; k < s->mip_count && (mw > 1 || mh > 1); k++) {
            mw = mw > 1 ? mw / 2 : 1, mh = mh > 1 ? mh / 2 : 1;
            dsurf_t *m = SF(new_surface(mw, mh, bpp, caps));
            m->pf_flags = s->pf_flags, m->rmask = s->rmask, m->gmask = s->gmask, m->bmask = s->bmask, m->amask = s->amask;
            m->mip_count = s->mip_count - k;
            prev->mip = m, prev = m;
        }
    }
    if (fl & DDSD_CKSRCBLT) s->ck_on = 1, s->ck_lo = MEM32(d + 64), s->ck_hi = MEM32(d + 68);
    if (primary) {
        g_primary = s;
        if ((fl & DDSD_BACKBUFFERCOUNT) && MEM32(d + 20)) {
            dsurf_t *b = SF(new_surface(w, h, bpp, DDSCAPS_BACKBUFFER | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM |
                                                   (caps & (DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE))));
            s->back = b;
        }
        dsurf_t *t = s->back ? s->back : s;                  /* the picture on screen */
        hle_gdi_window_surface(t->px, t->w, t->h, t->pitch, t->bpp);
        hle_gdi_window_hook = gdi_present;
    }
    if (trace() || primary || (caps & DDSCAPS_3DDEVICE))
        fprintf(stderr, "[dx7] CreateSurface %dx%d %d bpp caps 0x%X/0x%X%s -> 0x%08X\n", w, h, bpp, caps, caps2,
                primary ? (s->back ? " primary+back" : " primary") : "", o);
    MEM32(A32(2)) = o;
    RET(DD_OK, 4);
}
static void dd_EnumDisplayModes(void) {                 /* (this, flags, filter, ctx, cb(desc2, ctx)) */
    uint32_t cb = A32(4), filter = A32(2), ctx = A32(3), mark = hle_scratch_mark(), d = hle_scratch(124);
    int modes[HLE_DD_MAX_MODES][2], dw = 0, dh = 0;
    ee_dx7_display_pixels(&dw, &dh);                     /* Retina: up to the display's pixels */
    int n = hle_dd_modes(dw, dh, modes);
    /* the resolution main.c set for the game (EE_RES, the display's points) is offered too, even if
     * it is not in the table or larger than the display (headless tests at 2560x1440 on a laptop):
     * else the game aborts */
    extern int ee_menu_w, ee_menu_h;
    int rw = ee_menu_w, rh = ee_menu_h;
    if (rw >= 640 && rh >= 480) {
        int have = 0;
        for (int i = 0; i < n; i++) have |= modes[i][0] == rw && modes[i][1] == rh;
        if (!have && n < HLE_DD_MAX_MODES) modes[n][0] = rw, modes[n++][1] = rh;
    } else rw = rh = 0;
    for (int bpp = 16; bpp <= 32; bpp += 16) {
        for (int i = 0; i < n; i++) {
            int fits = (modes[i][0] <= dw && modes[i][1] <= dh) || (modes[i][0] <= rw && modes[i][1] <= rh);
            if (dw > 0 && dh > 0 && !fits) continue;   /* only what fits the display (points) or EE_RES */
            if (filter && (MEM32(filter + 4) & DDSD_WIDTH) && MEM32(filter + 12) != (uint32_t)modes[i][0]) continue;
            if (filter && (MEM32(filter + 4) & DDSD_HEIGHT) && MEM32(filter + 8) != (uint32_t)modes[i][1]) continue;
            if (filter && (MEM32(filter + 4) & DDSD_PIXELFORMAT) && MEM32(filter + 84) != (uint32_t)bpp) continue;
            memset(hle_ptr(d), 0, 124);
            MEM32(d) = 124;
            MEM32(d + 4) = DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT | DDSD_REFRESHRATE;
            MEM32(d + 8) = (uint32_t)modes[i][1], MEM32(d + 12) = (uint32_t)modes[i][0];
            MEM32(d + 16) = (uint32_t)(modes[i][0] * bpp / 8), MEM32(d + 24) = 60;
            dsurf_t t = { 0 };
            t.bpp = bpp;
            masks_for(bpp, &t.rmask, &t.gmask, &t.bmask);
            put_pf(d + 72, &t);
            uint32_t a[2] = { d, ctx };
            if (!hle_call_guest(cb, 2, a)) { hle_scratch_release(mark); RET(DD_OK, 5); }
        }
    }
    hle_scratch_release(mark);
    RET(DD_OK, 5);
}
static void dd_EnumSurfaces(void) { RET(DD_OK, 5); }
static void dd_GetCaps(void) {                          /* (this, &driver, &hel): DDCAPS_DX7 (380 bytes) */
    for (int k = 1; k <= 2; k++) {
        uint32_t c = A32(k);
        if (!c) continue;
        uint32_t size = MEM32(c) ? MEM32(c) : 380;
        memset(hle_ptr(c + 4), 0, size - 4);
        MEM32(c + 4) = 0x00000001u | 0x00000040u | 0x00000200u | 0x00400000u | 0x04000000u;   /* 3D, BLT, BLTSTRETCH, COLORKEY, BLTCOLORFILL */
        MEM32(c + 8) = 0x00020000u | 0x00000800u;       /* CAPS2: WIDESURFACES, NONLOCALVIDMEM */
        MEM32(c + 12) = 0x00000200u;                    /* DDCKEYCAPS_SRCBLT */
        MEM32(c + 60) = 256u << 20, MEM32(c + 64) = 192u << 20;
        if (size >= 108) MEM32(c + 104) = DDSCAPS_PRIMARYSURFACE | DDSCAPS_OFFSCREENPLAIN | DDSCAPS_FLIP | DDSCAPS_TEXTURE |
                                          DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY | DDSCAPS_ZBUFFER | DDSCAPS_MIPMAP;
    }
    RET(DD_OK, 3);
}
static void dd_GetDisplayMode(void) {
    uint32_t d = A32(1);
    dsurf_t t = { 0 };
    t.bpp = g_mode_bpp, t.w = g_mode_w, t.h = g_mode_h;
    masks_for(t.bpp, &t.rmask, &t.gmask, &t.bmask);
    memset(hle_ptr(d + 4), 0, 120);
    MEM32(d + 4) = DDSD_HEIGHT | DDSD_WIDTH | DDSD_PITCH | DDSD_PIXELFORMAT | DDSD_REFRESHRATE;
    MEM32(d + 8) = (uint32_t)g_mode_h, MEM32(d + 12) = (uint32_t)g_mode_w, MEM32(d + 16) = (uint32_t)(g_mode_w * g_mode_bpp / 8);
    MEM32(d + 24) = 60;
    put_pf(d + 72, &t);
    RET(DD_OK, 2);
}
static void dd_GetFourCCCodes(void) { if (A32(1)) MEM32(A32(1)) = 0; RET(DD_OK, 3); }
static void dd_GetGDISurface(void) { if (!g_primary) RET(DDERR_NOTFOUND, 2); MEM32(A32(1)) = g_primary->self; MEM32(g_primary->self + 4)++; RET(DD_OK, 2); }
static void dd_GetMonitorFrequency(void) { if (A32(1)) MEM32(A32(1)) = 60; RET(DD_OK, 2); }
static void dd_GetScanLine(void) { if (A32(1)) MEM32(A32(1)) = (hle_ticks_ms() * 29) % (uint32_t)g_mode_h; RET(DD_OK, 2); }
static void dd_GetVerticalBlankStatus(void) { if (A32(1)) MEM32(A32(1)) = 0; RET(DD_OK, 2); }
static void dd_Initialize(void) { RET(DD_OK, 2); }
static void dd_SetCooperativeLevel(void) { T("SetCooperativeLevel(0x%X)\n", A32(2)); RET(DD_OK, 3); }
static int g_menu_mode_seen;                            /* the game's (menus') resolution was set: x_CreateFontA */
int ee_menu_req = 1;                                    /* src/fix: the last video mode asked for was a menu's 1024x768 */
/* Low-Level Engine's UI control records (UIControlsTable, 0x158 bytes each, the vector at 0x103291F0: begin +4,
 * end +8), built once from the game's control table; EE_FIELDTRACE=1 lists them */
#ifdef EE_AOC
#define UI_CTLVEC   0x1032E3C0u                         /* AoC's Low-Level Engine (UIControlsTable vector: 0x102677A3) */
#define UI_CLOSEST  "sub_1027025F"                      /* UIFontTable::CreateClosestFont (via SetupFont 0x102698AB) */
#else
#define UI_CTLVEC   0x103291F0u
#define UI_CLOSEST  "sub_1026F179"
#endif
static void field_dump(void) {
    uint32_t b = MEM32(UI_CTLVEC + 4), e = MEM32(UI_CTLVEC + 8);
    fprintf(stderr, "[ctl] %u records\n", b && e > b ? (e - b) / 4 : 0);
    for (uint32_t p = b; b && p < e && p < b + 4 * 4000; p += 4) {
        uint32_t t = MEM32(p);
        if (!t) continue;
        fprintf(stderr, "[ctl] #%u id %d form %d type %d border %d font %d flag155 %d f154 %d tm %.3g %.3g %.3g %.3g\n", (p - b) / 4,
                (int)MEM32(t + 0x104), (int)MEM32(t + 0x108), (int)MEM32(t + 0x110), (int)MEM32(t + 0x118), (int)MEM32(t + 0x120),
                MEM8(t + 0x155), MEM8(t + 0x154), *(float *)hle_ptr(t + 0x14), *(float *)hle_ptr(t + 0x18), *(float *)hle_ptr(t + 0x1c), *(float *)hle_ptr(t + 0x20));
    }
}
/* EE_FIELD_SCALE (default on, =0 off; both games): text fields scale with the menu. Each record has a flag at +0x155
 * ("font follows the form", UIControlsTable::SetupFont 0x10269EEA): set, the font comes from
 * UIFontTable::CreateClosestFont (0x1026F179) in a size the game derives from the form's height (tmHeight * window
 * height / form height, or the control's rect height), and a combo box's closed height is that font's tmHeight + 2 *
 * border (CreateComboBox 0x10268B00); clear, the font is the 1024x768 one from the font table (the start table's
 * cached 640x480 fonts) and the closed combo box is a fixed 20 px. The options dialog has the flag set; the
 * game-setup, player-name, ... forms do not, so above 768 lines they stay at 1024x768 size. Set it on the records
 * of the text-carrying types (EE_FIELD_TYPES, default check box 2, combo box 3/4, edit box 5..8, text label 15/16)
 * once the menu's mode is set (the table is read at start). CreateClosestFont's sizes are the game's own, so
 * x_CreateFontA leaves them alone then. Only above 768 lines: 1024x768 stays as it was. */
static int field_scale_on(void) {
    static int on = -1;
    if (on < 0) {
        extern int ee_menu_h;
        const char *e = getenv("EE_FIELD_SCALE");
        on = (e && *e ? atoi(e) != 0 : 1) && ee_menu_h > 768;
    }
    return on;
}
static uint32_t *g_field_rec; static int g_field_n, g_field_set;
static void field_flip(int menu) {                      /* menu: set the flags; in game: back to the table's */
    if (!field_scale_on()) return;
    if (!g_field_rec && menu) {
        const char *e = getenv("EE_FIELD_TYPES");
        char list[128]; snprintf(list, sizeof list, ",%s,", e && *e ? e : "2,3,4,5,6,7,8,15,16");
        uint32_t b = MEM32(UI_CTLVEC + 4), en = MEM32(UI_CTLVEC + 8);
        if (!b || en <= b || en - b > 4 * 20000) return;
        g_field_rec = calloc((en - b) / 4, sizeof *g_field_rec);
        for (uint32_t p = b; p < en; p += 4) {
            uint32_t t = MEM32(p); char k[16];
            if (!t) continue;
            snprintf(k, sizeof k, ",%d,", (int)MEM32(t + 0x110));
            if (!MEM8(t + 0x155) && strstr(list, k)) g_field_rec[g_field_n++] = t;
        }
        fprintf(stderr, "[field] EE_FIELD_SCALE: %d of %u control records follow the form in menus (types %s)\n", g_field_n, (en - b) / 4, list);
    }
    if (!g_field_rec || g_field_set == menu) return;
    for (int i = 0; i < g_field_n; i++) MEM8(g_field_rec[i] + 0x155) = (uint8_t)(menu != 0);
    g_field_set = menu;
    fprintf(stderr, "[field] %s\n", menu ? "menu: flags set" : "game: flags back");
}
/* src/fix/ee.c: the game asks for a video mode, a menu's (1024x768) or the game's; the game's own may be the
 * same mode, without a SetDisplayMode, so the flags go back here before its forms are made */
void ee_field_menu(int menu) { field_flip(menu); }
static void dd_SetDisplayMode(void) {                   /* (this, w, h, bpp, refresh, flags) */
    g_mode_w = (int)A32(1), g_mode_h = (int)A32(2), g_mode_bpp = (int)A32(3);
    extern int ee_menu_w, ee_menu_h;
    if (g_mode_w == ee_menu_w && g_mode_h == ee_menu_h) g_menu_mode_seen = 1;
    if (getenv("EE_FIELDTRACE")) field_dump();
    field_flip(ee_menu_req && g_mode_w == ee_menu_w && g_mode_h == ee_menu_h);
    hle_set_screen_size(g_mode_w, g_mode_h);
    hle_screen_gl_size(g_mode_w, g_mode_h);
    fprintf(stderr, "[dx7] SetDisplayMode(%dx%dx%d)\n", g_mode_w, g_mode_h, g_mode_bpp);
    RET(DD_OK, 6);
}
static void dd_WaitForVerticalBlank(void) { RET(DD_OK, 3); }
static void dd_GetAvailableVidMem(void) {               /* (this, &DDSCAPS2, &total, &free) */
    if (A32(2)) MEM32(A32(2)) = 256u << 20;
    if (A32(3)) MEM32(A32(3)) = 192u << 20;
    RET(DD_OK, 4);
}
static void dd_GetSurfaceFromDC(void) { if (A32(2)) MEM32(A32(2)) = 0; RET(DDERR_NOTFOUND, 3); }
static void dd_GetDeviceIdentifier(void) {              /* (this, &DDDEVICEIDENTIFIER2, flags) */
    uint32_t d = A32(1);
    memset(hle_ptr(d), 0, 512 + 512 + 8 + 16 + 16 + 4);
    strcpy(hle_ptr(d), "ee-recomp");
    strcpy(hle_ptr(d + 512), "OpenGL (ee-recomp DirectX 7)");
    MEM32(d + 1024) = 0x0000000Eu, MEM32(d + 1028) = 0x00060007u;    /* 6.14.7.0 */
    MEM32(d + 1032) = 0x10DE, MEM32(d + 1036) = 0x0110;              /* a vendor/device the game knows (GeForce2) */
    RET(DD_OK, 3);
}
static void dd_StartModeTest(void) { RET(DDERR_UNSUPPORTED, 4); }
static void dd_EvaluateMode(void) { RET(DDERR_UNSUPPORTED, 3); }

/* ================================================================ IDirectDrawSurface7 */
static void sf_QueryInterface(void) {
    const uint8_t *iid = APTR(1);
    uint32_t d1 = *(const uint32_t *)iid;
    char g[40];
    hle_guid_string(iid, g);
    T("Surface7::QueryInterface %s\n", g);
    if (d1 == 0 || d1 == 0x06675A80u) { MEM32(A32(2)) = A32(0); MEM32(A32(0) + 4)++; RET(DD_OK, 3); }
    if (d1 == 0x69C11C3Eu) { MEM32(A32(2)) = hle_com_new(g_vt_gamma, 12); RET(DD_OK, 3); }   /* IDirectDrawGammaControl */
    fprintf(stderr, "[dx7] Surface7::QueryInterface(%s): not served\n", g);
    MEM32(A32(2)) = 0;
    RET(E_NOINTERFACE, 3);
}
static void sf_Release(void) {
    uint32_t self = A32(0), n = --MEM32(self + 4);
    if (!n) {
        dsurf_t *s = SF(self);
        if (s && s->primary && s->back) { dsurf_t *b = s->back; uint32_t bo = b->self; s->back = NULL; free_surface(b); hle_com_free(bo); }
        if (s) free_surface(s);
        hle_com_free(self);
    }
    RET(n, 1);
}
static void sf_AddAttachedSurface(void) {
    dsurf_t *s = SF(A32(0)), *b = SF(A32(1));
    if (b && (b->caps & DDSCAPS_ZBUFFER)) s->zbuf = b, MEM32(A32(1) + 4)++;
    else if (b) s->back = b, MEM32(A32(1) + 4)++;
    RET(DD_OK, 2);
}
static void get_rect(uint32_t r, const dsurf_t *s, int *l, int *t, int *rr, int *b) {
    if (r) *l = (int)MEM32(r), *t = (int)MEM32(r + 4), *rr = (int)MEM32(r + 8), *b = (int)MEM32(r + 12);
    else *l = 0, *t = 0, *rr = s->w, *b = s->h;
}
/* A piece of a rendered picture into a small plain surface (the cursor's save-under, every frame):
 * the copy stays on the GPU (the surface gets an FBO), instead of a readback that waits for the
 * GPU to finish the frame. A Lock or GetDC on it reads it back then. EE_GPU_COPY=0: off. */
static int gpu_copy_ok(const dsurf_t *d, const dsurf_t *s, int keyed) {
    static int on = -1;
    if (on < 0) on = !getenv("EE_GPU_COPY") || atoi(getenv("EE_GPU_COPY")) > 0;
    return on && !d->fbo && s->fbo && s->gpu_newer && !keyed && d != s && !d->primary && !d->mip && !d->ck_on && !d->locks &&
           !(d->caps & (DDSCAPS_TEXTURE | DDSCAPS_3DDEVICE | DDSCAPS_PRIMARYSURFACE | DDSCAPS_ZBUFFER)) &&
           (d->bpp == 16 || d->bpp == 32) && (long)d->w * d->h <= 256L * 256L;
}
static void do_blt(dsurf_t *d, int dl, int dt, int dr, int db, dsurf_t *s, int sl, int st, int sr, int sb, int keyed, uint32_t lo, uint32_t hi) {
    if (gpu_copy_ok(d, s, keyed)) {
        rt_make(d);
        d->gpu_copy = 1;
        T("gpu copy: 0x%08X %dx%d holds pieces of 0x%08X on the GPU\n", d->self, d->w, d->h, s->self);
    }
    if (d->fbo) {
        int saved_lo = s->ck_lo, saved_hi = s->ck_hi, saved_on = s->ck_on;
        if (keyed) s->ck_on = 1, s->ck_lo = lo, s->ck_hi = hi;
        if (keyed && (saved_lo != (int)lo || saved_hi != (int)hi || !saved_on)) s->gen++;
        gpu_blit(d, dl, dt, dr, db, s, sl, st, sr, sb, keyed, 0, 0);
        s->ck_on = saved_on, s->ck_lo = (uint32_t)saved_lo, s->ck_hi = (uint32_t)saved_hi;
    } else cpu_blit(d, dl, dt, dr, db, s, sl, st, sr, sb, keyed, lo, hi);
    if (d->primary && !d->back) g_present_why = "blt", present(d);          /* windowed: the primary is the screen */
}
static void sf_Blt(void) {                              /* (this, dstRect, src, srcRect, flags, fx) */
    dsurf_t *d = SF(A32(0)), *s = SF(A32(2));
    uint32_t fl = A32(4), fx = A32(5);
    int dl, dt, dr, db;
    get_rect(A32(1), d, &dl, &dt, &dr, &db);
    T("Blt 0x%08X (%d,%d,%d,%d) <- 0x%08X flags 0x%X\n", A32(0), dl, dt, dr, db, A32(2), fl);
    if (fl & DDBLT_COLORFILL) {
        uint32_t c = fx ? MEM32(fx + 80) : 0;
        if (d->fbo) gpu_blit(d, dl, dt, dr, db, NULL, 0, 0, 0, 0, 0, 1, c); else cpu_fill(d, dl, dt, dr, db, c);
        RET(DD_OK, 6);
    }
    if (!s) RET(DD_OK, 6);
    int sl, st, sr, sb;
    get_rect(A32(3), s, &sl, &st, &sr, &sb);
    int keyed = 0;
    uint32_t lo = 0, hi = 0;
    if ((fl & DDBLT_KEYSRCOVERRIDE) && fx) keyed = 1, lo = MEM32(fx + 92), hi = MEM32(fx + 96);
    else if ((fl & DDBLT_KEYSRC) && s->ck_on) keyed = 1, lo = s->ck_lo, hi = s->ck_hi;
    if (hi < lo) hi = lo;
    do_blt(d, dl, dt, dr, db, s, sl, st, sr, sb, keyed, lo, hi);
    RET(DD_OK, 6);
}
static void sf_BltFast(void) {                          /* (this, x, y, src, srcRect, trans) */
    dsurf_t *d = SF(A32(0)), *s = SF(A32(3));
    if (!s) RET(DDERR_INVALIDPARAMS, 6);
    int sl, st, sr, sb, x = (int)A32(1), y = (int)A32(2);
    get_rect(A32(4), s, &sl, &st, &sr, &sb);
    int keyed = (A32(5) & DDBLTFAST_SRCCOLORKEY) && s->ck_on;
    T("BltFast 0x%08X (%d,%d) <- 0x%08X (%d,%d,%d,%d) trans 0x%X\n", A32(0), x, y, A32(3), sl, st, sr, sb, A32(5));
    do_blt(d, x, y, x + sr - sl, y + sb - st, s, sl, st, sr, sb, keyed, s->ck_lo, s->ck_hi < s->ck_lo ? s->ck_lo : s->ck_hi);
    RET(DD_OK, 6);
}
static void sf_DeleteAttachedSurface(void) {
    dsurf_t *s = SF(A32(0)), *b = SF(A32(2));
    if (b && b == s->zbuf) s->zbuf = NULL; else if (!b || b == s->back) s->back = NULL;
    RET(DD_OK, 3);
}
static void sf_EnumAttachedSurfaces(void) {             /* (this, ctx, cb(surface7, desc2, ctx)) */
    dsurf_t *s = SF(A32(0)), *list[3] = { s->back, s->zbuf, s->mip };
    for (int i = 0; i < 3; i++) {
        if (!list[i]) continue;
        uint32_t mark = hle_scratch_mark(), d = hle_scratch(124);
        MEM32(d) = 124;
        put_desc(d, list[i]);
        MEM32(list[i]->self + 4)++;
        uint32_t a[3] = { list[i]->self, d, A32(1) };
        uint32_t go = hle_call_guest(A32(2), 3, a);
        hle_scratch_release(mark);
        if (!go) break;
    }
    RET(DD_OK, 3);
}
/* Flip exchanges the buffers, as on Windows: the back buffer then holds the
 * frame before last. Empire Earth counts on it, restoring the cursor's
 * save-under from two frames back (else its old cursors and stale pieces stay). */
static void flip_swap(dsurf_t *a, dsurf_t *b) {
#define SWAP(f) do { __typeof__(a->f) t_ = a->f; a->f = b->f; b->f = t_; } while (0)
    SWAP(px); SWAP(gen); SWAP(tex); SWAP(tex_gen); SWAP(tex_keyed); SWAP(tex_w); SWAP(tex_h); SWAP(tex_levels);
    SWAP(fbo); SWAP(color); SWAP(depth); SWAP(gpu_newer); SWAP(cpu_newer);
    { int n = a->npart; int q[NPART][4]; memcpy(q, a->part, sizeof q); a->npart = b->npart; memcpy(a->part, b->part, sizeof q); b->npart = n; memcpy(b->part, q, sizeof q); }
#undef SWAP
}
static void sf_Flip(void) {                             /* (this, target, flags) */
    dsurf_t *s = SF(A32(0));
    T("Flip 0x%08X\n", A32(0));
    g_last_flip = hle_ticks_ms();
    if (s->back && s->back->w == s->w && s->back->h == s->h && s->back->pitch == s->pitch && !getenv("EE_FLIP_COPY")) {
        flip_swap(s, s->back);
        hle_gdi_window_surface(s->back->px, s->back->w, s->back->h, s->back->pitch, s->back->bpp);   /* GDI follows the back buffer */
        present(s);
    } else present(s->back ? s->back : s);
    RET(DD_OK, 3);
}
static void sf_GetAttachedSurface(void) {               /* (this, &DDSCAPS2, &out) */
    dsurf_t *s = SF(A32(0)), *a;
    uint32_t want = A32(1) ? MEM32(A32(1)) : 0;
    a = want & DDSCAPS_ZBUFFER ? s->zbuf : want & DDSCAPS_MIPMAP ? s->mip : s->back;
    if (!a) { MEM32(A32(2)) = 0; RET(DDERR_NOTFOUND, 3); }
    MEM32(A32(2)) = a->self;
    MEM32(a->self + 4)++;
    RET(DD_OK, 3);
}
static void sf_ok2(void) { RET(DD_OK, 2); }
static void sf_ok1(void) { RET(DD_OK, 1); }
static void sf_GetCaps(void) {                          /* (this, &DDSCAPS2) */
    dsurf_t *s = SF(A32(0));
    uint32_t c = A32(1);
    if (c) MEM32(c) = s->caps, MEM32(c + 4) = s->caps2, MEM32(c + 8) = 0, MEM32(c + 12) = 0;
    RET(DD_OK, 2);
}
static void sf_GetClipper(void) {
    dsurf_t *s = SF(A32(0));
    if (!s->clipper) RET(DDERR_NOCLIPPERATTACHED, 2);
    MEM32(A32(1)) = s->clipper, MEM32(s->clipper + 4)++;
    RET(DD_OK, 2);
}
static void sf_GetColorKey(void) {
    dsurf_t *s = SF(A32(0));
    if (!(A32(1) & DDCKEY_SRCBLT) || !s->ck_on) RET(DDERR_NOCOLORKEY, 3);
    MEM32(A32(2)) = s->ck_lo, MEM32(A32(2) + 4) = s->ck_hi;
    RET(DD_OK, 3);
}
static void sf_GetDC(void) {
    dsurf_t *s = SF(A32(0));
    if (gdi_part()) s->gen++;                            /* gdi_touch: what GDI touches */
    else cpu_write(s);
    if (A32(1)) MEM32(A32(1)) = hle_gdi_surface_dc(s->px, s->w, s->h, s->pitch, s->bpp);
    T("GetDC 0x%08X %dx%d caps 0x%X px %p -> dc %X\n", A32(0), s->w, s->h, s->caps, (void *)s->px, A32(1) ? MEM32(A32(1)) : 0);
    RET(DD_OK, 2);
}
static void sf_GetPalette(void) {
    dsurf_t *s = SF(A32(0));
    if (!s->palette) RET(DDERR_NOPALETTEATTACHED, 2);
    MEM32(A32(1)) = s->palette, MEM32(s->palette + 4)++;
    RET(DD_OK, 2);
}
static void sf_GetPixelFormat(void) { put_pf(A32(1), SF(A32(0))); RET(DD_OK, 2); }
static void sf_GetSurfaceDesc(void) { put_desc(A32(1), SF(A32(0))); RET(DD_OK, 2); }
static void sf_Lock(void) {                             /* (this, rect, &desc2, flags, event) */
    dsurf_t *s = SF(A32(0));
    uint32_t d = A32(2);
    if (!d) RET(DDERR_INVALIDPARAMS, 5);
    T("Lock 0x%08X %dx%d %d bpp caps 0x%X fbo %d%s\n", A32(0), s->w, s->h, s->bpp, s->caps, s->fbo != 0, s->primary ? " primary" : s == (g_primary ? g_primary->back : NULL) ? " back" : "");
    cpu_write(s);
    put_desc(d, s);
    if (A32(1)) {
        int l = (int)MEM32(A32(1)), t = (int)MEM32(A32(1) + 4);
        MEM32(d + 36) = hle_va(s->px + (size_t)t * (size_t)s->pitch + (size_t)l * (size_t)(s->bpp / 8));
    }
    s->locks++;
    RET(DD_OK, 5);
}
static void sf_ReleaseDC(void) {
    dsurf_t *s = SF(A32(0));
    T("ReleaseDC 0x%08X dc %X\n", A32(0), A32(1));
    if (getenv("EE_GDIDUMP")) { int keep = s->cpu_newer; s->cpu_newer = 1; write_ppm(getenv("EE_GDIDUMP"), s); s->cpu_newer = keep; }
    hle_gdi_release_dc(A32(1));
    s->gen++;
    if (s->fbo && !gdi_part()) s->cpu_newer = 1;
    if (s->primary && !s->back) g_present_why = "releasedc", present(s);
    RET(DD_OK, 2);
}
static void sf_SetClipper(void) {
    dsurf_t *s = SF(A32(0));
    if (A32(1)) MEM32(A32(1) + 4)++;
    s->clipper = A32(1);
    RET(DD_OK, 2);
}
static void sf_SetColorKey(void) {
    dsurf_t *s = SF(A32(0));
    T("SetColorKey 0x%08X flags 0x%X %08X..%08X\n", A32(0), A32(1), A32(2) ? MEM32(A32(2)) : 0, A32(2) ? MEM32(A32(2) + 4) : 0);
    if (A32(1) & DDCKEY_SRCBLT) {
        if (A32(2)) s->ck_on = 1, s->ck_lo = MEM32(A32(2)), s->ck_hi = MEM32(A32(2) + 4);
        else s->ck_on = 0;
        s->gen++;
    }
    RET(DD_OK, 3);
}
static void sf_SetPalette(void) {
    dsurf_t *s = SF(A32(0));
    if (A32(1)) MEM32(A32(1) + 4)++;
    s->palette = A32(1);
    s->gen++;
    RET(DD_OK, 2);
}
static void sf_Unlock(void) {
    dsurf_t *s = SF(A32(0));
    if (s->locks) s->locks--;
    s->gen++;
    if (s->fbo) s->cpu_newer = 1;
    if (s->primary && !s->back) g_present_why = "unlock", present(s);
    RET(DD_OK, 2);
}
static void sf_GetDDInterface(void) { MEM32(A32(1)) = g_dd7; MEM32(g_dd7 + 4)++; RET(DD_OK, 2); }
static void sf_SetSurfaceDesc(void) {                   /* (this, &desc2, flags) */
    dsurf_t *s = SF(A32(0));
    uint32_t d = A32(1), fl = MEM32(d + 4);
    if ((fl & DDSD_LPSURFACE) && MEM32(d + 36)) s->px = hle_ptr(MEM32(d + 36));
    if (fl & DDSD_PITCH) s->pitch = (int)MEM32(d + 16);
    if (fl & DDSD_WIDTH) s->w = (int)MEM32(d + 12);
    if (fl & DDSD_HEIGHT) s->h = (int)MEM32(d + 8);
    s->gen++;
    RET(DD_OK, 3);
}
static void sf_SetPrivateData(void) { RET(DD_OK, 5); }
static void sf_GetPrivateData(void) { RET(DDERR_NOTFOUND, 4); }
static void sf_GetUniquenessValue(void) { if (A32(1)) MEM32(A32(1)) = SF(A32(0))->gen; RET(DD_OK, 2); }
static void sf_ChangeUniquenessValue(void) { SF(A32(0))->gen++; RET(DD_OK, 1); }
static void sf_GetPriority(void) { if (A32(1)) MEM32(A32(1)) = 0; RET(DD_OK, 2); }
static void sf_GetLOD(void) { if (A32(1)) MEM32(A32(1)) = 0; RET(DD_OK, 2); }
static void sf_unsupported2(void) { RET(DDERR_UNSUPPORTED, 2); }
static void sf_unsupported3(void) { RET(DDERR_UNSUPPORTED, 3); }
static void sf_unsupported4(void) { RET(DDERR_UNSUPPORTED, 4); }
static void sf_unsupported6(void) { RET(DDERR_UNSUPPORTED, 6); }

/* palette, clipper, gamma */
static void pl_Release(void) { uint32_t self = A32(0), n = --MEM32(self + 4); if (!n) { hle_free(hle_ptr(MEM32(self + 8))); hle_com_free(self); } RET(n, 1); }
static void pl_GetCaps(void) { if (A32(1)) MEM32(A32(1)) = 0x4u; RET(DD_OK, 2); }
static void pl_GetEntries(void) {
    uint32_t start = A32(2), n = A32(3);
    if (start + n > 256) RET(DDERR_INVALIDPARAMS, 5);
    memcpy(APTR(4), (uint8_t *)hle_ptr(MEM32(A32(0) + 8)) + 4 * start, n * 4);
    RET(DD_OK, 5);
}
static void pl_SetEntries(void) {
    uint32_t start = A32(2), n = A32(3);
    if (start + n > 256) RET(DDERR_INVALIDPARAMS, 5);
    memcpy((uint8_t *)hle_ptr(MEM32(A32(0) + 8)) + 4 * start, APTR(4), n * 4);
    RET(DD_OK, 5);
}
static void pl_Initialize(void) { RET(DD_OK, 4); }
static void cl_Release(void) { uint32_t self = A32(0), n = --MEM32(self + 4); if (!n) hle_com_free(self); RET(n, 1); }
static void cl_GetClipList(void) { if (A32(3)) MEM32(A32(3)) = 0; RET(DDERR_UNSUPPORTED, 4); }
static void cl_GetHWnd(void) { MEM32(A32(1)) = MEM32(A32(0) + 8); RET(DD_OK, 2); }
static void cl_IsClipListChanged(void) { if (A32(1)) MEM32(A32(1)) = 0; RET(DD_OK, 2); }
static void cl_SetClipList(void) { RET(DD_OK, 3); }
static void cl_SetHWnd(void) { MEM32(A32(0) + 8) = A32(2); RET(DD_OK, 3); }
static void cl_Initialize(void) { RET(DD_OK, 3); }
static void gm_GetGammaRamp(void) {                     /* (this, flags, DDGAMMARAMP: 3 x 256 WORD) */
    uint16_t *r = APTR(2);
    for (int c = 0; c < 3; c++) for (int i = 0; i < 256; i++) r[c * 256 + i] = (uint16_t)(i * 257);
    RET(DD_OK, 3);
}
static void gm_SetGammaRamp(void) { RET(DD_OK, 3); }

/* ================================================================ Direct3D 7 */
#define D3DFVF_POSITION_MASK 0x00E
#define D3DFVF_XYZ           0x002
#define D3DFVF_XYZRHW        0x004
#define D3DFVF_NORMAL        0x010
#define D3DFVF_PSIZE         0x020
#define D3DFVF_DIFFUSE       0x040
#define D3DFVF_SPECULAR      0x080

/* the device's state, as Direct3D keeps it */
#define NRS 256
#define NTSS 32
#define NSTAGE 8
#define NLIGHT 8
static struct {
    dsurf_t *rt;
    uint32_t rs[NRS];
    uint32_t tss[NSTAGE][NTSS];
    dsurf_t *tex[NSTAGE];
    float world[16], view[16], proj[16];
    uint32_t vp[6];                             /* X, Y, W, H, minZ, maxZ (floats as bits) */
    float mat[17];                              /* D3DMATERIAL7 */
    uint32_t light[NLIGHT][26]; int light_on[NLIGHT], light_set[NLIGHT];
    int in_scene;
} D;

static const float k_ident[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

static void dev_defaults(void) {
    memset(D.rs, 0, sizeof D.rs);
    D.rs[4] = 1;                                /* TEXTUREPERSPECTIVE */
    D.rs[7] = 1;                                /* ZENABLE (with a z-buffer attached) */
    D.rs[8] = 3;                                /* FILLMODE solid */
    D.rs[9] = 2;                                /* SHADEMODE gouraud */
    D.rs[14] = 1;                               /* ZWRITEENABLE */
    D.rs[16] = 1;                               /* LASTPIXEL */
    D.rs[19] = 2, D.rs[20] = 1;                 /* SRCBLEND one, DESTBLEND zero */
    D.rs[22] = 3;                               /* CULLMODE ccw */
    D.rs[23] = 4;                               /* ZFUNC lessequal */
    D.rs[25] = 8;                               /* ALPHAFUNC always */
    D.rs[37] = 0x3F800000u;                     /* FOGEND 1.0 */
    D.rs[38] = 0x3F800000u;                     /* FOGDENSITY 1.0 */
    D.rs[56] = 8;                               /* STENCILFUNC always */
    D.rs[53] = D.rs[54] = D.rs[55] = 1;         /* stencil ops keep */
    D.rs[58] = D.rs[59] = 0xFFFFFFFFu;
    D.rs[60] = 0xFFFFFFFFu;                     /* TEXTUREFACTOR */
    D.rs[136] = 1;                              /* CLIPPING */
    D.rs[137] = 1;                              /* LIGHTING */
    D.rs[141] = 1;                              /* COLORVERTEX */
    D.rs[142] = 1;                              /* LOCALVIEWER */
    D.rs[145] = 1, D.rs[146] = 2;               /* DIFFUSE/SPECULARMATERIALSOURCE: color1/color2 */
    for (int s = 0; s < NSTAGE; s++) {
        memset(D.tss[s], 0, sizeof D.tss[s]);
        D.tss[s][1] = s == 0 ? 4 : 1;           /* COLOROP modulate / disable */
        D.tss[s][2] = 2, D.tss[s][3] = 1;       /* COLORARG1 texture, ARG2 current */
        D.tss[s][4] = s == 0 ? 2 : 1;           /* ALPHAOP selectarg1 / disable */
        D.tss[s][5] = 2, D.tss[s][6] = 1;
        D.tss[s][11] = (uint32_t)s;             /* TEXCOORDINDEX */
        D.tss[s][12] = D.tss[s][13] = D.tss[s][14] = 1;   /* ADDRESS wrap */
        D.tss[s][16] = D.tss[s][17] = 1;        /* MAG/MINFILTER point */
        D.tss[s][18] = 1;                       /* MIPFILTER none */
    }
    memcpy(D.world, k_ident, 64), memcpy(D.view, k_ident, 64), memcpy(D.proj, k_ident, 64);
}

/* ---- GL state from the D3D state ---- */
static void draw_state_reset(void) {                    /* what a blit expects; draws set everything themselves */
    glDisable(GL_DEPTH_TEST), glDisable(GL_BLEND), glDisable(GL_ALPHA_TEST), glDisable(GL_CULL_FACE);
    glDisable(GL_LIGHTING), glDisable(GL_FOG), glDisable(GL_STENCIL_TEST), glDisable(GL_SCISSOR_TEST);
    glDisable(GL_COLOR_SUM);
    glDepthMask(GL_TRUE);
    for (int i = 1; i >= 0; i--) {
        glActiveTexture(GL_TEXTURE0 + (GLenum)i), glDisable(GL_TEXTURE_2D);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    }
    glClientActiveTexture(GL_TEXTURE0);
}
static GLenum gl_cmp(uint32_t f) { return f >= 1 && f <= 8 ? GL_NEVER + (f - 1) : GL_ALWAYS; }
static GLenum gl_blend(uint32_t b) {
    switch (b) {
    case 1: return GL_ZERO; case 2: return GL_ONE; case 3: return GL_SRC_COLOR; case 4: return GL_ONE_MINUS_SRC_COLOR;
    case 5: case 12: return GL_SRC_ALPHA; case 6: case 13: return GL_ONE_MINUS_SRC_ALPHA;
    case 7: return GL_DST_ALPHA; case 8: return GL_ONE_MINUS_DST_ALPHA;
    case 9: return GL_DST_COLOR; case 10: return GL_ONE_MINUS_DST_COLOR; case 11: return GL_SRC_ALPHA_SATURATE;
    default: return GL_ONE;
    }
}
static GLenum gl_stencil_op(uint32_t o) {
    switch (o) {
    case 2: return GL_ZERO; case 3: return GL_REPLACE; case 4: return GL_INCR; case 5: return GL_DECR;
    case 6: return GL_INVERT; case 7: return GL_INCR_WRAP; case 8: return GL_DECR_WRAP; default: return GL_KEEP;
    }
}
/* one combiner argument: GL source + operand for a D3DTA value */
static void ta(uint32_t a, int alpha, int stage, GLenum *src, GLenum *op) {
    switch (a & 0xF) {
    case 0: *src = GL_PRIMARY_COLOR; break;                       /* DIFFUSE */
    case 1: *src = stage == 0 ? GL_PRIMARY_COLOR : GL_PREVIOUS; break;   /* CURRENT */
    case 2: *src = GL_TEXTURE; break;
    case 3: *src = GL_CONSTANT; break;                            /* TFACTOR */
    default: *src = GL_PRIMARY_COLOR; break;                      /* SPECULAR: not a GL source, near enough */
    }
    int comp = (a & 0x10) != 0, rep = alpha || (a & 0x20);
    *op = rep ? (comp ? GL_ONE_MINUS_SRC_ALPHA : GL_SRC_ALPHA) : (comp ? GL_ONE_MINUS_SRC_COLOR : GL_SRC_COLOR);
}
/* one stage's colour or alpha combiner */
static void combiner(int stage, int alpha, uint32_t op, uint32_t a1, uint32_t a2) {
    GLenum s0, o0, s1, o1, mode = GL_MODULATE, scale = 1;
    GLenum P = alpha ? GL_SOURCE0_ALPHA : GL_SOURCE0_RGB, O = alpha ? GL_OPERAND0_ALPHA : GL_OPERAND0_RGB;
    ta(a1, alpha, stage, &s0, &o0);
    ta(a2, alpha, stage, &s1, &o1);
    GLenum s2 = GL_TEXTURE, o2 = GL_SRC_ALPHA;
    switch (op) {
    case 2: mode = GL_REPLACE; break;                                       /* SELECTARG1 */
    case 3: mode = GL_REPLACE, s0 = s1, o0 = o1; break;                     /* SELECTARG2 */
    case 4: mode = GL_MODULATE; break;
    case 5: mode = GL_MODULATE, scale = 2; break;
    case 6: mode = GL_MODULATE, scale = 4; break;
    case 7: mode = GL_ADD; break;
    case 8: mode = GL_ADD_SIGNED; break;
    case 9: mode = GL_ADD_SIGNED, scale = 2; break;
    case 10: mode = GL_SUBTRACT; break;
    case 12: mode = GL_INTERPOLATE, s2 = GL_PRIMARY_COLOR; break;          /* BLENDDIFFUSEALPHA */
    case 13: case 15: mode = GL_INTERPOLATE, s2 = GL_TEXTURE; break;       /* BLENDTEXTUREALPHA(PM) */
    case 14: mode = GL_INTERPOLATE, s2 = GL_CONSTANT; break;               /* BLENDFACTORALPHA */
    case 16: mode = GL_INTERPOLATE, s2 = stage ? GL_PREVIOUS : GL_PRIMARY_COLOR; break;   /* BLENDCURRENTALPHA */
    default: mode = GL_MODULATE; break;
    }
    if (alpha) {
        glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, (GLint)mode);
        glTexEnvf(GL_TEXTURE_ENV, GL_ALPHA_SCALE, (GLfloat)scale);
    } else {
        glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, (GLint)mode);
        glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE, (GLfloat)scale);
    }
    glTexEnvi(GL_TEXTURE_ENV, P, (GLint)s0), glTexEnvi(GL_TEXTURE_ENV, O, (GLint)o0);
    glTexEnvi(GL_TEXTURE_ENV, P + 1, (GLint)s1), glTexEnvi(GL_TEXTURE_ENV, O + 1, (GLint)o1);
    glTexEnvi(GL_TEXTURE_ENV, P + 2, (GLint)s2), glTexEnvi(GL_TEXTURE_ENV, O + 2, (GLint)o2);
}
static GLint gl_wrap(uint32_t a) { return a == 3 ? GL_CLAMP_TO_EDGE : a == 2 ? GL_MIRRORED_REPEAT : a == 4 ? GL_CLAMP_TO_BORDER : GL_REPEAT; }

/* everything a draw needs, from D */
static int g_stages;                                    /* texture stages in use (for the client arrays) */
static void apply_state(int rhw, int has_normal) {
    dsurf_t *rt = D.rt;
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, rt->fbo);
    int vx = (int)D.vp[0], vy = (int)D.vp[1], vw = (int)D.vp[2], vh = (int)D.vp[3];
    if (vw <= 0 || vh <= 0) vx = vy = 0, vw = rt->w, vh = rt->h;
    glEnable(GL_SCISSOR_TEST);
    glScissor(vx, vy, vw, vh);
    if (rhw) { glViewport(0, 0, rt->w, rt->h); glDepthRange(0, 1); }
    else { glViewport(vx, vy, vw, vh); glDepthRange(F(D.vp[4]), F(D.vp[5]) > 0 ? F(D.vp[5]) : 1); }
    /* depth */
    if (D.rs[7] && (rt->zbuf || 1)) { glEnable(GL_DEPTH_TEST); glDepthFunc(gl_cmp(D.rs[23])); } else glDisable(GL_DEPTH_TEST);
    glDepthMask(D.rs[14] ? GL_TRUE : GL_FALSE);
    if (D.rs[47]) { glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(0, -(float)D.rs[47]); } else glDisable(GL_POLYGON_OFFSET_FILL);
    /* blending, alpha test (colour keying is alpha 0 in the uploaded texture) */
    if (D.rs[27]) {
        glEnable(GL_BLEND);
        uint32_t sb = D.rs[19], db = D.rs[20];
        if (sb == 12) db = 6; else if (sb == 13) sb = 6, db = 5;
        glBlendFunc(gl_blend(sb), gl_blend(db));
    } else glDisable(GL_BLEND);
    if (D.rs[15]) { glEnable(GL_ALPHA_TEST); glAlphaFunc(gl_cmp(D.rs[25]), (D.rs[24] & 0xFF) / 255.f); }
    else if (D.rs[41]) { glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER, 0); }
    else glDisable(GL_ALPHA_TEST);
    /* culling */
    glFrontFace(GL_CCW);
    if (D.rs[22] == 3) { glEnable(GL_CULL_FACE); glCullFace(GL_BACK); }
    else if (D.rs[22] == 2) { glEnable(GL_CULL_FACE); glCullFace(GL_FRONT); }
    else glDisable(GL_CULL_FACE);
    glShadeModel(D.rs[9] == 1 ? GL_FLAT : GL_SMOOTH);
    glPolygonMode(GL_FRONT_AND_BACK, D.rs[8] == 1 ? GL_POINT : D.rs[8] == 2 ? GL_LINE : GL_FILL);
    /* stencil */
    if (D.rs[52]) {
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(gl_cmp(D.rs[56]), (GLint)D.rs[57], D.rs[58]);
        glStencilOp(gl_stencil_op(D.rs[53]), gl_stencil_op(D.rs[54]), gl_stencil_op(D.rs[55]));
        glStencilMask(D.rs[59]);
    } else glDisable(GL_STENCIL_TEST);
    /* fog: table fog by depth for transformed vertices, the specular alpha for pretransformed ones */
    if (D.rs[28]) {
        glEnable(GL_FOG);
        uint32_t c = D.rs[34];
        GLfloat fc[4] = { ((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f, 1 };
        glFogfv(GL_FOG_COLOR, fc);
        uint32_t mode = D.rs[35] ? D.rs[35] : D.rs[140];
        if (rhw || !mode) {
            glFogi(GL_FOG_COORDINATE_SOURCE, GL_FOG_COORDINATE);
            glFogi(GL_FOG_MODE, GL_LINEAR), glFogf(GL_FOG_START, 0), glFogf(GL_FOG_END, 1);
        } else {
            glFogi(GL_FOG_COORDINATE_SOURCE, GL_FRAGMENT_DEPTH);
            glFogi(GL_FOG_MODE, mode == 1 ? GL_EXP : mode == 2 ? GL_EXP2 : GL_LINEAR);
            glFogf(GL_FOG_START, F(D.rs[36])), glFogf(GL_FOG_END, F(D.rs[37])), glFogf(GL_FOG_DENSITY, F(D.rs[38]));
        }
    } else glDisable(GL_FOG);
    if (D.rs[29]) glEnable(GL_COLOR_SUM); else glDisable(GL_COLOR_SUM);
    /* lighting */
    if (!rhw && D.rs[137] && has_normal) {
        glEnable(GL_LIGHTING);
        uint32_t a = D.rs[139];
        GLfloat amb[4] = { ((a >> 16) & 255) / 255.f, ((a >> 8) & 255) / 255.f, (a & 255) / 255.f, ((a >> 24) & 255) / 255.f };
        glLightModelfv(GL_LIGHT_MODEL_AMBIENT, amb);
        glLightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, D.rs[29] ? GL_SEPARATE_SPECULAR_COLOR : GL_SINGLE_COLOR);
        glLightModeli(GL_LIGHT_MODEL_LOCAL_VIEWER, D.rs[142] ? 1 : 0);
        glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, D.mat + 0);
        glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, D.mat + 4);
        glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, D.mat + 8);
        glMaterialfv(GL_FRONT_AND_BACK, GL_EMISSION, D.mat + 12);
        glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, D.mat[16] > 128 ? 128 : D.mat[16] < 0 ? 0 : D.mat[16]);
        if (D.rs[143]) glEnable(GL_NORMALIZE); else glDisable(GL_NORMALIZE);
        glMatrixMode(GL_MODELVIEW);
        glLoadMatrixf(D.view);                          /* lights are in world space */
        for (int i = 0; i < NLIGHT; i++) {
            GLenum L = GL_LIGHT0 + (GLenum)i;
            if (!D.light_on[i] || !D.light_set[i]) { glDisable(L); continue; }
            glEnable(L);
            const uint32_t *l = D.light[i];
            uint32_t type = l[0];
            GLfloat c[4];
            for (int k = 0; k < 4; k++) c[k] = F(l[1 + k]);
            glLightfv(L, GL_DIFFUSE, c);
            for (int k = 0; k < 4; k++) c[k] = F(l[5 + k]);
            glLightfv(L, GL_SPECULAR, c);
            for (int k = 0; k < 4; k++) c[k] = F(l[9 + k]);
            glLightfv(L, GL_AMBIENT, c);
            if (type == 3) {                            /* directional: GL wants the direction towards the light */
                GLfloat p[4] = { -F(l[16]), -F(l[17]), -F(l[18]), 0 };
                glLightfv(L, GL_POSITION, p);
                glLightf(L, GL_SPOT_CUTOFF, 180);
                glLightf(L, GL_CONSTANT_ATTENUATION, 1), glLightf(L, GL_LINEAR_ATTENUATION, 0), glLightf(L, GL_QUADRATIC_ATTENUATION, 0);
            } else {
                GLfloat p[4] = { F(l[13]), F(l[14]), F(l[15]), 1 };
                glLightfv(L, GL_POSITION, p);
                glLightf(L, GL_CONSTANT_ATTENUATION, F(l[21])), glLightf(L, GL_LINEAR_ATTENUATION, F(l[22]));
                glLightf(L, GL_QUADRATIC_ATTENUATION, F(l[23]));
                if (type == 2) {
                    GLfloat dir[3] = { F(l[16]), F(l[17]), F(l[18]) };
                    glLightfv(L, GL_SPOT_DIRECTION, dir);
                    glLightf(L, GL_SPOT_CUTOFF, F(l[25]) * 0.5f * 57.29578f);
                    glLightf(L, GL_SPOT_EXPONENT, F(l[20]));
                } else glLightf(L, GL_SPOT_CUTOFF, 180);
            }
        }
        if (D.rs[141]) {                                /* COLORVERTEX: the vertex colour as the material's diffuse */
            glEnable(GL_COLOR_MATERIAL);
            glColorMaterial(GL_FRONT_AND_BACK, D.rs[147] == 1 ? GL_AMBIENT_AND_DIFFUSE : GL_DIFFUSE);
        } else glDisable(GL_COLOR_MATERIAL);
    } else {
        glDisable(GL_LIGHTING);
        glDisable(GL_COLOR_MATERIAL);
    }
    /* transforms */
    glMatrixMode(GL_PROJECTION);
    if (rhw) {
        glLoadIdentity();
    } else {
        /* y flipped, z 0..1 -> -1..1, and Direct3D's pixel centres: D3D puts a pixel's centre on the integer
         * screen coordinate, GL half a pixel further, so the picture moves by (almost) half a pixel right and
         * down, as the pretransformed vertices do (convert). The menus draw their background pieces at x-0.5
         * (texel-exact): without this they cover a pixel too far up and left and leave a 1-pixel row and column
         * of what was there before (the lines after a tab change in the options). A bit less than 0.5 so an
         * edge on an integer coordinate never lands on a GL pixel centre: D3D's top-left rule, whatever GL's
         * tie rule is in our top-down rows. EE_HALFPIXEL=0: as before. */
        static int hp = -1;
        if (hp < 0) hp = !getenv("EE_HALFPIXEL") || atoi(getenv("EE_HALFPIXEL")) != 0;
        const float o = hp ? 0.5f - 1.f / 64 : 0.f;
        float fix[16] = { 1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 2, 0, 2.f * o / (float)vw, 2.f * o / (float)vh, -1, 1 };
        glLoadMatrixf(fix);
        glMultMatrixf(D.proj);
    }
    glMatrixMode(GL_MODELVIEW);
    if (rhw) glLoadIdentity(); else { glLoadMatrixf(D.view); glMultMatrixf(D.world); }
    /* texture stages */
    GLfloat tf[4] = { ((D.rs[60] >> 16) & 255) / 255.f, ((D.rs[60] >> 8) & 255) / 255.f, (D.rs[60] & 255) / 255.f, ((D.rs[60] >> 24) & 255) / 255.f };
    g_stages = 0;
    for (int s = 0; s < 2; s++) {
        glActiveTexture(GL_TEXTURE0 + (GLenum)s);
        uint32_t *t = D.tss[s];
        if (t[1] == 1 || (s > 0 && D.tss[s - 1][1] == 1)) { glDisable(GL_TEXTURE_2D); for (int k = s; k < 2; k++) { glActiveTexture(GL_TEXTURE0 + (GLenum)k); glDisable(GL_TEXTURE_2D); } break; }
        glEnable(GL_TEXTURE_2D);
        dsurf_t *tx = D.tex[s];
        if (tx) {
            glBindTexture(GL_TEXTURE_2D, tex_of(tx, tx->ck_on && D.rs[41]));
            int mips = tx->mip != NULL && t[18] > 1;
            GLint mag = t[16] >= 2 ? GL_LINEAR : GL_NEAREST;
            GLint min = t[17] >= 2 ? (mips ? (t[18] == 3 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST) : GL_LINEAR)
                                   : (mips ? (t[18] == 3 ? GL_NEAREST_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST) : GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mag);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, min);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, gl_wrap(t[13]));
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, gl_wrap(t[14]));
        } else {
            if (!g_white) {
                uint32_t w = 0xFFFFFFFFu;
                glGenTextures(1, &g_white);
                glBindTexture(GL_TEXTURE_2D, g_white);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &w);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            }
            glBindTexture(GL_TEXTURE_2D, g_white);
        }
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
        glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, tf);
        combiner(s, 0, t[1], t[2], t[3]);
        combiner(s, 1, t[4] == 1 ? 3 : t[4], t[5], t[4] == 1 ? 1 : t[6]);   /* alpha disabled: pass current on */
        g_stages = s + 1;
    }
}

/* ---- vertices ---- */
typedef struct { float x, y, z, w; float nx, ny, nz; uint8_t c[4], sp[4]; float fog; float t[2][2]; } hv_t;
static hv_t *g_hv; static size_t g_hv_cap;
static int fvf_size(uint32_t fvf) {
    int n = 0;
    switch (fvf & D3DFVF_POSITION_MASK) {
    case 0x2: n = 12; break; case 0x4: n = 16; break; case 0x6: n = 16; break; case 0x8: n = 20; break;
    case 0xA: n = 24; break; case 0xC: n = 28; break; case 0xE: n = 32; break;
    }
    if (fvf & D3DFVF_NORMAL) n += 12;
    if (fvf & D3DFVF_PSIZE) n += 4;
    if (fvf & D3DFVF_DIFFUSE) n += 4;
    if (fvf & D3DFVF_SPECULAR) n += 4;
    int nt = (int)((fvf >> 8) & 0xF);
    for (int i = 0; i < nt; i++) {
        uint32_t f = (fvf >> (16 + 2 * i)) & 3;
        n += f == 0 ? 8 : f == 1 ? 12 : f == 2 ? 16 : 4;
    }
    return n;
}
/* Guest vertices (fvf) -> host vertices, for client arrays. */
static void convert(uint32_t fvf, uint32_t va, int count) {
    if ((size_t)count > g_hv_cap) { g_hv_cap = (size_t)count + 1024; g_hv = realloc(g_hv, g_hv_cap * sizeof *g_hv); }
    int rhw = (fvf & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW, stride = fvf_size(fvf), nt = (int)((fvf >> 8) & 0xF);
    int pos = (fvf & D3DFVF_POSITION_MASK) == 0x2 ? 12 : rhw ? 16 : 12 + 4 * (int)((((fvf & D3DFVF_POSITION_MASK) - 0x6) >> 1) + 1);
    float W = (float)D.rt->w, H = (float)D.rt->h;
    for (int i = 0; i < count; i++) {
        const uint8_t *v = hle_ptr(va + (uint32_t)(i * stride));
        hv_t *h = &g_hv[i];
        const float *p = (const float *)v;
        if (rhw) {
            float rw = p[3], w = rw != 0 ? 1.f / rw : 1.f;
            h->x = (2.f * (p[0] + 0.5f) / W - 1.f) * w, h->y = (2.f * (p[1] + 0.5f) / H - 1.f) * w;
            h->z = (2.f * p[2] - 1.f) * w, h->w = w;
        } else h->x = p[0], h->y = p[1], h->z = p[2], h->w = 1;
        int o = pos;
        if (fvf & D3DFVF_NORMAL) { const float *n = (const float *)(v + o); h->nx = n[0], h->ny = n[1], h->nz = n[2]; o += 12; }
        else h->nx = 0, h->ny = 0, h->nz = 1;
        if (fvf & D3DFVF_PSIZE) o += 4;
        uint32_t c = 0xFFFFFFFFu, s = 0xFF000000u;
        if (fvf & D3DFVF_DIFFUSE) memcpy(&c, v + o, 4), o += 4;
        if (fvf & D3DFVF_SPECULAR) memcpy(&s, v + o, 4), o += 4;
        h->c[0] = (uint8_t)(c >> 16), h->c[1] = (uint8_t)(c >> 8), h->c[2] = (uint8_t)c, h->c[3] = (uint8_t)(c >> 24);
        h->sp[0] = (uint8_t)(s >> 16), h->sp[1] = (uint8_t)(s >> 8), h->sp[2] = (uint8_t)s, h->sp[3] = 0;
        h->fog = 1.f - (float)(s >> 24) / 255.f;
        float tc[8][2] = { { 0 } };
        for (int k = 0; k < nt && k < 8; k++) {
            uint32_t f = (fvf >> (16 + 2 * k)) & 3;
            int n = f == 0 ? 2 : f == 1 ? 3 : f == 2 ? 4 : 1;
            const float *t = (const float *)(v + o);
            tc[k][0] = t[0], tc[k][1] = n > 1 ? t[1] : 0;
            o += 4 * n;
        }
        for (int s2 = 0; s2 < 2; s2++) {
            uint32_t idx = D.tss[s2][11] & 0xFFFF;
            h->t[s2][0] = tc[idx < 8 ? idx : 0][0], h->t[s2][1] = tc[idx < 8 ? idx : 0][1];
        }
    }
}
static GLenum gl_prim(uint32_t t, int count, int *n) {
    switch (t) {
    case 1: *n = count; return GL_POINTS;
    case 2: *n = count * 2; return GL_LINES;
    case 3: *n = count + 1; return GL_LINE_STRIP;
    case 4: *n = count * 3; return GL_TRIANGLES;
    case 5: *n = count + 2; return GL_TRIANGLE_STRIP;
    case 6: *n = count + 2; return GL_TRIANGLE_FAN;
    default: *n = 0; return GL_POINTS;
    }
}
static void draw(uint32_t type, uint32_t fvf, uint32_t verts, int nverts, const uint16_t *idx, int nidx) {
    if (!D.rt || nverts <= 0) return;
    g_dst.draws++;
    gl_up();
    rt_make(D.rt);
    cpu_to_rt(D.rt);
    int rhw = (fvf & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW;
    convert(fvf, verts, nverts);
    if (!rhw && trace() && getenv("EE_VTXDUMP")) {            /* where the vertices land on the screen (D3D convention) */
        float m[16], *a = D.proj, b[16];
        for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) { float x = 0; for (int k = 0; k < 4; k++) x += D.view[k * 4 + r] * D.world[c * 4 + k]; b[c * 4 + r] = x; }
        for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) { float x = 0; for (int k = 0; k < 4; k++) x += a[k * 4 + r] * b[c * 4 + k]; m[c * 4 + r] = x; }
        fprintf(stderr, "[vtx]");
        for (int i = 0; i < nverts && i < 8; i++) {
            const hv_t *h = &g_hv[i];
            float cx = m[0] * h->x + m[4] * h->y + m[8] * h->z + m[12], cy = m[1] * h->x + m[5] * h->y + m[9] * h->z + m[13], cw = m[3] * h->x + m[7] * h->y + m[11] * h->z + m[15];
            fprintf(stderr, " (%.3f,%.3f uv %.4f,%.4f c%02X%02X%02X%02X)", D.vp[0] + (cx / cw + 1) * 0.5f * D.vp[2], D.vp[1] + (1 - cy / cw) * 0.5f * D.vp[3], h->t[0][0], h->t[0][1], h->c[3], h->c[0], h->c[1], h->c[2]);
        }
        fprintf(stderr, "\n");
    }
    apply_state(rhw, (fvf & D3DFVF_NORMAL) != 0);
    glEnableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(4, GL_FLOAT, sizeof(hv_t), &g_hv[0].x);
    glEnableClientState(GL_COLOR_ARRAY);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(hv_t), g_hv[0].c);
    glEnableClientState(GL_SECONDARY_COLOR_ARRAY);
    glSecondaryColorPointer(3, GL_UNSIGNED_BYTE, sizeof(hv_t), g_hv[0].sp);
    glEnableClientState(GL_FOG_COORDINATE_ARRAY);
    glFogCoordPointer(GL_FLOAT, sizeof(hv_t), &g_hv[0].fog);
    if (fvf & D3DFVF_NORMAL) { glEnableClientState(GL_NORMAL_ARRAY); glNormalPointer(GL_FLOAT, sizeof(hv_t), &g_hv[0].nx); }
    else glDisableClientState(GL_NORMAL_ARRAY);
    for (int s = 0; s < 2; s++) {
        glClientActiveTexture(GL_TEXTURE0 + (GLenum)s);
        if (s < g_stages) { glEnableClientState(GL_TEXTURE_COORD_ARRAY); glTexCoordPointer(2, GL_FLOAT, sizeof(hv_t), g_hv[0].t[s]); }
        else glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    }
    glClientActiveTexture(GL_TEXTURE0);
    if (idx) {
        int n;
        GLenum m = gl_prim(type, 0, &n);
        glDrawElements(m, nidx, GL_UNSIGNED_SHORT, idx);
    } else {
        int n;
        GLenum m = gl_prim(type, 0, &n);
        glDrawArrays(m, 0, nverts);
    }
    D.rt->gpu_newer = 1;
}

/* ---- IDirect3D7 ---- */
static const uint8_t k_hal[16]    = { 0xE0, 0x3D, 0xE6, 0x84, 0xAA, 0x46, 0xCF, 0x11, 0x81, 0x6F, 0x00, 0x00, 0xC0, 0x20, 0x15, 0x6E };
static const uint8_t k_tnlhal[16] = { 0x78, 0x9E, 0x04, 0xF5, 0x61, 0x48, 0xD2, 0x11, 0xA4, 0x07, 0x00, 0xA0, 0xC9, 0x06, 0x29, 0xA8 };
static void put_devdesc(uint32_t d, const uint8_t *guid) {      /* D3DDEVICEDESC7 (236 bytes) */
    memset(hle_ptr(d), 0, 236);
    int tnl = guid == k_tnlhal;
    MEM32(d) = 0x00000010u | 0x00000040u | 0x00000080u | 0x00000200u | 0x00000400u | 0x00000800u | 0x00001000u |
               0x00002000u | 0x00004000u | 0x00008000u | 0x00080000u | (tnl ? 0x00010000u : 0);   /* EXECUTESYSTEMMEMORY ... HWRASTERIZATION, TLVERTEX..., HWTRANSFORMANDLIGHT */
    for (int k = 0; k < 2; k++) {                       /* line and triangle caps */
        uint32_t c = d + 4 + 56u * (uint32_t)k;
        MEM32(c) = 56;
        MEM32(c + 4) = 0x2 | 0x4 | 0x10 | 0x20 | 0x40;  /* MASKZ, LINEPATTERNREP, CULLNONE/CW/CCW */
        MEM32(c + 8) = 0x1 | 0x2 | 0x10 | 0x80 | 0x100 | 0x200 | 0x2000 | 0x4000 | 0x10000 | 0x200000;   /* DITHER, ROP2, ZTEST, FOGVERTEX, FOGTABLE, MIPMAPLODBIAS, ZBIAS, ANISOTROPY, WFOG, ZFOG */
        MEM32(c + 12) = 0xFF;                            /* every z compare */
        MEM32(c + 16) = 0x1FFF, MEM32(c + 20) = 0x1FFF;  /* every blend */
        MEM32(c + 24) = 0xFF;
        MEM32(c + 28) = 0x00000008u | 0x00000200u | 0x00002000u | 0x00020000u | 0x00200000u | 0x00004000u;   /* gouraud colour/alpha/fog/specular */
        MEM32(c + 32) = 0x1 | 0x2 | 0x4 | 0x20 | 0x40 | 0x400;   /* PERSPECTIVE, POW2, ALPHA, TRANSPARENCY, BORDER, ALPHAPALETTE */
        MEM32(c + 36) = 0x3F | 0x00000100u | 0x00000200u | 0x00010000u | 0x00020000u | 0x01000000u | 0x02000000u;
        MEM32(c + 40) = 0xFF;
        MEM32(c + 44) = 0x1F;                            /* WRAP MIRROR CLAMP BORDER INDEPENDENTUV */
    }
    MEM32(d + 116) = 0x00000400u | 0x00000100u;          /* render depths 16, 32 */
    MEM32(d + 120) = 0x00000400u | 0x00000200u | 0x00000100u;   /* z 16, 24, 32 */
    MEM32(d + 124) = 1, MEM32(d + 128) = 1, MEM32(d + 132) = 2048, MEM32(d + 136) = 2048;
    MEM32(d + 140) = 8192, MEM32(d + 144) = 2048, MEM32(d + 148) = 1;
    float gb[4] = { -2048, -2048, 2048, 2048 };
    memcpy(hle_ptr(d + 152), gb, 16);
    MEM32(d + 172) = 0xFF;                               /* stencil ops */
    MEM32(d + 176) = 0x00080000u | 8;                    /* FVF: DONOTSTRIPELEMENTS, 8 texture coordinate sets */
    MEM32(d + 180) = 0x03FFFFFFu;                        /* every texture op */
    MEM16(d + 184) = 8, MEM16(d + 186) = 2;              /* blend stages, simultaneous textures */
    MEM32(d + 188) = tnl ? 8 : 0;
    float maxw = 1e10f;
    memcpy(hle_ptr(d + 192), &maxw, 4);
    memcpy(hle_ptr(d + 196), guid, 16);
    MEM16(d + 212) = tnl ? 6 : 0, MEM16(d + 214) = 0;
    MEM32(d + 216) = tnl ? 0x1 | 0x2 | 0x8 | 0x10 : 0;   /* TEXGEN MATERIALSOURCE7 DIRECTIONALLIGHTS POSITIONALLIGHTS */
}
static void d3_QueryInterface(void) {
    uint32_t d1 = MEM32(A32(1));
    if (d1 == 0xF5049E77u || d1 == 0) { MEM32(A32(2)) = g_d3d7; MEM32(g_d3d7 + 4)++; RET(DD_OK, 3); }
    if (d1 == 0x15E65EC0u) { MEM32(A32(2)) = g_dd7; MEM32(g_dd7 + 4)++; RET(DD_OK, 3); }
    MEM32(A32(2)) = 0;
    RET(E_NOINTERFACE, 3);
}
static void d3_Release(void) { uint32_t n = MEM32(A32(0) + 4) ? --MEM32(A32(0) + 4) : 0; RET(n, 1); }
static void d3_EnumDevices(void) {                      /* (this, cb(desc, name, D3DDEVICEDESC7 *, ctx), ctx) */
    static uint32_t names[4];
    if (!names[0]) {
        names[0] = hle_guest_strdup("Direct3D HAL"), names[1] = hle_guest_strdup("Direct3D HAL");
        names[2] = hle_guest_strdup("Direct3D T&L HAL"), names[3] = hle_guest_strdup("Direct3D T&L HAL");
    }
    const uint8_t *guids[2] = { k_hal, k_tnlhal };
    for (int i = 0; i < 2; i++) {
        uint32_t mark = hle_scratch_mark(), d = hle_scratch(236);
        put_devdesc(d, guids[i]);
        uint32_t a[4] = { names[2 * i], names[2 * i + 1], d, A32(2) };
        uint32_t go = hle_call_guest(A32(1), 4, a);
        hle_scratch_release(mark);
        if (!go) break;
    }
    RET(DD_OK, 3);
}
static void d3_CreateDevice(void) {                     /* (this, REFCLSID, surface7, &device7) */
    dsurf_t *s = SF(A32(2));
    char g[40];
    hle_guid_string(APTR(1), g);
    if (!s) RET(DDERR_INVALIDPARAMS, 4);
    dev_defaults();
    D.rt = s;
    D.vp[0] = D.vp[1] = 0, D.vp[2] = (uint32_t)s->w, D.vp[3] = (uint32_t)s->h, D.vp[4] = 0, D.vp[5] = 0x3F800000u;
    if (!s->zbuf) D.rs[7] = 0;
    gl_up();
    rt_make(s);
    if (!g_dev7) g_dev7 = hle_com_new(g_vt_dev7, 12);
    MEM32(g_dev7 + 4) = 1;
    MEM32(A32(3)) = g_dev7;
    fprintf(stderr, "[dx7] CreateDevice %s on 0x%08X (%dx%d %d bpp%s)\n", g, A32(2), s->w, s->h, s->bpp, s->zbuf ? ", z-buffer" : "");
    RET(DD_OK, 4);
}
static void d3_CreateVertexBuffer(void) {               /* (this, D3DVERTEXBUFFERDESC *, &vb, flags) */
    uint32_t desc = A32(1), fvf = MEM32(desc + 8), n = MEM32(desc + 12);
    uint32_t o = hle_com_new(g_vt_vb7, 20);
    uint32_t size = (uint32_t)fvf_size(fvf) * n;
    MEM32(o + 8) = hle_va(hle_alloc(size + 64));
    MEM32(o + 12) = fvf, MEM32(o + 16) = n;
    MEM32(A32(2)) = o;
    T("CreateVertexBuffer fvf 0x%X x %u\n", fvf, n);
    RET(DD_OK, 4);
}
static void d3_EnumZBufferFormats(void) {               /* (this, REFCLSID, cb(DDPIXELFORMAT *, ctx), ctx) */
    static const int depths[] = { 16, 24, 32 };
    for (int i = 0; i < 3; i++) {
        uint32_t mark = hle_scratch_mark(), pf = hle_scratch(32);
        dsurf_t t = { 0 };
        t.bpp = depths[i], t.pf_flags = DDPF_ZBUFFER;
        put_pf(pf, &t);
        uint32_t a[2] = { pf, A32(3) };
        uint32_t go = hle_call_guest(A32(2), 2, a);
        hle_scratch_release(mark);
        if (!go) break;
    }
    RET(DD_OK, 4);
}
static void d3_EvictManagedTextures(void) { RET(DD_OK, 1); }

/* ---- IDirect3DDevice7 ---- */
static void dv_QueryInterface(void) { MEM32(A32(2)) = 0; RET(E_NOINTERFACE, 3); }
static void dv_Release(void) { uint32_t n = MEM32(A32(0) + 4) ? --MEM32(A32(0) + 4) : 0; RET(n, 1); }
static void dv_GetCaps(void) { put_devdesc(A32(1), k_hal); RET(DD_OK, 2); }
static void dv_EnumTextureFormats(void) {               /* (this, cb(DDPIXELFORMAT *, ctx), ctx) */
    static const uint32_t f[][5] = {                    /* bpp, r, g, b, a */
        { 16, 0xF800, 0x07E0, 0x001F, 0 }, { 16, 0x7C00, 0x03E0, 0x001F, 0x8000 }, { 16, 0x0F00, 0x00F0, 0x000F, 0xF000 },
        { 32, 0xFF0000, 0xFF00, 0xFF, 0xFF000000u }, { 32, 0xFF0000, 0xFF00, 0xFF, 0 }, { 16, 0x7C00, 0x03E0, 0x001F, 0 } };
    for (size_t i = 0; i < sizeof f / sizeof *f; i++) {
        uint32_t mark = hle_scratch_mark(), pf = hle_scratch(32);
        dsurf_t t = { 0 };
        t.bpp = (int)f[i][0], t.rmask = f[i][1], t.gmask = f[i][2], t.bmask = f[i][3], t.amask = f[i][4];
        put_pf(pf, &t);
        uint32_t a[2] = { pf, A32(2) };
        uint32_t go = hle_call_guest(A32(1), 2, a);
        hle_scratch_release(mark);
        if (!go) break;
    }
    RET(DD_OK, 3);
}
static void dv_BeginScene(void) { T("BeginScene\n"); D.in_scene = 1; RET(DD_OK, 1); }
static void dv_EndScene(void) { D.in_scene = 0; RET(DD_OK, 1); }
static void dv_GetDirect3D(void) { MEM32(A32(1)) = g_d3d7; MEM32(g_d3d7 + 4)++; RET(DD_OK, 2); }
static void dv_SetRenderTarget(void) {
    dsurf_t *s = SF(A32(1));
    if (!s) RET(DDERR_INVALIDPARAMS, 3);
    gl_up();
    D.rt = s;
    rt_make(s);
    RET(DD_OK, 3);
}
static void dv_GetRenderTarget(void) { MEM32(A32(1)) = D.rt ? D.rt->self : 0; if (D.rt) MEM32(D.rt->self + 4)++; RET(DD_OK, 2); }
static void dv_Clear(void) {                            /* (this, count, rects, flags, color, z, stencil) */
    if (!D.rt) RET(DD_OK, 7);
    gl_up();
    rt_make(D.rt);
    cpu_to_rt(D.rt);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, D.rt->fbo);
    uint32_t n = A32(1), rects = A32(2), fl = A32(3), c = A32(4), st = A32(6);
    float z = F(A32(5));
    T("Clear n %u flags 0x%X color 0x%08X first (%d,%d,%d,%d)\n", n, fl, c, n && rects ? (int)MEM32(rects) : -1, n && rects ? (int)MEM32(rects + 4) : -1, n && rects ? (int)MEM32(rects + 8) : -1, n && rects ? (int)MEM32(rects + 12) : -1);
    GLbitfield m = 0;
    if (fl & 1) m |= GL_COLOR_BUFFER_BIT, glClearColor(((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f, (c >> 24) / 255.f);
    if (fl & 2) m |= GL_DEPTH_BUFFER_BIT, glClearDepth(z), glDepthMask(GL_TRUE);
    if (fl & 4) m |= GL_STENCIL_BUFFER_BIT, glClearStencil((GLint)st), glStencilMask(0xFFFFFFFFu);
    glColorMask(1, 1, 1, 1);
    glEnable(GL_SCISSOR_TEST);
    int vx = (int)D.vp[0], vy = (int)D.vp[1], vw = (int)D.vp[2], vh = (int)D.vp[3];
    if (!n || !rects) { glScissor(vx, vy, vw, vh); glClear(m); }
    for (uint32_t i = 0; rects && i < n; i++) {
        int x1 = (int)MEM32(rects + 16 * i), y1 = (int)MEM32(rects + 16 * i + 4), x2 = (int)MEM32(rects + 16 * i + 8), y2 = (int)MEM32(rects + 16 * i + 12);
        glScissor(x1, y1, x2 - x1, y2 - y1);
        glClear(m);
    }
    glDisable(GL_SCISSOR_TEST);
    D.rt->gpu_newer = 1;
    RET(DD_OK, 7);
}
static float *xform(uint32_t t) {
    if (t == 1 || t == 256) return D.world;             /* D3DTRANSFORMSTATE_WORLD, D3DTS_WORLDMATRIX(0) */
    if (t == 2) return D.view;
    if (t == 3) return D.proj;
    return NULL;
}
static void dv_SetTransform(void) {                     /* (this, type, D3DMATRIX *) */
    float *m = xform(A32(1));
    if (m) memcpy(m, APTR(2), 64);
    RET(DD_OK, 3);
}
static void dv_GetTransform(void) {
    float *m = xform(A32(1));
    memcpy(APTR(2), m ? m : k_ident, 64);
    RET(DD_OK, 3);
}
static void dv_MultiplyTransform(void) {                /* (this, type, M): T = M * T */
    float *t = xform(A32(1)), r[16];
    const float *m = APTR(2);
    if (t) {
        for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += m[i * 4 + k] * t[k * 4 + j];
            r[i * 4 + j] = s;
        }
        memcpy(t, r, 64);
    }
    RET(DD_OK, 3);
}
static void dv_SetViewport(void) { memcpy(D.vp, APTR(1), 24); RET(DD_OK, 2); }
static void dv_GetViewport(void) { memcpy(APTR(1), D.vp, 24); RET(DD_OK, 2); }
static void dv_SetMaterial(void) { memcpy(D.mat, APTR(1), 68); RET(DD_OK, 2); }
static void dv_GetMaterial(void) { memcpy(APTR(1), D.mat, 68); RET(DD_OK, 2); }
static void dv_SetLight(void) {
    uint32_t i = A32(1);
    if (i < NLIGHT) memcpy(D.light[i], APTR(2), 104), D.light_set[i] = 1;
    RET(DD_OK, 3);
}
static void dv_GetLight(void) { uint32_t i = A32(1); if (i < NLIGHT) memcpy(APTR(2), D.light[i], 104); RET(DD_OK, 3); }
static void dv_SetRenderState(void) {
    uint32_t s = A32(1);
    if (s < NRS) D.rs[s] = A32(2);
    T("SetRenderState(%u, 0x%X)\n", s, A32(2));
    RET(DD_OK, 3);
}
static void dv_GetRenderState(void) { uint32_t s = A32(1); if (A32(2)) MEM32(A32(2)) = s < NRS ? D.rs[s] : 0; RET(DD_OK, 3); }
static void dv_BeginStateBlock(void) { RET(DD_OK, 1); }
static void dv_EndStateBlock(void) { if (A32(1)) MEM32(A32(1)) = 1; RET(DD_OK, 2); }
static void dv_PreLoad(void) { RET(DD_OK, 2); }
static void dv_DrawPrimitive(void) {                    /* (this, type, fvf, verts, count, flags) */
    T("DrawPrimitive type %u fvf 0x%X n %u\n", A32(1), A32(2), A32(4));
    draw(A32(1), A32(2), A32(3), (int)A32(4), NULL, 0);
    RET(DD_OK, 6);
}
static void dv_DrawIndexedPrimitive(void) {             /* (this, type, fvf, verts, nverts, indices, nidx, flags) */
    T("DrawIndexedPrimitive type %u fvf 0x%X v %u i %u\n", A32(1), A32(2), A32(4), A32(6));
    draw(A32(1), A32(2), A32(3), (int)A32(4), A32(5) ? (const uint16_t *)APTR(5) : NULL, (int)A32(6));
    RET(DD_OK, 8);
}
static void dv_SetClipStatus(void) { RET(DD_OK, 2); }
static void dv_GetClipStatus(void) { if (A32(1)) memset(APTR(1), 0, 24); RET(DD_OK, 2); }
static void dv_DrawPrimitiveVB(void) {                  /* (this, type, vb, start, count, flags) */
    uint32_t vb = A32(2), fvf = MEM32(vb + 12), start = A32(3);
    T("DrawPrimitiveVB type %u fvf 0x%X start %u n %u\n", A32(1), fvf, start, A32(4));
    draw(A32(1), fvf, MEM32(vb + 8) + start * (uint32_t)fvf_size(fvf), (int)A32(4), NULL, 0);
    RET(DD_OK, 6);
}
static void dv_DrawIndexedPrimitiveVB(void) {           /* (this, type, vb, start, nverts, indices, nidx, flags) */
    uint32_t vb = A32(2), fvf = MEM32(vb + 12), start = A32(3);
    T("DrawIndexedPrimitiveVB type %u fvf 0x%X start %u v %u i %u\n", A32(1), fvf, start, A32(4), A32(6));
    draw(A32(1), fvf, MEM32(vb + 8) + start * (uint32_t)fvf_size(fvf), (int)A32(4), (const uint16_t *)APTR(5), (int)A32(6));
    RET(DD_OK, 8);
}
static void dv_ComputeSphereVisibility(void) {          /* (this, centers, radii, n, flags, results): all inside */
    for (uint32_t i = 0; i < A32(3); i++) MEM32(A32(5) + 4 * i) = 0;
    RET(DD_OK, 6);
}
static void dv_GetTexture(void) {
    uint32_t s = A32(1);
    dsurf_t *t = s < NSTAGE ? D.tex[s] : NULL;
    MEM32(A32(2)) = t ? t->self : 0;
    if (t) MEM32(t->self + 4)++;
    RET(DD_OK, 3);
}
static void dv_SetTexture(void) {                       /* (this, stage, surface7) */
    uint32_t s = A32(1);
    T("SetTexture %u 0x%08X\n", s, A32(2));
    if (s < NSTAGE) D.tex[s] = SF(A32(2));
    RET(DD_OK, 3);
}
static void dv_GetTextureStageState(void) { uint32_t s = A32(1), t = A32(2); MEM32(A32(3)) = s < NSTAGE && t < NTSS ? D.tss[s][t] : 0; RET(DD_OK, 4); }
static void dv_SetTextureStageState(void) {
    uint32_t s = A32(1), t = A32(2);
    if (s < NSTAGE && t < NTSS) D.tss[s][t] = A32(3);
    if (t == 12 && s < NSTAGE) D.tss[s][13] = D.tss[s][14] = A32(3);   /* ADDRESS sets both */
    RET(DD_OK, 4);
}
static void dv_ValidateDevice(void) { if (A32(1)) MEM32(A32(1)) = 1; RET(DD_OK, 2); }
static void dv_ok2(void) { RET(DD_OK, 2); }
static void dv_ok3(void) { RET(DD_OK, 3); }
static void dv_CreateStateBlock(void) { if (A32(2)) MEM32(A32(2)) = 1; RET(DD_OK, 3); }
static void dv_Load(void) {                             /* (this, dst, dstPoint, src, srcRect, flags): a texture copy */
    dsurf_t *d = SF(A32(1)), *s = SF(A32(3));
    if (d && s) {
        for (dsurf_t *a = d, *b = s; a && b; a = a->mip, b = b->mip) {
            cpu_write(a);
            rt_to_cpu(b);
            for (int y = 0; y < a->h && y < b->h; y++)
                memcpy(a->px + (size_t)y * (size_t)a->pitch, b->px + (size_t)y * (size_t)b->pitch,
                       (size_t)(a->pitch < b->pitch ? a->pitch : b->pitch));
        }
        if (s->ck_on) d->ck_on = 1, d->ck_lo = s->ck_lo, d->ck_hi = s->ck_hi;
    }
    RET(DD_OK, 6);
}
static void dv_LightEnable(void) { uint32_t i = A32(1); if (i < NLIGHT) D.light_on[i] = A32(2) != 0; RET(DD_OK, 3); }
static void dv_GetLightEnable(void) { uint32_t i = A32(1); if (A32(2)) MEM32(A32(2)) = i < NLIGHT ? (uint32_t)D.light_on[i] : 0; RET(DD_OK, 3); }
static void dv_SetClipPlane(void) { RET(DD_OK, 3); }
static void dv_GetClipPlane(void) { RET(DD_OK, 3); }
static void dv_GetInfo(void) { RET(0x00000001u, 4); }  /* S_FALSE: no info */

/* ---- IDirect3DVertexBuffer7 ---- */
static void vb_Release(void) {
    uint32_t self = A32(0), n = --MEM32(self + 4);
    if (!n) { hle_free(hle_ptr(MEM32(self + 8))); hle_com_free(self); }
    RET(n, 1);
}
static void vb_Lock(void) {                             /* (this, flags, &ptr, &size) */
    uint32_t self = A32(0);
    MEM32(A32(2)) = MEM32(self + 8);
    if (A32(3)) MEM32(A32(3)) = (uint32_t)fvf_size(MEM32(self + 12)) * MEM32(self + 16);
    RET(DD_OK, 4);
}
static void vb_Unlock(void) { RET(DD_OK, 1); }
static void vb_GetVertexBufferDesc(void) {
    uint32_t self = A32(0), d = A32(1);
    MEM32(d) = 16, MEM32(d + 4) = 0, MEM32(d + 8) = MEM32(self + 12), MEM32(d + 12) = MEM32(self + 16);
    RET(DD_OK, 2);
}
static void vb_Optimize(void) { RET(DD_OK, 3); }

/* ---- methods nobody should reach (named, so a run says which) ---- */
#define NI(fn, name, argc) static void fn(void) { hle_fatal("[dx7] %s not implemented", name); }
NI(ni_dd_DuplicateSurface, "IDirectDraw7::DuplicateSurface", 3)
NI(ni_sf_BltBatch, "IDirectDrawSurface7::BltBatch", 4)
NI(ni_dv_DrawPrimitiveStrided, "IDirect3DDevice7::DrawPrimitiveStrided", 6)
NI(ni_dv_DrawIndexedPrimitiveStrided, "IDirect3DDevice7::DrawIndexedPrimitiveStrided", 8)
NI(ni_vb_ProcessVertices, "IDirect3DVertexBuffer7::ProcessVertices", 8)
NI(ni_vb_ProcessVerticesStrided, "IDirect3DVertexBuffer7::ProcessVerticesStrided", 8)

static void vtables(void) {
    if (g_vt_dd7) return;
    static const win32hle_shim dd[] = {
        { "IDirectDraw7::QueryInterface", dd_QueryInterface }, { "IDirectDraw7::AddRef", hle_com_AddRef },
        { "IDirectDraw7::Release", dd_Release }, { "IDirectDraw7::Compact", dd_ok1 },
        { "IDirectDraw7::CreateClipper", dd_CreateClipper }, { "IDirectDraw7::CreatePalette", dd_CreatePalette },
        { "IDirectDraw7::CreateSurface", dd_CreateSurface }, { "IDirectDraw7::DuplicateSurface", ni_dd_DuplicateSurface },
        { "IDirectDraw7::EnumDisplayModes", dd_EnumDisplayModes }, { "IDirectDraw7::EnumSurfaces", dd_EnumSurfaces },
        { "IDirectDraw7::FlipToGDISurface", dd_ok1 }, { "IDirectDraw7::GetCaps", dd_GetCaps },
        { "IDirectDraw7::GetDisplayMode", dd_GetDisplayMode }, { "IDirectDraw7::GetFourCCCodes", dd_GetFourCCCodes },
        { "IDirectDraw7::GetGDISurface", dd_GetGDISurface }, { "IDirectDraw7::GetMonitorFrequency", dd_GetMonitorFrequency },
        { "IDirectDraw7::GetScanLine", dd_GetScanLine }, { "IDirectDraw7::GetVerticalBlankStatus", dd_GetVerticalBlankStatus },
        { "IDirectDraw7::Initialize", dd_Initialize }, { "IDirectDraw7::RestoreDisplayMode", dd_ok1 },
        { "IDirectDraw7::SetCooperativeLevel", dd_SetCooperativeLevel }, { "IDirectDraw7::SetDisplayMode", dd_SetDisplayMode },
        { "IDirectDraw7::WaitForVerticalBlank", dd_WaitForVerticalBlank },
        { "IDirectDraw7::GetAvailableVidMem", dd_GetAvailableVidMem },
        { "IDirectDraw7::GetSurfaceFromDC", dd_GetSurfaceFromDC }, { "IDirectDraw7::RestoreAllSurfaces", dd_ok1 },
        { "IDirectDraw7::TestCooperativeLevel", dd_ok1 }, { "IDirectDraw7::GetDeviceIdentifier", dd_GetDeviceIdentifier },
        { "IDirectDraw7::StartModeTest", dd_StartModeTest }, { "IDirectDraw7::EvaluateMode", dd_EvaluateMode }, { 0, 0 } };
    static const win32hle_shim sf[] = {
        { "IDirectDrawSurface7::QueryInterface", sf_QueryInterface }, { "IDirectDrawSurface7::AddRef", hle_com_AddRef },
        { "IDirectDrawSurface7::Release", sf_Release }, { "IDirectDrawSurface7::AddAttachedSurface", sf_AddAttachedSurface },
        { "IDirectDrawSurface7::AddOverlayDirtyRect", sf_unsupported2 }, { "IDirectDrawSurface7::Blt", sf_Blt },
        { "IDirectDrawSurface7::BltBatch", ni_sf_BltBatch }, { "IDirectDrawSurface7::BltFast", sf_BltFast },
        { "IDirectDrawSurface7::DeleteAttachedSurface", sf_DeleteAttachedSurface },
        { "IDirectDrawSurface7::EnumAttachedSurfaces", sf_EnumAttachedSurfaces },
        { "IDirectDrawSurface7::EnumOverlayZOrders", sf_unsupported4 }, { "IDirectDrawSurface7::Flip", sf_Flip },
        { "IDirectDrawSurface7::GetAttachedSurface", sf_GetAttachedSurface }, { "IDirectDrawSurface7::GetBltStatus", sf_ok2 },
        { "IDirectDrawSurface7::GetCaps", sf_GetCaps }, { "IDirectDrawSurface7::GetClipper", sf_GetClipper },
        { "IDirectDrawSurface7::GetColorKey", sf_GetColorKey }, { "IDirectDrawSurface7::GetDC", sf_GetDC },
        { "IDirectDrawSurface7::GetFlipStatus", sf_ok2 }, { "IDirectDrawSurface7::GetOverlayPosition", sf_unsupported3 },
        { "IDirectDrawSurface7::GetPalette", sf_GetPalette }, { "IDirectDrawSurface7::GetPixelFormat", sf_GetPixelFormat },
        { "IDirectDrawSurface7::GetSurfaceDesc", sf_GetSurfaceDesc }, { "IDirectDrawSurface7::Initialize", sf_unsupported3 },
        { "IDirectDrawSurface7::IsLost", sf_ok1 }, { "IDirectDrawSurface7::Lock", sf_Lock },
        { "IDirectDrawSurface7::ReleaseDC", sf_ReleaseDC }, { "IDirectDrawSurface7::Restore", sf_ok1 },
        { "IDirectDrawSurface7::SetClipper", sf_SetClipper }, { "IDirectDrawSurface7::SetColorKey", sf_SetColorKey },
        { "IDirectDrawSurface7::SetOverlayPosition", sf_unsupported3 }, { "IDirectDrawSurface7::SetPalette", sf_SetPalette },
        { "IDirectDrawSurface7::Unlock", sf_Unlock }, { "IDirectDrawSurface7::UpdateOverlay", sf_unsupported6 },
        { "IDirectDrawSurface7::UpdateOverlayDisplay", sf_unsupported2 },
        { "IDirectDrawSurface7::UpdateOverlayZOrder", sf_unsupported3 },
        { "IDirectDrawSurface7::GetDDInterface", sf_GetDDInterface }, { "IDirectDrawSurface7::PageLock", sf_ok2 },
        { "IDirectDrawSurface7::PageUnlock", sf_ok2 }, { "IDirectDrawSurface7::SetSurfaceDesc", sf_SetSurfaceDesc },
        { "IDirectDrawSurface7::SetPrivateData", sf_SetPrivateData }, { "IDirectDrawSurface7::GetPrivateData", sf_GetPrivateData },
        { "IDirectDrawSurface7::FreePrivateData", sf_ok2 }, { "IDirectDrawSurface7::GetUniquenessValue", sf_GetUniquenessValue },
        { "IDirectDrawSurface7::ChangeUniquenessValue", sf_ChangeUniquenessValue },
        { "IDirectDrawSurface7::SetPriority", sf_ok2 }, { "IDirectDrawSurface7::GetPriority", sf_GetPriority },
        { "IDirectDrawSurface7::SetLOD", sf_ok2 }, { "IDirectDrawSurface7::GetLOD", sf_GetLOD }, { 0, 0 } };
    static const win32hle_shim pl[] = {
        { "IDirectDrawPalette7::QueryInterface", hle_com_QueryInterface }, { "IDirectDrawPalette7::AddRef", hle_com_AddRef },
        { "IDirectDrawPalette7::Release", pl_Release }, { "IDirectDrawPalette7::GetCaps", pl_GetCaps },
        { "IDirectDrawPalette7::GetEntries", pl_GetEntries }, { "IDirectDrawPalette7::Initialize", pl_Initialize },
        { "IDirectDrawPalette7::SetEntries", pl_SetEntries }, { 0, 0 } };
    static const win32hle_shim cl[] = {
        { "IDirectDrawClipper7::QueryInterface", hle_com_QueryInterface }, { "IDirectDrawClipper7::AddRef", hle_com_AddRef },
        { "IDirectDrawClipper7::Release", cl_Release }, { "IDirectDrawClipper7::GetClipList", cl_GetClipList },
        { "IDirectDrawClipper7::GetHWnd", cl_GetHWnd }, { "IDirectDrawClipper7::Initialize", cl_Initialize },
        { "IDirectDrawClipper7::IsClipListChanged", cl_IsClipListChanged }, { "IDirectDrawClipper7::SetClipList", cl_SetClipList },
        { "IDirectDrawClipper7::SetHWnd", cl_SetHWnd }, { 0, 0 } };
    static const win32hle_shim gm[] = {
        { "IDirectDrawGammaControl::QueryInterface", hle_com_QueryInterface }, { "IDirectDrawGammaControl::AddRef", hle_com_AddRef },
        { "IDirectDrawGammaControl::Release", hle_com_Release }, { "IDirectDrawGammaControl::GetGammaRamp", gm_GetGammaRamp },
        { "IDirectDrawGammaControl::SetGammaRamp", gm_SetGammaRamp }, { 0, 0 } };
    static const win32hle_shim d3[] = {
        { "IDirect3D7::QueryInterface", d3_QueryInterface }, { "IDirect3D7::AddRef", hle_com_AddRef },
        { "IDirect3D7::Release", d3_Release }, { "IDirect3D7::EnumDevices", d3_EnumDevices },
        { "IDirect3D7::CreateDevice", d3_CreateDevice }, { "IDirect3D7::CreateVertexBuffer", d3_CreateVertexBuffer },
        { "IDirect3D7::EnumZBufferFormats", d3_EnumZBufferFormats },
        { "IDirect3D7::EvictManagedTextures", d3_EvictManagedTextures }, { 0, 0 } };
    static const win32hle_shim dv[] = {
        { "IDirect3DDevice7::QueryInterface", dv_QueryInterface }, { "IDirect3DDevice7::AddRef", hle_com_AddRef },
        { "IDirect3DDevice7::Release", dv_Release }, { "IDirect3DDevice7::GetCaps", dv_GetCaps },
        { "IDirect3DDevice7::EnumTextureFormats", dv_EnumTextureFormats }, { "IDirect3DDevice7::BeginScene", dv_BeginScene },
        { "IDirect3DDevice7::EndScene", dv_EndScene }, { "IDirect3DDevice7::GetDirect3D", dv_GetDirect3D },
        { "IDirect3DDevice7::SetRenderTarget", dv_SetRenderTarget }, { "IDirect3DDevice7::GetRenderTarget", dv_GetRenderTarget },
        { "IDirect3DDevice7::Clear", dv_Clear }, { "IDirect3DDevice7::SetTransform", dv_SetTransform },
        { "IDirect3DDevice7::GetTransform", dv_GetTransform }, { "IDirect3DDevice7::SetViewport", dv_SetViewport },
        { "IDirect3DDevice7::MultiplyTransform", dv_MultiplyTransform }, { "IDirect3DDevice7::GetViewport", dv_GetViewport },
        { "IDirect3DDevice7::SetMaterial", dv_SetMaterial }, { "IDirect3DDevice7::GetMaterial", dv_GetMaterial },
        { "IDirect3DDevice7::SetLight", dv_SetLight }, { "IDirect3DDevice7::GetLight", dv_GetLight },
        { "IDirect3DDevice7::SetRenderState", dv_SetRenderState }, { "IDirect3DDevice7::GetRenderState", dv_GetRenderState },
        { "IDirect3DDevice7::BeginStateBlock", dv_BeginStateBlock }, { "IDirect3DDevice7::EndStateBlock", dv_EndStateBlock },
        { "IDirect3DDevice7::PreLoad", dv_PreLoad }, { "IDirect3DDevice7::DrawPrimitive", dv_DrawPrimitive },
        { "IDirect3DDevice7::DrawIndexedPrimitive", dv_DrawIndexedPrimitive },
        { "IDirect3DDevice7::SetClipStatus", dv_SetClipStatus }, { "IDirect3DDevice7::GetClipStatus", dv_GetClipStatus },
        { "IDirect3DDevice7::DrawPrimitiveStrided", ni_dv_DrawPrimitiveStrided },
        { "IDirect3DDevice7::DrawIndexedPrimitiveStrided", ni_dv_DrawIndexedPrimitiveStrided },
        { "IDirect3DDevice7::DrawPrimitiveVB", dv_DrawPrimitiveVB },
        { "IDirect3DDevice7::DrawIndexedPrimitiveVB", dv_DrawIndexedPrimitiveVB },
        { "IDirect3DDevice7::ComputeSphereVisibility", dv_ComputeSphereVisibility },
        { "IDirect3DDevice7::GetTexture", dv_GetTexture }, { "IDirect3DDevice7::SetTexture", dv_SetTexture },
        { "IDirect3DDevice7::GetTextureStageState", dv_GetTextureStageState },
        { "IDirect3DDevice7::SetTextureStageState", dv_SetTextureStageState },
        { "IDirect3DDevice7::ValidateDevice", dv_ValidateDevice }, { "IDirect3DDevice7::ApplyStateBlock", dv_ok2 },
        { "IDirect3DDevice7::CaptureStateBlock", dv_ok2 }, { "IDirect3DDevice7::DeleteStateBlock", dv_ok2 },
        { "IDirect3DDevice7::CreateStateBlock", dv_CreateStateBlock }, { "IDirect3DDevice7::Load", dv_Load },
        { "IDirect3DDevice7::LightEnable", dv_LightEnable }, { "IDirect3DDevice7::GetLightEnable", dv_GetLightEnable },
        { "IDirect3DDevice7::SetClipPlane", dv_SetClipPlane }, { "IDirect3DDevice7::GetClipPlane", dv_GetClipPlane },
        { "IDirect3DDevice7::GetInfo", dv_GetInfo }, { 0, 0 } };
    static const win32hle_shim vb[] = {
        { "IDirect3DVertexBuffer7::QueryInterface", hle_com_QueryInterface }, { "IDirect3DVertexBuffer7::AddRef", hle_com_AddRef },
        { "IDirect3DVertexBuffer7::Release", vb_Release }, { "IDirect3DVertexBuffer7::Lock", vb_Lock },
        { "IDirect3DVertexBuffer7::Unlock", vb_Unlock }, { "IDirect3DVertexBuffer7::ProcessVertices", ni_vb_ProcessVertices },
        { "IDirect3DVertexBuffer7::GetVertexBufferDesc", vb_GetVertexBufferDesc },
        { "IDirect3DVertexBuffer7::Optimize", vb_Optimize },
        { "IDirect3DVertexBuffer7::ProcessVerticesStrided", ni_vb_ProcessVerticesStrided }, { 0, 0 } };
    g_vt_dd7 = hle_com_vtable(dd), g_vt_sf7 = hle_com_vtable(sf), g_vt_pal7 = hle_com_vtable(pl);
    g_vt_clip7 = hle_com_vtable(cl), g_vt_gamma = hle_com_vtable(gm);
    g_vt_d3d7 = hle_com_vtable(d3), g_vt_dev7 = hle_com_vtable(dv), g_vt_vb7 = hle_com_vtable(vb);
    if (gdi_part()) hle_gdi_touch_hook = gdi_touch, hle_gdi_text_hook = gdi_text;
    g_dd7 = hle_com_new(g_vt_dd7, 12), g_d3d7 = hle_com_new(g_vt_d3d7, 12);
    MEM32(g_dd7 + 4) = 0, MEM32(g_d3d7 + 4) = 0;
}

/* ---- exports ---- */
static void x_DirectDrawCreateEx(void) {                /* (guid, &out, iid, outer) */
    vtables();
    MEM32(g_dd7 + 4)++;
    MEM32(A32(1)) = g_dd7;
    fprintf(stderr, "[dx7] DirectDrawCreateEx -> 0x%08X\n", g_dd7);
    RET(DD_OK, 4);
}
static void x_DirectDrawEnumerateExA(void) {            /* (cb(guid, desc, name, ctx, hmonitor), ctx, flags) */
    static uint32_t desc, name;
    if (!desc) desc = hle_guest_strdup("Primary Display Driver"), name = hle_guest_strdup("display");
    uint32_t a[5] = { 0, desc, name, A32(1), 0 };
    if (A32(0)) hle_call_guest(A32(0), 5, a);
    RET(DD_OK, 3);
}

/* Sleep as win32hle's (kernel32.c), counted for EE_DX7STAT's slow frames: what the presenting
 * thread asked to sleep (the game's render loop sleeps between frames) */
static void x_Sleep(void) {
    uint32_t ms = A32(0);
    double t0 = now_s();
    hle_block_begin();
    if (ms) usleep(ms * 1000u); else sched_yield();
    hle_block_end();
    t_sleep_ms += (now_s() - t0) * 1e3, t_sleep_n++;
    if (ms > t_sleep_max) t_sleep_max = ms;
    RETV(1);
}
/* CreateFontA through win32hle's (gdidc.c), traced with EE_FONTTRACE=1 (height, weight, face).
 * The game builds a table of fixed fonts at start (8..72 px, while still in 640x480) and its menus
 * and dialogs pick from it; they were made for 1024x768. The menus' forms scale with the game's
 * resolution (src/fix/ee.c), so their fonts scale with it too: the start table and every font made while
 * the last mode asked for was a menu's (ee_menu_req), by height/768 (EE_FONT_SCALE=<f> another factor, 0 or
 * 1 off). In-game fonts are made for the resolution already: unchanged. */
#include <execinfo.h>
#include <dlfcn.h>
static double font_scale(void) {
    static double f = -1;
    if (f < 0) {
        extern int ee_menu_h;
        const char *e = getenv("EE_FONT_SCALE");
        f = e && *e ? atof(e) : ee_menu_h > 768 ? ee_menu_h / 768.0 : 1;
        if (f <= 0) f = 1;
    }
    return f;
}
static uint32_t chain_last(const char *name, int n, const uint32_t *args) {
    const char *nm; uint32_t va, last = 0;
    for (int i = 0; hle_shim_at(i, &nm, &va); i++) if (!strcmp(nm, name)) last = va;
    return hle_call_guest(last, n, args);
}
/* Is the font made for a form the game scales itself? Its options dialog (sub_005D1567, sizes there are
 * base * height/768 already; seen with EE_FONTTRACE=1, which prints the host call chain); everything else
 * (main menu, single-player pages, game setup: sub_00522A36, sub_005D15DC, sub_004C3B92) asks for 1024x768 sizes.
 * Also never scaled: fonts from UIFontTable::CreateClosestFont (UI_CLOSEST, controls whose font follows the form,
 * flag +0x155): their size is the form's already. Scaled once more, the game-setup page made Tahoma -44 into -134,
 * UIFontTable kept it under -44, and the in-game options dialog (not in ee_menu_req, so its own fonts are unscaled)
 * got it back for its check box and radio labels: giant, clipped text (player report 17.12., AoC 3600x2338, also
 * the base game), only if the dialog had not been opened in the main menu first. */
static int bt_has(const char *fn) {
    void *bt[16]; int n = backtrace(bt, 16);
    for (int i = 1; i < n; i++) { Dl_info di; if (dladdr(bt[i], &di) && di.dli_sname && !strcmp(di.dli_sname, fn)) return 1; }
    return 0;
}
static int font_from_scaled_form(void) {
#ifdef EE_AOC
    const char *dlg = "sub_005E1E48";                   /* AoC's options dialog (same chain: ... sub_1027AE53 sub_005E1E48 sub_1027B8F1) */
#else
    const char *dlg = "sub_005D1567";
#endif
    void *bt[16]; int n = backtrace(bt, 16);
    for (int i = 1; i < n; i++) {
        Dl_info di;
        if (dladdr(bt[i], &di) && di.dli_sname && !strcmp(di.dli_sname, dlg)) return 1;
    }
    return 0;
}
/* UIFontTable::GetFont(face, style, quality, size) (Low-Level Engine 0x1026F274, AoC 0x1027035A; src/fix overrides it
 * and calls this first, sp = esp at entry) hands out a cached font whose (face, style, quality, size) match, else makes
 * one (CreateFontA height -size). Menus ask for 1024x768 sizes (scaled in x_CreateFontA, cached under the 1024 size);
 * CreateClosestFont (controls whose font follows the form) asks for real sizes. Both met in one cache: at 2560x1440
 * a closest font of real 16 px was handed to the game-setup buttons asking for 1024-size 16 (tiny), at 3600x2338 the
 * double-scaled closest -44 went to the in-game options dialog (giant). CreateClosestFont's requests get style bit
 * 0x80 (the font object keeps it at +0x20 and compares it; CreateFontA reads only bits 0..2: bold, italic,
 * underline), so they only meet each other. EE_FONT_TAG=0: as before. */
void ee_font_request(uint32_t sp) {
    static int on = -1;
    if (on < 0) on = !getenv("EE_FONT_TAG") || atoi(getenv("EE_FONT_TAG")) != 0;
    int closest = bt_has(UI_CLOSEST);
    if (on && closest) MEM32(sp + 8) |= 0x80u;
    static int tr = -1;
    if (tr < 0) tr = getenv("EE_FONTTRACE") != NULL;
    if (tr) fprintf(stderr, "[getfont] size %d style %X quality %X%s menu %d\n", (int)MEM32(sp + 16), MEM32(sp + 8), MEM32(sp + 12),
                    closest ? " (closest)" : "", ee_menu_req);
}
/* EE_VPTRACE=1: every VirtualProtect (address, size, protection, guest caller): where dreXmod/NeoEE patch the exe at run time */
static void x_VirtualProtect(void) {
    uint32_t a[4] = { A32(0), A32(1), A32(2), A32(3) };
    static int tr = -1;
    if (tr < 0) tr = getenv("EE_VPTRACE") != NULL;
    if (tr) fprintf(stderr, "[vprot] t=%u addr=%08X size=%X prot=%X from %08X\n", hle_ticks_ms(), a[0], a[1], a[2], MEM32(g_esp));
    uint32_t r = chain_last("VirtualProtect", 4, a);
    RET(r, 4);
}
/* Experiment (EE_DXM_THREAD=<va>): dreXmod hooks 0x534433 (jmp to its 0x10006460), which starts a thread (its 0x100055F0) that
 * applies its patches (Zoomout, ScenarioHosting, HUDPlayer) and calls the original. The lifted exe has no hook: start the thread here. */
void ee_start_dxm_thread(void) {
    const char *e = getenv("EE_DXM_THREAD");
    if (!e || !*e) return;
    uint32_t va = (uint32_t)strtoul(e, NULL, 16), a[6] = { 0, 0, va, 0, 0, 0 };
    const char *nm; uint32_t sva, last = 0;
    for (int i = 0; hle_shim_at(i, &nm, &sva); i++) if (!strcmp(nm, "CreateThread")) last = sva;
    uint32_t h = last ? hle_call_guest(last, 6, a) : 0;
    fprintf(stderr, "[dxm] thread %08X started: handle %08X\n", va, h);
}
static void x_FreeLibraryAndExitThread(void) {         /* dreXmod's patch thread ends with it: just ExitThread */
    uint32_t a[1] = { A32(1) };
    chain_last("ExitThread", 1, a);
    RET(0, 2);
}
static int g_fonth[4096];                               /* CreateFontA's height by handle (low 12 bits), for traces */
static void x_CreateFontA(void) {
    uint32_t a[14];
    for (int i = 0; i < 14; i++) a[i] = A32(i);
    int h0 = (int)a[0];
    int scaled = 0;
    if (g_menu_mode_seen && ee_menu_req && font_scale() != 1 && h0 && !font_from_scaled_form() && !bt_has(UI_CLOSEST)) {
        a[0] = (uint32_t)(int)(h0 * font_scale() + (h0 < 0 ? -0.5 : 0.5));
        scaled = 1;
    }
    if (!scaled && getenv("EE_TABLE_SCALE") && h0 && bt_has("sub_00537467")) {
        a[0] = (uint32_t)(int)(h0 * atof(getenv("EE_TABLE_SCALE")) + (h0 < 0 ? -0.5 : 0.5));
        scaled = 1;
    }
    uint32_t r = chain_last("CreateFontA", 14, a);
    g_fonth[r & 4095] = (int)a[0];
    static int tr = -1;
    if (tr < 0) tr = getenv("EE_FONTTRACE") != NULL;
    if (tr) {
        fprintf(stderr, "[font] t=%u h=%d (asked %d)%s weight=%d face '%s' (mode %dx%d)\n", hle_ticks_ms(), (int)a[0], h0, scaled ? " scaled" : "",
                (int)a[4], a[13] ? (const char *)hle_ptr(a[13]) : "", g_mode_w, g_mode_h);
        void *bt[14]; int n = backtrace(bt, 14); fprintf(stderr, "[font-bt]");
        for (int k = 1; k < n; k++) { Dl_info di; if (dladdr(bt[k], &di) && di.dli_sname) fprintf(stderr, " %s", di.dli_sname); }
        fprintf(stderr, "\n");
    }
    RET(r, 14);
}
/* EE_FIELDTRACE=1: text metrics the UI asks for (font height, result, host call chain), for the controls' heights */
void ee_host_bt(const char *tag) {
    void *bt[16]; int n = backtrace(bt, 16); fprintf(stderr, "[%s-bt]", tag);
    for (int k = 2; k < n; k++) { Dl_info di; if (dladdr(bt[k], &di) && di.dli_sname) fprintf(stderr, " %s", di.dli_sname); }
    fprintf(stderr, "\n");
}
static int field_trace(void) { static int t = -1; if (t < 0) t = getenv("EE_FIELDTRACE") != NULL; return t; }
static void x_SelectObject(void) {
    uint32_t a[2] = { A32(0), A32(1) };
    uint32_t r = chain_last("SelectObject", 2, a);
    if (field_trace() && g_fonth[a[1] & 4095]) { fprintf(stderr, "[sel] dc %X font %X h %d\n", a[0], a[1], g_fonth[a[1] & 4095]); ee_host_bt("sel"); }
    RET(r, 2);
}
static void x_GetTextMetricsA(void) {
    uint32_t a[2] = { A32(0), A32(1) };
    uint32_t r = chain_last("GetTextMetricsA", 2, a);
    if (field_trace() && a[1]) { fprintf(stderr, "[tm] dc %X height %d asc %d\n", a[0], (int)MEM32(a[1]), (int)MEM32(a[1] + 4)); ee_host_bt("tm"); }
    RET(r, 2);
}
static void x_GetTextExtentPoint32A(void) {
    uint32_t a[4] = { A32(0), A32(1), A32(2), A32(3) };
    uint32_t r = chain_last("GetTextExtentPoint32A", 4, a);
    if (field_trace() && a[3]) { fprintf(stderr, "[te] dc %X '%.*s' -> %dx%d\n", a[0], (int)a[2] > 40 ? 40 : (int)a[2], (const char *)hle_ptr(a[1]), (int)MEM32(a[3]), (int)MEM32(a[3] + 4)); ee_host_bt("te"); }
    RET(r, 4);
}
const win32hle_shim ee_dx7[] = {
    { "GetTextMetricsA",        x_GetTextMetricsA },
    { "SelectObject",           x_SelectObject },
    { "GetTextExtentPoint32A",  x_GetTextExtentPoint32A },
    { "CreateFontA",            x_CreateFontA },
    { "FreeLibraryAndExitThread", x_FreeLibraryAndExitThread },
    { "VirtualProtect",         x_VirtualProtect },
    { "DirectDrawCreateEx",     x_DirectDrawCreateEx },
    { "Sleep",                  x_Sleep },
    { "DirectDrawEnumerateExA", x_DirectDrawEnumerateExA },
    { 0, 0 }
};
