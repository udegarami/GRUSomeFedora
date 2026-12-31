// SPDX-License-Identifier: GPL-3.0-or-later
/* grus-back: Android-like back gesture for Phosh.
 *
 * Swipe inwards from the left or right screen edge: an arrow bubble follows the finger; let go once it has turned solid
 * and the app in front gets a "back" key. Move the finger back to the edge to cancel.
 *
 * Two narrow, invisible layer-shell surfaces catch touches at the edges (between top bar and home bar, only while an app
 * is in front); the key goes out through a virtual keyboard.
 * What happens, as on Android: an open on-screen keyboard is put away; else the app gets the key; if nothing on the screen
 * changes after that, the app had nothing to go back to and the home page comes up (Phosh with packages/phosh listens
 * to the HomePage key).
 * A second swipe within AGAIN ms closes the app that was left this way, as its X does; if it doesn't go away it has a
 * question ("save?") and comes back to the front.
 * Which key: /etc/grus/back-keys, "PATTERN KEY [MS]" per line (shell pattern on the app id, KEY = back | escape | home |
 * none, MS = how long the app has to react before the home page comes up, 0 = never), first match wins.
 * Swipe downwards along the same edges: the shell's pull-down panel (notifications, quick settings) opens, within reach
 * of the thumb; it gets the shell's key for that (Super+V).
 * The user's choice: ~/.config/grus/back, lines "sensitivity low|middle|high" (width of the edge strips and how far the
 * finger has to travel for Back) and "panel on|off" (the swipe down); read again whenever the file changes.
 * With -v: says what it does, and takes a mouse in place of the finger for swipes along the edge (for tests without a
 * touch screen; a mouse is lost to the app once it leaves the strip, a finger is not).
 */
#define _GNU_SOURCE
#include <cairo.h>
#include <errno.h>
#include <fnmatch.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <systemd/sd-bus.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>
#include "layer-shell.h"
#include "screencopy.h"
#include "toplevel.h"
#include "virtual-keyboard.h"

#define EDGE 14     /* width of the touch strip, logical pixels ("middle") */
#define BUBBLE 56   /* size of the arrow's surface */
#define COMMIT 44   /* finger travel that counts as "back" ("middle") */
#define HOMEBAR 15   /* Phosh's bar at the bottom */
#define CONF "/etc/grus/back-keys"
#define GO_HOME -1  /* instead of a key */
#define PANEL 64    /* finger travel downwards along the edge that opens the pull-down panel */
#define AGAIN 3000  /* ms, for the second swipe */
#define CLOSING 2000 /* ms, for the app to go away */

struct app { struct wl_list link; struct zwlr_foreign_toplevel_handle_v1 *h; char *id; bool active, next_active, full, next_full; };
struct buf { struct wl_buffer *b; void *data; size_t size; bool busy; };
struct side {
	bool right, ready;
	struct wl_surface *s; struct zwlr_layer_surface_v1 *ls; int w, h;
	struct wl_surface *bs; struct wl_subsurface *sub; struct buf strip;
};

static struct wl_display *dpy;
static struct wl_compositor *comp;
static struct wl_subcompositor *subcomp;
static struct wl_shm *shm;
static struct wl_seat *seat;
static struct wl_touch *touch;
static struct wl_output *output;
static struct zwlr_layer_shell_v1 *shell;
static struct zwlr_foreign_toplevel_manager_v1 *tops;
static struct zwp_virtual_keyboard_manager_v1 *vkm;
static struct zwp_virtual_keyboard_v1 *vk;
static struct zwlr_screencopy_manager_v1 *scm;
static struct wl_list apps;
static struct side sides[2] = { { .right = false }, { .right = true } };
static struct buf bub[3];
static int scale = 1, out_h, out_turned;
static bool verbose, armed, above;
static uint32_t logo; /* the Super modifier in the virtual keyboard's keymap */
static int edge = EDGE, commit = COMMIT; static bool panel = true; /* the user's choice, see read_choice() */

/* the finger being tracked */
static struct { struct side *side; int32_t id; double x0, y0, x, y; bool dirty; } drag;
static bool frame_pending;

/* after the gesture: does the app react? */
static struct {
	enum { IDLE, CLEAR, WATCH } state; /* CLEAR: waiting for the picture without our arrow */
	int key, wait, tries; uint32_t until; struct side *side; bool sent; struct app *app;
	struct zwlr_screencopy_frame_v1 *f; struct buf buf; uint32_t fmt; int w, h, stride; int32_t dx, dy, dw, dh;
} look;

/* the app that was left for the home page; a second swipe closes it */
static struct { struct app *a; uint32_t until; bool closing; } left;
static struct { struct wl_surface *s; struct zwlr_layer_surface_v1 *ls; struct buf b; } hint;

static void say(const char *f, ...) {
	if (!verbose) return;
	va_list a; va_start(a, f); vfprintf(stderr, f, a); va_end(a); fputc('\n', stderr);
}
static uint32_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000u + t.tv_nsec / 1000000; }

/* ---- buffers ---- */
static void buf_release(void *d, struct wl_buffer *b) { (void)b; ((struct buf *)d)->busy = false; }
static const struct wl_buffer_listener buf_l = { buf_release };
static bool buf_new(struct buf *o, int w, int h) {
	size_t size = (size_t)w * h * 4; int fd = memfd_create("grus-back", MFD_CLOEXEC);
	if (fd < 0 || ftruncate(fd, size)) { if (fd >= 0) close(fd); return false; }
	void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (p == MAP_FAILED) { close(fd); return false; }
	struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, size);
	o->b = wl_shm_pool_create_buffer(pool, 0, w, h, w * 4, WL_SHM_FORMAT_ARGB8888);
	wl_shm_pool_destroy(pool); close(fd); o->data = p; o->size = size; o->busy = false;
	wl_buffer_add_listener(o->b, &buf_l, o); return true;
}
static void buf_free(struct buf *o) { if (o->b) { wl_buffer_destroy(o->b); munmap(o->data, o->size); memset(o, 0, sizeof *o); } }

/* ---- the arrow ---- */
static double travel(void) { double d = drag.side->right ? drag.x0 - drag.x : drag.x - drag.x0; return d > 0 ? d : 0; }
static void draw_bubble(void);
static void frame_done(void *d, struct wl_callback *c, uint32_t t) { (void)d; (void)t; wl_callback_destroy(c); frame_pending = false; if (drag.side && drag.dirty) draw_bubble(); }
static const struct wl_callback_listener frame_l = { frame_done };
static void hide_bubble(struct side *s) { wl_surface_attach(s->bs, NULL, 0, 0); wl_surface_commit(s->bs); wl_surface_commit(s->s); }

static void draw_bubble(void) {
	struct side *s = drag.side; struct buf *b = NULL; int px = BUBBLE * scale;
	if (frame_pending) { drag.dirty = true; return; }
	for (int i = 0; i < 3 && !b; i++) { if (!bub[i].b && !buf_new(&bub[i], px, px)) return; if (!bub[i].busy) b = &bub[i]; }
	if (!b) { drag.dirty = true; return; }
	double t = travel(), p = fmin(t / commit, 1), r = 13 + 9 * p; bool go = t >= commit;
	cairo_surface_t *cs = cairo_image_surface_create_for_data(b->data, CAIRO_FORMAT_ARGB32, px, px, px * 4); cairo_t *c = cairo_create(cs);
	cairo_set_operator(c, CAIRO_OPERATOR_SOURCE); cairo_set_source_rgba(c, 0, 0, 0, 0); cairo_paint(c); cairo_set_operator(c, CAIRO_OPERATOR_OVER);
	cairo_scale(c, scale, scale); cairo_translate(c, BUBBLE / 2.0, BUBBLE / 2.0);
	cairo_arc(c, 0, 0, r, 0, 2 * M_PI);
	if (go) cairo_set_source_rgba(c, 1, 1, 1, .95); else cairo_set_source_rgba(c, .16, .16, .18, .35 + .5 * p);
	cairo_fill(c);
	double g = go ? .1 : 1; cairo_set_source_rgba(c, g, g, g, .4 + .6 * p); cairo_set_line_width(c, 2.6);
	cairo_set_line_cap(c, CAIRO_LINE_CAP_ROUND); cairo_set_line_join(c, CAIRO_LINE_JOIN_ROUND);
	double a = 3.5 + 2 * p; cairo_move_to(c, a * .5, -a); cairo_line_to(c, -a * .5, 0); cairo_line_to(c, a * .5, a); cairo_stroke(c);
	cairo_destroy(c); cairo_surface_destroy(cs);
	/* slides in from the edge, slower than the finger */
	double in = -BUBBLE + fmin(BUBBLE + 10, 18 + t * .75); int x = lround(s->right ? s->w - BUBBLE - in : in);
	int y = lround(fmax(0, fmin(s->h - BUBBLE, drag.y0 - BUBBLE / 2.0 + (drag.y - drag.y0) * .25)));
	wl_subsurface_set_position(s->sub, x, y);
	wl_surface_set_buffer_scale(s->bs, scale); wl_surface_attach(s->bs, b->b, 0, 0); wl_surface_damage_buffer(s->bs, 0, 0, px, px);
	b->busy = true; drag.dirty = false; frame_pending = true; wl_callback_add_listener(wl_surface_frame(s->s), &frame_l, NULL);
	wl_surface_commit(s->bs); wl_surface_commit(s->s);
}

/* ---- the key ---- */
static struct app *front(void) { struct app *a; wl_list_for_each(a, &apps, link) if (a->active) return a; return NULL; }
static bool is_flatpak(const char *id) {
	char p[512]; const char *h = getenv("HOME");
	if (!*id || strchr(id, '/')) return false;
	snprintf(p, sizeof p, "/var/lib/flatpak/app/%s", id); if (!access(p, F_OK)) return true;
	snprintf(p, sizeof p, "%s/.local/share/flatpak/app/%s", h ? h : "", id); return !access(p, F_OK);
}
static int key_for(const char *id, int *wait) {
	static const char *const def[][2] = { { "*firefox*", "back" }, { "org.gnome.Epiphany*", "back" }, { "*chrom*", "back" }, { "org.kde.*", "back" },
		{ "com.whatsapp*", "escape" }, { "org.thoughtcrime.securesms*", "escape" }, { "net.newpipe.*", "escape" }, { "*android?translation?layer*", "escape" } };
	char line[256], pat[160], key[32]; const char *k = NULL; FILE *f = fopen(CONF, "re"); int ms, n; *wait = is_flatpak(id) ? 450 : 300;
	if (f) {
		while (!k && fgets(line, sizeof line, f)) if (line[0] != '#' && (n = sscanf(line, "%159s %31s %d", pat, key, &ms)) >= 2 && !fnmatch(pat, id, FNM_CASEFOLD)) { k = key; if (n == 3) *wait = ms; }
		fclose(f);
	} else for (size_t i = 0; !k && i < sizeof def / sizeof *def; i++) if (!fnmatch(def[i][0], id, FNM_CASEFOLD)) k = def[i][1];
	/* GNOME apps: the phone's own libadwaita (packages/libadwaita) understands the back key; flatpaks bring their own, there
	   Escape does most of it */
	if (!k) k = is_flatpak(id) ? "escape" : "back";
	return !strcmp(k, "back") ? KEY_BACK : !strcmp(k, "none") ? 0 : !strcmp(k, "home") ? GO_HOME : KEY_ESC;
}
static void press(int key) {
	zwp_virtual_keyboard_v1_key(vk, now_ms(), key, WL_KEYBOARD_KEY_STATE_PRESSED);
	zwp_virtual_keyboard_v1_key(vk, now_ms() + 1, key, WL_KEYBOARD_KEY_STATE_RELEASED);
}
/* the shell's pull-down panel: its key is Super+V (org.gnome.shell.keybindings toggle-message-tray) */
static void open_panel(void) {
	uint32_t t = now_ms(); say("panel");
	/* a virtual keyboard states its modifiers itself; no Super key goes down, so nothing takes this for a tap on Super */
	zwp_virtual_keyboard_v1_modifiers(vk, logo, 0, 0, 0); zwp_virtual_keyboard_v1_key(vk, t, KEY_V, WL_KEYBOARD_KEY_STATE_PRESSED);
	zwp_virtual_keyboard_v1_key(vk, t + 1, KEY_V, WL_KEYBOARD_KEY_STATE_RELEASED); zwp_virtual_keyboard_v1_modifiers(vk, 0, 0, 0, 0);
}
/* the on-screen keyboard: true if it was open and is being closed */
static bool close_osk(void) {
	static const char *const n = "sm.puri.OSK0", *const o = "/sm/puri/OSK0"; static sd_bus *bus; int vis = 0;
	if (!bus) { if (sd_bus_open_user(&bus) < 0) { bus = NULL; return false; } sd_bus_set_method_call_timeout(bus, 200000); }
	int e = sd_bus_get_property_trivial(bus, n, o, n, "Visible", NULL, 'b', &vis);
	if (e >= 0 && vis) e = sd_bus_call_method(bus, n, o, n, "SetVisible", NULL, NULL, "b", 0);
	if (e < 0) { vis = 0; if (!sd_bus_is_open(bus)) bus = sd_bus_flush_close_unref(bus); }
	return vis;
}

/* ---- "again to close": the hint and the closing ---- */
static void rearm(void);
static void hint_hide(void) { if (hint.s) { zwlr_layer_surface_v1_destroy(hint.ls); wl_surface_destroy(hint.s); buf_free(&hint.b); memset(&hint, 0, sizeof hint); } }
static void hint_draw(void *d, struct zwlr_layer_surface_v1 *ls, uint32_t serial, uint32_t w, uint32_t h) {
	static const char *const text = "Swipe back again to close"; (void)d; zwlr_layer_surface_v1_ack_configure(ls, serial);
	if (hint.b.b || !w || !h || !buf_new(&hint.b, w * scale, h * scale)) return;
	cairo_surface_t *cs = cairo_image_surface_create_for_data(hint.b.data, CAIRO_FORMAT_ARGB32, w * scale, h * scale, w * scale * 4); cairo_t *c = cairo_create(cs); cairo_text_extents_t e;
	cairo_scale(c, scale, scale); double rad = h / 2.0; cairo_arc(c, rad, rad, rad, M_PI / 2, 3 * M_PI / 2); cairo_arc(c, w - rad, rad, rad, -M_PI / 2, M_PI / 2); cairo_close_path(c);
	cairo_set_source_rgba(c, .21, .21, .23, .97); cairo_fill(c); cairo_set_source_rgb(c, 1, 1, 1);
	cairo_select_font_face(c, "Adwaita Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD); cairo_set_font_size(c, 14); cairo_text_extents(c, text, &e);
	cairo_move_to(c, (w - e.width) / 2 - e.x_bearing, (h - e.height) / 2 - e.y_bearing); cairo_show_text(c, text); cairo_destroy(c); cairo_surface_destroy(cs);
	wl_surface_set_buffer_scale(hint.s, scale); wl_surface_attach(hint.s, hint.b.b, 0, 0); wl_surface_damage_buffer(hint.s, 0, 0, w * scale, h * scale); wl_surface_commit(hint.s);
}
static void hint_closed(void *d, struct zwlr_layer_surface_v1 *ls) { (void)d; (void)ls; hint_hide(); }
static const struct zwlr_layer_surface_v1_listener hint_l = { hint_draw, hint_closed };
static void hint_show(void) {
	hint_hide(); hint.s = wl_compositor_create_surface(comp); hint.ls = zwlr_layer_shell_v1_get_layer_surface(shell, hint.s, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "grus-back-hint");
	zwlr_layer_surface_v1_set_anchor(hint.ls, ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM); zwlr_layer_surface_v1_set_size(hint.ls, 236, 40); zwlr_layer_surface_v1_set_margin(hint.ls, 0, 0, 130, 0);
	zwlr_layer_surface_v1_set_exclusive_zone(hint.ls, -1); zwlr_layer_surface_v1_add_listener(hint.ls, &hint_l, NULL);
	struct wl_region *r = wl_compositor_create_region(comp); wl_surface_set_input_region(hint.s, r); wl_region_destroy(r); wl_surface_commit(hint.s);
}
static void left_end(void) { if (left.a) { memset(&left, 0, sizeof left); hint_hide(); rearm(); } }
static void left_close(void) {
	say("again: close %s", left.a->id ? left.a->id : "-"); hint_hide(); left.closing = true; left.until = now_ms() + CLOSING;
	zwlr_foreign_toplevel_handle_v1_close(left.a->h);
}
/* to the home page; close = the second swipe came already */
static void go_home(struct app *a, bool close) {
	press(KEY_HOMEPAGE); if (!a) return;
	left.a = a; left.closing = false; left.until = now_ms() + AGAIN; rearm(); if (close) left_close(); else hint_show();
}
static int left_due(void) {
	if (!left.a) return -1;
	int t = (int)(left.until - now_ms()); if (t > 0) return t;
	/* activating alone leaves the home page on top; the Super key folds it */
	if (left.closing && !front()) { say("still there: back to the front"); zwlr_foreign_toplevel_handle_v1_activate(left.a->h, seat); press(KEY_LEFTMETA); }
	left_end(); return -1;
}

/* ---- does the app react? One small piece of the screen is asked for "when anything has changed"; the answer names the
   area that changed. The first answer comes with our arrow gone, then the key is sent, the second one is the app's. */
static void look_ask(void);
static void look_end(void) { if (look.f) { zwlr_screencopy_frame_v1_destroy(look.f); look.f = NULL; } buf_free(&look.buf); look.state = IDLE; }
static void look_key(void) { if (!look.sent) { look.sent = true; press(look.key); look.until = now_ms() + look.wait; look.state = WATCH; } }
static void f_buffer(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t fmt, uint32_t w, uint32_t h, uint32_t stride) { (void)d; (void)f; look.fmt = fmt; look.w = w; look.h = h; look.stride = stride; }
static void f_dmabuf(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t fmt, uint32_t w, uint32_t h) { (void)d; (void)f; (void)fmt; (void)w; (void)h; }
static void f_done(void *d, struct zwlr_screencopy_frame_v1 *f) {
	(void)d;
	if (!look.buf.b) {
		size_t size = (size_t)look.stride * look.h; int fd = memfd_create("grus-back", MFD_CLOEXEC);
		if (fd >= 0 && !ftruncate(fd, size)) {
			struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, size);
			look.buf.b = wl_shm_pool_create_buffer(pool, 0, look.w, look.h, look.stride, look.fmt); wl_shm_pool_destroy(pool);
		}
		if (fd >= 0) close(fd);
	}
	if (look.buf.b) zwlr_screencopy_frame_v1_copy_with_damage(f, look.buf.b);
	if (look.state == CLEAR) hide_bubble(look.side);
}
static void f_flags(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t x) { (void)d; (void)f; (void)x; }
static void f_damage(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t x, uint32_t y, uint32_t w, uint32_t h) { (void)d; (void)f; look.dx = x; look.dy = y; look.dw = w; look.dh = h; }
static void f_ready(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t a, uint32_t b, uint32_t c) {
	(void)d; (void)a; (void)b; (void)c; zwlr_screencopy_frame_v1_destroy(f); look.f = NULL;
	if (look.state == CLEAR) { look_key(); look_ask(); return; }
	/* not the app: the top bar (clock, signal) and a blinking text cursor */
	int bar = (int)fmin(out_h / scale - look.side->h - HOMEBAR, 60) * scale;
	bool other = look.dw <= 4 * scale || (!out_turned && look.dy + look.dh <= bar);
	say("changed: %dx%d at %d,%d after %d ms%s", look.dw, look.dh, look.dx, look.dy, (int)(now_ms() - (look.until - look.wait)), other ? " (not the app)" : "");
	if (other) look_ask(); else { look.tries = 0; look_end(); }
}
static void f_failed(void *d, struct zwlr_screencopy_frame_v1 *f) { (void)d; (void)f; say("no picture"); if (look.state == CLEAR) { hide_bubble(look.side); look_key(); } look_end(); }
static const struct zwlr_screencopy_frame_v1_listener look_l = { f_buffer, f_flags, f_ready, f_failed, f_damage, f_dmabuf, f_done };
static void look_ask(void) { look.f = zwlr_screencopy_manager_v1_capture_output_region(scm, 0, output, 20, 100, 4, 4); zwlr_screencopy_frame_v1_add_listener(look.f, &look_l, NULL); }
/* milliseconds until something is due, -1 = nothing */
static int look_due(void) {
	if (look.state == IDLE) return -1;
	int left = (int)(look.until - now_ms()); if (left > 0) return left;
	if (look.state == CLEAR) { say("no picture in time"); hide_bubble(look.side); look_key(); return look.wait; }
	say("nothing changed: home"); look_end(); go_home(look.app, look.tries > 1); return -1;
}
static void go_back(struct side *side) {
	struct app *a = front(); const char *id = a && a->id ? a->id : ""; int wait, key = key_for(id, &wait);
	say("back: app %s key %d", *id ? id : "-", key);
	if (left.a && !left.closing && (!a || a == left.a)) { hide_bubble(side); left_close(); return; }
	/* again before the app had time to react to the last one */
	int tries = look.state == WATCH && look.app == a ? look.tries + 1 : 1; if (look.state != IDLE) look_end();
	if (!a) { hide_bubble(side); return; }
	if (!vk || !key || close_osk()) { hide_bubble(side); return; }
	if (key == GO_HOME || !scm || !out_h || wait <= 0) { hide_bubble(side); if (key == GO_HOME) go_home(a, false); else press(key); return; }
	look.app = a; look.tries = tries;
	look.state = CLEAR; look.key = key; look.sent = false; look.side = side; look.wait = wait; look.until = now_ms() + 120; look_ask();
}
static bool make_keyboard(void) {
	struct xkb_context *x = xkb_context_new(0); struct xkb_keymap *m = x ? xkb_keymap_new_from_names(x, NULL, 0) : NULL;
	char *s = m ? xkb_keymap_get_as_string(m, XKB_KEYMAP_FORMAT_TEXT_V1) : NULL; bool ok = false;
	if (s) {
		size_t n = strlen(s) + 1; int fd = memfd_create("keymap", MFD_CLOEXEC);
		if (fd >= 0 && write(fd, s, n) == (ssize_t)n) {
			vk = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(vkm, seat);
			zwp_virtual_keyboard_v1_keymap(vk, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd, n); ok = true;
			xkb_mod_index_t i = xkb_keymap_mod_get_index(m, XKB_MOD_NAME_LOGO); logo = i == XKB_MOD_INVALID ? 0 : 1u << i;
		}
		if (fd >= 0) close(fd);
	}
	free(s); xkb_keymap_unref(m); xkb_context_unref(x); return ok;
}

/* ---- touch ---- */
static void t_down(void *d, struct wl_touch *t, uint32_t ser, uint32_t time, struct wl_surface *sf, int32_t id, wl_fixed_t x, wl_fixed_t y) {
	(void)d; (void)t; (void)ser; (void)time;
	if (drag.side) return;
	for (int i = 0; i < 2; i++) if (sides[i].s == sf) {
		drag.side = &sides[i]; drag.id = id; drag.x0 = drag.x = wl_fixed_to_double(x); drag.y0 = drag.y = wl_fixed_to_double(y); drag.dirty = false;
		say("down %s y %.0f", i ? "right" : "left", drag.y0);
	}
}
static void t_motion(void *d, struct wl_touch *t, uint32_t time, int32_t id, wl_fixed_t x, wl_fixed_t y) {
	(void)d; (void)t; (void)time;
	if (!drag.side || id != drag.id) return;
	drag.x = wl_fixed_to_double(x); drag.y = wl_fixed_to_double(y);
	/* straight down along the edge: the pull-down panel, as soon as the finger has come far enough */
	if (panel && drag.y - drag.y0 >= PANEL && fabs(drag.x - drag.x0) < (drag.y - drag.y0) / 3) {
		struct side *sd = drag.side; say("down along the edge: %.0f", drag.y - drag.y0); drag.side = NULL; hide_bubble(sd); open_panel(); return;
	}
	if (travel() > 4) draw_bubble();
}
static void t_end(bool act) {
	struct side *s = drag.side; if (!s) return;
	/* mostly sideways, or it was a scroll that happened to start at the edge */
	bool go = act && travel() >= commit && fabs(drag.y - drag.y0) < 2 * travel() + 40;
	say("up: travel %.0f, %s", travel(), go ? "back" : "nothing");
	drag.side = NULL; if (go) go_back(s); else hide_bubble(s);
}
static void t_up(void *d, struct wl_touch *t, uint32_t ser, uint32_t time, int32_t id) { (void)d; (void)t; (void)ser; (void)time; if (drag.side && id == drag.id) t_end(true); }
static void t_frame(void *d, struct wl_touch *t) { (void)d; (void)t; }
static void t_cancel(void *d, struct wl_touch *t) { (void)d; (void)t; t_end(false); }
static void t_shape(void *d, struct wl_touch *t, int32_t i, wl_fixed_t a, wl_fixed_t b) { (void)d; (void)t; (void)i; (void)a; (void)b; }
static void t_orient(void *d, struct wl_touch *t, int32_t i, wl_fixed_t a) { (void)d; (void)t; (void)i; (void)a; }
static const struct wl_touch_listener touch_l = { t_down, t_up, t_motion, t_frame, t_cancel, t_shape, t_orient };
/* with -v: a mouse in place of the finger */
static struct wl_pointer *mouse; static struct { struct wl_surface *sf; wl_fixed_t x, y; } at;
static void p_enter(void *d, struct wl_pointer *p, uint32_t ser, struct wl_surface *sf, wl_fixed_t x, wl_fixed_t y) { (void)d; (void)p; (void)ser; at.sf = sf; at.x = x; at.y = y; }
/* unlike a finger, the mouse is lost once it leaves the strip: only swipes along the edge can be tried this way */
static void p_leave(void *d, struct wl_pointer *p, uint32_t ser, struct wl_surface *sf) { (void)d; (void)p; (void)ser; (void)sf; at.sf = NULL; t_end(false); }
static void p_motion(void *d, struct wl_pointer *p, uint32_t time, wl_fixed_t x, wl_fixed_t y) { (void)p; at.x = x; at.y = y; t_motion(d, NULL, time, -7, x, y); }
static void p_button(void *d, struct wl_pointer *p, uint32_t ser, uint32_t time, uint32_t b, uint32_t st) {
	(void)p; (void)b;
	if (st == WL_POINTER_BUTTON_STATE_PRESSED) { if (at.sf) t_down(d, NULL, ser, time, at.sf, -7, at.x, at.y); } else t_up(d, NULL, ser, time, -7);
}
static void p_axis(void *d, struct wl_pointer *p, uint32_t time, uint32_t a, wl_fixed_t v) { (void)d; (void)p; (void)time; (void)a; (void)v; }
static void p_frame(void *d, struct wl_pointer *p) { (void)d; (void)p; }
static void p_source(void *d, struct wl_pointer *p, uint32_t s) { (void)d; (void)p; (void)s; }
static void p_stop(void *d, struct wl_pointer *p, uint32_t time, uint32_t a) { (void)d; (void)p; (void)time; (void)a; }
static void p_discrete(void *d, struct wl_pointer *p, uint32_t a, int32_t n) { (void)d; (void)p; (void)a; (void)n; }
static const struct wl_pointer_listener mouse_l = { .enter = p_enter, .leave = p_leave, .motion = p_motion, .button = p_button, .axis = p_axis, .frame = p_frame, .axis_source = p_source, .axis_stop = p_stop, .axis_discrete = p_discrete };
static void seat_caps(void *d, struct wl_seat *s, uint32_t c) {
	(void)d;
	if (verbose && (c & WL_SEAT_CAPABILITY_POINTER) && !mouse) { mouse = wl_seat_get_pointer(s); wl_pointer_add_listener(mouse, &mouse_l, NULL); }
	if ((c & WL_SEAT_CAPABILITY_TOUCH) && !touch) { touch = wl_seat_get_touch(s); wl_touch_add_listener(touch, &touch_l, NULL); }
	else if (!(c & WL_SEAT_CAPABILITY_TOUCH) && touch) { t_end(false); wl_touch_destroy(touch); touch = NULL; }
}
static void seat_name(void *d, struct wl_seat *s, const char *n) { (void)d; (void)s; (void)n; }
static const struct wl_seat_listener seat_l = { seat_caps, seat_name };

/* ---- edge strips ---- */
static void set_input(struct side *s) {
	struct wl_region *r = wl_compositor_create_region(comp);
	if (armed) wl_region_add(r, 0, 0, s->w, s->h);
	wl_surface_set_input_region(s->s, r); wl_region_destroy(r);
}
static void rearm(void) {
	struct app *f = front(); bool a = f || left.a, up = (f && f->full) || left.a; if (a == armed && up == above) return;
	/* an app in full screen (a video) covers the normal layer, and so may the home page */
	if (up != above) for (int i = 0; i < 2; i++) zwlr_layer_surface_v1_set_layer(sides[i].ls, up ? ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY : ZWLR_LAYER_SHELL_V1_LAYER_TOP);
	armed = a; above = up; say("edges %s%s", a ? "on" : "off", up ? ", above a full screen app" : "");
	if (!a) t_end(false);
	for (int i = 0; i < 2; i++) if (sides[i].ready) { set_input(&sides[i]); wl_surface_commit(sides[i].s); }
}
static void ls_configure(void *d, struct zwlr_layer_surface_v1 *ls, uint32_t serial, uint32_t w, uint32_t h) {
	struct side *s = d; zwlr_layer_surface_v1_ack_configure(ls, serial);
	if (!w) w = edge;
	if (!h) return;
	if (!s->ready || (int)w != s->w || (int)h != s->h) {
		struct buf old = s->strip; memset(&s->strip, 0, sizeof s->strip); s->w = w; s->h = h;
		if (!buf_new(&s->strip, w, h)) { fprintf(stderr, "grus-back: no memory for the strip\n"); exit(1); }
		/* zero-filled = invisible */
		wl_surface_attach(s->s, s->strip.b, 0, 0); wl_surface_damage_buffer(s->s, 0, 0, w, h);
		set_input(s); wl_surface_commit(s->s); buf_free(&old); s->ready = true;
		say("%s strip %ux%u", s->right ? "right" : "left", w, h);
	}
	set_input(s); wl_surface_commit(s->s);
}
static void ls_closed(void *d, struct zwlr_layer_surface_v1 *ls) { (void)d; (void)ls; say("strip closed"); exit(0); }
static const struct zwlr_layer_surface_v1_listener ls_l = { ls_configure, ls_closed };
static void make_side(struct side *s) {
	s->s = wl_compositor_create_surface(comp);
	s->ls = zwlr_layer_shell_v1_get_layer_surface(shell, s->s, NULL, ZWLR_LAYER_SHELL_V1_LAYER_TOP, "grus-back");
	zwlr_layer_surface_v1_set_anchor(s->ls, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
		(s->right ? ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT : ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT));
	zwlr_layer_surface_v1_set_size(s->ls, edge, 0); zwlr_layer_surface_v1_set_exclusive_zone(s->ls, 0);
	zwlr_layer_surface_v1_set_keyboard_interactivity(s->ls, 0); zwlr_layer_surface_v1_add_listener(s->ls, &ls_l, s);
	s->bs = wl_compositor_create_surface(comp); s->sub = wl_subcompositor_get_subsurface(subcomp, s->bs, s->s);
	struct wl_region *r = wl_compositor_create_region(comp); wl_surface_set_input_region(s->bs, r); wl_region_destroy(r);
	wl_surface_commit(s->s);
}

/* ---- which app is in front ---- */
static void h_title(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, const char *t) { (void)d; (void)h; (void)t; }
static void h_id(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, const char *id) { struct app *a = d; (void)h; free(a->id); a->id = strdup(id); }
static void h_out(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, struct wl_output *o) { (void)d; (void)h; (void)o; }
static void h_state(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, struct wl_array *st) {
	struct app *a = d; uint32_t *p; (void)h; a->next_active = a->next_full = false;
	wl_array_for_each(p, st) if (*p == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED) a->next_active = true; else if (*p == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_FULLSCREEN) a->next_full = true;
}
static void h_done(void *d, struct zwlr_foreign_toplevel_handle_v1 *h) {
	struct app *a = d; (void)h; bool came = a->next_active && !a->active; a->active = a->next_active; a->full = a->next_full;
	/* another app, or the same one was opened again */
	if (came && left.a && !left.closing) left_end(); else rearm();
}
static void h_closed(void *d, struct zwlr_foreign_toplevel_handle_v1 *h) { struct app *a = d; wl_list_remove(&a->link); if (look.app == a) { look.app = NULL; look_end(); } if (left.a == a) { say("closed"); left_end(); } free(a->id); free(a); zwlr_foreign_toplevel_handle_v1_destroy(h); rearm(); }
static void h_parent(void *d, struct zwlr_foreign_toplevel_handle_v1 *h, struct zwlr_foreign_toplevel_handle_v1 *p) { (void)d; (void)h; (void)p; }
static const struct zwlr_foreign_toplevel_handle_v1_listener handle_l = { h_title, h_id, h_out, h_out, h_state, h_done, h_closed, h_parent };
static void tl_new(void *d, struct zwlr_foreign_toplevel_manager_v1 *m, struct zwlr_foreign_toplevel_handle_v1 *h) {
	(void)d; (void)m; struct app *a = calloc(1, sizeof *a); if (!a) return;
	a->h = h; wl_list_insert(&apps, &a->link); zwlr_foreign_toplevel_handle_v1_add_listener(h, &handle_l, a);
}
static void tl_fin(void *d, struct zwlr_foreign_toplevel_manager_v1 *m) { (void)d; (void)m; }
static const struct zwlr_foreign_toplevel_manager_v1_listener tops_l = { tl_new, tl_fin };

/* ---- setup ---- */
static void o_geo(void *d, struct wl_output *o, int32_t x, int32_t y, int32_t w, int32_t h, int32_t s, const char *a, const char *b, int32_t t) { (void)d; (void)o; (void)x; (void)y; (void)w; (void)h; (void)s; (void)a; (void)b; out_turned = t; }
static void o_mode(void *d, struct wl_output *o, uint32_t f, int32_t w, int32_t h, int32_t r) { (void)d; (void)o; (void)w; (void)r; if (f & WL_OUTPUT_MODE_CURRENT) out_h = h; }
static void o_done(void *d, struct wl_output *o) { (void)d; (void)o; }
static void o_scale(void *d, struct wl_output *o, int32_t s) { (void)d; (void)o; if (s != scale) { scale = s; for (int i = 0; i < 3; i++) buf_free(&bub[i]); } }
static void o_str(void *d, struct wl_output *o, const char *n) { (void)d; (void)o; (void)n; }
static const struct wl_output_listener out_l = { o_geo, o_mode, o_done, o_scale, o_str, o_str };
static uint32_t vmin(uint32_t a, uint32_t b) { return a < b ? a : b; }
static void reg_add(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v) {
	(void)d;
#define BIND(type, ver) wl_registry_bind(r, n, &type##_interface, vmin(v, ver))
	if (!strcmp(i, "wl_compositor")) comp = BIND(wl_compositor, 4);
	else if (!strcmp(i, "wl_subcompositor")) subcomp = BIND(wl_subcompositor, 1);
	else if (!strcmp(i, "wl_shm")) shm = BIND(wl_shm, 1);
	else if (!strcmp(i, "wl_seat") && !seat) { seat = BIND(wl_seat, 6); wl_seat_add_listener(seat, &seat_l, NULL); }
	else if (!strcmp(i, "wl_output") && !output) { output = BIND(wl_output, 4); wl_output_add_listener(output, &out_l, NULL); }
	else if (!strcmp(i, "zwlr_layer_shell_v1")) shell = BIND(zwlr_layer_shell_v1, 3);
	else if (!strcmp(i, "zwlr_screencopy_manager_v1") && v >= 3) scm = BIND(zwlr_screencopy_manager_v1, 3);
	else if (!strcmp(i, "zwp_virtual_keyboard_manager_v1")) vkm = BIND(zwp_virtual_keyboard_manager_v1, 1);
	else if (!strcmp(i, "zwlr_foreign_toplevel_manager_v1")) { tops = BIND(zwlr_foreign_toplevel_manager_v1, 3); zwlr_foreign_toplevel_manager_v1_add_listener(tops, &tops_l, NULL); }
}
static void reg_del(void *d, struct wl_registry *r, uint32_t n) { (void)d; (void)r; (void)n; }
static const struct wl_registry_listener reg_l = { reg_add, reg_del };

/* ---- the user's choice ---- */
static char choice_dir[400]; static int choice_fd = -1;
static void read_choice(void) {
	static const struct { const char *name; int edge, commit; } lv[] = { { "low", 10, 60 }, { "middle", EDGE, COMMIT }, { "high", 20, 34 } };
	char path[420], line[128], v[32]; int e = EDGE, c = COMMIT; bool pn = true; FILE *f;
	snprintf(path, sizeof path, "%s/back", choice_dir);
	if ((f = fopen(path, "re"))) {
		while (fgets(line, sizeof line, f)) {
			if (sscanf(line, " sensitivity %31s", v) == 1) { for (size_t i = 0; i < sizeof lv / sizeof *lv; i++) if (!strcmp(v, lv[i].name)) { e = lv[i].edge; c = lv[i].commit; } }
			else if (sscanf(line, " panel %31s", v) == 1) pn = strcmp(v, "off") != 0;
		}
		fclose(f);
	}
	if (pn != panel) { panel = pn; say("choice: swipe down for the panel %s", panel ? "on" : "off"); }
	if (e == edge && c == commit) return;
	edge = e; commit = c; say("choice: strip %d, travel %d", edge, commit);
	for (int i = 0; i < 2; i++) if (sides[i].ls) { zwlr_layer_surface_v1_set_size(sides[i].ls, edge, 0); wl_surface_commit(sides[i].s); }
}
static void watch_choice(void) {
	const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME"); char up[380];
	if (x && *x == '/') snprintf(up, sizeof up, "%s", x); else if (h && *h == '/') snprintf(up, sizeof up, "%s/.config", h); else return;
	snprintf(choice_dir, sizeof choice_dir, "%s/grus", up); mkdir(up, 0700); mkdir(choice_dir, 0700);
	read_choice();
	if ((choice_fd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK)) >= 0 &&
	    inotify_add_watch(choice_fd, choice_dir, IN_CLOSE_WRITE | IN_MOVED_TO | IN_MOVED_FROM | IN_DELETE) < 0) { close(choice_fd); choice_fd = -1; }
}
static void choice_changed(void) {
	char b[2048] __attribute__((aligned(__alignof__(struct inotify_event)))); ssize_t n; bool mine = false;
	while ((n = read(choice_fd, b, sizeof b)) > 0)
		for (char *q = b; q < b + n; ) { struct inotify_event *ev = (void *)q; if (ev->len && !strcmp(ev->name, "back")) mine = true; q += sizeof *ev + ev->len; }
	if (mine) read_choice();
}

/* with -v: SIGUSR1 = a finished swipe, for tests without a touch screen */
static volatile sig_atomic_t poked;
static void on_poke(int n) { (void)n; poked = 1; }

int main(int argc, char **argv) {
	verbose = argc > 1 && !strcmp(argv[1], "-v"); wl_list_init(&apps);
	if (!(dpy = wl_display_connect(NULL))) { fprintf(stderr, "grus-back: no Wayland display\n"); return 1; }
	wl_registry_add_listener(wl_display_get_registry(dpy), &reg_l, NULL);
	if (wl_display_roundtrip(dpy) < 0) return 1;
	if (!comp || !subcomp || !shm || !seat || !shell || !vkm || !tops) { fprintf(stderr, "grus-back: the compositor lacks something this needs\n"); return 1; }
	if (!make_keyboard()) { fprintf(stderr, "grus-back: no keymap\n"); return 1; }
	watch_choice(); make_side(&sides[0]); make_side(&sides[1]); if (verbose) signal(SIGUSR1, on_poke);
	for (;;) {
		while (wl_display_prepare_read(dpy)) if (wl_display_dispatch_pending(dpy) < 0) return 1;
		if (poked) { poked = 0; if (front() || left.a) go_back(&sides[0]); }
		int due = look_due(), due2 = left_due(); if (due < 0 || (due2 >= 0 && due2 < due)) due = due2;
		struct pollfd p[2] = { { wl_display_get_fd(dpy), POLLIN, 0 }, { choice_fd, POLLIN, 0 } };
		if (wl_display_flush(dpy) < 0 && errno != EAGAIN) { wl_display_cancel_read(dpy); return 1; }
		int n = poll(p, choice_fd >= 0 ? 2 : 1, due); if (n > 0 && p[0].revents) wl_display_read_events(dpy); else wl_display_cancel_read(dpy);
		if (wl_display_dispatch_pending(dpy) < 0 || (n < 0 && errno != EINTR)) return 1;
		if (n > 0 && p[1].revents) choice_changed();
	}
}
