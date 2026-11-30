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

// System
#include <cassert>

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

void ccGLMemoryBudget::takeAboveLimit(std::uint64_t bytes)
{
	const std::uint64_t free = UINT64_MAX - m_inUse;
	m_inUse += (bytes < free ? bytes : free);
}

ccGLMemoryReservation::ccGLMemoryReservation(ccGLMemoryResidency& residency, std::uint64_t ownerId)
    : m_residency(residency)
    , m_ownerId(ownerId)
{
	// no registration here (#112 Ruling 18): an object made on a worker thread and never drawn touches no list
}

ccGLMemoryReservation::~ccGLMemoryReservation()
{
	if (!m_registered)
	{
		// never used: it holds no byte and is in no list
		assert(m_bytes == 0);
		return;
	}
	if (listed())
	{
		m_residency.remove(this);
	}
	if (m_bytes != 0)
	{
		m_residency.budget().release(m_bytes);
	}
}

void ccGLMemoryReservation::setOwnerId(std::uint64_t ownerId)
{
	if (!listed())
	{
		m_ownerId = ownerId;
		return;
	}
	// the rank index of the residency follows the owner
	m_residency.setOwnerOf(*this, ownerId);
}

void ccGLMemoryReservation::registerOnce()
{
	if (m_registered)
	{
		return;
	}
	m_registered = true;
	m_generation = m_residency.budget().generation();
	if (listed())
	{
		m_residency.add(this);
	}
}

void ccGLMemoryReservation::setPinned(bool pinned)
{
	if (pinned == m_pinned)
	{
		return;
	}
	if (listed())
	{
		m_residency.remove(this); // with its rank (the rank index reads m_ranked)
	}
	m_pinned = pinned;
	// no rank, no claim, no request, not shown: as a holder never drawn. A pinned holder keeps this state
	m_rank         = ccGLMemoryResidency::RankUnset;
	m_ranked       = false;
	m_selected     = false;
	m_claimTotal   = 0;
	m_refusedBytes = 0;
	m_shownByDraw  = false;
	dropEvictRequestLocked(); // in no list now: no residency path reads the request
	if (listed())
	{
		m_residency.add(this);
	}
}

const ccGLMemoryBudget& ccGLMemoryReservation::budget() const
{
	return m_residency.budget();
}

bool ccGLMemoryReservation::generationChanged() const
{
	if (!m_registered)
	{
		return false; // no change of the budget was made yet
	}
	return m_residency.budget().generation() != m_generation;
}

void ccGLMemoryReservation::setBytes(std::uint64_t bytes)
{
	m_bytes      = bytes;
	m_generation = m_residency.budget().generation();
	if (m_bytes != 0)
	{
		setOutcome(ccGLHolderOutcome::Held);
	}
	else
	{
		// the request is read and dropped under the residency mutex: endHiddenNamingLocked reads the namers under it
		if (m_residency.dropEvictRequestOf(*this))
		{
			// given back for a more important holder, or for a lower limit
			setOutcome(ccGLHolderOutcome::OverBudget);
		}
	}
}

void ccGLMemoryReservation::dropEvictRequestLocked()
{
	m_evictRequested = false;
	m_namedForHidden = false;
	m_hiddenNamers.clear();
}

void ccGLMemoryReservation::setOutcome(ccGLHolderOutcome outcome)
{
	m_outcome      = outcome;
	m_outcomeStamp = ++m_residency.m_outcomeStamps;
}

bool ccGLMemoryReservation::resize(std::uint64_t bytes)
{
	registerOnce();
	ccGLMemoryBudget& budget = m_residency.budget();
	const bool        grows  = bytes > m_bytes;
	if (grows)
	{
		if (m_pinned)
		{
			budget.takeAboveLimit(bytes - m_bytes);
		}
		else if (!budget.reserve(bytes - m_bytes))
		{
			return false;
		}
	}
	else
	{
		budget.release(m_bytes - bytes);
	}
	setBytes(bytes);
	if (grows && m_pinned)
	{
		// the buffer holders give way, least important first (a pinned holder is in no list: never one of them)
		m_residency.trimToLimit();
	}
	return true;
}

void ccGLMemoryReservation::clear()
{
	if (!m_registered)
	{
		// never used: no byte, no request
		return;
	}
	m_residency.budget().release(m_bytes);
	setBytes(0); // drops the eviction request
}

void ccGLMemoryReservation::markDrawn(std::int64_t rank, bool selected)
{
	registerOnce();
	if (m_outcome == ccGLHolderOutcome::NotDrawn)
	{
		m_outcome = ccGLHolderOutcome::Drawn;
	}
	if (m_pinned)
	{
		return; // no rank, no shown state: a pinned holder is in no list
	}
	m_residency.markDrawn(*this, rank, selected);
}

bool ccGLMemoryReservation::shown() const
{
	return listed() && m_residency.shownOf(m_ownerId);
}

void ccGLMemoryReservation::markAllocationFailed()
{
	registerOnce();
	setOutcome(ccGLHolderOutcome::GpuError);
}

void ccGLMemoryReservation::markNoFastPath()
{
	registerOnce();
	setOutcome(ccGLHolderOutcome::NoFastPath);
}

ccGLReserveResult ccGLMemoryReservation::reserveFor(std::uint64_t bytes)
{
	registerOnce();
	if (fitsNow(bytes) && resize(bytes))
	{
		m_refusedBytes = 0;
		m_claimTotal   = 0;
		setOutcome(ccGLHolderOutcome::Held);
		return ccGLReserveResult::Taken;
	}
	const std::vector<ccGLMemoryResidency::Target> targets = m_residency.targetsFor(*this, bytes - m_bytes);
	if (targets.empty())
	{
		m_refusedBytes = bytes;
		m_claimTotal   = 0;
		setOutcome(ccGLHolderOutcome::OverBudget);
		return ccGLReserveResult::Refused;
	}
	m_residency.nameTargets(*this, targets);
	// not resident in this frame either: it draws from RAM until a later reserve is taken
	m_refusedBytes = bytes;
	setOutcome(ccGLHolderOutcome::OverBudget);
	// the room that the targets free is kept for this holder until its next draw in a later frame (see the residency).
	// The claim is the total asked: what stays open is what the holder still lacks (all of it when it then releases
	// every buffer, as an all-or-none owner does)
	m_claimTotal = bytes;
	m_claimFrame = m_residency.frame();
	m_claimView  = m_residency.view();
	return ccGLReserveResult::Evicting;
}

ccGLReserveResult ccGLMemoryReservation::reserveTogether(std::initializer_list<Ask> asks)
{
	if (asks.size() == 0)
	{
		return ccGLReserveResult::Taken;
	}
	ccGLMemoryReservation& first  = *asks.begin()->holder;
	std::uint64_t          growth = 0;
	std::uint64_t          total  = 0;
	for (const Ask& ask : asks)
	{
		assert(&ask.holder->m_residency == &first.m_residency && ask.holder->m_ownerId == first.m_ownerId);
		growth += (ask.bytes > ask.holder->m_bytes) ? ask.bytes - ask.holder->m_bytes : 0;
		total += ask.bytes;
	}

	if (growth != 0)
	{
		const ccGLReserveResult result = first.reserveFor(first.m_bytes + growth);
		if (result != ccGLReserveResult::Taken)
		{
			// the object releases every buffer: what it needs then is the total of the asks
			first.m_refusedBytes = total;
			if (result == ccGLReserveResult::Evicting)
			{
				first.m_claimTotal = total;
			}
			return result;
		}
	}

	// the first holder took the growth of all: each other holder takes its part from it (the room is the bytes just freed)
	for (const Ask& ask : asks)
	{
		ccGLMemoryReservation& h = *ask.holder;
		if (&h == &first || ask.bytes <= h.m_bytes)
		{
			continue;
		}
		const std::uint64_t part  = ask.bytes - h.m_bytes;
		const bool          moved = first.resize(first.m_bytes - part) && h.resize(ask.bytes);
		// unreachable: the shrink of the first holder made exactly this room (else a later reserveFor of the holder asks for it)
		assert(moved);
		(void)moved;
	}
	// the shrinks, and the first holder at its own ask
	for (const Ask& ask : asks)
	{
		if (ask.bytes < ask.holder->m_bytes)
		{
			const bool shrunk = ask.holder->resize(ask.bytes);
			assert(shrunk);
			(void)shrunk;
		}
	}
	return ccGLReserveResult::Taken;
}

bool ccGLMemoryReservation::reserveOptional(std::uint64_t bytes)
{
	registerOnce();	// the room of an optional ask: the room left by the claims (Task 16, B-3: also the unused kinds of the other holders).
	// No target, no claim, no refused bytes: a refusal leaves the holder and the residency as they were
	if (!fitsNow(bytes))
	{
		return false;
	}
	// resize can still refuse a growth that the budget does not hold (a limit below the bytes in use)
	return resize(bytes);
}

bool ccGLMemoryReservation::fitsNow(std::uint64_t bytes) const
{
	// pinned (taken above the limit too), a shrink, or a growth that fits the room left by the claims of more important askers
	return m_pinned || bytes <= m_bytes || bytes - m_bytes <= m_residency.roomFor(*this);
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
