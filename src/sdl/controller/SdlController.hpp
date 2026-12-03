// Copyright 2017-2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt

#pragma once

#include "../../jngl/Controller.hpp"

#include "../sdl.hpp"

#include <cstdint>

namespace jngl {

class SdlController : public Controller {
public:
	SdlController(SDL_Joystick*, SDL_JoystickID);
	SdlController(const SdlController&) = delete;
	SdlController& operator=(const SdlController&) = delete;
	SdlController(SdlController&&) = delete;
	SdlController& operator=(SdlController&&) = delete;
	~SdlController() override;
	bool down(controller) const override;
	void rumble(float, std::chrono::milliseconds) override;

	bool is(SDL_Joystick*) const;

private:
	float stateImpl(controller) const override;
	float stateWithoutDeadzone(controller) const;

	SDL_Joystick* handle;
	SDL_Gamepad* gameController = nullptr;
	SDL_Haptic* haptic = nullptr;

	enum class Model : uint8_t {
		XBOX,
		XBOX_WIRED,
		DS4,
		UNKNOWN,
	};
	Model model = Model::UNKNOWN;
};

} // namespace jngl
