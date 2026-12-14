#pragma once

#include <windows.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dwrite.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include <string>

// Owns the D3D11 device, the flip-model swap chain and the Direct2D context
// that every frame is composed on.
class DxHost
{
public:
	bool Init(HWND window, UINT width, UINT height, std::wstring& error);
	void Shutdown();

	bool Resize(UINT width, UINT height, std::wstring& error);
	bool BeginFrame();
	// Ends the Direct2D draw without presenting, so an overlay (ImGui) can be
	// rendered into the same back buffer; Present() then flips it.
	void EndFrame();
	void Present();

	ID3D11RenderTargetView* BackBufferRtv() const { return rtv_.Get(); }

	ID3D11Device* Device() const { return device_.Get(); }
	ID3D11DeviceContext* Context() const { return context_.Get(); }
	ID2D1DeviceContext* D2D() const { return d2dContext_.Get(); }
	ID2D1Device* D2DDevice() const { return d2dDevice_.Get(); }
	ID2D1Factory1* Factory() const { return d2dFactory_.Get(); }
	IDXGIFactory2* SwapFactory() const { return factory_.Get(); }
	IDWriteFactory* Text() const { return dwrite_.Get(); }

	// Wraps the capture texture (BGRA8) as a D2D bitmap, caching the result.
	ID2D1Bitmap1* CaptureBitmap(ID3D11Texture2D* texture, std::wstring& error);
	// Shader-resource view of the same texture, for ImGui::Image.
	ID3D11ShaderResourceView* CaptureSrv(ID3D11Texture2D* texture, std::wstring& error);
	void ReleaseCaptureBitmap();

	UINT Width() const { return width_; }
	UINT Height() const { return height_; }

private:
	bool CreateBackBufferTarget(std::wstring& error);

	HWND window_ = nullptr;
	UINT width_ = 0;
	UINT height_ = 0;

	Microsoft::WRL::ComPtr<ID3D11Device> device_;
	Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
	Microsoft::WRL::ComPtr<IDXGIFactory2> factory_;
	Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain_;
	Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory_;
	Microsoft::WRL::ComPtr<ID2D1Device> d2dDevice_;
	Microsoft::WRL::ComPtr<ID2D1DeviceContext> d2dContext_;
	Microsoft::WRL::ComPtr<IDWriteFactory> dwrite_;
	Microsoft::WRL::ComPtr<ID2D1Bitmap1> backBufferTarget_;
	Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;

	Microsoft::WRL::ComPtr<ID2D1Bitmap1> captureBitmap_;
	ID3D11Texture2D* captureTexture_ = nullptr;
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> captureSrv_;
	ID3D11Texture2D* captureSrvTexture_ = nullptr;
};
