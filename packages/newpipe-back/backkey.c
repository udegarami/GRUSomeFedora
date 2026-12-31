// SPDX-License-Identifier: GPL-3.0-or-later
/* Android apps with an unpatched Android Translation Layer (NewPipe): the Back key.
 * That version only knows a "back" button in its title bar, and phones don't show the title bar. Loaded into the app with
 * LD_PRELOAD (flatpak override, see install.sh): every window gets a key handler for Back and Escape; a dialog is
 * closed, else the app gets onBackPressed() like from the button. Open menus take Escape themselves (GTK).
 * On its first page NewPipe answers Back with finish(): the program would end at once, and with it music in the
 * background. That is held back here: nothing changes, so grus-back shows the home page and closes the app only at a
 * second swipe. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdbool.h>
#include <gtk/gtk.h>
#include "jni.h"

/* ---- finish() of the first page, called by Back ---- */
#define SYM(name) dlsym(RTLD_DEFAULT, name)
static gint64 back_at; static void (*real_finish)(JNIEnv *, jobject, jlong);
struct kept { jobject activity; jlong window; };
static JNIEnv *jni(void) { JNIEnv *(*get)(void) = (JNIEnv *(*)(void))SYM("get_jni_env"); return get ? get() : NULL; }
/* Java has marked the activity as finished and forgotten its window: undo */
static gboolean restore(gpointer data) {
	struct kept *k = data; JNIEnv *env = jni(); jclass c = (*env)->GetObjectClass(env, k->activity);
	jfieldID fin = (*env)->GetFieldID(env, c, "finishing", "Z"), win = fin ? (*env)->GetFieldID(env, c, "window", "Landroid/view/Window;") : NULL;
	jobject w = win ? (*env)->GetObjectField(env, k->activity, win) : NULL; jclass wc = w ? (*env)->GetObjectClass(env, w) : NULL;
	jfieldID nat = wc ? (*env)->GetFieldID(env, wc, "native_window", "J") : NULL;
	if (nat) { (*env)->SetLongField(env, w, nat, k->window); (*env)->SetBooleanField(env, k->activity, fin, JNI_FALSE); }
	else { (*env)->ExceptionClear(env); real_finish(env, k->activity, k->window); }
	if (wc) (*env)->DeleteLocalRef(env, wc);
	if (w) (*env)->DeleteLocalRef(env, w);
	(*env)->DeleteLocalRef(env, c); (*env)->DeleteGlobalRef(env, k->activity); g_free(k); return G_SOURCE_REMOVE;
}
static JNICALL void finish(JNIEnv *env, jobject activity, jlong window) {
	jboolean (*root)(JNIEnv *, jobject) = (jboolean (*)(JNIEnv *, jobject))SYM("Java_android_app_Activity_isTaskRoot");
	bool by_back = back_at && g_get_monotonic_time() - back_at < G_USEC_PER_SEC; back_at = 0;
	if (by_back && root && root(env, activity)) {
		struct kept *k = g_new(struct kept, 1); k->activity = (*env)->NewGlobalRef(env, activity); k->window = window;
		g_message("grus-back: first page, stays open"); g_idle_add(restore, k); return;
	}
	real_finish(env, activity, window);
}
static void hook_finish(void) {
	static bool done; JNIEnv *env; if (done || !(env = jni())) return;
	done = true; real_finish = (void (*)(JNIEnv *, jobject, jlong))SYM("Java_android_app_Activity_nativeFinish"); if (!real_finish) return;
	jclass c = (*env)->FindClass(env, "android/app/Activity"); JNINativeMethod m = { "nativeFinish", "(J)V", (void *)finish };
	if (!c || (*env)->RegisterNatives(env, c, &m, 1)) { (*env)->ExceptionClear(env); g_message("grus-back: finish() not hooked"); }
	if (c) (*env)->DeleteLocalRef(env, c);
}

/* ---- the key ---- */

static gboolean run_back(gpointer win) {
	GtkWindow *w = win;
	if (gtk_window_get_transient_for(w)) gtk_window_close(w);
	else {
		void (*back)(void) = (void (*)(void))SYM("current_activity_back_pressed");
		if (back && gtk_widget_get_mapped(GTK_WIDGET(w))) { hook_finish(); back_at = g_get_monotonic_time(); back(); }
	}
	g_object_unref(w); return G_SOURCE_REMOVE;
}
static gboolean pressed(GtkEventControllerKey *k, guint key, guint code, GdkModifierType mod, gpointer win) {
	(void)k; (void)code; (void)mod;
	if (key != GDK_KEY_Back && key != GDK_KEY_Escape) return FALSE;
	/* not from inside the key handler: the window may go away */
	if (!g_object_get_data(win, "grus-back-due")) { g_object_set_data(win, "grus-back-due", win); g_idle_add(run_back, g_object_ref(win)); }
	return TRUE;
}
static void released(GtkEventControllerKey *k, guint key, guint code, GdkModifierType mod, gpointer win) {
	(void)k; (void)key; (void)code; (void)mod; g_object_set_data(win, "grus-back-due", NULL);
}
void gtk_window_present(GtkWindow *w) {
	static void (*real)(GtkWindow *);
	if (!real) real = (void (*)(GtkWindow *))dlsym(RTLD_NEXT, "gtk_window_present");
	if (w && !g_object_get_data(G_OBJECT(w), "grus-back")) {
		GtkEventController *k = gtk_event_controller_key_new(); gtk_event_controller_set_propagation_phase(k, GTK_PHASE_CAPTURE);
		g_signal_connect(k, "key-pressed", G_CALLBACK(pressed), w); g_signal_connect(k, "key-released", G_CALLBACK(released), w);
		gtk_widget_add_controller(GTK_WIDGET(w), k); g_object_set_data(G_OBJECT(w), "grus-back", k);
	}
	if (real) real(w);
}
