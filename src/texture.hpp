// Copyright 2010-2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt
#pragma once

#include "jngl/TextureFilter.hpp"
#include "opengl.hpp"

#include <memory>
#include <vector>

namespace jngl {

struct Vertex;
class Alpha;
class Mat3;
class Rgb;
class Rgba;
class ShaderProgram;
// See GpuBackend.hpp
#ifdef JNGL_VULKAN
struct VulkanTexture;
using GpuTexture = VulkanTexture;
#elif defined(JNGL_D3D12)
struct D3D12Texture;
using GpuTexture = D3D12Texture;
#elif defined(JNGL_METAL)
struct MetalTexture;
using GpuTexture = MetalTexture;
#endif

class Texture {
public:
	Texture(float preciseWidth, float preciseHeight, int width, int height,
	        const GLubyte* const* rowPointers, // data as row pointers ...
	        GLenum format = GL_RGBA, const GLubyte* data = nullptr /* ... or as one pointer */,
	        // Channel type of the texture's storage. Pass GL_HALF_FLOAT for an HDR texture with
	        // floating point channels (used by the high precision FrameBuffer); the default stores
	        // each channel as an 8-bit integer mapped to the range [0, 1].
	        GLenum type = GL_UNSIGNED_BYTE,
	        // Generate a mipmap chain and sample it when the texture is minified.
	        bool mipmap = false);
	Texture(const Texture&) = delete;
	Texture& operator=(const Texture&) = delete;
	Texture(Texture&&) = delete;
	Texture& operator=(Texture&&) = delete;
	~Texture();
	void bind() const;
	void draw() const;

	/// Draws the texture's quad transformed by \a modelview with \a shaderProgram, or with the
	/// built-in texture shader, which modulates it by \a color
	void draw(const Mat3& modelview, Rgba color, const ShaderProgram* shaderProgram = nullptr) const;

	/// Like draw(const Mat3&, Rgba), but mixes each channel towards \a color, see
	/// Sprite::drawLerped
	void drawLerped(const Mat3& modelview, Rgb color, float red, float green, float blue,
	                Alpha alpha) const;
	/// Draws the part of the texture from \a xstart, \a ystart to \a xend, \a yend (in [0, 1]),
	/// with its top-left corner at the origin of \a modelview
	void drawClipped(const Mat3& modelview, float xstart, float xend, float ystart, float yend,
	                 Rgba color) const;
	void drawMesh(const std::vector<Vertex>& vertexes) const;

	/// Like draw(const Mat3&, Rgba, const ShaderProgram*), but with \a vertexes instead of the quad
	void drawMesh(const std::vector<Vertex>& vertexes, const Mat3& modelview, Rgba color,
	              const ShaderProgram* shaderProgram = nullptr) const;
	[[nodiscard]] GLuint getID() const;
	[[nodiscard]] float getPreciseWidth() const;
	[[nodiscard]] float getPreciseHeight() const;
	void setBytes(const unsigned char*, int width, int height) const;
	/// Generates mipmaps if the texture doesn't have them yet, see Sprite::enableMipmaps
	void enableMipmaps() const;
	/// See Sprite::setTextureFilter
	void setTextureFilter(TextureFilter minification, TextureFilter magnification) const;

private:
#ifdef JNGL_GPU_BACKEND
	std::unique_ptr<GpuTexture> gpuTexture;
#else
	GLuint texture_ = 0;
	GLuint vertexBuffer_ = 0;
	GLuint vao = 0;
#endif
	std::vector<GLfloat> vertexes;
};

} // namespace jngl
