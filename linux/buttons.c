#include "cat.h"
#include <errno.h>
#include <fcntl.h>
#include <glib-unix.h>
#include <libevdev/libevdev.h>
#include <libudev.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <unistd.h>

typedef struct {
    dev_t number;
    struct libevdev *device;
    guint watch;
} Mouse;

static GSList *mice;
static struct udev *udev;
static struct udev_monitor *monitor;
static guint hotplug;

static void update_held(void)
{
    pointer_state.held = 0;
    for (GSList *l = mice; l; l = l->next) {
        Mouse *mouse = l->data;
        for (int code = BTN_LEFT; code <= BTN_MIDDLE; code++)
            if (libevdev_get_event_value(mouse->device, EV_KEY, code))
                pointer_state.held |= 1 << (code - BTN_LEFT);
    }
}

static void unavailable(void)
{
    g_message("No readable mouse devices; click and wheel reactions are unavailable");
}

static void remove_mouse(Mouse *mouse)
{
    mice = g_slist_remove(mice, mouse);
    g_source_remove(mouse->watch);
    close(libevdev_get_fd(mouse->device));
    libevdev_free(mouse->device);
    g_free(mouse);
    update_held();
}

static gboolean read_mouse(int fd, GIOCondition condition, gpointer data)
{
    (void)fd;
    Mouse *mouse = data;
    struct input_event event;
    unsigned flags = LIBEVDEV_READ_FLAG_NORMAL;
    while (condition & G_IO_IN) {
        int rc = libevdev_next_event(mouse->device, flags, &event);
        if (rc == LIBEVDEV_READ_STATUS_SYNC) {
            // Recover held buttons after SYN_DROPPED without inventing clicks.
            flags = LIBEVDEV_READ_FLAG_SYNC;
            continue;
        }
        if (rc == -EAGAIN && flags == LIBEVDEV_READ_FLAG_SYNC) {
            flags = LIBEVDEV_READ_FLAG_NORMAL;
            continue;
        }
        if (rc == -EAGAIN) {
            update_held();
            return G_SOURCE_CONTINUE;
        }
        if (rc == -EINTR) continue;
        if (rc < 0) break;
        if (event.type == EV_KEY && event.code >= BTN_LEFT && event.code <= BTN_MIDDLE && event.value == 1)
            pointer_state.clicks |= 1 << (event.code - BTN_LEFT);
        if (event.type == EV_REL) {
            if (event.code == REL_WHEEL || event.code == REL_HWHEEL)
                pointer_state.scroll += event.value * 6.0;
            if (event.code == REL_WHEEL_HI_RES || event.code == REL_HWHEEL_HI_RES)
                pointer_state.scroll += event.value * (6.0 / 120.0);
        }
    }
    remove_mouse(mouse);
    if (!mice) unavailable();
    return G_SOURCE_REMOVE;
}

static gboolean set_mask(int fd, unsigned type, unsigned long *bits, size_t size)
{
    struct input_mask mask = { .type = type, .codes_size = size, .codes_ptr = (uintptr_t)bits };
    return ioctl(fd, EVIOCSMASK, &mask) == 0;
}

// Kernel-side masks apply to this fd only. Don't wake up for motion, or count
// both the compatibility and high-resolution wheel events for the same turn.
static gboolean filter_mouse(int fd, struct libevdev *device)
{
    enum { word_bits = 8 * sizeof(unsigned long) };
    unsigned long types = (1UL << EV_KEY) | (1UL << EV_REL);
    unsigned long keys[BTN_MIDDLE / word_bits + 1] = {0};
    for (int code = BTN_LEFT; code <= BTN_MIDDLE; code++)
        keys[code / word_bits] |= 1UL << (code % word_bits);
    int v = libevdev_has_event_code(device, EV_REL, REL_WHEEL_HI_RES) ? REL_WHEEL_HI_RES : REL_WHEEL;
    int h = libevdev_has_event_code(device, EV_REL, REL_HWHEEL_HI_RES) ? REL_HWHEEL_HI_RES : REL_HWHEEL;
    unsigned long wheels = (1UL << v) | (1UL << h);
    return set_mask(fd, EV_SYN, &types, sizeof types) &&
           set_mask(fd, EV_KEY, keys, sizeof keys) && set_mask(fd, EV_REL, &wheels, sizeof wheels);
}

static void device_changed(struct udev_device *dev)
{
    if (!g_str_has_prefix(udev_device_get_sysname(dev), "event")) return;
    dev_t number = udev_device_get_devnum(dev);
    gboolean eligible = g_strcmp0(udev_device_get_action(dev), "remove") != 0 &&
        g_strcmp0(udev_device_get_property_value(dev, "ID_INPUT_MOUSE"), "1") == 0 &&
        g_strcmp0(udev_device_get_property_value(dev, "ID_INPUT_KEYBOARD"), "1") != 0;
    for (GSList *l = mice; l; l = l->next) {
        Mouse *mouse = l->data;
        if (mouse->number != number) continue;
        if (!eligible) {
            remove_mouse(mouse);
            if (!mice) unavailable();
        }
        return;
    }
    const char *path = udev_device_get_devnode(dev);
    if (!eligible || !path) return;
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return;
    struct libevdev *device = NULL;
    if (libevdev_new_from_fd(fd, &device) < 0 || !filter_mouse(fd, device)) {
        if (device) libevdev_free(device);
        close(fd);
        return;
    }
    Mouse *mouse = g_new(Mouse, 1);
    mouse->number = number;
    mouse->device = device;
    mouse->watch = g_unix_fd_add(fd, G_IO_IN | G_IO_HUP | G_IO_ERR, read_mouse, mouse);
    mice = g_slist_prepend(mice, mouse);
    update_held();
}

static gboolean on_hotplug(int fd, GIOCondition condition, gpointer data)
{
    (void)fd;
    (void)data;
    if (!(condition & G_IO_IN)) {
        hotplug = 0;
        g_message("Mouse hotplug monitoring stopped");
        return G_SOURCE_REMOVE;
    }
    struct udev_device *dev = udev_monitor_receive_device(monitor);
    if (dev) {
        device_changed(dev);
        udev_device_unref(dev);
    }
    return G_SOURCE_CONTINUE;
}

void buttons_start(void)
{
    udev = udev_new();
    if (!udev) {
        unavailable();
        return;
    }
    monitor = udev_monitor_new_from_netlink(udev, "udev");
    if (monitor && udev_monitor_filter_add_match_subsystem_devtype(monitor, "input", NULL) == 0 &&
        udev_monitor_enable_receiving(monitor) == 0)
        hotplug = g_unix_fd_add(udev_monitor_get_fd(monitor), G_IO_IN | G_IO_ERR | G_IO_HUP, on_hotplug, NULL);
    else
        g_message("Mouse hotplug monitoring unavailable");

    struct udev_enumerate *scan = udev_enumerate_new(udev);
    if (scan) {
        udev_enumerate_add_match_subsystem(scan, "input");
        udev_enumerate_add_match_sysname(scan, "event*");
        udev_enumerate_add_match_property(scan, "ID_INPUT_MOUSE", "1");
        udev_enumerate_scan_devices(scan);
        struct udev_list_entry *entry;
        udev_list_entry_foreach(entry, udev_enumerate_get_list_entry(scan)) {
            struct udev_device *dev = udev_device_new_from_syspath(udev, udev_list_entry_get_name(entry));
            if (dev) {
                device_changed(dev);
                udev_device_unref(dev);
            }
        }
        udev_enumerate_unref(scan);
    }
    if (!mice) unavailable();
}

void buttons_stop(void)
{
    g_clear_handle_id(&hotplug, g_source_remove);
    while (mice) remove_mouse(mice->data);
    g_clear_pointer(&monitor, udev_monitor_unref);
    g_clear_pointer(&udev, udev_unref);
}
