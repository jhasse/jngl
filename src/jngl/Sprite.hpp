// Copyright 2012-2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt
/// Contains jngl::Sprite class and related functions
/// \file
#pragma once

#include "Drawable.hpp"
#include "Finally.hpp"
#include "Rgb.hpp"
#include "Rgba.hpp"
#include "ShaderProgram.hpp"
#include "TextureFilter.hpp"
#include "Vec2.hpp"

#include <future>
#include <string_view>
#include <optional>
#include <vector>

namespace jngl {

class ImageData;
class Mat3;
class Texture;
struct Vertex;

/// Higher-level representation of an image
class Sprite {
public:
	enum class LoadType : uint8_t {
		NORMAL,
		HALF,
		THREADED,
	};

	/// Creates a Sprite from ImageData and scales it by \a scale
	///
	/// When you want to draw an ImageData that hasn't been scaled, make sure to pass JNGL's scale
	/// factor so that it appears as the same size independent of the resolution of the user.
	///
	/// Example:
	/// \code
	/// auto img = jngl::ImageData::load("foo.png");
	/// auto sprite1 = std::make_unique<jngl::Sprite>(*img, jngl::getScaleFactor());
	///
	/// auto sprite2 = std::make_unique<jngl::Sprite>("foo.png");
	///
	/// assert(std::lround(sprite1.getWidth()) == std::lround(sprite2.getWidth()));
	/// \endcode
	///
	/// You may pass a filename, then JNGL will use that as a key for its internal texture cache,
	/// meaning that if there's already a file loaded with that name, it won't upload the passed
	/// ImageData to the GPU again. There is one texture per filename: once \a mipmap is true for
	/// that name, every later load shares the mipmapped texture.
	///
	/// \param mipmap Generate mipmaps so the sprite filters cleanly when drawn smaller than its
	/// pixel size. Minification is trilinear. On OpenGL ES 2.0 the image's width and height must
	/// both be powers of two.
	explicit Sprite(const ImageData&, double scale,
	                std::optional<std::string_view> filename = std::nullopt, bool mipmap = false);

	/// The sprite data is stored as packed RGBA bytes in an array, where the size of the array
	/// needs to be calculated as `width * height * 4`.
	///
	/// \param mipmap Generate mipmaps for minification. See Sprite(const ImageData&, double, ...).
	Sprite(const uint8_t* bytes, size_t width, size_t height, bool mipmap = false);

	/// \deprecated Use Loader instead
	/// \param mipmap Generate mipmaps for minification. See Sprite(const ImageData&, double, ...).
	explicit Sprite(std::string_view filename, LoadType loadType = LoadType::NORMAL,
	                bool mipmap = false);

	/// \deprecated Use Loader instead
	/// \param mipmap Generate mipmaps for minification. See Sprite(const ImageData&, double, ...).
	explicit Sprite(std::string_view filename, bool mipmap);

	/// Does nothing
	void step();

	/// Draws the Sprite, centered by default
	void draw() const;

	/// Use this class to load a Sprite asynchronously
	///
	/// Example:
	/// \code
	/// class MyGame : public jngl::Scene {
	///     void step() override {}
	///     void draw() const override {
	///         if (mySprite) {
	///             mySprite->draw();
	///         } else {
	///             jngl::print("loading...", jngl::Vec2(0, 0));
	///         }
	///     }
	///
	///     jngl::Sprite::Loader mySprite{ "foo.webp" };
	/// };
	/// \endcode
	class Loader {
	public:
		/// Starts a thread to load \a filename and returns instantly
		///
		/// Note that if the file couldn't be found this will not throw. Instead the exception will
		/// be thrown on first use by shared() or operator->().
		///
		/// \param mipmap Generate mipmaps for minification. See Sprite(const ImageData&, double,
		/// ...). The filename is the only cache key, so this enables mipmaps for every load of
		/// \a filename.
		explicit Loader(std::string filename, bool mipmap = false) noexcept;

		/// Blocks until the Sprite has been loaded
		///
		/// While you won't have access to std::shared_ptr returned by shared(), the Sprite will
		/// still be loaded into JNGL's cache and the next time you create a Sprite from this
		/// filename, you'll get the same std::shared_ptr.
		///
		/// If shared() or operator->() haven't been called yet and the file wasn't found the
		/// destructor won't throw but use errorMessage(const std::string&).
		~Loader() noexcept;

		/// Blocks until the Sprite has been loaded and returns a non-nullptr std::shared_ptr
		///
		/// \throws std::runtime_error on decoding errors or file not found
		std::shared_ptr<Sprite> shared() const;

		/// Returns whether the sprite has been loaded, does NOT block
		///
		/// After this returned true all other methods won't block any more.
		operator bool() const; // NOLINT

		/// Blocks until the Sprite has been loaded
		///
		/// \throws std::runtime_error on decoding errors or file not found
		Sprite* operator->() const;

	private:
		mutable std::future<std::unique_ptr<ImageData>> imageDataFuture;
		std::string filename;
		bool mipmap = false;
	};

	/// Draws the image centered using \a modelview
	///
	/// \param shaderProgram Passing `nullptr` uses the default.
	void draw(const Mat3& modelview, const ShaderProgram* shaderProgram = nullptr) const;
	void draw(Mat3 modelview, Alpha, const ShaderProgram* shaderProgram = nullptr) const;

	/// Draws the sprite but multiplies each pixel's color with \a color
	///
	/// If the sprite is mostly white, this will make it appear in the specified color. If it's
	/// black, nothing will change.
	void draw(Mat3 modelview, Rgba color) const;

	/// Draws the Sprite with each color channel linearly interpolated towards \a color
	///
	/// \param red 0.0f (red channel unchanged) ... 1.0f (red channel of \a color)
	/// \param green 0.0f (green channel unchanged) ... 1.0f (green channel of \a color)
	/// \param blue 0.0f (blue channel unchanged) ... 1.0f (blue channel of \a color)
	///
	/// Unlike draw(Mat3, Rgba), which multiplies, this also works for black Sprites. The color set
	/// by jngl::setSpriteColor is ignored.
	///
	/// \code
	/// // completely white:
	/// sprite.drawLerped(jngl::modelview(), 0xffffff_rgb, 1.f, 1.f, 1.f, jngl::Alpha(1.f));
	/// // halfway between original colors and red, half transparent:
	/// sprite.drawLerped(jngl::modelview(), 0xff0000_rgb, .5f, .5f, .5f, jngl::Alpha(.5f));
	/// // only set the red channel to 1.0f:
	/// sprite.drawLerped(jngl::modelview(), 0xffffff_rgb, 1.f, 0.f, 0.f, jngl::Alpha(1.f));
	/// \endcode
	void drawLerped(Mat3 modelview, Rgb color, float red, float green, float blue, Alpha) const;

	/// Draws the sprite using the specified shader program.
	///
	/// @param shaderProgram A pointer to the ShaderProgram object to use for drawing.
	void draw(const ShaderProgram* shaderProgram) const;

	/// While this object is alive, don't do any other draw calls. Should never outlive its Sprite.
	class Batch {
		struct Impl;
		std::unique_ptr<Impl> impl;
		friend class Sprite;

	public:
		explicit Batch(std::unique_ptr<Impl>);
		~Batch();
		Batch(Batch&&) = default;
		Batch& operator=(Batch&&) = default;
		Batch(const Batch&) = delete;
		Batch& operator=(const Batch&) = delete;

		/// Draws the Sprite which created this Batch centered using \a modelview
		void draw(Mat3 modelview) const;
	};

	/// Allows to draw the Sprite multiple times at different locations in an efficient way
	///
	///	This is pureley a performance optimisation. If it's fast enough, use
	/// Sprite::draw instead.
	///
	/// Example:
	/// \code
	/// void MyWork::draw() const {
	///     auto batch = mySprite.batch();
	///     for (jngl::Vec2 position : positions) {
	///         batch.draw(jngl::modelview().translate(position));
	///     }
	/// }
	/// \endcode
	///
	/// \param shaderProgram Passing `nullptr` uses the default.
	Batch batch(const ShaderProgram* shaderProgram = nullptr) const;

	/// Draws the image scaled by `xfactor` and `yfactor`
	///
	/// \param xfactor Scale width by this factor
	/// \param yfactor Scale height by this factor
	/// \param shaderProgram Passing `nullptr` uses the default.
	///
	/// `drawScaled(1, 1)` would draw it normally. You can pass negative values to flip the image.
	/// For example `drawScaled(-1, 1)` would draw the image horizontally flipped.
	///
	/// \deprecated Scale the modelview matrix instead using jngl::Mat3::scale
	[[deprecated("Scale the modelview matrix instead using jngl::Mat3::scale")]]
	void drawScaled(float xfactor, float yfactor,
	                const ShaderProgram* shaderProgram = nullptr) const;

	/// \deprecated Use new drawClipped(Vec2, Vec2) method instead
	[[deprecated("Use new drawClipped(Vec2, Vec2) method instead")]] void
	drawClipped(float xstart, float xend, float ystart, float yend) const;

	/// Draw a cutout of the sprite. drawClipped({0, 0}, {1, 1}) would draw it normally.
	void drawClipped(Vec2 start, Vec2 end) const;

	/// Draws a cutout of the Sprite using \a modelview, ignores the Sprite's position
	///
	/// \param start Top-left corner of the cutout, {0, 0} being the top-left of the Sprite
	/// \param end Bottom-right corner of the cutout, {1, 1} being the bottom-right of the Sprite
	///
	/// The cutout is drawn where it would be if the whole Sprite was drawn centered by
	/// draw(const Mat3&, const ShaderProgram*), so drawClipped(modelview, {0, 0}, {1, 1}) is the
	/// same as draw(modelview). Example to only draw the left half:
	/// \code
	/// sprite.drawClipped(jngl::modelview().translate(position), { 0, 0 }, { 0.5, 1 });
	/// \endcode
	void drawClipped(Mat3 modelview, Vec2 start, Vec2 end) const;

	/// Draws a list of triangles with the sprite's texture on it using the global modelview from
	/// jngl::modelview()
	void drawMesh(const std::vector<Vertex>& vertexes, const ShaderProgram* = nullptr) const;

	/// Draws a list of triangles with the sprite's texture on it, ignores the Sprite's position
	///
	///	Example:
	/// \code
	/// std::vector<jngl::Vertex> vertexes;
	/// // mySprite is a Texture Atlas with two images next to each other.
	/// // First image:
	/// vertexes.emplace_back( 0,  0,   0, 0); // triangle 1
	/// vertexes.emplace_back(10,  0, 0.5, 0);
	/// vertexes.emplace_back(10, 10, 0.5, 1);
	/// vertexes.emplace_back(10, 10, 0.5, 1); // triangle 2
	/// vertexes.emplace_back( 0, 10, 0,   1);
	/// vertexes.emplace_back( 0,  0, 0,   0);
	/// // Second image:
	/// vertexes.emplace_back(30,  0, 0.5, 0); // triangle 1
	/// vertexes.emplace_back(40,  0,   1, 0);
	/// vertexes.emplace_back(40, 10,   1, 1);
	/// vertexes.emplace_back(40, 10,   1, 1); // triangle 2
	/// vertexes.emplace_back(30, 10, 0.5, 1);
	/// vertexes.emplace_back(30,  0, 0.5, 0);
	/// mySprite.drawMesh(vertexes);
	/// \endcode
	///
	/// \param shaderProgram Passing `nullptr` uses the default.
	void drawMesh(const Mat3& modelview, const std::vector<Vertex>& vertexes,
	              const ShaderProgram* shaderProgram = nullptr) const;
	void drawMesh(const Mat3& modelview, const std::vector<Vertex>& vertexes, jngl::Rgba color,
	              const ShaderProgram* = nullptr) const;

	void setBytes(const unsigned char*);

	/// Returns a reference to JNGL's default vertex shader used to draw textures
	static const Shader& vertexShader();

	/// Function which actually loads the sprite
	std::shared_ptr<Finally> loader;

	// Position and size member variables (from Drawable)
	Vec2 getPos() const;
	void setPos(double x, double y);
	template <class Vect> void setPos(Vect p) {
		setPos(p.x, p.y);
	}

	jngl::Vec2 getCenter() const;
	void setCenter(double x, double y);
	template <class Vect> void setCenter(Vect c) {
		setCenter(c.x, c.y);
	}

	double getLeft() const;
	void setLeft(double x);

	double getTop() const;
	void setTop(double y);

	double getRight() const;
	void setRight(double x);

	double getBottom() const;
	void setBottom(double y);

	double getX() const;
	void setX(double);

	double getY() const;
	void setY(double);

	Vec2 getSize() const;

	float getWidth() const;

	float getHeight() const;

	void drawBoundingBox() const;

	bool contains(jngl::Vec2 point) const;

	/// Sets how the texture is sampled when the sprite is drawn smaller than its pixel size
	/// (\a minification) and bigger (\a magnification). With mipmaps, \a minification also says
	/// how they're sampled. All sprites of the same texture, e.g. of the same file, share this.
	void setTextureFilter(TextureFilter minification, TextureFilter magnification);

private:
	void enableMipmaps();
	static void cleanUpRowPointers(std::vector<unsigned char*>& buf);
	void loadTexture(int scaledWidth, int scaledHeight, std::string_view filename, bool halfLoad,
	                 unsigned int format, const unsigned char* const* rowPointers,
	                 const unsigned char* data = nullptr, bool mipmap = false);
	Finally LoadPNG(std::string_view filename, FILE* fp, bool halfLoad, bool mipmap);
	struct BMPHeader {
		unsigned int dataOffset;
		unsigned int headerSize;
		int width;
		int height;
		unsigned short planes;
		unsigned short bpp;
		unsigned int compression;
		unsigned int dataSize;
	};
	Finally LoadBMP(std::string_view filename, FILE* fp, bool halfLoad, bool mipmap);
#ifndef NOWEBP
	Finally LoadWebP(std::string_view filename, FILE* file, bool halfLoad, bool mipmap);
#endif

	std::shared_ptr<Texture> texture;

	// Position in screen coordinates
	Vec2 position;

	// Width and height in pixel, NOT screen coordinates
	float width = 0;
	float height = 0;
};

void draw(std::string_view filename, double x, double y);

template <class Vect> void draw(const std::string& filename, Vect pos) {
	draw(filename, pos.x, pos.y);
}

/// Starts a thread to load \a filename and returns a Finally which will join it
///
/// \param filename Name of an image file (extension is optional) or a .ogg/.mp3 sound file.
Finally load(const std::string& filename);

void unload(const std::string& filename);

void unloadAll();

void drawClipped(const std::string& filename, double xposition, double yposition, float xstart,
                 float xend, float ystart, float yend);

void setSpriteColor(unsigned char red, unsigned char green, unsigned char blue,
                    unsigned char alpha);

void setSpriteColor(unsigned char red, unsigned char green, unsigned char blue);

/// Sets the global color used for drawing Sprites, leaves the alpha value untouched
void setSpriteColor(Rgb);

/// Sets the global color used for drawing Sprites
void setSpriteColor(Rgba);

void setSpriteAlpha(unsigned char alpha);

void pushSpriteAlpha(unsigned char alpha = 255);

void popSpriteAlpha();

int getWidth(const std::string& filename);

int getHeight(const std::string& filename);

#if __cplusplus >= 201703L
[[nodiscard]]
#endif
Finally disableBlending();

Finally drawOnlyIntoAlphaChannel();

/// How what's drawn is blended with what's already there, see setBlendMode()
enum class BlendMode : uint8_t {
	/// Colours are blended by their alpha as usual, but alpha is composited too, rather than added
	/// up as it is while a FrameBuffer is in use. Drawn onto a FrameBuffer cleared to transparent
	/// black (see FrameBuffer::Context::clear(Rgba)), everything ends up with the alpha of all
	/// layers put together, and its colours multiplied by that. Drawing the FrameBuffer with
	/// BlendMode::Premultiplied afterwards then gives the same result as drawing it all directly.
	Composite,

	/// For colours that already have their alpha multiplied in, e.g. those of a FrameBuffer drawn
	/// into with BlendMode::Composite
	Premultiplied,

	/// Adds the colors, by their alpha, to what's there, e.g. for something that glows
	Additive,

	/// BlendMode::Additive for colors that already have their alpha multiplied in
	PremultipliedAdditive,

	/// Multiplies what's there with the colors, darkening it, e.g. for a shadow. For colors that
	/// have their alpha multiplied in, as for Screen, which other ones are just as well.
	Multiply,

	/// The opposite of Multiply: lightens what's there by the colors
	Screen,
};

/// Sets how what's drawn is blended with what's already there, until the returned Finally object
/// is destroyed, which restores the previous blending. Stays set while a FrameBuffer is used in
/// between (see FrameBuffer::use()), and after it's done, rather than going back to the default
/// with it.
#if __cplusplus >= 201703L
[[nodiscard]]
#endif
Finally setBlendMode(BlendMode);

} // namespace jngl
