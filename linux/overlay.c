#include "cat.h"
#include <epoxy/gl.h>
#include <gtk-layer-shell.h>
#include <math.h>

typedef struct {
    GtkWidget *window;
    GtkGLArea *area;
    GLuint program, vao, buffers[2];
    GdkRectangle clip;
    PangoLayout *frog;
    PangoRectangle ink;
} View;

// GTK paints asynchronously; both sides of a monitor seam use the same pose.
static Frame latest;
static View *views;
static int n_views;
static char *fragment;

static gboolean attach(GLuint program, GLenum kind, const char *source)
{
    GLuint shader = glCreateShader(kind);
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    GLint ok;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok) {
        glAttachShader(program, shader);
    } else {
        char log[2048];
        glGetShaderInfoLog(shader, sizeof log, NULL, log);
        fail("Compiling %s shader: %s", kind == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
    }
    glDeleteShader(shader);
    return ok;
}

static void realize(GtkGLArea *area, View *v)
{
    static const char vertex[] =
        "#version 430 core\n"
        "void main() {\n"
        "    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n"
        "    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
        "}\n";
    gtk_gl_area_make_current(area);
    GError *error = gtk_gl_area_get_error(area);
    if (error) {
        fail("Creating OpenGL 4.3 context: %s", error->message);
        return;
    }
    if (!epoxy_is_desktop_gl() || epoxy_gl_version() < 43) {
        fail("OpenGL 4.3 required, got %s", (const char *)glGetString(GL_VERSION));
        return;
    }
    if (!fragment && !g_file_get_contents(shader_path, &fragment, NULL, &error)) {
        fail("Reading shader: %s", error->message);
        g_error_free(error);
        return;
    }
    GLuint program = glCreateProgram();
    if (!attach(program, GL_VERTEX_SHADER, vertex) || !attach(program, GL_FRAGMENT_SHADER, fragment)) {
        glDeleteProgram(program);
        return;
    }
    glLinkProgram(program);
    GLint ok;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(program, sizeof log, NULL, log);
        fail("Linking cat shader: %s", log);
        glDeleteProgram(program);
        return;
    }
    v->program = program;
    glGenVertexArrays(1, &v->vao);
    glGenBuffers(2, v->buffers);
    glBindBuffer(GL_UNIFORM_BUFFER, v->buffers[0]);
    glBufferData(GL_UNIFORM_BUFFER, sizeof latest.u, NULL, GL_STREAM_DRAW);
    glBindBuffer(GL_UNIFORM_BUFFER, v->buffers[1]);
    glBufferData(GL_UNIFORM_BUFFER, sizeof latest.prim, NULL, GL_STREAM_DRAW);
}

static void unrealize(GtkGLArea *area, View *v)
{
    if (!v->program) return;
    gtk_gl_area_make_current(area);
    glDeleteBuffers(2, v->buffers);
    glDeleteVertexArrays(1, &v->vao);
    glDeleteProgram(v->program);
    v->program = 0;
}

static gboolean render(GtkGLArea *area, GdkGLContext *context, View *v)
{
    (void)context;
    if (!v->program) return TRUE;
    GtkWidget *widget = GTK_WIDGET(area);
    int scale = gtk_widget_get_scale_factor(widget);
    int width = gtk_widget_get_allocated_width(widget), height = gtk_widget_get_allocated_height(widget);
    glViewport(0, 0, width * scale, height * scale);
    // Keep gl_FragCoord relative to the whole canvas even on a partial output.
    GdkRectangle r = v->clip;
    gboolean clipped = r.width != width || r.height != height;
    if (clipped) {
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_SCISSOR_TEST);
        glScissor(r.x * scale, (height - r.y - r.height) * scale, r.width * scale, r.height * scale);
    }
    latest.u[0][0] = latest.size * scale;
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, v->buffers[0]);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof latest.u, latest.u);
    glBindBufferBase(GL_UNIFORM_BUFFER, 1, v->buffers[1]);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, (int)latest.u[0][2] * sizeof latest.prim[0], latest.prim);
    glUseProgram(v->program);
    glBindVertexArray(v->vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    if (clipped) glDisable(GL_SCISSOR_TEST);
    return TRUE;
}

// The drawings in Toys.cs, in the same y-up canvas as the shader.
static void color(cairo_t *cr, unsigned rgb, double alpha)
{
    cairo_set_source_rgba(cr, (rgb >> 16) / 255., ((rgb >> 8) & 255) / 255., (rgb & 255) / 255., alpha);
}

static void stroke(cairo_t *cr, unsigned rgb, double width, double alpha)
{
    color(cr, rgb, alpha);
    cairo_set_line_width(cr, width);
    cairo_stroke(cr);
}

static void rim(cairo_t *cr)
{
    color(cr, 0xfafaf7, 1);
    cairo_set_line_width(cr, 3.6);
    cairo_stroke_preserve(cr);
}

static void fill(cairo_t *cr, unsigned rgb)
{
    color(cr, rgb, 1);
    cairo_fill_preserve(cr);
    stroke(cr, 0, .7, .22);
}

static void oval(cairo_t *cr, double x, double y, double rx, double ry)
{
    cairo_save(cr);
    cairo_translate(cr, x, y);
    cairo_scale(cr, rx, ry);
    cairo_new_sub_path(cr);
    cairo_arc(cr, 0, 0, 1, 0, 2 * G_PI);
    cairo_close_path(cr);
    cairo_restore(cr);
}

static void yarn(cairo_t *cr)
{
    cairo_move_to(cr, 6, -6);
    cairo_curve_to(cr, 10, -11, 12, -1, 17, -5);
    rim(cr);
    stroke(cr, 0xc23a54, 1.5, 1);
    oval(cr, 0, 0, 8.5, 8.5);
    rim(cr);
    fill(cr, 0xc23a54);
    oval(cr, 0, 0, 8.5, 8.5);
    cairo_clip(cr);
    cairo_move_to(cr, -2, -8);
    cairo_curve_to(cr, -5, -3, -5, 2, -1, 8);
    cairo_move_to(cr, 2, -8);
    cairo_curve_to(cr, 0, -3, 0, 2, 4, 7);
    stroke(cr, 0, 1, .25);
    for (int y = -5; y <= 3; y += 4) {
        cairo_move_to(cr, -8, y);
        cairo_curve_to(cr, -2, y + 3, 3, y + 3, 8, y - 1);
    }
    stroke(cr, 0xffffff, 1, .6);
}

static void mouse(cairo_t *cr, double t)
{
    double wag = sin(14 * t) * 3, w = 1.2 + fabs(cos(9 * t)) * 3.4;
    cairo_move_to(cr, -10, -2);
    cairo_curve_to(cr, -15, -5, -18, 5 - wag, -23, 1 + wag);
    rim(cr);
    stroke(cr, 0xe58b98, 1.8, 1);
    cairo_move_to(cr, -3, 6);
    cairo_line_to(cr, -3, 10);
    oval(cr, -3 - w / 2, 12.2, w / 2, 2.2);
    oval(cr, -3 + w / 2, 12.2, w / 2, 2.2);
    rim(cr);
    stroke(cr, 0xd9a02b, 1.7, 1);
    cairo_move_to(cr, 13, -2);
    cairo_curve_to(cr, 8, 11, -11, 12, -11, -4);
    cairo_curve_to(cr, -9, -6, 10, -6, 13, -2);
    rim(cr);
    fill(cr, 0x9aa6b5);
    oval(cr, 3.5, 6, 3.6, 3.8);
    rim(cr);
    fill(cr, 0xb9c3cf);
    oval(cr, 3.7, 5.8, 2, 2.2);
    fill(cr, 0xf0a9b4);
    oval(cr, 8, 1.6, 1.2, 1.4);
    fill(cr, 0x1d1d1f);
    oval(cr, 13, -1.6, 1.4, 1.3);
    fill(cr, 0xe58b98);
}

static void feather(cairo_t *cr, double t)
{
    const unsigned colors[] = { 0x37a6a0, 0xf0a33a, 0xe0567a };
    double angle = .62 + .06 * sin(11 * t);
    for (int i = 0; i < 3; i++) {
        int n = i == 2 ? 19 : 15;
        cairo_save(cr);
        cairo_rotate(cr, i == 2 ? 0 : (i ? angle : -angle));
        cairo_move_to(cr, 0, 0);
        cairo_curve_to(cr, -6.5, -.35 * n, -4, -.9 * n, 0, -n);
        cairo_curve_to(cr, 4, -.9 * n, 6.5, -.35 * n, 0, 0);
        rim(cr);
        fill(cr, colors[i]);
        cairo_move_to(cr, 0, 0);
        cairo_line_to(cr, 0, -11);
        stroke(cr, 0xffffff, .9, .7);
        cairo_restore(cr);
    }
    oval(cr, 0, 0, 2.8, 2.8);
    fill(cr, 0x7a4b2e);
}

static void fish(cairo_t *cr, double t)
{
    double w = sin(t * 13) * 2;
    cairo_move_to(cr, -8, 0);
    cairo_line_to(cr, -16.5, 6.5 + w);
    cairo_curve_to(cr, -14, 2 + w, -14, -2 + w, -16.5, -6.5 + w);
    cairo_close_path(cr);
    rim(cr);
    fill(cr, 0xf08a4b);
    cairo_move_to(cr, 14, 0);
    cairo_curve_to(cr, 8, 10.5, -4, 9, -10, 0);
    cairo_curve_to(cr, -4, -9, 8, -10.5, 14, 0);
    rim(cr);
    fill(cr, 0x4fa9d8);
    for (double x = -4.5; x < 4; x += 4) {
        cairo_move_to(cr, x, 4.6);
        cairo_curve_to(cr, x + 1.7, 1.5, x + 1.7, -1.5, x, -4.6);
    }
    stroke(cr, 0xffffff, 1.2, .75);
    cairo_move_to(cr, 7.6, 3);
    cairo_line_to(cr, 10, .6);
    cairo_move_to(cr, 10, 3);
    cairo_line_to(cr, 7.6, .6);
    stroke(cr, 0x1d1d1f, 1.1, 1);
}

static void draw_toy(cairo_t *cr, int height)
{
    double k = fabs(latest.toy_scale), t = latest.u[0][3];
    if (k < .02) return;
    cairo_translate(cr, 0, height);
    cairo_scale(cr, latest.size, -latest.size);
    cairo_translate(cr, latest.toy_x, latest.toy_y);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    if (latest.toy == 4) {
        double x = (120 - latest.toy_x) * .55, y = 216 - latest.toy_y;
        cairo_pattern_t *string = cairo_pattern_create_linear(0, 0, 0, y);
        cairo_pattern_add_color_stop_rgba(string, 0, .54, .42, .35, .9 * k);
        cairo_pattern_add_color_stop_rgba(string, 1, .54, .42, .35, 0);
        cairo_set_source(cr, string);
        cairo_pattern_destroy(string);
        cairo_move_to(cr, 0, 0);
        cairo_curve_to(cr, 0, y / 3, x / 3, 2 * y / 3, x, y);
        cairo_set_line_width(cr, 1.3);
        cairo_stroke(cr);
    }
    cairo_scale(cr, latest.toy_scale, k);
    cairo_rotate(cr, latest.toy_turn);
    switch (latest.toy) {
    case 2: yarn(cr); break;
    case 3: mouse(cr, t); break;
    case 4: feather(cr, t); break;
    case 5: fish(cr, t); break;
    }
}

static gboolean draw(GtkWidget *window, cairo_t *cr, View *v)
{
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    int height = gtk_widget_get_allocated_height(window);
    gboolean picture = latest.u[15][2] == 5;
    if (!picture) gtk_container_propagate_draw(GTK_CONTAINER(window), GTK_WIDGET(v->area), cr);
    if (picture || latest.toy) {
        gdk_cairo_rectangle(cr, &v->clip);
        cairo_clip(cr);
    }
    if (picture) {
        if (!v->frog) {
            v->frog = gtk_widget_create_pango_layout(window, "\U0001F438");
            PangoFontDescription *font = pango_font_description_from_string("Noto Color Emoji,emoji");
            pango_font_description_set_absolute_size(font, 52 * latest.size * PANGO_SCALE);
            pango_layout_set_font_description(v->frog, font);
            pango_font_description_free(font);
            pango_layout_get_pixel_extents(v->frog, &v->ink, NULL);
        }
        cairo_move_to(cr, latest.u[1][0] * latest.size - v->ink.x - v->ink.width / 2.,
                      height - latest.u[1][1] * latest.size - v->ink.y - v->ink.height / 2.);
        pango_cairo_show_layout(cr, v->frog);
    }
    if (latest.toy) draw_toy(cr, height);
    return TRUE;
}

// GTK recalculates the toplevel's input shape when it allocates the window.
// Override that final shape before GDK commits the buffer, including on resize.
static void passthrough(GtkWidget *widget)
{
    if (!gtk_widget_get_realized(widget)) return;
    cairo_region_t *empty = cairo_region_create();
    gdk_window_input_shape_combine_region(gtk_widget_get_window(widget), empty, 0, 0);
    cairo_region_destroy(empty);
}

static void create_view(View *v, GdkMonitor *monitor)
{
    v->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    GtkWindow *window = GTK_WINDOW(v->window);
    gtk_window_set_decorated(window, FALSE);
    gtk_window_set_accept_focus(window, FALSE);
    gtk_window_set_focus_on_map(window, FALSE);
    gtk_widget_set_app_paintable(v->window, TRUE);
    gtk_widget_set_visual(v->window, gdk_screen_get_rgba_visual(gtk_widget_get_screen(v->window)));
    gtk_layer_init_for_window(window);
    gtk_layer_set_namespace(window, "cat-cursor");
    gtk_layer_set_layer(window, GTK_LAYER_SHELL_LAYER_OVERLAY);
    gtk_layer_set_monitor(window, monitor);
    gtk_layer_set_keyboard_mode(window, GTK_LAYER_SHELL_KEYBOARD_MODE_NONE);
    gtk_layer_set_anchor(window, GTK_LAYER_SHELL_EDGE_TOP, TRUE);
    gtk_layer_set_anchor(window, GTK_LAYER_SHELL_EDGE_LEFT, TRUE);
    gtk_layer_set_exclusive_zone(window, -1);
    v->area = GTK_GL_AREA(gtk_gl_area_new());
    gtk_gl_area_set_use_es(v->area, FALSE);
    gtk_gl_area_set_required_version(v->area, 4, 3);
    gtk_gl_area_set_has_alpha(v->area, TRUE);
    gtk_gl_area_set_auto_render(v->area, FALSE);
    gtk_container_add(GTK_CONTAINER(window), GTK_WIDGET(v->area));
    g_signal_connect(v->area, "realize", G_CALLBACK(realize), v);
    g_signal_connect(v->area, "unrealize", G_CALLBACK(unrealize), v);
    g_signal_connect(v->area, "render", G_CALLBACK(render), v);
    g_signal_connect(window, "draw", G_CALLBACK(draw), v);
    g_signal_connect_after(window, "size-allocate", G_CALLBACK(passthrough), NULL);
    g_signal_connect(window, "destroy", G_CALLBACK(gtk_widget_destroyed), &v->window);
}

void overlay_draw(const Frame *frame)
{
    GdkDisplay *display = gdk_display_get_default();
    if (!views) {
        n_views = gdk_display_get_n_monitors(display);
        views = g_new0(View, n_views);
    }
    if (latest.size != frame->size)
        for (int i = 0; i < n_views; i++) g_clear_object(&views[i].frog);
    latest = *frame;
    int width = ceil(240 * frame->size), height = ceil(220 * frame->size);
    GdkRectangle canvas = { lround(frame->x - 120 * frame->size),
                            lround(frame->y + 58 * frame->size) - height, width, height };
    // Keep the head on screen when the pointer touches the top edge.
    GdkMonitor *under = gdk_display_get_monitor_at_point(display, frame->x, frame->y);
    if (under) {
        GdkRectangle screen;
        gdk_monitor_get_geometry(under, &screen);
        canvas.y = MAX(canvas.y, screen.y - (int)(62 * frame->size));
    }
    for (int i = 0; i < n_views; i++) {
        View *v = &views[i];
        GdkMonitor *monitor = gdk_display_get_monitor(display, i);
        GdkRectangle bounds;
        gdk_monitor_get_geometry(monitor, &bounds);
        if (!gdk_rectangle_intersect(&canvas, &bounds, &v->clip)) {
            if (v->window) gtk_widget_hide(v->window);
            continue;
        }
        v->clip.x -= canvas.x;
        v->clip.y -= canvas.y;
        if (!v->window) create_view(v, monitor);
        GtkWindow *window = GTK_WINDOW(v->window);
        // Signed margins let each surface straddle its output's top/left edges.
        gtk_layer_set_margin(window, GTK_LAYER_SHELL_EDGE_LEFT, canvas.x - bounds.x);
        gtk_layer_set_margin(window, GTK_LAYER_SHELL_EDGE_TOP, canvas.y - bounds.y);
        int w, h;
        gtk_widget_get_size_request(v->window, &w, &h);
        if (w != width || h != height) {
            gtk_widget_set_size_request(v->window, width, height);
            gtk_window_resize(window, 1, 1);
        }
        if (!gtk_widget_get_visible(v->window)) {
            gtk_widget_show_all(v->window);
            passthrough(v->window);
        }
        if (latest.u[15][2] == 5) gtk_widget_queue_draw(v->window);
        else gtk_gl_area_queue_render(v->area);
    }
}

void overlay_hide(void)
{
    for (int i = 0; i < n_views; i++)
        if (views[i].window) gtk_widget_hide(views[i].window);
}

void overlay_stop(void)
{
    for (int i = 0; i < n_views; i++) {
        if (views[i].window) gtk_widget_destroy(views[i].window);
        g_clear_object(&views[i].frog);
    }
    g_clear_pointer(&views, g_free);
    g_clear_pointer(&fragment, g_free);
    n_views = 0;
}
