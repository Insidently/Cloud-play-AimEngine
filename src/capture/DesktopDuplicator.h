#pragma once

#include <windows.h>

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <string>

namespace capture {

// Captures a single window's client area out of the desktop duplication
// surface that hosts it. The result is a plain D3D11 texture the renderer can
// hand straight to Direct2D.
class DesktopDuplicator
{
public:
	bool Attach(ID3D11Device* device, ID3D11DeviceContext* context, HWND window, std::wstring& error);
	void Detach();

	bool Attached() const { return duplication_ != nullptr; }
	bool Capture(bool& newFrame, std::wstring& error);

	ID3D11Texture2D* Texture() const { return texture_.Get(); }
	int Width() const { return width_; }
	int Height() const { return height_; }

private:
	ID3D11Device* device_ = nullptr;
	ID3D11DeviceContext* context_ = nullptr;

	Microsoft::WRL::ComPtr<IDXGIOutputDuplication> duplication_;
	Microsoft::WRL::ComPtr<ID3D11Texture2D> texture_;

	int cropX_ = 0;
	int cropY_ = 0;
	int width_ = 0;
	int height_ = 0;
};

}
