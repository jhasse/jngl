// Copyright 2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt

/// Test that the screen has the size of jngl::AppParameters::screenSize in fullscreen
///
/// This is mainly for MacBooks with a notch, where the window is less high than the desktop. The
/// width is what limits the scale factor there, so it must not get smaller because of that.
///
/// It's not a unit test, because macOS might not let a window become fullscreen if the process had
/// other windows before, e.g. the ones of the other tests.

#include <cmath>
#include <jngl.hpp>
#include <jngl/init.hpp>

const jngl::Vec2 SCREEN_SIZE(1280, 720);

struct MyScene : jngl::Scene {
	void draw() const override {
	}
	void step() override {
		const auto size = jngl::getScreenSize();
		// The canvas consists of whole pixels, so there can be a small difference.
		if (std::abs(size.x - SCREEN_SIZE.x) > 2 || std::abs(size.y - SCREEN_SIZE.y) > 2) {
			jngl::error("The screen is {}x{} instead of {}x{}", size.x, size.y, SCREEN_SIZE.x,
			            SCREEN_SIZE.y);
			jngl::forceQuit(1);
		} else {
			jngl::forceQuit(0);
		}
	}
};

jngl::AppParameters jnglInit() {
	jngl::AppParameters params;
	params.screenSize = SCREEN_SIZE;
	params.fullscreen = true;
	params.start = []() { return std::make_shared<MyScene>(); };
	return params;
}
