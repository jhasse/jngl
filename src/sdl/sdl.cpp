// Copyright 2012-2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt
#include "sdl.hpp"

#include "../audio.hpp"
#include "../opengl.hpp"

#include <cassert>
#include <csignal>
#include <stdexcept>

namespace jngl {

void sdlInit(const SDL_InitFlags flags) {
#ifndef __EMSCRIPTEN__
	const auto previousSigintHandler = std::signal(SIGINT, SIG_IGN);
#endif
	const bool success = SDL_Init(flags);
#ifndef __EMSCRIPTEN__
	std::signal(SIGINT, previousSigintHandler);
#endif
	if (!success) {
		throw std::runtime_error(SDL_GetError());
	}
}

SDL::SDL() {
	sdlInit(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD);
	setHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, true);
	setHint(SDL_HINT_MOUSE_TOUCH_EVENTS, false);
	setHint(SDL_HINT_TOUCH_MOUSE_EVENTS, false);
#ifdef _WIN32
	// A Windows firewall prompt was invisible but still received clicks over fullscreen OpenGL
	// on an AMD GPU. Minimize on focus loss so system dialogs can be seen, including in borderless
	// fullscreen, which SDL's default "auto" policy doesn't minimize.
	setHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, true);
#endif
}
SDL::~SDL() {
	// SDL_Quit() also shuts down SDL's audio subsystem and frees all of its streams. If audio has
	// been used before the first window was shown, Audio is older than this Singleton and would
	// be destroyed after it, i.e. free its (by then dangling) SDL_AudioStream again.
	Audio::destroy();
#ifndef JNGL_GPU_BACKEND
	if (SDL_GL_GetCurrentContext()) {
		// SDL_Quit() destroys the OpenGL context, which flushes what has been drawn last, and
		// closes the display right after it. Mesa's llvmpipe then sometimes deadlocks, because its
		// rasterizer threads are told to exit while they're still being woken up for that last
		// scene, see https://github.com/jhasse/jngl/issues/121
		glFinish();
	}
#endif
	SDL_Quit();
}
void SDL::setHint(const char* name, bool value) {
	[[maybe_unused]] const auto result = SDL_SetHint(name, value ? "1" : "0");
	assert(result);
}

} // namespace jngl
