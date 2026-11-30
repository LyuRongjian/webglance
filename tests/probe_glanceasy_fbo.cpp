#include <stdio.h>
#include <GLES3/gl32.h>
#include "glanceasy/glanceasy.h"

static void try_depth(GLenum internal, GLenum type)
{
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, internal, 128, 128, 0, GL_DEPTH_COMPONENT, type, nullptr);
    GLenum e1 = glGetError();

    GLuint color = 0;
    glGenTextures(1, &color);
    glBindTexture(GL_TEXTURE_2D, color);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 128, 128, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, tex, 0);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    printf("depth internal=0x%x type=0x%x texerr=0x%x status=0x%x\n", internal, type, e1, st);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

int main()
{
    glanceasyCreateContext(64, 64);
    try_depth(GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT);
    try_depth(GL_DEPTH_COMPONENT16, GL_UNSIGNED_SHORT);
    try_depth(GL_DEPTH_COMPONENT, GL_UNSIGNED_INT);
    try_depth(GL_DEPTH_COMPONENT24, GL_UNSIGNED_INT);
    try_depth(GL_DEPTH_COMPONENT32F, GL_FLOAT);
    glanceasyDestroyContext();
    return 0;
}
