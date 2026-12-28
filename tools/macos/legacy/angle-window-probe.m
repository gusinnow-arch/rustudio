/* SPDX-License-Identifier: GPL-3.0-only
 * Local offline diagnostic: open one 96x96 AppKit window, drive ANGLE CGL/ES3,
 * verify two distinct draw/readback frames + successful EGL swaps. No scene,
 * plugins, network, display capture, permanent settings, or FPS claim. */
#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES3/gl3.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
static int sibling(const void *fn,const char *name){
    char exe[PATH_MAX],actual[PATH_MAX],wanted[PATH_MAX],side[PATH_MAX];uint32_t size=sizeof(exe);Dl_info info;
    if(_NSGetExecutablePath(exe,&size)||!realpath(exe,wanted)||!dladdr(fn,&info)||!info.dli_fname||!realpath(info.dli_fname,actual))return 0;
    char *slash=strrchr(wanted,'/');if(!slash)return 0;*slash=0;
    int n=snprintf(side,sizeof(side),"%s/%s",wanted,name);if(n<0||(size_t)n>=sizeof(side)||!realpath(side,wanted))return 0;
    printf("%s: %s\n",name,!strcmp(actual,wanted)?"verified package sibling":"UNEXPECTED PATH");return !strcmp(actual,wanted);
}
static int has(const char *s,const char *part){return s&&strcasestr(s,part)!=NULL;}
static GLuint shader(GLenum t,const char *src){
    GLuint s=glCreateShader(t);GLint ok=0;if(!s)return 0;glShaderSource(s,1,&src,NULL);glCompileShader(s);glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
    if(!ok){char log[512]={0};glGetShaderInfoLog(s,sizeof(log),0,log);fprintf(stderr,"shader: %s\n",log);glDeleteShader(s);return 0;}return s;
}
static void pump(void){
    NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:.15];
    do { NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:deadline inMode:NSDefaultRunLoopMode dequeue:YES];
        if(event)[NSApp sendEvent:event];[NSApp updateWindows];[CATransaction flush];
    } while([deadline timeIntervalSinceNow]>0);
}
static int window_test(void){
    [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];[NSApp finishLaunching];
    NSWindow *win=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,96,96) styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    [win setReleasedWhenClosed:NO];[win setTitle:@"Rustudio: OpenGL probe"];[win center];
    NSView *view=[win contentView];[view setWantsLayer:YES];CALayer *layer=[view layer];
    [win orderFront:nil];pump();
    EGLDisplay d=EGL_NO_DISPLAY;EGLContext ctx=EGL_NO_CONTEXT;EGLSurface surf=EGL_NO_SURFACE;GLuint vs=0,fs=0,prog=0;int rc=1;
    const char *stage="layer";
    if(!layer || !sibling((const void*)&eglInitialize,"libEGL.dylib") || !sibling((const void*)&glReadPixels,"libGLESv2.dylib"))goto out;
    stage="platform"; PFNEGLGETPLATFORMDISPLAYEXTPROC gp=(PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    if(!gp)goto out;
    EGLint platform[]={EGL_PLATFORM_ANGLE_TYPE_ANGLE,EGL_PLATFORM_ANGLE_TYPE_OPENGL_ANGLE,EGL_NONE};
    d=gp(EGL_PLATFORM_ANGLE_ANGLE,EGL_DEFAULT_DISPLAY,platform);EGLint em=0,en=0;
    if(d==EGL_NO_DISPLAY||!eglInitialize(d,&em,&en)||!eglBindAPI(EGL_OPENGL_ES_API))goto out;
    stage="window config";EGLConfig cfg;EGLint n=0;
    EGLint cfgattrs[]={EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT_KHR,EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    if(!eglChooseConfig(d,cfgattrs,&cfg,1,&n)||n!=1)goto out;
    EGLint ctxattrs[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};stage="create ES3 context";ctx=eglCreateContext(d,cfg,EGL_NO_CONTEXT,ctxattrs);
    if(ctx==EGL_NO_CONTEXT)goto out;
    stage="CALayer EGL window";surf=eglCreateWindowSurface(d,cfg,(EGLNativeWindowType)(void*)layer,NULL);
    if(surf==EGL_NO_SURFACE||!eglMakeCurrent(d,surf,surf,ctx))goto out;
    EGLint w=0,h=0;const char *r=(const char*)glGetString(GL_RENDERER);GLint major=0;glGetIntegerv(GL_MAJOR_VERSION,&major);
    if(!eglQuerySurface(d,surf,EGL_WIDTH,&w)||!eglQuerySurface(d,surf,EGL_HEIGHT,&h)||w<8||h<8)goto out;
    printf("EGL %d.%d, ANGLE renderer=%s; GLES=%s; CALayer %dx%d\n",em,en,r?r:"?",glGetString(GL_VERSION),w,h);
    stage="hardware OpenGL";if(major<3||!has(r,"ANGLE")||!has(r,"OpenGL")||has(r,"Metal")||has(r,"SwiftShader")||has(r,"Software")||has(r,"llvmpipe")||has(r,"softpipe")||has(r,"swrast"))goto out;
    stage="GLSL ES 300";vs=shader(GL_VERTEX_SHADER,"#version 300 es\nconst vec2 v[3]=vec2[](vec2(-.8,-.8),vec2(.8,-.8),vec2(0.,.8));void main(){gl_Position=vec4(v[gl_VertexID],0.,1.);}");
    fs=shader(GL_FRAGMENT_SHADER,"#version 300 es\nprecision mediump float;uniform vec3 rgb;out vec4 c;void main(){c=vec4(rgb,1.);}");
    if(!vs||!fs)goto out;
    prog=glCreateProgram();glAttachShader(prog,vs);glAttachShader(prog,fs);glLinkProgram(prog);GLint ok=0;glGetProgramiv(prog,GL_LINK_STATUS,&ok);if(!ok)goto out;
    glUseProgram(prog);GLint rgb=glGetUniformLocation(prog,"rgb");if(rgb<0)goto out;
    glViewport(0,0,w,h);glDisable(GL_DITHER);glClearColor(0,0,0,1);
    stage="draw / readback / swap";for(int i=0;i<2;i++){
        GLubyte centre[4]={0},corner[4]={0},expect[4]={(GLubyte)(i?255:0),(GLubyte)(i?0:255),0,255},black[4]={0,0,0,255};
        glClear(GL_COLOR_BUFFER_BIT);glUniform3f(rgb,i?1.f:0.f,i?0.f:1.f,0.f);glDrawArrays(GL_TRIANGLES,0,3);
        glReadPixels(w/2,h/2,1,1,GL_RGBA,GL_UNSIGNED_BYTE,centre);glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,corner);
        if(glGetError()!=GL_NO_ERROR||memcmp(centre,expect,4)||memcmp(corner,black,4))goto out;
        if(!eglSwapBuffers(d,surf))goto out;pump();
    }
    puts("PASS: real ES3 CALayer window + 2 draw/readback/swap frames; not a Rustudio editor launch or FPS measurement.");rc=0;
out:
    if(rc)fprintf(stderr,"FAIL at %s (EGL error 0x%04x).\n",stage,eglGetError());
    if(prog)glDeleteProgram(prog);if(vs)glDeleteShader(vs);if(fs)glDeleteShader(fs);
    if(d!=EGL_NO_DISPLAY){eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);if(surf!=EGL_NO_SURFACE)eglDestroySurface(d,surf);if(ctx!=EGL_NO_CONTEXT)eglDestroyContext(d,ctx);eglTerminate(d);}
    [win close];[win release];return rc;
}
int main(void){@autoreleasepool{return window_test();}}
