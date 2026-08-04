/* multitasking-demo.c
 * All drawing via glDrawArraysInstanced.
 * Each card = 1 instance. Fragment shader composites shadow + texture.
 */

#include <gtk/gtk.h>
#include <epoxy/gl.h>
#include <librsvg/rsvg.h>
#include <cairo.h>

typedef enum { ROW_HEADER, ROW_CARD, ROW_RADIO, ROW_SPIN } RowType;

typedef struct {
    float x, y, w, h, r, g, b;
    int   type, toggle;
    int   tex_idx;
} Row;

#define MAX_ROWS 64
static Row rows[MAX_ROWS];
static int  num_rows;

/* ---- Shader: card with embedded shadow & texture ---- */
static const char *vs_card =
    "#version 330 core\n"
    "layout(location=0) in vec2  aPos;\n"
    "layout(location=1) in vec2  iOffset;\n"
    "layout(location=2) in vec2  iSize;\n"
    "layout(location=3) in vec3  iColor;\n"
    "layout(location=4) in float iTexIdx;\n"
    "layout(location=5) in float iMargin;\n"
    "uniform mat4 uProj;\n"
    "flat out vec3  vColor;\n"
    "flat out float vTexIdx;\n"
    "flat out float vMargin;\n"
    "out vec2 vPos;\n"
    "void main() {\n"
    "  gl_Position = uProj * vec4(aPos * iSize + iOffset, 0.0, 1.0);\n"
    "  vColor  = iColor;\n"
    "  vTexIdx = iTexIdx;\n"
    "  vMargin = iMargin;\n"
    "  vPos    = aPos * iSize;\n"
    "}\n";

static const char *fs_card =
    "#version 330 core\n"
    "flat in vec3  vColor;\n"
    "flat in float vTexIdx;\n"
    "flat in float vMargin;\n"
    "in vec2 vPos;\n"
    "uniform sampler2D uTex;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "  /* Shadow region: outer M pixels */\n"
    "  float M = vMargin;\n"
    "  float in_outer = step(M, vPos.x) * step(M, vPos.y)\n"
    "                 * step(vPos.x, vPos.x + 1.0) * step(vPos.y, vPos.y + 1.0);"
    "  /* Inner content rect */\n"
    "  vec2 inner = vPos - vec2(M);\n"
    "  vec4 texel = texture(uTex, vec2(vTexIdx * 0.25 + inner.x / (vPos.x * 0.0 + 48.0), inner.y / 48.0));\n"
    "  vec3 tint  = mix(vec3(0.18), vColor, 0.15);\n"
    "  vec3 col   = mix(tint, texel.rgb, texel.a);\n"
    "  /* Shadow outside inner */\n"
    "  float is_inner = step(M, vPos.x) * step(vPos.x, vPos.x - M + 628.0)\n"
    "                 * step(M, vPos.y) * step(vPos.y, vPos.y - M + 50.0);\n"
    "  col = mix(vec3(0.09), col, is_inner);\n"
    "  FragColor = vec4(col, 1.0);\n"
    "}\n";

/* Need a simpler fragment shader that works with screen-space coords */
static const char *fs_card2 =
    "#version 330 core\n"
    "flat in vec3  vColor;\n"
    "flat in float vTexIdx;\n"
    "flat in float vMargin;\n"
    "in vec2 vPos;\n"
    "uniform sampler2D uTex;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "  float M = vMargin;\n"
    "  vec2 p = vPos;\n"
    "  vec2 inner_sz = vec2(628.0, 50.0);\n"
    "  float in_inner = step(M, p.x) * step(M, p.y)\n"
    "                * step(p.x, M + inner_sz.x)\n"
    "                * step(p.y, M + inner_sz.y);\n"
    "  /* Sample texture atlas in inner region */\n"
    "  vec2 uv = (p - vec2(M)) / 48.0;\n"
    "  uv.x += vTexIdx * 0.25;\n"
    "  vec4 texel = texture(uTex, uv);\n"
    "  vec3 inner_col = mix(vec3(0.18), texel.rgb, texel.a);\n"
    "  vec3 shadow = vec3(0.09);\n"
    "  vec3 col = mix(shadow, inner_col, in_inner);\n"
    "  FragColor = vec4(col, 1.0);\n"
    "}\n";

/* ---- Shader: switches ---- */
static const char *vs_sw =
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
    "  vColor=iColor; vToggle=iToggle; vPos=iOffset; vSize=iSize;\n"
    "}\n";

static const char *fs_sw =
    "#version 330 core\n"
    "flat in vec3 vColor; flat in float vToggle; flat in vec2 vPos, vSize;\n"
    "out vec4 FragColor;\n"
    "void main() {\n"
    "  float bx=step(2.0,gl_FragCoord.x-vPos.x)*step(gl_FragCoord.x-vPos.x,vSize.x-2.0);\n"
    "  float by=step(4.0,gl_FragCoord.y-vPos.y)*step(gl_FragCoord.y-vPos.y,vSize.y-4.0);\n"
    "  float kx=mix(vPos.x+6.0,vPos.x+vSize.x-18.0,vToggle);\n"
    "  float ky=vPos.y+vSize.y*0.5;\n"
    "  float d=length(vec2(gl_FragCoord.x-kx,gl_FragCoord.y-ky));\n"
    "  vec3 col=mix(vec3(0.30),vColor,bx*by*vToggle);\n"
    "  col=mix(col,vec3(1.0),step(d,9.0));\n"
    "  FragColor=vec4(col,1.0);\n"
    "}\n";

/* ---- Shader: radio dots ---- */
static const char *vs_dot =
    "#version 330 core\n"
    "layout(location=0) in vec2 aPos;\n"
    "layout(location=1) in vec3 iColor;\n"
    "layout(location=2) in float iToggle;\n"
    "layout(location=3) in vec2 iOffset;\n"
    "layout(location=4) in vec2 iSize;\n"
    "uniform mat4 uProj;\n"
    "flat out vec3 vColor; flat out float vToggle; flat out vec2 vC; flat out float vR;\n"
    "void main(){gl_Position=uProj*vec4(aPos+iOffset,0,1);vColor=iColor;vToggle=iToggle;vC=iOffset;vR=iSize.x*0.5;}\n";

static const char *fs_dot =
    "#version 330 core\n"
    "flat in vec3 vColor; flat in float vToggle; flat in vec2 vC; flat in float vR;\n"
    "out vec4 FragColor;\n"
    "void main(){\n"
    "  float d=length(gl_FragCoord.xy-vC);\n"
    "  float c=1.0-smoothstep(vR-1.0,vR+1.0,d);\n"
    "  float r=smoothstep(vR-3.0,vR-1.0,d)*(1.0-smoothstep(vR,vR+1.0,d));\n"
    "  vec3 bg=vec3(0.18),fill=mix(vec3(0.42),vColor,vToggle);\n"
    "  vec3 col=mix(bg,fill,c);col=mix(col,fill,r*0.5);\n"
    "  FragColor=vec4(col,1.0);\n"
    "}\n";

static GLuint prog_card, prog_sw, prog_dot;
static GLuint atlas_tex;

/* VAOs */
static GLuint vao_card, vbo_card_inst;  static int card_count;
static GLuint vao_sw,   vbo_sw_inst;   static int sw_count;
static GLuint vao_dot,  vbo_dot_inst;  static int dot_count;

static GLuint compile(GLenum t, const char *s)
    { GLuint sh=glCreateShader(t); glShaderSource(sh,1,&s,NULL); glCompileShader(sh); return sh; }

static GLuint build_atlas(const char *paths[4], int iw, int ih)
{
    int aw=iw*4;
    cairo_surface_t *s=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,aw,ih);
    cairo_t *cr=cairo_create(s);
    for(int i=0;i<4;i++){
        GError *e=NULL;
        RsvgHandle *h=rsvg_handle_new_from_file(paths[i],&e);
        if(h){cairo_save(cr);cairo_translate(cr,i*iw,0);RsvgRectangle vp={0,0,iw,ih};rsvg_handle_render_document(h,cr,&vp,&e);cairo_restore(cr);g_object_unref(h);}
    }
    cairo_destroy(cr);
    unsigned char *d=cairo_image_surface_get_data(s);
    GLuint t;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,aw,ih,0,GL_BGRA,GL_UNSIGNED_BYTE,d);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    cairo_surface_destroy(s);
    return t;
}

/* ---- Layout ---- */
static void hdr(float y,float r,float g,float b)
    {rows[num_rows++]=(Row){6,y,628,32,r,g,b,ROW_HEADER,0,0};}
static void card(float y,float r,float g,float b,int on,int ti)
    {rows[num_rows++]=(Row){6,y,628,50,r,g,b,ROW_CARD,on,ti};}
static void rad(float y,float r,float g,float b,int sel)
    {rows[num_rows++]=(Row){6,y,628,48,r,g,b,ROW_RADIO,sel,0};}
static void spn(float y)
    {rows[num_rows++]=(Row){6,y,628,48,.5,.5,.5,ROW_SPIN,0,0};}

static void layout(void)
{
    num_rows=0;float y=4;
    hdr(y,.6,.6,.6);y+=36;
    card(y,.3,.7,.9,1,0);y+=52;
    card(y,.5,.5,.9,0,1);y+=52;
    y+=12;hdr(y,.6,.6,.6);y+=36;
    rad(y,.4,.7,.9,1);y+=50;rad(y,.4,.7,.9,0);y+=50;spn(y);y+=50;
    y+=12;hdr(y,.6,.6,.6);y+=36;
    card(y,.9,.7,.3,1,2);y+=52;
    card(y,.6,.9,.4,0,3);y+=52;
    y+=12;hdr(y,.6,.6,.6);y+=36;
    rad(y,.4,.7,.9,1);y+=50;rad(y,.4,.7,.9,0);
}

/* ---- Upload ---- */
static void upload_gpu(void)
{
    float quad[]={0,0,1,0,0,1,1,0,1,1,0,1};
    float M=19.0f;

    /* Cards: 1 instance each, quad covers [x-M, y-M, w+2M, h+2M] */
    float ci[MAX_ROWS*12]; card_count=0;
    for(int i=0;i<num_rows;i++){
        Row*r=&rows[i];if(r->type!=ROW_CARD)continue;
        int j=card_count*12;
        ci[j+0]=r->x-M;ci[j+1]=r->y-M;
        ci[j+2]=r->w+2*M;ci[j+3]=r->h+2*M;
        ci[j+4]=r->r;ci[j+5]=r->g;ci[j+6]=r->b;
        ci[j+7]=(float)r->tex_idx;
        ci[j+8]=M;
        ci[j+9]=0;ci[j+10]=0;ci[j+11]=0;
        card_count++;
    }
    glGenVertexArrays(1,&vao_card);
    GLuint vq;glGenBuffers(1,&vq);glGenBuffers(1,&vbo_card_inst);
    glBindVertexArray(vao_card);
    glBindBuffer(GL_ARRAY_BUFFER,vq);
    glBufferData(GL_ARRAY_BUFFER,sizeof(quad),quad,GL_STATIC_DRAW);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,(void*)0);
    glEnableVertexAttribArray(0);glVertexAttribDivisor(0,0);
    glBindBuffer(GL_ARRAY_BUFFER,vbo_card_inst);
    glBufferData(GL_ARRAY_BUFFER,card_count*12*sizeof(float),ci,GL_STATIC_DRAW);
    glVertexAttribPointer(1,2,GL_FLOAT,GL_FALSE,12*sizeof(float),(void*)0);
    glVertexAttribPointer(2,2,GL_FLOAT,GL_FALSE,12*sizeof(float),(void*)(2*sizeof(float)));
    glVertexAttribPointer(3,3,GL_FLOAT,GL_FALSE,12*sizeof(float),(void*)(4*sizeof(float)));
    glVertexAttribPointer(4,1,GL_FLOAT,GL_FALSE,12*sizeof(float),(void*)(7*sizeof(float)));
    glVertexAttribPointer(5,1,GL_FLOAT,GL_FALSE,12*sizeof(float),(void*)(8*sizeof(float)));
    for(int a=1;a<=5;a++){glEnableVertexAttribArray(a);glVertexAttribDivisor(a,1);}

    /* Switches */
    float si[MAX_ROWS*12];sw_count=0;
    for(int i=0;i<num_rows;i++){
        Row*r=&rows[i];if(r->type!=ROW_CARD)continue;
        int j=sw_count*12;
        si[j+0]=r->r;si[j+1]=r->g;si[j+2]=r->b;
        si[j+3]=(float)r->toggle;
        si[j+4]=r->x+r->w-60;si[j+5]=r->y+(r->h-24)/2;
        si[j+6]=48;si[j+7]=24;sw_count++;
    }
    glGenVertexArrays(1,&vao_sw);
    GLuint vsq;glGenBuffers(1,&vsq);glGenBuffers(1,&vbo_sw_inst);
    glBindVertexArray(vao_sw);
    glBindBuffer(GL_ARRAY_BUFFER,vsq);
    glBufferData(GL_ARRAY_BUFFER,sizeof(quad),quad,GL_STATIC_DRAW);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,(void*)0);
    glEnableVertexAttribArray(0);glVertexAttribDivisor(0,0);
    glBindBuffer(GL_ARRAY_BUFFER,vbo_sw_inst);
    glBufferData(GL_ARRAY_BUFFER,sw_count*12*sizeof(float),si,GL_STATIC_DRAW);
    glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,12*sizeof(float),(void*)0);
    glVertexAttribPointer(2,1,GL_FLOAT,GL_FALSE,12*sizeof(float),(void*)(3*sizeof(float)));
    glVertexAttribPointer(3,2,GL_FLOAT,GL_FALSE,12*sizeof(float),(void*)(4*sizeof(float)));
    glVertexAttribPointer(4,2,GL_FLOAT,GL_FALSE,12*sizeof(float),(void*)(6*sizeof(float)));
    for(int a=1;a<=4;a++){glEnableVertexAttribArray(a);glVertexAttribDivisor(a,1);}

    /* Dots */
    float dq[]={-1,-1,1,-1,-1,1,1,-1,1,1,-1,1};
    float di[MAX_ROWS*10];dot_count=0;
    for(int i=0;i<num_rows;i++){
        Row*r=&rows[i];if(r->type!=ROW_RADIO)continue;
        int j=dot_count*10;
        di[j+0]=r->r;di[j+1]=r->g;di[j+2]=r->b;
        di[j+3]=(float)r->toggle;
        di[j+4]=r->x+18;di[j+5]=r->y+r->h/2;
        di[j+6]=20;di[j+7]=20;dot_count++;
    }
    glGenVertexArrays(1,&vao_dot);
    GLuint vdq;glGenBuffers(1,&vdq);glGenBuffers(1,&vbo_dot_inst);
    glBindVertexArray(vao_dot);
    glBindBuffer(GL_ARRAY_BUFFER,vdq);
    glBufferData(GL_ARRAY_BUFFER,sizeof(dq),dq,GL_STATIC_DRAW);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,(void*)0);
    glEnableVertexAttribArray(0);glVertexAttribDivisor(0,0);
    glBindBuffer(GL_ARRAY_BUFFER,vbo_dot_inst);
    glBufferData(GL_ARRAY_BUFFER,dot_count*10*sizeof(float),di,GL_STATIC_DRAW);
    glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,10*sizeof(float),(void*)0);
    glVertexAttribPointer(2,1,GL_FLOAT,GL_FALSE,10*sizeof(float),(void*)(3*sizeof(float)));
    glVertexAttribPointer(3,2,GL_FLOAT,GL_FALSE,10*sizeof(float),(void*)(4*sizeof(float)));
    glVertexAttribPointer(4,2,GL_FLOAT,GL_FALSE,10*sizeof(float),(void*)(6*sizeof(float)));
    for(int a=1;a<=4;a++){glEnableVertexAttribArray(a);glVertexAttribDivisor(a,1);}
}

/* ---- GL ---- */
static void realize_cb(GtkGLArea *a,gpointer d)
{
    (void)d;gtk_gl_area_make_current(a);
    GLuint link(GLuint*p,const char*v,const char*f){
        *p=glCreateProgram();GLuint vs=compile(GL_VERTEX_SHADER,v),fs=compile(GL_FRAGMENT_SHADER,f);
        glAttachShader(*p,vs);glAttachShader(*p,fs);glLinkProgram(*p);
        glDeleteShader(vs);glDeleteShader(fs);return*p;
    };
    link(&prog_card,vs_card,fs_card2);
    link(&prog_sw,vs_sw,fs_sw);
    link(&prog_dot,vs_dot,fs_dot);
    const char*svgs[4]={"assets/hot-corner.svg","assets/active-screen-edges.svg","assets/workspaces-primary-display.svg","assets/workspaces-span-displays.svg"};
    atlas_tex=build_atlas(svgs,48,48);
}

static gboolean render_cb(GtkGLArea *area,GdkGLContext *ctx,gpointer d)
{
    (void)ctx;(void)d;
    if(num_rows==0){layout();upload_gpu();}
    int w=gtk_widget_get_allocated_width(GTK_WIDGET(area));
    int h=gtk_widget_get_allocated_height(GTK_WIDGET(area));
    if(w<10)w=640;if(h<10)h=700;
    glViewport(0,0,w,h);
    glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glClearColor(0.12,0.12,0.12,1);glClear(GL_COLOR_BUFFER_BIT);
    float p[16]={0};p[0]=2.f/w;p[5]=-2.f/h;p[10]=-1;p[12]=-1;p[13]=1;p[15]=1;

    /* 1. Cards (1 instance per card) */
    glUseProgram(prog_card);
    glUniformMatrix4fv(glGetUniformLocation(prog_card,"uProj"),1,GL_FALSE,p);
    glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,atlas_tex);
    glUniform1i(glGetUniformLocation(prog_card,"uTex"),0);
    glBindVertexArray(vao_card);
    glDrawArraysInstanced(GL_TRIANGLES,0,6,card_count);

    /* 2. Switches */
    glUseProgram(prog_sw);
    glUniformMatrix4fv(glGetUniformLocation(prog_sw,"uProj"),1,GL_FALSE,p);
    glBindVertexArray(vao_sw);
    glDrawArraysInstanced(GL_TRIANGLES,0,6,sw_count);

    /* 3. Radio dots */
    glUseProgram(prog_dot);
    glUniformMatrix4fv(glGetUniformLocation(prog_dot,"uProj"),1,GL_FALSE,p);
    glBindVertexArray(vao_dot);
    glDrawArraysInstanced(GL_TRIANGLES,0,6,dot_count);

    return TRUE;
}

static void activate_cb(GtkApplication *app,gpointer d)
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
