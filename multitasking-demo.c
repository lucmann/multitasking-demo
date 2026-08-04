/* multitasking-demo.c
 * OpenGL demo of GNOME Control Center Multitasking panel.
 * - Cards: 2 overlapping rects (shadow/bg + content), SVG texture mapped
 * - glScissor + glClear for row backgrounds
 * - glDrawArraysInstanced for switches & radio dots
 */

#include <gtk/gtk.h>
#include <epoxy/gl.h>
#include <librsvg/rsvg.h>
#include <cairo.h>

/* ---- Row layout ---- */
typedef enum { ROW_HEADER, ROW_CARD, ROW_RADIO, ROW_SPIN } RowType;

typedef struct {
    float x, y, w, h, r, g, b;
    int   type, toggle;
    GLuint tex;  /* texture for CARD rows */
} Row;

#define MAX_ROWS 32
static Row rows[MAX_ROWS];
static int  num_rows;

/* ---- Shaders ---- */
/* Texture shader for cards */
static const char *vs_tex =
    "#version 330 core\n"
    "layout(location=0) in vec2  aPos;\n"
    "layout(location=1) in vec2  aUV;\n"
    "uniform mat4 uProj;\n"
    "out vec2 vUV;\n"
    "void main() {\n"
    "  gl_Position = uProj * vec4(aPos, 0.0, 1.0);\n"
    "  vUV = aUV;\n"
    "}\n";

static const char *fs_tex =
    "#version 330 core\n"
    "in vec2 vUV;\n"
    "uniform sampler2D uTex;\n"
    "uniform vec3 uColor;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "  vec4 texel = texture(uTex, vUV);\n"
    "  FragColor = vec4(mix(uColor, texel.rgb, texel.a), 1.0);\n"
    "}\n";

/* Instanced shader for switches & dots */
static const char *vs_inst =
    "#version 330 core\n"
    "layout(location=0) in vec2  aPos;\n"
    "layout(location=1) in vec3  iColor;\n"
    "layout(location=2) in float iToggle;\n"
    "layout(location=3) in vec2  iOffset;\n"
    "uniform mat4 uProj;\n"
    "flat out vec3  vColor;\n"
    "flat out float vToggle;\n"
    "void main() {\n"
    "  gl_Position = uProj * vec4(aPos + iOffset, 0.0, 1.0);\n"
    "  vColor  = iColor;\n"
    "  vToggle = iToggle;\n"
    "}\n";

static const char *fs_inst =
    "#version 330 core\n"
    "flat in vec3  vColor;\n"
    "flat in float vToggle;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "  vec3 c = vColor;\n"
    "  if (vToggle < 0.0) FragColor = vec4(c, 1.0);\n"
    "  else FragColor = vec4(mix(vec3(0.30), c, vToggle), 1.0);\n"
    "}\n";

static GLuint prog_tex, prog_inst;

/* VAOs for instanced draws */
static GLuint vao_switches, vbo_sw_inst; static int sw_count;
static GLuint vao_dots,    vbo_dot_inst; static int dot_count;

/* Card quad VAO for texture rendering */
static GLuint vao_card, vbo_card;

static GLuint compile(GLenum t, const char *s)
{
    GLuint sh = glCreateShader(t);
    glShaderSource(sh, 1, &s, NULL);
    glCompileShader(sh);
    return sh;
}

/* ---- Load SVG → GL texture ---- */
static GLuint load_svg_texture(const char *path, int width, int height)
{
    GError *err = NULL;
    RsvgHandle *handle = rsvg_handle_new_from_file(path, &err);
    if (!handle) return 0;

    cairo_surface_t *surface = cairo_image_surface_create(
        CAIRO_FORMAT_ARGB32, width, height);
    cairo_t *cr = cairo_create(surface);

    RsvgRectangle viewport = {0, 0, width, height};
    rsvg_handle_render_document(handle, cr, &viewport, &err);
    cairo_destroy(cr);

    unsigned char *data = cairo_image_surface_get_data(surface);
    int stride = cairo_image_surface_get_stride(surface);

    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
                 GL_BGRA, GL_UNSIGNED_BYTE, data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    cairo_surface_destroy(surface);
    g_object_unref(handle);
    return tex;
}

/* ---- Build layout ---- */
static void add_header(float y, float r, float g, float b)
{
    rows[num_rows++] = (Row){6, y, 628, 32, r, g, b, ROW_HEADER, 0, 0};
}
static void add_card(float y, float r, float g, float b, int on, GLuint tex)
{
    rows[num_rows++] = (Row){6, y, 628, 50, r, g, b, ROW_CARD, on, tex};
}
static void add_radio(float y, float r, float g, float b, int sel)
{
    rows[num_rows++] = (Row){6, y, 628, 48, r, g, b, ROW_RADIO, sel, 0};
}
static void add_spin(float y)
{
    rows[num_rows++] = (Row){6, y, 628, 48, 0.5, 0.5, 0.5, ROW_SPIN, 0, 0};
}

static void layout(void)
{
    num_rows = 0; float y = 4;

    /* Load SVG textures */
    GLuint tex_hot   = load_svg_texture("assets/hot-corner.svg", 48, 48);
    GLuint tex_resize= load_svg_texture("assets/active-screen-edges.svg", 48, 48);
    GLuint tex_pri   = load_svg_texture("assets/workspaces-primary-display.svg", 48, 48);
    GLuint tex_span  = load_svg_texture("assets/workspaces-span-displays.svg", 48, 48);

    /* Screen Edges */
    add_header(y, 0.6, 0.6, 0.6); y += 36;
    add_card(y,   0.3, 0.7, 0.9, 1, tex_hot);    y += 52;
    add_card(y,   0.5, 0.5, 0.9, 0, tex_resize);  y += 52;

    /* Workspaces */
    y += 12; add_header(y, 0.6, 0.6, 0.6); y += 36;
    add_radio(y, 0.4, 0.7, 0.9, 1); y += 50;
    add_radio(y, 0.4, 0.7, 0.9, 0); y += 50;
    add_spin(y);                     y += 50;

    /* Multi-Monitor */
    y += 12; add_header(y, 0.6, 0.6, 0.6); y += 36;
    add_card(y,   0.9, 0.7, 0.3, 1, tex_pri);   y += 52;
    add_card(y,   0.6, 0.9, 0.4, 0, tex_span);  y += 52;

    /* App Switching */
    y += 12; add_header(y, 0.6, 0.6, 0.6); y += 36;
    add_radio(y, 0.4, 0.7, 0.9, 1); y += 50;
    add_radio(y, 0.4, 0.7, 0.9, 0);
}

/* ---- scissor helper ---- */
static void scissor_row(int vp_h, Row *r, float pad)
{
    GLint sx = (GLint)(r->x + pad);
    GLint sy = vp_h - (GLint)(r->y + r->h - pad);
    GLint sw = (GLint)(r->w - 2*pad);
    GLint sh = (GLint)(r->h - 2*pad);
    if (sw < 1) sw = 1; if (sh < 1) sh = 1;
    glScissor(sx, sy, sw, sh);
}

/* ---- Draw a textured card: outer rect + inner rect with SVG ---- */
static void draw_card(int vp_h, Row *r, float proj[16])
{
    float px = r->x, py = r->y, pw = r->w, ph = r->h;
    float margin = 19.0f;

    glUseProgram(prog_tex);
    glUniformMatrix4fv(glGetUniformLocation(prog_tex, "uProj"), 1, GL_FALSE, proj);

    /* Outer rectangle (shadow/background) — 19px larger on each side */
    float ox = px - margin, oy = py - margin;
    float ow = pw + 2*margin, oh = ph + 2*margin;
    float outer[] = {
        ox,oy,  0,1,   ox+ow,oy,  1,1,   ox,oy+oh,  0,0,
        ox+ow,oy,  1,1,   ox+ow,oy+oh,  1,0,   ox,oy+oh,  0,0,
    };

    GLuint vao, vbo;
    glGenVertexArrays(1, &vao); glGenBuffers(1, &vbo);
    glBindVertexArray(vao); glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(outer), outer, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)(2*sizeof(float)));
    glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
    glUniform3f(glGetUniformLocation(prog_tex, "uColor"), 0.09f, 0.09f, 0.09f);
    glBindTexture(GL_TEXTURE_2D, 0);  /* no texture, solid color */
    glDrawArrays(GL_TRIANGLES, 0, 6);

    /* Inner rectangle (card content) with SVG texture */
    float inner[] = {
        px,py,  0,0,   px+pw,py,  1,0,   px,py+ph,  0,1,
        px+pw,py,  1,0,   px+pw,py+ph,  1,1,   px,py+ph,  0,1,
    };
    glBufferData(GL_ARRAY_BUFFER, sizeof(inner), inner, GL_STATIC_DRAW);
    glUniform3f(glGetUniformLocation(prog_tex, "uColor"), r->r, r->g, r->b);
    glBindTexture(GL_TEXTURE_2D, r->tex);  /* SVG texture */
    glDrawArrays(GL_TRIANGLES, 0, 6);

    glDeleteVertexArrays(1, &vao); glDeleteBuffers(1, &vbo);
}

/* ---- Upload instanced GPU data ---- */
static void upload_gpu(void)
{
    /* Switches: per-card instances */
    float sw_quad[] = { 0,0, 48,0, 0,24,  48,0, 48,24, 0,24 };
    float sw_inst[MAX_ROWS * 6];
    sw_count = 0;
    for (int i = 0; i < num_rows; i++) {
        Row *r = &rows[i];
        if (r->type == ROW_CARD) {
            int j = sw_count * 6;
            sw_inst[j+0]=r->r; sw_inst[j+1]=r->g; sw_inst[j+2]=r->b;
            sw_inst[j+3]=(float)r->toggle;
            sw_inst[j+4]=r->x+r->w-60; sw_inst[j+5]=r->y+(r->h-24)/2;
            sw_count++;
        }
    }
    glGenVertexArrays(1, &vao_switches);
    GLuint vbo; glGenBuffers(1, &vbo); glGenBuffers(1, &vbo_sw_inst);
    glBindVertexArray(vao_switches);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(sw_quad), sw_quad, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (void*)0);
    glEnableVertexAttribArray(0); glVertexAttribDivisor(0, 0);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_sw_inst);
    glBufferData(GL_ARRAY_BUFFER, sw_count*6*sizeof(float), sw_inst, GL_STATIC_DRAW);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6*sizeof(float), (void*)0);
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 6*sizeof(float), (void*)(3*sizeof(float)));
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, 6*sizeof(float), (void*)(4*sizeof(float)));
    glEnableVertexAttribArray(1); glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    glVertexAttribDivisor(1,1); glVertexAttribDivisor(2,1); glVertexAttribDivisor(3,1);

    /* Radio dots: per-radio instances */
    float dot_quad[] = { -8,-8, 8,-8, -8,8,  8,-8, 8,8, -8,8 };
    float dot_inst[MAX_ROWS * 8];
    dot_count = 0;
    for (int i = 0; i < num_rows; i++) {
        Row *r = &rows[i];
        if (r->type == ROW_RADIO) {
            int j = dot_count * 8;
            dot_inst[j+0]=r->r; dot_inst[j+1]=r->g; dot_inst[j+2]=r->b;
            dot_inst[j+3]=r->toggle ? 1.0f : 0.0f;
            dot_inst[j+4]=r->x+18; dot_inst[j+5]=r->y+r->h/2;
            dot_count++;
        }
    }
    glGenVertexArrays(1, &vao_dots);
    GLuint vbo2; glGenBuffers(1, &vbo2); glGenBuffers(1, &vbo_dot_inst);
    glBindVertexArray(vao_dots);
    glBindBuffer(GL_ARRAY_BUFFER, vbo2);
    glBufferData(GL_ARRAY_BUFFER, sizeof(dot_quad), dot_quad, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (void*)0);
    glEnableVertexAttribArray(0); glVertexAttribDivisor(0, 0);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_dot_inst);
    glBufferData(GL_ARRAY_BUFFER, dot_count*8*sizeof(float), dot_inst, GL_STATIC_DRAW);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 8*sizeof(float), (void*)0);
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 8*sizeof(float), (void*)(3*sizeof(float)));
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, 8*sizeof(float), (void*)(4*sizeof(float)));
    glEnableVertexAttribArray(1); glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);
    glVertexAttribDivisor(1,1); glVertexAttribDivisor(2,1); glVertexAttribDivisor(3,1);
}

/* ---- GL callbacks ---- */
static void realize_cb(GtkGLArea *a, gpointer d)
{
    (void)d; gtk_gl_area_make_current(a);

    prog_tex = glCreateProgram();
    GLuint vs = compile(GL_VERTEX_SHADER, vs_tex);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fs_tex);
    glAttachShader(prog_tex, vs); glAttachShader(prog_tex, fs);
    glLinkProgram(prog_tex);
    glDeleteShader(vs); glDeleteShader(fs);

    prog_inst = glCreateProgram();
    vs = compile(GL_VERTEX_SHADER, vs_inst);
    fs = compile(GL_FRAGMENT_SHADER, fs_inst);
    glAttachShader(prog_inst, vs); glAttachShader(prog_inst, fs);
    glLinkProgram(prog_inst);
    glDeleteShader(vs); glDeleteShader(fs);
}

static gboolean render_cb(GtkGLArea *area, GdkGLContext *ctx, gpointer d)
{
    (void)ctx; (void)d;
    if (num_rows == 0) { layout(); upload_gpu(); }

    int vp_w = gtk_widget_get_allocated_width(GTK_WIDGET(area));
    int vp_h = gtk_widget_get_allocated_height(GTK_WIDGET(area));
    if (vp_w < 10) vp_w = 640; if (vp_h < 10) vp_h = 700;

    glViewport(0, 0, vp_w, vp_h);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_SCISSOR_TEST);

    /* 1. Full background */
    glScissor(0, 0, vp_w, vp_h);
    glClearColor(0.12f, 0.12f, 0.12f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    /* 2. Non-card rows: scissored clears */
    for (int i = 0; i < num_rows; i++) {
        Row *r = &rows[i];
        if (r->type == ROW_CARD) continue; /* drawn later with texture */
        switch (r->type) {
        case ROW_HEADER: break;
        case ROW_RADIO:
            scissor_row(vp_h, r, 2);
            glClearColor(0.18f, 0.18f, 0.18f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            break;
        case ROW_SPIN:
            scissor_row(vp_h, r, 2);
            glClearColor(0.15f, 0.15f, 0.15f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            break;
        default: break;
        }
    }
    glDisable(GL_SCISSOR_TEST);

    /* 3. Projection */
    float proj[16] = {0};
    proj[0] = 2.0f/vp_w; proj[5] = -2.0f/vp_h;
    proj[10] = -1.0f; proj[12] = -1.0f; proj[13] = 1.0f; proj[15] = 1.0f;

    /* 4. Draw card rows: 2 overlapping rects + SVG texture */
    for (int i = 0; i < num_rows; i++) {
        if (rows[i].type == ROW_CARD)
            draw_card(vp_h, &rows[i], proj);
    }

    /* 5. Draw switches (glDrawArraysInstanced) */
    glUseProgram(prog_inst);
    glUniformMatrix4fv(glGetUniformLocation(prog_inst, "uProj"), 1, GL_FALSE, proj);
    glBindVertexArray(vao_switches);
    glDrawArraysInstanced(GL_TRIANGLES, 0, 6, sw_count);

    /* 6. Draw radio dots (glDrawArraysInstanced) */
    glBindVertexArray(vao_dots);
    glDrawArraysInstanced(GL_TRIANGLES, 0, 6, dot_count);

    return TRUE;
}

/* ---- Activate ---- */
static void activate_cb(GtkApplication *app, gpointer d)
{
    (void)d;
    GtkWidget *win = gtk_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(win), "Multitasking");
    gtk_window_set_default_size(GTK_WINDOW(win), 640, 700);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(GTK_WINDOW(win), box);

    GtkWidget *hdr = gtk_label_new("  Multitasking");
    gtk_widget_set_margin_top(hdr, 8);
    gtk_widget_set_margin_bottom(hdr, 8);
    gtk_box_append(GTK_BOX(box), hdr);

    GtkWidget *gl = gtk_gl_area_new();
    gtk_widget_set_vexpand(gl, TRUE);
    gtk_widget_set_hexpand(gl, TRUE);
    g_signal_connect(gl, "realize", G_CALLBACK(realize_cb), NULL);
    g_signal_connect(gl, "render", G_CALLBACK(render_cb), NULL);
    gtk_gl_area_set_auto_render(GTK_GL_AREA(gl), FALSE);
    gtk_box_append(GTK_BOX(box), gl);

    gtk_window_present(GTK_WINDOW(win));
    gtk_gl_area_queue_render(GTK_GL_AREA(gl));
}

int main(int argc, char *argv[])
{
    gtk_init();
    GtkApplication *app = gtk_application_new("com.example.multitasking",
                                              G_APPLICATION_FLAGS_NONE);
    g_signal_connect(app, "activate", G_CALLBACK(activate_cb), NULL);
    int s = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return s;
}
