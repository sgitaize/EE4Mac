/*
 * dx7_layer.c - the window's picture through IOSurfaces in a CALayer (macOS),
 * instead of SDL_GL_SwapWindow / NSOpenGLContext flushBuffer (em4-recomp's
 * HLE_GL_LAYER, docs/SPARSAM.md C there: flushBuffer asks the WindowServer
 * synchronously every frame whether the window is ordered in and how opaque
 * it is; +23-28 % fps in Emergency 4).
 *
 * present() (dx7.c) draws into ee_layer_fbo() as it would into framebuffer 0
 * (bottom-up rows: the layer is flipped), then ee_layer_swap() hands the
 * surface to the compositor. Three surfaces rotate, the next one being the
 * first the compositor no longer holds. No VSync wait here: dx7.c paces.
 *
 * Everything outside OpenGL.framework is looked up with dlsym (no new
 * frameworks to link). EE_GL_LAYER=0: the old path (SDL_GL_SwapWindow).
 */
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <SDL.h>
#include <SDL_syswm.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOSurface/IOSurface.h>
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl.h>
#include <OpenGL/glext.h>
#include <OpenGL/CGLIOSurface.h>
#include <objc/runtime.h>
#include <objc/message.h>

#define LAYER_N 4            /* 3: often all held by the compositor at 120 Hz ("[present] all ... held") */
static struct {
    int on, failed, w, h, cur;
    id layer, view;
    double vw, vh;
    IOSurfaceRef surf[LAYER_N];
    GLuint tex[LAYER_N], fbo[LAYER_N];
} g_lay;

static IOSurfaceRef (*p_IOSurfaceCreate)(CFDictionaryRef);
static Boolean (*p_IOSurfaceIsInUse)(IOSurfaceRef);
static CFDictionaryRef (*p_CFDictionaryCreate)(CFAllocatorRef, const void **, const void **, CFIndex, const void *, const void *);
static CFNumberRef (*p_CFNumberCreate)(CFAllocatorRef, CFNumberType, const void *);
static CFStringRef (*p_CFStringCreateWithCString)(CFAllocatorRef, const char *, CFStringEncoding);
static void (*p_CFRelease)(CFTypeRef);
static const void *p_keycb, *p_valcb;
static id (*p_getClass)(const char *);
static SEL (*p_sel)(const char *);
static void *p_msg;
#define MSG(ret, ...) ((ret (*)(id, SEL, ##__VA_ARGS__))p_msg)
#define S(n) p_sel(n)

int ee_layer_wanted(void) {
    static int w = -1;
    if (w < 0) { const char *e = getenv("EE_GL_LAYER"); w = !e || !*e || atoi(e) > 0; }
    return w && !g_lay.failed;
}

static int layer_setup(SDL_Window *w) {
#define SYM(v, n) (*(void **)&v = dlsym(RTLD_DEFAULT, n))
    SYM(p_IOSurfaceCreate, "IOSurfaceCreate"); SYM(p_IOSurfaceIsInUse, "IOSurfaceIsInUse");
    SYM(p_CFDictionaryCreate, "CFDictionaryCreate"); SYM(p_CFNumberCreate, "CFNumberCreate");
    SYM(p_CFStringCreateWithCString, "CFStringCreateWithCString"); SYM(p_CFRelease, "CFRelease");
    p_keycb = dlsym(RTLD_DEFAULT, "kCFTypeDictionaryKeyCallBacks"), p_valcb = dlsym(RTLD_DEFAULT, "kCFTypeDictionaryValueCallBacks");
    SYM(p_getClass, "objc_getClass"); SYM(p_sel, "sel_registerName"); p_msg = dlsym(RTLD_DEFAULT, "objc_msgSend");
#undef SYM
    if (!p_IOSurfaceCreate || !p_IOSurfaceIsInUse || !p_CFDictionaryCreate || !p_CFNumberCreate || !p_CFStringCreateWithCString ||
        !p_CFRelease || !p_keycb || !p_valcb || !p_getClass || !p_sel || !p_msg) return 0;
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(w, &info) || info.subsystem != SDL_SYSWM_COCOA) return 0;
    id win = (id)info.info.cocoa.window;
    id view = MSG(id)(win, S("contentView"));
    if (!view) return 0;
    MSG(void, BOOL)(view, S("setWantsLayer:"), YES);
    id root = MSG(id)(view, S("layer"));
    id lay = MSG(id)(p_getClass("CALayer"), S("layer"));
    if (!root || !lay) return 0;
    MSG(id)(lay, S("retain"));
    MSG(void, BOOL)(lay, S("setOpaque:"), YES);
    /* GL rows run bottom-up, an IOSurface's top-down: flip the layer about its centre */
    struct { CGFloat m[16]; } t = { { 1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } };
    ((void (*)(id, SEL, typeof(t)))p_msg)(lay, S("setTransform:"), t);
    MSG(void, id)(root, S("addSublayer:"), lay);
    /* the context's own surface below the window: never flushed again, it must not cover the layer */
    CGLContextObj cgl = CGLGetCurrentContext();
    GLint order = -1;
    if (cgl) CGLSetParameter(cgl, kCGLCPSurfaceOrder, &order);
    g_lay.layer = lay, g_lay.view = view;
    fprintf(stderr, "[dx7] present: IOSurface layer (EE_GL_LAYER=0: SDL swap)\n");
    return 1;
}

static void layer_surfaces(int w, int h) {
    for (int i = 0; i < LAYER_N; i++) {
        if (g_lay.fbo[i]) glDeleteFramebuffersEXT(1, &g_lay.fbo[i]), glDeleteTextures(1, &g_lay.tex[i]);
        if (g_lay.surf[i]) p_CFRelease(g_lay.surf[i]);
        g_lay.fbo[i] = g_lay.tex[i] = 0, g_lay.surf[i] = NULL;
    }
    int bpe = 4, bpr = (w * 4 + 255) & ~255;             /* Metal wants aligned rows */
    uint32_t pf = 'BGRA';
    const char *kn[5] = { "IOSurfaceWidth", "IOSurfaceHeight", "IOSurfaceBytesPerElement", "IOSurfaceBytesPerRow", "IOSurfacePixelFormat" };
    const void *k[5], *v[5];
    for (int i = 0; i < 5; i++) k[i] = p_CFStringCreateWithCString(NULL, kn[i], 0x08000100 /* UTF-8 */);
    v[0] = p_CFNumberCreate(NULL, kCFNumberIntType, &w), v[1] = p_CFNumberCreate(NULL, kCFNumberIntType, &h);
    v[2] = p_CFNumberCreate(NULL, kCFNumberIntType, &bpe), v[3] = p_CFNumberCreate(NULL, kCFNumberIntType, &bpr);
    v[4] = p_CFNumberCreate(NULL, kCFNumberSInt32Type, &pf);
    CFDictionaryRef d = p_CFDictionaryCreate(NULL, k, v, 5, p_keycb, p_valcb);
    GLint prev_fb = 0, prev_tex = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING_EXT, &prev_fb);
    glGetIntegerv(GL_TEXTURE_BINDING_RECTANGLE_ARB, &prev_tex);
    for (int i = 0; i < LAYER_N; i++) {
        g_lay.surf[i] = p_IOSurfaceCreate(d);
        if (!g_lay.surf[i]) { g_lay.failed = 1; break; }
        glGenTextures(1, &g_lay.tex[i]);
        glBindTexture(GL_TEXTURE_RECTANGLE_ARB, g_lay.tex[i]);
        CGLTexImageIOSurface2D(CGLGetCurrentContext(), GL_TEXTURE_RECTANGLE_ARB, GL_RGBA8, w, h, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, g_lay.surf[i], 0);
        glGenFramebuffersEXT(1, &g_lay.fbo[i]);
        glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, g_lay.fbo[i]);
        glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_RECTANGLE_ARB, g_lay.tex[i], 0);
        if (glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) != GL_FRAMEBUFFER_COMPLETE_EXT) g_lay.failed = 1;
    }
    glBindTexture(GL_TEXTURE_RECTANGLE_ARB, (GLuint)prev_tex);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, (GLuint)prev_fb);
    p_CFRelease(d);
    for (int i = 0; i < 5; i++) p_CFRelease(k[i]), p_CFRelease(v[i]);
    g_lay.w = w, g_lay.h = h, g_lay.cur = 0;
    if (g_lay.failed) fprintf(stderr, "[dx7] IOSurface framebuffer incomplete: presenting through SDL again\n");
}

/* the FBO that stands for the window's framebuffer this frame (0: none, use SDL's) */
GLuint ee_layer_fbo(SDL_Window *w, int dw, int dh) {
    if (!ee_layer_wanted() || !w || dw <= 0 || dh <= 0) return 0;
    if (!g_lay.on) {
        if (!layer_setup(w)) { g_lay.failed = 1; fprintf(stderr, "[dx7] IOSurface layer: setup failed, SDL swap\n"); return 0; }
        g_lay.on = 1;
    }
    if (dw != g_lay.w || dh != g_lay.h) layer_surfaces(dw, dh);
    return g_lay.failed ? 0 : g_lay.fbo[g_lay.cur];
}

/* show what was drawn into ee_layer_fbo(); 0: the layer is not in use (swap through SDL) */
int ee_layer_swap(void) {
    if (!g_lay.on || g_lay.failed) return 0;
    /* opaque: alpha 1 everywhere (the CALayer would show the picture's alpha) */
    GLint cur = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING_EXT, &cur);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, g_lay.fbo[g_lay.cur]);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, (GLuint)cur);
    glFlush();
    struct CGRect { CGFloat x, y, w, h; } b = ((struct CGRect (*)(id, SEL))p_msg)(g_lay.view, S("bounds"));
    id tr = p_getClass("CATransaction");
    MSG(void)(tr, S("begin"));
    MSG(void, BOOL)(tr, S("setDisableActions:"), YES);
    if (b.w != g_lay.vw || b.h != g_lay.vh) {
        ((void (*)(id, SEL, struct CGRect))p_msg)(g_lay.layer, S("setBounds:"), (struct CGRect){ 0, 0, b.w, b.h });
        ((void (*)(id, SEL, CGPoint))p_msg)(g_lay.layer, S("setPosition:"), (CGPoint){ b.x + b.w / 2, b.y + b.h / 2 });
        g_lay.vw = b.w, g_lay.vh = b.h;
        CGLContextObj cgl = CGLGetCurrentContext();      /* a full-screen switch may hand the context a new drawable */
        GLint order = -1;
        if (cgl) CGLSetParameter(cgl, kCGLCPSurfaceOrder, &order);
    }
    MSG(void, id)(g_lay.layer, S("setContents:"), (id)g_lay.surf[g_lay.cur]);
    MSG(void)(tr, S("commit"));
    /* EE_WINSHOT=file.ppm: what the compositor shows of our own window (CGWindowListCreateImage on
     * its window number only), every 5 s: checks the layer path end to end */
    static const char *ws = (const char *)1;
    static uint32_t last_ws;
    if (ws == (const char *)1) ws = getenv("EE_WINSHOT");
    if (ws && SDL_GetTicks() - last_ws >= 5000) {
        last_ws = SDL_GetTicks();
        typedef void *CGImg;
        typedef struct { double x, y, w, h; } R;
        static CGImg (*mk)(R, uint32_t, uint32_t, uint32_t);
        static size_t (*gw)(CGImg), (*gh)(CGImg), (*gbpr)(CGImg);
        static void *(*gdp)(CGImg), *(*cpd)(void *);
        static const uint8_t *(*bp)(void *);
        if (!mk) mk = dlsym(RTLD_DEFAULT, "CGWindowListCreateImage"), gw = dlsym(RTLD_DEFAULT, "CGImageGetWidth"),
                 gh = dlsym(RTLD_DEFAULT, "CGImageGetHeight"), gbpr = dlsym(RTLD_DEFAULT, "CGImageGetBytesPerRow"),
                 gdp = dlsym(RTLD_DEFAULT, "CGImageGetDataProvider"), cpd = dlsym(RTLD_DEFAULT, "CGDataProviderCopyData"),
                 bp = dlsym(RTLD_DEFAULT, "CFDataGetBytePtr");
        id win = MSG(id)(g_lay.view, S("window"));
        long num = win ? MSG(long)(win, S("windowNumber")) : 0;
        CGImg img = mk && gw && cpd && bp && num ? mk((R){ INFINITY, INFINITY, 0, 0 } /* CGRectNull */, 8 /* IncludingWindow */, (uint32_t)num, 1) : NULL;
        if (!img) fprintf(stderr, "[dx7] winshot: no image (window %ld)\n", num);
        else {
            void *data = cpd(gdp(img));
            size_t iw = gw(img), ih = gh(img), bpr = gbpr(img);
            const uint8_t *px = bp(data);
            FILE *f = fopen(ws, "wb");
            if (f) {
                fprintf(f, "P6\n%zu %zu\n255\n", iw, ih);
                for (size_t y = 0; y < ih; y++) for (size_t x = 0; x < iw; x++) {
                    const uint8_t *q = px + y * bpr + x * 4;
                    uint8_t rgb[3] = { q[2], q[1], q[0] };
                    fwrite(rgb, 1, 3, f);
                }
                fclose(f);
                fprintf(stderr, "[dx7] winshot %zux%zu -> %s\n", iw, ih, ws);
            }
            p_CFRelease(data), p_CFRelease(img);
        }
    }
    int n = (g_lay.cur + 1) % LAYER_N;                   /* the next surface the compositor no longer holds */
    int k;
    for (k = 0; k < LAYER_N - 1 && p_IOSurfaceIsInUse(g_lay.surf[n]); k++) n = (n + 1) % LAYER_N;
    if (k == LAYER_N - 1 && p_IOSurfaceIsInUse(g_lay.surf[n])) {   /* every surface still held: the next frame is drawn into one on screen */
        static uint32_t said, cnt;
        cnt++;
        if (SDL_GetTicks() - said >= 5000) { fprintf(stderr, "[present] all %d IOSurfaces still held by the compositor, %u times\n", LAYER_N, cnt); said = SDL_GetTicks(), cnt = 0; }
    }
    g_lay.cur = n;
    return 1;
}
