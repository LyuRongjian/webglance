/*
 * GLES 3.2 语义探针：逐项验证"入口不只是符号、而是有 ES3 语义"。
 * 直接链接 libzcat_gles.a，不经过宿主，可在 Windows 上一条命令跑完。
 *
 * 覆盖：版本/查询、固定状态与索引态、UBO 绑定与 block 元信息、查询对象、
 *       fence 同步、缓冲区映射与拷贝、range/baseVertex 绘制、3D 贴图存储、
 *       uniform 全形态与 ProgramUniform、精度表、间接绘制。
 */
#include "zcat/gles_zcat.h"

#include <cstdio>
#include <cstring>
#include <vector>

static int g_pass = 0, g_fail = 0;
static void chk(const char *name, bool ok, const char *detail = "")
{
    std::printf("%s %-30s %s\n", ok ? "PASS" : "FAIL", name, detail);
    if(ok) ++g_pass; else ++g_fail;
}

static GLuint make_shader(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    return s;
}

static GLuint make_program(const char *vs_src, const char *fs_src)
{
    GLuint vs = make_shader(GL_VERTEX_SHADER, vs_src);
    GLuint fs = make_shader(GL_FRAGMENT_SHADER, fs_src);
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    GLint linked = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &linked);
    if(!linked) std::printf("   [link failed program=%u]\n", p);
    return p;
}

static void read_px(int x, int y, unsigned char out[4])
{
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out);
}

int main()
{
    if(!zglCreateContext(128, 128)) { std::printf("FAIL context\n"); return 2; }

    /* ---------- 1) 版本与查询 ---------- */
    const char *ver = (const char *) glGetString(GL_VERSION);
    const char *glsl = (const char *) glGetString(GL_SHADING_LANGUAGE_VERSION);
    chk("version string", ver && std::strstr(ver, "3.2") && glsl && std::strstr(glsl, "3.20"), ver ? ver : "(null)");
    GLint major = 0, minor = 0, max_tex = 0, max3d = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_tex);
    glGetIntegerv(GL_MAX_3D_TEXTURE_SIZE, &max3d);
    chk("major/minor/limits", major == 3 && minor == 2 && max_tex == 4096 && max3d == 2048);

    /* ---------- 2) 固定状态与索引态 ---------- */
    glDepthRangef(0.0f, 1.0f);
    glLineWidth(2.0f);
    glPolygonOffset(1.0f, 2.0f);
    glStencilFunc(GL_ALWAYS, 1, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glStencilMask(0xFF);
    glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glSampleCoverage(1.0f, GL_FALSE);
    chk("state setters clean", glGetError() == GL_NO_ERROR);
    glEnablei(GL_BLEND, 1);
    chk("indexed enable rejects 1", glGetError() == GL_INVALID_VALUE);

    /* ---------- 3) 绘制基础：程序/VAO/索引 ---------- */
    GLuint prog = make_program(
        "attribute vec3 aPos; uniform mat4 uMVP; void main(){ gl_Position = uMVP * vec4(aPos,1.0); }",
        "precision mediump float; uniform vec4 uColor; void main(){ gl_FragColor = uColor; }");
    GLint uColor = glGetUniformLocation(prog, "uColor");
    GLint uMVP = glGetUniformLocation(prog, "uMVP");
    float ident[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    glUseProgram(prog);
    glUniformMatrix4fv(uMVP, 1, GL_FALSE, ident);
    chk("program + uniforms", uColor >= 0 && uMVP >= 0 && glGetError() == GL_NO_ERROR);

    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    GLuint vbo = 0, ibo = 0;
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    float verts[9] = {-0.9f, -0.9f, 0.0f,  0.9f, -0.9f, 0.0f,  0.0f, 0.9f, 0.0f};
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    GLint aPos = glGetAttribLocation(prog, "aPos");
    glEnableVertexAttribArray((GLuint) aPos);
    glVertexAttribPointer((GLuint) aPos, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
    glGenBuffers(1, &ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
    unsigned short idx[3] = {0, 1, 2};
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(idx), idx, GL_STATIC_DRAW);

    glViewport(0, 0, 128, 128);
    glClearColor(0.02f, 0.03f, 0.06f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glUniform4f(uColor, 0.1f, 0.9f, 0.2f, 1.0f);

    /* ---------- 4) 查询对象 ---------- */
    GLuint q = 0;
    glGenQueries(1, &q);
    glBeginQuery(GL_ANY_SAMPLES_PASSED, q);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glEndQuery(GL_ANY_SAMPLES_PASSED);
    GLuint res = 0;
    glGetQueryObjectuiv(q, GL_QUERY_RESULT, &res);
    unsigned char px[4];
    read_px(64, 64, px);
    chk("query any-samples", glIsQuery(q) && res == 1 && px[1] > 100, "");
    glDeleteQueries(1, &q);
    chk("query delete", glIsQuery(q) == GL_FALSE);

    /* ---------- 5) fence 同步 ---------- */
    GLsync sync = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    GLint sync_status = 0;
    glGetSynciv(sync, GL_SYNC_STATUS, 1, nullptr, &sync_status);
    GLenum wait = glClientWaitSync(sync, GL_SYNC_FLUSH_COMMANDS_BIT, 0);
    chk("fence sync", sync != nullptr && glIsSync(sync) == GL_TRUE &&
                     wait == GL_ALREADY_SIGNALED && sync_status == GL_SIGNALED);
    glDeleteSync(sync);
    chk("fence delete", glIsSync(sync) == GL_FALSE);

    /* ---------- 6) UBO 绑定 + block 元信息 ---------- */
    GLuint ubuf = 0;
    glGenBuffers(1, &ubuf);
    glBindBuffer(GL_UNIFORM_BUFFER, ubuf);
    glBufferData(GL_UNIFORM_BUFFER, 256, nullptr, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, ubuf);
    GLint ubind = 0, ubind_index = 0;
    glGetIntegerv(GL_UNIFORM_BUFFER_BINDING, &ubind);
    glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, 0, &ubind_index);
    {
        char d[128];
        std::snprintf(d, sizeof(d), "buf=%u integerv=%d index_v=%d err=%04x", ubuf, ubind, ubind_index, glGetError());
        chk("ubo binding query", ubind == (GLint) ubuf && ubind_index == (GLint) ubuf, d);
    }

    GLuint progb = make_program(
        "#version 300 es\nuniform Matrices { mat4 mvp; };\nin vec3 aPos; void main(){ gl_Position = mvp * vec4(aPos,1.0); }",
        "#version 300 es\nprecision mediump float;\nout vec4 o; void main(){ o = vec4(1.0,0.0,0.0,1.0); }");
    GLuint block = glGetUniformBlockIndex(progb, "Matrices");
    glUniformBlockBinding(progb, block, 3);
    GLint block_binding = -1, block_name_len = 0;
    char block_name[64] = {0};
    glGetActiveUniformBlockiv(progb, block, GL_UNIFORM_BLOCK_BINDING, &block_binding);
    glGetActiveUniformBlockName(progb, block, sizeof(block_name), &block_name_len, block_name);
    chk("uniform block index/binding", block != GL_INVALID_INDEX && block == 0 && block_binding == 3 &&
                                       std::strcmp(block_name, "Matrices") == 0, block_name);

    /* ---------- 7) 缓冲区映射 / 拷贝 ---------- */
    GLuint mbuf = 0;
    glGenBuffers(1, &mbuf);
    glBindBuffer(GL_ARRAY_BUFFER, mbuf);
    glBufferData(GL_ARRAY_BUFFER, 64, nullptr, GL_DYNAMIC_DRAW);
    void *ptr = glMapBufferRange(GL_ARRAY_BUFFER, 0, 64, GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT);
    bool mapped = ptr != nullptr;
    if(ptr) std::memset(ptr, 0xAB, 64);
    GLboolean unmapped = glUnmapBuffer(GL_ARRAY_BUFFER);
    void *rptr = glMapBufferRange(GL_ARRAY_BUFFER, 0, 64, GL_MAP_READ_BIT);
    bool content_ok = rptr && ((unsigned char *) rptr)[0] == 0xAB && ((unsigned char *) rptr)[63] == 0xAB;
    if(rptr) glUnmapBuffer(GL_ARRAY_BUFFER);
    GLint64 bsize = 0;
    glGetBufferParameteri64v(GL_ARRAY_BUFFER, GL_BUFFER_SIZE, &bsize);
    chk("map / unmap / param64", mapped && unmapped == GL_TRUE && content_ok && bsize == 64);

    GLuint sbuf = 0, dbuf = 0;
    glGenBuffers(1, &sbuf);
    glGenBuffers(1, &dbuf);
    unsigned char src_data[32];
    for(int i = 0; i < 32; ++i) src_data[i] = (unsigned char) (i + 1);
    glBindBuffer(GL_ARRAY_BUFFER, sbuf);
    glBufferData(GL_ARRAY_BUFFER, 32, src_data, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, dbuf);
    glBufferData(GL_ARRAY_BUFFER, 32, nullptr, GL_STATIC_DRAW);
    glBindBuffer(GL_COPY_READ_BUFFER, sbuf);
    glBindBuffer(GL_COPY_WRITE_BUFFER, dbuf);
    glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0, 8, 16);
    glBindBuffer(GL_ARRAY_BUFFER, dbuf);
    void *dp = glMapBufferRange(GL_ARRAY_BUFFER, 0, 32, GL_MAP_READ_BIT);
    int cb8 = dp ? ((unsigned char *) dp)[8] : -1;
    int cb23 = dp ? ((unsigned char *) dp)[23] : -1;
    int cb7 = dp ? ((unsigned char *) dp)[7] : -1;
    bool copy_ok = dp && cb8 == 1 && cb23 == 16 && cb7 == 0;
    GLenum cerr = glGetError();
    if(dp) glUnmapBuffer(GL_ARRAY_BUFFER);
    {
        char d[128];
        std::snprintf(d, sizeof(d), "mapped=%d b8=%d b23=%d b7=%d err=%04x", (int) (dp != nullptr), cb8, cb23, cb7, cerr);
        chk("copy buffer sub data", copy_ok && cerr == GL_NO_ERROR, d);
    }

    /* ---------- 8) range / baseVertex 绘制 ---------- */
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
    glClear(GL_COLOR_BUFFER_BIT);
    glUniform4f(uColor, 0.9f, 0.2f, 0.8f, 1.0f);
    glDrawRangeElements(GL_TRIANGLES, 0, 2, 3, GL_UNSIGNED_SHORT, nullptr);
    read_px(64, 64, px);
    bool range_ok = glGetError() == GL_NO_ERROR && px[0] > 150 && px[2] > 150;
    glClear(GL_COLOR_BUFFER_BIT);
    glUniform4f(uColor, 0.2f, 0.5f, 0.9f, 1.0f);
    glDrawElementsBaseVertex(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, nullptr, 0);
    read_px(64, 64, px);
    {
        char d[128];
        std::snprintf(d, sizeof(d), "range_ok=%d px=%u,%u,%u,%u err=%04x", (int) range_ok, px[0], px[1], px[2], px[3], glGetError());
        chk("drawRangeElements / baseVertex", range_ok && px[2] > 150 && px[0] < 120, d);
    }

    /* ---------- 9) 间接绘制 ---------- */
    GLuint ibuf = 0;
    glGenBuffers(1, &ibuf);
    glBindBuffer(GL_ARRAY_BUFFER, ibuf);
    unsigned int indirect[4] = {3, 1, 0, 0};
    glBufferData(GL_ARRAY_BUFFER, sizeof(indirect), indirect, GL_STATIC_DRAW);
    glBindVertexArray(vao);
    glClear(GL_COLOR_BUFFER_BIT);
    glUniform4f(uColor, 0.95f, 0.85f, 0.1f, 1.0f);
    glDrawArraysIndirect(GL_TRIANGLES, nullptr);
    read_px(64, 64, px);
    {
        char d[128];
        std::snprintf(d, sizeof(d), "px=%u,%u,%u,%u err=%04x", px[0], px[1], px[2], px[3], glGetError());
        chk("drawArraysIndirect", px[0] > 150 && px[1] > 120, d);
    }

    /* ---------- 10) 3D 贴图 ---------- */
    GLuint tex3d = 0;
    glGenTextures(1, &tex3d);
    glBindTexture(GL_TEXTURE_3D, tex3d);
    glTexStorage3D(GL_TEXTURE_3D, 1, GL_RGBA8, 8, 8, 8);
    GLint depth_alloc = 0;
    GLint q3d = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_3D, &q3d);
    std::vector<unsigned char> slice(8 * 8 * 4, 0x40);
    glTexSubImage3D(GL_TEXTURE_3D, 0, 0, 0, 3, 8, 8, 1, GL_RGBA, GL_UNSIGNED_BYTE, slice.data());
    {
        char d[128];
        std::snprintf(d, sizeof(d), "tex=%u binding3d=%d err=%04x", tex3d, q3d, glGetError());
        chk("3d texture storage", q3d == (GLint) tex3d, d);
    }
    glBindTexture(GL_TEXTURE_2D, 0);

    /* ---------- 11) uniform 全形态 ---------- */
    float col[4] = {0.3f, 0.6f, 0.9f, 1.0f};
    glUniform4fv(uColor, 1, col);
    float got[4] = {0, 0, 0, 0};
    glGetUniformfv(prog, uColor, got);
    bool u4 = std::memcmp(got, col, sizeof(col)) == 0;
    glProgramUniformMatrix4fv(prog, uMVP, 1, GL_FALSE, ident);
    float m[16];
    glGetUniformfv(prog, uMVP, m);
    {
        char d[160];
        std::snprintf(d, sizeof(d), "got=%g,%g,%g,%g err=%04x", got[0], got[1], got[2], got[3], glGetError());
        chk("uniform4fv / programUniformMatrix4fv", u4, d);
    }

    /* ---------- 12) 精度表 / 64 位查询 ---------- */
    GLint range = 0, prec = 0;
    glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_HIGH_FLOAT, &range, &prec);
    GLint64 max_tex64 = 0;
    glGetInteger64v(GL_MAX_TEXTURE_SIZE, &max_tex64);
    chk("precision + int64 getter", range == 127 && prec == 23 && max_tex64 == 4096);

    /* ---------- 13) glCreateShaderProgramv ---------- */
    static const char *fs_src =
        "#version 300 es\nprecision mediump float;\nout vec4 o; void main(){ o = vec4(0.0,1.0,0.0,1.0); }";
    GLuint sp = glCreateShaderProgramv(GL_FRAGMENT_SHADER, 1, &fs_src);
    GLint slinked = 0;
    glGetProgramiv(sp, GL_LINK_STATUS, &slinked);
    {
        char d[128];
        std::snprintf(d, sizeof(d), "sp=%u linked=%d err=%04x", sp, slinked, glGetError());
        chk("createShaderProgramv", sp != 0 && slinked != 0, d);
    }

    /* ---------- 14) 常量顶点属性 ---------- */
    glVertexAttrib4f(6, 1.0f, 2.0f, 3.0f, 4.0f);
    GLfloat cur[4] = {9, 9, 9, 9};
    glGetVertexAttribfv(6, GL_CURRENT_VERTEX_ATTRIB, cur);
    bool c4 = cur[0] == 1.0f && cur[1] == 2.0f && cur[2] == 3.0f && cur[3] == 4.0f;
    glVertexAttribI4i(7, 5, 6, 7, 8);
    GLfloat curi[4] = {9, 9, 9, 9};
    glGetVertexAttribfv(7, GL_CURRENT_VERTEX_ATTRIB, curi);
    {
        char d[160];
        std::snprintf(d, sizeof(d), "f=%g,%g,%g,%g i=%g,%g,%g,%g err=%04x", cur[0], cur[1], cur[2], cur[3],
                      curi[0], curi[1], curi[2], curi[3], glGetError());
        chk("constant vertex attrib", c4 && curi[0] == 5.0f && curi[3] == 8.0f, d);
    }

    /* ---------- 15) 采样器对象 ---------- */
    GLuint smp[2] = {0, 0};
    glGenSamplers(2, smp);
    glBindSampler(3, smp[0]);
    glSamplerParameteri(smp[0], GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glSamplerParameteri(smp[0], GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(smp[0], GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(smp[0], GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    GLint vip = 0, vmf = 0, vws = 0;
    glGetSamplerParameteriv(smp[0], GL_TEXTURE_MIN_FILTER, &vip);
    glGetSamplerParameteriv(smp[0], GL_TEXTURE_MAG_FILTER, &vmf);
    glGetSamplerParameteriv(smp[0], GL_TEXTURE_WRAP_S, &vws);
    bool samp_ok = smp[0] != 0 && smp[1] != 0 && glIsSampler(smp[0]) &&
                   vip == GL_NEAREST && vmf == GL_LINEAR && vws == GL_CLAMP_TO_EDGE;
    {
        char d[160];
        std::snprintf(d, sizeof(d), "id=%u,%u min=%04x mag=%04x wrap=%04x err=%04x",
                      smp[0], smp[1], vip, vmf, vws, glGetError());
        chk("sampler objects", samp_ok, d);
    }

    /* ---------- 16) copyTexImage2D ---------- */
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glClearColor(0.0f, 0.0f, 1.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    GLuint ctex = 0;
    glGenTextures(1, &ctex);
    glBindTexture(GL_TEXTURE_2D, ctex);
    glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 10, 10, 8, 8, 0);
    GLint cw = 0, ch = 0;
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &cw);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &ch);
    {
        char d[128];
        std::snprintf(d, sizeof(d), "tex=%u w=%d h=%d err=%04x", ctex, cw, ch, glGetError());
        chk("copyTexImage2D", ctex != 0 && cw == 8 && ch == 8, d);
    }
    glBindTexture(GL_TEXTURE_2D, 0);

    /* ---------- 17) getFragDataLocation / programParameteri ---------- */
    GLint loc_o = glGetFragDataLocation(sp, "o");
    GLint loc_bad = glGetFragDataLocation(sp, "nope");
    glProgramParameteri(prog, GL_PROGRAM_SEPARABLE, GL_TRUE);
    GLint sep = 0;
    glGetProgramiv(prog, GL_PROGRAM_SEPARABLE, &sep);
    {
        char d[128];
        std::snprintf(d, sizeof(d), "loc(o)=%d loc(nope)=%d sep=%d err=%04x", loc_o, loc_bad, sep, glGetError());
        chk("fragDataLocation + separable", loc_o == 0 && loc_bad == -1 && sep == 1, d);
    }

    /* ---------- 18) readnPixels / getnUniform ---------- */
    unsigned char rpx[4] = {0, 0, 0, 0};
    glReadnPixels(60, 60, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, 4, rpx);
    GLsizei ulen = 99;
    float un[4] = {0, 0, 0, 0};
    glGetnUniformfv(prog, uColor, 16, un);
    glGetUniformfv(prog, uColor, un); /* 与 getn 版对照 */
    {
        char d[160];
        std::snprintf(d, sizeof(d), "px=%u,%u,%u blue=%d u=%g,%g,%g,%g len=%d err=%04x",
                      rpx[0], rpx[1], rpx[2], (rpx[2] > 200 && rpx[0] < 40), un[0], un[1], un[2], un[3],
                      (int) ulen, glGetError());
        chk("readnPixels + getnUniformfv", rpx[2] > 200 && un[0] > 0.29f && un[0] < 0.31f, d);
    }

    /* ---------- 19) sampler 整数形态 / 多样本位置 ---------- */
    {
        GLint wrap_t = GL_CLAMP_TO_EDGE;
        glSamplerParameterIiv(smp[1], GL_TEXTURE_WRAP_T, &wrap_t);
        GLuint got_wt = 0;
        glGetSamplerParameterIuiv(smp[1], GL_TEXTURE_WRAP_T, &got_wt);
        GLfloat spos[2] = {9.0f, 9.0f};
        glGetMultisamplefv(GL_SAMPLE_POSITION, 0, spos);
        char d[128];
        std::snprintf(d, sizeof(d), "wrapT=%u spos=%g,%g err=%04x", got_wt, spos[0], spos[1], glGetError());
        chk("sampler Iiv + multisamplefv", got_wt == GL_CLAMP_TO_EDGE && spos[0] == 0.0f && spos[1] == 0.0f, d);
    }

    std::printf("\n== zcat_gles32_probe: pass=%d fail=%d error=%04x ==\n", g_pass, g_fail, glGetError());
    return g_fail == 0 ? 0 : 1;
}
