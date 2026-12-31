/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Kamera: a camera app for the Mi 9 SE. Pictures are merged from several raw images. */
#include "cam.h"
#include "record.h"
#include "convert.h"
#include "stack.h"
#include "focuspixels.h"
#include <csignal>
#include <glib-unix.h>
#include <adwaita.h>
#include "code.h"
#include "text.h"
#include <cmath>
#include <cstring>
#include <condition_variable>
#include <deque>
#include <thread>

void useLens(int index);
void setZoom(double zoom);

namespace { void setLed(bool on, bool stay = false); void stopVideo(); void updatePills(); void pauseOrGoOn(); }

namespace {

struct Job { std::unique_ptr<Burst> burst; int rotation; double crop; std::string path, dateTime, offset; };

struct App {
	std::unique_ptr<Cam> cam; GtkWindow *window = nullptr; GtkWidget *view = nullptr, *thumb = nullptr, *shutter = nullptr, *pills = nullptr, *hint = nullptr, *flip = nullptr;
	GdkTexture *texture = nullptr; std::atomic<uint64_t> waiting{ 0 }; std::mutex previewLock; Preview preview{}; uint64_t token = 0; bool have = false, scheduled = false;
	int rotation = 90; bool front = false; int backLens = 0; bool active = true, covered = false; guint away = 0;
	int wantedLens = 0; guint lensTimer = 0;
	/* video */
	Recorder recorder; bool video = false, stopping = false; GtkWidget *mode = nullptr; std::string videoPath; int videoTurn = 0; guint keepAwake = 0; int recordFor = 0, again = 0; gint64 closing = 0;
	/* flash LED: 0 off, 1 automatic, 2 on */
	GtkWidget *flashButton = nullptr; int flashMode = 0; bool led = false; guint ledTimer = 0;
	/* zoom: as seen by the user (1 = main camera) and how much of that is done by cropping */
	double zoom = 1, crop = 1, pinchStart = 1; gint64 zoomTime = 0; std::deque<double> cropOfShots;
	/* focus ring */
	double fx = 0, fy = 0, ev = 0, evStart = 0; gint64 focusTime = 0; guint focusTimer = 0; bool flash = false, moved = false, pinching = false;
	/* pictures */
	std::mutex jobLock; std::condition_variable jobReady; std::deque<Job> jobs; std::thread worker; bool quit = false; std::atomic<float> progress{ 0 }; int open = 0; std::string lastPicture;
	/* position of the phone */
	GDBusProxy *sensor = nullptr; int device = 0;
	/* QR codes and barcodes seen in the preview */
	std::unique_ptr<CodeReader> codes; GtkWidget *code = nullptr; std::string codeText; gint64 codeSeen = 0;
	/* Text in the preview, read when the text button is pressed */
	std::unique_ptr<TextReader> texts; GtkWidget *textButton = nullptr; std::string textRead; gint64 textAsked = 0;
	gint64 started = 0; int shootAfter = -1, flashArgument = -1; std::string lensArgument; bool quitAfter = false;
} app;

/* ---------------------------------------------------------------- the preview widget: turned to the upright position */
struct View { GtkWidget parent; }; struct ViewClass { GtkWidgetClass parent; };
G_DEFINE_TYPE(View, view, GTK_TYPE_WIDGET)

void rounded(GtkSnapshot *s, float x, float y, float w, float h, float r, float line, const GdkRGBA &c)
{
	GskRoundedRect rr; const graphene_rect_t box = GRAPHENE_RECT_INIT(x, y, w, h); gsk_rounded_rect_init_from_rect(&rr, &box, r);
	const float width[4] = { line, line, line, line }; const GdkRGBA col[4] = { c, c, c, c }; gtk_snapshot_append_border(s, &rr, width, col);
}

void viewSnapshot(GtkWidget *w, GtkSnapshot *s)
{
	const float W = gtk_widget_get_width(w), H = gtk_widget_get_height(w); const graphene_rect_t all = GRAPHENE_RECT_INIT(0, 0, W, H); const GdkRGBA black = { 0, 0, 0, 1 };
	gtk_snapshot_append_color(s, &black, &all);
	if (app.texture) {
		const float tw = gdk_texture_get_width(app.texture), th = gdk_texture_get_height(app.texture); const bool turned = app.rotation % 180; const float iw = turned ? th : tw, ih = turned ? tw : th, fit = std::min(W / iw, H / ih), k = fit * app.crop * (app.video ? Converter::kReserve : 1);
		/* Of a video only what will be in it */
		const graphene_rect_t part = GRAPHENE_RECT_INIT((W - iw * fit) / 2, (H - ih * fit) / 2, iw * fit, ih * fit); gtk_snapshot_push_clip(s, app.video ? &part : &all); gtk_snapshot_save(s); graphene_point_t c = GRAPHENE_POINT_INIT(W / 2, H / 2); gtk_snapshot_translate(s, &c); if (app.front) gtk_snapshot_scale(s, -1, 1);
		gtk_snapshot_rotate(s, app.rotation); const graphene_rect_t r = GRAPHENE_RECT_INIT(-tw * k / 2, -th * k / 2, tw * k, th * k); gtk_snapshot_append_scaled_texture(s, app.texture, GSK_SCALING_FILTER_LINEAR, &r); gtk_snapshot_restore(s); gtk_snapshot_pop(s);
	}
	if (app.focusTime) {
		const GdkRGBA y = { 1, 1, 1, .9f }, dim = { 1, 1, 1, .45f }, sun = { 1, .84f, .3f, 1 }; rounded(s, app.fx - 32, app.fy - 32, 64, 64, 32, 2, y);
		/* brightness: a slider next to the ring */
		const float x = app.fx + 52 < W - 8 ? app.fx + 50 : app.fx - 50, k = app.fy - app.ev * 24; const graphene_rect_t bar = GRAPHENE_RECT_INIT(x - 1, static_cast<float>(app.fy) - 60, 2, 120), knob = GRAPHENE_RECT_INIT(x - 8, k - 8, 16, 16);
		gtk_snapshot_append_color(s, &dim, &bar); GskRoundedRect rr; gsk_rounded_rect_init_from_rect(&rr, &knob, 8); gtk_snapshot_push_rounded_clip(s, &rr); gtk_snapshot_append_color(s, &sun, &knob); gtk_snapshot_pop(s);
	}
	if (app.flash) { const GdkRGBA d = { 0, 0, 0, .6f }; gtk_snapshot_append_color(s, &d, &all); }
}
void viewMeasure(GtkWidget *, GtkOrientation o, int size, int *min, int *nat, int *, int *) { *min = o == GTK_ORIENTATION_VERTICAL && size > 0 ? size * 4 / 3 : 100; *nat = std::max(*min, o == GTK_ORIENTATION_VERTICAL ? 480 : 360); }
GtkSizeRequestMode viewMode(GtkWidget *) { return GTK_SIZE_REQUEST_HEIGHT_FOR_WIDTH; }
void view_class_init(ViewClass *k) { auto *w = GTK_WIDGET_CLASS(k); w->snapshot = viewSnapshot; w->measure = viewMeasure; w->get_request_mode = viewMode; }
void view_init(View *) {}

struct Token { uint64_t token; int fd; };
void giveBack(gpointer p) { auto *t = static_cast<Token *>(p); if (app.cam) app.cam->release(t->token); delete t; }

gboolean showPreview(gpointer)
{
	Preview p; uint64_t token; { std::lock_guard<std::mutex> g(app.previewLock); app.scheduled = false; if (!app.have) return G_SOURCE_REMOVE; p = app.preview; token = app.token; app.have = false; }
	if (app.codes && !app.video && app.active) app.codes->look(p);
	if (app.texts && app.texts->wanted()) app.texts->look(p, app.rotation, app.crop);
	auto *b = gdk_dmabuf_texture_builder_new(); gdk_dmabuf_texture_builder_set_display(b, gtk_widget_get_display(app.view)); gdk_dmabuf_texture_builder_set_width(b, p.width); gdk_dmabuf_texture_builder_set_height(b, p.height);
	gdk_dmabuf_texture_builder_set_fourcc(b, p.fourcc); gdk_dmabuf_texture_builder_set_modifier(b, 0); gdk_dmabuf_texture_builder_set_n_planes(b, 1); gdk_dmabuf_texture_builder_set_fd(b, 0, p.fd); gdk_dmabuf_texture_builder_set_offset(b, 0, p.offset); gdk_dmabuf_texture_builder_set_stride(b, 0, p.stride);
	GError *e = nullptr; auto *t = new Token{ token, p.fd }; GdkTexture *n = gdk_dmabuf_texture_builder_build(b, giveBack, t, &e); g_object_unref(b);
	if (!n) { static bool told = false; if (!told) fprintf(stderr, "preview: %s\n", e->message); told = true; g_clear_error(&e); giveBack(t); return G_SOURCE_REMOVE; }
	if (app.texture) g_object_unref(app.texture);
	app.texture = n; static bool first = true; if (first) { fprintf(stderr, "first preview image %ux%u after %.2f s\n", p.width, p.height, (g_get_monotonic_time() - app.started) / 1e6); first = false; }
	gtk_widget_queue_draw(app.view); return G_SOURCE_REMOVE;
}

/* ---------------------------------------------------------------- pictures */
int pictureRotation(const Lens &l) { return l.front ? (l.rotation - app.device + 360) % 360 : (l.rotation + app.device) % 360; }

std::string pictureFolder()
{
	const char *pictures = g_get_user_special_dir(G_USER_DIRECTORY_PICTURES); return (pictures ? std::string(pictures) : std::string(g_get_home_dir()) + "/Pictures") + "/Camera";
}

/* Takes over the picture */
void showThumbnail(const std::string &path, GdkPixbuf *raw)
{
	GdkPixbuf *up = gdk_pixbuf_apply_embedded_orientation(raw); const int w = gdk_pixbuf_get_width(up), h = gdk_pixbuf_get_height(up), n = std::min(w, h);
	GdkPixbuf *square = gdk_pixbuf_new_subpixbuf(up, (w - n) / 2, (h - n) / 2, n, n); GdkTexture *t = gdk_texture_new_for_pixbuf(square); g_object_unref(square); GtkWidget *pic = gtk_image_new_from_paintable(GDK_PAINTABLE(t)); gtk_image_set_pixel_size(GTK_IMAGE(pic), 52); gtk_widget_set_halign(pic, GTK_ALIGN_CENTER); gtk_widget_set_valign(pic, GTK_ALIGN_CENTER);
	gtk_widget_add_css_class(pic, "thumb"); gtk_widget_set_overflow(pic, GTK_OVERFLOW_HIDDEN); gtk_button_set_child(GTK_BUTTON(app.thumb), pic); g_object_unref(t); g_object_unref(up); g_object_unref(raw); app.lastPicture = path;
}

void showThumbnail(const std::string &path) { if (GdkPixbuf *raw = gdk_pixbuf_new_from_file_at_scale(path.c_str(), 260, 260, TRUE, nullptr)) showThumbnail(path, raw); }

/* The newest picture in the folder */
gboolean findLastPicture(gpointer)
{
	if (!app.lastPicture.empty()) return G_SOURCE_REMOVE;
	const std::string dir = pictureFolder(); GDir *d = g_dir_open(dir.c_str(), 0, nullptr); if (!d) return G_SOURCE_REMOVE;
	std::string best; const char *n; while ((n = g_dir_read_name(d))) if (g_str_has_prefix(n, "IMG_") && g_str_has_suffix(n, ".jpg") && best < n) best = n;
	g_dir_close(d); if (!best.empty()) showThumbnail(dir + "/" + best);
	return G_SOURCE_REMOVE;
}

struct Done { std::string path; bool ok; };
gboolean pictureDone(gpointer p)
{
	auto *d = static_cast<Done *>(p); app.open--; app.progress = 0;
	if (d->ok) {
		showThumbnail(d->path);
		gtk_label_set_text(GTK_LABEL(app.hint), app.open ? "Saving …" : "");
	} else gtk_label_set_text(GTK_LABEL(app.hint), "The picture could not be saved");
	delete d; if (app.quitAfter && !app.open && app.window) gtk_window_close(app.window);
	return G_SOURCE_REMOVE;
}

void work()
{
	for (;;) {
		Job j; { std::unique_lock<std::mutex> l(app.jobLock); app.jobReady.wait(l, [] { return app.quit || !app.jobs.empty(); }); if (app.jobs.empty()) return; j = std::move(app.jobs.front()); app.jobs.pop_front(); }
		Burst &b = *j.burst; StackParams p; p.width = b.width; p.height = b.height; p.stride = b.stride; p.redX = b.redX; p.redY = b.redY; p.wb[0] = b.wbR; p.wb[1] = 1; p.wb[2] = b.wbB; std::copy(b.ccm, b.ccm + 9, p.ccm); memcpy(p.shading, b.shading, sizeof(p.shading)); std::copy(b.meter, b.meter + 4, p.meter); p.ev = b.ev; p.corner[0] = b.corner[0]; p.corner[1] = b.corner[1]; p.gain = b.gain; std::copy(b.black, b.black + 4, p.blackOffset);
		if (b.lens.name == "Ultra wide" && b.width == 4160 && b.height == 3120) p.focusPixels = kFocusPixels3l6;
		std::vector<const uint8_t *> f; for (auto &s : b.shots) f.push_back(s.data.data());
		StackInfo i; auto rgb = stackFrames(f, p, &i, [](float v) { app.progress = v; });
		ExifInfo e; e.rotation = j.rotation; e.exposureTime = b.exposureTime; e.gain = b.gain; e.fNumber = b.lens.fNumber; e.focalLength35 = b.lens.focal35; e.lens = "Mi 9 SE " + b.lens.name; e.dateTime = j.dateTime; e.offset = j.offset;
		const gint64 t = g_get_monotonic_time(); int w = p.width & ~3, h = p.height & ~1;
		if (j.crop > 1.01) {
			const int cw = std::max(static_cast<int>(w / j.crop) & ~3, 64), ch = std::max(static_cast<int>(h / j.crop) & ~1, 48), x0 = (w - cw) / 2, y0 = (h - ch) / 2;
			for (int y = 0; y < ch; y++) memmove(&rgb[static_cast<size_t>(y) * cw * 3], &rgb[(static_cast<size_t>(y + y0) * w + x0) * 3], cw * 3);
			w = cw; h = ch; rgb.resize(static_cast<size_t>(w) * h * 3); e.focalLength35 = std::lround(e.focalLength35 * j.crop);
		}
		const bool ok = writeJpeg(j.path, rgb, w, h, 93, e);
		fprintf(stderr, "%s: %zu images of %.1f ms, gain %.2f, %.2f used, exposure %.2f, %s, file %ld ms\n", b.lens.model.c_str(), f.size(), b.exposureTime * 1000, b.gain, i.used, i.exposure, i.times.c_str(), static_cast<long>((g_get_monotonic_time() - t) / 1000));
		g_idle_add(pictureDone, new Done{ j.path, ok });
	}
}

gboolean burstReady(gpointer p)
{
	setLed(false); Job j; j.burst.reset(static_cast<Burst *>(p)); GDateTime *now = g_date_time_new_now_local(); g_autofree char *name = g_date_time_format(now, "IMG_%Y%m%d_%H%M%S"), *date = g_date_time_format(now, "%Y:%m:%d %H:%M:%S"), *zone = g_date_time_format(now, "%:z"); g_date_time_unref(now);
	const std::string dir = pictureFolder(); g_mkdir_with_parents(dir.c_str(), 0755);
	j.path = dir + "/" + name + ".jpg"; for (int n = 2; g_file_test(j.path.c_str(), G_FILE_TEST_EXISTS); n++) j.path = dir + "/" + name + "_" + std::to_string(n) + ".jpg";
	j.dateTime = date; j.offset = zone; j.rotation = pictureRotation(j.burst->lens); j.crop = app.cropOfShots.empty() ? 1 : app.cropOfShots.front(); if (!app.cropOfShots.empty()) app.cropOfShots.pop_front();
	{ std::lock_guard<std::mutex> g(app.jobLock); app.jobs.push_back(std::move(j)); } app.jobReady.notify_one();
	app.flash = false; gtk_widget_queue_draw(app.view); gtk_widget_set_sensitive(app.shutter, app.open < 3); gtk_label_set_text(GTK_LABEL(app.hint), "Saving …"); return G_SOURCE_REMOVE;
}

/* ---------------------------------------------------------------- the flash LED: logind lets the user in front of the phone switch it */
constexpr const char *kLed = "/sys/class/leds/white:flash";

void setLed(bool on, bool stay)
{
	if (app.ledTimer) { g_source_remove(app.ledTimer); app.ledTimer = 0; }
	if (!on && !app.led) return;
	app.led = on; GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr); if (!bus) return;
	const char *session = getenv("KAMERA_SESSION");
	GVariant *arg = g_variant_new("(ssu)", "leds", "white:flash", on ? 255u : 0u); const std::string path = std::string("/org/freedesktop/login1/session/") + (session ? session : "auto");
	/* Switching off must also work while the app is ending */
	if (on) g_dbus_connection_call(bus, "org.freedesktop.login1", path.c_str(), "org.freedesktop.login1.Session", "SetBrightness", arg, nullptr, G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, +[](GObject *o, GAsyncResult *r, gpointer) { GError *e = nullptr; if (GVariant *v = g_dbus_connection_call_finish(G_DBUS_CONNECTION(o), r, &e)) g_variant_unref(v); else { fprintf(stderr, "flash: %s\n", e->message); g_error_free(e); } }, nullptr);
	else if (GVariant *v = g_dbus_connection_call_sync(bus, "org.freedesktop.login1", path.c_str(), "org.freedesktop.login1.Session", "SetBrightness", arg, nullptr, G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, nullptr)) g_variant_unref(v);
	g_object_unref(bus);
	/* Whatever goes wrong, the light doesn't stay on */
	if (on && !stay) app.ledTimer = g_timeout_add(7000, [](gpointer) -> gboolean { app.ledTimer = 0; setLed(false); return G_SOURCE_REMOVE; }, nullptr);
}

/* Switched on by hand as a torch: leave it alone */
bool torchIsOn() { g_autofree char *t = nullptr; return g_file_get_contents((std::string(kLed) + "/brightness").c_str(), &t, nullptr, nullptr) && atoi(t) > 0; }

std::string settingsFile() { return std::string(g_get_user_config_dir()) + "/kamera.ini"; }

void showFlashMode()
{
	static const char *icon[] = { "kamera-flash-off-symbolic", "kamera-flash-auto-symbolic", "kamera-flash-on-symbolic" }, *text[] = { "Flash off", "Flash automatic", "Flash on" };
	gtk_button_set_icon_name(GTK_BUTTON(app.flashButton), icon[app.flashMode]); gtk_widget_set_tooltip_text(app.flashButton, text[app.flashMode]); gtk_accessible_update_property(GTK_ACCESSIBLE(app.flashButton), GTK_ACCESSIBLE_PROPERTY_LABEL, text[app.flashMode], -1);
	if (app.flashMode) gtk_widget_add_css_class(app.flashButton, "on"); else gtk_widget_remove_css_class(app.flashButton, "on");
	gtk_widget_set_visible(app.flashButton, !app.front && g_file_test(kLed, G_FILE_TEST_IS_DIR));
}

void nextFlashMode()
{
	app.flashMode = (app.flashMode + 1) % 3; showFlashMode(); if (!app.open) gtk_label_set_text(GTK_LABEL(app.hint), gtk_widget_get_tooltip_text(app.flashButton));
	GKeyFile *k = g_key_file_new(); g_key_file_load_from_file(k, settingsFile().c_str(), G_KEY_FILE_NONE, nullptr); g_key_file_set_integer(k, "Camera", "Flash", app.flashMode); g_mkdir_with_parents(g_get_user_config_dir(), 0700); g_key_file_save_to_file(k, settingsFile().c_str(), nullptr); g_key_file_unref(k);
}

/* ---------------------------------------------------------------- video */
void setMode(bool video); void startVideo();

void showVideoState()
{
	const bool on = app.recorder.running() || app.stopping;
	if (app.video) gtk_widget_add_css_class(app.shutter, "video"); else gtk_widget_remove_css_class(app.shutter, "video");
	if (on) gtk_widget_add_css_class(app.shutter, "recording"); else gtk_widget_remove_css_class(app.shutter, "recording");
	if (on) gtk_widget_add_css_class(app.hint, "recording"); else gtk_widget_remove_css_class(app.hint, "recording");
	for (GtkWidget *w : { app.flip, app.thumb, app.mode, app.flashButton }) { gtk_widget_set_sensitive(w, !on); gtk_widget_set_opacity(w, on ? 0 : 1); }
	gtk_widget_set_tooltip_text(app.shutter, on ? "Stop" : app.video ? "Record a video" : "Take a picture"); gtk_widget_set_sensitive(app.shutter, !app.stopping); updatePills();
}

void videoDone(bool ok)
{
	app.stopping = false; app.cam->recording = false; setLed(false); if (app.keepAwake) { gtk_application_uninhibit(gtk_window_get_application(app.window), app.keepAwake); app.keepAwake = 0; }
	fprintf(stderr, "video: %d images, %d lost (%d chip too slow, %d never came), %s, %s\n", app.recorder.images(), app.recorder.lost(), app.recorder.full(), app.recorder.late(), app.recorder.speed().c_str(), ok ? "saved" : app.recorder.error().c_str());
	Recorder &r = app.recorder; const bool good = ok && r.images() > 0;
	if (good) {
		GBytes *b = g_bytes_new(r.small.data(), r.small.size()); GdkPixbuf *p = gdk_pixbuf_new_from_bytes(b, GDK_COLORSPACE_RGB, FALSE, 8, r.smallWidth, r.smallHeight, r.smallWidth * 3); g_bytes_unref(b);
		GdkPixbuf *t = gdk_pixbuf_rotate_simple(p, app.videoTurn == 90 ? GDK_PIXBUF_ROTATE_CLOCKWISE : app.videoTurn == 180 ? GDK_PIXBUF_ROTATE_UPSIDEDOWN : app.videoTurn == 270 ? GDK_PIXBUF_ROTATE_COUNTERCLOCKWISE : GDK_PIXBUF_ROTATE_NONE); g_object_unref(p); showThumbnail(app.videoPath, t);
	}
	app.cam->focusContinuous(); gtk_label_set_text(GTK_LABEL(app.hint), good ? "" : r.images() < 10 ? "Recording did not start, please try again" : "The video could not be saved"); showVideoState(); pauseOrGoOn();
	if (app.quitAfter && app.window) gtk_window_close(app.window); else if (app.video && app.active) app.recorder.prepare(app.cam->imageWidth(), app.cam->imageHeight());
	/* For tests: to the photos and back, then the next video */
	if (app.again > 0 && app.again--) {
		g_timeout_add(300, [](gpointer) -> gboolean { setMode(false); return G_SOURCE_REMOVE; }, nullptr); g_timeout_add(1300, [](gpointer) -> gboolean { setMode(true); return G_SOURCE_REMOVE; }, nullptr);
		g_timeout_add(2800, [](gpointer) -> gboolean { startVideo(); return G_SOURCE_REMOVE; }, nullptr);
	}
}

void startVideo()
{
	if (app.recorder.running() || app.stopping || app.cam->current() < 0) return;
	GDateTime *now = g_date_time_new_now_local(); g_autofree char *name = g_date_time_format(now, "VID_%Y%m%d_%H%M%S.mp4"); g_date_time_unref(now); const std::string dir = pictureFolder(); g_mkdir_with_parents(dir.c_str(), 0755);
	app.videoPath = dir + "/" + name; app.videoTurn = pictureRotation(app.cam->lenses()[app.cam->current()]);
	app.recorder.setZoom(app.crop); if (!app.recorder.start(app.videoPath, app.cam->imageWidth(), app.cam->imageHeight(), app.videoTurn, true)) { fprintf(stderr, "video: %s\n", app.recorder.error().c_str()); gtk_label_set_text(GTK_LABEL(app.hint), "Recording isn't possible"); return; }
	app.cam->recording = true; if (!app.front && app.flashMode == 2 && !torchIsOn()) setLed(true, true);
	app.keepAwake = gtk_application_inhibit(gtk_window_get_application(app.window), app.window, static_cast<GtkApplicationInhibitFlags>(GTK_APPLICATION_INHIBIT_IDLE | GTK_APPLICATION_INHIBIT_SUSPEND), "Recording a video"); showVideoState();
}

void stopVideo()
{
	if (!app.recorder.running() || app.stopping) return;
	app.stopping = true; app.cam->recording = false; app.recorder.stop(videoDone); showVideoState();
}

void setMode(bool video)
{
	if (video == app.video) return;
	app.video = video; if (app.textButton) gtk_widget_set_visible(app.textButton, !video); const int now = app.cam->current(); if (now >= 0) useLens(now); showVideoState();
}

void takePicture()
{
	if (app.video) { if (app.recorder.running()) stopVideo(); else startVideo(); return; }
	const bool light = !app.front && gtk_widget_get_visible(app.flashButton) && (app.flashMode == 2 || (app.flashMode == 1 && app.cam->lightLevel() > 500)) && !torchIsOn();
	if (app.open >= 3 || !app.cam->shoot(0, light)) return;
	if (light) setLed(true);
	app.open++; app.cropOfShots.push_back(app.crop); app.flash = true; gtk_widget_set_sensitive(app.shutter, FALSE); gtk_label_set_text(GTK_LABEL(app.hint), light ? "Hold still …" : app.cam->canFocus() && app.cam->focusState() < 2 ? "Focusing …" : app.cam->lightLevel() > 200 ? "Hold still …" : ""); gtk_widget_queue_draw(app.view);
	g_timeout_add(4500, [](gpointer) -> gboolean { if (!app.window) return G_SOURCE_REMOVE; gtk_widget_set_sensitive(app.shutter, app.open < 3); app.flash = false; gtk_widget_queue_draw(app.view); return G_SOURCE_REMOVE; }, nullptr);
}

/* ---------------------------------------------------------------- lenses */
void updatePills()
{
	GtkWidget *c; while ((c = gtk_widget_get_first_child(app.pills))) gtk_box_remove(GTK_BOX(app.pills), c);
	const auto &l = app.cam->lenses(); const bool only = app.recorder.running() || app.stopping; if (app.front) { gtk_widget_set_visible(app.pills, FALSE); return; }
	gtk_widget_set_visible(app.pills, TRUE);
	for (size_t i = 0; i < l.size(); i++) {
		if (l[i].front || (only && static_cast<int>(i) != app.cam->current())) continue; /* a video stays with its lens */
		char t[16]; const bool on = static_cast<int>(i) == app.cam->current(); const double z = on ? app.zoom : l[i].zoom; const bool whole = std::abs(z - std::round(z)) < 0.05;
		if (whole) snprintf(t, sizeof(t), on ? "%.0f×" : "%.0f", z); else { snprintf(t, sizeof(t), on ? "%.1f×" : "%.1f", z); if (!on && t[0] == '0') memmove(t, t + 1, strlen(t)); }
		GtkWidget *b = gtk_button_new_with_label(t); gtk_widget_add_css_class(b, "pill-lens"); if (on) gtk_widget_add_css_class(b, "on"); gtk_widget_set_valign(b, GTK_ALIGN_CENTER); gtk_accessible_update_property(GTK_ACCESSIBLE(b), GTK_ACCESSIBLE_PROPERTY_LABEL, l[i].name.c_str(), -1);
		g_signal_connect(b, "clicked", G_CALLBACK(+[](GtkButton *, gpointer n) { g_idle_add([](gpointer n) -> gboolean { const int i = GPOINTER_TO_INT(n); setZoom(app.cam->lenses()[i].zoom); return G_SOURCE_REMOVE; }, n); }), GINT_TO_POINTER(static_cast<int>(i))); gtk_box_append(GTK_BOX(app.pills), b);
	}
}

void dropTexture() { { std::lock_guard<std::mutex> g(app.previewLock); app.have = false; } if (app.texture) { g_object_unref(app.texture); app.texture = nullptr; } }

} /* namespace */

void useLens(int index)
{
	/* A picture is still being taken: change the lens afterwards. Or another app has the camera: try again */
	app.wantedLens = index;
	auto later = [](guint ms) { if (!app.lensTimer) app.lensTimer = g_timeout_add(ms, [](gpointer) -> gboolean {
		if (!app.window || !app.active) { app.lensTimer = 0; return G_SOURCE_REMOVE; }
		if (app.cam->busy()) return G_SOURCE_CONTINUE;
		app.lensTimer = 0; const int now = app.cam->current(); const auto &l = app.cam->lenses();
		if (now < 0 || l[app.wantedLens].front != l[now].front) useLens(app.wantedLens); else setZoom(app.zoom);
		return G_SOURCE_REMOVE; }, nullptr); };
	if (app.cam->current() >= 0 && app.cam->busy()) { later(60); return; }
	dropTexture(); app.focusTime = 0; app.ev = 0;
	if (!app.cam->start(index, app.video)) { gtk_label_set_text(GTK_LABEL(app.hint), "The camera is in use"); gtk_widget_queue_draw(app.view); later(1000); return; }
	const Lens &l = app.cam->lenses()[index]; if (l.front || app.front) app.zoom = l.zoom; app.crop = std::max(app.zoom / l.zoom, 1.0); app.front = l.front; app.rotation = l.rotation; if (!l.front) app.backLens = index; if (!app.open) gtk_label_set_text(GTK_LABEL(app.hint), ""); updatePills(); showFlashMode(); gtk_widget_queue_draw(app.view);
	if (app.video) app.recorder.prepare(app.cam->imageWidth(), app.cam->imageHeight()); else app.recorder.letGo();
}

/* The lens follows the zoom: the longest one which still shows enough, with a little reserve against switching to and fro */
void setZoom(double zoom)
{
	const auto &l = app.cam->lenses(); const int now = app.cam->current(); if (now < 0) return;
	/* One lens per video, from there it's only the picture that gets larger */
	if (app.recorder.running() || app.stopping) { app.zoom = std::clamp<double>(zoom, l[now].zoom, app.front ? 5 : 10); app.crop = app.zoom / l[now].zoom; app.recorder.setZoom(app.crop); updatePills(); gtk_widget_queue_draw(app.view); return; }
	if (app.front) { app.zoom = std::clamp(zoom, 1.0, 5.0); app.crop = app.zoom / l[now].zoom; gtk_widget_queue_draw(app.view); return; }
	double least = 1; for (const Lens &x : l) if (!x.front) least = std::min<double>(least, x.zoom);
	zoom = std::clamp(zoom, least, 10.0); int best = now; double z = 0;
	for (size_t i = 0; i < l.size(); i++) { const double from = l[i].zoom * (static_cast<int>(i) == now ? 0.97 : 0.999); if (!l[i].front && from <= zoom && l[i].zoom > z) { best = i; z = l[i].zoom; } }
	app.zoom = zoom; if (best != now) { useLens(best); return; }
	app.crop = std::max(zoom / l[now].zoom, 1.0); updatePills(); gtk_widget_queue_draw(app.view);
}

namespace {

void flipCamera()
{
	const auto &l = app.cam->lenses(); if (app.front) { app.zoom = l[app.backLens].zoom; useLens(app.backLens); return; }
	for (size_t i = 0; i < l.size(); i++) if (l[i].front) { useLens(i); return; }
}

/* The camera needs a lot of power: it runs only while the app can be seen */
void pauseOrGoOn()
{
	if (!app.window) return;
	const bool want = !app.covered && !gtk_window_is_suspended(app.window); if (want == app.active) return;
	/* Leaving the app ends the video, videoDone() comes back here */
	if (!want && (app.recorder.running() || app.stopping)) { stopVideo(); return; }
	if (!want && app.cam->busy()) { if (!app.away) app.away = g_timeout_add(500, [](gpointer) -> gboolean { app.away = 0; pauseOrGoOn(); return G_SOURCE_REMOVE; }, nullptr); return; }
	app.active = want; if (!want) { app.recorder.letGo(); dropTexture(); app.cam->stop(); fprintf(stderr, "paused\n"); return; }
	if (app.front) { app.front = false; flipCamera(); } else useLens(app.backLens);
}

/* A tap: focus there. The coordinates are turned back into those of the sensor. */
void tapped(GtkGestureClick *, int, double x, double y, gpointer)
{
	if (app.moved || !app.texture || app.cam->current() < 0) return; /* GTK reports a click even after a drag or a pinch */
	const double W = gtk_widget_get_width(app.view), H = gtk_widget_get_height(app.view), tw = gdk_texture_get_width(app.texture), th = gdk_texture_get_height(app.texture); const bool turned = app.rotation % 180; const double k = std::min(W / (turned ? th : tw), H / (turned ? tw : th)) * app.crop * (app.video ? Converter::kReserve : 1);
	double u = (x - W / 2) / k, v = (y - H / 2) / k; if (app.front) u = -u; const double a = -app.rotation * M_PI / 180, sx = u * std::cos(a) - v * std::sin(a), sy = u * std::sin(a) + v * std::cos(a); const double nx = sx / tw + .5, ny = sy / th + .5; if (nx < 0 || ny < 0 || nx > 1 || ny > 1) return;
	app.cam->focusAt(nx, ny); if (app.ev != 0) app.cam->setBrightness(0);
	app.ev = 0; app.fx = x; app.fy = y; app.focusTime = g_get_monotonic_time(); gtk_widget_queue_draw(app.view); if (app.focusTimer) g_source_remove(app.focusTimer);
	app.focusTimer = g_timeout_add(250, [](gpointer) -> gboolean {
		const double age = (g_get_monotonic_time() - app.focusTime) / 1e6; if (age > 3) { if (app.focusTime) { app.focusTime = 0; gtk_widget_queue_draw(app.view); } }
		if (age < 10) return G_SOURCE_CONTINUE;
		app.cam->focusContinuous(); app.ev = 0; app.focusTimer = 0; return G_SOURCE_REMOVE; }, nullptr);
}

void sensorChanged()
{
	if (!app.sensor) return;
	GVariant *v = g_dbus_proxy_get_cached_property(app.sensor, "AccelerometerOrientation"); if (!v) return;
	const std::string s = g_variant_get_string(v, nullptr); g_variant_unref(v); if (s == "normal") app.device = 0; else if (s == "left-up") app.device = 90; else if (s == "bottom-up") app.device = 180; else if (s == "right-up") app.device = 270;
}

const char *kCss = R"(
window.kamera { background: #000; color: #fff; }
.shutter { min-width: 72px; min-height: 72px; padding: 0; border-radius: 99px; background: #fff; border: 5px solid #000; outline: 3px solid #fff; outline-offset: 0px; }
.shutter:active { background: #bbb; } .shutter:disabled { background: #777; opacity: 1; }
.round { min-width: 52px; min-height: 52px; padding: 0; border-radius: 99px; background: rgba(255,255,255,.14); color: #fff; } .thumb { border-radius: 99px; }
.small-round { min-width: 40px; min-height: 40px; padding: 0; border-radius: 99px; background: none; color: #fff; } .small-round.on { color: #ffd54a; }
.pill-lens { min-width: 34px; min-height: 34px; padding: 0 2px; border-radius: 99px; background: rgba(0,0,0,.45); color: #fff; font-size: 12px; font-weight: 700; } .pill-lens.on { min-width: 42px; min-height: 42px; color: #ffd54a; font-size: 13px; }
.pill-code { border-radius: 99px; background: #fff; color: #000; padding: 6px 16px; font-size: 13px; font-weight: 700; } .pill-code:active { background: #bbb; }
.hint { font-size: 13px; opacity: .85; } .hint.recording { color: #ff3b30; font-weight: 700; opacity: 1; }
.shutter.video { background: #ff3b30; } .shutter.video.recording { background: linear-gradient(#ff3b30, #ff3b30) no-repeat center / 24px 24px, #000; }
.mode { background: rgba(255,255,255,.10); border-radius: 99px; padding: 3px; } .mode toggle { border-radius: 99px; min-height: 30px; padding: 0 16px; font-size: 13px; font-weight: 700; color: #fff; } .mode toggle:checked { background: #fff; color: #000; }
)";

/* ---------------------------------------------------------------- codes: a pill above the picture says what a tap on it does */
std::string wifiField(const std::string &t, char key)
{
	/* WIFI:S:name;T:WPA;P:password;; with \ before ; , : and \ inside a value */
	std::string v; size_t i = 5; while (i < t.size()) { const bool mine = t[i] == key && i + 1 < t.size() && t[i + 1] == ':'; size_t j = t.find(':', i); if (j == std::string::npos) break; std::string x; for (j++; j < t.size() && t[j] != ';'; j++) { if (t[j] == '\\' && j + 1 < t.size()) j++; x += t[j]; } if (mine) return x; i = j + 1; }
	return v;
}

bool isLink(const std::string &t) { for (const char *s : { "http://", "https://", "tel:", "mailto:", "geo:", "sms:" }) if (g_ascii_strncasecmp(t.c_str(), s, strlen(s)) == 0) return true; return false; }

void codeFound(const std::string &text)
{
	app.codeSeen = g_get_monotonic_time(); if (text == app.codeText && gtk_widget_get_visible(app.code)) return;
	app.codeText = text; std::string label;
	if (g_ascii_strncasecmp(text.c_str(), "WIFI:", 5) == 0) label = "Join Wi-Fi " + wifiField(text, 'S');
	else if (g_ascii_strncasecmp(text.c_str(), "http", 4) == 0 && isLink(text)) { g_autoptr(GUri) u = g_uri_parse(text.c_str(), G_URI_FLAGS_NONE, nullptr); label = std::string("Open ") + (u && g_uri_get_host(u) ? g_uri_get_host(u) : text.c_str()); }
	else if (isLink(text)) label = "Open " + text;
	else label = "Copy: " + text;
	gtk_button_set_label(GTK_BUTTON(app.code), label.c_str()); GtkWidget *l = gtk_button_get_child(GTK_BUTTON(app.code)); if (GTK_IS_LABEL(l)) { gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END); gtk_label_set_max_width_chars(GTK_LABEL(l), 30); gtk_label_set_single_line_mode(GTK_LABEL(l), TRUE); }
	gtk_widget_set_visible(app.code, TRUE);
}

void codeTapped()
{
	const std::string t = app.codeText; gtk_widget_set_visible(app.code, FALSE);
	if (g_ascii_strncasecmp(t.c_str(), "WIFI:", 5) == 0) {
		const std::string name = wifiField(t, 'S'), key = wifiField(t, 'P'); std::vector<const char *> a = { "nmcli", "device", "wifi", "connect", name.c_str() }; if (!key.empty()) { a.push_back("password"); a.push_back(key.c_str()); } a.push_back(nullptr);
		const bool ok = !name.empty() && g_spawn_async(nullptr, const_cast<char **>(a.data()), nullptr, static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL), nullptr, nullptr, nullptr, nullptr);
		gtk_label_set_text(GTK_LABEL(app.hint), ok ? ("Joining " + name + " …").c_str() : "That Wi-Fi code could not be used");
	} else if (isLink(t)) {
		GtkUriLauncher *l = gtk_uri_launcher_new(t.c_str()); gtk_uri_launcher_launch(l, app.window, nullptr, nullptr, nullptr); g_object_unref(l);
	} else {
		gdk_clipboard_set_text(gtk_widget_get_clipboard(app.code), t.c_str()); gtk_label_set_text(GTK_LABEL(app.hint), "Copied");
	}
}

/* ---------------------------------------------------------------- text: the text button reads what the picture shows, a sheet offers it for copying */
void textFound(const std::string &text)
{
	app.textAsked = 0; gtk_widget_set_sensitive(app.textButton, TRUE);
	if (text.empty()) { gtk_label_set_text(GTK_LABEL(app.hint), "No text found"); return; }
	gtk_label_set_text(GTK_LABEL(app.hint), ""); app.textRead = text;
	AdwDialog *d = adw_dialog_new(); adw_dialog_set_title(d, "Text"); adw_dialog_set_content_width(d, 360);
	GtkWidget *view = adw_toolbar_view_new(); adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), adw_header_bar_new());
	GtkWidget *label = gtk_label_new(text.c_str()); gtk_label_set_selectable(GTK_LABEL(label), TRUE); gtk_label_set_wrap(GTK_LABEL(label), TRUE); gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR); gtk_label_set_xalign(GTK_LABEL(label), 0); gtk_label_set_yalign(GTK_LABEL(label), 0);
	gtk_widget_set_margin_start(label, 18); gtk_widget_set_margin_end(label, 18); gtk_widget_set_margin_top(label, 6); gtk_widget_set_margin_bottom(label, 12);
	GtkWidget *scroll = gtk_scrolled_window_new(); gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC); gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE); gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 420); gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), label);
	adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), scroll);
	GtkWidget *copy = gtk_button_new_with_label("Copy all"); gtk_widget_add_css_class(copy, "pill"); gtk_widget_add_css_class(copy, "suggested-action"); gtk_widget_set_halign(copy, GTK_ALIGN_CENTER); gtk_widget_set_margin_top(copy, 8); gtk_widget_set_margin_bottom(copy, 14);
	g_signal_connect(copy, "clicked", G_CALLBACK(+[](GtkButton *b, gpointer dialog) {
		gdk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(b)), app.textRead.c_str()); gtk_label_set_text(GTK_LABEL(app.hint), "Copied"); adw_dialog_close(ADW_DIALOG(dialog));
	}), d);
	adw_toolbar_view_add_bottom_bar(ADW_TOOLBAR_VIEW(view), copy); adw_dialog_set_child(d, view); adw_dialog_present(d, GTK_WIDGET(app.window));
}

void readText()
{
	if (app.textAsked || !app.texts) return;
	app.textAsked = g_get_monotonic_time(); app.texts->ask(); gtk_widget_set_sensitive(app.textButton, FALSE); gtk_label_set_text(GTK_LABEL(app.hint), "Reading the text …");
}

gboolean tick(gpointer)
{
	/* no picture came, or reading it never ended: the button works again */
	if (app.textAsked && g_get_monotonic_time() - app.textAsked > 40000000) { app.textAsked = 0; gtk_widget_set_sensitive(app.textButton, TRUE); gtk_label_set_text(GTK_LABEL(app.hint), "The text could not be read"); }
	if (app.code && gtk_widget_get_visible(app.code) && g_get_monotonic_time() - app.codeSeen > 3000000) gtk_widget_set_visible(app.code, FALSE);
	const float p = app.progress; if (app.open && p > 0) { char t[40]; snprintf(t, sizeof(t), "Saving … %d %%", static_cast<int>(p * 100)); gtk_label_set_text(GTK_LABEL(app.hint), t); }
	if (app.recorder.running()) {
		const int s = app.recorder.started() ? static_cast<int>((g_get_monotonic_time() - app.recorder.started() / 1000) / 1000000) : 0; char t[40]; snprintf(t, sizeof(t), "● %d:%02d", s / 60, s % 60); gtk_label_set_text(GTK_LABEL(app.hint), t);
		if (app.recordFor && s >= app.recordFor) { app.quitAfter = !app.again; stopVideo(); }
	}
	/* The camera hardware can stop without a word. Then start it again; a video goes on with a short gap, a photo is taken again */
	const int silent = app.cam && app.active ? app.cam->silence() : 0;
	/* While images have been flowing for a video, 8 missing ones are enough to know */
	if (silent > (app.recorder.running() ? (app.cam->flowing() ? 270 : 700) : 1500)) {
		fprintf(stderr, "no images for %d ms, starting the camera again: %s; %s\n", silent, app.cam->holders().c_str(), app.recorder.state().c_str());
		const int lens = app.cam->current(); const bool shooting = app.cam->busy(); dropTexture(); if (!app.cam->start(lens, app.video)) useLens(lens); else if (shooting) app.cam->shoot(0, app.led);
	}
	return G_SOURCE_CONTINUE;
}

void openCam()
{
	app.recorder.ended = videoDone;	/* also when it ends by itself: light off, button free */
	app.cam = std::make_unique<Cam>();
	app.cam->onPreview = [](const Preview &p, uint64_t token) { uint64_t old = 0; bool drop = false, post = false; { std::lock_guard<std::mutex> g(app.previewLock); if (app.have) { old = app.token; drop = true; } app.preview = p; app.token = token; app.have = true; if (!app.scheduled) { app.scheduled = true; post = true; } } if (drop) app.cam->release(old); if (post) g_idle_add_full(G_PRIORITY_DEFAULT, showPreview, nullptr, nullptr); };
	app.cam->onImage = [](const Preview &view, const uint8_t *image, int64_t time, uint64_t token) { if (!app.recorder.push(view, image, time, [token] { if (app.cam) app.cam->release(token); })) app.cam->release(token); };
	app.cam->onBurst = [](std::unique_ptr<Burst> b) { g_idle_add(burstReady, b.release()); };
}

/* The lenses can only be listed while no other app uses one */
void firstLens()
{
	const auto &l = app.cam->lenses(); int first = -1; for (size_t i = 0; i < l.size(); i++) { if (!l[i].front && l[i].zoom == 1) app.backLens = first = i; } for (size_t i = 0; i < l.size(); i++) if (first < 0 || (!app.lensArgument.empty() && l[i].model == app.lensArgument)) first = i;
	if (first >= 0) useLens(first); else {
		gtk_label_set_text(GTK_LABEL(app.hint), "The camera is in use");
		g_timeout_add(1500, [](gpointer) -> gboolean { if (app.window && app.active) { app.cam.reset(); openCam(); } if (app.window) firstLens(); return G_SOURCE_REMOVE; }, nullptr);
	}
}

void activate(GtkApplication *gtk, gpointer)
{
	if (app.window) { gtk_window_present(app.window); return; }
	adw_style_manager_set_color_scheme(adw_style_manager_get_default(), ADW_COLOR_SCHEME_FORCE_DARK); GtkCssProvider *css = gtk_css_provider_new(); gtk_css_provider_load_from_string(css, kCss); gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	openCam();
	app.worker = std::thread(work);

	app.window = GTK_WINDOW(adw_application_window_new(gtk)); gtk_window_set_title(app.window, "Camera"); gtk_window_set_default_size(app.window, 360, 720); gtk_widget_add_css_class(GTK_WIDGET(app.window), "kamera");
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0); GtkWidget *over = gtk_overlay_new(); app.view = GTK_WIDGET(g_object_new(view_get_type(), nullptr)); gtk_widget_set_hexpand(app.view, TRUE); gtk_overlay_set_child(GTK_OVERLAY(over), app.view);
	app.pills = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10); gtk_widget_set_halign(app.pills, GTK_ALIGN_CENTER); gtk_widget_set_valign(app.pills, GTK_ALIGN_END); gtk_widget_set_margin_bottom(app.pills, 12); gtk_overlay_add_overlay(GTK_OVERLAY(over), app.pills);
	app.code = gtk_button_new(); gtk_widget_add_css_class(app.code, "pill-code"); gtk_widget_set_halign(app.code, GTK_ALIGN_CENTER); gtk_widget_set_valign(app.code, GTK_ALIGN_START); gtk_widget_set_margin_top(app.code, 12); gtk_widget_set_visible(app.code, FALSE); gtk_overlay_add_overlay(GTK_OVERLAY(over), app.code);
	g_signal_connect(app.code, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) { codeTapped(); }), nullptr); app.codes = std::make_unique<CodeReader>(codeFound);
	GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0); gtk_widget_set_size_request(top, -1, 44); gtk_widget_set_vexpand(top, TRUE);
	app.flashButton = gtk_button_new(); gtk_widget_add_css_class(app.flashButton, "small-round"); gtk_widget_set_halign(app.flashButton, GTK_ALIGN_START); gtk_widget_set_valign(app.flashButton, GTK_ALIGN_END); gtk_widget_set_margin_start(app.flashButton, 14); gtk_widget_set_margin_bottom(app.flashButton, 6); gtk_widget_set_vexpand(app.flashButton, TRUE); gtk_box_append(GTK_BOX(top), app.flashButton);
	{ GtkWidget *gap = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0); gtk_widget_set_hexpand(gap, TRUE); gtk_box_append(GTK_BOX(top), gap); }
	app.textButton = gtk_button_new_from_icon_name("text-x-generic-symbolic"); gtk_widget_add_css_class(app.textButton, "small-round"); gtk_widget_set_valign(app.textButton, GTK_ALIGN_END); gtk_widget_set_margin_end(app.textButton, 14); gtk_widget_set_margin_bottom(app.textButton, 6); gtk_widget_set_tooltip_text(app.textButton, "Read the text in the picture");
	gtk_box_append(GTK_BOX(top), app.textButton); g_signal_connect(app.textButton, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) { readText(); }), nullptr); app.texts = std::make_unique<TextReader>(textFound);
	{ GKeyFile *k = g_key_file_new(); if (g_key_file_load_from_file(k, settingsFile().c_str(), G_KEY_FILE_NONE, nullptr)) app.flashMode = std::clamp(g_key_file_get_integer(k, "Camera", "Flash", nullptr), 0, 2); g_key_file_unref(k); } if (app.flashArgument >= 0) app.flashMode = app.flashArgument;
	showFlashMode(); g_signal_connect(app.flashButton, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) { nextFlashMode(); }), nullptr);
	gtk_box_append(GTK_BOX(box), top); gtk_box_append(GTK_BOX(box), over);
	app.hint = gtk_label_new(""); gtk_widget_add_css_class(app.hint, "hint"); gtk_widget_set_margin_top(app.hint, 10); gtk_box_append(GTK_BOX(box), app.hint);
	app.mode = adw_toggle_group_new(); gtk_widget_add_css_class(app.mode, "mode"); gtk_widget_set_halign(app.mode, GTK_ALIGN_CENTER); gtk_widget_set_margin_top(app.mode, 8);
	for (const char *name : { "photo", "video" }) { AdwToggle *t = adw_toggle_new(); adw_toggle_set_name(t, name); adw_toggle_set_label(t, name[0] == 'p' ? "Photo" : "Video"); adw_toggle_group_add(ADW_TOGGLE_GROUP(app.mode), t); }
	adw_toggle_group_set_active_name(ADW_TOGGLE_GROUP(app.mode), app.video ? "video" : "photo"); g_signal_connect(app.mode, "notify::active", G_CALLBACK(+[](AdwToggleGroup *g, GParamSpec *, gpointer) { setMode(g_strcmp0(adw_toggle_group_get_active_name(g), "video") == 0); }), nullptr);
	GtkWidget *bar = gtk_center_box_new(); gtk_widget_set_margin_start(bar, 36); gtk_widget_set_margin_end(bar, 36); gtk_widget_set_margin_top(bar, 10); gtk_widget_set_margin_bottom(bar, 14); gtk_widget_set_vexpand(bar, TRUE); gtk_widget_set_valign(bar, GTK_ALIGN_CENTER);
	app.thumb = gtk_button_new_from_icon_name("image-x-generic-symbolic"); app.shutter = gtk_button_new(); app.flip = gtk_button_new_from_icon_name("emblem-synchronizing-symbolic"); if (!gtk_icon_theme_has_icon(gtk_icon_theme_get_for_display(gdk_display_get_default()), "emblem-synchronizing-symbolic")) gtk_button_set_icon_name(GTK_BUTTON(app.flip), "view-refresh-symbolic");
	gtk_widget_add_css_class(app.thumb, "round"); gtk_widget_add_css_class(app.flip, "round"); gtk_widget_add_css_class(app.shutter, "shutter"); for (GtkWidget *w : { app.thumb, app.shutter, app.flip }) gtk_widget_set_valign(w, GTK_ALIGN_CENTER);
	gtk_widget_set_tooltip_text(app.thumb, "Last picture"); gtk_widget_set_tooltip_text(app.shutter, "Take a picture"); gtk_widget_set_tooltip_text(app.flip, "Switch between front and back");
	gtk_center_box_set_start_widget(GTK_CENTER_BOX(bar), app.thumb); gtk_center_box_set_center_widget(GTK_CENTER_BOX(bar), app.shutter); gtk_center_box_set_end_widget(GTK_CENTER_BOX(bar), app.flip); gtk_box_append(GTK_BOX(box), bar); gtk_box_append(GTK_BOX(box), app.mode); gtk_widget_set_margin_bottom(app.mode, 26); showVideoState(); adw_application_window_set_content(ADW_APPLICATION_WINDOW(app.window), box);

	g_signal_connect(app.shutter, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) { takePicture(); }), nullptr); g_signal_connect(app.flip, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) { flipCamera(); }), nullptr);
	g_signal_connect(app.thumb, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) { if (app.lastPicture.empty()) return; GFile *f = g_file_new_for_path(app.lastPicture.c_str()); GtkFileLauncher *l = gtk_file_launcher_new(f); gtk_file_launcher_launch(l, app.window, nullptr, nullptr, nullptr); g_object_unref(l); g_object_unref(f); }), nullptr);
	GtkGesture *tap = gtk_gesture_click_new(); g_signal_connect(tap, "released", G_CALLBACK(tapped), nullptr); gtk_widget_add_controller(app.view, GTK_EVENT_CONTROLLER(tap));
	/* up and down after a tap: brighter and darker */
	GtkGesture *drag = gtk_gesture_drag_new(); g_signal_connect(drag, "drag-begin", G_CALLBACK(+[](GtkGestureDrag *, double, double, gpointer) { app.evStart = app.ev; app.moved = false; }), nullptr);
	g_signal_connect(drag, "drag-update", G_CALLBACK(+[](GtkGestureDrag *, double dx, double dy, gpointer) { if (std::hypot(dx, dy) > 14) app.moved = true; if (app.pinching || !app.focusTime || std::abs(dy) < 14) return; app.ev = std::clamp(app.evStart - (dy - std::copysign(14, dy)) / 60, -2.5, 2.5); app.cam->setBrightness(app.ev); app.focusTime = g_get_monotonic_time(); gtk_widget_queue_draw(app.view); }), nullptr); gtk_widget_add_controller(app.view, GTK_EVENT_CONTROLLER(drag));
	GtkGesture *pinch = gtk_gesture_zoom_new(); g_signal_connect(pinch, "begin", G_CALLBACK(+[](GtkGesture *, GdkEventSequence *, gpointer) { app.pinchStart = app.zoom; app.moved = app.pinching = true; app.focusTime = 0; }), nullptr);
	g_signal_connect(pinch, "end", G_CALLBACK(+[](GtkGesture *, GdkEventSequence *, gpointer) { app.pinching = false; }), nullptr); g_signal_connect(pinch, "cancel", G_CALLBACK(+[](GtkGesture *, GdkEventSequence *, gpointer) { app.pinching = false; }), nullptr);
	g_signal_connect(pinch, "scale-changed", G_CALLBACK(+[](GtkGestureZoom *, double scale, gpointer) { setZoom(app.pinchStart * scale); }), nullptr); gtk_widget_add_controller(app.view, GTK_EVENT_CONTROLLER(pinch));
	GtkEventController *keys = gtk_event_controller_key_new(); gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
	g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey *, guint key, guint, GdkModifierType, gpointer) -> gboolean { if (key == GDK_KEY_space || key == GDK_KEY_AudioLowerVolume || key == GDK_KEY_AudioRaiseVolume || key == GDK_KEY_WebCam) { takePicture(); return TRUE; } if (key == GDK_KEY_Back || key == GDK_KEY_Escape) { gtk_window_close(app.window); return TRUE; } return FALSE; }), nullptr); gtk_widget_add_controller(GTK_WIDGET(app.window), keys);
	/* The camera needs a lot of power: only while the app is in front */
	g_signal_connect(app.window, "notify::suspended", G_CALLBACK(+[](GtkWindow *, GParamSpec *, gpointer) { pauseOrGoOn(); }), nullptr);
	g_signal_connect(app.window, "notify::is-active", G_CALLBACK(+[](GtkWindow *w, GParamSpec *, gpointer) { if (app.away) { g_source_remove(app.away); app.away = 0; } if (gtk_window_is_active(w)) { app.covered = false; pauseOrGoOn(); } else app.away = g_timeout_add(2500, [](gpointer) -> gboolean { app.away = 0; app.covered = true; pauseOrGoOn(); return G_SOURCE_REMOVE; }, nullptr); }), nullptr);
	g_signal_connect(app.window, "close-request", G_CALLBACK(+[](GtkWindow *w, gpointer) -> gboolean {
		/* Finish the picture first, out of sight */
		if (!app.cropOfShots.empty() && !app.closing) {
			app.closing = g_get_monotonic_time(); gtk_widget_set_visible(GTK_WIDGET(w), FALSE);
			g_timeout_add(100, [](gpointer) -> gboolean { if (app.window && !app.cropOfShots.empty() && g_get_monotonic_time() - app.closing < 8000000) return G_SOURCE_CONTINUE; if (app.window) gtk_window_close(app.window); return G_SOURCE_REMOVE; }, nullptr); return TRUE;
		}
		if (app.recorder.running() || app.stopping) { app.quitAfter = true; gtk_widget_set_visible(GTK_WIDGET(w), FALSE); stopVideo(); return TRUE; }
		if (app.lensTimer) { g_source_remove(app.lensTimer); app.lensTimer = 0; }
		setLed(false); dropTexture(); app.cam->stop(); if (app.away) { g_source_remove(app.away); app.away = 0; } app.window = nullptr; return FALSE; }), nullptr);
	g_dbus_proxy_new_for_bus(G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, nullptr, "net.hadess.SensorProxy", "/net/hadess/SensorProxy", "net.hadess.SensorProxy", nullptr, +[](GObject *, GAsyncResult *r, gpointer) { app.sensor = g_dbus_proxy_new_for_bus_finish(r, nullptr); if (!app.sensor) return; g_signal_connect(app.sensor, "g-properties-changed", G_CALLBACK(+[](GDBusProxy *, GVariant *, char **, gpointer) { sensorChanged(); }), nullptr); g_dbus_proxy_call(app.sensor, "ClaimAccelerometer", nullptr, G_DBUS_CALL_FLAGS_NONE, -1, nullptr, +[](GObject *o, GAsyncResult *r, gpointer) { if (GVariant *v = g_dbus_proxy_call_finish(G_DBUS_PROXY(o), r, nullptr)) g_variant_unref(v); sensorChanged(); }, nullptr); }, nullptr);
	g_timeout_add(80, tick, nullptr);
	/* Test: draw at the full rate of the screen, so that a screen update falls into every camera image */
	if (g_getenv("KAMERA_BUSY")) gtk_widget_add_tick_callback(app.view, [](GtkWidget *w, GdkFrameClock *, gpointer) -> gboolean { gtk_widget_queue_draw(w); return G_SOURCE_CONTINUE; }, nullptr, nullptr); g_timeout_add(1200, findLastPicture, nullptr); gtk_window_present(app.window);

	if (app.lensArgument == "none") return; /* for tests */
	firstLens();
	if (app.shootAfter >= 0) g_timeout_add(app.shootAfter, [](gpointer) -> gboolean { if (app.cam->current() < 0) return G_SOURCE_CONTINUE; app.quitAfter = !app.video; takePicture(); return G_SOURCE_REMOVE; }, nullptr);
}

} /* namespace */

int main(int argc, char **argv)
{
	/* For tests: --lens=MODEL, --shoot=MILLISECONDS takes a picture and quits, --flash=0..2, --record=SECONDS with --shoot makes a video instead */
	for (int i = 1; i < argc; i++) { const std::string a = argv[i]; if (a.starts_with("--lens=")) app.lensArgument = a.substr(7); else if (a.starts_with("--shoot=")) app.shootAfter = atoi(a.c_str() + 8); else if (a.starts_with("--again=")) app.again = atoi(a.c_str() + 8); else if (a.starts_with("--flash=")) app.flashArgument = atoi(a.c_str() + 8); else if (a.starts_with("--record=")) { app.video = true; app.recordFor = atoi(a.c_str() + 9); } }
	app.started = g_get_monotonic_time(); AdwApplication *gtk = adw_application_new("page.grus.Kamera", app.shootAfter >= 0 ? G_APPLICATION_NON_UNIQUE : G_APPLICATION_DEFAULT_FLAGS); g_signal_connect(gtk, "activate", G_CALLBACK(activate), nullptr);
	/* Ended from outside: close as with the back key, so that the light goes off and a video gets its end */
	for (int sig : { SIGTERM, SIGINT, SIGHUP }) g_unix_signal_add(sig, [](gpointer) -> gboolean { if (app.window) gtk_window_close(app.window); else exit(0); return G_SOURCE_CONTINUE; }, nullptr);
	const int r = g_application_run(G_APPLICATION(gtk), 1, argv); { std::lock_guard<std::mutex> g(app.jobLock); app.quit = true; } app.jobReady.notify_one(); if (app.worker.joinable()) app.worker.join();
	app.cam.reset(); g_object_unref(gtk); return r;
}
