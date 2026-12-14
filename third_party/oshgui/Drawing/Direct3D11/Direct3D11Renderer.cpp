#include "Direct3D11Renderer.hpp"
#include "Direct3D11Texture.hpp"
#include "Direct3D11GeometryBuffer.hpp"
#include "Direct3D11RenderTarget.hpp"
#include "Direct3D11ViewportTarget.hpp"
#include "Direct3D11TextureTarget.hpp"
#include "../../Misc/Exceptions.hpp"

#include <d3dcompiler.h>
#include <cstring>
#include <string>

using DirectX::XMFLOAT4X4;
using DirectX::XMMATRIX;
using DirectX::XMLoadFloat4x4;
using DirectX::XMStoreFloat4x4;

const char shaderSource[] =
	"cbuffer UIParams : register(b0)\n"
	"{\n"
	"	row_major float4x4 WorldViewProjection;\n"
	"	uint UseTexture;\n"
	"	uint3 Padding;\n"
	"};\n"
	"\n"
	"Texture2D FontTexture : register(t0);\n"
	"SamplerState LinearSampler : register(s0);\n"
	"\n"
	"struct VSSceneIn\n"
	"{\n"
	"	float3 pos : POSITION;\n"
	"	float4 colour : COLOR;\n"
	"	float2 tex : TEXCOORD;\n"
	"};\n"
	"\n"
	"struct PSSceneIn\n"
	"{\n"
	"	float4 pos : SV_Position;\n"
	"	float4 colour : COLOR;\n"
	"	float2 tex : TEXCOORD;\n"
	"};\n"
	"\n"
	"PSSceneIn VS(VSSceneIn input)\n"
	"{\n"
	"	PSSceneIn output;\n"
	"	output.pos = mul(float4(input.pos, 1.0f), WorldViewProjection);\n"
	"	output.tex = input.tex;\n"
	"	output.colour.rgba = input.colour.bgra;\n"
	"	return output;\n"
	"}\n"
	"\n"
	"float4 PS(PSSceneIn input) : SV_Target\n"
	"{\n"
	"	if (UseTexture != 0)\n"
	"		return FontTexture.Sample(LinearSampler, input.tex) * input.colour;\n"
	"	return input.colour;\n"
	"}\n";

namespace OSHGui
{
	namespace Drawing
	{
		namespace
		{
			template <typename T>
			void ReleaseObject(T *&object)
			{
				if (object != nullptr)
				{
					object->Release();
					object = nullptr;
				}
			}

			ID3DBlob* CompileShader(const char *entry, const char *target)
			{
				ID3DBlob *blob = nullptr;
				ID3DBlob *errors = nullptr;

				const UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
				if (FAILED(D3DCompile(shaderSource, sizeof(shaderSource), nullptr, nullptr, nullptr,
					entry, target, flags, 0, &blob, &errors)))
				{
					std::string message = "OSHGui shader compilation failed";
					if (errors != nullptr)
					{
						message.assign(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize());
						errors->Release();
					}

					throw Misc::Exception(message);
				}

				if (errors != nullptr)
				{
					errors->Release();
				}

				return blob;
			}
		}

		//---------------------------------------------------------------------------
		//Constructor
		//---------------------------------------------------------------------------
		Direct3D11Renderer::Direct3D11Renderer(ID3D11Device *_device, ID3D11DeviceContext *_context)
			: device(_device, _context),
			  displaySize(GetViewportSize()),
			  displayDPI(96, 96),
			  defaultTarget(std::make_shared<Direct3D11ViewportTarget>(*this)),
			  stateBlock(_context),
			  vertexShader(nullptr),
			  pixelShader(nullptr),
			  inputLayout(nullptr),
			  constantBuffer(nullptr),
			  blendState(nullptr),
			  depthStencilState(nullptr),
			  clippedRasterizerState(nullptr),
			  unclippedRasterizerState(nullptr),
			  samplerState(nullptr),
			  useTexture(false)
		{
			XMStoreFloat4x4(&worldMatrix, DirectX::XMMatrixIdentity());
			XMStoreFloat4x4(&projectionMatrix, DirectX::XMMatrixIdentity());

			ID3DBlob *vertexBlob = CompileShader("VS", "vs_4_0");
			ID3DBlob *pixelBlob = CompileShader("PS", "ps_4_0");

			if (FAILED(device.Device->CreateVertexShader(vertexBlob->GetBufferPointer(),
				vertexBlob->GetBufferSize(), nullptr, &vertexShader)))
			{
				vertexBlob->Release();
				pixelBlob->Release();
				throw Misc::Exception();
			}

			if (FAILED(device.Device->CreatePixelShader(pixelBlob->GetBufferPointer(),
				pixelBlob->GetBufferSize(), nullptr, &pixelShader)))
			{
				vertexBlob->Release();
				pixelBlob->Release();
				throw Misc::Exception();
			}

			const D3D11_INPUT_ELEMENT_DESC vertexLayout[] =
			{
				{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
				{ "COLOR",    0, DXGI_FORMAT_R8G8B8A8_UNORM,  0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
				{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,	  0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			};

			const auto count = sizeof(vertexLayout) / sizeof(vertexLayout[0]);
			const HRESULT layoutResult = device.Device->CreateInputLayout(vertexLayout, count,
				vertexBlob->GetBufferPointer(), vertexBlob->GetBufferSize(), &inputLayout);

			vertexBlob->Release();
			pixelBlob->Release();

			if (FAILED(layoutResult))
			{
				throw Misc::Exception();
			}

			D3D11_BUFFER_DESC constantDescription = {};
			constantDescription.Usage = D3D11_USAGE_DYNAMIC;
			constantDescription.ByteWidth = sizeof(ShaderConstants);
			constantDescription.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
			constantDescription.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

			if (FAILED(device.Device->CreateBuffer(&constantDescription, nullptr, &constantBuffer)))
			{
				throw Misc::Exception();
			}

			D3D11_DEPTH_STENCIL_DESC depthDescription = {};
			depthDescription.DepthEnable = FALSE;
			depthDescription.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
			depthDescription.DepthFunc = D3D11_COMPARISON_LESS;
			depthDescription.StencilEnable = FALSE;

			if (FAILED(device.Device->CreateDepthStencilState(&depthDescription, &depthStencilState)))
			{
				throw Misc::Exception();
			}

			D3D11_BLEND_DESC blendDescription = {};
			blendDescription.AlphaToCoverageEnable = FALSE;
			blendDescription.IndependentBlendEnable = FALSE;
			blendDescription.RenderTarget[0].BlendEnable = TRUE;
			blendDescription.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
			blendDescription.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
			blendDescription.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
			blendDescription.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_INV_DEST_ALPHA;
			blendDescription.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
			blendDescription.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
			blendDescription.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

			if (FAILED(device.Device->CreateBlendState(&blendDescription, &blendState)))
			{
				throw Misc::Exception();
			}

			D3D11_RASTERIZER_DESC rasterizerDescription = {};
			rasterizerDescription.FillMode = D3D11_FILL_SOLID;
			rasterizerDescription.CullMode = D3D11_CULL_NONE;
			rasterizerDescription.FrontCounterClockwise = FALSE;
			rasterizerDescription.DepthClipEnable = FALSE;
			rasterizerDescription.ScissorEnable = TRUE;

			if (FAILED(device.Device->CreateRasterizerState(&rasterizerDescription, &clippedRasterizerState)))
			{
				throw Misc::Exception();
			}

			rasterizerDescription.ScissorEnable = FALSE;
			if (FAILED(device.Device->CreateRasterizerState(&rasterizerDescription, &unclippedRasterizerState)))
			{
				throw Misc::Exception();
			}

			D3D11_SAMPLER_DESC samplerDescription = {};
			samplerDescription.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
			samplerDescription.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
			samplerDescription.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
			samplerDescription.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
			samplerDescription.ComparisonFunc = D3D11_COMPARISON_NEVER;
			samplerDescription.MaxLOD = D3D11_FLOAT32_MAX;

			if (FAILED(device.Device->CreateSamplerState(&samplerDescription, &samplerState)))
			{
				throw Misc::Exception();
			}
		}
		//---------------------------------------------------------------------------
		Direct3D11Renderer::~Direct3D11Renderer()
		{
			ReleaseObject(samplerState);
			ReleaseObject(unclippedRasterizerState);
			ReleaseObject(clippedRasterizerState);
			ReleaseObject(blendState);
			ReleaseObject(depthStencilState);
			ReleaseObject(constantBuffer);
			ReleaseObject(inputLayout);
			ReleaseObject(pixelShader);
			ReleaseObject(vertexShader);
		}
		//---------------------------------------------------------------------------
		//Getter/Setter
		//---------------------------------------------------------------------------
		RenderTargetPtr& Direct3D11Renderer::GetDefaultRenderTarget()
		{
			return defaultTarget;
		}
		//---------------------------------------------------------------------------
		void Direct3D11Renderer::SetDisplaySize(const SizeF &size)
		{
			if (size != displaySize)
			{
				displaySize = size;

				auto area = defaultTarget->GetArea();
				area.SetSize(size);
				defaultTarget->SetArea(area);
			}
		}
		//---------------------------------------------------------------------------
		const SizeF& Direct3D11Renderer::GetDisplaySize() const
		{
			return displaySize;
		}
		//---------------------------------------------------------------------------
		const PointF& Direct3D11Renderer::GetDisplayDPI() const
		{
			return displayDPI;
		}
		//---------------------------------------------------------------------------
		uint32_t Direct3D11Renderer::GetMaximumTextureSize() const
		{
			return 8192;
		}
		//---------------------------------------------------------------------------
		SizeF Direct3D11Renderer::GetViewportSize()
		{
			D3D11_VIEWPORT vp = {};
			uint32_t count = 1;

			device.Context->RSGetViewports(&count, &vp);

			// No viewport is bound until the first frame is drawn, which is not
			// an error: the display size is updated every frame anyway.
			if (count != 1 || vp.Width <= 0.0f || vp.Height <= 0.0f)
			{
				return SizeF(1.0f, 1.0f);
			}

			return SizeF(vp.Width, vp.Height);
		}
		//---------------------------------------------------------------------------
		Direct3D11Renderer::IDevice11& Direct3D11Renderer::GetDevice()
		{
			return device;
		}
		//---------------------------------------------------------------------------
		void Direct3D11Renderer::UpdateConstants()
		{
			const XMMATRIX world = XMLoadFloat4x4(&worldMatrix);
			const XMMATRIX projection = XMLoadFloat4x4(&projectionMatrix);

			ShaderConstants constants;
			XMStoreFloat4x4(&constants.WorldViewProjection, DirectX::XMMatrixMultiply(world, projection));
			constants.UseTexture = useTexture ? 1u : 0u;
			constants.Padding[0] = 0;
			constants.Padding[1] = 0;
			constants.Padding[2] = 0;

			D3D11_MAPPED_SUBRESOURCE mapped;
			if (SUCCEEDED(device.Context->Map(constantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
			{
				std::memcpy(mapped.pData, &constants, sizeof(constants));
				device.Context->Unmap(constantBuffer, 0);
			}
		}
		//---------------------------------------------------------------------------
		void Direct3D11Renderer::BindTechniquePass(const bool clipped)
		{
			UpdateConstants();

			const float blendFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

			device.Context->IASetInputLayout(inputLayout);
			device.Context->VSSetShader(vertexShader, nullptr, 0);
			device.Context->VSSetConstantBuffers(0, 1, &constantBuffer);
			device.Context->PSSetShader(pixelShader, nullptr, 0);
			device.Context->PSSetConstantBuffers(0, 1, &constantBuffer);
			device.Context->PSSetSamplers(0, 1, &samplerState);
			device.Context->OMSetBlendState(blendState, blendFactor, 0xFFFFFFFF);
			device.Context->OMSetDepthStencilState(depthStencilState, 0);
			device.Context->RSSetState(clipped ? clippedRasterizerState : unclippedRasterizerState);
		}
		//---------------------------------------------------------------------------
		void Direct3D11Renderer::SetCurrentTextureShaderResource(ID3D11ShaderResourceView *srv)
		{
			device.Context->PSSetShaderResources(0, 1, &srv);
			useTexture = srv != nullptr;
		}
		//---------------------------------------------------------------------------
		void Direct3D11Renderer::SetProjectionMatrix(const XMFLOAT4X4 &matrix)
		{
			projectionMatrix = matrix;
		}
		//---------------------------------------------------------------------------
		void Direct3D11Renderer::SetWorldMatrix(const XMFLOAT4X4 &matrix)
		{
			worldMatrix = matrix;
		}
		//---------------------------------------------------------------------------
		//Runtime-Functions
		//---------------------------------------------------------------------------
		GeometryBufferPtr Direct3D11Renderer::CreateGeometryBuffer()
		{
			return std::make_shared<Direct3D11GeometryBuffer>(*this);
		}
		//---------------------------------------------------------------------------
		TextureTargetPtr Direct3D11Renderer::CreateTextureTarget()
		{
			return std::make_shared<Direct3D11TextureTarget>(*this);
		}
		//---------------------------------------------------------------------------
		TexturePtr Direct3D11Renderer::CreateTexture()
		{
			return std::shared_ptr<Direct3D11Texture>(new Direct3D11Texture(device));
		}
		//---------------------------------------------------------------------------
		TexturePtr Direct3D11Renderer::CreateTexture(const Misc::AnsiString &filename)
		{
			return std::shared_ptr<Direct3D11Texture>(new Direct3D11Texture(device, filename));
		}
		//---------------------------------------------------------------------------
		TexturePtr Direct3D11Renderer::CreateTexture(const SizeF &size)
		{
			return std::shared_ptr<Direct3D11Texture>(new Direct3D11Texture(device, size));
		}
		//---------------------------------------------------------------------------
		void Direct3D11Renderer::BeginRendering()
		{
			stateBlock.Capture();

			device.Context->IASetInputLayout(inputLayout);
			device.Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		}
		//---------------------------------------------------------------------------
		void Direct3D11Renderer::EndRendering()
		{
			stateBlock.Apply();

			stateBlock.Release();
		}
		//---------------------------------------------------------------------------
	}
}
