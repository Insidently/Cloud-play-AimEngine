#include "Direct3D11ViewportTarget.hpp"
#include "../RenderQueue.hpp"
#include "../GeometryBuffer.hpp"
#include "../../Misc/Exceptions.hpp"

namespace OSHGui
{
	namespace Drawing
	{
		//---------------------------------------------------------------------------
		//Constructor
		//---------------------------------------------------------------------------
		Direct3D11ViewportTarget::Direct3D11ViewportTarget(Direct3D11Renderer &owner)
			: Direct3D11RenderTarget(owner)
		{
			D3D11_VIEWPORT vp = {};
			uint32_t count = 1;
			owner.GetDevice().Context->RSGetViewports(&count, &vp);

			// The owning app sets the viewport itself every frame, so a missing
			// one at construction time is fine - start at 1x1 and let
			// SetDisplaySize grow the target.
			if (count != 1 || vp.Width <= 0.0f || vp.Height <= 0.0f)
			{
				SetArea(RectangleF(PointF(0.0f, 0.0f), SizeF(1.0f, 1.0f)));
				return;
			}

			SetArea(RectangleF(PointF(vp.TopLeftX, vp.TopLeftY), SizeF(vp.Width, vp.Height)));
		}
		//---------------------------------------------------------------------------
		Direct3D11ViewportTarget::Direct3D11ViewportTarget(Direct3D11Renderer &owner, const RectangleF &area)
			: Direct3D11RenderTarget(owner)
		{
			SetArea(area);
		}
		//---------------------------------------------------------------------------
		//Getter/Setter
		//---------------------------------------------------------------------------
		bool Direct3D11ViewportTarget::IsImageryCache() const
		{
			return false;
		}
		//---------------------------------------------------------------------------
	}
}
