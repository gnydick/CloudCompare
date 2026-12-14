// ##########################################################################
// #                                                                        #
// #                               QCC_DB                                   #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU Library General Public License as       #
// #  published by the Free Software Foundation; version 2 or later of the  #
// #  License.                                                              #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

#include "../include/ccGLInstancing.h"

// Qt
#include <QOpenGLContext>
#include <QSurfaceFormat>

bool ccGLInstancing::TestHooks::forceUnsupported = false;

std::optional<ccGLInstancing> ccGLInstancing::For(QOpenGLContext* context)
{
	if (!context || TestHooks::forceUnsupported)
	{
		return std::nullopt;
	}

	// the core functions (3.3 and above), else the functions of the two extensions
	const QSurfaceFormat format = context->format();
	const bool           core   = format.majorVersion() > 3 || (format.majorVersion() == 3 && format.minorVersion() >= 3);
	QFunctionPointer     draw   = nullptr;
	QFunctionPointer     divisor = nullptr;
	if (core)
	{
		draw    = context->getProcAddress("glDrawArraysInstanced");
		divisor = context->getProcAddress("glVertexAttribDivisor");
	}
	if ((!draw || !divisor)
	    && context->hasExtension(QByteArrayLiteral("GL_ARB_draw_instanced"))
	    && context->hasExtension(QByteArrayLiteral("GL_ARB_instanced_arrays")))
	{
		draw    = context->getProcAddress("glDrawArraysInstancedARB");
		divisor = context->getProcAddress("glVertexAttribDivisorARB");
	}
	if (!draw || !divisor)
	{
		return std::nullopt;
	}

	return ccGLInstancing(reinterpret_cast<DrawArraysInstancedFn>(draw), reinterpret_cast<VertexAttribDivisorFn>(divisor));
}
