#include "util/Runtime.h"

#include "util/Log.h"

#include <windows.h>
#include <dxgi.h>

#include <filesystem>

namespace {

bool HasNvidiaAdapter()
{
	IDXGIFactory1* factory = nullptr;
	if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
		return false;

	bool found = false;
	for (UINT index = 0; !found; ++index)
	{
		IDXGIAdapter1* adapter = nullptr;
		if (factory->EnumAdapters1(index, &adapter) == DXGI_ERROR_NOT_FOUND)
			break;

		DXGI_ADAPTER_DESC1 description{};
		if (SUCCEEDED(adapter->GetDesc1(&description)) && description.VendorId == 0x10DE)
			found = true;

		adapter->Release();
	}

	factory->Release();
	return found;
}

bool SameFile(const std::filesystem::path& a, const std::filesystem::path& b)
{
	std::error_code ec;
	if (!std::filesystem::is_regular_file(a, ec) || !std::filesystem::is_regular_file(b, ec))
		return false;
	return std::filesystem::file_size(a, ec) == std::filesystem::file_size(b, ec);
}

}

bool util::PrepareOnnxRuntime(std::wstring& status)
{
	wchar_t module[MAX_PATH]{};
	GetModuleFileNameW(nullptr, module, MAX_PATH);
	const std::filesystem::path executableDir = std::filesystem::path(module).parent_path();

	const bool nvidia = HasNvidiaAdapter();

	// Manual override for testing or when the wrong build was picked:
	// ASSISTANCE_RUNTIME=gpu|dml.
	wchar_t override[16]{};
	std::wstring forced;
	if (GetEnvironmentVariableW(L"ASSISTANCE_RUNTIME", override, 16) > 0)
		forced = override;

	const std::wstring variant = (forced == L"gpu" || (forced.empty() && nvidia)) ? L"gpu" : L"dml";
	const std::filesystem::path source = executableDir / L"runtimes" / variant;

	std::error_code ec;
	if (!std::filesystem::is_directory(source, ec))
	{
		status = L"ONNX Runtime: runtimes folder missing";
		return false;
	}

	int copied = 0;
	for (const auto& entry : std::filesystem::directory_iterator(source, ec))
	{
		if (!entry.is_regular_file())
			continue;

		const std::filesystem::path destination = executableDir / entry.path().filename();
		if (!SameFile(entry.path(), destination))
		{
			std::filesystem::copy_file(entry.path(), destination,
				std::filesystem::copy_options::overwrite_existing, ec);
			if (ec)
			{
				status = L"ONNX Runtime: could not install " + entry.path().filename().wstring();
				return false;
			}
			++copied;
		}
	}

	status = variant == L"gpu"
		? L"ONNX Runtime: CUDA / TensorRT build (" + std::to_wstring(copied) + L" file(s) refreshed)"
		: L"ONNX Runtime: DirectML build (" + std::to_wstring(copied) + L" file(s) refreshed)";
	return true;
}
