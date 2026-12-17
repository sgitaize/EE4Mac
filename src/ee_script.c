/*
 * ee_script.c - scripted input for runs nobody watches (EE_SCRIPT=file).
 * One command a line, run in order on the game's thread from the pump hook:
 *
 *   wait <ms>        pause
 *   base <w> <h>     from here on, move's x,y are in a w x h grid (the screen the coordinates were
 *                    measured on), converted to the game's real resolution (r_xres x r_yres)
 *   move <x> <y> [anchor]
 *                    put the cursor at x,y (game pixels, or base grid): Empire Earth's cursor is
 *                    steered there (ee_cursor), else DirectInput gets a
 *                    jump to the corner and back out, the window WM_MOUSEMOVE. With a base the
 *                    anchor says how the point follows the real size: scale (proportional, default),
 *                    center (offset from the middle of the screen stays in pixels), topleft,
 *                    topright, bottomleft, bottomright (offset from that corner stays in pixels),
 *                    centertop / centerbottom (x from the centre, y from that edge),
 *                    left / right (x from that edge, y proportional)
 *   rel <dx> <dy>    DirectInput motion only, as one event
 *   pointer <x> <y>  pretend the Mac's pointer is at window point x,y: the cursor follows it as
 *                    it does the player's (ee_mouse_follow), also while the script runs; -1 -1 off
 *   lockinput on|off the player's real mouse and keyboard are dropped while on; off at script end
 *   down | up        left button
 *   click            down, 120 ms, up
 *   rclick           the right button, the same
 *   key <dik>        a key (DIK code, hex) down, 120 ms, up
 *   type <text>      the text as keys (DirectInput state + WM_KEYDOWN, i.e. what a real key press does; US layout: letters, digits, space, . : - _ /,
 *                    capitals and : _ with Shift), 80 ms down + 80 ms up each; "\n" in the text = Enter
 *   log <text>       a line on stderr
 *   waitlog <text> [timeout_ms]
 *                    wait until a line containing <text> (case-insensitive) shows up in the
 *                    game's logfile.txt ($EE_USER, default ~/Library/Application Support/
 *                    EE4Mac/ee or /aoc; CR line ends), read incrementally from the offset at start,
 *                    polled at most every 200 ms. On timeout (default 600000) a line on
 *                    stderr and on with the script. The text may be several words.
 *   keyuntil <dik> <interval_ms> <text> [timeout_ms]
 *                    press the key every interval until a logfile.txt line holds <text>
 *                    (Esc through the start videos until the first "Loading gamma ramp"; the log is
 *                    checked before each press, on the game's own thread, so no press follows the line)
 *   shot <abs.ppm>   save the next presented game frame as PPM (dx7.c writes it)
 *   mark <name>      "[script] mark <name> t=<s since script start>" on stderr, for timing
 *   quit             end the process
 *
 * '#' starts a comment.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <sys/stat.h>
#include "win32hle.h"
void ee_dx7_request_shot(const char *path);
void ee_dx7_shot_pending(void);

/* EE_SCRIPT_NOWM: DirectInput only, no window messages (which one the game reads) */
static int g_nowm;
#define hle_input_mouse(m, x, y) do { if (!g_nowm) hle_input_mouse(m, x, y); } while (0)

#define WM_MOUSEMOVE   0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP   0x0202
#define WM_RBUTTONDOWN 0x0204
#define WM_RBUTTONUP   0x0205

static char **g_lines;
static int g_n, g_at;
static uint32_t g_next;
static int g_x, g_y, g_buttons;
static int g_base_w, g_base_h, g_done;
static int g_ku_dik = -1;                 /* keyuntil: the key being pressed while waiting, -1 none */
static uint32_t g_ku_next, g_ku_interval;

/* base grid point -> game pixels, by anchor */
static void base_to_game(int x, int y, const char *anchor, int *ox, int *oy) {
    int W, H;
    *ox = x, *oy = y;
    if (g_base_w <= 0 || g_base_h <= 0) return;
    if (!hle_screen_game_size(&W, &H)) {
        fprintf(stderr, "[script] base: game size not known yet, move taken as is\n");
        return;
    }
    int sx = (int)((long long)x * W / g_base_w), sy = (int)((long long)y * H / g_base_h);   /* scale */
    int cx = W / 2 + (x - g_base_w / 2), cy = H / 2 + (y - g_base_h / 2);
    int rx = W - (g_base_w - x), by = H - (g_base_h - y);
    if (!anchor[0] || !strcmp(anchor, "scale")) *ox = sx, *oy = sy;
    else if (!strcmp(anchor, "center")) *ox = cx, *oy = cy;
    else if (!strcmp(anchor, "topleft")) *ox = x, *oy = y;
    else if (!strcmp(anchor, "topright")) *ox = rx, *oy = y;
    else if (!strcmp(anchor, "bottomleft")) *ox = x, *oy = by;
    else if (!strcmp(anchor, "bottomright")) *ox = rx, *oy = by;
    else if (!strcmp(anchor, "centertop")) *ox = cx, *oy = y;
    else if (!strcmp(anchor, "centerbottom")) *ox = cx, *oy = by;
    else if (!strcmp(anchor, "left")) *ox = x, *oy = sy;
    else if (!strcmp(anchor, "right")) *ox = rx, *oy = sy;
    else fprintf(stderr, "[script] unknown anchor '%s', scale taken\n", anchor), *ox = sx, *oy = sy;
    if (*ox < 0) *ox = 0;
    if (*oy < 0) *oy = 0;
    if (*ox >= W) *ox = W - 1;
    if (*oy >= H) *oy = H - 1;
}
static int g_release_key = -1, g_release_buttons = -1, g_pending_move, g_steer;

/* Empire Earth's cursor (the object ee_cursor_obj points to, main.c: x, y at +4/+8 in screen
 * pixels). Its motion is the mouse's / the smallest move it has seen, 4
 * mickeys a pixel once that is 1: a move primes it with a 1 and steers. */
extern const uint32_t ee_cursor_obj;
static int ee_cursor(float *x, float *y) {
    uint32_t o = MEM32(ee_cursor_obj);
    if (!o) return 0;
    if (x) *x = *(float *)hle_ptr(o + 4), *y = *(float *)hle_ptr(o + 8);
    else hle_dinput_inject_mouse(1, 1, g_buttons);
    return 1;
}

/* The player's mouse (dinput8.c's hook, main.c): Empire Earth's cursor follows the
 * Mac's pointer 1:1, the motion being the distance to it in mickeys. What was
 * handed out since the cursor last moved is on its way (GetDeviceData and
 * GetDeviceState both read before the game moves it) and not given twice; a
 * first 1 makes that the smallest move. Off while a script runs. */
int ee_dx7_to_game(int x, int y, float *gx, float *gy);
static int g_ptr_x = -1, g_ptr_y = -1;                 /* the script's pointer */
int ee_mouse_follow(int x, int y, int *dx, int *dy) {
    static float lx = -1, ly = -1;
    static int gx, gy, primed;
    float tx, ty, cx, cy;
    if (g_ptr_x >= 0) x = g_ptr_x, y = g_ptr_y;
    else if (g_at < g_n) return 0;
    if (!ee_cursor(&cx, &cy) || !ee_dx7_to_game(x, y, &tx, &ty)) return 0;
    {   /* at an edge a little beyond it (the game holds its cursor there, as a mouse pushed against it) */
        uint32_t o = MEM32(ee_cursor_obj);
        float bw = *(float *)hle_ptr(o + 0x1C), bh = *(float *)hle_ptr(o + 0x14);
        if (tx <= 0) tx = -2;
        else if (bw > 0 && tx >= bw - 1) tx = bw + 2;
        if (ty <= 0) ty = -2;
        else if (bh > 0 && ty >= bh - 1) ty = bh + 2;
    }
    if (!primed) { primed = 1, lx = cx, ly = cy, gx = gy = 0; *dx = *dy = 1; return 1; }
    if (cx != lx || cy != ly) lx = cx, ly = cy, gx = gy = 0;
    int ex = (int)lroundf((tx - cx) * 4.0f), ey = (int)lroundf((ty - cy) * 4.0f);
    *dx = ex - gx, *dy = ey - gy;
    gx = ex, gy = ey;
    return 1;
}

/* ---- type: ASCII -> DIK (+ Shift) ---- */
static char *g_type;
static int g_type_i, g_type_phase, g_type_dik, g_type_shift, g_type_vk;
/* the Windows virtual key for a character, as screen.c's SDL path would send it (WM_KEYDOWN -> TranslateMessage -> WM_CHAR) */
static int vk_of(int c) {
    if (c >= 'a' && c <= 'z') return c - 32;
    if (c >= 'A' && c <= 'Z') return c;
    if (c >= '0' && c <= '9') return c;
    switch (c) {
    case ' ': return 0x20;
    case '.': return 0xBE;
    case ',': return 0xBC;
    case '-': case '_': return 0xBD;
    case ':': return 0xBA;
    case '/': return 0xBF;
    case '\n': return 0x0D;
    default: return 0;
    }
}
static int dik_of(int c, int *shift) {
    static const char *r1 = "qwertyuiop", *r2 = "asdfghjkl", *r3 = "zxcvbnm";
    static const int b1 = 0x10, b2 = 0x1E, b3 = 0x2C;
    const char *p;
    *shift = 0;
    if (c >= 'A' && c <= 'Z') { *shift = 1; c += 32; }
    if (c >= 'a' && c <= 'z') {
        if ((p = strchr(r1, c))) return b1 + (int)(p - r1);
        if ((p = strchr(r2, c))) return b2 + (int)(p - r2);
        p = strchr(r3, c); return b3 + (int)(p - r3);
    }
    if (c >= '1' && c <= '9') return 0x02 + c - '1';
    switch (c) {
    case '0': return 0x0B;
    case ' ': return 0x39;
    case '.': return 0x34;
    case ',': return 0x33;
    case '-': return 0x0C;
    case '_': *shift = 1; return 0x0C;
    case ':': *shift = 1; return 0x27;
    case '/': return 0x35;
    case '\n': return 0x1C;
    default: return 0;
    }
}

static double t_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}
static double g_t0;

/* ---- waitlog: tail logfile.txt ---- */
static char g_logpath[1024];
static off_t g_logpos = -1;            /* bytes consumed so far */
static char g_pend[1024];              /* unfinished last line */
static size_t g_pend_n;
static int g_waiting;
static char g_needle[256];
static uint32_t g_wait_deadline, g_wait_poll;

static int line_has(const char *l) { return strcasestr(l, g_needle) != NULL; }

/* read what was appended since the last call; 1 when a complete line holds the needle */
static int log_poll(void) {
    struct stat st;
    if (stat(g_logpath, &st) != 0) return 0;
    if (g_logpos < 0) g_logpos = 0;
    if (st.st_size < g_logpos) g_logpos = 0, g_pend_n = 0;     /* game restarted the file */
    if (st.st_size == g_logpos) return 0;
    FILE *f = fopen(g_logpath, "rb");
    if (!f) return 0;
    fseeko(f, g_logpos, SEEK_SET);
    char buf[4096];
    size_t n;
    int hit = 0;
    off_t base = g_logpos;
    while (!hit && (n = fread(buf, 1, sizeof buf, f)) > 0) {
        for (size_t i = 0; i < n && !hit; i++) {
            char c = buf[i];
            if (c == '\r' || c == '\n') {
                g_pend[g_pend_n] = 0;
                if (g_pend_n && line_has(g_pend)) hit = 1;
                g_pend_n = 0;
            } else if (g_pend_n < sizeof g_pend - 1) g_pend[g_pend_n++] = c;
            g_logpos = base + (off_t)i + 1;      /* a hit leaves the rest for the next waitlog */
        }
        base += (off_t)n;
        if (!hit) g_logpos = base;
    }
    fclose(f);
    return hit;
}

static uint32_t g_shot_due;
static void step(void) {
    uint32_t now = hle_ticks_ms();
    if (g_shot_due && (int32_t)(now - g_shot_due) >= 0) g_shot_due = 0, ee_dx7_shot_pending();   /* nothing presented: the picture as it is */
    if (now < g_next) return;
    if (g_waiting) {
        if (g_ku_dik >= 0 && g_release_key >= 0) { hle_dinput_inject_key(g_release_key, 0); g_release_key = -1; }
        if ((int32_t)(now - g_wait_poll) < 0) return;
        g_wait_poll = now + 200;
        if (log_poll()) { fprintf(stderr, "[script] waitlog hit: %s (t=%.1f)\n", g_needle, t_now() - g_t0); g_waiting = 0; g_ku_dik = -1; }
        else if ((int32_t)(now - g_wait_deadline) >= 0) {
            fprintf(stderr, "[script] waitlog TIMEOUT: %s (t=%.1f)\n", g_needle, t_now() - g_t0);
            g_waiting = 0, g_ku_dik = -1;
        } else {
            if (g_ku_dik >= 0 && (int32_t)(now - g_ku_next) >= 0) {
                hle_dinput_inject_key(g_ku_dik, 1);
                g_release_key = g_ku_dik;
                g_ku_next = now + g_ku_interval;
                g_next = now + 120;
                g_wait_poll = now;
            }
            return;
        }
    }
    if (g_type) {
        if (g_type_phase == 0) {
            int c = (unsigned char)g_type[g_type_i];
            if (c == '\\' && g_type[g_type_i + 1] == 'n') c = '\n', g_type_i++;
            if (!c) { free(g_type); g_type = NULL; g_next = now + 100; return; }
            g_type_dik = dik_of(c, &g_type_shift);
            g_type_vk = vk_of(c);
            if (g_type_dik) {
                if (g_type_shift) { hle_dinput_inject_key(0x2A, 1); hle_input_key(1, 0xA0, 0x2A); }
                hle_dinput_inject_key(g_type_dik, 1);
                if (g_type_vk) hle_input_key(1, (uint32_t)g_type_vk, (uint32_t)g_type_dik);
            }
            g_type_phase = 1, g_next = now + 80;
        } else {
            if (g_type_dik) {
                if (g_type_vk) hle_input_key(0, (uint32_t)g_type_vk, (uint32_t)g_type_dik);
                hle_dinput_inject_key(g_type_dik, 0);
                if (g_type_shift) { hle_input_key(0, 0xA0, 0x2A); hle_dinput_inject_key(0x2A, 0); }
            }
            g_type_i++, g_type_phase = 0, g_next = now + 80;
        }
        return;
    }
    static uint32_t since;
    if (!hle_dinput_inject_pending()) since = 0;
    if (hle_dinput_inject_pending()) {                   /* motion comes out in steps, as it is read */
        if (!since) since = now;
        if (now - since < 600) { g_next = now + 20; return; }
        hle_dinput_inject_drop(), g_steer = 0;           /* nobody reads it (a GDI window's modal loop): window messages only */
        hle_input_mouse(WM_MOUSEMOVE, g_x, g_y);
        since = 0;
        return;
    }
    if (g_steer) {
        float cx, cy;
        ee_cursor(&cx, &cy);
        int ex = (int)((g_x - cx) * 4.0f), ey = (int)((g_y - cy) * 4.0f);
        if ((!ex && !ey) || !--g_steer) {
            if (ex || ey) fprintf(stderr, "[script] move: cursor stopped at %.1f %.1f, not %d %d\n", cx, cy, g_x, g_y);
            g_steer = 0;
            hle_input_mouse(WM_MOUSEMOVE, g_x, g_y);
            g_next = now + 100;
            return;
        }
        hle_dinput_inject_mouse(ex, ey, g_buttons);
        return;
    }
    if (g_pending_move) {
        g_pending_move = 0;
        hle_dinput_inject_mouse(g_x, g_y, g_buttons);
        hle_input_mouse(WM_MOUSEMOVE, g_x, g_y);
        g_next = now + 100;
        return;
    }
    if (g_release_key >= 0) { hle_dinput_inject_key(g_release_key, 0); g_release_key = -1; }
    if (g_release_buttons >= 0) {
        int was = g_buttons;
        g_buttons = g_release_buttons, g_release_buttons = -1;
        hle_dinput_inject_mouse(0, 0, g_buttons);
        if ((was & 1) && !(g_buttons & 1)) hle_input_mouse(WM_LBUTTONUP, g_x, g_y);
        if ((was & 2) && !(g_buttons & 2)) hle_input_mouse(WM_RBUTTONUP, g_x, g_y);
    }
    while (g_at < g_n) {
        char cmd[16] = "", rest[256] = "";
        const char *l = g_lines[g_at++];
        if (sscanf(l, "%15s %255[^\n]", cmd, rest) < 1 || cmd[0] == '#') continue;
        if (!strcmp(cmd, "wait")) { g_next = now + (uint32_t)atoi(rest); return; }
        if (!strcmp(cmd, "move")) {
            int x = 0, y = 0;
            char anchor[32] = "";
            sscanf(rest, "%d %d %31s", &x, &y, anchor);
            base_to_game(x, y, anchor, &x, &y);
            g_x = x, g_y = y;
            if (ee_cursor(NULL, NULL)) g_steer = 4;                   /* steered onto it (Empire Earth's own cursor) */
            else {
                hle_dinput_inject_mouse(-4000, -4000, g_buttons);      /* to the corner, wherever the game had it (dinput8.c hands it out in steps) */
                g_pending_move = 1;                                    /* then out, on a later read */
            }
            g_next = now + 100;
            return;
        }
        if (!strcmp(cmd, "rel")) {
            int dx = 0, dy = 0;
            sscanf(rest, "%d %d", &dx, &dy);
            hle_dinput_inject_mouse(dx, dy, g_buttons);
            g_next = now + 30;
            return;
        }
        if (!strcmp(cmd, "pointer")) {
            float gx = -1, gy = -1;
            sscanf(rest, "%d %d", &g_ptr_x, &g_ptr_y);
            ee_dx7_to_game(g_ptr_x, g_ptr_y, &gx, &gy);
            fprintf(stderr, "[script] pointer %d %d = game %.1f %.1f\n", g_ptr_x, g_ptr_y, gx, gy);
            continue;
        }
        if (!strcmp(cmd, "where")) {                         /* Empire Earth's cursor object */
            uint32_t o = MEM32(ee_cursor_obj);
            if (o) {
                float *f = hle_ptr(o);
                fprintf(stderr, "[script] where: 4=%g 8=%g 14=%g 18=%g 1c=%g 20=%g 88=%g 8c=%d 90=%d\n", f[1], f[2], f[5], f[6], f[7], f[8],
                        f[0x88 / 4], (int)MEM32(o + 0x8C), (int)MEM32(o + 0x90));
            }
            continue;
        }
        if (!strcmp(cmd, "base")) { g_base_w = atoi(rest); const char *sp = strchr(rest, ' '); g_base_h = sp ? atoi(sp) : 0; continue; }
        if (!strcmp(cmd, "lockinput")) {
            hle_input_locked = !strncmp(rest, "on", 2) || rest[0] == '1';
            fprintf(stderr, "[script] input %s t=%.1f\n", hle_input_locked ? "locked" : "free", t_now() - g_t0);
            continue;
        }
        if (!strcmp(cmd, "down")) { g_buttons |= 1; hle_dinput_inject_mouse(0, 0, g_buttons); hle_input_mouse(WM_LBUTTONDOWN, g_x, g_y); continue; }
        if (!strcmp(cmd, "up")) { g_buttons &= ~1; hle_dinput_inject_mouse(0, 0, g_buttons); hle_input_mouse(WM_LBUTTONUP, g_x, g_y); continue; }
        if (!strcmp(cmd, "click") || !strcmp(cmd, "rclick")) {
            int bit = cmd[0] == 'r' ? 2 : 1;
            g_release_buttons = g_buttons;
            g_buttons |= bit;
            hle_dinput_inject_mouse(0, 0, g_buttons);
            hle_input_mouse(bit == 1 ? WM_LBUTTONDOWN : WM_RBUTTONDOWN, g_x, g_y);
            g_next = now + 120;
            return;
        }
        if (!strcmp(cmd, "keydown") || !strcmp(cmd, "keyup")) {   /* hold a key (DIK, hex) until keyup */
            hle_dinput_inject_key((int)strtol(rest, NULL, 16), cmd[3] == 'd');
            continue;
        }
        if (!strcmp(cmd, "key")) {
            int dik = (int)strtol(rest, NULL, 16);
            hle_dinput_inject_key(dik, 1);
            g_release_key = dik;
            g_next = now + 120;
            return;
        }
        if (!strcmp(cmd, "type")) {
            char *e = rest + strlen(rest);
            while (e > rest && (e[-1] == '\r' || e[-1] == '\n')) *--e = 0;     /* spaces inside/at the end belong to the text */
            free(g_type);
            g_type = strdup(rest), g_type_i = 0, g_type_phase = 0;
            g_next = now;
            return;
        }
        if (!strcmp(cmd, "log")) { fprintf(stderr, "[script] %s\n", rest); continue; }
        if (!strcmp(cmd, "waitlog")) {
            char *e = rest + strlen(rest);
            while (e > rest && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
            long tmo = 600000;
            char *sp = strrchr(rest, ' ');                       /* optional trailing number = timeout */
            if (sp && sp[1] && strspn(sp + 1, "0123456789") == strlen(sp + 1)) { tmo = atol(sp + 1); *sp = 0; }
            snprintf(g_needle, sizeof g_needle, "%s", rest);
            if (g_logpos < 0) g_logpos = 0;
            g_waiting = 1;
            g_wait_poll = now;
            g_wait_deadline = now + (uint32_t)tmo;
            fprintf(stderr, "[script] waitlog '%s' (timeout %ld ms) t=%.1f\n", g_needle, tmo, t_now() - g_t0);
            return;
        }
        if (!strcmp(cmd, "keyuntil")) {
            int dik = 0, iv = 1000;
            char text[256] = "";
            long tmo = 600000;
            int n = sscanf(rest, "%x %d %255[^\n]", &dik, &iv, text);
            if (n < 3) { fprintf(stderr, "[script] keyuntil: <dik> <interval_ms> <text> [timeout_ms]\n"); continue; }
            char *e = text + strlen(text);
            while (e > text && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
            char *sp = strrchr(text, ' ');
            if (sp && sp[1] && strspn(sp + 1, "0123456789") == strlen(sp + 1)) { tmo = atol(sp + 1); *sp = 0; }
            snprintf(g_needle, sizeof g_needle, "%s", text);
            if (g_logpos < 0) g_logpos = 0;
            g_ku_dik = dik, g_ku_interval = (uint32_t)(iv > 200 ? iv : 200), g_ku_next = now;
            g_waiting = 1, g_wait_poll = now, g_wait_deadline = now + (uint32_t)tmo;
            fprintf(stderr, "[script] keyuntil %02X every %d ms until '%s' (timeout %ld ms) t=%.1f\n", dik, iv, g_needle, tmo, t_now() - g_t0);
            return;
        }
        if (!strcmp(cmd, "shot")) { char *e = rest + strlen(rest); while (e > rest && (e[-1] == '\r' || e[-1] == ' ')) *--e = 0; ee_dx7_request_shot(rest); g_shot_due = now + 500; g_next = now + 300; return; }
        if (!strcmp(cmd, "mark")) { char *e = rest + strlen(rest); while (e > rest && (e[-1] == '\r' || e[-1] == ' ')) *--e = 0; fprintf(stderr, "[script] mark %s t=%.1f\n", rest, t_now() - g_t0); continue; }
        if (!strcmp(cmd, "quit")) { fprintf(stderr, "[script] quit\n"); exit(0); }
        fprintf(stderr, "[script] unknown: %s\n", l);
    }
    if (!g_done) {                                       /* the script ran out: the player has the input back */
        g_done = 1;
        if (hle_input_locked) fprintf(stderr, "[script] end, input free t=%.1f\n", t_now() - g_t0);
        hle_input_locked = 0;
    }
}

static void (*g_inner)(void);
static void pump(void) {
    if (g_inner) g_inner();
    step();
}

/* Load the script and run it from the pump hook, after the host's own
 * (screen.c's), which is installed first. */
void ee_script_start(const char *path, void (*inner_pump)(void)) {
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); return; }
    char line[512];
    while (fgets(line, sizeof line, f)) {
        g_lines = realloc(g_lines, sizeof *g_lines * (size_t)(g_n + 1));
        g_lines[g_n++] = strdup(line);
    }
    fclose(f);
    g_inner = inner_pump;
    g_t0 = t_now();
    {   /* start offset of logfile.txt: lines already there do not count */
        const char *u = getenv("EE_USER"), *h = getenv("HOME");
        if (u && *u) snprintf(g_logpath, sizeof g_logpath, "%s/logfile.txt", u);
#ifdef EE_AOC
        else snprintf(g_logpath, sizeof g_logpath, "%s/Library/Application Support/EE4Mac/aoc/logfile.txt", h ? h : ".");
#else
        else snprintf(g_logpath, sizeof g_logpath, "%s/Library/Application Support/EE4Mac/ee/logfile.txt", h ? h : ".");
#endif
        struct stat st;
        g_logpos = stat(g_logpath, &st) == 0 ? st.st_size : 0;
    }
    g_nowm = getenv("EE_SCRIPT_NOWM") != NULL;
    hle_set_pump_hook(pump);
    fprintf(stderr, "[script] %s: %d lines\n", path, g_n);
}
