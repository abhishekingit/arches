#include "unit-texture.hpp"
#include "util/memory-capacity.hpp"

namespace Arches { namespace Units {

const MemoryReturn UnitTexture::read_return(uint port_index)
{
	const auto ret = _return_network.read(port_index);
	const auto key = sample_key(ret.dst, port_index);
	auto timing_it = _sample_timings.find(key);
	if(timing_it == _sample_timings.end()) texture_error("Texture return has no instrumentation timestamp.");
	const auto& t = timing_it->second;
	const uint64_t completed = 2 * _statistics_cycle();
	_assert(t.accepted <= t.ingested && t.ingested <= t.memory_done && t.memory_done <= t.decode_start &&
		t.decode_start <= t.decode_ready && t.decode_ready <= t.filter_entered && t.filter_entered <= t.emitted && t.emitted <= completed);
	auto& s = log.stats;
	++s.samples_completed;
	s.latency_ticks += completed - t.accepted;
	s.frontend_ticks += t.ingested - t.accepted;
	s.memory_ticks += t.memory_done - t.ingested;
	s.decoder_queue_ticks += t.decode_start - t.memory_done;
	s.decode_ticks += t.decode_ready - t.decode_start;
	s.decoder_filter_ticks += t.filter_entered - t.decode_ready;
	s.filter_ticks += t.emitted - t.filter_entered;
	s.return_ticks += completed - t.emitted;
	log.sample_latency_max_ticks = std::max(log.sample_latency_max_ticks, completed - t.accepted);
	if(t.blocks)
	{
		++s.bc1_samples_completed;
		++s.bc1_completed_by_blocks[t.blocks - 1];
	}
	_sample_timings.erase(timing_it);
	return ret;
}

void UnitTexture::_clock_statistics()
{
	auto& s = log.stats;
	++s.unit_cycles;
	s.queue_full_cycles += _queue_full_stall;
	s.decoder_filter_cycles += _decoder_filter_stall;
	s.decoder_stalled_cycles += _queue_full_stall || _decoder_filter_stall;
	s.decoder_queue_occupancy_sum += _bc1_decode_queue.size();
	log.bc1_decoder_queue_max = std::max(log.bc1_decoder_queue_max, uint64_t(_bc1_decode_queue.size()));
	log.samples_in_flight_max = std::max(log.samples_in_flight_max, uint64_t(_sample_timings.size()));
	bool issue_busy = false;
	if(!_issue_statistics.empty() && _issue_statistics.front().start <= _texture_cycle)
	{
		const auto& window = _issue_statistics.front();
		issue_busy = _texture_cycle < window.end;
		if(issue_busy)
		{
			++s.decoder_issue_busy_cycles;
			if((_texture_cycle - window.start + 1) % _bc1_decoder_initiation_interval == 0)
			{
				++s.decoder_blocks_issued;
				++_decoder_blocks_in_flight;
			}
		}
		if(_texture_cycle + 1 >= window.end) _issue_statistics.pop_front();
	}
	while(!_completion_statistics.empty() && _completion_statistics.front().next <= _texture_cycle)
	{
		auto& window = _completion_statistics.front();
		++s.bc1_blocks_completed;
		_assert(_decoder_blocks_in_flight > 0);
		--_decoder_blocks_in_flight;
		window.next += _bc1_decoder_initiation_interval;
		if(--window.remaining == 0) _completion_statistics.pop_front();
	}
	s.issue_slot_wait_cycles += !_issue_statistics.empty() && _issue_statistics.back().start > _texture_cycle;
	s.decoder_pipeline_cycles += _decoder_blocks_in_flight != 0;
	s.decoder_active_cycles += issue_busy || _decoder_blocks_in_flight != 0;
	s.decoder_in_flight_sum += _decoder_blocks_in_flight;
	log.decoder_in_flight_max = std::max(log.decoder_in_flight_max, _decoder_blocks_in_flight);
}

void UnitTexture::Log::accumulate(const Log& other)
{
	texels += other.texels;
	loads += other.loads;
	bc1_decode_samples += other.bc1_decode_samples;
	bc1_blocks_decoded += other.bc1_blocks_decoded;
	bc1_decoder_busy_cycles += other.bc1_decoder_busy_cycles;
	bc1_decoder_stall_cycles += other.bc1_decoder_stall_cycles;
	static constexpr uint64_t Totals::* members[] = {
		&Totals::unit_cycles, &Totals::samples_accepted, &Totals::samples_completed, &Totals::logical_texels,
		&Totals::cache_requests_issued, &Totals::cache_requests_returned, &Totals::cache_bytes_requested, &Totals::cache_bytes_returned,
		&Totals::bc1_blocks_scheduled, &Totals::bc1_blocks_completed, &Totals::bc1_samples_completed,
		&Totals::latency_ticks, &Totals::frontend_ticks, &Totals::memory_ticks, &Totals::decoder_queue_ticks, &Totals::decode_ticks,
		&Totals::decoder_filter_ticks, &Totals::filter_ticks, &Totals::return_ticks,
		&Totals::queue_full_cycles, &Totals::decoder_filter_cycles, &Totals::decoder_stalled_cycles,
		&Totals::decoder_issue_busy_cycles, &Totals::decoder_blocks_issued, &Totals::decoder_pipeline_cycles, &Totals::decoder_active_cycles,
		&Totals::issue_slot_wait_cycles, &Totals::decoder_queue_occupancy_sum, &Totals::decoder_in_flight_sum
	};
	for(auto member : members) stats.*member += other.stats.*member;
	for(uint i = 0; i < 4; ++i)
	{
		stats.bc1_samples_by_blocks[i] += other.stats.bc1_samples_by_blocks[i];
		stats.bc1_completed_by_blocks[i] += other.stats.bc1_completed_by_blocks[i];
	}
	bc1_decoder_queue_max = std::max(bc1_decoder_queue_max, other.bc1_decoder_queue_max);
	sample_latency_max_ticks = std::max(sample_latency_max_ticks, other.sample_latency_max_ticks);
	samples_in_flight_max = std::max(samples_in_flight_max, other.samples_in_flight_max);
	decoder_in_flight_max = std::max(decoder_in_flight_max, other.decoder_in_flight_max);
}

void UnitTexture::Log::print(cycles_t cycles, uint units) const
{
	auto ratio = [](double numerator, double denominator) { return denominator > 0 ? numerator / denominator : 0.0; };
	auto count = [&](const char* key, uint64_t value)
	{
		printf("%s: total=%llu per_unit=%.6f\n", key, static_cast<unsigned long long>(value), ratio(double(value), units));
	};
	auto stage = [&](const char* key, uint64_t ticks)
	{
		printf("%s: total_half_cycles=%llu total_cycles=%.3f per_unit_cycles=%.6f average_per_completed_sample_cycles=%.6f\n",
			key, static_cast<unsigned long long>(ticks), ticks * 0.5, ratio(ticks * 0.5, units), ratio(ticks * 0.5, stats.samples_completed));
	};
	printf("Texture statistics scope: architecture_totals units=%u elapsed_sim_cycles=%lld elapsed_unit_cycles=%llu\n",
		units, static_cast<long long>(cycles), static_cast<unsigned long long>(stats.unit_cycles));
	count("Texels", texels);
	count("Loads", loads);
	count("BC1 Decode samples", bc1_decode_samples);
	count("BC1 Blocks decoded", bc1_blocks_decoded);
	count("BC1 Decoder busy cycles", bc1_decoder_busy_cycles);
	count("BC1 Decoder stall cycles", bc1_decoder_stall_cycles);
	printf("BC1 Decoder queue max: maximum_per_unit=%llu\n", static_cast<unsigned long long>(bc1_decoder_queue_max));
	printf("texture.legacy_counter_semantics=Loads:generated_requests; Blocks_decoded:scheduled_blocks; busy_cycles:reserved_slots; stall_cycles:stage_sum\n");
	count("texture.samples_accepted", stats.samples_accepted);
	count("texture.samples_completed", stats.samples_completed);
	count("texture.logical_texels", stats.logical_texels);
	count("texture.cache_requests_issued_32B", stats.cache_requests_issued);
	count("texture.cache_requests_returned_32B", stats.cache_requests_returned);
	count("texture.cache_bytes_requested", stats.cache_bytes_requested);
	count("texture.cache_bytes_returned", stats.cache_bytes_returned);
	count("decoder.unique_blocks_scheduled", stats.bc1_blocks_scheduled);
	count("decoder.unique_blocks_completed", stats.bc1_blocks_completed);
	count("decoder.bc1_samples_completed", stats.bc1_samples_completed);
	for(uint i = 0; i < 4; ++i)
		printf("decoder.samples_with_%u_blocks: total=%llu per_unit=%.6f completed_total=%llu completed_per_unit=%.6f fraction=%.6f\n", i + 1,
			static_cast<unsigned long long>(stats.bc1_samples_by_blocks[i]), ratio(stats.bc1_samples_by_blocks[i], units),
			static_cast<unsigned long long>(stats.bc1_completed_by_blocks[i]), ratio(stats.bc1_completed_by_blocks[i], units),
			ratio(stats.bc1_samples_by_blocks[i], bc1_decode_samples));
	printf("decoder.unique_blocks_per_scheduled_sample: %.6f\n", ratio(stats.bc1_blocks_scheduled, bc1_decode_samples));
	stage("latency.sample", stats.latency_ticks);
	stage("latency.frontend", stats.frontend_ticks);
	stage("latency.memory_fill_stage", stats.memory_ticks);
	stage("latency.decoder_issue_slot_wait", stats.decoder_queue_ticks);
	stage("latency.modeled_decode", stats.decode_ticks);
	stage("latency.decoder_to_filter_wait", stats.decoder_filter_ticks);
	stage("latency.filter_residence", stats.filter_ticks);
	stage("latency.return_delivery", stats.return_ticks);
	printf("latency.sample_max_cycles: %.3f\n", sample_latency_max_ticks * 0.5);
	printf("texture.samples_in_flight_max_per_unit: %llu\n", static_cast<unsigned long long>(samples_in_flight_max));
	count("decoder.queue_full_stall_cycles", stats.queue_full_cycles);
	count("decoder.to_filter_stall_cycles", stats.decoder_filter_cycles);
	count("decoder.stalled_cycles_unique", stats.decoder_stalled_cycles);
	count("decoder.issue_busy_elapsed_cycles", stats.decoder_issue_busy_cycles);
	count("decoder.timed_blocks_issued", stats.decoder_blocks_issued);
	count("decoder.pipeline_active_elapsed_cycles", stats.decoder_pipeline_cycles);
	count("decoder.active_elapsed_cycles", stats.decoder_active_cycles);
	count("decoder.any_job_waiting_for_issue_slot_cycles", stats.issue_slot_wait_cycles);
	count("decoder.queue_occupancy_integral", stats.decoder_queue_occupancy_sum);
	count("decoder.in_flight_integral", stats.decoder_in_flight_sum);
	printf("decoder.issue_utilization_percent: %.6f\n", 100.0 * ratio(stats.decoder_issue_busy_cycles, stats.unit_cycles));
	printf("decoder.blocks_completed_per_sim_cycle: architecture=%.6f per_unit=%.6f\n",
		ratio(stats.bc1_blocks_completed, double(cycles)), ratio(stats.bc1_blocks_completed, stats.unit_cycles));
	printf("decoder.average_queue_occupancy_per_unit: %.6f\n", ratio(stats.decoder_queue_occupancy_sum, stats.unit_cycles));
	printf("decoder.average_in_flight_blocks_per_unit: %.6f maximum_per_unit=%llu\n",
		ratio(stats.decoder_in_flight_sum, stats.unit_cycles), static_cast<unsigned long long>(decoder_in_flight_max));
	printf("texture.samples_per_sim_cycle: architecture=%.6f per_unit=%.6f\n",
		ratio(stats.samples_completed, double(cycles)), ratio(stats.samples_completed, stats.unit_cycles));
}

bool UnitTexture::Log::accounting_balanced() const
{
	uint64_t histogram_samples = 0, histogram_blocks = 0;
	for(uint i = 0; i < 4; ++i)
	{
		if(stats.bc1_samples_by_blocks[i] != stats.bc1_completed_by_blocks[i]) return false;
		histogram_samples += stats.bc1_samples_by_blocks[i];
		histogram_blocks += (i + 1) * stats.bc1_samples_by_blocks[i];
	}
	return stats.samples_accepted == stats.samples_completed && texels == stats.logical_texels &&
		loads == stats.cache_requests_issued && stats.cache_requests_issued == stats.cache_requests_returned &&
		stats.cache_bytes_requested == 32 * stats.cache_requests_issued && stats.cache_bytes_returned == 32 * stats.cache_requests_returned &&
		bc1_decode_samples == stats.bc1_samples_completed && histogram_samples == bc1_decode_samples &&
		histogram_blocks == stats.bc1_blocks_scheduled && bc1_blocks_decoded == stats.bc1_blocks_scheduled &&
		stats.bc1_blocks_scheduled == stats.bc1_blocks_completed && bc1_decoder_busy_cycles == stats.decoder_issue_busy_cycles &&
		bc1_decoder_stall_cycles == stats.queue_full_cycles + stats.decoder_filter_cycles &&
		stats.decoder_stalled_cycles >= std::max(stats.queue_full_cycles, stats.decoder_filter_cycles) &&
		stats.decoder_stalled_cycles <= stats.queue_full_cycles + stats.decoder_filter_cycles &&
		stats.latency_ticks == stats.frontend_ticks + stats.memory_ticks + stats.decoder_queue_ticks + stats.decode_ticks +
			stats.decoder_filter_ticks + stats.filter_ticks + stats.return_ticks;
}

uint32_t UnitTexture::count_unique_bc1_blocks(const Sample& sample) const {
	_assert(sample.format == TextureFormat::BC1);

	paddr_t unique_blocks[8];
	uint32_t unique_count = 0;

	for (uint32_t i = 0; i < sample.num_texels; i++) {
		bool already_seen = false;

		for (uint32_t j = 0; j < unique_count; j++) {
			if (unique_blocks[j] == sample.texel_addrs[i]) {
				already_seen = true;
				break;
			}
		}
		if (!already_seen) {
			unique_blocks[unique_count] = sample.texel_addrs[i];
			unique_count++;
		}
	}
	return unique_count;
}

void UnitTexture::_read_fill_return()
{
	if(!cache->return_port_read_valid(cache_port)) return;
	const MemoryReturn& candidate = cache->peek_return(cache_port);
	auto sample_it = _pending_samples.find(candidate.dst.raw);
	if(sample_it == _pending_samples.end() || candidate.size != 32)
		texture_error("Texture cache return has no pending sample or an invalid size.");
	Sample& sample = sample_it->second;
	const bool timed_bc1 = sample.format == TextureFormat::BC1 && _bc1_decoder_mode == BC1DecoderMode::TIMED;

	// BC1 fills need queue space, not a free filter input. In ideal mode the
	// same finite queue holds immediately ready samples under filter pressure.
	if(sample.format == TextureFormat::BC1)
	{
		if(_bc1_decode_queue.size() >= _bc1_decoder_queue_capacity)
		{
			++log.bc1_decoder_stall_cycles;
			_queue_full_stall = true;
			return;
		}
	}
	else if(!_filter_pipline.is_write_valid()) return;

	const MemoryReturn ret = cache->read_return(cache_port);
	_assert(_fills_in_flight > 0);
	--_fills_in_flight;
	++log.stats.cache_requests_returned;
	log.stats.cache_bytes_returned += ret.size;
	for(uint32_t i = 0; i < sample.num_texels; ++i)
	{
		const uint32_t texel_bit = 1u << i;
		if(!(sample.pending_texel_mask & texel_bit)) continue;
		const uint32_t block_offset = sample.texel_addrs[i] % 32;
		const paddr_t block_addr = sample.texel_addrs[i] - block_offset;
		if(ret.paddr != block_addr) continue;

		// A region can contain multiple distinct BC1 blocks and repeated texels.
		if(sample.format == TextureFormat::BC1)
			std::memcpy(&sample.bc1_blocks[i], ret.data + block_offset, sizeof(BC1Block));
		else
			std::memcpy(&sample.texels[i], ret.data + block_offset, sizeof(Texture2D::Texel));
		sample.pending_texel_mask &= ~texel_bit;
	}

	if(sample.pending_texel_mask != 0) return;
	auto& timing = _sample_timings.at(sample.req.dst.raw);
	timing.memory_done = timing.decode_start = timing.decode_ready = 2 * _texture_cycle;
	if(sample.format == TextureFormat::BC1)
	{
		const uint32_t block_count = count_unique_bc1_blocks(sample);
		++log.bc1_decode_samples;
		log.bc1_blocks_decoded += block_count;
		log.stats.bc1_blocks_scheduled += block_count;
		_assert(block_count >= 1 && block_count <= 4);
		++log.stats.bc1_samples_by_blocks[block_count - 1];
		timing.blocks = block_count;
		BC1DecodeJob job;
		job.sample = sample;
		job.block_count = block_count;
		job.ready_cycle = _texture_cycle;
		if(timed_bc1)
		{
			const uint64_t start_cycle = std::max(_texture_cycle, _bc1_decoder_next_issue_cycle);
			const uint64_t issue_cycles = uint64_t(block_count) * _bc1_decoder_initiation_interval;
			// Each block enters the decode pipeline on the last cycle of its
			// initiation slot, then completes latency cycles later. Reserve only
			// the initiation slots: previous blocks can still be in flight.
			job.ready_cycle = start_cycle + issue_cycles - 1 + _bc1_decoder_latency;
			_bc1_decoder_next_issue_cycle = start_cycle + issue_cycles;
			log.bc1_decoder_busy_cycles += issue_cycles;
			timing.decode_start = 2 * start_cycle;
			timing.decode_ready = 2 * job.ready_cycle;
			_issue_statistics.push_back({start_cycle, start_cycle + issue_cycles});
			_completion_statistics.push_back({start_cycle + _bc1_decoder_initiation_interval - 1 + _bc1_decoder_latency, block_count});
		}
		else log.stats.bc1_blocks_completed += block_count;
		_assert(_bc1_decode_queue.size() < _bc1_decoder_queue_capacity);
		_bc1_decode_queue.push_back(job);
		log.bc1_decoder_queue_max = std::max(log.bc1_decoder_queue_max, uint64_t(_bc1_decode_queue.size()));
	}
	else
	{
		timing.filter_entered = 2 * _texture_cycle;
		_filter_pipline.write(sample);
	}
	_pending_samples.erase(sample_it);
}

void UnitTexture::clock_rise()
{
	_texture_cycle++;
	_queue_full_stall = _decoder_filter_stall = false;
	_request_network.clock();
	_read_fill_return();

	if(_request_network.is_read_valid(0))
	{
		MemoryRequest req = _request_network.read(0);
		req.dst.push(req.port, 8);

		auto inserted = _pending_samples.emplace(req.dst.raw, Sample{});
		if(!inserted.second)
		{
			fprintf(stderr, "Error: texture samples have duplicate in-flight destination tags.\n");
			exit(EXIT_FAILURE);
		}
		Sample& sample = inserted.first->second;
		sample.req = req;
		_sample_timings.at(req.dst.raw).ingested = 2 * _texture_cycle;

		rtm::vec2 uv;
		std::memcpy(&uv, req.data, sizeof(rtm::vec2));
		require_memory_range(req.vaddr, sizeof(Texture2DMetadata), _cheat_mem_size, "Texture metadata");
		Texture2DMetadata metadata;
		std::memcpy(&metadata, _cheat_mem + req.vaddr, sizeof(metadata));
		metadata.require_valid();
		const paddr_t data_address = reinterpret_cast<paddr_t>(metadata.texels);
		require_memory_range(data_address, metadata.storage_bytes(), _cheat_mem_size, "Texture data");
		sample.format = metadata.format;
		require_supported_filter(metadata.format, filter_mode);
		const size_t alignment = metadata.format == TextureFormat::BC1 ? sizeof(BC1Block) : sizeof(Texture2D::Texel);
		if(data_address % alignment) texture_error("Texture data is not aligned to its RGBA8 texel or BC1 block size.");
		Texture2D texture(metadata);
		auto set_texel_address = [&](uint32_t index, const rtm::uvec2& iuv)
		{
			if(sample.format == TextureFormat::RGBA8)
			{
				sample.texel_addrs[index] = data_address + uint64_t(texture.texel_index(iuv)) * sizeof(Texture2D::Texel);
				return;
			}
			// Both formats use the same logical repeat coordinates.
			const uint32_t x = iuv[0] % texture.width;
			const uint32_t y = iuv[1] % texture.height;
			const uint32_t blocks_x = (static_cast<uint32_t>(texture.width) + 3u) / 4u;
			const paddr_t block_index = static_cast<paddr_t>(y / 4u) * blocks_x + x / 4u;
			sample.texel_addrs[index] = reinterpret_cast<paddr_t>(metadata.texels) + block_index * sizeof(BC1Block);
			sample.bc1_texel_indices[index] = static_cast<uint8_t>((y % 4u) * 4u + x % 4u);
		};

		if(filter_mode == FilterMode::NEAREST)
		{
			rtm::uvec2 iuv = texture.get_iuv(uv, rtm::vec2(0.5f));
			set_texel_address(0, iuv);
			sample.num_texels = 1;
		}
		else if(filter_mode == FilterMode::LINEAR)
		{
			sample.fract_uv = texture.get_fract_uv(uv);

			//             y  x
			rtm::uvec2 iuv[2][2];
			iuv[0][0] = texture.get_iuv(uv, rtm::vec2(0.0f, 0.0f));
			iuv[0][1] = texture.get_iuv(uv, rtm::vec2(1.0f, 0.0f));
			iuv[1][0] = texture.get_iuv(uv, rtm::vec2(0.0f, 1.0f));
			iuv[1][1] = texture.get_iuv(uv, rtm::vec2(1.0f, 1.0f));

			set_texel_address(0, iuv[0][0]);
			set_texel_address(1, iuv[0][1]);
			set_texel_address(2, iuv[1][0]);
			set_texel_address(3, iuv[1][1]);
			sample.num_texels = 4;
		}
		else _assert(false);
		log.stats.logical_texels += sample.num_texels;

		sample.pending_texel_mask = (1u << sample.num_texels) - 1u;
		uint32_t block_cnt = 0;
		paddr_t blocks[4];
		for(uint32_t i = 0; i < sample.num_texels; ++i)
		{
			uint32_t block_offset = sample.texel_addrs[i] % 32;
			paddr_t block_addr = sample.texel_addrs[i] - block_offset;

			MemoryRequest texel_req;
			log.texels++;

			for(uint32_t j = 0; j < block_cnt; ++j)
				if(blocks[j] == block_addr)
					goto BREAK_CONTINUE;

			texel_req.type = MemoryRequest::Type::LOAD;
			if(MemoryTraffic::enabled) texel_req.traffic.origin = MemoryTraffic::TEXTURE_DEMAND;
			texel_req.paddr = block_addr;
			texel_req.size = 32;
			texel_req.port = cache_port;
			texel_req.dst = req.dst;
			_texel_fill_queue.push(texel_req);
			log.loads++;

			blocks[block_cnt++] = block_addr;
		BREAK_CONTINUE:;
		}
	}

	if (!_bc1_decode_queue.empty() && _bc1_decode_queue.front().ready_cycle <= _texture_cycle) {
		if (_filter_pipline.is_write_valid()) {
			_sample_timings.at(_bc1_decode_queue.front().sample.req.dst.raw).filter_entered = 2 * _texture_cycle;
			_filter_pipline.write(_bc1_decode_queue.front().sample);
			_bc1_decode_queue.pop_front();
		}
		else {
			log.bc1_decoder_stall_cycles++;
			_decoder_filter_stall = true;
		}
	}

}

void UnitTexture::clock_fall()
{
	_filter_pipline.clock();

	if(_filter_pipline.is_read_valid() && _return_network.is_write_valid(0))
	{
		Sample sample = _filter_pipline.read();
		_sample_timings.at(sample.req.dst.raw).emitted = 2 * _texture_cycle + 1;
		require_supported_filter(sample.format, filter_mode);

		MemoryReturn ret2(sample.req);
		ret2.size = sizeof(rtm::vec4);
		ret2.dst.pop(8);

		if(filter_mode == FilterMode::NEAREST)
		{
			rtm::vec4 color = sample.format == TextureFormat::BC1
				? decode_bc1_texel(sample.bc1_blocks[0], sample.bc1_texel_indices[0])
				: Texture2D::decode_texel(sample.texels[0]);
			std::memcpy(ret2.data, &color, sizeof(rtm::vec4));
		}
		else
		{
			rtm::vec4 c[2][2];
			if(sample.format == TextureFormat::BC1)
			{
				// Each footprint slot retains its own block and index across shared cache regions.
				for(uint32_t i = 0; i < 4; ++i)
					c[i / 2][i % 2] = decode_bc1_texel(sample.bc1_blocks[i], sample.bc1_texel_indices[i]);
			}
			else
			{
				c[0][0] = Texture2D::decode_texel(sample.texels[0]);
				c[0][1] = Texture2D::decode_texel(sample.texels[1]);
				c[1][0] = Texture2D::decode_texel(sample.texels[2]);
				c[1][1] = Texture2D::decode_texel(sample.texels[3]);
			}

			c[0][0] = rtm::mix(c[0][0], c[0][1], sample.fract_uv[0]);
			c[1][0] = rtm::mix(c[1][0], c[1][1], sample.fract_uv[0]);
			c[0][0] = rtm::mix(c[0][0], c[1][0], sample.fract_uv[1]);
			//c[0][0] = rtm::vec4(sample.fract_uv[0], sample.fract_uv[1], 0.0, 1.0f);

			std::memcpy(ret2.data, &c[0][0], sizeof(rtm::vec4));
		}

		_return_network.write(ret2, 0);
	}

	if(_texel_fill_queue.size() && cache->request_port_write_valid(cache_port))
	{
		cache->write_request(_texel_fill_queue.front());
		++log.stats.cache_requests_issued;
		log.stats.cache_bytes_requested += _texel_fill_queue.front().size;
		++_fills_in_flight;
		_texel_fill_queue.pop();
	}

	_return_network.clock();
	_clock_statistics();
}

}
}
