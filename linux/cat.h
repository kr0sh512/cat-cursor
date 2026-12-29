#pragma once
#include <gtk/gtk.h>

// Coordinates are global logical pixels, y down. Button bits: left 1, right 2, middle 4.
typedef struct {
    double x, y;
    int held, clicks;
    double scroll;
} Pointer;

extern Pointer pointer_state;
extern gboolean pointer_visible;
void fail(const char *format, ...) G_GNUC_PRINTF(1,2);

gboolean niri_start(void);
void niri_stop(void);
gboolean hypr_start(void);
void hypr_stop(void);
void buttons_start(void);
void buttons_stop(void);

// Shared with Program.cs. The first two arrays are the shader's uniform blocks.
typedef struct {
    float u[16][4], prim[100][20];
    double x, y;
    float size, toy_x, toy_y, toy_scale, toy_turn;
    int toy;
} Frame;

typedef int (*Step)(Frame *, const Pointer *, double dt, int style, int toy, int naps);
extern const char *shader_path;
void overlay_draw(const Frame *frame);
void overlay_hide(void);
void overlay_stop(void);
