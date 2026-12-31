/*
 * grus-keep: keeps a GTK 4 app ready after its window was closed, the way a phone keeps apps.
 *
 * Loaded with LD_PRELOAD and only active when GRUS_KEEP is set, for apps picked one by one, each
 * with its own user unit (grus-keep-calendar.service). What it does:
 *  - closing the main window hides it; the app stays, opening it again shows the same window
 *    (tenths of a second instead of building everything anew);
 *  - GRUS_KEEP=warm: after its start as a background service the app builds its window once
 *    without showing it, so even the first opening is quick;
 *  - a window unseen for six hours is thrown away and built anew, so it never shows old things;
 *  - when memory gets short (under 400 MB to give out), an app that nobody looks at leaves.
 * Not for apps that do something while they are open (scan for networks, play, record).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <gio/gio.h>
#include <glib-unix.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>

#define UNSEEN_MAX (6 * 60 * 60) /* s; then the hidden window is built anew, so it never shows old things */
#define WARM_DELAY 1500         /* ms */
#define MEMORY_CHECK 120        /* s */
#define MEMORY_FLOOR (400 * 1024) /* kB the system can still give out */

static GApplication *app;
static gboolean      warm;        /* build the window ahead of the first opening */
static gboolean      warming;     /* the app is building its window for later */
static GObject      *kept;        /* the hidden main window */
static guint         leave_id;

static void     (*real_present) (void *window);
static void     (*real_set_visible) (void *widget, gboolean visible);
static gboolean (*widget_get_visible) (void *widget);
static void     (*window_destroy) (void *window);


static gboolean
is_a (gpointer object, const char *type_name)
{
  GType type = g_type_from_name (type_name);

  return type && object && G_TYPE_CHECK_INSTANCE_TYPE (object, type);
}


static gboolean
has_windows (void)
{
  void *(*get_windows) (void *application) = dlsym (RTLD_NEXT, "gtk_application_get_windows");

  return get_windows && get_windows (app) != NULL;
}


static gboolean
is_main_window (gpointer window)
{
  gpointer parent = NULL;
  gboolean modal = FALSE;

  if (!is_a (window, "GtkApplicationWindow"))
    return FALSE;

  g_object_get (window, "transient-for", &parent, "modal", &modal, NULL);
  g_clear_object (&parent);
  return parent == NULL && !modal;
}


static gboolean on_warm (gpointer unused);


static gboolean
hidden (void)
{
  return kept && !widget_get_visible (kept);
}


/* Unseen for hours: a fresh window instead of the old one */
static gboolean
on_stale (gpointer unused)
{
  leave_id = 0;
  if (hidden ()) {
    window_destroy (kept);
    kept = NULL;
    if (warm)
      g_timeout_add_full (G_PRIORITY_LOW, WARM_DELAY, on_warm, NULL, NULL);
  }
  return G_SOURCE_REMOVE;
}


/*
 * Memory is short: what nobody looks at goes first. Asked from the kernel's own number because
 * GLib's fallback monitor (no low-memory-monitor service here) cries wolf with 2.7 GB to spare.
 */
static gboolean
on_memory_check (gpointer unused)
{
  g_autofree char *info = NULL;
  const char *line;
  guint64 available = G_MAXUINT64;

  if (!hidden () && has_windows ())
    return G_SOURCE_CONTINUE;

  if (g_file_get_contents ("/proc/meminfo", &info, NULL, NULL) && (line = strstr (info, "MemAvailable:")))
    available = g_ascii_strtoull (line + strlen ("MemAvailable:"), NULL, 10);

  if (available < MEMORY_FLOOR) {
    if (kept)
      window_destroy (kept);
    g_application_quit (app);
    return G_SOURCE_REMOVE;
  }
  return G_SOURCE_CONTINUE;
}


static void
on_kept_gone (gpointer unused, GObject *where_the_object_was)
{
  if (kept == where_the_object_was)
    kept = NULL;
}


/* After the app's own handlers: they may have said no (unsaved work), then this isn't reached */
static gboolean
on_close_request (GObject *window, gpointer unused)
{
  if (!is_main_window (window))
    return FALSE;

  real_set_visible (window, FALSE);
  if (kept != window) {
    if (kept)
      g_object_weak_unref (kept, on_kept_gone, NULL);
    kept = window;
    g_object_weak_ref (kept, on_kept_gone, NULL);
  }
  g_clear_handle_id (&leave_id, g_source_remove);
  leave_id = g_timeout_add_seconds (UNSEEN_MAX, on_stale, NULL);
  return TRUE;
}


static void
on_window_added (GApplication *application, GObject *window, gpointer unused)
{
  if (is_a (window, "GtkApplicationWindow") &&
      !g_signal_handler_find (window, G_SIGNAL_MATCH_FUNC, 0, 0, NULL, on_close_request, NULL))
    g_signal_connect (window, "close-request", G_CALLBACK (on_close_request), NULL);
}


/* For tests: SIGUSR1 closes the window the way the shell would (only with GRUS_KEEP_TEST) */
static gboolean
on_test_close (gpointer unused)
{
  void (*window_close) (void *window) = dlsym (RTLD_NEXT, "gtk_window_close");
  void *(*get_active) (void *application) = dlsym (RTLD_NEXT, "gtk_application_get_active_window");
  void *window = get_active ? get_active (app) : NULL;

  if (window && window_close)
    window_close (window);
  return G_SOURCE_CONTINUE;
}


static gboolean
on_warm (gpointer unused)
{
  /* Somebody opened it meanwhile: nothing to prepare */
  if (kept || has_windows ())
    return G_SOURCE_REMOVE;

  warming = TRUE;
  g_application_activate (app);
  warming = FALSE;
  return G_SOURCE_REMOVE;
}


static void
on_startup (GApplication *application, gpointer unused)
{
  const char *mode = g_getenv ("GRUS_KEEP");

  if (!is_a (application, "GtkApplication"))
    return;

  real_present = dlsym (RTLD_NEXT, "gtk_window_present");
  real_set_visible = dlsym (RTLD_NEXT, "gtk_widget_set_visible");
  widget_get_visible = dlsym (RTLD_NEXT, "gtk_widget_get_visible");
  window_destroy = dlsym (RTLD_NEXT, "gtk_window_destroy");
  if (!real_present || !real_set_visible || !widget_get_visible || !window_destroy)
    return;

  app = application;
  g_application_hold (app);
  g_signal_connect (app, "window-added", G_CALLBACK (on_window_added), NULL);
  g_timeout_add_seconds (MEMORY_CHECK, on_memory_check, NULL);
  warm = g_strcmp0 (mode, "warm") == 0;
  if (warm)
    g_timeout_add_full (G_PRIORITY_LOW, WARM_DELAY, on_warm, NULL, NULL);
  if (g_getenv ("GRUS_KEEP_TEST"))
    g_unix_signal_add (SIGUSR1, on_test_close, NULL);
  /* What the app starts itself shall behave as usual */
  g_unsetenv ("GRUS_KEEP");
  g_unsetenv ("LD_PRELOAD");
}


/* The one place every GApplication passes */
int
g_application_run (GApplication *application, int argc, char **argv)
{
  static int (*real_run) (GApplication *, int, char **);

  if (!real_run)
    real_run = dlsym (RTLD_NEXT, "g_application_run");
  if (g_getenv ("GRUS_KEEP") && !app)
    g_signal_connect_after (application, "startup", G_CALLBACK (on_startup), NULL);
  return real_run (application, argc, argv);
}


static gboolean
swallow (gpointer window)
{
  if (!warming || !is_main_window (window))
    return FALSE;

  /* Built, not shown: as if it had been closed a moment ago */
  if (kept != window) {
    kept = window;
    g_object_weak_ref (kept, on_kept_gone, NULL);
  }
  return TRUE;
}


void
gtk_window_present (void *window)
{
  if (!real_present)
    real_present = dlsym (RTLD_NEXT, "gtk_window_present");
  if (app && swallow (window))
    return;
  real_present (window);
}


void
gtk_widget_set_visible (void *widget, gboolean visible)
{
  if (!real_set_visible)
    real_set_visible = dlsym (RTLD_NEXT, "gtk_widget_set_visible");
  if (app && visible && swallow (widget))
    return;
  real_set_visible (widget, visible);
}
