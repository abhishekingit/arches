#pragma once

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <vector>
#include <algorithm>

namespace Arches::MemoryTraffic {

// Host instrumentation only. Set once before simulation workers start.
inline bool enabled = true;
enum Origin : uint8_t { TEXTURE_DEMAND=1, OTHER_DEMAND=2, TEXTURE_PREFETCH=4, OTHER_PREFETCH=8 };
constexpr uint32_t CATEGORY_COUNT = 16;

// A fill may acquire additional dependents after it has been forwarded. Propagate
// new origin bits toward downstream fills without modifying simulated requests.
// Edges only point down the memory hierarchy; weak links avoid retaining fills.
class Lineage
{
	std::atomic<uint8_t> _origins;
	std::mutex _mutex;
	std::vector<std::weak_ptr<Lineage>> _downstream;
public:
	explicit Lineage(uint8_t origins) : _origins(origins) {}
	uint8_t origins() const { return _origins.load(std::memory_order_relaxed); }
	void include(uint8_t origins)
	{
		const uint8_t added = origins & ~_origins.fetch_or(origins, std::memory_order_relaxed);
		if(!added) return;
		std::vector<std::weak_ptr<Lineage>> downstream;
		{ std::lock_guard<std::mutex> lock(_mutex); downstream = _downstream; }
		for(const auto& weak : downstream) if(auto next = weak.lock()) next->include(added);
	}
	void connect(const std::shared_ptr<Lineage>& downstream)
	{
		{ std::lock_guard<std::mutex> lock(_mutex); _downstream.push_back(downstream); }
		downstream->include(origins());
	}
};

struct Tag
{
	uint8_t origin{OTHER_DEMAND};
	std::shared_ptr<Lineage> lineage;
	uint8_t origins() const { return lineage ? lineage->origins() : origin; }
	void merge_into(const std::shared_ptr<Lineage>& downstream) const
	{
		if(lineage) lineage->connect(downstream);
		else downstream->include(origin);
	}
	Tag prefetch() const
	{
		const auto mask = origin; // Attribute prefetch generation to its initiating request.
		return {uint8_t(((mask & (TEXTURE_DEMAND|TEXTURE_PREFETCH)) ? TEXTURE_PREFETCH : 0) |
			((mask & (OTHER_DEMAND|OTHER_PREFETCH)) ? OTHER_PREFETCH : 0)), {}};
	}
};

inline const char* category(uint32_t mask)
{
	static const char* names[CATEGORY_COUNT] = {
		"unknown", "texture_demand", "other_demand", "mixed_demand",
		"texture_prefetch", "texture_demand+texture_prefetch", "other_demand+texture_prefetch", "mixed_demand+texture_prefetch",
		"other_prefetch", "texture_demand+other_prefetch", "other_demand+other_prefetch", "mixed_demand+other_prefetch",
		"mixed_prefetch", "texture_demand+mixed_prefetch", "other_demand+mixed_prefetch", "mixed_demand+mixed_prefetch"};
	return names[mask];
}

struct CacheLog
{
	struct Counts { uint64_t hits{0}, half_misses{0}, misses{0}, uncached{0}, fills_closed{0}, prefetches{0}; };
	Counts by_origin[CATEGORY_COUNT]{};
	void accumulate(const CacheLog& other)
	{
		for(uint i=0; i<CATEGORY_COUNT; ++i)
		{
			auto& a=by_origin[i]; const auto& b=other.by_origin[i];
			a.hits+=b.hits; a.half_misses+=b.half_misses; a.misses+=b.misses;
			a.uncached+=b.uncached; a.fills_closed+=b.fills_closed; a.prefetches+=b.prefetches;
		}
	}
	bool reconciles(uint64_t hits, uint64_t half_misses, uint64_t misses, uint64_t uncached) const
	{
		uint64_t h=0,hm=0,m=0,u=0;
		for(const auto& c:by_origin) { h+=c.hits; hm+=c.half_misses; m+=c.misses; u+=c.uncached; }
		return h==hits && hm==half_misses && m==misses && u==uncached;
	}
	void print(const char* level) const
	{
		uint64_t h=0,hm=0,m=0;
		for(uint i=0; i<CATEGORY_COUNT; ++i)
		{
			const auto& c=by_origin[i]; const double total=double(c.hits+c.half_misses+c.misses);
			printf("traffic.%s mask=%u origin=%s hits=%llu half_misses=%llu misses=%llu uncached=%llu fills_closed=%llu prefetches=%llu hit_percent=%.6f half_miss_percent=%.6f miss_percent=%.6f\n",
				level,i,category(i),(unsigned long long)c.hits,(unsigned long long)c.half_misses,(unsigned long long)c.misses,
				(unsigned long long)c.uncached,(unsigned long long)c.fills_closed,(unsigned long long)c.prefetches,
				total ? 100*c.hits/total : 0,total ? 100*c.half_misses/total : 0,total ? 100*c.misses/total : 0);
			if(i & TEXTURE_DEMAND) { h+=c.hits; hm+=c.half_misses; m+=c.misses; }
		}
		const double total=double(h+hm+m);
		printf("traffic.%s.texture_demand_observed inclusive=yes hits=%llu half_misses=%llu misses=%llu hit_percent=%.6f half_miss_percent=%.6f miss_percent=%.6f\n",
			level,(unsigned long long)h,(unsigned long long)hm,(unsigned long long)m,
			total ? 100*h/total : 0,total ? 100*hm/total : 0,total ? 100*m/total : 0);
	}
};

// Global uploaded texture payload ranges, independent of request origin.
class TextureRanges
{
public:
	std::vector<std::pair<uint64_t,uint64_t>> ranges;
	// 1=wholly inside one payload, 2=outside, 3=partial/multiple ranges.
	uint32_t classify(uint64_t address, uint64_t bytes) const
	{
		const auto it=std::lower_bound(ranges.begin(),ranges.end(),address,
			[](const auto& range,uint64_t addr) { return range.second<=addr; });
		if(it==ranges.end() || it->first>=address+bytes) return 2;
		return it->first<=address && it->second>=address+bytes ? 1 : 3;
	}
};

struct DramLog
{
	struct Counts { uint64_t accepted{0}, accepted_bytes{0}, returned{0}, returned_bytes{0}, physical{0}, physical_bytes{0}, forwarded{0}; };
	Counts by_origin[CATEGORY_COUNT]{};
	uint64_t physical_by_storage[4]{}, physical_bytes_by_storage[4]{};
	void accumulate(const DramLog& other)
	{
		for(uint i=0;i<CATEGORY_COUNT;++i)
		{
			auto& a=by_origin[i]; const auto& b=other.by_origin[i];
			a.accepted+=b.accepted; a.accepted_bytes+=b.accepted_bytes; a.returned+=b.returned; a.returned_bytes+=b.returned_bytes;
			a.physical+=b.physical; a.physical_bytes+=b.physical_bytes; a.forwarded+=b.forwarded;
		}
		for(uint i=0;i<4;++i) { physical_by_storage[i]+=other.physical_by_storage[i]; physical_bytes_by_storage[i]+=other.physical_bytes_by_storage[i]; }
	}
	bool reconciles(uint64_t loads,uint64_t bytes_read,bool drained) const
	{
		uint64_t accepted=0,bytes=0,returned=0,physical=0,forwarded=0,physical_bytes=0,ranges=0,range_bytes=0;
		for(const auto& c:by_origin) { accepted+=c.accepted; bytes+=c.returned_bytes; returned+=c.returned; physical+=c.physical; forwarded+=c.forwarded; physical_bytes+=c.physical_bytes; }
		for(uint i=0;i<4;++i) { ranges+=physical_by_storage[i]; range_bytes+=physical_bytes_by_storage[i]; }
		return accepted==loads && bytes==bytes_read && ranges==physical && range_bytes==physical_bytes &&
			(!drained || (accepted==returned && accepted==physical+forwarded));
	}
	void print() const
	{
		for(uint i=0;i<CATEGORY_COUNT;++i)
		{
			const auto& c=by_origin[i];
			printf("traffic.DRAM mask=%u origin=%s accepted_reads=%llu accepted_bytes=%llu returned_reads=%llu returned_bytes=%llu physical_reads=%llu physical_bytes=%llu write_forwarded_reads=%llu\n",
				i,category(i),(unsigned long long)c.accepted,(unsigned long long)c.accepted_bytes,(unsigned long long)c.returned,
				(unsigned long long)c.returned_bytes,(unsigned long long)c.physical,(unsigned long long)c.physical_bytes,(unsigned long long)c.forwarded);
		}
		for(uint i=0;i<4;++i)
			printf("traffic.DRAM.storage class=%s physical_reads=%llu physical_bytes=%llu\n",
				i==0 ? "unknown" : i==1 ? "texture_payload" : i==2 ? "outside_texture_payload" : "partial_or_multiple_ranges",
				(unsigned long long)physical_by_storage[i],(unsigned long long)physical_bytes_by_storage[i]);
	}
};

}
