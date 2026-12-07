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
    from a bool, so "flag = false" (and "flag = true") does not compile. The owner of the flag starts a new round
    with clear(). It reads as a bool.
    First use (#215): the LOD flags of a frame (CC_DRAW_CONTEXT), which each cloud of the view answers in its draw.
**/
class ccOneWayFlag
{
  public:
	//! No yes yet
	constexpr ccOneWayFlag() = default;

	//! Adds one answer: a yes stays, a no changes nothing
	ccOneWayFlag& operator|=(bool answer)
	{
		m_yes = m_yes || answer;
		return *this;
	}

	//! Starts a new round: no yes yet (for the owner of the flag)
	void clear()
	{
		m_yes = false;
	}

	//! Whether a party said yes in this round
	constexpr operator bool() const
	{
		return m_yes;
	}

  private:
	bool m_yes = false;
};
