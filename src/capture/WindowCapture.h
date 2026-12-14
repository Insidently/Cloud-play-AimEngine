#pragma once

#include <windows.h>
#include <unknwn.h>

#include <d3d11.h>
#include <wrl/client.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

namespace capture {

// Per-window capture through Windows.Graphics.Capture. Unlike desktop
// duplication this reads the window's own surface, so the target keeps being
// captured while another window (including ours) is in front of it.
class WindowCapture
{
public:
	static bool IsSupported();

	bool Attach(ID3D11Device* device, ID3D11DeviceContext* context, HWND window, std::wstring& error);
	void Detach();

	bool Attached() const { return session_ != nullptr; }
	bool Capture(bool& newFrame, std::wstring& error);

	ID3D11Texture2D* Texture() const { return texture_.Get(); }
	int Width() const { return width_; }
	int Height() const { return height_; }

	// Age of the newest frame, measured from its arrival in the frame pool to
	// now. This is the capture half of the pipeline latency.
	double FrameAgeMs() const;

private:
	void OnFrameArrived(const winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool& sender,
		const winrt::Windows::Foundation::IInspectable& args);
	bool RecreatePool(const winrt::Windows::Graphics::SizeInt32& size, std::wstring& error);
	bool EnsureTexture(int width, int height, std::wstring& error);

	ID3D11Device* device_ = nullptr;
	ID3D11DeviceContext* context_ = nullptr;

	winrt::Windows::Graphics::Capture::GraphicsCaptureItem item_{nullptr};
	winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool pool_{nullptr};
	winrt::Windows::Graphics::Capture::GraphicsCaptureSession session_{nullptr};
	winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice frameDevice_{nullptr};

	winrt::event_token frameToken_{};
	winrt::event_token closedToken_{};
	winrt::Windows::Graphics::SizeInt32 poolSize_{};

	std::mutex mutex_;
	winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame pending_{nullptr};
	bool closed_ = false;

	// Steady-clock nanoseconds at which the pending frame arrived.
	std::atomic<long long> frameArrivalTicks_{0};

	Microsoft::WRL::ComPtr<ID3D11Texture2D> texture_;
	int width_ = 0;
	int height_ = 0;
};

}
