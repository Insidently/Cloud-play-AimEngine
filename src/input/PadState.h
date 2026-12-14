#pragma once

#include <windows.h>
#include <XInput.h>

#include <cstdint>

namespace input {

struct PadState
{
	uint16_t buttons = 0;
	uint8_t leftTrigger = 0;
	uint8_t rightTrigger = 0;
	int16_t leftX = 0;
	int16_t leftY = 0;
	int16_t rightX = 0;
	int16_t rightY = 0;
	bool connected = false;
};

}
