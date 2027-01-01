#include <dlfcn.h>
#include <stdlib.h>
#include "harp_glass.h"

typedef void *ptr;
typedef unsigned int u32;

#define EGL_FUNCS(X) \
    X(ptr, eglGetPlatformDisplay, (u32, ptr, const void *)) \
    X(u32, eglInitialize, (ptr, int *, int *)) \
    X(u32, eglBindAPI, (u32)) \
    X(u32, eglChooseConfig, (ptr, const int *, ptr *, int, int *)) \
    X(ptr, eglCreatePbufferSurface, (ptr, ptr, const int *)) \
    X(ptr, eglCreateContext, (ptr, ptr, ptr, const int *)) \
    X(u32, eglMakeCurrent, (ptr, ptr, ptr, ptr)) \
    X(u32, eglTerminate, (ptr))

#define GL_FUNCS(X) \
    X(u32, glCreateShader, (u32)) \
    X(void, glShaderSource, (u32, int, const char *const *, const int *)) \
    X(void, glCompileShader, (u32)) \
    X(u32, glCreateProgram, (void)) \
    X(void, glAttachShader, (u32, u32)) \
    X(void, glBindAttribLocation, (u32, u32, const char *)) \
    X(void, glLinkProgram, (u32)) \
    X(void, glGetProgramiv, (u32, u32, int *)) \
    X(void, glUseProgram, (u32)) \
    X(int, glGetUniformLocation, (u32, const char *)) \
    X(void, glUniform1f, (int, float)) \
    X(void, glUniform2f, (int, float, float)) \
    X(void, glGenTextures, (int, u32 *)) \
    X(void, glBindTexture, (u32, u32)) \
    X(void, glTexParameteri, (u32, u32, int)) \
    X(void, glTexImage2D, (u32, int, int, int, int, int, u32, u32, const void *)) \
    X(void, glGenFramebuffers, (int, u32 *)) \
    X(void, glBindFramebuffer, (u32, u32)) \
    X(void, glFramebufferTexture2D, (u32, u32, u32, u32, int)) \
    X(u32, glCheckFramebufferStatus, (u32)) \
    X(void, glViewport, (int, int, int, int)) \
    X(void, glVertexAttribPointer, (u32, int, u32, unsigned char, int, const void *)) \
    X(void, glEnableVertexAttribArray, (u32)) \
    X(void, glDrawArrays, (u32, int, int)) \
    X(void, glReadPixels, (int, int, int, int, u32, u32, void *))

#define DECL(r, n, a) static r (*p_##n) a;
EGL_FUNCS(DECL)
GL_FUNCS(DECL)

static const char *VS = "attribute vec2 a;void main(){gl_Position=vec4(a,0.,1.);}";

static const char *FS =
    "precision highp float;"
    "uniform sampler2D u_tex;"
    "uniform vec2 u_size,u_org,u_off,u_texpx;"
    "uniform float u_r,u_bezel,u_scale;"
    "vec3 tap(vec2 p){return texture2D(u_tex,(p+u_off+.5*u_scale-.5)/u_texpx).bgr;}"
    "void main(){"
    " vec2 p=gl_FragCoord.xy+u_org;"
    " vec2 c=p-u_size*.5;"
    " vec2 q=abs(c)-u_size*.5+u_r;"
    " vec2 m=max(q,0.);"
    " float d=length(m)+min(max(q.x,q.y),0.)-u_r;"
    " vec2 n=dot(m,m)>0.?normalize(m):(q.x>q.y?vec2(1.,0.):vec2(0.,1.));"
    " n*=sign(c+.001);"
    " float t=clamp(-d/u_bezel,.04,1.);"
    " float u=1.-t;"
    " float k=max(1.-u*u*u*u,1e-4);"
    " float hgt=pow(k,.25);"
    " float th1=atan(u*u*u*pow(k,-.75));"
    " vec3 ior=vec3(1.49,1.5,1.51);"
    " vec3 th2=asin(sin(th1)/ior);"
    " vec3 s=tan(vec3(th1)-th2)*(hgt+2.)*u_bezel;"
    " vec3 col=vec3(tap(p-n*s.r).r,tap(p-n*s.g).g,tap(p-n*s.b).b);"
    " col=mix(vec3(dot(col,vec3(.2126,.7152,.0722))),col,1.3);"
    " float f=.04+.96*pow(1.-cos(th1),5.);"
    " float rim=1.-smoothstep(0.,u_bezel*.3,-d);"
    " float spec=pow(abs(dot(n,vec2(-.6,-.8))),4.)*rim*.4;"
    " col=mix(col,vec3(1.),clamp(f*.5,0.,1.))+spec;"
    " gl_FragColor=vec4(clamp(col,0.,1.).bgr,clamp(.5-d,0.,1.));"
    "}";

static void *s_egl;
static ptr s_dpy;
static int s_state, s_tw, s_th;
static u32 s_prog, s_src, s_dst, s_fbo;
static int u_size, u_org, u_off, u_texpx, u_r, u_bezel, u_scale;
static uint32_t *s_out;
static size_t s_cap;

static u32 texture(void)
{
    u32 t = 0;
    p_glGenTextures(1, &t);
    p_glBindTexture(0x0DE1, t);
    p_glTexParameteri(0x0DE1, 0x2801, 0x2601);
    p_glTexParameteri(0x0DE1, 0x2800, 0x2601);
    p_glTexParameteri(0x0DE1, 0x2802, 0x812F);
    p_glTexParameteri(0x0DE1, 0x2803, 0x812F);
    return t;
}

static u32 shader(u32 type, const char *src)
{
    u32 s = p_glCreateShader(type);
    p_glShaderSource(s, 1, &src, NULL);
    p_glCompileShader(s);
    return s;
}

static int glass_init(void)
{
    s_egl = dlopen("libEGL.so", RTLD_NOW | RTLD_GLOBAL);
    if (!s_egl)
        s_egl = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);
    if (!s_egl)
        return 0;
    ptr (*get)(const char *) = (ptr (*)(const char *))dlsym(s_egl, "eglGetProcAddress");
    if (!get)
        return 0;
#define LOAD_EGL(r, n, a) if (!(p_##n = (r (*) a)dlsym(s_egl, #n))) return 0;
#define LOAD_GL(r, n, a) if (!(p_##n = (r (*) a)get(#n))) return 0;
    EGL_FUNCS(LOAD_EGL)
    GL_FUNCS(LOAD_GL)
    int ca[] = {0x3033, 1, 0x3040, 4, 0x3024, 8, 0x3038};
    int sa[] = {0x3057, 16, 0x3056, 16, 0x3038};
    int xa[] = {0x3098, 2, 0x3038};
    ptr cfg;
    int n = 0;
    s_dpy = p_eglGetPlatformDisplay(0x31DD, NULL, NULL);
    if (!s_dpy || !p_eglInitialize(s_dpy, NULL, NULL) || !p_eglBindAPI(0x30A0) ||
        !p_eglChooseConfig(s_dpy, ca, &cfg, 1, &n) || !n)
        return 0;
    ptr surf = p_eglCreatePbufferSurface(s_dpy, cfg, sa);
    ptr ctx = p_eglCreateContext(s_dpy, cfg, NULL, xa);
    if (!surf || !ctx || !p_eglMakeCurrent(s_dpy, surf, surf, ctx))
        return 0;
    s_prog = p_glCreateProgram();
    p_glAttachShader(s_prog, shader(0x8B31, VS));
    p_glAttachShader(s_prog, shader(0x8B30, FS));
    p_glBindAttribLocation(s_prog, 0, "a");
    p_glLinkProgram(s_prog);
    int ok = 0;
    p_glGetProgramiv(s_prog, 0x8B82, &ok);
    if (!ok)
        return 0;
    p_glUseProgram(s_prog);
    u_size = p_glGetUniformLocation(s_prog, "u_size");
    u_org = p_glGetUniformLocation(s_prog, "u_org");
    u_off = p_glGetUniformLocation(s_prog, "u_off");
    u_texpx = p_glGetUniformLocation(s_prog, "u_texpx");
    u_r = p_glGetUniformLocation(s_prog, "u_r");
    u_bezel = p_glGetUniformLocation(s_prog, "u_bezel");
    u_scale = p_glGetUniformLocation(s_prog, "u_scale");
    static const float tri[] = {-1.0f, -1.0f, 3.0f, -1.0f, -1.0f, 3.0f};
    p_glVertexAttribPointer(0, 2, 0x1406, 0, 0, tri);
    p_glEnableVertexAttribArray(0);
    s_src = texture();
    s_dst = texture();
    p_glGenFramebuffers(1, &s_fbo);
    p_glBindFramebuffer(0x8D40, s_fbo);
    return 1;
}

const uint32_t *glass_render(const uint32_t *blur, int sw, int sh, int scale, int off_x, int off_y,
                             int w, int h, int r, int cx, int cy, int cw, int ch)
{
    if (!s_state)
        s_state = glass_init() ? 1 : -1;
    if (s_state < 0 || cw <= 0 || ch <= 0)
        return NULL;
    if (cw > s_tw || ch > s_th) {
        s_tw = cw > s_tw ? cw : s_tw;
        s_th = ch > s_th ? ch : s_th;
        p_glBindTexture(0x0DE1, s_dst);
        p_glTexImage2D(0x0DE1, 0, 0x1908, s_tw, s_th, 0, 0x1908, 0x1401, NULL);
        p_glFramebufferTexture2D(0x8D40, 0x8CE0, 0x0DE1, s_dst, 0);
        if (p_glCheckFramebufferStatus(0x8D40) != 0x8CD5) {
            s_state = -1;
            return NULL;
        }
    }
    size_t need = (size_t)cw * ch;
    if (need > s_cap) {
        uint32_t *bigger = realloc(s_out, need * 4);
        if (!bigger)
            return NULL;
        s_out = bigger;
        s_cap = need;
    }
    int bezel = h / 2 < w / 2 ? h / 2 : w / 2;
    if (bezel > 28)
        bezel = 28;
    p_glBindTexture(0x0DE1, s_src);
    p_glTexImage2D(0x0DE1, 0, 0x1908, sw, sh, 0, 0x1908, 0x1401, blur);
    p_glViewport(0, 0, cw, ch);
    p_glUniform2f(u_size, (float)w, (float)h);
    p_glUniform2f(u_org, (float)cx, (float)cy);
    p_glUniform2f(u_off, (float)off_x, (float)off_y);
    p_glUniform2f(u_texpx, (float)(sw * scale), (float)(sh * scale));
    p_glUniform1f(u_r, (float)r);
    p_glUniform1f(u_bezel, (float)(bezel > 1 ? bezel : 1));
    p_glUniform1f(u_scale, (float)scale);
    p_glDrawArrays(4, 0, 3);
    p_glReadPixels(0, 0, cw, ch, 0x1908, 0x1401, s_out);
    return s_out;
}

void glass_release(void)
{
    if (s_state > 0) {
        p_eglMakeCurrent(s_dpy, NULL, NULL, NULL);
        p_eglTerminate(s_dpy);
    }
    if (s_egl)
        dlclose(s_egl);
    free(s_out);
    s_egl = NULL;
    s_dpy = NULL;
    s_out = NULL;
    s_cap = 0;
    s_state = s_tw = s_th = 0;
}
