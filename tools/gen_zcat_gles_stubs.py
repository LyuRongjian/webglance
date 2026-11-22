#!/usr/bin/env python3
"""Generate src/zcat/gles_stubs.inc from the Khronos GLES3 gl32.h prototypes.

Core entry points are implemented by hand in src/zcat/gles_zcat.cpp; this script
only emits the remaining placeholders so the library exports every GLES entry.
"""
import re
import pathlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
HEADER = ROOT / "src" / "zcat" / "GLES3" / "gl32.h"
OUTPUT = ROOT / "src" / "zcat" / "gles_stubs.inc"

CORE = set("""
glActiveTexture glAttachShader glBindAttribLocation glBindBuffer glBindFramebuffer
glBindRenderbuffer glBindTexture glBlendColor glBlendEquation glBlendEquationSeparate
glBlendFunc glBlendFuncSeparate glBufferData glBufferSubData glCheckFramebufferStatus
glClear glClearColor glClearDepthf glClearStencil glColorMask glCompileShader
glCreateProgram glCreateShader glCullFace glFrontFace glDeleteBuffers glDeleteFramebuffers
glDeleteProgram glDeleteRenderbuffers glDeleteShader glDeleteTextures glDepthFunc
glDepthMask glDisable glDisableVertexAttribArray glDrawArrays glDrawElements glEnable
glEnableVertexAttribArray glFinish glFlush glFramebufferRenderbuffer glFramebufferTexture2D
glGenBuffers glGenFramebuffers glGenRenderbuffers glGenTextures glGetAttribLocation
glGetError glGetFloatv glGetIntegerv glGetProgramiv glGetProgramInfoLog glGetShaderiv
glGetShaderInfoLog glGetString glGetUniformLocation glLinkProgram glReadPixels
glGetBooleanv glGetStringi
glRenderbufferStorage glScissor glShaderSource glTexImage2D glTexParameteri
glTexSubImage2D glUniform1f glUniform1i glUniform2f glUniform3f glUniform4f
glUniformMatrix4fv glUseProgram glVertexAttribPointer glViewport
glBindVertexArray glDeleteVertexArrays glGenVertexArrays
glDrawArraysInstanced glDrawElementsInstanced glVertexAttribDivisor
glTexStorage2D glDrawBuffers glReadBuffer glBlitFramebuffer
glClearBufferfv glClearBufferiv glClearBufferuiv glClearBufferfi
glGetTexParameteriv glGetRenderbufferParameteriv glGetFramebufferAttachmentParameteriv
glGetTexLevelParameteriv glGetTexLevelParameterfv
glGetActiveAttrib glGetActiveUniform
glDetachShader glIsBuffer glIsFramebuffer glIsProgram glIsRenderbuffer glIsShader
glIsTexture glIsVertexArray glGetAttachedShaders
glGenerateMipmap glGetShaderSource glTexParameteriv glUniform4fv
glRenderbufferStorageMultisample glGetBufferParameteriv glGetVertexAttribiv
glGetVertexAttribPointerv glIsEnabled glGetUniformfv glGetUniformiv
""".split())

PATTERN = re.compile(r"^GL_APICALL\s+(.*?)\s*GL_APIENTRY\s+(gl\w+)\s*\((.*)\);$")

def main() -> None:
    lines = HEADER.read_text(encoding="utf-8", errors="ignore").splitlines()
    out = []
    for line in lines:
        match = PATTERN.match(line.strip())
        if not match:
            continue
        ret, name, args = match.group(1).strip(), match.group(2), match.group(3).strip()
        if name in CORE:
            continue
        args = args or "void"
        body = "    (void) 0;" if ret == "void" else "    return 0;"
        out.append(f"GL_APICALL {ret} GL_APIENTRY {name}({args})\n{{\n{body}\n}}\n")
    OUTPUT.write_text("\n".join(out), encoding="utf-8", newline="\n")
    print(f"wrote {len(out)} stubs to {OUTPUT}")

if __name__ == "__main__":
    main()
