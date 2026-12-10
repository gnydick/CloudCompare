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

#ifndef FREED_OBJECT_TRAP_HEADER
#define FREED_OBJECT_TRAP_HEADER

// Test code only, Windows only: makes each use of a deleted object a fault that a test can see (#128).
// The normal heap leaves the bytes of a deleted object in place most of the time, so code that still uses the object
// works by luck, and crashes now and then. An object of type FreedObjectTrap::Trapped<T> lives alone in its own
// memory pages. When it is deleted, the pages stay reserved and all access to them is removed: the first read or write
// of the deleted object is an access violation, each time, at the instruction that does it.
// FreedObjectTrap::Run runs a piece of code and reports that access violation (the code address, with the nearest
// exported symbol, and the call stack) instead of the end of the process.
// A test that includes this file is guarded by FREED_OBJECT_TRAP_AVAILABLE and says that it is skipped where it is 0.

#if defined(_WIN32) && defined(_MSC_VER) && defined(_M_X64)
#define FREED_OBJECT_TRAP_AVAILABLE 1

#include <windows.h>
// after windows.h
#include <dbghelp.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <type_traits>

namespace FreedObjectTrap
{
	//! One trapped block: whole pages
	struct Block
	{
		std::uintptr_t begin = 0;
		std::uintptr_t end   = 0;
		bool           freed = false;
	};

	inline constexpr std::size_t c_maxBlocks = 256;
	inline Block                 s_blocks[c_maxBlocks];
	inline std::size_t           s_blockCount = 0;

	//! Memory for one trapped object: its own pages
	inline void* Allocate(std::size_t bytes)
	{
		if (s_blockCount == c_maxBlocks)
		{
			throw std::bad_alloc();
		}
		SYSTEM_INFO info;
		GetSystemInfo(&info);
		const std::size_t pageBytes = info.dwPageSize;
		const std::size_t size      = ((bytes + pageBytes - 1) / pageBytes) * pageBytes;
		void*             memory    = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
		if (!memory)
		{
			throw std::bad_alloc();
		}
		Block& block = s_blocks[s_blockCount++];
		block.begin  = reinterpret_cast<std::uintptr_t>(memory);
		block.end    = block.begin + size;
		block.freed  = false;
		return memory;
	}

	//! The end of a trapped object: its pages stay reserved (no later allocation can land there), with no access
	inline void Free(void* memory)
	{
		const std::uintptr_t address = reinterpret_cast<std::uintptr_t>(memory);
		for (std::size_t i = 0; i < s_blockCount; ++i)
		{
			Block& block = s_blocks[i];
			if (block.begin == address && !block.freed)
			{
				DWORD before = 0;
				VirtualProtect(memory, block.end - block.begin, PAGE_NOACCESS, &before);
				block.freed = true;
				return;
			}
		}
	}

	//! Whether an address is inside a trapped object that was deleted
	inline bool IsInFreedObject(std::uintptr_t address)
	{
		for (std::size_t i = 0; i < s_blockCount; ++i)
		{
			const Block& block = s_blocks[i];
			if (block.freed && address >= block.begin && address < block.end)
			{
				return true;
			}
		}
		return false;
	}

	//! Number of trapped objects that were deleted
	inline std::size_t FreedCount()
	{
		std::size_t count = 0;
		for (std::size_t i = 0; i < s_blockCount; ++i)
		{
			count += s_blocks[i].freed ? 1 : 0;
		}
		return count;
	}

	//! An object of type T that lives in trapped memory (make it with 'new', end it with 'delete')
	template <class T>
	class Trapped : public T
	{
	  public:
		using T::T;

		static void* operator new(std::size_t bytes)
		{
			return Allocate(bytes);
		}

		static void operator delete(void* memory)
		{
			Free(memory);
		}
	};

	//! What Run saw
	struct Report
	{
		bool        usedFreedObject = false; //!< the code read or wrote a deleted trapped object
		std::string where;                   //!< the instruction that did it, then its callers (module!symbol+offset)
	};

	namespace Detail
	{
		inline constexpr std::size_t c_textBytes = 4096;
		inline char                  s_text[c_textBytes];

		//! Appends 'module!symbol+offset' (the nearest exported symbol when the module has no debug file)
		inline void AppendFrame(std::size_t& used, DWORD64 address)
		{
			const HANDLE process = GetCurrentProcess();

			char        moduleName[MAX_PATH] = "?";
			HMODULE     module               = nullptr;
			const char* shortName            = moduleName;
			if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(address), &module) && module)
			{
				GetModuleFileNameA(module, moduleName, MAX_PATH);
				if (const char* slash = std::strrchr(moduleName, '\\'))
				{
					shortName = slash + 1;
				}
			}

			char         buffer[sizeof(SYMBOL_INFO) + 512] = {};
			SYMBOL_INFO* symbol                            = reinterpret_cast<SYMBOL_INFO*>(buffer);
			symbol->SizeOfStruct                           = sizeof(SYMBOL_INFO);
			symbol->MaxNameLen                             = 511;
			DWORD64 offset                                 = 0;
			if (used < c_textBytes)
			{
				if (SymFromAddr(process, address, &offset, symbol))
				{
					used += std::snprintf(s_text + used, c_textBytes - used, "\n      %s!%s+0x%llx", shortName, symbol->Name, static_cast<unsigned long long>(offset));
				}
				else
				{
					used += std::snprintf(s_text + used, c_textBytes - used, "\n      %s!0x%llx", shortName, static_cast<unsigned long long>(address - reinterpret_cast<DWORD64>(module)));
				}
			}
		}

		//! Exception filter: takes only an access violation on a deleted trapped object, and writes where it came from
		inline int Filter(EXCEPTION_POINTERS* pointers)
		{
			const EXCEPTION_RECORD* record = pointers->ExceptionRecord;
			if (record->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || record->NumberParameters < 2 || !IsInFreedObject(static_cast<std::uintptr_t>(record->ExceptionInformation[1])))
			{
				// not ours: a real crash stays a real crash
				return EXCEPTION_CONTINUE_SEARCH;
			}

			const HANDLE process = GetCurrentProcess();
			SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
			SymInitialize(process, nullptr, TRUE);

			std::size_t used = 0;
			s_text[0]        = 0;

			// the stack walk changes the context: work on a copy
			CONTEXT      context = *pointers->ContextRecord;
			STACKFRAME64 frame   = {};
			frame.AddrPC.Offset  = context.Rip;
			frame.AddrPC.Mode    = AddrModeFlat;
			frame.AddrFrame.Offset = context.Rbp;
			frame.AddrFrame.Mode   = AddrModeFlat;
			frame.AddrStack.Offset = context.Rsp;
			frame.AddrStack.Mode   = AddrModeFlat;
			for (int depth = 0; depth < 8; ++depth)
			{
				if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &context, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) || frame.AddrPC.Offset == 0)
				{
					break;
				}
				AppendFrame(used, frame.AddrPC.Offset);
			}
			SymCleanup(process);

			return EXCEPTION_EXECUTE_HANDLER;
		}

		//! Runs 'call(argument)'; true if it used a deleted trapped object (no C++ object lives in this frame: SEH)
		inline bool RunGuarded(void (*call)(void*), void* argument)
		{
			__try
			{
				call(argument);
			}
			__except (Filter(GetExceptionInformation()))
			{
				return true;
			}
			return false;
		}
	} // namespace Detail

	//! Runs 'code' and reports the first use of a deleted trapped object
	/** After such a use, 'code' stopped in the middle: the objects it worked on are in an unknown state.
	    The test fails there, and does not use them again (it does not delete them either).
	**/
	template <class Code>
	Report Run(Code&& code)
	{
		Report report;
		auto   call = [](void* argument)
		{
			(*static_cast<std::remove_reference_t<Code>*>(argument))();
		};
		report.usedFreedObject = Detail::RunGuarded(call, &code);
		if (report.usedFreedObject)
		{
			report.where = Detail::s_text;
		}
		return report;
	}
} // namespace FreedObjectTrap

#else
#define FREED_OBJECT_TRAP_AVAILABLE 0
#endif

#endif // FREED_OBJECT_TRAP_HEADER
