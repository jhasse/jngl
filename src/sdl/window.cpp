// Copyright 2011-2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt

#include "../App.hpp"
#ifdef JNGL_GPU_BACKEND
#include "../GpuBackend.hpp"
#endif
#include "../helper.hpp"
#include "../jngl/ImageData.hpp"
#include "../jngl/other.hpp"
#include "../jngl/screen.hpp"
#include "../jngl/window.hpp"
#include "../log.hpp"
#include "../main.hpp"
#include "../opengl.hpp"
#include "../windowptr.hpp"
#include "windowimpl.hpp"

#include <array>
#include <cassert>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string_view>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace jngl {

namespace {
/// The character the key with \a keycode types without Shift, as it's stored in
/// Window::characterDown_, e.g. "a", "1", "ä" or " ", or "" if it doesn't type one, e.g. F1
std::string keyCharacter(const SDL_Keycode keycode) {
	if ((keycode & (SDLK_SCANCODE_MASK | SDLK_EXTENDED_MASK)) != 0) {
		// The keyboard layout has no character for it, so SDL names it after a US keyboard's key
		const char* const name = SDL_GetKeyName(keycode);
		return std::strlen(name) == 1
		           ? std::string(
		                 1, static_cast<char>(std::tolower(static_cast<unsigned char>(name[0]))))
		           : "";
	}
	// Not Return, Tab, Escape, Backspace or Delete. Apart from those, the keycode of a key that
	// types a character is the character's code point.
	if (keycode < SDLK_SPACE || keycode == SDLK_DELETE || keycode > 0x10FFFF) {
		return "";
	}
	std::array<char, 4> utf8{};
	char* const end = SDL_UCS4ToUTF8(keycode, utf8.data());
	// Emscripten's keycodes are for what's typed with Shift, if it's held
	return withoutShift(std::string(utf8.data(), end));
}
} // namespace

void setProcessSettings() {
#ifdef _WIN32
	static bool called = false;
	if (called) {
		return;
	}
	if (!SetProcessDPIAware()) {
		internal::error("Couldn't set the process-default DPI awareness to system-DPI awareness.");
	}
	called = true;
#endif
}

Window::Window(const std::string& title, int width, int height, const bool fullscreen,
               const std::pair<int, int> minAspectRatio, const std::pair<int, int> maxAspectRatio)
: fullscreen_(fullscreen), width_(width), height_(height), fontName_(GetFontFileByName("Arial")),
  impl(std::make_unique<WindowImpl>()) {
	const double requestedWidth = width;
	const double requestedHeight = height;
	SDL::handle();

#ifdef JNGL_VULKAN
	Uint32 flags = SDL_WINDOW_VULKAN;
#elif defined(JNGL_D3D12)
	Uint32 flags = 0; // D3D12Renderer creates the swap chain for the window's HWND itself
#elif defined(JNGL_METAL)
	Uint32 flags = SDL_WINDOW_METAL; // MetalRenderer gives it a CAMetalLayer
#else
#ifdef __APPLE__ // https://stackoverflow.com/a/26981800/647898
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
#endif
#ifdef __EMSCRIPTEN__
	// SDL defaults to OpenGL ES 2.0 (= WebGL 1), but we link with -sMIN_WEBGL_VERSION=2
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
	// SDL's default of 8 gives the canvas an alpha channel, which the browser uses to blend it
	// with the page behind it. Drawing anything translucent lowers the alpha that ends up in the
	// canvas, so the page's background would shine through there.
	SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0);
#endif
	SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

	Uint32 flags = SDL_WINDOW_OPENGL; // TODO: SDL_WINDOW_SHOWN
#endif
	// Drawn into all the same, but never shown, e.g. for tests where SDL's offscreen video driver
	// isn't available: it needs EGL, which Windows doesn't have
	if (const char* const hidden = std::getenv("JNGL_HIDDEN_WINDOW");
	    hidden && std::string_view(hidden) != "0") {
		flags |= SDL_WINDOW_HIDDEN;
	}
	if (internal::getHighDpi()) {
		flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
	}
	if (fullscreen) {
		flags |= SDL_WINDOW_FULLSCREEN;
		if (width != getDesktopWidth() || height != getDesktopHeight()) {
			// Do the scaling ourself using the projection matrix:
			setScaleFactor(std::min(static_cast<double>(getDesktopWidth()) / width,
			                        static_cast<double>(getDesktopHeight()) / height));
			width_ = width = getDesktopWidth();
			height_ = height = getDesktopHeight();
		}
	} else {
		flags |= SDL_WINDOW_RESIZABLE; // if we make fullscreen window resizeable on GNOME, it will
		                               // be reduced in its height (SDL bug?).
	}

#ifdef JNGL_GPU_BACKEND
	impl->sdlWindow = SDL_CreateWindow(title.c_str(), width, height, flags);
	if (!impl->sdlWindow) {
		throw std::runtime_error(SDL_GetError());
	}
#else
	SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
	const auto create = [this, &title, width, height, flags]() {
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES,
		                    isMultisampleSupported_ ? MULTISAMPLE_SAMPLES : 0);
		return SDL_CreateWindow(title.c_str(), width, height, flags);
	};
	if ((impl->sdlWindow = create()) == nullptr) {
		internal::debug("Recreating window without Anti-Aliasing support.");
		isMultisampleSupported_ = false;
		if ((impl->sdlWindow = create()) == nullptr) {
			throw std::runtime_error(SDL_GetError());
		}
	}

	impl->context = SDL_GL_CreateContext(impl->sdlWindow);
#ifdef GLAD_GL
	const auto glVersion =
	    gladLoadGL(reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress)); // NOLINT
	if (glVersion < GLAD_MAKE_VERSION(2, 0)) {
		throw std::runtime_error("Your graphics card is missing OpenGL 2.0 support (it supports " +
		                         std::to_string(GLAD_VERSION_MAJOR(glVersion)) + "." +
		                         std::to_string(GLAD_VERSION_MINOR(glVersion)) + ")."
#ifdef _WIN32
		                         + "\n\nEither install your graphic card's latest driver or "
		                           "https://apps.microsoft.com/detail/9NQPSL29BFFF."
#endif
		);
	}
#endif

	if (isMultisampleSupported_) {
		int openglMSAA;
		if (!SDL_GL_GetAttribute(SDL_GL_MULTISAMPLESAMPLES, &openglMSAA)) {
			internal::debug("Recreating window and OpenGL Context without Anti-Aliasing support.");
			SDL_GL_DestroyContext(impl->context);
			SDL_DestroyWindow(impl->sdlWindow);
			isMultisampleSupported_ = false;
			impl->sdlWindow = create();
			impl->context = SDL_GL_CreateContext(impl->sdlWindow);
#ifdef GLAD_GL
			gladLoadGL(reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress)); // NOLINT
#endif
		}
	}
#endif // JNGL_GPU_BACKEND

	if (fullscreen) {
		// SDL3 (unlike SDL2) doesn't wait for the window to become fullscreen, which can take a
		// while: macOS moves it into a Space of its own with an animation. Only then does the
		// window have its final size, which there is smaller than the display's if that has a
		// notch. Without waiting the first frames would be drawn for the display's size and the
		// scale factor, which can't change later, wouldn't fit the window. Does nothing where
		// becoming fullscreen is immediate.
		SDL_SyncWindow(impl->sdlWindow);
	}

	// This code was written for UWP, Emscripten and macOS (annoying HiDPI scaling by SDL2). On
	// Linux (GNOME) it results in the top of the window being cut off (by the header bar height?).
	// The bug seems to be fixed in newer SDL2 (or GNOME) versions.
	{
		assert(width_ == width);
		assert(height_ == height);
		// on some platforms (e.g. UWP or Emscripten) the size we specify for the window might be
		// ignored. Check if we actually got what we asked for and correct if not:
		SDL_GetWindowSize(impl->sdlWindow, &width, &height);
		if (width_ != width || height_ != height) {
			internal::debug("Wanted window dimensions {}x{}, but got {}x{} instead.", width_,
			                height_, width, height);
			// In fullscreen width_ and height_ are the desktop's, which can have a different aspect
			// ratio than what has been requested. If e.g. only the height is smaller than expected
			// (notch on macOS), the width might still be what limits the scale factor.
			const double oldScale = std::min(width_ / requestedWidth, height_ / requestedHeight);
			const double newScale = std::min(width / requestedWidth, height / requestedHeight);
			setScaleFactor(getScaleFactor() * newScale / oldScale);
			width_ = width;
			height_ = height;
		}
	}

	SDL_GetWindowSizeInPixels(impl->sdlWindow, &width_, &height_);
	impl->hidpiScaleFactor = static_cast<float>(width_) / static_cast<float>(width);
	setScaleFactor(getScaleFactor() * impl->hidpiScaleFactor);
	calculateCanvasSize(minAspectRatio, maxAspectRatio);

#ifdef JNGL_GPU_BACKEND
	// Brings up the device and swapchain at the aligned pixel size, gpuRenderer() works from here on
	// (e.g. in App::initGl below)
	createGpuRenderer(impl->sdlWindow);
	isMultisampleSupported_ = gpuRenderer().isMultisampleSupported();
#endif
	initGl();

	// Unlike SDL2, which implicitly enabled text input on desktop, SDL3 doesn't deliver
	// SDL_EVENT_TEXT_INPUT events until text input has been explicitly started. TextInputSession
	// (or, for old code that hasn't migrated yet, jngl::getTextInput()) is responsible for that;
	// jngl::showWindow() re-applies whichever of those was active right after constructing this
	// Window, since neither survives this Window being recreated (e.g. by toggling fullscreen).
}

Window::~Window() {
	releaseResources();
}

int Window::GetKeyCode(key::KeyType key) {
	switch (key) {
	case key::Left:
		return SDLK_LEFT;
	case key::Right:
		return SDLK_RIGHT;
	case key::Up:
		return SDLK_UP;
	case key::Down:
		return SDLK_DOWN;
	case key::Escape:
		return SDLK_ESCAPE;
	case key::BackSpace:
		return SDLK_BACKSPACE;
	case key::PageUp:
		return SDLK_PAGEUP;
	case key::PageDown:
		return SDLK_PAGEDOWN;
	case key::Return:
		return SDLK_RETURN;
	case key::Space:
		return SDLK_SPACE;
	case key::Home:
		return SDLK_HOME;
	case key::End:
		return SDLK_END;
	case key::Tab:
		return SDLK_TAB;
	case key::Clear:
		return SDLK_CLEAR;
	case key::Pause:
		return SDLK_PAUSE;
	case key::Delete:
		return SDLK_DELETE;
	case key::ControlL:
		return SDLK_LCTRL;
	case key::ControlR:
		return SDLK_RCTRL;
	case key::CapsLock:
		return SDLK_CAPSLOCK;
	case key::AltL:
		return SDLK_LALT;
	case key::AltR:
		return SDLK_RALT;
	case key::SuperL:
		return SDLK_LGUI;
	case key::SuperR:
		return SDLK_RGUI;
	case key::ShiftL:
		return SDLK_LSHIFT;
	case key::ShiftR:
		return SDLK_RSHIFT;
	case key::F1:
		return SDLK_F1;
	case key::F2:
		return SDLK_F2;
	case key::F3:
		return SDLK_F3;
	case key::F4:
		return SDLK_F4;
	case key::F5:
		return SDLK_F5;
	case key::F6:
		return SDLK_F6;
	case key::F7:
		return SDLK_F7;
	case key::F8:
		return SDLK_F8;
	case key::F9:
		return SDLK_F9;
	case key::F10:
		return SDLK_F10;
	case key::F11:
		return SDLK_F11;
	case key::F12:
		return SDLK_F12;
	default:
		return 0;
	}
}

bool Window::getKeyDown(const std::string& key) {
	return characterDown_[key];
}

bool Window::getKeyPressed(const std::string& key) {
	return characterPressed_[key];
}

void Window::UpdateInput() {
	textInput.clear();
	updateControllerStates();
	if (relativeMouseMode) {
		mousex_ = 0;
		mousey_ = 0;
	}
	if (impl->cursor != impl->currentCursor) {
		impl->currentCursor = impl->cursor;
		impl->sdlCursor.reset(SDL_CreateSystemCursor(impl->cursor));
		SDL_SetCursor(impl->sdlCursor.get());
	}
	SDL_Event event;
	while (SDL_PollEvent(&event)) {
		switch (event.type) {
		case SDL_EVENT_QUIT:
			quit();
			break;
		case SDL_EVENT_MOUSE_MOTION:
			if (relativeMouseMode) {
				mousex_ += event.motion.xrel;
				mousey_ += event.motion.yrel;
			} else {
				mousex_ = event.motion.x;
				mousey_ = event.motion.y;
			}
			break;
#ifndef __APPLE__ // Somehow the trackpad on a Macbook is handled as a touch screen?
		case SDL_EVENT_FINGER_UP:
		case SDL_EVENT_FINGER_CANCELED:
			impl->touches.erase(event.tfinger.fingerID);
			multitouch = impl->touches.size() > 1;
			if (impl->touches.empty()) {
				mouseDown_.at(0) = false;
				impl->primaryFingerId = nullopt;
			} else if (impl->primaryFingerId == event.tfinger.fingerID) {
				// Let the mouse position follow a finger that's still down. Important when going
				// from 2 fingers to 1, as getTouchPositions() switches to getMousePos() then.
				const auto& [id, pos] = *impl->touches.begin();
				impl->primaryFingerId = id;
				if (!relativeMouseMode) {
					mousex_ = jngl::round(pos.first);
					mousey_ = jngl::round(pos.second);
				}
			}
			break;
		case SDL_EVENT_FINGER_DOWN:
		case SDL_EVENT_FINGER_MOTION: {
			// tfinger is normalized to the window, mousex_ and mousey_ are in window coordinates
			// like event.motion (i.e. not multiplied by hidpiScaleFactor yet)
			const float windowWidth = static_cast<float>(actualWidth) / impl->hidpiScaleFactor;
			const float windowHeight = static_cast<float>(actualHeight) / impl->hidpiScaleFactor;
			const std::pair position{ event.tfinger.x * windowWidth,
				                      event.tfinger.y * windowHeight };
			if (event.type == SDL_EVENT_FINGER_DOWN) {
				if (impl->touches.empty()) {
					// Only the first finger presses the (emulated) left mouse button
					impl->primaryFingerId = event.tfinger.fingerID;
					mouseDown_.at(0) = true;
					mousePressed_.at(0) = true;
					needToBeSetFalse_.push(mousePressed_.data());
				}
				impl->touches[event.tfinger.fingerID] = position;
				multitouch = impl->touches.size() > 1;
			} else {
				const auto it = impl->touches.find(event.tfinger.fingerID);
				if (it == impl->touches.end()) {
					break; // e.g. went down before the window was created
				}
				it->second = position;
			}
			if (impl->primaryFingerId != event.tfinger.fingerID) {
				break;
			}
			if (relativeMouseMode) {
				mousex_ = jngl::round(event.tfinger.dx * windowWidth);
				mousey_ = jngl::round(event.tfinger.dy * windowHeight);
			} else {
				mousex_ = jngl::round(position.first);
				mousey_ = jngl::round(position.second);
			}
		} break;
#endif
		case SDL_EVENT_MOUSE_BUTTON_DOWN: {
			int button = -1;
			if (event.button.button == SDL_BUTTON_LEFT) {
				button = 0;
			}
			if (event.button.button == SDL_BUTTON_MIDDLE) {
				button = 1;
			}
			if (event.button.button == SDL_BUTTON_RIGHT) {
				button = 2;
			}
			if (button >= 0) {
				mouseDown_.at(button) = true;
				mousePressed_.at(button) = true;
				needToBeSetFalse_.push(&mousePressed_[button]);
			}
			break;
		}
		case SDL_EVENT_MOUSE_WHEEL: {
			mouseWheel += event.wheel.y;
			break;
		}
		case SDL_EVENT_MOUSE_BUTTON_UP: {
			int button = -1;
			if (event.button.button == SDL_BUTTON_LEFT) {
				button = 0;
			}
			if (event.button.button == SDL_BUTTON_MIDDLE) {
				button = 1;
			}
			if (event.button.button == SDL_BUTTON_RIGHT) {
				button = 2;
			}
			if (button >= 0) {
				mouseDown_.at(button) = false;
				mousePressed_.at(button) = false;
			}
			break;
		}
		case SDL_EVENT_TEXT_INPUT:
			textInput += event.text.text;
			internal::feedTextInput(event.text.text);
			break;
		case SDL_EVENT_KEY_DOWN: {
			static bool wasFullscreen = fullscreen_;
			if (event.key.repeat && fullscreen_ != wasFullscreen) {
				// SDL2 with Xorg has a bug, that it sends a key repeat event when toggling
				// fullscreen. So let's ignore the second event
				break;
			}
			wasFullscreen = fullscreen_;

			keyDown_[event.key.key] = true;
			keyPressed_[event.key.key] = true;
			const auto character = keyCharacter(event.key.key);
			if (!character.empty()) {
				const auto typed = getKeyDown(key::ShiftL) || getKeyDown(key::ShiftR)
				                       ? withShift(character)
				                       : character;
				characterDown_[typed] = true;
				characterPressed_[typed] = true;
				needToBeSetFalse_.push(&characterPressed_[typed]);
			}
			if (const auto type = keyTypeOf(event.key.key)) {
				addKeyPressed(*type);
			} else if (!character.empty()) {
				addKeyPressed(Key(character));
			}
			if (!event.key.repeat && event.key.key == SDLK_RETURN && getKeyDown(key::Alt)) {
				if (const auto& scene = getScene()) {
					scene->onToggleFullscreen();
				}
			}
			anyKeyPressed_ = true;
			break;
		}
		case SDL_EVENT_KEY_UP: {
			keyDown_[event.key.key] = false;
			keyPressed_[event.key.key] = false;
			if (const auto character = keyCharacter(event.key.key); !character.empty()) {
				// Shift might have been let go of in the meantime, or pressed
				characterDown_[character] = false;
				characterDown_[withShift(character)] = false;
			}
			break;
		}
		case SDL_EVENT_JOYSTICK_ADDED:
		case SDL_EVENT_JOYSTICK_REMOVED:
			if (controllerChangedCallback) {
				controllerChangedCallback();
			}
			for (const auto& job : jobs) {
				job->onControllersChanged();
			}
			if (currentWork_) {
				currentWork_->onControllersChanged();
			}
			break;
		case SDL_EVENT_WINDOW_RESIZED:
		case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
			int newWidth = 0;
			int newHeight = 0;
			SDL_GetWindowSizeInPixels(impl->sdlWindow, &newWidth, &newHeight);
			// Update hidpiScaleFactor in case the window moved to a screen with different scaling
			// (e.g. moving between a Retina and a non-Retina display on macOS):
			int logicalWidth = newWidth;
			int logicalHeight = newHeight;
			SDL_GetWindowSize(impl->sdlWindow, &logicalWidth, &logicalHeight);
			if (logicalWidth > 0) {
				impl->hidpiScaleFactor =
				    static_cast<float>(newWidth) / static_cast<float>(logicalWidth);
			}
#ifdef JNGL_GPU_BACKEND
			gpuRenderer().onResize(newWidth, newHeight);
#endif
			setActualSize(newWidth, newHeight);
		} break;
		case SDL_EVENT_DROP_FILE:
			if (event.drop.data) {
				std::filesystem::path path(event.drop.data);
				// SDL3 owns event.drop.data — do not free it manually
				assert(std::filesystem::exists(path));
				for (const auto& job : jobs) {
					job->onFileDrop(path);
				}
				if (currentWork_) {
					currentWork_->onFileDrop(path);
				}
			}
			break;
		case SDL_EVENT_WINDOW_MINIMIZED:
			if (const auto& scene = getScene()) {
				internal::debug("Window lost focus.");
				scene->onPauseEvent();
			}
			break;
		}
	}
}

void Window::SwapBuffers() {
#ifdef JNGL_GPU_BACKEND
	gpuRenderer().endFrame();
#else
	SDL_GL_SwapWindow(impl->sdlWindow);
#endif
}

void Window::SetMouseVisible(const bool visible) {
	isMouseVisible_ = visible;
	if (visible) {
		SDL_ShowCursor();
	} else {
		SDL_HideCursor();
	}
}

void Window::SetTitle(const std::string& title) {
	SDL_SetWindowTitle(impl->sdlWindow, title.c_str());
}

void Window::SetMouse(const int xposition, const int yposition) {
	SDL_WarpMouseInWindow(impl->sdlWindow,
	                      jngl::round(static_cast<float>(xposition) / impl->hidpiScaleFactor),
	                      jngl::round(static_cast<float>(yposition) / impl->hidpiScaleFactor));
}

void Window::SetRelativeMouseMode(const bool relative) {
	if (!SDL_SetWindowRelativeMouseMode(impl->sdlWindow, relative)) {
		throw std::runtime_error("Relative mouse mode not supported.");
	}
	relativeMouseMode = relative;
	if (relative) {
		mousex_ = 0;
		mousey_ = 0;
	} else {
		float fx = 0.f;
		float fy = 0.f;
		SDL_GetMouseState(&fx, &fy);
		mousex_ = jngl::round(fx);
		mousey_ = jngl::round(fy);
	}
}

void Window::setMouseConfined(const bool confined) {
	mouseConfined = confined;
	// SDL only grabs the mouse while the window has focus
	if (!SDL_SetWindowMouseGrab(impl->sdlWindow, confined)) {
		internal::warn("Couldn't confine the mouse to the window: {}", SDL_GetError());
	}
}

bool Window::hasFocus() const {
	return (SDL_GetWindowFlags(impl->sdlWindow) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

void Window::SetIcon(const std::string& filepath) {
	auto imageData = ImageData::load(filepath);
	const int CHANNELS = 4;
	const int pitch = CHANNELS * imageData->getWidth();
	SDL_Surface* surface = SDL_CreateSurfaceFrom(
		imageData->getWidth(), imageData->getHeight(), SDL_PIXELFORMAT_RGBA32,
		const_cast<uint8_t*>(imageData->pixels()) /* NOLINT */, pitch);

	if (surface == nullptr) {
		internal::error(SDL_GetError());
		return;
	}

	if (!SDL_SetWindowIcon(impl->sdlWindow, surface)) {
		internal::error(SDL_GetError());
	}
	SDL_DestroySurface(surface);
}

int getDesktopWidth() {
	setProcessSettings();
	SDL::handle();
	const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
	if (!mode) {
		throw std::runtime_error(SDL_GetError());
	}
	return mode->w;
}

int getDesktopHeight() {
	setProcessSettings();
	SDL::handle();
	const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
	if (!mode) {
		throw std::runtime_error(SDL_GetError());
	}
	return mode->h;
}

void Window::setFullscreen(bool f) {
	SDL_SetWindowFullscreen(impl->sdlWindow, f);
	fullscreen_ = f;
	if (!f && (SDL_GetWindowFlags(impl->sdlWindow) & SDL_WINDOW_RESIZABLE) == 0) {
		// The window has been created in fullscreen mode (e.g. in Release builds) and would keep
		// the desktop's size. Give it the size it would have gotten if it had been created
		// windowed instead and make it resizable, like it is in that case:
		SDL_SyncWindow(impl->sdlWindow); // resizing a fullscreen window has no effect
		SDL_SetWindowResizable(impl->sdlWindow, true);
		if (const auto screenSize = App::instance().getScreenSize()) {
			const double scaleFactor = internal::getWindowedScaleFactor(*screenSize);
			SDL_SetWindowSize(impl->sdlWindow,
			                  static_cast<int>(std::lround(screenSize->x * scaleFactor)),
			                  static_cast<int>(std::lround(screenSize->y * scaleFactor)));
			SDL_SetWindowPosition(impl->sdlWindow, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
		}
	}
}

namespace {
SDL_TextInputType toSdl(const TextInputType type) {
	switch (type) {
	case TextInputType::Password:
		return SDL_TEXTINPUT_TYPE_TEXT_PASSWORD_HIDDEN;
	case TextInputType::Number:
		return SDL_TEXTINPUT_TYPE_NUMBER;
	case TextInputType::Email:
		return SDL_TEXTINPUT_TYPE_TEXT_EMAIL;
	case TextInputType::Text:
		break;
	}
	return SDL_TEXTINPUT_TYPE_TEXT;
}
} // namespace

void Window::startTextInputSession(const TextInputType type) {
	const SDL_PropertiesID props = SDL_CreateProperties();
	SDL_SetNumberProperty(props, SDL_PROP_TEXTINPUT_TYPE_NUMBER, toSdl(type));
	SDL_StartTextInputWithProperties(impl->sdlWindow, props);
	SDL_DestroyProperties(props);
}

void Window::stopTextInputSession() {
	SDL_StopTextInput(impl->sdlWindow);
}

void Window::setTextInputArea(const Rect area, const double cursor) {
	// area and cursor are in JNGL Screen coordinates, while SDL expects window coordinates: (0, 0)
	// at the top left of the window and not scaled by the display's pixel density. So this is the
	// inverse of what getMouseX()/getMouseY() do to SDL's coordinates.
	const auto toWindowX = [this](const double v) {
		return v * getScaleFactor() * actualCanvasWidth / canvasWidth / impl->hidpiScaleFactor;
	};
	const auto toWindowY = [this](const double v) {
		return v * getScaleFactor() * actualCanvasHeight / canvasHeight / impl->hidpiScaleFactor;
	};
	const double letterboxX = (actualWidth - actualCanvasWidth) / 2. / impl->hidpiScaleFactor;
	const double letterboxY = (actualHeight - actualCanvasHeight) / 2. / impl->hidpiScaleFactor;
	const SDL_Rect rect{
		.x = jngl::round(toWindowX(area.pos.x + getScreenWidth() / 2) + letterboxX),
		.y = jngl::round(toWindowY(area.pos.y + getScreenHeight() / 2) + letterboxY),
		.w = jngl::round(toWindowX(area.size.x)),
		.h = jngl::round(toWindowY(area.size.y)),
	};
	SDL_SetTextInputArea(impl->sdlWindow, &rect, jngl::round(toWindowX(cursor)));
}

std::vector<Vec2> Window::getTouchPositions() const {
	std::vector<Vec2> positions;
	positions.reserve(impl->touches.size());
	for (const auto& [id, pos] : impl->touches) {
		// Like getMouseX(), getMouseY() and jngl::getMousePos()
		const float x = (pos.first * impl->hidpiScaleFactor -
		                 static_cast<float>(actualWidth - actualCanvasWidth) / 2) *
		                (static_cast<float>(canvasWidth) / static_cast<float>(actualCanvasWidth));
		const float y = (pos.second * impl->hidpiScaleFactor -
		                 static_cast<float>(actualHeight - actualCanvasHeight) / 2) *
		                (static_cast<float>(canvasHeight) / static_cast<float>(actualCanvasHeight));
		positions.emplace_back(x / getScaleFactor() - getScreenWidth() / 2,
		                       y / getScaleFactor() - getScreenHeight() / 2);
	}
	return positions;
}

int Window::getMouseX() const {
	if (relativeMouseMode) {
		return static_cast<int>(static_cast<float>(mousex_) * impl->hidpiScaleFactor);
	}
	return jngl::round((static_cast<float>(mousex_) * impl->hidpiScaleFactor -
	                    static_cast<float>(actualWidth - actualCanvasWidth) / 2) *
	                   (static_cast<float>(canvasWidth) / static_cast<float>(actualCanvasWidth)));
}

int Window::getMouseY() const {
	if (relativeMouseMode) {
		return static_cast<int>(static_cast<float>(mousey_) * impl->hidpiScaleFactor);
	}
	return jngl::round((static_cast<float>(mousey_) * impl->hidpiScaleFactor -
	                    static_cast<float>(actualHeight - actualCanvasHeight) / 2) *
	                   (static_cast<float>(canvasHeight) / static_cast<float>(actualCanvasHeight)));
}

void setCursor(Cursor type) {
	switch (type) {
	case Cursor::ARROW:
		pWindow->impl->cursor = SDL_SYSTEM_CURSOR_DEFAULT;
		break;
	case Cursor::I:
		pWindow->impl->cursor = SDL_SYSTEM_CURSOR_TEXT;
		break;
	case Cursor::CROSSHAIR:
		pWindow->impl->cursor = SDL_SYSTEM_CURSOR_CROSSHAIR;
		break;
#if SDL_VERSION_ATLEAST(3, 5, 0)
	case Cursor::GRAB:
		pWindow->impl->cursor = SDL_SYSTEM_CURSOR_GRAB;
		break;
	case Cursor::GRABBING:
		pWindow->impl->cursor = SDL_SYSTEM_CURSOR_GRABBING;
		break;
#else
	// Older versions of SDL don't have these, the closest are a pointing hand and a four pointed
	// arrow
	case Cursor::GRAB:
		pWindow->impl->cursor = SDL_SYSTEM_CURSOR_POINTER;
		break;
	case Cursor::GRABBING:
		pWindow->impl->cursor = SDL_SYSTEM_CURSOR_MOVE;
		break;
	case Cursor::POINTER:
		pWindow->impl->cursor = SDL_SYSTEM_CURSOR_POINTER;
		break;
#endif
	};
}

void errorMessage(const std::string& text) {
	// Log it as well, so that it can be found in the terminal's output or a log file after the
	// message box has been closed, or if it couldn't be shown at all.
	internal::error(text);

	SDL_Window* sdlWindow = nullptr;
	bool old;
	Window* window = pWindow.get();
	if (window) {
		old = window->getMouseVisible();
		window->SetMouseVisible(true);
		sdlWindow = window->impl->sdlWindow;
	}
	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Error", text.c_str(), sdlWindow);
	if (window) {
		window->SetMouseVisible(old);
	}
}

} // namespace jngl
