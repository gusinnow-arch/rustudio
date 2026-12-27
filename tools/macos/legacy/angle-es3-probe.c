// SPDX-License-Identifier: GPL-3.0-only
// Compile against the built ANGLE include/ tree and its libEGL/libGLESv2.
// Tests the actual CGL-backed ES3 bridge; never accepts Metal or a software GPU.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
static int token(const char *s, const char *name) {
    if (!s || !name || !*name) return 0;
    size_t n=strlen(name);
    while (*s) {while(*s==' ') s++; if(!*s)break; const char *end=strchr(s,' ');
        if(!end)end=s+strlen(s);
        if((size_t)(end-s)==n && memcmp(s,name,n)==0)return 1;
        s=end;
    } return 0;
}
static int contains(const char *s,const char *pattern){
    if(!s)return 0;
    for(;*s;s++){const char *r=s,*p=pattern;while(*r&&*p&&tolower((unsigned char)*r)==tolower((unsigned char)*p)){r++;p++;}if(!*p)return 1;}return 0;
}
static GLuint shader(GLenum type,const char *src){
    GLuint s=glCreateShader(type);if(!s)return 0;glShaderSource(s,1,&src,NULL);glCompileShader(s);
    GLint ok=0; glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char msg[1024]={0};glGetShaderInfoLog(s,sizeof(msg),NULL,msg);fprintf(stderr,"Compile: %s\n",msg);glDeleteShader(s);return 0;}return s;
}
int main(void){
    const char *ext=eglQueryString(EGL_NO_DISPLAY,EGL_EXTENSIONS);
    if(!token(ext,"EGL_ANGLE_platform_angle_opengl")||!token(ext,"EGL_ANGLE_platform_angle")){
        fputs("FAIL: this EGL implementation does not advertise ANGLE desktop OpenGL.\n",stderr);return 2;
    }
    PFNEGLGETPLATFORMDISPLAYEXTPROC get=(PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    if(!get)return 2;
    const EGLint platform[]={EGL_PLATFORM_ANGLE_TYPE_ANGLE,EGL_PLATFORM_ANGLE_TYPE_OPENGL_ANGLE,EGL_NONE};
    EGLDisplay d=get(EGL_PLATFORM_ANGLE_ANGLE,EGL_DEFAULT_DISPLAY,platform);
    EGLint major=0,minor=0;
    if(d==EGL_NO_DISPLAY||!eglInitialize(d,&major,&minor)){fprintf(stderr,"FAIL: desktop ANGLE GL platform init: 0x%04x\n",eglGetError());return 2;}
    int rc=3; EGLContext ctx=EGL_NO_CONTEXT;EGLSurface p=EGL_NO_SURFACE;
    const EGLint config[]={EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT_KHR,EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    const EGLint context[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE},size[]={EGL_WIDTH,32,EGL_HEIGHT,32,EGL_NONE};
    EGLConfig c;EGLint n=0;if(!eglBindAPI(EGL_OPENGL_ES_API)||!eglChooseConfig(d,config,&c,1,&n)||n<1)goto end;
    p=eglCreatePbufferSurface(d,c,size);ctx=eglCreateContext(d,c,EGL_NO_CONTEXT,context);
    if(p==EGL_NO_SURFACE||ctx==EGL_NO_CONTEXT||!eglMakeCurrent(d,p,p,ctx))goto end;
    const char *r=(const char*)glGetString(GL_RENDERER);GLint es=0;glGetIntegerv(GL_MAJOR_VERSION,&es);
    printf("EGL: %d.%d (%s); renderer: %s; GLES: %s\n",major,minor,eglQueryString(d,EGL_VENDOR),r?r:"unknown",glGetString(GL_VERSION));
    if(es<3||!contains(r,"angle")||!contains(r,"opengl")||contains(r,"metal")||contains(r,"software")||contains(r,"swiftshader")||contains(r,"llvmpipe")||contains(r,"softpipe")||contains(r,"swrast"))goto end;
    GLuint vs=shader(GL_VERTEX_SHADER,"#version 300 es\nconst vec2 v[3]=vec2[](vec2(-.8,-.8),vec2(.8,-.8),vec2(0.,.8));void main(){gl_Position=vec4(v[gl_VertexID],0.,1.);}");
    GLuint fs=shader(GL_FRAGMENT_SHADER,"#version 300 es\nprecision mediump float;out vec4 c;void main(){c=vec4(0.,1.,0.,1.);}");
    if(!vs||!fs)goto end;
    GLuint prog=glCreateProgram();glAttachShader(prog,vs);glAttachShader(prog,fs);glLinkProgram(prog);
    GLint linked=0;glGetProgramiv(prog,GL_LINK_STATUS,&linked);if(!linked)goto end;
    glUseProgram(prog);glViewport(0,0,32,32);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);glDrawArrays(GL_TRIANGLES,0,3);
    GLubyte centre[4]={0},corner[4]={0};glReadPixels(16,16,1,1,GL_RGBA,GL_UNSIGNED_BYTE,centre);glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,corner);
    const GLubyte green[4]={0,255,0,255},black[4]={0,0,0,255};
    if(glGetError()==GL_NO_ERROR&&!memcmp(centre,green,4)&&!memcmp(corner,black,4)){puts("PASS: actual ANGLE desktop OpenGL ES3 triangle (not an editor launch).");rc=0;}
end:
    if(rc)fprintf(stderr,"FAIL: ANGLE desktop GL ES3 context/draw did not pass; EGL error 0x%04x.\n",eglGetError());
    eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);if(ctx!=EGL_NO_CONTEXT)eglDestroyContext(d,ctx);if(p!=EGL_NO_SURFACE)eglDestroySurface(d,p);eglTerminate(d);return rc;
}
