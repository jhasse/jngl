// Copyright 2018-2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt

#include "opengl.hpp"

#include "App.hpp"

#ifdef ANDROID
#include "jngl/Singleton.hpp"
#include "log.hpp"

#define GL_GLEXT_PROTOTYPES // for gl...VertexArray...OES
#include <GLES2/gl2ext.h>
#include <cstring>
#include <optional>
#endif

#include <boost/qvm_lite.hpp>

namespace opengl {

jngl::Mat3 modelview;
jngl::Mat4 projection;
GLuint vaoStream;
GLuint vboStream;

void translate(float x, float y) {
	modelview *= boost::qvm::translation_mat(boost::qvm::vec<float, 2>{ { x, y } });
}

void scale(const float x, const float y) {
	modelview *= boost::qvm::diag_mat(boost::qvm::vec<float, 3>{ { x, y, 1 } });
}

GLuint genAndBindTexture() {
	GLuint texture;
	glGenTextures(1, &texture);
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER,
	                jngl::App::isPixelArt() ? GL_NEAREST : GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	return texture;
}

#ifdef ANDROID
struct VaoCache : jngl::Singleton<VaoCache> {
	VaoCache() {
		EGLint version = 3;
		eglQueryContext(eglGetCurrentDisplay(), eglGetCurrentContext(), EGL_CONTEXT_CLIENT_VERSION,
		                &version);
		useOesExtension = version < 3;
		if (useOesExtension) {
			const auto extensions = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
			if (!extensions || !std::strstr(extensions, "GL_OES_vertex_array_object")) {
				jngl::internal::warn("GL_OES_vertex_array_object is missing, rendering will be "
				                     "broken.");
			}
		}
	}

	std::optional<GLuint> currentlyBoundVao;

	/// OpenGL ES 2.0 doesn't have VAOs, so we need to use the functions of
	/// GL_OES_vertex_array_object instead of the ones from OpenGL ES 3.0 which would do nothing.
	bool useOesExtension;
};
#endif

GLuint genVertexArray() {
	GLuint vao = 0;
#ifdef ANDROID
	if (VaoCache::handle().useOesExtension) {
		glGenVertexArraysOES(1, &vao);
		return vao;
	}
#endif
	glGenVertexArrays(1, &vao);
	return vao;
}

void bindVertexArray(GLuint vao) {
#ifdef ANDROID
	auto& cache = VaoCache::handle();
	if (vao == cache.currentlyBoundVao) {
		// avoid constant "[GLClientState.cpp(298)] set vao to self, no-op (4)" errors in Logcat
		return;
	}
	cache.currentlyBoundVao = vao;
	if (cache.useOesExtension) {
		glBindVertexArrayOES(vao);
		return;
	}
#endif
	glBindVertexArray(vao);
}

void deleteVertexArray(GLuint vao) {
#ifdef ANDROID
	// Don't create the cache here, we might get called while everything is being destroyed.
	auto* const cache = VaoCache::handleIfAlive();
	if (cache && cache->useOesExtension) {
		glDeleteVertexArraysOES(1, &vao);
	} else {
		glDeleteVertexArrays(1, &vao);
	}
	if (cache && cache->currentlyBoundVao == vao) {
		// Deleting the bound VAO reverts the GL binding to 0 (see glDeleteVertexArrays). The id is
		// now free to be recycled by glGenVertexArrays, so we must clear the cache; otherwise the
		// next bindVertexArray of the recycled id would wrongly be skipped as a no-op.
		cache->currentlyBoundVao = 0;
	}
#else
	glDeleteVertexArrays(1, &vao);
#endif
}

} // namespace opengl
