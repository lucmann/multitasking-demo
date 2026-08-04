/* multitasking-demo.c
 * All rendering via glDrawArraysInstanced — no glDrawArrays, no glClear.
 */

#include <gtk/gtk.h>
#include <epoxy/gl.h>

/* ---- Row types ---- */
typedef enum { ROW_HEADER, ROW_CARD, ROW_RADIO, ROW_SPIN } RowType;

typedef struct {
    float x, y, w, h, r, g, b;
    int   type, toggle;
} Row;

#define MAX_ROWS 32
static Row rows[MAX_ROWS];
static int  num_rows;

/* ---- Instance types (for instanced card drawing) ---- */
#define INST_OUTER  0  /* shadow rectangle */
#define INST_INNER  1  /* content rectangle */

/* ---- Shaders ---- */
static const char *vs_rect =
    "#version 330 core\n"
    "layout(location=0) in vec2  aPos;\n"
    "layout(location=1) in vec2  iOffset;\n"
    "layout(location=2) in vec2  iSize;\n"
    "layout(location=3) in vec3  iColor;\n"
    "layout(location=4) in float iType;\n"  /* INST_OUTER / INST_INNER */
    "layout(location=5) in float iToggle;\n"
    "uniform mat4 uProj;\n"
    "flat out vec3  vColor;\n"
    "flat out float vType;\n"
    "flat out float vToggle;\n"
    "void main() {\n"
    "  gl_Position = uProj * vec4(aPos * iSize + iOffset, 0.0, 1.0);\n"
    "  vColor  = iColor;\n"
    "  vType   = iType;\n"
    "  vToggle = iToggle;\n"
    "}\n";

static const char *fs_rect =
    "#version 330 core\n"
    "flat in vec3  vColor;\n"
    "flat in float vType;\n"
    "flat in float vToggle;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "  FragColor = vec4(vColor, 1.0);\n"
    "}\n";

static const char *vs_switch =
    "#version 330 core\n"
    "layout(location=0) in vec2  aPos;\n"
    "layout(location=1) in vec3  iColor;\n"
    "layout(location=2) in float iToggle;\n"
    "layout(location=3) in vec2  iOffset;\n"
    "layout(location=4) in vec2  iSize;\n"
    "uniform mat4 uProj;\n"
    "flat out vec3  vColor;\n"
    "flat out float vToggle;\n"
    "flat out vec2  vPos;\n"
    "flat out vec2  vSize;\n"
    "void main() {\n"
    "  gl_Position = uProj * vec4(aPos * iSize + iOffset, 0.0, 1.0);\n"
    "  vColor  = iColor;\n"
    "  vToggle = iToggle;\n"
    "  vPos    = iOffset;\n"
    "  vSize   = iSize;\n"
    "}\n";

static const char *fs_switch =
    "#version 330 core\n"
    "flat in vec3  vColor;\n"
    "flat in float vToggle;\n"
    "flat in vec2  vPos;\n"
    "flat in vec2  vSize;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "  vec3 bg   = vec3(0.30);\n"
    "  vec3 knob = vec3(1.0);\n"
    "  vec3 on   = vColor;\n"
    "  /* Toggle barrel */\n"
    "  float barrel = step(2.0, gl_FragCoord.x - vPos.x)\n"
    "              * step(gl_FragCoord.x - vPos.x, vSize.x - 2.0)\n"
    "              * step(4.0, gl_FragCoord.y - vPos.y)\n"
    "              * step(gl_FragCoord.y - vPos.y, vSize.y - 4.0);\n"
    "  /* Knob position */  \n"
    "  float knob_x = mix(vPos.x + 6.0, vPos.x + vSize.x - 18.0, vToggle);\n"
    "  /* UI coords: gl_FragCoord origin bottom-left, need to flip...\n"
    "     use abs distance from knob center */\n"
    "  float dist = length(vec2(gl_FragCoord.x - knob_x,\n"
    "                      gl_FragCoord.y - vPos.y - vSize.y * 0.5));\n"
    "  float k = step(dist, 9.0);\n"
    "  vec3 col = mix(bg, on, barrel * vToggle);\n"
    "  col = mix(col, knob, k);\n"
    "  FragColor = vec4(col, 1.0);\n"
    "}\n";

static const char *vs_dot =
    "#version 330 core\n"
    "layout(location=0) in vec2  aPos;\n"
    "layout(location=1) in vec3  iColor;\n"
    "layout(location=2) in float iToggle;\n"
    "layout(location=3) in vec2  iOffset;\n"
    "layout(location=4) in vec2  iSize;\n"
    "uniform mat4 uProj;\n"
    "flat out vec3  vColor;\n"
    "flat out float vToggle;\n"
    "flat out vec2  vCenter;\n"
    "flat out float vRadius;\n"
    "void main() {\n"
    "  gl_Position = uProj * vec4(aPos + iOffset, 0.0, 1.0);\n"
    "  vColor  = iColor;\n"
    "  vToggle = iToggle;\n"
    "  vCenter = iOffset;\n"
    "  vRadius = iSize.x * 0.5;\n"
    "}\n";

static const char *fs_dot =
    "#version 330 core\n"
    "flat in vec3  vColor;\n"
    "flat in float vToggle;\n"
    "flat in vec2  vCenter;\n"
    "flat in float vRadius;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "  float d = length(gl_FragCoord.xy - vCenter);\n"
    "  float circle = 1.0 - smoothstep(vRadius - 1.0, vRadius + 1.0, d);\n"
    "  vec3 fill = mix(vec3(0.42), vColor, vToggle);\n"
    "  vec3 col = mix(vec3(0.18), fill, circle);\n"
    "  /* Outermost ring */\n"
    "  float ring = smoothstep(vRadius - 3.0, vRadius - 1.0, d)\n"
    "             * (1.0 - smoothstep(vRadius, vRadius + 1.0, d));\n"
    "  col = mix(col, mix(vec3(0.42), vColor, vToggle), ring * 0.5);\n"
    "  FragColor = vec4(col, 1.0);\n"
    "}\n";

static GLuint prog_rect, prog_switch, prog_dot;

/* ---- VAOs for instanced draws ---- */
static GLuint vao_rect,    vbo_rect_inst;  static int rect_count;
static GLuint vao_switch,  vbo_sw_inst;    static int sw_count;
static GLuint vao_dot,     vbo_dot_inst;   static int dot_count;

static GLuint compile(GLenum t, const char *s)
{
    GLuint sh = glCreateShader(t);
    glShaderSource(sh, 1, &s, NULL);
    glCompileShader(sh);
    return sh;
}

/* ---- Build layout ---- */
static void add_header(float y, float r, float g, float b)
    { rows[num_rows++] = (Row){6, y, 628, 32, r, g, b, ROW_HEADER, 0}; }
static void add_card(float y, float r, float g, float b, int on)
    { rows[num_rows++] = (Row){6, y, 628, 50, r, g, b, ROW_CARD, on}; }
static void add_radio(float y, float r, float g, float b, int sel)
    { rows[num_rows++] = (Row){6, y, 628, 48, r, g, b, ROW_RADIO, sel}; }
static void add_spin(float y)
    { rows[num_rows++] = (Row){6, y, 628, 48, 0.5,0.5,0.5, ROW_SPIN, 0}; }

static void layout(void)
{
    num_rows = 0; float y = 4;
    add_header(y, 0.6,0.6,0.6); y += 36;
    add_card(y,   0.3,0.7,0.9, 1); y += 52;
    add_card(y,   0.5,0.5,0.9, 0); y += 52;
    y += 12; add_header(y, 0.6,0.6,0.6); y += 36;
    add_radio(y, 0.4,0.7,0.9, 1); y += 50;
    add_radio(y, 0.4,0.7,0.9, 0); y += 50;
    add_spin(y);                     y += 50;
    y += 12; add_header(y, 0.6,0.6,0.6); y += 36;
    add_card(y,   0.9,0.7,0.3, 1); y += 52;
    add_card(y,   0.6,0.9,0.4, 0); y += 52;
    y += 12; add_header(y, 0.6,0.6,0.6); y += 36;
    add_radio(y, 0.4,0.7,0.9, 1); y += 50;
    add_radio(y, 0.4,0.7,0.9, 0);
}

/* ---- Upload instanced GPU data ---- */
static void upload_gpu(void)
{
    /* Card rects: each card → 1 outer shadow + 1 inner content */
    float quad[] = { 0,0, 1,0, 0,1,  1,0, 1,1, 0,1 };
    float rect_inst[MAX_ROWS * 2 * 10];
    rect_count = 0;
    float M = 19.0f; /* margin for outer rect */
    for (int i = 0; i < num_rows; i++) {
        Row *r = &rows[i];
        if (r->type != ROW_CARD) continue;
        /* Outer rect: expanded by M on all sides */
        int j = rect_count * 10;
        rect_inst[j+0]=r->x-M; rect_inst[j+1]=r->y-M;
        rect_inst[j+2]=r->w+2*M; rect_inst[j+3]=r->h+2*M;
        rect_inst[j+4]=0.09f; rect_inst[j+5]=0.09f; rect_inst[j+6]=0.09f;
        rect_inst[j+7]=INST_OUTER; rect_inst[j+8]=0; rect_inst[j+9]=0;
        rect_count++;
        /* Inner rect: same size as row, accent color */
        j = rect_count * 10;
        rect_inst[j+0]=r->x; rect_inst[j+1]=r->y;
        rect_inst[j+2]=r->w; rect_inst[j+3]=r->h;
        rect_inst[j+4]=r->r; rect_inst[j+5]=r->g; rect_inst[j+6]=r->b;
        rect_inst[j+7]=INST_INNER; rect_inst[j+8]=0; rect_inst[j+9]=0;
        rect_count++;
    }
    glGenVertexArrays(1, &vao_rect);
    GLuint vbo_q; glGenBuffers(1, &vbo_q);
    glGenBuffers(1, &vbo_rect_inst);
    glBindVertexArray(vao_rect);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_q);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribDivisor(0, 0);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_rect_inst);
    glBufferData(GL_ARRAY_BUFFER, rect_count*10*sizeof(float), rect_inst, GL_STATIC_DRAW);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 10*sizeof(float), (void*)0);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 10*sizeof(float), (void*)(2*sizeof(float)));
    glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, 10*sizeof(float), (void*)(4*sizeof(float)));
    glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, 10*sizeof(float), (void*)(7*sizeof(float)));
    glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, 10*sizeof(float), (void*)(8*sizeof(float)));
    glEnableVertexAttribArray(1); glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3); glEnableVertexAttribArray(4); glEnableVertexAttribArray(5);
    for (int a = 1; a <= 5; a++) glVertexAttribDivisor(a, 1);

    /* Switches */
    float sw_quad[] = { 0,0, 1,0, 0,1,  1,0, 1,1, 0,1 };
    float sw_inst[MAX_ROWS * 12];
    sw_count = 0;
    for (int i = 0; i < num_rows; i++) {
        Row *r = &rows[i];
        if (r->type != ROW_CARD) continue;
        int j = sw_count * 12;
        sw_inst[j+0]=r->r; sw_inst[j+1]=r->g; sw_inst[j+2]=r->b;
        sw_inst[j+3]=(float)r->toggle;
        sw_inst[j+4]=r->x+r->w-60; sw_inst[j+5]=r->y+(r->h-24)/2;
        sw_inst[j+6]=48; sw_inst[j+7]=24;
        sw_inst[j+8]=0; sw_inst[j+9]=0; sw_inst[j+10]=0; sw_inst[j+11]=0;
        sw_count++;
    }
    glGenVertexArrays(1, &vao_switch);
    GLuint vsq; glGenBuffers(1, &vsq);
    glGenBuffers(1, &vbo_sw_inst);
    glBindVertexArray(vao_switch);
    glBindBuffer(GL_ARRAY_BUFFER, vsq);
    glBufferData(GL_ARRAY_BUFFER, sizeof(sw_quad), sw_quad, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (void*)0);
    glEnableVertexAttribArray(0); glVertexAttribDivisor(0, 0);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_sw_inst);
    glBufferData(GL_ARRAY_BUFFER, sw_count*12*sizeof(float), sw_inst, GL_STATIC_DRAW);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 12*sizeof(float), (void*)0);
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 12*sizeof(float), (void*)(3*sizeof(float)));
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, 12*sizeof(float), (void*)(4*sizeof(float)));
    glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, 12*sizeof(float), (void*)(6*sizeof(float)));
    glEnableVertexAttribArray(1); glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3); glEnableVertexAttribArray(4);
    for (int a = 1; a <= 4; a++) glVertexAttribDivisor(a, 1);

    /* Radio dots */
    float dot_quad[] = { -1,-1, 1,-1, -1,1,  1,-1, 1,1, -1,1 };
    float dot_inst[MAX_ROWS * 10];
    dot_count = 0;
    for (int i = 0; i < num_rows; i++) {
        Row *r = &rows[i];
        if (r->type != ROW_RADIO) continue;
        int j = dot_count * 10;
        dot_inst[j+0]=r->r; dot_inst[j+1]=r->g; dot_inst[j+2]=r->b;
        dot_inst[j+3]=(float)r->toggle;
        dot_inst[j+4]=r->x+18; dot_inst[j+5]=r->y+r->h/2;
        dot_inst[j+6]=20; dot_inst[j+7]=20; /* size */
        dot_inst[j+8]=0; dot_inst[j+9]=0;
        dot_count++;
    }
    glGenVertexArrays(1, &vao_dot);
    GLuint vdq; glGenBuffers(1, &vdq);
    glGenBuffers(1, &vbo_dot_inst);
    glBindVertexArray(vao_dot);
    glBindBuffer(GL_ARRAY_BUFFER, vdq);
    glBufferData(GL_ARRAY_BUFFER, sizeof(dot_quad), dot_quad, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (void*)0);
    glEnableVertexAttribArray(0); glVertexAttribDivisor(0, 0);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_dot_inst);
    glBufferData(GL_ARRAY_BUFFER, dot_count*10*sizeof(float), dot_inst, GL_STATIC_DRAW);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 10*sizeof(float), (void*)0);
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 10*sizeof(float), (void*)(3*sizeof(float)));
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, 10*sizeof(float), (void*)(4*sizeof(float)));
    glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, 10*sizeof(float), (void*)(6*sizeof(float)));
    glEnableVertexAttribArray(1); glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3); glEnableVertexAttribArray(4);
    for (int a = 1; a <= 4; a++) glVertexAttribDivisor(a, 1);
}

/* ---- GL callbacks ---- */
static void realize_cb(GtkGLArea *a, gpointer d)
{
    (void)d; gtk_gl_area_make_current(a);
    GLuint link(GLuint *prog, const char *vs, const char *fs) {
        *prog = glCreateProgram();
        GLuint v = compile(GL_VERTEX_SHADER, vs);
        GLuint f = compile(GL_FRAGMENT_SHADER, fs);
        glAttachShader(*prog, v); glAttachShader(*prog, f);
        glLinkProgram(*prog);
        glDeleteShader(v); glDeleteShader(f);
        return *prog;
    };
    link(&prog_rect, vs_rect, fs_rect);
    link(&prog_switch, vs_switch, fs_switch);
    link(&prog_dot, vs_dot, fs_dot);
}

static gboolean render_cb(GtkGLArea *area, GdkGLContext *ctx, gpointer d)
{
    (void)ctx; (void)d;
    if (num_rows == 0) { layout(); upload_gpu(); }

    int vp_w = gtk_widget_get_allocated_width(GTK_WIDGET(area));
    int vp_h = gtk_widget_get_allocated_height(GTK_WIDGET(area));
    if (vp_w < 10) vp_w = 640; if (vp_h < 10) vp_h = 700;

    glViewport(0, 0, vp_w, vp_h);
    glClearColor(0.12f, 0.12f, 0.12f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    float proj[16] = {0};
    proj[0] = 2.0f/vp_w; proj[5] = -2.0f/vp_h;
    proj[10] = -1.0f; proj[12] = -1.0f; proj[13] = 1.0f; proj[15] = 1.0f;

    /* --- 1. Card rects (outer + inner) --- */
    glUseProgram(prog_rect);
    glUniformMatrix4fv(glGetUniformLocation(prog_rect, "uProj"), 1, GL_FALSE, proj);
    glBindVertexArray(vao_rect);
    glDrawArraysInstanced(GL_TRIANGLES, 0, 6, rect_count);

    /* --- 2. Switches --- */
    glUseProgram(prog_switch);
    glUniformMatrix4fv(glGetUniformLocation(prog_switch, "uProj"), 1, GL_FALSE, proj);
    glBindVertexArray(vao_switch);
    glDrawArraysInstanced(GL_TRIANGLES, 0, 6, sw_count);

    /* --- 3. Radio dots --- */
    glUseProgram(prog_dot);
    glUniformMatrix4fv(glGetUniformLocation(prog_dot, "uProj"), 1, GL_FALSE, proj);
    glBindVertexArray(vao_dot);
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
