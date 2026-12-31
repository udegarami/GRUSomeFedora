// SPDX-License-Identifier: GPL-3.0-or-later
/* grus-portal-accent: tells apps GNOME's accent colour (org.gnome.desktop.interface accent-color).
 * Apps ask the desktop portal for it; Phosh's own portal is not in Fedora and the GTK one doesn't know accent colours.
 * This is a portal backend with that single setting; xdg-desktop-portal asks it first and the GTK one for the rest
 * (/etc/xdg/xdg-desktop-portal/phosh-portals.conf). Started over D-Bus when needed. */
#include <gio/gio.h>
#include <string.h>

#define NAME "org.freedesktop.impl.portal.desktop.grus"
#define PATH "/org/freedesktop/portal/desktop"
#define IFACE "org.freedesktop.impl.portal.Settings"
#define NS "org.freedesktop.appearance"
#define KEY "accent-color"

static const char xml[] = "<node><interface name='" IFACE "'>"
	"<method name='ReadAll'><arg type='as' name='namespaces' direction='in'/><arg type='a{sa{sv}}' name='value' direction='out'/></method>"
	"<method name='Read'><arg type='s' name='namespace' direction='in'/><arg type='s' name='key' direction='in'/><arg type='v' name='value' direction='out'/></method>"
	"<signal name='SettingChanged'><arg type='s' name='namespace'/><arg type='s' name='key'/><arg type='v' name='value'/></signal>"
	"<property name='version' type='u' access='read'/></interface></node>";
/* the colours of libadwaita */
static const struct { const char *name; guint rgb; } colors[] = { { "blue", 0x3584e4 }, { "teal", 0x2190a4 }, { "green", 0x3a944a }, { "yellow", 0xc88800 },
	{ "orange", 0xed5b00 }, { "red", 0xe62d42 }, { "pink", 0xd56199 }, { "purple", 0x9141ac }, { "slate", 0x6f8396 } };
static GSettings *settings; static GMainLoop *loop;

static GVariant *color(void) {
	g_autofree char *name = g_settings_get_string(settings, KEY); guint c = colors[0].rgb;
	for (guint i = 0; i < G_N_ELEMENTS(colors); i++) if (!g_strcmp0(name, colors[i].name)) c = colors[i].rgb;
	return g_variant_new("(ddd)", (c >> 16) / 255., (c >> 8 & 255) / 255., (c & 255) / 255.);
}
/* "" = everything, "org.freedesktop.*" = all below */
static gboolean wanted(const char *const *list) {
	if (!list[0]) return TRUE;
	for (; *list; list++) {
		size_t n = strlen(*list);
		if (!n || !strcmp(*list, NS) || (n > 1 && g_str_has_suffix(*list, ".*") && !strncmp(*list, NS, n - 1))) return TRUE;
	}
	return FALSE;
}
static void call(GDBusConnection *b, const char *who, const char *path, const char *iface, const char *method, GVariant *args, GDBusMethodInvocation *inv, gpointer d) {
	(void)b; (void)who; (void)path; (void)iface; (void)d;
	if (!strcmp(method, "Read")) {
		const char *ns, *key; g_variant_get(args, "(&s&s)", &ns, &key);
		if (!strcmp(ns, NS) && !strcmp(key, KEY)) g_dbus_method_invocation_return_value(inv, g_variant_new("(v)", color()));
		else g_dbus_method_invocation_return_dbus_error(inv, "org.freedesktop.portal.Error.NotFound", "Requested setting not found");
		return;
	}
	g_autofree const char **list = NULL; GVariantBuilder all; g_variant_builder_init(&all, G_VARIANT_TYPE("a{sa{sv}}")); g_variant_get(args, "(^a&s)", &list);
	if (wanted(list)) {
		GVariantBuilder one; g_variant_builder_init(&one, G_VARIANT_TYPE_VARDICT); g_variant_builder_add(&one, "{sv}", KEY, color());
		g_variant_builder_add(&all, "{sa{sv}}", NS, &one);
	}
	g_dbus_method_invocation_return_value(inv, g_variant_new("(a{sa{sv}})", &all));
}
static GVariant *get(GDBusConnection *b, const char *who, const char *path, const char *iface, const char *prop, GError **e, gpointer d) {
	(void)b; (void)who; (void)path; (void)iface; (void)prop; (void)e; (void)d; return g_variant_new_uint32(1);
}
static const GDBusInterfaceVTable table = { .method_call = call, .get_property = get };
static void changed(GSettings *s, const char *key, gpointer bus) {
	(void)s; (void)key; g_dbus_connection_emit_signal(bus, NULL, PATH, IFACE, "SettingChanged", g_variant_new("(ssv)", NS, KEY, color()), NULL);
}
static void on_bus(GDBusConnection *b, const char *name, gpointer d) {
	(void)name; (void)d; g_autoptr(GDBusNodeInfo) info = g_dbus_node_info_new_for_xml(xml, NULL); g_autoptr(GError) e = NULL;
	if (!g_dbus_connection_register_object(b, PATH, info->interfaces[0], &table, NULL, NULL, &e)) { g_printerr("%s\n", e->message); g_main_loop_quit(loop); return; }
	g_signal_connect(settings, "changed::" KEY, G_CALLBACK(changed), b);
}
static void lost(GDBusConnection *b, const char *name, gpointer d) { (void)b; (void)name; (void)d; g_main_loop_quit(loop); }
int main(void) {
	settings = g_settings_new("org.gnome.desktop.interface"); loop = g_main_loop_new(NULL, FALSE);
	g_bus_own_name(G_BUS_TYPE_SESSION, NAME, G_BUS_NAME_OWNER_FLAGS_NONE, on_bus, NULL, lost, NULL, NULL); g_main_loop_run(loop); return 0;
}
