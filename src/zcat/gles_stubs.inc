GL_APICALL void GL_APIENTRY glCompressedTexImage2D(GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLint border, GLsizei imageSize, const void *data)
{
    set_error(GL_INVALID_ENUM);
}

GL_APICALL void GL_APIENTRY glCompressedTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLsizei imageSize, const void *data)
{
    set_error(GL_INVALID_ENUM);
}

GL_APICALL void GL_APIENTRY glCompressedTexImage3D(GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLsizei imageSize, const void *data)
{
    set_error(GL_INVALID_ENUM);
}

GL_APICALL void GL_APIENTRY glCompressedTexSubImage3D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLsizei imageSize, const void *data)
{
    set_error(GL_INVALID_ENUM);
}

GL_APICALL void GL_APIENTRY glBeginTransformFeedback(GLenum primitiveMode)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glEndTransformFeedback(void)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glTransformFeedbackVaryings(GLuint program, GLsizei count, const GLchar *const*varyings, GLenum bufferMode)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glGetTransformFeedbackVarying(GLuint program, GLuint index, GLsizei bufSize, GLsizei *length, GLsizei *size, GLenum *type, GLchar *name)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glBindTransformFeedback(GLenum target, GLuint id)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glDeleteTransformFeedbacks(GLsizei n, const GLuint *ids)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glGenTransformFeedbacks(GLsizei n, GLuint *ids)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL GLboolean GL_APIENTRY glIsTransformFeedback(GLuint id)
{
    return 0;
}

GL_APICALL void GL_APIENTRY glPauseTransformFeedback(void)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glResumeTransformFeedback(void)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glDispatchCompute(GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glDispatchComputeIndirect(GLintptr indirect)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glGetProgramInterfaceiv(GLuint program, GLenum programInterface, GLenum pname, GLint *params)
{
    (void) 0;
}

GL_APICALL GLuint GL_APIENTRY glGetProgramResourceIndex(GLuint program, GLenum programInterface, const GLchar *name)
{
    return 0;
}

GL_APICALL void GL_APIENTRY glGetProgramResourceName(GLuint program, GLenum programInterface, GLuint index, GLsizei bufSize, GLsizei *length, GLchar *name)
{
    (void) 0;
}

GL_APICALL void GL_APIENTRY glGetProgramResourceiv(GLuint program, GLenum programInterface, GLuint index, GLsizei propCount, const GLenum *props, GLsizei count, GLsizei *length, GLint *params)
{
    (void) 0;
}

GL_APICALL GLint GL_APIENTRY glGetProgramResourceLocation(GLuint program, GLenum programInterface, const GLchar *name)
{
    return 0;
}

GL_APICALL void GL_APIENTRY glUseProgramStages(GLuint pipeline, GLbitfield stages, GLuint program)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glActiveShaderProgram(GLuint pipeline, GLuint program)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glBindProgramPipeline(GLuint pipeline)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glDeleteProgramPipelines(GLsizei n, const GLuint *pipelines)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glGenProgramPipelines(GLsizei n, GLuint *pipelines)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL GLboolean GL_APIENTRY glIsProgramPipeline(GLuint pipeline)
{
    return 0;
}

GL_APICALL void GL_APIENTRY glGetProgramPipelineiv(GLuint pipeline, GLenum pname, GLint *params)
{
    (void) 0;
}

GL_APICALL void GL_APIENTRY glValidateProgramPipeline(GLuint pipeline)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glGetProgramPipelineInfoLog(GLuint pipeline, GLsizei bufSize, GLsizei *length, GLchar *infoLog)
{
    (void) 0;
}

GL_APICALL void GL_APIENTRY glBindImageTexture(GLuint unit, GLuint texture, GLint level, GLboolean layered, GLint layer, GLenum access, GLenum format)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glMemoryBarrier(GLbitfield barriers)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glMemoryBarrierByRegion(GLbitfield barriers)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glBlendBarrier(void)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glCopyImageSubData(GLuint srcName, GLenum srcTarget, GLint srcLevel, GLint srcX, GLint srcY, GLint srcZ, GLuint dstName, GLenum dstTarget, GLint dstLevel, GLint dstX, GLint dstY, GLint dstZ, GLsizei srcWidth, GLsizei srcHeight, GLsizei srcDepth)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glDebugMessageControl(GLenum source, GLenum type, GLenum severity, GLsizei count, const GLuint *ids, GLboolean enabled)
{
    (void) 0;
}

GL_APICALL void GL_APIENTRY glDebugMessageInsert(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length, const GLchar *buf)
{
    (void) 0;
}

GL_APICALL void GL_APIENTRY glDebugMessageCallback(GLDEBUGPROC callback, const void *userParam)
{
    (void) 0;
}

GL_APICALL GLuint GL_APIENTRY glGetDebugMessageLog(GLuint count, GLsizei bufSize, GLenum *sources, GLenum *types, GLuint *ids, GLenum *severities, GLsizei *lengths, GLchar *messageLog)
{
    return 0;
}

GL_APICALL void GL_APIENTRY glPushDebugGroup(GLenum source, GLuint id, GLsizei length, const GLchar *message)
{
    (void) 0;
}

GL_APICALL void GL_APIENTRY glPopDebugGroup(void)
{
    (void) 0;
}

GL_APICALL void GL_APIENTRY glObjectLabel(GLenum identifier, GLuint name, GLsizei length, const GLchar *label)
{
    (void) 0;
}

GL_APICALL void GL_APIENTRY glGetObjectLabel(GLenum identifier, GLuint name, GLsizei bufSize, GLsizei *length, GLchar *label)
{
    (void) 0;
}

GL_APICALL void GL_APIENTRY glObjectPtrLabel(const void *ptr, GLsizei length, const GLchar *label)
{
    (void) 0;
}

GL_APICALL void GL_APIENTRY glGetObjectPtrLabel(const void *ptr, GLsizei bufSize, GLsizei *length, GLchar *label)
{
    (void) 0;
}

GL_APICALL void GL_APIENTRY glPrimitiveBoundingBox(GLfloat minX, GLfloat minY, GLfloat minZ, GLfloat minW, GLfloat maxX, GLfloat maxY, GLfloat maxZ, GLfloat maxW)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glTexBuffer(GLenum target, GLenum internalformat, GLuint buffer)
{
    set_error(GL_INVALID_OPERATION);
}

GL_APICALL void GL_APIENTRY glTexBufferRange(GLenum target, GLenum internalformat, GLuint buffer, GLintptr offset, GLsizeiptr size)
{
    set_error(GL_INVALID_OPERATION);
}
