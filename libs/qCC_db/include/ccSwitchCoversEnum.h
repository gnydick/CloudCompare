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

//! Makes a switch over an enum with no default arm and an enumerator with no case a compile error, in the rest of the file
/** For the domain enums whose every value needs its own handling (for example ccMeshSequence, ccMeshBufferKind): a new
    enumerator then names each switch that must handle it, instead of falling to a slower path at run time.
    Include it in a source file, after the other includes (the setting holds from this point to the end of the file,
    so the headers of other libraries above it are not checked). Never include it in a header.
    MSVC: warning C4062 (off by default) becomes an error. GCC and Clang (also clang-cl): -Wswitch becomes an error.
**/
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic error "-Wswitch"
#elif defined(_MSC_VER)
#pragma warning(error : 4062)
#endif
