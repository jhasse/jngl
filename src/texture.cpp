// Copyright 2010-2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt
#include "texture.hpp"

#include "jngl/Alpha.hpp"
#include "jngl/Mat3.hpp"
#include "jngl/Rgba.hpp"
#include "jngl/ShaderProgram.hpp"
#include "jngl/Vertex.hpp"
#include "jngl/screen.hpp"

#include <cassert>

#ifdef JNGL_GPU_BACKEND
#include "GpuBackend.hpp"
#include "spriteimpl.hpp"

#include <optional>
#else
#include "ShaderCache.hpp"
#endif

namespace jngl {

namespace {
#ifdef JNGL_GPU_BACKEND
/// \a shaderProgram in use if it isn't nullptr, otherwise drawSprite uses the built-in one
std::optional<ShaderProgram::Context> use(const ShaderProgram* const shaderProgram) {
	if (!shaderProgram) {
		return std::nullopt;
	}
	return shaderProgram->use();
}
#else
/// \a shaderProgram in use with \a modelview, or the built-in texture shader also with \a color
ShaderProgram::Context use(const ShaderProgram* const shaderProgram, const Mat3& modelview,
                           const Rgba color) {
	if (shaderProgram) {
		auto context = shaderProgram->use();
		glUniformMatrix3fv(shaderProgram->getUniformLocation("modelview"), 1, GL_FALSE,
		                   modelview.data);
		return context;
	}
	auto& shaderCache = ShaderCache::handle();
	auto context = shaderCache.textureShaderProgram->use();
	shaderCache.setTextureColorUniforms(color);
	glUniformMatrix3fv(shaderCache.modelviewUniform, 1, GL_FALSE, modelview.data);
	return context;
}
#endif
} // namespace

Texture::Texture(const float preciseWidth, const float preciseHeight, const int width,
                 const int height, const GLubyte* const* const rowPointers, GLenum format,
                 const GLubyte* const data, const GLenum type, const bool mipmap)
#ifndef JNGL_GPU_BACKEND
: texture_(opengl::genAndBindTexture())
#endif
{
#ifndef JNGL_GPU_BACKEND
	assert(format == GL_RGB || format == GL_RGBA || format == GL_BGR);
	GLint internalFormat = format == GL_RGBA ? GL_RGBA : GL_RGB;
	if (type == GL_HALF_FLOAT) {
		internalFormat = GL_RGBA16F;
	}
	glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, width, height, 0, format, type, nullptr);
#endif
	vertexes = {
		0, 0,
		0, 0, // texture coordinates
		0, static_cast<float>(preciseHeight / getScaleFactor()),
		0, 1, // texture coordinates
		static_cast<float>(preciseWidth / getScaleFactor()), static_cast<float>(preciseHeight / getScaleFactor()),
		1, 1, // texture coordinates
		static_cast<float>(preciseWidth / getScaleFactor()), 0,
		1, 0 // texture coordinates
	};
#ifdef JNGL_GPU_BACKEND
	gpuTexture =
	    gpuRenderer().createTexture(width, height, format, type, data, rowPointers, mipmap);
#else
	vao = opengl::genVertexArray();
	opengl::bindVertexArray(vao);

	glGenBuffers(1, &vertexBuffer_);
	glBindBuffer(GL_ARRAY_BUFFER, vertexBuffer_);
	glBufferData(GL_ARRAY_BUFFER, 16 * sizeof(GLfloat), vertexes.data(), GL_STATIC_DRAW);

	const GLint posAttrib =
	    ShaderCache::handle().textureShaderProgram->getAttribLocation("position");
	glVertexAttribPointer(posAttrib, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
	glEnableVertexAttribArray(posAttrib);

	const GLint texCoordAttrib =
	    ShaderCache::handle().textureShaderProgram->getAttribLocation("inTexCoord");
	glVertexAttribPointer(texCoordAttrib, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
	                      reinterpret_cast<void*>(2 * sizeof(float))); // NOLINT
	glEnableVertexAttribArray(texCoordAttrib);

	if (rowPointers) {
		assert(!data);
		for (int i = 0; i < height; ++i) {
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, i, width, 1, format, GL_UNSIGNED_BYTE,
			                rowPointers[i]);
		}
	}
	if (data) {
		assert(!rowPointers);
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, format, GL_UNSIGNED_BYTE, data);
	}
	if (mipmap) {
		glGenerateMipmap(GL_TEXTURE_2D);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	}
#endif
}

Texture::~Texture() {
#ifdef JNGL_GPU_BACKEND
	if (gpuTexture) {
		if (auto* renderer = gpuRendererIfExists()) {
			renderer->destroyTexture(*gpuTexture);
		}
	}
#else
	if (ShaderCache::handleIfAlive()) {
		// if the ShaderCache doesn't exist anymore, this means unloadAll() has been called by
		// hideWindow() and the OpenGL context doesn't exist anymore. It's unnecessary to delete
		// OpenGL resources in that case. It might even lead to crashes when the OpenGL function
		// pointers have been unloaded (Windows).
		glDeleteTextures(1, &texture_);
		glDeleteBuffers(1, &vertexBuffer_);
		opengl::deleteVertexArray(vao);
	}
#endif
}

void Texture::bind() const {
#ifndef JNGL_GPU_BACKEND
	opengl::bindVertexArray(vao);

	glBindTexture(GL_TEXTURE_2D, texture_);
#endif
}

void Texture::draw() const {
#ifndef JNGL_GPU_BACKEND
	bind();
	glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
#endif
}

void Texture::draw(const Mat3& modelview, const Rgba color,
                   const ShaderProgram* const shaderProgram) const {
#ifdef JNGL_GPU_BACKEND
	const auto context = use(shaderProgram);
	if (gpuTexture) {
		gpuRenderer().drawSprite(*gpuTexture, vertexes.data(), 4, PrimitiveType::TriangleFan,
		                         modelview, color);
	}
#else
	const auto context = use(shaderProgram, modelview, color);
	draw();
#endif
}

void Texture::drawLerped(const Mat3& modelview, const Rgb color, const float red, const float green,
                         const float blue, const Alpha alpha) const {
#ifdef JNGL_GPU_BACKEND
	if (gpuTexture) {
		gpuRenderer().drawSprite(*gpuTexture, vertexes.data(), 4, PrimitiveType::TriangleFan,
		                         modelview, color, { red, green, blue, 1.f - alpha.getAlpha() });
	}
#else
	opengl::bindVertexArray(vao);
	auto& shaderCache = ShaderCache::handle();
	auto context = shaderCache.textureShaderProgram->use();
	shaderCache.setTextureLerpUniforms(color, red, green, blue, alpha);
	glUniformMatrix3fv(shaderCache.modelviewUniform, 1, GL_FALSE, modelview.data);
	glBindTexture(GL_TEXTURE_2D, texture_);
	glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
#endif
}

void Texture::drawClipped(const float xstart, const float xend, const float ystart,
                          const float yend, const float red, const float green, const float blue,
                          const float alpha) const {
	std::vector<float> vertexes = this->vertexes;

	vertexes[8] *= (xend - xstart);
	vertexes[12] *= (xend - xstart);
	vertexes[5] *= (yend - ystart);
	vertexes[9] *= (yend - ystart);

	// Texture coordinates:
	vertexes[2] = vertexes[6] = xstart;
	vertexes[3] = vertexes[15] = ystart;
	vertexes[10] = vertexes[14] = xend;
	vertexes[7] = vertexes[11] = yend;

#ifdef JNGL_GPU_BACKEND
	if (gpuTexture) {
		gpuRenderer().drawSprite(*gpuTexture, vertexes.data(), 4, PrimitiveType::TriangleFan,
		                         opengl::modelview, Rgba(red, green, blue, alpha));
	}
#else
	opengl::bindVertexArray(opengl::vaoStream);
	auto& shaderCache = ShaderCache::handle();
	auto tmp = shaderCache.textureShaderProgram->use();
	shaderCache.setTextureColorUniforms(Rgba(red, green, blue, alpha));
	glUniformMatrix3fv(shaderCache.modelviewUniform, 1, GL_FALSE, opengl::modelview.data);
	glBindBuffer(GL_ARRAY_BUFFER, opengl::vboStream); // VAO does NOT save the VBO binding
	glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertexes.size() * sizeof(float)),
	             vertexes.data(), GL_STREAM_DRAW);

	const GLint posAttrib = shaderCache.textureShaderProgram->getAttribLocation("position");
	glVertexAttribPointer(posAttrib, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
	glEnableVertexAttribArray(posAttrib);

	const GLint texCoordAttrib = shaderCache.textureShaderProgram->getAttribLocation("inTexCoord");
	glVertexAttribPointer(texCoordAttrib, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
	                      reinterpret_cast<void*>(2 * sizeof(float))); // NOLINT
	glEnableVertexAttribArray(texCoordAttrib);

	glBindTexture(GL_TEXTURE_2D, texture_);
	glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
#endif
}

void Texture::drawMesh(const std::vector<Vertex>& vertexes, const Mat3& modelview,
                       const Rgba color, const ShaderProgram* const shaderProgram) const {
#ifdef JNGL_GPU_BACKEND
	const auto context = use(shaderProgram);
	if (gpuTexture && !vertexes.empty()) {
		// jngl::Vertex is a tightly packed { x, y, u, v }, matching what drawSprite expects
		gpuRenderer().drawSprite(*gpuTexture, reinterpret_cast<const float*>(vertexes.data()),
		                         vertexes.size(), PrimitiveType::Triangles, modelview, color);
	}
#else
	const auto context = use(shaderProgram, modelview, color);
	drawMesh(vertexes);
#endif
}

void Texture::drawMesh(const std::vector<Vertex>& vertexes) const {
#ifdef JNGL_GPU_BACKEND
	drawMesh(vertexes, opengl::modelview, gSpriteColor);
#else
	opengl::bindVertexArray(opengl::vaoStream);
	glBindBuffer(GL_ARRAY_BUFFER, opengl::vboStream); // VAO does NOT save the VBO binding
	glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertexes.size() * sizeof(vertexes[0])),
	             vertexes.data(), GL_STREAM_DRAW);

	auto& shaderCache = ShaderCache::handle();
	const GLint posAttrib = shaderCache.textureShaderProgram->getAttribLocation("position");
	glVertexAttribPointer(posAttrib, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
	glEnableVertexAttribArray(posAttrib);

	const GLint texCoordAttrib = shaderCache.textureShaderProgram->getAttribLocation("inTexCoord");
	glVertexAttribPointer(texCoordAttrib, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
	                      reinterpret_cast<void*>(2 * sizeof(float))); // NOLINT
	glEnableVertexAttribArray(texCoordAttrib);

	glBindTexture(GL_TEXTURE_2D, texture_);
	glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertexes.size()));
#endif
}

GLuint Texture::getID() const {
#ifdef JNGL_GPU_BACKEND
	return 0;
#else
	return texture_;
#endif
}

float Texture::getPreciseWidth() const {
	return vertexes[8] * getScaleFactor();
}

float Texture::getPreciseHeight() const {
	return vertexes[5] * getScaleFactor();
}

void Texture::enableMipmaps() const {
#ifdef JNGL_GPU_BACKEND
	if (gpuTexture) {
		gpuRenderer().enableMipmaps(*gpuTexture);
	}
#else
	glBindTexture(GL_TEXTURE_2D, texture_);
	GLint minFilter = 0;
	glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &minFilter);
	if (minFilter == GL_LINEAR_MIPMAP_LINEAR || minFilter == GL_NEAREST_MIPMAP_NEAREST) {
		return;
	}
	glGenerateMipmap(GL_TEXTURE_2D);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
	                minFilter == GL_NEAREST ? GL_NEAREST_MIPMAP_NEAREST : GL_LINEAR_MIPMAP_LINEAR);
#endif
}

void Texture::setTextureFilter(const TextureFilter minification,
                               const TextureFilter magnification) const {
#ifdef JNGL_GPU_BACKEND
	if (gpuTexture) {
		gpuRenderer().setTextureFilter(*gpuTexture, minification, magnification);
	}
#else
	glBindTexture(GL_TEXTURE_2D, texture_);
	GLint minFilter = 0;
	glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &minFilter);
	const bool mipmaps =
	    minFilter == GL_LINEAR_MIPMAP_LINEAR || minFilter == GL_NEAREST_MIPMAP_NEAREST;
	const bool nearest = minification == TextureFilter::NearestNeighbor;
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
	                mipmaps ? (nearest ? GL_NEAREST_MIPMAP_NEAREST : GL_LINEAR_MIPMAP_LINEAR)
	                        : (nearest ? GL_NEAREST : GL_LINEAR));
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER,
	                magnification == TextureFilter::NearestNeighbor ? GL_NEAREST : GL_LINEAR);
#endif
}

void Texture::setBytes(const unsigned char* const bytes, const int width, const int height) const {
#ifdef JNGL_GPU_BACKEND
	if (gpuTexture) {
		gpuRenderer().updateTextureBytes(*gpuTexture, width, height, bytes);
	}
#else
	glBindTexture(GL_TEXTURE_2D, texture_);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, bytes);
#endif
}

} // namespace jngl
