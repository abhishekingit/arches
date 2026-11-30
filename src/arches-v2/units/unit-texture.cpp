#include "unit-texture.hpp"
#include "util/memory-capacity.hpp"

namespace Arches { namespace Units {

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
			return;
		}
	}
	else if(!_filter_pipline.is_write_valid()) return;

	const MemoryReturn ret = cache->read_return(cache_port);
	_assert(_fills_in_flight > 0);
	--_fills_in_flight;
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
	if(sample.format == TextureFormat::BC1)
	{
		const uint32_t block_count = count_unique_bc1_blocks(sample);
		++log.bc1_decode_samples;
		log.bc1_blocks_decoded += block_count;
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
		}
		_assert(_bc1_decode_queue.size() < _bc1_decoder_queue_capacity);
		_bc1_decode_queue.push_back(job);
		log.bc1_decoder_queue_max = std::max(log.bc1_decoder_queue_max, uint64_t(_bc1_decode_queue.size()));
	}
	else _filter_pipline.write(sample);
	_pending_samples.erase(sample_it);
}

void UnitTexture::clock_rise()
{
	_texture_cycle++;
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
			_filter_pipline.write(_bc1_decode_queue.front().sample);
			_bc1_decode_queue.pop_front();
		}
		else {
			log.bc1_decoder_stall_cycles++;
		}
	}

}

void UnitTexture::clock_fall()
{
	_filter_pipline.clock();

	if(_filter_pipline.is_read_valid() && _return_network.is_write_valid(0))
	{
		Sample sample = _filter_pipline.read();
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
		++_fills_in_flight;
		_texel_fill_queue.pop();
	}

	_return_network.clock();
}

}
}
