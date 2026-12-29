#include "cat.h"
#include <canberra.h>
#include <glib-unix.h>
#include <gtk-layer-shell.h>
#include <json-c/json.h>
#include <stdarg.h>

Pointer pointer_state;
gboolean pointer_visible;
const char *shader_path;

static const char *resources;
static Step step;
static Frame frame;
static gboolean niri, running, failed;
static GApplication *application;
static guint timer, restart;
static gint64 last;
static ca_context *audio;
static GtkWidget *window, *style, *toy, *size, *naps, *sounds, *toggle, *hide;
static json_object *labels;
static char *config_path, *failure;

static const char *text(const char *key)
{
    return json_object_get_string(json_object_object_get(json_object_object_get(labels, "texts"), key));
}

static gboolean quit_app(gpointer unused G_GNUC_UNUSED)
{
    g_application_quit(application);
    return G_SOURCE_REMOVE;
}

void fail(const char *format, ...)
{
    if (failed) return;
    failed = TRUE;
    va_list ap;
    va_start(ap, format);
    failure = g_strdup_vprintf(format, ap);
    va_end(ap);
    g_printerr("Cat Cursor: %s\n", failure);
    g_application_quit(application);
}

void cat_sound(const char *name)
{
    if (!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(sounds))) return;
    if (!audio && ca_context_create(&audio) < 0) return;
    g_autofree char *path = g_strdup_printf("%sSounds/%s.wav", resources, name);
    ca_context_play(audio, 0, CA_PROP_MEDIA_FILENAME, path, CA_PROP_MEDIA_ROLE, "event", NULL);
}

static gboolean tick(gpointer unused G_GNUC_UNUSED)
{
    int delay = 16;
    if (pointer_visible) {
        gint64 now = g_get_monotonic_time();
        double dt = last ? CLAMP((now - last) / 1e6, 0.001, 0.1) : 0;
        last = now;
        frame.size = gtk_range_get_value(GTK_RANGE(size)) / 100;
        delay = step(&frame, &pointer_state, dt, gtk_combo_box_get_active(GTK_COMBO_BOX(style)),
                     gtk_combo_box_get_active(GTK_COMBO_BOX(toy)), gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(naps)));
        overlay_draw(&frame);
    } else if (last) {
        overlay_hide();
        last = 0;
    }
    pointer_state.clicks = 0;
    pointer_state.scroll = 0;
    timer = g_timeout_add(delay, tick, NULL);
    return G_SOURCE_REMOVE;
}

static void stop(void)
{
    if (!running) return;
    running = FALSE;
    g_clear_handle_id(&timer, g_source_remove);
    g_clear_handle_id(&restart, g_source_remove);
    buttons_stop();
    if (niri) niri_stop(); else hypr_stop();
    overlay_stop();
    last = 0;
    pointer_state = (Pointer){0};
    pointer_visible = FALSE;
    gtk_widget_set_sensitive(hide, FALSE);
    gtk_button_set_label(GTK_BUTTON(toggle), text("menu.on"));
}

static void start(void)
{
    running = TRUE;
    if (!(niri ? niri_start() : hypr_start())) {
        fail("Cannot connect to %s", niri ? "niri ScreenCast" : "Hyprland IPC");
        return;
    }
    buttons_start();
    gtk_widget_set_sensitive(hide, TRUE);
    gtk_button_set_label(GTK_BUTTON(toggle), text("menu.off"));
    timer = g_timeout_add(1, tick, NULL);
}

static void switch_state(void)
{
    if (running) stop(); else start();
}

static gboolean reconnect(gpointer unused G_GNUC_UNUSED)
{
    restart = 0;
    stop();
    start();
    return G_SOURCE_REMOVE;
}

static void monitors_changed(void)
{
    if (!running) return;
    // Do not dereference a removed GdkMonitor while the new layout settles.
    g_clear_handle_id(&timer, g_source_remove);
    g_clear_handle_id(&restart, g_source_remove);
    restart = g_timeout_add(250, reconnect, NULL);
}

static GtkWidget *combo(const char *key, int index)
{
    GtkWidget *box = gtk_combo_box_text_new();
    json_object *items = json_object_object_get(labels, key);
    int count = json_object_array_length(items);
    for (int i = 0; i < count; i++)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(box), json_object_get_string(json_object_array_get_idx(items, i)));
    gtk_combo_box_set_active(GTK_COMBO_BOX(box), CLAMP(index, 0, count - 1));
    return box;
}

static void row(GtkGrid *grid, int y, const char *key, GtkWidget *control)
{
    GtkWidget *label = gtk_label_new(text(key));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_widget_set_hexpand(control, TRUE);
    gtk_grid_attach(grid, label, 0, y, 1, 1);
    gtk_grid_attach(grid, control, 1, y, 1, 1);
}

static gboolean close_window(void)
{
    g_application_quit(application);
    return TRUE;
}

static void settings(void)
{
    config_path = g_build_filename(g_get_user_config_dir(), "cat-cursor", "settings.ini", NULL);
    g_autoptr(GKeyFile) cfg = g_key_file_new();
    g_key_file_load_from_file(cfg, config_path, G_KEY_FILE_NONE, NULL);
    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), "Cat Cursor");
    gtk_window_set_icon_name(GTK_WINDOW(window), "cat-cursor");
    gtk_window_set_resizable(GTK_WINDOW(window), FALSE);
    g_signal_connect(window, "delete-event", G_CALLBACK(close_window), NULL);
    GtkGrid *grid = GTK_GRID(gtk_grid_new());
    gtk_container_set_border_width(GTK_CONTAINER(grid), 20);
    gtk_grid_set_row_spacing(grid, 12);
    gtk_grid_set_column_spacing(grid, 16);
    gtk_container_add(GTK_CONTAINER(window), GTK_WIDGET(grid));
    style = combo("styles", g_key_file_get_integer(cfg, "Cat", "style", NULL));
    toy = combo("toys", g_key_file_has_key(cfg, "Cat", "toy", NULL) ? g_key_file_get_integer(cfg, "Cat", "toy", NULL) : 2);
    size = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 40, 200, 5);
    int percent = g_key_file_get_integer(cfg, "Cat", "size", NULL);
    gtk_range_set_value(GTK_RANGE(size), percent ? percent : 100);
    gtk_widget_set_size_request(size, 180, -1);
    row(grid, 0, "tab.style", style);
    row(grid, 1, "cursor.size", size);
    row(grid, 2, "toy.title", toy);
    naps = gtk_check_button_new_with_label(text("cursor.naps"));
    sounds = gtk_check_button_new_with_label(text("cursor.sounds"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(naps), !g_key_file_get_boolean(cfg, "Cat", "no-naps", NULL));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sounds), g_key_file_get_boolean(cfg, "Cat", "sounds", NULL));
    gtk_grid_attach(grid, naps, 0, 3, 1, 1);
    gtk_grid_attach(grid, sounds, 1, 3, 1, 1);
    if (niri) {
        GtkWidget *note = gtk_label_new("Turning on Cat Cursor starts local PipeWire screen casts on all niri monitors. "
            "Only cursor metadata is read. No screen pixels are read, saved or sent. Turn off or quit to stop casting.");
        gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(note), 48);
        gtk_label_set_xalign(GTK_LABEL(note), 0);
        gtk_grid_attach(grid, note, 0, 4, 2, 1);
    }
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_grid_attach(grid, actions, 0, 5, 2, 1);
    toggle = gtk_button_new_with_label(text("menu.on"));
    hide = gtk_button_new_with_label(text("menu.hide"));
    gtk_widget_set_sensitive(hide, FALSE);
    GtkWidget *quit = gtk_button_new_with_label(text("menu.quit"));
    gtk_style_context_add_class(gtk_widget_get_style_context(toggle), GTK_STYLE_CLASS_SUGGESTED_ACTION);
    gtk_container_add(GTK_CONTAINER(actions), toggle);
    gtk_container_add(GTK_CONTAINER(actions), hide);
    gtk_box_pack_end(GTK_BOX(actions), quit, FALSE, FALSE, 0);
    g_signal_connect(toggle, "clicked", G_CALLBACK(switch_state), NULL);
    g_signal_connect_swapped(hide, "clicked", G_CALLBACK(gtk_widget_hide), window);
    g_signal_connect_swapped(quit, "clicked", G_CALLBACK(g_application_quit), application);
    gtk_widget_show_all(GTK_WIDGET(grid));
}

static void save_settings(void)
{
    g_autoptr(GKeyFile) cfg = g_key_file_new();
    g_key_file_set_integer(cfg, "Cat", "style", gtk_combo_box_get_active(GTK_COMBO_BOX(style)));
    g_key_file_set_integer(cfg, "Cat", "toy", gtk_combo_box_get_active(GTK_COMBO_BOX(toy)));
    g_key_file_set_integer(cfg, "Cat", "size", gtk_range_get_value(GTK_RANGE(size)));
    g_key_file_set_boolean(cfg, "Cat", "no-naps", !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(naps)));
    g_key_file_set_boolean(cfg, "Cat", "sounds", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(sounds)));
    g_autofree char *dir = g_path_get_dirname(config_path);
    g_mkdir_with_parents(dir, 0700);
    g_autoptr(GError) error = NULL;
    if (!g_key_file_save_to_file(cfg, config_path, &error)) g_warning("%s", error->message);
}

static int command(GApplication *app, GApplicationCommandLine *cmd)
{
    g_auto(GStrv) args = g_application_command_line_get_arguments(cmd, NULL);
    if (g_str_equal(args[1], "quit")) {
        g_application_quit(app);
        return 0;
    }
    if (window) {
        gtk_window_present(GTK_WINDOW(window));
        return 0;
    }
    gboolean background = g_str_equal(args[1], "background");
    gboolean consent = g_str_equal(args[2], "allow");
    niri = !g_getenv("HYPRLAND_INSTANCE_SIGNATURE") && g_getenv("NIRI_SOCKET");
    if (!niri && !g_getenv("HYPRLAND_INSTANCE_SIGNATURE")) {
        g_printerr("Start Cat Cursor inside Hyprland or niri. Missing HYPRLAND_INSTANCE_SIGNATURE or NIRI_SOCKET.\n");
        return 1;
    }
    if (niri && background && !consent) {
        g_printerr("On niri, --background requires --allow-screencast. Run without options to review permissions.\n");
        return 2;
    }
    g_application_hold(app);
    settings();
    g_signal_connect(gdk_screen_get_default(), "monitors-changed", G_CALLBACK(monitors_changed), NULL);
    g_unix_signal_add(SIGTERM, quit_app, NULL);
    g_unix_signal_add(SIGINT, quit_app, NULL);
    if (!background) gtk_window_present(GTK_WINDOW(window));
    if (!niri || consent) start();
    return 0;
}

int cat_run(const char *base, const char *json, int background, int consent, int quit, Step callback)
{
    gdk_set_allowed_backends("wayland");
    g_set_prgname("cat-cursor");
    if (!gtk_init_check(NULL, NULL) || !gtk_layer_is_supported()) {
        g_printerr("Cat Cursor requires a Wayland session with layer-shell (Hyprland or niri).\n");
        return 1;
    }
    step = callback;
    resources = base;
    g_autofree char *path = g_build_filename(base, "cat.frag", NULL);
    shader_path = path;
    labels = json_tokener_parse(json);
    g_autoptr(GApplication) app = g_application_new("local.catcursor.Wayland", G_APPLICATION_HANDLES_COMMAND_LINE);
    application = app;
    g_signal_connect(app, "command-line", G_CALLBACK(command), NULL);
    char *args[] = { "cat-cursor", quit ? "quit" : background ? "background" : "show",
                     consent ? "allow" : "ask", NULL };
    int result = g_application_run(app, 3, args);
    stop();
    json_object_put(labels);
    if (!window) return result;
    if (failed && !background) {
        GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR,
                                                   GTK_BUTTONS_CLOSE, "%s", failure);
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
    }
    save_settings();
    gtk_widget_destroy(window);
    if (audio) ca_context_destroy(audio);
    g_free(config_path);
    g_free(failure);
    return failed ? 1 : result;
}
