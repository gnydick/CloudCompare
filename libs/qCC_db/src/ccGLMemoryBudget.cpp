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
#include "../include/ccGLMemoryResidency.h"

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

void ccGLMemoryBudget::release(std::uint64_t bytes)
{
	m_inUse -= (bytes < m_inUse ? bytes : m_inUse);
}

ccGLMemoryReservation::ccGLMemoryReservation(ccGLMemoryResidency& residency, std::uint64_t ownerId)
    : m_residency(residency)
    , m_ownerId(ownerId)
    , m_generation(residency.budget().generation())
{
	m_residency.add(this);
}

ccGLMemoryReservation::~ccGLMemoryReservation()
{
	m_residency.remove(this);
	m_residency.budget().release(m_bytes);
}

const ccGLMemoryBudget& ccGLMemoryReservation::budget() const
{
	return m_residency.budget();
}

bool ccGLMemoryReservation::generationChanged() const
{
	return m_residency.budget().generation() != m_generation;
}

void ccGLMemoryReservation::setBytes(std::uint64_t bytes)
{
	m_bytes      = bytes;
	m_generation = m_residency.budget().generation();
	if (m_bytes == 0)
	{
		m_evictRequested = false;
	}
}

bool ccGLMemoryReservation::resize(std::uint64_t bytes)
{
	ccGLMemoryBudget& budget = m_residency.budget();
	if (bytes > m_bytes)
	{
		if (!budget.reserve(bytes - m_bytes))
		{
			return false;
		}
	}
	else
	{
		budget.release(m_bytes - bytes);
	}
	setBytes(bytes);
	return true;
}

void ccGLMemoryReservation::clear()
{
	m_residency.budget().release(m_bytes);
	setBytes(0); // drops the eviction request
}

void ccGLMemoryReservation::markDrawn(std::int64_t rank, bool selected)
{
	m_rank     = rank;
	m_ranked   = true;
	m_selected = selected;
	m_residency.noteRank(rank);
}

ccGLReserveResult ccGLMemoryReservation::reserveFor(std::uint64_t bytes)
{
	if (fitsNow(bytes) && resize(bytes))
	{
		m_refusedBytes = 0;
		m_claimTotal   = 0;
		return ccGLReserveResult::Taken;
	}
	const std::vector<ccGLMemoryReservation*> targets = m_residency.targetsFor(*this, bytes - m_bytes);
	if (targets.empty())
	{
		m_refusedBytes = bytes;
		m_claimTotal   = 0;
		return ccGLReserveResult::Refused;
	}
	for (ccGLMemoryReservation* t : targets)
	{
		t->m_evictRequested = true;
	}
	// not resident in this frame either: it draws from RAM until a later reserve is taken
	m_refusedBytes = bytes;
	// the room that the targets free is kept for this holder through the next frame.
	// The claim is the total asked: what stays open is what the holder still lacks (all of it when it then releases
	// every buffer, as an all-or-none owner does)
	m_claimTotal = bytes;
	m_claimFrame = m_residency.frame();
	return ccGLReserveResult::Evicting;
}

bool ccGLMemoryReservation::fitsNow(std::uint64_t bytes) const
{
	// a shrink, or a growth that fits the room left by the claims of more important askers
	return bytes <= m_bytes || bytes - m_bytes <= m_residency.roomFor(*this);
}

bool ccGLMemoryReservation::canFit(std::uint64_t bytes) const
{
	if (fitsNow(bytes))
	{
		return true;
	}
	return !m_residency.targetsFor(*this, bytes - m_bytes).empty();
}

void ccGLMemoryReservation::setOnEvict(std::function<void()> release)
{
	m_onEvict = std::move(release);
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
