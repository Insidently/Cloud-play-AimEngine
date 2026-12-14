#include "dx/DxHost.h"

#include "util/Log.h"

#include <d2d1helper.h>

using Microsoft::WRL::ComPtr;

bool DxHost::Init(HWND window, UINT width, UINT height, std::wstring& error)
{
	window_ = window;
	width_ = (width == 0) ? 1 : width;
	height_ = (height == 0) ? 1 : height;

	UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
	const D3D_FEATURE_LEVEL levels[] = {
		D3D_FEATURE_LEVEL_11_1,
		D3D_FEATURE_LEVEL_11_0,
		D3D_FEATURE_LEVEL_10_1,
		D3D_FEATURE_LEVEL_10_0,
	};

	HRESULT result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
		levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
		&device_, nullptr, &context_);

	if (result == E_INVALIDARG)
	{
		result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
			levels + 1, static_cast<UINT>(std::size(levels)) - 1, D3D11_SDK_VERSION,
			&device_, nullptr, &context_);
	}

	if (FAILED(result))
	{
		error = L"Direct3D 11 device creation failed";
		return false;
	}

	ComPtr<IDXGIDevice> dxgiDevice;
	ComPtr<IDXGIAdapter> adapter;
	ComPtr<IDXGIFactory2> factory;

	if (FAILED(device_.As(&dxgiDevice)) ||
		FAILED(dxgiDevice->GetAdapter(&adapter)) ||
		FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))))
	{
		error = L"Could not acquire the DXGI factory";
		return false;
	}

	DXGI_SWAP_CHAIN_DESC1 swapDesc{};
	swapDesc.Width = width_;
	swapDesc.Height = height_;
	swapDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
	swapDesc.Stereo = FALSE;
	swapDesc.SampleDesc.Count = 1;
	swapDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	swapDesc.BufferCount = 2;
	swapDesc.Scaling = DXGI_SCALING_STRETCH;
	swapDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
	swapDesc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

	factory_ = factory;

	result = factory->CreateSwapChainForHwnd(device_.Get(), window, &swapDesc,
		nullptr, nullptr, &swapChain_);
	if (FAILED(result))
	{
		error = L"Swap chain creation failed";
		return false;
	}

	factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);

	ID2D1Factory* baseFactory = nullptr;
	result = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &baseFactory);
	if (FAILED(result) || baseFactory == nullptr || FAILED(baseFactory->QueryInterface(IID_PPV_ARGS(&d2dFactory_))))
	{
		error = L"Direct2D factory creation failed";
		return false;
	}

	baseFactory->Release();

	if (FAILED(D2D1CreateDevice(dxgiDevice.Get(), nullptr, &d2dDevice_)) ||
		FAILED(d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &d2dContext_)))
	{
		error = L"Direct2D device creation failed";
		return false;
	}

	d2dContext_->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
	d2dContext_->SetDpi(96.0f, 96.0f);
	d2dContext_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

	result = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
		reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()));
	if (FAILED(result))
	{
		error = L"DirectWrite factory creation failed";
		return false;
	}

	if (!CreateBackBufferTarget(error))
		return false;

	util::Log(L"Direct3D 11 / Direct2D host initialised at %ux%u", width_, height_);
	return true;
}

bool DxHost::CreateBackBufferTarget(std::wstring& error)
{
	backBufferTarget_.Reset();
	rtv_.Reset();

	ComPtr<ID3D11Texture2D> backBuffer;
	if (FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer))))
	{
		error = L"Could not acquire the swap chain back buffer";
		return false;
	}

	if (FAILED(device_->CreateRenderTargetView(backBuffer.Get(), nullptr, &rtv_)))
	{
		error = L"Could not create the back buffer render target view";
		return false;
	}

	ComPtr<IDXGISurface> surface;
	HRESULT result = backBuffer.As(&surface);
	if (FAILED(result))
	{
		error = L"Could not acquire the swap chain back buffer";
		return false;
	}

	const D2D1_BITMAP_PROPERTIES1 properties = D2D1::BitmapProperties1(
		D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
		D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
		96.0f, 96.0f);

	result = d2dContext_->CreateBitmapFromDxgiSurface(surface.Get(), &properties, &backBufferTarget_);
	if (FAILED(result))
	{
		error = L"Could not wrap the back buffer with Direct2D";
		return false;
	}

	return true;
}

bool DxHost::Resize(UINT width, UINT height, std::wstring& error)
{
	width = (width == 0) ? 1 : width;
	height = (height == 0) ? 1 : height;

	if (width == width_ && height == height_ && backBufferTarget_)
		return true;

	if (!swapChain_)
	{
		width_ = width;
		height_ = height;
		return true;
	}

	d2dContext_->SetTarget(nullptr);
	backBufferTarget_.Reset();
	rtv_.Reset();
	captureBitmap_.Reset();
	captureTexture_ = nullptr;

	const HRESULT result = swapChain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
	if (FAILED(result))
	{
		error = L"Swap chain resize failed";
		return false;
	}

	width_ = width;
	height_ = height;
	return CreateBackBufferTarget(error);
}

bool DxHost::BeginFrame()
{
	if (!d2dContext_ || !backBufferTarget_)
		return false;

	d2dContext_->SetTarget(backBufferTarget_.Get());
	d2dContext_->BeginDraw();
	d2dContext_->SetTransform(D2D1::Matrix3x2F::Identity());
	return true;
}

void DxHost::EndFrame()
{
	if (!d2dContext_)
		return;

	const HRESULT drawResult = d2dContext_->EndDraw();
	d2dContext_->SetTarget(nullptr);

	if (drawResult == D2DERR_RECREATE_TARGET)
		util::Log(L"Direct2D asked for a target recreation");
}

void DxHost::Present()
{
	if (swapChain_)
		swapChain_->Present(1, 0);
}

ID2D1Bitmap1* DxHost::CaptureBitmap(ID3D11Texture2D* texture, std::wstring& error)
{
	if (texture == nullptr)
		return nullptr;

	if (captureTexture_ == texture && captureBitmap_)
		return captureBitmap_.Get();

	captureBitmap_.Reset();
	captureTexture_ = nullptr;

	ComPtr<IDXGISurface> surface;
	if (FAILED(texture->QueryInterface(IID_PPV_ARGS(&surface))))
	{
		error = L"Capture texture is not a DXGI surface";
		return nullptr;
	}

	const D2D1_BITMAP_PROPERTIES1 properties = D2D1::BitmapProperties1(
		D2D1_BITMAP_OPTIONS_NONE,
		D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
		96.0f, 96.0f);

	const HRESULT result = d2dContext_->CreateBitmapFromDxgiSurface(surface.Get(), &properties, &captureBitmap_);
	if (FAILED(result))
	{
		error = L"Capture surface could not be wrapped by Direct2D";
		return nullptr;
	}

	captureTexture_ = texture;
	return captureBitmap_.Get();
}

ID3D11ShaderResourceView* DxHost::CaptureSrv(ID3D11Texture2D* texture, std::wstring& error)
{
	if (texture == nullptr)
		return nullptr;

	if (captureSrvTexture_ == texture && captureSrv_)
		return captureSrv_.Get();

	captureSrv_.Reset();
	captureSrvTexture_ = nullptr;

	if (FAILED(device_->CreateShaderResourceView(texture, nullptr, &captureSrv_)))
	{
		error = L"Capture surface could not be wrapped as a shader resource";
		return nullptr;
	}

	captureSrvTexture_ = texture;
	return captureSrv_.Get();
}

void DxHost::ReleaseCaptureBitmap()
{
	captureBitmap_.Reset();
	captureTexture_ = nullptr;
	captureSrv_.Reset();
	captureSrvTexture_ = nullptr;
}

void DxHost::Shutdown()
{
	if (d2dContext_)
		d2dContext_->SetTarget(nullptr);

	captureBitmap_.Reset();
	captureSrv_.Reset();
	captureSrvTexture_ = nullptr;
	backBufferTarget_.Reset();
	rtv_.Reset();
	dwrite_.Reset();
	d2dContext_.Reset();
	d2dDevice_.Reset();
	d2dFactory_.Reset();
	swapChain_.Reset();
	context_.Reset();
	device_.Reset();
}
