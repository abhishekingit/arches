#pragma once 
#include "stdafx.hpp"

#include "unit-memory-base.hpp"
#include "bc1.hpp"

#include "util/arbitration.hpp"

namespace Arches {
namespace Units {

class UnitTexture : public UnitMemoryBase
{
public:
	enum class FilterMode : uint32_t
	{
		NEAREST = 0,
		LINEAR = 1,
	};

	enum class BC1DecoderMode : uint32_t { TIMED, IDEAL };

	static void require_supported_filter(TextureFormat format, FilterMode mode)
	{
		if(format != TextureFormat::BC1)
			require_rgba8_texture_format(format);
		if(mode != FilterMode::NEAREST && mode != FilterMode::LINEAR)
		{
			fprintf(stderr, "Error: unsupported texture filter mode.\n");
			exit(EXIT_FAILURE);
		}
	}

	struct Configuration
	{
		uint            num_clients{1};
		uint8_t*        cheat_mem{nullptr};
		size_t          cheat_mem_size{0};
		UnitMemoryBase* cache{nullptr};
		uint            cache_port{0};
		TextureFormat   texture_format{TextureFormat::RGBA8};
		FilterMode      filter_mode{FilterMode::LINEAR};
		uint32_t        bc1_decoder_latency{1};
		uint32_t        bc1_decoder_initiation_interval{4};
		uint32_t        bc1_decoder_queue_capacity{16};
		BC1DecoderMode  bc1_decoder_mode{BC1DecoderMode::TIMED};
	};

private:
	UnitMemoryBase* cache;
	uint cache_port;

	Cascade<MemoryRequest, RoundRobinArbiter<uint128_t>> _request_network;
	ReturnCascade _return_network;

	const FilterMode filter_mode;

	uint8_t* _cheat_mem;
	size_t _cheat_mem_size;

	struct Sample
	{
		rtm::vec2 fract_uv;
		TextureFormat format{TextureFormat::RGBA8};
		// RGBA8 texel addresses or BC1 block addresses, one per sampled texel.
		paddr_t texel_addrs[8];
		Texture2D::Texel texels[8];
		BC1Block bc1_blocks[8];
		uint8_t bc1_texel_indices[8];
		uint32_t num_texels{0};
		// A dependency is cleared only once, even when addresses are duplicated.
		uint32_t pending_texel_mask{0};
		MemoryRequest req;
	};

	struct BC1DecodeJob {
		Sample sample;
		uint64_t ready_cycle = 0;
		uint32_t block_count = 0;
	};

	const uint32_t _bc1_decoder_latency;
	const uint32_t _bc1_decoder_initiation_interval;
	const uint32_t _bc1_decoder_queue_capacity;
	const BC1DecoderMode _bc1_decoder_mode;

	std::deque<BC1DecodeJob> _bc1_decode_queue;

	uint64_t _texture_cycle = 0;
	uint64_t _bc1_decoder_next_issue_cycle = 0;

	uint32_t count_unique_bc1_blocks(const Sample& sample) const;
	void _read_fill_return();

	std::unordered_map<uint64_t, Sample> _pending_samples;
	std::queue<MemoryRequest> _texel_fill_queue;
	size_t _fills_in_flight{0};
	LatencyFIFO<Sample> _filter_pipline;

public:
	UnitTexture(const Configuration& config) : UnitMemoryBase(), cache(config.cache), cache_port(config.cache_port), filter_mode(config.filter_mode), _cheat_mem(config.cheat_mem), _cheat_mem_size(config.cheat_mem_size),
		_bc1_decoder_latency(config.bc1_decoder_latency), _bc1_decoder_initiation_interval(config.bc1_decoder_initiation_interval),
		_bc1_decoder_queue_capacity(config.bc1_decoder_queue_capacity), _bc1_decoder_mode(config.bc1_decoder_mode),
		_filter_pipline(10), _request_network(config.num_clients, 1), _return_network(1, config.num_clients)
	{
		if(!_cheat_mem || !_cheat_mem_size || !cache) texture_error("UnitTexture requires bounded cheat memory and a cache.");
		if(_bc1_decoder_latency > INT32_MAX || !_bc1_decoder_initiation_interval ||
			_bc1_decoder_initiation_interval > INT32_MAX || !_bc1_decoder_queue_capacity ||
			_bc1_decoder_queue_capacity > INT32_MAX ||
			(_bc1_decoder_mode != BC1DecoderMode::TIMED && _bc1_decoder_mode != BC1DecoderMode::IDEAL))
			texture_error("Invalid BC1 decoder configuration: require latency >= 0, initiation interval and queue capacity > 0, values <= INT32_MAX, and timed or ideal mode.");
		require_supported_filter(config.texture_format, filter_mode);
	}

	void clock_rise() override;
	void clock_fall() override;

	struct PendingWork
	{
		size_t requests, samples, queued_fills, fills_in_flight, bc1_jobs, filter_entries, returns;
	};

	PendingWork pending_work() const
	{
		return {_request_network.size(), _pending_samples.size(), _texel_fill_queue.size(),
			_fills_in_flight, _bc1_decode_queue.size(), _filter_pipline.size(), _return_network.size()};
	}

	bool has_pending_work() const override
	{
		const auto pending = pending_work();
		return pending.requests || pending.samples || pending.queued_fills || pending.fills_in_flight ||
			pending.bc1_jobs || pending.filter_entries || pending.returns;
	}

	bool request_port_write_valid(uint port_index) override
	{
		return _request_network.is_write_valid(port_index);
	}

	void write_request(const MemoryRequest& request) override
	{
		_request_network.write(request, request.port);
	}

	bool return_port_read_valid(uint port_index) override
	{
		return _return_network.is_read_valid(port_index);
	}

	const MemoryReturn& peek_return(uint port_index) override
	{
		return _return_network.peek(port_index);
	}

	const MemoryReturn read_return(uint port_index) override
	{
		return _return_network.read(port_index);
	}

	class Log
	{
		const static uint NUM_COUNTERS = 7;

	public:
		union
		{
			struct
			{
				uint64_t texels;
				uint64_t loads;

				uint64_t bc1_decode_samples;
				uint64_t bc1_blocks_decoded;
				uint64_t bc1_decoder_busy_cycles;
				uint64_t bc1_decoder_stall_cycles;


				uint64_t bc1_decoder_queue_max;
			};
			uint64_t counters[NUM_COUNTERS];
		};

	public:
		Log() { reset(); }

		void reset()
		{
			for(uint i = 0; i < NUM_COUNTERS; ++i)
				counters[i] = 0;
		}

		void accumulate(const Log& other)
		{
			texels += other.texels;
			loads += other.loads;

			bc1_decode_samples += other.bc1_decode_samples;
			bc1_blocks_decoded += other.bc1_blocks_decoded;
			bc1_decoder_busy_cycles += other.bc1_decoder_busy_cycles;
			bc1_decoder_stall_cycles += other.bc1_decoder_stall_cycles;

			bc1_decoder_queue_max = std::max(
				bc1_decoder_queue_max,
				other.bc1_decoder_queue_max);

		}

		void print(cycles_t cycles, uint units = 1)
		{
			printf("Texels: %lld\n", texels / units);
			printf("Loads: %lld\n", loads / units);

			printf("BC1 Decode samples: %lld\n", bc1_decode_samples / units);
			printf("BC1 Blocks decoded: %lld\n", bc1_blocks_decoded / units);
			printf("BC1 Decoder busy cycles: %lld\n", bc1_decoder_busy_cycles / units);
			printf("BC1 Decoder stall cycles: %lld\n", bc1_decoder_stall_cycles / units);
			printf("BC1 Decoder queue max: %lld\n", bc1_decoder_queue_max);
		}
	}
	log;
};

}
}
