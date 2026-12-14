#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dwrite.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include <string>

namespace ui {

// A separate top-level window that mirrors the capture on its own flip-model
// swap chain. It shares the Direct3D 11 device and the Direct2D device with
// the main window, so no second device is created.
class PreviewWindow
{
public:
	~PreviewWindow();

	// Shows the window, creating it on first use. Returns false with an error
	// message when the window or its swap chain cannot be created.
	bool Toggle(HINSTANCE instance, ID3D11Device* device, IDXGIFactory2* factory,
		ID2D1Device* d2dDevice, IDWriteFactory* dwrite, std::wstring& error);
	void Hide();

	bool Visible() const { return visible_; }
	HWND Handle() const { return window_; }
	int Width() const { return width_; }
	int Height() const { return height_; }

	bool BeginFrame();
	void EndFrame();

	ID2D1DeviceContext* D2D() const { return d2dContext_.Get(); }

	// Wraps the capture texture as a bitmap on this window's context.
	ID2D1Bitmap1* CaptureBitmap(ID3D11Texture2D* texture, std::wstring& error);

private:
	static LRESULT CALLBACK WndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
	LRESULT Handle(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

	bool CreateWindowHandle(HINSTANCE instance, std::wstring& error);
	bool CreateSwapChain(std::wstring& error);
	bool CreateTarget(std::wstring& error);
	bool MatchClientSize();

	HWND window_ = nullptr;
	Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain_;
	Microsoft::WRL::ComPtr<ID2D1DeviceContext> d2dContext_;
	Microsoft::WRL::ComPtr<ID2D1Bitmap1> target_;
	Microsoft::WRL::ComPtr<ID2D1Bitmap1> captureBitmap_;
	ID3D11Texture2D* captureTexture_ = nullptr;

	ID3D11Device* device_ = nullptr;
	IDXGIFactory2* factory_ = nullptr;
	ID2D1Device* d2dDevice_ = nullptr;
	IDWriteFactory* dwrite_ = nullptr;

	int width_ = 640;
	int height_ = 380;
	bool visible_ = false;
	bool drawing_ = false;
};

}
