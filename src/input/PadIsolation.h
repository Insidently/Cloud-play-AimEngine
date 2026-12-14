#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace input {

// A gaming HID device as reported by HidHide, for the pad settings list.
struct GamingDevice
{
	std::wstring friendlyName;
	std::wstring instancePath;

	// XInput opens the parent container (USB/BTHLE) directly instead of the
	// HID child, so both have to be hidden for the game to stop seeing it.
	std::wstring baseContainerPath;

	bool hidden = false;
	bool virtualPad = false;
};

// Makes the physical controllers visible to this process only, so the game
// receives nothing but the ViGEm virtual pad. Backed by the installed HidHide
// client; whatever was hidden by this call is restored by Release().
class PadIsolation
{
public:
	// Registers this executable as allowed, hides every present gaming HID
	// device except the virtual pad and switches cloaking on. Returns false
	// when HidHide is missing or its configuration is locked.
	bool Apply(const std::filesystem::path& executable, std::wstring& status);

	// Hides pads that appeared after Apply (a controller switched on later).
	void Refresh();

	void Release();

	// Manual control, used by the PADS tab. Hides or shows both the HID
	// instance and its base container.
	bool Available();
	bool ListGamingDevices(std::vector<GamingDevice>& devices, std::wstring& error);
	bool SetDeviceHidden(const std::wstring& instancePath, const std::wstring& baseContainerPath,
		bool hidden, std::wstring& error);

private:
	// Undoes anything recorded by a previous run that did not shut down
	// cleanly, so a crash cannot leave the pads hidden forever.
	void RestoreRecorded();
	void SaveState();

	std::filesystem::path cli_;
	std::filesystem::path statePath_;
	std::vector<std::wstring> hidden_;
	std::vector<std::wstring> keepVisible_;
	bool cloaked_ = false;
};

}
