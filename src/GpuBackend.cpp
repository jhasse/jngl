// Copyright 2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt

#ifdef JNGL_GPU_BACKEND

#include "GpuBackend.hpp"

#include <cassert>
#include <stdexcept>
#include <utility>

namespace jngl {

namespace {
/// There's one while a Window exists, see createGpuRenderer(). Not a std::unique_ptr, so that it's
/// leaked like its Window (see WindowPointer) when std::exit() is called while that's open: by then
/// the globals of what has been loaded since the program started are destroyed already, e.g. those
/// of Vulkan's validation layer, which crashed when ~VulkanRenderer() still called into it.
GpuRenderer* renderer = nullptr;
} // namespace

#ifdef __ANDROID__
void createGpuRenderer(ANativeWindow* const window) {
#elif defined(IOS)
void createGpuRenderer(void* const window) {
#else
void createGpuRenderer(SDL_Window* const window) {
#endif
	assert(!renderer);
	renderer = new GpuRenderer(window);
}

void destroyGpuRenderer() {
	// Like std::unique_ptr::reset(), there's none anymore while it's being destroyed
	delete std::exchange(renderer, nullptr);
}

GpuRenderer& gpuRenderer() {
	if (!renderer) {
		throw std::runtime_error("No active rendering backend. Did you call jngl::showWindow?");
	}
	return *renderer;
}

GpuRenderer* gpuRendererIfExists() {
	return renderer;
}

} // namespace jngl

#endif
