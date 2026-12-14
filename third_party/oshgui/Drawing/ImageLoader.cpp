/*
 * OldSchoolHack GUI
 *
 * by KN4CK3R https://www.oldschoolhack.me/
 *
 * See license in OSHGui.hpp
 */

#include "ImageLoader.hpp"
#include "../Misc/Exceptions.hpp"

// The upstream fork loads images through SimpleImageLoader, whose implementation
// is not part of the public repository. Assistance draws every control with
// colours only and never loads an image texture, so the loader reports that
// image support is unavailable instead of pulling in an extra dependency.

namespace OSHGui
{
	namespace Drawing
	{
		ImageData LoadImageFromContainerToRGBABuffer(Misc::RawDataContainer & /*data*/)
		{
			throw Misc::Exception("image loading is not available");
		}
		//---------------------------------------------------------------------------
		ImageData LoadImageFromFileToRGBABuffer(const Misc::AnsiString & /*file*/)
		{
			throw Misc::Exception("image loading is not available");
		}
		//---------------------------------------------------------------------------
	}
}
