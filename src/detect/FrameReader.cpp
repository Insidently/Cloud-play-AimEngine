#include "detect/FrameReader.h"

#include "util/Log.h"

#include <cstring>

namespace detect {

bool FrameReader::EnsureStaging(ID3D11Device* device, int width, int height)
{
	staging_.Reset();

	D3D11_TEXTURE2D_DESC description{};
	description.Width = static_cast<UINT>(width);
	description.Height = static_cast<UINT>(height);
	description.MipLevels = 1;
	description.ArraySize = 1;
	description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
	description.SampleDesc.Count = 1;
	description.Usage = D3D11_USAGE_STAGING;
	description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

	// A staging texture this large is used by the capture path and by the
	// detector worker, which copies the pixels out immediately, so the staging
	// surface itself is created with concurrency disabled.
	if (FAILED(device->CreateTexture2D(&description, nullptr, &staging_)))
		return false;

	width_ = width;
	height_ = height;
	return true;
}

const uint8_t* FrameReader::Read(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11Texture2D* texture)
{
	if (device == nullptr || context == nullptr || texture == nullptr)
		return nullptr;

	D3D11_TEXTURE2D_DESC description{};
	texture->GetDesc(&description);

	return Read(device, context, texture, 0, 0,
		static_cast<int>(description.Width), static_cast<int>(description.Height));
}

const uint8_t* FrameReader::Read(ID3D11Device* device, ID3D11DeviceContext* context,
	ID3D11Texture2D* texture, int regionX, int regionY, int regionWidth, int regionHeight)
{
	if (device == nullptr || context == nullptr || texture == nullptr)
		return nullptr;

	D3D11_TEXTURE2D_DESC description{};
	texture->GetDesc(&description);

	const int width = (std::min)(regionWidth, static_cast<int>(description.Width) - regionX);
	const int height = (std::min)(regionHeight, static_cast<int>(description.Height) - regionY);
	if (width <= 0 || height <= 0 || regionX < 0 || regionY < 0)
		return nullptr;

	if (!staging_ || width != width_ || height != height_)
	{
		if (!EnsureStaging(device, width, height))
			return nullptr;
	}

	D3D11_BOX box{};
	box.left = static_cast<UINT>(regionX);
	box.top = static_cast<UINT>(regionY);
	box.front = 0;
	box.right = static_cast<UINT>(regionX + width);
	box.bottom = static_cast<UINT>(regionY + height);
	box.back = 1;

	context->CopySubresourceRegion(staging_.Get(), 0, 0, 0, 0, texture, 0, &box);

	D3D11_MAPPED_SUBRESOURCE mapped{};
	if (FAILED(context->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
		return nullptr;

	// Copy while the staging texture is still mapped: the pointer becomes
	// invalid the moment it is unmapped. RowPitch can be padded past
	// width * 4, so rows are copied one at a time.
	const size_t rowBytes = static_cast<size_t>(width) * 4;
	buffer_.resize(rowBytes * static_cast<size_t>(height));
	const uint8_t* source = static_cast<const uint8_t*>(mapped.pData);
	for (int y = 0; y < height; ++y)
	{
		std::memcpy(buffer_.data() + static_cast<size_t>(y) * rowBytes,
			source + static_cast<size_t>(y) * mapped.RowPitch, rowBytes);
	}

	context->Unmap(staging_.Get(), 0);

	return buffer_.data();
}

bool FrameReader::Lock(ID3D11Device* device, ID3D11DeviceContext* context,
	ID3D11Texture2D* texture, int regionX, int regionY, int regionWidth, int regionHeight,
	View& view)
{
	view = {};

	if (device == nullptr || context == nullptr || texture == nullptr)
		return false;

	D3D11_TEXTURE2D_DESC description{};
	texture->GetDesc(&description);

	const int width = (std::min)(regionWidth, static_cast<int>(description.Width) - regionX);
	const int height = (std::min)(regionHeight, static_cast<int>(description.Height) - regionY);
	if (width <= 0 || height <= 0 || regionX < 0 || regionY < 0)
		return false;

	if (!staging_ || width != width_ || height != height_)
	{
		if (!EnsureStaging(device, width, height))
			return false;
	}

	D3D11_BOX box{};
	box.left = static_cast<UINT>(regionX);
	box.top = static_cast<UINT>(regionY);
	box.front = 0;
	box.right = static_cast<UINT>(regionX + width);
	box.bottom = static_cast<UINT>(regionY + height);
	box.back = 1;

	context->CopySubresourceRegion(staging_.Get(), 0, 0, 0, 0, texture, 0, &box);

	D3D11_MAPPED_SUBRESOURCE mapped{};
	if (FAILED(context->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
		return false;

	context_ = context;
	mapped_ = true;

	view.pixels = static_cast<const uint8_t*>(mapped.pData);
	view.width = width;
	view.height = height;
	view.rowPitch = static_cast<int>(mapped.RowPitch);
	return true;
}

void FrameReader::Unlock()
{
	if (!mapped_ || context_ == nullptr)
		return;

	context_->Unmap(staging_.Get(), 0);
	context_ = nullptr;
	mapped_ = false;
}

}
