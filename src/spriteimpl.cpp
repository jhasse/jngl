// Copyright 2007-2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt
#include "spriteimpl.hpp"

#include "TextureCache.hpp"
#include "jngl/Alpha.hpp"
#include "jngl/ImageData.hpp"
#include "jngl/message.hpp"
#include "jngl/screen.hpp"
#include "windowptr.hpp"

#include <cmath>

namespace jngl {

Rgba gSpriteColor{ 1, 1, 1, 1 };
std::optional<BlendMode> gBlendMode;

void setSpriteColor(unsigned char red, unsigned char green, unsigned char blue) {
	gSpriteColor.setRgb(Rgb::u8(red, green, blue));
}

void setSpriteColor(Rgb color) {
	gSpriteColor.setRgb(color);
}

void setSpriteColor(Rgba color) {
	gSpriteColor = color;
}

std::stack<float> spriteAlphas;

void pushSpriteAlpha(unsigned char alpha) {
	spriteAlphas.push(gSpriteColor.getAlpha());
	gSpriteColor.setAlpha(gSpriteColor.getAlpha() * Alpha::u8(alpha).getAlpha());
}

void popSpriteAlpha() {
	gSpriteColor.setAlpha(spriteAlphas.top());
	spriteAlphas.pop();
}

void setSpriteColor(unsigned char red, unsigned char green, unsigned char blue,
                    unsigned char alpha) {
	gSpriteColor = Rgba::u8(red, green, blue, alpha);
}

void setSpriteAlpha(unsigned char alpha) {
	gSpriteColor.setAlpha(Alpha::u8(alpha));
}

namespace {
auto findSprite(std::string_view filename) {
	auto& sprites = TextureCache::handle().sprites;
#if __cpp_lib_generic_unordered_lookup
	return sprites.find(filename);
#else
	return sprites.find(std::string(filename));
#endif
}
} // namespace

// halfLoad is used, if we only want to find out the width or height of an image. Load won't throw
// an exception then
Sprite& GetSprite(std::string_view filename, const Sprite::LoadType loadType) {
	auto& sprites = TextureCache::handle().sprites;
	auto it = findSprite(filename);
	if (it == sprites.end()) { // texture hasn't been loaded yet?
		if (loadType != Sprite::LoadType::HALF) {
			pWindow.ThrowIfNull();
		}
		return *sprites.emplace(filename, std::make_shared<Sprite>(filename, loadType))
		            .first->second;
	}
	return *(it->second);
}

void draw(std::string_view filename, double x, double y) {
	auto& s = GetSprite(filename);
	s.setPos(x, y);
	s.draw();
}

void drawClipped(std::string_view filename, const double xposition, const double yposition,
                 const float xstart, const float xend, const float ystart, const float yend) {
	auto& s = GetSprite(filename);
	s.setPos(xposition + xstart * s.getWidth(), yposition + ystart * s.getHeight());
	s.drawClipped({ xstart, ystart }, { xend, yend });
}

Finally loadSprite(std::string_view filename) {
	auto& loader = GetSprite(filename, Sprite::LoadType::THREADED).loader;
	if (loader) {
		auto rtn = std::move(*loader);
		loader = nullptr;
		return rtn;
	}
	return Finally(nullptr);
}

Sprite::Loader::Loader(std::string filename, const bool mipmap) noexcept
: filename(std::move(filename)), mipmap(mipmap) {
	if (!TextureCache::handle().sprites.contains(this->filename)) {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
		// Without -pthread there are no threads and std::launch::async would throw
		// std::system_error, so load right away instead (operator bool is true afterwards)
		constexpr auto policy = std::launch::deferred;
#else
		constexpr auto policy = std::launch::async;
#endif
		imageDataFuture = std::async(policy, [this]() {
			auto tmp = ImageData::load(this->filename, getScaleFactor());
			tmp->pixels(); // TODO: Not needed when Sprite loading and jngl::load will be reworked
			return tmp;
		});
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
		imageDataFuture.wait(); // doesn't throw, shared() rethrows should loading have failed
#endif
	}
}

Sprite::Loader::~Loader() noexcept {
	try {
		shared();
	} catch(std::exception& e) {
		errorMessage(e.what());
	}
}

std::shared_ptr<Sprite> Sprite::Loader::shared() const {
	auto& sprites = TextureCache::handle().sprites;
	if (auto it = sprites.find(filename); it != sprites.end()) {
		if (mipmap) {
			it->second->enableMipmaps();
		}
		return it->second;
	}
	auto imageData = imageDataFuture.get();
	double scale = imageData->getImageWidth() == imageData->getWidth() ? getScaleFactor() : 1;
	return sprites
	    .try_emplace(filename, std::make_shared<Sprite>(*imageData, scale, filename, mipmap))
	    .first->second;
}

Sprite::Loader::operator bool() const {
	if (TextureCache::handle().sprites.contains(filename)) {
		return true;
	}
	return imageDataFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

Sprite* Sprite::Loader::operator->() const {
	return shared().get();
}

void unload(std::string_view filename) {
	auto& sprites = TextureCache::handle().sprites;
	if (const auto it = findSprite(filename); it != sprites.end()) {
		sprites.erase(it);
	}
	TextureCache::handle().remove(filename);
}

void unloadAll() {
	TextureCache::destroy();
}

int getWidth(std::string_view filename) {
	const auto width =
	    static_cast<int>(std::lround(GetSprite(filename, Sprite::LoadType::HALF).getWidth()));
	if (!pWindow) {
		unload(filename);
	}
	return width;
}

int getHeight(std::string_view filename) {
	const auto height =
	    static_cast<int>(std::lround(GetSprite(filename, Sprite::LoadType::HALF).getHeight()));
	if (!pWindow) {
		unload(filename);
	}
	return height;
}

} // namespace jngl
