#include "stdafx.hpp"

#include "shared-utils.hpp"
#include "units/trax/unit-tp.hpp"
#include "units/trax/unit-rt-core.hpp"
#include "trax-kernel/include.hpp"
#include "trax-kernel/intersect.hpp"
#include "units/unit-texture.hpp"
#include "bc1.hpp"
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace Arches {

namespace ISA {
namespace RISCV {
namespace TRaX {

//see the opcode map for details
const static InstructionInfo isa_custom0_000_imm[8] =
{
	InstructionInfo(0x0, "fchthrd", InstrType::CUSTOM0, Encoding::U, RegFile::INT, MEM_REQ_DECL
	{
		MemoryRequest req;
		req.type = MemoryRequest::Type::LOAD;
		req.size = sizeof(uint32_t);
		req.dst.push(DstReg(instr.rd, RegType::UINT32).u9, 9);
		req.vaddr = 0x0ull;
		return req;
	}),
	InstructionInfo(0x1, "boxisect", InstrType::CUSTOM1, Encoding::U, RegFile::FLOAT, EXEC_DECL
	{
		Register32 * fr = unit->float_regs->registers;

		rtm::Ray ray;
		rtm::vec3 inv_d;
		ray.o.x = fr[0].f32;
		ray.o.y = fr[1].f32;
		ray.o.z = fr[2].f32;
		ray.t_min = fr[3].f32;
		inv_d.x = fr[4].f32;
		inv_d.y = fr[5].f32;
		inv_d.z = fr[6].f32;
		ray.t_max = fr[7].f32;

		rtm::AABB aabb;
		aabb.min.x = fr[8].f32;
		aabb.min.y = fr[9].f32;
		aabb.min.z = fr[10].f32;
		aabb.max.x = fr[11].f32;
		aabb.max.y = fr[12].f32;
		aabb.max.z = fr[13].f32;

		unit->float_regs->registers[instr.u.rd].f32 = rtm::intersect(aabb, ray, inv_d);
	}),
	InstructionInfo(0x2, "triisect", InstrType::CUSTOM2, Encoding::U, RegFile::FLOAT, EXEC_DECL
	{
		Register32 * fr = unit->float_regs->registers;

		rtm::Ray ray;
		ray.o.x = fr[0].f32;
		ray.o.y = fr[1].f32;
		ray.o.z = fr[2].f32;
		ray.t_min = fr[3].f32;
		ray.d.x = fr[4].f32;
		ray.d.y = fr[5].f32;
		ray.d.z = fr[6].f32;
		ray.t_max = fr[7].f32;

		rtm::Triangle tri;
		tri.vrts[0].x = fr[8].f32;
		tri.vrts[0].y = fr[9].f32;
		tri.vrts[0].z = fr[10].f32;
		tri.vrts[1].x = fr[11].f32;
		tri.vrts[1].y = fr[12].f32;
		tri.vrts[1].z = fr[13].f32;
		tri.vrts[2].x = fr[14].f32;
		tri.vrts[2].y = fr[15].f32;
		tri.vrts[2].z = fr[16].f32;

		rtm::Hit hit;
		hit.t = fr[17].f32;
		hit.bc[0] = fr[18].f32;
		hit.bc[1] = fr[19].f32;
		hit.id = fr[20].u32;

		rtm::intersect(tri, ray, hit);

		fr[17].f32 = hit.t;
		fr[18].f32 = hit.bc[0];
		fr[19].f32 = hit.bc[1];
		fr[20].u32 = hit.id;
	}),
};

const static InstructionInfo isa_custom0_funct3[8] =
{
	InstructionInfo(0x0, META_DECL{return isa_custom0_000_imm[instr.u.imm_31_12 >> 3]; }),
	InstructionInfo(0x1, IMPL_NONE),
	InstructionInfo(0x2, IMPL_NONE),
	InstructionInfo(0x3, IMPL_NONE),
	InstructionInfo(0x4, IMPL_NONE),
	InstructionInfo(0x5, "traceray", InstrType::CUSTOM7, Encoding::I, RegFile::FLOAT, MEM_REQ_DECL
	{
		MemoryRequest mem_req;
		mem_req.type = MemoryRequest::Type::STORE;
		mem_req.size = sizeof(rtm::Ray);
		mem_req.dst.push(DstReg(instr.rd, RegType::FLOAT32).u9, 9);
		mem_req.vaddr = 0xdeadbeefull;

		Register32* fr = unit->float_regs->registers;
		for(uint i = 0; i < sizeof(rtm::Ray) / sizeof(float); ++i)
			((float*)mem_req.data)[i] = fr[instr.i.rs1 + i].f32;

		return mem_req;
	}),
	InstructionInfo(0x6, "sample2d", InstrType::CUSTOM3, Encoding::I, RegFile::FLOAT, MEM_REQ_DECL
	{
		Register32* fr = unit->float_regs->registers;

		MemoryRequest mem_req;
		mem_req.type = MemoryRequest::Type::STORE;
		mem_req.size = 8;
		mem_req.dst.push(DstReg(instr.rd, RegType::FLOAT32).u9, 9);
		mem_req.vaddr = fr[instr.i.rs1].u32;

		((float*)mem_req.data)[0] = fr[instr.i.rs1 + 1].f32;
		((float*)mem_req.data)[1] = fr[instr.i.rs1 + 2].f32;

		//fr[instr.i.rd + 0].f32 = fr[instr.i.rs1 + 1].f32;
		//fr[instr.i.rd + 1].f32 = fr[instr.i.rs1 + 2].f32;
		//fr[instr.i.rd + 2].f32 = 0.5f;
		//fr[instr.i.rd + 3].f32 = 1.0f;

		return mem_req;
	}),
};

const static InstructionInfo custom0(CUSTOM_OPCODE0, META_DECL{return isa_custom0_funct3[instr.i.funct3]; });

}
}
}

namespace TRaX {

typedef Units::UnitDRAMRamulator UnitDRAM;
typedef Units::UnitCache UnitL2Cache;
typedef Units::UnitCache UnitL1Cache;
typedef rtm::FTB PrimBlocks;
typedef Units::TRaX::UnitRTCore<rtm::CWBVH::Node, PrimBlocks> UnitRTCore;

struct TextureStorageSummary
{
	MemoryTraffic::TextureRanges ranges;
	uint64_t materials{0}, logical_rgba{0}, allocated_rgba{0}, bc1_payload{0};
	uint64_t rgba_alignment{0}, bc1_alignment{0}, selected_payload{0}, selected_alignment{0};
	uint32_t preview_material{~0u};
	BC1Quality preview_quality;

	void print() const
	{
		printf("texture_storage.scope=per_material_upload_instances\n");
		printf("texture_storage.textured_materials=%llu\n", static_cast<unsigned long long>(materials));
		printf("texture_storage.logical_rgba8_bytes=%llu\n", static_cast<unsigned long long>(logical_rgba));
		printf("texture_storage.allocated_rgba8_payload_bytes=%llu\n", static_cast<unsigned long long>(allocated_rgba));
		printf("texture_storage.rgba8_padding_bytes=%llu\n", static_cast<unsigned long long>(allocated_rgba - logical_rgba));
		printf("texture_storage.bc1_block_payload_bytes=%llu\n", static_cast<unsigned long long>(bc1_payload));
		printf("texture_storage.selected_payload_bytes=%llu\n", static_cast<unsigned long long>(selected_payload));
		printf("texture_storage.selected_alignment_bytes=%llu\n", static_cast<unsigned long long>(selected_alignment));
		printf("texture_storage.selected_allocation_bytes=%llu\n", static_cast<unsigned long long>(selected_payload + selected_alignment));
		printf("texture_storage.projected_rgba8_alignment_bytes=%llu\n", static_cast<unsigned long long>(rgba_alignment));
		printf("texture_storage.projected_bc1_alignment_bytes=%llu\n", static_cast<unsigned long long>(bc1_alignment));
		printf("texture_storage.logical_rgba8_to_bc1_payload_ratio=%.6f\n", bc1_payload ? double(logical_rgba) / bc1_payload : 0.0);
		printf("texture_storage.allocated_rgba8_to_bc1_payload_ratio=%.6f\n", bc1_payload ? double(allocated_rgba) / bc1_payload : 0.0);
		printf("texture_storage.aligned_rgba8_to_bc1_ratio=%.6f\n", bc1_payload + bc1_alignment ? double(allocated_rgba + rgba_alignment) / (bc1_payload + bc1_alignment) : 0.0);
		if(preview_quality.texels)
			printf("codec.quality_scope=single_preview_material material=%u texels=%llu rgb_sse_per_texel=%.10f rgb_mse_per_channel=%.10f\n",
				preview_material, static_cast<unsigned long long>(preview_quality.texels), preview_quality.rgb_sse_per_texel(), preview_quality.rgb_mse_per_channel());
		else printf("codec.quality_scope=not_evaluated (no full-scene RGB MSE is claimed)\n");
	}
};

static TRaXKernelArgs initilize_buffers(Units::UnitMainMemoryBase** drams, const Units::UnitCrossbar& xbar, paddr_t& heap_address, const SimulationConfig& sim_config, uint page_size, size_t capacity, TextureStorageSummary& storage)
{
	std::string scene_name = sim_config.get_string("scene-name");
	std::string datasets_folder = ensure_trailing_slash(sim_config.get_string("dataset-dir"));
	std::string cache_folder = datasets_folder + "cache/";
	const TextureFormat texture_format = sim_config.get_texture_format();

	TRaXKernelArgs args{};
	args.framebuffer_width = sim_config.get_int("framebuffer-width");
	args.framebuffer_height = sim_config.get_int("framebuffer-height");
	if(sim_config.get_int("framebuffer-width") <= 0 || sim_config.get_int("framebuffer-height") <= 0 ||
		uint64_t(args.framebuffer_width) * args.framebuffer_height > UINT32_MAX)
		throw std::runtime_error("Framebuffer dimensions must be positive and fit the kernel's 32-bit pixel count.");
	args.framebuffer_size = uint64_t(args.framebuffer_width) * args.framebuffer_height;
	checked_allocation(heap_address, page_size, args.framebuffer_size, sizeof(uint32_t), capacity);
	// Alpha zero is an unwritten sentinel for this kernel's opaque output.
	const std::vector<uint32_t> unwritten_framebuffer(args.framebuffer_size, 0);
	args.framebuffer = write_vector(drams, xbar, page_size, unwritten_framebuffer, heap_address, capacity);

	args.pregen_rays = sim_config.get_int("pregen-rays");
	uint pregen_bounce = sim_config.get_int("pregen-bounce");

	args.light_dir = rtm::normalize(rtm::vec3(4.5f, 42.5f, 5.0f));
	args.camera = sim_config.camera;

	// Keep the original host texels in RGBA8 for encoding and host-side ray setup.
	// The selected format applies to simulated texture storage, not host ownership.
	rtm::Mesh mesh(datasets_folder + scene_name + ".obj", TextureFormat::RGBA8);

	for (uint material_index = 0; material_index < mesh.materials.size(); material_index++) {
		
		const rtm::Material& material = mesh.materials[material_index];

		if (!material.use_am || texture_format == TextureFormat::BC1) {
			continue;
		}

		const Texture2D& texture = material.albedo_texture;

		fprintf(stderr,
			"BC1 test: material %u | albedo texture %u x %u | texels=%p\n",
			material_index,
			texture.width,
			texture.height,
			static_cast<void*>(texture.texels));
		fflush(stderr);
		storage.preview_material = material_index;
		storage.preview_quality = test_bc1_texture(texture);
		break;
	}

	rtm::CWBVH bvh(mesh, (cache_folder + scene_name + ".bvh").c_str(), sim_config.get_int("bvh-preset"), sim_config.get_int("bvh-merging"));
#if !USE_HECWBVH_V1
	if(bvh.nodes.empty() || bvh.ftbs.empty())
		throw std::runtime_error("Scene has no triangle storage in the compressed BVH; root-leaf-only meshes are unsupported by this BVH path. Use a mesh with multiple BVH leaves.");
#endif

	std::vector<rtm::Ray> rays(args.framebuffer_size);
	if(args.pregen_rays)
	{
		std::string ray_file = scene_name + "-" + std::to_string(args.framebuffer_width) + "-" + std::to_string(pregen_bounce) + ".rays";
	#if USE_HECWBVH_V1
		pregen_rays(&bvh.nodes[0], &bvh.nodes[0].ftb, mesh, args.framebuffer_width, args.framebuffer_height, args.camera, pregen_bounce, rays);
	#else
		pregen_rays(&bvh.nodes[0], &bvh.ftbs[0], mesh, args.framebuffer_width, args.framebuffer_height, args.camera, pregen_bounce, rays);
	#endif
		args.rays = write_vector(drams, xbar, 256, rays, heap_address, capacity);
	}

	for (size_t triangle = 0;
		triangle < mesh.vertex_indices.size();
		++triangle)
	{
		if (triangle >= mesh.material_indices.size())
			throw std::runtime_error("Missing triangle material index.");

		const uint32_t material = mesh.material_indices[triangle];

		if (material >= mesh.materials.size())
			throw std::runtime_error("Triangle material index out of range.");

		// Untextured faces do not require UVs.
		if (!mesh.materials[material].use_am)
			continue;

		if (triangle >= mesh.tex_coord_indices.size())
		{
			std::fprintf(stderr,
				"Missing UV indices: triangle=%zu material=%u\n",
				triangle, unsigned(material));
			throw std::runtime_error("Textured triangle has no UV indices.");
		}

		const auto indices = mesh.tex_coord_indices[triangle];

		for (unsigned corner = 0; corner < 3; ++corner)
		{
			const uint32_t index = indices[corner];

			if (index >= mesh.tex_coords.size())
			{
				std::fprintf(stderr,
					"Invalid UV index: triangle=%zu material=%u "
					"corner=%u index=%u UV_count=%zu\n",
					triangle, unsigned(material), corner,
					unsigned(index), mesh.tex_coords.size());

				throw std::runtime_error("UV index missing or out of range.");
			}

			const auto& uv = mesh.tex_coords[index];

			if (!std::isfinite(uv[0]) || !std::isfinite(uv[1]))
			{
				std::fprintf(stderr,
					"Invalid mesh UV: triangle=%zu material=%u "
					"corner=%u index=%u uv=(%g,%g)\n",
					triangle, unsigned(material), corner, unsigned(index),
					double(uv[0]), double(uv[1]));

				throw std::runtime_error("Mesh contains non-finite UVs.");
			}
		}
	}

	std::fprintf(stderr, "Textured-triangle UV validation passed.\n");

	std::vector<rtm::MaterialMetadata> materials;
	materials.reserve(mesh.materials.size());
	for(const rtm::Material& material : mesh.materials)
	{
		materials.push_back(rtm::material_metadata(material));
		// Reserve the material table without copying host data addresses.
		materials.back().albedo_texture.texels = nullptr;
	}
	args.materials = write_vector(drams, xbar, 256, materials, heap_address, capacity);

	args.nodes = write_vector(drams, xbar, 256, bvh.nodes, heap_address, capacity);

#if USE_HECWBVH_V1
	args.ftbs = (rtm::FTB*)args.nodes;
#else 
	args.ft_blocks = write_vector(drams, xbar, 256, bvh.ftbs, heap_address, capacity);
#endif

	args.vertex_indices = write_vector(drams, xbar, 256, mesh.vertex_indices, heap_address, capacity);
	args.normal_indices = write_vector(drams, xbar, 256, mesh.normal_indices, heap_address, capacity);
	args.tex_coord_indices = write_vector(drams, xbar, 256, mesh.tex_coord_indices, heap_address, capacity);

	args.vertices = write_vector(drams, xbar, 256, mesh.vertices, heap_address, capacity);
	args.normals = write_vector(drams, xbar, 256, mesh.normals, heap_address, capacity);
	args.tex_coords = write_vector(drams, xbar, 256, mesh.tex_coords, heap_address, capacity);

	args.material_indices = write_vector(drams, xbar, 256, mesh.material_indices, heap_address, capacity);

	paddr_t rgba_cursor = heap_address, bc1_cursor = heap_address;
	for(uint32_t i = 0; i < mesh.materials.size(); ++i)
	{
		if(!mesh.materials[i].use_am)
			continue;
		const Texture2D& tex = mesh.materials[i].albedo_texture;
		tex.require_valid();
		require_rgba8_texture_format(tex.format);
		const uint64_t rgba_bytes = tex.storage_bytes();
		Texture2DMetadata bc1_metadata = tex;
		bc1_metadata.format = TextureFormat::BC1;
		const uint64_t bc1_bytes = bc1_metadata.storage_bytes();
		++storage.materials;
		storage.logical_rgba += uint64_t(tex.width) * tex.height * sizeof(Texture2D::Texel);
		storage.allocated_rgba += rgba_bytes;
		storage.bc1_payload += bc1_bytes;
		storage.rgba_alignment += align_to(256, rgba_cursor) - rgba_cursor;
		storage.bc1_alignment += align_to(256, bc1_cursor) - bc1_cursor;
		rgba_cursor = align_to(256, rgba_cursor) + rgba_bytes;
		bc1_cursor = align_to(256, bc1_cursor) + bc1_bytes;
		storage.selected_alignment += align_to(256, heap_address) - heap_address;
		storage.selected_payload += texture_format == TextureFormat::RGBA8 ? rgba_bytes : bc1_bytes;
		Texture2DMetadata& device_texture = materials[i].albedo_texture;
		switch(texture_format)
		{
		case TextureFormat::RGBA8:
			device_texture.texels = write_array(drams, xbar, 256, tex.texels, tex.storage_texel_count(), heap_address, capacity);
			break;
		case TextureFormat::BC1:
		{
			Texture2DMetadata compressed = tex;
			compressed.format = TextureFormat::BC1;
			checked_allocation(heap_address, 256, compressed.storage_bytes(), 1, capacity);
			const BC1Texture bc1 = encode_bc1_texture(tex);
			// write_vector copies all block bytes before this temporary is destroyed.
			BC1Block* dev_blocks = write_vector(drams, xbar, 256, bc1.blocks, heap_address, capacity);
			device_texture.format = TextureFormat::BC1;
			// Only the simulated block address is retained; the host texture is untouched.
			// Original dimensions define the implicit block grid in Texture2DMetadata.
			device_texture.texels = reinterpret_cast<Texture2D::Texel*>(dev_blocks);
			printf("BC1 texture upload: material %u, %u x %u blocks, %zu bytes\n",
				i, bc1.blocks_x, bc1.blocks_y, bc1.blocks.size() * sizeof(BC1Block));
			break;
		}
		default:
			fprintf(stderr, "Error: unsupported texture format %u.\n", static_cast<uint32_t>(texture_format));
			exit(EXIT_FAILURE);
		}
		storage.ranges.ranges.emplace_back(reinterpret_cast<paddr_t>(device_texture.texels),
			reinterpret_cast<paddr_t>(device_texture.texels) + device_texture.storage_bytes());
	}
	print_header("Texture Storage Footprint");
	storage.print();

	paddr_t mat_addr = (paddr_t)args.materials;
	args.materials = write_vector(drams, xbar, 256, materials, mat_addr, capacity);

	size_t temp = TRAX_KERNEL_ARGS_ADDRESS;
	write_array(drams, xbar, 256, (uint8_t*)&args, sizeof(TRaXKernelArgs), temp, capacity);
	return args;
}

static bool run_sim_trax(SimulationConfig& sim_config)
{
	MemoryTraffic::enabled = sim_config.get_int("texture-traffic-attribution") != 0;
	const TextureFormat texture_format = sim_config.get_texture_format();
	const std::string texture_filter = sim_config.get_string("texture-filter");
	Units::UnitTexture::FilterMode filter_mode;
	if(texture_filter == "nearest")
		filter_mode = Units::UnitTexture::FilterMode::NEAREST;
	else if(texture_filter == "linear")
		filter_mode = Units::UnitTexture::FilterMode::LINEAR;
	else
	{
		fprintf(stderr, "Error: unknown texture-filter '%s' (expected nearest or linear).\n", texture_filter.c_str());
		exit(EXIT_FAILURE);
	}
	Units::UnitTexture::require_supported_filter(texture_format, filter_mode);
	const auto decoder_mode = sim_config.get_string("bc1-decoder-mode") == "ideal"
		? Units::UnitTexture::BC1DecoderMode::IDEAL : Units::UnitTexture::BC1DecoderMode::TIMED;
	printf("BC1 decoder per texture unit: mode=%s latency=%d cycles initiation_interval=%d cycles queue_capacity=%d samples%s\n",
		sim_config.get_string("bc1-decoder-mode").c_str(), sim_config.get_int("bc1-decoder-latency"),
		sim_config.get_int("bc1-decoder-initiation-interval"), sim_config.get_int("bc1-decoder-queue-capacity"),
		texture_format == TextureFormat::RGBA8 ? " (inactive for RGBA8)" : "");
	if(texture_format == TextureFormat::BC1 && decoder_mode == Units::UnitTexture::BC1DecoderMode::IDEAL)
		printf("BC1 ideal mode: bypass decoder scheduling; retain compressed memory fetches, finite sample queue, and filter timing.\n");
	else if(texture_format == TextureFormat::BC1)
		printf("BC1 timed convention: issue at the end of each initiation slot; one-block delay=%llu cycles (II-1+latency).\n",
			static_cast<unsigned long long>(uint64_t(sim_config.get_int("bc1-decoder-initiation-interval")) - 1 + sim_config.get_int("bc1-decoder-latency")));
#if 0 //RTX 4090 ish
	//Compute
	double core_clock = 2235.0e6;
	double dram_clock = 5250.0e6;
	uint64_t stack_size = 512;
	uint num_tms = 128;
	uint num_tps = 128;
	uint num_threads = 12;

	//Memory
	uint64_t block_size = CACHE_BLOCK_SIZE;
	uint num_partitions = 12;
	uint partition_stride = 1 << 12;

	//DRAM
	UnitDRAM::Configuration dram_config;
	dram_config.config_path = join_path(sim_config.get_string("config-dir"), "gddr6x_21000_config.yaml");
	dram_config.size = 1ull << 30; //1GB per partition
	dram_config.clock_ratio = dram_clock / core_clock;
	dram_config.latency = 254;

	//L2$
	UnitL2Cache::Configuration l2_config;
	l2_config.level = 2;
	l2_config.block_prefetch = true;
	l2_config.miss_alloc = true;
	l2_config.size = 6 << 20;
	l2_config.associativity = 16;
	l2_config.policy = Units::UnitCacheBase::Policy::LRU;
	l2_config.num_slices = 6;
	l2_config.crossbar_width = l2_config.num_slices;
	l2_config.num_mshr = 256;
	l2_config.num_subentries = 4;
	l2_config.latency = 187;

	UnitL2Cache::PowerConfig l2_power_config;

	Units::UnitCrossbar::Configuration xbar_config;
	xbar_config.num_slices = l2_config.num_slices;
	xbar_config.slice_stride = l2_config.block_size;
	xbar_config.num_partitions = num_partitions;
	xbar_config.partition_stride = partition_stride;

	//L1d$
	UnitL1Cache::Configuration l1d_config;
	l1d_config.level = 1;
	l1d_config.miss_alloc = true;
	l1d_config.size = 128 << 10;
	l1d_config.associativity = 32;
	l1d_config.policy = Units::UnitCacheBase::Policy::LRU;
	l1d_config.num_banks = 8;
	l1d_config.crossbar_width = l1d_config.num_banks;
	l1d_config.num_mshr = 512;
	l1d_config.num_subentries = 16;
	l1d_config.latency = 39;

	UnitL1Cache::PowerConfig l1d_power_config;

	UnitRTCore::Configuration rtc_config;
	rtc_config.max_rays = 64;
	rtc_config.num_cache_ports = 4;

#elif 0 //RTX 3070 ish
	//Compute
	double core_clock = 1500.0e6;
	uint64_t stack_size = 512;
	uint num_tms = 46;
	uint num_tps = 128;
	uint num_threads = 12;

	//Memory
	double dram_clock = 3500.0e6;
	uint num_partitions = 8;
	uint partition_stride = 1 << 12;

	//DRAM
	UnitDRAM::Configuration dram_config;
	dram_config.config_path = join_path(sim_config.get_string("config-dir"), "gddr6_14000_config.yaml");
	dram_config.size = 1ull << 30; //1GB per partition
	dram_config.clock_ratio = dram_clock / core_clock;
	dram_config.latency = 254;

	//L2$
	UnitL2Cache::Configuration l2_config;
	l2_config.level = 2;
	l2_config.miss_alloc = true;
	l2_config.size = 512 << 10;
	l2_config.associativity = 16;
	l2_config.policy = Units::UnitCacheBase::Policy::LRU;
	l2_config.num_slices = 4;
	l2_config.crossbar_width = l2_config.num_slices;
	l2_config.num_mshr = 192;
	l2_config.num_subentries = 4;
	l2_config.latency = 187;

	UnitL2Cache::PowerConfig l2_power_config;

	Units::UnitCrossbar::Configuration xbar_config;
	xbar_config.num_slices = l2_config.num_slices;
	xbar_config.slice_stride = l2_config.block_size;
	xbar_config.num_partitions = num_partitions;
	xbar_config.partition_stride = partition_stride;

	//L1d$
	UnitL1Cache::Configuration l1d_config;
	l1d_config.level = 1;
	l1d_config.miss_alloc = true;
	l1d_config.size = 128 << 10;
	l1d_config.associativity = 32;
	l1d_config.policy = Units::UnitCacheBase::Policy::FIFO;
	l1d_config.num_banks = 4;
	l1d_config.crossbar_width = l1d_config.num_banks;
	l1d_config.num_mshr = 384;
	l1d_config.num_subentries = 48;
	l1d_config.latency = 39;

	UnitL1Cache::PowerConfig l1d_power_config;

	UnitRTCore::Configuration rtc_config;
	rtc_config.max_rays = 128;
	rtc_config.num_cache_ports = 4;

#elif 1 //Turing spec
#if 1 //RTX 2080
	double core_clock = 1515.0e6;
	uint num_threads = 8;
	uint num_tps = 64;
	uint num_tms = 46;
	uint64_t stack_size = 1024;

	double dram_clock = 3500.0e6;
	uint num_partitions = 8;
	uint partition_stride = 1 << 12;
#else //RTX 2060
	double core_clock = 1365.0e6;
	uint num_threads = 1;
	uint num_tps = 64;
	uint num_tms = 30;
	uint64_t stack_size = 512;

	double dram_clock = 3500.0e6;
	uint num_partitions = 6;
	uint partition_stride = 1 << 12;
#endif

	//DRAM
	UnitDRAM::Configuration dram_config;
	dram_config.config_path = join_path(sim_config.get_string("config-dir"), "gddr6_14000_config.yaml");
	dram_config.size = 1ull << 30; //1GB
	dram_config.clock_ratio = dram_clock / core_clock;
	dram_config.latency = 92;

	//L2$
	UnitL2Cache::Configuration l2_config;
	l2_config.level = 2;
	l2_config.miss_alloc = true;
	l2_config.size = 512 << 10;
	l2_config.associativity = 16;
	l2_config.num_slices = 4;
	l2_config.crossbar_width = l2_config.num_slices;
	l2_config.num_mshr = 192;
	l2_config.num_subentries = 4;
	l2_config.latency = 160;

	UnitL2Cache::PowerConfig l2_power_config;

	Units::UnitCrossbar::Configuration xbar_config;
	xbar_config.num_slices = l2_config.num_slices;
	xbar_config.slice_stride = l2_config.block_size;
	xbar_config.num_partitions = num_partitions;
	xbar_config.partition_stride = partition_stride;

	//L1d$
	UnitL1Cache::Configuration l1d_config;
	l1d_config.level = 1;
	l1d_config.miss_alloc = true;
	l1d_config.size = 64 << 10;
	l1d_config.associativity = 32;
	l1d_config.num_banks = 16;
	l1d_config.crossbar_width = l1d_config.num_banks;
	l1d_config.num_mshr = 256;
	l1d_config.num_subentries = 16;
	l1d_config.latency = 20;

	UnitL1Cache::PowerConfig l1d_power_config;

	Units::UnitTexture::Configuration tu_config;

	UnitRTCore::Configuration rtc_config;
	rtc_config.max_rays = 64;
	rtc_config.num_cache_ports = 4;
#else //TRaX 1.0
	double core_clock = 1000.0e6;
	uint num_threads = 1;
	uint num_tps = 32;
	uint num_tms = 32;
	uint num_rays = 32;
	uint64_t stack_size = 4096;

	double dram_clock = 2000.0e6;
	uint num_partitions = 4;
	uint partition_stride = 1 << 12;

	//DRAM
	UnitDRAM::Configuration dram_config;
	dram_config.config_path = join_path(sim_config.get_string("config-dir"), "gddr6_pch_config.yaml");
	dram_config.size = 1ull << 30; //1GB
	dram_config.clock_ratio = dram_clock / core_clock;
	dram_config.latency = 1;
	//dram_config.latency = 56;

	//L2$
	UnitL2Cache::Configuration l2_config;
	l2_config.level = 2;
	l2_config.miss_alloc = false;
	l2_config.size = 256 << 10;
	l2_config.associativity = 16;
	l2_config.num_slices = 1;
	l2_config.crossbar_width = l2_config.num_slices;
	l2_config.num_mshr = 1;
	l2_config.num_subentries = 1;
	l2_config.latency = 10;

	UnitL2Cache::PowerConfig l2_power_config;

	Units::UnitCrossbar::Configuration xbar_config;
	xbar_config.num_slices = l2_config.num_slices;
	xbar_config.slice_stride = l2_config.block_size;
	xbar_config.num_partitions = num_partitions;
	xbar_config.partition_stride = partition_stride;

	//L1d$
	UnitL1Cache::Configuration l1d_config;
	l1d_config.level = 1;
	l1d_config.miss_alloc = false;
	l1d_config.size = 32 << 10;
	l1d_config.associativity = 4;
	l1d_config.num_banks = 8;
	l1d_config.crossbar_width = l1d_config.num_banks;
	l1d_config.num_mshr = 256;
	l1d_config.num_subentries = 16;
	l1d_config.latency = 1;

	UnitL1Cache::PowerConfig l1d_power_config;
#endif

	ELF elf(sim_config.get_string("kernel-path"));

	ISA::RISCV::InstructionTypeNameDatabase::get_instance()[ISA::RISCV::InstrType::CUSTOM0] = "FCHTHRD";
	ISA::RISCV::InstructionTypeNameDatabase::get_instance()[ISA::RISCV::InstrType::CUSTOM1] = "BOXISECT";
	ISA::RISCV::InstructionTypeNameDatabase::get_instance()[ISA::RISCV::InstrType::CUSTOM2] = "TRIISECT";
	ISA::RISCV::InstructionTypeNameDatabase::get_instance()[ISA::RISCV::InstrType::CUSTOM3] = "SAMPLE2D";
	ISA::RISCV::InstructionTypeNameDatabase::get_instance()[ISA::RISCV::InstrType::CUSTOM7] = "TRACERAY";
	ISA::RISCV::isa[ISA::RISCV::CUSTOM_OPCODE0] = ISA::RISCV::TRaX::custom0;

	uint num_sfus = static_cast<uint>(ISA::RISCV::InstrType::NUM_TYPES) * num_tms;

	Simulator simulator;
	std::vector<Units::UnitTP*> tps;
	std::vector<Units::UnitSFU*> sfus;
	std::vector<Units::UnitThreadScheduler*> thread_schedulers;
	std::vector<UnitRTCore*> rtcs;
	std::vector<Units::UnitTexture*> tus;
	std::vector<UnitL1Cache*> l1ds;
	std::vector<std::vector<Units::UnitBase*>> unit_tables; unit_tables.reserve(num_tms);
	std::vector<std::vector<Units::UnitSFU*>> sfu_lists; sfu_lists.reserve(num_tms);
	std::vector<std::vector<Units::UnitMemoryBase*>> mem_lists; mem_lists.reserve(num_tms);

	//construct memory partitions
	std::vector<UnitDRAM*> drams;
	std::vector<UnitL2Cache*> l2s;
	dram_config.num_ports = l2_config.num_slices;
	l2_config.num_ports = l2_config.num_slices;
	for(uint i = 0; i < num_partitions; ++i)
	{
		drams.push_back(_new UnitDRAM(dram_config));
		simulator.register_unit(drams.back());

		l2_config.mem_higher_port = 0;
		l2_config.mem_highers = {drams.back()};
		l2s.push_back(_new UnitL2Cache(l2_config));
		simulator.register_unit(l2s.back());
		simulator.new_unit_group();

		xbar_config.mem_highers.push_back(l2s.back());
	}

	xbar_config.num_clients = num_tms;
	Units::UnitCrossbar xbar(xbar_config);
	simulator.register_unit(&xbar);
	simulator.new_unit_group();

	std::vector<uint8_t> vec_mem;
	vec_mem.resize(2ull << 30); // Stable for the lifetime of all cheat-memory pointers.

	paddr_t heap_address = elf.load(vec_mem.data(), vec_mem.size());
	for(uint addr = 0; addr < heap_address; addr += partition_stride)
		drams[xbar.get_partition(addr)]->direct_write(vec_mem.data() + addr, partition_stride, xbar.strip_partition_bits(addr));

	TextureStorageSummary texture_storage;
	TRaXKernelArgs kernel_args = initilize_buffers((Units::UnitMainMemoryBase**)drams.data(), xbar, heap_address, sim_config, partition_stride, vec_mem.size(), texture_storage);
	if(MemoryTraffic::enabled)
	{
		auto ranges = std::make_shared<const MemoryTraffic::TextureRanges>(texture_storage.ranges);
		for(uint i=0; i<drams.size(); ++i) drams[i]->set_texture_ranges(ranges,i,num_partitions,partition_stride);
	}
	heap_address = align_to(partition_stride, heap_address);

	for(size_t addr = 0; addr < vec_mem.size(); addr += partition_stride)
		drams[xbar.get_partition(addr)]->direct_read(vec_mem.data() + addr, partition_stride, xbar.strip_partition_bits(addr));

	//bool warm_l2 = false;
	//if(warm_l2)
	//{
	//	paddr_t start = (paddr_t)kernel_args.nodes & ~(1 - partition_stride);
	//	paddr_t end = start + l2_config.size * num_partitions;
	//	for(paddr_t block_addr = end - l2_config.block_size; block_addr >= start; block_addr -= l2_config.block_size)
	//		l2s[xbar.get_partition(block_addr)]->direct_write(xbar.strip_partition_bits(block_addr), device_mem + block_addr);
	//}

	//bool deserialize_l2 = false, serialize_l2 = !deserialize_l2;
	//if(deserialize_l2)
	//	for(uint i = 0; i < num_partitions; ++i)
	//		serialize_l2 = !l2s[i]->deserialize("l2-p" + std::to_string(i) + ".bin", *drams[i]);

	Units::UnitAtomicRegfile atomic_regs(num_tms);
	simulator.register_unit(&atomic_regs);
	simulator.new_unit_group();

	l1d_config.num_ports = num_tps;
	l1d_config.mem_highers = {&xbar};
#if TRAX_USE_RT_CORE
	l1d_config.num_ports += num_tps;
	l1d_config.crossbar_width *= 2;
#endif

	for(uint tm_index = 0; tm_index < num_tms; ++tm_index)
	{
		std::vector<Units::UnitBase*> unit_table((uint)ISA::RISCV::InstrType::NUM_TYPES, nullptr);
		std::vector<Units::UnitMemoryBase*> mem_list;
		std::vector<Units::UnitSFU*> sfu_list;

		l1d_config.mem_higher_port = tm_index;
		l1ds.push_back(new UnitL1Cache(l1d_config));
		simulator.register_unit(l1ds.back());
		mem_list.push_back(l1ds.back());
		unit_table[(uint)ISA::RISCV::InstrType::LOAD] = l1ds.back();
		unit_table[(uint)ISA::RISCV::InstrType::STORE] = l1ds.back();

		thread_schedulers.push_back(_new  Units::UnitThreadScheduler(num_tps, tm_index, &atomic_regs, 32));
		simulator.register_unit(thread_schedulers.back());
		mem_list.push_back(thread_schedulers.back());
		unit_table[(uint)ISA::RISCV::InstrType::CUSTOM0] = thread_schedulers.back();

		//sfu_list.push_back(_new Units::UnitSFU(num_tps_per_tm, 2, 1, num_tps_per_tm));
		//simulator.register_unit(sfu_list.back());
		//unit_table[(uint)ISA::RISCV::InstrType::FADD] = sfu_list.back();
		//unit_table[(uint)ISA::RISCV::InstrType::FMUL] = sfu_list.back();
		//unit_table[(uint)ISA::RISCV::InstrType::FFMAD] = sfu_list.back();

		sfu_list.push_back(_new Units::UnitSFU(num_tps / 8, 1, 1, num_tps));
		simulator.register_unit(sfu_list.back());
		unit_table[(uint)ISA::RISCV::InstrType::IMUL] = sfu_list.back();
		unit_table[(uint)ISA::RISCV::InstrType::IDIV] = sfu_list.back();

		sfu_list.push_back(_new Units::UnitSFU(num_tps / 16, 6, 1, num_tps));
		simulator.register_unit(sfu_list.back());
		unit_table[(uint)ISA::RISCV::InstrType::FDIV] = sfu_list.back();
		unit_table[(uint)ISA::RISCV::InstrType::FSQRT] = sfu_list.back();

	#if TRAX_USE_HARDWARE_INTERSECTORS
		sfu_list.push_back(_new Units::UnitSFU(2, 3, 1, num_tps_per_tm));
		simulator.register_unit(sfu_list.back());
		unit_table[(uint)ISA::RISCV::InstrType::CUSTOM1] = sfu_list.back();

		sfu_list.push_back(_new Units::UnitSFU(1, 22, 8, num_tps_per_tm));
		simulator.register_unit(sfu_list.back());
		unit_table[(uint)ISA::RISCV::InstrType::CUSTOM2] = sfu_list.back();
	#endif

		for(auto& sfu : sfu_list)
			sfus.push_back(sfu);

		//l1s_config.mem_higher_port = tm_index * 2 + 1;
		//l1ss.push_back(new Units::UnitStreamCache(l1s_config));
		//simulator.register_unit(l1ss.back());

		tu_config.num_clients = num_tps;
		tu_config.cache = l1ds.back();
		tu_config.cache_port = num_tps + 1;
		tu_config.cheat_mem = vec_mem.data();
		tu_config.cheat_mem_size = vec_mem.size();
		tu_config.texture_format = texture_format;
		tu_config.filter_mode = filter_mode;
		tu_config.bc1_decoder_mode = decoder_mode;
		tu_config.bc1_decoder_latency = sim_config.get_int("bc1-decoder-latency");
		tu_config.bc1_decoder_initiation_interval = sim_config.get_int("bc1-decoder-initiation-interval");
		tu_config.bc1_decoder_queue_capacity = sim_config.get_int("bc1-decoder-queue-capacity");

		tus.push_back(_new  Units::UnitTexture(tu_config));
		simulator.register_unit(tus.back());
		mem_list.push_back(tus.back());
		unit_table[(uint)ISA::RISCV::InstrType::CUSTOM3] = tus.back();

	#if TRAX_USE_RT_CORE
		rtc_config.num_clients = num_tps;
		rtc_config.node_base_addr = (paddr_t)kernel_args.nodes;
		rtc_config.tri_base_addr = (paddr_t)kernel_args.ft_blocks;
		rtc_config.cache = l1ds.back();
		rtc_config.cache_port = num_tps;
		rtc_config.cache_port_stride = num_tps / l1d_config.num_banks;

		rtcs.push_back(_new  UnitRTCore(rtc_config));
		simulator.register_unit(rtcs.back());
		mem_list.push_back(rtcs.back());
		unit_table[(uint)ISA::RISCV::InstrType::CUSTOM7] = rtcs.back();
	#endif

		unit_tables.emplace_back(unit_table);
		sfu_lists.emplace_back(sfu_list);
		mem_lists.emplace_back(mem_list);

		Units::UnitTP::Configuration tp_config;
		tp_config.tm_index = tm_index;
		tp_config.stack_size = stack_size;
		tp_config.cheat_memory = vec_mem.data();
		tp_config.unique_mems = &mem_lists.back();
		tp_config.unique_sfus = &sfu_lists.back();
		tp_config.num_threads = num_threads;
		for(uint tp_index = 0; tp_index < num_tps; ++tp_index)
		{
			tp_config.tp_index = tp_index;
			tp_config.unit_table = &unit_tables.back();
			tps.push_back(new Units::TRaX::UnitTP(tp_config));
			simulator.register_unit(tps.back());
		}

		simulator.new_unit_group();
	}

	printf("Starting TRaX\n");
	for(auto& tp : tps)
		tp->set_entry_point(elf.elf_header->e_entry.u64);

	//master logs
	UnitDRAM::Log dram_log;
	UnitL2Cache::Log l2_log;
	UnitL1Cache::Log l1d_log;
	Units::UnitTP::Log tp_log;

	UnitRTCore::Log rtc_log;
	Units::UnitTexture::Log tu_log;

	uint delta = sim_config.get_int("logging-interval");
	float delta_s = delta / core_clock;
	float delta_ns = delta_s * 1e9;
	float delta_dram_cycles = delta_s * dram_clock;
	float peak_dram_bandwidth = dram_clock / core_clock * num_partitions * 4 * 32 / 8;
	float peak_l2_bandwidth = num_partitions * l2_config.num_slices * MemoryRequest::MAX_SIZE;
	float peak_l1d_bandwidth = num_tms * l1d_config.num_banks * MemoryRequest::MAX_SIZE;

	//peak_dram_bandwidth = 32 * core_clock * num_partitions;
	//peak_l2_bandwidth = 32 * num_tms / 2;

	auto start = std::chrono::high_resolution_clock::now();
	simulator.execute(delta, [&]() -> void
	{
		UnitDRAM::Log dram_delta_log = delta_log(dram_log, drams);
		UnitL2Cache::Log l2_delta_log = delta_log(l2_log, l2s);
		UnitL1Cache::Log l1d_delta_log = delta_log(l1d_log, l1ds);
		UnitRTCore::Log rtc_delta_log = delta_log(rtc_log, rtcs);
		Units::UnitTexture::Log tu_delta_log = delta_log(tu_log, tus);

		double simulation_time = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::high_resolution_clock::now() - start).count() / 1000.0;

		printf("                            \n");
		printf("Cycle: %lld                 \n", simulator.current_cycle);
		printf("Units executing: %u\n", simulator.units_executing.load());
		size_t interval_live_threads = 0;
		for(const auto* tp : tps) interval_live_threads += tp->live_threads();
		printf("Live TP threads: %zu\n", interval_live_threads);
		printf("Threads Launched: %d        \n", atomic_regs.iregs[0]);
		printf("Simulation rate: %.2f KHz\n", simulator.current_cycle / simulation_time / 1000.0);
		printf("                            \n");
		printf("DRAM Read: %8.1f GB/s  (%.2f%%)\n", (float)dram_delta_log.bytes_read / delta_ns, 100.0f * dram_delta_log.bytes_read / delta / peak_dram_bandwidth);
		printf(" L2$ Read: %8.1f B/clk (%.2f%%)\n", (float)l2_delta_log.bytes_read / delta, 100.0f * l2_delta_log.bytes_read / delta / peak_l2_bandwidth);
		printf("L1d$ Read: %8.1f B/clk (%.2f%%)\n", (float)l1d_delta_log.bytes_read / delta, 100.0 * l1d_delta_log.bytes_read / delta / peak_l1d_bandwidth);
		printf("                            \n");
		printf(" L2$ Hit/Half/Miss: %3.1f%%/%3.1f%%/%3.1f%%\n", 100.0 * l2_delta_log.hits / l2_delta_log.get_total(), 100.0 * l2_delta_log.half_misses / l2_delta_log.get_total(), 100.0 * l2_delta_log.misses / l2_delta_log.get_total());
		printf("L1d$ Hit/Half/Miss: %3.1f%%/%3.1f%%/%3.1f%%\n", 100.0 * l1d_delta_log.hits / l1d_delta_log.get_total(), 100.0 * l1d_delta_log.half_misses / l1d_delta_log.get_total(), 100.0 * l1d_delta_log.misses / l1d_delta_log.get_total());
		printf("                            \n");
		printf(" L2$ Stalls: %0.2f%%\n", 100.0 * l2_delta_log.mshr_stalls / num_partitions / l2_config.num_slices / l2_config.num_banks / delta);
		printf("L1d$ Stalls: %0.2f%%\n", 100.0 * l1d_delta_log.mshr_stalls / num_tms / l1d_config.num_banks / delta);
		printf("                            \n");
		printf("L2$  Occ: %0.2f%%\n", 100.0 * l2_delta_log.get_total() / num_partitions / l2_config.num_slices / l2_config.num_banks / delta);
		printf("L1d$ Occ: %0.2f%%\n", 100.0 * l1d_delta_log.get_total() / num_tms / l1d_config.num_banks / delta);
		printf("                            \n");
		
		printf("TEXTURE_INTERVAL_BEGIN start=%llu end=%llu tail=0\n",
			static_cast<unsigned long long>(simulator.current_cycle - delta), static_cast<unsigned long long>(simulator.current_cycle));
		tu_delta_log.print(delta, tus.size());
		printf("TEXTURE_INTERVAL_END\n");
		if(MemoryTraffic::enabled)
		{
			printf("MEMORY_TRAFFIC_INTERVAL_BEGIN start=%llu end=%llu\n",
				static_cast<unsigned long long>(simulator.current_cycle-delta),static_cast<unsigned long long>(simulator.current_cycle));
			l1d_delta_log.traffic.print("L1"); l2_delta_log.traffic.print("L2"); dram_delta_log.traffic.print();
			printf("traffic.interval_reconciled=%s\n", l1d_delta_log.traffic.reconciles(l1d_delta_log.hits,l1d_delta_log.half_misses,l1d_delta_log.misses,l1d_delta_log.uncached_requests) &&
				l2_delta_log.traffic.reconciles(l2_delta_log.hits,l2_delta_log.half_misses,l2_delta_log.misses,l2_delta_log.uncached_requests) &&
				dram_delta_log.traffic.reconciles(dram_delta_log.loads,dram_delta_log.bytes_read,false) ? "yes" : "no");
			printf("MEMORY_TRAFFIC_INTERVAL_END\n");
		}
		
		if(!rtcs.empty())
		{
			printf("MRays/s: %.0f\n\n", rtc_delta_log.rays / delta_ns * 1000.0);
			rtc_delta_log.print(rtcs.size());
		}
	});

	auto stop = std::chrono::high_resolution_clock::now();

	print_header("Completion Diagnostics");
	const bool pending_work = simulator.has_pending_work();
	printf("Simulator pending work: %s\n", pending_work ? "yes" : "no");
	size_t live_threads = 0, halted_threads = 0;
	for(const auto* tp : tps)
	{
		live_threads += tp->live_threads();
		halted_threads += tp->halted_threads();
	}
	printf("TP threads: expected=%zu live=%zu halt_events=%zu\n", tps.size() * num_threads, live_threads, halted_threads);
	Units::UnitTexture::PendingWork texture_pending{};
	for(const auto* tu : tus)
	{
		const auto pending = tu->pending_work();
		texture_pending.requests += pending.requests;
		texture_pending.samples += pending.samples;
		texture_pending.queued_fills += pending.queued_fills;
		texture_pending.fills_in_flight += pending.fills_in_flight;
		texture_pending.bc1_jobs += pending.bc1_jobs;
		texture_pending.filter_entries += pending.filter_entries;
		texture_pending.returns += pending.returns;
	}
	printf("Texture pending: requests=%zu samples=%zu queued_fills=%zu fills_in_flight=%zu bc1_jobs=%zu filter_entries=%zu returns=%zu\n",
		texture_pending.requests, texture_pending.samples, texture_pending.queued_fills, texture_pending.fills_in_flight,
		texture_pending.bc1_jobs, texture_pending.filter_entries, texture_pending.returns);
	size_t l1_writes = 0, l2_writes = 0, dram_writes = 0, dram_reads = 0, stores = dram_log.stores;
	for(const auto* cache : l1ds) l1_writes += cache->pending_writes();
	for(const auto* cache : l2s) l2_writes += cache->pending_writes();
	for(const auto* dram : drams)
	{
		dram_writes += dram->pending_writes();
		dram_reads += dram->pending_reads();
		stores += dram->log.stores;
	}
	printf("Memory pending: l1_writes=%zu crossbar_writes=%zu l2_writes=%zu dram_writes=%zu dram_reads=%zu\n",
		l1_writes, xbar.pending_writes(), l2_writes, dram_writes, dram_reads);
	printf("DRAM stores accepted: %zu (backing memory updated at acceptance; Ramulator write-command retirement is not tracked)\n", stores);

	for(size_t addr = 0; addr < vec_mem.size(); addr += partition_stride)
		drams[xbar.get_partition(addr)]->direct_read(vec_mem.data() + addr, partition_stride, xbar.strip_partition_bits(addr));

	//if(serialize_l2)
	//	for(uint i = 0; i < num_partitions; ++i)
	//		l2s[i]->serialize("l2-p" + std::to_string(i) + ".bin");

	cycles_t frame_cycles = simulator.current_cycle;
	double frame_time = frame_cycles / core_clock;
	double frame_time_ns = frame_time * 1e9;
	double simulation_time = std::chrono::duration_cast<std::chrono::milliseconds>(stop - start).count() / 1000.0;

	tp_log.print_profile(vec_mem.data());

	float total_power = 0.0f;
	for(auto& dram : drams)
	{
		dram->print_stats(4, frame_cycles);
		total_power += dram->total_power();
	}
	print_header("DRAM");
	const auto dram_tail = delta_log(dram_log, drams);
	printf("DRAM Read: %.1f GB/s (%.2f%%)\n", (float)dram_log.bytes_read / frame_time_ns, 100.0f * dram_log.bytes_read / frame_cycles / peak_dram_bandwidth);
	dram_log.print(frame_cycles);

	print_header("L2$");
	const auto l2_tail = delta_log(l2_log, l2s);
	printf(" L2$ Read: %.1f B/clk (%.2f%%)\n", (float)l2_log.bytes_read / frame_cycles, 100.0f * l2_log.bytes_read / frame_cycles / peak_l2_bandwidth);
	l2_log.print(frame_cycles);
	total_power += l2_log.print_power(l2_power_config, frame_time);

	print_header("L1d$");
	const auto l1d_tail = delta_log(l1d_log, l1ds);
	printf("L1d$ Read: %.1f B/clk (%.2f%%)\n", (float)l1d_log.bytes_read / frame_cycles, 100.0 * l1d_log.bytes_read / frame_cycles / peak_l1d_bandwidth);
	l1d_log.print(frame_cycles);
	total_power += l1d_log.print_power(l1d_power_config, frame_time);

	const auto texture_tail = delta_log(tu_log, tus);
	if(delta && frame_cycles % delta)
	{
		const uint64_t tail_cycles = frame_cycles % delta;
		printf("TEXTURE_INTERVAL_BEGIN start=%llu end=%llu tail=1\n",
			static_cast<unsigned long long>(frame_cycles - tail_cycles), static_cast<unsigned long long>(frame_cycles));
		texture_tail.print(tail_cycles, tus.size());
		printf("TEXTURE_INTERVAL_END\n");
	}
	if(MemoryTraffic::enabled && delta && frame_cycles % delta)
	{
		printf("MEMORY_TRAFFIC_INTERVAL_BEGIN start=%llu end=%llu\n",
			static_cast<unsigned long long>(frame_cycles-frame_cycles%delta),static_cast<unsigned long long>(frame_cycles));
		l1d_tail.traffic.print("L1"); l2_tail.traffic.print("L2"); dram_tail.traffic.print();
		printf("traffic.interval_reconciled=%s\n", l1d_tail.traffic.reconciles(l1d_tail.hits,l1d_tail.half_misses,l1d_tail.misses,l1d_tail.uncached_requests) &&
			l2_tail.traffic.reconciles(l2_tail.hits,l2_tail.half_misses,l2_tail.misses,l2_tail.uncached_requests) &&
			dram_tail.traffic.reconciles(dram_tail.loads,dram_tail.bytes_read,false) ? "yes" : "no");
		printf("MEMORY_TRAFFIC_INTERVAL_END\n");
	}
	print_header("Texture Compression Summary");
	printf("TEXTURE_COMPRESSION_SUMMARY_BEGIN\n");
	printf("texture.format=%s texture.filter=%s decoder.mode=%s decoder.latency=%d decoder.initiation_interval=%d decoder.queue_capacity=%d\n",
		sim_config.get_string("texture-format").c_str(), texture_filter.c_str(), sim_config.get_string("bc1-decoder-mode").c_str(),
		sim_config.get_int("bc1-decoder-latency"), sim_config.get_int("bc1-decoder-initiation-interval"), sim_config.get_int("bc1-decoder-queue-capacity"));
	texture_storage.print();
	print_header("Texture Unit");
	tu_log.print(frame_cycles, tus.size());
	printf("memory.dram_read_bytes_all_clients=%llu memory.dram_written_bytes_all_clients=%llu\n",
		static_cast<unsigned long long>(dram_log.bytes_read), static_cast<unsigned long long>(dram_log.bytes_written));
	printf("memory.traffic_scope=texture_cache_requests_are_not_DRAM_traffic; DRAM_counts_include_all_clients\n");
	printf("traffic.enabled=%u\n", MemoryTraffic::enabled ? 1u : 0u);
	const bool traffic_balanced = !MemoryTraffic::enabled ||
		(l1d_log.traffic.reconciles(l1d_log.hits,l1d_log.half_misses,l1d_log.misses,l1d_log.uncached_requests) &&
		 l2_log.traffic.reconciles(l2_log.hits,l2_log.half_misses,l2_log.misses,l2_log.uncached_requests) &&
		 dram_log.traffic.reconciles(dram_log.loads,dram_log.bytes_read,true));
	if(MemoryTraffic::enabled)
	{
		printf("traffic.scope=architecture_totals cache_origin=initiator physical_origin=known_dependents_at_command_issue\n");
		printf("traffic.uploaded_texture_ranges=%zu\n", texture_storage.ranges.ranges.size());
		l1d_log.traffic.print("L1"); l2_log.traffic.print("L2"); dram_log.traffic.print();
		printf("traffic.reconciled=%s\n", traffic_balanced ? "yes" : "no");
	}
	const bool texture_accounting_balanced = tu_log.accounting_balanced() && tu_log.stats.unit_cycles == frame_cycles * tus.size();
	printf("texture.accounting_balanced=%s\n", texture_accounting_balanced ? "yes" : "no");
	printf("TEXTURE_COMPRESSION_SUMMARY_END\n");

	print_header("TP");
	delta_log(tp_log, tps);
	tp_log.print(tps.size());

	if(!rtcs.empty())
	{
		print_header("RT Core");
		delta_log(rtc_log, rtcs);
		rtc_log.print(rtcs.size());
	}

	float total_energy = total_power * frame_time;

	print_header("Performance Summary");
	printf("Cycles: %lld\n", simulator.current_cycle);
	printf("Clock rate: %.0f MHz\n", core_clock / 1'000'000.0);
	printf("Frame time: %.3g ms\n", frame_time * 1000.0);
	if(!rtcs.empty()) printf("MRays/s: %.0f\n", rtc_log.rays / frame_time / 1'000'000.0);
	else              printf("MRays/s: %.0f\n", kernel_args.framebuffer_size / frame_time / 1'000'000.0);

	print_header("Power Summary");
	printf("Energy: %.2f mJ\n", total_power * frame_time * 1000.0);
	printf("Power: %.2f W\n", total_power);
	if(!rtcs.empty()) printf("MRays/J: %.2f\n", rtc_log.rays / total_energy / 1'000'000.0);
	else              printf("MRays/J: %.2f\n", kernel_args.framebuffer_size / total_energy / 1'000'000.0);

	print_header("Simulation Summary");
	printf("Simulation rate: %.2f KHz\n", simulator.current_cycle / simulation_time / 1000.0);
	printf("Simulation time: %.0f s\n", simulation_time);
	printf("MSIPS: %.2f\n", simulator.current_cycle * tps.size() / simulation_time / 1'000'000.0);

	// The current TRaX color kernel writes alpha=255 for hits and misses alike.
	// Texture alpha (including BC1 transparency) is never framebuffer alpha.
	size_t written_pixels = 0;
	const uint8_t* framebuffer = vec_mem.data() + reinterpret_cast<size_t>(kernel_args.framebuffer);
	for(size_t i = 0; i < kernel_args.framebuffer_size; ++i)
		written_pixels += framebuffer[4 * i + 3] == 255;
	printf("Framebuffer completeness: expected=%u written=%zu unwritten=%zu\n", kernel_args.framebuffer_size,
		written_pixels, kernel_args.framebuffer_size - written_pixels);
	const bool complete = written_pixels == kernel_args.framebuffer_size && !pending_work && live_threads == 0 &&
		halted_threads == tps.size() * num_threads && texture_accounting_balanced && traffic_balanced;
	if(!complete) fprintf(stderr, "Error: simulation, framebuffer, or texture accounting is incomplete; see completion diagnostics and Texture Compression Summary.\n");

	stbi_flip_vertically_on_write(true);
	const bool png_written = stbi_write_png("arches-new_sanmiguelBC1_timed_1L4Int.png", (int)kernel_args.framebuffer_width, (int)kernel_args.framebuffer_height, 4, framebuffer, 0) != 0;
	if(!png_written) fprintf(stderr, "Error: could not export arches-new_sanmiguelBC1_timed_1L4Int.png.\n");

	for(auto& tp : tps) delete tp;
	for(auto& sfu : sfus) delete sfu;
	for(auto& l1d : l1ds) delete l1d;
	for(auto& thread_scheduler : thread_schedulers) delete thread_scheduler;
	for(auto& tu : tus) delete tu;
	for(auto& rtc : rtcs) delete rtc;
	for(auto& l2 : l2s) delete l2;
	for(auto& dram : drams) delete dram;
	return complete && png_written;
}}}

int main(int argc, char* argv[])
{
	try
	{
	test_bc1_solid_color();
	Arches::set_full_exe_name(argv[0]);
	Arches::SimulationConfig sim_config;
	sim_config.set_param("config-dir", Arches::get_default_config_dir());
	sim_config.set_param("kernel-path", Arches::get_default_kernel_path());
	sim_config.set_param("texture-filter", "linear");
	sim_config.parse(argc, argv);

	return Arches::TRaX::run_sim_trax(sim_config) ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	catch(const std::exception& error)
	{
		fprintf(stderr, "Error: %s\n", error.what());
		return EXIT_FAILURE;
	}
}
