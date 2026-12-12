// ##########################################################################
// #                                                                        #
// #                              CLOUDCOMPARE                              #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU General Public License as published by  #
// #  the Free Software Foundation; version 2 or later of the License.      #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

// Compile probe of the checks of a data member list (ccDataMemberList.h, #264). Not a part of any build: a test
// builds each case, and reads what the compiler does with it (CheckCompileRefused.cmake).
// The class is a look-alike of ccDrawableObject: virtual functions, no base class, display flags, a pointer.
// CC_PROBE_CASE:
// 0: the list has each member of the class: the compiler must accept it;
// 1: the class has one more member that the list does not have (it makes the class larger): refused;
// 2: the list has another type for a member (the size is the same): refused;
// 3: the list has a member that the class does not have (renamed or removed; the size is the same): refused;
// 4: the class has one more flag in bytes that it did not use (the size is the same): ACCEPTED. The compile checks
//    do not see this one: the scan of the header text does (TestLODFrameRateSceneMembers, with its control).

#include <ccDataMemberList.h>

namespace
{
	class LookAlike
	{
	  public:
		virtual ~LookAlike() = default;

	  protected:
		bool m_visible = false;
#if CC_PROBE_CASE != 3
		bool m_selected = false;
#else
		bool m_selectedWithANewName = false;
#endif
#if CC_PROBE_CASE == 4
		bool m_oneMoreFlag = false;
#endif
		void* m_display = nullptr;
#if CC_PROBE_CASE == 1
		double m_oneMoreMember = 0;
#endif
	};

#if CC_PROBE_CASE == 2
#define CC_PROBE_TYPE_OF_SELECTED int
#else
#define CC_PROBE_TYPE_OF_SELECTED bool
#endif

#define CC_PROBE_LIST(READ, SKIP)                      \
	READ(bool, m_visible, 0)                           \
	READ(CC_PROBE_TYPE_OF_SELECTED, m_selected, 0)     \
	SKIP(void*, m_display, "a pointer")

	CC_DATA_MEMBERS_FILL(LookAlike, Mirror, CC_PROBE_LIST);
	CC_DATA_MEMBERS_HAVE_THE_TYPES_OF(LookAlike, Access, CC_PROBE_LIST);
} // namespace
