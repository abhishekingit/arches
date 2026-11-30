#pragma once

#include "stdafx.hpp"
#include "rtm/rtm.hpp"


struct BC1Block {
	uint16_t color0;
	uint16_t color1;
	uint32_t selectors;
};

static_assert(sizeof(BC1Block) == 8, "BC1Block size must be 8 bytes");

struct BC1Texture {
	uint32_t width{0};
	uint32_t height{0};
	uint32_t blocks_x{0};
	uint32_t blocks_y{0};

	std::vector<BC1Block> blocks;
};

// Opaque RGB only: source alpha is ignored; decoded alpha is always one.
// Partial edge blocks replicate the last logical texel on each axis.
BC1Block encode_bc1_block(const rtm::vec4 texels[16]);
rtm::vec4 decode_bc1_texel(const BC1Block& block, uint texel_index);

BC1Texture encode_bc1_texture(const Texture2D& texture);
rtm::vec4 decode_bc1_texture_texel(const BC1Texture& bc1_texture, uint32_t x, uint32_t y);


void test_bc1_solid_color();
struct BC1Quality
{
	uint64_t texels{0};
	double rgb_squared_error_sum{0};
	double rgb_sse_per_texel() const { return texels ? rgb_squared_error_sum / texels : 0; }
	double rgb_mse_per_channel() const { return texels ? rgb_squared_error_sum / (3.0 * texels) : 0; }
};

BC1Quality test_bc1_texture(const Texture2D& texture);
