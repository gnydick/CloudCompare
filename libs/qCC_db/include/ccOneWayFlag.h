#pragma once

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

//! A yes/no answer that several parties give together: any yes makes it yes
/** A party adds its answer with |= and cannot take back the yes of another party: the flag has no assignment
    from a bool, so "flag = false" (and "flag = true") does not compile. It reads as a bool.
    Only the owner of the flag starts a new round: clear() is private, and the Owner class is the friend that calls
    it. "flag.clear()" in any other code does not compile. The declaration of a flag names its owner.
    The tests start a round with ccOneWayFlagTestAccess. This header only names that type: its definition is in
    the test code (libs/qCC_db/test/OneWayFlagTestAccess.h), and a test (TestOnlyNames) fails when product code names it.
    First use (#215): the LOD flags of a frame (CC_DRAW_CONTEXT), which each cloud of the view answers in its draw.
    Their owner is the window (ccGLWindowInterface).
**/
template <class Owner>
class ccOneWayFlag
{
  public:
	//! No yes yet
	constexpr ccOneWayFlag() = default;

	//! A copy is a new flag with the same answer (a copy of a draw context): it takes no yes from the first flag
	constexpr ccOneWayFlag(const ccOneWayFlag&) = default;

	//! No assignment from another flag: "flag = ccOneWayFlag()" and "flag = {}" would take back a yes
	ccOneWayFlag& operator=(const ccOneWayFlag&) = delete;

	//! Adds one answer: a yes stays, a no changes nothing
	ccOneWayFlag& operator|=(bool answer)
	{
		m_yes = m_yes || answer;
		return *this;
	}

	//! Whether a party said yes in this round
	constexpr operator bool() const
	{
		return m_yes;
	}

  private:
	//! The owner of the flag: the only product code that starts a new round
	friend Owner;
	//! The route of the tests to a new round (defined in test code only)
	friend struct ccOneWayFlagTestAccess;

	//! Starts a new round: no yes yet
	void clear()
	{
		m_yes = false;
	}

	bool m_yes = false;
};
