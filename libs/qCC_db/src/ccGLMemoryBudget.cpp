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

#include "../include/ccGLMemoryBudget.h"

// Qt
#include <QOpenGLContext>
#include <QOpenGLFunctions_2_1>

namespace
{
	constexpr GLenum NvxDedicatedVidmem = 0x9047;
	constexpr GLenum AtiVboFreeMemory = 0x87FB;

	//! Clears the GL error flags (bounded: a lost context may report an error forever)
	void ClearGLErrors(QOpenGLFunctions_2_1* gl)
	{
		for (int i = 0; i < 16 && gl->glGetError() != GL_NO_ERROR; ++i)
		{
		}
	}

	//! First value of a memory query, in KiB. 0 when the extension is absent, the query fails or it gives 0.
	std::uint64_t QueryKiB(QOpenGLFunctions_2_1* gl, const char* extension, GLenum pname)
	{
		const QOpenGLContext* context = QOpenGLContext::currentContext();
		if (!context || !context->hasExtension(extension))
		{
			return 0;
		}
		ClearGLErrors(gl); // an earlier error must not look like ours
		GLint values[4] = {0, 0, 0, 0}; // the ATI query writes four values
		gl->glGetIntegerv(pname, values);
		const bool failed = (gl->glGetError() != GL_NO_ERROR);
		ClearGLErrors(gl);
		return (failed || values[0] <= 0) ? 0 : static_cast<std::uint64_t>(values[0]);
	}
} // namespace

void ccGLMemoryBudget::setLimit(std::uint64_t bytes)
{
	if (bytes < m_limit)
	{
		++m_generation;
	}
	m_limit = bytes;
}

bool ccGLMemoryBudget::reserve(std::uint64_t bytes)
{
	// 'm_inUse + bytes > m_limit' could wrap: room() never does
	if (bytes > room())
	{
		return false;
	}
	m_inUse += bytes;
	return true;
}

ccGLMemoryReservation::ccGLMemoryReservation(ccGLMemoryBudget& budget)
    : m_budget(budget)
    , m_generation(budget.generation())
{
}

ccGLMemoryReservation::~ccGLMemoryReservation()
{
	m_budget.release(m_bytes);
}

bool ccGLMemoryReservation::resize(std::uint64_t bytes)
{
	if (bytes > m_bytes)
	{
		if (!m_budget.reserve(bytes - m_bytes))
		{
			return false;
		}
	}
	else
	{
		m_budget.release(m_bytes - bytes);
	}
	m_bytes      = bytes;
	m_generation = m_budget.generation();
	return true;
}

void ccGLMemoryReservation::clear()
{
	m_budget.release(m_bytes);
	m_bytes      = 0;
	m_generation = m_budget.generation();
}

bool ccGLMemoryReservation::renew()
{
	const std::uint64_t bytes = m_bytes;
	m_budget.release(m_bytes);
	m_bytes      = 0;
	m_generation = m_budget.generation();
	if (!m_budget.reserve(bytes))
	{
		return false;
	}
	m_bytes = bytes;
	return true;
}

void ccGLMemoryBudget::release(std::uint64_t bytes)
{
	m_inUse -= (bytes < m_inUse ? bytes : m_inUse);
}

ccGLMemoryBudget& ccCloudGLMemoryBudget()
{
	static ccGLMemoryBudget budget;
	return budget;
}

std::uint64_t ccGLAutomaticBudget(QOpenGLFunctions_2_1* gl)
{
	if (!gl)
	{
		return ccGLMemoryBudget::FallbackLimit;
	}

	std::uint64_t kiB = QueryKiB(gl, "GL_NVX_gpu_memory_info", NvxDedicatedVidmem);
	if (kiB == 0)
	{
		kiB = QueryKiB(gl, "GL_ATI_meminfo", AtiVboFreeMemory);
	}
	const std::uint64_t half = (kiB * 1024) / 2;
	return half > 0 ? half : ccGLMemoryBudget::FallbackLimit;
}
