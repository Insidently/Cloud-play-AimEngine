#include "capture/DesktopDuplicator.h"

#include "capture/WindowList.h"
#include "util/Log.h"

#include <algorithm>

namespace {

bool FindOutputForMonitor(ID3D11Device* device, const wchar_t* deviceName,
	Microsoft::WRL::ComPtr<IDXGIOutput>& output)
{
	Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice;
	if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgiDevice))))
		return false;

	Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
	if (FAILED(dxgiDevice->GetAdapter(&adapter)))
		return false;

	for (UINT i = 0;; ++i)
	{
		Microsoft::WRL::ComPtr<IDXGIOutput> candidate;
		if (adapter->EnumOutputs(i, &candidate) == DXGI_ERROR_NOT_FOUND)
			break;
		if (!candidate)
			continue;

		DXGI_OUTPUT_DESC desc{};
		if (FAILED(candidate->GetDesc(&desc)))
			continue;

		if (wcscmp(desc.DeviceName, deviceName) == 0)
		{
			output = candidate;
			return true;
		}
	}

	return false;
}

}

bool capture::DesktopDuplicator::Attach(ID3D11Device* device, ID3D11DeviceContext* context,
	HWND window, std::wstring& error)
{
	Detach();

	if (device == nullptr || context == nullptr || window == nullptr)
	{
		error = L"No capture device available";
		return false;
	}

	const RECT screen = ClientScreenRect(window);
	if (screen.right <= screen.left || screen.bottom <= screen.top)
	{
		error = L"Target window has no drawable area";
		return false;
	}

	HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
	MONITORINFOEXW monitorInfo{};
	monitorInfo.cbSize = sizeof(monitorInfo);
	if (!GetMonitorInfoW(monitor, &monitorInfo))
	{
		error = L"Could not query monitor for target window";
		return false;
	}

	Microsoft::WRL::ComPtr<IDXGIOutput> output;
	if (!FindOutputForMonitor(device, monitorInfo.szDevice, output))
	{
		error = L"Target window is on a display owned by a different GPU adapter";
		return false;
	}

	DXGI_OUTPUT_DESC outputDesc{};
	if (FAILED(output->GetDesc(&outputDesc)))
	{
		error = L"Could not describe capture output";
		return false;
	}

	Microsoft::WRL::ComPtr<IDXGIOutput1> output1;
	if (FAILED(output.As(&output1)))
	{
		error = L"Output does not support desktop duplication";
		return false;
	}

	const HRESULT result = output1->DuplicateOutput(device, &duplication_);
	if (FAILED(result))
	{
		if (result == E_ACCESSDENIED)
			error = L"Desktop duplication denied (another capture is exclusive, or a protected image)";
		else if (result == DXGI_ERROR_UNSUPPORTED)
			error = L"Desktop duplication unsupported on this adapter";
		else
			error = L"Desktop duplication could not be created";
		return false;
	}

	DXGI_OUTDUPL_DESC duplicationDesc{};
	duplication_->GetDesc(&duplicationDesc);

	if (duplicationDesc.Rotation != DXGI_MODE_ROTATION_IDENTITY &&
		duplicationDesc.Rotation != DXGI_MODE_ROTATION_UNSPECIFIED)
	{
		error = L"Rotated displays are not supported";
		Detach();
		return false;
	}

	const RECT desktop = outputDesc.DesktopCoordinates;
	const int x0 = std::max(screen.left, desktop.left) - desktop.left;
	const int y0 = std::max(screen.top, desktop.top) - desktop.top;
	const int x1 = std::min(screen.right, desktop.right) - desktop.left;
	const int y1 = std::min(screen.bottom, desktop.bottom) - desktop.top;

	width_ = x1 - x0;
	height_ = y1 - y0;

	if (width_ <= 0 || height_ <= 0)
	{
		error = L"Target window is outside the captured desktop";
		Detach();
		return false;
	}

	cropX_ = std::max(0, x0);
	cropY_ = std::max(0, y0);

	D3D11_TEXTURE2D_DESC textureDesc{};
	textureDesc.Width = static_cast<UINT>(width_);
	textureDesc.Height = static_cast<UINT>(height_);
	textureDesc.MipLevels = 1;
	textureDesc.ArraySize = 1;
	textureDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
	textureDesc.SampleDesc.Count = 1;
	textureDesc.Usage = D3D11_USAGE_DEFAULT;
	textureDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

	if (FAILED(device->CreateTexture2D(&textureDesc, nullptr, &texture_)))
	{
		error = L"Could not allocate capture surface";
		Detach();
		return false;
	}

	device_ = device;
	context_ = context;

	util::Log(L"Capture attached: %dx%d at (%d,%d) on %ls",
		width_, height_, cropX_, cropY_, monitorInfo.szDevice);
	return true;
}

void capture::DesktopDuplicator::Detach()
{
	texture_.Reset();
	duplication_.Reset();
	device_ = nullptr;
	context_ = nullptr;
	cropX_ = cropY_ = width_ = height_ = 0;
}

bool capture::DesktopDuplicator::Capture(bool& newFrame, std::wstring& error)
{
	newFrame = false;

	if (!duplication_ || !texture_ || context_ == nullptr)
	{
		error = L"Capture is not attached";
		return false;
	}

	DXGI_OUTDUPL_FRAME_INFO frameInfo{};
	Microsoft::WRL::ComPtr<IDXGIResource> resource;

	const HRESULT result = duplication_->AcquireNextFrame(4, &frameInfo, &resource);
	if (result == DXGI_ERROR_WAIT_TIMEOUT)
		return true;

	if (result == DXGI_ERROR_ACCESS_LOST)
	{
		error = L"Capture access lost";
		return false;
	}

	if (FAILED(result) || !resource)
	{
		error = L"Desktop duplication frame acquisition failed";
		return false;
	}

	Microsoft::WRL::ComPtr<ID3D11Texture2D> frame;
	if (FAILED(resource.As(&frame)) || !frame)
	{
		duplication_->ReleaseFrame();
		error = L"Captured frame was not a texture";
		return false;
	}

	D3D11_BOX box{};
	box.left = static_cast<UINT>(cropX_);
	box.top = static_cast<UINT>(cropY_);
	box.front = 0;
	box.right = static_cast<UINT>(cropX_ + width_);
	box.bottom = static_cast<UINT>(cropY_ + height_);
	box.back = 1;

	context_->CopySubresourceRegion(texture_.Get(), 0, 0, 0, 0, frame.Get(), 0, &box);
	duplication_->ReleaseFrame();

	newFrame = true;
	return true;
}
