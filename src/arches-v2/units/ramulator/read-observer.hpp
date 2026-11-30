#pragma once
#include <cstdint>

namespace Arches::MemoryTraffic {

// The GEM5 frontend calls the controller synchronously. This scope attaches a
// host observer via Ramulator's existing generic payload, without editing the
// external library or using its address/source fields as attribution bits.
struct ReadObserver
{
	virtual void physical_read(uint32_t return_id, uint32_t burst_bytes) = 0;
	virtual void forwarded_read(uint32_t return_id) = 0;
	virtual ~ReadObserver() = default;
};
struct ReadObserverSupport { virtual ~ReadObserverSupport() = default; };
inline thread_local ReadObserver* current_read_observer = nullptr;
struct ReadObserverScope
{
	ReadObserver* previous;
	explicit ReadObserverScope(ReadObserver* observer) : previous(current_read_observer) { current_read_observer = observer; }
	~ReadObserverScope() { current_read_observer = previous; }
};
}
