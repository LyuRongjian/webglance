/*
 * 独立 ZCat GLES 冒烟：不经过 webglance 宿主，直接链接 libzcat_gles.a。
 * 覆盖 VAO 切换、drawArrays、FBO + renderbuffer、readPixels。
 */
#include "zcat/gles_zcat.h"

#include <cstdio>
#include <cstring>
#include <vector>

static GLuint make_shader(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    return s;
}

static GLuint make_program()
{
    GLuint vs = make_shader(GL_VERTEX_SHADER,
        "attribute vec3 aPos; uniform mat4 uMVP; void main(){ gl_Position = uMVP * vec4(aPos,1.0); }");
    GLuint fs = make_shader(GL_FRAGMENT_SHADER,
        "precision mediump float; uniform vec4 uColor; void main(){ gl_FragColor = uColor; }");
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glUseProgram(p);
    GLint linked = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &linked);
    if(!linked) std::printf("link failed\n");
    return p;
}

static GLuint make_vao(GLuint prog, float x0, float x1)
{
    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    GLuint buf = 0;
    glGenBuffers(1, &buf);
    glBindBuffer(GL_ARRAY_BUFFER, buf);
    float data[9] = {x0, -0.7f, 0, x1, -0.7f, 0, (x0 + x1) * 0.5f, 0.7f, 0};
    glBufferData(GL_ARRAY_BUFFER, sizeof(data), data, GL_STATIC_DRAW);
    GLint loc = glGetAttribLocation(prog, "aPos");
    glEnableVertexAttribArray((GLuint) loc);
    glVertexAttribPointer((GLuint) loc, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
    return vao;
}

static void read_px(int x, int y, unsigned char out[4])
{
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out);
}

int main()
{
    if(!zglCreateContext(160, 120)) return 2;
    GLuint prog = make_program();
    GLint color = glGetUniformLocation(prog, "uColor");
    GLint mvp = glGetUniformLocation(prog, "uMVP");
    float ident[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    glUniformMatrix4fv(mvp, 1, GL_FALSE, ident);

    GLuint left = make_vao(prog, -0.85f, -0.2f);
    GLuint right = make_vao(prog, 0.2f, 0.85f);

    glViewport(0, 0, 160, 120);
    glClearColor(0.05f, 0.06f, 0.09f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glBindVertexArray(left);
    glUniform4f(color, 1.0f, 0.15f, 0.15f, 1.0f);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glBindVertexArray(right);
    glUniform4f(color, 0.15f, 1.0f, 0.3f, 1.0f);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glBindVertexArray(left);
    glUniform4f(color, 0.2f, 0.4f, 1.0f, 1.0f);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    unsigned char left_px[4], right_px[4];
    read_px(40, 60, left_px);
    read_px(120, 60, right_px);

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    GLuint rb = 0;
    glGenRenderbuffers(1, &rb);
    glBindRenderbuffer(GL_RENDERBUFFER, rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, 64, 64);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rb);
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    GLint fbo_binding = 0, rb_binding = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo_binding);
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &rb_binding);

    glViewport(0, 0, 64, 64);
    glClearColor(0.1f, 0.12f, 0.5f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glBindVertexArray(left);
    glUniform4f(color, 1.0f, 0.9f, 0.15f, 1.0f);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    unsigned char fbo_px[4];
    read_px(16, 32, fbo_px);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, 160, 120);
    unsigned char default_px[4];
    read_px(40, 60, default_px);

    bool pass = status == GL_FRAMEBUFFER_COMPLETE
             && left_px[2] > 150 && left_px[0] < 90
             && right_px[1] > 150 && right_px[0] < 90
             && fbo_px[0] > 180 && fbo_px[1] > 160 && fbo_px[2] < 100
             && default_px[2] > 150
             && fbo_binding == (GLint) fbo && rb_binding == (GLint) rb;

    std::printf("%s zcat_gles status=%04x left=%u,%u,%u,%u right=%u,%u,%u,%u fbo=%u,%u,%u,%u default=%u,%u,%u,%u fboBinding=%d rbBinding=%d error=%04x\n",
                pass ? "PASS" : "FAIL",
                status,
                left_px[0], left_px[1], left_px[2], left_px[3],
                right_px[0], right_px[1], right_px[2], right_px[3],
                fbo_px[0], fbo_px[1], fbo_px[2], fbo_px[3],
                default_px[0], default_px[1], default_px[2], default_px[3],
                (int) fbo_binding, (int) rb_binding, glGetError());
    return pass ? 0 : 1;
}
