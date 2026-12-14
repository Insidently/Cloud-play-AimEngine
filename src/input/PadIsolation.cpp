#include "input/PadIsolation.h"

#include "util/Log.h"

#include <windows.h>
#include <setupapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cwctype>
#include <fstream>
#include <sstream>
#include <set>

namespace input {

namespace {

constexpr wchar_t kRegistryKey[] = L"SOFTWARE\\Nefarius Software Solutions e.U.\\HidHide";

std::wstring ToLower(std::wstring value)
{
	for (auto& c : value)
		c = static_cast<wchar_t>(std::towlower(c));
	return value;
}

std::wstring Narrow(const std::string& value)
{
	if (value.empty())
		return {};

	const int size = MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), nullptr, 0);
	if (size <= 0)
		return {};

	std::wstring result(static_cast<size_t>(size), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), result.data(), size);
	return result;
}

bool FileExists(const std::filesystem::path& path)
{
	std::error_code ec;
	return !path.empty() && std::filesystem::is_regular_file(path, ec);
}

// The configuration client takes the driver's configuration session, after
// which every CLI command fails with access denied until it is closed.
bool ConfigurationClientRunning()
{
	HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (snapshot == INVALID_HANDLE_VALUE)
		return false;

	PROCESSENTRY32W entry{};
	entry.dwSize = sizeof(entry);

	bool running = false;
	if (Process32FirstW(snapshot, &entry))
	{
		do
		{
			if (_wcsicmp(entry.szExeFile, L"HidHideClient.exe") == 0)
			{
				running = true;
				break;
			}
		} while (Process32NextW(snapshot, &entry));
	}

	CloseHandle(snapshot);
	return running;
}

std::wstring AccessError()
{
	return ConfigurationClientRunning()
		? L"HidHide is locked by the Configuration Client - close it"
		: L"HidHide denied access";
}

std::filesystem::path LocateClient()
{
	// The installer records its install root here.
	wchar_t recorded[MAX_PATH * 4]{};
	DWORD bytes = sizeof(recorded);
	if (RegGetValueW(HKEY_LOCAL_MACHINE, kRegistryKey, L"Path", RRF_RT_REG_SZ,
		nullptr, recorded, &bytes) == ERROR_SUCCESS)
	{
		const std::filesystem::path candidate =
			std::filesystem::path(recorded) / L"x64" / L"HidHideCLI.exe";
		if (FileExists(candidate))
			return candidate;
	}

	const std::filesystem::path fallbacks[] = {
		L"C:\\Program Files\\Nefarius Software Solutions\\HidHide\\x64\\HidHideCLI.exe",
		L"C:\\Program Files (x86)\\Nefarius Software Solutions\\HidHide\\x64\\HidHideCLI.exe",
	};

	for (const auto& candidate : fallbacks)
	{
		if (FileExists(candidate))
			return candidate;
	}

	return {};
}

bool Contains(const std::wstring& haystack, const std::wstring& needle);

bool RunClientOnce(const std::filesystem::path& cli, const std::wstring& arguments,
	std::wstring& output, DWORD& exitCode)
{
	output.clear();
	exitCode = 0;

	SECURITY_ATTRIBUTES attributes{};
	attributes.nLength = sizeof(attributes);
	attributes.bInheritHandle = TRUE;

	HANDLE readPipe = nullptr;
	HANDLE writePipe = nullptr;
	if (!CreatePipe(&readPipe, &writePipe, &attributes, 0))
		return false;

	SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

	STARTUPINFOW startup{};
	startup.cb = sizeof(startup);
	startup.dwFlags = STARTF_USESTDHANDLES;
	startup.hStdOutput = writePipe;
	startup.hStdError = writePipe;

	PROCESS_INFORMATION process{};
	std::wstring command = L"\"" + cli.wstring() + L"\" " + arguments;
	std::vector<wchar_t> mutableCommand(command.begin(), command.end());
	mutableCommand.push_back(L'\0');

	const BOOL started = CreateProcessW(nullptr, mutableCommand.data(), nullptr, nullptr, TRUE,
		CREATE_NO_WINDOW, nullptr, cli.parent_path().c_str(), &startup, &process);

	CloseHandle(writePipe);

	if (!started)
	{
		CloseHandle(readPipe);
		return false;
	}

	char buffer[4096];
	DWORD read = 0;
	std::string raw;
	while (ReadFile(readPipe, buffer, sizeof(buffer), &read, nullptr) && read > 0)
		raw.append(buffer, read);

	WaitForSingleObject(process.hProcess, 15000);
	GetExitCodeProcess(process.hProcess, &exitCode);

	CloseHandle(process.hThread);
	CloseHandle(process.hProcess);
	CloseHandle(readPipe);

	output = Narrow(raw);
	return true;
}

// The driver's configuration session is exclusive, so a concurrent call (this
// app's own periodic sweep, the configuration GUI, another tool) can fail with
// access denied. Retry briefly before reporting a lock.
bool RunClient(const std::filesystem::path& cli, const std::wstring& arguments,
	std::wstring& output, DWORD& exitCode)
{
	for (int attempt = 0; attempt < 4; ++attempt)
	{
		output.clear();
		exitCode = 0;

		if (!RunClientOnce(cli, arguments, output, exitCode))
			return false;
		if (exitCode == 0 || !Contains(output, L"access is denied"))
			return true;

		Sleep(120);
	}

	return true;
}

bool Contains(const std::wstring& haystack, const std::wstring& needle)
{
	return ToLower(haystack).find(needle) != std::wstring::npos;
}

bool HidePath(const std::filesystem::path& cli, const std::wstring& path,
	std::vector<std::wstring>& hidden, std::wstring& output, DWORD& exitCode)
{
	if (path.empty())
		return false;
	if (std::find(hidden.begin(), hidden.end(), path) != hidden.end())
		return true;

	RunClient(cli, L"--dev-hide \"" + path + L"\"", output, exitCode);
	if (exitCode != 0)
		return false;

	hidden.push_back(path);
	return true;
}

// The client prints JSON, so backslashes in device paths arrive escaped.
std::wstring Unescape(const std::wstring& value)
{
	std::wstring result;
	result.reserve(value.size());

	for (size_t i = 0; i < value.size(); ++i)
	{
		if (value[i] == L'\\' && i + 1 < value.size())
		{
			result.push_back(value[++i]);
			continue;
		}
		result.push_back(value[i]);
	}

	return result;
}

// The ViGEm pad enumerates as an Xbox 360 controller, so it must stay visible.
bool IsVirtualPad(const std::wstring& instancePath)
{
	return Contains(instancePath, L"vid_045e&pid_028e");
}

// The 4 hex digits of the VID and PID in an instance path.
bool VendorProductIds(const std::wstring& instancePath, std::wstring& vendor, std::wstring& product)
{
	const std::wstring lower = ToLower(instancePath);
	const size_t vid = lower.find(L"vid_");
	const size_t pid = lower.find(L"pid_", vid == std::wstring::npos ? 0 : vid);
	if (vid == std::wstring::npos || pid == std::wstring::npos
		|| vid + 8 > lower.size() || pid + 8 > lower.size())
	{
		return false;
	}

	vendor = lower.substr(vid + 4, 4);
	product = lower.substr(pid + 4, 4);
	return true;
}

// Bluetooth pads also expose a BTHLEDEVICE node through which XInput reaches
// them; the container alone does not block them. Those nodes spell the ids as
// "DEV_VID&02045E_PID&0B13", so only the digits are matched.
std::vector<std::wstring> BluetoothNodesFor(const std::wstring& instancePath)
{
	std::vector<std::wstring> nodes;

	std::wstring vendor;
	std::wstring product;
	if (!VendorProductIds(instancePath, vendor, product))
		return nodes;

	HDEVINFO set = SetupDiGetClassDevsW(nullptr, nullptr, nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
	if (set == INVALID_HANDLE_VALUE)
		return nodes;

	SP_DEVINFO_DATA data{};
	data.cbSize = sizeof(data);

	for (DWORD index = 0; SetupDiEnumDeviceInfo(set, index, &data); ++index)
	{
		wchar_t id[512]{};
		if (!SetupDiGetDeviceInstanceIdW(set, &data, id, 512, nullptr))
			continue;

		const std::wstring instance = id;
		const std::wstring lower = ToLower(instance);

		// Only the HID-over-GATT service carries the gamepad; hiding the other
		// Bluetooth services (battery, device information) would break them.
		if (lower.rfind(L"bthledevice\\{00001812", 0) != 0)
			continue;
		if (lower.find(vendor) == std::wstring::npos || lower.find(product) == std::wstring::npos)
			continue;
		if (IsVirtualPad(instance))
			continue;

		nodes.push_back(instance);
	}

	SetupDiDestroyDeviceInfoList(set);
	return nodes;
}

// Every instance path that has to be hidden for one physical pad.
std::vector<std::wstring> PathsForDevice(const std::wstring& instancePath,
	const std::wstring& baseContainerPath)
{
	std::vector<std::wstring> paths;
	paths.push_back(instancePath);

	if (!baseContainerPath.empty() && baseContainerPath != instancePath)
		paths.push_back(baseContainerPath);

	for (const auto& node : BluetoothNodesFor(instancePath))
	{
		if (std::find(paths.begin(), paths.end(), node) == paths.end())
			paths.push_back(node);
	}

	return paths;
}

struct DeviceEntry
{
	std::wstring friendlyName;
	std::wstring instancePath;
	std::wstring baseContainerPath;
};

std::vector<DeviceEntry> ParsePresentDevices(const std::wstring& text)
{
	std::vector<DeviceEntry> devices;
	const std::wstring presentKey = L"\"present\"";
	const std::wstring pathKey = L"\"deviceInstancePath\"";
	const std::wstring containerKey = L"\"baseContainerDeviceInstancePath\"";

	auto readValue = [&](size_t keyPosition) -> std::wstring
	{
		const size_t colon = text.find(L':', keyPosition);
		if (colon == std::wstring::npos)
			return {};

		const size_t open = text.find(L'"', colon);
		if (open == std::wstring::npos)
			return {};

		const size_t close = text.find(L'"', open + 1);
		if (close == std::wstring::npos)
			return {};

		return Unescape(text.substr(open + 1, close - open - 1));
	};

	size_t position = 0;
	std::wstring sectionName;
	while (true)
	{
		const size_t present = text.find(presentKey, position);
		if (present == std::wstring::npos)
			break;

		const size_t nameKey = text.find(L"\"friendlyName\"", position);
		if (nameKey != std::wstring::npos && nameKey < present)
		{
			sectionName = readValue(nameKey);
			position = nameKey + 14;
			continue;
		}

		const size_t presentColon = text.find(L':', present);
		if (presentColon == std::wstring::npos)
			break;

		size_t valuePosition = presentColon + 1;
		while (valuePosition < text.size()
			&& (text[valuePosition] == L' ' || text[valuePosition] == L'\t'
				|| text[valuePosition] == L'\r' || text[valuePosition] == L'\n'))
		{
			++valuePosition;
		}
		const bool isPresent = text.compare(valuePosition, 4, L"true") == 0;

		const size_t path = text.find(pathKey, present);
		if (path == std::wstring::npos)
			break;

		const size_t nextPresent = text.find(presentKey, present + presentKey.size());
		if (nextPresent != std::wstring::npos && path > nextPresent)
		{
			position = nextPresent;
			continue;
		}

		DeviceEntry entry;
		entry.friendlyName = sectionName;
		entry.instancePath = readValue(path);

		const size_t container = text.find(containerKey, path);
		if (container != std::wstring::npos && (nextPresent == std::wstring::npos || container < nextPresent))
			entry.baseContainerPath = readValue(container);

		if (isPresent && !entry.instancePath.empty())
			devices.push_back(entry);

		position = path + pathKey.size();
	}

	return devices;
}

std::vector<std::wstring> ParseHiddenDevices(const std::wstring& text)
{
	std::vector<std::wstring> devices;
	const std::wstring key = L"--dev-hide \"";

	size_t position = 0;
	while (true)
	{
		const size_t start = text.find(key, position);
		if (start == std::wstring::npos)
			break;
		const size_t valueStart = start + key.size();
		const size_t valueEnd = text.find(L'"', valueStart);
		if (valueEnd == std::wstring::npos)
			break;

		devices.push_back(Unescape(text.substr(valueStart, valueEnd - valueStart)));
		position = valueEnd + 1;
	}

	return devices;
}

}

bool PadIsolation::Apply(const std::filesystem::path& executable, std::wstring& status)
{
	Release();

	cli_ = LocateClient();
	if (cli_.empty())
	{
		status = L"HidHide is not installed";
		return false;
	}

	statePath_ = executable.parent_path() / L"pad-isolation.state";
	RestoreRecorded();

	std::wstring output;
	DWORD exitCode = 0;

	// The allow list is what keeps the physical pads readable by this process
	// once they are hidden from everything else.
	RunClient(cli_, L"--app-reg \"" + executable.wstring() + L"\"", output, exitCode);
	RunClient(cli_, L"--app-list", output, exitCode);
	if (!Contains(output, ToLower(executable.wstring())))
	{
		status = Contains(output, L"access is denied") ? AccessError() : L"HidHide rejected the allow-list entry";
		return false;
	}

	RunClient(cli_, L"--dev-gaming", output, exitCode);
	if (exitCode != 0)
	{
		status = Contains(output, L"access is denied") ? AccessError() : L"HidHide could not enumerate devices";
		return false;
	}
	std::vector<DeviceEntry> present = ParsePresentDevices(output);

	RunClient(cli_, L"--dev-list", output, exitCode);
	const std::vector<std::wstring> alreadyHidden = ParseHiddenDevices(output);

	int hiddenCount = 0;
	int skipped = 0;
	for (const auto& device : present)
	{
		if (IsVirtualPad(device.instancePath))
		{
			++skipped;
			continue;
		}

		// Do not take ownership of entries the user hid themselves.
		if (std::find(alreadyHidden.begin(), alreadyHidden.end(), device.instancePath) != alreadyHidden.end())
			continue;

		// XInput skips the HID child and opens the container/Bluetooth node, so
		// every instance of the pad has to be hidden.
		bool hid = false;
		for (const auto& path : PathsForDevice(device.instancePath, device.baseContainerPath))
			hid = HidePath(cli_, path, hidden_, output, exitCode) || hid;

		if (hid)
			++hiddenCount;
	}

	RunClient(cli_, L"--cloak-state", output, exitCode);
	const bool cloakedAlready = Contains(output, L"--cloak-on");

	if (!cloakedAlready)
	{
		RunClient(cli_, L"--cloak-on", output, exitCode);
		cloaked_ = exitCode == 0;
	}

	status = L"HidHide: hid " + std::to_wstring(hiddenCount) + L" physical pad(s), left "
		+ std::to_wstring(skipped) + L" virtual pad visible, cloak "
		+ (cloaked_ || cloakedAlready ? L"on" : L"off");

	SaveState();
	return true;
}

void PadIsolation::Refresh()
{
	if (cli_.empty())
		return;

	std::wstring gaming;
	DWORD exitCode = 0;
	if (!RunClient(cli_, L"--dev-gaming", gaming, exitCode))
		return;

	// Respect devices the user hid outside this run and anything he chose to
	// keep visible from the PADS tab.
	std::wstring output;
	RunClient(cli_, L"--dev-list", output, exitCode);
	const std::vector<std::wstring> alreadyHidden = ParseHiddenDevices(output);

	int added = 0;
	for (const auto& device : ParsePresentDevices(gaming))
	{
		if (IsVirtualPad(device.instancePath))
			continue;
		if (std::find(hidden_.begin(), hidden_.end(), device.instancePath) != hidden_.end())
			continue;
		if (std::find(alreadyHidden.begin(), alreadyHidden.end(), device.instancePath) != alreadyHidden.end())
			continue;

		const std::vector<std::wstring> paths = PathsForDevice(device.instancePath, device.baseContainerPath);
		const bool keepVisible = std::any_of(paths.begin(), paths.end(),
			[this](const std::wstring& path)
			{
				return std::find(keepVisible_.begin(), keepVisible_.end(), path) != keepVisible_.end();
			});
		if (keepVisible)
			continue;

		bool hid = false;
		for (const auto& path : paths)
			hid = HidePath(cli_, path, hidden_, output, exitCode) || hid;

		if (hid)
			++added;
	}

	if (added > 0)
	{
		SaveState();
		util::Log(L"HidHide: hid %d late pad(s)", added);
	}
}

bool PadIsolation::Available()
{
	if (!cli_.empty())
		return true;

	cli_ = LocateClient();
	return !cli_.empty();
}

bool PadIsolation::ListGamingDevices(std::vector<GamingDevice>& devices, std::wstring& error)
{
	devices.clear();

	if (!Available())
	{
		error = L"HidHide is not installed";
		return false;
	}

	std::wstring output;
	DWORD exitCode = 0;
	if (!RunClient(cli_, L"--dev-gaming", output, exitCode) || exitCode != 0)
	{
		error = Contains(output, L"access is denied")
			? AccessError()
			: L"HidHide could not list devices";
		return false;
	}

	std::wstring hiddenList;
	DWORD hiddenExit = 0;
	RunClient(cli_, L"--dev-list", hiddenList, hiddenExit);
	const std::vector<std::wstring> hidden = ParseHiddenDevices(hiddenList);

	for (const auto& entry : ParsePresentDevices(output))
	{
		GamingDevice device;
		device.friendlyName = entry.friendlyName.empty() ? entry.instancePath : entry.friendlyName;
		device.instancePath = entry.instancePath;
		device.baseContainerPath = entry.baseContainerPath;
		device.virtualPad = IsVirtualPad(entry.instancePath);
		device.hidden = std::find(hidden.begin(), hidden.end(), entry.instancePath) != hidden.end();
		devices.push_back(device);
	}

	return true;
}

bool PadIsolation::SetDeviceHidden(const std::wstring& instancePath,
	const std::wstring& baseContainerPath, bool hidden, std::wstring& error)
{
	if (!Available())
	{
		error = L"HidHide is not installed";
		return false;
	}

	const std::vector<std::wstring> paths = PathsForDevice(instancePath, baseContainerPath);
	std::wstring output;
	DWORD exitCode = 0;

	for (const auto& path : paths)
	{
		if (path.empty())
			continue;
		RunClient(cli_, (hidden ? L"--dev-hide \"" : L"--dev-unhide \"") + path + L"\"",
			output, exitCode);
		if (exitCode != 0)
		{
			error = Contains(output, L"access is denied")
				? AccessError()
				: L"HidHide refused the change";
			return false;
		}
	}

	if (hidden)
	{
		RunClient(cli_, L"--cloak-state", output, exitCode);
		if (!Contains(output, L"--cloak-on"))
			RunClient(cli_, L"--cloak-on", output, exitCode);

		// The user owns this one now: the app must not unhide it on exit.
		for (const auto& path : paths)
		{
			if (path.empty())
				continue;
			hidden_.erase(std::remove(hidden_.begin(), hidden_.end(), path), hidden_.end());
			keepVisible_.erase(std::remove(keepVisible_.begin(), keepVisible_.end(), path),
				keepVisible_.end());
		}
	}
	else
	{
		for (const auto& path : paths)
		{
			if (!path.empty()
				&& std::find(keepVisible_.begin(), keepVisible_.end(), path) == keepVisible_.end())
			{
				keepVisible_.push_back(path);
			}
		}

		RunClient(cli_, L"--dev-list", output, exitCode);
		if (ParseHiddenDevices(output).empty())
			RunClient(cli_, L"--cloak-off", output, exitCode);
	}

	return true;
}

void PadIsolation::SaveState()
{
	if (statePath_.empty() || (hidden_.empty() && !cloaked_))
		return;

	// Recorded so a run that is killed before Release() can still be undone
	// by the next start.
	std::wofstream state(statePath_);
	state << (cloaked_ ? 1 : 0) << L'\n';
	for (const auto& device : hidden_)
		state << device << L'\n';
}

void PadIsolation::RestoreRecorded()
{
	std::error_code ec;
	if (statePath_.empty() || !std::filesystem::is_regular_file(statePath_, ec))
		return;

	std::wifstream state(statePath_);
	int cloaked = 0;
	state >> cloaked;

	std::wstring output;
	DWORD exitCode = 0;
	std::wstring device;
	std::getline(state, device);
	while (std::getline(state, device))
	{
		if (!device.empty())
			RunClient(cli_, L"--dev-unhide \"" + device + L"\"", output, exitCode);
	}

	if (cloaked != 0)
		RunClient(cli_, L"--cloak-off", output, exitCode);

	state.close();
	std::filesystem::remove(statePath_, ec);
	util::Log(L"HidHide: restored pads left over from a previous run");
}

void PadIsolation::Release()
{
	if (cli_.empty())
		return;

	std::wstring output;
	DWORD exitCode = 0;

	for (const auto& device : hidden_)
		RunClient(cli_, L"--dev-unhide \"" + device + L"\"", output, exitCode);

	if (cloaked_)
		RunClient(cli_, L"--cloak-off", output, exitCode);

	if (!hidden_.empty() || cloaked_)
		util::Log(L"HidHide: restored %d physical pad(s)", static_cast<int>(hidden_.size()));

	hidden_.clear();
	cloaked_ = false;

	std::error_code ec;
	if (!statePath_.empty())
		std::filesystem::remove(statePath_, ec);
}

}
