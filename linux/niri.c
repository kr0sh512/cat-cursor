#include "cat.h"

#include <gio/gunixsocketaddress.h>
#include <glib-unix.h>
#include <json-c/json.h>
#include <pipewire/pipewire.h>
#include <spa/param/buffers.h>
#include <spa/param/video/format-utils.h>

#define SERVICE "org.gnome.Mutter.ScreenCast"
#define SESSION SERVICE ".Session"
#define ROOT "/org/gnome/Mutter/ScreenCast"
#define CURSOR_SIZE (sizeof(struct spa_meta_cursor) + sizeof(struct spa_meta_bitmap) + 384 * 384 * 4)

typedef struct Output {
    struct Output *next;
    GdkRectangle logical;
    double scale;
    guint subscription;
    struct pw_stream *stream;
    struct spa_hook listener;
    struct spa_point position;
    gboolean received, visible;
} Output;

static struct {
    GDBusConnection *bus;
    char *session;
    guint closed, watch, timeout;
    struct pw_loop *loop;
    struct pw_context *context;
    struct pw_core *core;
    struct spa_hook listener;
    Output *outputs, *current;
} cast;

static void cursor_changed(Output *out, const struct spa_meta_cursor *cursor)
{
    if (!cursor->id) return;  // No update, not a hide event.
    gboolean visible = out->visible;
    if (cursor->bitmap_offset == sizeof(*cursor)) {
        // Niri keeps id=1 and sends a 1x1 bitmap when hidden or on another
        // output. A zero bitmap_offset reuses the previous shape instead.
        const struct spa_meta_bitmap *bitmap = (const void *)(cursor + 1);
        visible = bitmap->offset && (bitmap->size.width > 1 || bitmap->size.height > 1);
    }
    struct spa_point pos = cursor->position;
    if (visible == out->visible && pos.x == out->position.x && pos.y == out->position.y)
        return;
    out->visible = visible;
    out->position = pos;
    if (!visible) {
        if (cast.current == out) {
            cast.current = NULL;
            pointer_visible = FALSE;
        }
        return;
    }

    // Position already denotes the hotspot, relative to the transformed
    // output. Physical rounding can put it just beyond the logical edge.
    cast.current = out;
    pointer_state.x = out->logical.x + CLAMP(pos.x / out->scale, 0, out->logical.width - 1);
    pointer_state.y = out->logical.y + CLAMP(pos.y / out->scale, 0, out->logical.height - 1);
    pointer_visible = TRUE;
}

static void process(void *data)
{
    Output *out = data;
    struct pw_buffer *buffer;
    // Drain in order: a shape change can precede a position-only update.
    while ((buffer = pw_stream_dequeue_buffer(out->stream))) {
        const struct spa_meta_cursor *cursor = spa_buffer_find_meta_data(
            buffer->buffer, SPA_META_Cursor, CURSOR_SIZE);
        if (cursor) {
            out->received = TRUE;
            cursor_changed(out, cursor);
        }
        int result = pw_stream_queue_buffer(out->stream, buffer);
        if (!cursor || result < 0) {
            fail("PipeWire: %s", cursor ? g_strerror(-result) : "missing niri cursor metadata");
            return;
        }
    }
}

static void format_changed(void *data, uint32_t id, const struct spa_pod *param)
{
    if (id != SPA_PARAM_Format || !param) return;
    Output *out = data;
    struct spa_video_info_raw video = {0};
    if (spa_format_video_raw_parse(param, &video) < 0 || video.format != SPA_VIDEO_FORMAT_BGRx ||
        !(video.flags & SPA_VIDEO_FLAG_MODIFIER)) {
        fail("PipeWire: expected niri BGRx DMA-BUF format");
        return;
    }
    if (video.flags & SPA_VIDEO_FLAG_MODIFIER_FIXATION_REQUIRED) return;

    uint64_t storage[64];
    struct spa_pod_builder b = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
    const struct spa_pod *params[] = {
        spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
            SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(3, 2, 4),
            SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int(1 << SPA_DATA_DmaBuf)),
        spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta,
            SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Cursor),
            SPA_PARAM_META_size, SPA_POD_Int((int)CURSOR_SIZE)),
    };
    int result = pw_stream_update_params(out->stream, params, G_N_ELEMENTS(params));
    if (result < 0) fail("PipeWire buffer negotiation: %s", g_strerror(-result));
}

static void state_changed(void *data, enum pw_stream_state old, enum pw_stream_state state,
                          const char *error)
{
    (void)data;
    (void)old;
    if (state == PW_STREAM_STATE_ERROR || state == PW_STREAM_STATE_UNCONNECTED)
        fail("PipeWire: %s", error ? error : "niri stream disconnected");
}

static void connect_stream(Output *out, uint32_t node)
{
    static const struct pw_stream_events events = {
        .version = PW_VERSION_STREAM_EVENTS,
        .state_changed = state_changed,
        .param_changed = format_changed,
        .process = process,
    };
    out->stream = pw_stream_new(cast.core, "Cat Cursor", NULL);
    if (!out->stream) {
        fail("PipeWire stream: %s", g_strerror(errno));
        return;
    }
    pw_stream_add_listener(out->stream, &out->listener, &events, out);

    uint64_t storage[64];
    struct spa_pod_builder b = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
    struct spa_pod_frame format, modifiers;
    spa_pod_builder_push_object(&b, &format, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat);
    spa_pod_builder_add(&b,
        SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
        SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
        SPA_FORMAT_VIDEO_format, SPA_POD_Id(SPA_VIDEO_FORMAT_BGRx), 0);
    // We never import or map a plane. Accept every modifier and let niri
    // choose one it can allocate, including on GPUs without linear support.
    spa_pod_builder_prop(&b, SPA_FORMAT_VIDEO_modifier,
                         SPA_POD_PROP_FLAG_MANDATORY | SPA_POD_PROP_FLAG_DONT_FIXATE);
    spa_pod_builder_push_choice(&b, &modifiers, SPA_CHOICE_Range, 0);
    spa_pod_builder_long(&b, 0);
    spa_pod_builder_long(&b, INT64_MIN);
    spa_pod_builder_long(&b, INT64_MAX);
    spa_pod_builder_pop(&b, &modifiers);
    const struct spa_pod *param = spa_pod_builder_pop(&b, &format);
    int result = pw_stream_connect(out->stream, PW_DIRECTION_INPUT, node,
        PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_NO_CONVERT | PW_STREAM_FLAG_DONT_RECONNECT,
        &param, 1);
    if (result < 0) fail("PipeWire stream connection: %s", g_strerror(-result));
}

static void cast_signal(GDBusConnection *bus, const char *sender, const char *path,
                        const char *interface, const char *signal, GVariant *args, gpointer data)
{
    (void)bus;
    (void)sender;
    (void)path;
    (void)interface;
    (void)signal;
    Output *out = data;
    if (!out) {
        g_clear_pointer(&cast.session, g_free);
        fail("niri closed the ScreenCast session");
    } else if (!out->stream) {
        guint32 node;
        g_variant_get(args, "(u)", &node);
        connect_stream(out, node);
    }
}

static gboolean call(const char *method, GVariant *args, char **path, GError **error)
{
    g_autoptr(GVariant) reply = g_dbus_connection_call_sync(cast.bus, SERVICE,
        cast.session ? cast.session : ROOT, cast.session ? SESSION : SERVICE, method, args,
        path ? G_VARIANT_TYPE("(o)") : G_VARIANT_TYPE_UNIT, G_DBUS_CALL_FLAGS_NONE,
        3000, NULL, error);
    if (!reply) return FALSE;
    if (path) g_variant_get(reply, "(o)", path);
    return TRUE;
}

static gboolean record_outputs(GError **error)
{
    const char *path = g_getenv("NIRI_SOCKET");
    if (!path) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "NIRI_SOCKET is unset");
        return FALSE;
    }
    g_autoptr(GSocketAddress) address = g_unix_socket_address_new(path);
    g_autoptr(GSocketClient) client = g_socket_client_new();
    g_socket_client_set_timeout(client, 3);
    g_autoptr(GSocketConnection) socket = g_socket_client_connect(client,
        G_SOCKET_CONNECTABLE(address), NULL, error);
    if (!socket) return FALSE;
    GIOStream *io = G_IO_STREAM(socket);
    static const char request[] = "\"Outputs\"\n";
    if (!g_output_stream_write_all(g_io_stream_get_output_stream(io), request,
                                   sizeof(request) - 1, NULL, NULL, error)) return FALSE;
    g_autoptr(GDataInputStream) input = g_data_input_stream_new(g_io_stream_get_input_stream(io));
    g_autofree char *line = g_data_input_stream_read_line(input, NULL, NULL, error);
    if (!line) return FALSE;
    json_object *reply = json_tokener_parse(line);
    json_object *outputs = json_object_object_get(json_object_object_get(reply, "Ok"), "Outputs");
    if (json_object_is_type(outputs, json_type_object)) {
        json_object_object_foreach(outputs, name, info) {
            json_object *logical = json_object_object_get(info, "logical");
            if (!logical) continue;
            GVariantBuilder props;
            g_variant_builder_init(&props, G_VARIANT_TYPE_VARDICT);
            g_variant_builder_add(&props, "{sv}", "cursor-mode", g_variant_new_uint32(2));
            g_autofree char *stream = NULL;
            if (!call("RecordMonitor", g_variant_new("(sa{sv})", name, &props), &stream, error))
                break;
            Output *out = g_new0(Output, 1);
            out->next = cast.outputs;
            cast.outputs = out;
            out->logical.x = json_object_get_int(json_object_object_get(logical, "x"));
            out->logical.y = json_object_get_int(json_object_object_get(logical, "y"));
            out->logical.width = json_object_get_int(json_object_object_get(logical, "width"));
            out->logical.height = json_object_get_int(json_object_object_get(logical, "height"));
            out->scale = json_object_get_double(json_object_object_get(logical, "scale"));
            out->subscription = g_dbus_connection_signal_subscribe(cast.bus, SERVICE,
                SERVICE ".Stream", "PipeWireStreamAdded", stream, NULL, G_DBUS_SIGNAL_FLAGS_NONE,
                cast_signal, out, NULL);
        }
    }
    json_object_put(reply);
    return cast.outputs && !*error;
}

static gboolean dispatch(gint fd, GIOCondition condition, gpointer data)
{
    (void)fd;
    (void)data;
    int result = condition & G_IO_IN ? pw_loop_iterate(cast.loop, 0) : -EPIPE;
    if (result < 0 && result != -EINTR) {
        cast.watch = 0;
        fail("PipeWire loop: %s", g_strerror(-result));
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static void core_error(void *data, uint32_t id, int seq, int result, const char *message)
{
    (void)data;
    (void)seq;
    (void)result;
    if (id == PW_ID_CORE) fail("PipeWire: %s", message);
}

static gboolean startup_timeout(gpointer data)
{
    (void)data;
    cast.timeout = 0;
    for (Output *out = cast.outputs; out; out = out->next) {
        if (!out->received) {
            fail("Timed out waiting for niri cursor metadata from PipeWire");
            break;
        }
    }
    return G_SOURCE_REMOVE;
}

gboolean niri_start(void)
{
    static const struct pw_core_events events = {
        .version = PW_VERSION_CORE_EVENTS,
        .error = core_error,
    };
    if (!pw_check_library_version(1, 4, 8)) {
        fail("niri cursor metadata requires PipeWire 1.4.8 or newer");
        return FALSE;
    }
    pw_init(NULL, NULL);
    cast.loop = pw_loop_new(NULL);
    if (!cast.loop) {
        fail("PipeWire loop: %s", g_strerror(errno));
        pw_deinit();
        return FALSE;
    }
    pw_loop_enter(cast.loop);
    cast.context = pw_context_new(cast.loop, NULL, 0);
    if (cast.context) cast.core = pw_context_connect(cast.context, NULL, 0);
    if (!cast.core) {
        fail("PipeWire connection: %s", g_strerror(errno));
        niri_stop();
        return FALSE;
    }
    pw_core_add_listener(cast.core, &cast.listener, &events, NULL);
    cast.watch = g_unix_fd_add(pw_loop_get_fd(cast.loop), G_IO_IN, dispatch, NULL);

    g_autoptr(GError) error = NULL;
    cast.bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
    if (cast.bus && call("CreateSession", g_variant_new("(a{sv})", NULL), &cast.session, &error)) {
        cast.closed = g_dbus_connection_signal_subscribe(cast.bus, SERVICE, SESSION, "Closed",
            cast.session, NULL, G_DBUS_SIGNAL_FLAGS_NONE, cast_signal, NULL, NULL);
        if (record_outputs(&error) && call("Start", NULL, NULL, &error)) {
            cast.timeout = g_timeout_add_seconds(8, startup_timeout, NULL);
            return TRUE;
        }
    }
    fail("niri ScreenCast: %s", error ? error->message : "no active outputs");
    niri_stop();
    return FALSE;
}

void niri_stop(void)
{
    if (!cast.loop) return;
    pointer_visible = FALSE;
    if (cast.timeout) g_source_remove(cast.timeout);
    if (cast.watch) g_source_remove(cast.watch);
    if (cast.closed) g_dbus_connection_signal_unsubscribe(cast.bus, cast.closed);
    if (cast.core) spa_hook_remove(&cast.listener);
    while (cast.outputs) {
        Output *out = cast.outputs;
        cast.outputs = out->next;
        g_dbus_connection_signal_unsubscribe(cast.bus, out->subscription);
        if (out->stream) {
            spa_hook_remove(&out->listener);
            pw_stream_destroy(out->stream);
        }
        g_free(out);
    }
    if (cast.session) {
        g_autoptr(GError) error = NULL;
        if (!call("Stop", NULL, NULL, &error)) g_warning("niri ScreenCast Stop: %s", error->message);
        g_free(cast.session);
    }
    g_clear_object(&cast.bus);
    if (cast.core) pw_core_disconnect(cast.core);
    if (cast.context) pw_context_destroy(cast.context);
    pw_loop_leave(cast.loop);
    pw_loop_destroy(cast.loop);
    pw_deinit();
    cast = (typeof(cast)){0};
}
