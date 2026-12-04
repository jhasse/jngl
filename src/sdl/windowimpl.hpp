// Copyright 2020-2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt

#pragma once

#ifdef JNGL_GPU_BACKEND
#include "../GpuBackend.hpp"
#endif
#include "sdl.hpp"

#include <map>
#include <memory>

#if defined(__has_include) && __has_include(<optional>)
#include <optional>
using std::optional;
using std::nullopt; // NOLINT
#else
#include <experimental/optional>
using std::experimental::optional;
using std::experimental::nullopt;
#endif

namespace jngl {

class WindowImpl {
public:
	WindowImpl() = default;
	~WindowImpl() {
#ifdef JNGL_GPU_BACKEND
		destroyGpuRenderer(); // before the window it renders to
#else
		SDL_GL_DestroyContext(context);
#endif
		SDL_DestroyWindow(sdlWindow);
	}
	WindowImpl(const WindowImpl&) = delete;
	WindowImpl& operator=(const WindowImpl&) = delete;
	WindowImpl(WindowImpl&&) = delete;
	WindowImpl& operator=(WindowImpl&&) = delete;

	SDL_Window* sdlWindow = nullptr;
	SDL_GLContext context = nullptr;
	/// All fingers touching the screen, in window coordinates like Window::mousex_
	std::map<SDL_FingerID, std::pair<float, float>> touches;
	/// The finger the mouse position follows: the first one touching the screen
	optional<SDL_FingerID> primaryFingerId;

	SDL_SystemCursor cursor = SDL_SYSTEM_CURSOR_DEFAULT;
	SDL_SystemCursor currentCursor = cursor;
	std::unique_ptr<SDL_Cursor, void (*)(SDL_Cursor*)> sdlCursor{ nullptr, SDL_DestroyCursor };

	/// For Retina screens on macOS SDL does its own scaling of mouse coordinates, etc. :(
	float hidpiScaleFactor;
};

} // namespace jngl
