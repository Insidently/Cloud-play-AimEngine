#pragma once

#include "input/PadState.h"

#include <cstdint>
#include <string>
#include <vector>

namespace input {

class XInputSource
{
public:
	void Poll();

	const PadState& State() const { return state_; }
	int Slot() const { return slot_; }

	// The virtual pad shows up as an XInput device as well; never read from it.
	void SetExcludedSlot(int slot) { excludedSlot_ = slot; }
	void SetPreferredSlot(int slot) { preferredSlot_ = slot; }

	// Slots merged into the pad. An empty list means every present pad is
	// merged; the excluded slot is always skipped.
	void SetEnabledSlots(const std::vector<int>& slots) { enabledSlots_ = slots; }
	const std::vector<int>& EnabledSlots() const { return enabledSlots_; }

	bool SlotEnabled(int slot) const
	{
		if (slot == excludedSlot_)
			return false;
		if (enabledSlots_.empty())
			return true;
		for (int value : enabledSlots_)
		{
			if (value == slot)
				return true;
		}
		return false;
	}

	void SetRumble(uint8_t left, uint8_t right);
	void ClearRumble();

private:
	PadState state_;
	int slot_ = -1;
	int excludedSlot_ = -1;
	int preferredSlot_ = -1;
	std::vector<int> enabledSlots_;
	uint8_t lastRumbleLeft_ = 0;
	uint8_t lastRumbleRight_ = 0;

	// Used to follow the pad the player is actually holding when more than one
	// physical controller is connected.
	uint64_t tick_ = 0;
	uint64_t lastActive_[XUSER_MAX_COUNT]{};
	int rumbleSlot_ = -1;
	std::wstring mergedSignature_;
};

}
