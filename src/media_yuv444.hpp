/*
 *
 *  Attract-Mode Plus frontend
 *  Copyright (C) 2026 Radek Dutkiewicz
 *
 *  This file is part of Attract-Mode Plus
 *
 *  Attract-Mode Plus is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  Attract-Mode Plus is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with Attract-Mode Plus.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#ifndef FE_MEDIA_YUV444_HPP
#define FE_MEDIA_YUV444_HPP

#if defined( __aarch64__ ) && defined( __ARM_NEON )
#include <arm_neon.h>
#include <algorithm>
#include <cstdint>
#include <cstddef>

// Native-resolution, 8-bit, limited-range BT.601 to RGBA.
// Use 13-bit fixed-point coefficients, preserving all three full-size planes.
static inline void fe_yuv444_to_rgba_neon( const std::uint8_t *const data[3],
	const int strides[3], std::uint8_t *dst, int width, int height )
{
	constexpr int y_coeff = 9539;
	constexpr int vr_coeff = 13075;
	constexpr int ug_coeff = -3209;
	constexpr int vg_coeff = -6660;
	constexpr int ub_coeff = 16525;
	const int16x8_t y_offset = vdupq_n_s16( 16 );
	const int16x8_t uv_offset = vdupq_n_s16( 128 );
	const uint8x8_t alpha = vdup_n_u8( 255 );
	for ( int row=0; row<height; row++ )
	{
		const std::uint8_t *y = data[0] + static_cast<std::ptrdiff_t>( row ) * strides[0];
		const std::uint8_t *u = data[1] + static_cast<std::ptrdiff_t>( row ) * strides[1];
		const std::uint8_t *v = data[2] + static_cast<std::ptrdiff_t>( row ) * strides[2];
		int x = 0;
		for ( ; x + 8 <= width; x+=8 )
		{
			int16x8_t yy = vsubq_s16( vreinterpretq_s16_u16( vmovl_u8( vld1_u8( y+x ) ) ), y_offset );
			int16x8_t uu = vsubq_s16( vreinterpretq_s16_u16( vmovl_u8( vld1_u8( u+x ) ) ), uv_offset );
			int16x8_t vv = vsubq_s16( vreinterpretq_s16_u16( vmovl_u8( vld1_u8( v+x ) ) ), uv_offset );
			int32x4_t lo = vmull_n_s16( vget_low_s16( yy ), y_coeff );
			int32x4_t hi = vmull_high_n_s16( yy, y_coeff );
			int16x8_t red = vcombine_s16(
				vqrshrn_n_s32( vmlal_n_s16( lo, vget_low_s16( vv ), vr_coeff ), 13 ),
				vqrshrn_n_s32( vmlal_high_n_s16( hi, vv, vr_coeff ), 13 ) );
			int16x8_t green = vcombine_s16(
				vqrshrn_n_s32( vmlal_n_s16( vmlal_n_s16( lo, vget_low_s16( uu ), ug_coeff ), vget_low_s16( vv ), vg_coeff ), 13 ),
				vqrshrn_n_s32( vmlal_high_n_s16( vmlal_high_n_s16( hi, uu, ug_coeff ), vv, vg_coeff ), 13 ) );
			int16x8_t blue = vcombine_s16(
				vqrshrn_n_s32( vmlal_n_s16( lo, vget_low_s16( uu ), ub_coeff ), 13 ),
				vqrshrn_n_s32( vmlal_high_n_s16( hi, uu, ub_coeff ), 13 ) );
			uint8x8x4_t rgba = { vqmovun_s16( red ), vqmovun_s16( green ), vqmovun_s16( blue ), alpha };
			vst4_u8( dst, rgba );
			dst += 32;
		}
		// Handle the final 1-7 pixels without accessing row padding.
		for ( ; x<width; x++ )
		{
			int yy = ( y[x] - 16 ) * y_coeff;
			int uu = u[x] - 128;
			int vv = v[x] - 128;
			dst[0] = std::clamp( ( yy + vr_coeff * vv + 4096 ) >> 13, 0, 255 );
			dst[1] = std::clamp( ( yy + ug_coeff * uu + vg_coeff * vv + 4096 ) >> 13, 0, 255 );
			dst[2] = std::clamp( ( yy + ub_coeff * uu + 4096 ) >> 13, 0, 255 );
			dst[3] = 255;
			dst += 4;
		}
	}
}
#endif
#endif
