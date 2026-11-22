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
    /* ---- gl_FragDepth: late depth test must honour the shader-written value ---- */
    static const char *FD_VS =
        "attribute vec3 aPos;\n"
        "uniform float uZ;\n"
        "void main(){ gl_Position = vec4(aPos.xy, uZ, 1.0); }\n";
    static const char *FD_FS =
        "precision mediump float;\n"
        "uniform float uFD;\n"
        "uniform vec4 uColor;\n"
        "void main(){ gl_FragDepth = uFD; gl_FragColor = uColor; }\n";
    GLuint fdv = make_shader(GL_VERTEX_SHADER, FD_VS);
    GLuint fdf = make_shader(GL_FRAGMENT_SHADER, FD_FS);
    GLuint fdp = glCreateProgram();
    glAttachShader(fdp, fdv);
    glAttachShader(fdp, fdf);
    glLinkProgram(fdp);
    GLint fd_linked = 0;
    glGetProgramiv(fdp, GL_LINK_STATUS, &fd_linked);
    glUseProgram(fdp);
    GLint fd_z = glGetUniformLocation(fdp, "uZ");
    GLint fd_fd = glGetUniformLocation(fdp, "uFD");
    GLint fd_col = glGetUniformLocation(fdp, "uColor");

    GLuint full = 0;
    {
        glGenVertexArrays(1, &full);
        glBindVertexArray(full);
        GLuint buf = 0;
        glGenBuffers(1, &buf);
        glBindBuffer(GL_ARRAY_BUFFER, buf);
        float tri[9] = {-1.0f, -1.0f, 0.0f, 3.0f, -1.0f, 0.0f, -1.0f, 3.0f, 0.0f};
        glBufferData(GL_ARRAY_BUFFER, sizeof(tri), tri, GL_STATIC_DRAW);
        GLint loc = glGetAttribLocation(fdp, "aPos");
        glEnableVertexAttribArray((GLuint) loc);
        glVertexAttribPointer((GLuint) loc, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
    }

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    /* pass 1: far geometry (z=0.9) but shader writes gl_FragDepth=0.1 -> should store */
    glBindVertexArray(full);
    glUniform1f(fd_z, 0.9f);
    glUniform1f(fd_fd, 0.1f);
    glUniform4f(fd_col, 1.0f, 0.0f, 1.0f, 1.0f);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    /* pass 2: near geometry (z=-0.9) but shader writes gl_FragDepth=0.9 -> must be rejected */
    glUniform1f(fd_z, -0.9f);
    glUniform1f(fd_fd, 0.9f);
    glUniform4f(fd_col, 0.0f, 1.0f, 1.0f, 1.0f);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    unsigned char fd_px[4];
    read_px(80, 60, fd_px);
    glDisable(GL_DEPTH_TEST);

    /* ---- gl_PointSize + gl_PointCoord ---- */
    static const char *PT_VS =
        "attribute vec3 aPos;\n"
        "uniform float uSize;\n"
        "void main(){ gl_Position = vec4(aPos, 1.0); gl_PointSize = uSize; }\n";
    static const char *PT_FS =
        "precision mediump float;\n"
        "void main(){ gl_FragColor = vec4(gl_PointCoord.x, 0.0, gl_PointCoord.y, 1.0); }\n";
    GLuint ptv = make_shader(GL_VERTEX_SHADER, PT_VS);
    GLuint ptf = make_shader(GL_FRAGMENT_SHADER, PT_FS);
    GLuint ptp = glCreateProgram();
    glAttachShader(ptp, ptv);
    glAttachShader(ptp, ptf);
    glLinkProgram(ptp);
    glUseProgram(ptp);
    GLint pt_size = glGetUniformLocation(ptp, "uSize");

    GLuint ptvao = 0;
    {
        glGenVertexArrays(1, &ptvao);
        glBindVertexArray(ptvao);
        GLuint buf = 0;
        glGenBuffers(1, &buf);
        glBindBuffer(GL_ARRAY_BUFFER, buf);
        float one[3] = {0.0f, 0.0f, 0.0f};
        glBufferData(GL_ARRAY_BUFFER, sizeof(one), one, GL_STATIC_DRAW);
        GLint loc = glGetAttribLocation(ptp, "aPos");
        glEnableVertexAttribArray((GLuint) loc);
        glVertexAttribPointer((GLuint) loc, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
    }
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glBindVertexArray(ptvao);
    glUniform1f(pt_size, 16.0f);
    glDrawArrays(GL_POINTS, 0, 1);

    unsigned char pt_c[4], pt_e[4], pt_l[4], pt_t[4], pt_b[4];
    read_px(80, 60, pt_c);
    read_px(73, 60, pt_l);
    read_px(90, 60, pt_e);
    read_px(80, 55, pt_t);
    read_px(80, 65, pt_b);
    bool point_ok = pt_c[0] != 0 || pt_c[2] != 0;
    point_ok = point_ok && (pt_l[0] != 0 || pt_l[2] != 0);
    point_ok = point_ok && (pt_e[0] == 0 && pt_e[2] == 0);
    point_ok = point_ok && pt_t[2] != pt_b[2];

    bool pass = status == GL_FRAMEBUFFER_COMPLETE
             && left_px[2] > 150 && left_px[0] < 90
             && right_px[1] > 150 && right_px[0] < 90
             && fbo_px[0] > 180 && fbo_px[1] > 160 && fbo_px[2] < 100
             && default_px[2] > 150
             && fd_linked != 0
             && fd_px[0] > 150 && fd_px[1] < 90 && fd_px[2] > 150
             && point_ok
             && fbo_binding == (GLint) fbo && rb_binding == (GLint) rb;

    std::printf("%s zcat_gles status=%04x left=%u,%u,%u,%u right=%u,%u,%u,%u fbo=%u,%u,%u,%u default=%u,%u,%u,%u fboBinding=%d rbBinding=%d error=%04x\n",
                pass ? "PASS" : "FAIL",
                status,
                left_px[0], left_px[1], left_px[2], left_px[3],
                right_px[0], right_px[1], right_px[2], right_px[3],
                fbo_px[0], fbo_px[1], fbo_px[2], fbo_px[3],
                default_px[0], default_px[1], default_px[2], default_px[3],
                (int) fbo_binding, (int) rb_binding, glGetError());
    std::printf("fragdepth=%u,%u,%u,%u pointC=%u,%u,%u,%u pointLeft=%u,%u,%u,%u pointOut=%u,%u,%u,%u pointTop=%u,%u,%u,%u pointBot=%u,%u,%u,%u\n",
                fd_px[0], fd_px[1], fd_px[2], fd_px[3],
                pt_c[0], pt_c[1], pt_c[2], pt_c[3],
                pt_l[0], pt_l[1], pt_l[2], pt_l[3],
                pt_e[0], pt_e[1], pt_e[2], pt_e[3],
                pt_t[0], pt_t[1], pt_t[2], pt_t[3],
                pt_b[0], pt_b[1], pt_b[2], pt_b[3]);
    return pass ? 0 : 1;
}
