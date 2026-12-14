#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <vector>

namespace detect {

// Copies a capture texture (BGRA8, default usage) into a CPU-readable staging
// texture. The returned pointer is valid until the next Read call.
class FrameReader
{
public:
	// A mapped view of a staged region. The pixels point straight into the
	// mapping, so they are only valid until Unlock.
	struct View
	{
		const uint8_t* pixels = nullptr;
		int width = 0;
		int height = 0;
		int rowPitch = 0;
	};

	const uint8_t* Read(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11Texture2D* texture);

	// Reads only a sub-rectangle of the texture. Copying just the detection
	// region keeps the GPU->CPU readback small instead of moving the whole
	// desktop surface every inference.
	const uint8_t* Read(ID3D11Device* device, ID3D11DeviceContext* context,
		ID3D11Texture2D* texture, int x, int y, int width, int height);

	// Stages a sub-rectangle and maps it without copying it out: the view can
	// be resampled straight into the detector's input tensor. Pair with Unlock.
	bool Lock(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11Texture2D* texture,
		int regionX, int regionY, int regionWidth, int regionHeight, View& view);
	void Unlock();

	int Width() const { return width_; }
	int Height() const { return height_; }

	// Tightly packed BGRA rows (RowPitch stripped).
	const uint8_t* Pixels() const { return buffer_.data(); }

private:
	bool EnsureStaging(ID3D11Device* device, int width, int height);

	Microsoft::WRL::ComPtr<ID3D11Texture2D> staging_;
	ID3D11DeviceContext* context_ = nullptr;
	bool mapped_ = false;
	std::vector<uint8_t> buffer_;
	int width_ = 0;
	int height_ = 0;
};

}
