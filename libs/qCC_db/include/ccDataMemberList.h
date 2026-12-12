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
// #          COPYRIGHT: CloudCompare project                               #
// #                                                                        #
// ##########################################################################

// System
#include <type_traits>

// A list of the data members of a class that another file cannot change, with a compile check of the list (#264)
/** Use it where code must do something for each data member of a class (read it, or state why not), and the class
    cannot name its members itself (an upstream class that stays as it is).

    A list is a macro with two macro parameters. It calls one of them once per data member, in the order of the
    class, with the type, the name, and what the user of the list wants per member:

        #define MY_LIST(READ, SKIP)             \
            READ(bool, m_visible, <a read>)     \
            SKIP(int, m_count, "<why not>")

    The user of the list gives its own two macros to get its code per member. The checks below read the same list,
    so the code per member and the checks cannot name different members.

    What the checks see, at compile time:
    - CC_DATA_MEMBERS_HAVE_THE_TYPES_OF: each member of the list is a member of the class, with the type of the list
      (a member that was renamed, removed, or whose type changed);
    - CC_DATA_MEMBERS_FILL: the list gives the size of the class (a member that the list does not have and that
      makes the class larger, or a list in another order than the class when the order changes the size).
    What they do not see: a new member that fits in bytes that the class did not use (a 'bool' after a 'bool').
    The size does not change then. A scan of the header text sees it (HeaderDataMembers.h, test code).
**/

//! For a list: the member as a member declaration
#define CC_DATA_MEMBER_DECLARATION(type, name, ...) type name;

//! For a list: the check of the type of the member (inside a class that derives from the class of the list)
#define CC_DATA_MEMBER_TYPE_CHECK(type, name, ...) \
	static_assert(std::is_same<decltype(name), type>::value, "data member list: the class has another type for '" #name "'");

//! Declares 'Mirror': a class with virtual functions, no base class, and the data members of LIST
#define CC_DATA_MEMBER_MIRROR(Mirror, LIST)                                      \
	struct Mirror                                                                \
	{                                                                            \
		virtual ~Mirror() = default;                                             \
		LIST(CC_DATA_MEMBER_DECLARATION, CC_DATA_MEMBER_DECLARATION)             \
	}

//! Checks that LIST has the size of Class: a class with virtual functions and no base class ('Mirror' is declared for the check)
#define CC_DATA_MEMBERS_FILL(Class, Mirror, LIST) \
	CC_DATA_MEMBER_MIRROR(Mirror, LIST);          \
	static_assert(sizeof(Mirror) == sizeof(Class), "data member list: the list of " #Class " does not have each data member of the class, in the order of the class")

//! Checks that each member of LIST is a member of Class with the type of the list ('Access' is declared for the check; it derives from Class, so the list can name protected members)
#define CC_DATA_MEMBERS_HAVE_THE_TYPES_OF(Class, Access, LIST)                   \
	struct Access : Class                                                        \
	{                                                                            \
		static void Check()                                                      \
		{                                                                        \
			LIST(CC_DATA_MEMBER_TYPE_CHECK, CC_DATA_MEMBER_TYPE_CHECK)           \
		}                                                                        \
	}
