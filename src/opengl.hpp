// Copyright 2009-2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt

#pragma once

#include "jngl/Mat3.hpp"
#include "jngl/Mat4.hpp"

#ifdef IOS
	#include <OpenGLES/ES3/gl.h>
	#include <OpenGLES/ES3/glext.h>
#else
	#ifdef ANDROID
		#include <EGL/egl.h>
		#include <GLES3/gl3.h>
		#include <GLES3/gl3ext.h>
	#else
		#ifdef __EMSCRIPTEN__
			#include <GLES3/gl3.h>
		#else
			#include <glad/gl.h>
		#endif
	#endif
#endif

#ifndef GL_BGR
#define GL_BGR 0x80e0
#endif

namespace opengl {

extern jngl::Mat3 modelview;
extern jngl::Mat4 projection;

/// A global VAO and VBO which are used with GL_STREAM_DRAW
extern GLuint vaoStream;
extern GLuint vboStream;

void translate(float x, float y);
void scale(float x, float y);

/// Generates a textures, binds it to GL_TEXTURE_2D and sets some common parameters
GLuint genAndBindTexture();

/// Calls glGenVertexArrays and returns the new VAO
///
/// Must be used instead of glGenVertexArrays directly: On Android devices that only support OpenGL
/// ES 2.0 VAOs aren't part of the core API, so GL_OES_vertex_array_object is used instead.
GLuint genVertexArray();

/// Calls glBindVertexArray(vao) (on Android: only if vao is not already bound)
void bindVertexArray(GLuint vao);

/// Calls glDeleteVertexArrays(1, &vao) and invalidates the Android VAO cache
///
/// Must be used instead of glDeleteVertexArrays directly: OpenGL recycles the id after deletion, so
/// a stale cache entry would turn the next bindVertexArray of the recycled id into a no-op.
void deleteVertexArray(GLuint vao);

} // namespace opengl
