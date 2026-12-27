// SPDX-License-Identifier: GPL-3.0-only
// Hardware capability test, NOT rustudio or an EGL-on-CGL implementation.
// Darwin: clang -std=c99 -O2 -arch x86_64 -mmacosx-version-min=10.13 gl-probe.c -framework OpenGL -o gl-probe
// Optional Linux laboratory frontend uses desktop GL, not GLES or Metal.
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef __APPLE__
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
static CGLContextObj ctx;
static int open_context(void) {
    CGLPixelFormatObj fmt = NULL;
    GLint count = 0;
    CGLPixelFormatAttribute attr[] = {kCGLPFAAccelerated, kCGLPFAOpenGLProfile,
        (CGLPixelFormatAttribute)kCGLOGLPVersion_3_2_Core,
        kCGLPFAColorSize, (CGLPixelFormatAttribute)24, (CGLPixelFormatAttribute)0};
    CGLError e = CGLChoosePixelFormat(attr, &fmt, &count);
    if (e || !fmt || !count) {
        fprintf(stderr, "No hardware-accelerated macOS OpenGL core profile: %s\n", CGLErrorString(e));
        if (fmt) CGLReleasePixelFormat(fmt);
        return 0;
    }
    e = CGLCreateContext(fmt, NULL, &ctx);
    CGLReleasePixelFormat(fmt);
    if (!e && ctx) e = CGLSetCurrentContext(ctx);
    if (e || !ctx) { fprintf(stderr, "CGL: %s\n", CGLErrorString(e)); return 0; }
    return 1;
}
static void close_context(void) {
    CGLSetCurrentContext(NULL);
    if (ctx) CGLReleaseContext(ctx);
}
#elif defined(RUSTUDIO_LINUX_PROBE_TEST)
#define GL_GLEXT_PROTOTYPES 1
#include <GL/glcorearb.h>
#include <EGL/egl.h>
static EGLDisplay disp;
static EGLContext ctx;
static EGLSurface surf;
static int open_context(void) {
    disp = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (disp == EGL_NO_DISPLAY || !eglInitialize(disp,NULL,NULL) || !eglBindAPI(EGL_OPENGL_API)) return 0;
    const EGLint attr[] = {EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_BIT,
      EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_NONE};
    EGLint n=0; EGLConfig cfg;
    if (!eglChooseConfig(disp,attr,&cfg,1,&n) || n!=1) return 0;
    const EGLint ca[] = { EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,3,
      EGL_CONTEXT_OPENGL_PROFILE_MASK,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,EGL_NONE };
    ctx=eglCreateContext(disp,cfg,EGL_NO_CONTEXT,ca);
    const EGLint sa[]={EGL_WIDTH,32,EGL_HEIGHT,32,EGL_NONE};
    surf=eglCreatePbufferSurface(disp,cfg,sa);
    return ctx!=EGL_NO_CONTEXT && surf!=EGL_NO_SURFACE && eglMakeCurrent(disp,surf,surf,ctx);
}
static void close_context(void) {
    if (disp==EGL_NO_DISPLAY) return;
    eglMakeCurrent(disp,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    if(ctx!=EGL_NO_CONTEXT) eglDestroyContext(disp,ctx);
    if(surf!=EGL_NO_SURFACE) eglDestroySurface(disp,surf);
    eglTerminate(disp);
}
#else
#error "This probe targets macOS. Define RUSTUDIO_LINUX_PROBE_TEST only for the offscreen lab harness."
#endif
static GLuint compile_shader(GLenum stage, const char* text) {
    GLuint shader=glCreateShader(stage); if (!shader) return 0;
    glShaderSource(shader,1,&text,NULL); glCompileShader(shader);
    GLint ok=0; glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
    if (!ok) {
        char log[1024]={0}; glGetShaderInfoLog(shader,sizeof(log),NULL,log);
        fprintf(stderr,"Shader compilation failed: %s\n",log); glDeleteShader(shader); return 0;
    }
    return shader;
}
static int draw_and_read(void) {
    // At centre of the 32x32 test target the triangle is covered; (0,0) is not.
    const GLfloat pts[]={-0.8f,-0.8f,0.8f,-0.8f,0.0f,0.8f};
    GLuint vs=0,fs=0,p=0,fb=0,rb=0,vao=0,vbo=0; GLint linked=0; int ok=0;
    vs=compile_shader(GL_VERTEX_SHADER,"#version 330 core\nlayout(location=0) in vec2 pos; void main(){gl_Position=vec4(pos,0,1);}");
    fs=compile_shader(GL_FRAGMENT_SHADER,"#version 330 core\nout vec4 color; void main(){color=vec4(0,1,0,1);}");
    if(!vs || !fs) goto end;
    p=glCreateProgram(); glAttachShader(p,vs); glAttachShader(p,fs); glLinkProgram(p);
    glGetProgramiv(p,GL_LINK_STATUS,&linked); if(!linked) { char log[1024]={0}; glGetProgramInfoLog(p,sizeof(log),NULL,log); fprintf(stderr,"Link failed: %s\n",log); goto end; }
    glGenFramebuffers(1,&fb); glBindFramebuffer(GL_FRAMEBUFFER,fb);
    glGenRenderbuffers(1,&rb); glBindRenderbuffer(GL_RENDERBUFFER,rb);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,32,32);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,rb);
    if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) goto end;
    glDrawBuffer(GL_COLOR_ATTACHMENT0); glReadBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0,0,32,32); glDisable(GL_DITHER); glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(p); glGenVertexArrays(1,&vao); glBindVertexArray(vao);
    glGenBuffers(1,&vbo); glBindBuffer(GL_ARRAY_BUFFER,vbo); glBufferData(GL_ARRAY_BUFFER,sizeof(pts),pts,GL_STATIC_DRAW);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,0); glEnableVertexAttribArray(0);
    glDrawArrays(GL_TRIANGLES,0,3);
    GLubyte centre[4]={0}, corner[4]={0}; glReadPixels(16,16,1,1,GL_RGBA,GL_UNSIGNED_BYTE,centre);
    glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,corner);
    printf("32x32 framebuffer: center=%u,%u,%u,%u corner=%u,%u,%u,%u\n",
           centre[0],centre[1],centre[2],centre[3],corner[0],corner[1],corner[2],corner[3]);
    ok=glGetError()==GL_NO_ERROR && centre[0]==0 && centre[1]==255 && centre[2]==0 && centre[3]==255
       && corner[0]==0 && corner[1]==0 && corner[2]==0 && corner[3]==255;
end:
    if(vbo) glDeleteBuffers(1,&vbo);
    if(vao) glDeleteVertexArrays(1,&vao);
    if(rb) glDeleteRenderbuffers(1,&rb);
    if(fb) glDeleteFramebuffers(1,&fb);
    glUseProgram(0);
    if(p) glDeleteProgram(p);
    if(vs) glDeleteShader(vs);
    if(fs) glDeleteShader(fs);
    return ok;
}
int main(void) {
    if (!open_context()) { fprintf(stderr,"Unable to create the requested OpenGL context.\n"); close_context(); return 2; }
    GLint major=0,minor=0,tex=0,units=0;
    glGetIntegerv(GL_MAJOR_VERSION,&major); glGetIntegerv(GL_MINOR_VERSION,&minor);
    glGetIntegerv(GL_MAX_TEXTURE_SIZE,&tex); glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS,&units);
    printf("Renderer: %s\nOpenGL: %s\nGLSL: %s\nTexture edge: %d; fragment texture units: %d\n",
           glGetString(GL_RENDERER), glGetString(GL_VERSION),glGetString(GL_SHADING_LANGUAGE_VERSION),tex,units);
    if(major<3 || (major==3 && minor<3)) { fprintf(stderr,"Below wgpu-hal's desktop GL 3.3 threshold.\n"); close_context(); return 3; }
    int ok=draw_and_read(); close_context();
    if(!ok) { fprintf(stderr,"Actual OpenGL framebuffer test failed.\n"); return 4; }
    puts("PASS native desktop GL draw/readback only; not a Rustudio editor launch, ANGLE test or FPS benchmark.");
    return 0;
}
