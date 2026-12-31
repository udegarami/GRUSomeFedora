// SPDX-License-Identifier: GPL-3.0-or-later
/* LD_PRELOAD for GTK 4 apps: list everything a finger can press, with its size.
 * A test writes a name into /tmp/audit4-req; the list goes to /tmp/targets-NAME.tsv, same columns as spytargets.c
 * (window type, widget type, width, height, x, y, shown width, shown height, usable, text, style classes). */
#define _GNU_SOURCE
#include <gtk/gtk.h>
#include <glib/gstdio.h>

static FILE *out;

static const char *text_of(GtkWidget *w, int depth) {
	if (GTK_IS_BUTTON(w) && gtk_button_get_label(GTK_BUTTON(w))) return gtk_button_get_label(GTK_BUTTON(w));
	if (GTK_IS_BUTTON(w) && gtk_button_get_icon_name(GTK_BUTTON(w))) return gtk_button_get_icon_name(GTK_BUTTON(w));
	if (GTK_IS_MENU_BUTTON(w) && gtk_menu_button_get_icon_name(GTK_MENU_BUTTON(w))) return gtk_menu_button_get_icon_name(GTK_MENU_BUTTON(w));
	if (GTK_IS_LABEL(w)) return gtk_label_get_text(GTK_LABEL(w));
	if (GTK_IS_IMAGE(w) && gtk_image_get_icon_name(GTK_IMAGE(w))) return gtk_image_get_icon_name(GTK_IMAGE(w));
	if (gtk_widget_get_tooltip_text(w)) return gtk_widget_get_tooltip_text(w);
	if (depth < 5) for (GtkWidget *c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
		const char *r = gtk_widget_get_mapped(c) ? text_of(c, depth + 1) : NULL; if (r && *r) return r;
	}
	return NULL;
}

static gboolean pressable(GtkWidget *w) {
	if (GTK_IS_BUTTON(w) || GTK_IS_SWITCH(w) || GTK_IS_RANGE(w) || GTK_IS_CHECK_BUTTON(w) || GTK_IS_DROP_DOWN(w)) return TRUE;
	/* a menu button is drawn by the button inside it; a text field counts once, not its inner text */
	if (GTK_IS_ENTRY(w) || GTK_IS_SEARCH_ENTRY(w) || GTK_IS_SPIN_BUTTON(w) || GTK_IS_PASSWORD_ENTRY(w)) return TRUE;
	if (GTK_IS_LIST_BOX_ROW(w)) return gtk_list_box_row_get_activatable(GTK_LIST_BOX_ROW(w));
	return FALSE;
}

static void walk(GtkWidget *w, GtkWidget *top) {
	if (!gtk_widget_get_mapped(w) || gtk_widget_get_opacity(w) < 0.05) return;
	graphene_rect_t b;
	if (pressable(w) && gtk_widget_compute_bounds(w, top, &b) && b.size.width > 1 && b.size.height > 1) {
		graphene_rect_t r = b, tb = GRAPHENE_RECT_INIT(0, 0, gtk_widget_get_width(top), gtk_widget_get_height(top));
		gboolean shown = graphene_rect_intersection(&r, &tb, &r);
		g_auto(GStrv) cl = gtk_widget_get_css_classes(w); g_autofree char *c = g_strjoinv(".", cl);
		const char *t = text_of(w, 0); g_autofree char *t1 = g_strdelimit(g_strndup(t ? t : "", 40), "\t\n", ' ');
		if (shown) fprintf(out, "%s\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%s\t.%s\n", G_OBJECT_TYPE_NAME(top), G_OBJECT_TYPE_NAME(w), (int)b.size.width, (int)b.size.height,
			(int)b.origin.x, (int)b.origin.y, (int)r.size.width, (int)r.size.height, gtk_widget_is_sensitive(w), t1, c);
	}
	for (GtkWidget *c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) walk(c, top);
}

static gboolean poll(gpointer unused) {
	g_autofree char *name = NULL;
	if (!g_file_get_contents("/tmp/audit4-req", &name, NULL, NULL)) return G_SOURCE_CONTINUE;
	g_unlink("/tmp/audit4-req"); g_strstrip(name);
	g_autofree char *path = g_strdup_printf("/tmp/targets-%s.tsv", name);
	out = fopen(path, "w"); if (!out) return G_SOURCE_CONTINUE;
	GListModel *tl = gtk_window_get_toplevels();
	for (guint i = 0; i < g_list_model_get_n_items(tl); i++) { g_autoptr(GtkWidget) w = g_list_model_get_item(tl, i); if (gtk_widget_get_mapped(w)) { fprintf(out, "#window\t%s\t%d\t%d\n", G_OBJECT_TYPE_NAME(w), gtk_widget_get_width(w), gtk_widget_get_height(w)); walk(w, w); } }
	fclose(out); out = NULL;
	g_autofree char *done = g_strconcat(path, ".done", NULL); g_file_set_contents(done, "", 0, NULL);
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void start(void) { g_timeout_add(150, poll, NULL); }
