#include "ui/PreviewWindow.h"

#include "util/Log.h"

#include <d2d1helper.h>

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kPreviewClass[] = L"AssistancePreviewWindow";
constexpr wchar_t kPreviewTitle[] = L"ASSISTANCE - PREVIEW";

}

ui::PreviewWindow::~PreviewWindow()
{
	if (window_ != nullptr && IsWindow(window_))
		DestroyWindow(window_);
}

bool ui::PreviewWindow::Toggle(HINSTANCE instance, ID3D11Device* device, IDXGIFactory2* factory,
	ID2D1Device* d2dDevice, IDWriteFactory* dwrite, std::wstring& error)
{
	device_ = device;
	factory_ = factory;
	d2dDevice_ = d2dDevice;
	dwrite_ = dwrite;

	if (visible_)
	{
		Hide();
		return true;
	}

	if (window_ == nullptr || !IsWindow(window_))
	{
		if (!CreateWindowHandle(instance, error))
			return false;

		if (!CreateSwapChain(error))
			return false;

		if (!CreateTarget(error))
			return false;
	}

	ShowWindow(window_, SW_SHOWNOACTIVATE);
	SetWindowPos(window_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
	visible_ = true;
	util::Log(L"Preview window shown");
	return true;
}

void ui::PreviewWindow::Hide()
{
	if (window_ != nullptr && IsWindow(window_))
		ShowWindow(window_, SW_HIDE);

	visible_ = false;
}

bool ui::PreviewWindow::CreateWindowHandle(HINSTANCE instance, std::wstring& error)
{
	WNDCLASSEXW windowClass{};
	windowClass.cbSize = sizeof(windowClass);
	windowClass.style = CS_HREDRAW | CS_VREDRAW;
	windowClass.lpfnWndProc = WndProc;
	windowClass.hInstance = instance;
	windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	windowClass.lpszClassName = kPreviewClass;

	if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
	{
		error = L"Preview window class registration failed";
		return false;
	}

	window_ = CreateWindowExW(WS_EX_APPWINDOW, kPreviewClass, kPreviewTitle,
		WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, width_, height_,
		nullptr, nullptr, instance, this);

	if (window_ == nullptr)
	{
		error = L"Preview window creation failed";
		return false;
	}

	RECT client{};
	GetClientRect(window_, &client);
	width_ = (std::max)(1L, client.right - client.left);
	height_ = (std::max)(1L, client.bottom - client.top);
	return true;
}

bool ui::PreviewWindow::CreateSwapChain(std::wstring& error)
{
	if (factory_ == nullptr || device_ == nullptr)
	{
		error = L"Preview window has no Direct3D device";
		return false;
	}

	DXGI_SWAP_CHAIN_DESC1 description{};
	description.Width = static_cast<UINT>(width_);
	description.Height = static_cast<UINT>(height_);
	description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
	description.Stereo = FALSE;
	description.SampleDesc.Count = 1;
	description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	description.BufferCount = 2;
	description.Scaling = DXGI_SCALING_STRETCH;
	description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
	description.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

	if (FAILED(factory_->CreateSwapChainForHwnd(device_, window_, &description,
		nullptr, nullptr, &swapChain_)))
	{
		error = L"Preview swap chain creation failed";
		return false;
	}

	factory_->MakeWindowAssociation(window_, DXGI_MWA_NO_ALT_ENTER);
	return true;
}

bool ui::PreviewWindow::CreateTarget(std::wstring& error)
{
	if (d2dDevice_ == nullptr || swapChain_ == nullptr)
	{
		error = L"Preview window has no Direct2D device";
		return false;
	}

	if (!d2dContext_)
	{
		if (FAILED(d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &d2dContext_)))
		{
			error = L"Preview Direct2D context creation failed";
			return false;
		}

		d2dContext_->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
		d2dContext_->SetDpi(96.0f, 96.0f);
		d2dContext_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
	}

	target_.Reset();

	ComPtr<ID3D11Texture2D> backBuffer;
	if (FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer))))
	{
		error = L"Preview back buffer unavailable";
		return false;
	}

	ComPtr<IDXGISurface> surface;
	if (FAILED(backBuffer.As(&surface)))
	{
		error = L"Preview back buffer is not a DXGI surface";
		return false;
	}

	const D2D1_BITMAP_PROPERTIES1 properties = D2D1::BitmapProperties1(
		D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
		D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
		96.0f, 96.0f);

	if (FAILED(d2dContext_->CreateBitmapFromDxgiSurface(surface.Get(), &properties, &target_)))
	{
		error = L"Preview back buffer could not be wrapped";
		return false;
	}

	return true;
}

bool ui::PreviewWindow::MatchClientSize()
{
	if (swapChain_ == nullptr || window_ == nullptr)
		return false;

	RECT client{};
	GetClientRect(window_, &client);

	const int width = client.right - client.left;
	const int height = client.bottom - client.top;
	if (width <= 0 || height <= 0)
		return false;

	if (width == width_ && height == height_ && target_)
		return true;

	d2dContext_->SetTarget(nullptr);
	target_.Reset();
	captureBitmap_.Reset();
	captureTexture_ = nullptr;
	swapChain_->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height),
		DXGI_FORMAT_UNKNOWN, 0);

	width_ = width;
	height_ = height;

	std::wstring error;
	return CreateTarget(error);
}

bool ui::PreviewWindow::BeginFrame()
{
	if (!visible_ || !d2dContext_)
		return false;

	if (!MatchClientSize())
		return false;

	d2dContext_->SetTarget(target_.Get());
	d2dContext_->BeginDraw();
	d2dContext_->SetTransform(D2D1::Matrix3x2F::Identity());
	d2dContext_->Clear(D2D1::ColorF(0x121218));
	drawing_ = true;
	return true;
}

void ui::PreviewWindow::EndFrame()
{
	if (!drawing_ || !d2dContext_ || !swapChain_)
		return;

	const HRESULT drawResult = d2dContext_->EndDraw();
	d2dContext_->SetTarget(nullptr);
	drawing_ = false;

	if (drawResult == D2DERR_RECREATE_TARGET)
	{
		target_.Reset();
		std::wstring ignored;
		CreateTarget(ignored);
	}

	swapChain_->Present(drawResult == D2DERR_RECREATE_TARGET ? 0 : 1, 0);
}

ID2D1Bitmap1* ui::PreviewWindow::CaptureBitmap(ID3D11Texture2D* texture, std::wstring& error)
{
	if (texture == nullptr || !d2dContext_)
		return nullptr;

	if (texture == captureTexture_ && captureBitmap_)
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

	if (FAILED(d2dContext_->CreateBitmapFromDxgiSurface(surface.Get(), &properties, &captureBitmap_)))
	{
		error = L"Capture surface could not be wrapped for the preview";
		return nullptr;
	}

	captureTexture_ = texture;
	return captureBitmap_.Get();
}

LRESULT CALLBACK ui::PreviewWindow::WndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
	PreviewWindow* self = reinterpret_cast<PreviewWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));

	if (message == WM_NCCREATE)
	{
		auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
		self = static_cast<PreviewWindow*>(create->lpCreateParams);
		SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
	}

	if (self != nullptr)
	{
		const LRESULT result = self->Handle(window, message, wParam, lParam);
		if (result != -1)
			return result;
	}

	return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT ui::PreviewWindow::Handle(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_SIZE:
		return 0;

	case WM_ERASEBKGND:
		return 1;

	case WM_PAINT:
		ValidateRect(window, nullptr);
		return 0;

	case WM_CLOSE:
		Hide();
		return 0;

	case WM_DESTROY:
		// The app owns the message loop; closing the preview must not quit it.
		window_ = nullptr;
		visible_ = false;
		return 0;

	default:
		return -1;
	}
}
