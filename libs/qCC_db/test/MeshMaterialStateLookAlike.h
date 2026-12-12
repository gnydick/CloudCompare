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

// Look-alikes of ccMeshMaterialState and of its proof 'Applied', each with one fault (test code, #274).
// The controls of MeshMaterialStateProbe.cpp build a route of the probe against a look-alike: the compiler then accepts
// the code that it must refuse for the real type (or refuses the code that it must accept), and the check must say so.
// CC_PROBE_LOOKALIKE:
// 1: the constructor of the proof is public.
// 2: the constructor of the proof is private, with no body ('= default'): in C++17 the type is then an aggregate, and
//    'Applied{}' needs no constructor.
// 3: the proof has a copy.
// 4: 'apply' is private.

namespace LookAlike
{
	class ccMeshMaterialState
	{
	  public:
		class Applied
		{
#if CC_PROBE_LOOKALIKE == 1
		  public:
			Applied(const Applied&)            = delete;
			Applied& operator=(const Applied&) = delete;
			Applied()
			{
			}
#elif CC_PROBE_LOOKALIKE == 2
		  public:
			Applied(const Applied&)            = delete;
			Applied& operator=(const Applied&) = delete;

		  private:
			friend class ccMeshMaterialState;
			Applied() = default;
#elif CC_PROBE_LOOKALIKE == 3
		  private:
			friend class ccMeshMaterialState;
			Applied()
			{
			}
#else
		  public:
			Applied(const Applied&)            = delete;
			Applied& operator=(const Applied&) = delete;

		  private:
			friend class ccMeshMaterialState;
			Applied()
			{
			}
#endif
		};

#if CC_PROBE_LOOKALIKE == 4
	  private:
#endif
		[[nodiscard]] Applied apply(int)
		{
			return Applied();
		}
	};
} // namespace LookAlike
