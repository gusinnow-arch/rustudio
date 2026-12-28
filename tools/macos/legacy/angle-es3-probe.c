// SPDX-License-Identifier: GPL-3.0-only
// Compile against the built ANGLE include/ tree and its libEGL/libGLESv2.
// Physical test rejects software; explicit CI host mode allows only Apple's software OpenGL.
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE 1
#endif
#endif
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#ifdef __APPLE__
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
static int sibling(const void *fn,const char *name){
    char exe[PATH_MAX],actual[PATH_MAX],wanted[PATH_MAX],side[PATH_MAX];
    uint32_t size=sizeof(exe);Dl_info info;
    if(_NSGetExecutablePath(exe,&size)||!realpath(exe,wanted)||!dladdr(fn,&info)||!info.dli_fname||!realpath(info.dli_fname,actual))return 0;
    char *slash=strrchr(wanted,'/');if(!slash)return 0;*slash=0;
    int n=snprintf(side,sizeof(side),"%s/%s",wanted,name);
    if(n<0||(size_t)n>=sizeof(side)||!realpath(side,wanted))return 0;
    printf("%s: %s\n",name,!strcmp(actual,wanted)?"verified package sibling":"UNEXPECTED PATH");
    return !strcmp(actual,wanted);
}
#endif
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
/* Advisory details only, AFTER the independent ES3 triangle passes.
 * An allocation/FBO check is not a draw, resolve or conformance test. */
static void report_msaa_format(GLenum format, const char *name, GLenum attachment){
    GLint count=0, sizes[32]={0}, actual=-1, sample_count=-1;
    GLenum query_error, allocation_error, fbo_error, status;
    GLuint rb=0, fb=0;
    glGetInternalformativ(GL_RENDERBUFFER,format,GL_NUM_SAMPLE_COUNTS,1,&count);
    query_error=glGetError();
    printf("Advisory GLES3 %s: GL_NUM_SAMPLE_COUNTS=%d",name,(int)count);
    if(query_error==GL_NO_ERROR && count>0){
        GLsizei n=count<32?count:32;
        glGetInternalformativ(GL_RENDERBUFFER,format,GL_SAMPLES,n,sizes);
        query_error=glGetError();
        if(query_error==GL_NO_ERROR){
            printf(" GL_SAMPLES=[");
            for(GLsizei i=0;i<n;++i)printf("%s%d",i?",":"",(int)sizes[i]);
            printf("%s]",count>32?",...":"");
        }
    }
    glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER,4,format,16,16);
    allocation_error=glGetError();
    if(allocation_error==GL_NO_ERROR){
        glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_INTERNAL_FORMAT,&actual);
        glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_SAMPLES,&sample_count);
    }
    glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,attachment,GL_RENDERBUFFER,rb);
    GLenum dst=attachment==GL_COLOR_ATTACHMENT0?GL_COLOR_ATTACHMENT0:GL_NONE;
    glDrawBuffers(1,&dst);glReadBuffer(dst);
    status=glCheckFramebufferStatus(GL_FRAMEBUFFER);fbo_error=glGetError();
    printf(" queryErr=0x%x request4 allocationErr=0x%x format=0x%x samples=%d FBO=0x%x fboErr=0x%x\n",
           query_error,allocation_error,(unsigned)actual,(int)sample_count,status,fbo_error);
    glBindFramebuffer(GL_FRAMEBUFFER,0);glBindRenderbuffer(GL_RENDERBUFFER,0);
    glDeleteFramebuffers(1,&fb);glDeleteRenderbuffers(1,&rb);
}
int main(int argc,char **argv){
    const int ci_host=argc==2&&!strcmp(argv[1],"--ci-host-software");
    if(argc!=1&&!ci_host){fputs("Usage: check-angle-cgl [--ci-host-software]\n",stderr);return 2;}
#ifdef __APPLE__
    if(!sibling((const void*)&eglInitialize,"libEGL.dylib")||!sibling((const void*)&glReadPixels,"libGLESv2.dylib"))return 2;
#endif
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
    const int software=contains(r,"software");
    const int apple_software=software&&contains(r,"apple software renderer");
    if(es<3||!contains(r,"angle")||!contains(r,"opengl")||contains(r,"metal")||contains(r,"swiftshader")||contains(r,"llvmpipe")||contains(r,"softpipe")||contains(r,"swrast")||(software&&!(ci_host&&apple_software))){
        fputs("FAIL: renderer is not an allowed desktop OpenGL backend for this mode.\n",stderr);goto end;
    }
    if(ci_host)puts("CI HOST FUNCTIONAL TEST ONLY; not physical GPU validation.");
    GLuint vs=shader(GL_VERTEX_SHADER,"#version 300 es\nconst vec2 v[3]=vec2[](vec2(-.8,-.8),vec2(.8,-.8),vec2(0.,.8));void main(){gl_Position=vec4(v[gl_VertexID],0.,1.);}");
    GLuint fs=shader(GL_FRAGMENT_SHADER,"#version 300 es\nprecision mediump float;out vec4 c;void main(){c=vec4(0.,1.,0.,1.);}");
    if(!vs||!fs)goto end;
    GLuint prog=glCreateProgram();glAttachShader(prog,vs);glAttachShader(prog,fs);glLinkProgram(prog);
    GLint linked=0;glGetProgramiv(prog,GL_LINK_STATUS,&linked);if(!linked)goto end;
    glUseProgram(prog);glViewport(0,0,32,32);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);glDrawArrays(GL_TRIANGLES,0,3);
    GLubyte centre[4]={0},corner[4]={0};glReadPixels(16,16,1,1,GL_RGBA,GL_UNSIGNED_BYTE,centre);glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,corner);
    const GLubyte green[4]={0,255,0,255},black[4]={0,0,0,255};
    if(glGetError()==GL_NO_ERROR&&!memcmp(centre,green,4)&&!memcmp(corner,black,4)){puts(ci_host?"PASS: CI host ANGLE desktop OpenGL ES3 triangle/readback only (not GPU validation).":"PASS: physical ANGLE desktop OpenGL ES3 triangle (not an editor launch).");rc=0;
        report_msaa_format(GL_RGB5_A1,"RGB5_A1",GL_COLOR_ATTACHMENT0);
        report_msaa_format(GL_STENCIL_INDEX8,"STENCIL_INDEX8",GL_STENCIL_ATTACHMENT);}
end:
    if(rc)fprintf(stderr,"FAIL: ANGLE desktop GL ES3 context/draw did not pass; EGL error 0x%04x.\n",eglGetError());
    eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);if(ctx!=EGL_NO_CONTEXT)eglDestroyContext(d,ctx);if(p!=EGL_NO_SURFACE)eglDestroySurface(d,p);eglTerminate(d);return rc;
}
