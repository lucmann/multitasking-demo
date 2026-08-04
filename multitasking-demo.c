/* multitasking-demo.c
 * All drawing via glDrawArraysInstanced.
 * SVG icons → texture atlas → per-instance UV offset.
 */

#include <gtk/gtk.h>
#include <epoxy/gl.h>
#include <librsvg/rsvg.h>
#include <cairo.h>

typedef enum { ROW_HEADER, ROW_CARD, ROW_RADIO, ROW_SPIN } RowType;

typedef struct {
    float x, y, w, h, r, g, b;
    int   type, toggle;
    float tex_off_x, tex_off_y;  /* UV offset in atlas */
} Row;

#define MAX_ROWS 32
static Row rows[MAX_ROWS];
static int  num_rows;

#define INST_OUTER 0
#define INST_INNER 1

/* ---- Shader: card rects with optional texture ---- */
static const char *vs_card =
    "#version 330 core\n"
    "layout(location=0) in vec2  aPos;\n"
    "layout(location=1) in vec2  iOffset;\n"
    "layout(location=2) in vec2  iSize;\n"
    "layout(location=3) in vec3  iColor;\n"
    "layout(location=4) in float iType;\n"
    "layout(location=5) in vec2  iTexOff;\n"
    "uniform mat4 uProj;\n"
    "flat out vec3  vColor;\n"
    "flat out float vType;\n"
    "flat out vec2  vTexOff;\n"
    "out vec2 vUV;\n"
    "void main() {\n"
    "  gl_Position = uProj * vec4(aPos * iSize + iOffset, 0.0, 1.0);\n"
    "  vColor  = iColor;\n"
    "  vType   = iType;\n"
    "  vTexOff = iTexOff;\n"
    "  vUV     = aPos;\n"
    "}\n";

static const char *fs_card =
    "#version 330 core\n"
    "flat in vec3  vColor;\n"
    "flat in float vType;\n"
    "flat in vec2  vTexOff;\n"
    "in vec2 vUV;\n"
    "uniform sampler2D uTex;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "  vec4 texel = texture(uTex, vUV * 0.25 + vTexOff);\n"
    "  vec3 tint  = mix(vec3(0.18), vColor, 0.15);\n"
    "  vec3 col   = mix(tint, texel.rgb, texel.a);\n"
    "  FragColor = vec4(col, 1.0);\n"
    "}\n";

/* ---- Shader: switches ---- */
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
    "flat out vec2  vPos, vSize;\n"
    "void main() {\n"
    "  gl_Position = uProj * vec4(aPos * iSize + iOffset, 0.0, 1.0);\n"
    "  vColor = iColor; vToggle = iToggle; vPos = iOffset; vSize = iSize;\n"
    "}\n";

static const char *fs_switch =
    "#version 330 core\n"
    "flat in vec3  vColor;\n"
    "flat in float vToggle;\n"
    "flat in vec2  vPos, vSize;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "  float bx = step(2.0, gl_FragCoord.x-vPos.x)*step(gl_FragCoord.x-vPos.x, vSize.x-2.0);\n"
    "  float by = step(4.0, gl_FragCoord.y-vPos.y)*step(gl_FragCoord.y-vPos.y, vSize.y-4.0);\n"
    "  float kx = mix(vPos.x+6.0, vPos.x+vSize.x-18.0, vToggle);\n"
    "  float ky = vPos.y + vSize.y*0.5;\n"
    "  float d  = length(vec2(gl_FragCoord.x - kx, gl_FragCoord.y - ky));\n"
    "  vec3 col = mix(vec3(0.30), vColor, bx*by*vToggle);\n"
    "  col = mix(col, vec3(1.0), step(d, 9.0));\n"
    "  FragColor = vec4(col, 1.0);\n"
    "}\n";

/* ---- Shader: radio dots ---- */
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
    "flat out vec2  vC;\n"
    "flat out float vR;\n"
    "void main() {\n"
    "  gl_Position = uProj * vec4(aPos + iOffset, 0.0, 1.0);\n"
    "  vColor=iColor; vToggle=iToggle; vC=iOffset; vR=iSize.x*0.5;\n"
    "}\n";

static const char *fs_dot =
    "#version 330 core\n"
    "flat in vec3 vColor;\n"
    "flat in float vToggle;\n"
    "flat in vec2 vC;\n"
    "flat in float vR;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "  float d = length(gl_FragCoord.xy - vC);\n"
    "  float c = 1.0 - smoothstep(vR-1.0, vR+1.0, d);\n"
    "  float r = smoothstep(vR-3.0, vR-1.0, d)*(1.0-smoothstep(vR, vR+1.0, d));\n"
    "  vec3 bg = vec3(0.18);\n"
    "  vec3 on = vColor;\n"
    "  vec3 off = vec3(0.42);\n"
    "  vec3 fill = mix(off, on, vToggle);\n"
    "  vec3 col = mix(bg, fill, c);\n"
    "  col = mix(col, fill, r*0.5);\n"
    "  FragColor = vec4(col, 1.0);\n"
    "}\n";

static GLuint prog_card, prog_switch, prog_dot;
static GLuint atlas_tex;

/* VAOs for instanced draws */
static GLuint vao_card,   vbo_card_inst;  static int card_count;
static GLuint vao_switch, vbo_sw_inst;   static int sw_count;
static GLuint vao_dot,    vbo_dot_inst;  static int dot_count;

static GLuint compile(GLenum t, const char *s)
{
    GLuint sh = glCreateShader(t);
    glShaderSource(sh, 1, &s, NULL);
    glCompileShader(sh);
    return sh;
}

/* ---- SVG → texture atlas (4 icons side by side) ---- */
static GLuint build_atlas(const char *paths[4], int icon_w, int icon_h)
{
    int aw = icon_w * 4, ah = icon_h;
    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, aw, ah);
    cairo_t *cr = cairo_create(surf);

    for (int i = 0; i < 4; i++) {
        GError *err = NULL;
        RsvgHandle *h = rsvg_handle_new_from_file(paths[i], &err);
        if (h) {
            cairo_save(cr);
            cairo_translate(cr, i * icon_w, 0);
            RsvgRectangle vp = {0, 0, icon_w, icon_h};
            rsvg_handle_render_document(h, cr, &vp, &err);
            cairo_restore(cr);
            g_object_unref(h);
        }
    }
    cairo_destroy(cr);

    unsigned char *data = cairo_image_surface_get_data(surf);
    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, aw, ah, 0,
                 GL_BGRA, GL_UNSIGNED_BYTE, data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    cairo_surface_destroy(surf);
    return tex;
}

/* ---- Layout ---- */
static void add_header(float y, float r,float g,float b)
    { rows[num_rows++]=(Row){6,y,628,32,r,g,b,ROW_HEADER,0,0,0}; }
static void add_card(float y, float r,float g,float b, int on, int tex_idx)
{
    float ox = tex_idx * 0.25f;
    rows[num_rows++]=(Row){6,y,628,50,r,g,b,ROW_CARD,on,ox,0};
}
static void add_radio(float y, float r,float g,float b, int sel)
    { rows[num_rows++]=(Row){6,y,628,48,r,g,b,ROW_RADIO,sel,0,0}; }
static void add_spin(float y)
    { rows[num_rows++]=(Row){6,y,628,48,0.5,0.5,0.5,ROW_SPIN,0,0,0}; }

static void layout(void)
{
    num_rows=0; float y=4;
    add_header(y,.6,.6,.6); y+=36;
    add_card(y, .3,.7,.9,1,0); y+=52;
    add_card(y, .5,.5,.9,0,1); y+=52;
    y+=12; add_header(y,.6,.6,.6); y+=36;
    add_radio(y,.4,.7,.9,1); y+=50;
    add_radio(y,.4,.7,.9,0); y+=50;
    add_spin(y);              y+=50;
    y+=12; add_header(y,.6,.6,.6); y+=36;
    add_card(y, .9,.7,.3,1,2); y+=52;
    add_card(y, .6,.9,.4,0,3); y+=52;
    y+=12; add_header(y,.6,.6,.6); y+=36;
    add_radio(y,.4,.7,.9,1); y+=50;
    add_radio(y,.4,.7,.9,0);
}

/* ---- Upload GPU data ---- */
static void upload_gpu(void)
{
    float quad[] = { 0,0, 1,0, 0,1,  1,0, 1,1, 0,1 };
    float card_inst[MAX_ROWS*2*11];
    card_count = 0;
    float M = 19.0f;
    for (int i=0;i<num_rows;i++) {
        Row *r=&rows[i]; if(r->type!=ROW_CARD)continue;
        /* Outer */
        int j=card_count*11;
        card_inst[j+0]=r->x-M; card_inst[j+1]=r->y-M;
        card_inst[j+2]=r->w+2*M; card_inst[j+3]=r->h+2*M;
        card_inst[j+4]=0.09f;card_inst[j+5]=0.09f;card_inst[j+6]=0.09f;
        card_inst[j+7]=INST_OUTER;card_inst[j+8]=0;card_inst[j+9]=0;card_count++;
        /* Inner */
        j=card_count*11;
        card_inst[j+0]=r->x; card_inst[j+1]=r->y;
        card_inst[j+2]=r->w; card_inst[j+3]=r->h;
        card_inst[j+4]=r->r;card_inst[j+5]=r->g;card_inst[j+6]=r->b;
        card_inst[j+7]=INST_INNER;card_inst[j+8]=r->tex_off_x;card_inst[j+9]=r->tex_off_y;
        card_count++;
    }
    glGenVertexArrays(1,&vao_card);
    GLuint vq; glGenBuffers(1,&vq); glGenBuffers(1,&vbo_card_inst);
    glBindVertexArray(vao_card);
    glBindBuffer(GL_ARRAY_BUFFER,vq);
    glBufferData(GL_ARRAY_BUFFER,sizeof(quad),quad,GL_STATIC_DRAW);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,(void*)0);
    glEnableVertexAttribArray(0); glVertexAttribDivisor(0,0);
    glBindBuffer(GL_ARRAY_BUFFER,vbo_card_inst);
    glBufferData(GL_ARRAY_BUFFER,card_count*11*sizeof(float),card_inst,GL_STATIC_DRAW);
    glVertexAttribPointer(1,2,GL_FLOAT,GL_FALSE,11*sizeof(float),(void*)0);
    glVertexAttribPointer(2,2,GL_FLOAT,GL_FALSE,11*sizeof(float),(void*)(2*sizeof(float)));
    glVertexAttribPointer(3,3,GL_FLOAT,GL_FALSE,11*sizeof(float),(void*)(4*sizeof(float)));
    glVertexAttribPointer(4,1,GL_FLOAT,GL_FALSE,11*sizeof(float),(void*)(7*sizeof(float)));
    glVertexAttribPointer(5,2,GL_FLOAT,GL_FALSE,11*sizeof(float),(void*)(8*sizeof(float)));
    for(int a=1;a<=5;a++) { glEnableVertexAttribArray(a); glVertexAttribDivisor(a,1); }

    /* Switches */
    float sw_inst[MAX_ROWS*12]; sw_count=0;
    for(int i=0;i<num_rows;i++) {
        Row*r=&rows[i]; if(r->type!=ROW_CARD)continue;
        int j=sw_count*12;
        sw_inst[j+0]=r->r;sw_inst[j+1]=r->g;sw_inst[j+2]=r->b;
        sw_inst[j+3]=(float)r->toggle;
        sw_inst[j+4]=r->x+r->w-60; sw_inst[j+5]=r->y+(r->h-24)/2;
        sw_inst[j+6]=48;sw_inst[j+7]=24; sw_count++;
    }
    glGenVertexArrays(1,&vao_switch);
    GLuint vsq; glGenBuffers(1,&vsq); glGenBuffers(1,&vbo_sw_inst);
    glBindVertexArray(vao_switch);
    glBindBuffer(GL_ARRAY_BUFFER,vsq);
    glBufferData(GL_ARRAY_BUFFER,sizeof(quad),quad,GL_STATIC_DRAW);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,(void*)0);
    glEnableVertexAttribArray(0); glVertexAttribDivisor(0,0);
    glBindBuffer(GL_ARRAY_BUFFER,vbo_sw_inst);
    glBufferData(GL_ARRAY_BUFFER,sw_count*12*sizeof(float),sw_inst,GL_STATIC_DRAW);
    glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,12*sizeof(float),(void*)0);
    glVertexAttribPointer(2,1,GL_FLOAT,GL_FALSE,12*sizeof(float),(void*)(3*sizeof(float)));
    glVertexAttribPointer(3,2,GL_FLOAT,GL_FALSE,12*sizeof(float),(void*)(4*sizeof(float)));
    glVertexAttribPointer(4,2,GL_FLOAT,GL_FALSE,12*sizeof(float),(void*)(6*sizeof(float)));
    for(int a=1;a<=4;a++){glEnableVertexAttribArray(a);glVertexAttribDivisor(a,1);}

    /* Radio dots */
    float dq[] = { -1,-1, 1,-1, -1,1,  1,-1, 1,1, -1,1 };
    float dot_inst[MAX_ROWS*10]; dot_count=0;
    for(int i=0;i<num_rows;i++) {
        Row*r=&rows[i]; if(r->type!=ROW_RADIO)continue;
        int j=dot_count*10;
        dot_inst[j+0]=r->r;dot_inst[j+1]=r->g;dot_inst[j+2]=r->b;
        dot_inst[j+3]=(float)r->toggle;
        dot_inst[j+4]=r->x+18;dot_inst[j+5]=r->y+r->h/2;
        dot_inst[j+6]=20;dot_inst[j+7]=20; dot_count++;
    }
    glGenVertexArrays(1,&vao_dot);
    GLuint vdq; glGenBuffers(1,&vdq); glGenBuffers(1,&vbo_dot_inst);
    glBindVertexArray(vao_dot);
    glBindBuffer(GL_ARRAY_BUFFER,vdq);
    glBufferData(GL_ARRAY_BUFFER,sizeof(dq),dq,GL_STATIC_DRAW);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,(void*)0);
    glEnableVertexAttribArray(0); glVertexAttribDivisor(0,0);
    glBindBuffer(GL_ARRAY_BUFFER,vbo_dot_inst);
    glBufferData(GL_ARRAY_BUFFER,dot_count*10*sizeof(float),dot_inst,GL_STATIC_DRAW);
    glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,10*sizeof(float),(void*)0);
    glVertexAttribPointer(2,1,GL_FLOAT,GL_FALSE,10*sizeof(float),(void*)(3*sizeof(float)));
    glVertexAttribPointer(3,2,GL_FLOAT,GL_FALSE,10*sizeof(float),(void*)(4*sizeof(float)));
    glVertexAttribPointer(4,2,GL_FLOAT,GL_FALSE,10*sizeof(float),(void*)(6*sizeof(float)));
    for(int a=1;a<=4;a++){glEnableVertexAttribArray(a);glVertexAttribDivisor(a,1);}
}

/* ---- GL callbacks ---- */
static void realize_cb(GtkGLArea *a, gpointer d)
{
    (void)d; gtk_gl_area_make_current(a);
    GLuint link(GLuint*p,const char*v,const char*f){
        *p=glCreateProgram();
        GLuint vs=compile(GL_VERTEX_SHADER,v),fs=compile(GL_FRAGMENT_SHADER,f);
        glAttachShader(*p,vs);glAttachShader(*p,fs);glLinkProgram(*p);
        glDeleteShader(vs);glDeleteShader(fs);return*p;
    };
    link(&prog_card,vs_card,fs_card);
    link(&prog_switch,vs_switch,fs_switch);
    link(&prog_dot,vs_dot,fs_dot);

    const char *svgs[4]={
        "assets/hot-corner.svg",
        "assets/active-screen-edges.svg",
        "assets/workspaces-primary-display.svg",
        "assets/workspaces-span-displays.svg",
    };
    atlas_tex = build_atlas(svgs, 48, 48);
}

static gboolean render_cb(GtkGLArea *area, GdkGLContext *ctx, gpointer d)
{
    (void)ctx;(void)d;
    if(num_rows==0){layout();upload_gpu();}

    int w=gtk_widget_get_allocated_width(GTK_WIDGET(area));
    int h=gtk_widget_get_allocated_height(GTK_WIDGET(area));
    if(w<10)w=640;if(h<10)h=700;

    glViewport(0,0,w,h);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glClearColor(0.12,0.12,0.12,1);
    glClear(GL_COLOR_BUFFER_BIT);

    float p[16]={0};
    p[0]=2.f/w;p[5]=-2.f/h;p[10]=-1;p[12]=-1;p[13]=1;p[15]=1;

    /* 1. Cards with SVG texture atlas */
    glUseProgram(prog_card);
    glUniformMatrix4fv(glGetUniformLocation(prog_card,"uProj"),1,GL_FALSE,p);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, atlas_tex);
    glUniform1i(glGetUniformLocation(prog_card,"uTex"),0);
    glBindVertexArray(vao_card);
    glDrawArraysInstanced(GL_TRIANGLES,0,6,card_count);

    /* 2. Switches */
    glUseProgram(prog_switch);
    glUniformMatrix4fv(glGetUniformLocation(prog_switch,"uProj"),1,GL_FALSE,p);
    glBindVertexArray(vao_switch);
    glDrawArraysInstanced(GL_TRIANGLES,0,6,sw_count);

    /* 3. Radio dots */
    glUseProgram(prog_dot);
    glUniformMatrix4fv(glGetUniformLocation(prog_dot,"uProj"),1,GL_FALSE,p);
    glBindVertexArray(vao_dot);
    glDrawArraysInstanced(GL_TRIANGLES,0,6,dot_count);

    return TRUE;
}

/* ---- Activate ---- */
static void activate_cb(GtkApplication *app, gpointer d)
{
    (void)d;
    GtkWidget *win=gtk_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(win),"Multitasking");
    gtk_window_set_default_size(GTK_WINDOW(win),640,700);
    GtkWidget *box=gtk_box_new(GTK_ORIENTATION_VERTICAL,0);
    gtk_window_set_child(GTK_WINDOW(win),box);
    GtkWidget *hdr=gtk_label_new("  Multitasking");
    gtk_widget_set_margin_top(hdr,8);gtk_widget_set_margin_bottom(hdr,8);
    gtk_box_append(GTK_BOX(box),hdr);
    GtkWidget *gl=gtk_gl_area_new();
    gtk_widget_set_vexpand(gl,TRUE);gtk_widget_set_hexpand(gl,TRUE);
    g_signal_connect(gl,"realize",G_CALLBACK(realize_cb),NULL);
    g_signal_connect(gl,"render",G_CALLBACK(render_cb),NULL);
    gtk_gl_area_set_auto_render(GTK_GL_AREA(gl),FALSE);
    gtk_box_append(GTK_BOX(box),gl);
    gtk_window_present(GTK_WINDOW(win));
    gtk_gl_area_queue_render(GTK_GL_AREA(gl));
}

int main(int argc,char*argv[])
{
    gtk_init();
    GtkApplication *app=gtk_application_new("com.example.multitasking",G_APPLICATION_FLAGS_NONE);
    g_signal_connect(app,"activate",G_CALLBACK(activate_cb),NULL);
    int s=g_application_run(G_APPLICATION(app),argc,argv);
    g_object_unref(app);
    return s;
}
