/*
 * OldSchoolHack GUI
 *
 * by KN4CK3R https://www.oldschoolhack.me/
 *
 * See license in OSHGui.hpp
 */

#ifndef OSHGUI_DRAWING_DIRECT3D11RENDERER_HPP
#define OSHGUI_DRAWING_DIRECT3D11RENDERER_HPP

#include "../Renderer.hpp"
#include "Direct3D11StateBlock.hpp"

#include <vector>
#include <map>

#include <d3d11.h>
#include <DirectXMath.h>

namespace OSHGui
{
	namespace Drawing
	{
		class Direct3D11Texture;
		class Direct3D11TextureTarget;
		class Direct3D11GeometryBuffer;

		/**
		 * Die Direct3D11 Variante des Renderer.
		 *
		 * Draws with plain Direct3D11 shaders instead of the legacy Effects11
		 * framework, so the only build dependency is d3dcompiler.
		 */
		class OSHGUI_EXPORT Direct3D11Renderer : public Renderer
		{
		public:
			struct IDevice11
			{
				IDevice11(ID3D11Device *device, ID3D11DeviceContext *context)
					: Device(device),
					  Context(context)
				{

				}

				ID3D11Device *Device;
				ID3D11DeviceContext *Context;
			};

			/**
			 * Konstruktor der Klasse.
			 *
			 * \param device Direct3D11 Device
			 */
			Direct3D11Renderer(ID3D11Device *device, ID3D11DeviceContext *context);
			/**
			 * Destruktor der Klasse.
			 */
			~Direct3D11Renderer();

			/**
			 * Ruft das Direct3D11 Device ab.
			 */
			IDevice11& GetDevice();

			void BindTechniquePass(const bool clipped);
			void SetCurrentTextureShaderResource(ID3D11ShaderResourceView *srv);
			void SetProjectionMatrix(const DirectX::XMFLOAT4X4 &matrix);
			void SetWorldMatrix(const DirectX::XMFLOAT4X4 &matrix);

			virtual RenderTargetPtr& GetDefaultRenderTarget() override;
			virtual GeometryBufferPtr CreateGeometryBuffer() override;
			virtual TextureTargetPtr CreateTextureTarget() override;
			virtual TexturePtr CreateTexture() override;
			virtual TexturePtr CreateTexture(const Misc::AnsiString &filename) override;
			virtual TexturePtr CreateTexture(const SizeF &size) override;

			virtual void BeginRendering() override;
			virtual void EndRendering() override;
			virtual void PreD3DReset() override {};
			virtual void PostD3DReset() override {};
			virtual void SetDisplaySize(const SizeF &sz) override;
			virtual const SizeF& GetDisplaySize() const override;
			virtual const PointF& GetDisplayDPI() const override;
			virtual uint32_t GetMaximumTextureSize() const override;

		private:
			/**
			 * Ruft die Gr��e des Viewport ab.
			 *
			 * \return Gr��e des Viewport
			 */
			SizeF GetViewportSize();

			void UpdateConstants();

			struct ShaderConstants
			{
				DirectX::XMFLOAT4X4 WorldViewProjection;
				uint32_t UseTexture;
				uint32_t Padding[3];
			};

			IDevice11 device;
			
			SizeF displaySize;
			PointF displayDPI;
			
			RenderTargetPtr defaultTarget;

			Direct3D11StateBlock stateBlock;

			ID3D11VertexShader *vertexShader;
			ID3D11PixelShader *pixelShader;
			ID3D11InputLayout *inputLayout;
			ID3D11Buffer *constantBuffer;
			ID3D11BlendState *blendState;
			ID3D11DepthStencilState *depthStencilState;
			ID3D11RasterizerState *clippedRasterizerState;
			ID3D11RasterizerState *unclippedRasterizerState;
			ID3D11SamplerState *samplerState;

			DirectX::XMFLOAT4X4 worldMatrix;
			DirectX::XMFLOAT4X4 projectionMatrix;

			bool useTexture;
		};
	}
}

#endif
