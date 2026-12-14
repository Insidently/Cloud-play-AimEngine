#include "input/VirtualPad.h"

#include "util/Log.h"

#include <cstdio>

namespace input {

VirtualPad::~VirtualPad()
{
	Stop();
}

std::wstring VirtualPad::DescribeError(VIGEM_ERROR error)
{
	switch (error)
	{
	case VIGEM_ERROR_NONE: return L"ok";
	case VIGEM_ERROR_BUS_NOT_FOUND: return L"ViGEmBus driver not installed";
	case VIGEM_ERROR_NO_FREE_SLOT: return L"no free virtual controller slot";
	case VIGEM_ERROR_INVALID_TARGET: return L"invalid target";
	case VIGEM_ERROR_REMOVAL_FAILED: return L"target removal failed";
	case VIGEM_ERROR_ALREADY_CONNECTED: return L"bus already connected";
	case VIGEM_ERROR_TARGET_UNINITIALIZED: return L"target not initialised";
	case VIGEM_ERROR_TARGET_NOT_PLUGGED_IN: return L"target not plugged in";
	case VIGEM_ERROR_BUS_VERSION_MISMATCH: return L"ViGEmBus version mismatch";
	case VIGEM_ERROR_BUS_ACCESS_FAILED: return L"ViGEmBus access failed";
	case VIGEM_ERROR_NOT_SUPPORTED: return L"operation not supported by driver";
	case VIGEM_ERROR_TIMED_OUT: return L"driver timed out";
	default:
	{
		wchar_t buffer[64]{};
		swprintf_s(buffer, L"ViGEmBus error 0x%08X", static_cast<unsigned>(error));
		return buffer;
	}
	}
}

bool VirtualPad::Start()
{
	if (connected_)
		return true;

	client_ = vigem_alloc();
	if (client_ == nullptr)
	{
		status_ = L"ViGEm allocation failed";
		return false;
	}

	const VIGEM_ERROR connectResult = vigem_connect(client_);
	if (!VIGEM_SUCCESS(connectResult))
	{
		status_ = DescribeError(connectResult);
		util::Log(L"ViGEm connect failed: %ls", status_.c_str());
		vigem_free(client_);
		client_ = nullptr;
		return false;
	}

	target_ = vigem_target_x360_alloc();
	if (target_ == nullptr)
	{
		status_ = L"Virtual controller allocation failed";
		vigem_disconnect(client_);
		vigem_free(client_);
		client_ = nullptr;
		return false;
	}

	const VIGEM_ERROR addResult = vigem_target_add(client_, target_);
	if (!VIGEM_SUCCESS(addResult))
	{
		status_ = DescribeError(addResult);
		util::Log(L"ViGEm target add failed: %ls", status_.c_str());
		vigem_target_free(target_);
		target_ = nullptr;
		vigem_disconnect(client_);
		vigem_free(client_);
		client_ = nullptr;
		return false;
	}

	const VIGEM_ERROR notifyResult =
		vigem_target_x360_register_notification(client_, target_, &VirtualPad::OnNotification, this);
	if (!VIGEM_SUCCESS(notifyResult))
		util::Log(L"ViGEm rumble notification unavailable: %ls", DescribeError(notifyResult).c_str());

	connected_ = true;
	status_ = L"Virtual Xbox 360 pad attached";

	XUSB_REPORT report;
	XUSB_REPORT_INIT(&report);
	vigem_target_x360_update(client_, target_, report);

	RefreshUserIndex();
	util::Log(L"Virtual pad attached (user index %d)", userIndex_);
	return true;
}

void VirtualPad::Stop()
{
	if (client_ == nullptr)
		return;

	if (target_ != nullptr)
	{
		vigem_target_x360_unregister_notification(target_);

		if (connected_)
			vigem_target_remove(client_, target_);

		vigem_target_free(target_);
		target_ = nullptr;
	}

	vigem_disconnect(client_);
	vigem_free(client_);
	client_ = nullptr;

	connected_ = false;
	userIndex_ = -1;
	status_ = L"Stopped";
}

void VirtualPad::Update(const PadState& state)
{
	if (!Ready())
		return;

	XUSB_REPORT report;
	report.wButtons = state.buttons;
	report.bLeftTrigger = state.leftTrigger;
	report.bRightTrigger = state.rightTrigger;
	report.sThumbLX = state.leftX;
	report.sThumbLY = state.leftY;
	report.sThumbRX = state.rightX;
	report.sThumbRY = state.rightY;

	const VIGEM_ERROR result = vigem_target_x360_update(client_, target_, report);
	if (!VIGEM_SUCCESS(result))
	{
		status_ = DescribeError(result);
		util::Log(L"Virtual pad update failed: %ls", status_.c_str());
	}
}

void VirtualPad::RefreshUserIndex()
{
	if (!Ready())
	{
		userIndex_ = -1;
		return;
	}

	ULONG index = 0;
	if (VIGEM_SUCCESS(vigem_target_x360_get_user_index(client_, target_, &index)))
		userIndex_ = static_cast<int>(index);
	else
		userIndex_ = -1;
}

bool VirtualPad::ConsumeRumble(uint8_t& left, uint8_t& right)
{
	if (!rumblePending_.exchange(false))
		return false;

	left = rumbleLeft_.load();
	right = rumbleRight_.load();
	return true;
}

VOID CALLBACK VirtualPad::OnNotification(PVIGEM_CLIENT, PVIGEM_TARGET, UCHAR largeMotor,
	UCHAR smallMotor, UCHAR, LPVOID userData)
{
	auto* self = static_cast<VirtualPad*>(userData);
	if (self == nullptr)
		return;

	self->rumbleLeft_.store(largeMotor);
	self->rumbleRight_.store(smallMotor);
	self->rumblePending_.store(true);
}

}
