/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: the small part of Android that the NexoVR headset app uses, on SteamOS. Based on NexoVR by LPZ. */
/* The app draws with OpenGL ES; SteamVR on the Frame takes desktop OpenGL over EGL. Same calls, three differences:
 * the shader header, "external" textures (a decoded picture is two planes here) and the extension list. */
#pragma once
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
__eglMustCastToProperFunctionPointerType frame_eglGetProcAddress(const char *n);
__eglMustCastToProperFunctionPointerType frame_gl_real(const char *n);   /* for the OpenXR runtime: untouched */
void frame_glShaderSource(GLuint s, GLsizei n, const GLchar *const *p, const GLint *len);
void frame_glLinkProgram(GLuint p);
void frame_glBindTexture(GLenum t, GLuint tex);
void frame_glTexParameteri(GLenum t, GLenum n, GLint v);
void frame_glDeleteTextures(GLsizei n, const GLuint *t);
const GLubyte *frame_glGetString(GLenum n);
#ifndef FRAME_GL_REAL
#define eglGetProcAddress frame_eglGetProcAddress
#define glShaderSource frame_glShaderSource
#define glLinkProgram frame_glLinkProgram
#define glBindTexture frame_glBindTexture
#define glTexParameteri frame_glTexParameteri
#define glDeleteTextures frame_glDeleteTextures
#define glGetString frame_glGetString
#endif
