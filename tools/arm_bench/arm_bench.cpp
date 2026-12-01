// ARM/RV1106 smoke + micro benchmark for the glanceasy software GLES backend.
// 目的：在没有整套浏览器的情况下，验证 glanceasy 能在 ARMv7 + NEON 上编译、出图，
// 并给出「每片元 / 每 texel tap」的真实耗时，供桌面数据做交叉验证。
//
// Usage: arm_bench [mode] [frames]
// Smoke Clear + Read pixels for correctness check
// Tex full-screen quadrilateral + texture2D (trilineal mip) main cycle
// Flat Full Screen Quadrilateral + normalize/dot/power (no texture, spectrochromatic)
// 用法：arm_bench [mode] [frames]
// smoke  只清屏 + 读回像素做正确性检查
// tex    全屏四边形 + texture2D（三线性 mip）主循环
// flat   全屏四边形 + normalize/dot/pow（无纹理，测片元着色本体）
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <GLES2/gl2.h>
#include "glanceasy/glanceasy.h"

static double NowMs(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static GLuint Compile(GLenum type, const char* source) {
  GLuint shader = glCreateShader(type);
  glShaderSource(shader, 1, &source, NULL);
  glCompileShader(shader);
  GLint ok = 0;
  glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[2048];
    glGetShaderInfoLog(shader, (GLsizei)sizeof(log), NULL, log);
    fprintf(stderr, "[armbench] shader compile failed: %s\n", log);
    return 0;
  }
  return shader;
}

static GLuint Link(const char* vs_source, const char* fs_source) {
  GLuint vs = Compile(GL_VERTEX_SHADER, vs_source);
  GLuint fs = Compile(GL_FRAGMENT_SHADER, fs_source);
  if (!vs || !fs)
    return 0;
  GLuint program = glCreateProgram();
  glAttachShader(program, vs);
  glAttachShader(program, fs);
  glBindAttribLocation(program, 0, "a_pos");
  glBindAttribLocation(program, 1, "a_uv");
  glLinkProgram(program);
  GLint ok = 0;
  glGetProgramiv(program, GL_LINK_STATUS, &ok);
  if (!ok) {
    char log[2048];
    glGetProgramInfoLog(program, (GLsizei)sizeof(log), NULL, log);
    fprintf(stderr, "[armbench] link failed: %s\n", log);
    return 0;
  }
  return program;
}

static const char* kVertexShader =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_uv;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "  v_uv = a_uv * 3.0;\n"
    "  gl_Position = vec4(a_pos, 0.0, 1.0);\n"
    "}\n";

static const char* kTextureShader =
    "precision mediump float;\n"
    "uniform sampler2D u_tex;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "  vec4 c = texture2D(u_tex, v_uv);\n"
    "  vec3 n = normalize(vec3(c.r, c.g, 1.0));\n"
    "  float d = max(dot(n, vec3(0.5, 0.5, 0.5)), 0.0);\n"
    "  gl_FragColor = vec4(c.rgb * d, 1.0);\n"
    "}\n";

static const char* kWhiteShader =
    "precision mediump float;\n"
    "void main() {\n"
    "  gl_FragColor = vec4(0.5, 0.5, 0.0, 1.0);\n"
    "}\n";

static const char* kConstShader =
    "precision mediump float;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "  gl_FragColor = vec4(v_uv, 0.0, 1.0);\n"
    "}\n";

static const char* kFlatShader =
    "precision mediump float;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "  vec3 n = normalize(vec3(v_uv.x, v_uv.y, 1.0));\n"
    "  float d = max(dot(n, vec3(0.5, 0.5, 0.5)), 0.0);\n"
    "  float p = pow(d, 8.0);\n"
    "  gl_FragColor = vec4(n * d + vec3(p), 1.0);\n"
    "}\n";

static GLuint MakeTexture(int size, int mip) {
  const int texels = size * size;
  unsigned char* pixels = (unsigned char*)malloc((size_t)texels * 4);
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      const int i = (y * size + x) * 4;
      const int cell = ((x >> 5) + (y >> 5)) & 1;
      pixels[i + 0] = (unsigned char)((x * 255) / (size - 1));
      pixels[i + 1] = (unsigned char)((y * 255) / (size - 1));
      pixels[i + 2] = (unsigned char)(cell ? 220 : 40);
      pixels[i + 3] = 255;
    }
  }
  GLuint texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA,
               GL_UNSIGNED_BYTE, pixels);
  free(pixels);
  int has_mip = 0;
  if (mip) {
    glGenerateMipmap(GL_TEXTURE_2D);
    has_mip = glGetError() == GL_NO_ERROR;
  }
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                  has_mip ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
  return texture;
}

int main(int argc, char** argv) {
  const char* mode = argc > 1 ? argv[1] : "tex";
  const int frames = argc > 2 ? atoi(argv[2]) : 30;
  const int width = argc > 4 ? atoi(argv[4]) : 480;
  const int height = argc > 5 ? atoi(argv[5]) : 480;

  GlanceasyContext* context = glanceasyCreateContextHandle(width, height);
  if (!context) {
    fprintf(stderr, "[armbench] context creation failed\n");
    return 1;
  }
  glanceasyMakeCurrent(context);
  printf("[armbench] mode=%s frames=%d size=%dx%d\n", mode, frames, width, height);

  if (strcmp(mode, "smoke") == 0) {
    glViewport(0, 0, width, height);
    glClearColor(0.2f, 0.4f, 0.6f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    int w = 0, h = 0;
    const unsigned char* pixels = glanceasyGetPixels(&w, &h);
    int ok = pixels != NULL && w == width && h == height;
    if (ok) {
      const unsigned char* p = pixels + ((size_t)(h / 2) * w + w / 2) * 4;
      printf("[armbench] center=%u,%u,%u,%u\n", p[0], p[1], p[2], p[3]);
    }
    printf("[armbench] smoke=%s\n", ok ? "ok" : "fail");
    glanceasyDestroyContextHandle(context);
    return ok ? 0 : 2;
  }

  const int textured = strcmp(mode, "flat") != 0 && strcmp(mode, "const") != 0 &&
                       strcmp(mode, "white") != 0;
  const char* fs = textured ? kTextureShader
                            : (strcmp(mode, "const") == 0 ? kConstShader
                                                          : (strcmp(mode, "white") == 0 ? kWhiteShader
                                                                                        : kFlatShader));
  GLuint program = Link(kVertexShader, fs);
  if (!program) {
    glanceasyDestroyContextHandle(context);
    return 3;
  }
  GLuint texture = textured ? MakeTexture(1024, 1) : 0;
  glUseProgram(program);
  if (textured)
    glUniform1i(glGetUniformLocation(program, "u_tex"), 0);

  const float quad[] = {-1.0f, -1.0f, 0.0f, 0.0f, 1.0f, -1.0f, 1.0f, 0.0f,
                        -1.0f, 1.0f,  0.0f, 1.0f, 1.0f, 1.0f,  1.0f, 1.0f};
  GLuint buffer = 0;
  glGenBuffers(1, &buffer);
  glBindBuffer(GL_ARRAY_BUFFER, buffer);
  glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)sizeof(quad), quad, GL_STATIC_DRAW);
  glEnableVertexAttribArray(0);
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                        (void*)(2 * sizeof(float)));
  glViewport(0, 0, width, height);

  GlanceasyStats stats;
  glanceasyResetStats();
  const double start = NowMs();
  for (int frame = 0; frame < frames; ++frame) {
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    // Trigger flush, consistent with host side
    // 触发 flush，与宿主侧一致
    glanceasyGetStats(&stats);
  }
  const double elapsed = NowMs() - start;
  glanceasyGetStats(&stats);

  int w = 0, h = 0;
  const unsigned char* pixels = glanceasyGetPixels(&w, &h);
  unsigned long long checksum = 0;
  if (pixels && w > 0 && h > 0) {
    for (int y = 0; y < h; y += 16)
      for (int x = 0; x < w; x += 16) {
        const unsigned char* p = pixels + ((size_t)y * w + x) * 4;
        checksum += (unsigned long long)p[0] + p[1] * 3 + p[2] * 7;
      }
  }
  printf("[armbench] total_ms=%.1f per_frame_ms=%.2f fragments=%llu "
         "written=%llu draws=%llu checksum=%llu\n",
         elapsed, elapsed / frames,
         (unsigned long long)stats.fragments_shaded,
         (unsigned long long)stats.fragments_written,
         (unsigned long long)stats.draw_calls, checksum);

  GlanceasyJitStats jit;
  memset(&jit, 0, sizeof(jit));
  {
    glanceasyGetJitStats(&jit);
    const double per = frames > 0 ? (double)frames : 1.0;
    printf("[armbench] jit compiled=%llu fallback=%llu dispatches=%llu tex=%.2fms builtin=%.2fms\n",
           (unsigned long long)jit.stages_compiled,
           (unsigned long long)jit.fallback_stages,
           (unsigned long long)jit.dispatches,
           (double)jit.texture_ns / 1e6 / per, (double)jit.builtin_ns / 1e6 / per);
  }

  // Optional: Write the last frame in PPM for desktop/boardend pixel matching.
  // 可选：把最后一帧写成 PPM，供桌面/板端做逐像素比对。
  if (argc > 3 && pixels && w > 0 && h > 0) {
    FILE* fp = fopen(argv[3], "wb");
    if (fp) {
      fprintf(fp, "P6\n%d %d\n255\n", w, h);
      for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
          const unsigned char* p = pixels + ((size_t)y * w + x) * 4;
          fwrite(p, 1, 3, fp);
        }
      fclose(fp);
      printf("[armbench] dump=%s\n", argv[3]);
    }
  }

  glanceasyDestroyContextHandle(context);
  return 0;
}
