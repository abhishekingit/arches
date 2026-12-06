#pragma once
#include "vec3.hpp"
#include <cstdint>
#include <cstddef>
#include <cmath>

#ifndef __riscv
#include "stbi/stb_image.h"
#include "stbi/stb_image_write.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <stdexcept>
#include <new>
#endif

[[noreturn]] inline void texture_error(const char* message)
{
#ifndef __riscv
	throw std::runtime_error(message);
#else
	__builtin_trap();
#endif
}

enum class TextureFormat : uint32_t
{
	RGBA8 = 0,
	BC1 = 1,
};

#ifndef __riscv
inline void require_rgba8_texture_format(TextureFormat format)
{
	if(format == TextureFormat::RGBA8) return;
	if(format == TextureFormat::BC1)
		texture_error("This host texture path requires RGBA8; BC1 data must be sampled through UnitTexture.");
	texture_error("Unsupported texture format.");
}
#endif

// Shared, non-owning texture metadata for the 64-bit host and TRaX kernel ABI.
// Only this view, never Texture2D's host ownership state, is uploaded.
struct Texture2DMetadata
{
	union Texel
	{
		uint8_t channel[4];
		uint32_t raw;
	};

	int32_t width{0};
	int32_t height{0};
	int32_t comp{0};
	TextureFormat format{TextureFormat::RGBA8};
	// Host texel pointer in native views; simulated data address in uploaded views.
	// RGBA8: rectangular Morton order, padded to power-of-two storage dimensions.
	// Logical width/height never include padding. No extra ABI fields are needed.
	// BC1: row-major 4x4 blocks, eight bytes each.
	// BC1 grid: blocks_x = (width + 3) / 4, blocks_y = (height + 3) / 4.
	// Block (bx, by) is at byte offset 8 * (by * blocks_x + bx) from this base;
	// never use RGBA8 Texel pointer arithmetic on a BC1 data address.
	Texel* texels{nullptr};

	bool valid_dimensions() const
	{
		// The Morton index has 16 bits per axis (32 bits in total).
		return width > 0 && height > 0 && width <= 65536 && height <= 65536;
	}

	bool valid() const
	{
		return texels && valid_dimensions() && (format == TextureFormat::RGBA8 || format == TextureFormat::BC1);
	}

	void require_valid() const
	{
		if(!valid()) texture_error("Invalid texture: require non-null data, dimensions 1..65536, and RGBA8 or BC1 storage.");
	}

	static uint32_t padded_extent(uint32_t logical)
	{
		if(!logical || logical > 65536) texture_error("Texture storage extent must be in 1..65536.");
		uint32_t extent = 1;
		while(extent < logical) extent <<= 1;
		return extent;
	}

	uint64_t storage_texel_count() const
	{
		if(!valid_dimensions()) texture_error("Invalid texture dimensions: each axis must be in 1..65536.");
		return uint64_t(padded_extent(width)) * padded_extent(height);
	}

	uint64_t storage_bytes() const
	{
		if(!valid_dimensions()) texture_error("Invalid texture dimensions: each axis must be in 1..65536.");
		if(format == TextureFormat::RGBA8) return storage_texel_count() * sizeof(Texel);
		if(format == TextureFormat::BC1) return uint64_t((width + 3) / 4) * ((height + 3) / 4) * 8;
		texture_error("Unsupported texture storage format.");
	}
};

static_assert(sizeof(Texture2DMetadata) == 24 && offsetof(Texture2DMetadata, texels) == 16,
	"Texture metadata must preserve the 64-bit TRaX kernel ABI.");

class Texture2D : public Texture2DMetadata
{
private:
	// allows Arches to shallow copy textures
	// not to be used by kernels!!!
	int32_t *pRefCount;

public:
	Texture2D() : pRefCount(nullptr) {};
	// A borrowed metadata view does not acquire or release host texel storage.
	explicit Texture2D(const Texture2DMetadata& metadata) : Texture2DMetadata(metadata), pRefCount(nullptr) {}
#ifndef __riscv
	Texture2D(std::string filename, TextureFormat texture_format = TextureFormat::RGBA8) : Texture2D()
	{
		require_rgba8_texture_format(texture_format);
		format = texture_format;
		printf("Loading: %s\r", filename.c_str());
		stbi_set_flip_vertically_on_load(true);

		int source_channels = 0;
		stbi_uc* data = stbi_load(filename.c_str(), &width, &height, &source_channels, 4);
		if(!data)
		{
			const char* reason = stbi_failure_reason();
			throw std::runtime_error("Cannot load texture '" + filename + "': " + (reason ? reason : "unreadable or unsupported image"));
		}
		comp = 4; // stbi expands gray/gray-alpha/RGB/RGBA, with missing alpha=255.
		try
		{
			const uint64_t count = storage_texel_count();
			texels = static_cast<Texel*>(malloc(count * sizeof(Texel)));
			if(!texels) throw std::runtime_error("Cannot allocate padded RGBA8 storage for texture '" + filename + "'.");
			// Padding is initialized too, even though UV addressing uses logical dimensions.
			for(uint64_t i = 0; i < count; ++i) texels[i].raw = 0xff000000;
			for(uint32_t j = 0; j < height; ++j)
				for(uint32_t i = 0; i < width; ++i)
					for(uint32_t k = 0; k < 4; ++k)
						get_texel_addr(rtm::uvec2(i, j))->channel[k] = data[(size_t(j) * width + i) * 4 + k];

			pRefCount = (int32_t *)malloc(sizeof(int32_t));
			if(!pRefCount) throw std::bad_alloc();
			*pRefCount = 1;  // acquired first time by direct assignment
			
			printf("Loaded: %s \n", filename.c_str());
		}
		catch(...)
		{
			stbi_image_free(data);
			free(texels);
			free(pRefCount);
			texels = nullptr;
			pRefCount = nullptr;
			throw;
		}
		stbi_image_free(data);
	}

	Texture2D(const Texture2D& other) : Texture2DMetadata(other)
    {
		other.acquire();
		texels = other.texels;
		pRefCount = other.pRefCount;
    }

	Texture2D& operator=(const Texture2D& other) 
    {
        if (this == &other)
			return *this;
		
		// copy other members
		width = other.width;
        height = other.height;
        comp = other.comp;
		format = other.format;

		// following order is safer than 'first release, then acquire'
		other.acquire();       // prebook ownership of new resource
		release();             // release ownership of current resource
		texels = other.texels; // acquire ownership of new resource
		pRefCount = other.pRefCount;
        return *this;
    }

	~Texture2D()
	{
		release();
	}
#endif

	rtm::vec4 sample(const rtm::vec2& uv) const
	{
		return read_nearest(uv);
	}

	// Preserve float multiply/add rounding for existing finite coordinates.
	// Floor and repeat are defined for negative UVs. Beyond the old unsigned
	// coordinate range, double avoids overflow and lost modulo bits.
	static double axis_position(float uv, uint32_t extent, float offset = 0)
	{
		//if(!std::isfinite(uv) || !std::isfinite(offset)) texture_error("Texture UVs must be finite.");
		if (!std::isfinite(uv) || !std::isfinite(offset))
		{
#ifndef __riscv
			std::fprintf(stderr,
				"Invalid texture coordinate: uv=%g offset=%g extent=%u\n",
				double(uv), double(offset), unsigned(extent));
#endif
			texture_error("Texture UVs must be finite.");
		}
		const float position = uv * float(extent) + offset;
		return std::isfinite(position) && std::abs(double(position)) < 4294967296.0
			? double(position) : double(uv) * extent + offset;
	}

	rtm::uvec2 get_iuv(const rtm::vec2& uv, const rtm::vec2& offset = rtm::vec2(0.0f)) const
	{
		if(!valid_dimensions()) texture_error("Cannot address a texture with invalid dimensions.");
		auto repeat = [](double position, uint32_t extent)
		{
			double coordinate = std::fmod(std::floor(position), double(extent));
			if(coordinate < 0) coordinate += extent;
			return static_cast<uint32_t>(coordinate);
		};
		return rtm::uvec2(repeat(axis_position(uv[0], width, offset[0]), width),
			repeat(axis_position(uv[1], height, offset[1]), height));
	}

	rtm::vec2 get_fract_uv(const rtm::vec2& uv) const
	{
		if(!valid_dimensions()) texture_error("Cannot address a texture with invalid dimensions.");
		const double x = axis_position(uv[0], width), y = axis_position(uv[1], height);
		return rtm::vec2(float(x - std::floor(x)), float(y - std::floor(y)));
	}

	uint32_t texel_index(const rtm::uvec2& iuv) const
	{
		require_valid();
		if(format != TextureFormat::RGBA8)
		{
		#ifndef __riscv
			require_rgba8_texture_format(format);
		#else
			__builtin_trap();
		#endif
		}
		const uint32_t x = iuv[0] % width, y = iuv[1] % height;
		// Interleave the shared low bits, then append the longer axis' high bits.
		// For equal padded extents this is exactly the original square Morton index.
		const uint32_t short_extent = padded_extent(width < height ? width : height);
		uint32_t bits = 0;
		for(uint32_t extent = short_extent; extent > 1; extent >>= 1) ++bits;
		const uint32_t low_mask = short_extent - 1;
		auto spread = [](uint32_t v)
		{
			static const uint32_t B[] = {0x55555555, 0x33333333, 0x0F0F0F0F, 0x00FF00FF};
			static const uint32_t S[] = {1, 2, 4, 8};
			v = (v | (v << S[3])) & B[3];
			v = (v | (v << S[2])) & B[2];
			v = (v | (v << S[1])) & B[1];
			return (v | (v << S[0])) & B[0];
		};
		const uint32_t low = spread(x & low_mask) | (spread(y & low_mask) << 1);
		// Shift in 64 bits: a 65536-square texture uses all 32 low index bits.
		const uint64_t high = uint64_t((width > height ? x : y) >> bits) << (2 * bits);
		return static_cast<uint32_t>(high | low);
	}

	Texel* get_texel_addr(const rtm::uvec2& iuv) const
	{
		return texels + texel_index(iuv);
	}

	static rtm::vec4 decode_texel(const Texel& texel)
	{
		return rtm::vec4(texel.channel[0], texel.channel[1], texel.channel[2], texel.channel[3]) * (1.0f / 255.0f);
	}

	rtm::vec4 read_nearest(const rtm::vec2& uv, rtm::vec2 offset = rtm::vec2(0.0f)) const
	{
		require_valid();
		rtm::uvec2 iuv = get_iuv(uv, offset);
		Texel* texel = get_texel_addr(iuv);
		return decode_texel(*texel);
	}

#ifndef __riscv
private:
	void acquire(void) const
	{
		if (!pRefCount)
			return;
		
		(*pRefCount)++;
	}
	
	void release(void)
	{
		if (!pRefCount)
			return;
		
		(*pRefCount)--;
		if((*pRefCount) <= 0)
		{
			if(texels)
				free(texels);
			texels = nullptr;

			free(pRefCount);
			pRefCount = nullptr;
		}
	}
#endif
};

