#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

namespace Arches {

inline void require_memory_range(uint64_t address, uint64_t bytes, uint64_t capacity, const char* purpose)
{
	if(address > capacity || bytes > capacity - address)
		throw std::runtime_error(std::string(purpose) + " exceeds simulated memory mirror capacity (" +
			std::to_string(capacity / (1 << 20)) + " MiB): address=" + std::to_string(address) +
			", bytes=" + std::to_string(bytes) +
			". Use a smaller scene/texture set or framebuffer, or --texture-format=bc1 for RGBA8 uploads.");
}

inline uint64_t checked_allocation(uint64_t heap, size_t alignment, size_t count, size_t element_size, size_t capacity)
{
	if(!alignment || (alignment & (alignment - 1)) || heap > UINT64_MAX - (alignment - 1) ||
		(element_size && count > UINT64_MAX / element_size))
		throw std::runtime_error("Invalid or overflowing simulated-memory allocation.");
	const uint64_t start = (heap + alignment - 1) & ~(uint64_t(alignment) - 1);
	require_memory_range(start, uint64_t(count) * element_size, capacity, "Scene upload");
	return start;
}

}
