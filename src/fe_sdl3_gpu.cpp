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

#include "fe_sdl3_gpu.hpp"
#include "fe_glslang.hpp"
#include "fe_resource_cache.hpp"
#include "fe_image.hpp"
#include "fe_font.hpp"
#include "media.hpp"
#include "fe_shader.hpp"
#include "fe_blend.hpp"
#include "fe_settings.hpp"
#include "fe_util.hpp"
#include "fe_base.hpp"
#include "image_loader.hpp"
#include <SDL3_image/SDL_image.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <cstring>
#include <fstream>
#include <limits>
#include <regex>
#include <sstream>
#include <utility>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace
{
	enum CompositorFlags
	{
		CompositorEnabled = 1 << 0,
		CompositorSharedMask = 1 << 1,
		CompositorAffineCoverage = 1 << 2,
		CompositorAffineSource = 1 << 3,
		CompositorPremultiplied = 1 << 4,
		CompositorHasOverlay = 1 << 9,
		CompositorAffineOverlayColor = 1 << 10,
		CompositorAffineOverlayCoverage = 1 << 11,
		CompositorSeparateOverlayMask = 1 << 12,
		CompositorSharedColorMapping = 1 << 13,
		CompositorOpaqueSource = 1 << 14,
		CompositorOverlayLetterboxX = 1 << 15,
		CompositorOverlayLetterboxY = 1 << 16,
		CompositorOpaqueMaskCenter = 1 << 17,
		CompositorSkipMaskSample = 1 << 18,
		CompositorVertexMapping = 1 << 19,
		CompositorFullyCoveredCenter = 1 << 20,
		CompositorOpaqueOverlayImage = 1 << 21,
		CompositorFullyOpaqueOverlay = 1 << 22
	};

	// Bits 5Ă˘â‚¬â€ś8 contain the coverage mode; the remaining bits are compositor flags.
	constexpr int CompositorCoverageShift = 5;
	constexpr int CompositorCoverageMask = FeRenderCoverageLetterboxX | FeRenderCoverageLetterboxY |
		FeRenderCoverageSharedAlphaEdge | FeRenderCoverageImageRect;

	SDL_GPUShader *create_mipmap_shader( SDL_GPUDevice *device, const std::string &source, FeGlslStage stage )
	{
		std::vector<std::uint8_t> code;
		std::string diagnostics;
		if ( !fe_glslang_compile_to_spirv( "surface-mipmap", source, stage, code, diagnostics ) )
		{
			FeLog() << "SDL: surface mipmap shader failed: " << diagnostics << std::endl;
			return nullptr;
		}

		SDL_GPUShaderCreateInfo info = {};
		info.code = code.data();
		info.code_size = code.size();
		info.entrypoint = "main";
		info.format = SDL_GPU_SHADERFORMAT_SPIRV;
		info.stage = stage == FeGlslStage::Vertex ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT;
		info.num_samplers = stage == FeGlslStage::Fragment ? 1 : 0;
		SDL_GPUShader *shader = SDL_CreateGPUShader( device, &info );
		if ( !shader )
			FeLog() << "SDL: surface mipmap shader creation failed: " << SDL_GetError() << std::endl;
		return shader;
	}

	SDL_GPUGraphicsPipeline *create_mipmap_pipeline( SDL_GPUDevice *device )
	{
		if ( !SDL_GetBooleanProperty( SDL_GetGPUDeviceProperties( device ), "amp.vulkan.sample_previous_render_mip", false ) )
			return nullptr;

		std::string vertex_source = R"(#version 450
void main()
{
	vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
	gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";
		std::string fragment_source = R"(#version 450
layout(set = 2, binding = 0) uniform sampler2D src;
layout(location = 0) out vec4 color;

void main()
{
	ivec2 at = ivec2(gl_FragCoord.xy);
	ivec2 n = textureSize(src, 0);
	ivec2 d = max(n / 2, ivec2(1));
	// For n = 2d + 1 the three texels have weights (d-i, d, i+1) / n.
	// Two weighted bilinear samples reproduce their area average.
	vec2 inv = 1.0 / vec2(n);
	vec2 center = vec2(2 * at + 1);
	bvec2 odd = greaterThan(n, 2 * d);
	vec2 uv = mix((vec2(at) + 0.5) / vec2(d), (center + (center + 0.5) * inv) * inv, odd);
	vec2 delta = 0.5 * (1.0 + inv) * inv;
	if (odd.x && odd.y)
	{
		vec2 b = vec2(delta.x, -delta.y);
		color = (textureLod(src, uv - delta, 0.0) + textureLod(src, uv + delta, 0.0) +
			textureLod(src, uv - b, 0.0) + textureLod(src, uv + b, 0.0)) * 0.25;
	}
	else
	{
		vec2 b = odd.x ? vec2(delta.x, 0.0) : vec2(0.0, delta.y);
		color = (textureLod(src, uv - b, 0.0) + textureLod(src, uv + b, 0.0)) * 0.5;
	}
}
)";
		SDL_GPUShader *vertex_shader = create_mipmap_shader( device, vertex_source, FeGlslStage::Vertex );
		if ( !vertex_shader ) return nullptr;

		SDL_GPUShader *fragment_shader = create_mipmap_shader( device, fragment_source, FeGlslStage::Fragment );
		if ( !fragment_shader )
		{
			SDL_ReleaseGPUShader( device, vertex_shader );
			return nullptr;
		}

		SDL_GPUColorTargetDescription target = {};
		target.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

		SDL_GPUGraphicsPipelineCreateInfo info = {};
		info.vertex_shader = vertex_shader;
		info.fragment_shader = fragment_shader;
		info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
		info.rasterizer_state.enable_depth_clip = true;
		info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
		info.target_info.num_color_targets = 1;
		info.target_info.color_target_descriptions = &target;
		info.props = SDL_CreateProperties();

		SDL_GPUGraphicsPipeline *pipeline = nullptr;
		if ( info.props && SDL_SetBooleanProperty( info.props, "amp.vulkan.sample_previous_render_mip", true ) )
			pipeline = SDL_CreateGPUGraphicsPipeline( device, &info );
		SDL_DestroyProperties( info.props );
		SDL_ReleaseGPUShader( device, vertex_shader );
		SDL_ReleaseGPUShader( device, fragment_shader );
		if ( !pipeline )
			FeLog() << "SDL: surface mipmap pipeline failed: " << SDL_GetError() << std::endl;
		return pipeline;
	}

	void generate_surface_mipmaps( SDL_GPUCommandBuffer *command, SDL_GPUGraphicsPipeline *pipeline,
		SDL_GPUSampler *sampler, SDL_GPUTexture *texture, Uint32 width, Uint32 height )
	{
		if ( width <= 1 && height <= 1 ) return;

		if ( !pipeline || !sampler || ( ( width & ( width - 1 )) == 0 && ( height & ( height - 1 )) == 0 ))
		{
			SDL_GenerateMipmapsForGPUTexture( command, texture );
			return;
		}

		SDL_GPUTextureSamplerBinding src = { texture, sampler };
		SDL_GPUColorTargetInfo dst = {};
		dst.texture = texture;
		dst.load_op = SDL_GPU_LOADOP_DONT_CARE;
		dst.store_op = SDL_GPU_STOREOP_STORE;

		while ( width > 1 || height > 1 )
		{
			Uint32 next_width = std::max( 1u, width / 2 );
			Uint32 next_height = std::max( 1u, height / 2 );
			dst.mip_level++;

			if (( width > 1 && width % 2 ) || ( height > 1 && height % 2 ))
			{
				SDL_GPURenderPass *pass = SDL_BeginGPURenderPass( command, &dst, 1, nullptr );
				SDL_BindGPUGraphicsPipeline( pass, pipeline );
				SDL_BindGPUFragmentSamplers( pass, 0, &src, 1 );
				SDL_DrawGPUPrimitives( pass, 3, 1, 0, 0 );
				SDL_EndGPURenderPass( pass );
			}
			else
			{
				SDL_GPUBlitInfo blit = {};
				blit.source.texture = texture;
				blit.source.mip_level = dst.mip_level - 1;
				blit.source.w = width;
				blit.source.h = height;
				blit.destination.texture = texture;
				blit.destination.mip_level = dst.mip_level;
				blit.destination.w = next_width;
				blit.destination.h = next_height;
				blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
				blit.filter = SDL_GPU_FILTER_LINEAR;
				SDL_BlitGPUTexture( command, &blit );
			}
			width = next_width;
			height = next_height;
		}
	}
}

namespace
{
	const int FE_MAX_CUSTOM_SHADER_UNIFORMS = 32;
	const float FE_FONT_LOD_BIAS = -0.50f;

	bool save_rgba_png( const std::string &filename, int width, int height, const std::uint8_t *pixels )
	{
		if ( width <= 0 || height <= 0 || !pixels )
			return false;

		SDL_Surface *surface = SDL_CreateSurfaceFrom(
			width,
			height,
			SDL_PIXELFORMAT_RGBA32,
			const_cast<std::uint8_t *>( pixels ),
			width * 4 );
		if ( !surface )
			return false;

		const bool result = IMG_SavePNG( surface, filename.c_str() );
		SDL_DestroySurface( surface );
		return result;
	}

	struct ParsedCustomUniform
	{
		std::string type;
		std::string name;
		std::string default_value;
		bool sampler;
	};

	struct ParsedCustomVarying
	{
		std::string type;
		std::string name;
	};

	struct ShaderReplacement
	{
		std::string from;
		std::string to;
	};

	void replace_shader_text( std::string &value, const std::vector<ShaderReplacement> &replacements )
	{
		std::vector<std::size_t> positions;
		positions.reserve( replacements.size() );
		for ( const ShaderReplacement &replacement : replacements )
			positions.push_back( replacement.from.empty() ? std::string::npos : value.find( replacement.from ) );

		std::string result;
		std::size_t start = 0;
		while ( true )
		{
			auto next = std::min_element( positions.begin(), positions.end() );
			if ( next == positions.end() || *next == std::string::npos ) break;
			if ( result.empty() ) result.reserve( value.size() );
			std::size_t index = next - positions.begin();
			result.append( value, start, *next - start );
			result += replacements[index].to;
			start = *next + replacements[index].from.size();
			for ( std::size_t i = 0; i < positions.size(); ++i )
				if ( positions[i] < start ) positions[i] = value.find( replacements[i].from, start );
		}
		if ( start == 0 ) return;
		result.append( value, start, std::string::npos );
		value.swap( result );
	}

	void add_legacy_texcoords( std::vector<ShaderReplacement> &replacements, const std::string &prefix, const std::string &suffix = "" )
	{
		for ( int i = 0; i < 8; ++i )
		{
			std::string index = std::to_string( i );
			replacements.push_back( { "gl_TexCoord[" + index + "]", prefix + index + suffix } );
		}
	}

	std::string get_shader_identifier( const std::string &source, std::string name )
	{
		while ( source.find( name ) != std::string::npos )
			name += "_";
		return name;
	}

	const std::string &coverage_mode_defines()
	{
		static const std::string source =
			"#define fe_coverage_FeRenderCoverageLetterboxX " + std::to_string( FeRenderCoverageLetterboxX ) + "\n" +
			"#define fe_coverage_FeRenderCoverageLetterboxY " + std::to_string( FeRenderCoverageLetterboxY ) + "\n" +
			"#define fe_coverage_FeRenderCoverageLetterboxAxes " + std::to_string( FeRenderCoverageLetterboxAxes ) + "\n" +
			"#define fe_coverage_FeRenderCoverageSharedAlphaEdge " + std::to_string( FeRenderCoverageSharedAlphaEdge ) + "\n" +
			"#define fe_coverage_FeRenderCoverageImageRect " + std::to_string( FeRenderCoverageImageRect ) + "\n";
		return source;
	}

	const std::string &compositor_flag_defines()
	{
		static const std::string source =
			"\n#define NAME_CompositorSharedMask " + std::to_string( CompositorSharedMask ) + "\n" +
			"#define NAME_CompositorAffineCoverage " + std::to_string( CompositorAffineCoverage ) + "\n" +
			"#define NAME_CompositorAffineSource " + std::to_string( CompositorAffineSource ) + "\n" +
			"#define NAME_CompositorPremultiplied " + std::to_string( CompositorPremultiplied ) + "\n" +
			"#define NAME_CompositorHasOverlay " + std::to_string( CompositorHasOverlay ) + "\n" +
			"#define NAME_CompositorAffineOverlayColor " + std::to_string( CompositorAffineOverlayColor ) + "\n" +
			"#define NAME_CompositorAffineOverlayCoverage " + std::to_string( CompositorAffineOverlayCoverage ) + "\n" +
			"#define NAME_CompositorSeparateOverlayMask " + std::to_string( CompositorSeparateOverlayMask ) + "\n" +
			"#define NAME_CompositorSharedColorMapping " + std::to_string( CompositorSharedColorMapping ) + "\n" +
			"#define NAME_CompositorOpaqueSource " + std::to_string( CompositorOpaqueSource ) + "\n" +
			"#define NAME_CompositorOverlayLetterboxX " + std::to_string( CompositorOverlayLetterboxX ) + "\n" +
			"#define NAME_CompositorOverlayLetterboxY " + std::to_string( CompositorOverlayLetterboxY ) + "\n" +
			"#define NAME_CompositorOpaqueMaskCenter " + std::to_string( CompositorOpaqueMaskCenter ) + "\n" +
			"#define NAME_CompositorSkipMaskSample " + std::to_string( CompositorSkipMaskSample ) + "\n" +
			"#define NAME_CompositorVertexMapping " + std::to_string( CompositorVertexMapping ) + "\n" +
			"#define NAME_CompositorFullyCoveredCenter " + std::to_string( CompositorFullyCoveredCenter ) + "\n" +
			"#define NAME_CompositorOpaqueOverlayImage " + std::to_string( CompositorOpaqueOverlayImage ) + "\n" +
			"#define NAME_CompositorFullyOpaqueOverlay " + std::to_string( CompositorFullyOpaqueOverlay ) + "\n" +
			"#define NAME_CompositorCoverageShift " + std::to_string( CompositorCoverageShift ) + "\n" +
			"#define NAME_CompositorCoverageMask " + std::to_string( CompositorCoverageMask ) + "\n";
		return source;
	}

	std::string build_alpha_coverage_helpers( bool fast = false )
	{
		std::string source = coverage_mode_defines() + R"(
struct fe_coverage_Plane { vec4 row0; vec4 row1; vec4 row2; vec4 source_border; vec4 dest_border; };
layout(set = 3, binding = 2, std140) uniform fe_coverage_Uniforms
{
	vec4 control;
	vec4 masks;
	fe_coverage_Plane planes[4]; vec4 source_color; fe_coverage_Plane color_plane; vec4 color_u; vec4 color_v;
} fe_coverage;
float fe_coverage_slice(float p, float first, float last, float src_first, float src_last)
{
	// A collapsed border has no coverage outside the quad.
	if (p < 0.0 && first == 0.0 && src_first > 0.0) return -1.0;
	if (p >= 1.0 && last == 0.0 && src_last > 0.0) return 2.0;
	if (p < first && first > 0.0) return p * src_first / first;
	if (p > 1.0 - last && last > 0.0) return 1.0 - (1.0 - p) * src_last / last;
	return first + last < 1.0 ? src_first + (p - first) * (1.0 - src_first - src_last) / (1.0 - first - last) : src_first;
}
vec2 fe_coverage_local(vec2 pixel, int index)
{
	fe_coverage_Plane plane = fe_coverage.planes[index];
	vec3 p = vec3(pixel, 1.0);
	precise vec3 q = vec3(dot(plane.row0.xyz, p), dot(plane.row1.xyz, p), dot(plane.row2.xyz, p));
	return q.xy / q.z;
}
vec2 fe_coverage_uv(vec2 local, int index)
{
	fe_coverage_Plane plane = fe_coverage.planes[index];
	vec4 src = plane.source_border, dst = plane.dest_border;
	return vec2(fe_coverage_slice(local.x, dst.x, dst.z, src.x, src.z), fe_coverage_slice(local.y, dst.y, dst.w, src.y, src.w));
}
vec4 fe_coverage_texel(sampler2D image, ivec2 p, bool edge)
{
	ivec2 size = textureSize(image, 0);
	vec4 value = texelFetch(image, clamp(p, ivec2(0), size - 1), 0);
	if (!edge && (any(lessThan(p, ivec2(0))) || any(greaterThanEqual(p, size)))) value.a = 0.0;
	return value;
}
)";
		if ( fast ) source += R"(
float fe_coverage_alpha(sampler2D image, vec2 uv, float smooth_filter, int mode)
{
	bool edge = mode == 1;
	if (!edge && smooth_filter == 0.0 &&
		(any(lessThan(uv, vec2(0.0))) || any(greaterThanEqual(uv, vec2(1.0))))) return 0.0;
	vec4 value = textureLod(image, uv, 0.0);
	if (!edge && smooth_filter != 0.0)
	{
		vec2 size = vec2(textureSize(image, 0));
		vec2 p = uv * size;
		vec2 weight = clamp(min(p + vec2(0.5), size - p + vec2(0.5)), vec2(0.0), vec2(1.0));
		value.a *= weight.x * weight.y;
	}
	return mode == 2 ? clamp(dot(value.rgb, vec3(0.2126, 0.7152, 0.0722)) * value.a, 0.0, 1.0) : value.a;
}
)";
		else source += R"(
float fe_coverage_alpha(sampler2D image, vec2 uv, float smooth_filter, int mode)
{
	bool edge = mode == 1;
	vec4 value;
	if (smooth_filter == 0.0)
	{
		if (!edge && (any(lessThan(uv, vec2(0.0))) || any(greaterThanEqual(uv, vec2(1.0))))) return 0.0;
		value = texelFetch(image, clamp(ivec2(floor(uv * vec2(textureSize(image, 0)))), ivec2(0), textureSize(image, 0) - 1), 0);
	}
	else
	{
		vec2 p = uv * vec2(textureSize(image, 0)) - 0.5;
		ivec2 base = ivec2(floor(p));
		vec2 weight = fract(p);
		precise vec4 alpha = mix(mix(fe_coverage_texel(image, base, edge), fe_coverage_texel(image, base + ivec2(1,0), edge), weight.x),
			mix(fe_coverage_texel(image, base + ivec2(0,1), edge), fe_coverage_texel(image, base + ivec2(1,1), edge), weight.x), weight.y);
		value = alpha;
	}
	return mode == 2 ? clamp(dot(value.rgb, vec3(0.2126, 0.7152, 0.0722)) * value.a, 0.0, 1.0) : value.a;
}
)";
		source += R"(
float fe_coverage_filtered_alpha(sampler2D image, vec2 uv)
{
	return texture(image, uv).a;
}
float fe_coverage_combined(sampler2D image, sampler2D mask, vec2 pixel, int index, float smooth_filter, float image_opacity)
{
	float enabled = fe_coverage.masks[index];
	if (enabled < 0.0) return 0.0;
	int mode = enabled > 0.0 ? int(fe_coverage.masks[index + 2]) : 0;
	bool sampled = image_opacity >= 0.0;
	vec2 local = fe_coverage_local(pixel, index);
	if (sampled && (((mode & fe_coverage_FeRenderCoverageLetterboxX) == 0 && (local.x < 0.0 || local.x >= 1.0)) ||
		((mode & fe_coverage_FeRenderCoverageLetterboxY) == 0 && (local.y < 0.0 || local.y >= 1.0)))) return 0.0;
	if (mode == fe_coverage_FeRenderCoverageImageRect && (any(lessThan(local, vec2(0.0))) || any(greaterThanEqual(local, vec2(1.0))))) return 0.0;
	vec2 uv = fe_coverage_uv(local, index);
	if (enabled == 0.0) return sampled ? image_opacity : fe_coverage_alpha(image, uv, smooth_filter, 0);
	vec2 mask_local = fe_coverage_local(pixel, index + 2);
	float coverage = enabled == 2.0
		? float(all(greaterThanEqual(mask_local, vec2(0.0))) && all(lessThan(mask_local, vec2(1.0))))
		: fe_coverage_alpha(mask, fe_coverage_uv(mask_local, index + 2), smooth_filter, 2);
	bool outside = ((mode & fe_coverage_FeRenderCoverageLetterboxX) != 0 && (uv.x < 0.0 || uv.x >= 1.0)) || ((mode & fe_coverage_FeRenderCoverageLetterboxY) != 0 && (uv.y < 0.0 || uv.y >= 1.0));
	if (outside) return coverage;
	float opacity = sampled ? image_opacity : fe_coverage_alpha(image, uv, smooth_filter, 1);
	// Intersect shared rectangle coverage once; multiply native opacity by the mask.
	return mode == fe_coverage_FeRenderCoverageSharedAlphaEdge ? min(sampled ? image_opacity : fe_coverage_alpha(image, uv, smooth_filter, 0), opacity * coverage) : opacity * coverage;
}
float fe_coverage_combined(sampler2D image, sampler2D mask, vec2 pixel, int index, float smooth_filter)
{
	return fe_coverage_combined(image, mask, pixel, index, smooth_filter, -1.0);
}
)";
		return source;
	}

	std::string add_alpha_coverage_shader( const std::string &source, const std::string &name, int sampler_slot, bool masked, int cutout_mode, int compositor_flags, const std::string &compositor_name )
	{
		bool compositor = compositor_flags != 0;
		std::string result = source;
		if ( masked ) result.replace( result.rfind( "void main()" ), 11, "void " + name + "_main()" );
		else result = std::regex_replace( source, std::regex( "\\bvoid\\s+main\\s*\\(" ), "void " + name + "_main(" );
		// Keep colour interpolation at the pixel centre; only shared coverage uses samples.
		std::string helpers = build_alpha_coverage_helpers( true );
		replace_shader_text( helpers, { { "fe_coverage", name } } );
		result.insert( result.find( '\n' ) + 1, helpers );
		// All direct cutout modes use pixel-rate coverage. A paired source is
		// evaluated in the same fragment as its dependent image.
		std::string body;
		if ( compositor ) body = compositor_flag_defines() + R"(
OVERLAY_DECLARATION
vec4 NAME_letterbox(vec4 image, float weight, float background_alpha)
{
	float image_alpha = image.a * weight;
	float alpha = image_alpha + background_alpha * (1.0 - weight);
	return vec4(image.rgb * (image_alpha / max(alpha, 1e-8)), alpha);
}

void main()
{
	vec2 pixel = gl_FragCoord.xy;

	vec3 p = vec3(pixel, 1.0);
	const int fast = COMPOSITOR_FLAGS;
	const bool premultiplied = (fast & NAME_CompositorPremultiplied) != 0;
	vec2 color_uv;
#if (COMPOSITOR_FLAGS & NAME_CompositorVertexMapping)
	color_uv = fe_compositor_uv0.xy;
#else
	if ((fast & NAME_CompositorAffineSource) != 0)
		color_uv = vec2(dot(NAME.color_plane.row0.xyz, p), dot(NAME.color_plane.row1.xyz, p));
	else
	{
		vec3 q = vec3(dot(NAME.color_plane.row0.xyz, p), dot(NAME.color_plane.row1.xyz, p), dot(NAME.color_plane.row2.xyz, p));
		vec3 bary = vec3(q.xy / q.z, 1.0);
		color_uv = vec2(dot(NAME.color_u.xyz, bary), dot(NAME.color_v.xyz, bary));
	}
#endif
	vec2 dx = dFdx(color_uv), dy = dFdy(color_uv);
#if (COMPOSITOR_FLAGS & NAME_CompositorVertexMapping)
	vec2 local = fe_compositor_uv0.zw;
#else
	vec2 local = (fast & NAME_CompositorAffineCoverage) != 0 ? vec2(dot(NAME.planes[0].row0.xyz, p), dot(NAME.planes[0].row1.xyz, p)) : NAME_local(pixel, 0);
#endif
	int mode = premultiplied ? ((fast >> NAME_CompositorCoverageShift) & NAME_CompositorCoverageMask) : int(NAME.masks.z);
	bool letterbox = (mode & NAME_FeRenderCoverageLetterboxAxes) != 0;
	bool inside = all(greaterThanEqual(local, vec2(0.0))) && all(lessThan(local, vec2(1.0)));
	float rect_coverage = float(inside);
	float artwork_weight = 1.0;
	if (mode != 0)
	{
		vec2 span = max(abs(dFdx(local)) + abs(dFdy(local)), vec2(1e-8));
		vec2 edge = clamp(min(local, vec2(1.0) - local) / span + vec2(0.5), vec2(0.0), vec2(1.0));
		// Filled axes blend artwork into black; unfilled axes share the outline coverage.
		rect_coverage = ((mode & NAME_FeRenderCoverageLetterboxX) != 0 ? 1.0 : edge.x) * ((mode & NAME_FeRenderCoverageLetterboxY) != 0 ? 1.0 : edge.y);
		artwork_weight = ((mode & NAME_FeRenderCoverageLetterboxX) != 0 ? edge.x : 1.0) * ((mode & NAME_FeRenderCoverageLetterboxY) != 0 ? edge.y : 1.0);
		inside = rect_coverage > 0.0;
	}
#if ((COMPOSITOR_FLAGS & NAME_CompositorFullyCoveredCenter) != 0) && ((COMPOSITOR_FLAGS & NAME_CompositorHasOverlay) == 0)
	vec3 color = NAME_sample(REFERENCE_IMAGE,color_uv).rgb * NAME.source_color.rgb * artwork_weight;
	out_color = vec4(color*NAME.source_color.a,NAME.source_color.a);
	return;
#endif
	OVERLAY_MAPPING
	OVERLAY_CENTER
	float mask = 0.0;
	if ((fast & NAME_CompositorSkipMaskSample) != 0) mask = 1.0;
	else if ((fast & NAME_CompositorSharedMask) != 0)
	{
		vec4 value = NAME_sample(REFERENCE_MASK, frag_texcoord0.xy);
		mask = clamp(dot(value.rgb, vec3(0.2126, 0.7152, 0.0722)) * value.a, 0.0, 1.0);
	}
	else if (NAME.masks.x == 0.0) mask = 1.0;
	else if (NAME.masks.x > 0.0)
	{
		vec2 mask_local = NAME_local(pixel, 2);
		vec2 mask_uv = NAME_uv(mask_local, 2);
		vec2 mask_dx = dFdx(mask_uv), mask_dy = dFdy(mask_uv);
		if (all(greaterThanEqual(mask_local, vec2(0.0))) && all(lessThan(mask_local, vec2(1.0))))
		{
			if (NAME.masks.x == 2.0) mask = 1.0;
			else
			{
				vec4 value = textureGrad(REFERENCE_MASK, mask_uv, mask_dx, mask_dy);
				mask = clamp(dot(value.rgb, vec3(0.2126, 0.7152, 0.0722)) * value.a, 0.0, 1.0);
			}
		}
	}
	OVERLAY_MASK
	if (mode != 0) mask = min(mask, rect_coverage);
	OVERLAY_COLOR
	vec4 source_sample = premultiplied ? NAME_sample(REFERENCE_IMAGE, color_uv) : vec4(0.0);
	// Direct cutouts require the complete, uncropped texture. Its native UVs
	// therefore delimit the unexpanded frame, including perspective rotation.
	vec2 frame_local = frag_texcoord0.xy;
	float frame_coverage = FRAME_MASKED ? NAME_combined(OWN_IMAGE, OWN_MASK, pixel, 1, NAME.control.z, 1.0)
		: float(all(greaterThanEqual(frame_local, vec2(0.0))) && all(lessThan(frame_local, vec2(1.0))));
	if (!premultiplied && mask <= 0.0)
	{
		NAME_main();
		if (NAME_discarded) discard;
		out_color.a *= frame_coverage;
		return;
	}
	vec4 artwork = inside && artwork_weight > 0.0 ? (premultiplied ? source_sample : textureGrad(REFERENCE_IMAGE, color_uv, dx, dy)) : vec4(0.0);
	if ((fast & NAME_CompositorOpaqueSource) != 0 && inside) { artwork.a = 1.0; if (letterbox) artwork.rgb *= artwork_weight; }
	else if (letterbox && inside) artwork = NAME_letterbox(artwork, artwork_weight, 1.0);
	float coverage = clamp(mask * artwork.a, 0.0, 1.0);
	float artwork_alpha = coverage * NAME.source_color.a;
	ARTWORK_EVALUATION
	OVERLAY_INTERIOR
	if (!premultiplied && coverage >= 1.0 && (fast & NAME_CompositorHasOverlay) == 0)
	{
		out_color = vec4(artwork.rgb, artwork_alpha);
		if (out_color.a <= 0.0) discard;
		return;
	}
	NAME_main();
	if (NAME_discarded) out_color = vec4(0.0);
	float frame_alpha = NAME_discarded ? 0.0 : (1.0 - coverage) * out_color.a * frame_coverage;
	float alpha = artwork_alpha + frame_alpha;
	vec3 rgb = artwork.rgb * artwork_alpha + out_color.rgb * frame_alpha;
	OVERLAY_COMPOSITE
	if (!premultiplied && alpha <= 0.0) discard;
	out_color = vec4(premultiplied ? rgb : rgb / alpha, alpha);
	return;
}
)";
		else body = R"(
void main()
{
	vec2 pixel = gl_FragCoord.xy;
	const bool source = SOURCE_MODE;
	const bool cutout = CUTOUT_MODE;
	NAME_main();
	int samples = int(NAME.control.x);
	uint all_samples = (1u << samples) - 1u;
	gl_SampleMask[0] = int(all_samples);
	if (NAME.control.w < 0.0) return;
	// Generate complementary sample masks at pixel frequency. Do not use
	// gl_SampleID or gl_SamplePosition, which enable per-sample shading.
	pixel = floor(pixel) + vec2(0.5);
	float own = source ? NAME_combined(OWN_IMAGE, OWN_MASK, pixel, 1, NAME.control.z) : 1.0;
	float reference = cutout ? NAME_combined(REFERENCE_IMAGE, REFERENCE_MASK, pixel, 0, NAME.control.y) : 0.0;
	uint own_bits = (1u << int(clamp(floor(own * float(samples) + 0.5), 0.0, float(samples)))) - 1u;
	uint reference_bits = (1u << int(clamp(floor(reference * float(samples) + 0.5), 0.0, float(samples)))) - 1u;
	int shift = ((int(pixel.x) & 1) + ((int(pixel.y) & 1) << 1)) % samples;
	own_bits = ((own_bits << shift) | (own_bits >> (samples - shift))) & all_samples;
	reference_bits = ((reference_bits << shift) | (reference_bits >> (samples - shift))) & all_samples;
	uint coverage_bits = own_bits & (~reference_bits & all_samples);
	if (coverage_bits == 0u) discard;
	gl_SampleMask[0] = int(coverage_bits);
	float opacity = frag_color.a;
	int fill = int(NAME.masks.w) & NAME_FeRenderCoverageLetterboxAxes;
	if (fill != 0)
	{
		vec2 own_uv = NAME_uv(NAME_local(pixel, 1), 1);
		if (((fill & NAME_FeRenderCoverageLetterboxX) != 0 && (own_uv.x < 0.0 || own_uv.x >= 1.0)) ||
			((fill & NAME_FeRenderCoverageLetterboxY) != 0 && (own_uv.y < 0.0 || own_uv.y >= 1.0))) out_color.rgb = vec3(0.0);
	}
	if (!source)
	{
		if (cutout && reference > 0.0)
		{
			float alpha = NAME_combined(OWN_IMAGE, OWN_MASK, pixel, 1, 1.0);
			opacity *= reference < 1.0 ? clamp(alpha / (1.0 - reference), 0.0, 1.0) : 0.0;
		}
		else opacity *= NAME_combined(OWN_IMAGE, OWN_MASK, pixel, 1, NAME.control.z,
			NAME_filtered_alpha(OWN_IMAGE, frag_texcoord0.xy));
	}
	if (opacity <= 0.0) discard;
	out_color.a = opacity;
}
)";
		// A fragment discard belongs to its layer; it must not remove the
		// other layer when the two are composited.
		if ( compositor )
		{
			result.insert( result.find( '\n' ) + 1, "bool " + name + "_discarded = false;\n" );
			result.insert( result.find( '\n' ) + 1, "vec4 " + name + "_sample(sampler2D sampler_value, vec2 uv) { return texture(sampler_value, uv); }\n" );
		}
		bool overlay = ( compositor_flags & CompositorHasOverlay ) != 0;
		replace_shader_text( body, {
			{ "OVERLAY_DECLARATION", overlay ? R"(
layout(set = 3, binding = 3, std140) uniform NAME_OverlayUniforms
{
	NAME_Plane color_plane;
	NAME_Plane rect_plane;
	vec4 color_u;
	vec4 color_v;
	vec4 color;
} NAME_overlay;
)" : "" },
			{ "OVERLAY_MAPPING", overlay ? R"(
	vec2 overlay_uv = color_uv;
#if (COMPOSITOR_FLAGS & NAME_CompositorVertexMapping)
	overlay_uv = fe_compositor_uv1.xy;
#else
	if ((fast & NAME_CompositorSharedColorMapping) != 0) overlay_uv = color_uv;
	else if ((fast & NAME_CompositorAffineOverlayColor) != 0)
		overlay_uv = vec2(dot(NAME_overlay.color_plane.row0.xyz,p),dot(NAME_overlay.color_plane.row1.xyz,p));
	else
	{
		vec3 q = vec3(dot(NAME_overlay.color_plane.row0.xyz,p), dot(NAME_overlay.color_plane.row1.xyz,p), dot(NAME_overlay.color_plane.row2.xyz,p));
		vec3 b = vec3(q.xy/q.z,1.0);
		overlay_uv = vec2(dot(NAME_overlay.color_u.xyz,b),dot(NAME_overlay.color_v.xyz,b));
	}
#endif
	vec2 overlay_dx = dFdx(overlay_uv), overlay_dy = dFdy(overlay_uv);
	vec2 overlay_edge = clamp(min(overlay_uv,vec2(1.0)-overlay_uv)/max(abs(overlay_dx)+abs(overlay_dy),vec2(1e-8))+vec2(0.5),vec2(0.0),vec2(1.0));
	vec2 overlay_local;
#if (COMPOSITOR_FLAGS & NAME_CompositorVertexMapping)
	overlay_local = fe_compositor_uv1.zw;
#else
	if ((fast & NAME_CompositorAffineOverlayCoverage) != 0)
		overlay_local = vec2(dot(NAME_overlay.rect_plane.row0.xyz,p),dot(NAME_overlay.rect_plane.row1.xyz,p));
	else
	{
		vec3 q = vec3(dot(NAME_overlay.rect_plane.row0.xyz,p),dot(NAME_overlay.rect_plane.row1.xyz,p),dot(NAME_overlay.rect_plane.row2.xyz,p));
		overlay_local = q.xy/q.z;
	}
#endif
	vec2 overlay_rect_edge = clamp(min(overlay_local,vec2(1.0)-overlay_local)/max(fwidth(overlay_local),vec2(1e-8))+vec2(0.5),vec2(0.0),vec2(1.0));
	vec4 overlay_image = NAME_sample(OVERLAY_IMAGE,overlay_uv);
	float overlay_weight = (fast & NAME_CompositorSharedColorMapping) != 0 ? artwork_weight : ((fast & NAME_CompositorOverlayLetterboxX) != 0 ? overlay_edge.x : 1.0)*((fast & NAME_CompositorOverlayLetterboxY) != 0 ? overlay_edge.y : 1.0);
)" : "" },
			{ "OVERLAY_CENTER", overlay ? R"(
	if ((fast & NAME_CompositorOpaqueMaskCenter) != 0)
	{
		vec2 uv = frag_texcoord0.xy;
		vec2 derivatives = fwidth(uv);
		if ((fast & NAME_CompositorFullyCoveredCenter) != 0 || ((all(lessThanEqual(abs(uv-NAME.planes[2].source_border.xy),vec2(1e-7))) &&
			all(lessThanEqual(derivatives,vec2(1e-7)))) && rect_coverage >= 1.0 &&
			overlay_rect_edge.x >= 1.0 && overlay_rect_edge.y >= 1.0))
		{
			if ((fast & NAME_CompositorFullyOpaqueOverlay) != 0) { out_color = vec4(overlay_image.rgb*overlay_weight*NAME_overlay.color.rgb,1.0); return; }
			float image_alpha = ((fast & NAME_CompositorOpaqueOverlayImage) != 0 ? 1.0 : overlay_image.a)*overlay_weight;
			float weight = ((fast & NAME_CompositorOpaqueOverlayImage) != 0 ? 1.0 : image_alpha+1.0-overlay_weight)*NAME_overlay.color.a;
			vec3 over_rgb = overlay_image.rgb*NAME_overlay.color.rgb*(image_alpha*NAME_overlay.color.a);
			if (weight >= 1.0) { out_color = vec4(over_rgb,1.0); return; }
			vec3 under = textureGrad(REFERENCE_IMAGE,color_uv,dx,dy).rgb * NAME.source_color.rgb;
			under *= letterbox ? artwork_weight : 1.0;
			float a = NAME.source_color.a*(1.0-weight)+weight;
			vec3 c = under*NAME.source_color.a*(1.0-weight)+over_rgb;
			out_color = vec4(premultiplied ? c : c/max(a,1e-8),a);
			return;
		}
	}
)" : "" },
			{ "OVERLAY_MASK", overlay ? R"(
	float overlay_mask = mask;
	if ((fast & NAME_CompositorSeparateOverlayMask) != 0 && (fast & NAME_CompositorSkipMaskSample) == 0)
	{
		vec2 uv = (fast & NAME_CompositorSharedMask) != 0 ? frag_texcoord0.xy : NAME_uv(NAME_local(pixel,2),2);
		vec4 value = NAME_sample(OVERLAY_MASK_TEXTURE, uv);
		overlay_mask = clamp(dot(value.rgb,vec3(0.2126,0.7152,0.0722))*value.a,0.0,1.0);
	}
	overlay_mask = min(overlay_mask,overlay_rect_edge.x*overlay_rect_edge.y);
)" : "" },
			{ "OVERLAY_COLOR", overlay ? R"(
	float overlay_image_alpha = ((fast & NAME_CompositorOpaqueOverlayImage) != 0 ? 1.0 : overlay_image.a)*overlay_weight;
	float over_alpha = ((fast & NAME_CompositorOpaqueOverlayImage) != 0 ? 1.0 : overlay_image_alpha+1.0-overlay_weight)*NAME_overlay.color.a;
	vec3 over_rgb = overlay_image.rgb*NAME_overlay.color.rgb*(overlay_image_alpha*NAME_overlay.color.a);
	if ((fast & NAME_CompositorOpaqueSource) != 0 && mask >= 1.0 && overlay_mask >= 1.0 && over_alpha >= 1.0)
	{
		out_color = vec4(over_rgb,1.0);
		return;
	}
)" : "" },
			{ "OVERLAY_INTERIOR", overlay ? R"(
	if (coverage >= 1.0)
	{
		float over_weight = over_alpha*overlay_mask;
		float a = artwork_alpha*(1.0-over_weight)+over_weight;
		vec3 c = artwork.rgb*artwork_alpha*(1.0-over_weight)+over_rgb*overlay_mask;
		out_color = vec4(premultiplied ? c : c/max(a,1e-8),a);
		return;
	}
)" : "" },
			{ "OVERLAY_COMPOSITE", overlay ? R"(
	float intersection = min(coverage,overlay_mask);
	float source_remaining = premultiplied ? artwork_alpha - NAME.source_color.a*over_alpha*intersection : artwork_alpha*(1.0-over_alpha*intersection/max(coverage,1e-8));
	float frame_opacity = NAME_discarded ? 0.0 : out_color.a*frame_coverage;
	float over_visible = overlay_mask-(overlay_mask-intersection)*frame_opacity;
	rgb = artwork.rgb*source_remaining + over_rgb*over_visible + out_color.rgb*frame_alpha;
	alpha = source_remaining+over_alpha*over_visible+frame_alpha;
)" : "" },
			{ "ARTWORK_EVALUATION", compositor_name.empty()
			? "artwork.rgb *= NAME.source_color.rgb;"
			: "vec4 color = " + compositor_name + "_evaluate(color_uv, NAME.source_color);\n"
			  "artwork = inside ? color : vec4(0.0);\n"
			  "if (letterbox && inside) artwork = NAME_letterbox(artwork, artwork_weight, NAME.source_color.a);\n"
			  "artwork_alpha = min(coverage, mask * artwork.a);" }
		} );
		replace_shader_text( body, {
			{ "OVERLAY_MASK_TEXTURE", "external_texture" + std::to_string( sampler_slot + ( ( compositor_flags & CompositorSeparateOverlayMask ) ? 5 : 2 ) ) },
			{ "OVERLAY_IMAGE", "external_texture" + std::to_string( sampler_slot + 4 ) },
			{ "SOURCE_MODE", ( cutout_mode & FeRenderCutoutSource ) ? "true" : "false" },
			{ "CUTOUT_MODE", ( cutout_mode & FeRenderCutoutApply ) ? "true" : "false" },
			{ "COMPOSITOR_FLAGS", std::to_string( compositor_flags ) },
			{ "FRAME_MASKED", masked ? "true" : "false" },
			{ "REFERENCE_IMAGE", "external_texture" + std::to_string( sampler_slot ) },
			{ "OWN_IMAGE", "external_texture" + std::to_string( sampler_slot + 1 ) },
			{ "REFERENCE_MASK", "external_texture" + std::to_string( sampler_slot + 2 ) },
			{ "OWN_MASK", "external_texture" + std::to_string( sampler_slot + 3 ) },
			{ "NAME", name }
		} );
		return result + body;
	}

	struct FeSdl3GpuCoveragePlane
	{
		float inverse[3][4];
		float source_border[4];
		float dest_border[4];
	};

	struct FeSdl3GpuCoverageUniforms
	{
		float control[4];
		// Reference/own availability, then fill axes (1/2) or clip mode (4/8).
		float masks[4];
		FeSdl3GpuCoveragePlane planes[4];
		float source_color[4];
		FeSdl3GpuCoveragePlane color_plane;
		float color_u[4];
		float color_v[4];
	};

	struct FeSdl3GpuOverlayUniforms
	{
		FeSdl3GpuCoveragePlane color_plane;
		FeSdl3GpuCoveragePlane rect_plane;
		float color_u[4];
		float color_v[4];
		float color[4];
	};

	bool build_alpha_coverage_plane( const FeRenderImagePlane &source, const FePerspectiveCamera &camera,
		int width, int height, float plane_distance, FeSdl3GpuCoveragePlane &result )
	{
		result = {};
		double clip[3][4] = {};
		for ( int p = 0; p < 3; ++p )
		{
			const double view[] = { source.points[p * 3] - width * 0.5,
				height * 0.5 - source.points[p * 3 + 1], source.points[p * 3 + 2] - plane_distance, 1.0 };
			for ( int row = 0; row < 4; ++row )
				for ( int col = 0; col < 4; ++col )
					clip[p][row] += camera.projection.m[col * 4 + row] * view[col];
		}
		double matrix[3][3];
		for ( int col = 0; col < 3; ++col )
		{
			double point[4];
			for ( int i = 0; i < 4; ++i )
				point[i] = col < 2 ? clip[col + 1][i] - clip[0][i] : clip[0][i];
			matrix[0][col] = width * 0.5 * ( point[0] + point[3] );
			matrix[1][col] = height * 0.5 * ( point[3] - point[1] );
			matrix[2][col] = point[3];
		}
		const double determinant = matrix[0][0] * ( matrix[1][1] * matrix[2][2] - matrix[1][2] * matrix[2][1] )
			- matrix[0][1] * ( matrix[1][0] * matrix[2][2] - matrix[1][2] * matrix[2][0] )
			+ matrix[0][2] * ( matrix[1][0] * matrix[2][1] - matrix[1][1] * matrix[2][0] );
		if ( determinant == 0.0 || !std::isfinite( determinant ) )
			return false;
		for ( int row = 0; row < 3; ++row )
			for ( int col = 0; col < 3; ++col )
				result.inverse[row][col] = static_cast<float>(
					( matrix[( col + 1 ) % 3][( row + 1 ) % 3] * matrix[( col + 2 ) % 3][( row + 2 ) % 3]
					- matrix[( col + 1 ) % 3][( row + 2 ) % 3] * matrix[( col + 2 ) % 3][( row + 1 ) % 3] ) / determinant );
		std::copy( source.source_border, source.source_border + 4, result.source_border );
		std::copy( source.dest_border, source.dest_border + 4, result.dest_border );
		return true;
	}

	bool build_compositor_color_plane( const FeRenderGeometry &image, const FePerspectiveCamera &camera,
		int width, int height, float plane_distance, FeSdl3GpuCoverageUniforms &uniforms )
	{
		const FeRenderVertex *vertices = image.get_vertex_data();
		std::size_t count = image.get_vertex_count();
		while ( count && vertices->nx != 0.f ) { ++vertices; --count; }
		if ( count != 6 || image.texture_width <= 0.f || image.texture_height <= 0.f )
			return false;
		FeRenderImagePlane plane;
		for ( int i = 0; i < 3; ++i )
		{
			plane.points[i * 3] = vertices[i].x;
			plane.points[i * 3 + 1] = vertices[i].y;
			plane.points[i * 3 + 2] = vertices[i].z;
		}
		if ( !build_alpha_coverage_plane( plane, camera, width, height, plane_distance, uniforms.color_plane ) )
			return false;
		uniforms.color_u[0] = ( vertices[1].u - vertices[0].u ) / image.texture_width;
		uniforms.color_u[1] = ( vertices[2].u - vertices[0].u ) / image.texture_width;
		uniforms.color_u[2] = vertices[0].u / image.texture_width;
		uniforms.color_v[0] = ( vertices[1].v - vertices[0].v ) / image.texture_height;
		uniforms.color_v[1] = ( vertices[2].v - vertices[0].v ) / image.texture_height;
		uniforms.color_v[2] = vertices[0].v / image.texture_height;
		uniforms.source_color[0] = vertices[0].r / 255.f;
		uniforms.source_color[1] = vertices[0].g / 255.f;
		uniforms.source_color[2] = vertices[0].b / 255.f;
		uniforms.source_color[3] = vertices[0].a / 255.f;
		return true;
	}

	struct CompositorBounds
	{
		float left = 0.f, top = 0.f, right = 0.f, bottom = 0.f;
		bool valid = false;

		bool overlaps( const CompositorBounds &other ) const
		{
			// Include the boundary because an MSAA pixel can straddle it.
			return !valid || !other.valid || ( left <= other.right && right >= other.left &&
				top <= other.bottom && bottom >= other.top );
		}

	};

	CompositorBounds get_compositor_bounds( const FeRenderGeometry &image,
		const FePerspectiveCamera &camera, int width, int height, float plane_distance )
	{
		CompositorBounds bounds;
		if ( image.geometry_kind != FeRenderGeometryLegacy2d ||
			( image.shader && image.shader->get_type() == FeShader::VertexAndFragment ) )
			return bounds;
		const FeRenderVertex *vertices = image.get_vertex_data();
		for ( std::size_t i = 0; i < image.get_vertex_count(); ++i )
		{
			const double view[] = { vertices[i].x - width * 0.5,
				height * 0.5 - vertices[i].y, vertices[i].z - plane_distance, 1.0 };
			double clip[4] = {};
			for ( int row = 0; row < 4; ++row )
				for ( int col = 0; col < 4; ++col )
					clip[row] += camera.projection.m[col * 4 + row] * view[col];
			if ( !std::isfinite( clip[3] ) || clip[3] <= 0.0 ) return CompositorBounds();
			float x = static_cast<float>( width * 0.5 * ( clip[0] / clip[3] + 1.0 ) );
			float y = static_cast<float>( height * 0.5 * ( 1.0 - clip[1] / clip[3] ) );
			if ( !std::isfinite( x ) || !std::isfinite( y ) ) return CompositorBounds();
			if ( !bounds.valid )
			{
				bounds.left = bounds.right = x;
				bounds.top = bounds.bottom = y;
				bounds.valid = true;
			}
			else
			{
				bounds.left = std::min( bounds.left, x ); bounds.right = std::max( bounds.right, x );
				bounds.top = std::min( bounds.top, y ); bounds.bottom = std::max( bounds.bottom, y );
			}
		}
		return bounds;
	}

	struct CompositorPlane
	{
		double origin[3], u[3], v[3];
		double uu, uv, vv, determinant, tolerance;

		bool initialize( const float *points )
		{
			uu = uv = vv = 0.0;
			for ( int i = 0; i < 3; ++i )
			{
				origin[i] = points[i];
				u[i] = double( points[i + 3] ) - origin[i];
				v[i] = double( points[i + 6] ) - origin[i];
				uu += u[i] * u[i];
				uv += u[i] * v[i];
				vv += v[i] * v[i];
			}
			determinant = uu * vv - uv * uv;
			tolerance = std::max( uu, vv ) * 1e-12;
			return uu > 0.0 && vv > 0.0 && determinant > uu * vv * 1e-12;
		}

		bool project( const FeRenderVertex &vertex, double &x, double &y ) const
		{
			double d[] = { vertex.x - origin[0], vertex.y - origin[1], vertex.z - origin[2] };
			double du = 0.0, dv = 0.0;
			for ( int i = 0; i < 3; ++i )
			{
				du += d[i] * u[i];
				dv += d[i] * v[i];
			}
			x = ( du * vv - dv * uv ) / determinant;
			y = ( dv * uu - du * uv ) / determinant;
			double residual = 0.0;
			for ( int i = 0; i < 3; ++i )
			{
				double error = d[i] - x * u[i] - y * v[i];
				residual += error * error;
			}
			return std::isfinite( x ) && std::isfinite( y ) && residual <= tolerance;
		}
	};

	bool compositor_contains_source( const FeRenderGeometry &frame, const FeRenderGeometry &source )
	{
		// Verify coverage in the frame's plane. A projected bounding box
		// alone cannot prove containment when the drawables are rotated.
		CompositorPlane plane;
		if ( !plane.initialize( frame.image_plane.points ) ) return false;
		const FeRenderVertex *vertices = frame.get_vertex_data();
		std::size_t count = frame.get_vertex_count();
		if ( count < 6 || count % 3 != 0 ) return false;
		double left, top;
		if ( !plane.project( vertices[0], left, top ) ) return false;
		double right = left, bottom = top, area = 0.0;
		for ( std::size_t i = 0; i < count; i += 3 )
		{
			double x[3], y[3];
			for ( int j = 0; j < 3; ++j )
			{
				if ( !plane.project( vertices[i + j], x[j], y[j] ) ) return false;
				left = std::min( left, x[j] ); right = std::max( right, x[j] );
				top = std::min( top, y[j] ); bottom = std::max( bottom, y[j] );
			}
			area += std::abs( ( x[1] - x[0] ) * ( y[2] - y[0] )
				- ( y[1] - y[0] ) * ( x[2] - x[0] ) ) * 0.5;
		}
		double rectangle = ( right - left ) * ( bottom - top );
		if ( rectangle <= 0.0 || std::abs( area - rectangle ) > std::max( 1e-9, rectangle * 1e-6 ) ) return false;

		vertices = source.get_vertex_data();
		count = source.get_vertex_count();
		for ( std::size_t i = 0; i < count; ++i )
		{
			double x, y;
			if ( !plane.project( vertices[i], x, y )
				|| x < left - 1e-7 || x > right + 1e-7
				|| y < top - 1e-7 || y > bottom + 1e-7 ) return false;
		}
		return count > 0;
	}

	bool compositor_uses_premultiplied( const FeRenderGeometry &frame, const FeRenderGeometry &source )
	{
		return !frame.shader && !source.shader && !frame.uses_mask_shader();
	}

	bool normalize_compositor_plane( FeSdl3GpuCoveragePlane &plane )
	{
		if ( std::abs( plane.inverse[2][0] ) > 1e-9f || std::abs( plane.inverse[2][1] ) > 1e-9f ||
			std::abs( plane.inverse[2][2] ) < 1e-10f ) return false;
		float divisor = plane.inverse[2][2];
		for ( int row = 0; row < 2; ++row )
			for ( int col = 0; col < 3; ++col ) plane.inverse[row][col] /= divisor;
		plane.inverse[2][0] = plane.inverse[2][1] = 0.f;
		plane.inverse[2][2] = 1.f;
		return true;
	}

	bool compositor_shared_mask( const FeRenderGeometry &frame )
	{
		const FeRenderImagePlane &image = frame.image_plane;
		const FeRenderImagePlane &mask = frame.cutout_mask_plane;
		if ( !mask.texture.texture_id || image.texture.width != mask.texture.width ||
			image.texture.height != mask.texture.height ) return false;
		for ( int i = 0; i < 9; ++i )
		{
			const float difference = std::abs( image.points[i] - mask.points[i] );
			// Independently transformed corners can differ by one float rounding step.
			// Keep the comparison subpixel even for very large coordinates.
			if ( !std::isfinite( difference ) || ( difference > .0001f &&
				( difference > 1.f / 1024.f || std::nextafter( image.points[i], mask.points[i] ) != mask.points[i] ) ) )
				return false;
		}
		for ( int i = 0; i < 4; ++i )
			if ( std::abs( image.source_border[i] - mask.source_border[i] ) > .00001f ||
				std::abs( image.dest_border[i] - mask.dest_border[i] ) > .00001f ) return false;
		return true;
	}

	int prepare_compositor_mapping( const FeRenderGeometry &frame, FeSdl3GpuCoverageUniforms &coverage )
	{
		int flags = CompositorEnabled;
		if ( compositor_shared_mask( frame ) ) flags |= CompositorSharedMask;
		bool plain = true;
		for ( int i = 0; i < 4; ++i )
			if ( coverage.planes[0].source_border[i] != 0.f || coverage.planes[0].dest_border[i] != 0.f )
				plain = false;
		if ( plain && normalize_compositor_plane( coverage.planes[0] ) ) flags |= CompositorAffineCoverage;
		if ( normalize_compositor_plane( coverage.color_plane ) )
		{
			FeSdl3GpuCoveragePlane plane = coverage.color_plane;
			for ( int i = 0; i < 3; ++i )
			{
				coverage.color_plane.inverse[0][i] = coverage.color_u[0] * plane.inverse[0][i] +
					coverage.color_u[1] * plane.inverse[1][i] + ( i == 2 ? coverage.color_u[2] : 0.f );
				coverage.color_plane.inverse[1][i] = coverage.color_v[0] * plane.inverse[0][i] +
					coverage.color_v[1] * plane.inverse[1][i] + ( i == 2 ? coverage.color_v[2] : 0.f );
			}
			flags |= CompositorAffineSource;
		}
		return flags;
	}

	bool compositor_matching_overlay( const FeRenderGeometry &source, const FeRenderGeometry &overlay )
	{
		if ( !source.mask_enabled || !overlay.mask_enabled || !source.letterbox || !overlay.letterbox ||
			source.mask_texture.texture_id != overlay.mask_texture.texture_id ||
			std::abs( source.mask_scale - overlay.mask_scale ) > .00001f ) return false;
		for ( int i = 0; i < 9; ++i )
			if ( std::abs( source.mask_points[i] - overlay.mask_points[i] ) > .0001f ) return false;
		for ( int i = 0; i < 4; ++i )
			if ( std::abs( source.mask_rect[i] - overlay.mask_rect[i] ) > .0001f ||
				std::abs( source.mask_border[i] - overlay.mask_border[i] ) > .0001f ) return false;
		return std::abs( source.mask_size[0] - overlay.mask_size[0] ) <= .0001f &&
			std::abs( source.mask_size[1] - overlay.mask_size[1] ) <= .0001f;
	}

	bool compositor_same_color_mapping( const FeSdl3GpuCoverageUniforms &source, const FeSdl3GpuOverlayUniforms &overlay, int flags, int width, int height )
	{
		double matrices[2][3][3] = {};
		const FeSdl3GpuCoveragePlane *planes[] = { &source.color_plane, &overlay.color_plane };
		const float *u[] = { source.color_u, overlay.color_u };
		const float *v[] = { source.color_v, overlay.color_v };
		for ( int i = 0; i < 2; ++i )
		{
			const auto &plane = *planes[i];
			bool affine = ( flags & ( i ? CompositorAffineOverlayColor : CompositorAffineSource ) ) != 0;
			for ( int col = 0; col < 3; ++col )
			{
				double scale = col == 0 ? width : col == 1 ? height : 1.0;
				matrices[i][0][col] = scale * ( affine ? plane.inverse[0][col] : u[i][0] * plane.inverse[0][col] + u[i][1] * plane.inverse[1][col] + u[i][2] * plane.inverse[2][col] );
				matrices[i][1][col] = scale * ( affine ? plane.inverse[1][col] : v[i][0] * plane.inverse[0][col] + v[i][1] * plane.inverse[1][col] + v[i][2] * plane.inverse[2][col] );
				matrices[i][2][col] = scale * plane.inverse[2][col];
			}
			int pivot = 0;
			for ( int col = 1; col < 3; ++col )
				if ( std::abs( matrices[i][2][col] ) > std::abs( matrices[i][2][pivot] ) ) pivot = col;
			double divisor = matrices[i][2][pivot];
			if ( std::abs( divisor ) < 1e-12 ) return false;
			for ( int row = 0; row < 3; ++row )
				for ( int col = 0; col < 3; ++col ) matrices[i][row][col] /= divisor;
		}
		for ( int row = 0; row < 3; ++row )
			for ( int col = 0; col < 3; ++col )
				if ( std::abs( matrices[0][row][col] - matrices[1][row][col] ) > 1e-6 ) return false;
		return true;
	}

	bool build_compositor_overlay( const FeRenderGeometry &overlay, const FePerspectiveCamera &camera,
		int width, int height, float plane_distance, FeSdl3GpuOverlayUniforms &result, int &flags )
	{
		FeSdl3GpuCoverageUniforms color = {};
		if ( !build_compositor_color_plane( overlay, camera, width, height, plane_distance, color ) ) return false;
		const FeRenderVertex *vertices = overlay.get_vertex_data();
		std::size_t count = overlay.get_vertex_count();
		while ( count && vertices->nx != 0.f ) { ++vertices; --count; }
		float left = vertices[0].u, right = left, top = vertices[0].v, bottom = top;
		for ( std::size_t i = 1; i < count; ++i )
		{
			left = std::min( left, vertices[i].u ); right = std::max( right, vertices[i].u );
			top = std::min( top, vertices[i].v ); bottom = std::max( bottom, vertices[i].v );
		}
		if ( left != 0.f || top != 0.f || right != overlay.texture_width || bottom != overlay.texture_height ) return false;
		CompositorPlane nominal;
		if ( !nominal.initialize( overlay.mask_points ) ) return false;
		double x0, y0;
		if ( !nominal.project( vertices[0], x0, y0 ) ) return false;
		double l = x0, r = x0, t = y0, b = y0;
		for ( std::size_t i = 1; i < count; ++i )
		{
			double x, y;
			if ( !nominal.project( vertices[i], x, y ) ) return false;
			l = std::min( l, x ); r = std::max( r, x ); t = std::min( t, y ); b = std::max( b, y );
		}
		if ( r - l < 1.0 - 1e-6 ) flags |= CompositorOverlayLetterboxX;
		if ( b - t < 1.0 - 1e-6 ) flags |= CompositorOverlayLetterboxY;
		flags |= CompositorHasOverlay;
		if ( normalize_compositor_plane( color.color_plane ) )
		{
			FeSdl3GpuCoveragePlane plane = color.color_plane;
			for ( int i = 0; i < 3; ++i )
			{
				color.color_plane.inverse[0][i] = color.color_u[0] * plane.inverse[0][i] + color.color_u[1] * plane.inverse[1][i] + ( i == 2 ? color.color_u[2] : 0.f );
				color.color_plane.inverse[1][i] = color.color_v[0] * plane.inverse[0][i] + color.color_v[1] * plane.inverse[1][i] + ( i == 2 ? color.color_v[2] : 0.f );
			}
			flags |= CompositorAffineOverlayColor;
		}
		result.color_plane = color.color_plane;
		std::copy( color.color_u, color.color_u + 4, result.color_u );
		std::copy( color.color_v, color.color_v + 4, result.color_v );
		std::copy( color.source_color, color.source_color + 4, result.color );
		FeRenderImagePlane rect;
		std::copy( overlay.mask_points, overlay.mask_points + 9, rect.points );
		if ( !build_alpha_coverage_plane( rect, camera, width, height, plane_distance, result.rect_plane ) ) return false;
		if ( normalize_compositor_plane( result.rect_plane ) ) flags |= CompositorAffineOverlayCoverage;
		return true;
	}

	bool compositor_center_fully_covered( const FeRenderVertex *vertices, std::size_t count,
		const FeRenderImagePlane &mask, const FeSdl3GpuCoverageUniforms &coverage,
		const FeSdl3GpuOverlayUniforms *overlay, const FePerspectiveCamera &camera,
		int width, int height, float distance )
	{
		if ( count % 3 != 0 ) return false;
		struct Range { double lo = 1e30, hi = -1e30, denominator = 1e30; };
		Range ranges[2][2];
		const FeSdl3GpuCoveragePlane *planes[] = { &coverage.planes[0], overlay ? &overlay->rect_plane : nullptr };
		const int plane_count = overlay ? 2 : 1;
		const int mode = static_cast<int>( coverage.masks[2] );
		bool found = false;
		for ( std::size_t i = 0; i < count; i += 3 )
		{
			bool center = true;
			for ( int j = 0; j < 3; ++j )
				center = center && vertices[i+j].u == mask.source_border[0] && vertices[i+j].v == mask.source_border[1];
			if ( !center ) continue;
			found = true;
			for ( int j = 0; j < 3; ++j )
			{
				const FeRenderVertex &v = vertices[i+j];
				const double view[] = { v.x - width*0.5, height*0.5-v.y, v.z-distance, 1.0 };
				double clip[4] = {};
				for ( int r = 0; r < 4; ++r )
					for ( int c = 0; c < 4; ++c ) clip[r] += camera.projection.m[c*4+r]*view[c];
				if ( clip[3] <= 0.0 || !std::isfinite(clip[3]) ) return false;
				double x = width*0.5*(clip[0]/clip[3]+1.0), y = height*0.5*(1.0-clip[1]/clip[3]);
				for ( int dx = -2; dx <= 2; dx += 4 )
					for ( int dy = -2; dy <= 2; dy += 4 )
						for ( int k = 0; k < plane_count; ++k )
						{
							const auto &m = planes[k]->inverse;
							double w = m[2][0]*(x+dx)+m[2][1]*(y+dy)+m[2][2];
							if ( w <= 1e-12 || !std::isfinite(w) ) return false;
							for ( int a = 0; a < 2; ++a )
							{
								if ( k == 0 && (mode & (1<<a)) ) continue;
								double u = (m[a][0]*(x+dx)+m[a][1]*(y+dy)+m[a][2])/w;
								Range &b = ranges[k][a];
								b.lo = std::min(b.lo,u); b.hi = std::max(b.hi,u); b.denominator = std::min(b.denominator,w);
							}
						}
			}
		}
		if ( !found ) return false;
		for ( int k = 0; k < plane_count; ++k )
			for ( int a = 0; a < 2; ++a )
			{
				if ( k == 0 && (mode & (1<<a)) ) continue;
				const auto &m = planes[k]->inverse;
				const Range &b = ranges[k][a];
				double derivative = (std::abs(m[a][0])+std::abs(m[a][1])+
					std::max(std::abs(b.lo),std::abs(b.hi))*(std::abs(m[2][0])+std::abs(m[2][1])))/b.denominator;
				if ( b.lo <= derivative*0.5+1e-5 || b.hi >= 1.0-derivative*0.5-1e-5 ) return false;
			}
		return true;
	}

	FeSdl3GpuCoverageUniforms build_alpha_coverage_uniforms( const FeRenderGeometry &image,
		const FePerspectiveCamera &camera,
		int width, int height, float plane_distance )
	{
		FeSdl3GpuCoverageUniforms result = {};
		result.control[0] = static_cast<float>( image.cutout_mode );
		const auto &source = ( image.cutout_mode & FeRenderCutoutApply ) ? image.cutout_plane : image.image_plane;
		result.control[1] = source.texture.smooth ? 1.0f : 0.0f;
		result.control[2] = image.texture_smooth ? 1.0f : 0.0f;
		bool valid = build_alpha_coverage_plane( source, camera, width, height, plane_distance, result.planes[0] );
		if ( !( image.cutout_mode & FeRenderCutoutApply ) ) result.planes[1] = result.planes[0];
		else valid = build_alpha_coverage_plane( image.image_plane, camera, width, height, plane_distance, result.planes[1] ) && valid;
		const FeRenderImagePlane *masks[] = { ( image.cutout_mode & FeRenderCutoutApply ) ? &image.cutout_mask_plane : &image.image_mask_plane, &image.image_mask_plane };
		for ( int i = 0; i < 2; ++i )
			if ( masks[i]->texture.texture_id || masks[i]->fill )
			{
				result.masks[i] = masks[i]->empty ? -1.f : masks[i]->texture.texture_id ? 1.f : 2.f;
				result.masks[i + 2] = static_cast<float>( masks[i]->fill ? masks[i]->fill : masks[i]->clip );
				if ( !masks[i]->empty ) valid = build_alpha_coverage_plane( *masks[i], camera, width, height, plane_distance, result.planes[i + 2] ) && valid;
			}
		if ( !valid ) result.control[3] = -1.0f;
		return result;
	}

	struct FeSdl3GpuStencilUniforms
	{
		float control[4];
		float masks[4];
		FeSdl3GpuCoveragePlane planes[4];
		float inside_color[4];
		float outside_color[4];
	};

	void push_stencil_uniforms( SDL_GPUCommandBuffer *command_buffer, const FeRenderGeometry &image,
		const FePerspectiveCamera &camera, int width, int height, float plane_distance )
	{
		if ( image.stencils.empty() ) return;
		std::vector<FeSdl3GpuStencilUniforms> stencils;
		stencils.reserve( image.stencils.size() );
		for ( const auto &stencil : image.stencils )
		{
			FeRenderGeometry shape;
			shape.cutout_mode = FeRenderCutoutSource;
			shape.image_plane = stencil.image;
			shape.image_mask_plane = stencil.mask;
			const FeSdl3GpuCoverageUniforms coverage = build_alpha_coverage_uniforms( shape, camera, width, height, plane_distance );
			FeSdl3GpuStencilUniforms uniforms = {};
			std::copy( coverage.control, coverage.control + 4, uniforms.control );
			std::copy( coverage.masks, coverage.masks + 4, uniforms.masks );
			std::copy( coverage.planes, coverage.planes + 4, uniforms.planes );
			uniforms.control[0] = stencil.invert ? 1.f : 0.f;
			uniforms.control[2] = stencil.complementary ? 1.f : 0.f;
			if ( stencil.complementary )
			{
				std::copy( stencil.inside_color, stencil.inside_color + 4, uniforms.inside_color );
				std::copy( stencil.outside_color, stencil.outside_color + 4, uniforms.outside_color );
			}
			if ( stencil.image.empty || !stencil.image.texture.texture_id ) uniforms.control[3] = -1.f;
			stencils.push_back( uniforms );
		}
		SDL_PushGPUFragmentUniformData( command_buffer, 3, stencils.data(),
			static_cast<Uint32>( stencils.size() * sizeof( stencils[0] ) ) );
	}


	const char *get_builtin_image_fragment_shader_name( int mode )
	{
		switch ( mode )
		{
			case FeBlend::Alpha: return "__alpha_fragment__";
			case FeBlend::Add: return "__add_fragment__";
			case FeBlend::Subtract: return "__subtract_fragment__";
			case FeBlend::Screen: return "__screen_fragment__";
			case FeBlend::Multiply: return "__multiply_fragment__";
			case FeBlend::Overlay: return "__overlay_fragment__";
			case FeBlend::Premultiplied: return "__premultiplied_fragment__";
			case FeBlend::IgnoreAlpha: return "__ignore_alpha_fragment__";
			case FeBlend::InvertAlpha: return "__invert_alpha_fragment__";
			case FeBlend::InvertRGB: return "__invert_rgb_fragment__";
			case FeBlend::None: return "__none_fragment__";
			default: return "__fragment__";
		}
	}

	SDL_GPUBlendFactor to_sdl_blend_factor( FeBlend::Factor factor )
	{
		switch ( factor )
		{
			case FeBlend::Zero: return SDL_GPU_BLENDFACTOR_ZERO;
			case FeBlend::One: return SDL_GPU_BLENDFACTOR_ONE;
			case FeBlend::SrcAlpha: return SDL_GPU_BLENDFACTOR_SRC_ALPHA;
			case FeBlend::OneMinusSrcAlpha: return SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
			case FeBlend::SrcColor: return SDL_GPU_BLENDFACTOR_SRC_COLOR;
			case FeBlend::OneMinusSrcColor: return SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR;
			case FeBlend::DstColor: return SDL_GPU_BLENDFACTOR_DST_COLOR;
			case FeBlend::OneMinusDstColor: return SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR;
			case FeBlend::DstAlpha: return SDL_GPU_BLENDFACTOR_DST_ALPHA;
			case FeBlend::OneMinusDstAlpha: return SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA;
			default: return SDL_GPU_BLENDFACTOR_ONE;
		}
	}

	SDL_GPUBlendOp to_sdl_blend_op( FeBlend::Equation equation )
	{
		switch ( equation )
		{
			case FeBlend::ReverseSubtractEquation: return SDL_GPU_BLENDOP_REVERSE_SUBTRACT;
			case FeBlend::AddEquation:
			default:
				return SDL_GPU_BLENDOP_ADD;
		}
	}

	SDL_GPUColorTargetBlendState make_gpu_blend_state( int mode )
	{
		const FeBlend::State state = FeBlend::get_state( mode );

		SDL_GPUColorTargetBlendState blend_state = {};
		blend_state.color_write_mask =
			SDL_GPU_COLORCOMPONENT_R |
			SDL_GPU_COLORCOMPONENT_G |
			SDL_GPU_COLORCOMPONENT_B |
			SDL_GPU_COLORCOMPONENT_A;
		blend_state.enable_color_write_mask = true;
		blend_state.enable_blend = state.enable_blend;
		blend_state.src_color_blendfactor = to_sdl_blend_factor( state.src_color_factor );
		blend_state.dst_color_blendfactor = to_sdl_blend_factor( state.dst_color_factor );
		blend_state.color_blend_op = to_sdl_blend_op( state.color_equation );
		blend_state.src_alpha_blendfactor = to_sdl_blend_factor( state.src_alpha_factor );
		blend_state.dst_alpha_blendfactor = to_sdl_blend_factor( state.dst_alpha_factor );
		blend_state.alpha_blend_op = to_sdl_blend_op( state.alpha_equation );

		return blend_state;
	}

	enum DepthPipelineMode
	{
		DepthPipelineNone = 0,
		DepthPipelineWrite = 1,
		DepthPipelineTestOnly = 2,
		DepthPipelineNoTarget = 3
	};

	int get_depth_pipeline_index( bool zbuffer, bool translucent, bool has_depth_target )
	{
		if ( !has_depth_target )
			return DepthPipelineNoTarget;

		if ( !zbuffer )
			return DepthPipelineNone;

		return translucent ? DepthPipelineTestOnly : DepthPipelineWrite;
	}

	void configure_pipeline_depth_state( SDL_GPUGraphicsPipelineCreateInfo &pipeline_info, int depth_mode )
	{
		const bool has_depth_target = ( depth_mode != DepthPipelineNoTarget );
		const bool depth_test = ( depth_mode == DepthPipelineWrite || depth_mode == DepthPipelineTestOnly );
		pipeline_info.target_info.depth_stencil_format = has_depth_target
			? SDL_GPU_TEXTUREFORMAT_D32_FLOAT : SDL_GPU_TEXTUREFORMAT_INVALID;
		pipeline_info.target_info.has_depth_stencil_target = has_depth_target;
		pipeline_info.depth_stencil_state.enable_depth_test = depth_test;
		pipeline_info.depth_stencil_state.enable_depth_write = ( depth_mode == DepthPipelineWrite );
		pipeline_info.depth_stencil_state.compare_op =
			depth_test ? SDL_GPU_COMPAREOP_LESS_OR_EQUAL : SDL_GPU_COMPAREOP_ALWAYS;
	}

	bool geometry_needs_depth( const std::vector<FeRenderGeometry> &geometry )
	{
		for ( const FeRenderGeometry &image : geometry )
			if ( image.zbuffer )
				return true;

		return false;
	}

	bool geometry_uses_translucent_depth_pipeline( const FeRenderGeometry &image )
	{
		if ( !image.zbuffer )
			return false;

		if ( image.geometry_kind == FeRenderGeometryObjectPbr )
			return image.pbr_material.alpha_mode == FeRenderPbrAlphaBlend;

		return image.textured &&
			( ( image.blend_mode == FeBlend::Alpha ) || ( image.blend_mode == FeBlend::Premultiplied ) );
	}

	bool parse_custom_uniforms(
		const std::string &source,
		std::vector<ParsedCustomUniform> &uniforms,
		std::string &stripped_source )
	{
		static const std::regex uniform_regex(
			"\\buniform\\s+(float|int|bool|vec2|vec3|vec4|sampler2D)\\s+([^;]+);" );
		static const std::regex name_regex(
			"^\\s*([A-Za-z_][A-Za-z0-9_]*)\\s*(?:=\\s*([\\s\\S]+))?\\s*$" );
		static const std::regex comment_regex( "//[^\\n]*|/\\*[\\s\\S]*?\\*/" );
		static const std::regex directive_regex(
			"^\\s*#\\s*(version\\b|extension\\s+GL_EXT_gpu_shader4\\b)" );

		// Ignore declarations in comments, retaining line breaks for diagnostics.
		std::string uncommented = source;
		for ( std::sregex_iterator i( source.begin(), source.end(), comment_regex ), end; i != end; ++i )
		{
			for ( std::size_t j = i->position(); j < static_cast<std::size_t>( i->position() + i->length() ); ++j )
				if ( uncommented[j] != '\n' )
					uncommented[j] = ' ';
		}

		std::stringstream input( uncommented );
		std::string line;
		std::string declarations;
		uniforms.clear();

		while ( std::getline( input, line ) )
		{
			if ( std::regex_search( line, directive_regex ) )
				declarations += "\n";
			else
				declarations += line + "\n";
		}

		stripped_source.clear();
		std::size_t start = 0;
		for ( std::sregex_iterator i( declarations.begin(), declarations.end(), uniform_regex ), end; i != end; ++i )
		{
			stripped_source.append( declarations, start, i->position() - start );
			const std::string type = ( *i )[1].str();
			const std::string names = ( *i )[2].str();
			std::size_t name_start = 0;
			int depth = 0;
			for ( std::size_t j = 0; j <= names.size(); ++j )
			{
				if ( j < names.size() )
				{
					const char c = names[j];
					if ( c == '(' || c == '[' ) ++depth;
					if ( c == ')' || c == ']' ) --depth;
					if ( c != ',' || depth != 0 )
						continue;
				}
				const std::string name = names.substr( name_start, j - name_start );
				std::smatch match;
				if ( !std::regex_match( name, match, name_regex ) || depth != 0 )
				{
					FeLog() << "SDL: custom_shader: unsupported uniform declaration: " << name << std::endl;
					return false;
				}
				ParsedCustomUniform uniform = {};
				uniform.type = type;
				uniform.name = match[1].str();
				uniform.default_value = trim( match[2].str() );
				for ( char &c : uniform.default_value )
					if ( c == '\n' || c == '\r' ) c = ' ';
				uniform.sampler = ( type == "sampler2D" );
				uniforms.push_back( uniform );
				name_start = j + 1;
			}
			const std::string declaration = i->str();
			stripped_source.append( std::count( declaration.begin(), declaration.end(), '\n' ), '\n' );
			start = i->position() + i->length();
		}
		stripped_source.append( declarations, start, std::string::npos );

		return true;
	}

	bool parse_custom_varyings(
		const std::string &source,
		std::vector<ParsedCustomVarying> &varyings,
		std::string &stripped_source )
	{
		static const std::regex varying_regex(
			"^\\s*varying\\s+(float|vec2|vec3|vec4)\\s+([A-Za-z_][A-Za-z0-9_]*)\\s*;\\s*$" );

		std::stringstream input( source );
		std::string line;
		stripped_source.clear();
		varyings.clear();

		while ( std::getline( input, line ) )
		{
			std::smatch match;
			if ( std::regex_match( line, match, varying_regex ) )
			{
				ParsedCustomVarying varying = {};
				varying.type = match[ 1 ].str();
				varying.name = match[ 2 ].str();
				varyings.push_back( varying );
				continue;
			}

			stripped_source += line;
			stripped_source += "\n";
		}

		return true;
	}

	std::string build_custom_uniform_value( const std::string &type, int slot, int components, const std::string &default_value )
	{
		std::ostringstream stream;
		if ( !default_value.empty() )
			stream << "(custom_ubo.supplied[" << slot / 4 << "]." << "xyzw"[slot % 4] << " != 0.0 ? ";
		stream << type << "(custom_ubo.values[" << slot << "].";

		switch ( components )
		{
			case 1: stream << "x"; break;
			case 2: stream << "xy"; break;
			case 3: stream << "xyz"; break;
			case 4:
			default:
				stream << "xyzw";
				break;
		}

		stream << ")";
		if ( !default_value.empty() ) stream << " : " << type << "(" << default_value << "))";

		return stream.str();
	}

	std::size_t get_letterbox_vertex_count( const FeRenderGeometry &image )
	{
		std::size_t count = 0;
		if ( image.letterbox )
		{
			const FeRenderVertex *vertices = image.get_vertex_data();
			while ( count < image.get_vertex_count() && vertices[count].nx != 0.f ) ++count;
		}
		return count;
	}

	void get_geometry_size( const FeRenderGeometry &image, float &width, float &height, bool letterbox = false )
	{
		width = 0.0f;
		height = 0.0f;
		const FeRenderVertex *vertices = image.get_vertex_data();
		std::size_t letterbox_count = get_letterbox_vertex_count( image );
		std::size_t vertex_count = letterbox ? letterbox_count : image.get_vertex_count() - letterbox_count;
		if ( !vertices || vertex_count == 0 )
			return;
		if ( !letterbox ) vertices += letterbox_count;

		float min_x = vertices[0].x;
		float max_x = vertices[0].x;
		float min_y = vertices[0].y;
		float max_y = vertices[0].y;

		for ( std::size_t i = 0; i < vertex_count; ++i )
		{
			const FeRenderVertex &vertex = vertices[i];
			min_x = std::min( min_x, vertex.x );
			max_x = std::max( max_x, vertex.x );
			min_y = std::min( min_y, vertex.y );
			max_y = std::max( max_y, vertex.y );
		}

		width = max_x - min_x;
		height = max_y - min_y;
	}

	bool is_cubemap_cross_size( unsigned int width, unsigned int height, unsigned int &face_size )
	{
		face_size = 0;
		if ( width == 0 || height == 0 || ( width % 4 ) != 0 || ( height % 3 ) != 0 )
			return false;

		face_size = width / 4;
		return face_size > 0 && face_size == ( height / 3 );
	}

	std::uint64_t compute_vertex_stream_hash( const std::vector<FeRenderVertex> &vertices )
	{
		std::uint64_t hash = 1469598103934665603ULL;
		hash = hash_combine( hash, static_cast<std::uint64_t>( vertices.size() ) );
		for ( const FeRenderVertex &vertex : vertices )
		{
			hash = hash_float_bits( hash, vertex.x );
			hash = hash_float_bits( hash, vertex.y );
			hash = hash_float_bits( hash, vertex.z );
			hash = hash_float_bits( hash, vertex.u );
			hash = hash_float_bits( hash, vertex.v );
			hash = hash_float_bits( hash, vertex.u1 );
			hash = hash_float_bits( hash, vertex.v1 );
			hash = hash_float_bits( hash, vertex.nx );
			hash = hash_float_bits( hash, vertex.ny );
			hash = hash_float_bits( hash, vertex.nz );
			hash = hash_float_bits( hash, vertex.tx );
			hash = hash_float_bits( hash, vertex.ty );
			hash = hash_float_bits( hash, vertex.tz );
			hash = hash_float_bits( hash, vertex.tw );
			hash = hash_combine( hash, static_cast<std::uint64_t>( vertex.r ) );
			hash = hash_combine( hash, static_cast<std::uint64_t>( vertex.g ) );
			hash = hash_combine( hash, static_cast<std::uint64_t>( vertex.b ) );
			hash = hash_combine( hash, static_cast<std::uint64_t>( vertex.a ) );
		}
		return hash;
	}


	float compute_plane_distance( const FePerspectiveCamera &camera, int viewport_height )
	{
		const float safe_height = ( viewport_height > 0 ) ? static_cast<float>( viewport_height ) : 1.0f;
		const float fov_radians = camera.fov_y_degrees * 3.14159265358979323846f / 180.0f;
		const float tan_half_fov = std::tan( fov_radians * 0.5f );
		const float auto_plane_distance = ( tan_half_fov > 0.0f ) ? ( safe_height * 0.5f ) / tan_half_fov : safe_height;
		float plane_distance = ( camera.default_plane_z > camera.near_plane ) ? camera.default_plane_z : auto_plane_distance;
		if ( plane_distance <= camera.near_plane )
			plane_distance = camera.near_plane + 1.0f;
		return plane_distance;
	}

	bool extend_stencil_bounds( CompositorBounds &bounds, const FePerspectiveCamera &camera,
		int width, int height, float distance, double x, double y, double z )
	{
		const double vx = x - width * 0.5, vy = height * 0.5 - y, vz = z - distance;
		const float *m = camera.projection.m;
		const double w = m[3] * vx + m[7] * vy + m[11] * vz + m[15];
		if ( !std::isfinite( w ) || w <= 0.0 ) return false;
		const float px = width * 0.5 * ( ( m[0] * vx + m[4] * vy + m[8] * vz + m[12] ) / w + 1.0 );
		const float py = height * 0.5 * ( 1.0 - ( m[1] * vx + m[5] * vy + m[9] * vz + m[13] ) / w );
		if ( !std::isfinite( px ) || !std::isfinite( py ) ) return false;
		if ( !bounds.valid )
		{
			bounds.left = bounds.right = px;
			bounds.top = bounds.bottom = py;
			bounds.valid = true;
		}
		else
		{
			bounds.left = std::min( bounds.left, px );
			bounds.right = std::max( bounds.right, px );
			bounds.top = std::min( bounds.top, py );
			bounds.bottom = std::max( bounds.bottom, py );
		}
		return true;
	}

	// Extend the plane by the half-texel filter footprint, in its own local coordinates.
	bool stencil_local_extent( const FeRenderImagePlane &plane, int side, double &extent )
	{
		const double source = plane.source_border[side], dest = plane.dest_border[side];
		const int opposite = ( side + 2 ) % 4;
		const double size = ( side % 2 ) ? plane.texture.height : plane.texture.width;
		if ( !std::isfinite( size ) || size <= 0.0 || source < 0.0 || dest < 0.0 ) return false;
		extent = 0.0;
		if ( dest > 0.0 )
		{
			if ( source <= 0.0 ) return false;
			extent = plane.texture.smooth ? 0.5 * dest / ( size * source ) : 0.0;
		}
		else if ( source == 0.0 )
		{
			const double numerator = 1.0 - source - plane.source_border[opposite];
			const double denominator = 1.0 - dest - plane.dest_border[opposite];
			if ( numerator <= 0.0 || denominator <= 0.0 ) return false;
			extent = plane.texture.smooth ? 0.5 * denominator / ( size * numerator ) : 0.0;
		}
		return std::isfinite( extent );
	}

	CompositorBounds stencil_plane_bounds( const FeRenderGeometry::Stencil &stencil,
		const FePerspectiveCamera &camera, int width, int height, float distance )
	{
		CompositorBounds result;
		// A combined mask/letterbox can extend beyond the image plane.
		if ( stencil.image.empty || !stencil.image.texture.texture_id ||
			stencil.mask.texture.texture_id || stencil.mask.fill ) return result;
		const FeRenderImagePlane &plane = stencil.image;
		double extent[4];
		for ( int i = 0; i < 4; ++i )
			if ( !stencil_local_extent( plane, i, extent[i] ) ) return result;
		for ( int i = 0; i < 4; ++i )
		{
			const double u = ( i & 1 ) ? 1.0 + extent[2] : -extent[0];
			const double v = ( i & 2 ) ? 1.0 + extent[3] : -extent[1];
			double p[3];
			for ( int axis = 0; axis < 3; ++axis )
				p[axis] = plane.points[axis] +
					u * ( double( plane.points[axis + 3] ) - plane.points[axis] ) +
					v * ( double( plane.points[axis + 6] ) - plane.points[axis] );
			if ( !extend_stencil_bounds( result, camera, width, height, distance, p[0], p[1], p[2] ) )
				return CompositorBounds();
		}
		// Retain the boundary and neighbouring pixels needed by analytical coverage.
		constexpr float filter_guard = 2.f;
		result.left -= filter_guard;
		result.right += filter_guard;
		result.top -= filter_guard;
		result.bottom += filter_guard;
		return result;
	}

	CompositorBounds stencil_drawable_bounds( const FeRenderGeometry &image,
		const FePerspectiveCamera &camera, int width, int height, float distance )
	{
		CompositorBounds result;
		const FeRenderVertex *vertices = image.get_vertex_data();
		const std::size_t count = image.get_vertex_count();
		if ( !count || !vertices ) return result;
		float lo[3] = { vertices[0].x, vertices[0].y, vertices[0].z };
		float hi[3] = { lo[0], lo[1], lo[2] };
		for ( std::size_t i = 1; i < count; ++i )
		{
			const float p[3] = { vertices[i].x, vertices[i].y, vertices[i].z };
			for ( int a = 0; a < 3; ++a )
			{
				lo[a] = std::min( lo[a], p[a] );
				hi[a] = std::max( hi[a], p[a] );
			}
		}
		for ( int i = 0; i < 8; ++i )
			if ( !extend_stencil_bounds( result, camera, width, height, distance,
				i & 1 ? hi[0] : lo[0], i & 2 ? hi[1] : lo[1], i & 4 ? hi[2] : lo[2] ) )
				return CompositorBounds();
		return result;
	}

	bool can_combine_stencil( const FeRenderGeometry &image )
	{
		return image.stencils.size() == 1 && image.stencils[0].source &&
			!image.stencils[0].complementary &&
			image.geometry_kind == FeRenderGeometryLegacy2d &&
			image.blend_mode == FeBlend::Alpha && !image.zbuffer &&
			!image.shader && !image.custom_shader && !image.cutout_mode &&
			!image.uses_mask_shader() && !image.has_external_vertices() &&
			!image.texture_premultiplied && !image.vertices.empty();
	}

	bool matching_stencil_geometry( const FeRenderGeometry &a, const FeRenderGeometry &b )
	{
		if ( !can_combine_stencil( b ) || a.stencils[0].source != b.stencils[0].source ||
			a.stencils[0].invert == b.stencils[0].invert ||
			a.texture_id != b.texture_id || a.texture_source_type != b.texture_source_type ||
			a.texture_content_version != b.texture_content_version || a.textured != b.textured ||
			a.texture_repeated != b.texture_repeated || a.texture_smooth != b.texture_smooth ||
			a.texture_mipmap != b.texture_mipmap || a.texture_aniso != b.texture_aniso ||
			a.texture_width != b.texture_width || a.texture_height != b.texture_height ||
			a.clip_enabled != b.clip_enabled || a.clip_x != b.clip_x || a.clip_y != b.clip_y ||
			a.clip_width != b.clip_width || a.clip_height != b.clip_height ||
			a.vertices.size() != b.vertices.size() ) return false;
		const FeRenderVertex &ac = a.vertices.front(), &bc = b.vertices.front();
		for ( std::size_t i = 0; i < a.vertices.size(); ++i )
		{
			const FeRenderVertex &av = a.vertices[i], &bv = b.vertices[i];
			if ( av.x != bv.x || av.y != bv.y || av.z != bv.z || av.u != bv.u || av.v != bv.v ||
				av.u1 != bv.u1 || av.v1 != bv.v1 ||
				av.r != ac.r || av.g != ac.g || av.b != ac.b || av.a != ac.a ||
				bv.r != bc.r || bv.g != bc.g || bv.b != bc.b || bv.a != bc.a ) return false;
		}
		return true;
	}

	void premultiply_stencil_color( const FeRenderVertex &v, float *color )
	{
		color[3] = v.a / 255.f;
		color[0] = v.r / 255.f * color[3];
		color[1] = v.g / 255.f * color[3];
		color[2] = v.b / 255.f * color[3];
	}

	void combine_complementary_stencils( std::vector<FeRenderGeometry> &geometry,
		const FePerspectiveCamera &camera, int width, int height, float distance )
	{
		for ( std::size_t i = 0; i < geometry.size(); ++i )
		{
			FeRenderGeometry &a = geometry[i];
			if ( !can_combine_stencil( a ) ) continue;
			const CompositorBounds bounds = stencil_drawable_bounds( a, camera, width, height, distance );
			if ( !bounds.valid ) continue;
			for ( std::size_t j = i + 1; j < geometry.size(); ++j )
			{
				FeRenderGeometry &b = geometry[j];
				if ( matching_stencil_geometry( a, b ) )
				{
					FeRenderGeometry::Stencil &stencil = a.stencils[0];
					stencil.complementary = true;
					premultiply_stencil_color( a.vertices.front(), stencil.invert ? stencil.outside_color : stencil.inside_color );
					premultiply_stencil_color( b.vertices.front(), stencil.invert ? stencil.inside_color : stencil.outside_color );
					stencil.invert = false;
					for ( FeRenderVertex &v : a.vertices )
						v.r = v.g = v.b = v.a = 255;
					geometry.erase( geometry.begin() + j );
					break;
				}
				// Never move across an overlapping geometry or unbounded custom shader.
				if ( b.shader || b.custom_shader || b.geometry_kind != FeRenderGeometryLegacy2d ||
					bounds.overlaps( stencil_drawable_bounds( b, camera, width, height, distance ) ) )
					break;
			}
		}
	}
	void optimize_stencils( std::vector<FeRenderGeometry> &geometry, const FePerspectiveCamera &camera,
		int width, int height )
	{
		if ( width <= 0 || height <= 0 ) return;
		struct CachedStencil
		{
			const void *source;
			CompositorBounds bounds;
		};
		std::vector<CachedStencil> cache;
		const float distance = compute_plane_distance( camera, height );
		std::size_t write_index = 0;
		bool has_stencils = false;
		for ( std::size_t read_index = 0; read_index < geometry.size(); ++read_index )
		{
			FeRenderGeometry &image = geometry[read_index];
			if ( can_combine_stencil( image ) )
			{
				const CompositorBounds bounds = stencil_drawable_bounds( image, camera, width, height, distance );
				const FeRenderGeometry::Stencil &stencil = image.stencils.front();
				std::size_t index = 0;
				while ( index < cache.size() && cache[index].source != stencil.source ) ++index;
				if ( index == cache.size() )
					cache.push_back( { stencil.source, stencil_plane_bounds( stencil, camera, width, height, distance ) } );
				if ( !bounds.overlaps( cache[index].bounds ) )
				{
					if ( !stencil.invert ) continue;
					image.stencils.clear();
				}
				else has_stencils = true;
			}
			if ( write_index != read_index ) geometry[write_index] = std::move( image );
			++write_index;
		}
		geometry.resize( write_index );
		if ( has_stencils ) combine_complementary_stencils( geometry, camera, width, height, distance );
	}

	bool is_srgb_texture_format( SDL_GPUTextureFormat format )
	{
		return format == SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB
			|| format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB;
	}

	Vec3f to_view_position( const Vec3f &world_position, int viewport_width, int viewport_height, float plane_distance )
	{
		return Vec3f(
			world_position.x - ( static_cast<float>( viewport_width ) * 0.5f ),
			( static_cast<float>( viewport_height ) * 0.5f ) - world_position.y,
			world_position.z - plane_distance );
	}

	Vec3f to_view_direction( const Vec3f &world_direction )
	{
		Vec3f direction( world_direction.x, -world_direction.y, world_direction.z );
		const float length_sq =
			direction.x * direction.x +
			direction.y * direction.y +
			direction.z * direction.z;
		if ( length_sq <= 1.0e-8f )
			return Vec3f( 0.0f, 0.0f, -1.0f );

		const float inv_length = 1.0f / std::sqrt( length_sq );
		return Vec3f( direction.x * inv_length, direction.y * inv_length, direction.z * inv_length );
	}

	Uint32 get_mip_level_count( Uint32 width, Uint32 height )
	{
		Uint32 levels = 1;
		while ( width > 1 || height > 1 )
		{
			width = std::max<Uint32>( 1, width / 2 );
			height = std::max<Uint32>( 1, height / 2 );
			levels++;
		}
		return levels;
	}

	void push_mask_uniforms( SDL_GPUCommandBuffer *command_buffer, const FeRenderGeometry &image,
		float output_mode, const FePerspectiveCamera &camera, int width, int height )
	{
		float data[24] = {};
		std::memcpy( data, image.mask_rect, sizeof( image.mask_rect ) );
		std::memcpy( data + 4, image.mask_border, sizeof( image.mask_border ) );
		data[8] = image.mask_texture.width;
		data[9] = image.mask_texture.height;
		data[10] = image.mask_scale;
		data[11] = output_mode;
		// A negative mapping mode draws letterboxing without sampling a mask.
		if ( !image.mask_enabled )
			data[15] = -1.f;
		else if ( image.letterbox )
		{
			FeRenderImagePlane plane;
			std::copy( image.mask_points, image.mask_points + 9, plane.points );
			FeSdl3GpuCoveragePlane mapping;
			if ( build_alpha_coverage_plane( plane, camera, width, height, compute_plane_distance( camera, height ), mapping ) )
				for ( int i = 0; i < 3; ++i )
					for ( int j = 0; j < 3; ++j ) data[12 + i * 4 + j] = mapping.inverse[i][j] * ( i < 2 ? image.mask_size[i] : 1.f );
			data[15] = 1.f;
			data[19] = 1.f / camera.near_plane;
			data[23] = 1.f / camera.far_plane;
		}
		SDL_PushGPUFragmentUniformData( command_buffer, 1, data, sizeof( data ) );
	}

	std::string add_mask_vertex_shader( std::string source, bool custom=false, int image_size_slot = -1 )
	{
		const std::string name = get_shader_identifier( source, "fe_mask" );
		const std::string ubo = custom ? "custom_ubo" : "ubo";
		std::vector<ShaderReplacement> replacements;
		if ( custom )
			replacements.push_back( { "gl_VertexIndex", "(" + name + "_fill.x != 0.0 ? int(" + name +
				"_fill.z) + int(custom_ubo.vertex_offset) : gl_VertexIndex)" } );
		if ( image_size_slot >= 0 )
		{
			std::string value = "custom_ubo.values[" + std::to_string( image_size_slot ) + "]";
			replacements.push_back( { value, "(" + name + "_fill.x != 0.0 && custom_ubo.letterbox_size.w != 0.0 ? "
				"vec4(custom_ubo.letterbox_size.xy, 0.0, 0.0) : " + value + ")" } );
		}
		replace_shader_text( source, replacements );
		const std::size_t start = source.find( '\n' ) + 1;
		source.insert( start, "layout(location = 3) in vec2 " + name + "_point;\n"
			"layout(location = 4) in vec3 " + name + "_fill;\n"
			"layout(location = 9) centroid out vec3 " + name + "_coord;\n"
			"layout(location = 10) centroid noperspective out vec2 " + name + "_screen;\n"
			"layout(location = 11) out vec2 " + name + "_center;\n#define main " + name + "_main\n" );
		source += "\n#undef main\nvoid main() { " + name + "_coord = vec3(" + name + "_point, " + name + "_fill.x);\n"
			+ name + "_center = " + name + "_point;\n"
			"if (" + name + "_fill.y == 0.0) " + name + "_main();\nelse {\n"
			"vec3 view_position = vec3(in_position.x - " + ubo + ".viewport_width * 0.5, " +
			ubo + ".viewport_height * 0.5 - in_position.y, in_position.z - " + ubo + ".plane_distance);\n"
			"gl_Position = " + ubo + ".projection * vec4(" + ( custom ? "in_position" : "view_position" ) + ", 1.0);\n}\n"
			"if (" + name + "_fill.x != 0.0) out_color = in_color;\n"
			+ name + "_screen = (gl_Position.xy / gl_Position.w * vec2(0.5, -0.5) + 0.5) * vec2(" +
			ubo + ".viewport_width, " + ubo + ".viewport_height);\n}\n";
		return source;
	}


	// Split coplanar letterboxed masks at the nine-patch boundaries, so the
	// fragment shader can interpolate the mask coordinates directly.
	bool can_build_mask_mesh( const FeRenderGeometry &image )
	{
		if ( !image.mask_enabled || !image.letterbox || !image.textured
			|| image.custom_shader || image.cutout_mode || !image.stencils.empty() || image.zbuffer
			|| image.geometry_kind != FeRenderGeometryLegacy2d || image.blend_mode != FeBlend::Alpha
			|| !image.mask_texture.texture_id || image.mask_scale <= 0
			|| image.texture_width <= 0 || image.texture_height <= 0
			|| image.mask_texture.width <= 0 || image.mask_texture.height <= 0
			|| image.get_vertex_count() == 0 || image.get_vertex_count() % 3 != 0 )
			return false;

		const float *points = image.mask_points;
		float determinant = ( points[3] - points[0] ) * ( points[7] - points[1] )
			- ( points[4] - points[1] ) * ( points[6] - points[0] );
		if ( determinant == 0 || points[2] != points[5] || points[2] != points[8]
			|| points[4] != points[1] || points[6] != points[0] )
			return false;

		for ( int axis = 0; axis < 2; axis++ )
		{
			float extent = image.mask_rect[axis + 2];
			if ( !( extent > 0 ) || image.mask_size[axis] <= 0
				|| ( image.mask_border[axis] + image.mask_border[axis + 2] ) * image.mask_scale > extent )
				return false;
		}

		const FeRenderVertex *vertices = image.get_vertex_data();
		for ( std::size_t i = 0; i < image.get_vertex_count(); i += 3 )
			for ( int j = 0; j < 3; j++ )
				if ( vertices[i+j].z != points[2] || vertices[i+j].r != vertices[i].r
					|| vertices[i+j].g != vertices[i].g || vertices[i+j].b != vertices[i].b
					|| vertices[i+j].a != vertices[i].a || vertices[i+j].nx != vertices[i].nx )
					return false;

		return true;
	}

	struct MaskMeshVertex
	{
		FeRenderVertex vertex;
		float x, y;
	};

	MaskMeshVertex interpolate_mask_vertex( const MaskMeshVertex &first, const MaskMeshVertex &second, float t )
	{
		MaskMeshVertex result = first;
		result.x += ( second.x - first.x ) * t;
		result.y += ( second.y - first.y ) * t;
		result.vertex.x += ( second.vertex.x - first.vertex.x ) * t;
		result.vertex.y += ( second.vertex.y - first.vertex.y ) * t;
		result.vertex.z += ( second.vertex.z - first.vertex.z ) * t;
		result.vertex.u += ( second.vertex.u - first.vertex.u ) * t;
		result.vertex.v += ( second.vertex.v - first.vertex.v ) * t;
		return result;
	}

	void clip_mask_mesh( std::vector<MaskMeshVertex> &polygon, int axis, float line, bool greater )
	{
		if ( polygon.empty() ) return;
		std::vector<MaskMeshVertex> next;
		MaskMeshVertex first = polygon.back();
		float first_dist = ( axis ? first.y : first.x ) - line;
		for ( const MaskMeshVertex &second : polygon )
		{
			float second_dist = ( axis ? second.y : second.x ) - line;
			bool first_inside = greater ? first_dist >= 0 : first_dist <= 0;
			bool second_inside = greater ? second_dist >= 0 : second_dist <= 0;
			if ( first_inside != second_inside )
				next.push_back( interpolate_mask_vertex( first, second, first_dist / ( first_dist - second_dist ) ) );
			if ( second_inside ) next.push_back( second );
			first = second;
			first_dist = second_dist;
		}
		polygon.swap( next );
	}

	bool is_opaque_mask_center( const FeRenderGeometry &image, const FeImageTexture *texture )
	{
		const FeRenderTextureBinding &mask = image.mask_texture;
		if ( !texture || mask.texture_source_type != FeRenderTextureSourceImage || !mask.texture_id
			|| mask.width <= 0 || mask.height <= 0
			|| image.mask_border[0] + image.mask_border[2] != mask.width
			|| image.mask_border[1] + image.mask_border[3] != mask.height )
			return false;

		int x = static_cast<int>( std::floor( image.mask_border[0] - 0.5f ) );
		int y = static_cast<int>( std::floor( image.mask_border[1] - 0.5f ) );
		return texture->get_sample_coverage( x, y, static_cast<int>( mask.width ), static_cast<int>( mask.height ) )
			== FeImageTexture::SampleOpaqueWhite;
	}

	bool is_transparent_triangle( const FeRenderGeometry &image, const FeRenderVertex *vertices, const FeImageTexture &texture, unsigned black_mask = 0 )
	{
		float u = vertices[0].u, v = vertices[0].v;
		if ( u != vertices[1].u || u != vertices[2].u || v != vertices[1].v || v != vertices[2].v )
			return false;
		if ( !( u >= 0 && u <= image.texture_width && v >= 0 && v <= image.texture_height ) )
			return false;

		int x = static_cast<int>( std::floor( u - 0.5f ) );
		int y = static_cast<int>( std::floor( v - 0.5f ) );
		const auto coverage = texture.get_sample_coverage( x, y, static_cast<int>( image.texture_width ), static_cast<int>( image.texture_height ) );
		if ( black_mask != 0 )
			return ( ( black_mask & 1 ) && coverage == FeImageTexture::SampleTransparentBlack ) ||
				( ( black_mask & 2 ) && coverage == FeImageTexture::SampleOpaqueBlack );
		return coverage == FeImageTexture::SampleTransparent || coverage == FeImageTexture::SampleTransparentBlack;
	}

	void build_mask_mesh( const FeRenderGeometry &image, std::vector<FeRenderVertex> &stream,
		std::vector<FeRenderVertex> &opaque, float texture_width, float texture_height, bool opaque_center )
	{
		const float *points = image.mask_points;
		float ax = points[3] - points[0], ay = points[4] - points[1];
		float bx = points[6] - points[0], by = points[7] - points[1];
		float determinant = ax * by - ay * bx;
		float dst[2][4], src[2][4];

		for ( int axis = 0; axis < 2; axis++ )
		{
			float extent = image.mask_rect[axis + 2];
			float size = axis ? image.mask_texture.height : image.mask_texture.width;
			dst[axis][0] = 0;
			dst[axis][1] = image.mask_border[axis] * image.mask_scale;
			dst[axis][2] = extent - image.mask_border[axis + 2] * image.mask_scale;
			dst[axis][3] = extent;
			src[axis][0] = 0;
			src[axis][1] = image.mask_border[axis] / size;
			src[axis][2] = 1 - image.mask_border[axis + 2] / size;
			src[axis][3] = 1;
		}

		const FeRenderVertex *vertices = image.get_vertex_data();
		for ( std::size_t i = 0; i < image.get_vertex_count(); i += 3 )
		{
			std::vector<MaskMeshVertex> triangle;
			for ( int j = 0; j < 3; j++ )
			{
				MaskMeshVertex vertex = { vertices[i+j], 0, 0 };
				float x = vertex.vertex.x - points[0], y = vertex.vertex.y - points[1];
				vertex.x = ( x * by - y * bx ) / determinant * image.mask_size[0] - image.mask_rect[0];
				vertex.y = ( ax * y - ay * x ) / determinant * image.mask_size[1] - image.mask_rect[1];
				vertex.vertex.u /= texture_width;
				vertex.vertex.v /= texture_height;
				triangle.push_back( vertex );
			}
			for ( int y = 0; y < 3; y++ )
				for ( int x = 0; x < 3; x++ )
				{
					float dx = dst[0][x+1] - dst[0][x], dy = dst[1][y+1] - dst[1][y];
					if ( dx <= 0 || dy <= 0 ) continue;
					std::vector<MaskMeshVertex> polygon = triangle;
					clip_mask_mesh( polygon, 0, dst[0][x], true );
					clip_mask_mesh( polygon, 0, dst[0][x+1], false );
					clip_mask_mesh( polygon, 1, dst[1][y], true );
					clip_mask_mesh( polygon, 1, dst[1][y+1], false );
					for ( MaskMeshVertex &vertex : polygon )
					{
						vertex.vertex.u1 = src[0][x] + ( vertex.x - dst[0][x] ) / dx * ( src[0][x+1] - src[0][x] );
						vertex.vertex.v1 = src[1][y] + ( vertex.y - dst[1][y] ) / dy * ( src[1][y+1] - src[1][y] );
						vertex.vertex.ny = 0;
					}
					// A collapsed opaque centre requires no mask sampling.
					std::vector<FeRenderVertex> &destination =
						( opaque_center && x == 1 && y == 1 && triangle[0].vertex.nx == 0.f ) ? opaque : stream;
					for ( std::size_t j = 1; j + 1 < polygon.size(); j++ )
					{
						destination.push_back( polygon[0].vertex );
						destination.push_back( polygon[j].vertex );
						destination.push_back( polygon[j+1].vertex );
					}
				}
		}
	}

	std::string build_mask_fragment_shader( const std::string &name, int slot, bool mesh )
	{
		std::string source = R"(
layout(location = 9) centroid in vec3 fe_mask_coord;
layout(location = 10) centroid noperspective in vec2 fe_mask_screen;
layout(location = 11) in vec2 fe_mask_center;
layout(set = 2, binding = MASK_SLOT) uniform sampler2D fe_mask_texture;
layout(set = 3, binding = 1, std140) uniform fe_mask_Uniforms
{
	vec4 rect;
	vec4 border;
	vec4 config;
	vec4 mapping[3];
} fe_mask_ubo;
)";
		if ( mesh )
			source += R"(
float fe_mask_coverage()
{
	vec2 halfpixel = vec2(0.5) / fe_mask_ubo.config.xy;
	vec4 mask = texture(fe_mask_texture, clamp(fe_mask_center, halfpixel, vec2(1.0) - halfpixel));
	return clamp(dot(mask.rgb, vec3(0.2126, 0.7152, 0.0722)) * mask.a, 0.0, 1.0);
}
)";
		else
			source += R"(
float fe_mask_axis(float point, float extent, float size, float left, float right)
{
	float scale = fe_mask_ubo.config.z;
	float first = left * scale;
	float last = right * scale;
	if (point < first && first > 0.0) return point / scale;
	if (point > extent - last && last > 0.0) return size - (extent - point) / scale;
	float centre = extent - first - last;
	return left + (centre > 0.0 ? (point - first) * max(0.0, size - left - right) / centre : 0.0);
}
float fe_mask_coverage()
{
	if (fe_mask_ubo.mapping[0].w < 0.0) return 1.0;
	vec2 point = fe_mask_center;
	vec2 covered_point = fe_mask_coord.xy;
	if (fe_mask_ubo.mapping[0].w != 0.0)
	{
		mat3 mapping = transpose(mat3(fe_mask_ubo.mapping[0].xyz,
			fe_mask_ubo.mapping[1].xyz, fe_mask_ubo.mapping[2].xyz));
		vec3 local = mapping * vec3(gl_FragCoord.xy, 1.0);
		vec3 covered_local = mapping * vec3(fe_mask_screen, 1.0);
		if (covered_local.z < fe_mask_ubo.mapping[2].w || covered_local.z > fe_mask_ubo.mapping[1].w) return 0.0;
		point = local.xy / local.z;
		covered_point = covered_local.xy / covered_local.z;
	}
	point -= fe_mask_ubo.rect.xy;
	covered_point -= fe_mask_ubo.rect.xy;
	vec2 extent = fe_mask_ubo.rect.zw;
	vec2 size = fe_mask_ubo.config.xy;
	if (any(lessThanEqual(extent, vec2(0.0))) || any(lessThanEqual(size, vec2(0.0))) ||
		any(lessThan(covered_point, vec2(0.0))) || any(greaterThan(covered_point, extent))) return 0.0;
	vec2 pixel = vec2(
		fe_mask_axis(point.x, extent.x, size.x, fe_mask_ubo.border.x, fe_mask_ubo.border.z),
		fe_mask_axis(point.y, extent.y, size.y, fe_mask_ubo.border.y, fe_mask_ubo.border.w));
	vec2 uv = clamp(pixel / size, vec2(0.5) / size, vec2(1.0) - vec2(0.5) / size);
	vec4 mask = texture(fe_mask_texture, uv);
	return clamp(dot(mask.rgb, vec3(0.2126, 0.7152, 0.0722)) * mask.a, 0.0, 1.0);
}
)";
		replace_shader_text( source, { { "MASK_SLOT", std::to_string( slot ) }, { "fe_mask", name } } );
		return source;
	}

	std::string build_builtin_vertex_shader()
	{
		return
			"#version 450\n"
			"layout(location = 0) in vec3 in_position;\n"
			"layout(location = 1) in vec2 in_texcoord;\n"
			"layout(location = 2) in vec4 in_color;\n"
			"layout(location = 0) out vec2 frag_texcoord;\n"
			"layout(location = 1) out vec4 frag_color;\n"
			"layout(set = 1, binding = 0) uniform DrawUniforms\n"
			"{\n"
			"\tmat4 projection;\n"
			"\tfloat viewport_width;\n"
			"\tfloat viewport_height;\n"
			"\tfloat plane_distance;\n"
			"\tfloat reserved;\n"
			"} ubo;\n"
			"void main()\n"
			"{\n"
			"\tvec3 view_position = vec3(\n"
			"\t\tin_position.x - ( ubo.viewport_width * 0.5 ),\n"
			"\t\t( ubo.viewport_height * 0.5 ) - in_position.y,\n"
			"\t\t-( ubo.plane_distance - in_position.z ) );\n"
			"\tgl_Position = ubo.projection * vec4( view_position, 1.0 );\n"
			"\tfrag_texcoord = in_texcoord;\n"
			"\tfrag_color = in_color;\n"
			"}\n";
	}

	// Vertex shader for custom and default-blend fragment shaders that come without
	// their own vertex shader. Its outputs match the inputs these fragment shaders
	// declare (vec4 texcoord0 at location 0, colour at 1, texcoord1-7 at 2-8), and it
	// uses the same uniform block as the builtin vertex shader. Metal (and therefore
	// MoltenVK) rejects pipelines whose vertex outputs don't match the fragment inputs.
	std::string build_builtin_custom_vertex_shader()
	{
		return
			"#version 450\n"
			"layout(location = 0) in vec3 in_position;\n"
			"layout(location = 1) in vec2 in_texcoord;\n"
			"layout(location = 2) in vec4 in_color;\n"
			"layout(location = 0) out vec4 out_texcoord0;\n"
			"layout(location = 1) out vec4 out_color;\n"
			"layout(location = 2) out vec4 out_texcoord1;\n"
			"layout(location = 3) out vec4 out_texcoord2;\n"
			"layout(location = 4) out vec4 out_texcoord3;\n"
			"layout(location = 5) out vec4 out_texcoord4;\n"
			"layout(location = 6) out vec4 out_texcoord5;\n"
			"layout(location = 7) out vec4 out_texcoord6;\n"
			"layout(location = 8) out vec4 out_texcoord7;\n"
			"layout(set = 1, binding = 0) uniform DrawUniforms\n"
			"{\n"
			"\tmat4 projection;\n"
			"\tfloat viewport_width;\n"
			"\tfloat viewport_height;\n"
			"\tfloat plane_distance;\n"
			"\tfloat reserved;\n"
			"} ubo;\n"
			"void main()\n"
			"{\n"
			"\tvec3 view_position = vec3(\n"
			"\t\tin_position.x - ( ubo.viewport_width * 0.5 ),\n"
			"\t\t( ubo.viewport_height * 0.5 ) - in_position.y,\n"
			"\t\t-( ubo.plane_distance - in_position.z ) );\n"
			"\tgl_Position = ubo.projection * vec4( view_position, 1.0 );\n"
			"\tout_texcoord0 = vec4( in_texcoord, 0.0, 1.0 );\n"
			"\tout_color = in_color;\n"
			"\tout_texcoord1 = vec4( 0.0 );\n"
			"\tout_texcoord2 = vec4( 0.0 );\n"
			"\tout_texcoord3 = vec4( 0.0 );\n"
			"\tout_texcoord4 = vec4( 0.0 );\n"
			"\tout_texcoord5 = vec4( 0.0 );\n"
			"\tout_texcoord6 = vec4( 0.0 );\n"
			"\tout_texcoord7 = vec4( 0.0 );\n"
			"}\n";
	}

	bool uses_font_coverage( const FeRenderGeometry &image )
	{
		return image.texture_source_type == FeRenderTextureSourceFontPage && image.texture_id &&
			!static_cast<const FeFont::TexturePageId *>( image.texture_id )->rgba;
	}

	std::string build_builtin_passthrough_fragment_shader()
	{
		return
			"#version 450\n"
			"layout(location = 0) in vec2 frag_texcoord;\n"
			"layout(location = 1) in vec4 frag_color;\n"
			"layout(location = 0) out vec4 out_color;\n"
			"layout(set = 2, binding = 0) uniform sampler2D image_texture;\n"
			"void main()\n"
			"{\n"
			"\tvec4 pixel = texture(image_texture, frag_texcoord);\n"
			"\tout_color = frag_color * pixel;\n"
			"}\n";
	}

	std::string build_alpha_prepass_fragment_shader()
	{
		return
			"#version 450\n"
			"layout(location = 0) in vec2 frag_texcoord;\n"
			"layout(location = 1) in vec4 frag_color;\n"
			"layout(location = 0) out vec4 out_color;\n"
			"layout(set = 2, binding = 0) uniform sampler2D image_texture;\n"
			"void main()\n"
			"{\n"
			"\tfloat alpha = (frag_color * texture(image_texture, frag_texcoord)).a;\n"
			"\tif (alpha < 0.5) discard;\n"
			"\tout_color = vec4(0.0);\n"
			"}\n";
	}

	std::string build_fast_builtin_fragment_shader( int blend_mode )
	{
		const char *raw_source = FeBlend::get_default_shader_source( blend_mode );
		if ( !raw_source || !raw_source[0] )
			return {};

		std::string source( raw_source );
		source = regex_replace( source, std::regex( "\\buniform\\s+sampler2D\\s+texture\\s*;" ), "" );
		source = regex_replace( source, std::regex( "\\btexture2D\\s*\\(\\s*texture\\s*,\\s*gl_TexCoord\\[0\\]\\.xy\\s*\\)" ), "pixel_sample()" );
		source = regex_replace( source, std::regex( "\\bgl_Color\\b" ), "frag_color" );
		source = regex_replace( source, std::regex( "\\bgl_FragColor\\b" ), "out_color" );

		std::ostringstream stream;
		stream
			<< "#version 450\n"
			<< "layout(location = 0) in vec2 frag_texcoord;\n"
			<< "layout(location = 1) in vec4 frag_color;\n"
			<< "layout(location = 0) out vec4 out_color;\n"
			<< "layout(set = 2, binding = 0) uniform sampler2D image_texture;\n"
			<< "\n"
			<< "vec4 pixel_sample()\n"
			<< "{\n"
			<< "\treturn texture(image_texture, frag_texcoord);\n"
			<< "}\n"
			<< "\n"
			<< source;
		return stream.str();
	}

	std::string build_pbr_vertex_shader()
	{
		return
			"#version 450\n"
			"layout(location = 0) in vec3 in_position;\n"
			"layout(location = 1) in vec2 in_texcoord0;\n"
			"layout(location = 2) in vec4 in_color;\n"
			"layout(location = 3) in vec2 in_texcoord1;\n"
			"layout(location = 4) in vec3 in_normal;\n"
			"layout(location = 5) in vec4 in_tangent;\n"
			"layout(location = 6) in vec4 in_model_0;\n"
			"layout(location = 7) in vec4 in_model_1;\n"
			"layout(location = 8) in vec4 in_model_2;\n"
			"layout(location = 9) in vec4 in_model_3;\n"
			"layout(location = 10) in vec4 in_normal_row_0;\n"
			"layout(location = 11) in vec4 in_normal_row_1;\n"
			"layout(location = 12) in vec4 in_normal_row_2;\n"
			"layout(location = 0) out vec2 frag_uv0;\n"
			"layout(location = 1) out vec2 frag_uv1;\n"
			"layout(location = 2) out vec4 frag_color;\n"
			"layout(location = 3) out vec3 frag_view_position;\n"
			"layout(location = 4) out vec3 frag_view_normal;\n"
			"layout(location = 5) out vec4 frag_view_tangent;\n"
			"layout(location = 6) out vec3 frag_world_normal;\n"
			"layout(location = 7) out vec4 frag_world_tangent;\n"
			"layout(location = 8) out vec3 frag_world_view;\n"
			"layout(set = 1, binding = 0) uniform PbrVertexUniforms\n"
			"{\n"
			"\tmat4 projection;\n"
			"\tfloat viewport_width;\n"
			"\tfloat viewport_height;\n"
			"\tfloat plane_distance;\n"
			"\tfloat reserved;\n"
			"} ubo;\n"
			"void main()\n"
			"{\n"
			"\tmat4 model = mat4( in_model_0, in_model_1, in_model_2, in_model_3 );\n"
			"\tvec4 world_position = model * vec4( in_position, 1.0 );\n"
			"\tvec3 camera_world_position = vec3( ubo.viewport_width * 0.5, ubo.viewport_height * 0.5, ubo.plane_distance );\n"
			"\tvec3 view_position = vec3(\n"
			"\t\tworld_position.x - ( ubo.viewport_width * 0.5 ),\n"
			"\t\t( ubo.viewport_height * 0.5 ) - world_position.y,\n"
			"\t\tworld_position.z - ubo.plane_distance );\n"
			"\tvec3 world_normal = normalize( vec3(\n"
			"\t\tdot( in_normal_row_0.xyz, in_normal ),\n"
			"\t\tdot( in_normal_row_1.xyz, in_normal ),\n"
			"\t\tdot( in_normal_row_2.xyz, in_normal ) ) );\n"
			"\tvec3 world_tangent = normalize( ( model * vec4( in_tangent.xyz, 0.0 ) ).xyz );\n"
			"\tgl_Position = ubo.projection * vec4( view_position, 1.0 );\n"
			"\tfrag_uv0 = in_texcoord0;\n"
			"\tfrag_uv1 = in_texcoord1;\n"
			"\tfrag_color = in_color;\n"
			"\tfrag_view_position = view_position;\n"
			"\tfrag_view_normal = normalize( vec3( world_normal.x, -world_normal.y, world_normal.z ) );\n"
			"\tfrag_view_tangent = vec4( normalize( vec3( world_tangent.x, -world_tangent.y, world_tangent.z ) ), in_tangent.w );\n"
			"\tfrag_world_normal = world_normal;\n"
			"\tfrag_world_tangent = vec4( world_tangent, in_tangent.w );\n"
			"\tfrag_world_view = camera_world_position - world_position.xyz;\n"
			"}\n";
	}

	std::string build_pbr_fragment_shader()
	{
		return
			"#version 450\n"
			"layout(location = 0) in vec2 frag_uv0;\n"
			"layout(location = 1) in vec2 frag_uv1;\n"
			"layout(location = 2) in vec4 frag_color;\n"
			"layout(location = 3) in vec3 frag_view_position;\n"
			"layout(location = 4) in vec3 frag_view_normal;\n"
			"layout(location = 5) in vec4 frag_view_tangent;\n"
			"layout(location = 6) in vec3 frag_world_normal;\n"
			"layout(location = 7) in vec4 frag_world_tangent;\n"
			"layout(location = 8) in vec3 frag_world_view;\n"
			"layout(location = 0) out vec4 out_color;\n"
			"layout(set = 2, binding = 0) uniform sampler2D base_color_texture;\n"
			"layout(set = 2, binding = 1) uniform sampler2D metallic_roughness_texture;\n"
			"layout(set = 2, binding = 2) uniform sampler2D normal_texture;\n"
			"layout(set = 2, binding = 3) uniform sampler2D occlusion_texture;\n"
			"layout(set = 2, binding = 4) uniform sampler2D emissive_texture;\n"
			"layout(set = 2, binding = 5) uniform samplerCube cubemap_texture;\n"
			"struct LightUniform\n"
			"{\n"
			"\tvec4 color_intensity;\n"
			"\tvec4 position_range;\n"
			"\tvec4 direction_inner;\n"
			"\tvec4 outer_type;\n"
			"};\n"
			"layout(set = 3, binding = 0, std140) uniform PbrUniforms\n"
			"{\n"
			"\tvec4 base_color_factor;\n"
			"\tvec4 emissive_factor;\n"
			"\tvec4 material_params;\n"
			"\tvec4 control;\n"
			"\tvec4 ambient_color;\n"
			"\tvec4 artwork_control;\n"
			"\tvec4 cubemap_control;\n"
			"\tvec4 transforms_offset_scale[5];\n"
			"\tvec4 transforms_texcoord_fit[5];\n"
			"\tLightUniform lights[4];\n"
			"} pbr;\n"
			"const float PI = 3.14159265358979323846;\n"
			"const float MIN_ROUGHNESS = 0.08;\n"
			"const float AREA_SPECULAR_SCALE = 18.0;\n"
			"const float CUBEMAP_DIELECTRIC_HIGHLIGHT_BOOST = 4.0;\n"
			"vec3 srgb_to_linear( vec3 value )\n"
			"{\n"
			"\tvalue = max( value, vec3( 0.0 ) );\n"
			"\tbvec3 cutoff = lessThanEqual( value, vec3( 0.04045 ) );\n"
			"\tvec3 lower = value / 12.92;\n"
			"\tvec3 higher = pow( ( value + vec3( 0.055 ) ) / 1.055, vec3( 2.4 ) );\n"
			"\treturn mix( higher, lower, cutoff );\n"
			"}\n"
			"vec3 linear_to_srgb( vec3 value )\n"
			"{\n"
			"\tvalue = max( value, vec3( 0.0 ) );\n"
			"\tbvec3 cutoff = lessThanEqual( value, vec3( 0.0031308 ) );\n"
			"\tvec3 lower = value * 12.92;\n"
			"\tvec3 higher = 1.055 * pow( value, vec3( 1.0 / 2.4 ) ) - vec3( 0.055 );\n"
			"\treturn mix( higher, lower, cutoff );\n"
			"}\n"
			"vec3 encode_pbr_color( vec3 value )\n"
			"{\n"
			"\tvalue = max( value, vec3( 0.0 ) );\n"
			"\treturn pbr.artwork_control.z > 0.5 ? linear_to_srgb( value ) : value;\n"
			"}\n"
			"vec2 select_uv( float texcoord_set )\n"
			"{\n"
			"\treturn texcoord_set > 0.5 ? frag_uv1 : frag_uv0;\n"
			"}\n"
			"vec2 transform_uv( vec2 uv, int index, out float fit_alpha )\n"
			"{\n"
			"\tvec4 offset_scale = pbr.transforms_offset_scale[index];\n"
			"\tvec4 texcoord_fit = pbr.transforms_texcoord_fit[index];\n"
			"\tvec2 fit_scale = max( texcoord_fit.yz, vec2( 0.0001 ) );\n"
			"\tfit_alpha = 1.0;\n"
			"\tif ( fit_scale.x < 0.9999 || fit_scale.y < 0.9999 )\n"
			"\t{\n"
			"\t\tvec2 fit_offset = ( vec2( 1.0 ) - fit_scale ) * 0.5;\n"
			"\t\tvec2 fit_min = fit_offset;\n"
			"\t\tvec2 fit_max = fit_offset + fit_scale;\n"
			"\t\tvec2 edge_width = max( fwidth( uv ), vec2( 0.0001 ) );\n"
			"\t\tvec2 min_alpha = smoothstep( fit_min - edge_width, fit_min + edge_width, uv );\n"
			"\t\tvec2 max_alpha = 1.0 - smoothstep( fit_max - edge_width, fit_max + edge_width, uv );\n"
			"\t\tfit_alpha = clamp( min_alpha.x * min_alpha.y * max_alpha.x * max_alpha.y, 0.0, 1.0 );\n"
			"\t\tuv = clamp( ( uv - fit_offset ) / fit_scale, vec2( 0.0 ), vec2( 1.0 ) );\n"
			"\t}\n"
			"\tuv *= offset_scale.zw;\n"
			"\treturn uv + offset_scale.xy;\n"
			"}\n"
			"vec4 sample_base_color()\n"
			"{\n"
			"\tfloat fit_alpha = 1.0;\n"
			"\tvec2 uv = transform_uv( select_uv( pbr.transforms_texcoord_fit[0].x ), 0, fit_alpha );\n"
			"\tvec4 base_sample_color = texture( base_color_texture, uv );\n"
			"\tbase_sample_color *= fit_alpha;\n"
			"\treturn base_sample_color;\n"
			"}\n"
			"vec4 sample_metallic_roughness()\n"
			"{\n"
			"\tfloat fit_alpha = 1.0;\n"
			"\treturn texture( metallic_roughness_texture, transform_uv( select_uv( pbr.transforms_texcoord_fit[1].x ), 1, fit_alpha ) );\n"
			"}\n"
			"vec3 sample_normal_tex()\n"
			"{\n"
			"\tfloat fit_alpha = 1.0;\n"
			"\treturn texture( normal_texture, transform_uv( select_uv( pbr.transforms_texcoord_fit[2].x ), 2, fit_alpha ) ).xyz;\n"
			"}\n"
			"float sample_occlusion()\n"
			"{\n"
			"\tfloat fit_alpha = 1.0;\n"
			"\treturn texture( occlusion_texture, transform_uv( select_uv( pbr.transforms_texcoord_fit[3].x ), 3, fit_alpha ) ).r;\n"
			"}\n"
			"vec3 sample_emissive()\n"
			"{\n"
			"\tfloat fit_alpha = 1.0;\n"
			"\tvec2 uv = transform_uv( select_uv( pbr.transforms_texcoord_fit[4].x ), 4, fit_alpha );\n"
			"\treturn texture( emissive_texture, uv ).rgb * fit_alpha;\n"
			"}\n"
			"vec3 sample_cubemap_lod( vec3 direction, float lod_value )\n"
			"{\n"
			"\tfloat lod = max( lod_value, 0.0 );\n"
			"\tfloat lower_lod = floor( lod );\n"
			"\tfloat upper_lod = lower_lod + 1.0;\n"
			"\tfloat lod_blend = fract( lod );\n"
			"\tvec3 R = normalize( direction );\n"
			"\tvec3 lower = srgb_to_linear( textureLod( cubemap_texture, R, lower_lod ).rgb );\n"
			"\tvec3 upper = srgb_to_linear( textureLod( cubemap_texture, R, upper_lod ).rgb );\n"
			"\treturn mix( lower, upper, lod_blend );\n"
			"}\n"
			"float cubemap_roughness_lod( float roughness, float max_lod )\n"
			"{\n"
			"\tfloat value = clamp( roughness, 0.0, 1.0 );\n"
			"\tvalue = value + value * ( 1.0 - value ) * 0.45;\n"
			"\treturn value * max_lod;\n"
			"}\n"
			"vec3 sample_cubemap_specular( vec3 direction, float roughness, float max_lod )\n"
			"{\n"
			"\tvec3 R = normalize( direction );\n"
			"\tfloat lod = cubemap_roughness_lod( roughness, max_lod );\n"
			"\tvec3 isotropic = sample_cubemap_lod( R, lod );\n"
			"\tfloat gradient_lod = min( lod, 2.0 );\n"
			"\tfloat gradient_scale = exp2( gradient_lod );\n"
			"\tvec3 anisotropic = srgb_to_linear( textureGrad( cubemap_texture, R, dFdx( R ) * gradient_scale, dFdy( R ) * gradient_scale ).rgb );\n"
			"\tfloat anisotropic_weight = 1.0 - smoothstep( 0.06, 0.24, roughness );\n"
			"\treturn mix( isotropic, anisotropic, anisotropic_weight );\n"
			"}\n"
			"float cubemap_max_lod()\n"
			"{\n"
			"\treturn max( float( textureQueryLevels( cubemap_texture ) ) - 1.0, 0.0 );\n"
			"}\n"
			"void add_cubemap_irradiance_sample( vec3 N, vec3 direction, float lod, inout vec3 color, inout float weight_sum )\n"
			"{\n"
			"\tfloat weight = max( dot( N, normalize( direction ) ), 0.0 );\n"
			"\tcolor += sample_cubemap_lod( direction, lod ) * weight;\n"
			"\tweight_sum += weight;\n"
			"}\n"
			"vec3 sample_cubemap_irradiance( vec3 normal, float lod )\n"
			"{\n"
			"\tvec3 N = normalize( normal );\n"
			"\tvec3 color = vec3( 0.0 );\n"
			"\tfloat weight_sum = 0.0;\n"
			"\tadd_cubemap_irradiance_sample( N, vec3( 1.0, 0.0, 0.0 ), lod, color, weight_sum );\n"
			"\tadd_cubemap_irradiance_sample( N, vec3( -1.0, 0.0, 0.0 ), lod, color, weight_sum );\n"
			"\tadd_cubemap_irradiance_sample( N, vec3( 0.0, 1.0, 0.0 ), lod, color, weight_sum );\n"
			"\tadd_cubemap_irradiance_sample( N, vec3( 0.0, -1.0, 0.0 ), lod, color, weight_sum );\n"
			"\tadd_cubemap_irradiance_sample( N, vec3( 0.0, 0.0, 1.0 ), lod, color, weight_sum );\n"
			"\tadd_cubemap_irradiance_sample( N, vec3( 0.0, 0.0, -1.0 ), lod, color, weight_sum );\n"
			"\treturn color / max( weight_sum, 0.0001 );\n"
			"}\n"
			"float distribution_ggx( vec3 N, vec3 H, float roughness )\n"
			"{\n"
			"\tfloat a = roughness * roughness;\n"
			"\tfloat a2 = a * a;\n"
			"\tfloat NdotH = max( dot( N, H ), 0.0 );\n"
			"\tfloat NdotH2 = NdotH * NdotH;\n"
			"\tfloat denom = ( NdotH2 * ( a2 - 1.0 ) + 1.0 );\n"
			"\treturn a2 / max( PI * denom * denom, 0.0000001 );\n"
			"}\n"
			"float geometry_schlick_ggx( float NdotV, float roughness )\n"
			"{\n"
			"\tfloat r = roughness + 1.0;\n"
			"\tfloat k = ( r * r ) / 8.0;\n"
			"\treturn NdotV / max( NdotV * ( 1.0 - k ) + k, 0.0001 );\n"
			"}\n"
			"float geometry_smith( vec3 N, vec3 V, vec3 L, float roughness )\n"
			"{\n"
			"\tfloat ggx1 = geometry_schlick_ggx( max( dot( N, V ), 0.0 ), roughness );\n"
			"\tfloat ggx2 = geometry_schlick_ggx( max( dot( N, L ), 0.0 ), roughness );\n"
			"\treturn ggx1 * ggx2;\n"
			"}\n"
			"vec3 fresnel_schlick( float cosTheta, vec3 F0 )\n"
			"{\n"
			"\treturn F0 + ( 1.0 - F0 ) * pow( 1.0 - cosTheta, 5.0 );\n"
			"}\n"
			"vec3 fresnel_schlick_roughness( float cosTheta, vec3 F0, float roughness )\n"
			"{\n"
			"\treturn F0 + ( max( vec3( 1.0 - roughness ), F0 ) - F0 ) * pow( 1.0 - cosTheta, 5.0 );\n"
			"}\n"
			"vec3 environment_brdf_approx( vec3 specular_color, float roughness, float NdotV )\n"
			"{\n"
			"\tconst vec4 c0 = vec4( -1.0, -0.0275, -0.572, 0.022 );\n"
			"\tconst vec4 c1 = vec4( 1.0, 0.0425, 1.04, -0.04 );\n"
			"\tvec4 r = roughness * c0 + c1;\n"
			"\tfloat a004 = min( r.x * r.x, exp2( -9.28 * NdotV ) ) * r.x + r.y;\n"
			"\tvec2 brdf = vec2( -1.04, 1.04 ) * a004 + r.zw;\n"
			"\treturn max( specular_color * brdf.x + brdf.y, vec3( 0.0 ) );\n"
			"}\n"
			"float cubemap_highlight_weight( vec3 color )\n"
			"{\n"
			"\tfloat peak = max( max( color.r, color.g ), color.b );\n"
			"\treturn smoothstep( 0.08, 0.85, peak );\n"
			"}\n"
			"float ior_to_f0( float ior )\n"
			"{\n"
			"\tfloat safe_ior = max( ior, 1.0 );\n"
			"\tfloat value = ( safe_ior - 1.0 ) / ( safe_ior + 1.0 );\n"
			"\treturn value * value;\n"
			"}\n"
			"void main()\n"
			"{\n"
			"\tvec4 base_sample = sample_base_color();\n"
			"\tfloat base_alpha = pbr.artwork_control.y > 0.5 ? base_sample.a : 1.0;\n"
			"\tvec4 base_color = vec4( srgb_to_linear( base_sample.rgb ), base_alpha ) * pbr.base_color_factor * frag_color;\n"
			"\tfloat alpha_mode = pbr.control.y;\n"
			"\tif ( alpha_mode > 0.5 && alpha_mode < 1.5 && base_color.a < pbr.control.x )\n"
			"\t\tdiscard;\n"
			"\tif ( alpha_mode > 1.5 && base_color.a <= 0.001 )\n"
			"\t\tdiscard;\n"
			"\n"
			"\tvec3 N = normalize( frag_view_normal );\n"
			"\tvec3 environment_N = normalize( vec3( frag_world_normal.x, -frag_world_normal.y, frag_world_normal.z ) );\n"
			"\tif ( pbr.emissive_factor.w > 0.5 )\n"
			"\t{\n"
			"\t\tvec3 mapped = sample_normal_tex() * 2.0 - 1.0;\n"
			"\t\tmapped.xy *= pbr.material_params.z;\n"
			"\t\tvec3 tangent = normalize( frag_view_tangent.xyz );\n"
			"\t\tvec3 bitangent = normalize( cross( N, tangent ) ) * frag_view_tangent.w;\n"
			"\t\tmat3 tbn = mat3( tangent, bitangent, N );\n"
			"\t\tN = normalize( tbn * mapped );\n"
			"\t\tvec3 environment_tangent = normalize( vec3( frag_world_tangent.x, -frag_world_tangent.y, frag_world_tangent.z ) );\n"
			"\t\tvec3 environment_bitangent = normalize( cross( environment_N, environment_tangent ) ) * frag_world_tangent.w;\n"
			"\t\tmat3 environment_tbn = mat3( environment_tangent, environment_bitangent, environment_N );\n"
			"\t\tenvironment_N = normalize( environment_tbn * mapped );\n"
			"\t}\n"
			"\n"
			"\tvec4 mr_sample = sample_metallic_roughness();\n"
			"\tfloat metallic = clamp( pbr.material_params.x * mr_sample.b, 0.0, 1.0 );\n"
			"\tfloat roughness = clamp( pbr.material_params.y * mr_sample.g, MIN_ROUGHNESS, 1.0 );\n"
			"\tfloat occlusion = 1.0 + pbr.material_params.w * ( sample_occlusion() - 1.0 );\n"
			"\tvec3 emissive = srgb_to_linear( sample_emissive() ) * pbr.emissive_factor.rgb;\n"
			"\n"
			"\tif ( pbr.control.z > 0.5 )\n"
			"\t{\n"
			"\t\tout_color = vec4( encode_pbr_color( base_color.rgb * occlusion + emissive ), base_color.a );\n"
			"\t\treturn;\n"
			"\t}\n"
			"\n"
			"\tvec3 V = normalize( -frag_view_position );\n"
			"\tvec3 F0 = vec3( ior_to_f0( pbr.artwork_control.w ) );\n"
			"\tfloat NdotV_ambient = max( dot( N, V ), 0.0 );\n"
			"\tvec3 Lo = vec3( 0.0 );\n"
			"\tint light_count = int( pbr.control.w + 0.5 );\n"
			"\tfor ( int light_index = 0; light_index < light_count; ++light_index )\n"
			"\t{\n"
			"\t\tLightUniform light = pbr.lights[light_index];\n"
			"\t\tfloat type = light.outer_type.y;\n"
			"\t\tvec3 L = vec3( 0.0 );\n"
			"\t\tfloat area_specular_weight = 0.0;\n"
			"\t\tfloat area_specular_mask = 0.0;\n"
			"\t\tfloat area_specular_energy = 1.0;\n"
			"\t\tfloat attenuation = 1.0;\n"
			"\n"
			"\t\tif ( type < 0.5 )\n"
			"\t\t{\n"
			"\t\t\tL = normalize( -light.direction_inner.xyz );\n"
			"\t\t\tattenuation = light.color_intensity.w;\n"
			"\t\t}\n"
			"\t\telse\n"
			"\t\t{\n"
			"\t\t\tvec3 to_light = light.position_range.xyz - frag_view_position;\n"
			"\t\t\tfloat distance_to_light = length( to_light );\n"
			"\t\t\tif ( distance_to_light <= 0.0001 )\n"
			"\t\t\t\tcontinue;\n"
			"\t\t\tL = to_light / distance_to_light;\n"
			"\t\t\tfloat light_radius = max( light.outer_type.z, 0.0 );\n"
			"\t\t\tif ( light_radius > 0.0 )\n"
			"\t\t\t{\n"
			"\t\t\t\tfloat angular_radius = clamp( light_radius / distance_to_light, 0.0, 1.0 );\n"
			"\t\t\t\tfloat material_lobe = max( roughness * roughness, 0.0001 );\n"
			"\t\t\t\tfloat light_lobe = angular_radius * angular_radius;\n"
			"\t\t\t\tfloat blend_lobe = max( material_lobe * material_lobe, 0.0001 );\n"
			"\t\t\t\tarea_specular_weight = smoothstep( 0.0, 1.0, clamp( light_lobe / max( blend_lobe + light_lobe, 0.0001 ), 0.0, 1.0 ) );\n"
			"\t\t\t\tarea_specular_energy = material_lobe / max( material_lobe + light_lobe, 0.0001 );\n"
			"\t\t\t\tvec3 R = reflect( -V, N );\n"
			"\t\t\t\tfloat specular_cos = clamp( dot( R, L ), -1.0, 1.0 );\n"
			"\t\t\t\tfloat specular_sin = specular_cos > 0.0 ? sqrt( max( 1.0 - specular_cos * specular_cos, 0.0 ) ) : 1.0;\n"
			"\t\t\t\tfloat edge_width = max( 0.01, roughness * 0.25 );\n"
			"\t\t\t\tarea_specular_mask = 1.0 - smoothstep( max( angular_radius - edge_width, 0.0 ), angular_radius + edge_width, specular_sin );\n"
			"\t\t\t}\n"
			"\t\t\tattenuation = light.color_intensity.w / max( distance_to_light * distance_to_light, 0.0001 );\n"
			"\t\t\tif ( light.position_range.w > 0.0 )\n"
			"\t\t\t{\n"
			"\t\t\t\tfloat range_factor = clamp( 1.0 - distance_to_light / light.position_range.w, 0.0, 1.0 );\n"
			"\t\t\t\tattenuation *= range_factor * range_factor;\n"
			"\t\t\t}\n"
			"\t\t\tif ( type > 1.5 )\n"
			"\t\t\t{\n"
			"\t\t\t\tfloat cone_cos = dot( normalize( -L ), normalize( light.direction_inner.xyz ) );\n"
			"\t\t\t\tfloat cone = smoothstep( light.outer_type.x, light.direction_inner.w, cone_cos );\n"
			"\t\t\t\tattenuation *= cone;\n"
			"\t\t\t}\n"
			"\t\t}\n"
			"\n"
			"\t\tvec3 H = normalize( V + L );\n"
			"\t\tfloat NdotL = max( dot( N, L ), 0.0 );\n"
			"\t\tfloat NdotV = max( dot( N, V ), 0.0 );\n"
			"\t\tif ( NdotL <= 0.0 || NdotV <= 0.0 )\n"
			"\t\t\tcontinue;\n"
			"\n"
			"\t\tfloat D = distribution_ggx( N, H, roughness );\n"
			"\t\tfloat G = geometry_smith( N, V, L, roughness );\n"
			"\t\tvec3 F = fresnel_schlick( max( dot( H, V ), 0.0 ), F0 );\n"
			"\t\tvec3 numerator = D * G * F;\n"
			"\t\tfloat denominator = max( 4.0 * NdotV * NdotL, 0.0001 );\n"
			"\t\tvec3 point_specular = numerator / denominator;\n"
			"\t\tfloat area_gloss = 1.0 - roughness;\n"
			"\t\tarea_gloss *= area_gloss;\n"
			"\t\tvec3 area_specular = F * area_specular_mask * area_specular_energy * area_gloss * AREA_SPECULAR_SCALE;\n"
			"\t\tvec3 specular = mix( point_specular, area_specular, area_specular_weight );\n"
			"\t\tvec3 kS = F;\n"
			"\t\tvec3 kD = ( vec3( 1.0 ) - kS ) * ( 1.0 - metallic );\n"
			"\t\tvec3 radiance = light.color_intensity.rgb * attenuation;\n"
			"\t\tLo += ( kD * base_color.rgb / PI + specular ) * radiance * NdotL;\n"
			"\t}\n"
			"\n"
			"\tfloat ambient_level = clamp( max( pbr.ambient_color.w, 0.0 ) * 0.01, 0.0, 1.0 );\n"
			"\tfloat ambient_factor = pbr.artwork_control.z > 0.5 ? srgb_to_linear( vec3( ambient_level ) ).r : ambient_level;\n"
			"\tvec3 ambient;\n"
			"\tif ( pbr.cubemap_control.x > 0.5 )\n"
			"\t{\n"
			"\t\tvec3 environment_V = normalize( vec3( frag_world_view.x, -frag_world_view.y, frag_world_view.z ) );\n"
			"\t\tvec3 R = reflect( -environment_V, environment_N );\n"
			"\t\tfloat max_lod = cubemap_max_lod();\n"
			"\t\tvec3 cubemap_diffuse = sample_cubemap_irradiance( environment_N, max_lod );\n"
			"\t\tvec3 cubemap_specular = sample_cubemap_specular( R, roughness, max_lod );\n"
			"\t\tvec3 ambient_F0 = mix( F0, base_color.rgb, metallic );\n"
			"\t\tvec3 ambient_fresnel = fresnel_schlick_roughness( NdotV_ambient, ambient_F0, roughness );\n"
			"\t\tfloat highlight_boost = mix( CUBEMAP_DIELECTRIC_HIGHLIGHT_BOOST, 1.0, metallic );\n"
			"\t\thighlight_boost = mix( 1.0, highlight_boost, cubemap_highlight_weight( cubemap_specular ) );\n"
			"\t\tvec3 ambient_specular = cubemap_specular * environment_brdf_approx( ambient_F0, roughness, NdotV_ambient ) * highlight_boost;\n"
			"\t\tvec3 ambient_diffuse = ( vec3( 1.0 ) - ambient_fresnel ) * ( 1.0 - metallic ) * base_color.rgb * cubemap_diffuse;\n"
			"\t\tambient = ( ambient_diffuse + ambient_specular ) * occlusion * ambient_factor;\n"
			"\t}\n"
			"\telse\n"
			"\t{\n"
			"\t\tvec3 ambient_fresnel = fresnel_schlick_roughness( NdotV_ambient, F0, roughness ) * ( 1.0 - metallic );\n"
			"\t\tambient = ( base_color.rgb * ( vec3( 1.0 ) - ambient_fresnel ) + ambient_fresnel ) * occlusion * ambient_factor;\n"
			"\t}\n"
			"\tout_color = vec4( encode_pbr_color( ambient + Lo * occlusion + emissive ), base_color.a );\n"
			"}\n";
	}

	std::string build_pbr_prepass_fragment_shader()
	{
		return
			"#version 450\n"
			"layout(location = 0) in vec2 frag_uv0;\n"
			"layout(location = 1) in vec2 frag_uv1;\n"
			"layout(location = 2) in vec4 frag_color;\n"
			"layout(location = 0) out vec4 out_color;\n"
			"layout(set = 2, binding = 0) uniform sampler2D base_color_texture;\n"
			"struct LightUniform\n"
			"{\n"
			"\tvec4 color_intensity;\n"
			"\tvec4 position_range;\n"
			"\tvec4 direction_inner;\n"
			"\tvec4 outer_type;\n"
			"};\n"
			"layout(set = 3, binding = 0, std140) uniform PbrUniforms\n"
			"{\n"
			"\tvec4 base_color_factor;\n"
			"\tvec4 emissive_factor;\n"
			"\tvec4 material_params;\n"
			"\tvec4 control;\n"
			"\tvec4 ambient_color;\n"
			"\tvec4 artwork_control;\n"
			"\tvec4 cubemap_control;\n"
			"\tvec4 transforms_offset_scale[5];\n"
			"\tvec4 transforms_texcoord_fit[5];\n"
			"\tLightUniform lights[4];\n"
			"} pbr;\n"
			"vec2 select_uv( float texcoord_set )\n"
			"{\n"
			"\treturn texcoord_set > 0.5 ? frag_uv1 : frag_uv0;\n"
			"}\n"
			"vec2 transform_uv( vec2 uv, int index, out float fit_alpha )\n"
			"{\n"
			"\tvec4 offset_scale = pbr.transforms_offset_scale[index];\n"
			"\tvec4 texcoord_fit = pbr.transforms_texcoord_fit[index];\n"
			"\tvec2 fit_scale = max( texcoord_fit.yz, vec2( 0.0001 ) );\n"
			"\tfit_alpha = 1.0;\n"
			"\tif ( fit_scale.x < 0.9999 || fit_scale.y < 0.9999 )\n"
			"\t{\n"
			"\t\tvec2 fit_offset = ( vec2( 1.0 ) - fit_scale ) * 0.5;\n"
			"\t\tvec2 fit_min = fit_offset;\n"
			"\t\tvec2 fit_max = fit_offset + fit_scale;\n"
			"\t\tvec2 edge_width = max( fwidth( uv ), vec2( 0.0001 ) );\n"
			"\t\tvec2 min_alpha = smoothstep( fit_min - edge_width, fit_min + edge_width, uv );\n"
			"\t\tvec2 max_alpha = 1.0 - smoothstep( fit_max - edge_width, fit_max + edge_width, uv );\n"
			"\t\tfit_alpha = clamp( min_alpha.x * min_alpha.y * max_alpha.x * max_alpha.y, 0.0, 1.0 );\n"
			"\t\tuv = clamp( ( uv - fit_offset ) / fit_scale, vec2( 0.0 ), vec2( 1.0 ) );\n"
			"\t}\n"
			"\tuv *= offset_scale.zw;\n"
			"\treturn uv + offset_scale.xy;\n"
			"}\n"
			"void main()\n"
			"{\n"
			"\tfloat fit_alpha = 1.0;\n"
			"\tvec2 uv = transform_uv( select_uv( pbr.transforms_texcoord_fit[0].x ), 0, fit_alpha );\n"
			"\tvec4 base_sample = texture( base_color_texture, uv ) * fit_alpha;\n"
			"\tfloat base_alpha = pbr.artwork_control.y > 0.5 ? base_sample.a : 1.0;\n"
			"\tfloat alpha = base_alpha * pbr.base_color_factor.a * frag_color.a;\n"
			"\tfloat alpha_mode = pbr.control.y;\n"
			"\tif ( alpha_mode > 0.5 && alpha_mode < 1.5 && alpha < pbr.control.x )\n"
			"\t\tdiscard;\n"
			"\tif ( alpha_mode > 1.5 && alpha <= 0.001 )\n"
			"\t\tdiscard;\n"
			"\tout_color = vec4( 0.0 );\n"
			"}\n";
	}

}

void FeSdl3GpuContext::VideoUpload::copy()
{
	unsigned int copied_width = 0;
	unsigned int copied_height = 0;
	copied = media->copy_video_frame_rgba_to( pixels, size, copied_width, copied_height ) &&
		copied_width == width && copied_height == height;
}

struct FeSdl3GpuContext::VideoUploadWorkers
{
	std::mutex mutex;
	std::condition_variable work;
	std::condition_variable done;
	std::vector<std::thread> threads;
	std::vector<VideoUpload> *uploads = nullptr;
	std::atomic<std::size_t> next{ 0 };
	unsigned int generation = 0;
	unsigned int active = 0;
	bool stop = false;

	VideoUploadWorkers()
	{
		const unsigned int count = std::max( 1u, std::thread::hardware_concurrency() / 2 );
		for ( unsigned int i = 0; i < count; ++i )
			threads.emplace_back( &VideoUploadWorkers::run, this );
		FeDebug() << "Video transfer copy workers: " << count << std::endl;
	}

	~VideoUploadWorkers()
	{
		{
			std::lock_guard<std::mutex> lock( mutex );
			stop = true;
		}
		work.notify_all();
		for ( std::thread &thread : threads )
			thread.join();
	}

	void run()
	{
		unsigned int previous = 0;
		std::unique_lock<std::mutex> lock( mutex );
		for ( ;; )
		{
			while ( !stop && previous == generation )
				work.wait( lock );
			if ( stop )
				return;
			previous = generation;
			std::vector<VideoUpload> &batch = *uploads;
			lock.unlock();
			for ( std::size_t i = next.fetch_add( 1, std::memory_order_relaxed ); i < batch.size();
				i = next.fetch_add( 1, std::memory_order_relaxed ) )
				batch[i].copy();
			lock.lock();
			if ( --active == 0 )
				done.notify_one();
		}
	}

	void copy( std::vector<VideoUpload> &batch )
	{
		std::unique_lock<std::mutex> lock( mutex );
		uploads = &batch;
		next = 0;
		active = static_cast<unsigned int>( threads.size() );
		++generation;
		work.notify_all();
		while ( active != 0 )
			done.wait( lock );
		uploads = nullptr;
	}
};

FeSdl3GpuContext::FeSdl3GpuContext()
{
	m_frame_stats.executed = false;
	m_frame_stats.acquired_swapchain = false;
	m_frame_stats.depth_ready = false;
	m_frame_stats.pipeline_ready = false;
	m_frame_stats.draw_ready = false;
	m_frame_stats.submitted_frames = 0;
	m_frame_stats.last_viewport_width = 0;
	m_frame_stats.last_viewport_height = 0;

	m_sdl_ready = false;
	m_owns_sdl_video = false;
	m_window_claimed = false;
	m_window = nullptr;
	m_device = nullptr;
	m_vertex_buffer = nullptr;
	m_pbr_instance_buffer = nullptr;
	m_vertex_upload_command_buffer = nullptr;
	m_vertex_upload_transfer_buffer = nullptr;
	m_vertex_upload_transfer_buffer_size = 0;
	m_vertex_buffer_size = 0;
	m_pbr_instance_buffer_size = 0;
	m_vertex_buffer_signature = 0;
	m_vertex_shader = nullptr;
	m_custom_vertex_shader = nullptr;
	m_alpha_prepass_shader = nullptr;
	m_pbr_vertex_shader = nullptr;
	m_pbr_fragment_shader = nullptr;
	m_pbr_prepass_fragment_shader = nullptr;
	for ( int i = 0; i <= FeBlend::None; ++i )
	{
		m_fragment_shaders[i] = nullptr;
		for ( int z = 0; z < DepthPipelineCount; ++z )
			m_blend_pipelines[z][i] = nullptr;
	}
	for ( int z = 0; z < DepthPipelineCount; ++z )
		for ( int a = 0; a < 2; ++a )
			for ( int d = 0; d < 2; ++d )
				m_pbr_pipelines[z][a][d] = nullptr;
	m_alpha_prepass_pipeline = nullptr;
	for ( int d = 0; d < 2; ++d )
	m_pbr_prepass_pipelines[d] = nullptr;
	m_linear_sampler = nullptr;
	m_linear_repeat_sampler = nullptr;
	m_linear_cubemap_sampler = nullptr;
	m_linear_mipmap_sampler = nullptr;
	m_linear_mipmap_repeat_sampler = nullptr;
	m_linear_mipmap_cubemap_sampler = nullptr;
	m_isotropic_mipmap_sampler = nullptr;
	m_isotropic_mipmap_repeat_sampler = nullptr;
	m_isotropic_mipmap_cubemap_sampler = nullptr;
	m_nearest_sampler = nullptr;
	m_nearest_repeat_sampler = nullptr;
	m_nearest_mipmap_sampler = nullptr;
	m_nearest_mipmap_repeat_sampler = nullptr;
	m_white_texture = nullptr;
	m_white_cube_texture = nullptr;
	m_color_target_texture = nullptr;
	m_color_target_width = 0;
	m_color_target_height = 0;
	m_depth_texture = nullptr;
	m_depth_format = SDL_GPU_TEXTUREFORMAT_INVALID;
	m_depth_width = 0;
	m_depth_height = 0;
	m_anisotropy = 0;
	m_sample_count = SDL_GPU_SAMPLECOUNT_1;
	m_swapchain_format = SDL_GPU_TEXTUREFORMAT_INVALID;
	m_pipeline_attempted = false;
	m_has_submitted_frame = false;
}

FeSdl3GpuContext::~FeSdl3GpuContext()
{
	shutdown();
}

void FeSdl3GpuContext::submit_frame( FeRenderFrame frame )
{
	// Later text can grow an atlas that earlier text in this frame also uses.
	auto update_font_pages = []( std::vector<FeRenderGeometry> &geometry )
	{
		for ( auto &image : geometry )
		{
			if ( image.texture_source_type != FeRenderTextureSourceFontPage || !image.texture_id ) continue;
			const auto *page = static_cast<const FeFont::TexturePageId *>( image.texture_id );
			unsigned int width, height;
			if ( !page->font->getTextureSize( page->character_size, width, height ) ) continue;
			image.texture_width = width;
			image.texture_height = height;
			image.texture_content_version = page->font->getTextureVersion( page->character_size );
		}
	};
	update_font_pages( frame.images );
	for ( auto &surface : frame.surfaces ) update_font_pages( surface.geometry );

	optimize_stencils( frame.images, frame.camera, frame.viewport_width, frame.viewport_height );
	for ( FeRenderSurfaceFrame &surface : frame.surfaces )
		optimize_stencils( surface.geometry, surface.camera, surface.width, surface.height );

	m_frame = std::move( frame );
	m_has_submitted_frame = true;
	m_prepared_images.clear();
	m_vertex_stream.clear();
}

FeRenderFrame FeSdl3GpuContext::take_frame()
{
	return std::move( m_frame );
}

const FeRenderFrame &FeSdl3GpuContext::get_frame() const
{
	return m_frame;
}

std::size_t FeSdl3GpuContext::get_texture_count() const
{
	return m_textures.size();
}

const FeSdl3GpuContext::FrameStats &FeSdl3GpuContext::get_frame_stats() const
{
	return m_frame_stats;
}

void FeSdl3GpuContext::clear_layout_resources()
{
	release_surfaces();
	clear_textures();
	clear_geometry_buffers();
	m_custom_shader_sources.clear();

	if ( m_device && !SDL_WaitForGPUIdle( m_device ) )
		FeLog() << "SDL: clear_layout_resources: SDL_WaitForGPUIdle failed: " << SDL_GetError() << std::endl;
}

bool FeSdl3GpuContext::present_blank_frame()
{
	if ( !is_available() )
		return false;

	SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer( m_device );
	if ( !command_buffer )
		return false;

	SDL_GPUTexture *swapchain_texture = nullptr;
	Uint32 swapchain_width = 0;
	Uint32 swapchain_height = 0;
	if ( !SDL_WaitAndAcquireGPUSwapchainTexture( command_buffer, m_window, &swapchain_texture, &swapchain_width, &swapchain_height ) )
	{
		SDL_CancelGPUCommandBuffer( command_buffer );
		return false;
	}

	if ( !swapchain_texture )
	{
		SDL_CancelGPUCommandBuffer( command_buffer );
		return false;
	}

	SDL_GPUColorTargetInfo color_target = {};
	color_target.texture = swapchain_texture;
	color_target.mip_level = 0;
	color_target.layer_or_depth_plane = 0;
	color_target.clear_color = SDL_FColor{ 0.0f, 0.0f, 0.0f, 1.0f };
	color_target.load_op = SDL_GPU_LOADOP_CLEAR;
	color_target.store_op = SDL_GPU_STOREOP_STORE;

	SDL_GPURenderPass *render_pass = SDL_BeginGPURenderPass( command_buffer, &color_target, 1, nullptr );
	if ( !render_pass )
	{
		SDL_CancelGPUCommandBuffer( command_buffer );
		return false;
	}

	SDL_EndGPURenderPass( render_pass );
	return SDL_SubmitGPUCommandBuffer( command_buffer );
}

bool FeSdl3GpuContext::prepare_textures( const std::vector<FeRenderTextureBinding> &bindings,
	unsigned long long frame_number )
{
	return sync_textures( nullptr, &bindings, frame_number );
}

bool FeSdl3GpuContext::sync_textures( const std::vector<FeRenderGeometry> *extra_geometry,
	const std::vector<FeRenderTextureBinding> *preloads, unsigned long long frame_number )
{
	const auto &bindings = preloads ? *preloads : m_frame.preloads;
	std::size_t geometry_count = bindings.size();
	if ( !preloads )
	{
		geometry_count += m_frame.images.size();
		for ( const FeRenderSurfaceFrame &surface : m_frame.surfaces )
			geometry_count += surface.geometry.size();
	}
	if ( extra_geometry )
		geometry_count += extra_geometry->size();

	if ( geometry_count == 0 )
	{
		if ( !preloads ) clear_textures();
		return true;
	}

	if ( !preloads ) frame_number = m_frame.frame_number;
	if ( m_texture_upload_frame != frame_number )
	{
		m_texture_upload_frame = frame_number;
		m_texture_upload_time = 0;
	}
	SDL_GPUCommandBuffer *command_buffer = nullptr;
	bool success = true;
	Uint64 &new_upload_time = m_texture_upload_time;
	std::vector<TextureKey> uploads;

	auto sync_binding = [&]( const void *texture_id,
		int texture_source_type,
		float texture_width,
		float texture_height,
		bool texture_mipmap,
		bool texture_dynamic,
		unsigned long long texture_content_version,
		bool texture_blocking,
		bool texture_cube_map = false,
		bool texture_premultiplied = false )
	{
		if ( !texture_id || texture_width <= 0 || texture_height <= 0 )
			return;

		if ( texture_source_type == FeRenderTextureSourceContainer )
		{
			const FeBaseTextureContainer *container = static_cast<const FeBaseTextureContainer *>( texture_id );
			if ( dynamic_cast<const FeSurfaceTextureContainer *>( container ) != nullptr )
				return;
		}

		const TextureKey key{ texture_id, texture_mipmap, texture_cube_map, texture_premultiplied };
		TextureEntry &entry = m_textures[key];
		if ( texture_source_type == FeRenderTextureSourceMedia )
			reset_media_texture( static_cast<const FeMedia *>( texture_id ), entry );
		if ( entry.upload_pending &&
			( entry.width != texture_width || entry.height != texture_height ||
				entry.mipmapped != texture_mipmap || entry.cube_map != texture_cube_map ) )
			success = flush_video_uploads() && success;
		const float previous_width = entry.width;
		const float previous_height = entry.height;
		const bool previous_mipmapped = entry.mipmapped;
		const bool previous_cube_map = entry.cube_map;
		const unsigned long long content_version =
			( texture_content_version != 0 )
				? texture_content_version
					: frame_number;
		entry.width = texture_width;
		entry.height = texture_height;
		entry.mipmapped = texture_mipmap;
		entry.cube_map = texture_cube_map;
		entry.last_seen_frame = frame_number;
		if ( is_available() )
		{
			const bool image_source = texture_source_type == FeRenderTextureSourceImage;
			const bool first_video = texture_source_type == FeRenderTextureSourceMedia && !entry.gpu_texture;
			if ( image_source || first_video )
			{
				auto &loader = FeImageLoader::get_ref();
				// Reuse entry.image_texture once entry.gpu_texture is available.
				if ( image_source && !entry.gpu_texture )
				{
					entry.image_source = const_cast<FeImageLoaderEntry *>( static_cast<const FeImageLoaderEntry *>( texture_id ) )->shared_from_this();
					entry.image_texture = loader.prepare_image( entry.image_source, texture_mipmap, texture_cube_map,
						texture_blocking, texture_premultiplied );
				}
				else if ( first_video && !entry.image_texture )
				{
					auto *media = const_cast<FeMedia *>( static_cast<const FeMedia *>( texture_id ) );
					unsigned int width = 0, height = 0;
					auto transfer = media->pin_video_transfer( width, height );
					auto pixels = transfer ? nullptr : media->pin_video_frame( width, height, texture_blocking );
					// A busy producer or an unavailable first frame stays pending.
					// It must not fall back to allocating/copying on the frontend.
					if ( !pixels && !transfer && ( !texture_blocking || media->get_video_frame_serial() != 0 ) ) return;
					if ( pixels || transfer ) entry.image_texture = loader.prepare_video( std::move( pixels ), width, height,
						texture_mipmap, texture_cube_map, content_version, std::move( transfer ) );
				}
				if ( entry.image_texture )
				{
					if ( !use_image_texture( entry, texture_blocking ) )
					{
						if ( entry.image_texture->status == FeImageTexture::Failed )
						{
							m_texture_failures[key] = content_version;
							success = false;
						}
						return;
					}
					entry.last_upload_frame = frame_number;
					if ( image_source || entry.last_upload_content_version == content_version ) return;
				}
				else if ( image_source ) return;
			}
			const bool had_texture = ( entry.gpu_texture != nullptr );
			const bool has_explicit_content_version = ( texture_content_version != 0 );
			const bool needs_upload =
				!had_texture ||
				( previous_width != texture_width ) ||
				( previous_height != texture_height ) ||
				( previous_mipmapped != texture_mipmap ) ||
				( previous_cube_map != texture_cube_map ) ||
				( has_explicit_content_version &&
					entry.last_upload_content_version != content_version ) ||
				( texture_dynamic && entry.last_upload_content_version != content_version );

			if ( needs_upload )
			{
				// Only asynchronous artwork may spread GPU setup over frames.
				// Legacy blocking loads must appear together on this draw.
				const bool new_artwork = !had_texture &&
					( texture_source_type == FeRenderTextureSourceMedia || texture_source_type == FeRenderTextureSourceRawRgba );
				if ( new_artwork && !texture_blocking && new_upload_time >= 2000000 )
					return;
				const Uint64 start = new_artwork ? SDL_GetTicksNS() : 0;
				if ( !command_buffer )
					command_buffer = SDL_AcquireGPUCommandBuffer( m_device );
				if ( command_buffer && upload_texture( texture_id, texture_source_type, entry, command_buffer, texture_blocking ) )
				{
					entry.last_upload_frame = frame_number;
					entry.last_upload_content_version = content_version;
					if ( preloads ) uploads.push_back( key );
				}
				else
				{
					success = false;
					m_texture_failures[key] = content_version;
				}
				if ( new_artwork )
					new_upload_time += SDL_GetTicksNS() - start;
			}
		}
	};

	auto sync_geometry = [&]( const FeRenderGeometry &image )
	{
		for ( const auto &stencil : image.stencils )
			for ( const auto *plane : { &stencil.image, &stencil.mask } )
			{
				const auto &binding = plane->texture;
				sync_binding( binding.texture_id, binding.texture_source_type, binding.width, binding.height,
					binding.mipmap, binding.dynamic, binding.content_version, binding.blocking, false, binding.premultiplied );
			}
		sync_binding(
			image.texture_id,
			image.texture_source_type,
			image.texture_width,
			image.texture_height,
			image.texture_mipmap,
			image.texture_dynamic,
			image.texture_content_version,
			image.texture_blocking, false, image.texture_premultiplied );
		for ( const auto *plane : { &image.cutout_plane, &image.image_mask_plane, &image.cutout_mask_plane } )
		{
			const auto &binding = plane->texture;
			sync_binding( binding.texture_id, binding.texture_source_type, binding.width, binding.height,
				binding.mipmap, binding.dynamic, binding.content_version, binding.blocking, false, binding.premultiplied );
		}

		const FeShader *shaders[] = { image.shader,
			image.geometry_kind == FeRenderGeometryObjectPbr ? image.pbr_material.artwork_shader : nullptr };
		for ( const auto *shader : shaders )
			if ( shader ) for ( const auto &param : shader->get_texture_param_images() )
			{
				const auto *sample = param.second;
				if ( !sample || shader->uses_current_texture( param.first.c_str() ) ) continue;
				const auto *container = sample->get_texture_container();
				if ( !container ) continue;
				sync_binding( container->get_texture_source_id(), container->get_texture_source_type(),
					sample->get_texture_width(), sample->get_texture_height(), sample->get_mipmap(),
					container->is_volatile_texture(), container->get_texture_content_version(), container->is_texture_blocking(),
					false, container->is_premultiplied() );
			}
		if ( image.mask_enabled )
		{
			const auto &binding = image.mask_texture;
			sync_binding( binding.texture_id, binding.texture_source_type, binding.width, binding.height,
				binding.mipmap, false, binding.content_version, binding.blocking );
		}

		if ( image.geometry_kind == FeRenderGeometryObjectPbr )
		{
			const FeRenderTextureBinding *bindings[] =
			{
				&image.pbr_material.base_color_texture,
				&image.pbr_material.metallic_roughness_texture,
				&image.pbr_material.normal_texture,
				&image.pbr_material.occlusion_texture,
				&image.pbr_material.emissive_texture,
				&image.pbr_material.cubemap_texture
			};
			for ( int binding_index = 0; binding_index < FE_RENDER_PBR_TEXTURE_COUNT; ++binding_index )
			{
				const FeRenderTextureBinding *binding = bindings[binding_index];
				if ( !binding )
					continue;

				sync_binding(
					binding->texture_id,
					binding->texture_source_type,
					binding->width,
					binding->height,
					binding->mipmap,
					binding->dynamic,
					binding->content_version,
					binding->blocking,
					binding_index == FE_RENDER_PBR_CUBEMAP_TEXTURE_INDEX, binding->premultiplied );
			}
		}
	};

	if ( !preloads )
	{
		for ( const FeRenderGeometry &image : m_frame.images )
			sync_geometry( image );
		for ( const FeRenderSurfaceFrame &surface : m_frame.surfaces )
			for ( const FeRenderGeometry &image : surface.geometry )
				sync_geometry( image );
	}

	if ( extra_geometry )
		for ( const FeRenderGeometry &image : *extra_geometry )
			sync_geometry( image );
	for ( const auto &binding : bindings )
		sync_binding( binding.texture_id, binding.texture_source_type, binding.width, binding.height,
			binding.mipmap, false, binding.content_version, binding.blocking, false, binding.premultiplied );

	const bool flushed = flush_video_uploads();
	if ( !flushed )
		for ( const auto &binding : bindings )
		{
			const TextureKey key{ binding.texture_id, binding.mipmap, false, binding.premultiplied };
			auto found = m_textures.find( key );
			if ( found != m_textures.end() && !found->second.gpu_texture )
				m_texture_failures[key] = binding.content_version;
		}
	success = flushed && success;
	if ( command_buffer && !submit_texture_commands( command_buffer ) )
	{
		FeLog() << "SDL: texture upload submission failed: " << SDL_GetError() << std::endl;
		if ( preloads )
		{
			for ( const auto &key : uploads )
			{
				auto &entry = m_textures[key];
				m_texture_failures[key] = entry.last_upload_content_version;
				release_texture( entry );
			}
		}
		else
		{
			clear_textures();
			for ( const auto &binding : bindings )
				m_texture_failures[{ binding.texture_id, binding.mipmap, false, binding.premultiplied }] = binding.content_version;
		}
		return false;
	}

	if ( preloads ) return success;
	for ( auto it = m_textures.begin(); it != m_textures.end(); )
	{
		if ( it->second.last_seen_frame != m_frame.frame_number )
		{
			retire_texture( it->second );
			it = m_textures.erase( it );
		}
		else
			++it;
	}
	return success;
}

FeSdl3GpuContext::TextureStatus FeSdl3GpuContext::texture_status( const FeRenderTextureBinding &binding, bool current_content ) const
{
	const TextureKey key{ binding.texture_id, binding.mipmap, false, binding.premultiplied };
	auto failure = m_texture_failures.find( key );
	if ( failure != m_texture_failures.end() && failure->second == binding.content_version ) return TextureFailed;
	auto found = m_textures.find( key );
	if ( found == m_textures.end() ) return TexturePending;
	const auto &entry = found->second;
	return entry.gpu_texture && entry.width == binding.width && entry.height == binding.height &&
		( !current_content || ( !entry.upload_pending && entry.last_upload_content_version == binding.content_version ) ) ? TextureReady : TexturePending;
}

void FeSdl3GpuContext::clear_textures()
{
	m_texture_failures.clear();
	for ( auto &entry : m_textures )
	{
		release_texture( entry.second );
	}

	m_textures.clear();
	for ( auto &entry : m_spare_textures )
		release_texture( entry );
	m_spare_textures.clear();
	m_spare_texture_bytes = 0;
}

void FeSdl3GpuContext::release_geometry_buffer( GeometryBufferEntry &entry )
{
	if ( entry.vertex_buffer )
	{
		if ( m_vertex_upload_command_buffer )
			m_vertex_upload_retired_buffers.push_back( entry.vertex_buffer );
		else
			SDL_ReleaseGPUBuffer( m_device, entry.vertex_buffer );
		entry.vertex_buffer = nullptr;
		entry.vertex_buffer_size = 0;
		entry.vertex_count = 0;
	}
}

void FeSdl3GpuContext::clear_geometry_buffers()
{
	for ( auto &entry : m_geometry_buffers )
		release_geometry_buffer( entry.second );

	m_geometry_buffers.clear();
}

bool FeSdl3GpuContext::ensure_geometry_vertex_buffer( const PreparedImage &image, SDL_GPUBuffer *&buffer )
{
	buffer = nullptr;
	if ( !image.external_vertex_id || !image.external_vertices || image.vertex_count == 0 )
		return false;

	GeometryBufferEntry &entry = m_geometry_buffers[ image.external_vertex_id ];
	entry.last_seen_frame = m_frame.frame_number;
	if ( !entry.vertex_buffer || entry.vertex_count != image.vertex_count )
	{
		if ( !upload_vertex_buffer( image.external_vertices, image.vertex_count, entry.vertex_buffer, entry.vertex_buffer_size ) )
			return false;

		entry.vertex_count = image.vertex_count;
	}

	buffer = entry.vertex_buffer;
	return buffer != nullptr;
}

void FeSdl3GpuContext::build_prepared_images()
{
	prepare_geometry_batch( m_frame.images, true, m_prepared_images, m_vertex_stream );
}

void FeSdl3GpuContext::prepare_geometry_batch(
	const std::vector<FeRenderGeometry> &geometry,
	bool use_surface_targets,
	std::vector<PreparedImage> &prepared_images,
	std::vector<FeRenderVertex> &vertex_stream )
{
	prepared_images.clear();
	vertex_stream.clear();
	prepared_images.reserve( geometry.size() );
	std::size_t total_vertices = 0;
	for ( const FeRenderGeometry &image : geometry )
		if ( image.geometry_kind != FeRenderGeometryObjectPbr || !image.has_external_vertices() )
			total_vertices += image.get_vertex_count();
	vertex_stream.reserve( total_vertices );

	for ( const FeRenderGeometry &image : geometry )
	{
		PreparedImage prepared = {};
		prepared.geometry = &image;
		prepared.gpu_texture = nullptr;
		for ( SDL_GPUTexture *&texture : prepared.pbr_textures )
			texture = nullptr;
		prepared.external_vertices = nullptr;
		prepared.external_vertex_id = nullptr;
		prepared.first_vertex = vertex_stream.size();
		prepared.vertex_count = image.get_vertex_count();
		prepared.blend_mode = image.blend_mode;
		prepared.zbuffer = image.zbuffer;
		prepared.translucent_depth = geometry_uses_translucent_depth_pipeline( image );
		prepared.translucent_depth_prepass =
			prepared.translucent_depth && image.translucent_depth_prepass;
		prepared.object_pbr = ( image.geometry_kind == FeRenderGeometryObjectPbr );
		prepared.texture_repeated = image.texture_repeated;
		prepared.texture_smooth = image.texture_smooth;
		prepared.texture_mipmap = image.texture_mipmap;
		prepared.custom_shader = nullptr;
		prepared.builtin_shader = nullptr;
		prepared.pbr_custom_shader = nullptr;
		prepared.pbr_instance_first = 0;
		prepared.pbr_instance_count = image.has_pbr_instances()
			? static_cast<Uint32>( image.pbr_instances.size() )
			: 1u;
		prepared.pbr_instance_head = true;
		float texture_width = 1.0f;
		float texture_height = 1.0f;
		const FeImageTexture *image_texture = nullptr;

		if ( image.textured )
		{
			if ( use_surface_targets )
			{
				auto surface_it = m_surfaces.find( image.texture_id );
				if ( surface_it != m_surfaces.end() )
				{
					prepared.gpu_texture = surface_it->second.color_texture;
					texture_width = static_cast<float>( surface_it->second.width );
					texture_height = static_cast<float>( surface_it->second.height );
				}
			}

			if ( !prepared.gpu_texture )
			{
				auto it = m_textures.find( { image.texture_id, image.texture_mipmap, false, image.texture_premultiplied } );
				prepared.gpu_texture = ( it != m_textures.end() ) ? it->second.gpu_texture : nullptr;
				if ( prepared.gpu_texture )
				{
					image_texture = it->second.image_texture.get();
					texture_width = static_cast<float>( it->second.texture_info.width );
					texture_height = static_cast<float>( it->second.texture_info.height );
				}
			}
		}
		else
			prepared.gpu_texture = ensure_white_texture() ? m_white_texture : nullptr;

		prepared.cutout_texture = prepared.gpu_texture;
		bool mask_pending = false;
		for ( const auto *plane : { &image.image_mask_plane, &image.cutout_mask_plane } )
			if ( plane->texture.texture_id && texture_status( plane->texture, true ) == TexturePending ) mask_pending = true;
		if ( mask_pending ) continue;
		if ( !image.stencils.empty() )
		{
			if ( !ensure_white_texture() ) continue;
			for ( const auto &stencil : image.stencils )
				for ( const auto *plane : { &stencil.image, &stencil.mask } )
					if ( plane->texture.texture_id && m_surfaces.find( plane->texture.texture_id ) == m_surfaces.end() &&
						texture_status( plane->texture, true ) == TexturePending ) mask_pending = true;
			if ( mask_pending ) continue;
		}
		if ( image.cutout_mode & FeRenderCutoutApply )
		{
			const auto &binding = image.cutout_plane.texture;
			prepared.cutout_texture = nullptr;
			if ( use_surface_targets )
			{
				auto surface = m_surfaces.find( binding.texture_id );
				if ( surface != m_surfaces.end() ) prepared.cutout_texture = surface->second.color_texture;
			}
			if ( !prepared.cutout_texture )
			{
				auto texture = m_textures.find( { binding.texture_id, binding.mipmap, false, binding.premultiplied } );
				if ( texture != m_textures.end() ) prepared.cutout_texture = texture->second.gpu_texture;
			}
			if ( !prepared.cutout_texture ) continue;
		}

		if ( prepared.object_pbr )
		{
			const FeRenderTextureBinding *bindings[] =
			{
				&image.pbr_material.base_color_texture,
				&image.pbr_material.metallic_roughness_texture,
				&image.pbr_material.normal_texture,
				&image.pbr_material.occlusion_texture,
				&image.pbr_material.emissive_texture,
				&image.pbr_material.cubemap_texture
			};

			for ( int binding_index = 0; binding_index < FE_RENDER_PBR_TEXTURE_COUNT; ++binding_index )
			{
				const FeRenderTextureBinding &binding = *bindings[binding_index];
				SDL_GPUTexture *binding_texture = nullptr;
				if ( binding.texture_id && use_surface_targets )
				{
					auto surface_it = m_surfaces.find( binding.texture_id );
					if ( surface_it != m_surfaces.end() )
						binding_texture = surface_it->second.color_texture;
				}
				if ( !binding_texture && binding.texture_id )
				{
					auto it = m_textures.find( { binding.texture_id, binding.mipmap,
						binding_index == FE_RENDER_PBR_CUBEMAP_TEXTURE_INDEX, binding.premultiplied } );
					binding_texture = ( it != m_textures.end() ) ? it->second.gpu_texture : nullptr;
				}
				if ( binding_texture )
					prepared.pbr_textures[binding_index] = binding_texture;
				else if ( binding_index == FE_RENDER_PBR_CUBEMAP_TEXTURE_INDEX )
					prepared.pbr_textures[binding_index] =
						ensure_white_cube_texture() ? m_white_cube_texture : nullptr;
				else
					prepared.pbr_textures[binding_index] =
						ensure_white_texture() ? m_white_texture : nullptr;
			}

			if ( !prepared.gpu_texture )
				prepared.gpu_texture = ensure_white_texture() ? m_white_texture : nullptr;

			if ( image.pbr_material.artwork_shader || !image.stencils.empty() )
				prepared.pbr_custom_shader = get_pbr_custom_shader_entry( image );
		}

		if ( image.letterbox && !image.mask_enabled && !ensure_white_texture() ) continue;
		if ( !prepared.object_pbr && image.custom_shader )
			prepared.custom_shader = get_custom_shader_entry( image );
		if ( !prepared.object_pbr && ( image.uses_mask_shader() || !image.stencils.empty() || uses_font_coverage( image ) ) && !prepared.custom_shader )
			prepared.custom_shader = get_mask_shader_entry( image );
		else if ( !prepared.object_pbr && !image.custom_shader && image.cutout_mode != 0 )
			prepared.custom_shader = get_builtin_blend_shader_entry( image.blend_mode, image );
		else if ( !prepared.object_pbr && !image.custom_shader && image.textured &&
			( image.blend_mode == FeBlend::Screen ||
				image.blend_mode == FeBlend::Multiply ||
				image.blend_mode == FeBlend::Overlay ||
				image.blend_mode == FeBlend::Premultiplied ||
				image.blend_mode == FeBlend::IgnoreAlpha ||
				image.blend_mode == FeBlend::InvertAlpha ||
				image.blend_mode == FeBlend::InvertRGB ) )
			prepared.builtin_shader = get_fast_builtin_shader_entry( image.blend_mode );

		if ( ( !image.stencils.empty() || uses_font_coverage( image ) ) &&
			!( prepared.object_pbr ? prepared.pbr_custom_shader != nullptr : prepared.custom_shader != nullptr ) ) continue;
		if ( image.geometry_kind == FeRenderGeometryObjectPbr && image.has_external_vertices() )
		{
			prepared.external_vertices = image.external_vertices;
			prepared.external_vertex_id = image.external_vertex_id;
			prepared_images.push_back( prepared );
			continue;
		}

		const FeRenderVertex *vertex_data = image.get_vertex_data();
		const std::size_t vertex_count = image.get_vertex_count();
		if ( prepared.custom_shader )
		{
			texture_width = image.texture_width;
			texture_height = image.texture_height;
		}
		// Normalize once per vertex, rather than once per fragment. Builtin
		// shaders use the bound texture size, including a resized font atlas.
		if ( prepared.custom_shader && can_build_mask_mesh( image ) )
		{
			std::vector<FeRenderVertex> opaque;
			const FeRenderTextureBinding &binding = image.mask_texture;
			auto mask = m_textures.find( { binding.texture_id, binding.mipmap, false } );
			bool opaque_center = mask != m_textures.end() && mask->second.gpu_texture
				&& is_opaque_mask_center( image, mask->second.image_texture.get() );
			build_mask_mesh( image, vertex_stream, opaque, texture_width, texture_height, opaque_center );
			prepared.vertex_count = vertex_stream.size() - prepared.first_vertex;
			if ( !opaque.empty() )
			{
				if ( prepared.vertex_count ) prepared_images.push_back( prepared );

				PreparedImage center = prepared;
				center.skip_mask = true;
				center.custom_shader = nullptr;
				center.builtin_shader = nullptr;
				center.first_vertex = vertex_stream.size();
				center.vertex_count = opaque.size();
				vertex_stream.insert( vertex_stream.end(), opaque.begin(), opaque.end() );
				prepared_images.push_back( center );
				continue;
			}
		}
		else if ( !prepared.object_pbr && image.textured && texture_width > 0.0f && texture_height > 0.0f )
		{
			// A collapsed transparent region cannot affect an alpha-blended
			// colour target unless the draw also affects depth or stencils.
			bool skip_transparent = !prepared.custom_shader && !prepared.builtin_shader && !image.custom_shader
				&& !image.mask_enabled && !image.letterbox && !image.zbuffer && image.stencils.empty()
				&& !image.cutout_mode && image.blend_mode == FeBlend::Alpha
				&& image.texture_source_type == FeRenderTextureSourceImage
				&& image_texture && !image.texture_repeated;

			unsigned black_mask = 0;
			if ( prepared.custom_shader && prepared.custom_shader->black_center_mask )
			{
				if ( image.shader && !prepared.custom_shader->has_custom_vertex &&
					!image.mask_enabled && !image.letterbox && !image.zbuffer && image.stencils.empty() &&
					!image.cutout_mode && ( image.blend_mode == FeBlend::Alpha || image.blend_mode == FeBlend::Premultiplied ) &&
					image.texture_source_type == FeRenderTextureSourceImage && image_texture && !image.texture_repeated )
				{
					const auto &sampler = prepared.custom_shader->fragment_samplers.front();
					if ( image.shader->uses_current_texture( sampler.name.c_str() ) ||
						!image.shader->get_texture_param_image( sampler.name.c_str() ) )
						black_mask = prepared.custom_shader->black_center_mask;
				}
			}
			for ( std::size_t vertex_index = 0; vertex_index < vertex_count; ++vertex_index )
			{
				if ( ( skip_transparent || black_mask != 0 ) && vertex_index % 3 == 0 && vertex_index + 2 < vertex_count )
				{
					if ( is_transparent_triangle( image, vertex_data + vertex_index, *image_texture, black_mask ) )
					{
						vertex_index += 2;
						continue;
					}
				}
				FeRenderVertex vertex = vertex_data[vertex_index];
				vertex.u /= texture_width;
				vertex.v /= texture_height;
				vertex_stream.push_back( vertex );
			}
			prepared.vertex_count = vertex_stream.size() - prepared.first_vertex;
		}
		else if ( vertex_count > 0 )
			vertex_stream.insert( vertex_stream.end(), vertex_data, vertex_data + vertex_count );

		prepared_images.push_back( prepared );
	}
}

bool FeSdl3GpuContext::can_instance_pbr_images( const PreparedImage &lhs, const PreparedImage &rhs ) const
{
	if ( !lhs.geometry || !rhs.geometry )
		return false;
	if ( lhs.geometry->stencils != rhs.geometry->stencils ) return false;

	if ( lhs.vertex_count != rhs.vertex_count
		|| lhs.external_vertex_id != rhs.external_vertex_id
		|| lhs.zbuffer != rhs.zbuffer
		|| lhs.translucent_depth != rhs.translucent_depth
		|| lhs.translucent_depth_prepass != rhs.translucent_depth_prepass
		|| lhs.geometry->clip_enabled != rhs.geometry->clip_enabled
		|| lhs.geometry->clip_x != rhs.geometry->clip_x
		|| lhs.geometry->clip_y != rhs.geometry->clip_y
		|| lhs.geometry->clip_width != rhs.geometry->clip_width
		|| lhs.geometry->clip_height != rhs.geometry->clip_height )
	{
		return false;
	}

	const FeRenderPbrMaterial &lhs_material = lhs.geometry->pbr_material;
	const FeRenderPbrMaterial &rhs_material = rhs.geometry->pbr_material;
	if ( lhs_material.alpha_mode != rhs_material.alpha_mode
		|| lhs_material.unlit != rhs_material.unlit
		|| lhs_material.double_sided != rhs_material.double_sided
		|| lhs_material.use_base_color_alpha != rhs_material.use_base_color_alpha
		|| lhs_material.artwork_shader != rhs_material.artwork_shader
		|| lhs_material.artwork_shader_emissive != rhs_material.artwork_shader_emissive
		|| lhs_material.metallic_factor != rhs_material.metallic_factor
		|| lhs_material.roughness_factor != rhs_material.roughness_factor
		|| lhs_material.ior != rhs_material.ior
		|| lhs_material.normal_scale != rhs_material.normal_scale
		|| lhs_material.occlusion_strength != rhs_material.occlusion_strength
		|| lhs_material.alpha_cutoff != rhs_material.alpha_cutoff
		|| lhs.geometry->ambient_light != rhs.geometry->ambient_light
		|| lhs.geometry->light_count != rhs.geometry->light_count )
	{
		return false;
	}

	for ( int i = 0; i < 4; ++i )
	{
		if ( lhs_material.base_color_factor[i] != rhs_material.base_color_factor[i] )
			return false;
	}

	for ( int i = 0; i < 3; ++i )
	{
		if ( lhs_material.emissive_factor[i] != rhs_material.emissive_factor[i]
			|| lhs.geometry->ambient_color[i] != rhs.geometry->ambient_color[i] )
		{
			return false;
		}
	}

	auto binding_matches = []( const FeRenderTextureBinding &a, const FeRenderTextureBinding &b ) -> bool
	{
		return a.texture_id == b.texture_id
			&& a.texture_source_type == b.texture_source_type
			&& a.repeated == b.repeated
			&& a.smooth == b.smooth
			&& a.mipmap == b.mipmap
			&& a.premultiplied == b.premultiplied
			&& a.aniso == b.aniso
			&& a.width == b.width
			&& a.height == b.height
			&& a.content_version == b.content_version
			&& a.offset_u == b.offset_u
			&& a.offset_v == b.offset_v
			&& a.scale_u == b.scale_u
			&& a.scale_v == b.scale_v
			&& a.fit_scale_u == b.fit_scale_u
			&& a.fit_scale_v == b.fit_scale_v
			&& a.texcoord_set == b.texcoord_set;
	};

	if ( !binding_matches( lhs_material.base_color_texture, rhs_material.base_color_texture )
		|| !binding_matches( lhs_material.metallic_roughness_texture, rhs_material.metallic_roughness_texture )
		|| !binding_matches( lhs_material.normal_texture, rhs_material.normal_texture )
		|| !binding_matches( lhs_material.occlusion_texture, rhs_material.occlusion_texture )
		|| !binding_matches( lhs_material.emissive_texture, rhs_material.emissive_texture )
		|| !binding_matches( lhs_material.cubemap_texture, rhs_material.cubemap_texture ) )
	{
		return false;
	}

	for ( int i = 0; i < FE_RENDER_PBR_TEXTURE_COUNT; ++i )
	{
		if ( lhs.pbr_textures[i] != rhs.pbr_textures[i] )
			return false;
	}

	for ( int light_index = 0; light_index < lhs.geometry->light_count; ++light_index )
	{
		const FeRenderPbrLight &lhs_light = lhs.geometry->lights[light_index];
		const FeRenderPbrLight &rhs_light = rhs.geometry->lights[light_index];
		if ( lhs_light.type != FeRenderPbrLightDirectional
			|| rhs_light.type != FeRenderPbrLightDirectional
			|| lhs_light.type != rhs_light.type
			|| lhs_light.intensity != rhs_light.intensity
			|| lhs_light.range != rhs_light.range
			|| lhs_light.inner_cone_cos != rhs_light.inner_cone_cos
			|| lhs_light.outer_cone_cos != rhs_light.outer_cone_cos
			|| lhs_light.radius != rhs_light.radius )
		{
			return false;
		}

		for ( int i = 0; i < 3; ++i )
		{
			if ( lhs_light.color[i] != rhs_light.color[i]
				|| lhs_light.direction[i] != rhs_light.direction[i] )
			{
				return false;
			}
		}
	}

	return true;
}

std::uint64_t FeSdl3GpuContext::compute_pbr_instance_batch_hash( const PreparedImage &image ) const
{
	if ( !image.geometry )
		return 0;

	std::uint64_t hash = 1469598103934665603ULL;
	hash = hash_combine( hash, static_cast<std::uint64_t>( image.vertex_count ) );
	hash = hash_combine( hash, reinterpret_cast<std::uint64_t>( image.external_vertex_id ) );
	hash = hash_combine( hash, static_cast<std::uint64_t>( image.zbuffer ? 1 : 0 ) );
	hash = hash_combine( hash, static_cast<std::uint64_t>( image.translucent_depth ? 1 : 0 ) );
	hash = hash_combine( hash, static_cast<std::uint64_t>( image.translucent_depth_prepass ? 1 : 0 ) );

	const FeRenderGeometry &geometry = *image.geometry;
	hash = geometry.hash_stencils( hash );
	hash = hash_combine( hash, static_cast<std::uint64_t>( geometry.clip_enabled ? 1 : 0 ) );
	hash = hash_combine( hash, static_cast<std::uint64_t>( geometry.clip_x ) );
	hash = hash_combine( hash, static_cast<std::uint64_t>( geometry.clip_y ) );
	hash = hash_combine( hash, static_cast<std::uint64_t>( geometry.clip_width ) );
	hash = hash_combine( hash, static_cast<std::uint64_t>( geometry.clip_height ) );
	const FeRenderPbrMaterial &material = geometry.pbr_material;
	hash = hash_combine( hash, static_cast<std::uint64_t>( material.alpha_mode ) );
	hash = hash_combine( hash, static_cast<std::uint64_t>( material.unlit ? 1 : 0 ) );
	hash = hash_combine( hash, static_cast<std::uint64_t>( material.double_sided ? 1 : 0 ) );
	hash = hash_combine( hash, static_cast<std::uint64_t>( material.use_base_color_alpha ? 1 : 0 ) );
	hash = hash_combine( hash, reinterpret_cast<std::uint64_t>( material.artwork_shader ) );
	hash = hash_combine( hash, static_cast<std::uint64_t>( material.artwork_shader_emissive ? 1 : 0 ) );
	hash = hash_float_bits( hash, material.metallic_factor );
	hash = hash_float_bits( hash, material.roughness_factor );
	hash = hash_float_bits( hash, material.ior );
	hash = hash_float_bits( hash, material.normal_scale );
	hash = hash_float_bits( hash, material.occlusion_strength );
	hash = hash_float_bits( hash, material.alpha_cutoff );
	hash = hash_float_bits( hash, geometry.ambient_light );
	hash = hash_combine( hash, static_cast<std::uint64_t>( geometry.light_count ) );

	for ( int i = 0; i < 4; ++i )
		hash = hash_float_bits( hash, material.base_color_factor[i] );
	for ( int i = 0; i < 3; ++i )
	{
		hash = hash_float_bits( hash, material.emissive_factor[i] );
		hash = hash_float_bits( hash, geometry.ambient_color[i] );
	}

	auto hash_binding = [&]( const FeRenderTextureBinding &binding )
	{
		hash = hash_combine( hash, reinterpret_cast<std::uint64_t>( binding.texture_id ) );
		hash = hash_combine( hash, static_cast<std::uint64_t>( binding.texture_source_type ) );
		hash = hash_combine( hash, static_cast<std::uint64_t>( binding.repeated ? 1 : 0 ) );
		hash = hash_combine( hash, static_cast<std::uint64_t>( binding.smooth ? 1 : 0 ) );
		hash = hash_combine( hash, static_cast<std::uint64_t>( binding.mipmap ? 1 : 0 ) );
		hash = hash_combine( hash, binding.premultiplied );
		hash = hash_combine( hash, static_cast<std::uint64_t>( binding.aniso ? 1 : 0 ) );
		hash = hash_float_bits( hash, binding.width );
		hash = hash_float_bits( hash, binding.height );
		hash = hash_combine( hash, binding.content_version );
		hash = hash_float_bits( hash, binding.offset_u );
		hash = hash_float_bits( hash, binding.offset_v );
		hash = hash_float_bits( hash, binding.scale_u );
		hash = hash_float_bits( hash, binding.scale_v );
		hash = hash_float_bits( hash, binding.fit_scale_u );
		hash = hash_float_bits( hash, binding.fit_scale_v );
		hash = hash_combine( hash, static_cast<std::uint64_t>( binding.texcoord_set ) );
	};

	hash_binding( material.base_color_texture );
	hash_binding( material.metallic_roughness_texture );
	hash_binding( material.normal_texture );
	hash_binding( material.occlusion_texture );
	hash_binding( material.emissive_texture );
	hash_binding( material.cubemap_texture );

	for ( int i = 0; i < FE_RENDER_PBR_TEXTURE_COUNT; ++i )
		hash = hash_combine( hash, reinterpret_cast<std::uint64_t>( image.pbr_textures[i] ) );

	for ( int light_index = 0; light_index < geometry.light_count; ++light_index )
	{
		const FeRenderPbrLight &light = geometry.lights[light_index];
		hash = hash_combine( hash, static_cast<std::uint64_t>( light.type ) );
		hash = hash_float_bits( hash, light.intensity );
		hash = hash_float_bits( hash, light.range );
		hash = hash_float_bits( hash, light.inner_cone_cos );
		hash = hash_float_bits( hash, light.outer_cone_cos );
		hash = hash_float_bits( hash, light.radius );
		for ( int i = 0; i < 3; ++i )
		{
			hash = hash_float_bits( hash, light.color[i] );
			hash = hash_float_bits( hash, light.direction[i] );
		}
	}

	return hash;
}

void FeSdl3GpuContext::build_pbr_instance_batches(
	std::vector<PreparedImage> &prepared_images,
	std::vector<PbrInstanceEntry> &instance_data ) const
{
	instance_data.clear();
	instance_data.reserve( prepared_images.size() );

	for ( PreparedImage &image : prepared_images )
	{
		image.pbr_instance_first = 0;
		image.pbr_instance_count = 0;
		image.pbr_instance_head = false;
	}

	auto append_instance = [&]( PreparedImage &image )
	{
		if ( !image.geometry )
			return;

		PbrInstanceEntry instance = {};
		std::memcpy( instance.model, image.geometry->model_matrix, sizeof( instance.model ) );
		for ( int row = 0; row < 3; ++row )
		{
			instance.normal_matrix[row][0] = image.geometry->normal_matrix[row * 3 + 0];
			instance.normal_matrix[row][1] = image.geometry->normal_matrix[row * 3 + 1];
			instance.normal_matrix[row][2] = image.geometry->normal_matrix[row * 3 + 2];
			instance.normal_matrix[row][3] = 0.0f;
		}

		image.pbr_instance_first = static_cast<Uint32>( instance_data.size() );
		image.pbr_instance_count = 1;
		image.pbr_instance_head = true;
		instance_data.push_back( instance );
	};

	for ( std::size_t image_index = 0; image_index < prepared_images.size(); ++image_index )
	{
		PreparedImage &image = prepared_images[image_index];
		if ( !image.object_pbr || !image.geometry || image.pbr_instance_head || image.pbr_instance_count != 0 )
			continue;

		if ( image.geometry->has_pbr_instances() )
		{
			image.pbr_instance_first = static_cast<Uint32>( instance_data.size() );
			image.pbr_instance_count = static_cast<Uint32>( image.geometry->pbr_instances.size() );
			image.pbr_instance_head = true;
			for ( const FeRenderPbrInstance &instance : image.geometry->pbr_instances )
			{
				PbrInstanceEntry entry = {};
				std::memcpy( entry.model, instance.model_matrix, sizeof( entry.model ) );
				for ( int row = 0; row < 3; ++row )
				{
					entry.normal_matrix[row][0] = instance.normal_matrix[row * 3 + 0];
					entry.normal_matrix[row][1] = instance.normal_matrix[row * 3 + 1];
					entry.normal_matrix[row][2] = instance.normal_matrix[row * 3 + 2];
					entry.normal_matrix[row][3] = 0.0f;
				}
				instance_data.push_back( entry );
			}
			continue;
		}

		const bool safe_translucent_object =
			!image.translucent_depth || image.translucent_depth_prepass;
		const bool batchable_object =
			image.zbuffer &&
			safe_translucent_object &&
			( image.external_vertex_id != nullptr ) &&
			( image.external_vertices != nullptr );
		if ( !batchable_object )
		{
			append_instance( image );
			continue;
		}

		std::size_t run_end = image_index;
		while ( run_end < prepared_images.size() )
		{
			const PreparedImage &run_image = prepared_images[run_end];
			const bool safe_run_translucent_object =
				!run_image.translucent_depth || run_image.translucent_depth_prepass;
			if ( !run_image.object_pbr
				|| !run_image.geometry
				|| !run_image.zbuffer
				|| !safe_run_translucent_object
				|| !run_image.external_vertex_id
				|| !run_image.external_vertices )
			{
				break;
			}

			++run_end;
		}

		struct BatchRange
		{
			std::uint64_t hash;
			std::vector<std::size_t> indices;
		};

		std::vector<BatchRange> batches;
		batches.reserve( run_end - image_index );
		std::unordered_map<std::uint64_t, std::vector<std::size_t>> batch_lookup;
		batch_lookup.reserve( run_end - image_index );
		for ( std::size_t run_index = image_index; run_index < run_end; ++run_index )
		{
			PreparedImage &run_image = prepared_images[run_index];
			const std::uint64_t batch_hash = compute_pbr_instance_batch_hash( run_image );
			bool appended = false;
			auto lookup_it = batch_lookup.find( batch_hash );
			if ( lookup_it != batch_lookup.end() )
			{
				for ( std::size_t batch_lookup_index : lookup_it->second )
				{
					BatchRange &batch = batches[batch_lookup_index];
					if ( batch.indices.empty() )
						continue;

					if ( can_instance_pbr_images( prepared_images[batch.indices[0]], run_image ) )
					{
						batch.indices.push_back( run_index );
						appended = true;
						break;
					}
				}
			}

			if ( !appended )
			{
				BatchRange batch;
				batch.hash = batch_hash;
				batch.indices.push_back( run_index );
				batches.push_back( std::move( batch ) );
				batch_lookup[batch_hash].push_back( batches.size() - 1 );
			}
		}

		for ( const BatchRange &batch : batches )
		{
			if ( batch.indices.empty() )
				continue;

			PreparedImage &head = prepared_images[batch.indices[0]];
			head.pbr_instance_first = static_cast<Uint32>( instance_data.size() );
			head.pbr_instance_count = static_cast<Uint32>( batch.indices.size() );
			head.pbr_instance_head = true;

			for ( std::size_t batch_pos = 0; batch_pos < batch.indices.size(); ++batch_pos )
			{
				PreparedImage &batch_image = prepared_images[batch.indices[batch_pos]];
				PbrInstanceEntry instance = {};
				std::memcpy( instance.model, batch_image.geometry->model_matrix, sizeof( instance.model ) );
				for ( int row = 0; row < 3; ++row )
				{
					instance.normal_matrix[row][0] = batch_image.geometry->normal_matrix[row * 3 + 0];
					instance.normal_matrix[row][1] = batch_image.geometry->normal_matrix[row * 3 + 1];
					instance.normal_matrix[row][2] = batch_image.geometry->normal_matrix[row * 3 + 2];
					instance.normal_matrix[row][3] = 0.0f;
				}
				instance_data.push_back( instance );

				if ( batch_pos == 0 )
					continue;

				batch_image.pbr_instance_first = head.pbr_instance_first;
				batch_image.pbr_instance_count = 0;
				batch_image.pbr_instance_head = false;
			}
		}

		image_index = run_end - 1;
	}
}

bool FeSdl3GpuContext::is_available() const
{
	return ( m_device != nullptr ) && ( m_window != nullptr ) && m_window_claimed;
}

bool FeSdl3GpuContext::should_present() const
{
	// Empty frames clear overlays and keep presenting while artwork loads.
	return is_available() && has_submitted_frame();
}

bool FeSdl3GpuContext::has_submitted_frame() const
{
	return m_has_submitted_frame;
}

void FeSdl3GpuContext::prepare_pipelines( SDL_GPUTextureFormat format )
{
	const bool sample_count_changed = update_sample_count( format );
	const bool anisotropy_changed = update_anisotropy();
	if ( sample_count_changed || anisotropy_changed || m_swapchain_format != format || !m_blend_pipelines[0][FeBlend::Alpha] )
	{
		release_surfaces();
		release_custom_shaders();
		release_image_pipeline();
		release_pbr_pipeline();
		release_color_target();
		release_depth_target();
		m_swapchain_format = format;
		m_pipeline_attempted = false;
	}
	if ( !m_pipeline_attempted )
	{
		initialize_image_pipeline( format );
		initialize_pbr_pipeline( format );
		m_pipeline_attempted = true;
	}
}

bool FeSdl3GpuContext::capture_frame_rgba( std::vector<std::uint8_t> &pixels, int &width, int &height )
{
	if ( !is_available() || !has_submitted_frame() )
		return false;

	width = m_frame.viewport_width;
	height = m_frame.viewport_height;
	if (( width <= 0 ) || ( height <= 0 ))
	{
		int sdl_width = 0;
		int sdl_height = 0;
		SDL_GetWindowSizeInPixels( m_window, &sdl_width, &sdl_height );
		width = sdl_width;
		height = sdl_height;
	}

	if (( width <= 0 ) || ( height <= 0 ))
		return false;

	SDL_GPUTextureFormat target_format = m_swapchain_format;
	if ( target_format == SDL_GPU_TEXTUREFORMAT_INVALID )
		target_format = SDL_GetGPUSwapchainTextureFormat( m_device, m_window );

	switch ( target_format )
	{
	case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM:
	case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB:
	case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM:
	case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB:
		break;

	default:
		FeLog() << "SDL: Could not capture GPU frame: unsupported GPU texture format." << std::endl;
		return false;
	}

	prepare_pipelines( target_format );

	if ( !ensure_depth_target( width, height, geometry_needs_depth( m_frame.images ) ) )
		return false;

	if ( !m_blend_pipelines[ 0 ][ FeBlend::Alpha ] || !m_pbr_pipelines[ 0 ][ 0 ][ 0 ] )
		return false;

	SDL_GPUTextureCreateInfo texture_info = {};
	texture_info.type = SDL_GPU_TEXTURETYPE_2D;
	texture_info.format = target_format;
	texture_info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
	texture_info.width = static_cast<Uint32>( width );
	texture_info.height = static_cast<Uint32>( height );
	texture_info.layer_count_or_depth = 1;
	texture_info.num_levels = 1;
	texture_info.sample_count = SDL_GPU_SAMPLECOUNT_1;

	SDL_GPUTexture *color_texture = SDL_CreateGPUTexture( m_device, &texture_info );
	if ( !color_texture )
		return false;

	SDL_GPUTexture *msaa_color_texture = nullptr;
	if ( uses_multisampling() )
	{
		SDL_GPUTextureCreateInfo msaa_texture_info = texture_info;
		msaa_texture_info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
		msaa_texture_info.sample_count = m_sample_count;

		msaa_color_texture = SDL_CreateGPUTexture( m_device, &msaa_texture_info );
		if ( !msaa_color_texture )
		{
			SDL_ReleaseGPUTexture( m_device, color_texture );
			return false;
		}
	}

	SDL_GPUTransferBufferCreateInfo transfer_info = {};
	transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
	transfer_info.size = static_cast<Uint32>( width * height * 4 );

	SDL_GPUTransferBuffer *transfer_buffer = SDL_CreateGPUTransferBuffer( m_device, &transfer_info );
	if ( !transfer_buffer )
	{
		if ( msaa_color_texture )
			SDL_ReleaseGPUTexture( m_device, msaa_color_texture );
		SDL_ReleaseGPUTexture( m_device, color_texture );
		return false;
	}

	SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer( m_device );
	if ( !command_buffer )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		if ( msaa_color_texture )
			SDL_ReleaseGPUTexture( m_device, msaa_color_texture );
		SDL_ReleaseGPUTexture( m_device, color_texture );
		return false;
	}

	std::vector<SDL_GPUBuffer *> temporary_pbr_buffers;
	auto release_temporary_pbr_buffers = [&]()
	{
		for ( SDL_GPUBuffer *buffer : temporary_pbr_buffers )
			SDL_ReleaseGPUBuffer( m_device, buffer );

		temporary_pbr_buffers.clear();
	};

	if ( !render_surface_frames( command_buffer, &temporary_pbr_buffers ) )
	{
		release_temporary_pbr_buffers();
		SDL_CancelGPUCommandBuffer( command_buffer );
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		if ( msaa_color_texture )
			SDL_ReleaseGPUTexture( m_device, msaa_color_texture );
		SDL_ReleaseGPUTexture( m_device, color_texture );
		return false;
	}

	build_prepared_images();
	std::vector<PbrInstanceEntry> pbr_instance_data;
	build_pbr_instance_batches( m_prepared_images, pbr_instance_data );
	if ( !pbr_instance_data.empty() )
	{
		if ( !upload_gpu_vertex_buffer_data(
			command_buffer,
			pbr_instance_data.data(),
			static_cast<Uint32>( pbr_instance_data.size() * sizeof( PbrInstanceEntry ) ),
			m_pbr_instance_buffer,
			m_pbr_instance_buffer_size ) )
		{
			release_temporary_pbr_buffers();
			SDL_CancelGPUCommandBuffer( command_buffer );
			SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
			if ( msaa_color_texture )
				SDL_ReleaseGPUTexture( m_device, msaa_color_texture );
			SDL_ReleaseGPUTexture( m_device, color_texture );
			return false;
		}
	}
	else
		release_pbr_instance_buffer();

	SDL_GPUColorTargetInfo color_target = {};
	color_target.texture = uses_multisampling() ? msaa_color_texture : color_texture;
	color_target.mip_level = 0;
	color_target.layer_or_depth_plane = 0;
	color_target.clear_color = SDL_FColor{ 0.0f, 0.0f, 0.0f, 1.0f };
	color_target.load_op = SDL_GPU_LOADOP_CLEAR;
	color_target.store_op = uses_multisampling() ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE;
	color_target.resolve_texture = uses_multisampling() ? color_texture : nullptr;
	color_target.resolve_mip_level = 0;
	color_target.resolve_layer = 0;

	SDL_GPUDepthStencilTargetInfo depth_target = {};
	if ( m_depth_texture )
	{
		depth_target.texture = m_depth_texture;
		depth_target.clear_depth = 1.0f;
		depth_target.load_op = SDL_GPU_LOADOP_CLEAR;
		depth_target.store_op = SDL_GPU_STOREOP_STORE;
		depth_target.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
		depth_target.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
		depth_target.cycle = false;
		depth_target.clear_stencil = 0;
	}

	SDL_GPURenderPass *render_pass = SDL_BeginGPURenderPass(
		command_buffer,
		&color_target,
		1,
		m_depth_texture ? &depth_target : nullptr );
	if ( !render_pass )
	{
		release_temporary_pbr_buffers();
		SDL_CancelGPUCommandBuffer( command_buffer );
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		if ( msaa_color_texture )
			SDL_ReleaseGPUTexture( m_device, msaa_color_texture );
		SDL_ReleaseGPUTexture( m_device, color_texture );
		return false;
	}

	bool drew_anything = false;
	if ( !m_frame.images.empty() )
	{
		if ( !render_prepared_geometry_batch(
				render_pass,
				command_buffer,
				m_frame.camera,
				width,
				height,
				m_prepared_images,
				m_vertex_stream,
				&m_vertex_buffer,
				&m_vertex_buffer_size,
				&m_vertex_buffer_signature,
				true,
				m_depth_texture != nullptr,
				target_format,
				m_sample_count,
				!is_srgb_texture_format( target_format ),
				&temporary_pbr_buffers,
				drew_anything ) )
		{
			SDL_EndGPURenderPass( render_pass );
			release_temporary_pbr_buffers();
			SDL_CancelGPUCommandBuffer( command_buffer );
			SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
			if ( msaa_color_texture )
				SDL_ReleaseGPUTexture( m_device, msaa_color_texture );
			SDL_ReleaseGPUTexture( m_device, color_texture );
			return false;
		}
	}

	SDL_EndGPURenderPass( render_pass );

	SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass( command_buffer );
	if ( !copy_pass )
	{
		release_temporary_pbr_buffers();
		SDL_CancelGPUCommandBuffer( command_buffer );
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		if ( msaa_color_texture )
			SDL_ReleaseGPUTexture( m_device, msaa_color_texture );
		SDL_ReleaseGPUTexture( m_device, color_texture );
		return false;
	}

	SDL_GPUTextureRegion source = {};
	source.texture = color_texture;
	source.mip_level = 0;
	source.layer = 0;
	source.x = 0;
	source.y = 0;
	source.z = 0;
	source.w = static_cast<Uint32>( width );
	source.h = static_cast<Uint32>( height );
	source.d = 1;

	SDL_GPUTextureTransferInfo destination = {};
	destination.transfer_buffer = transfer_buffer;
	destination.offset = 0;
	destination.pixels_per_row = static_cast<Uint32>( width );
	destination.rows_per_layer = static_cast<Uint32>( height );

	SDL_DownloadFromGPUTexture( copy_pass, &source, &destination );
	SDL_EndGPUCopyPass( copy_pass );

	if ( !SDL_SubmitGPUCommandBuffer( command_buffer ) )
	{
		release_temporary_pbr_buffers();
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		if ( msaa_color_texture )
			SDL_ReleaseGPUTexture( m_device, msaa_color_texture );
		SDL_ReleaseGPUTexture( m_device, color_texture );
		return false;
	}
	release_temporary_pbr_buffers();

	if ( !SDL_WaitForGPUIdle( m_device ) )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		if ( msaa_color_texture )
			SDL_ReleaseGPUTexture( m_device, msaa_color_texture );
		SDL_ReleaseGPUTexture( m_device, color_texture );
		return false;
	}

	const std::uint8_t *mapped = static_cast<const std::uint8_t *>( SDL_MapGPUTransferBuffer( m_device, transfer_buffer, false ) );
	if ( !mapped )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		if ( msaa_color_texture )
			SDL_ReleaseGPUTexture( m_device, msaa_color_texture );
		SDL_ReleaseGPUTexture( m_device, color_texture );
		return false;
	}

	pixels.resize( static_cast<std::size_t>( width ) * static_cast<std::size_t>( height ) * 4 );
	if ( target_format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM ||
		 target_format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB )
	{
		for ( int i = 0; i < ( width * height ); ++i )
		{
			const int src = i * 4;
			pixels[ src + 0 ] = mapped[ src + 2 ];
			pixels[ src + 1 ] = mapped[ src + 1 ];
			pixels[ src + 2 ] = mapped[ src + 0 ];
			pixels[ src + 3 ] = mapped[ src + 3 ];
		}
	}
	else
	{
		std::memcpy( pixels.data(), mapped, pixels.size() );
	}

	SDL_UnmapGPUTransferBuffer( m_device, transfer_buffer );
	SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
	if ( msaa_color_texture )
		SDL_ReleaseGPUTexture( m_device, msaa_color_texture );
	SDL_ReleaseGPUTexture( m_device, color_texture );

	return true;
}

bool FeSdl3GpuContext::capture_surface_rgba( const void *surface_texture_id, std::vector<std::uint8_t> &pixels, int &width, int &height )
{
	if ( !is_available() || !surface_texture_id )
		return false;

	auto it = m_surfaces.find( surface_texture_id );
	if ( it == m_surfaces.end() || !it->second.color_texture || it->second.width <= 0 || it->second.height <= 0 )
		return false;

	const SurfaceEntry &entry = it->second;
	width = entry.width;
	height = entry.height;

	SDL_GPUTransferBufferCreateInfo transfer_info = {};
	transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
	transfer_info.size = static_cast<Uint32>( width * height * 4 );

	SDL_GPUTransferBuffer *transfer_buffer = SDL_CreateGPUTransferBuffer( m_device, &transfer_info );
	if ( !transfer_buffer )
		return false;

	SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer( m_device );
	if ( !command_buffer )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		return false;
	}

	SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass( command_buffer );
	if ( !copy_pass )
	{
		SDL_CancelGPUCommandBuffer( command_buffer );
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		return false;
	}

	SDL_GPUTextureRegion source = {};
	source.texture = entry.color_texture;
	source.mip_level = 0;
	source.layer = 0;
	source.x = 0;
	source.y = 0;
	source.z = 0;
	source.w = static_cast<Uint32>( width );
	source.h = static_cast<Uint32>( height );
	source.d = 1;

	SDL_GPUTextureTransferInfo destination = {};
	destination.transfer_buffer = transfer_buffer;
	destination.offset = 0;
	destination.pixels_per_row = static_cast<Uint32>( width );
	destination.rows_per_layer = static_cast<Uint32>( height );

	SDL_DownloadFromGPUTexture( copy_pass, &source, &destination );
	SDL_EndGPUCopyPass( copy_pass );

	if ( !SDL_SubmitGPUCommandBuffer( command_buffer ) )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		return false;
	}

	if ( !SDL_WaitForGPUIdle( m_device ) )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		return false;
	}

	const std::uint8_t *mapped = static_cast<const std::uint8_t *>( SDL_MapGPUTransferBuffer( m_device, transfer_buffer, false ) );
	if ( !mapped )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		return false;
	}

	const std::size_t pixel_count =
		static_cast<std::size_t>( width ) *
		static_cast<std::size_t>( height ) * 4;
	pixels.assign( mapped, mapped + pixel_count );

	SDL_UnmapGPUTransferBuffer( m_device, transfer_buffer );
	SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
	return true;
}

bool FeSdl3GpuContext::save_screenshot( const std::string &filename )
{
	int width = 0;
	int height = 0;
	std::vector<std::uint8_t> pixels;
	if ( !capture_frame_rgba( pixels, width, height ) )
		return false;

	return save_rgba_png( filename, width, height, pixels.data() );
}

namespace
{
	int clamp_blend_mode( int blend_mode )
	{
		if ( blend_mode < FeBlend::Alpha || blend_mode > FeBlend::None )
			return FeBlend::Alpha;
		return blend_mode;
	}

	struct FeSdl3GpuDrawUniforms
	{
		float projection[16];
		float viewport_width;
		float viewport_height;
		float plane_distance;
		float reserved;
	};

	struct FeSdl3GpuCustomVertexUniforms
	{
		float projection[16];
		float viewport_width;
		float viewport_height;
		float plane_distance;
		Uint32 vertex_offset;
		float values[FE_MAX_CUSTOM_SHADER_UNIFORMS * 4];
		float supplied[FE_MAX_CUSTOM_SHADER_UNIFORMS];
		float letterbox_size[4];
	};

	struct FeSdl3GpuPbrVertexUniforms
	{
		float projection[16];
		float viewport_width;
		float viewport_height;
		float plane_distance;
		float reserved;
	};

	struct FeSdl3GpuPbrLightUniform
	{
		float color_intensity[4];
		float position_range[4];
		float direction_inner[4];
		float outer_type[4];
	};

	struct FeSdl3GpuPbrFragmentUniforms
	{
		float base_color_factor[4];
		float emissive_factor[4];
		float material_params[4];
		float control[4];
		float ambient_color[4];
		float artwork_control[4];
		float cubemap_control[4];
		float transforms_offset_scale[5][4];
		float transforms_texcoord_fit[5][4];
		FeSdl3GpuPbrLightUniform lights[4];
	};

	SDL_GPUShaderFormat get_default_shader_formats()
	{
		SDL_GPUShaderFormat formats = SDL_GPU_SHADERFORMAT_SPIRV;

#if defined( SDL_PLATFORM_WINDOWS )
		formats |= SDL_GPU_SHADERFORMAT_DXIL;
#elif defined( SDL_PLATFORM_MACOS )
		formats |= SDL_GPU_SHADERFORMAT_MSL | SDL_GPU_SHADERFORMAT_METALLIB;
#endif

		return formats;
	}

	const char *get_default_driver_name( const char *driver_name )
	{
		if ( driver_name && driver_name[0] )
			return driver_name;

#if defined( SDL_PLATFORM_WINDOWS ) || defined( SDL_PLATFORM_MACOS )
		// Shaders are compiled to SPIR-V only. On macOS this runs through MoltenVK;
		// without asking for "vulkan" SDL would pick its Metal backend, which can't
		// use SPIR-V shaders.
		return "vulkan";
#else
		return nullptr;
#endif
	}


}

bool FeSdl3GpuContext::execute_frame( const std::vector<FeRenderGeometry> *overlay_geometry )
{
	std::vector<FeRenderGeometry> optimized_overlay;
	if ( overlay_geometry )
	{
		for ( const FeRenderGeometry &image : *overlay_geometry )
			if ( !image.stencils.empty() )
			{
				optimized_overlay = *overlay_geometry;
				optimize_stencils( optimized_overlay, m_frame.camera, m_frame.viewport_width, m_frame.viewport_height );
				overlay_geometry = &optimized_overlay;
				break;
			}
	}
	m_frame_stats.executed = false;
	m_frame_stats.acquired_swapchain = false;
	m_frame_stats.depth_ready = false;
	m_frame_stats.pipeline_ready = false;
	m_frame_stats.draw_ready = false;

	if ( !is_available() )
	{
		release_frame();
		return false;
	}

	if ( !sync_textures( overlay_geometry ) )
	{
		release_frame();
		return false;
	}

	// Prepare the actual drawable batch once, before acquiring a swapchain image.
	// Surface targets must exist so references can be analysed before their draws.
	prepare_pipelines( SDL_GetGPUSwapchainTextureFormat( m_device, m_window ) );
	for ( const auto &surface : m_frame.surfaces )
	{
		SurfaceEntry &entry = m_surfaces[ surface.surface_texture_id ];
		if ( !ensure_surface_target( surface, entry ) ) return false;
	}
	build_prepared_images();
	CompositorPlan main_compositor;
	bool pending = false;
	build_compositor_batch( m_frame.camera, m_frame.viewport_width, m_frame.viewport_height,
		m_prepared_images, m_vertex_stream, main_compositor.pairs, main_compositor.overlays,
		main_compositor.shaders, main_compositor.centers, &pending, false );
	for ( const auto &surface : m_frame.surfaces )
		if ( !prepare_compositors( surface.camera, surface.width, surface.height, surface.geometry, false, m_frame.frame_number ) )
			pending = true;
	if ( overlay_geometry && !prepare_compositors( m_frame.camera, m_frame.viewport_width, m_frame.viewport_height,
		*overlay_geometry, false, m_frame.frame_number ) ) pending = true;
	if ( pending )
	{
		// Retain the last presentation instead of drawing an incomplete scene.
		FeDebug() << "SDL: presentation postponed until compositor shaders are ready" << std::endl;
		SDL_Delay( 1 );
		return false;
	}
	if ( acquire_frame( true ) != FrameReady )
	{
		return false;
	}
	SDL_GPUCommandBuffer *command_buffer = m_present_command_buffer;

	std::vector<SDL_GPUBuffer *> temporary_pbr_buffers;
	auto release_temporary_pbr_buffers = [&]()
	{
		release_frame();
		if ( m_vertex_upload_command_buffer )
		{
			SDL_CancelGPUCommandBuffer( m_vertex_upload_command_buffer );
			m_vertex_upload_command_buffer = nullptr;
		}
		if ( m_vertex_upload_pending )
		{
			m_vertex_buffer_signature = 0;
			for ( auto &surface : m_surfaces )
			{
				surface.second.vertex_signature = 0;
				surface.second.rendered_once = false;
			}
			clear_geometry_buffers();
		}
		m_vertex_upload_pending = false;
		for ( SDL_GPUBuffer *buffer : m_vertex_upload_retired_buffers )
			SDL_ReleaseGPUBuffer( m_device, buffer );
		m_vertex_upload_retired_buffers.clear();

		for ( SDL_GPUBuffer *buffer : temporary_pbr_buffers )
			SDL_ReleaseGPUBuffer( m_device, buffer );

		temporary_pbr_buffers.clear();
	};

	SDL_GPUTexture *swapchain_texture = m_swapchain_texture;
	const Uint32 swapchain_width = m_swapchain_width;
	const Uint32 swapchain_height = m_swapchain_height;

	m_frame_stats.acquired_swapchain = true;
	m_frame_stats.last_viewport_width = static_cast<int>( swapchain_width );
	m_frame_stats.last_viewport_height = static_cast<int>( swapchain_height );
	const SDL_GPUTextureFormat swapchain_format = SDL_GetGPUSwapchainTextureFormat( m_device, m_window );
	prepare_pipelines( swapchain_format );

	const bool needs_depth = geometry_needs_depth( m_frame.images )
		|| ( overlay_geometry && geometry_needs_depth( *overlay_geometry ) );
	m_frame_stats.depth_ready = ensure_depth_target( static_cast<int>( swapchain_width ), static_cast<int>( swapchain_height ), needs_depth )
		&& ensure_color_target( static_cast<int>( swapchain_width ), static_cast<int>( swapchain_height ) );
	if ( !m_frame_stats.depth_ready )
	{
		release_temporary_pbr_buffers();
		return false;
	}

	m_frame_stats.pipeline_ready =
		( m_blend_pipelines[0][FeBlend::Alpha] != nullptr )
		&& ( m_pbr_pipelines[0][0][0] != nullptr );

	m_vertex_upload_command_buffer = SDL_AcquireGPUCommandBuffer( m_device );
	if ( !m_vertex_upload_command_buffer )
	{
		release_temporary_pbr_buffers();
		return false;
	}

	if ( m_frame_stats.pipeline_ready && !render_surface_frames( command_buffer, &temporary_pbr_buffers ) )
	{
		release_temporary_pbr_buffers();
		return false;
	}

	SDL_GPUColorTargetInfo color_target = {};
	color_target.texture = uses_multisampling() ? m_color_target_texture : swapchain_texture;
	color_target.mip_level = 0;
	color_target.layer_or_depth_plane = 0;
	color_target.clear_color = SDL_FColor{ 0.0f, 0.0f, 0.0f, 1.0f };
	color_target.load_op = SDL_GPU_LOADOP_CLEAR;
	color_target.store_op = uses_multisampling() ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE;
	color_target.resolve_texture = uses_multisampling() ? swapchain_texture : nullptr;
	color_target.resolve_mip_level = 0;
	color_target.resolve_layer = 0;

	SDL_GPUDepthStencilTargetInfo depth_target = {};
	if ( m_depth_texture )
	{
		depth_target.texture = m_depth_texture;
		depth_target.clear_depth = 1.0f;
		depth_target.load_op = SDL_GPU_LOADOP_CLEAR;
		depth_target.store_op = SDL_GPU_STOREOP_STORE;
		depth_target.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
		depth_target.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
		depth_target.cycle = false;
		depth_target.clear_stencil = 0;
	}

	SDL_GPURenderPass *render_pass = SDL_BeginGPURenderPass(
		command_buffer,
		&color_target,
		1,
		m_depth_texture ? &depth_target : nullptr );
	if ( !render_pass )
	{
		release_temporary_pbr_buffers();
		return false;
	}

	if ( m_blend_pipelines[0][FeBlend::Alpha] && !m_frame.images.empty() )
	{
		std::vector<PbrInstanceEntry> pbr_instance_data;
		build_pbr_instance_batches( m_prepared_images, pbr_instance_data );
		if ( !pbr_instance_data.empty() )
		{
			if ( !upload_gpu_vertex_buffer_data(
				command_buffer,
				pbr_instance_data.data(),
				static_cast<Uint32>( pbr_instance_data.size() * sizeof( PbrInstanceEntry ) ),
				m_pbr_instance_buffer,
				m_pbr_instance_buffer_size ) )
			{
				SDL_EndGPURenderPass( render_pass );
				release_temporary_pbr_buffers();
				return false;
			}
		}
		else
			release_pbr_instance_buffer();

		if ( !render_prepared_geometry_batch(
				render_pass,
				command_buffer,
				m_frame.camera,
				m_frame.viewport_width,
				m_frame.viewport_height,
				m_prepared_images,
				m_vertex_stream,
				&m_vertex_buffer,
				&m_vertex_buffer_size,
				&m_vertex_buffer_signature,
				true,
				m_depth_texture != nullptr,
				swapchain_format,
				m_sample_count,
				!is_srgb_texture_format( swapchain_format ),
				&temporary_pbr_buffers,
				m_frame_stats.draw_ready, nullptr, &main_compositor ) )
		{
			SDL_EndGPURenderPass( render_pass );
			release_temporary_pbr_buffers();
			return false;
		}
	}

	if ( m_blend_pipelines[0][FeBlend::Alpha] && overlay_geometry && !overlay_geometry->empty() )
	{
		bool overlay_drew = false;
		if ( !render_geometry_batch(
				render_pass,
				command_buffer,
				m_frame.camera,
				m_frame.viewport_width,
				m_frame.viewport_height,
				*overlay_geometry,
				false,
				m_depth_texture != nullptr,
				swapchain_format,
				m_sample_count,
				!is_srgb_texture_format( swapchain_format ),
				nullptr,
				nullptr,
				nullptr,
				&temporary_pbr_buffers,
				overlay_drew ) )
		{
			SDL_EndGPURenderPass( render_pass );
			release_temporary_pbr_buffers();
			return false;
		}
		m_frame_stats.draw_ready = m_frame_stats.draw_ready || overlay_drew;
	}

	SDL_EndGPURenderPass( render_pass );

	if ( !flush_vertex_uploads() )
	{
		FeLog() << "SDL: vertex upload failed: " << SDL_GetError() << std::endl;
		release_temporary_pbr_buffers();
		return false;
	}

	// Submission consumes the acquired frame, including on failure.
	m_present_command_buffer = nullptr;
	m_swapchain_texture = nullptr;
	if ( !SDL_SubmitGPUCommandBuffer( command_buffer ) )
	{
		release_temporary_pbr_buffers();
		return false;
	}
	release_temporary_pbr_buffers();

	// On KMS/DRM, wait for GPU completion rather than scanout presentation.
	if ( m_gpu_fence_pacing && !SDL_WaitForGPUSwapchain( m_device, m_window ) )
		return false;

	m_frame_stats.executed = true;
	m_frame_stats.submitted_frames++;
	return true;
}

FeSdl3GpuContext::FrameStatus FeSdl3GpuContext::acquire_frame( bool wait )
{
	if ( m_present_command_buffer ) return FrameReady;
	if ( !is_available() || ( SDL_GetWindowFlags( m_window ) & ( SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN ) ) )
		return FrameUnavailable;
	auto *command = SDL_AcquireGPUCommandBuffer( m_device );
	if ( !command ) return FrameUnavailable;
	const bool acquired = wait
		? SDL_WaitAndAcquireGPUSwapchainTexture( command, m_window, &m_swapchain_texture, &m_swapchain_width, &m_swapchain_height )
		: SDL_AcquireGPUSwapchainTexture( command, m_window, &m_swapchain_texture, &m_swapchain_width, &m_swapchain_height );
	if ( !acquired || !m_swapchain_texture )
	{
		SDL_CancelGPUCommandBuffer( command );
		if ( !acquired ) FeLog() << "SDL: swapchain acquisition failed: " << SDL_GetError() << std::endl;
		return acquired ? FramePending : FrameUnavailable;
	}
	m_present_command_buffer = command;
	return FrameReady;
}

void FeSdl3GpuContext::release_frame()
{
	if ( !m_present_command_buffer ) return;
	// SDL does not allow cancellation after acquiring a swapchain texture.
	SDL_SubmitGPUCommandBuffer( m_present_command_buffer );
	m_present_command_buffer = nullptr;
	m_swapchain_texture = nullptr;
}

bool FeSdl3GpuContext::initialize( bool debug_mode, const char *driver_name )
{
	if ( m_device )
		return true;

	if ( !ensure_video_subsystem() )
		return false;

	const char *preferred_driver = get_default_driver_name( driver_name );
	const SDL_GPUShaderFormat shader_formats = get_default_shader_formats();
	const SDL_PropertiesID properties = SDL_CreateProperties();
	if ( !properties )
	{
		FeLog() << "SDL: initialize: SDL_CreateProperties failed: " << SDL_GetError() << std::endl;
		return false;
	}
	SDL_SetBooleanProperty( properties, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, shader_formats & SDL_GPU_SHADERFORMAT_SPIRV );
	SDL_SetBooleanProperty( properties, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_DXIL_BOOLEAN, shader_formats & SDL_GPU_SHADERFORMAT_DXIL );
	SDL_SetBooleanProperty( properties, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN, shader_formats & SDL_GPU_SHADERFORMAT_MSL );
	SDL_SetBooleanProperty( properties, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_METALLIB_BOOLEAN, shader_formats & SDL_GPU_SHADERFORMAT_METALLIB );
	SDL_SetBooleanProperty( properties, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, debug_mode );
	SDL_SetStringProperty( properties, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, preferred_driver );
	// All AM+ pipelines enable depth clipping; depth clamping is not required.
	SDL_SetBooleanProperty( properties, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN, false );
	const char *video_driver = SDL_GetCurrentVideoDriver();
	m_gpu_fence_pacing = video_driver && SDL_strcmp( video_driver, "kmsdrm" ) == 0;
#ifdef SDL_PROP_GPU_DEVICE_CREATE_VULKAN_PRESENT_WAIT_BOOLEAN
	SDL_SetBooleanProperty( properties, SDL_PROP_GPU_DEVICE_CREATE_VULKAN_PRESENT_WAIT_BOOLEAN, !m_gpu_fence_pacing );
#endif
	m_device = SDL_CreateGPUDeviceWithProperties( properties );
	if ( !m_device && preferred_driver )
	{
		const std::string message = std::string( "initialize: preferred GPU driver failed: " ) + preferred_driver;
		FeDebug() << "SDL: " << message << std::endl;
		SDL_ClearProperty( properties, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING );
		m_device = SDL_CreateGPUDeviceWithProperties( properties );
	}
	SDL_DestroyProperties( properties );
	if ( !m_device )
		FeLog() << "SDL: initialize: SDL_CreateGPUDevice failed" << std::endl;
	else
	{
		// Default to the low-latency one-frame queue.
		if ( !SDL_SetGPUAllowedFramesInFlight( m_device, 1 ) )
		{
			FeLog() << "SDL: initialize: SDL_SetGPUAllowedFramesInFlight failed: " << SDL_GetError() << std::endl;
			SDL_DestroyGPUDevice( m_device );
			m_device = nullptr;
			return false;
		}
		FeDebug() << "SDL: frame queue size: 1" << std::endl;
#ifdef SDL_PROP_GPU_DEVICE_VULKAN_PRESENT_WAIT_BOOLEAN
		m_present_wait = SDL_GetBooleanProperty( SDL_GetGPUDeviceProperties( m_device ), SDL_PROP_GPU_DEVICE_VULKAN_PRESENT_WAIT_BOOLEAN, false );
#endif
		FeDebug() << "SDL: native presentation wait: " << ( m_present_wait ? "enabled" : "unavailable" ) << std::endl;
		m_mipmap_pipeline = create_mipmap_pipeline( m_device );
		FeImageLoader::get_ref().set_gpu_device( m_device );
		std::ostringstream stream;
		stream << "initialize: SDL_CreateGPUDevice succeeded";
		if ( preferred_driver )
			stream << " preferred_driver=" << preferred_driver;
		stream << " shader_formats=" << static_cast<unsigned int>( SDL_GetGPUShaderFormats( m_device ) );
		FeDebug() << "SDL: " << stream.str() << std::endl;
	}
	return ( m_device != nullptr );
}

bool FeSdl3GpuContext::set_frame_queue_size( int size )
{
	size = std::clamp( size, 1, 3 );
	if ( !m_device ) return false;
	if ( size == m_frame_queue_size ) return true;

	if ( !SDL_SetGPUAllowedFramesInFlight( m_device, size ) )
	{
		FeLog() << "SDL: failed to set frame queue size: " << SDL_GetError() << std::endl;
		SDL_SetGPUAllowedFramesInFlight( m_device, m_frame_queue_size );
		return false;
	}

	m_frame_queue_size = size;
	const char *video_driver = SDL_GetCurrentVideoDriver();
	m_gpu_fence_pacing = size == 1 && video_driver && SDL_strcmp( video_driver, "kmsdrm" ) == 0;
	FeDebug() << "SDL: frame queue size: " << m_frame_queue_size << std::endl;
	return true;
}

bool FeSdl3GpuContext::uses_present_wait()
{
#ifdef SDL_PROP_GPU_DEVICE_VULKAN_PRESENT_WAIT_BOOLEAN
	if ( m_present_wait && !SDL_GetBooleanProperty( SDL_GetGPUDeviceProperties( m_device ), SDL_PROP_GPU_DEVICE_VULKAN_PRESENT_WAIT_BOOLEAN, false ) )
	{
		m_present_wait = false;
		FeDebug() << "SDL: native presentation wait disabled: "
			<< SDL_GetStringProperty( SDL_GetGPUDeviceProperties( m_device ), SDL_PROP_GPU_DEVICE_VULKAN_PRESENT_WAIT_ERROR_STRING, "unavailable" ) << std::endl;
	}
#endif
	return m_present_wait;
}

bool FeSdl3GpuContext::ensure_video_subsystem()
{
	if ( m_sdl_ready )
		return true;

	if (( SDL_WasInit( SDL_INIT_VIDEO ) & SDL_INIT_VIDEO ) != 0 )
	{
		m_sdl_ready = true;
		m_owns_sdl_video = false;
		return true;
	}

	if ( !SDL_InitSubSystem( SDL_INIT_VIDEO ) )
	{
		FeLog() << "SDL: WARNING: SDL3 video initialization failed: " << SDL_GetError() << std::endl;
		return false;
	}

	m_sdl_ready = true;
	m_owns_sdl_video = true;
	return true;
}

void FeSdl3GpuContext::shutdown()
{
	if ( m_texture_upload_fence )
	{
		SDL_ReleaseGPUFence( m_device, m_texture_upload_fence );
		m_texture_upload_fence = nullptr;
	}
	m_texture_upload_serial = m_completed_texture_upload_serial = 0;
	if ( m_vertex_upload_command_buffer )
	{
		SDL_CancelGPUCommandBuffer( m_vertex_upload_command_buffer );
		m_vertex_upload_command_buffer = nullptr;
	}
	if ( m_vertex_upload_transfer_buffer )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, m_vertex_upload_transfer_buffer );
		m_vertex_upload_transfer_buffer = nullptr;
	}
	m_vertex_upload_transfer_buffer_size = 0;
	m_vertex_upload_pending = false;
	for ( SDL_GPUBuffer *buffer : m_vertex_upload_retired_buffers )
		SDL_ReleaseGPUBuffer( m_device, buffer );
	m_vertex_upload_retired_buffers.clear();
	release_window();
	release_surfaces();
	clear_textures();
	clear_geometry_buffers();
	release_white_texture();
	release_white_cube_texture();
	release_vertex_buffer();
	release_pbr_instance_buffer();
	release_color_target();
	release_depth_target();
	release_custom_shaders();
	release_image_pipeline();
	release_pbr_pipeline();

	if ( m_device )
	{
		if ( m_mipmap_pipeline )
		{
			SDL_ReleaseGPUGraphicsPipeline( m_device, m_mipmap_pipeline );
			m_mipmap_pipeline = nullptr;
		}
		FeImageLoader::get_ref().set_gpu_device( nullptr );
		SDL_DestroyGPUDevice( m_device );
		m_device = nullptr;
	}
	m_present_wait = false;
	m_gpu_fence_pacing = false;
	m_frame_queue_size = 1;

	if ( m_sdl_ready && m_owns_sdl_video )
	{
		SDL_QuitSubSystem( SDL_INIT_VIDEO );
	}

	m_sdl_ready = false;
	m_owns_sdl_video = false;
}

bool FeSdl3GpuContext::wrap_native_window( void *native_window_handle, int width, int height )
{
	release_window();

	if ( !native_window_handle )
		return false;

	if ( !initialize() )
		return false;

	SDL_PropertiesID props = SDL_CreateProperties();
	if ( !props )
		return false;

	SDL_SetNumberProperty( props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, width );
	SDL_SetNumberProperty( props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, height );
#if defined( SDL_PLATFORM_WINDOWS )
	SDL_SetPointerProperty( props, SDL_PROP_WINDOW_CREATE_WIN32_HWND_POINTER, native_window_handle );
#else
	SDL_DestroyProperties( props );
	return false;
#endif

	m_window = SDL_CreateWindowWithProperties( props );
	SDL_DestroyProperties( props );

	if ( !m_window )
		return false;

	m_window_claimed = SDL_ClaimWindowForGPUDevice( m_device, m_window );
	if ( !m_window_claimed )
	{
		SDL_DestroyWindow( m_window );
		m_window = nullptr;
		FeLog() << "SDL: wrap_native_window: SDL_ClaimWindowForGPUDevice failed" << std::endl;
		return false;
	}

	FeDebug() << "SDL: wrap_native_window: success" << std::endl;
	return true;
}

bool FeSdl3GpuContext::claim_window( SDL_Window *window )
{
	release_window();

	if ( !window )
		return false;

	m_window = window;
	if ( !initialize() )
	{
		m_window = nullptr;
		return false;
	}

	m_window_claimed = SDL_ClaimWindowForGPUDevice( m_device, m_window );
	if ( !m_window_claimed )
	{
		m_window = nullptr;
		FeLog() << "SDL: claim_window: SDL_ClaimWindowForGPUDevice failed" << std::endl;
		return false;
	}

	FeDebug() << "SDL: claim_window: success" << std::endl;
	return true;
}

void FeSdl3GpuContext::release_window()
{
	release_frame();
	if ( m_device && m_window && m_window_claimed )
	{
		SDL_ReleaseWindowFromGPUDevice( m_device, m_window );
		m_window_claimed = false;
	}

	if ( m_window )
	{
		SDL_DestroyWindow( m_window );
		m_window = nullptr;
	}

	m_has_submitted_frame = false;
}

void FeSdl3GpuContext::retire_texture( TextureEntry &entry )
{
	if ( entry.image_texture )
	{
		release_texture( entry );
		return;
	}
	// Keep a bounded set of upload resources for incoming artwork. Repeated
	// driver allocation on navigation competes with decoding for the heap.
	constexpr std::size_t limit = 64 * 1024 * 1024;
	const std::size_t bytes = entry.transfer_buffer_size;
	if ( !entry.gpu_texture || !entry.transfer_buffer || bytes > limit )
	{
		release_texture( entry );
		return;
	}
	while ( !m_spare_textures.empty() &&
		( m_spare_texture_bytes + bytes > limit || m_spare_textures.size() >= 128 ) )
	{
		m_spare_texture_bytes -= m_spare_textures.front().transfer_buffer_size;
		release_texture( m_spare_textures.front() );
		m_spare_textures.erase( m_spare_textures.begin() );
	}
	m_spare_textures.push_back( entry );
	m_spare_texture_bytes += bytes;
	entry.gpu_texture = nullptr;
	entry.transfer_buffer = nullptr;
	entry.transfer_buffer_size = 0;
}

void FeSdl3GpuContext::release_texture( TextureEntry &entry )
{
	if ( entry.image_texture )
	{
		entry.gpu_texture = nullptr;
		entry.transfer_buffer = nullptr;
		entry.image_texture.reset();
		FeImageLoader::get_ref().release_entry( &entry.image_source );
	}
	if ( entry.gpu_texture )
	{
		SDL_ReleaseGPUTexture( m_device, entry.gpu_texture );
		entry.gpu_texture = nullptr;
	}
	if ( entry.transfer_buffer )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, entry.transfer_buffer );
		entry.transfer_buffer = nullptr;
	}
	entry.transfer_buffer_size = 0;
	entry.texture_info = {};
}

void FeSdl3GpuContext::release_white_texture()
{
	if ( m_white_texture )
	{
		SDL_ReleaseGPUTexture( m_device, m_white_texture );
		m_white_texture = nullptr;
	}
}

void FeSdl3GpuContext::release_white_cube_texture()
{
	if ( m_white_cube_texture )
	{
		SDL_ReleaseGPUTexture( m_device, m_white_cube_texture );
		m_white_cube_texture = nullptr;
	}
}

bool FeSdl3GpuContext::ensure_white_texture()
{
	if ( !m_device )
		return false;

	if ( m_white_texture )
		return true;

	SDL_GPUTextureCreateInfo texture_info = {};
	texture_info.type = SDL_GPU_TEXTURETYPE_2D;
	texture_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
	texture_info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
	texture_info.width = 1;
	texture_info.height = 1;
	texture_info.layer_count_or_depth = 1;
	texture_info.num_levels = 1;
	texture_info.sample_count = SDL_GPU_SAMPLECOUNT_1;
	texture_info.props = 0;

	m_white_texture = SDL_CreateGPUTexture( m_device, &texture_info );
	if ( !m_white_texture )
		return false;

	const Uint32 white_pixel = 0xFFFFFFFFu;
	SDL_GPUTransferBufferCreateInfo transfer_info = {};
	transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
	transfer_info.size = sizeof( white_pixel );
	transfer_info.props = 0;

	SDL_GPUTransferBuffer *transfer_buffer = SDL_CreateGPUTransferBuffer( m_device, &transfer_info );
	if ( !transfer_buffer )
	{
		release_white_texture();
		return false;
	}

	void *mapped = SDL_MapGPUTransferBuffer( m_device, transfer_buffer, false );
	if ( !mapped )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		release_white_texture();
		return false;
	}

	std::memcpy( mapped, &white_pixel, sizeof( white_pixel ) );
	SDL_UnmapGPUTransferBuffer( m_device, transfer_buffer );

	SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer( m_device );
	if ( !command_buffer )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		release_white_texture();
		return false;
	}

	SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass( command_buffer );

	SDL_GPUTextureTransferInfo source = {};
	source.transfer_buffer = transfer_buffer;
	source.offset = 0;
	source.pixels_per_row = 1;
	source.rows_per_layer = 1;

	SDL_GPUTextureRegion destination = {};
	destination.texture = m_white_texture;
	destination.mip_level = 0;
	destination.layer = 0;
	destination.x = 0;
	destination.y = 0;
	destination.z = 0;
	destination.w = 1;
	destination.h = 1;
	destination.d = 1;

	SDL_UploadToGPUTexture( copy_pass, &source, &destination, false );
	SDL_EndGPUCopyPass( copy_pass );

	const bool submitted = SDL_SubmitGPUCommandBuffer( command_buffer );
	SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
	if ( !submitted )
	{
		release_white_texture();
		return false;
	}

	return true;
}

bool FeSdl3GpuContext::ensure_white_cube_texture()
{
	if ( !m_device )
		return false;

	if ( m_white_cube_texture )
		return true;

	SDL_GPUTextureCreateInfo texture_info = {};
	texture_info.type = SDL_GPU_TEXTURETYPE_CUBE;
	texture_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
	texture_info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
	texture_info.width = 1;
	texture_info.height = 1;
	texture_info.layer_count_or_depth = 6;
	texture_info.num_levels = 1;
	texture_info.sample_count = SDL_GPU_SAMPLECOUNT_1;
	texture_info.props = 0;

	m_white_cube_texture = SDL_CreateGPUTexture( m_device, &texture_info );
	if ( !m_white_cube_texture )
		return false;

	const Uint32 white_pixels[6] =
	{
		0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
		0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu
	};
	SDL_GPUTransferBufferCreateInfo transfer_info = {};
	transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
	transfer_info.size = sizeof( white_pixels );
	transfer_info.props = 0;

	SDL_GPUTransferBuffer *transfer_buffer = SDL_CreateGPUTransferBuffer( m_device, &transfer_info );
	if ( !transfer_buffer )
	{
		release_white_cube_texture();
		return false;
	}

	void *mapped = SDL_MapGPUTransferBuffer( m_device, transfer_buffer, false );
	if ( !mapped )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		release_white_cube_texture();
		return false;
	}

	std::memcpy( mapped, white_pixels, sizeof( white_pixels ) );
	SDL_UnmapGPUTransferBuffer( m_device, transfer_buffer );

	SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer( m_device );
	if ( !command_buffer )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		release_white_cube_texture();
		return false;
	}

	SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass( command_buffer );

	SDL_GPUTextureTransferInfo source = {};
	source.transfer_buffer = transfer_buffer;
	source.offset = 0;
	source.pixels_per_row = 1;
	source.rows_per_layer = 1;

	SDL_GPUTextureRegion destination = {};
	destination.texture = m_white_cube_texture;
	destination.mip_level = 0;
	destination.x = 0;
	destination.y = 0;
	destination.z = 0;
	destination.w = 1;
	destination.h = 1;
	destination.d = 1;

	for ( Uint32 face_index = 0; face_index < 6; ++face_index )
	{
		source.offset = face_index * sizeof( Uint32 );
		destination.layer = face_index;
		SDL_UploadToGPUTexture( copy_pass, &source, &destination, false );
	}
	SDL_EndGPUCopyPass( copy_pass );

	const bool submitted = SDL_SubmitGPUCommandBuffer( command_buffer );
	SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
	if ( !submitted )
	{
		release_white_cube_texture();
		return false;
	}

	return true;
}

bool FeSdl3GpuContext::use_image_texture( TextureEntry &entry, bool blocking )
{
	auto &loader = FeImageLoader::get_ref();
	if ( blocking ) loader.wait_for_texture( entry.image_texture );
	if ( entry.image_texture->status.load( std::memory_order_acquire ) != FeImageTexture::Ready ) return false;
	entry.gpu_texture = entry.image_texture->texture;
	entry.texture_info = entry.image_texture->info;
	entry.transfer_buffer = entry.image_texture->stream_buffer;
	entry.transfer_buffer_size = entry.image_texture->stream_size;
	entry.last_upload_content_version = entry.image_texture->content_version;
	return true;
}

bool FeSdl3GpuContext::upload_texture( const void *texture_id, int texture_source_type, TextureEntry &entry,
	SDL_GPUCommandBuffer *command_buffer, bool blocking, bool premultiplied )
{
	if ( texture_source_type == FeRenderTextureSourceMedia && texture_id )
		reset_media_texture( static_cast<const FeMedia *>( texture_id ), entry );
	if ( texture_source_type == FeRenderTextureSourceImage )
	{
		entry.image_source = const_cast<FeImageLoaderEntry *>( static_cast<const FeImageLoaderEntry *>( texture_id ) )->shared_from_this();
		entry.image_texture = FeImageLoader::get_ref().prepare_image( entry.image_source, entry.mipmapped, entry.cube_map, blocking, premultiplied );
		return entry.image_texture && use_image_texture( entry, blocking );
	}
	if ( texture_source_type == FeRenderTextureSourceMedia && !entry.gpu_texture )
	{
		auto *media = const_cast<FeMedia *>( static_cast<const FeMedia *>( texture_id ) );
		if ( !entry.image_texture )
		{
			unsigned int width = 0, height = 0;
			auto transfer = media->pin_video_transfer( width, height );
			auto pixels = transfer ? nullptr : media->pin_video_frame( width, height, blocking );
			if ( pixels || transfer ) entry.image_texture = FeImageLoader::get_ref().prepare_video( std::move( pixels ), width, height,
				entry.mipmapped, entry.cube_map, media->get_video_frame_serial(), std::move( transfer ) );
			else if ( !blocking || media->get_video_frame_serial() != 0 ) return false;
		}
		if ( entry.image_texture ) return use_image_texture( entry, blocking );
	}
	if ( !m_device || !texture_id )
		return false;
	if ( entry.upload_pending && !flush_video_uploads() )
		return false;

	std::vector<unsigned char> pixel_data;
	const unsigned char *raw_pixels = nullptr;
	unsigned int source_width = 0;
	unsigned int source_height = 0;
	FeMedia *media = nullptr;
	bool direct_media_upload = false;
	bool black_media_placeholder = false;
	const FeBaseTextureContainer *direct_container = nullptr;
	const FeFont::TexturePageId *direct_font_page = nullptr;

	if ( texture_source_type == FeRenderTextureSourceMedia )
	{
		media = const_cast<FeMedia *>( static_cast<const FeMedia *>( texture_id ) );
		if ( !media->get_video_frame_dimensions( source_width, source_height ) )
			return false;
		direct_media_upload = media->get_video_frame_serial() != 0;
		black_media_placeholder = !direct_media_upload;
	}
	else if ( texture_source_type == FeRenderTextureSourceContainer )
	{
		const FeBaseTextureContainer *source_container = static_cast<const FeBaseTextureContainer *>( texture_id );
		if ( entry.cube_map )
		{
			if ( source_container && source_container->copy_pixels_rgba_to( nullptr, 0, source_width, source_height ) )
				direct_container = source_container;
			else if ( !source_container || !source_container->copy_pixels_rgba( pixel_data, source_width, source_height ) )
				return false;
		}
		else
		{
			const auto *media_container = dynamic_cast<const FeTextureContainer *>( source_container );
			media = media_container ? media_container->get_media() : nullptr;
			if ( media &&
				media->get_video_frame_serial() != 0 &&
				media->get_video_frame_dimensions( source_width, source_height ) )
			{
				direct_media_upload = true;
			}
			else if ( media &&
				media->get_video_frame_dimensions( source_width, source_height ) )
			{
				black_media_placeholder = true;
			}
			else if ( source_container && source_container->copy_pixels_rgba_to( nullptr, 0, source_width, source_height ) )
			{
				direct_container = source_container;
			}
			else if ( !source_container || !source_container->copy_pixels_rgba( pixel_data, source_width, source_height ) )
				return false;
		}
	}
	else if ( texture_source_type == FeRenderTextureSourceFontPage )
	{
		const FeFont::TexturePageId *font_page = static_cast<const FeFont::TexturePageId *>( texture_id );
		if ( !font_page || !font_page->font )
			return false;

		if ( !font_page->font->getTextureSize( font_page->character_size, source_width, source_height ) )
			return false;
		direct_font_page = font_page;
	}
	else if ( texture_source_type == FeRenderTextureSourceRawRgba )
	{
		const FeRenderRawTextureSource *raw = static_cast<const FeRenderRawTextureSource *>( texture_id );
		if ( !raw || !raw->pixels || raw->width == 0 || raw->height == 0 )
			return false;
		source_width = raw->width;
		source_height = raw->height;
		raw_pixels = raw->pixels;
	}
	else
		return false;

	const bool font_coverage = direct_font_page && !direct_font_page->rgba;
	const std::uint64_t byte_count = static_cast<std::uint64_t>( source_width ) * source_height * ( font_coverage ? 1 : 4 );
	if ( byte_count == 0 || byte_count > std::numeric_limits<Uint32>::max() )
		return false;
	const Uint32 upload_size = static_cast<Uint32>( byte_count );

	unsigned int upload_width = source_width;
	unsigned int upload_height = source_height;
	unsigned int upload_layers = 1;
	if ( entry.cube_map )
	{
		unsigned int face_size = 0;
		if ( !is_cubemap_cross_size( source_width, source_height, face_size ) )
		{
			FeLog() << "SDL: upload_texture: scene3d cubemap must be a 4x3 cubemap cross, got "
				<< source_width << "x" << source_height << std::endl;
			return false;
		}

		upload_width = face_size;
		upload_height = face_size;
		upload_layers = 6;
	}

	SDL_GPUTextureCreateInfo texture_info = {};
	texture_info.type = entry.cube_map ? SDL_GPU_TEXTURETYPE_CUBE : SDL_GPU_TEXTURETYPE_2D;
	texture_info.format = font_coverage ? SDL_GPU_TEXTUREFORMAT_R8_UNORM : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
	texture_info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
	if ( entry.mipmapped )
		texture_info.usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
	texture_info.width = upload_width;
	texture_info.height = upload_height;
	texture_info.layer_count_or_depth = upload_layers;
	texture_info.num_levels = entry.mipmapped ? get_mip_level_count( upload_width, upload_height ) : 1;
	if ( direct_font_page && entry.mipmapped )
		texture_info.num_levels = 2;
	texture_info.sample_count = SDL_GPU_SAMPLECOUNT_1;
	texture_info.props = 0;

	if ( entry.gpu_texture &&
		( entry.texture_info.width != texture_info.width ||
			entry.texture_info.height != texture_info.height ||
			entry.texture_info.format != texture_info.format ||
			entry.texture_info.type != texture_info.type ||
			entry.texture_info.usage != texture_info.usage ||
			entry.texture_info.num_levels != texture_info.num_levels ) )
		release_texture( entry );

	if ( !entry.gpu_texture )
	{
		for ( auto it = m_spare_textures.begin(); it != m_spare_textures.end(); ++it )
		{
			if ( it->last_seen_frame + 2 >= m_frame.frame_number ||
				it->texture_info.width != texture_info.width || it->texture_info.height != texture_info.height ||
				it->texture_info.format != texture_info.format ||
				it->texture_info.type != texture_info.type || it->texture_info.usage != texture_info.usage ||
				it->texture_info.num_levels != texture_info.num_levels )
				continue;
			// Its transfer buffer may have been borrowed by a different size.
			// The buffer can be replaced independently below.
			entry.gpu_texture = it->gpu_texture;
			entry.transfer_buffer = it->transfer_buffer;
			entry.transfer_buffer_size = it->transfer_buffer_size;
			entry.transfer_serial = it->transfer_serial;
			m_spare_texture_bytes -= it->transfer_buffer_size;
			m_spare_textures.erase( it );
			break;
		}
		if ( !entry.gpu_texture )
			entry.gpu_texture = SDL_CreateGPUTexture( m_device, &texture_info );
		entry.texture_info = texture_info;
	}
	if ( !entry.gpu_texture )
		return false;

	if ( direct_media_upload )
	{
		unsigned int width = 0, height = 0;
		auto transfer = media->pin_video_transfer( width, height );
		if ( transfer && width == source_width && height == source_height && transfer->usable( m_device ) )
			return transfer->record( m_device, [&]( SDL_GPUTransferBuffer *buffer )
			{
				return submit_texture_upload( entry, source_width, source_height, command_buffer, buffer );
			} );
	}

	SDL_GPUTransferBufferCreateInfo transfer_info = {};
	transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
	transfer_info.size = upload_size;
	transfer_info.props = 0;

	if ( entry.transfer_buffer && entry.transfer_buffer_size < upload_size )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, entry.transfer_buffer );
		entry.transfer_buffer = nullptr;
	}
	if ( !entry.transfer_buffer )
	{
		// Transfer capacity is independent of texture dimensions. Vulkan gives
		// each transfer buffer a dedicated allocation, so recycling only exact
		// texture pairs causes expensive allocation/free bursts on page changes.
		auto best = m_spare_textures.end();
		for ( auto it = m_spare_textures.begin(); it != m_spare_textures.end(); ++it )
		{
			if ( it->last_seen_frame + 2 >= m_frame.frame_number || !it->transfer_buffer || it->transfer_buffer_size < upload_size )
				continue;
			if ( best == m_spare_textures.end() || it->transfer_buffer_size < best->transfer_buffer_size )
				best = it;
		}
		if ( best != m_spare_textures.end() )
		{
			entry.transfer_buffer = best->transfer_buffer;
			entry.transfer_buffer_size = best->transfer_buffer_size;
			entry.transfer_serial = best->transfer_serial;
			m_spare_texture_bytes -= best->transfer_buffer_size;
			best->transfer_buffer = nullptr;
			best->transfer_buffer_size = 0;
		}
	}
	if ( !entry.transfer_buffer )
	{
		entry.transfer_buffer = SDL_CreateGPUTransferBuffer( m_device, &transfer_info );
		entry.transfer_buffer_size = upload_size;
	}
	SDL_GPUTransferBuffer *transfer_buffer = entry.transfer_buffer;
	if ( !transfer_buffer )
	{
		release_texture( entry );
		return false;
	}

	if ( m_texture_upload_fence && SDL_QueryGPUFence( m_device, m_texture_upload_fence ) )
	{
		m_completed_texture_upload_serial = m_texture_upload_serial;
		SDL_ReleaseGPUFence( m_device, m_texture_upload_fence );
		m_texture_upload_fence = nullptr;
	}
	// SDL may retain completed command references until presentation cleanup.
	// A submitted fence proves that their transfer storage can be reused now.
	void *mapped = SDL_MapGPUTransferBuffer( m_device, transfer_buffer,
		entry.transfer_serial > m_completed_texture_upload_serial );
	if ( !mapped )
	{
		release_texture( entry );
		return false;
	}

	if ( direct_media_upload )
	{
		if ( command_buffer )
		{
			// Displayed buffers remain pinned until the next frontend tick.
			// Only their CPU copies run on workers; all SDL calls stay here.
			m_video_uploads.push_back( { media, &entry, mapped,
				upload_size, source_width, source_height, command_buffer } );
			entry.upload_pending = true;
			return true;
		}
		unsigned int copied_width = 0;
		unsigned int copied_height = 0;
		if ( !media ||
			!media->copy_video_frame_rgba_to( mapped, upload_size, copied_width, copied_height ) ||
			( copied_width != source_width ) ||
			( copied_height != source_height ) )
		{
			SDL_UnmapGPUTransferBuffer( m_device, transfer_buffer );
			release_texture( entry );
			return false;
		}
	}
	else if ( black_media_placeholder )
	{
		const std::uint32_t black_pixel = 0xFF000000u;
		const std::size_t pixel_count = upload_size / sizeof( black_pixel );
		std::uint32_t *dst = static_cast<std::uint32_t *>( mapped );
		for ( std::size_t i = 0; i < pixel_count; ++i )
			dst[i] = black_pixel;
	}
	else if ( direct_container )
	{
		unsigned int copied_width = 0;
		unsigned int copied_height = 0;
		if ( !direct_container->copy_pixels_rgba_to( mapped, upload_size, copied_width, copied_height ) ||
			( copied_width != source_width ) ||
			( copied_height != source_height ) )
		{
			SDL_UnmapGPUTransferBuffer( m_device, transfer_buffer );
			release_texture( entry );
			return false;
		}
	}
	else if ( direct_font_page )
	{
		unsigned int copied_width = 0;
		unsigned int copied_height = 0;
		if ( !direct_font_page->font->copyTexturePixelsTo( direct_font_page->character_size, mapped, upload_size,
			copied_width, copied_height, direct_font_page->rgba ) ||
			( copied_width != source_width ) ||
			( copied_height != source_height ) )
		{
			SDL_UnmapGPUTransferBuffer( m_device, transfer_buffer );
			release_texture( entry );
			return false;
		}
	}
	else
		std::memcpy( mapped, raw_pixels ? raw_pixels : pixel_data.data(), upload_size );

	SDL_UnmapGPUTransferBuffer( m_device, transfer_buffer );
	return submit_texture_upload( entry, source_width, source_height, command_buffer );
}

bool FeSdl3GpuContext::flush_video_uploads()
{
	if ( m_video_uploads.empty() )
		return true;
	if ( m_video_uploads.size() > 1 )
	{
		if ( !m_video_upload_workers )
			m_video_upload_workers = std::make_unique<VideoUploadWorkers>();
		m_video_upload_workers->copy( m_video_uploads );
	}
	else
		m_video_uploads.front().copy();

	bool success = true;
	for ( VideoUpload &upload : m_video_uploads )
	{
		TextureEntry &entry = *upload.entry;
		SDL_UnmapGPUTransferBuffer( m_device, entry.transfer_buffer );
		entry.upload_pending = false;
		if ( !upload.copied )
		{
			release_texture( entry );
			success = false;
		}
		else if ( !submit_texture_upload( entry, upload.width, upload.height, upload.command_buffer ) )
			success = false;
	}
	m_video_uploads.clear();
	return success;
}

bool FeSdl3GpuContext::submit_texture_upload( TextureEntry &entry, unsigned int source_width,
	unsigned int source_height, SDL_GPUCommandBuffer *command_buffer, SDL_GPUTransferBuffer *direct_transfer )
{
	const SDL_GPUTextureCreateInfo &texture_info = entry.texture_info;
	const unsigned int upload_width = texture_info.width;
	const unsigned int upload_height = texture_info.height;
	const unsigned int upload_layers = texture_info.layer_count_or_depth;

	const bool submit_upload = ( command_buffer == nullptr );
	if ( submit_upload )
		command_buffer = SDL_AcquireGPUCommandBuffer( m_device );
	if ( !command_buffer )
	{
		release_texture( entry );
		return false;
	}

	SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass( command_buffer );
	if ( !copy_pass )
	{
		if ( submit_upload )
			SDL_CancelGPUCommandBuffer( command_buffer );
		release_texture( entry );
		return false;
	}
	if ( !direct_transfer ) entry.transfer_serial = m_texture_upload_serial + 1;

	SDL_GPUTextureTransferInfo source = {};
	source.transfer_buffer = direct_transfer ? direct_transfer : entry.transfer_buffer;
	source.offset = 0;
	source.pixels_per_row = source_width;
	source.rows_per_layer = source_height;

	SDL_GPUTextureRegion destination = {};
	destination.texture = entry.gpu_texture;
	destination.mip_level = 0;
	destination.layer = 0;
	destination.x = 0;
	destination.y = 0;
	destination.z = 0;
	destination.w = upload_width;
	destination.h = upload_height;
	destination.d = 1;

	// Running videos overwrite on the GPU timeline. Cycling their retained
	// texture can allocate another backing image during every busy frame.
	const bool cycle = !entry.image_texture || !entry.image_texture->stream_buffer;
	if ( entry.cube_map )
	{
		struct FaceRect
		{
			Uint32 column;
			Uint32 row;
		};

		const FaceRect faces[6] =
		{
			{ 2, 1 }, // +X
			{ 0, 1 }, // -X
			{ 1, 0 }, // +Y
			{ 1, 2 }, // -Y
			{ 1, 1 }, // +Z
			{ 3, 1 }  // -Z
		};

		for ( Uint32 face_index = 0; face_index < upload_layers; ++face_index )
		{
			const FaceRect &face = faces[face_index];
			source.offset =
				( face.row * upload_height * source_width +
					face.column * upload_width ) * 4;
			destination.layer = face_index;
			SDL_UploadToGPUTexture( copy_pass, &source, &destination, cycle && face_index == 0 );
		}
	}
	else
		SDL_UploadToGPUTexture( copy_pass, &source, &destination, cycle );
	SDL_EndGPUCopyPass( copy_pass );

	if ( entry.mipmapped && texture_info.num_levels > 1 )
		SDL_GenerateMipmapsForGPUTexture( command_buffer, entry.gpu_texture );

	if ( submit_upload && !submit_texture_commands( command_buffer ) )
	{
		release_texture( entry );
		return false;
	}

	return true;
}

bool FeSdl3GpuContext::submit_texture_commands( SDL_GPUCommandBuffer *command_buffer )
{
	auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence( command_buffer );
	if ( !fence ) return false;
	if ( m_texture_upload_fence ) SDL_ReleaseGPUFence( m_device, m_texture_upload_fence );
	m_texture_upload_fence = fence;
	++m_texture_upload_serial;
	return true;
}

void FeSdl3GpuContext::reset_media_texture( const FeMedia *media, TextureEntry &entry )
{
	// A decoder address may be reused before its previous render entry retires.
	const auto id = media->get_id();
	if ( entry.media_id == id ) return;
	release_texture( entry );
	entry.media_id = id;
}

void FeSdl3GpuContext::release_vertex_buffer()
{
	if ( m_vertex_buffer )
	{
		SDL_ReleaseGPUBuffer( m_device, m_vertex_buffer );
		m_vertex_buffer = nullptr;
		m_vertex_buffer_size = 0;
	}

	m_vertex_buffer_signature = 0;
}

void FeSdl3GpuContext::release_pbr_instance_buffer()
{
	if ( m_pbr_instance_buffer )
	{
		SDL_ReleaseGPUBuffer( m_device, m_pbr_instance_buffer );
		m_pbr_instance_buffer = nullptr;
	}

	m_pbr_instance_buffer_size = 0;
}

SDL_GPUGraphicsPipeline *FeSdl3GpuContext::create_pipeline( const SDL_GPUGraphicsPipelineCreateInfo &info )
{
	SDL_GPUGraphicsPipeline *pipeline = SDL_CreateGPUGraphicsPipeline( m_device, &info );
	if ( !pipeline ) return nullptr;
	PipelineEntry &entry = m_pipeline_entries[pipeline];
	entry.info = info;
	if ( info.vertex_input_state.num_vertex_buffers )
		entry.buffers.assign( info.vertex_input_state.vertex_buffer_descriptions, info.vertex_input_state.vertex_buffer_descriptions + info.vertex_input_state.num_vertex_buffers );
	if ( info.vertex_input_state.num_vertex_attributes )
		entry.attributes.assign( info.vertex_input_state.vertex_attributes, info.vertex_input_state.vertex_attributes + info.vertex_input_state.num_vertex_attributes );
	if ( info.target_info.num_color_targets )
		entry.colors.assign( info.target_info.color_target_descriptions, info.target_info.color_target_descriptions + info.target_info.num_color_targets );
	return pipeline;
}

SDL_GPUGraphicsPipeline *FeSdl3GpuContext::get_pipeline_variant( SDL_GPUGraphicsPipeline *pipeline,
	SDL_GPUTextureFormat format, SDL_GPUSampleCount samples, bool flip_y )
{
	if ( !pipeline ) return nullptr;
	PipelineEntry &entry = m_pipeline_entries.at( pipeline );
	if ( !flip_y && ( entry.colors.empty() || entry.colors[0].format == format ) && entry.info.multisample_state.sample_count == samples )
		return pipeline;
	const auto key = std::make_tuple( format, samples, flip_y );
	auto found = entry.variants.find( key );
	if ( found != entry.variants.end() ) return found->second;

	SDL_GPUGraphicsPipelineCreateInfo info = entry.info;
	if ( flip_y )
		info.rasterizer_state.front_face = info.rasterizer_state.front_face == SDL_GPU_FRONTFACE_CLOCKWISE
			? SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE : SDL_GPU_FRONTFACE_CLOCKWISE;
	std::vector<SDL_GPUColorTargetDescription> colors = entry.colors;
	for ( auto &color : colors ) color.format = format;
	info.target_info.color_target_descriptions = colors.data();
	info.vertex_input_state.vertex_buffer_descriptions = entry.buffers.data();
	info.vertex_input_state.vertex_attributes = entry.attributes.data();
	info.multisample_state.sample_count = samples;
	info.props = 0;
	SDL_GPUGraphicsPipeline *variant = SDL_CreateGPUGraphicsPipeline( m_device, &info );
	entry.variants.emplace( key, variant );
	if ( !variant ) FeLog() << "SDL: Could not create render-target pipeline: " << SDL_GetError() << std::endl;
	return variant;
}

void FeSdl3GpuContext::release_pipeline( SDL_GPUGraphicsPipeline *pipeline )
{
	auto found = m_pipeline_entries.find( pipeline );
	if ( found != m_pipeline_entries.end() )
	{
		for ( auto &variant : found->second.variants )
			if ( variant.second ) SDL_ReleaseGPUGraphicsPipeline( m_device, variant.second );
		m_pipeline_entries.erase( found );
	}
	SDL_ReleaseGPUGraphicsPipeline( m_device, pipeline );
}

void FeSdl3GpuContext::release_image_pipeline()
{
	release_builtin_shaders();
	for ( auto &sampler : m_font_mipmap_samplers )
	{
		if ( sampler ) SDL_ReleaseGPUSampler( m_device, sampler );
		sampler = nullptr;
	}
	for ( SDL_GPUSampler **sampler : { &m_isotropic_mipmap_sampler,
		&m_isotropic_mipmap_repeat_sampler, &m_isotropic_mipmap_cubemap_sampler } )
	{
		if ( *sampler ) SDL_ReleaseGPUSampler( m_device, *sampler );
		*sampler = nullptr;
	}

	if ( m_alpha_prepass_pipeline )
	{
		release_pipeline( m_alpha_prepass_pipeline );
		m_alpha_prepass_pipeline = nullptr;
	}

	for ( int i = 0; i <= FeBlend::None; ++i )
	{
		for ( int z = 0; z < DepthPipelineCount; ++z )
		{
			if ( m_blend_pipelines[z][i] )
			{
				release_pipeline( m_blend_pipelines[z][i] );
				m_blend_pipelines[z][i] = nullptr;
			}
		}
	}

	if ( m_linear_sampler )
	{
		SDL_ReleaseGPUSampler( m_device, m_linear_sampler );
		m_linear_sampler = nullptr;
	}

	if ( m_linear_repeat_sampler )
	{
		SDL_ReleaseGPUSampler( m_device, m_linear_repeat_sampler );
		m_linear_repeat_sampler = nullptr;
	}

	if ( m_linear_cubemap_sampler )
	{
		SDL_ReleaseGPUSampler( m_device, m_linear_cubemap_sampler );
		m_linear_cubemap_sampler = nullptr;
	}

	if ( m_linear_mipmap_sampler )
	{
		SDL_ReleaseGPUSampler( m_device, m_linear_mipmap_sampler );
		m_linear_mipmap_sampler = nullptr;
	}

	if ( m_linear_mipmap_repeat_sampler )
	{
		SDL_ReleaseGPUSampler( m_device, m_linear_mipmap_repeat_sampler );
		m_linear_mipmap_repeat_sampler = nullptr;
	}

	if ( m_linear_mipmap_cubemap_sampler )
	{
		SDL_ReleaseGPUSampler( m_device, m_linear_mipmap_cubemap_sampler );
		m_linear_mipmap_cubemap_sampler = nullptr;
	}

	if ( m_nearest_sampler )
	{
		SDL_ReleaseGPUSampler( m_device, m_nearest_sampler );
		m_nearest_sampler = nullptr;
	}

	if ( m_nearest_repeat_sampler )
	{
		SDL_ReleaseGPUSampler( m_device, m_nearest_repeat_sampler );
		m_nearest_repeat_sampler = nullptr;
	}

	if ( m_nearest_mipmap_sampler )
	{
		SDL_ReleaseGPUSampler( m_device, m_nearest_mipmap_sampler );
		m_nearest_mipmap_sampler = nullptr;
	}

	if ( m_nearest_mipmap_repeat_sampler )
	{
		SDL_ReleaseGPUSampler( m_device, m_nearest_mipmap_repeat_sampler );
		m_nearest_mipmap_repeat_sampler = nullptr;
	}

	for ( int i = 0; i <= FeBlend::None; ++i )
	{
		if ( m_fragment_shaders[i] )
		{
			SDL_ReleaseGPUShader( m_device, m_fragment_shaders[i] );
			m_fragment_shaders[i] = nullptr;
		}
	}

	if ( m_vertex_shader )
	{
		SDL_ReleaseGPUShader( m_device, m_vertex_shader );
		m_vertex_shader = nullptr;
	}

	if ( m_custom_vertex_shader )
	{
		SDL_ReleaseGPUShader( m_device, m_custom_vertex_shader );
		m_custom_vertex_shader = nullptr;
	}
	if ( m_mask_vertex_shader )
	{
		SDL_ReleaseGPUShader( m_device, m_mask_vertex_shader );
		m_mask_vertex_shader = nullptr;
	}

	if ( m_alpha_prepass_shader )
	{
		SDL_ReleaseGPUShader( m_device, m_alpha_prepass_shader );
		m_alpha_prepass_shader = nullptr;
	}
}

void FeSdl3GpuContext::release_pbr_pipeline()
{
	release_pbr_custom_shaders();

	for ( int sided = 0; sided < 2; ++sided )
	{
		if ( m_pbr_prepass_pipelines[sided] )
		{
			release_pipeline( m_pbr_prepass_pipelines[sided] );
			m_pbr_prepass_pipelines[sided] = nullptr;
		}
	}

	for ( int z = 0; z < DepthPipelineCount; ++z )
	{
		for ( int blend = 0; blend < 2; ++blend )
		{
			for ( int sided = 0; sided < 2; ++sided )
			{
				if ( m_pbr_pipelines[z][blend][sided] )
				{
					release_pipeline( m_pbr_pipelines[z][blend][sided] );
					m_pbr_pipelines[z][blend][sided] = nullptr;
				}
			}
		}
	}

	if ( m_pbr_fragment_shader )
	{
		SDL_ReleaseGPUShader( m_device, m_pbr_fragment_shader );
		m_pbr_fragment_shader = nullptr;
	}

	if ( m_pbr_prepass_fragment_shader )
	{
		SDL_ReleaseGPUShader( m_device, m_pbr_prepass_fragment_shader );
		m_pbr_prepass_fragment_shader = nullptr;
	}

	if ( m_pbr_vertex_shader )
	{
		SDL_ReleaseGPUShader( m_device, m_pbr_vertex_shader );
		m_pbr_vertex_shader = nullptr;
	}
}

void FeSdl3GpuContext::release_builtin_shader( BuiltinShaderEntry &entry )
{
	for ( int i = 0; i <= FeBlend::None; ++i )
	{
		for ( int z = 0; z < DepthPipelineCount; ++z )
		{
			if ( entry.blend_pipelines[z][i] )
			{
				release_pipeline( entry.blend_pipelines[z][i] );
				entry.blend_pipelines[z][i] = nullptr;
			}
		}
	}

	if ( entry.fragment_shader )
	{
		SDL_ReleaseGPUShader( m_device, entry.fragment_shader );
		entry.fragment_shader = nullptr;
	}

	entry.source_id.clear();
}

void FeSdl3GpuContext::release_builtin_shaders()
{
	for ( auto &entry : m_builtin_shaders )
		release_builtin_shader( entry.second );

	m_builtin_shaders.clear();
}

void FeSdl3GpuContext::release_custom_shader( CustomShaderEntry &entry )
{
	if ( entry.pipeline_job )
	{
		entry.pipeline_job->ready.wait();
		for ( auto &item : entry.pipeline_job->items )
			if ( item.pipeline ) SDL_ReleaseGPUGraphicsPipeline( m_device, item.pipeline );
		if ( entry.pipeline_job->fragment_shader ) SDL_ReleaseGPUShader( m_device, entry.pipeline_job->fragment_shader );
		if ( entry.pipeline_job->vertex_shader ) SDL_ReleaseGPUShader( m_device, entry.pipeline_job->vertex_shader );
		entry.pipeline_job.reset();
	}

	if ( entry.mask_prepass_pipeline )
	{
		release_pipeline( entry.mask_prepass_pipeline );
		entry.mask_prepass_pipeline = nullptr;
	}
	if ( entry.prepass_fragment_shader )
	{
		SDL_ReleaseGPUShader( m_device, entry.prepass_fragment_shader );
		entry.prepass_fragment_shader = nullptr;
	}
	for ( int i = 0; i <= FeBlend::None; ++i )
	{
		for ( int z = 0; z < DepthPipelineCount; ++z )
		{
			if ( entry.blend_pipelines[ z ][ i ] )
			{
				release_pipeline( entry.blend_pipelines[ z ][ i ] );
				entry.blend_pipelines[ z ][ i ] = nullptr;
			}
		}
	}

	if ( entry.vertex_shader )
	{
		SDL_ReleaseGPUShader( m_device, entry.vertex_shader );
		entry.vertex_shader = nullptr;
	}

	if ( entry.fragment_shader )
	{
		SDL_ReleaseGPUShader( m_device, entry.fragment_shader );
		entry.fragment_shader = nullptr;
	}

	entry.vertex_uniforms.clear();
	entry.fragment_uniforms.clear();
	entry.fragment_samplers.clear();
	entry.uses_current_texture = false;
	entry.has_custom_vertex = false;
	entry.uses_cutout = false;
	entry.fast_current_texture_only = false;
	entry.compile_failed = false;
	entry.source_stamp = 0;
	entry.vertex_source_stamp = 0;
	entry.compositor_source_stamp = 0;
	entry.black_center_mask = 0;
}

void FeSdl3GpuContext::release_pbr_custom_shader( PbrCustomShaderEntry &entry )
{
	for ( auto &pipeline : entry.stencil_prepass_pipelines )
	{
		if ( pipeline ) release_pipeline( pipeline );
		pipeline = nullptr;
	}
	if ( entry.prepass_fragment_shader )
	{
		SDL_ReleaseGPUShader( m_device, entry.prepass_fragment_shader );
		entry.prepass_fragment_shader = nullptr;
	}
	for ( int depth_mode = 0; depth_mode < DepthPipelineCount; ++depth_mode )
	{
		for ( int blend_mode = 0; blend_mode < 2; ++blend_mode )
		{
			for ( int sided = 0; sided < 2; ++sided )
			{
				if ( entry.pbr_pipelines[depth_mode][blend_mode][sided] )
				{
					release_pipeline( entry.pbr_pipelines[depth_mode][blend_mode][sided] );
					entry.pbr_pipelines[depth_mode][blend_mode][sided] = nullptr;
				}
			}
		}
	}

	if ( entry.fragment_shader )
	{
		SDL_ReleaseGPUShader( m_device, entry.fragment_shader );
		entry.fragment_shader = nullptr;
	}

	entry.fragment_uniforms.clear();
	entry.fragment_samplers.clear();
	entry.compile_failed = false;
	entry.source_stamp = 0;
	entry.source_path.clear();
}

void FeSdl3GpuContext::release_custom_shaders()
{
	for ( auto &entry : m_custom_shaders )
		release_custom_shader( entry.second );

	m_custom_shaders.clear();
	m_custom_shader_sources.clear();
}

void FeSdl3GpuContext::release_pbr_custom_shaders()
{
	for ( auto &entry : m_pbr_custom_shaders )
		release_pbr_custom_shader( entry.second );

	m_pbr_custom_shaders.clear();
}

int FeSdl3GpuContext::get_requested_anisotropy() const
{
	if ( m_frame.anisotropic >= 2 )
		return std::min( m_frame.anisotropic, 16 );

	return 0;
}

bool FeSdl3GpuContext::update_anisotropy()
{
	const int anisotropy = get_requested_anisotropy();
	if ( m_anisotropy == anisotropy )
		return false;

	m_anisotropy = anisotropy;
	return true;
}

SDL_GPUSampler *FeSdl3GpuContext::create_sampler(
	SDL_GPUFilter filter,
	SDL_GPUSamplerMipmapMode mipmap_mode,
	SDL_GPUSamplerAddressMode address_mode,
	bool mipmapped,
	bool smooth,
	bool aniso,
	float lod_bias )
{
	return create_sampler( filter, mipmap_mode, address_mode, address_mode, mipmapped, smooth, aniso, lod_bias );
}

SDL_GPUSampler *FeSdl3GpuContext::create_sampler(
	SDL_GPUFilter filter,
	SDL_GPUSamplerMipmapMode mipmap_mode,
	SDL_GPUSamplerAddressMode address_mode_u,
	SDL_GPUSamplerAddressMode address_mode_v,
	bool mipmapped,
	bool smooth,
	bool aniso,
	float lod_bias )
{
	SDL_GPUSamplerCreateInfo sampler_info = {};
	sampler_info.min_filter = filter;
	sampler_info.mag_filter = filter;
	sampler_info.mipmap_mode = mipmapped ? mipmap_mode : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
	sampler_info.address_mode_u = address_mode_u;
	sampler_info.address_mode_v = address_mode_v;
	sampler_info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
	sampler_info.mip_lod_bias = lod_bias;
	sampler_info.max_anisotropy = 1.0f;
	sampler_info.compare_op = SDL_GPU_COMPAREOP_ALWAYS;
	sampler_info.min_lod = 0.0f;
	sampler_info.max_lod = mipmapped ? 1000.0f : 0.0f;
	sampler_info.enable_anisotropy = false;
	sampler_info.enable_compare = false;
	sampler_info.padding1 = 0;
	sampler_info.padding2 = 0;
	sampler_info.props = 0;

	if ( aniso && smooth && mipmapped && m_anisotropy > 1 )
	{
		for ( int anisotropy = m_anisotropy; anisotropy >= 2; anisotropy /= 2 )
		{
			sampler_info.enable_anisotropy = true;
			sampler_info.max_anisotropy = static_cast<float>( anisotropy );
			SDL_GPUSampler *sampler = SDL_CreateGPUSampler( m_device, &sampler_info );
			if ( sampler )
				return sampler;
		}

		sampler_info.enable_anisotropy = false;
		sampler_info.max_anisotropy = 1.0f;
	}

	return SDL_CreateGPUSampler( m_device, &sampler_info );
}

SDL_GPUSampler *FeSdl3GpuContext::get_image_sampler( bool smooth, bool repeated, bool mipmapped, bool aniso, bool font ) const
{
	if ( smooth )
	{
		if ( mipmapped )
		{
			if ( font )
				return m_font_mipmap_samplers[aniso ? 1 : 0];
			if ( !aniso )
				return repeated ? m_isotropic_mipmap_repeat_sampler : m_isotropic_mipmap_sampler;
			return repeated ? m_linear_mipmap_repeat_sampler : m_linear_mipmap_sampler;
		}

		return repeated ? m_linear_repeat_sampler : m_linear_sampler;
	}

	if ( mipmapped )
		return repeated ? m_nearest_mipmap_repeat_sampler : m_nearest_mipmap_sampler;

	return repeated ? m_nearest_repeat_sampler : m_nearest_sampler;
}

SDL_GPUSampleCount FeSdl3GpuContext::get_requested_sample_count() const
{
	switch ( m_frame.antialiasing )
	{
	case 8:
		return SDL_GPU_SAMPLECOUNT_8;
	case 4:
		return SDL_GPU_SAMPLECOUNT_4;
	case 2:
		return SDL_GPU_SAMPLECOUNT_2;
	default:
		return SDL_GPU_SAMPLECOUNT_1;
	}
}

SDL_GPUSampleCount FeSdl3GpuContext::pick_sample_count( SDL_GPUTextureFormat swapchain_format ) const
{
	if ( !m_device || swapchain_format == SDL_GPU_TEXTUREFORMAT_INVALID )
		return SDL_GPU_SAMPLECOUNT_1;

	SDL_GPUSampleCount sample_count = get_requested_sample_count();
	while ( sample_count != SDL_GPU_SAMPLECOUNT_1 )
	{
		if ( SDL_GPUTextureSupportsSampleCount( m_device, swapchain_format, sample_count )
			&& SDL_GPUTextureSupportsSampleCount( m_device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, sample_count )
			&& SDL_GPUTextureSupportsSampleCount( m_device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, sample_count ) )
		{
			return sample_count;
		}

		sample_count =
			( sample_count == SDL_GPU_SAMPLECOUNT_8 ) ? SDL_GPU_SAMPLECOUNT_4 :
			( sample_count == SDL_GPU_SAMPLECOUNT_4 ) ? SDL_GPU_SAMPLECOUNT_2 :
			SDL_GPU_SAMPLECOUNT_1;
	}

	return SDL_GPU_SAMPLECOUNT_1;
}

bool FeSdl3GpuContext::update_sample_count( SDL_GPUTextureFormat swapchain_format )
{
	const SDL_GPUSampleCount sample_count = pick_sample_count( swapchain_format );
	if ( m_sample_count == sample_count )
		return false;

	m_sample_count = sample_count;
	return true;
}

bool FeSdl3GpuContext::uses_multisampling() const
{
	return m_sample_count != SDL_GPU_SAMPLECOUNT_1;
}

void FeSdl3GpuContext::release_color_target()
{
	if ( m_color_target_texture )
	{
		SDL_ReleaseGPUTexture( m_device, m_color_target_texture );
		m_color_target_texture = nullptr;
	}

	m_color_target_width = 0;
	m_color_target_height = 0;
}

bool FeSdl3GpuContext::ensure_color_target( int width, int height )
{
	if ( !uses_multisampling() )
	{
		release_color_target();
		return true;
	}

	if ( !m_device || width <= 0 || height <= 0 || m_swapchain_format == SDL_GPU_TEXTUREFORMAT_INVALID )
		return false;

	if ( m_color_target_texture && m_color_target_width == width && m_color_target_height == height )
		return true;

	release_color_target();

	SDL_GPUTextureCreateInfo texture_info = {};
	texture_info.type = SDL_GPU_TEXTURETYPE_2D;
	texture_info.format = m_swapchain_format;
	texture_info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
	texture_info.width = static_cast<Uint32>( width );
	texture_info.height = static_cast<Uint32>( height );
	texture_info.layer_count_or_depth = 1;
	texture_info.num_levels = 1;
	texture_info.sample_count = m_sample_count;
	texture_info.props = 0;

	m_color_target_texture = SDL_CreateGPUTexture( m_device, &texture_info );
	if ( !m_color_target_texture )
		return false;

	m_color_target_width = width;
	m_color_target_height = height;
	return true;
}

void FeSdl3GpuContext::release_depth_target()
{
	if ( m_depth_texture )
	{
		SDL_ReleaseGPUTexture( m_device, m_depth_texture );
		m_depth_texture = nullptr;
	}

	m_depth_width = 0;
	m_depth_height = 0;
	m_depth_format = SDL_GPU_TEXTUREFORMAT_INVALID;
}

bool FeSdl3GpuContext::ensure_depth_target( int width, int height, bool required )
{
	if ( !m_device || width <= 0 || height <= 0 )
		return false;

	if ( !required )
	{
		release_depth_target();
		return true;
	}

	if ( m_depth_texture && m_depth_width == width && m_depth_height == height )
		return true;

	release_depth_target();

	SDL_GPUTextureCreateInfo texture_info = {};
	texture_info.type = SDL_GPU_TEXTURETYPE_2D;
	texture_info.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
	texture_info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
	texture_info.width = static_cast<Uint32>( width );
	texture_info.height = static_cast<Uint32>( height );
	texture_info.layer_count_or_depth = 1;
	texture_info.num_levels = 1;
	texture_info.sample_count = m_sample_count;
	texture_info.props = 0;

	m_depth_texture = SDL_CreateGPUTexture( m_device, &texture_info );
	if ( !m_depth_texture )
		return false;

	m_depth_width = width;
	m_depth_height = height;
	m_depth_format = texture_info.format;
	return true;
}

void FeSdl3GpuContext::release_surface_target( SurfaceEntry &entry )
{
	if ( entry.color_texture )
	{
		SDL_ReleaseGPUTexture( m_device, entry.color_texture );
		entry.color_texture = nullptr;
	}

	if ( entry.msaa_color_texture )
	{
		SDL_ReleaseGPUTexture( m_device, entry.msaa_color_texture );
		entry.msaa_color_texture = nullptr;
	}

	if ( entry.depth_texture )
	{
		SDL_ReleaseGPUTexture( m_device, entry.depth_texture );
		entry.depth_texture = nullptr;
	}

	entry.width = 0;
	entry.height = 0;
	entry.sample_count = SDL_GPU_SAMPLECOUNT_1;
	entry.rendered_once = false;
	entry.restore_color = false;
	entry.vertex_signature = 0;
	entry.last_signature = 0;

	if ( entry.vertex_buffer )
	{
		SDL_ReleaseGPUBuffer( m_device, entry.vertex_buffer );
		entry.vertex_buffer = nullptr;
		entry.vertex_buffer_size = 0;
	}
}

void FeSdl3GpuContext::release_surfaces()
{
	for ( auto &entry : m_surfaces )
		release_surface_target( entry.second );

	m_surfaces.clear();
}

FeSdl3GpuContext::CustomShaderEntry *FeSdl3GpuContext::get_custom_shader_entry( const FeRenderGeometry &image, bool *pending )
{
	if ( pending ) *pending = false;
	if ( !m_device || !m_vertex_shader || !image.shader || !image.custom_shader )
		return nullptr;

	const FeShader::Type shader_type = image.shader->get_type();
	const std::string &fragment_source_path = image.shader->get_fragment_source_path();
	const std::string &vertex_source_path = image.shader->get_vertex_source_path();
	const std::string &fragment_source_code = image.shader->get_fragment_source_code();
	const std::string &vertex_source_code = image.shader->get_vertex_source_code();
	if ( ( fragment_source_path.empty() && fragment_source_code.empty() ) ||
		( shader_type != FeShader::Fragment && shader_type != FeShader::VertexAndFragment ) )
		return nullptr;

	const std::string source_identity_key =
		std::string( "f:" ) +
		( fragment_source_path.empty()
			? std::string( "mem:" ) + std::to_string( std::hash<std::string>{}( fragment_source_code ) )
			: fragment_source_path ) +
		"|v:" +
		( vertex_source_path.empty()
			? ( vertex_source_code.empty()
				? std::string()
				: std::string( "mem:" ) + std::to_string( std::hash<std::string>{}( vertex_source_code ) ) )
			: vertex_source_path ) + ( image.cutout_mode != 0 ? "|coverage" + std::to_string( image.cutout_mode ) : "" ) + ( image.uses_mask_shader() ? "|mask" : "" )
		+ "|stencil" + std::to_string( image.stencils.size() )
		+ ( image.stencils.empty() ? "" : "|blend" + std::to_string( image.zbuffer ? FeBlend::None : image.blend_mode ) );

	auto source_cache_it = m_custom_shader_sources.find( source_identity_key );
	if ( source_cache_it != m_custom_shader_sources.end() )
	{
		auto cache_it = m_custom_shaders.find( source_cache_it->second );
		if ( cache_it != m_custom_shaders.end() && cache_it->second.fragment_shader )
			return &cache_it->second;

		m_custom_shader_sources.erase( source_cache_it );
	}

	const std::string absolute_fragment_source =
		fragment_source_path.empty()
			? std::string( "memory-fragment|" ) + std::to_string( std::hash<std::string>{}( fragment_source_code ) )
			: absolute_path( fragment_source_path );
	const std::string absolute_vertex_source =
		vertex_source_path.empty()
			? ( vertex_source_code.empty() ? std::string() : std::string( "memory-vertex|" ) + std::to_string( std::hash<std::string>{}( vertex_source_code ) ) )
			: absolute_path( vertex_source_path );
	const std::string cache_key =
		( absolute_vertex_source.empty()
			? absolute_fragment_source
			: absolute_vertex_source + "|" + absolute_fragment_source );
	const std::string variant_key = cache_key + ( image.cutout_mode != 0 ? "|coverage" + std::to_string( image.cutout_mode ) : "" ) + ( image.uses_mask_shader() ? "|mask" : "" )
		+ "|stencil" + std::to_string( image.stencils.size() )
		+ ( image.stencils.empty() ? "" : "|blend" + std::to_string( image.zbuffer ? FeBlend::None : image.blend_mode ) );
	const unsigned long long fragment_source_stamp =
		fragment_source_path.empty()
			? static_cast<unsigned long long>( std::hash<std::string>{}( fragment_source_code ) )
			: static_cast<unsigned long long>( get_file_mtime( fragment_source_path ) );
	const unsigned long long vertex_source_stamp =
		vertex_source_path.empty()
			? ( vertex_source_code.empty() ? 0ULL : static_cast<unsigned long long>( std::hash<std::string>{}( vertex_source_code ) ) )
			: static_cast<unsigned long long>( get_file_mtime( vertex_source_path ) );

	CustomShaderEntry &entry = m_custom_shaders[ variant_key ];
	if ( entry.source_stamp == fragment_source_stamp &&
		entry.vertex_source_stamp == vertex_source_stamp )
	{
		if ( entry.fragment_shader )
			return &entry;
		if ( entry.compile_failed )
			return nullptr;
	}

	release_custom_shader( entry );
	entry.source_path = variant_key;
	if ( !create_custom_shader_entry( image, entry ) )
	{
		if ( pending ) *pending = entry.compiling;
		entry.compile_failed = !entry.compiling;
		entry.source_stamp = fragment_source_stamp;
		entry.vertex_source_stamp = vertex_source_stamp;
		m_custom_shader_sources[ source_identity_key ] = variant_key;
		return nullptr;
	}

	entry.compile_failed = false;
	entry.source_stamp = fragment_source_stamp;
	entry.vertex_source_stamp = vertex_source_stamp;
	m_custom_shader_sources[ source_identity_key ] = variant_key;
	return &entry;
}

FeSdl3GpuContext::CustomShaderEntry *FeSdl3GpuContext::get_compositor_shader_entry(
	const FeRenderGeometry &image, const FeRenderGeometry &source, int flags, bool *pending, bool blocking )
{
	// These affine flags are used only by the CPU mapping when the shader receives projected UVs.
	if ( flags & CompositorVertexMapping ) flags &= ~( CompositorAffineCoverage | CompositorAffineSource | CompositorAffineOverlayColor | CompositorAffineOverlayCoverage );
	if ( source.shader && source.shader->get_type() != FeShader::Fragment )
		return nullptr;
	const FeShader *shaders[] = { image.shader, source.shader };
	std::string key = "__compositor__" + std::to_string( image.uses_mask_shader() ) + "|" + std::to_string( flags );
	for ( const FeShader *shader : shaders )
	{
		if ( !shader ) { key += "|builtin"; continue; }
		const std::string &path = shader->get_fragment_source_path();
		key += "|" + ( path.empty() ? std::to_string( std::hash<std::string>{}( shader->get_fragment_source_code() ) ) : path );
	}
	CustomShaderEntry &entry = m_custom_shaders[key];
	if ( entry.pipeline_job )
	{
		if ( blocking ) entry.pipeline_job->ready.wait();
		if ( entry.pipeline_job->ready.wait_for( std::chrono::seconds( 0 ) ) != std::future_status::ready )
		{
			if ( pending ) *pending = true;
			return nullptr;
		}
		bool success = entry.pipeline_job->success;
		for ( auto &item : entry.pipeline_job->items )
			if ( !item.pipeline ) success = false;
		if ( !success )
		{
			FeLog() << "SDL: custom_shader: compositor pipeline creation failed for " << entry.source_path << std::endl;
			release_custom_shader( entry );
			entry.compile_failed = true;
			return nullptr;
		}
		for ( auto &item : entry.pipeline_job->items )
		{
			entry.blend_pipelines[item.depth][item.blend] = item.pipeline;
			m_pipeline_entries.emplace( item.pipeline, std::move( item.entry ) );
		}
		entry.fragment_shader = entry.pipeline_job->fragment_shader;
		entry.vertex_shader = entry.pipeline_job->vertex_shader;
		entry.fragment_uniforms = std::move( entry.pipeline_job->fragment_uniforms );
		entry.fragment_samplers = std::move( entry.pipeline_job->fragment_samplers );
		entry.uses_current_texture = false;
		for ( const CustomSamplerBinding &sampler : entry.fragment_samplers )
			if ( sampler.name == "texture" ) entry.uses_current_texture = true;
		entry.pipeline_job.reset();
		entry.compiling = false;
		FeDebug() << "SDL: custom_shader: ready " << entry.source_path << std::endl;
	}
	if ( m_custom_shader_sources.count( key ) )
	{
		if ( entry.fragment_shader ) return &entry;
		if ( entry.compile_failed ) return nullptr;
	}

	unsigned long long stamps[2] = {};
	for ( int i = 0; i < 2; ++i )
	{
		if ( !shaders[i] ) continue;
		const std::string &path = shaders[i]->get_fragment_source_path();
		stamps[i] = path.empty()
			? static_cast<unsigned long long>( std::hash<std::string>{}( shaders[i]->get_fragment_source_code() ) )
			: static_cast<unsigned long long>( get_file_mtime( path ) );
	}
	if ( entry.source_stamp == stamps[0] && entry.compositor_source_stamp == stamps[1] )
	{
		if ( entry.fragment_shader )
		{
			m_custom_shader_sources[key] = key;
			return &entry;
		}
		if ( entry.compile_failed )
		{
			m_custom_shader_sources[key] = key;
			return nullptr;
		}
	}

	release_custom_shader( entry );
	entry.source_path = key;
	bool created = create_custom_shader_entry( image, entry, &source, flags );
	if ( pending && entry.compiling ) *pending = true;
	entry.compile_failed = !created && !entry.compiling;
	entry.source_stamp = stamps[0];
	entry.compositor_source_stamp = stamps[1];
	m_custom_shader_sources[key] = key;
	if ( blocking && entry.pipeline_job )
		return get_compositor_shader_entry( image, source, flags, pending, true );
	return created && !entry.pipeline_job ? &entry : nullptr;
}

bool FeSdl3GpuContext::compositor_samplers_ready( const PreparedImage &frame,
	const PreparedImage &source, const CustomShaderEntry &shader )
{
	for ( const CustomSamplerBinding &sampler : shader.fragment_samplers )
	{
		if ( sampler.coverage_texture >= 5 ) continue;
		if ( sampler.coverage_texture >= 3 || sampler.mask_texture )
		{
			const FeRenderTextureBinding &binding = sampler.mask_texture ? frame.geometry->mask_texture :
				sampler.coverage_texture == 3 ? frame.geometry->cutout_mask_plane.texture : frame.geometry->image_mask_plane.texture;
			if ( binding.texture_id )
			{
				auto texture = m_textures.find( { binding.texture_id, binding.mipmap, false } );
				if ( texture == m_textures.end() || !texture->second.gpu_texture ) return false;
			}
			else if ( sampler.mask_texture && !m_white_texture ) return false;
			continue;
		}
		if ( sampler.coverage_texture ) continue;
		const PreparedImage &owner = sampler.compositor_source ? source : frame;
		const FeShader *owner_shader = owner.geometry->shader;
		if ( !owner_shader || owner_shader->uses_current_texture( sampler.name.c_str() ) ) continue;
		FeImage *image = owner_shader->get_texture_param_image( sampler.name.c_str() );
		if ( !image ) continue;
		const FeBaseTextureContainer *container = image->get_texture_container();
		if ( !container ) return false;
		auto surface = m_surfaces.find( container );
		if ( surface != m_surfaces.end() && surface->second.color_texture ) continue;
		auto texture = m_textures.find( { container->get_texture_source_id(), image->get_mipmap(), false, container->is_premultiplied() } );
		if ( texture == m_textures.end() || !texture->second.gpu_texture ) return false;
	}
	return true;
}

FeSdl3GpuContext::CustomShaderEntry *FeSdl3GpuContext::get_mask_shader_entry( const FeRenderGeometry &image )
{
	if ( !m_device || !m_mask_vertex_shader ) return nullptr;
	const std::string key = "__mask_builtin_" + std::to_string( clamp_blend_mode( image.blend_mode ) )
		+ ( image.cutout_mode != 0 ? "|coverage" + std::to_string( image.cutout_mode ) : "" ) + ( image.uses_mask_shader() ? "|mask" : "" )
		+ ( uses_font_coverage( image ) ? "|font" : "" )
		+ "|stencil" + std::to_string( image.stencils.size() ) + ( can_build_mask_mesh( image ) ? "|mesh" : "" )
		+ ( !image.stencils.empty() && image.zbuffer ? "|depth" : "" );
	auto &entry = m_custom_shaders[key];
	if ( !entry.fragment_shader && !entry.compile_failed )
	{
		entry.source_path = key;
		FeRenderGeometry builtin = image;
		builtin.shader = nullptr;
		builtin.custom_shader = false;
		if ( !create_custom_shader_entry( builtin, entry ) ) entry.compile_failed = true;
	}
	return entry.fragment_shader ? &entry : nullptr;
}

void FeSdl3GpuContext::prepare_static_shaders( int antialiasing, int anisotropic )
{
	if ( !is_available() ) return;
	m_frame.antialiasing = antialiasing;
	m_frame.anisotropic = anisotropic;
	prepare_pipelines( SDL_GetGPUSwapchainTextureFormat( m_device, m_window ) );
	for ( int mode = FeBlend::Alpha; mode <= FeBlend::None; ++mode )
		get_fast_builtin_shader_entry( mode );

	// Both masked and unmasked font geometry can occur during a selector movement.
	FeRenderGeometry image;
	image.textured = true;
	image.blend_mode = FeBlend::Alpha;
	image.stencils.resize( 1 );
	get_mask_shader_entry( image );

	const FeFont::TexturePageId font_page = { nullptr, 0, false };
	image.texture_source_type = FeRenderTextureSourceFontPage;
	image.texture_id = &font_page;
	get_mask_shader_entry( image );
	image.stencils.clear();
	get_mask_shader_entry( image );
}

bool FeSdl3GpuContext::prepare_compositors( const FePerspectiveCamera &camera, int width, int height,
	const std::vector<FeRenderGeometry> &geometry, bool prepare_variants, unsigned long long frame_number )
{
	if ( !is_available() ) return true;
	bool has_cutout = false;
	for ( const auto &image : geometry ) if ( image.cutout_mode == FeRenderCutoutApply ) { has_cutout = true; break; }
	if ( !has_cutout ) return true;
	prepare_pipelines( SDL_GetGPUSwapchainTextureFormat( m_device, m_window ) );
	if ( prepare_variants )
	{
		const std::vector<FeRenderTextureBinding> bindings;
		sync_textures( &geometry, &bindings, frame_number );
	}
	std::vector<PreparedImage> prepared;
	std::vector<FeRenderVertex> vertices;
	prepare_geometry_batch( geometry, true, prepared, vertices );
	std::vector<int> pairs, overlays;
	std::vector<CustomShaderEntry *> shaders, centres;
	bool pending = false;
	build_compositor_batch( camera, width, height, prepared, vertices, pairs, overlays, shaders, centres, &pending, prepare_variants );
	return !pending;
}

bool FeSdl3GpuContext::prepare_shader( const FeShader *shader, bool mask, int blend_mode )
{
	if ( !is_available() ) return true;
	if ( shader && shader->get_type() == FeShader::Empty ) shader = nullptr;
	FeRenderGeometry image;
	image.shader = shader;
	image.custom_shader = shader != nullptr;
	image.textured = true;
	image.mask_enabled = mask;
	image.blend_mode = blend_mode;
	// Preparation must also finish for an empty layout which has nothing to draw yet.
	prepare_pipelines( SDL_GetGPUSwapchainTextureFormat( m_device, m_window ) );
	if ( !m_vertex_shader ) return true;
	if ( !shader ) { if ( mask ) get_mask_shader_entry( image ); return true; }
	if ( shader->get_type() != FeShader::Fragment && shader->get_type() != FeShader::VertexAndFragment ) return true;
	bool pending = false;
	get_custom_shader_entry( image, &pending );
	return !pending;
}

FeSdl3GpuContext::CustomShaderEntry *FeSdl3GpuContext::get_builtin_blend_shader_entry( int blend_mode, const FeRenderGeometry &image )
{
	if ( !m_device || !m_vertex_shader || !image.textured )
		return nullptr;

	if ( blend_mode != FeBlend::Multiply && image.cutout_mode == 0 )
		return nullptr;

	const char *raw_source = FeBlend::get_default_shader_source( blend_mode );
	if ( !raw_source || !raw_source[0] )
		return nullptr;

	const std::string cache_key = "__builtin_blend_" + std::to_string( blend_mode )
		+ ( image.cutout_mode != 0 ? "_coverage" + std::to_string( image.cutout_mode ) + "__" : "__" );
	const unsigned long long source_stamp = 1ULL;

	CustomShaderEntry &entry = m_custom_shaders[ cache_key ];
	if ( entry.fragment_shader && entry.source_stamp == source_stamp )
		return &entry;
	if ( entry.compile_failed && entry.source_stamp == source_stamp )
		return nullptr;

	release_custom_shader( entry );
	entry.source_path = cache_key;
	if ( !create_builtin_blend_shader_entry( blend_mode, image, entry ) )
	{
		entry.compile_failed = true;
		entry.source_stamp = source_stamp;
		return nullptr;
	}

	entry.source_stamp = source_stamp;
	entry.vertex_source_stamp = 0ULL;
	return &entry;
}

FeSdl3GpuContext::PbrCustomShaderEntry *FeSdl3GpuContext::get_pbr_custom_shader_entry( const FeRenderGeometry &image )
{
	if ( !m_device || !m_pbr_vertex_shader || ( !image.pbr_material.artwork_shader && image.stencils.empty() ) )
		return nullptr;

	const FeShader *shader = image.pbr_material.artwork_shader;
	static const std::string builtin_source = build_pbr_fragment_shader();
	static const std::string empty_path;
	const std::string &fragment_source_path = shader ? shader->get_fragment_source_path() : empty_path;
	const std::string &fragment_source_code = shader ? shader->get_fragment_source_code() : builtin_source;
	if ( shader && ( ( fragment_source_path.empty() && fragment_source_code.empty() ) ||
		( shader->get_type() != FeShader::Fragment && shader->get_type() != FeShader::VertexAndFragment ) ) )
	{
		return nullptr;
	}

	const std::string cache_key =
		fragment_source_path.empty()
			? std::string( "memory-pbr-fragment|" ) + std::to_string( std::hash<std::string>{}( fragment_source_code ) )
			: absolute_path( fragment_source_path );
	const unsigned long long source_stamp =
		fragment_source_path.empty()
			? static_cast<unsigned long long>( std::hash<std::string>{}( fragment_source_code ) )
			: static_cast<unsigned long long>( get_file_mtime( fragment_source_path ) );

	const std::string variant_key = cache_key + "|stencil" + std::to_string( image.stencils.size() );
	PbrCustomShaderEntry &entry = m_pbr_custom_shaders[ variant_key ];
	if ( entry.source_stamp == source_stamp )
	{
		if ( entry.fragment_shader )
			return &entry;
		if ( entry.compile_failed )
			return nullptr;
	}

	release_pbr_custom_shader( entry );
	entry.source_path = variant_key;
	if ( !create_pbr_custom_shader_entry( image, entry ) )
	{
		entry.compile_failed = !entry.compiling;
		entry.source_stamp = source_stamp;
		return nullptr;
	}

	entry.compile_failed = false;
	entry.source_stamp = source_stamp;
	return &entry;
}

FeSdl3GpuContext::BuiltinShaderEntry *FeSdl3GpuContext::get_fast_builtin_shader_entry( int blend_mode )
{
	if ( !m_device || !m_vertex_shader )
		return nullptr;

	if ( blend_mode != FeBlend::Screen &&
		blend_mode != FeBlend::Multiply &&
		blend_mode != FeBlend::Overlay &&
		blend_mode != FeBlend::Premultiplied &&
		blend_mode != FeBlend::IgnoreAlpha &&
		blend_mode != FeBlend::InvertAlpha &&
		blend_mode != FeBlend::InvertRGB )
		return nullptr;

	BuiltinShaderEntry &entry = m_builtin_shaders[ blend_mode ];
	if ( entry.fragment_shader )
		return &entry;

	release_builtin_shader( entry );
	if ( !create_fast_builtin_shader_entry( blend_mode, entry ) )
	{
		m_builtin_shaders.erase( blend_mode );
		return nullptr;
	}

	return &entry;
}

bool FeSdl3GpuContext::create_fast_builtin_shader_entry( int blend_mode, BuiltinShaderEntry &entry )
{
	entry.source_id = "__builtin_fast_blend_" + std::to_string( blend_mode ) + "__";

	ShaderBlob fragment_blob = {};
	const std::string source_code = build_fast_builtin_fragment_shader( blend_mode );
	if ( source_code.empty() || !compile_shader_blob( entry.source_id, source_code, false, fragment_blob ) )
		return false;

	SDL_GPUShaderCreateInfo fragment_info = {};
	fragment_info.code_size = fragment_blob.code.size();
	fragment_info.code = fragment_blob.code.data();
	fragment_info.entrypoint = fragment_blob.entrypoint;
	fragment_info.format = fragment_blob.format;
	fragment_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
	fragment_info.num_uniform_buffers = 0;
	fragment_info.num_samplers = 1;

	entry.fragment_shader = SDL_CreateGPUShader( m_device, &fragment_info );
	if ( !entry.fragment_shader )
	{
		FeLog() << "SDL: builtin_shader: SDL_CreateGPUShader failed for " << entry.source_id << std::endl;
		return false;
	}

	SDL_GPUVertexBufferDescription vertex_buffer = {};
	vertex_buffer.slot = 0;
	vertex_buffer.pitch = sizeof( FeRenderVertex );
	vertex_buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
	vertex_buffer.instance_step_rate = 0;

	SDL_GPUVertexAttribute attributes[6] = {};
	attributes[0].location = 0;
	attributes[0].buffer_slot = 0;
	attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
	attributes[0].offset = offsetof( FeRenderVertex, x );
	attributes[1].location = 1;
	attributes[1].buffer_slot = 0;
	attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
	attributes[1].offset = offsetof( FeRenderVertex, u );
	attributes[2].location = 2;
	attributes[2].buffer_slot = 0;
	attributes[2].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
	attributes[2].offset = offsetof( FeRenderVertex, r );
	attributes[3].location = 3;
	attributes[3].buffer_slot = 0;
	attributes[3].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
	attributes[3].offset = offsetof( FeRenderVertex, u1 );
	attributes[4].location = 4;
	attributes[4].buffer_slot = 0;
	attributes[4].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
	attributes[4].offset = offsetof( FeRenderVertex, nx );
	attributes[5].location = 5;
	attributes[5].buffer_slot = 0;
	attributes[5].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[5].offset = offsetof( FeRenderVertex, tx );

	SDL_GPUColorTargetDescription color_target = {};
	color_target.format = m_swapchain_format;

	SDL_GPUGraphicsPipelineCreateInfo pipeline_info = {};
	pipeline_info.vertex_shader = m_vertex_shader;
	pipeline_info.fragment_shader = entry.fragment_shader;
	pipeline_info.vertex_input_state.vertex_buffer_descriptions = &vertex_buffer;
	pipeline_info.vertex_input_state.num_vertex_buffers = 1;
	pipeline_info.vertex_input_state.vertex_attributes = attributes;
	pipeline_info.vertex_input_state.num_vertex_attributes = 6;
	pipeline_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	pipeline_info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
	pipeline_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
	pipeline_info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
	pipeline_info.rasterizer_state.enable_depth_clip = true;
	pipeline_info.multisample_state.sample_count = m_sample_count;
	pipeline_info.multisample_state.sample_mask = 0;
	pipeline_info.target_info.color_target_descriptions = &color_target;
	pipeline_info.target_info.num_color_targets = 1;

	for ( int z = 0; z < DepthPipelineCount; ++z )
	{
		configure_pipeline_depth_state( pipeline_info, z );
		for ( int mode = FeBlend::Alpha; mode <= FeBlend::None; ++mode )
		{
			color_target.blend_state = make_gpu_blend_state( mode );
			entry.blend_pipelines[z][mode] = create_pipeline( pipeline_info );
			if ( !entry.blend_pipelines[z][mode] )
			{
				FeLog() << "SDL: builtin_shader: SDL_CreateGPUGraphicsPipeline failed for " << entry.source_id << std::endl;
				release_builtin_shader( entry );
				return false;
			}
		}
	}

	return true;
}

void FeSdl3GpuContext::add_stencil_shader( std::size_t stencil_count, std::string &source,
	std::vector<CustomSamplerBinding> &samplers, int first_slot, int blend_mode )
{
	if ( stencil_count == 0 ) return;
	const std::string name = get_shader_identifier( source, "fe_stencil" );
	const auto main = source.rfind( "void main()" );
	if ( main != std::string::npos ) source.replace( main, 11, "void " + name + "_main()" );
	else source = std::regex_replace( source, std::regex( "\\bvoid\\s+main\\s*\\(" ), "void " + name + "_main(" );

	const bool analytical = blend_mode != FeBlend::None;
	std::string helpers = build_alpha_coverage_helpers( analytical );
	const auto begin = helpers.find( "layout(" );
	helpers.erase( begin, helpers.find( "float fe_coverage_slice" ) - begin );
	helpers.insert( begin,
		"struct fe_coverage_Shape { vec4 control; vec4 masks; fe_coverage_Plane planes[4]; vec4 inside_color; vec4 outside_color; };\n"
		"layout(set = 3, binding = 3, std140) uniform fe_coverage_Uniforms { fe_coverage_Shape shapes["
		+ std::to_string( stencil_count ) + "]; } fe_coverage;\nint fe_coverage_index;\n" );
	replace_shader_text( helpers, { { "fe_coverage.", name + ".shapes[" + name + "_index]." }, { "fe_coverage", name } } );
	std::ostringstream wrapper;
	wrapper << "\nvoid main()\n{\n";
	if ( analytical )
	{
		wrapper << "\tfloat stencil_weight = 1.0;\n";
		if ( blend_mode == FeBlend::Alpha ) wrapper << "\tvec4 stencil_tint = vec4(1.0);\n";
	}
	else wrapper << "\tgl_SampleMask[0] = 1 << gl_SampleID;\n";
	for ( std::size_t i = 0; i < stencil_count; ++i )
	{
		const int slot = first_slot + static_cast<int>( samplers.size() );
		for ( int j = 0; j < 2; ++j )
		{
			CustomSamplerBinding binding;
			binding.name = name + "_texture" + std::to_string( i * 2 + j );
			binding.slot = slot + j;
			binding.stencil_texture = static_cast<int>( i * 2 + j + 1 );
			helpers += "layout(set = 2, binding = " + std::to_string( binding.slot ) + ") uniform sampler2D " + binding.name + ";\n";
			samplers.push_back( binding );
		}
		if ( analytical )
		{
			const std::string shape = name + ".shapes[" + std::to_string( i ) + "]";
			const std::string coverage = "stencil_coverage" + std::to_string( i );
			const std::string alpha = "stencil_alpha" + std::to_string( i );
			wrapper << "\t" << name << "_index = " << i << ";\n"
				<< "\tfloat " << alpha << " = " << shape << ".control.w >= 0.0 ? " << name << "_combined("
				<< samplers[samplers.size() - 2].name << ", " << samplers.back().name << ", gl_FragCoord.xy, 0, " << shape << ".control.y) : 0.0;\n"
				<< "\tfloat " << coverage << " = clamp((" << alpha << " - 0.5) / max(fwidth(" << alpha << "), 1e-5) + 0.5, 0.0, 1.0);\n";
			if ( blend_mode == FeBlend::Alpha )
				wrapper << "\tif (" << shape << ".control.z > 0.0) stencil_tint = mix(" << shape << ".outside_color, "
					<< shape << ".inside_color, " << coverage << "); else\n";
			wrapper << "\tstencil_weight *= " << shape << ".control.x > 0.0 ? 1.0 - " << coverage << " : " << coverage << ";\n";
		}
		else
		{
			wrapper << "\t" << name << "_index = " << i << ";\n"
				<< "\tif ((" << name << ".shapes[" << i << "].control.w >= 0.0 && " << name << "_combined("
				<< samplers[samplers.size() - 2].name << ", " << samplers.back().name
				<< ", floor(gl_FragCoord.xy) + gl_SamplePosition, 0, " << name << ".shapes[" << i << "].control.y) >= 0.5)"
				<< " == (" << name << ".shapes[" << i << "].control.x > 0.0)) discard;\n";
		}
	}
	if ( analytical ) wrapper << "\tif (stencil_weight <= 0.0) discard;\n";
	wrapper << "\t" << name << "_main();\n";
	if ( analytical )
	{
		switch ( blend_mode )
		{
			case FeBlend::Alpha:
				wrapper << "\tout_color.rgb *= stencil_tint.rgb / max(stencil_tint.a, 1e-8);\n"
					"\tout_color.a *= stencil_tint.a * stencil_weight;\n";
				break;
			case FeBlend::Add:
			case FeBlend::Subtract:
				wrapper << "\tout_color.a *= stencil_weight;\n";
				break;
			case FeBlend::Overlay:
				wrapper << "\tout_color = mix(vec4(0.5), out_color, stencil_weight);\n";
				break;
			default:
				wrapper << "\tout_color *= stencil_weight;\n";
				break;
		}
	}
	wrapper << "}\n";
	source.insert( source.find( '\n' ) + 1, helpers );
	source += wrapper.str();
}

bool FeSdl3GpuContext::get_stencil_sampler( const FeRenderGeometry &image, int index, SDL_GPUTextureSamplerBinding &result )
{
	const auto &stencil = image.stencils[( index - 1 ) / 2];
	const auto &binding = ( index & 1 ) ? stencil.image.texture : stencil.mask.texture;
	result.texture = nullptr;
	if ( binding.texture_id )
	{
		auto surface = m_surfaces.find( binding.texture_id );
		if ( surface != m_surfaces.end() ) result.texture = surface->second.color_texture;
		else
		{
			auto texture = m_textures.find( { binding.texture_id, binding.mipmap, false, binding.premultiplied } );
			if ( texture != m_textures.end() ) result.texture = texture->second.gpu_texture;
		}
	}
	else result.texture = m_white_texture;
	result.sampler = get_image_sampler( binding.smooth, false, false, false );
	return result.texture != nullptr;
}

bool FeSdl3GpuContext::create_custom_shader_entry( const FeRenderGeometry &image, CustomShaderEntry &entry, const FeRenderGeometry *compositor_source, int compositor_flags )
{
	entry.compiling = false;
	const bool background = ( image.shader && image.shader->background_loading() ) ||
		compositor_source;
	const bool async_pipeline = compositor_source != nullptr;
	std::string compositor_vertex_code;
	std::string fragment_source_code;
	std::vector<CustomUniformBinding> fragment_uniforms;
	std::vector<CustomSamplerBinding> fragment_samplers;
	const FragmentShaderSpec shader_spec = make_fragment_shader_spec( image, compositor_source );
	if ( !async_pipeline )
	{
		if ( !build_custom_fragment_shader( shader_spec, fragment_source_code, fragment_uniforms, fragment_samplers, compositor_flags ) )
			return false;
		add_stencil_shader( shader_spec.stencil_count, fragment_source_code, fragment_samplers, 0,
			shader_spec.stencil_sample_rate ? FeBlend::None : shader_spec.blend_mode );
	}

	const std::string fragment_source_id =
		image.shader && !image.shader->get_fragment_source_path().empty()
			? image.shader->get_fragment_source_path()
			: entry.source_path + "|fragment";
	ShaderBlob fragment_blob = {};
	if ( !async_pipeline && !compile_shader_blob( fragment_source_id, fragment_source_code, false, fragment_blob,
		background ? &entry.fragment_compile : nullptr, background ? &entry.compiling : nullptr ) )
		return false;

	SDL_GPUShader *vertex_shader = image.uses_mask_shader() ? m_mask_vertex_shader : m_custom_vertex_shader;
	std::vector<CustomUniformBinding> vertex_uniforms;
	const bool has_custom_vertex =
		image.shader && ( image.shader->get_type() == FeShader::VertexAndFragment ) &&
		( !image.shader->get_vertex_source_path().empty() || !image.shader->get_vertex_source_code().empty() );
	if ( has_custom_vertex && async_pipeline ) return false;
	if ( has_custom_vertex )
	{
		std::string vertex_source_code;
		if ( !build_custom_vertex_shader( image, vertex_source_code, vertex_uniforms ) )
			return false;

		const std::string vertex_source_id =
			image.shader && !image.shader->get_vertex_source_path().empty()
				? image.shader->get_vertex_source_path()
				: entry.source_path + "|vertex";
		ShaderBlob vertex_blob = {};
		if ( !compile_shader_blob( vertex_source_id, vertex_source_code, true, vertex_blob,
			background ? &entry.vertex_compile : nullptr, background ? &entry.compiling : nullptr ) )
			return false;

		SDL_GPUShaderCreateInfo vertex_info = {};
		vertex_info.code_size = vertex_blob.code.size();
		vertex_info.code = vertex_blob.code.data();
		vertex_info.entrypoint = vertex_blob.entrypoint;
		vertex_info.format = vertex_blob.format;
		vertex_info.stage = SDL_GPU_SHADERSTAGE_VERTEX;
		vertex_info.num_uniform_buffers = 1;

		entry.vertex_shader = SDL_CreateGPUShader( m_device, &vertex_info );
		if ( !entry.vertex_shader )
		{
			FeLog() << "SDL: custom_shader: SDL_CreateGPUShader failed for vertex shader " << vertex_source_id << std::endl;
			return false;
		}
		vertex_shader = entry.vertex_shader;
	}

	if ( ( compositor_flags & CompositorVertexMapping ) != 0 )
	{
		std::string code = build_builtin_custom_vertex_shader();
		code.insert( code.find( "void main()" ), R"(
layout(location = 9) out vec4 fe_compositor_uv0;
layout(location = 10) out vec4 fe_compositor_uv1;
layout(set = 1, binding = 1, std140) uniform CompositorVertexMaps
{
	vec4 rows[12];
} maps;
vec2 map_coord(vec3 p,int i)
{
	vec3 q = vec3(dot(maps.rows[i].xyz,p),dot(maps.rows[i+1].xyz,p),dot(maps.rows[i+2].xyz,p));
	return q.xy/q.z;
}
)" );
		code.insert( code.rfind( '}' ), R"(
	vec3 p = vec3(ubo.viewport_width*0.5*(gl_Position.x+gl_Position.w),
		ubo.viewport_height*0.5*(gl_Position.w-gl_Position.y),gl_Position.w);
	fe_compositor_uv0 = vec4(map_coord(p,0),map_coord(p,3));
	fe_compositor_uv1 = vec4(map_coord(p,6),map_coord(p,9));
)" );
		if ( async_pipeline ) compositor_vertex_code = std::move( code );
		else
		{
			ShaderBlob blob = {};
			if ( !compile_shader_blob( "__compositor_vertex_maps__", code, true, blob,
				background ? &entry.vertex_compile : nullptr, background ? &entry.compiling : nullptr ) )
				return false;
			SDL_GPUShaderCreateInfo info = {};
			info.code_size = blob.code.size();
			info.code = blob.code.data();
			info.entrypoint = blob.entrypoint;
			info.format = blob.format;
			info.stage = SDL_GPU_SHADERSTAGE_VERTEX;
			info.num_uniform_buffers = 2;
			entry.vertex_shader = SDL_CreateGPUShader( m_device, &info );
			if ( !entry.vertex_shader ) return false;
			vertex_shader = entry.vertex_shader;
		}
	}

	SDL_GPUShaderCreateInfo fragment_info = {};
	fragment_info.code_size = fragment_blob.code.size();
	fragment_info.code = fragment_blob.code.data();
	fragment_info.entrypoint = fragment_blob.entrypoint;
	fragment_info.format = fragment_blob.format;
	fragment_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
	fragment_info.num_uniform_buffers = !image.stencils.empty() || ( compositor_flags & CompositorHasOverlay ) != 0 ? 4 : image.cutout_mode != 0 ? 3 : image.uses_mask_shader() ? 2 : fragment_uniforms.empty() ? 0 : 1;
	fragment_info.num_samplers = static_cast<Uint32>( fragment_samplers.size() );

	if ( !async_pipeline ) entry.fragment_shader = SDL_CreateGPUShader( m_device, &fragment_info );
	if ( !async_pipeline && !entry.fragment_shader )
	{
		FeLog() << "SDL: custom_shader: SDL_CreateGPUShader failed for " << entry.source_path << std::endl;
		return false;
	}

	SDL_GPUVertexBufferDescription vertex_buffer = {};
	vertex_buffer.slot = 0;
	vertex_buffer.pitch = sizeof( FeRenderVertex );
	vertex_buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
	vertex_buffer.instance_step_rate = 0;

	SDL_GPUVertexAttribute attributes[6] = {};
	attributes[0].location = 0;
	attributes[0].buffer_slot = 0;
	attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
	attributes[0].offset = offsetof( FeRenderVertex, x );
	attributes[1].location = 1;
	attributes[1].buffer_slot = 0;
	attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
	attributes[1].offset = offsetof( FeRenderVertex, u );
	attributes[2].location = 2;
	attributes[2].buffer_slot = 0;
	attributes[2].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
	attributes[2].offset = offsetof( FeRenderVertex, r );
	attributes[3].location = 3;
	attributes[3].buffer_slot = 0;
	attributes[3].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
	attributes[3].offset = offsetof( FeRenderVertex, u1 );
	attributes[4].location = 4;
	attributes[4].buffer_slot = 0;
	attributes[4].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
	attributes[4].offset = offsetof( FeRenderVertex, nx );
	attributes[5].location = 5;
	attributes[5].buffer_slot = 0;
	attributes[5].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[5].offset = offsetof( FeRenderVertex, tx );

	SDL_GPUColorTargetDescription color_target = {};
	color_target.format = m_swapchain_format;

	SDL_GPUGraphicsPipelineCreateInfo pipeline_info = {};
	pipeline_info.vertex_shader = vertex_shader;
	pipeline_info.vertex_input_state.vertex_buffer_descriptions = &vertex_buffer;
	pipeline_info.vertex_input_state.num_vertex_buffers = 1;
	pipeline_info.vertex_input_state.vertex_attributes = attributes;
	pipeline_info.vertex_input_state.num_vertex_attributes = 6;
	pipeline_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	pipeline_info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
	pipeline_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
	pipeline_info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
	pipeline_info.rasterizer_state.enable_depth_clip = true;
	pipeline_info.multisample_state.sample_count = m_sample_count;
	pipeline_info.multisample_state.sample_mask = 0;
	pipeline_info.target_info.color_target_descriptions = &color_target;
	pipeline_info.target_info.num_color_targets = 1;
	pipeline_info.fragment_shader = entry.fragment_shader;

	if ( async_pipeline ) entry.pipeline_job = std::make_shared<PipelineJob>();
	for ( int z = 0; z < DepthPipelineCount; ++z )
	{
		if ( compositor_source && z != DepthPipelineNone && z != DepthPipelineNoTarget ) continue;
		configure_pipeline_depth_state( pipeline_info, z );
		for ( int blend_mode = FeBlend::Alpha; blend_mode <= FeBlend::None; ++blend_mode )
		{
			if ( compositor_source && blend_mode != ( ( compositor_flags & CompositorPremultiplied ) ? FeBlend::Premultiplied : FeBlend::Alpha ) ) continue;
			if ( !compositor_source && !image.shader && blend_mode != clamp_blend_mode( image.blend_mode ) ) continue;
			color_target.blend_state = make_gpu_blend_state( blend_mode );
			if ( async_pipeline )
			{
				PipelineJob::Item item = {};
				item.depth = z;
				item.blend = blend_mode;
				item.entry.info = pipeline_info;
				item.entry.buffers.push_back( vertex_buffer );
				item.entry.attributes.assign( attributes, attributes + 6 );
				item.entry.colors.push_back( color_target );
				entry.pipeline_job->items.push_back( std::move( item ) );
				continue;
			}
			entry.blend_pipelines[ z ][ blend_mode ] = create_pipeline( pipeline_info );
			if ( !entry.blend_pipelines[ z ][ blend_mode ] )
			{
				FeLog() << "SDL: custom_shader: SDL_CreateGPUGraphicsPipeline failed for " << entry.source_path << std::endl;
				release_custom_shader( entry );
				return false;
			}
		}
	}

	if ( !async_pipeline && !image.shader && ( image.uses_mask_shader() || !image.stencils.empty() || uses_font_coverage( image ) ) && image.cutout_mode == 0 &&
		( image.blend_mode == FeBlend::Alpha || image.blend_mode == FeBlend::Premultiplied ) )
	{
		if ( !image.uses_mask_shader() )
		{
			const std::string name = get_shader_identifier( fragment_source_code, "fe_prepass" );
			fragment_source_code.replace( fragment_source_code.rfind( "void main()" ), 11, "void " + name + "()" );
			fragment_source_code += "\nvoid main() { " + name + "(); if (out_color.a < 0.5) discard; }\n";
			ShaderBlob blob = {};
			if ( !compile_shader_blob( entry.source_path + "|prepass", fragment_source_code, false, blob ) )
			{
				release_custom_shader( entry );
				return false;
			}
			fragment_info.code_size = blob.code.size();
			fragment_info.code = blob.code.data();
			fragment_info.entrypoint = blob.entrypoint;
			fragment_info.format = blob.format;
			entry.prepass_fragment_shader = SDL_CreateGPUShader( m_device, &fragment_info );
			if ( !entry.prepass_fragment_shader )
			{
				FeLog() << "SDL: failed to create stencil depth prepass shader: " << SDL_GetError() << std::endl;
				release_custom_shader( entry );
				return false;
			}
			pipeline_info.fragment_shader = entry.prepass_fragment_shader;
		}
		configure_pipeline_depth_state( pipeline_info, DepthPipelineWrite );
		color_target.blend_state = make_gpu_blend_state( FeBlend::None );
		color_target.blend_state.color_write_mask = 0;
		entry.mask_prepass_pipeline = create_pipeline( pipeline_info );
		if ( !entry.mask_prepass_pipeline )
		{
			FeLog() << "SDL: failed to create mask depth prepass pipeline" << std::endl;
			release_custom_shader( entry );
			return false;
		}
	}
	entry.vertex_uniforms = vertex_uniforms;
	entry.fragment_uniforms = fragment_uniforms;
	entry.fragment_samplers = fragment_samplers;
	entry.black_center_mask = 0;
	if ( image.custom_shader && !compositor_source && !has_custom_vertex &&
		!image.uses_mask_shader() && !image.cutout_mode && image.stencils.empty() &&
		fragment_samplers.size() == 1 && fragment_samplers.front().slot == 0 )
		entry.black_center_mask = fragment_blob.black_center_mask;
	entry.uses_current_texture = false;
	for ( const CustomSamplerBinding &sampler : fragment_samplers )
		if ( sampler.name == "texture" )
			entry.uses_current_texture = true;
	entry.has_custom_vertex = has_custom_vertex;
	entry.uses_cutout = image.cutout_mode != 0;
	entry.fast_current_texture_only = false;
	if ( async_pipeline )
	{
		const auto job = entry.pipeline_job;
		SDL_GPUDevice *device = m_device;
		FeResourceCache::get().submit( [job, device, fragment_source_id, shader_spec, compositor_flags,
			compositor_vertex_code, fragment_info, vertex_shader]()
		{
			try
			{
				do
				{
					std::string fragment_source_code;
					if ( !build_custom_fragment_shader( shader_spec, fragment_source_code, job->fragment_uniforms,
						job->fragment_samplers, compositor_flags ) ) break;
					add_stencil_shader( shader_spec.stencil_count, fragment_source_code, job->fragment_samplers, 0,
						shader_spec.stencil_sample_rate ? FeBlend::None : shader_spec.blend_mode );
					ShaderBlob fragment = {};
					if ( !compile_shader_blob( fragment_source_id, fragment_source_code, false, fragment ) ) break;
					SDL_GPUShaderCreateInfo fi = fragment_info;
					fi.num_samplers = static_cast<Uint32>( job->fragment_samplers.size() );
					fi.code_size = fragment.code.size();
					fi.code = fragment.code.data();
					fi.entrypoint = fragment.entrypoint;
					fi.format = fragment.format;
					job->fragment_shader = SDL_CreateGPUShader( device, &fi );
					if ( !job->fragment_shader ) break;
					SDL_GPUShader *vs = vertex_shader;
					if ( !compositor_vertex_code.empty() )
					{
						ShaderBlob vertex = {};
						if ( !compile_shader_blob( "__compositor_vertex_maps__", compositor_vertex_code, true, vertex ) ) break;
						SDL_GPUShaderCreateInfo vi = {};
						vi.code_size = vertex.code.size();
						vi.code = vertex.code.data();
						vi.entrypoint = vertex.entrypoint;
						vi.format = vertex.format;
						vi.stage = SDL_GPU_SHADERSTAGE_VERTEX;
						vi.num_uniform_buffers = 2;
						job->vertex_shader = SDL_CreateGPUShader( device, &vi );
						if ( !job->vertex_shader ) break;
						vs = job->vertex_shader;
					}
					for ( auto &item : job->items )
					{
						auto &info = item.entry.info;
						info.vertex_shader = vs;
						info.fragment_shader = job->fragment_shader;
						info.vertex_input_state.vertex_buffer_descriptions = item.entry.buffers.data();
						info.vertex_input_state.vertex_attributes = item.entry.attributes.data();
						info.target_info.color_target_descriptions = item.entry.colors.data();
						item.pipeline = SDL_CreateGPUGraphicsPipeline( device, &info );
					}
					job->success = true;
				} while ( false );
			}
			catch ( ... ) { job->success = false; }
			job->finished.set_value();
		} );
		entry.compiling = true;
	}
	else
		FeDebug() << "SDL: custom_shader: ready " << entry.source_path << std::endl;
	return true;
}

bool FeSdl3GpuContext::create_builtin_blend_shader_entry( int blend_mode, const FeRenderGeometry &image, CustomShaderEntry &entry )
{
	if ( image.cutout_mode != 0 )
		return create_custom_shader_entry( image, entry );
	const char *raw_source = FeBlend::get_default_shader_source( blend_mode );
	if ( !raw_source || !raw_source[0] )
		return false;

	std::string fragment_source_code;
	std::vector<CustomUniformBinding> fragment_uniforms;
	std::vector<CustomSamplerBinding> fragment_samplers;
	if ( !build_custom_fragment_shader_from_source(
		make_fragment_shader_spec( image ),
		entry.source_path,
		std::string( raw_source ),
		fragment_source_code,
		fragment_uniforms,
		fragment_samplers ) )
		return false;

	ShaderBlob fragment_blob = {};
	if ( !compile_shader_blob( entry.source_path, fragment_source_code, false, fragment_blob ) )
		return false;

	SDL_GPUShaderCreateInfo fragment_info = {};
	fragment_info.code_size = fragment_blob.code.size();
	fragment_info.code = fragment_blob.code.data();
	fragment_info.entrypoint = fragment_blob.entrypoint;
	fragment_info.format = fragment_blob.format;
	fragment_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
	fragment_info.num_uniform_buffers = 1;
	fragment_info.num_samplers = static_cast<Uint32>( fragment_samplers.size() );

	entry.fragment_shader = SDL_CreateGPUShader( m_device, &fragment_info );
	if ( !entry.fragment_shader )
	{
		FeLog() << "SDL: custom_shader: SDL_CreateGPUShader failed for " << entry.source_path << std::endl;
		return false;
	}

	SDL_GPUVertexBufferDescription vertex_buffer = {};
	vertex_buffer.slot = 0;
	vertex_buffer.pitch = sizeof( FeRenderVertex );
	vertex_buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
	vertex_buffer.instance_step_rate = 0;

	SDL_GPUVertexAttribute attributes[6] = {};
	attributes[0].location = 0;
	attributes[0].buffer_slot = 0;
	attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
	attributes[0].offset = offsetof( FeRenderVertex, x );
	attributes[1].location = 1;
	attributes[1].buffer_slot = 0;
	attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
	attributes[1].offset = offsetof( FeRenderVertex, u );
	attributes[2].location = 2;
	attributes[2].buffer_slot = 0;
	attributes[2].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
	attributes[2].offset = offsetof( FeRenderVertex, r );
	attributes[3].location = 3;
	attributes[3].buffer_slot = 0;
	attributes[3].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
	attributes[3].offset = offsetof( FeRenderVertex, u1 );
	attributes[4].location = 4;
	attributes[4].buffer_slot = 0;
	attributes[4].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
	attributes[4].offset = offsetof( FeRenderVertex, nx );
	attributes[5].location = 5;
	attributes[5].buffer_slot = 0;
	attributes[5].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[5].offset = offsetof( FeRenderVertex, tx );

	SDL_GPUColorTargetDescription color_target = {};
	color_target.format = m_swapchain_format;

	SDL_GPUGraphicsPipelineCreateInfo pipeline_info = {};
	pipeline_info.vertex_shader = m_custom_vertex_shader;
	pipeline_info.vertex_input_state.vertex_buffer_descriptions = &vertex_buffer;
	pipeline_info.vertex_input_state.num_vertex_buffers = 1;
	pipeline_info.vertex_input_state.vertex_attributes = attributes;
	pipeline_info.vertex_input_state.num_vertex_attributes = 6;
	pipeline_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	pipeline_info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
	pipeline_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
	pipeline_info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
	pipeline_info.rasterizer_state.enable_depth_clip = true;
	pipeline_info.multisample_state.sample_count = m_sample_count;
	pipeline_info.multisample_state.sample_mask = 0;
	pipeline_info.target_info.color_target_descriptions = &color_target;
	pipeline_info.target_info.num_color_targets = 1;
	pipeline_info.fragment_shader = entry.fragment_shader;

	for ( int z = 0; z < DepthPipelineCount; ++z )
	{
		configure_pipeline_depth_state( pipeline_info, z );
		for ( int mode = FeBlend::Alpha; mode <= FeBlend::None; ++mode )
		{
			color_target.blend_state = make_gpu_blend_state( mode );
			entry.blend_pipelines[ z ][ mode ] = create_pipeline( pipeline_info );
			if ( !entry.blend_pipelines[ z ][ mode ] )
			{
				FeLog() << "SDL: custom_shader: SDL_CreateGPUGraphicsPipeline failed for " << entry.source_path << std::endl;
				release_custom_shader( entry );
				return false;
			}
		}
	}

	entry.vertex_uniforms.clear();
	entry.fragment_uniforms = fragment_uniforms;
	entry.fragment_samplers = fragment_samplers;
	entry.uses_current_texture = true;
	entry.has_custom_vertex = false;
	FeDebug() << "SDL: custom_shader: ready " << entry.source_path << std::endl;
	return true;
}

bool FeSdl3GpuContext::create_pbr_custom_shader_entry( const FeRenderGeometry &image, PbrCustomShaderEntry &entry )
{
	entry.compiling = false;
	if ( !image.pbr_material.artwork_shader && image.stencils.empty() )
		return false;

	const FeShader *shader = image.pbr_material.artwork_shader;
	std::string raw_source;
	const std::string source_path = shader ? shader->get_fragment_source_path() : std::string();
	if ( !source_path.empty() )
	{
		if ( !read_file_content( source_path, raw_source ) )
		{
			FeLog() << "SDL: pbr_custom_shader: failed to read source " << source_path << std::endl;
			return false;
		}
	}
	else
	{
		raw_source = shader ? shader->get_fragment_source_code() : build_pbr_fragment_shader();
		if ( raw_source.empty() )
			return false;
	}

	std::string fragment_source_code;
	std::vector<CustomUniformBinding> fragment_uniforms;
	std::vector<CustomSamplerBinding> fragment_samplers;
	const std::string source_id =
		source_path.empty() ? entry.source_path : source_path;
	if ( shader && !build_pbr_custom_fragment_shader(
		image,
		source_id,
		raw_source,
		fragment_source_code,
		fragment_uniforms,
		fragment_samplers ) )
	{
		return false;
	}
	if ( !shader ) fragment_source_code = raw_source;
	add_stencil_shader( image.stencils.size(), fragment_source_code, fragment_samplers, FE_RENDER_PBR_TEXTURE_COUNT );

	ShaderBlob fragment_blob = {};
	if ( !compile_shader_blob( source_id, fragment_source_code, false, fragment_blob,
		shader && shader->background_loading() ? &entry.fragment_compile : nullptr,
		shader && shader->background_loading() ? &entry.compiling : nullptr ) )
		return false;

	SDL_GPUShaderCreateInfo fragment_info = {};
	fragment_info.code_size = fragment_blob.code.size();
	fragment_info.code = fragment_blob.code.data();
	fragment_info.entrypoint = fragment_blob.entrypoint;
	fragment_info.format = fragment_blob.format;
	fragment_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
	fragment_info.num_uniform_buffers = image.stencils.empty() ? 2 : 4;
	fragment_info.num_samplers =
		static_cast<Uint32>( FE_RENDER_PBR_TEXTURE_COUNT + fragment_samplers.size() );

	entry.fragment_shader = SDL_CreateGPUShader( m_device, &fragment_info );
	if ( !entry.fragment_shader )
	{
		FeLog() << "SDL: pbr_custom_shader: SDL_CreateGPUShader failed for " << entry.source_path << std::endl;
		return false;
	}

	SDL_GPUVertexBufferDescription vertex_buffers[2] = {};
	vertex_buffers[0].slot = 0;
	vertex_buffers[0].pitch = sizeof( FeRenderVertex );
	vertex_buffers[0].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
	vertex_buffers[0].instance_step_rate = 0;
	vertex_buffers[1].slot = 1;
	vertex_buffers[1].pitch = sizeof( PbrInstanceEntry );
	vertex_buffers[1].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
	vertex_buffers[1].instance_step_rate = 0;

	SDL_GPUVertexAttribute attributes[13] = {};
	attributes[0].location = 0;
	attributes[0].buffer_slot = 0;
	attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
	attributes[0].offset = offsetof( FeRenderVertex, x );
	attributes[1].location = 1;
	attributes[1].buffer_slot = 0;
	attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
	attributes[1].offset = offsetof( FeRenderVertex, u );
	attributes[2].location = 2;
	attributes[2].buffer_slot = 0;
	attributes[2].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
	attributes[2].offset = offsetof( FeRenderVertex, r );
	attributes[3].location = 3;
	attributes[3].buffer_slot = 0;
	attributes[3].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
	attributes[3].offset = offsetof( FeRenderVertex, u1 );
	attributes[4].location = 4;
	attributes[4].buffer_slot = 0;
	attributes[4].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
	attributes[4].offset = offsetof( FeRenderVertex, nx );
	attributes[5].location = 5;
	attributes[5].buffer_slot = 0;
	attributes[5].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[5].offset = offsetof( FeRenderVertex, tx );
	attributes[6].location = 6;
	attributes[6].buffer_slot = 1;
	attributes[6].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[6].offset = offsetof( PbrInstanceEntry, model ) + ( 0 * sizeof( float ) * 4 );
	attributes[7].location = 7;
	attributes[7].buffer_slot = 1;
	attributes[7].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[7].offset = offsetof( PbrInstanceEntry, model ) + ( 1 * sizeof( float ) * 4 );
	attributes[8].location = 8;
	attributes[8].buffer_slot = 1;
	attributes[8].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[8].offset = offsetof( PbrInstanceEntry, model ) + ( 2 * sizeof( float ) * 4 );
	attributes[9].location = 9;
	attributes[9].buffer_slot = 1;
	attributes[9].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[9].offset = offsetof( PbrInstanceEntry, model ) + ( 3 * sizeof( float ) * 4 );
	attributes[10].location = 10;
	attributes[10].buffer_slot = 1;
	attributes[10].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[10].offset = offsetof( PbrInstanceEntry, normal_matrix ) + ( 0 * sizeof( float ) * 4 );
	attributes[11].location = 11;
	attributes[11].buffer_slot = 1;
	attributes[11].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[11].offset = offsetof( PbrInstanceEntry, normal_matrix ) + ( 1 * sizeof( float ) * 4 );
	attributes[12].location = 12;
	attributes[12].buffer_slot = 1;
	attributes[12].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[12].offset = offsetof( PbrInstanceEntry, normal_matrix ) + ( 2 * sizeof( float ) * 4 );

	SDL_GPUColorTargetDescription color_target = {};
	color_target.format = m_swapchain_format;

	SDL_GPUGraphicsPipelineCreateInfo pipeline_info = {};
	pipeline_info.vertex_shader = m_pbr_vertex_shader;
	pipeline_info.fragment_shader = entry.fragment_shader;
	pipeline_info.vertex_input_state.vertex_buffer_descriptions = vertex_buffers;
	pipeline_info.vertex_input_state.num_vertex_buffers = 2;
	pipeline_info.vertex_input_state.vertex_attributes = attributes;
	pipeline_info.vertex_input_state.num_vertex_attributes = 13;
	pipeline_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	pipeline_info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
	pipeline_info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_CLOCKWISE;
	pipeline_info.rasterizer_state.enable_depth_clip = true;
	pipeline_info.multisample_state.sample_count = m_sample_count;
	pipeline_info.multisample_state.sample_mask = 0;
	pipeline_info.target_info.color_target_descriptions = &color_target;
	pipeline_info.target_info.num_color_targets = 1;

	for ( int depth_mode = 0; depth_mode < DepthPipelineCount; ++depth_mode )
	{
		configure_pipeline_depth_state( pipeline_info, depth_mode );
		for ( int blend_mode = 0; blend_mode < 2; ++blend_mode )
		{
			color_target.blend_state = make_gpu_blend_state( blend_mode == 1 ? FeBlend::Alpha : FeBlend::None );
			for ( int sided = 0; sided < 2; ++sided )
			{
				pipeline_info.rasterizer_state.cull_mode =
					sided ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK;
				entry.pbr_pipelines[depth_mode][blend_mode][sided] =
					create_pipeline( pipeline_info );
				if ( !entry.pbr_pipelines[depth_mode][blend_mode][sided] )
				{
					FeLog() << "SDL: pbr_custom_shader: SDL_CreateGPUGraphicsPipeline failed for " << entry.source_path << std::endl;
					release_pbr_custom_shader( entry );
					return false;
				}
			}
		}
	}

	if ( !image.stencils.empty() )
	{
		std::string source = build_pbr_prepass_fragment_shader();
		std::vector<CustomSamplerBinding> samplers( fragment_samplers.size() - image.stencils.size() * 2 );
		add_stencil_shader( image.stencils.size(), source, samplers, FE_RENDER_PBR_TEXTURE_COUNT );
		ShaderBlob blob = {};
		if ( !compile_shader_blob( entry.source_path + "|prepass", source, false, blob ) )
		{
			release_pbr_custom_shader( entry );
			return false;
		}
		fragment_info.code_size = blob.code.size();
		fragment_info.code = blob.code.data();
		fragment_info.entrypoint = blob.entrypoint;
		fragment_info.format = blob.format;
		entry.prepass_fragment_shader = SDL_CreateGPUShader( m_device, &fragment_info );
		if ( !entry.prepass_fragment_shader )
		{
			FeLog() << "SDL: failed to create stencil model depth prepass shader: " << SDL_GetError() << std::endl;
			release_pbr_custom_shader( entry );
			return false;
		}
		pipeline_info.fragment_shader = entry.prepass_fragment_shader;
		configure_pipeline_depth_state( pipeline_info, DepthPipelineWrite );
		color_target.blend_state = make_gpu_blend_state( FeBlend::None );
		color_target.blend_state.color_write_mask = 0;
		bool success = true;
		for ( int sided = 0; sided < 2; ++sided )
		{
			pipeline_info.rasterizer_state.cull_mode = sided ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK;
			entry.stencil_prepass_pipelines[sided] = create_pipeline( pipeline_info );
			success = success && entry.stencil_prepass_pipelines[sided] != nullptr;
		}
		if ( !success )
		{
			FeLog() << "SDL: failed to create stencil model depth prepass pipeline: " << SDL_GetError() << std::endl;
			release_pbr_custom_shader( entry );
			return false;
		}
	}
	entry.fragment_uniforms = fragment_uniforms;
	entry.fragment_samplers = fragment_samplers;
	FeDebug() << "SDL: pbr_custom_shader: ready " << entry.source_path << std::endl;
	return true;
}

namespace
{
	struct FragmentToken
	{
		std::string text;
		std::size_t begin;
		std::size_t end;
	};

	bool redirect_layer_discard( std::string &source, const std::string &flag )
	{
		static const std::regex tokens( R"(//[^\n]*|/\*[\s\S]*?\*/|[A-Za-z_][A-Za-z0-9_]*|[^\s])" );
		int depth = 0;
		bool main_pending = false, in_main = false;
		std::string result;
		std::size_t pos = 0;
		for ( std::sregex_iterator it( source.begin(), source.end(), tokens ), end; it != end; ++it )
		{
			std::string token = it->str();
			if ( token.compare( 0, 2, "//" ) == 0 || token.compare( 0, 2, "/*" ) == 0 ) continue;
			if ( depth == 0 && token == "main" ) main_pending = true;
			if ( token == "{" )
			{
				if ( depth == 0 ) { in_main = main_pending; main_pending = false; }
				++depth;
			}
			else if ( token == "}" )
			{
				--depth;
				if ( depth == 0 ) in_main = false;
			}
			else if ( token == "discard" )
			{
				if ( !in_main ) return false;
				std::sregex_iterator next = it;
				++next;
				if ( next == end || next->str() != ";" ) return false;
				std::size_t begin = static_cast<std::size_t>( it->position() );
				result.append( source, pos, begin - pos );
				result += "{ " + flag + " = true; return; }";
				pos = static_cast<std::size_t>( next->position() + next->length() );
				it = next;
			}
			else if ( depth == 0 && token == ";" ) main_pending = false;
		}
		result.append( source, pos, std::string::npos );
		source.swap( result );
		return true;
	}

	bool scope_compositor_fragment( std::string &source, const std::string &name,
		std::map<std::string, std::string> &symbols )
	{
		static const std::regex token_regex( R"(//[^\n]*|/\*[\s\S]*?\*/|0[xX][0-9A-Fa-f]+[uU]?|[0-9]+(?:\.[0-9]*)?(?:[eE][+-]?[0-9]+)?[fFuU]?|\.[0-9]+(?:[eE][+-]?[0-9]+)?[fF]?|[A-Za-z_][A-Za-z0-9_]*|[^\s])" );
		std::vector<FragmentToken> tokens;
		for ( std::sregex_iterator it( source.begin(), source.end(), token_regex ), end; it != end; ++it )
		{
			std::string token = it->str();
			if ( token.compare( 0, 2, "//" ) == 0 || token.compare( 0, 2, "/*" ) == 0 ) continue;
			if ( token == "#" || token == "struct" ) return false;
			std::size_t begin = static_cast<std::size_t>( it->position() );
			tokens.push_back( { token, begin, begin + token.size() } );
		}
		int braces = 0, parentheses = 0, brackets = 0;
		std::size_t declaration = 0;
		bool initializer = false, function = false;
		for ( std::size_t i = 0; i < tokens.size(); ++i )
		{
			const std::string &token = tokens[i].text;
			if ( token == "{" ) ++braces;
			else if ( token == "}" )
			{
				if ( --braces == 0 && function ) { declaration = i + 1; function = initializer = false; }
			}
			else if ( token == "(" )
			{
				if ( braces == 0 && parentheses == 0 && brackets == 0 && !initializer && i > declaration )
				{
					const std::string &symbol = tokens[i-1].text;
					symbols[symbol] = name + "_user_" + symbol;
					function = true;
				}
				++parentheses;
			}
			else if ( token == ")" ) --parentheses;
			else if ( token == "[" ) ++brackets;
			else if ( token == "]" ) --brackets;
			else if ( braces == 0 && parentheses == 0 && brackets == 0 )
			{
				if ( token == "=" && !function && !initializer && i > declaration )
				{
					const std::string &symbol = tokens[i-1].text;
					// Array declarations and aggregate initializers need a parser.
					if ( symbol == "]" ) return false;
					symbols[symbol] = name + "_user_" + symbol;
					initializer = true;
				}
				else if ( token == "," && !function ) return false;
				else if ( token == ";" )
				{
					if ( !function && !initializer && i > declaration )
					{
						const std::string &symbol = tokens[i-1].text;
						if ( symbol == "]" ) return false;
						symbols[symbol] = name + "_user_" + symbol;
					}
					declaration = i + 1; function = initializer = false;
				}
			}
		}
		if ( braces != 0 || parentheses != 0 || brackets != 0 || !symbols.count( "main" ) ) return false;
		std::string result;
		std::size_t pos = 0;
		for ( std::size_t i = 0; i < tokens.size(); ++i )
		{
			const FragmentToken &token = tokens[i];
			result.append( source, pos, token.begin - pos );
			std::map<std::string, std::string>::const_iterator found = symbols.find( token.text );
			result += found != symbols.end() && ( i == 0 || tokens[i-1].text != "." ) ? found->second : token.text;
			pos = token.end;
		}
		result.append( source, pos, std::string::npos );
		source.swap( result );
		return true;
	}
}

FeSdl3GpuContext::FragmentShaderSpec FeSdl3GpuContext::make_fragment_shader_spec(
	const FeRenderGeometry &image, const FeRenderGeometry *compositor_source )
{
	FragmentShaderSpec spec;
	spec.masked = image.uses_mask_shader();
	spec.custom_shader = image.custom_shader;
	spec.font_coverage = uses_font_coverage( image );
	spec.mask_mesh = can_build_mask_mesh( image );
	spec.blend_mode = image.blend_mode;
	spec.cutout_mode = image.cutout_mode;
	spec.stencil_count = image.stencils.size();
	spec.stencil_sample_rate = image.zbuffer;
	if ( image.shader )
	{
		spec.image.custom = true;
		spec.image.path = image.shader->get_fragment_source_path();
		if ( spec.image.path.empty() ) spec.image.code = image.shader->get_fragment_source_code();
	}
	spec.composited = compositor_source != nullptr;
	if ( compositor_source && compositor_source->shader )
	{
		spec.compositor.custom = true;
		spec.compositor.path = compositor_source->shader->get_fragment_source_path();
		if ( spec.compositor.path.empty() ) spec.compositor.code = compositor_source->shader->get_fragment_source_code();
	}
	return spec;
}

bool FeSdl3GpuContext::read_fragment_shader_source( const FragmentShaderSource &source, std::string &raw_source )
{
	if ( !source.path.empty() )
	{
		if ( !read_file_content( source.path, raw_source ) )
		{
			FeLog() << "SDL: custom_shader: failed to read source " << source.path << std::endl;
			return false;
		}
	}
	else raw_source = source.code;
	return !raw_source.empty();
}

bool FeSdl3GpuContext::build_compositor_source_shader( const FragmentShaderSource &source,
	const std::string &texture_function, const std::string &name, std::string &code,
	std::vector<CustomUniformBinding> &uniforms, std::vector<CustomSamplerBinding> &samplers )
{
	std::string raw_source;
	if ( !source.custom || !read_fragment_shader_source( source, raw_source ) ) return false;
	if ( raw_source.find( name ) != std::string::npos ) return false;

	std::vector<ParsedCustomVarying> varyings;
	std::vector<ParsedCustomUniform> parsed;
	std::string body, stripped;
	if ( !parse_custom_varyings( raw_source, varyings, stripped ) || !varyings.empty() ||
		!parse_custom_uniforms( stripped, parsed, body ) ) return false;

	std::ostringstream declarations;
	std::map<std::string, std::string> symbols;
	for ( const ParsedCustomUniform &uniform : parsed )
	{
		std::string symbol = name + "_uniform_" + uniform.name;
		symbols[uniform.name] = symbol;
		if ( uniform.sampler )
		{
			CustomSamplerBinding binding;
			binding.name = uniform.name;
			binding.slot = static_cast<int>( samplers.size() );
			binding.compositor_source = true;
			samplers.push_back( binding );
			symbols[uniform.name] = "external_texture" + std::to_string( binding.slot );
		}
		else
		{
			if ( static_cast<int>( uniforms.size() ) >= FE_MAX_CUSTOM_SHADER_UNIFORMS ) return false;
			CustomUniformBinding binding;
			binding.name = uniform.name;
			binding.type = uniform.type;
			binding.default_value = uniform.default_value;
			binding.slot = static_cast<int>( uniforms.size() );
			binding.components = ( uniform.type == "float" || uniform.type == "int" || uniform.type == "bool" ) ? 1 :
				( uniform.type == "vec2" ? 2 : uniform.type == "vec3" ? 3 : 4 );
			binding.compositor_source = true;
			uniforms.push_back( binding );
			declarations << uniform.type << " " << symbol << " = " <<
				build_custom_uniform_value( uniform.type, binding.slot, binding.components, uniform.default_value ) << ";\n";
		}
	}
	// The same legacy fragment inputs as the builtin vertex shader.
	std::vector<ShaderReplacement> replacements;
	add_legacy_texcoords( replacements, name + "_coord[", "]" );
	replace_shader_text( body, replacements );
	symbols["gl_Color"] = name + "_color";
	symbols["gl_FragColor"] = name + "_result";
	symbols["texture2D"] = texture_function;
	// Redirect only a discard in main, then namespace the source program.
	if ( !redirect_layer_discard( body, name + "_discarded" ) ||
		!scope_compositor_fragment( body, name, symbols ) ) return false;
	std::ostringstream fragment;
	fragment << "\nvec4 " << name << "_coord[8];\nvec4 " << name << "_color, " << name << "_result;\nbool " << name << "_discarded;\n"
		<< declarations.str() << body << "\nvec4 " << name << "_evaluate(vec2 uv, vec4 color)\n{\n"
		<< "\t" << name << "_coord[0] = vec4(uv, 0.0, 1.0);\n"
		<< "\tfor (int i = 1; i < 8; ++i) " << name << "_coord[i] = vec4(0.0);\n"
		<< "\t" << name << "_color = color;\n\t" << name << "_result = vec4(0.0);\n\t" << name << "_discarded = false;\n\t"
		<< name << "_user_main();\n\treturn " << name << "_discarded ? vec4(0.0) : " << name << "_result;\n}\n";
	code = fragment.str();
	return true;
}

bool FeSdl3GpuContext::build_custom_fragment_shader_from_source(
	const FragmentShaderSpec &spec,
	const std::string &source_id,
	const std::string &raw_source,
	std::string &source_code,
	std::vector<CustomUniformBinding> &uniforms,
	std::vector<CustomSamplerBinding> &samplers, int compositor_flags )
{
	std::vector<ParsedCustomVarying> parsed_varyings;
	std::string varying_stripped_source;
	if ( !parse_custom_varyings( raw_source, parsed_varyings, varying_stripped_source ) )
		return false;

	std::vector<ParsedCustomUniform> parsed_uniforms;
	std::string stripped_source;
	if ( !parse_custom_uniforms( varying_stripped_source, parsed_uniforms, stripped_source ) )
		return false;

	uniforms.clear();
	samplers.clear();

	for ( const ParsedCustomUniform &uniform : parsed_uniforms )
	{
		if ( uniform.sampler )
		{
			CustomSamplerBinding binding = {};
			binding.name = uniform.name;
			binding.slot = static_cast<int>( samplers.size() );
			binding.current_texture = false;
			binding.image = nullptr;
			samplers.push_back( binding );
			continue;
		}

		if ( static_cast<int>( uniforms.size() ) >= FE_MAX_CUSTOM_SHADER_UNIFORMS )
		{
			FeLog() << "SDL: custom_shader: too many numeric uniforms in " << source_id << std::endl;
			return false;
		}

		CustomUniformBinding binding = {};
		binding.name = uniform.name;
		binding.type = uniform.type;
		binding.default_value = uniform.default_value;
		binding.slot = static_cast<int>( uniforms.size() );
		binding.components =
			( uniform.type == "float" || uniform.type == "int" || uniform.type == "bool" ) ? 1 :
			( uniform.type == "vec2" ) ? 2 :
			( uniform.type == "vec3" ) ? 3 : 4;
		uniforms.push_back( binding );
	}

	const std::string texture_function = get_shader_identifier( raw_source, "fe_texture2D" );
	const std::string coverage_name = get_shader_identifier( raw_source, "fe_coverage" );
	if ( spec.composited && !redirect_layer_discard( stripped_source, coverage_name + "_discarded" ) )
		return false;
	std::string compositor_code, compositor_name;
	if ( spec.compositor.custom )
	{
		compositor_name = get_shader_identifier( raw_source, "fe_compositor_source" );
		if ( !build_compositor_source_shader( spec.compositor, texture_function, compositor_name,
			compositor_code, uniforms, samplers ) ) return false;
	}
	const int coverage_slot = static_cast<int>( samplers.size() );
	if ( spec.cutout_mode != 0 )
	{
		for ( int i = 1; i <= ( ( compositor_flags & CompositorSeparateOverlayMask ) ? 6 : ( compositor_flags & CompositorHasOverlay ) ? 5 : 4 ); ++i )
		{
			CustomSamplerBinding binding;
			binding.name = coverage_name + "_texture" + std::to_string( i );
			binding.slot = static_cast<int>( samplers.size() );
			binding.coverage_texture = i;
			samplers.push_back( binding );
		}
	}
	stripped_source = std::regex_replace( stripped_source, std::regex( "\\btexture2D\\s*\\(" ), texture_function + "(" );
	const std::string mask_name = get_shader_identifier( raw_source, "fe_mask" );
	std::string color_name = spec.masked && !spec.custom_shader ? mask_name + "_color" : "frag_color";
	std::vector<ShaderReplacement> replacements{ { "gl_Color", color_name }, { "gl_FragColor", "out_color" } };
	if ( spec.masked && !spec.custom_shader ) replacements.push_back( { "frag_color", color_name } );
	add_legacy_texcoords( replacements, "frag_texcoord" );
	replace_shader_text( stripped_source, replacements );

	std::ostringstream shader;
	shader << "#version 450\n\n";
	shader << "layout(location = 0) in vec4 frag_texcoord0;\n";
	shader << "layout(location = 1) in vec4 frag_color;\n";
	shader << "layout(location = 2) in vec4 frag_texcoord1;\n";
	shader << "layout(location = 3) in vec4 frag_texcoord2;\n";
	shader << "layout(location = 4) in vec4 frag_texcoord3;\n";
	shader << "layout(location = 5) in vec4 frag_texcoord4;\n";
	shader << "layout(location = 6) in vec4 frag_texcoord5;\n";
	shader << "layout(location = 7) in vec4 frag_texcoord6;\n";
	shader << "layout(location = 8) in vec4 frag_texcoord7;\n";
	if ( ( compositor_flags & CompositorVertexMapping ) != 0 )
		shader << "layout(location = 9) in vec4 fe_compositor_uv0;\nlayout(location = 10) in vec4 fe_compositor_uv1;\n";
	for ( std::size_t i = 0; i < parsed_varyings.size(); ++i )
		shader << "layout(location = " << ( ( spec.masked ? 12 : 9 ) + i ) << ") in " << parsed_varyings[ i ].type << " " << parsed_varyings[ i ].name << ";\n";
	shader << "layout(location = 0) out vec4 out_color;\n";
	for ( const CustomSamplerBinding &sampler : samplers )
	{
		if ( sampler.current_texture )
			shader << "layout(set = 2, binding = " << sampler.slot << ") uniform sampler2D image_texture" << sampler.slot << ";\n";
		else
			shader << "layout(set = 2, binding = " << sampler.slot << ") uniform sampler2D external_texture" << sampler.slot << ";\n";
	}
	shader << "layout(set = 3, binding = 0, std140) uniform CustomFragmentUniforms\n";
	shader << "{\n\tvec4 values[" << FE_MAX_CUSTOM_SHADER_UNIFORMS << "];\n";
	shader << "\tvec4 supplied[" << FE_MAX_CUSTOM_SHADER_UNIFORMS / 4 << "];\n} custom_ubo;\n\n";
	if ( spec.font_coverage )
	{
		shader << "vec4 " << texture_function << "( sampler2D sampler_value, vec2 uv )\n{\n\treturn vec4( 1.0, 1.0, 1.0, texture( sampler_value, uv ).r );\n}\n\n";
		shader << "vec4 " << texture_function << "( sampler2D sampler_value, vec2 uv, float bias )\n{\n\treturn vec4( 1.0, 1.0, 1.0, texture( sampler_value, uv, bias ).r );\n}\n\n";
	}
	else
	{
		shader << "vec4 " << texture_function << "( sampler2D sampler_value, vec2 uv )\n{\n\treturn texture( sampler_value, uv );\n}\n\n";
		shader << "vec4 " << texture_function << "( sampler2D sampler_value, vec2 uv, float bias )\n{\n\treturn texture( sampler_value, uv, bias );\n}\n\n";
	}

	shader << compositor_code;
	for ( const CustomSamplerBinding &sampler : samplers )
	{
		if ( sampler.compositor_source ) continue;
		if ( sampler.current_texture )
			shader << "#define " << sampler.name << " image_texture" << sampler.slot << "\n";
		else
			shader << "#define " << sampler.name << " external_texture" << sampler.slot << "\n";
	}

	for ( const CustomUniformBinding &uniform : uniforms )
		if ( !uniform.compositor_source )
			shader << uniform.type << " " << uniform.name << " = " <<
				build_custom_uniform_value( uniform.type, uniform.slot, uniform.components, uniform.default_value ) << ";\n";

	if ( spec.masked )
	{
		CustomSamplerBinding binding;
		binding.name = mask_name + "_texture";
		binding.slot = static_cast<int>( samplers.size() );
		binding.mask_texture = true;
		samplers.push_back( binding );
		std::string mask_source = build_mask_fragment_shader( mask_name, binding.slot, spec.mask_mesh );
		replace_shader_text( mask_source, { { "texture(", texture_function + "(" } } );
		shader << mask_source;
		if ( !spec.custom_shader ) shader << "vec4 " << mask_name << "_color;\n";
		shader << "#define main " << mask_name << "_main\n";
	}
	shader << "\n" << stripped_source;
	if ( spec.masked )
	{
		const std::string coverage = mask_name + "_value";
		shader << "\n#undef main\nvoid main()\n{\n";
		if ( spec.cutout_mode != 0 )
		{
			shader << "\tif (" << mask_name << "_coord.z != 0.0) { out_color = vec4(0.0, 0.0, 0.0, frag_color.a); return; }\n";
			if ( !spec.custom_shader ) shader << "\t" << mask_name << "_color = frag_color;\n";
			shader << "\t" << mask_name << "_main();\n}\n";
		}
		else
		{
			shader << "\tfloat " << coverage << " = " << mask_name << "_coverage();\n"
				<< "\tif (" << coverage << " <= 0.0) discard;\n";
			shader << "\tif (" << mask_name << "_coord.z != 0.0) {\n"
				<< "\t\tout_color = vec4(0.0, 0.0, 0.0, frag_color.a * " << coverage << ");\n"
				<< "\t\tif (" << mask_name << "_ubo.config.w == 2.0) out_color = mix(vec4(0.5, 0.5, 0.5, 1.0), out_color, out_color.a);\n"
				<< "\t\tif (" << mask_name << "_ubo.config.w < 0.0 && out_color.a < 0.5) discard;\n\t\treturn;\n\t}\n";
			if ( !spec.custom_shader )
				shader << "\t" << mask_name << "_color = frag_color;\n\t" << mask_name << "_color.a *= " << coverage << ";\n";
			shader << "\t" << mask_name << "_main();\n";
			if ( spec.custom_shader )
				shader << "\tif (" << mask_name << "_ubo.config.w == 2.0) out_color = mix(vec4(0.5, 0.5, 0.5, 1.0), out_color, " << coverage << ");\n"
					<< "\telse { out_color.a *= " << coverage << ";\n\tif (" << mask_name << "_ubo.config.w == 1.0) out_color.rgb *= " << coverage << "; }\n";
			else
				shader << "\tif (" << mask_name << "_ubo.config.w < 0.0 && out_color.a < 0.5) discard;\n";
			shader << "}\n";
		}
	}
	source_code = spec.cutout_mode != 0
		? add_alpha_coverage_shader( shader.str(), coverage_name, coverage_slot, spec.masked, spec.cutout_mode, compositor_flags, compositor_name ) : shader.str();
	return true;
}

bool FeSdl3GpuContext::build_custom_fragment_shader(
	const FragmentShaderSpec &spec,
	std::string &source_code,
	std::vector<CustomUniformBinding> &uniforms,
	std::vector<CustomSamplerBinding> &samplers, int compositor_flags )
{
	uniforms.clear();
	samplers.clear();

	if ( !spec.image.custom )
	{
		if ( !spec.masked && spec.cutout_mode == 0 && spec.stencil_count == 0 && !spec.font_coverage ) return false;
		const char *raw_source = FeBlend::get_default_shader_source( spec.blend_mode );
		if ( !raw_source ) raw_source = FeBlend::get_default_shader_source( FeBlend::Alpha );
		return build_custom_fragment_shader_from_source( spec, "image-mask", raw_source, source_code, uniforms, samplers, compositor_flags );
	}

	std::string raw_source;
	if ( !read_fragment_shader_source( spec.image, raw_source ) ) return false;
	const std::string &source_path = spec.image.path;
	return build_custom_fragment_shader_from_source(
		spec,
		source_path.empty() ? std::string( "memory-fragment" ) : source_path,
		raw_source,
		source_code,
		uniforms,
		samplers, compositor_flags );
}

bool FeSdl3GpuContext::build_pbr_custom_fragment_shader(
	const FeRenderGeometry &image,
	const std::string &source_id,
	const std::string &raw_source,
	std::string &source_code,
	std::vector<CustomUniformBinding> &uniforms,
	std::vector<CustomSamplerBinding> &samplers )
{
	const FeShader *shader = image.pbr_material.artwork_shader;
	if ( !shader )
		return false;

	std::vector<ParsedCustomVarying> parsed_varyings;
	std::string varying_stripped_source;
	if ( !parse_custom_varyings( raw_source, parsed_varyings, varying_stripped_source ) )
		return false;

	if ( !parsed_varyings.empty() )
	{
		FeLog() << "SDL: pbr_custom_shader: varying declarations are not supported in " << source_id << std::endl;
		return false;
	}

	std::vector<ParsedCustomUniform> parsed_uniforms;
	std::string stripped_source;
	if ( !parse_custom_uniforms( varying_stripped_source, parsed_uniforms, stripped_source ) )
		return false;

	uniforms.clear();
	samplers.clear();

	for ( const ParsedCustomUniform &uniform : parsed_uniforms )
	{
		if ( uniform.sampler )
		{
			CustomSamplerBinding binding = {};
			binding.name = uniform.name;
			binding.slot = FE_RENDER_PBR_TEXTURE_COUNT + static_cast<int>( samplers.size() );
			binding.current_texture = false;
			binding.image = nullptr;
			samplers.push_back( binding );
			continue;
		}

		if ( static_cast<int>( uniforms.size() ) >= FE_MAX_CUSTOM_SHADER_UNIFORMS )
		{
			FeLog() << "SDL: pbr_custom_shader: too many numeric uniforms in " << source_id << std::endl;
			return false;
		}

		CustomUniformBinding binding = {};
		binding.name = uniform.name;
		binding.type = uniform.type;
		binding.default_value = uniform.default_value;
		binding.slot = static_cast<int>( uniforms.size() );
		binding.components =
			( uniform.type == "float" || uniform.type == "int" || uniform.type == "bool" ) ? 1 :
			( uniform.type == "vec2" ) ? 2 :
			( uniform.type == "vec3" ) ? 3 : 4;
		uniforms.push_back( binding );
	}

	const std::string texture_function = get_shader_identifier( raw_source, "fe_texture2D" );
	stripped_source = std::regex_replace( stripped_source, std::regex( "\\btexture2D\\s*\\(" ), texture_function + "(" );
	std::vector<ShaderReplacement> replacements{ { "gl_Color", "fe_frag_color" }, { "gl_FragColor", "fe_artwork_out_color" } };
	add_legacy_texcoords( replacements, "fe_frag_texcoord" );
	replace_shader_text( stripped_source, replacements );

	const std::string renamed_source = std::regex_replace(
		stripped_source,
		std::regex( "\\bvoid\\s+main\\s*\\(" ),
		"void fe_artwork_main(",
		std::regex_constants::format_first_only );
	if ( renamed_source == stripped_source )
	{
		FeLog() << "SDL: pbr_custom_shader: missing main() in " << source_id << std::endl;
		return false;
	}

	std::ostringstream sampler_code;
	for ( const CustomSamplerBinding &sampler : samplers )
	{
		sampler_code
			<< "layout(set = 2, binding = " << sampler.slot << ") uniform sampler2D artwork_shader_texture"
			<< sampler.slot << ";\n";
	}

	std::ostringstream macro_code;
	for ( const CustomSamplerBinding &sampler : samplers )
		macro_code << "#define " << sampler.name << " artwork_shader_texture" << sampler.slot << "\n";
	for ( const CustomUniformBinding &uniform : uniforms )
		macro_code << uniform.type << " " << uniform.name << " = " <<
			build_custom_uniform_value( uniform.type, uniform.slot, uniform.components, uniform.default_value ) << ";\n";

	std::ostringstream undef_code;
	for ( const CustomSamplerBinding &sampler : samplers )
		undef_code << "#undef " << sampler.name << "\n";
	for ( const CustomUniformBinding &uniform : uniforms )
		undef_code << "#undef " << uniform.name << "\n";

	std::ostringstream helper_code;
	helper_code
		<< sampler_code.str()
		<< "layout(set = 3, binding = 1, std140) uniform CustomFragmentUniforms\n"
		<< "{\n"
		<< "\tvec4 values[" << FE_MAX_CUSTOM_SHADER_UNIFORMS << "];\n"
		<< "\tvec4 supplied[" << FE_MAX_CUSTOM_SHADER_UNIFORMS / 4 << "];\n"
		<< "} custom_ubo;\n"
		<< "vec2 artwork_uv;\n"
		<< "vec2 material_uv0;\n"
		<< "vec2 material_uv1;\n"
		<< "vec2 artwork_size;\n"
		<< "vec4 fe_frag_texcoord0;\n"
		<< "vec4 fe_frag_texcoord1;\n"
		<< "vec4 fe_frag_texcoord2;\n"
		<< "vec4 fe_frag_texcoord3;\n"
		<< "vec4 fe_frag_texcoord4;\n"
		<< "vec4 fe_frag_texcoord5;\n"
		<< "vec4 fe_frag_texcoord6;\n"
		<< "vec4 fe_frag_texcoord7;\n"
		<< "vec4 fe_frag_color;\n"
		<< "float fit_alpha;\n"
		<< "vec4 fe_artwork_out_color;\n"
		<< "vec4 " << texture_function << "( sampler2D sampler_value, vec2 uv )\n"
		<< "{\n"
		<< "\treturn texture( sampler_value, uv );\n"
		<< "}\n"
		<< "vec4 " << texture_function << "( sampler2D sampler_value, vec2 uv, float bias )\n"
		<< "{\n"
		<< "\treturn texture( sampler_value, uv, bias );\n"
		<< "}\n"
		<< "vec4 fe_sample_artwork()\n"
		<< "{\n"
		<< "\treturn texture( base_color_texture, artwork_uv ) * fit_alpha;\n"
		<< "}\n"
		<< "void fe_artwork_main();\n"
		<< "vec4 fe_run_artwork_shader( vec2 uv, float current_fit_alpha )\n"
		<< "{\n"
		<< "\tartwork_uv = uv;\n"
		<< "\tmaterial_uv0 = frag_uv0;\n"
		<< "\tmaterial_uv1 = frag_uv1;\n"
		<< "\tartwork_size = vec2( textureSize( base_color_texture, 0 ) );\n"
		<< "\tfe_frag_texcoord0 = vec4( artwork_uv, 0.0, 0.0 );\n"
		<< "\tfe_frag_texcoord1 = vec4( material_uv0, 0.0, 0.0 );\n"
		<< "\tfe_frag_texcoord2 = vec4( material_uv1, 0.0, 0.0 );\n"
		<< "\tfe_frag_texcoord3 = vec4( 0.0 );\n"
		<< "\tfe_frag_texcoord4 = vec4( 0.0 );\n"
		<< "\tfe_frag_texcoord5 = vec4( 0.0 );\n"
		<< "\tfe_frag_texcoord6 = vec4( 0.0 );\n"
		<< "\tfe_frag_texcoord7 = vec4( 0.0 );\n"
		<< "\tfe_frag_color = vec4( 1.0 );\n"
		<< "\tfit_alpha = current_fit_alpha;\n"
		<< "\tfe_artwork_out_color = " << texture_function << "( base_color_texture, artwork_uv );\n"
		<< "\tfe_artwork_main();\n"
		<< "\treturn fe_artwork_out_color * current_fit_alpha;\n"
		<< "}\n";

	const std::string user_shader_code =
		macro_code.str() +
		renamed_source + "\n" +
		undef_code.str();

	const std::string sample_base_color_block =
		"vec4 sample_base_color()\n"
		"{\n"
		"\tfloat fit_alpha = 1.0;\n"
		"\tvec2 uv = transform_uv( select_uv( pbr.transforms_texcoord_fit[0].x ), 0, fit_alpha );\n"
		"\tvec4 base_sample_color = texture( base_color_texture, uv );\n"
		"\tbase_sample_color *= fit_alpha;\n"
		"\treturn base_sample_color;\n"
		"}\n";
	const std::string sample_emissive_block =
		"vec3 sample_emissive()\n"
		"{\n"
		"\tfloat fit_alpha = 1.0;\n"
		"\tvec2 uv = transform_uv( select_uv( pbr.transforms_texcoord_fit[4].x ), 4, fit_alpha );\n"
		"\treturn texture( emissive_texture, uv ).rgb * fit_alpha;\n"
		"}\n";
	const std::string custom_sample_base_color_block =
		"vec4 sample_base_color()\n"
		"{\n"
		"\tfloat fit_alpha = 1.0;\n"
		"\tvec2 uv = transform_uv( select_uv( pbr.transforms_texcoord_fit[0].x ), 0, fit_alpha );\n"
		"\treturn fe_run_artwork_shader( uv, fit_alpha );\n"
		"}\n";
	const std::string custom_sample_emissive_block =
		"vec3 sample_emissive()\n"
		"{\n"
		"\tfloat fit_alpha = 1.0;\n"
		"\tvec2 uv = transform_uv( select_uv( pbr.transforms_texcoord_fit[4].x ), 4, fit_alpha );\n"
		"\tif ( pbr.artwork_control.x > 0.5 )\n"
		"\t\treturn fe_run_artwork_shader( uv, fit_alpha ).rgb;\n"
		"\treturn texture( emissive_texture, uv ).rgb * fit_alpha;\n"
		"}\n";

	source_code = build_pbr_fragment_shader();
	const std::string helper_insert_needle =
		"const float PI = 3.14159265358979323846;\n";
	const std::size_t helper_insert_pos = source_code.find( helper_insert_needle );
	if ( helper_insert_pos == std::string::npos )
	{
		FeLog() << "SDL: pbr_custom_shader: failed to inject helpers in " << source_id << std::endl;
		return false;
	}
	source_code.insert( helper_insert_pos, helper_code.str() );
	source_code.insert( helper_insert_pos + helper_code.str().size(), user_shader_code );

	const std::size_t base_color_pos = source_code.find( sample_base_color_block );
	if ( base_color_pos == std::string::npos )
	{
		FeLog() << "SDL: pbr_custom_shader: failed to patch sample_base_color in " << source_id << std::endl;
		return false;
	}
	source_code.replace(
		base_color_pos,
		sample_base_color_block.size(),
		custom_sample_base_color_block );

	const std::size_t emissive_pos = source_code.find( sample_emissive_block );
	if ( emissive_pos == std::string::npos )
	{
		FeLog() << "SDL: pbr_custom_shader: failed to patch sample_emissive in " << source_id << std::endl;
		return false;
	}
	source_code.replace(
		emissive_pos,
		sample_emissive_block.size(),
		custom_sample_emissive_block );

	return true;
}

bool FeSdl3GpuContext::build_custom_vertex_shader(
	const FeRenderGeometry &image,
	std::string &source_code,
	std::vector<CustomUniformBinding> &uniforms )
{
	uniforms.clear();

	if ( !image.shader )
		return false;

	std::string raw_source;
	const std::string &source_path = image.shader->get_vertex_source_path();
	if ( !source_path.empty() )
	{
		if ( !read_file_content( source_path, raw_source ) )
		{
			FeLog() << "SDL: custom_shader: failed to read source " << source_path << std::endl;
			return false;
		}
	}
	else
	{
		raw_source = image.shader->get_vertex_source_code();
		if ( raw_source.empty() )
			return false;
	}

	std::vector<ParsedCustomUniform> parsed_uniforms;
	std::string varying_stripped_source;
	std::vector<ParsedCustomVarying> parsed_varyings;
	if ( !parse_custom_varyings( raw_source, parsed_varyings, varying_stripped_source ) )
		return false;

	std::string stripped_source;
	if ( !parse_custom_uniforms( varying_stripped_source, parsed_uniforms, stripped_source ) )
		return false;

	for ( const ParsedCustomUniform &uniform : parsed_uniforms )
	{
		if ( uniform.sampler )
		{
			FeLog() << "SDL: custom_shader: samplers are not supported in custom vertex shaders " << source_path << std::endl;
			return false;
		}

		if ( static_cast<int>( uniforms.size() ) >= FE_MAX_CUSTOM_SHADER_UNIFORMS )
		{
			FeLog() << "SDL: custom_shader: too many numeric uniforms in " << source_path << std::endl;
			return false;
		}

		CustomUniformBinding binding = {};
		binding.name = uniform.name;
		binding.type = uniform.type;
		binding.default_value = uniform.default_value;
		binding.slot = static_cast<int>( uniforms.size() );
		binding.components =
			( uniform.type == "float" || uniform.type == "int" || uniform.type == "bool" ) ? 1 :
			( uniform.type == "vec2" ) ? 2 :
			( uniform.type == "vec3" ) ? 3 : 4;
		uniforms.push_back( binding );
	}

	const bool uses_vertex_id = stripped_source.find( "gl_VertexID" ) != std::string::npos;
	std::vector<ShaderReplacement> replacements
	{
		{ "gl_VertexID", "fe_vertex_id()" },
		{ "gl_ModelViewProjectionMatrix", "custom_ubo.projection" },
		{ "gl_Vertex", "fe_vertex" },
		{ "gl_MultiTexCoord0", "vec4(in_texcoord, 0.0, 1.0)" },
		{ "gl_Color", "in_color" },
		{ "gl_FrontColor", "out_color" },
		{ "gl_TextureMatrix[0]", "mat4(1.0)" }
	};
	add_legacy_texcoords( replacements, "out_texcoord" );
	replace_shader_text( stripped_source, replacements );

	std::ostringstream shader;
	shader << "#version 450\n\n";
	shader << "layout(location = 0) in vec3 in_position;\n";
	shader << "layout(location = 1) in vec2 in_texcoord;\n";
	shader << "layout(location = 2) in vec4 in_color;\n";
	shader << "layout(location = 0) out vec4 out_texcoord0;\n";
	shader << "layout(location = 1) out vec4 out_color;\n";
	shader << "layout(location = 2) out vec4 out_texcoord1;\n";
	shader << "layout(location = 3) out vec4 out_texcoord2;\n";
	shader << "layout(location = 4) out vec4 out_texcoord3;\n";
	shader << "layout(location = 5) out vec4 out_texcoord4;\n";
	shader << "layout(location = 6) out vec4 out_texcoord5;\n";
	shader << "layout(location = 7) out vec4 out_texcoord6;\n";
	shader << "layout(location = 8) out vec4 out_texcoord7;\n";
	for ( std::size_t i = 0; i < parsed_varyings.size(); ++i )
		shader << "layout(location = " << ( ( image.uses_mask_shader() ? 12 : 9 ) + i ) << ") out " << parsed_varyings[ i ].type << " " << parsed_varyings[ i ].name << ";\n";
	shader << "layout(set = 1, binding = 0, std140) uniform CustomVertexUniforms\n";
	shader << "{\n";
	shader << "\tmat4 projection;\n";
	shader << "\tfloat viewport_width;\n";
	shader << "\tfloat viewport_height;\n";
	shader << "\tfloat plane_distance;\n";
	shader << "\tuint vertex_offset;\n";
	shader << "\tvec4 values[" << FE_MAX_CUSTOM_SHADER_UNIFORMS << "];\n";
	shader << "\tvec4 supplied[" << FE_MAX_CUSTOM_SHADER_UNIFORMS / 4 << "];\n";
	shader << "\tvec4 letterbox_size;\n";
	shader << "} custom_ubo;\n\n";
	int image_size_slot = -1;
	for ( const CustomUniformBinding &uniform : uniforms )
	{
		if ( uniform.name == "image_size" && uniform.default_value.empty() ) image_size_slot = uniform.slot;
		shader << uniform.type << " " << uniform.name << " = " <<
			build_custom_uniform_value( uniform.type, uniform.slot, uniform.components, uniform.default_value ) << ";\n";
	}
	shader << "#define fe_vertex vec4(in_position, 1.0)\n";
	if ( uses_vertex_id )
	{
		// Reconstruct the original strip index after expansion to triangles.
		shader << "int fe_vertex_id()\n{\n";
		shader << "\tint index = gl_VertexIndex - int(custom_ubo.vertex_offset);\n";
		shader << "\tint triangle = index / 3;\n\tint corner = index % 3;\n";
		shader << "\treturn triangle + ((triangle % 2 != 0 && corner < 2) ? 1 - corner : corner);\n}\n";
	}
	shader << "\n" << stripped_source;

	source_code = image.uses_mask_shader() ? add_mask_vertex_shader( shader.str(), true, image_size_slot ) : shader.str();
	return true;
}

void FeSdl3GpuContext::build_custom_uniform_data(
	const FeRenderGeometry &image,
	const std::vector<CustomUniformBinding> &uniforms,
	std::vector<float> &data,
	const FeShader *shader, const FeRenderGeometry *compositor_source ) const
{
	data.assign( FE_MAX_CUSTOM_SHADER_UNIFORMS * 5, 0.0f );

	float image_width = 0.0f;
	float image_height = 0.0f;
	get_geometry_size( image, image_width, image_height );
	float source_width = 0.0f, source_height = 0.0f;
	if ( compositor_source ) get_geometry_size( *compositor_source, source_width, source_height );
	for ( const CustomUniformBinding &uniform : uniforms )
	{
		const FeRenderGeometry &target = uniform.compositor_source && compositor_source ? *compositor_source : image;
		const FeShader *uniform_shader = uniform.compositor_source ? target.shader : shader ? shader : image.shader;
		const std::vector<float> *values =
			uniform_shader ? uniform_shader->get_param( uniform.name.c_str() ) : nullptr;
		float *slot = data.data() + ( uniform.slot * 4 );

		if ( values && !values->empty() )
		{
			data[FE_MAX_CUSTOM_SHADER_UNIFORMS * 4 + uniform.slot] = 1.0f;
			const int count = std::min( uniform.components, static_cast<int>( values->size() ) );
			for ( int i = 0; i < count; ++i )
				slot[ i ] = ( *values )[ i ];
			continue;
		}

		if ( !uniform.default_value.empty() )
			continue;

		if ( uniform.name == "image_size" )
		{
			data[FE_MAX_CUSTOM_SHADER_UNIFORMS * 4 + uniform.slot] = 1.0f;
			slot[ 0 ] = uniform.compositor_source ? source_width : image_width;
			slot[ 1 ] = uniform.compositor_source ? source_height : image_height;
		}
		else if ( uniform.name == "texture_size" )
		{
			data[FE_MAX_CUSTOM_SHADER_UNIFORMS * 4 + uniform.slot] = 1.0f;
			slot[ 0 ] = target.texture_width;
			slot[ 1 ] = target.texture_height;
		}
	}
}

bool FeSdl3GpuContext::ensure_surface_target( const FeRenderSurfaceFrame &surface, SurfaceEntry &entry )
{
	if ( !m_device || surface.width <= 0 || surface.height <= 0 || !surface.surface_texture_id ) return false;
	if ( !entry.color_texture || entry.width != surface.width || entry.height != surface.height || entry.mipmapped != surface.mipmapped )
	{
		release_surface_target( entry );
		SDL_GPUTextureCreateInfo info = {};
		info.type = SDL_GPU_TEXTURETYPE_2D;
		info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
		info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
		info.width = static_cast<Uint32>( surface.width );
		info.height = static_cast<Uint32>( surface.height );
		info.layer_count_or_depth = 1;
		info.num_levels = surface.mipmapped ? get_mip_level_count( info.width, info.height ) : 1;
		info.sample_count = SDL_GPU_SAMPLECOUNT_1;
		entry.color_texture = SDL_CreateGPUTexture( m_device, &info );
		if ( !entry.color_texture ) return false;
		entry.width = surface.width;
		entry.height = surface.height;
		entry.mipmapped = surface.mipmapped;
	}

	const SDL_GPUSampleCount samples = surface.msaa ? m_sample_count : SDL_GPU_SAMPLECOUNT_1;
	if ( samples != entry.sample_count )
	{
		SDL_GPUTexture *msaa = nullptr;
		if ( samples != SDL_GPU_SAMPLECOUNT_1 )
		{
			SDL_GPUTextureCreateInfo info = {};
			info.type = SDL_GPU_TEXTURETYPE_2D;
			info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
			info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
			info.width = static_cast<Uint32>( surface.width );
			info.height = static_cast<Uint32>( surface.height );
			info.layer_count_or_depth = 1;
			info.num_levels = 1;
			info.sample_count = samples;
			msaa = SDL_CreateGPUTexture( m_device, &info );
			if ( !msaa ) return false;
		}
		if ( entry.msaa_color_texture ) SDL_ReleaseGPUTexture( m_device, entry.msaa_color_texture );
		if ( entry.depth_texture ) SDL_ReleaseGPUTexture( m_device, entry.depth_texture );
		entry.msaa_color_texture = msaa;
		entry.depth_texture = nullptr;
		entry.sample_count = samples;
		entry.restore_color = msaa && entry.rendered_once && !surface.clear;
		entry.last_signature = 0;
	}

	if ( !geometry_needs_depth( surface.geometry ) )
	{
		if ( entry.depth_texture ) SDL_ReleaseGPUTexture( m_device, entry.depth_texture );
		entry.depth_texture = nullptr;
		return true;
	}
	if ( entry.depth_texture ) return true;
	SDL_GPUTextureCreateInfo depth = {};
	depth.type = SDL_GPU_TEXTURETYPE_2D;
	depth.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
	depth.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
	depth.width = static_cast<Uint32>( surface.width );
	depth.height = static_cast<Uint32>( surface.height );
	depth.layer_count_or_depth = 1;
	depth.num_levels = 1;
	depth.sample_count = entry.sample_count;
	entry.depth_texture = SDL_CreateGPUTexture( m_device, &depth );
	return entry.depth_texture != nullptr;
}

bool FeSdl3GpuContext::restore_surface_color( SDL_GPUCommandBuffer *command_buffer,
	const FeRenderSurfaceFrame &surface, SurfaceEntry &entry )
{
	if ( !entry.restore_color ) return true;
	SDL_GPUColorTargetInfo target = {};
	target.texture = entry.msaa_color_texture;
	target.load_op = SDL_GPU_LOADOP_DONT_CARE;
	target.store_op = SDL_GPU_STOREOP_STORE;
	SDL_GPURenderPass *pass = SDL_BeginGPURenderPass( command_buffer, &target, 1, nullptr );
	if ( !pass ) return false;

	FeRenderGeometry copy;
	copy.texture_id = surface.surface_texture_id;
	copy.texture_source_type = FeRenderTextureSourceContainer;
	copy.textured = true;
	copy.texture_smooth = false;
	copy.texture_width = static_cast<float>( surface.width );
	copy.texture_height = static_cast<float>( surface.height );
	copy.blend_mode = FeBlend::None;
	const float xy[6][2] = { {0,0}, {1,0}, {0,1}, {0,1}, {1,0}, {1,1} };
	for ( const auto &point : xy )
	{
		FeRenderVertex vertex = {};
		vertex.x = vertex.u = point[0] * surface.width;
		vertex.y = vertex.v = point[1] * surface.height;
		vertex.r = vertex.g = vertex.b = vertex.a = 255;
		copy.vertices.push_back( vertex );
	}
	FePerspectiveCamera camera;
	camera.update_projection( static_cast<float>( surface.width ), static_cast<float>( surface.height ) );
	bool drew = false;
	const bool ok = render_geometry_batch( pass, command_buffer, camera, surface.width, surface.height,
		{ copy }, true, false, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, entry.sample_count, true,
		nullptr, nullptr, nullptr, nullptr, drew );
	SDL_EndGPURenderPass( pass );
	if ( !ok || !drew ) return false;
	entry.restore_color = false;
	return true;
}

bool FeSdl3GpuContext::upload_vertex_buffer( const std::vector<FeRenderVertex> &vertices, SDL_GPUBuffer *&buffer, Uint32 &buffer_size )
{
	return upload_vertex_buffer(
		vertices.empty() ? nullptr : vertices.data(),
		vertices.size(),
	buffer,
	buffer_size );
}

bool FeSdl3GpuContext::upload_gpu_vertex_buffer_data(
	SDL_GPUCommandBuffer *command_buffer,
	const void *data,
	Uint32 size,
	SDL_GPUBuffer *&buffer,
	Uint32 &buffer_size )
{
	if ( !m_device )
		return false;

	if ( !data || size == 0 )
	{
		if ( buffer )
		{
			if ( m_vertex_upload_command_buffer )
				m_vertex_upload_retired_buffers.push_back( buffer );
			else
				SDL_ReleaseGPUBuffer( m_device, buffer );
			buffer = nullptr;
		}
		buffer_size = 0;
		return true;
	}

	if ( !buffer || buffer_size < size )
	{
		if ( buffer )
		{
			if ( m_vertex_upload_command_buffer )
				m_vertex_upload_retired_buffers.push_back( buffer );
			else
				SDL_ReleaseGPUBuffer( m_device, buffer );
		}

		SDL_GPUBufferCreateInfo buffer_info = {};
		buffer_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
		buffer_info.size = size;
		buffer_info.props = 0;

		buffer = SDL_CreateGPUBuffer( m_device, &buffer_info );
		if ( !buffer )
			return false;

		buffer_size = size;
	}

	if ( m_vertex_upload_command_buffer )
	{
		if ( !m_vertex_upload_transfer_buffer || m_vertex_upload_transfer_buffer_size < size )
		{
			if ( m_vertex_upload_transfer_buffer )
				SDL_ReleaseGPUTransferBuffer( m_device, m_vertex_upload_transfer_buffer );
			SDL_GPUTransferBufferCreateInfo info = {};
			info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
			info.size = size;
			m_vertex_upload_transfer_buffer = SDL_CreateGPUTransferBuffer( m_device, &info );
			if ( !m_vertex_upload_transfer_buffer ) return false;
			m_vertex_upload_transfer_buffer_size = size;
		}
		void *mapped = SDL_MapGPUTransferBuffer( m_device, m_vertex_upload_transfer_buffer, true );
		if ( !mapped ) return false;
		std::memcpy( mapped, data, size );
		SDL_UnmapGPUTransferBuffer( m_device, m_vertex_upload_transfer_buffer );
		SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass( m_vertex_upload_command_buffer );
		if ( !copy_pass ) return false;
		SDL_GPUTransferBufferLocation source = { m_vertex_upload_transfer_buffer, 0 };
		SDL_GPUBufferRegion region = { buffer, 0, size };
		// Cycle before the render command buffer binds this buffer.
		SDL_UploadToGPUBuffer( copy_pass, &source, &region, true );
		SDL_EndGPUCopyPass( copy_pass );
		m_vertex_upload_pending = true;
		return true;
	}

	SDL_GPUTransferBufferCreateInfo transfer_info = {};
	transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
	transfer_info.size = size;
	transfer_info.props = 0;

	SDL_GPUTransferBuffer *transfer_buffer = SDL_CreateGPUTransferBuffer( m_device, &transfer_info );
	if ( !transfer_buffer )
		return false;

	void *mapped = SDL_MapGPUTransferBuffer( m_device, transfer_buffer, false );
	if ( !mapped )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		return false;
	}

	std::memcpy( mapped, data, size );
	SDL_UnmapGPUTransferBuffer( m_device, transfer_buffer );

	SDL_GPUCopyPass *copy_pass = SDL_BeginGPUCopyPass( command_buffer );
	if ( !copy_pass )
	{
		SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
		return false;
	}

	SDL_GPUTransferBufferLocation source = {};
	source.transfer_buffer = transfer_buffer;
	source.offset = 0;

	SDL_GPUBufferRegion destination = {};
	destination.buffer = buffer;
	destination.offset = 0;
	destination.size = size;

	SDL_UploadToGPUBuffer( copy_pass, &source, &destination, true );
	SDL_EndGPUCopyPass( copy_pass );
	SDL_ReleaseGPUTransferBuffer( m_device, transfer_buffer );
	return true;
}

bool FeSdl3GpuContext::upload_gpu_vertex_buffer_data(
	const void *data,
	Uint32 size,
	SDL_GPUBuffer *&buffer,
	Uint32 &buffer_size )
{
	if ( m_vertex_upload_command_buffer )
		return upload_gpu_vertex_buffer_data( m_vertex_upload_command_buffer, data, size, buffer, buffer_size );

	SDL_GPUCommandBuffer *command_buffer = SDL_AcquireGPUCommandBuffer( m_device );
	if ( !command_buffer )
		return false;

	const bool uploaded =
		upload_gpu_vertex_buffer_data( command_buffer, data, size, buffer, buffer_size );
	if ( !uploaded )
	{
		SDL_CancelGPUCommandBuffer( command_buffer );
		return false;
	}

	return SDL_SubmitGPUCommandBuffer( command_buffer );
}

bool FeSdl3GpuContext::flush_vertex_uploads()
{
	if ( !m_vertex_upload_pending )
	{
		SDL_CancelGPUCommandBuffer( m_vertex_upload_command_buffer );
		m_vertex_upload_command_buffer = nullptr;
		return true;
	}

	const bool submitted = SDL_SubmitGPUCommandBuffer( m_vertex_upload_command_buffer );
	m_vertex_upload_command_buffer = nullptr;
	if ( !submitted )
		return false;
	m_vertex_upload_pending = false;
	return true;
}

bool FeSdl3GpuContext::upload_vertex_buffer(
	const FeRenderVertex *vertices,
	std::size_t vertex_count,
	SDL_GPUBuffer *&buffer,
	Uint32 &buffer_size )
{
	const Uint32 required_size = static_cast<Uint32>( vertex_count * sizeof( FeRenderVertex ) );
	return upload_gpu_vertex_buffer_data( vertices, required_size, buffer, buffer_size );
}

bool FeSdl3GpuContext::upload_vertex_buffer()
{
	return upload_vertex_buffer( m_vertex_stream, m_vertex_buffer, m_vertex_buffer_size );
}

void FeSdl3GpuContext::build_compositor_batch( const FePerspectiveCamera &camera, int viewport_width, int viewport_height,
	const std::vector<PreparedImage> &prepared_images, const std::vector<FeRenderVertex> &vertex_stream,
	std::vector<int> &compositor_pairs, std::vector<int> &compositor_overlays,
	std::vector<CustomShaderEntry *> &compositor_shaders, std::vector<CustomShaderEntry *> &compositor_centers,
	bool *pending_compositor, bool prepare_variants )
{
	const float plane_distance = compute_plane_distance( camera, viewport_height );
	for ( const PreparedImage &image : prepared_images )
		if ( image.geometry && image.geometry->cutout_mode == FeRenderCutoutApply )
		{
			compositor_pairs.resize( prepared_images.size(), -1 );
			compositor_shaders.resize( prepared_images.size(), nullptr );
			break;
		}
	if ( !compositor_pairs.empty() )
	{
		std::map<const void *, std::size_t> sources;
		std::map<const void *, int> references;
		for ( std::size_t i = 0; i < prepared_images.size(); ++i )
		{
			const FeRenderGeometry *geometry = prepared_images[i].geometry;
			if ( !geometry ) continue;
			if ( geometry->cutout_mode & FeRenderCutoutApply ) ++references[geometry->cutout_id];
			if ( geometry->cutout_mode == FeRenderCutoutSource && geometry->image_id )
			{
				if ( sources.count( geometry->image_id ) ) sources[geometry->image_id] = prepared_images.size();
				else sources[geometry->image_id] = i;
			}
		}
		std::vector<CompositorBounds> bounds;
		for ( std::size_t i = 0; i < prepared_images.size(); ++i )
		{
			const PreparedImage &frame = prepared_images[i];
			if ( !frame.geometry || frame.geometry->cutout_mode != FeRenderCutoutApply ||
				!frame.geometry->cutout_id || frame.zbuffer ||
				!frame.geometry->stencils.empty() || frame.blend_mode != FeBlend::Alpha ||
				!frame.custom_shader || frame.custom_shader->has_custom_vertex || !frame.gpu_texture ||
				frame.geometry->texture_premultiplied || references[frame.geometry->cutout_id] != 1 ) continue;
			std::map<const void *, std::size_t>::const_iterator found = sources.find( frame.geometry->cutout_id );
			if ( found == sources.end() || found->second >= i ) continue;
			std::size_t source_index = found->second;
			const PreparedImage &source = prepared_images[source_index];
			if ( !source.geometry || source.zbuffer ||
				( source.geometry->custom_shader && ( !source.geometry->shader ||
					source.geometry->shader->get_type() != FeShader::Fragment || !source.custom_shader ) ) ||
				!source.geometry->stencils.empty() ||
				source.blend_mode != FeBlend::Alpha || !source.gpu_texture ||
				source.geometry->texture_premultiplied || !compositor_contains_source( *frame.geometry, *source.geometry ) ) continue;
			if ( source.geometry->clip_enabled != frame.geometry->clip_enabled ||
				( source.geometry->clip_enabled && (
					source.geometry->clip_x != frame.geometry->clip_x || source.geometry->clip_y != frame.geometry->clip_y ||
					source.geometry->clip_width != frame.geometry->clip_width || source.geometry->clip_height != frame.geometry->clip_height ) ) ) continue;
			if ( bounds.empty() )
			{
				bounds.resize( prepared_images.size() );
				for ( std::size_t j = 0; j < prepared_images.size(); ++j )
					if ( prepared_images[j].geometry )
						bounds[j] = get_compositor_bounds( *prepared_images[j].geometry, camera,
							viewport_width, viewport_height, plane_distance );
			}
			bool safe = true;
			int overlay_index = -1;
			for ( std::size_t j = source_index + 1; j < i && safe; ++j )
			{
				if ( !bounds[source_index].overlaps( bounds[j] ) ) continue;
				const PreparedImage &layer = prepared_images[j];
				if ( overlay_index >= 0 && layer.geometry == prepared_images[overlay_index].geometry && layer.gpu_texture == prepared_images[overlay_index].gpu_texture ) continue;
				if ( overlay_index >= 0 || compositor_pairs[j] >= 0 || !layer.geometry || layer.zbuffer ||
					layer.geometry->cutout_mode || layer.geometry->custom_shader || !layer.geometry->stencils.empty() ||
					layer.blend_mode != FeBlend::Alpha || !layer.gpu_texture || layer.geometry->texture_premultiplied ||
					frame.geometry->uses_mask_shader() || !compositor_matching_overlay( *source.geometry, *layer.geometry ) ||
					layer.geometry->clip_enabled != source.geometry->clip_enabled ||
					( layer.geometry->clip_enabled && (
						layer.geometry->clip_x != source.geometry->clip_x || layer.geometry->clip_y != source.geometry->clip_y ||
						layer.geometry->clip_width != source.geometry->clip_width || layer.geometry->clip_height != source.geometry->clip_height ) ) ||
					!compositor_contains_source( *frame.geometry, *layer.geometry ) ) { safe = false; break; }
				overlay_index = static_cast<int>( j );
			}
			if ( !safe ) continue;
			if ( overlay_index >= 0 )
				for ( std::size_t j = overlay_index + 1; j < i && safe; ++j )
					if ( bounds[overlay_index].overlaps( bounds[j] ) && prepared_images[j].geometry != prepared_images[overlay_index].geometry ) safe = false;
			if ( !safe ) continue;
			FeSdl3GpuCoverageUniforms coverage = build_alpha_coverage_uniforms( *frame.geometry,
				camera, viewport_width, viewport_height, plane_distance );
			if ( coverage.control[3] < 0.f ||
				!build_compositor_color_plane( *source.geometry, camera, viewport_width, viewport_height,
					plane_distance, coverage ) ) continue;
			int flags = prepare_compositor_mapping( *frame.geometry, coverage );
			bool center_full = false;
			bool center_possible = false;
			if ( compositor_uses_premultiplied( *frame.geometry, *source.geometry ) )
			{
				int mode = static_cast<int>( coverage.masks[2] ) & CompositorCoverageMask;
				// The vertex mapping puts the filled axis first for either letterbox direction.
				if ( mode == FeRenderCoverageLetterboxY ) mode = FeRenderCoverageLetterboxX;
				flags |= CompositorPremultiplied | ( mode << CompositorCoverageShift );
			}
			if ( ( flags & CompositorPremultiplied ) != 0 ) flags |= CompositorVertexMapping;
			if ( overlay_index < 0 && ( flags & ( CompositorSharedMask | CompositorPremultiplied ) ) == ( CompositorSharedMask | CompositorPremultiplied ) && source.geometry->letterbox &&
				source.geometry->texture_source_type == FeRenderTextureSourceImage )
			{
				auto texture = m_textures.find( { source.geometry->texture_id, source.texture_mipmap, false, false } );
				const auto &mask = source.geometry->mask_texture;
				auto ref = m_textures.find( { mask.texture_id, mask.mipmap, false } );
				if ( texture != m_textures.end() && texture->second.image_source && !texture->second.image_source->has_alpha() &&
					ref != m_textures.end() && is_opaque_mask_center( *source.geometry, ref->second.image_texture.get() ) )
				{
					center_possible = true;
					if ( frame.first_vertex + frame.vertex_count <= vertex_stream.size() &&
						compositor_center_fully_covered( vertex_stream.data()+frame.first_vertex, frame.vertex_count,
							frame.geometry->cutout_mask_plane, coverage, nullptr, camera, viewport_width, viewport_height, plane_distance ) )
					{
						flags |= CompositorOpaqueSource | CompositorOpaqueMaskCenter;
						center_full = true;
					}
				}
			}
			if ( overlay_index >= 0 )
			{
				const FeRenderGeometry &layer = *prepared_images[overlay_index].geometry;
				if ( layer.mask_texture.mipmap != source.geometry->mask_texture.mipmap || layer.mask_texture.smooth != source.geometry->mask_texture.smooth || layer.texture_aniso != source.geometry->texture_aniso )
				{
					auto found_mask = m_textures.find( { layer.mask_texture.texture_id, layer.mask_texture.mipmap, false } );
					if ( found_mask == m_textures.end() || !found_mask->second.gpu_texture ) continue;
					flags |= CompositorSeparateOverlayMask;
				}
				FeSdl3GpuOverlayUniforms overlay_uniforms = {};
				if ( !build_compositor_overlay( *prepared_images[overlay_index].geometry, camera, viewport_width, viewport_height,
					plane_distance, overlay_uniforms, flags ) ) continue;
				if ( compositor_same_color_mapping( coverage, overlay_uniforms, flags, viewport_width, viewport_height ) ) flags |= CompositorSharedColorMapping;
				if ( ( flags & CompositorPremultiplied ) != 0 ) flags |= CompositorVertexMapping;
				{
					auto texture = m_textures.find( { layer.texture_id, layer.texture_mipmap, false, layer.texture_premultiplied } );
					if ( texture != m_textures.end() && texture->second.gpu_texture == prepared_images[overlay_index].gpu_texture &&
						!texture->second.upload_pending && texture->second.last_upload_content_version == layer.texture_content_version )
					{
						bool opaque = false;
						if ( layer.texture_source_type == FeRenderTextureSourceMedia )
							opaque = static_cast<const FeMedia *>( layer.texture_id )->video_frame_is_opaque();
						else if ( layer.texture_source_type == FeRenderTextureSourceImage && texture->second.image_source )
							opaque = !texture->second.image_source->has_alpha();
						if ( opaque ) flags |= CompositorOpaqueOverlayImage;
					}
				}
				if ( ( flags & CompositorOpaqueOverlayImage ) != 0 && overlay_uniforms.color[3] >= 1.f ) flags |= CompositorFullyOpaqueOverlay;
				if ( !source.geometry->shader && source.geometry->texture_source_type == FeRenderTextureSourceImage )
				{
					auto texture = m_textures.find( { source.geometry->texture_id, source.texture_mipmap, false, false } );
					if ( texture != m_textures.end() && texture->second.image_source && !texture->second.image_source->has_alpha() ) flags |= CompositorOpaqueSource;
				}
				if ( ( flags & ( CompositorOpaqueSource | CompositorSharedMask ) ) == ( CompositorOpaqueSource | CompositorSharedMask ) )
				{
					const auto &mask = source.geometry->mask_texture;
					auto ref = m_textures.find( { mask.texture_id, mask.mipmap, false } );
					auto over = m_textures.find( { layer.mask_texture.texture_id, layer.mask_texture.mipmap, false } );
					if ( ref != m_textures.end() && over != m_textures.end() &&
						is_opaque_mask_center( *source.geometry, ref->second.image_texture.get() ) &&
						is_opaque_mask_center( layer, over->second.image_texture.get() ) )
					{
						flags |= CompositorOpaqueMaskCenter;
						if ( frame.first_vertex + frame.vertex_count <= vertex_stream.size() )
							center_full = compositor_center_fully_covered( vertex_stream.data()+frame.first_vertex,
								frame.vertex_count, frame.geometry->cutout_mask_plane, coverage, &overlay_uniforms, camera,
								viewport_width, viewport_height, plane_distance );
					}
				}
			}
			const bool blocking = !prepare_variants && ( frame.geometry->texture_blocking || source.geometry->texture_blocking ||
				( overlay_index >= 0 && prepared_images[overlay_index].geometry->texture_blocking ) );
			if ( prepare_variants )
			{
				// Opacity and centre coverage can change during animation. Prepare both
				// forms before the transition so the renderer never has to discover them.
				std::vector<int> variants{ flags };
				if ( center_possible )
				{
					// The fitted image can cover or uncover the mask centre as it animates.
					variants.push_back( flags & ~( CompositorOpaqueSource | CompositorOpaqueMaskCenter ) );
					variants.push_back( flags | CompositorOpaqueSource | CompositorOpaqueMaskCenter );
				}
				if ( overlay_index >= 0 )
				{
					const int base = flags & ~CompositorFullyOpaqueOverlay;
					variants.push_back( base );
					if ( flags & CompositorOpaqueOverlayImage ) variants.push_back( base | CompositorFullyOpaqueOverlay );
					if ( prepared_images[overlay_index].geometry->texture_source_type == FeRenderTextureSourceMedia )
					{
						variants.push_back( base & ~CompositorOpaqueOverlayImage );
						variants.push_back( base | CompositorOpaqueOverlayImage );
						variants.push_back( base | CompositorOpaqueOverlayImage | CompositorFullyOpaqueOverlay );
					}
				}
				// Geometry can cease to share a mask as a transition moves its layers.
				// Prepare that valid general compositor too, rather than discovering it during a draw.
				const std::size_t count = variants.size();
				for ( std::size_t i = 0; i < count; ++i )
					if ( variants[i] & CompositorSharedMask ) variants.push_back( variants[i] & ~( CompositorSharedMask | CompositorOpaqueMaskCenter ) );
				std::sort( variants.begin(), variants.end() );
				variants.erase( std::unique( variants.begin(), variants.end() ), variants.end() );
				for ( int variant : variants )
				{
					get_compositor_shader_entry( *frame.geometry, *source.geometry, variant, pending_compositor );
					if ( variant & CompositorOpaqueMaskCenter )
					{
						get_compositor_shader_entry( *frame.geometry, *source.geometry, variant | CompositorSkipMaskSample, pending_compositor );
						get_compositor_shader_entry( *frame.geometry, *source.geometry, variant | CompositorSkipMaskSample | CompositorFullyCoveredCenter, pending_compositor );
					}
				}
				continue;
			}
			compositor_shaders[i] = get_compositor_shader_entry( *frame.geometry, *source.geometry, flags, pending_compositor, blocking );
			if ( !compositor_shaders[i] ||
				!compositor_samplers_ready( frame, source, *compositor_shaders[i] ) ) continue;
			if ( ( flags & CompositorOpaqueMaskCenter ) != 0 )
			{
				if ( compositor_centers.empty() ) compositor_centers.resize( prepared_images.size(), nullptr );
				const int center_flags = flags | CompositorSkipMaskSample | ( center_full ? CompositorFullyCoveredCenter : 0 );
				compositor_centers[i] = get_compositor_shader_entry( *frame.geometry, *source.geometry, center_flags, pending_compositor, blocking );
			}
			compositor_pairs[source_index] = static_cast<int>( i );
			compositor_pairs[i] = static_cast<int>( source_index );
			if ( overlay_index >= 0 )
			{
				if ( compositor_overlays.empty() ) compositor_overlays.resize( prepared_images.size(), -1 );
				compositor_overlays[i] = overlay_index;
				for ( std::size_t j = overlay_index; j < i; ++j )
					if ( prepared_images[j].geometry == prepared_images[overlay_index].geometry ) compositor_pairs[j] = static_cast<int>( i );
			}
		}
	}

}

bool FeSdl3GpuContext::render_prepared_geometry_batch(
	SDL_GPURenderPass *render_pass,
	SDL_GPUCommandBuffer *command_buffer,
	const FePerspectiveCamera &camera,
	int viewport_width,
	int viewport_height,
	const std::vector<PreparedImage> &prepared_images,
	const std::vector<FeRenderVertex> &vertex_stream,
	SDL_GPUBuffer **cached_vertex_buffer,
	Uint32 *cached_vertex_buffer_size,
	std::uint64_t *cached_vertex_signature,
	bool use_preuploaded_pbr_instances,
	bool has_depth_target,
	SDL_GPUTextureFormat target_format,
	SDL_GPUSampleCount sample_count,
	bool encode_pbr_output_srgb,
	std::vector<SDL_GPUBuffer *> *temporary_pbr_buffers,
	bool &drew_anything, bool *pending_compositor, CompositorPlan *compositor_plan )
{
	if ( !render_pass || !command_buffer || !m_blend_pipelines[0][FeBlend::Alpha] || prepared_images.empty() )
		return true;

	SDL_GPUBuffer *inline_vertex_buffer = nullptr;
	Uint32 inline_vertex_buffer_size = 0;
	const bool use_cached_vertex_buffer =
		cached_vertex_buffer && cached_vertex_buffer_size && cached_vertex_signature;
	if ( !vertex_stream.empty() )
	{
		const std::uint64_t vertex_stream_hash = compute_vertex_stream_hash( vertex_stream );
		if ( use_cached_vertex_buffer )
		{
			inline_vertex_buffer = *cached_vertex_buffer;
			inline_vertex_buffer_size = *cached_vertex_buffer_size;
			if ( !inline_vertex_buffer || ( *cached_vertex_signature != vertex_stream_hash ) )
			{
				if ( !upload_vertex_buffer( vertex_stream, inline_vertex_buffer, inline_vertex_buffer_size ) )
					return false;

				*cached_vertex_buffer = inline_vertex_buffer;
				*cached_vertex_buffer_size = inline_vertex_buffer_size;
				*cached_vertex_signature = vertex_stream_hash;
			}
		}
		else if ( !upload_vertex_buffer( vertex_stream, inline_vertex_buffer, inline_vertex_buffer_size ) )
			return false;
	}
	else if ( use_cached_vertex_buffer )
	{
		*cached_vertex_signature = 0;
	}

	SDL_GPUBuffer *currently_bound_vertex_buffer = nullptr;
	auto bind_vertex_buffer = [&]( SDL_GPUBuffer *buffer ) -> bool
	{
		if ( !buffer )
			return false;

		if ( currently_bound_vertex_buffer == buffer )
			return true;

		SDL_GPUBufferBinding vertex_binding = {};
		vertex_binding.buffer = buffer;
		vertex_binding.offset = 0;
		SDL_BindGPUVertexBuffers( render_pass, 0, &vertex_binding, 1 );
		currently_bound_vertex_buffer = buffer;
		return true;
	};

	if ( inline_vertex_buffer )
		bind_vertex_buffer( inline_vertex_buffer );

	FeSdl3GpuDrawUniforms uniforms = {};
	for ( int i = 0; i < 16; ++i )
		uniforms.projection[ i ] = camera.projection.m[ i ];
	uniforms.viewport_width = static_cast<float>( viewport_width );
	uniforms.viewport_height = static_cast<float>( viewport_height );
	uniforms.plane_distance = compute_plane_distance( camera, viewport_height );
	SDL_PushGPUVertexUniformData( command_buffer, 0, &uniforms, sizeof( uniforms ) );

	bool legacy_vertex_uniforms = true;
	SDL_GPUGraphicsPipeline *bound_pipeline = nullptr;
	SDL_Rect bound_scissor = { -1, -1, -1, -1 };
	auto set_scissor = [&]( const FeRenderGeometry *geometry )
	{
		SDL_Rect scissor = { 0, 0, viewport_width, viewport_height };
		if ( geometry && geometry->clip_enabled )
		{
			scissor.x = geometry->clip_x;
			scissor.y = geometry->clip_y;
			scissor.w = geometry->clip_width;
			scissor.h = geometry->clip_height;
			if ( camera.flip_y )
				scissor.y = viewport_height - scissor.y - scissor.h;
		}
		if ( scissor.x != bound_scissor.x || scissor.y != bound_scissor.y ||
			scissor.w != bound_scissor.w || scissor.h != bound_scissor.h )
		{
			SDL_SetGPUScissor( render_pass, &scissor );
			bound_scissor = scissor;
		}
	};

	if ( has_depth_target && m_alpha_prepass_pipeline )
	{
		SDL_GPUGraphicsPipeline *pipeline = get_pipeline_variant( m_alpha_prepass_pipeline, target_format, sample_count, camera.flip_y );
		if ( !pipeline ) return false;
		SDL_BindGPUGraphicsPipeline( render_pass, pipeline );
		bound_pipeline = pipeline;

		for ( const PreparedImage &image : prepared_images )
		{
			if ( image.object_pbr || !image.translucent_depth || !image.gpu_texture || image.vertex_count == 0 ||
				( image.custom_shader && !image.custom_shader->mask_prepass_pipeline ) )
				continue;

			std::vector<SDL_GPUTextureSamplerBinding> samplers(
				image.custom_shader ? image.custom_shader->fragment_samplers.size() : 1 );
			samplers[0].texture = image.gpu_texture;
			samplers[0].sampler = get_image_sampler( image.texture_smooth, image.texture_repeated, image.texture_mipmap, image.geometry->texture_aniso,
				image.geometry->texture_source_type == FeRenderTextureSourceFontPage );
			SDL_GPUGraphicsPipeline *prepass = uses_font_coverage( *image.geometry )
				? image.custom_shader->mask_prepass_pipeline : m_alpha_prepass_pipeline;
			if ( image.geometry->uses_mask_shader() && !image.skip_mask )
			{
				if ( !image.custom_shader || !image.custom_shader->mask_prepass_pipeline ) continue;
				const auto &binding = image.geometry->mask_texture;
				auto found = m_textures.find( { binding.texture_id, binding.mipmap, false } );
				samplers[1].texture = image.geometry->mask_enabled
					? ( found != m_textures.end() ? found->second.gpu_texture : nullptr ) : m_white_texture;
				if ( !samplers[1].texture ) continue;
				samplers[1].sampler = get_image_sampler( binding.smooth, false, binding.mipmap, false );
				prepass = image.custom_shader->mask_prepass_pipeline;
				push_mask_uniforms( command_buffer, *image.geometry, -1.f, camera, viewport_width, viewport_height );
			}
			if ( !image.geometry->stencils.empty() )
			{
				if ( !image.custom_shader || !image.custom_shader->mask_prepass_pipeline ) continue;
				bool ready = true;
				for ( const auto &sampler : image.custom_shader->fragment_samplers )
					if ( sampler.stencil_texture && !get_stencil_sampler( *image.geometry, sampler.stencil_texture, samplers[sampler.slot] ) ) ready = false;
				if ( !ready ) continue;
				prepass = image.custom_shader->mask_prepass_pipeline;
				push_stencil_uniforms( command_buffer, *image.geometry, camera, viewport_width, viewport_height, uniforms.plane_distance );
			}
			prepass = get_pipeline_variant( prepass, target_format, sample_count, camera.flip_y );
			if ( !prepass ) return false;
			if ( bound_pipeline != prepass )
			{
				SDL_BindGPUGraphicsPipeline( render_pass, prepass );
				bound_pipeline = prepass;
			}
			SDL_BindGPUFragmentSamplers( render_pass, 0, samplers.data(), static_cast<Uint32>( samplers.size() ) );
			if ( !bind_vertex_buffer( inline_vertex_buffer ) )
				continue;
			set_scissor( image.geometry );
			SDL_DrawGPUPrimitives(
				render_pass,
				static_cast<Uint32>( image.vertex_count ),
				1,
				static_cast<Uint32>( image.first_vertex ),
				0 );
		}
	}

	FeSdl3GpuPbrVertexUniforms pbr_vertex_uniforms = {};
	for ( int i = 0; i < 16; ++i )
		pbr_vertex_uniforms.projection[i] = uniforms.projection[i];
	pbr_vertex_uniforms.viewport_width = uniforms.viewport_width;
	pbr_vertex_uniforms.viewport_height = uniforms.viewport_height;
	pbr_vertex_uniforms.plane_distance = uniforms.plane_distance;
	pbr_vertex_uniforms.reserved = uniforms.reserved;

	auto fill_pbr_fragment_state =
		[&]( const PreparedImage &image,
			FeSdl3GpuPbrFragmentUniforms &fragment_uniforms,
			SDL_GPUTextureSamplerBinding (&sampler_bindings)[FE_RENDER_PBR_TEXTURE_COUNT] )
		{
			const FeRenderTextureBinding *bindings[] =
			{
				&image.geometry->pbr_material.base_color_texture,
				&image.geometry->pbr_material.metallic_roughness_texture,
				&image.geometry->pbr_material.normal_texture,
				&image.geometry->pbr_material.occlusion_texture,
				&image.geometry->pbr_material.emissive_texture,
				&image.geometry->pbr_material.cubemap_texture
			};

			for ( int i = 0; i < 4; ++i )
				fragment_uniforms.base_color_factor[i] = image.geometry->pbr_material.base_color_factor[i];
			for ( int i = 0; i < 3; ++i )
			{
				fragment_uniforms.emissive_factor[i] = image.geometry->pbr_material.emissive_factor[i];
				fragment_uniforms.ambient_color[i] = image.geometry->ambient_color[i];
				fragment_uniforms.artwork_control[i] = 0.0f;
				fragment_uniforms.cubemap_control[i] = 0.0f;
			}
			fragment_uniforms.cubemap_control[3] = 0.0f;
			fragment_uniforms.ambient_color[3] = image.geometry->ambient_light;
			fragment_uniforms.artwork_control[3] = image.geometry->pbr_material.ior;
			fragment_uniforms.artwork_control[0] =
				image.geometry->pbr_material.artwork_shader_emissive ? 1.0f : 0.0f;
			fragment_uniforms.artwork_control[1] =
				image.geometry->pbr_material.use_base_color_alpha ? 1.0f : 0.0f;
			fragment_uniforms.artwork_control[2] = encode_pbr_output_srgb ? 1.0f : 0.0f;
			fragment_uniforms.emissive_factor[3] =
				( image.geometry->pbr_material.normal_texture.texture_id != nullptr ) ? 1.0f : 0.0f;
			fragment_uniforms.material_params[0] = image.geometry->pbr_material.metallic_factor;
			fragment_uniforms.material_params[1] = image.geometry->pbr_material.roughness_factor;
			fragment_uniforms.material_params[2] = image.geometry->pbr_material.normal_scale;
			fragment_uniforms.material_params[3] = image.geometry->pbr_material.occlusion_strength;
			fragment_uniforms.control[0] = image.geometry->pbr_material.alpha_cutoff;
			fragment_uniforms.control[1] = static_cast<float>( image.geometry->pbr_material.alpha_mode );
			fragment_uniforms.control[2] = image.geometry->pbr_material.unlit ? 1.0f : 0.0f;
			fragment_uniforms.control[3] = static_cast<float>( image.geometry->light_count );

			fragment_uniforms.cubemap_control[0] =
				image.geometry->pbr_material.cubemap_texture.texture_id ? 1.0f : 0.0f;

			for ( int binding_index = 0; binding_index < FE_RENDER_PBR_TEXTURE_COUNT; ++binding_index )
			{
				const FeRenderTextureBinding &binding = *bindings[binding_index];
				if ( binding_index < FE_RENDER_PBR_CUBEMAP_TEXTURE_INDEX )
				{
					fragment_uniforms.transforms_offset_scale[binding_index][0] = binding.offset_u;
					fragment_uniforms.transforms_offset_scale[binding_index][1] = binding.offset_v;
					fragment_uniforms.transforms_offset_scale[binding_index][2] = binding.scale_u;
					fragment_uniforms.transforms_offset_scale[binding_index][3] = binding.scale_v;
					if ( binding.texture_source_type == FeRenderTextureSourceContainer && binding.texture_id )
					{
						const auto *surface = dynamic_cast<const FeSurfaceTextureContainer *>(
							static_cast<const FeBaseTextureContainer *>( binding.texture_id ) );
						if ( surface && surface->get_flip_y() )
						{
							fragment_uniforms.transforms_offset_scale[binding_index][1] = 1.0f - binding.offset_v;
							fragment_uniforms.transforms_offset_scale[binding_index][3] = -binding.scale_v;
						}
					}
					fragment_uniforms.transforms_texcoord_fit[binding_index][0] = static_cast<float>( binding.texcoord_set );
					fragment_uniforms.transforms_texcoord_fit[binding_index][1] = binding.fit_scale_u;
					fragment_uniforms.transforms_texcoord_fit[binding_index][2] = binding.fit_scale_v;
					fragment_uniforms.transforms_texcoord_fit[binding_index][3] = 0.0f;
				}
				sampler_bindings[binding_index].texture =
					image.pbr_textures[binding_index]
						? image.pbr_textures[binding_index]
						: ( binding_index == FE_RENDER_PBR_CUBEMAP_TEXTURE_INDEX
							? m_white_cube_texture
							: m_white_texture );
				if ( binding_index == FE_RENDER_PBR_CUBEMAP_TEXTURE_INDEX )
					sampler_bindings[binding_index].sampler = binding.mipmap
						? ( binding.aniso ? m_linear_mipmap_cubemap_sampler : m_isotropic_mipmap_cubemap_sampler )
						: m_linear_cubemap_sampler;
				else
					sampler_bindings[binding_index].sampler =
						get_image_sampler(
							binding.smooth,
							binding.repeated,
							binding.mipmap,
							binding.aniso );
			}

			for ( int light_index = 0; light_index < image.geometry->light_count; ++light_index )
			{
				const FeRenderPbrLight &light = image.geometry->lights[light_index];
				FeSdl3GpuPbrLightUniform &target = fragment_uniforms.lights[light_index];
				target.color_intensity[0] = light.color[0];
				target.color_intensity[1] = light.color[1];
				target.color_intensity[2] = light.color[2];
				target.color_intensity[3] = light.intensity;
				const Vec3f view_position = to_view_position(
					Vec3f( light.position[0], light.position[1], light.position[2] ),
					viewport_width,
					viewport_height,
					uniforms.plane_distance );
				const Vec3f view_direction = to_view_direction(
					Vec3f( light.direction[0], light.direction[1], light.direction[2] ) );
				target.position_range[0] = view_position.x;
				target.position_range[1] = view_position.y;
				target.position_range[2] = view_position.z;
				target.position_range[3] = light.range;
				target.direction_inner[0] = view_direction.x;
				target.direction_inner[1] = view_direction.y;
				target.direction_inner[2] = view_direction.z;
				target.direction_inner[3] = light.inner_cone_cos;
				target.outer_type[0] = light.outer_cone_cos;
				target.outer_type[1] = static_cast<float>( light.type );
				target.outer_type[2] = light.radius;
				target.outer_type[3] = 0.0f;
			}
		};

	auto draw_pbr_images = [&]( const std::vector<const PreparedImage *> &images, bool depth_prepass = false ) -> bool
	{
		if ( images.empty() || !images[0] || !images[0]->geometry )
			return true;

		const PreparedImage &prototype = *images[0];
		const bool use_custom_pbr_shader =
			prototype.pbr_custom_shader && ( !depth_prepass || !prototype.geometry->stencils.empty() );
		SDL_GPUBuffer *draw_vertex_buffer = nullptr;
		const bool uses_external_vertices =
			( prototype.external_vertex_id != nullptr ) && ( prototype.external_vertices != nullptr );
		if ( uses_external_vertices )
		{
			if ( !ensure_geometry_vertex_buffer( prototype, draw_vertex_buffer ) )
				return true;
		}
		else
			draw_vertex_buffer = inline_vertex_buffer;

		if ( !bind_vertex_buffer( draw_vertex_buffer ) )
			return true;

		const int depth_pipeline = get_depth_pipeline_index( prototype.zbuffer, prototype.translucent_depth, has_depth_target );
		const int blend_index =
			( prototype.geometry->pbr_material.alpha_mode == FeRenderPbrAlphaBlend ) ? 1 : 0;
		const int double_sided_index = prototype.geometry->pbr_material.double_sided ? 1 : 0;
		SDL_GPUGraphicsPipeline *pipeline = nullptr;
		if ( depth_prepass )
			pipeline = use_custom_pbr_shader ? prototype.pbr_custom_shader->stencil_prepass_pipelines[ double_sided_index ]
				: m_pbr_prepass_pipelines[ double_sided_index ];
		else if ( use_custom_pbr_shader )
			pipeline = prototype.pbr_custom_shader->pbr_pipelines[ depth_pipeline ][ blend_index ][ double_sided_index ];
		else
			pipeline = m_pbr_pipelines[ depth_pipeline ][ blend_index ][ double_sided_index ];
		if ( !pipeline )
			return true;

		FeSdl3GpuPbrFragmentUniforms fragment_uniforms = {};
		SDL_GPUTextureSamplerBinding base_sampler_bindings[FE_RENDER_PBR_TEXTURE_COUNT] = {};
		fill_pbr_fragment_state( prototype, fragment_uniforms, base_sampler_bindings );
		std::vector<float> custom_fragment_uniform_data;
		std::vector<SDL_GPUTextureSamplerBinding> sampler_bindings;
		sampler_bindings.assign(
			base_sampler_bindings,
			base_sampler_bindings + FE_RENDER_PBR_TEXTURE_COUNT );
		if ( use_custom_pbr_shader )
		{
			if ( !depth_prepass && prototype.geometry->pbr_material.artwork_shader )
				build_custom_uniform_data(
					*prototype.geometry,
					prototype.pbr_custom_shader->fragment_uniforms,
					custom_fragment_uniform_data,
					prototype.geometry->pbr_material.artwork_shader );
			sampler_bindings.resize(
				FE_RENDER_PBR_TEXTURE_COUNT +
				prototype.pbr_custom_shader->fragment_samplers.size() );

			for ( const CustomSamplerBinding &sampler : prototype.pbr_custom_shader->fragment_samplers )
			{
				if ( sampler.stencil_texture )
				{
					if ( !get_stencil_sampler( *prototype.geometry, sampler.stencil_texture, sampler_bindings[sampler.slot] ) ) return true;
					continue;
				}
				SDL_GPUTexture *sampler_texture = nullptr;
				bool sampler_repeated = prototype.geometry->pbr_material.base_color_texture.repeated;
				bool sampler_smooth = prototype.geometry->pbr_material.base_color_texture.smooth;
				bool sampler_mipmap = prototype.geometry->pbr_material.base_color_texture.mipmap;
				bool sampler_aniso = prototype.geometry->pbr_material.base_color_texture.aniso;
				const FeShader *artwork_shader = prototype.geometry->pbr_material.artwork_shader;
				const bool shader_uses_current_texture =
					artwork_shader ? artwork_shader->uses_current_texture( sampler.name.c_str() ) : false;
				FeImage *shader_image =
					artwork_shader ? artwork_shader->get_texture_param_image( sampler.name.c_str() ) : nullptr;
				const bool use_current_texture = shader_uses_current_texture || ( shader_image == nullptr );

				if ( use_current_texture )
				{
					sampler_texture = prototype.pbr_textures[0];
				}
				else if ( shader_image )
				{
					const FeBaseTextureContainer *container = shader_image->get_texture_container();
					if ( container )
					{
						auto surface_it = m_surfaces.find( container );
						if ( surface_it != m_surfaces.end() )
							sampler_texture = surface_it->second.color_texture;

						if ( !sampler_texture &&
							dynamic_cast<const FeSurfaceTextureContainer *>( container ) != nullptr )
						{
							return true;
						}

						if ( !sampler_texture )
						{
							const bool premultiplied = container->is_premultiplied();
							TextureEntry &cache_entry = m_textures[ { container->get_texture_source_id(), shader_image->get_mipmap(), false, premultiplied } ];
							cache_entry.width = static_cast<float>( shader_image->get_texture_width() );
							cache_entry.height = static_cast<float>( shader_image->get_texture_height() );
							cache_entry.mipmapped = shader_image->get_mipmap();
							cache_entry.last_seen_frame = m_frame.frame_number;
							if ( !cache_entry.gpu_texture )
							{
								if ( !upload_texture( container->get_texture_source_id(), container->get_texture_source_type(),
									cache_entry, nullptr, container->is_texture_blocking(), premultiplied ) )
									return true;
							}
							sampler_texture = cache_entry.gpu_texture;
						}

						sampler_repeated = container->get_repeat();
						sampler_smooth = container->get_smooth();
						sampler_mipmap = container->get_mipmap();
						sampler_aniso = container->get_aniso();
					}
				}

				if ( !sampler_texture )
					return true;

				SDL_GPUTextureSamplerBinding sampler_binding = {};
				sampler_binding.texture = sampler_texture;
				sampler_binding.sampler = get_image_sampler( sampler_smooth, sampler_repeated, sampler_mipmap, sampler_aniso );
				sampler_bindings[sampler.slot] = sampler_binding;
			}
		}

		SDL_GPUBuffer *instance_buffer = nullptr;
		Uint32 instance_offset = 0;
		Uint32 first_instance = 0;
		Uint32 instance_count = static_cast<Uint32>( images.size() );
		if ( use_preuploaded_pbr_instances && m_pbr_instance_buffer )
		{
			instance_buffer = m_pbr_instance_buffer;
			instance_count = prototype.pbr_instance_count;
			first_instance = prototype.pbr_instance_first;
		}
		else
		{
			const std::vector<FeRenderPbrInstance> *prototype_instances =
				( prototype.geometry && prototype.geometry->has_pbr_instances() )
					? &prototype.geometry->pbr_instances
					: nullptr;
			if ( prototype_instances )
				instance_count = static_cast<Uint32>( prototype_instances->size() );

			std::vector<PbrInstanceEntry> instance_data(
				prototype_instances ? prototype_instances->size() : images.size() );
			for ( std::size_t instance_index = 0; instance_index < instance_data.size(); ++instance_index )
			{
				PbrInstanceEntry &instance = instance_data[instance_index];
				if ( prototype_instances )
				{
					const FeRenderPbrInstance &source = ( *prototype_instances )[instance_index];
					std::memcpy( instance.model, source.model_matrix, sizeof( instance.model ) );
					for ( int row = 0; row < 3; ++row )
					{
						instance.normal_matrix[row][0] = source.normal_matrix[row * 3 + 0];
						instance.normal_matrix[row][1] = source.normal_matrix[row * 3 + 1];
						instance.normal_matrix[row][2] = source.normal_matrix[row * 3 + 2];
						instance.normal_matrix[row][3] = 0.0f;
					}
				}
				else
				{
					const FeRenderGeometry &geometry = *images[instance_index]->geometry;
					std::memcpy( instance.model, geometry.model_matrix, sizeof( instance.model ) );
					for ( int row = 0; row < 3; ++row )
					{
						instance.normal_matrix[row][0] = geometry.normal_matrix[row * 3 + 0];
						instance.normal_matrix[row][1] = geometry.normal_matrix[row * 3 + 1];
						instance.normal_matrix[row][2] = geometry.normal_matrix[row * 3 + 2];
						instance.normal_matrix[row][3] = 0.0f;
					}
				}
			}

			Uint32 temporary_buffer_size = 0;
			if ( !upload_gpu_vertex_buffer_data(
				instance_data.data(),
				static_cast<Uint32>( instance_data.size() * sizeof( PbrInstanceEntry ) ),
				instance_buffer,
				temporary_buffer_size ) )
			{
				return false;
			}

			if ( temporary_pbr_buffers )
				temporary_pbr_buffers->push_back( instance_buffer );
		}

		SDL_GPUBufferBinding vertex_bindings[2] = {};
		vertex_bindings[0].buffer = draw_vertex_buffer;
		vertex_bindings[0].offset = 0;
		vertex_bindings[1].buffer = instance_buffer;
		vertex_bindings[1].offset = instance_offset;
		SDL_BindGPUVertexBuffers( render_pass, 0, vertex_bindings, 2 );
		currently_bound_vertex_buffer = draw_vertex_buffer;

		SDL_PushGPUVertexUniformData( command_buffer, 0, &pbr_vertex_uniforms, sizeof( pbr_vertex_uniforms ) );
		legacy_vertex_uniforms = false;
		SDL_PushGPUFragmentUniformData(
			command_buffer,
			0,
			&fragment_uniforms,
			static_cast<Uint32>( sizeof( fragment_uniforms ) ) );
		push_stencil_uniforms( command_buffer, *prototype.geometry, camera, viewport_width, viewport_height, uniforms.plane_distance );
		if ( use_custom_pbr_shader && !custom_fragment_uniform_data.empty() )
		{
			SDL_PushGPUFragmentUniformData(
				command_buffer,
				1,
				custom_fragment_uniform_data.data(),
				static_cast<Uint32>( custom_fragment_uniform_data.size() * sizeof( float ) ) );
		}
		pipeline = get_pipeline_variant( pipeline, target_format, sample_count, camera.flip_y );
		if ( !pipeline ) return false;
		const Uint32 sampler_count = depth_prepass && !use_custom_pbr_shader
			? 1u
			: static_cast<Uint32>( sampler_bindings.size() );
		SDL_BindGPUGraphicsPipeline( render_pass, pipeline );
		bound_pipeline = pipeline;
		SDL_BindGPUFragmentSamplers(
			render_pass,
			0,
			sampler_bindings.data(),
			sampler_count );
		set_scissor( prototype.geometry );
		SDL_DrawGPUPrimitives(
			render_pass,
			static_cast<Uint32>( prototype.vertex_count ),
			instance_count,
			uses_external_vertices ? 0u : static_cast<Uint32>( prototype.first_vertex ),
			first_instance );
		drew_anything = true;
		return true;
	};

	if ( m_pbr_prepass_pipelines[0] || m_pbr_prepass_pipelines[1] )
	{
		for ( const PreparedImage &image : prepared_images )
		{
			if ( !image.object_pbr
				|| !image.translucent_depth_prepass
				|| !image.geometry
				|| !image.gpu_texture
				|| image.vertex_count == 0 )
			{
				continue;
			}

			if ( !image.pbr_instance_head && image.pbr_instance_count == 0 )
				continue;

			std::vector<const PreparedImage *> image_batch;
			image_batch.push_back( &image );
			if ( !use_preuploaded_pbr_instances && image.pbr_instance_count > 1 )
			{
				for ( std::size_t batch_index = 0; batch_index < prepared_images.size(); ++batch_index )
				{
					const PreparedImage &batch_image = prepared_images[batch_index];
					if ( &batch_image == &image
						|| !batch_image.object_pbr
						|| batch_image.pbr_instance_head
						|| batch_image.pbr_instance_first != image.pbr_instance_first )
					{
						continue;
					}

					image_batch.push_back( &batch_image );
					if ( image_batch.size() >= image.pbr_instance_count )
						break;
				}
			}

			if ( !draw_pbr_images( image_batch, true ) )
				return false;
		}
	}

	CompositorPlan local_compositor;
	if ( !compositor_plan )
	{
		bool pending = false;
		build_compositor_batch( camera, viewport_width, viewport_height, prepared_images, vertex_stream,
			local_compositor.pairs, local_compositor.overlays, local_compositor.shaders, local_compositor.centers, &pending, false );
		if ( pending )
		{
			if ( pending_compositor ) *pending_compositor = true;
			return false;
		}
		compositor_plan = &local_compositor;
	}
	const std::vector<int> &compositor_pairs = compositor_plan->pairs;
	const std::vector<int> &compositor_overlays = compositor_plan->overlays;
	const std::vector<CustomShaderEntry *> &compositor_shaders = compositor_plan->shaders;
	const std::vector<CustomShaderEntry *> &compositor_centers = compositor_plan->centers;

	for ( std::size_t image_index = 0; image_index < prepared_images.size(); ++image_index )
	{
		int pair = compositor_pairs.empty() ? -1 : compositor_pairs[image_index];
		int overlay_index = compositor_overlays.empty() ? -1 : compositor_overlays[image_index];
		if ( pair > static_cast<int>( image_index ) ) continue;
		PreparedImage composite;
		const PreparedImage *prepared = &prepared_images[image_index];
		if ( pair >= 0 && compositor_shaders[image_index] )
		{
			composite = *prepared;
			composite.custom_shader = compositor_shaders[image_index];
			if ( compositor_uses_premultiplied( *composite.geometry, *prepared_images[pair].geometry ) )
				composite.blend_mode = FeBlend::Premultiplied;
			prepared = &composite;
		}
		const PreparedImage &image = *prepared;
		if ( !image.gpu_texture || image.vertex_count == 0 )
			continue;
		if ( image.geometry->uses_mask_shader() && !image.custom_shader && !image.skip_mask ) continue;

		if ( image.object_pbr )
		{
			if ( !image.geometry )
				continue;
			if ( !image.pbr_instance_head && image.pbr_instance_count == 0 )
				continue;

			std::vector<const PreparedImage *> image_batch;
			image_batch.push_back( &image );
			if ( !use_preuploaded_pbr_instances && image.pbr_instance_count > 1 )
			{
				for ( std::size_t batch_index = image_index + 1; batch_index < prepared_images.size(); ++batch_index )
				{
					const PreparedImage &batch_image = prepared_images[batch_index];
					if ( !batch_image.object_pbr
						|| batch_image.pbr_instance_head
						|| batch_image.pbr_instance_first != image.pbr_instance_first )
					{
						continue;
					}

					image_batch.push_back( &batch_image );
					if ( image_batch.size() >= image.pbr_instance_count )
						break;
				}
			}

			if ( !draw_pbr_images( image_batch ) )
				return false;
			continue;
		}

		const int blend_mode = clamp_blend_mode( image.blend_mode );
		const int depth_pipeline = get_depth_pipeline_index( image.zbuffer, image.translucent_depth, has_depth_target );
		SDL_GPUGraphicsPipeline *pipeline = nullptr;
		if ( image.custom_shader )
		{
			pipeline = image.custom_shader->blend_pipelines[ depth_pipeline ][ blend_mode ];
			if ( !pipeline )
				pipeline = image.custom_shader->blend_pipelines[ depth_pipeline ][ FeBlend::Alpha ];

			if ( pipeline )
			{
				if ( image.custom_shader->has_custom_vertex )
				{
					std::vector<float> vertex_uniform_data;
					FeSdl3GpuCustomVertexUniforms custom_uniforms = {};
					// Legacy shaders modify pixel coordinates before projection.
					// Convert to camera coordinates after applying those offsets.
					for ( int i = 0; i < 4; ++i )
					{
						custom_uniforms.projection[i] = uniforms.projection[i];
						custom_uniforms.projection[4 + i] = -uniforms.projection[4 + i];
						custom_uniforms.projection[8 + i] = uniforms.projection[8 + i];
						custom_uniforms.projection[12 + i] = uniforms.projection[12 + i]
							- uniforms.projection[i] * uniforms.viewport_width * 0.5f
							+ uniforms.projection[4 + i] * uniforms.viewport_height * 0.5f
							- uniforms.projection[8 + i] * uniforms.plane_distance;
					}
					custom_uniforms.viewport_width = uniforms.viewport_width;
					custom_uniforms.viewport_height = uniforms.viewport_height;
					custom_uniforms.plane_distance = uniforms.plane_distance;
					// The letterbox uses the original artwork vertex indices.
					std::size_t letterbox_count = get_letterbox_vertex_count( *image.geometry );
					custom_uniforms.vertex_offset = image.first_vertex + letterbox_count;
					if ( letterbox_count )
					{
						const std::vector<float> *size = image.geometry->shader->get_param( "image_size" );
						if ( !size || size->empty() )
						{
							get_geometry_size( *image.geometry, custom_uniforms.letterbox_size[0], custom_uniforms.letterbox_size[1], true );
							custom_uniforms.letterbox_size[3] = 1.f;
						}
					}
					build_custom_uniform_data( *image.geometry, image.custom_shader->vertex_uniforms, vertex_uniform_data );
					std::memcpy( custom_uniforms.values, vertex_uniform_data.data(), sizeof( custom_uniforms.values ) );
					std::memcpy( custom_uniforms.supplied, vertex_uniform_data.data() + FE_MAX_CUSTOM_SHADER_UNIFORMS * 4, sizeof( custom_uniforms.supplied ) );
					SDL_PushGPUVertexUniformData(
						command_buffer,
						0,
						&custom_uniforms,
						static_cast<Uint32>( sizeof( custom_uniforms ) ) );
					legacy_vertex_uniforms = false;
				}
				else
				{
					SDL_PushGPUVertexUniformData( command_buffer, 0, &uniforms, sizeof( uniforms ) );
					legacy_vertex_uniforms = true;
				}

				if ( !image.custom_shader->fragment_uniforms.empty() )
				{
					std::vector<float> fragment_uniform_data;
					const FeRenderGeometry *source = pair >= 0 && pair < static_cast<int>( image_index ) ? prepared_images[pair].geometry : nullptr;
					build_custom_uniform_data( *image.geometry, image.custom_shader->fragment_uniforms, fragment_uniform_data, nullptr, source );
					SDL_PushGPUFragmentUniformData(
						command_buffer,
						0,
						fragment_uniform_data.data(),
						static_cast<Uint32>( fragment_uniform_data.size() * sizeof( float ) ) );
				}
			}
		}
		else if ( image.builtin_shader )
		{
			if ( !legacy_vertex_uniforms )
			{
				SDL_PushGPUVertexUniformData( command_buffer, 0, &uniforms, sizeof( uniforms ) );
				legacy_vertex_uniforms = true;
			}
			pipeline = image.builtin_shader->blend_pipelines[ depth_pipeline ][ blend_mode ];
			if ( !pipeline )
				pipeline = image.builtin_shader->blend_pipelines[ depth_pipeline ][ FeBlend::Alpha ];
		}

		if ( !pipeline )
		{
			if ( !legacy_vertex_uniforms )
			{
				SDL_PushGPUVertexUniformData( command_buffer, 0, &uniforms, sizeof( uniforms ) );
				legacy_vertex_uniforms = true;
			}
			pipeline = m_blend_pipelines[ depth_pipeline ][ blend_mode ];
			if ( !pipeline )
				pipeline = m_blend_pipelines[ depth_pipeline ][ FeBlend::Alpha ];
		}
		pipeline = get_pipeline_variant( pipeline, target_format, sample_count, camera.flip_y );
		if ( !pipeline ) return false;
		if ( bound_pipeline != pipeline )
		{
			SDL_BindGPUGraphicsPipeline( render_pass, pipeline );
			bound_pipeline = pipeline;
		}
		if ( image.custom_shader && image.custom_shader->uses_cutout )
		{
			FeSdl3GpuCoverageUniforms coverage = build_alpha_coverage_uniforms( *image.geometry,
				camera, viewport_width, viewport_height, uniforms.plane_distance );
			int mapping_flags = 0;
			coverage.control[0] = static_cast<float>( 1u << static_cast<unsigned>( sample_count ) );
			if ( pair >= 0 && pair < static_cast<int>( image_index ) )
			{
				const PreparedImage &source = prepared_images[pair];
				build_compositor_color_plane( *source.geometry, camera, viewport_width,
					viewport_height, uniforms.plane_distance, coverage );
				mapping_flags = prepare_compositor_mapping( *image.geometry, coverage );
			}
			SDL_PushGPUFragmentUniformData( command_buffer, 2, &coverage, sizeof( coverage ) );
			FeSdl3GpuOverlayUniforms layer = {};
			int flags = 0;
			if ( overlay_index >= 0 )
			{
				build_compositor_overlay( *prepared_images[overlay_index].geometry, camera, viewport_width, viewport_height,
					uniforms.plane_distance, layer, flags );
				SDL_PushGPUFragmentUniformData( command_buffer, 3, &layer, sizeof( layer ) );
			}
			if ( pair >= 0 && pair < static_cast<int>( image_index ) && compositor_uses_premultiplied( *image.geometry, *prepared_images[pair].geometry ) )
			{
				float rows[4][3][4] = {};
				auto fill = [&]( int index, const FeSdl3GpuCoveragePlane &plane, const float *u, const float *v, bool affine )
				{
					for ( int i = 0; i < 3; ++i )
					{
						rows[index][0][i] = affine || !u ? plane.inverse[0][i] :
							u[0]*plane.inverse[0][i]+u[1]*plane.inverse[1][i]+u[2]*plane.inverse[2][i];
						rows[index][1][i] = affine || !v ? plane.inverse[1][i] :
							v[0]*plane.inverse[0][i]+v[1]*plane.inverse[1][i]+v[2]*plane.inverse[2][i];
						rows[index][2][i] = plane.inverse[2][i];
					}
				};
				fill( 0, coverage.color_plane, coverage.color_u, coverage.color_v, ( mapping_flags & CompositorAffineSource ) != 0 );
				fill( 1, coverage.planes[0], nullptr, nullptr, true );
				if ( static_cast<int>( coverage.masks[2] ) == FeRenderCoverageLetterboxY )
					for ( int i = 0; i < 3; ++i ) std::swap( rows[1][0][i], rows[1][1][i] );
				if ( overlay_index >= 0 )
				{
					fill( 2, layer.color_plane, layer.color_u, layer.color_v, ( flags & CompositorAffineOverlayColor ) != 0 );
					fill( 3, layer.rect_plane, nullptr, nullptr, true );
				}
				else
				{
					fill( 2, coverage.color_plane, coverage.color_u, coverage.color_v, ( mapping_flags & CompositorAffineSource ) != 0 );
					fill( 3, coverage.planes[0], nullptr, nullptr, true );
				}
				SDL_PushGPUVertexUniformData( command_buffer, 1, rows, sizeof( rows ) );
			}
		}
		push_stencil_uniforms( command_buffer, *image.geometry, camera, viewport_width, viewport_height, uniforms.plane_distance );
		if ( image.geometry->uses_mask_shader() && !image.skip_mask )
		{
			push_mask_uniforms( command_buffer, *image.geometry,
				blend_mode == FeBlend::Overlay ? 2.f :
				( FeBlend::uses_default_shader( blend_mode ) && blend_mode != FeBlend::Alpha ? 1.f : 0.f ),
				camera, viewport_width, viewport_height );
		}
		if ( !bind_vertex_buffer( inline_vertex_buffer ) )
			continue;

		std::vector<SDL_GPUTextureSamplerBinding> sampler_bindings;
		bool fast_current_texture_only = false;
		if ( image.custom_shader )
		{
			fast_current_texture_only =
				!image.geometry->uses_mask_shader() &&
				!image.custom_shader->has_custom_vertex &&
				image.custom_shader->vertex_uniforms.empty() &&
				image.custom_shader->fragment_uniforms.empty() &&
				image.custom_shader->fragment_samplers.size() == 1;

			if ( fast_current_texture_only )
			{
				const CustomSamplerBinding &sampler = image.custom_shader->fragment_samplers[ 0 ];
				const bool shader_uses_current_texture =
					image.geometry && image.geometry->shader
						? image.geometry->shader->uses_current_texture( sampler.name.c_str() )
						: false;
				FeImage *shader_image =
					image.geometry && image.geometry->shader
						? image.geometry->shader->get_texture_param_image( sampler.name.c_str() )
						: nullptr;
				fast_current_texture_only = shader_uses_current_texture || !shader_image;
			}
		}

		if ( image.custom_shader && fast_current_texture_only )
		{
			SDL_GPUTextureSamplerBinding sampler_binding = {};
			sampler_binding.texture = image.gpu_texture;
			sampler_binding.sampler = get_image_sampler( image.texture_smooth, image.texture_repeated, image.texture_mipmap, image.geometry->texture_aniso,
				image.geometry->texture_source_type == FeRenderTextureSourceFontPage );
			SDL_BindGPUFragmentSamplers( render_pass, 0, &sampler_binding, 1 );
		}
		else if ( image.custom_shader && !image.custom_shader->fragment_samplers.empty() )
		{
			sampler_bindings.resize( image.custom_shader->fragment_samplers.size() );
			bool samplers_ready = true;
			for ( const CustomSamplerBinding &sampler : image.custom_shader->fragment_samplers )
			{
				if ( sampler.stencil_texture )
				{
					if ( !get_stencil_sampler( *image.geometry, sampler.stencil_texture, sampler_bindings[sampler.slot] ) ) { samplers_ready = false; break; }
					continue;
				}
				const PreparedImage &owner = sampler.compositor_source && pair >= 0 ?
					prepared_images[pair] : image;
				SDL_GPUTexture *sampler_texture = nullptr;
				bool sampler_repeated = owner.texture_repeated;
				bool sampler_smooth = owner.texture_smooth;
				bool sampler_mipmap = owner.texture_mipmap;
				bool sampler_aniso = owner.geometry->texture_aniso;
				const bool shader_uses_current_texture =
					owner.geometry && owner.geometry->shader
						? owner.geometry->shader->uses_current_texture( sampler.name.c_str() )
						: false;
				FeImage *shader_image =
					owner.geometry && owner.geometry->shader
						? owner.geometry->shader->get_texture_param_image( sampler.name.c_str() )
						: nullptr;
				const bool use_current_texture = shader_uses_current_texture || !shader_image;

				if ( sampler.coverage_texture == 5 && overlay_index >= 0 )
				{
					const PreparedImage &layer = prepared_images[overlay_index];
					sampler_texture = layer.gpu_texture;
					sampler_repeated = layer.texture_repeated;
					sampler_smooth = layer.texture_smooth;
					sampler_mipmap = layer.texture_mipmap;
					sampler_aniso = layer.geometry->texture_aniso;
				}
				else if ( sampler.coverage_texture == 6 && overlay_index >= 0 )
				{
					const PreparedImage &layer = prepared_images[overlay_index];
					const auto &binding = layer.geometry->mask_texture;
					auto found_mask = m_textures.find( { binding.texture_id, binding.mipmap, false } );
					sampler_texture = found_mask != m_textures.end() ? found_mask->second.gpu_texture : nullptr;
					sampler_repeated = false;
					sampler_smooth = binding.smooth;
					sampler_mipmap = binding.mipmap;
					sampler_aniso = layer.geometry->texture_aniso;
				}
				else if ( sampler.coverage_texture )
				{
					sampler_texture = sampler.coverage_texture == 1 ? image.cutout_texture : image.gpu_texture;
					sampler_smooth = ( sampler.coverage_texture == 1 || sampler.coverage_texture == 3 ) && ( image.geometry->cutout_mode & FeRenderCutoutApply )
						? image.geometry->cutout_plane.texture.smooth : image.texture_smooth;
					if ( sampler.coverage_texture >= 3 )
					{
						const auto &binding = sampler.coverage_texture == 3 && ( image.geometry->cutout_mode & FeRenderCutoutApply )
							? image.geometry->cutout_mask_plane.texture : image.geometry->image_mask_plane.texture;
						if ( binding.texture_id )
						{
							auto found = m_textures.find( { binding.texture_id, binding.mipmap, false } );
							sampler_texture = found != m_textures.end() ? found->second.gpu_texture : nullptr;
						}
					}
					sampler_repeated = false;
					if ( sampler.coverage_texture != 2 )
					{
						sampler_mipmap = false;
						sampler_aniso = false;
					}
					if ( sampler.coverage_texture == 3 && pair >= 0 && pair < static_cast<int>( image_index ) )
					{
						const auto &binding = image.geometry->cutout_mask_plane.texture;
						sampler_smooth = binding.smooth;
						sampler_mipmap = binding.mipmap;
						sampler_aniso = prepared_images[pair].geometry->texture_aniso;
					}
					if ( sampler.coverage_texture == 1 && pair >= 0 && pair < static_cast<int>( image_index ) )
					{
						const PreparedImage &source = prepared_images[pair];
						sampler_texture = source.gpu_texture;
						sampler_repeated = source.texture_repeated;
						sampler_smooth = source.texture_smooth;
						sampler_mipmap = source.texture_mipmap;
						sampler_aniso = source.geometry->texture_aniso;
					}
				}
				else if ( sampler.mask_texture )
				{
					const auto &binding = image.geometry->mask_texture;
					auto found = m_textures.find( { binding.texture_id, binding.mipmap, false } );
					sampler_texture = image.geometry->mask_enabled
						? ( found != m_textures.end() ? found->second.gpu_texture : nullptr ) : m_white_texture;
					sampler_repeated = false;
					sampler_smooth = binding.smooth;
					sampler_mipmap = binding.mipmap;
				}
				else if ( use_current_texture )
				{
					sampler_texture = owner.gpu_texture;
				}
				else if ( shader_image )
				{
					const FeBaseTextureContainer *container = shader_image->get_texture_container();
					if ( container )
					{
						auto surface_it = m_surfaces.find( container );
						if ( surface_it != m_surfaces.end() )
							sampler_texture = surface_it->second.color_texture;

						if ( !sampler_texture &&
							dynamic_cast<const FeSurfaceTextureContainer *>( container ) != nullptr )
						{
							samplers_ready = false;
							break;
						}

						if ( !sampler_texture )
						{
							const bool premultiplied = container->is_premultiplied();
							TextureEntry &cache_entry = m_textures[ { container->get_texture_source_id(), shader_image->get_mipmap(), false, premultiplied } ];
							cache_entry.width = static_cast<float>( shader_image->get_texture_width() );
							cache_entry.height = static_cast<float>( shader_image->get_texture_height() );
							cache_entry.mipmapped = shader_image->get_mipmap();
							cache_entry.last_seen_frame = m_frame.frame_number;
							if ( !cache_entry.gpu_texture )
							{
								if ( !upload_texture( container->get_texture_source_id(), container->get_texture_source_type(),
									cache_entry, nullptr, container->is_texture_blocking(), premultiplied ) )
									samplers_ready = false;
							}
							sampler_texture = cache_entry.gpu_texture;
						}

						sampler_repeated = container->get_repeat();
						sampler_smooth = container->get_smooth();
						sampler_mipmap = container->get_mipmap();
						sampler_aniso = container->get_aniso();
					}
				}

				if ( !samplers_ready || !sampler_texture )
				{
					samplers_ready = false;
					break;
				}

				SDL_GPUTextureSamplerBinding sampler_binding = {};
				sampler_binding.texture = sampler_texture;
				sampler_binding.sampler = get_image_sampler( sampler_smooth, sampler_repeated, sampler_mipmap, sampler_aniso,
					use_current_texture && image.geometry->texture_source_type == FeRenderTextureSourceFontPage );
				sampler_bindings[sampler.slot] = sampler_binding;
			}

			if ( !samplers_ready )
				continue;

			SDL_BindGPUFragmentSamplers(
				render_pass,
				0,
				sampler_bindings.data(),
				static_cast<Uint32>( sampler_bindings.size() ) );
		}
		else
		{
			SDL_GPUTextureSamplerBinding sampler_binding = {};
			sampler_binding.texture = image.gpu_texture;
			sampler_binding.sampler = get_image_sampler( image.texture_smooth, image.texture_repeated, image.texture_mipmap, image.geometry->texture_aniso,
				image.geometry->texture_source_type == FeRenderTextureSourceFontPage );
			SDL_BindGPUFragmentSamplers( render_pass, 0, &sampler_binding, 1 );
		}
		set_scissor( image.geometry );
		if ( !compositor_centers.empty() && compositor_centers[image_index] && image.vertex_count % 3 == 0 &&
			image.first_vertex + image.vertex_count <= vertex_stream.size() )
		{
			SDL_GPUGraphicsPipeline *center_pipeline = get_pipeline_variant( compositor_centers[image_index]->blend_pipelines[depth_pipeline][blend_mode],
				target_format, sample_count, camera.flip_y );
			if ( center_pipeline )
			{
				const auto &mask = image.geometry->cutout_mask_plane;
				const auto center = [&]( std::size_t index )
				{
					for ( int k = 0; k < 3; ++k )
					{
						const auto &v = vertex_stream[index + k];
						if ( v.u != mask.source_border[0] || v.v != mask.source_border[1] ) return false;
					}
					return true;
				};
				std::size_t end = image.first_vertex + image.vertex_count;
				for ( std::size_t first = image.first_vertex; first < end; )
				{
					bool opaque = center( first );
					std::size_t next = first + 3;
					while ( next < end && center( next ) == opaque ) next += 3;
					SDL_GPUGraphicsPipeline *chosen = opaque ? center_pipeline : pipeline;
					if ( bound_pipeline != chosen )
					{
						SDL_BindGPUGraphicsPipeline( render_pass, chosen );
						bound_pipeline = chosen;
						SDL_BindGPUFragmentSamplers( render_pass, 0, sampler_bindings.data(), static_cast<Uint32>( sampler_bindings.size() ) );
					}
					SDL_DrawGPUPrimitives( render_pass, static_cast<Uint32>( next - first ), 1, static_cast<Uint32>( first ), 0 );
					first = next;
				}
				drew_anything = true;
				continue;
			}
		}
		SDL_DrawGPUPrimitives(
			render_pass,
			static_cast<Uint32>( image.vertex_count ),
			1,
			static_cast<Uint32>( image.first_vertex ),
			0 );
		drew_anything = true;
	}

	if ( inline_vertex_buffer && !use_cached_vertex_buffer )
	{
		if ( m_vertex_upload_command_buffer )
			m_vertex_upload_retired_buffers.push_back( inline_vertex_buffer );
		else
			SDL_ReleaseGPUBuffer( m_device, inline_vertex_buffer );
	}

	return true;
}

bool FeSdl3GpuContext::render_geometry_batch(
	SDL_GPURenderPass *render_pass,
	SDL_GPUCommandBuffer *command_buffer,
	const FePerspectiveCamera &camera,
	int viewport_width,
	int viewport_height,
	const std::vector<FeRenderGeometry> &geometry,
	bool use_surface_targets,
	bool has_depth_target,
	SDL_GPUTextureFormat target_format,
	SDL_GPUSampleCount sample_count,
	bool encode_pbr_output_srgb,
	SDL_GPUBuffer **cached_vertex_buffer,
	Uint32 *cached_vertex_buffer_size,
	std::uint64_t *cached_vertex_signature,
	std::vector<SDL_GPUBuffer *> *temporary_pbr_buffers,
	bool &drew_anything, bool *pending_compositor )
{
	if ( geometry.empty() )
		return true;

	std::vector<PreparedImage> prepared_images;
	std::vector<FeRenderVertex> vertex_stream;
	prepare_geometry_batch( geometry, use_surface_targets, prepared_images, vertex_stream );
	std::vector<PbrInstanceEntry> pbr_instance_data;
	build_pbr_instance_batches( prepared_images, pbr_instance_data );
	return render_prepared_geometry_batch(
		render_pass,
		command_buffer,
		camera,
		viewport_width,
		viewport_height,
		prepared_images,
		vertex_stream,
		cached_vertex_buffer,
		cached_vertex_buffer_size,
		cached_vertex_signature,
		false,
		has_depth_target,
		target_format,
		sample_count,
		encode_pbr_output_srgb,
		temporary_pbr_buffers,
		drew_anything, pending_compositor );
}

bool FeSdl3GpuContext::has_pending_textures( const FeRenderSurfaceFrame &surface ) const
{
	auto pending = [&]( const FeRenderTextureBinding &binding )
	{
		if ( !binding.texture_id ) return false;
		auto source = m_surfaces.find( binding.texture_id );
		if ( source != m_surfaces.end() ) return !source->second.rendered_once || source->second.last_signature == 0;
		return texture_status( binding, true ) == TexturePending;
	};
	for ( const auto &image : surface.geometry )
	{
		// A shader change can request another variant of an already loaded image.
		if ( image.textured && image.texture_id && image.texture_source_type == FeRenderTextureSourceImage )
		{
			const auto texture = m_textures.find( { image.texture_id, image.texture_mipmap, false, image.texture_premultiplied } );
			if ( texture == m_textures.end() || ( !texture->second.gpu_texture &&
				( !texture->second.image_texture || texture->second.image_texture->status != FeImageTexture::Failed ) ) )
				return true;
		}
		for ( const auto *binding_pointer : { &image.cutout_plane.texture, &image.image_mask_plane.texture, &image.cutout_mask_plane.texture, &image.mask_texture } )
			if ( pending( *binding_pointer ) ) return true;
		for ( const auto &stencil : image.stencils )
			for ( const auto *plane : { &stencil.image, &stencil.mask } )
				if ( pending( plane->texture ) ) return true;
	}
	return false;
}

bool FeSdl3GpuContext::render_surface_frames( SDL_GPUCommandBuffer *command_buffer, std::vector<SDL_GPUBuffer *> *temporary_pbr_buffers )
{
	if ( !command_buffer || !m_blend_pipelines[0][ FeBlend::Alpha ] )
		return true;

	std::unordered_map<const void *, std::size_t> surface_indices;
	surface_indices.reserve( m_frame.surfaces.size() );
	for ( std::size_t i = 0; i < m_frame.surfaces.size(); ++i )
	{
		if ( m_frame.surfaces[i].surface_texture_id )
			surface_indices[ m_frame.surfaces[i].surface_texture_id ] = i;
	}

	std::vector<bool> rendered( m_frame.surfaces.size(), false );
	std::size_t rendered_count = 0;
	while ( rendered_count < m_frame.surfaces.size() )
	{
		bool progress = false;
		for ( std::size_t surface_index = 0; surface_index < m_frame.surfaces.size(); ++surface_index )
		{
			if ( rendered[surface_index] )
				continue;

			const FeRenderSurfaceFrame &surface = m_frame.surfaces[surface_index];
			if ( !surface.surface_texture_id )
			{
				rendered[surface_index] = true;
				++rendered_count;
				progress = true;
				continue;
			}

			bool waiting_on_dependency = false;
			for ( const void *dependency_id : surface.dependencies )
			{
				auto dependency_it = surface_indices.find( dependency_id );
				if ( dependency_it == surface_indices.end() )
					continue;

				const std::size_t dependency_index = dependency_it->second;
				if ( dependency_index != surface_index && !rendered[dependency_index] )
				{
					waiting_on_dependency = true;
					break;
				}
			}

			if ( waiting_on_dependency )
				continue;

			SurfaceEntry &entry = m_surfaces[ surface.surface_texture_id ];
			entry.last_seen_frame = m_frame.frame_number;
			if ( !ensure_surface_target( surface, entry ) )
				return false;
			if ( !restore_surface_color( command_buffer, surface, entry ) )
				return false;

			const bool needs_render =
				!entry.rendered_once ||
				( surface.redraw &&
					( surface.dynamic_content ||
					( entry.last_signature != surface.content_signature ) ||
					!surface.clear ) );

			if ( needs_render )
			{
				SDL_GPUColorTargetInfo color_target = {};
				color_target.texture = entry.msaa_color_texture ? entry.msaa_color_texture : entry.color_texture;
				color_target.mip_level = 0;
				color_target.layer_or_depth_plane = 0;
				color_target.clear_color = SDL_FColor{ 0.0f, 0.0f, 0.0f, 0.0f };
				color_target.load_op =
					( surface.clear || !entry.rendered_once )
						? SDL_GPU_LOADOP_CLEAR
						: SDL_GPU_LOADOP_LOAD;
				color_target.store_op =
					entry.msaa_color_texture
						? SDL_GPU_STOREOP_RESOLVE_AND_STORE
						: SDL_GPU_STOREOP_STORE;
				color_target.resolve_texture = entry.msaa_color_texture ? entry.color_texture : nullptr;
				color_target.resolve_mip_level = 0;
				color_target.resolve_layer = 0;

				SDL_GPUDepthStencilTargetInfo depth_target = {};
				depth_target.texture = entry.depth_texture;
				depth_target.clear_depth = 1.0f;
				depth_target.load_op = SDL_GPU_LOADOP_CLEAR;
				depth_target.store_op = SDL_GPU_STOREOP_STORE;
				depth_target.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
				depth_target.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
				depth_target.cycle = false;
				depth_target.clear_stencil = 0;

				SDL_GPURenderPass *render_pass = SDL_BeginGPURenderPass(
					command_buffer,
					&color_target,
					1,
					entry.depth_texture ? &depth_target : nullptr );
				if ( !render_pass )
					return false;

				bool drew_anything = false;
				bool pending_compositor = false;
				const bool rendered_surface = render_geometry_batch(
					render_pass,
					command_buffer,
					surface.camera,
					surface.width,
					surface.height,
					surface.geometry,
					true,
					entry.depth_texture != nullptr,
					SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
					entry.sample_count,
					true,
					&entry.vertex_buffer,
					&entry.vertex_buffer_size,
					&entry.vertex_signature,
					temporary_pbr_buffers,
					drew_anything, &pending_compositor );
				SDL_EndGPURenderPass( render_pass );

				if ( !rendered_surface )
					return false;

				if ( surface.mipmapped && entry.color_texture )
					generate_surface_mipmaps( command_buffer, m_mipmap_pipeline, m_linear_sampler, entry.color_texture, entry.width, entry.height );

				entry.rendered_once = true;
				entry.last_signature = ( pending_compositor || has_pending_textures( surface ) ) ? 0 : surface.content_signature;
			}

			rendered[surface_index] = true;
			++rendered_count;
			progress = true;
		}

		if ( !progress )
		{
			for ( std::size_t surface_index = 0; surface_index < m_frame.surfaces.size(); ++surface_index )
			{
				if ( rendered[surface_index] )
					continue;

				const FeRenderSurfaceFrame &surface = m_frame.surfaces[surface_index];
				if ( !surface.surface_texture_id )
				{
					rendered[surface_index] = true;
					++rendered_count;
					continue;
				}

				SurfaceEntry &entry = m_surfaces[ surface.surface_texture_id ];
				entry.last_seen_frame = m_frame.frame_number;
				if ( !ensure_surface_target( surface, entry ) )
					return false;
				if ( !restore_surface_color( command_buffer, surface, entry ) )
					return false;

				const bool needs_render =
					!entry.rendered_once ||
					( surface.redraw &&
						( surface.dynamic_content ||
						( entry.last_signature != surface.content_signature ) ||
						!surface.clear ) );

				if ( needs_render )
				{
					SDL_GPUColorTargetInfo color_target = {};
					color_target.texture = entry.msaa_color_texture ? entry.msaa_color_texture : entry.color_texture;
					color_target.mip_level = 0;
					color_target.layer_or_depth_plane = 0;
					color_target.clear_color = SDL_FColor{ 0.0f, 0.0f, 0.0f, 0.0f };
					color_target.load_op =
						( surface.clear || !entry.rendered_once )
							? SDL_GPU_LOADOP_CLEAR
							: SDL_GPU_LOADOP_LOAD;
					color_target.store_op =
						entry.msaa_color_texture
							? SDL_GPU_STOREOP_RESOLVE_AND_STORE
							: SDL_GPU_STOREOP_STORE;
					color_target.resolve_texture = entry.msaa_color_texture ? entry.color_texture : nullptr;
					color_target.resolve_mip_level = 0;
					color_target.resolve_layer = 0;

					SDL_GPUDepthStencilTargetInfo depth_target = {};
					depth_target.texture = entry.depth_texture;
					depth_target.clear_depth = 1.0f;
					depth_target.load_op = SDL_GPU_LOADOP_CLEAR;
					depth_target.store_op = SDL_GPU_STOREOP_STORE;
					depth_target.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
					depth_target.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
					depth_target.cycle = false;
					depth_target.clear_stencil = 0;

					SDL_GPURenderPass *render_pass = SDL_BeginGPURenderPass(
						command_buffer,
						&color_target,
						1,
						entry.depth_texture ? &depth_target : nullptr );
					if ( !render_pass )
						return false;

					bool drew_anything = false;
					bool pending_compositor = false;
					const bool rendered_surface = render_geometry_batch(
						render_pass,
						command_buffer,
						surface.camera,
						surface.width,
						surface.height,
						surface.geometry,
						true,
						entry.depth_texture != nullptr,
						SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
						entry.sample_count,
						true,
						&entry.vertex_buffer,
						&entry.vertex_buffer_size,
						&entry.vertex_signature,
						temporary_pbr_buffers,
						drew_anything, &pending_compositor );
					SDL_EndGPURenderPass( render_pass );

					if ( !rendered_surface )
						return false;

					if ( surface.mipmapped && entry.color_texture )
						generate_surface_mipmaps( command_buffer, m_mipmap_pipeline, m_linear_sampler, entry.color_texture, entry.width, entry.height );

					entry.rendered_once = true;
					entry.last_signature = ( pending_compositor || has_pending_textures( surface ) ) ? 0 : surface.content_signature;
				}

				rendered[surface_index] = true;
				++rendered_count;
			}
		}
	}

	for ( auto it = m_surfaces.begin(); it != m_surfaces.end(); )
	{
		if ( it->second.last_seen_frame != m_frame.frame_number )
		{
			release_surface_target( it->second );
			it = m_surfaces.erase( it );
		}
		else
			++it;
	}

	return true;
}

bool FeSdl3GpuContext::initialize_image_pipeline( SDL_GPUTextureFormat swapchain_format )
{
	if ( !m_device || ( swapchain_format == SDL_GPU_TEXTUREFORMAT_INVALID ) )
		return false;

	ShaderBlob vertex_blob = {};
	ShaderBlob alpha_prepass_blob = {};
	ShaderBlob fragment_blobs[FeBlend::None + 1] = {};
	if ( !compile_shader_blob( "__vertex__", build_builtin_vertex_shader(), true, vertex_blob ) )
	{
		FeLog() << "SDL: initialize_image_pipeline: failed to compile internal vertex shader" << std::endl;
		return false;
	}

	if ( !compile_shader_blob( "__alpha_prepass_fragment__", build_alpha_prepass_fragment_shader(), false, alpha_prepass_blob ) )
	{
		FeLog() << "SDL: initialize_image_pipeline: failed to compile internal alpha prepass shader" << std::endl;
		return false;
	}

	for ( int mode = FeBlend::Alpha; mode <= FeBlend::None; ++mode )
	{
		std::string fragment_source;
		if ( FeBlend::uses_default_shader( mode ) )
			fragment_source = build_fast_builtin_fragment_shader( mode );
		else
			fragment_source = build_builtin_passthrough_fragment_shader();

		if ( fragment_source.empty() ||
			!compile_shader_blob(
				get_builtin_image_fragment_shader_name( mode ),
				fragment_source,
				false,
				fragment_blobs[ mode ] ) )
		{
			std::ostringstream stream;
			stream << "initialize_image_pipeline: failed to compile internal fragment shader for blend mode " << mode;
			FeLog() << "SDL: " << stream.str() << std::endl;
			return false;
		}
	}

	SDL_GPUShaderCreateInfo vertex_info = {};
	vertex_info.code_size = vertex_blob.code.size();
	vertex_info.code = vertex_blob.code.data();
	vertex_info.entrypoint = vertex_blob.entrypoint;
	vertex_info.format = vertex_blob.format;
	vertex_info.stage = SDL_GPU_SHADERSTAGE_VERTEX;
	vertex_info.num_uniform_buffers = 1;

	m_vertex_shader = SDL_CreateGPUShader( m_device, &vertex_info );
	if ( !m_vertex_shader )
	{
		FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUShader failed for vertex shader" << std::endl;
		return false;
	}

	ShaderBlob custom_vertex_blob = {};
	if ( !compile_shader_blob( "__custom_vertex__", build_builtin_custom_vertex_shader(), true, custom_vertex_blob ) )
	{
		FeLog() << "SDL: initialize_image_pipeline: failed to compile internal custom vertex shader" << std::endl;
		return false;
	}

	SDL_GPUShaderCreateInfo custom_vertex_info = vertex_info;
	custom_vertex_info.code_size = custom_vertex_blob.code.size();
	custom_vertex_info.code = custom_vertex_blob.code.data();
	custom_vertex_info.entrypoint = custom_vertex_blob.entrypoint;
	custom_vertex_info.format = custom_vertex_blob.format;

	m_custom_vertex_shader = SDL_CreateGPUShader( m_device, &custom_vertex_info );
	if ( !m_custom_vertex_shader )
	{
		FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUShader failed for custom vertex shader" << std::endl;
		return false;
	}
	ShaderBlob mask_vertex_blob = {};
	if ( !compile_shader_blob( "__mask_vertex__", add_mask_vertex_shader( build_builtin_custom_vertex_shader() ), true, mask_vertex_blob ) )
		return false;
	SDL_GPUShaderCreateInfo mask_vertex_info = custom_vertex_info;
	mask_vertex_info.code_size = mask_vertex_blob.code.size();
	mask_vertex_info.code = mask_vertex_blob.code.data();
	mask_vertex_info.entrypoint = mask_vertex_blob.entrypoint;
	mask_vertex_info.format = mask_vertex_blob.format;
	m_mask_vertex_shader = SDL_CreateGPUShader( m_device, &mask_vertex_info );
	if ( !m_mask_vertex_shader )
	{
		FeLog() << "SDL: initialize_image_pipeline: failed to create mask vertex shader" << std::endl;
		return false;
	}

	SDL_GPUShaderCreateInfo fragment_info = {};
	fragment_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
	fragment_info.num_samplers = 1;

	fragment_info.code_size = alpha_prepass_blob.code.size();
	fragment_info.code = alpha_prepass_blob.code.data();
	fragment_info.entrypoint = alpha_prepass_blob.entrypoint;
	fragment_info.format = alpha_prepass_blob.format;
	m_alpha_prepass_shader = SDL_CreateGPUShader( m_device, &fragment_info );
	if ( !m_alpha_prepass_shader )
	{
		FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUShader failed for alpha prepass shader" << std::endl;
		release_image_pipeline();
		return false;
	}

	for ( int mode = FeBlend::Alpha; mode <= FeBlend::None; ++mode )
	{
		const ShaderBlob &blob = fragment_blobs[ mode ];
		fragment_info.code_size = blob.code.size();
		fragment_info.code = blob.code.data();
		fragment_info.entrypoint = blob.entrypoint;
		fragment_info.format = blob.format;
		m_fragment_shaders[ mode ] = SDL_CreateGPUShader( m_device, &fragment_info );
		if ( !m_fragment_shaders[ mode ] )
		{
			std::ostringstream stream;
			stream << "initialize_image_pipeline: SDL_CreateGPUShader failed for blend mode " << mode;
			FeLog() << "SDL: " << stream.str() << std::endl;
			release_image_pipeline();
			return false;
		}
	}

	m_linear_sampler = create_sampler(
		SDL_GPU_FILTER_LINEAR,
		SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
		SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
		false,
		true );
	if ( !m_linear_sampler )
	{
		FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUSampler failed for linear sampler" << std::endl;
		release_image_pipeline();
		return false;
	}

	m_linear_repeat_sampler = create_sampler(
		SDL_GPU_FILTER_LINEAR,
		SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
		SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
		false,
		true );
	if ( !m_linear_repeat_sampler )
	{
		FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUSampler failed for linear repeat sampler" << std::endl;
		release_image_pipeline();
		return false;
	}

	m_linear_cubemap_sampler = create_sampler(
		SDL_GPU_FILTER_LINEAR,
		SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
		SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
		SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
		false,
		true );
	if ( !m_linear_cubemap_sampler )
	{
		FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUSampler failed for linear cubemap sampler" << std::endl;
		release_image_pipeline();
		return false;
	}

	m_linear_mipmap_sampler = create_sampler(
		SDL_GPU_FILTER_LINEAR,
		SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
		SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
		true,
		true );
	if ( !m_linear_mipmap_sampler )
	{
		FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUSampler failed for linear mipmap sampler" << std::endl;
		release_image_pipeline();
		return false;
	}

	m_linear_mipmap_repeat_sampler = create_sampler(
		SDL_GPU_FILTER_LINEAR,
		SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
		SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
		true,
		true );
	if ( !m_linear_mipmap_repeat_sampler )
	{
		FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUSampler failed for linear mipmap repeat sampler" << std::endl;
		release_image_pipeline();
		return false;
	}

	m_linear_mipmap_cubemap_sampler = create_sampler(
		SDL_GPU_FILTER_LINEAR,
		SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
		SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
		SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
		true,
		true );
	if ( !m_linear_mipmap_cubemap_sampler )
	{
		FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUSampler failed for linear mipmap cubemap sampler" << std::endl;
		release_image_pipeline();
		return false;
	}

	m_isotropic_mipmap_sampler = create_sampler(
		SDL_GPU_FILTER_LINEAR,
		SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
		SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
		true, true, false );
	m_isotropic_mipmap_repeat_sampler = create_sampler(
		SDL_GPU_FILTER_LINEAR,
		SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
		SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
		true, true, false );
	m_isotropic_mipmap_cubemap_sampler = create_sampler(
		SDL_GPU_FILTER_LINEAR,
		SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
		SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
		SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
		true, true, false );
	if ( !m_isotropic_mipmap_sampler || !m_isotropic_mipmap_repeat_sampler || !m_isotropic_mipmap_cubemap_sampler )
	{
		FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUSampler failed for isotropic mipmap sampler" << std::endl;
		release_image_pipeline();
		return false;
	}

	for ( int aniso = 0; aniso < 2; ++aniso )
	{
		m_font_mipmap_samplers[aniso] = create_sampler(
			SDL_GPU_FILTER_LINEAR, SDL_GPU_SAMPLERMIPMAPMODE_LINEAR,
			SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, true, true, aniso != 0, FE_FONT_LOD_BIAS );
		if ( !m_font_mipmap_samplers[aniso] )
		{
			FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUSampler failed for font mipmap sampler" << std::endl;
			release_image_pipeline();
			return false;
		}
	}
	m_nearest_sampler = create_sampler(
		SDL_GPU_FILTER_NEAREST,
		SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
		SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
		false,
		false );
	if ( !m_nearest_sampler )
	{
		FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUSampler failed for nearest sampler" << std::endl;
		release_image_pipeline();
		return false;
	}

	m_nearest_repeat_sampler = create_sampler(
		SDL_GPU_FILTER_NEAREST,
		SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
		SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
		false,
		false );
	if ( !m_nearest_repeat_sampler )
	{
		FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUSampler failed for nearest repeat sampler" << std::endl;
		release_image_pipeline();
		return false;
	}

	m_nearest_mipmap_sampler = create_sampler(
		SDL_GPU_FILTER_NEAREST,
		SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
		SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
		true,
		false );
	if ( !m_nearest_mipmap_sampler )
	{
		FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUSampler failed for nearest mipmap sampler" << std::endl;
		release_image_pipeline();
		return false;
	}

	m_nearest_mipmap_repeat_sampler = create_sampler(
		SDL_GPU_FILTER_NEAREST,
		SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
		SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
		true,
		false );
	if ( !m_nearest_mipmap_repeat_sampler )
	{
		FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUSampler failed for nearest mipmap repeat sampler" << std::endl;
		release_image_pipeline();
		return false;
	}

	SDL_GPUVertexBufferDescription vertex_buffer = {};
	vertex_buffer.slot = 0;
	vertex_buffer.pitch = sizeof( FeRenderVertex );
	vertex_buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
	vertex_buffer.instance_step_rate = 0;

	SDL_GPUVertexAttribute attributes[6] = {};
	attributes[0].location = 0;
	attributes[0].buffer_slot = 0;
	attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
	attributes[0].offset = offsetof( FeRenderVertex, x );
	attributes[1].location = 1;
	attributes[1].buffer_slot = 0;
	attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
	attributes[1].offset = offsetof( FeRenderVertex, u );
	attributes[2].location = 2;
	attributes[2].buffer_slot = 0;
	attributes[2].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
	attributes[2].offset = offsetof( FeRenderVertex, r );
	attributes[3].location = 3;
	attributes[3].buffer_slot = 0;
	attributes[3].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
	attributes[3].offset = offsetof( FeRenderVertex, u1 );
	attributes[4].location = 4;
	attributes[4].buffer_slot = 0;
	attributes[4].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
	attributes[4].offset = offsetof( FeRenderVertex, nx );
	attributes[5].location = 5;
	attributes[5].buffer_slot = 0;
	attributes[5].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[5].offset = offsetof( FeRenderVertex, tx );

	SDL_GPUColorTargetDescription color_target = {};
	color_target.format = swapchain_format;

	SDL_GPUColorTargetDescription alpha_prepass_target = {};
	alpha_prepass_target.format = swapchain_format;
	alpha_prepass_target.blend_state.enable_color_write_mask = true;
	alpha_prepass_target.blend_state.color_write_mask = 0;
	alpha_prepass_target.blend_state.enable_blend = false;

	SDL_GPUGraphicsPipelineCreateInfo pipeline_info = {};
	pipeline_info.vertex_shader = m_vertex_shader;
	pipeline_info.vertex_input_state.vertex_buffer_descriptions = &vertex_buffer;
	pipeline_info.vertex_input_state.num_vertex_buffers = 1;
	pipeline_info.vertex_input_state.vertex_attributes = attributes;
	pipeline_info.vertex_input_state.num_vertex_attributes = 6;
	pipeline_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	pipeline_info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
	pipeline_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
	pipeline_info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
	pipeline_info.rasterizer_state.enable_depth_clip = true;
	pipeline_info.multisample_state.sample_count = m_sample_count;
	pipeline_info.multisample_state.sample_mask = 0;
	pipeline_info.target_info.color_target_descriptions = &color_target;
	pipeline_info.target_info.num_color_targets = 1;

	SDL_GPUGraphicsPipelineCreateInfo alpha_prepass_info = pipeline_info;
	alpha_prepass_info.fragment_shader = m_alpha_prepass_shader;
	alpha_prepass_info.target_info.color_target_descriptions = &alpha_prepass_target;
	configure_pipeline_depth_state( alpha_prepass_info, DepthPipelineWrite );
	m_alpha_prepass_pipeline = create_pipeline( alpha_prepass_info );
	if ( !m_alpha_prepass_pipeline )
	{
		FeLog() << "SDL: initialize_image_pipeline: SDL_CreateGPUGraphicsPipeline failed for alpha prepass" << std::endl;
		release_image_pipeline();
		return false;
	}

	for ( int z = 0; z < DepthPipelineCount; ++z )
	{
		configure_pipeline_depth_state( pipeline_info, z );
		for ( int mode = FeBlend::Alpha; mode <= FeBlend::None; ++mode )
		{
			color_target.blend_state = make_gpu_blend_state( mode );
			pipeline_info.fragment_shader = m_fragment_shaders[ mode ];
			pipeline_info.target_info.color_target_descriptions = &color_target;
			m_blend_pipelines[ z ][ mode ] = create_pipeline( pipeline_info );
			if ( !m_blend_pipelines[ z ][ mode ] )
			{
				std::ostringstream stream;
				stream << "initialize_image_pipeline: SDL_CreateGPUGraphicsPipeline failed for blend mode " << mode;
				FeLog() << "SDL: " << stream.str() << std::endl;
				release_image_pipeline();
				return false;
			}
		}
	}

	FeDebug() << "SDL: initialize_image_pipeline: success" << std::endl;
	return true;
}

bool FeSdl3GpuContext::initialize_pbr_pipeline( SDL_GPUTextureFormat swapchain_format )
{
	if ( !m_device || ( swapchain_format == SDL_GPU_TEXTUREFORMAT_INVALID ) )
		return false;

	ShaderBlob vertex_blob = {};
	ShaderBlob fragment_blob = {};
	ShaderBlob prepass_fragment_blob = {};
	if ( !compile_shader_blob( "__pbr_vertex__", build_pbr_vertex_shader(), true, vertex_blob ) )
	{
		FeLog() << "SDL: initialize_pbr_pipeline: failed to compile internal vertex shader" << std::endl;
		return false;
	}

	if ( !compile_shader_blob( "__pbr_fragment__", build_pbr_fragment_shader(), false, fragment_blob ) )
	{
		FeLog() << "SDL: initialize_pbr_pipeline: failed to compile internal fragment shader" << std::endl;
		return false;
	}

	if ( !compile_shader_blob( "__pbr_prepass_fragment__", build_pbr_prepass_fragment_shader(), false, prepass_fragment_blob ) )
	{
		FeLog() << "SDL: initialize_pbr_pipeline: failed to compile internal prepass fragment shader" << std::endl;
		return false;
	}

	SDL_GPUShaderCreateInfo vertex_info = {};
	vertex_info.code_size = vertex_blob.code.size();
	vertex_info.code = vertex_blob.code.data();
	vertex_info.entrypoint = vertex_blob.entrypoint;
	vertex_info.format = vertex_blob.format;
	vertex_info.stage = SDL_GPU_SHADERSTAGE_VERTEX;
	vertex_info.num_uniform_buffers = 1;

	m_pbr_vertex_shader = SDL_CreateGPUShader( m_device, &vertex_info );
	if ( !m_pbr_vertex_shader )
	{
		FeLog() << "SDL: initialize_pbr_pipeline: SDL_CreateGPUShader failed for vertex shader" << std::endl;
		release_pbr_pipeline();
		return false;
	}

	SDL_GPUShaderCreateInfo fragment_info = {};
	fragment_info.code_size = fragment_blob.code.size();
	fragment_info.code = fragment_blob.code.data();
	fragment_info.entrypoint = fragment_blob.entrypoint;
	fragment_info.format = fragment_blob.format;
	fragment_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
	fragment_info.num_uniform_buffers = 1;
	fragment_info.num_samplers = FE_RENDER_PBR_TEXTURE_COUNT;

	m_pbr_fragment_shader = SDL_CreateGPUShader( m_device, &fragment_info );
	if ( !m_pbr_fragment_shader )
	{
		FeLog() << "SDL: initialize_pbr_pipeline: SDL_CreateGPUShader failed for fragment shader" << std::endl;
		release_pbr_pipeline();
		return false;
	}

	SDL_GPUShaderCreateInfo prepass_fragment_info = {};
	prepass_fragment_info.code_size = prepass_fragment_blob.code.size();
	prepass_fragment_info.code = prepass_fragment_blob.code.data();
	prepass_fragment_info.entrypoint = prepass_fragment_blob.entrypoint;
	prepass_fragment_info.format = prepass_fragment_blob.format;
	prepass_fragment_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
	prepass_fragment_info.num_uniform_buffers = 1;
	prepass_fragment_info.num_samplers = 1;

	m_pbr_prepass_fragment_shader = SDL_CreateGPUShader( m_device, &prepass_fragment_info );
	if ( !m_pbr_prepass_fragment_shader )
	{
		FeLog() << "SDL: initialize_pbr_pipeline: SDL_CreateGPUShader failed for prepass fragment shader" << std::endl;
		release_pbr_pipeline();
		return false;
	}

	SDL_GPUVertexBufferDescription vertex_buffers[2] = {};
	vertex_buffers[0].slot = 0;
	vertex_buffers[0].pitch = sizeof( FeRenderVertex );
	vertex_buffers[0].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
	vertex_buffers[0].instance_step_rate = 0;
	vertex_buffers[1].slot = 1;
	vertex_buffers[1].pitch = sizeof( PbrInstanceEntry );
	vertex_buffers[1].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
	vertex_buffers[1].instance_step_rate = 0;

	SDL_GPUVertexAttribute attributes[13] = {};
	attributes[0].location = 0;
	attributes[0].buffer_slot = 0;
	attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
	attributes[0].offset = offsetof( FeRenderVertex, x );
	attributes[1].location = 1;
	attributes[1].buffer_slot = 0;
	attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
	attributes[1].offset = offsetof( FeRenderVertex, u );
	attributes[2].location = 2;
	attributes[2].buffer_slot = 0;
	attributes[2].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
	attributes[2].offset = offsetof( FeRenderVertex, r );
	attributes[3].location = 3;
	attributes[3].buffer_slot = 0;
	attributes[3].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
	attributes[3].offset = offsetof( FeRenderVertex, u1 );
	attributes[4].location = 4;
	attributes[4].buffer_slot = 0;
	attributes[4].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
	attributes[4].offset = offsetof( FeRenderVertex, nx );
	attributes[5].location = 5;
	attributes[5].buffer_slot = 0;
	attributes[5].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[5].offset = offsetof( FeRenderVertex, tx );
	attributes[6].location = 6;
	attributes[6].buffer_slot = 1;
	attributes[6].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[6].offset = offsetof( PbrInstanceEntry, model ) + ( 0 * sizeof( float ) * 4 );
	attributes[7].location = 7;
	attributes[7].buffer_slot = 1;
	attributes[7].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[7].offset = offsetof( PbrInstanceEntry, model ) + ( 1 * sizeof( float ) * 4 );
	attributes[8].location = 8;
	attributes[8].buffer_slot = 1;
	attributes[8].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[8].offset = offsetof( PbrInstanceEntry, model ) + ( 2 * sizeof( float ) * 4 );
	attributes[9].location = 9;
	attributes[9].buffer_slot = 1;
	attributes[9].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[9].offset = offsetof( PbrInstanceEntry, model ) + ( 3 * sizeof( float ) * 4 );
	attributes[10].location = 10;
	attributes[10].buffer_slot = 1;
	attributes[10].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[10].offset = offsetof( PbrInstanceEntry, normal_matrix ) + ( 0 * sizeof( float ) * 4 );
	attributes[11].location = 11;
	attributes[11].buffer_slot = 1;
	attributes[11].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[11].offset = offsetof( PbrInstanceEntry, normal_matrix ) + ( 1 * sizeof( float ) * 4 );
	attributes[12].location = 12;
	attributes[12].buffer_slot = 1;
	attributes[12].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
	attributes[12].offset = offsetof( PbrInstanceEntry, normal_matrix ) + ( 2 * sizeof( float ) * 4 );

	SDL_GPUColorTargetDescription color_target = {};
	color_target.format = swapchain_format;
	SDL_GPUColorTargetDescription prepass_target = {};
	prepass_target.format = swapchain_format;
	prepass_target.blend_state.enable_color_write_mask = true;
	prepass_target.blend_state.color_write_mask = 0;
	prepass_target.blend_state.enable_blend = false;

	SDL_GPUGraphicsPipelineCreateInfo pipeline_info = {};
	pipeline_info.vertex_shader = m_pbr_vertex_shader;
	pipeline_info.fragment_shader = m_pbr_fragment_shader;
	pipeline_info.vertex_input_state.vertex_buffer_descriptions = vertex_buffers;
	pipeline_info.vertex_input_state.num_vertex_buffers = 2;
	pipeline_info.vertex_input_state.vertex_attributes = attributes;
	pipeline_info.vertex_input_state.num_vertex_attributes = 13;
	pipeline_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	pipeline_info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
	pipeline_info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_CLOCKWISE;
	pipeline_info.rasterizer_state.enable_depth_clip = true;
	pipeline_info.multisample_state.sample_count = m_sample_count;
	pipeline_info.multisample_state.sample_mask = 0;
	pipeline_info.target_info.color_target_descriptions = &color_target;
	pipeline_info.target_info.num_color_targets = 1;

	SDL_GPUGraphicsPipelineCreateInfo prepass_info = pipeline_info;
	prepass_info.fragment_shader = m_pbr_prepass_fragment_shader;
	prepass_info.target_info.color_target_descriptions = &prepass_target;
	configure_pipeline_depth_state( prepass_info, DepthPipelineWrite );
	for ( int double_sided = 0; double_sided < 2; ++double_sided )
	{
		prepass_info.rasterizer_state.cull_mode =
			double_sided ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK;
		m_pbr_prepass_pipelines[ double_sided ] =
			create_pipeline( prepass_info );
		if ( !m_pbr_prepass_pipelines[ double_sided ] )
		{
			FeLog() << "SDL: initialize_pbr_pipeline: SDL_CreateGPUGraphicsPipeline failed for pbr alpha prepass" << std::endl;
			release_pbr_pipeline();
			return false;
		}
	}

	for ( int depth_mode = 0; depth_mode < DepthPipelineCount; ++depth_mode )
	{
		configure_pipeline_depth_state( pipeline_info, depth_mode );
		for ( int blend_index = 0; blend_index < 2; ++blend_index )
		{
			color_target.blend_state = make_gpu_blend_state( blend_index == 1 ? FeBlend::Alpha : FeBlend::None );
			pipeline_info.target_info.color_target_descriptions = &color_target;
			for ( int double_sided = 0; double_sided < 2; ++double_sided )
			{
				pipeline_info.rasterizer_state.cull_mode =
					double_sided ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK;
				m_pbr_pipelines[ depth_mode ][ blend_index ][ double_sided ] =
					create_pipeline( pipeline_info );
				if ( !m_pbr_pipelines[ depth_mode ][ blend_index ][ double_sided ] )
				{
					FeLog() << "SDL: initialize_pbr_pipeline: SDL_CreateGPUGraphicsPipeline failed" << std::endl;
					release_pbr_pipeline();
					return false;
				}
			}
		}
	}

	FeDebug() << "SDL: initialize_pbr_pipeline: success" << std::endl;
	return true;
}

SDL_Window *FeSdl3GpuContext::get_window() const
{
	return m_window;
}

SDL_GPUDevice *FeSdl3GpuContext::get_device() const
{
	return m_device;
}

void *FeSdl3GpuContext::get_native_window_handle() const
{
	if ( !m_window )
		return nullptr;

#if defined( SDL_PLATFORM_WINDOWS ) || defined( SDL_PLATFORM_LINUX )
	SDL_PropertiesID props = SDL_GetWindowProperties( m_window );
	if ( !props )
		return nullptr;

#if defined( SDL_PLATFORM_WINDOWS )
	return SDL_GetPointerProperty( props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr );
#else
	return reinterpret_cast<void *>(
		static_cast<std::uintptr_t>(
			SDL_GetNumberProperty( props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0 ) ) );
#endif
#else
	return nullptr;
#endif
}
