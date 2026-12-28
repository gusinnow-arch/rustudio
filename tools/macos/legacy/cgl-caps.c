/* SPDX-License-Identifier: GPL-3.0-only
 * Native hardware facts only. Does not claim ES, ANGLE, GUI or FPS support. */
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#include <stdio.h>
#include <string.h>
#ifndef GL_RGB565
#define GL_RGB565 0x8D62
#endif
static int ext(const char *s) {
    GLint n=0; glGetIntegerv(GL_NUM_EXTENSIONS,&n);
    for(GLint i=0;i<n;++i){const char *v=(const char*)glGetStringi(GL_EXTENSIONS,(GLuint)i);
        if(v && strcmp(v,s)==0)return 1;} return 0;
}
static void limit(const char *label,GLenum q){GLint n=0; glGetIntegerv(q,&n);
    printf("%s=%d (error=0x%x)\n",label,n,glGetError());}
static int msaa(const char *name,GLenum fmt,GLenum point) {
    GLuint f=0,r=0; GLenum status=0; GLint samples=0;
    glGenFramebuffers(1,&f); glBindFramebuffer(GL_FRAMEBUFFER,f);
    glGenRenderbuffers(1,&r); glBindRenderbuffer(GL_RENDERBUFFER,r);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER,4,fmt,8,8);
    GLenum err=glGetError();
    if(err==GL_NO_ERROR){
        glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_SAMPLES,&samples);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,point,GL_RENDERBUFFER,r);
        if(point!=GL_COLOR_ATTACHMENT0){glDrawBuffer(GL_NONE);glReadBuffer(GL_NONE);}
        status=glCheckFramebufferStatus(GL_FRAMEBUFFER);err=glGetError();
    }
    const int ok=err==GL_NO_ERROR && status==GL_FRAMEBUFFER_COMPLETE && samples>=4;
    printf("4x %-20s %s samples=%d GLerr=0x%x FBO=0x%x\n",name,ok?"yes":"no",samples,err,status);
    glBindFramebuffer(GL_FRAMEBUFFER,0);glDeleteFramebuffers(1,&f);glDeleteRenderbuffers(1,&r);
    return ok;
}
/* Actual single-sample texture + color/depth attachment clear and readback.
 * Complementary to ANGLE's capability logic; does not decide the ES version. */
static int texture_target(const char *name,GLenum fmt,GLenum base,GLenum type,int depth) {
    GLuint f=0,t=0;GLenum state=0,err=0;GLint allocated=0;
    GLfloat value[4]={-1,-1,-1,-1};int ok=0;
    glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D,0,(GLint)fmt,8,8,0,base,type,NULL);
    err=glGetError();
    if(err==GL_NO_ERROR){
        glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_INTERNAL_FORMAT,&allocated);
        glGenFramebuffers(1,&f);glBindFramebuffer(GL_FRAMEBUFFER,f);
        glFramebufferTexture2D(GL_FRAMEBUFFER,depth?GL_DEPTH_ATTACHMENT:GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,t,0);
        glDrawBuffer(depth?GL_NONE:GL_COLOR_ATTACHMENT0);glReadBuffer(depth?GL_NONE:GL_COLOR_ATTACHMENT0);
        state=glCheckFramebufferStatus(GL_FRAMEBUFFER);err=glGetError();
    }
    if(err==GL_NO_ERROR && state==GL_FRAMEBUFFER_COMPLETE){
        if(depth){glDepthMask(GL_TRUE);glClearDepth(.25);glClear(GL_DEPTH_BUFFER_BIT);
            glReadPixels(4,4,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,value);
        }else{glDisable(GL_DITHER);glClearColor(.25f,.5f,.75f,1.f);glClear(GL_COLOR_BUFFER_BIT);
            glReadPixels(4,4,1,1,GL_RGBA,GL_FLOAT,value);}
        err=glGetError(); ok=err==GL_NO_ERROR && value[0]>.247f && value[0]<.253f &&
            (depth || (value[1]>.497f && value[1]<.503f && value[2]>.747f && value[2]<.753f && value[3]>.997f && value[3]<=1.001f));
    }
    printf("1x texture %-15s %s actual=0x%x GLerr=0x%x FBO=0x%x read=%.4f",name,ok?"yes":"no",allocated,err,state,value[0]);
    if(!depth){printf(",%.4f,%.4f,%.4f",value[1],value[2],value[3]);}putchar('\n');
    glBindFramebuffer(GL_FRAMEBUFFER,0);if(f)glDeleteFramebuffers(1,&f);
    glBindTexture(GL_TEXTURE_2D,0);glDeleteTextures(1,&t);return ok;
}
int main(void){
    CGLPixelFormatAttribute a[]={kCGLPFAOpenGLProfile,(CGLPixelFormatAttribute)kCGLOGLPVersion_3_2_Core,kCGLPFAAccelerated,kCGLPFANoRecovery,(CGLPixelFormatAttribute)0};
    CGLPixelFormatObj pf=NULL; CGLContextObj ctx=NULL; GLint np=0; int rc=2;
    if(CGLChoosePixelFormat(a,&pf,&np)!=kCGLNoError || !pf || np<1)goto out;
    if(CGLCreateContext(pf,NULL,&ctx)!=kCGLNoError||!ctx||CGLSetCurrentContext(ctx)!=kCGLNoError)goto out;
    GLint accel=0,vs=0; if(CGLGetVirtualScreen(ctx,&vs)!=kCGLNoError || CGLDescribePixelFormat(pf,vs,kCGLPFAAccelerated,&accel)!=kCGLNoError||!accel)goto out;
    printf("Hardware renderer=%s; GL=%s; GLSL=%s\n",glGetString(GL_RENDERER),glGetString(GL_VERSION),glGetString(GL_SHADING_LANGUAGE_VERSION));
    const char *names[]={"GL_ARB_shader_bit_encoding","GL_ARB_shading_language_packing","GL_ARB_internalformat_query","GL_ARB_internalformat_query2","GL_ARB_compute_shader","GL_ARB_shader_storage_buffer_object"};
    for(unsigned i=0;i<sizeof(names)/sizeof(*names);i++)printf("%s=%d\n",names[i],ext(names[i]));
    limit("texture size",GL_MAX_TEXTURE_SIZE);limit("3D texture size",GL_MAX_3D_TEXTURE_SIZE);limit("array layers",GL_MAX_ARRAY_TEXTURE_LAYERS);
    limit("fragment texture units",GL_MAX_TEXTURE_IMAGE_UNITS);limit("vertex texture units",GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS);
    limit("draw buffers",GL_MAX_DRAW_BUFFERS);limit("color attachments",GL_MAX_COLOR_ATTACHMENTS);limit("max samples",GL_MAX_SAMPLES);
    limit("uniform bindings",GL_MAX_UNIFORM_BUFFER_BINDINGS);limit("uniform block size",GL_MAX_UNIFORM_BLOCK_SIZE);
    limit("UBO offset alignment",GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT);limit("vertex attributes",GL_MAX_VERTEX_ATTRIBS);
    struct item {const char *name;GLenum format,attachment;} rows[]={
#define C(X) {#X,GL_##X,GL_COLOR_ATTACHMENT0}
#define D(X) {#X,GL_##X,GL_DEPTH_ATTACHMENT}
#define DS(X) {#X,GL_##X,GL_DEPTH_STENCIL_ATTACHMENT}
    C(R8),C(RG8),C(RGB8),C(RGBA8),C(SRGB8_ALPHA8),C(RGB10_A2),C(RGBA4),C(RGB5_A1),C(RGB565),
    D(DEPTH_COMPONENT16),D(DEPTH_COMPONENT24),D(DEPTH_COMPONENT32F),DS(DEPTH24_STENCIL8),DS(DEPTH32F_STENCIL8),
    {"STENCIL_INDEX8",GL_STENCIL_INDEX8,GL_STENCIL_ATTACHMENT}};
    int pass=0;for(unsigned i=0;i<sizeof(rows)/sizeof(*rows);i++)pass+=msaa(rows[i].name,rows[i].format,rows[i].attachment);
    printf("Native allocations: %d/%u. Results are per-format; ANGLE may remap formats. This is not an ES3 or editor pass.\n",pass,(unsigned)(sizeof(rows)/sizeof(*rows)));
    puts("Single-sample small texture render-target checks (not MSAA or ANGLE tests):");
    texture_target("RGBA16F",GL_RGBA16F,GL_RGBA,GL_HALF_FLOAT,0);
    texture_target("RGB10_A2",GL_RGB10_A2,GL_RGBA,GL_UNSIGNED_INT_2_10_10_10_REV,0);
    texture_target("DEPTH32F",GL_DEPTH_COMPONENT32F,GL_DEPTH_COMPONENT,GL_FLOAT,1);
    rc=0;
out:if(ctx){CGLSetCurrentContext(NULL);CGLReleaseContext(ctx);}if(pf)CGLReleasePixelFormat(pf);
    if(rc)fputs("FAIL: no accelerated hardware core CGL context\n",stderr);
    return rc;
}
