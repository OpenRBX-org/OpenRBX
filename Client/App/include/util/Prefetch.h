#ifndef UTIL_PREFETCH_H
#define UTIL_PREFETCH_H

#include <cstddef>

#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace RBX {

inline void prefetch(const void* address)
{
#ifdef _MSC_VER
	_mm_prefetch((const char*) address, _MM_HINT_T0);
#else
	__builtin_prefetch(address);
#endif
}

inline void prefetch(const void* address, size_t size)
{
	for (size_t offset = 0; offset < size; offset += 64) {
		prefetch((const char*) address + offset);
	}
}

} // namespace RBX

#endif // UTIL_PREFETCH_H
