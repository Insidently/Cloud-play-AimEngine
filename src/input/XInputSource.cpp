#include "input/XInputSource.h"

#include "util/Log.h"

#include <algorithm>
#include <cstdlib>
#include <string>

namespace input {

namespace {

bool HasActivity(const XINPUT_GAMEPAD& gamepad)
{
	constexpr SHORT kStickThreshold = 2000;
	constexpr BYTE kTriggerThreshold = 8;

	return gamepad.wButtons != 0
		|| gamepad.bLeftTrigger > kTriggerThreshold
		|| gamepad.bRightTrigger > kTriggerThreshold
		|| gamepad.sThumbLX > kStickThreshold || gamepad.sThumbLX < -kStickThreshold
		|| gamepad.sThumbLY > kStickThreshold || gamepad.sThumbLY < -kStickThreshold
		|| gamepad.sThumbRX > kStickThreshold || gamepad.sThumbRX < -kStickThreshold
		|| gamepad.sThumbRY > kStickThreshold || gamepad.sThumbRY < -kStickThreshold;
}

}

void XInputSource::Poll()
{
	++tick_;

	XINPUT_STATE states[XUSER_MAX_COUNT]{};
	bool connected[XUSER_MAX_COUNT]{};
	bool mergedIn[XUSER_MAX_COUNT]{};

	for (int i = 0; i < XUSER_MAX_COUNT; ++i)
	{
		if (i == excludedSlot_)
			continue;
		if (XInputGetState(static_cast<DWORD>(i), &states[i]) != ERROR_SUCCESS)
			continue;

		connected[i] = true;
		if (HasActivity(states[i].Gamepad))
			lastActive_[i] = tick_;
		mergedIn[i] = SlotEnabled(i);
	}

	// Merge every enabled pad: buttons OR together, triggers take the larger
	// value, and each axis follows whichever stick is pushed further. This is
	// what lets a handheld's built-in pad and an external controller drive the
	// same virtual pad at once.
	PadState merged{};
	int firstMerged = -1;
	int rumbleSlot = -1;
	uint64_t rumbleActivity = 0;
	std::wstring mergedList;

	for (int i = 0; i < XUSER_MAX_COUNT; ++i)
	{
		if (!connected[i] || !mergedIn[i])
			continue;

		const XINPUT_GAMEPAD& pad = states[i].Gamepad;

		if (firstMerged < 0)
			firstMerged = i;

		if (lastActive_[i] > rumbleActivity)
		{
			rumbleActivity = lastActive_[i];
			rumbleSlot = i;
		}

		if (!mergedList.empty())
			mergedList += L",";
		mergedList += std::to_wstring(i + 1);

		merged.buttons |= pad.wButtons;
		merged.leftTrigger = (std::max)(merged.leftTrigger, pad.bLeftTrigger);
		merged.rightTrigger = (std::max)(merged.rightTrigger, pad.bRightTrigger);

		auto pick = [](SHORT current, SHORT candidate)
		{
			return (std::abs(static_cast<int>(candidate)) > std::abs(static_cast<int>(current)))
				? candidate
				: current;
		};

		merged.leftX = pick(merged.leftX, pad.sThumbLX);
		merged.leftY = pick(merged.leftY, pad.sThumbLY);
		merged.rightX = pick(merged.rightX, pad.sThumbRX);
		merged.rightY = pick(merged.rightY, pad.sThumbRY);
	}

	if (firstMerged < 0)
	{
		if (slot_ >= 0)
		{
			util::Log(L"Controller %d disconnected", slot_);
			slot_ = -1;
			state_ = PadState{};
		}
		mergedSignature_.clear();
		return;
	}

	merged.connected = true;
	slot_ = preferredSlot_ >= 0 && connected[preferredSlot_] && mergedIn[preferredSlot_]
		? preferredSlot_
		: firstMerged;
	if (rumbleSlot >= 0)
		rumbleSlot_ = rumbleSlot;

	state_ = merged;

	if (mergedList != mergedSignature_)
	{
		mergedSignature_ = mergedList;
		util::Log(L"Merging XInput pad(s): %ls", mergedList.c_str());
	}
}

void XInputSource::SetRumble(uint8_t left, uint8_t right)
{
	const int target = rumbleSlot_ >= 0 ? rumbleSlot_ : slot_;
	if (target < 0)
		return;
	if (left == lastRumbleLeft_ && right == lastRumbleRight_)
		return;

	XINPUT_VIBRATION vibration{};
	vibration.wLeftMotorSpeed = static_cast<WORD>(left) * 257;
	vibration.wRightMotorSpeed = static_cast<WORD>(right) * 257;
	XInputSetState(static_cast<DWORD>(target), &vibration);

	lastRumbleLeft_ = left;
	lastRumbleRight_ = right;
}

void XInputSource::ClearRumble()
{
	SetRumble(0, 0);
}

}
