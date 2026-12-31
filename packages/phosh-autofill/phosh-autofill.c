/*
 * phosh-autofill: choose a login of the Bitwarden vault for the on-screen keyboard
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The keyboard starts this program when somebody taps the key:
 *
 *   phosh-autofill --app-id ID --title TITLE
 *       shows the logins, those for this application first. Prints the chosen one as a GVariant of type a{ss} with
 *       id, name, username and has-totp (never the password), or nothing.
 *   phosh-autofill --get password|username|totp --id ID
 *       prints one value of a login, without a window.
 *
 * The vault itself is the business of rbw (https://github.com/doy/rbw), an open source client for Bitwarden: it keeps the
 * keys in its agent and asks for the master password through the system's own dialog (pinentry).
 */

#include <adwaita.h>
#include <json-glib/json-glib.h>
#include <glib/gstdio.h>
#include <locale.h>
#include <stdio.h>
#include <string.h>

#ifndef APP_ID
#define APP_ID "mobi.phosh.Autofill"
#endif
#define LOCK_TIMEOUT "900"

/* ---- One login */

#define AF_TYPE_LOGIN (af_login_get_type ())
G_DECLARE_FINAL_TYPE (AfLogin, af_login, AF, LOGIN, GObject)

struct _AfLogin {
  GObject parent;

  char   *id;
  char   *name;
  char   *username;
  GStrv   hosts;
  char   *search;   /* everything that can be searched for, casefolded */
  int     score;    /* how well it fits the application, 0: not at all */
};
G_DEFINE_FINAL_TYPE (AfLogin, af_login, G_TYPE_OBJECT)


static void
af_login_finalize (GObject *object)
{
  AfLogin *self = AF_LOGIN (object);

  g_free (self->id);
  g_free (self->name);
  g_free (self->username);
  g_free (self->search);
  g_strfreev (self->hosts);

  G_OBJECT_CLASS (af_login_parent_class)->finalize (object);
}


static void
af_login_class_init (AfLoginClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = af_login_finalize;
}


static void
af_login_init (AfLogin *self)
{
}

/* ---- The window */

typedef struct {
  AdwApplication     *app;
  GtkWindow          *window;
  GtkStack           *stack;
  GtkSearchEntry     *search;
  GtkScrolledWindow  *scroll;
  GtkFilter          *filter;
  GtkFilterListModel *filtered;
  GListStore         *logins;
  AdwStatusPage      *problem;
  GtkButton          *problem_button;
  AdwComboRow        *server;
  AdwEntryRow        *address;
  AdwEntryRow        *email;
  GtkWidget          *sign_in;
  GtkLabel           *sign_in_error;
  AdwToastOverlay    *toasts;
  GCancellable       *cancellable;
  char               *needle;       /* casefolded text of the search entry */
  gboolean            chosen;

  char               *app_id;
  char               *title;
  char               *get;
  char               *id;
} App;

typedef void (*DoneFunc) (App *self, gboolean success, const char *out, const char *err);

typedef struct {
  App     *app;
  DoneFunc done;
} Call;


static const char *
rbw (void)
{
  return g_getenv ("RBW") ?: "rbw";
}


static void
on_call_done (GObject *source, GAsyncResult *res, gpointer data)
{
  g_autofree Call *call = data;
  g_autoptr (GError) err = NULL;
  g_autofree char *out = NULL, *problem = NULL;
  gboolean success;

  success = g_subprocess_communicate_utf8_finish (G_SUBPROCESS (source), res, &out, &problem, &err);
  if (g_error_matches (err, G_IO_ERROR, G_IO_ERROR_CANCELLED))
    return;
  if (success)
    success = g_subprocess_get_if_exited (G_SUBPROCESS (source)) && g_subprocess_get_exit_status (G_SUBPROCESS (source)) == 0;

  call->done (call->app, success, out ?: "", err ? err->message : problem ? g_strstrip (problem) : "");
}


/* Run rbw with these arguments, up to NULL */
static void G_GNUC_NULL_TERMINATED
call_rbw (App *self, DoneFunc done, const char *first, ...)
{
  g_autoptr (GPtrArray) argv = g_ptr_array_new ();
  g_autoptr (GSubprocess) process = NULL;
  g_autoptr (GError) err = NULL;
  Call *call;
  va_list list;

  g_ptr_array_add (argv, (gpointer) rbw ());
  va_start (list, first);
  for (const char *arg = first; arg; arg = va_arg (list, const char *))
    g_ptr_array_add (argv, (gpointer) arg);
  va_end (list);
  g_ptr_array_add (argv, NULL);

  process = g_subprocess_newv ((const char *const *) argv->pdata,
                               G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE, &err);
  if (!process) {
    done (self, FALSE, "", err->message);
    return;
  }

  call = g_new0 (Call, 1);
  call->app = self;
  call->done = done;
  g_subprocess_communicate_utf8_async (process, NULL, self->cancellable, on_call_done, call);
}

/* ---- Which logins fit the application? */

static GStrv
get_words (const char *text)
{
  g_autofree char *folded = g_utf8_casefold (text ?: "", -1);
  GStrvBuilder *builder = g_strv_builder_new ();
  const char *start = NULL;
  GStrv words;

  for (const char *p = folded; ; p = g_utf8_next_char (p)) {
    gboolean inside = *p && g_unichar_isalnum (g_utf8_get_char (p));

    if (inside && !start)
      start = p;
    if (!inside && start) {
      g_strv_builder_take (builder, g_strndup (start, p - start));
      start = NULL;
    }
    if (!*p)
      break;
  }

  words = g_strv_builder_end (builder);
  g_strv_builder_unref (builder);
  return words;
}


static gboolean
has_word (GStrv words, const char *word)
{
  return g_utf8_strlen (word, -1) >= 3 && g_strv_contains ((const char *const *) words, word);
}


/* "https://mail.example.org/login" -> "mail.example.org" */
static char *
get_host (const char *uri)
{
  g_autoptr (GUri) parsed = g_uri_parse (uri, G_URI_FLAGS_PARSE_RELAXED, NULL);
  const char *host = parsed ? g_uri_get_host (parsed) : NULL;

  if (host && *host)
    return g_utf8_casefold (host, -1);
  if (!strstr (uri, "://") && strchr (uri, '.'))
    return g_utf8_casefold (uri, strcspn (uri, "/:"));

  return NULL;
}


/* The part of the name which says who it is: "mail.posteo.de" -> "posteo", "www.bbc.co.uk" -> "bbc" */
static char *
get_owner (const char *host)
{
  static const char *const second_level[] = { "co", "com", "org", "net", "gov", "ac", "edu", "gob", "gouv", NULL };
  g_auto (GStrv) parts = g_strsplit (host, ".", -1);
  int n = g_strv_length (parts);

  if (n < 2)
    return g_strdup (host);
  if (n > 2 && strlen (parts[n - 1]) == 2 && g_strv_contains (second_level, parts[n - 2]))
    return g_strdup (parts[n - 3]);

  return g_strdup (parts[n - 2]);
}


static GKeyFile *
load_history (void)
{
  g_autofree char *path = g_build_filename (g_get_user_state_dir (), "phosh-autofill", "used", NULL);
  GKeyFile *history = g_key_file_new ();

  g_key_file_load_from_file (history, path, G_KEY_FILE_NONE, NULL);
  return history;
}


/* Remember which login was used in which application (only its number, nothing private) */
static void
save_history (App *self, AfLogin *login)
{
  g_autofree char *dir = g_build_filename (g_get_user_state_dir (), "phosh-autofill", NULL);
  g_autofree char *path = g_build_filename (dir, "used", NULL);
  g_autoptr (GKeyFile) history = load_history ();
  g_autoptr (GError) err = NULL;

  if (!self->app_id || !*self->app_id || strpbrk (self->app_id, "[]\n"))
    return;

  g_key_file_set_int64 (history, self->app_id, login->id, g_get_real_time () / G_USEC_PER_SEC);
  g_mkdir_with_parents (dir, 0700);
  if (!g_key_file_save_to_file (history, path, &err))
    g_warning ("Failed to save the history: %s", err->message);
}


static gboolean
is_browser (const char *app_id)
{
  static const char *const names[] = { "firefox", "epiphany", "chromium", "chrome", "brave", "vivaldi", "librewolf", "falkon", "angelfish", NULL };
  g_autofree char *folded = g_utf8_casefold (app_id ?: "", -1);

  for (int i = 0; names[i]; i++)
    if (strstr (folded, names[i]))
      return TRUE;

  return FALSE;
}


static int
get_score (App *self, AfLogin *login, GStrv app_words, GStrv title_words, GKeyFile *history)
{
  g_auto (GStrv) name_words = get_words (login->name);
  g_autofree char *app_id = g_utf8_casefold (self->app_id ?: "", -1);
  gboolean browser = is_browser (self->app_id);
  int score = 0;

  for (int i = 0; login->hosts[i]; i++) {
    g_autofree char *owner = get_owner (login->hosts[i]);

    /* androidapp://com.example.app */
    if (*app_id && g_str_equal (login->hosts[i], app_id))
      score = MAX (score, 100);
    if (!browser && has_word (app_words, owner))
      score = MAX (score, 80);
    if (has_word (title_words, owner))
      score = MAX (score, browser ? 80 : 60);
  }

  for (int i = 0; name_words[i]; i++) {
    if (!browser && has_word (app_words, name_words[i]))
      score = MAX (score, 70);
    if (has_word (title_words, name_words[i]))
      score = MAX (score, 50);
  }

  /* Chosen here before. In a browser that says little, but it decides between two that fit */
  if (self->app_id && g_key_file_has_key (history, self->app_id, login->id, NULL))
    score += browser ? (score ? 10 : 0) : 90;

  return score;
}


static int
compare_logins (gconstpointer a, gconstpointer b, gpointer data)
{
  const AfLogin *x = *(AfLogin **) a, *y = *(AfLogin **) b;

  if (x->score != y->score)
    return y->score - x->score;

  return g_utf8_collate (x->name, y->name) ?: g_strcmp0 (x->username, y->username);
}


static const char *
get_text (JsonObject *object, const char *member)
{
  JsonNode *node = json_object_get_member (object, member);

  if (!node || !JSON_NODE_HOLDS_VALUE (node) || json_node_get_value_type (node) != G_TYPE_STRING)
    return "";

  return json_node_get_string (node);
}


static GPtrArray *
parse_logins (App *self, const char *json, GError **error)
{
  g_autoptr (JsonParser) parser = json_parser_new ();
  g_autoptr (GPtrArray) logins = g_ptr_array_new_with_free_func (g_object_unref);
  g_autoptr (GKeyFile) history = load_history ();
  g_auto (GStrv) app_words = get_words (self->app_id);
  g_auto (GStrv) title_words = get_words (self->title);
  JsonArray *array;

  if (!json_parser_load_from_data (parser, json, -1, error))
    return NULL;
  if (!JSON_NODE_HOLDS_ARRAY (json_parser_get_root (parser))) {
    g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "The list of logins can't be read");
    return NULL;
  }

  array = json_node_get_array (json_parser_get_root (parser));
  for (guint i = 0; i < json_array_get_length (array); i++) {
    JsonNode *node = json_array_get_element (array, i);
    JsonObject *object;
    AfLogin *login;
    GStrvBuilder *hosts;
    GString *search;

    if (!JSON_NODE_HOLDS_OBJECT (node))
      continue;
    object = json_node_get_object (node);
    if (g_strcmp0 (get_text (object, "type"), "Login") != 0 || !*get_text (object, "id"))
      continue;

    login = g_object_new (AF_TYPE_LOGIN, NULL);
    login->id = g_strdup (get_text (object, "id"));
    login->name = g_strdup (get_text (object, "name"));
    login->username = g_strdup (get_text (object, "user"));

    hosts = g_strv_builder_new ();
    search = g_string_new (login->name);
    g_string_append_printf (search, " %s %s", login->username, get_text (object, "folder"));
    node = json_object_get_member (object, "uris");
    if (node && JSON_NODE_HOLDS_ARRAY (node)) {
      JsonArray *uris = json_node_get_array (node);

      for (guint k = 0; k < json_array_get_length (uris); k++) {
        JsonNode *uri = json_array_get_element (uris, k);
        char *host;

        if (!JSON_NODE_HOLDS_VALUE (uri) || json_node_get_value_type (uri) != G_TYPE_STRING)
          continue;
        host = get_host (json_node_get_string (uri));
        if (host) {
          g_string_append_printf (search, " %s", host);
          g_strv_builder_take (hosts, host);
        }
      }
    }
    login->hosts = g_strv_builder_end (hosts);
    g_strv_builder_unref (hosts);
    login->search = g_utf8_casefold (search->str, -1);
    g_string_free (search, TRUE);

    login->score = get_score (self, login, app_words, title_words, history);
    g_ptr_array_add (logins, login);
  }

  g_ptr_array_sort_with_data (logins, compare_logins, NULL);
  return g_steal_pointer (&logins);
}

/* ---- What happens */

static void check (App *self);
static void load (App *self);

static void
show_problem (App *self, const char *icon, const char *title, const char *text, const char *button)
{
  g_autofree char *escaped = g_markup_escape_text (text ?: "", -1);

  adw_status_page_set_icon_name (self->problem, icon);
  adw_status_page_set_title (self->problem, title);
  adw_status_page_set_description (self->problem, escaped);
  gtk_button_set_label (self->problem_button, button);
  gtk_stack_set_visible_child_name (self->stack, "problem");
}


static void
on_details (App *self, gboolean success, const char *out, const char *err)
{
  g_autoptr (JsonParser) parser = json_parser_new ();
  AfLogin *login = g_object_get_data (G_OBJECT (self->window), "login");
  g_autoptr (GVariant) result = NULL;
  g_autofree char *text = NULL;
  GVariantBuilder builder;
  gboolean totp = FALSE;

  if (!success) {
    show_problem (self, "dialog-error-symbolic", "This Didn’t Work", err, "Try Again");
    return;
  }

  if (json_parser_load_from_data (parser, out, -1, NULL) && JSON_NODE_HOLDS_OBJECT (json_parser_get_root (parser))) {
    JsonObject *object = json_node_get_object (json_parser_get_root (parser));
    JsonNode *data = json_object_get_member (object, "data");

    if (data && JSON_NODE_HOLDS_OBJECT (data))
      totp = *get_text (json_node_get_object (data), "totp") != '\0';
  }

  save_history (self, login);

  g_variant_builder_init (&builder, G_VARIANT_TYPE ("a{ss}"));
  g_variant_builder_add (&builder, "{ss}", "id", login->id);
  g_variant_builder_add (&builder, "{ss}", "name", login->name);
  g_variant_builder_add (&builder, "{ss}", "username", login->username);
  g_variant_builder_add (&builder, "{ss}", "has-totp", totp ? "true" : "false");
  result = g_variant_ref_sink (g_variant_builder_end (&builder));
  text = g_variant_print (result, TRUE);
  printf ("%s\n", text);
  fflush (stdout);

  self->chosen = TRUE;
  gtk_window_close (self->window);
}


static void
choose (App *self, AfLogin *login)
{
  g_object_set_data_full (G_OBJECT (self->window), "login", g_object_ref (login), g_object_unref);
  gtk_stack_set_visible_child_name (self->stack, "wait");
  call_rbw (self, on_details, "get", "--raw", login->id, NULL);
}


static void
on_activate (GtkListView *view, guint position, App *self)
{
  g_autoptr (AfLogin) login = g_list_model_get_item (G_LIST_MODEL (gtk_list_view_get_model (view)), position);

  if (login)
    choose (self, login);
}


/* Enter in the search field takes the first one */
static void
on_search_activate (App *self)
{
  g_autoptr (AfLogin) login = g_list_model_get_item (G_LIST_MODEL (self->filtered), 0);

  if (login && self->needle && *self->needle)
    choose (self, login);
}


static gboolean
matches (gpointer item, gpointer data)
{
  AfLogin *login = item;
  App *self = data;
  g_auto (GStrv) words = NULL;

  if (!self->needle || !*self->needle)
    return TRUE;

  words = g_strsplit (self->needle, " ", -1);
  for (int i = 0; words[i]; i++)
    if (!strstr (login->search, words[i]))
      return FALSE;

  return TRUE;
}


/* The list keeps its first row in view when a heading appears above it */
static gboolean
scroll_up (gpointer data)
{
  App *self = data;

  gtk_adjustment_set_value (gtk_scrolled_window_get_vadjustment (self->scroll), 0);
  return G_SOURCE_REMOVE;
}


static void
update_list (App *self)
{
  gboolean any = g_list_model_get_n_items (G_LIST_MODEL (self->filtered)) > 0;

  gtk_stack_set_visible_child_name (self->stack, any ? "list" : "nothing");
  g_timeout_add (50, scroll_up, self);
}


static void
on_search_changed (App *self)
{
  g_free (self->needle);
  self->needle = g_utf8_casefold (gtk_editable_get_text (GTK_EDITABLE (self->search)), -1);
  gtk_filter_changed (self->filter, GTK_FILTER_CHANGE_DIFFERENT);
  if (g_list_model_get_n_items (G_LIST_MODEL (self->logins)))
    update_list (self);
}


static void
on_list (App *self, gboolean success, const char *out, const char *err)
{
  g_autoptr (GPtrArray) logins = NULL;
  g_autoptr (GError) error = NULL;

  logins = success ? parse_logins (self, out, &error) : NULL;
  if (!logins) {
    show_problem (self, "dialog-error-symbolic", "The Logins Can’t Be Read", error ? error->message : err, "Try Again");
    return;
  }

  g_list_store_splice (self->logins, 0, g_list_model_get_n_items (G_LIST_MODEL (self->logins)), logins->pdata, logins->len);
  gtk_widget_set_sensitive (GTK_WIDGET (self->search), logins->len > 0);
  if (logins->len)
    update_list (self);
  else
    show_problem (self, "dialog-password-symbolic", "No Logins", "There are no logins in your vault yet.", "Look Again");
}


static void
on_synced (App *self, gboolean success, const char *out, const char *err)
{
  if (!success)
    adw_toast_overlay_add_toast (self->toasts, adw_toast_new (*err ? err : "Not updated"));
  load (self);
}


static void
on_unlocked (App *self, gboolean success, const char *out, const char *err)
{
  if (success)
    load (self);
  else
    show_problem (self, "dialog-password-symbolic", "The Vault Is Locked", strstr (err, "cancel") ? "" : err, "Unlock");
}


static void
load (App *self)
{
  gtk_stack_set_visible_child_name (self->stack, "wait");
  call_rbw (self, on_list, "list", "--raw", NULL);
}


static void
unlock (App *self)
{
  gtk_stack_set_visible_child_name (self->stack, "wait");
  call_rbw (self, on_unlocked, "unlock", NULL);
}


/* Is there an account? */
static void
on_config (App *self, gboolean success, const char *out, const char *err)
{
  g_autoptr (JsonParser) parser = json_parser_new ();
  const char *email = "";

  if (!success && strstr (err, "No such file")) {
    show_problem (self, "dialog-error-symbolic", "rbw Is Missing", "The program which reads the Bitwarden vault isn’t installed.", "Look Again");
    return;
  }

  if (success && json_parser_load_from_data (parser, out, -1, NULL) && JSON_NODE_HOLDS_OBJECT (json_parser_get_root (parser)))
    email = get_text (json_node_get_object (json_parser_get_root (parser)), "email");

  if (*email)
    unlock (self);
  else
    gtk_stack_set_visible_child_name (self->stack, "account");
}


static void
check (App *self)
{
  gtk_stack_set_visible_child_name (self->stack, "wait");
  call_rbw (self, on_config, "config", "show", NULL);
}

/* ---- The account */

static void
update_account (App *self)
{
  const char *email = gtk_editable_get_text (GTK_EDITABLE (self->email));
  const char *address = gtk_editable_get_text (GTK_EDITABLE (self->address));
  gboolean own = adw_combo_row_get_selected (self->server) == 2;

  gtk_widget_set_visible (GTK_WIDGET (self->address), own);
  gtk_widget_set_sensitive (self->sign_in, strchr (email, '@') && (!own || g_str_has_prefix (address, "https://")));
}


static void
sign_in_failed (App *self, const char *err)
{
  gtk_stack_set_visible_child_name (self->stack, "account");
  gtk_label_set_label (self->sign_in_error, *err ? err : "Signing in didn’t work");
  gtk_widget_set_visible (GTK_WIDGET (self->sign_in_error), TRUE);
}


static void
on_signed_in (App *self, gboolean success, const char *out, const char *err)
{
  if (success) {
    gtk_stack_set_visible_child_name (self->stack, "wait");
    call_rbw (self, on_synced, "sync", NULL);
  } else {
    sign_in_failed (self, err);
  }
}


static void
on_configured (App *self, gboolean success, const char *out, const char *err)
{
  if (success)
    call_rbw (self, on_signed_in, "login", NULL);
  else
    sign_in_failed (self, err);
}


static void
on_timeout_set (App *self, gboolean success, const char *out, const char *err)
{
  const char *address = NULL;

  if (!success) {
    sign_in_failed (self, err);
    return;
  }

  switch (adw_combo_row_get_selected (self->server)) {
  case 1:
    address = "https://api.bitwarden.eu";
    break;
  case 2:
    address = gtk_editable_get_text (GTK_EDITABLE (self->address));
    break;
  default:
    break;
  }

  if (address)
    call_rbw (self, on_configured, "config", "set", "base_url", address, NULL);
  else
    call_rbw (self, on_configured, "config", "unset", "base_url", NULL);
}


static void
on_email_set (App *self, gboolean success, const char *out, const char *err)
{
  if (success)
    call_rbw (self, on_timeout_set, "config", "set", "lock_timeout", LOCK_TIMEOUT, NULL);
  else
    sign_in_failed (self, err);
}


static void
on_sign_in (App *self)
{
  if (!gtk_widget_get_sensitive (self->sign_in))
    return;

  gtk_widget_set_visible (GTK_WIDGET (self->sign_in_error), FALSE);
  gtk_stack_set_visible_child_name (self->stack, "wait");
  call_rbw (self, on_email_set, "config", "set", "email", gtk_editable_get_text (GTK_EDITABLE (self->email)), NULL);
}

/* ---- Menu */

static void
on_sync (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  App *self = data;

  gtk_stack_set_visible_child_name (self->stack, "wait");
  call_rbw (self, on_synced, "sync", NULL);
}


static void
on_locked (App *self, gboolean success, const char *out, const char *err)
{
  g_list_store_remove_all (self->logins);
  show_problem (self, "dialog-password-symbolic", "The Vault Is Locked", success ? "" : err, "Unlock");
}


static void
on_lock (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  call_rbw (data, on_locked, "lock", NULL);
}


static void
on_other_account (GSimpleAction *action, GVariant *parameter, gpointer data)
{
  App *self = data;

  gtk_stack_set_visible_child_name (self->stack, "account");
}


static void
on_problem_button (App *self)
{
  check (self);
}

/* ---- Building it */

static void
setup_row (GtkSignalListItemFactory *factory, GtkListItem *item, App *self)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  GtkWidget *texts = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
  GtkWidget *avatar = adw_avatar_new (36, NULL, TRUE);
  GtkWidget *name = gtk_label_new (NULL), *username = gtk_label_new (NULL);

  gtk_label_set_ellipsize (GTK_LABEL (name), PANGO_ELLIPSIZE_END);
  gtk_label_set_ellipsize (GTK_LABEL (username), PANGO_ELLIPSIZE_END);
  gtk_label_set_xalign (GTK_LABEL (name), 0);
  gtk_label_set_xalign (GTK_LABEL (username), 0);
  gtk_widget_add_css_class (username, "dim-label");
  gtk_widget_add_css_class (username, "caption");
  gtk_box_append (GTK_BOX (texts), name);
  gtk_box_append (GTK_BOX (texts), username);
  gtk_widget_set_valign (texts, GTK_ALIGN_CENTER);
  gtk_widget_set_hexpand (texts, TRUE);
  gtk_box_append (GTK_BOX (box), avatar);
  gtk_box_append (GTK_BOX (box), texts);
  gtk_widget_set_margin_top (box, 6);
  gtk_widget_set_margin_bottom (box, 6);
  gtk_widget_set_size_request (box, -1, 44);
  gtk_list_item_set_child (item, box);
  g_object_set_data (G_OBJECT (item), "avatar", avatar);
  g_object_set_data (G_OBJECT (item), "name", name);
  g_object_set_data (G_OBJECT (item), "username", username);
}


static void
bind_row (GtkSignalListItemFactory *factory, GtkListItem *item, App *self)
{
  AfLogin *login = gtk_list_item_get_item (item);
  const char *second = *login->username ? login->username : login->hosts[0] ?: "";

  adw_avatar_set_text (g_object_get_data (G_OBJECT (item), "avatar"), login->name);
  gtk_label_set_label (g_object_get_data (G_OBJECT (item), "name"), login->name);
  gtk_label_set_label (g_object_get_data (G_OBJECT (item), "username"), second);
  gtk_widget_set_visible (g_object_get_data (G_OBJECT (item), "username"), *second != '\0');
  gtk_list_item_set_accessible_label (item, login->name);
  gtk_list_item_set_accessible_description (item, second);
}


static void
setup_header (GtkSignalListItemFactory *factory, GtkListHeader *header, App *self)
{
  GtkWidget *label = gtk_label_new (NULL);

  gtk_label_set_xalign (GTK_LABEL (label), 0);
  gtk_widget_add_css_class (label, "heading");
  gtk_widget_set_margin_start (label, 14);
  gtk_widget_set_margin_top (label, 12);
  gtk_widget_set_margin_bottom (label, 6);
  gtk_list_header_set_child (header, label);
}


static void
bind_header (GtkSignalListItemFactory *factory, GtkListHeader *header, App *self)
{
  AfLogin *login = gtk_list_header_get_item (header);

  gtk_label_set_label (GTK_LABEL (gtk_list_header_get_child (header)), login->score ? "For This App" : "All Logins");
}


static int
compare_sections (gconstpointer a, gconstpointer b, gpointer data)
{
  return !!((AfLogin *) b)->score - !!((AfLogin *) a)->score;
}


static GtkWidget *
build_list (App *self)
{
  GtkListItemFactory *factory = gtk_signal_list_item_factory_new (), *headers = gtk_signal_list_item_factory_new ();
  GtkSortListModel *sorted;
  GtkWidget *view, *scroll = gtk_scrolled_window_new ();

  g_signal_connect (factory, "setup", G_CALLBACK (setup_row), self);
  g_signal_connect (factory, "bind", G_CALLBACK (bind_row), self);
  g_signal_connect (headers, "setup", G_CALLBACK (setup_header), self);
  g_signal_connect (headers, "bind", G_CALLBACK (bind_header), self);

  self->logins = g_list_store_new (AF_TYPE_LOGIN);
  self->filter = GTK_FILTER (gtk_custom_filter_new (matches, self, NULL));
  self->filtered = gtk_filter_list_model_new (G_LIST_MODEL (self->logins), g_object_ref (self->filter));
  sorted = gtk_sort_list_model_new (g_object_ref (G_LIST_MODEL (self->filtered)), NULL);
  gtk_sort_list_model_set_section_sorter (sorted, GTK_SORTER (gtk_custom_sorter_new (compare_sections, NULL, NULL)));

  view = gtk_list_view_new (GTK_SELECTION_MODEL (gtk_no_selection_new (G_LIST_MODEL (sorted))), factory);
  gtk_list_view_set_header_factory (GTK_LIST_VIEW (view), headers);
  gtk_list_view_set_single_click_activate (GTK_LIST_VIEW (view), TRUE);
  gtk_widget_add_css_class (view, "navigation-sidebar");
  g_signal_connect (view, "activate", G_CALLBACK (on_activate), self);

  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), view);
  gtk_widget_set_vexpand (scroll, TRUE);
  self->scroll = GTK_SCROLLED_WINDOW (scroll);
  return scroll;
}


static GtkWidget *
build_account (App *self)
{
  static const char *const servers[] = { "bitwarden.com", "bitwarden.eu", "Own server", NULL };
  GtkWidget *page = adw_preferences_page_new (), *group = adw_preferences_group_new (), *buttons = adw_preferences_group_new ();

  adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (group), "Bitwarden Account");
  adw_preferences_group_set_description (ADW_PREFERENCES_GROUP (group),
                                         "The system asks for your master password next. It isn’t stored.");

  self->email = ADW_ENTRY_ROW (adw_entry_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->email), "E-Mail");
  gtk_text_set_input_purpose (GTK_TEXT (gtk_editable_get_delegate (GTK_EDITABLE (self->email))), GTK_INPUT_PURPOSE_EMAIL);
  g_signal_connect_swapped (self->email, "changed", G_CALLBACK (update_account), self);
  g_signal_connect_swapped (self->email, "entry-activated", G_CALLBACK (on_sign_in), self);
  adw_preferences_group_add (ADW_PREFERENCES_GROUP (group), GTK_WIDGET (self->email));

  self->server = ADW_COMBO_ROW (adw_combo_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->server), "Server");
  adw_combo_row_set_model (self->server, G_LIST_MODEL (gtk_string_list_new (servers)));
  g_signal_connect_swapped (self->server, "notify::selected", G_CALLBACK (update_account), self);
  adw_preferences_group_add (ADW_PREFERENCES_GROUP (group), GTK_WIDGET (self->server));

  self->address = ADW_ENTRY_ROW (adw_entry_row_new ());
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->address), "Address (https://…)");
  gtk_text_set_input_purpose (GTK_TEXT (gtk_editable_get_delegate (GTK_EDITABLE (self->address))), GTK_INPUT_PURPOSE_URL);
  g_signal_connect_swapped (self->address, "changed", G_CALLBACK (update_account), self);
  adw_preferences_group_add (ADW_PREFERENCES_GROUP (group), GTK_WIDGET (self->address));

  self->sign_in = gtk_button_new_with_label ("Sign In");
  gtk_widget_add_css_class (self->sign_in, "suggested-action");
  gtk_widget_add_css_class (self->sign_in, "pill");
  gtk_widget_set_halign (self->sign_in, GTK_ALIGN_CENTER);
  g_signal_connect_swapped (self->sign_in, "clicked", G_CALLBACK (on_sign_in), self);
  self->sign_in_error = GTK_LABEL (gtk_label_new (NULL));
  gtk_label_set_wrap (self->sign_in_error, TRUE);
  gtk_label_set_wrap_mode (self->sign_in_error, PANGO_WRAP_WORD_CHAR);
  gtk_label_set_justify (self->sign_in_error, GTK_JUSTIFY_CENTER);
  gtk_widget_add_css_class (GTK_WIDGET (self->sign_in_error), "error");
  gtk_widget_set_margin_bottom (GTK_WIDGET (self->sign_in_error), 12);
  gtk_widget_set_visible (GTK_WIDGET (self->sign_in_error), FALSE);
  adw_preferences_group_add (ADW_PREFERENCES_GROUP (buttons), GTK_WIDGET (self->sign_in_error));
  adw_preferences_group_add (ADW_PREFERENCES_GROUP (buttons), self->sign_in);

  adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (group));
  adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (buttons));
  update_account (self);
  return page;
}


static void
on_visible_page (App *self)
{
  const char *page = gtk_stack_get_visible_child_name (self->stack);

  gtk_widget_set_visible (GTK_WIDGET (self->search), g_strcmp0 (page, "list") == 0 || g_strcmp0 (page, "nothing") == 0);
}


static void
activate (GtkApplication *app, App *self)
{
  static const GActionEntry actions[] = {
    { .name = "sync", .activate = on_sync }, { .name = "lock", .activate = on_lock }, { .name = "account", .activate = on_other_account },
  };
  g_autoptr (GMenu) menu = g_menu_new ();
  g_autoptr (GtkCssProvider) css = gtk_css_provider_new ();
  GtkWidget *view = adw_toolbar_view_new (), *header = adw_header_bar_new (), *menu_button = gtk_menu_button_new ();
  GtkWidget *wait = adw_spinner_new (), *nothing = adw_status_page_new (), *problem_button = gtk_button_new ();

  if (self->window) {
    gtk_window_present (self->window);
    return;
  }

  self->window = GTK_WINDOW (adw_application_window_new (app));
  gtk_window_set_title (self->window, "Passwords");
  gtk_window_set_default_size (self->window, 360, 640);
  self->stack = GTK_STACK (gtk_stack_new ());
  self->toasts = ADW_TOAST_OVERLAY (adw_toast_overlay_new ());

  /* So many colours only distract here */
  gtk_css_provider_load_from_string (css, "listview avatar { background: alpha(currentColor, .1); color: currentColor; }");
  gtk_style_context_add_provider_for_display (gtk_widget_get_display (GTK_WIDGET (self->window)), GTK_STYLE_PROVIDER (css),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

  g_action_map_add_action_entries (G_ACTION_MAP (app), actions, G_N_ELEMENTS (actions), self);
  g_menu_append (menu, "Update Now", "app.sync");
  g_menu_append (menu, "Lock", "app.lock");
  g_menu_append (menu, "Account…", "app.account");
  gtk_menu_button_set_icon_name (GTK_MENU_BUTTON (menu_button), "open-menu-symbolic");
  gtk_menu_button_set_menu_model (GTK_MENU_BUTTON (menu_button), G_MENU_MODEL (menu));
  adw_header_bar_pack_end (ADW_HEADER_BAR (header), menu_button);

  self->search = GTK_SEARCH_ENTRY (gtk_search_entry_new ());
  gtk_search_entry_set_placeholder_text (self->search, "Search");
  gtk_widget_set_margin_start (GTK_WIDGET (self->search), 12);
  gtk_widget_set_margin_end (GTK_WIDGET (self->search), 12);
  gtk_widget_set_margin_bottom (GTK_WIDGET (self->search), 6);
  g_signal_connect_swapped (self->search, "search-changed", G_CALLBACK (on_search_changed), self);
  g_signal_connect_swapped (self->search, "activate", G_CALLBACK (on_search_activate), self);

  gtk_widget_set_size_request (wait, 48, 48);
  gtk_widget_set_halign (wait, GTK_ALIGN_CENTER);
  gtk_widget_set_valign (wait, GTK_ALIGN_CENTER);
  gtk_stack_add_named (self->stack, wait, "wait");
  gtk_stack_add_named (self->stack, build_list (self), "list");
  adw_status_page_set_icon_name (ADW_STATUS_PAGE (nothing), "system-search-symbolic");
  adw_status_page_set_title (ADW_STATUS_PAGE (nothing), "Nothing Found");
  adw_status_page_set_description (ADW_STATUS_PAGE (nothing), "Try another word.");
  gtk_stack_add_named (self->stack, nothing, "nothing");
  self->problem = ADW_STATUS_PAGE (adw_status_page_new ());
  self->problem_button = GTK_BUTTON (problem_button);
  gtk_widget_add_css_class (problem_button, "suggested-action");
  gtk_widget_add_css_class (problem_button, "pill");
  gtk_widget_set_halign (problem_button, GTK_ALIGN_CENTER);
  g_signal_connect_swapped (problem_button, "clicked", G_CALLBACK (on_problem_button), self);
  adw_status_page_set_child (self->problem, problem_button);
  gtk_stack_add_named (self->stack, GTK_WIDGET (self->problem), "problem");
  gtk_stack_add_named (self->stack, build_account (self), "account");
  gtk_stack_set_transition_type (self->stack, GTK_STACK_TRANSITION_TYPE_CROSSFADE);
  g_signal_connect_swapped (self->stack, "notify::visible-child", G_CALLBACK (on_visible_page), self);

  adw_toast_overlay_set_child (self->toasts, GTK_WIDGET (self->stack));
  adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (view), header);
  adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (view), GTK_WIDGET (self->search));
  adw_toolbar_view_set_content (ADW_TOOLBAR_VIEW (view), GTK_WIDGET (self->toasts));
  adw_application_window_set_content (ADW_APPLICATION_WINDOW (self->window), view);

  check (self);
  on_visible_page (self);
  gtk_window_present (self->window);
}


static int
print_value (App *self)
{
  const char *argv[6] = { rbw (), "get", NULL };
  g_autofree char *out = NULL;
  g_autoptr (GError) err = NULL;
  int status;

  if (!self->id)
    return 2;
  if (g_str_equal (self->get, "password")) {
    argv[2] = self->id;
  } else if (g_str_equal (self->get, "username")) {
    argv[2] = "--field";
    argv[3] = "username";
    argv[4] = self->id;
  } else if (g_str_equal (self->get, "totp")) {
    argv[1] = "code";
    argv[2] = self->id;
  } else {
    return 2;
  }

  if (!g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, &out, NULL, &status, &err)) {
    g_printerr ("%s\n", err->message);
    return 1;
  }
  if (!g_spawn_check_wait_status (status, &err))
    return 1;

  /* rbw adds a line break, and one more after what comes with --field */
  g_strchomp (out);
  fputs (out, stdout);
  fflush (stdout);
  memset (out, 0, strlen (out));
  return 0;
}


int
main (int argc, char **argv)
{
  g_autofree App *self = g_new0 (App, 1);
  g_autoptr (GOptionContext) options = g_option_context_new ("- choose a login for the on-screen keyboard");
  g_autoptr (GError) err = NULL;
  const GOptionEntry entries[] = {
    { "app-id", 0, 0, G_OPTION_ARG_STRING, &self->app_id, "Application the login is for", "ID" },
    { "title", 0, 0, G_OPTION_ARG_STRING, &self->title, "Title of its window", "TITLE" },
    { "get", 0, 0, G_OPTION_ARG_STRING, &self->get, "Print one value of a login", "password|username|totp" },
    { "id", 0, 0, G_OPTION_ARG_STRING, &self->id, "The login for --get", "ID" },
    { NULL }
  };
  int status;

  setlocale (LC_ALL, "");
  g_option_context_add_main_entries (options, entries, NULL);
  if (!g_option_context_parse (options, &argc, &argv, &err)) {
    g_printerr ("%s\n", err->message);
    return 2;
  }

  if (self->get)
    return print_value (self);

  self->cancellable = g_cancellable_new ();
  self->app = adw_application_new (APP_ID, G_APPLICATION_NON_UNIQUE);
  g_signal_connect (self->app, "activate", G_CALLBACK (activate), self);
  status = g_application_run (G_APPLICATION (self->app), 1, argv);
  g_cancellable_cancel (self->cancellable);

  return status ?: self->chosen ? 0 : 1;
}
