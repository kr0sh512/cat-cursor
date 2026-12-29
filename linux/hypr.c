#include "cat.h"
#include <errno.h>
#include <glib-unix.h>
#include <json-c/json.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static struct sockaddr_un address = { .sun_family = AF_UNIX };
static guint timer, reader;
static int connection = -1;
static gint64 deadline;
static char reply[256];
static size_t used;

static void disconnect_ipc(void)
{
    g_clear_handle_id(&reader, g_source_remove);
    if (connection >= 0) close(connection);
    connection = -1;
}

void hypr_stop(void)
{
    g_clear_handle_id(&timer, g_source_remove);
    disconnect_ipc();
    deadline = 0;
    pointer_visible = FALSE;
}

static gboolean read_position(int fd, GIOCondition condition, gpointer data)
{
    (void)data;
    ssize_t n = recv(fd, reply + used, sizeof reply - used, 0);
    if (n < 0 && (errno == EINTR || (errno == EAGAIN && condition == G_IO_IN)))
        return G_SOURCE_CONTINUE;
    if (n > 0) {
        used += n;
        if (used < sizeof reply) return G_SOURCE_CONTINUE;
    }

    // Socket 1 closes the connection after each reply. Read through HUP to EOF.
    reader = 0;
    disconnect_ipc();
    deadline = 0;
    if (n != 0) {
        fail("Hyprland: failed to read cursor position");
        return G_SOURCE_REMOVE;
    }
    reply[used] = '\0';
    json_object *obj = json_tokener_parse(reply), *x, *y;
    if (json_object_object_get_ex(obj, "x", &x) && json_object_is_type(x, json_type_int) &&
        json_object_object_get_ex(obj, "y", &y) && json_object_is_type(y, json_type_int)) {
        // Hyprland's cursorpos and Wayland xdg-output (GdkMonitor) share logical coordinates.
        pointer_state.x = json_object_get_int(x);
        pointer_state.y = json_object_get_int(y);
        pointer_visible = TRUE;
    } else {
        fail("Hyprland: invalid response to j/cursorpos");
    }
    json_object_put(obj);
    return G_SOURCE_REMOVE;
}

static int request_position(void)
{
    static const char request[] = "j/cursorpos";
    connection = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (connection < 0 || connect(connection, (struct sockaddr *)&address, sizeof address) < 0)
        return errno;

    ssize_t n = send(connection, request, sizeof request - 1, MSG_NOSIGNAL);
    if (n != sizeof request - 1) return n < 0 ? errno : EIO;
    used = 0;
    reader = g_unix_fd_add(connection, G_IO_IN | G_IO_HUP | G_IO_ERR, read_position, NULL);
    return 0;
}

static gboolean poll_position(gpointer data)
{
    (void)data;
    // Keep at most one request in flight, including time spent waiting for a full listen queue.
    gint64 now = g_get_monotonic_time();
    if (!deadline) deadline = now + 2 * G_TIME_SPAN_SECOND;
    if (now >= deadline) {
        fail("Hyprland: cursor position request timed out");
    } else {
        if (connection >= 0) return G_SOURCE_CONTINUE;
        int error = request_position();
        if (!error) return G_SOURCE_CONTINUE;
        disconnect_ipc();
        if (error == EAGAIN || error == EINTR) return G_SOURCE_CONTINUE;
        fail("Hyprland: cannot request cursor position: %s", g_strerror(error));
    }
    timer = 0;
    hypr_stop();
    return G_SOURCE_REMOVE;
}

gboolean hypr_start(void)
{
    const char *runtime = g_getenv("XDG_RUNTIME_DIR");
    const char *instance = g_getenv("HYPRLAND_INSTANCE_SIGNATURE");
    if (!runtime || !*runtime || !instance || !*instance) {
        fail("Hyprland: missing XDG_RUNTIME_DIR or HYPRLAND_INSTANCE_SIGNATURE");
        return FALSE;
    }
    int len = g_snprintf(address.sun_path, sizeof address.sun_path,
                         "%s/hypr/%s/.socket.sock", runtime, instance);
    if (len < 0 || (size_t)len >= sizeof address.sun_path) {
        fail("Hyprland: IPC socket path is too long");
        return FALSE;
    }
    if (!poll_position(NULL)) return FALSE;
    timer = g_timeout_add(16, poll_position, NULL);
    return TRUE;
}
