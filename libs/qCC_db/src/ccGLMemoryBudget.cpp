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

ccGLMemoryReservation::ccGLMemoryReservation(ccGLMemoryResidency& residency)
    : ccGLMemoryReservation(residency, ccGLMemoryResidency::NewKey())
{
}

ccGLMemoryReservation::ccGLMemoryReservation(ccGLMemoryResidency& residency, const ccGLResidencyKey& key)
    : m_residency(residency)
    , m_ownerId(key.id())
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

void ccGLMemoryReservation::setKey(const ccGLResidencyKey& key)
{
	// the owner index and the rank index of the residency follow the owner (a holder in no list: the ID only)
	m_residency.setOwnerOf(*this, key.id());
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
	m_residency.clearDrawStateOf(*this);
	m_claimTotal   = 0;
	m_refusedBytes = 0;
	m_trimRequested = false;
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
	m_residency.setBytesOf(*this, bytes); // the importance order of the residency follows the bytes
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
	// B-3: a trim target gives back its unused kinds at its next draw (the owner's context is current)
	if (m_trimUnused && m_residency.takeTrimRequest(*this))
	{
		m_trimUnused(false);
	}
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

ccGLAskOutcome ccGLMemoryReservation::askFor(std::uint64_t bytes)
{
	Pending       ask{{this, bytes}, 0};
	const Decided decided = decide(&ask, 1, false);
	// the bytes of the ask now: the object's own unused kinds, when they went, left it
	return {settle(decided.step, ask.ask.bytes), decided.work};
}

std::uint64_t ccGLMemoryReservation::growthOf(const Pending* asks, std::size_t count)
{
	std::uint64_t growth = 0;
	for (std::size_t i = 0; i < count; ++i)
	{
		const Ask& ask = asks[i].ask;
		growth += (ask.bytes > ask.holder->m_bytes) ? ask.bytes - ask.holder->m_bytes : 0;
	}
	return growth;
}

ccGLMemoryReservation::Decided ccGLMemoryReservation::decide(Pending* asks, std::size_t count, bool optional)
{
	ccGLMemoryReservation&                 first = *asks[0].ask.holder;
	const ccGLMemoryResidency::TargetScope scope = optional ? ccGLMemoryResidency::TargetScope::UnusedKindsOnly : ccGLMemoryResidency::TargetScope::WholeObjects;
	first.registerOnce();
	Decided decided;
	// at most two turns: the second one only after the object's own unused kinds went (the room changed)
	for (bool ownGiven = false;; ownGiven = true)
	{
		const std::uint64_t growth = growthOf(asks, count);
		if (first.fitsNow(first.m_bytes + growth))
		{
			decided.step = RoomStep::Fits;
			return decided;
		}
		// the one read of the room order for this state of the holders: what follows acts on this plan
		const ccGLMemoryResidency::Plan plan = first.m_residency.planFor(first, growth, scope);
		++decided.work.plans;
		decided.work.holdersOrdered += plan.ordered;
		decided.work.holdersVisited += plan.visited;
		if (plan.targets.empty())
		{
			decided.step = RoomStep::NoRoom;
			return decided;
		}
		if (ownGiven || !plan.ownOnly())
		{
			// a less important holder gives first (owner ruling "Least important first"): the ask names the targets
			// (the asker's own unused kinds are never named: released in an ask, or with every buffer)
			first.m_residency.nameTargets(first, plan.targets);
			decided.step = RoomStep::Named;
			return decided;
		}
		// B-3: the object's own unused kinds alone cover the ask: they go now, and each ask drops what its holder gave back
		giveOwnUnused(asks, count);
	}
}

void ccGLMemoryReservation::giveOwnUnused(Pending* asks, std::size_t count)
{
	ccGLMemoryReservation& first = *asks[0].ask.holder;
	for (std::size_t i = 0; i < count; ++i)
	{
		asks[i].held = asks[i].ask.holder->m_bytes;
	}
	if (first.m_residency.trimUnusedOfOwnerNow(first.m_ownerId) == 0)
	{
		return;
	}
	for (std::size_t i = 0; i < count; ++i)
	{
		// the bytes given back were bytes that stay in the ask: they leave it
		const std::uint64_t given = asks[i].held - asks[i].ask.holder->m_bytes;
		asks[i].ask.bytes -= (given < asks[i].ask.bytes ? given : asks[i].ask.bytes);
	}
}

ccGLReserveResult ccGLMemoryReservation::settle(RoomStep step, std::uint64_t bytes)
{
	registerOnce();
	if (step == RoomStep::Fits && resize(bytes))
	{
		m_refusedBytes = 0;
		m_claimTotal   = 0;
		setOutcome(ccGLHolderOutcome::Held);
		return ccGLReserveResult::Taken;
	}
	// not resident in this frame: it draws from RAM until a later reserve is taken
	m_refusedBytes = bytes;
	setOutcome(ccGLHolderOutcome::OverBudget);
	if (step != RoomStep::Named)
	{
		m_claimTotal = 0;
		return ccGLReserveResult::Refused;
	}
	// the room that the targets free is kept for this holder until its next draw in a later frame (see the residency).
	// The claim is the total asked: what stays open is what the holder still lacks (all of it when it then releases
	// every buffer, as an all-or-none owner does)
	m_claimTotal = bytes;
	m_claimFrame = m_residency.frame();
	m_claimView  = m_residency.view();
	return ccGLReserveResult::Evicting;
}

ccGLAskOutcome ccGLMemoryReservation::reserveAsks(Pending* asks, std::size_t count)
{
	ccGLMemoryReservation& first  = *asks[0].ask.holder;
	ccGLAskWork            work;
	std::uint64_t          growth = 0;
	std::uint64_t          total  = 0;
	const auto             sum    = [&]()
	{
		growth = growthOf(asks, count);
		total  = 0;
		for (std::size_t i = 0; i < count; ++i)
		{
			const Ask& ask = asks[i].ask;
			assert(&ask.holder->m_residency == &first.m_residency && ask.holder->m_ownerId == first.m_ownerId);
			total += ask.bytes;
		}
	};
	sum();
	RoomStep step = RoomStep::Fits;
	if (growth != 0)
	{
		const Decided decided = decide(asks, count, false);
		step                  = decided.step;
		work                  = decided.work;
		// B-3: when the object's own unused kinds went, each ask dropped what its holder gave back
		sum();
	}

	if (growth != 0)
	{
		const ccGLReserveResult result = first.settle(step, first.m_bytes + growth);
		if (result != ccGLReserveResult::Taken)
		{
			// the object releases every buffer: what it needs then is the total of the asks
			first.m_refusedBytes = total;
			if (result == ccGLReserveResult::Evicting)
			{
				first.m_claimTotal = total;
			}
			return {result, work};
		}
	}

	// the first holder took the growth of all: each other holder takes its part from it (the room is the bytes just freed)
	for (std::size_t i = 0; i < count; ++i)
	{
		const Ask&             ask = asks[i].ask;
		ccGLMemoryReservation& h   = *ask.holder;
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
	for (std::size_t i = 0; i < count; ++i)
	{
		const Ask& ask = asks[i].ask;
		if (ask.bytes < ask.holder->m_bytes)
		{
			const bool shrunk = ask.holder->resize(ask.bytes);
			assert(shrunk);
			(void)shrunk;
		}
	}
	return {ccGLReserveResult::Taken, work};
}

ccGLOptionalOutcome ccGLMemoryReservation::askOptional(std::uint64_t bytes)
{
	// No claim, no refused bytes, no whole object: a refusal leaves the holders and the residency as they were, but for
	// the unused kinds (B-3): the object's own go now when they alone cover the ask; else the ones of the other holders
	// are named (given back at their next draw or at the end of the paint). The room is not claimed: the next optional
	// ask takes it if it is still free
	Pending       ask{{this, bytes}, 0};
	const Decided decided = decide(&ask, 1, true);
	// resize can still refuse a growth that the budget does not hold (a limit below the bytes in use)
	return {decided.step == RoomStep::Fits && resize(ask.ask.bytes), decided.work};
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
	// the room order (B-3): unused kinds, the object's own included, then whole objects
	return !m_residency.targetsFor(*this, bytes - m_bytes, ccGLMemoryResidency::TargetScope::WholeObjects).empty();
}

void ccGLMemoryReservation::setOnEvict(std::function<void()> release)
{
	m_onEvict = std::move(release);
}

void ccGLMemoryReservation::setUnused(std::function<std::uint64_t(bool ownAsk)> unusedBytes, std::function<void(bool ownAsk)> trimUnused)
{
	m_residency.setUnusedBytesOf(*this, std::move(unusedBytes));
	m_trimUnused = std::move(trimUnused);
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
