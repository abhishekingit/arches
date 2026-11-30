#pragma once 
#include "stdafx.hpp"

#include "unit-main-memory-base.hpp"
#include "util/arbitration.hpp"
#include "ramulator/read-observer.hpp"


#include <ramulator2/src/base/base.h>
#include <ramulator2/src/base/request.h>
#include <ramulator2/src/base/config.h>
#include <ramulator2/src/frontend/frontend.h>
#include <ramulator2/src/memory_system/memory_system.h>

#ifdef uint
#undef uint
#endif
typedef unsigned int uint;

namespace Arches { namespace Units {

class UnitDRAMRamulator : public UnitMainMemoryBase, private MemoryTraffic::ReadObserver
{
public:
	struct Configuration
	{
		std::string config_path;
		uint64_t size{1ull << 30};
		uint latency{1};
		uint num_ports{1};
		uint num_controllers{1};
		uint num_req_piplines{2};
		uint64_t partition_stride{0x0ull};
		double clock_ratio{4.0f};
	};

private:
	struct RamulatorReturn
	{
		cycles_t return_cycle;
		uint return_id;

		friend bool operator<(const RamulatorReturn& l, const RamulatorReturn& r)
		{
			return l.return_cycle > r.return_cycle;
		}
	};

	struct MemoryController
	{
		std::vector<LatencyFIFO<MemoryRequest>> req_piplines;
		Ramulator::IFrontEnd* ramulator2_frontend;
		Ramulator::IMemorySystem* ramulator2_memorysystem;
		std::priority_queue<RamulatorReturn> return_queue;

		MemoryController(uint latency, uint num_piplines) : req_piplines(num_piplines, LatencyFIFO<MemoryRequest>(latency)) {}
	};

	uint _num_req_piplines{2};
	uint _pending_requests = 0;
	bool _busy{false};

	paddr_t _partition_mask{0x0ull};

	double _clock_ratio{0.0};
	double _fractional_cycle{0.0};
	cycles_t _current_cycle{ 0 };

	std::vector<MemoryController> _controllers;
	RequestCrossBar _request_network;
	ReturnCrossBar _return_network;

	std::vector<MemoryReturn> _returns;
	std::stack<uint> _free_return_ids;

	std::map<paddr_t, uint> _load_map;
	std::map<paddr_t, uint> _row_map;
	struct ReadTraffic { MemoryTraffic::Tag tag; paddr_t address{0}; };
	std::vector<ReadTraffic> _read_traffic;
	std::shared_ptr<const MemoryTraffic::TextureRanges> _texture_ranges;
	uint _traffic_partition{0}, _traffic_partitions{1}, _traffic_partition_stride{1};
	void physical_read(uint32_t return_id, uint32_t burst_bytes) override;
	void forwarded_read(uint32_t return_id) override;

public:
	UnitDRAMRamulator(Configuration config);
	virtual ~UnitDRAMRamulator() override;

	bool request_port_write_valid(uint port_index) override;
	void write_request(const MemoryRequest& request) override;

	bool return_port_read_valid(uint port_index) override;
	const MemoryReturn& peek_return(uint port_index) override;
	const MemoryReturn read_return(uint port_index) override;

	void clock_rise() override;
	void clock_fall() override;

	void print_stats(uint32_t const word_size, cycles_t cycle_count);
	float total_power();
	void set_texture_ranges(std::shared_ptr<const MemoryTraffic::TextureRanges> ranges, uint partition, uint partitions, uint stride)
	{
		_texture_ranges = std::move(ranges);
		_traffic_partition = partition; _traffic_partitions = partitions; _traffic_partition_stride = stride;
	}
	size_t pending_writes() const
	{
		auto is_store = [](const MemoryRequest& request) { return request.type == MemoryRequest::Type::STORE; };
		size_t count = _request_network.count_if(is_store);
		for(const auto& controller : _controllers)
			for(const auto& pipeline : controller.req_piplines) count += pipeline.count_if(is_store);
		return count;
	}
	uint pending_reads() const { return _pending_requests; }
	bool has_pending_work() const override
	{
		if(_request_network.size() || _return_network.size() || _pending_requests) return true;
		for(const auto& controller : _controllers)
		{
			if(!controller.return_queue.empty()) return true;
			for(const auto& pipeline : controller.req_piplines) if(!pipeline.empty()) return true;
		}
		return false;
	}

	class Log
	{
	public:
		const static uint NUM_COUNTERS = 8;
		union
		{
			struct
			{
				uint64_t loads;
				uint64_t stores;
				uint64_t bytes_read;
				uint64_t bytes_written;
				uint64_t unique_loads;
				uint64_t unique_rows;
			};
			uint64_t counters[NUM_COUNTERS];
		};
		MemoryTraffic::DramLog traffic;

		Log() { reset(); }

		void reset()
		{
			traffic = {};
			for (uint i = 0; i < NUM_COUNTERS; ++i)
				counters[i] = 0;
		}

		void accumulate(const Log& other)
		{
			traffic.accumulate(other.traffic);
			for (uint i = 0; i < NUM_COUNTERS; ++i)
				counters[i] += other.counters[i];
		}

		void print(cycles_t cycles, uint units = 1)
		{
			uint64_t total = loads + stores;

			printf("Total: %lld\n", total / units);
			printf("Loads: %lld\n", loads / units);
			printf("Stores: %lld\n", stores / units);
			printf("\n");
			printf("Unique Loads: %lld\n", unique_loads / units);
			printf("Unique Rows: %lld\n", unique_rows / units);
			printf("Unique Loads/Row: %lld\n", unique_loads / unique_rows);
		}
	}
	log;

private:
	bool _load(const MemoryRequest& request_item, uint channel_index);
	bool _store(const MemoryRequest& request_item, uint channel_index);
	paddr_t _convert_address(paddr_t address)
	{
		address &= ~generate_nbit_mask(log2i(CACHE_SECTOR_SIZE));
		return pext(address, ~_partition_mask);
	}
};

}}
