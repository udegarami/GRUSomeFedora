// SPDX-License-Identifier: GPL-3.0-or-later
/* LD_PRELOAD: list everything a finger can press, with its size.
 * A test writes a name into /tmp/audit-req; the list goes to $AUDIT_DIR/targets-NAME.tsv
 * (window type, widget type, width, height, x, y, shown width, shown height, usable, text, style classes). */
#define _GNU_SOURCE
#include <gtk/gtk.h>
#include <glib/gstdio.h>

static FILE *out;

static const char *text_of(GtkWidget *w, int depth) {
	if (GTK_IS_BUTTON(w) && gtk_button_get_label(GTK_BUTTON(w))) return gtk_button_get_label(GTK_BUTTON(w));
	if (GTK_IS_LABEL(w)) return gtk_label_get_text(GTK_LABEL(w));
	if (GTK_IS_IMAGE(w)) { const char *n = NULL; if (gtk_image_get_storage_type(GTK_IMAGE(w)) == GTK_IMAGE_ICON_NAME) gtk_image_get_icon_name(GTK_IMAGE(w), &n, NULL); if (n) return n; }
	if (gtk_widget_get_tooltip_text(w)) return gtk_widget_get_tooltip_text(w);
	if (GTK_IS_CONTAINER(w) && depth < 5) {
		GList *l = gtk_container_get_children(GTK_CONTAINER(w)); const char *r = NULL;
		for (GList *i = l; i && !r; i = i->next) if (gtk_widget_get_mapped(i->data)) r = text_of(i->data, depth + 1);
		g_list_free(l); if (r && *r) return r;
	}
	return NULL;
}

/* smallest font of a text as it is drawn, in px (markup and style rules included) */
static double text_px(GtkLabel *l) {
	double least = 0; PangoLayoutIter *it = pango_layout_get_iter(gtk_label_get_layout(l));
	do { PangoLayoutRun *r = pango_layout_iter_get_run_readonly(it); if (!r) continue;
		PangoFontDescription *d = pango_font_describe_with_absolute_size(r->item->analysis.font); double px = pango_font_description_get_size(d) / (double)PANGO_SCALE;
		pango_font_description_free(d); if (px > 0 && (least == 0 || px < least)) least = px;
	} while (pango_layout_iter_next_run(it));
	pango_layout_iter_free(it); return least;
}

static gboolean pressable(GtkWidget *w) {
	if (GTK_IS_BUTTON(w) || GTK_IS_SWITCH(w) || GTK_IS_RANGE(w) || GTK_IS_ENTRY(w)) return TRUE;
	if (GTK_IS_LIST_BOX_ROW(w)) return gtk_list_box_row_get_activatable(GTK_LIST_BOX_ROW(w));
	if (GTK_IS_FLOW_BOX_CHILD(w)) return !GTK_IS_BUTTON(gtk_bin_get_child(GTK_BIN(w)));
	return FALSE;
}

static void walk(GtkWidget *w, GtkWidget *top, gpointer unused) {
	if (!gtk_widget_get_mapped(w) || gtk_widget_get_opacity(w) < 0.05) return;
	if (pressable(w)) {
		GtkAllocation a; gtk_widget_get_allocation(w, &a); int x = 0, y = 0;
		if (gtk_widget_translate_coordinates(w, top, 0, 0, &x, &y) && a.width > 1 && a.height > 1) {
			GdkRectangle r = { x, y, a.width, a.height };
			/* what the things around it leave to be seen (lists that scroll, pages that slide) */
			for (GtkWidget *p = gtk_widget_get_parent(w); p; p = gtk_widget_get_parent(p)) {
				GtkAllocation pa; int px = 0, py = 0; gtk_widget_get_allocation(p, &pa);
				if (!gtk_widget_translate_coordinates(p, top, 0, 0, &px, &py)) continue;
				GdkRectangle pr = { px, py, pa.width, pa.height }; if (!gdk_rectangle_intersect(&r, &pr, &r)) { r.width = r.height = 0; break; }
			}
			GString *c = g_string_new(NULL); GList *cl = gtk_style_context_list_classes(gtk_widget_get_style_context(w));
			for (GList *i = cl; i; i = i->next) g_string_append_printf(c, ".%s", (char *)i->data); g_list_free(cl);
			const char *t = text_of(w, 0); g_autofree char *t1 = g_strdelimit(g_strndup(t ? t : "", 40), "\t\n", ' ');
			if (r.width > 0 && r.height > 0)
				fprintf(out, "%s\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%s\t%s\n", G_OBJECT_TYPE_NAME(top), G_OBJECT_TYPE_NAME(w), a.width, a.height, x, y, r.width, r.height,
					gtk_widget_is_sensitive(w), t1, c->str);
			g_string_free(c, TRUE);
		}
	}
	if (GTK_IS_LABEL(w) && *gtk_label_get_text(GTK_LABEL(w))) {
		GtkAllocation a; gtk_widget_get_allocation(w, &a); int x = 0, y = 0; double px = text_px(GTK_LABEL(w));
		g_autofree char *t = g_strdelimit(g_strndup(gtk_label_get_text(GTK_LABEL(w)), 40), "\t\n", ' ');
		if (px > 0 && a.width > 1 && gtk_widget_translate_coordinates(w, top, 0, 0, &x, &y)) fprintf(out, "#text\t%s\t%.1f\t%d\t%d\t%s\n", G_OBJECT_TYPE_NAME(top), px, x, y, t);
	}
	if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), (GtkCallback)walk, top);
}

static gboolean poll(gpointer unused) {
	g_autofree char *name = NULL;
	if (!g_file_get_contents("/tmp/audit-req", &name, NULL, NULL)) return G_SOURCE_CONTINUE;
	g_unlink("/tmp/audit-req"); g_strstrip(name);
	g_autofree char *path = g_strdup_printf("%s/targets-%s.tsv", g_getenv("AUDIT_DIR") ? g_getenv("AUDIT_DIR") : "/tmp", name);
	out = fopen(path, "w"); if (!out) return G_SOURCE_CONTINUE;
	GList *tl = gtk_window_list_toplevels();
	for (GList *i = tl; i; i = i->next) if (gtk_widget_get_mapped(i->data)) walk(i->data, i->data, NULL);
	g_list_free(tl); fclose(out); out = NULL;
	g_autofree char *done = g_strconcat(path, ".done", NULL); g_file_set_contents(done, "", 0, NULL);
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void start(void) { g_timeout_add(150, poll, NULL); }
