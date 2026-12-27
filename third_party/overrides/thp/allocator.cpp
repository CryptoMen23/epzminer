/*
Copyright (c) 2018-2019, tevador <tevador@gmail.com>

All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:
	* Redistributions of source code must retain the above copyright
	  notice, this list of conditions and the following disclaimer.
	* Redistributions in binary form must reproduce the above copyright
	  notice, this list of conditions and the following disclaimer in the
	  documentation and/or other materials provided with the distribution.
	* Neither the name of the copyright holder nor the
	  names of its contributors may be used to endorse or promote products
	  derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/

#include <new>
#include "allocator.hpp"
#include "intrin_portable.h"
#include "virtual_memory.h"
#include "common.hpp"

#if defined(__linux__)
#include <cstdint>
#include <mutex>
#include <set>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace randomx {

	// EPZminer (patch local, RandomX reste BSD-3) : les allocations "standard" de
	// 2 Mo ou plus (scratchpad des VM, cache ou dataset lorsque les hugepages
	// explicites manquent) sont faites en memoire anonyme alignee sur 2 Mo avec
	// MADV_HUGEPAGE : les pages transparentes (THP) du noyau remplacent alors les
	// pages de 4 Ko sans puiser dans le pool hugetlb (utile quand les deux
	// moteurs EPIC + Zecnero partagent un pool de hugepages juste).
	// En cas d'echec de mmap, repli sur l'allocation d'origine.
#if defined(__linux__) && defined(MADV_HUGEPAGE)
	static constexpr size_t kThpSize = size_t(2) << 20;

	static void* thpAlloc(size_t count) {
		if (count < kThpSize || count >= (size_t(1) << 42))
			return nullptr;
		const size_t rounded = (count + kThpSize - 1) & ~(kThpSize - 1);
		const size_t reserve = rounded + kThpSize;
		void* raw = ::mmap(nullptr, reserve, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (raw == MAP_FAILED)
			return nullptr;
		const uintptr_t base = reinterpret_cast<uintptr_t>(raw);
		const uintptr_t aligned = (base + kThpSize - 1) & ~(static_cast<uintptr_t>(kThpSize) - 1);
		const size_t head = aligned - base;
		const size_t tail = reserve - head - rounded;
		if (head) ::munmap(raw, head);
		if (tail) ::munmap(reinterpret_cast<void*>(aligned + rounded), tail);
		::madvise(reinterpret_cast<void*>(aligned), rounded, MADV_HUGEPAGE);
		return reinterpret_cast<void*>(aligned);
	}

	static std::mutex& thpMutex() { static std::mutex m; return m; }
	static std::set<void*>& thpPointers() { static std::set<void*> s; return s; }
#endif

	template<size_t alignment>
	void* AlignedAllocator<alignment>::allocMemory(size_t count) {
#if defined(__linux__) && defined(MADV_HUGEPAGE)
		if (void* thp = thpAlloc(count)) {
			std::lock_guard<std::mutex> lock(thpMutex());
			thpPointers().insert(thp);
			return thp;
		}
#endif
		void *mem = rx_aligned_alloc(count, alignment);
		if (mem == nullptr)
			throw std::bad_alloc();
		return mem;
	}

	template<size_t alignment>
	void AlignedAllocator<alignment>::freeMemory(void* ptr, size_t count) {
#if defined(__linux__) && defined(MADV_HUGEPAGE)
		if (count >= kThpSize && count < (size_t(1) << 42)) {
			bool ours = false;
			{
				std::lock_guard<std::mutex> lock(thpMutex());
				auto it = thpPointers().find(ptr);
				if (it != thpPointers().end()) {
					thpPointers().erase(it);
					ours = true;
				}
			}
			if (ours) {
				const size_t rounded = (count + kThpSize - 1) & ~(kThpSize - 1);
				::munmap(ptr, rounded);
				return;
			}
		}
#endif
		rx_aligned_free(ptr);
	}

	template struct AlignedAllocator<CacheLineSize>;

	void* LargePageAllocator::allocMemory(size_t count) {
		void *mem = allocLargePagesMemory(count);
		if (mem == nullptr)
			throw std::bad_alloc();
		return mem;
	}

	void LargePageAllocator::freeMemory(void* ptr, size_t count) {
		freePagedMemory(ptr, count);
	};

}
