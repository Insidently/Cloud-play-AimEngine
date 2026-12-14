#pragma once

#include "input/PadState.h"

#include <atomic>
#include <string>

#include <windows.h>
#include <ViGEm/Common.h>
#include <ViGEm/Client.h>

namespace input {

// Feeds a virtual Xbox 360 pad through ViGEmBus. When the bus driver is not
// installed the app still runs, it just cannot forward input.
class VirtualPad
{
public:
	~VirtualPad();

	bool Start();
	void Stop();

	bool Ready() const { return connected_ && target_ != nullptr; }
	const std::wstring& Status() const { return status_; }

	void Update(const PadState& state);
	void RefreshUserIndex();
	int UserIndex() const { return userIndex_; }

	bool ConsumeRumble(uint8_t& left, uint8_t& right);
	void SetHapticsEnabled(bool enabled) { hapticsEnabled_ = enabled; }
	bool HapticsEnabled() const { return hapticsEnabled_; }

private:
	static VOID CALLBACK OnNotification(PVIGEM_CLIENT client, PVIGEM_TARGET target,
		UCHAR largeMotor, UCHAR smallMotor, UCHAR ledNumber, LPVOID userData);

	static std::wstring DescribeError(VIGEM_ERROR error);

	PVIGEM_CLIENT client_ = nullptr;
	PVIGEM_TARGET target_ = nullptr;
	bool connected_ = false;
	bool hapticsEnabled_ = true;
	std::wstring status_ = L"Not started";

	std::atomic<uint8_t> rumbleLeft_{0};
	std::atomic<uint8_t> rumbleRight_{0};
	std::atomic<bool> rumblePending_{false};

	int userIndex_ = -1;
};

}
