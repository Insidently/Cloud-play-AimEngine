#include "capture/WindowCapture.h"

#include "util/Log.h"

#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

using namespace winrt;
using namespace winrt::Windows::Graphics;
using namespace winrt::Windows::Graphics::Capture;
using namespace winrt::Windows::Graphics::DirectX;
using namespace winrt::Windows::Graphics::DirectX::Direct3D11;

bool capture::WindowCapture::IsSupported()
{
	try
	{
		return GraphicsCaptureSession::IsSupported();
	}
	catch (...)
	{
		return false;
	}
}

double capture::WindowCapture::FrameAgeMs() const
{
	const long long arrival = frameArrivalTicks_.load(std::memory_order_relaxed);
	if (arrival <= 0)
		return 0.0;

	const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count();
	return static_cast<double>(now - arrival) / 1.0e6;
}

bool capture::WindowCapture::Attach(ID3D11Device* device, ID3D11DeviceContext* context,
	HWND window, std::wstring& error)
{
	Detach();

	if (!IsSupported())
	{
		error = L"Windows Graphics Capture is not supported on this system";
		return false;
	}

	device_ = device;
	context_ = context;

	try
	{
		const auto interop = get_activation_factory<GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
		check_hresult(interop->CreateForWindow(window, guid_of<GraphicsCaptureItem>(), put_abi(item_)));

		com_ptr<IDXGIDevice> dxgiDevice;
		check_hresult(device->QueryInterface(IID_PPV_ARGS(dxgiDevice.put())));

		com_ptr<::IInspectable> inspectable;
		check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.get(), inspectable.put()));
		frameDevice_ = inspectable.as<IDirect3DDevice>();

		poolSize_ = item_.Size();
		pool_ = Direct3D11CaptureFramePool::CreateFreeThreaded(frameDevice_,
			DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, poolSize_);
		session_ = pool_.CreateCaptureSession(item_);

		try
		{
			session_.IsCursorCaptureEnabled(false);
			session_.IsBorderRequired(false);
		}
		catch (...)
		{
			// Cursor/border options are best effort and depend on the OS build.
		}

		frameToken_ = pool_.FrameArrived({this, &WindowCapture::OnFrameArrived});
		closedToken_ = item_.Closed([this](const GraphicsCaptureItem&,
			const winrt::Windows::Foundation::IInspectable&)
		{
			std::lock_guard<std::mutex> lock(mutex_);
			closed_ = true;
		});

		session_.StartCapture();

		util::Log(L"Window capture attached: %ls (%dx%d)", L"Windows Graphics Capture",
			poolSize_.Width, poolSize_.Height);
		return true;
	}
	catch (const hresult_error& exception)
	{
		error = L"Window capture failed: " + exception.message();
		util::Log(L"%ls", error.c_str());
		Detach();
		return false;
	}
}

void capture::WindowCapture::Detach()
{
	if (pool_)
	{
		try
		{
			pool_.FrameArrived(frameToken_);
		}
		catch (...)
		{
		}
	}

	if (item_)
	{
		try
		{
			item_.Closed(closedToken_);
		}
		catch (...)
		{
		}
	}

	if (session_)
	{
		try
		{
			session_.Close();
		}
		catch (...)
		{
		}
	}

	if (pool_)
	{
		try
		{
			pool_.Close();
		}
		catch (...)
		{
		}
	}

	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (pending_)
		{
			try
			{
				pending_.Close();
			}
			catch (...)
			{
			}
			pending_ = nullptr;
		}
		closed_ = false;
	}

	session_ = nullptr;
	pool_ = nullptr;
	item_ = nullptr;
	frameDevice_ = nullptr;
	device_ = nullptr;
	context_ = nullptr;
	poolSize_ = {};
	texture_.Reset();
	width_ = 0;
	height_ = 0;
}

void capture::WindowCapture::OnFrameArrived(const Direct3D11CaptureFramePool& sender,
	const winrt::Windows::Foundation::IInspectable&)
{
	try
	{
		auto frame = sender.TryGetNextFrame();
		if (!frame)
			return;

		frameArrivalTicks_.store(std::chrono::duration_cast<std::chrono::nanoseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count(), std::memory_order_relaxed);

		std::lock_guard<std::mutex> lock(mutex_);
		if (pending_)
		{
			pending_.Close();
			pending_ = nullptr;
		}

		pending_ = frame;
	}
	catch (...)
	{
		// A failed frame is dropped; the next one will be picked up.
	}
}

bool capture::WindowCapture::RecreatePool(const SizeInt32& size, std::wstring& error)
{
	if (!pool_)
	{
		error = L"Window capture pool is gone";
		return false;
	}

	try
	{
		pool_.Recreate(frameDevice_, DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, size);
		poolSize_ = size;
		return true;
	}
	catch (const hresult_error& exception)
	{
		error = L"Window capture resize failed: " + exception.message();
		return false;
	}
}

bool capture::WindowCapture::EnsureTexture(int width, int height, std::wstring& error)
{
	if (texture_ && width_ == width && height_ == height)
		return true;

	D3D11_TEXTURE2D_DESC description{};
	description.Width = static_cast<UINT>(width);
	description.Height = static_cast<UINT>(height);
	description.MipLevels = 1;
	description.ArraySize = 1;
	description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
	description.SampleDesc.Count = 1;
	description.Usage = D3D11_USAGE_DEFAULT;
	description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

	Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
	if (FAILED(device_->CreateTexture2D(&description, nullptr, &texture)))
	{
		error = L"Could not allocate the window capture surface";
		return false;
	}

	texture_ = texture;
	width_ = width;
	height_ = height;
	return true;
}

bool capture::WindowCapture::Capture(bool& newFrame, std::wstring& error)
{
	newFrame = false;

	if (!session_ || !device_ || !context_)
	{
		error = L"Window capture is not attached";
		return false;
	}

	Direct3D11CaptureFrame frame{nullptr};
	bool windowClosed = false;

	{
		std::lock_guard<std::mutex> lock(mutex_);
		frame = pending_;
		pending_ = nullptr;
		windowClosed = closed_;
	}

	if (windowClosed)
	{
		error = L"Capture target closed";
		if (frame)
			frame.Close();
		return false;
	}

	if (!frame)
		return true;

	const SizeInt32 content = frame.ContentSize();

	if (content.Width != poolSize_.Width || content.Height != poolSize_.Height)
	{
		if (!RecreatePool(content, error))
		{
			frame.Close();
			return false;
		}
	}

	if (content.Width <= 0 || content.Height <= 0)
	{
		frame.Close();
		return true;
	}

	if (!EnsureTexture(content.Width, content.Height, error))
	{
		frame.Close();
		return false;
	}

	try
	{
		const auto surface = frame.Surface();
		const auto access = surface.as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();

		com_ptr<ID3D11Texture2D> frameTexture;
		check_hresult(access->GetInterface(IID_PPV_ARGS(frameTexture.put())));

		context_->CopyResource(texture_.Get(), frameTexture.get());
		newFrame = true;
	}
	catch (const hresult_error& exception)
	{
		error = L"Window capture frame copy failed: " + exception.message();
		frame.Close();
		return false;
	}

	frame.Close();
	return true;
}
