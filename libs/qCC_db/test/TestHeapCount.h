#pragma once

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

// Test code only, Windows only: counts the heap allocations of the whole test process.
// Every malloc / operator new / Qt allocation of every module (the test, qCC_db, Qt) ends in ucrtbase.dll, which calls
// HeapAlloc and HeapReAlloc through its import table. Install() replaces those two import entries of ucrtbase.dll, in
// this process only, for the rest of its life. No product file takes part.
// A test that includes this file is guarded by TEST_HEAP_COUNT_AVAILABLE and says that it is skipped where it is 0.

#if defined(_WIN32)
#define TEST_HEAP_COUNT_AVAILABLE 1

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

namespace TestHeap
{
	using AllocFn   = LPVOID(WINAPI*)(HANDLE, DWORD, SIZE_T);
	using ReAllocFn = LPVOID(WINAPI*)(HANDLE, DWORD, LPVOID, SIZE_T);

	inline AllocFn   s_alloc   = nullptr; //!< the HeapAlloc that ucrtbase.dll called before Install
	inline ReAllocFn s_reAlloc = nullptr; //!< the HeapReAlloc that ucrtbase.dll called before Install

	inline std::atomic<bool>          s_counting{false};
	inline std::atomic<std::uint64_t> s_calls{0};      //!< allocations and reallocations while counting
	inline std::atomic<std::uint64_t> s_largeCalls{0}; //!< of those: at least s_largeBytes bytes
	inline std::atomic<std::uint64_t> s_largeBytes{1u << 20};

	inline void Count(SIZE_T bytes)
	{
		if (s_counting.load(std::memory_order_relaxed))
		{
			s_calls.fetch_add(1, std::memory_order_relaxed);
			if (bytes >= s_largeBytes.load(std::memory_order_relaxed))
			{
				s_largeCalls.fetch_add(1, std::memory_order_relaxed);
			}
		}
	}

	inline LPVOID WINAPI CountingAlloc(HANDLE heap, DWORD flags, SIZE_T bytes)
	{
		Count(bytes);
		return s_alloc(heap, flags, bytes);
	}

	inline LPVOID WINAPI CountingReAlloc(HANDLE heap, DWORD flags, LPVOID block, SIZE_T bytes)
	{
		Count(bytes);
		return s_reAlloc(heap, flags, block, bytes);
	}

	//! Replaces the import entry 'name' of 'module' by 'replacement'; false when the module has no such entry
	inline bool PatchImport(HMODULE module, const char* name, void* replacement)
	{
		BYTE*                       base = reinterpret_cast<BYTE*>(module);
		const IMAGE_DOS_HEADER*     dos  = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
		const IMAGE_NT_HEADERS*     nt   = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
		const IMAGE_DATA_DIRECTORY& dir  = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
		if (dir.VirtualAddress == 0)
		{
			return false;
		}
		for (IMAGE_IMPORT_DESCRIPTOR* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name != 0; ++d)
		{
			if (d->OriginalFirstThunk == 0)
			{
				continue;
			}
			IMAGE_THUNK_DATA* names   = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->OriginalFirstThunk);
			IMAGE_THUNK_DATA* entries = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->FirstThunk);
			for (; names->u1.AddressOfData != 0; ++names, ++entries)
			{
				if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal))
				{
					continue;
				}
				const IMAGE_IMPORT_BY_NAME* byName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
				if (std::strcmp(byName->Name, name) != 0)
				{
					continue;
				}
				DWORD old = 0;
				if (!VirtualProtect(&entries->u1.Function, sizeof(void*), PAGE_READWRITE, &old))
				{
					return false;
				}
				entries->u1.Function = reinterpret_cast<ULONG_PTR>(replacement);
				VirtualProtect(&entries->u1.Function, sizeof(void*), old, &old);
				return true;
			}
		}
		return false;
	}

	//! Installs the counter (once); false when ucrtbase.dll is not loaded or has no such import entries
	inline bool Install()
	{
		static bool s_installed = false;
		if (s_installed)
		{
			return true;
		}
		const HMODULE crt    = GetModuleHandleW(L"ucrtbase.dll");
		const HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
		if (!crt || !kernel)
		{
			return false;
		}
		// the functions that the entries name: set before an entry changes, as the next allocation already calls them
		s_alloc   = reinterpret_cast<AllocFn>(reinterpret_cast<void*>(GetProcAddress(kernel, "HeapAlloc")));
		s_reAlloc = reinterpret_cast<ReAllocFn>(reinterpret_cast<void*>(GetProcAddress(kernel, "HeapReAlloc")));
		if (!s_alloc || !s_reAlloc)
		{
			return false;
		}
		if (!PatchImport(crt, "HeapAlloc", reinterpret_cast<void*>(&CountingAlloc)))
		{
			return false;
		}
		if (!PatchImport(crt, "HeapReAlloc", reinterpret_cast<void*>(&CountingReAlloc)))
		{
			return false;
		}
		s_installed = true;
		return true;
	}

	//! Counts from its construction to stop() (or to its end). One scope at a time.
	class Scope
	{
	  public:
		explicit Scope(std::uint64_t largeBytes = 1u << 20)
		{
			s_largeBytes = largeBytes;
			s_calls      = 0;
			s_largeCalls = 0;
			s_counting   = true;
		}
		~Scope()
		{
			s_counting = false;
		}
		Scope(const Scope&)            = delete;
		Scope& operator=(const Scope&) = delete;

		void stop()
		{
			s_counting = false;
		}
		//! Allocations and reallocations counted
		std::uint64_t calls() const
		{
			return s_calls;
		}
		//! Of those: at least 'largeBytes' bytes
		std::uint64_t largeCalls() const
		{
			return s_largeCalls;
		}
	};
} // namespace TestHeap

#else
#define TEST_HEAP_COUNT_AVAILABLE 0
#endif
