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

#ifndef FE_SDL3_GPU_HPP
#define FE_SDL3_GPU_HPP

#include "fe_renderer.hpp"
#include "fe_blend.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <memory>
#include <future>
#include <vector>
#include <map>
#include <tuple>
class FeImage;
class FeMedia;
class FeImageLoaderEntry;
struct FeImageTexture;

class FeSdl3GpuContext
{
public:
	struct FrameStats
	{
		bool executed;
		bool acquired_swapchain;
		bool depth_ready;
		bool pipeline_ready;
		bool draw_ready;
		unsigned long long submitted_frames;
		int last_viewport_width;
		int last_viewport_height;
	};

	FeSdl3GpuContext();
	~FeSdl3GpuContext();

	void submit_frame( FeRenderFrame frame );
	FeRenderFrame take_frame();
	const FeRenderFrame &get_frame() const;
	std::size_t get_texture_count() const;
	bool execute_frame( const std::vector<FeRenderGeometry> *overlay_geometry = nullptr );
	enum FrameStatus { FrameReady, FramePending, FrameUnavailable };
	FrameStatus acquire_frame( bool wait = false );
	const FrameStats &get_frame_stats() const;
	bool is_available() const;
	bool uses_present_wait();
	bool set_frame_queue_size( int size );
	int get_frame_queue_size() const { return m_frame_queue_size; }
	bool prepare_shader( const FeShader *, bool mask=false, int blend_mode=FeBlend::Alpha );
	void prepare_static_shaders( int antialiasing, int anisotropic );
	bool prepare_compositors( const FePerspectiveCamera &, int width, int height,
		const std::vector<FeRenderGeometry> &, bool prepare_variants, unsigned long long frame_number );
	bool should_present() const;
	bool has_submitted_frame() const;
	enum TextureStatus { TexturePending, TextureReady, TextureFailed };
	TextureStatus texture_status( const FeRenderTextureBinding &, bool current_content = true ) const;
	bool prepare_textures( const std::vector<FeRenderTextureBinding> &, unsigned long long frame_number );
	bool capture_frame_rgba( std::vector<std::uint8_t> &pixels, int &width, int &height );
	bool capture_surface_rgba( const void *surface_texture_id, std::vector<std::uint8_t> &pixels, int &width, int &height );
	bool save_screenshot( const std::string &filename );
	void clear_layout_resources();
	bool present_blank_frame();
	bool ensure_video_subsystem();
	bool initialize( bool debug_mode = false, const char *driver_name = nullptr );
	void shutdown();
	bool wrap_native_window( void *native_window_handle, int width, int height );
	bool claim_window( SDL_Window *window );
	void release_window();
	SDL_Window *get_window() const;
	SDL_GPUDevice *get_device() const;
	void *get_native_window_handle() const;

private:
	static constexpr int DepthPipelineCount = 4;
	void release_frame();
	struct CustomShaderEntry;
	struct BuiltinShaderEntry;
	struct PbrCustomShaderEntry;

	struct TextureEntry
	{
		float width;
		float height;
		bool mipmapped;
		bool cube_map;
		unsigned long long last_seen_frame;
		unsigned long long last_upload_frame;
		unsigned long long last_upload_content_version;
		SDL_GPUTexture *gpu_texture;
		SDL_GPUTextureCreateInfo texture_info = {};
		SDL_GPUTransferBuffer *transfer_buffer = nullptr;
		Uint32 transfer_buffer_size = 0;
		unsigned long long transfer_serial = 0;
		unsigned long long media_id = 0;
		bool upload_pending = false;
		std::shared_ptr<FeImageLoaderEntry> image_source;
		std::shared_ptr<FeImageTexture> image_texture;
	};
	struct VideoUpload
	{
		FeMedia *media;
		TextureEntry *entry;
		void *pixels;
		std::size_t size;
		unsigned int width;
		unsigned int height;
		SDL_GPUCommandBuffer *command_buffer;
		bool copied = false;
		void copy();
	};
	struct VideoUploadWorkers;
	std::unique_ptr<VideoUploadWorkers> m_video_upload_workers;
	std::vector<VideoUpload> m_video_uploads;
	SDL_GPUFence *m_texture_upload_fence = nullptr;
	unsigned long long m_texture_upload_serial = 0;
	unsigned long long m_completed_texture_upload_serial = 0;

	struct GeometryBufferEntry
	{
		unsigned long long last_seen_frame;
		std::size_t vertex_count;
		SDL_GPUBuffer *vertex_buffer;
		Uint32 vertex_buffer_size;

		GeometryBufferEntry()
			: last_seen_frame( 0 ),
			  vertex_count( 0 ),
			  vertex_buffer( nullptr ),
			  vertex_buffer_size( 0 )
		{
		}
	};

	struct PreparedImage
	{
		const FeRenderGeometry *geometry;
		SDL_GPUTexture *cutout_texture;
		SDL_GPUTexture *gpu_texture;
		SDL_GPUTexture *pbr_textures[FE_RENDER_PBR_TEXTURE_COUNT];
		std::size_t first_vertex;
		std::size_t vertex_count;
		int blend_mode;
		bool zbuffer;
		bool translucent_depth;
		bool translucent_depth_prepass;
		bool object_pbr;
		bool texture_repeated;
		bool texture_smooth;
		bool texture_mipmap;
		CustomShaderEntry *custom_shader;
		BuiltinShaderEntry *builtin_shader;
		PbrCustomShaderEntry *pbr_custom_shader;
		const FeRenderVertex *external_vertices;
		const void *external_vertex_id;
		Uint32 pbr_instance_first;
		Uint32 pbr_instance_count;
		bool pbr_instance_head;
		bool skip_mask = false;
	};

	struct PbrInstanceEntry
	{
		float model[16];
		float normal_matrix[3][4];
	};

	struct PipelineEntry
	{
		SDL_GPUGraphicsPipelineCreateInfo info;
		std::vector<SDL_GPUVertexBufferDescription> buffers;
		std::vector<SDL_GPUVertexAttribute> attributes;
		std::vector<SDL_GPUColorTargetDescription> colors;
		std::map<std::tuple<SDL_GPUTextureFormat, SDL_GPUSampleCount, bool>, SDL_GPUGraphicsPipeline *> variants;
	};

	struct SurfaceEntry
	{
		unsigned long long last_seen_frame;
		int width;
		int height;
		bool mipmapped;
		bool rendered_once;
		bool restore_color;
		std::uint64_t vertex_signature;
		std::uint64_t last_signature;
		SDL_GPUTexture *color_texture;
		SDL_GPUTexture *msaa_color_texture;
		SDL_GPUTexture *depth_texture;
		SDL_GPUSampleCount sample_count;
		SDL_GPUBuffer *vertex_buffer;
		Uint32 vertex_buffer_size;
	};

	struct CustomUniformBinding
	{
		std::string name;
		std::string type;
		std::string default_value;
		int slot;
		int components;
		bool compositor_source = false;

		CustomUniformBinding() : slot( 0 ), components( 0 ) {}
	};

	struct CustomVaryingBinding
	{
		std::string type;
		std::string name;
		int location;

		CustomVaryingBinding() : location( 0 ) {}
	};

	struct CustomSamplerBinding
	{
		std::string name;
		int slot;
		bool current_texture;
		int coverage_texture = 0;
		int stencil_texture = 0;
		bool mask_texture = false;
		bool compositor_source = false;
		FeImage *image;

		CustomSamplerBinding() : slot( 0 ), current_texture( false ), image( nullptr ) {}
	};

	struct FragmentShaderSource
	{
		std::string path;
		std::string code;
		bool custom = false;
	};

	struct FragmentShaderSpec
	{
		FragmentShaderSource image;
		FragmentShaderSource compositor;
		bool composited = false;
		bool masked = false;
		bool custom_shader = false;
		bool font_coverage = false;
		bool mask_mesh = false;
		int blend_mode = 0;
		int cutout_mode = 0;
		std::size_t stencil_count = 0;
		bool stencil_sample_rate = false;
	};

	struct PipelineJob
	{
		struct Item
		{
			int depth, blend;
			PipelineEntry entry;
			SDL_GPUGraphicsPipeline *pipeline = nullptr;
		};
		std::vector<Item> items;
		std::vector<CustomUniformBinding> fragment_uniforms;
		std::vector<CustomSamplerBinding> fragment_samplers;
		SDL_GPUShader *vertex_shader = nullptr, *fragment_shader = nullptr;
		bool success = false;
		std::promise<void> finished;
		std::future<void> ready = finished.get_future();
	};

	struct CustomShaderEntry
	{
		std::string source_path;
		unsigned long long source_stamp;
		unsigned long long vertex_source_stamp;
		unsigned long long compositor_source_stamp = 0;
		bool uses_current_texture;
		bool has_custom_vertex;
		bool uses_cutout;
		bool fast_current_texture_only;
		bool compile_failed;
		bool compiling = false;
		std::shared_ptr<void> fragment_compile, vertex_compile;
		std::shared_ptr<PipelineJob> pipeline_job;
		Uint8 black_center_mask = 0;
		SDL_GPUShader *vertex_shader;
		SDL_GPUShader *fragment_shader;
		SDL_GPUGraphicsPipeline *blend_pipelines[DepthPipelineCount][FeBlend::None + 1];
		SDL_GPUGraphicsPipeline *mask_prepass_pipeline = nullptr;
		SDL_GPUShader *prepass_fragment_shader = nullptr;
		std::vector<CustomUniformBinding> vertex_uniforms;
		std::vector<CustomUniformBinding> fragment_uniforms;
		std::vector<CustomSamplerBinding> fragment_samplers;

		CustomShaderEntry()
			: source_stamp( 0 ),
			  vertex_source_stamp( 0 ),
			  uses_current_texture( false ),
			  has_custom_vertex( false ),
			  uses_cutout( false ),
			  fast_current_texture_only( false ),
			  compile_failed( false ),
			  vertex_shader( nullptr ),
			  fragment_shader( nullptr )
		{
			for ( int z = 0; z < DepthPipelineCount; ++z )
				for ( int i = 0; i <= FeBlend::None; ++i )
					blend_pipelines[ z ][ i ] = nullptr;
		}
	};

	struct PbrCustomShaderEntry
	{
		std::string source_path;
		unsigned long long source_stamp;
		bool compile_failed;
		bool compiling = false;
		std::shared_ptr<void> fragment_compile;
		SDL_GPUShader *fragment_shader;
		SDL_GPUGraphicsPipeline *pbr_pipelines[DepthPipelineCount][2][2];
		SDL_GPUGraphicsPipeline *stencil_prepass_pipelines[2] = {};
		SDL_GPUShader *prepass_fragment_shader = nullptr;
		std::vector<CustomUniformBinding> fragment_uniforms;
		std::vector<CustomSamplerBinding> fragment_samplers;

		PbrCustomShaderEntry()
			: source_stamp( 0 ),
			  compile_failed( false ),
			  fragment_shader( nullptr )
		{
			for ( int z = 0; z < DepthPipelineCount; ++z )
				for ( int blend = 0; blend < 2; ++blend )
					for ( int sided = 0; sided < 2; ++sided )
						pbr_pipelines[ z ][ blend ][ sided ] = nullptr;
		}
	};

	struct BuiltinShaderEntry
	{
		std::string source_id;
		SDL_GPUShader *fragment_shader;
		SDL_GPUGraphicsPipeline *blend_pipelines[DepthPipelineCount][FeBlend::None + 1];

		BuiltinShaderEntry()
			: fragment_shader( nullptr )
		{
			for ( int z = 0; z < DepthPipelineCount; ++z )
				for ( int i = 0; i <= FeBlend::None; ++i )
					blend_pipelines[z][i] = nullptr;
		}
	};

	bool sync_textures( const std::vector<FeRenderGeometry> *extra_geometry = nullptr,
		const std::vector<FeRenderTextureBinding> *preloads = nullptr, unsigned long long frame_number = 0 );
	void clear_textures();
	void clear_geometry_buffers();
	void build_prepared_images();
	void prepare_geometry_batch(
		const std::vector<FeRenderGeometry> &geometry,
		bool use_surface_targets,
		std::vector<PreparedImage> &prepared_images,
		std::vector<FeRenderVertex> &vertex_stream );
	void release_texture( TextureEntry &entry );
	void retire_texture( TextureEntry &entry );
	bool use_image_texture( TextureEntry &entry, bool blocking );
	bool upload_texture( const void *texture_id, int texture_source_type, TextureEntry &entry,
		SDL_GPUCommandBuffer *command_buffer = nullptr, bool blocking=false, bool premultiplied=false );
	bool submit_texture_upload( TextureEntry &entry, unsigned int source_width, unsigned int source_height, SDL_GPUCommandBuffer *command_buffer, SDL_GPUTransferBuffer *direct_transfer = nullptr );
	bool flush_video_uploads();
	bool submit_texture_commands( SDL_GPUCommandBuffer *command_buffer );
	void reset_media_texture( const FeMedia *media, TextureEntry &entry );
	void release_white_texture();
	bool ensure_white_texture();
	void release_white_cube_texture();
	bool ensure_white_cube_texture();
	void release_vertex_buffer();
	void release_pbr_instance_buffer();
	bool upload_gpu_vertex_buffer_data( const void *data, Uint32 size, SDL_GPUBuffer *&buffer, Uint32 &buffer_size );
	bool upload_gpu_vertex_buffer_data( SDL_GPUCommandBuffer *command_buffer, const void *data, Uint32 size, SDL_GPUBuffer *&buffer, Uint32 &buffer_size );
	bool flush_vertex_uploads();
	bool upload_vertex_buffer();
	bool upload_vertex_buffer( const FeRenderVertex *vertices, std::size_t vertex_count, SDL_GPUBuffer *&buffer, Uint32 &buffer_size );
	bool upload_vertex_buffer( const std::vector<FeRenderVertex> &vertices, SDL_GPUBuffer *&buffer, Uint32 &buffer_size );
	void release_geometry_buffer( GeometryBufferEntry &entry );
	bool ensure_geometry_vertex_buffer( const PreparedImage &image, SDL_GPUBuffer *&buffer );
	bool can_instance_pbr_images( const PreparedImage &lhs, const PreparedImage &rhs ) const;
	std::uint64_t compute_pbr_instance_batch_hash( const PreparedImage &image ) const;
	void build_pbr_instance_batches( std::vector<PreparedImage> &prepared_images, std::vector<PbrInstanceEntry> &instance_data ) const;
	int get_requested_anisotropy() const;
	bool update_anisotropy();
	SDL_GPUSampler *create_sampler( SDL_GPUFilter filter, SDL_GPUSamplerMipmapMode mipmap_mode, SDL_GPUSamplerAddressMode address_mode, bool mipmapped, bool smooth, bool aniso = true, float lod_bias = 0.f );
	SDL_GPUSampler *create_sampler( SDL_GPUFilter filter, SDL_GPUSamplerMipmapMode mipmap_mode, SDL_GPUSamplerAddressMode address_mode_u, SDL_GPUSamplerAddressMode address_mode_v, bool mipmapped, bool smooth, bool aniso = true, float lod_bias = 0.f );
	SDL_GPUSampler *get_image_sampler( bool smooth, bool repeated, bool mipmapped, bool aniso, bool font = false ) const;
	SDL_GPUSampleCount get_requested_sample_count() const;
	SDL_GPUSampleCount pick_sample_count( SDL_GPUTextureFormat swapchain_format ) const;
	bool update_sample_count( SDL_GPUTextureFormat swapchain_format );
	bool uses_multisampling() const;
	void release_color_target();
	bool ensure_color_target( int width, int height );
	void release_depth_target();
	bool ensure_depth_target( int width, int height, bool required );
	void release_surfaces();
	void release_surface_target( SurfaceEntry &entry );
	bool ensure_surface_target( const FeRenderSurfaceFrame &surface, SurfaceEntry &entry );
	void release_custom_shaders();
	void release_custom_shader( CustomShaderEntry &entry );
	void release_pbr_custom_shaders();
	void release_pbr_custom_shader( PbrCustomShaderEntry &entry );
	void release_builtin_shaders();
	void release_builtin_shader( BuiltinShaderEntry &entry );
	CustomShaderEntry *get_custom_shader_entry( const FeRenderGeometry &image, bool *pending = nullptr );
	CustomShaderEntry *get_mask_shader_entry( const FeRenderGeometry &image );
	CustomShaderEntry *get_compositor_shader_entry( const FeRenderGeometry &image, const FeRenderGeometry &source, int flags, bool *pending, bool blocking=false );
	struct CompositorPlan
	{
		std::vector<int> pairs, overlays;
		std::vector<CustomShaderEntry *> shaders, centers;
	};
	void build_compositor_batch( const FePerspectiveCamera &, int width, int height,
		const std::vector<PreparedImage> &, const std::vector<FeRenderVertex> &,
		std::vector<int> &, std::vector<int> &, std::vector<CustomShaderEntry *> &,
		std::vector<CustomShaderEntry *> &, bool *, bool prepare_variants );
	bool compositor_samplers_ready( const PreparedImage &frame, const PreparedImage &source, const CustomShaderEntry &shader );
	void prepare_pipelines( SDL_GPUTextureFormat );
	CustomShaderEntry *get_builtin_blend_shader_entry( int blend_mode, const FeRenderGeometry &image );
	PbrCustomShaderEntry *get_pbr_custom_shader_entry( const FeRenderGeometry &image );
	BuiltinShaderEntry *get_fast_builtin_shader_entry( int blend_mode );
	bool create_custom_shader_entry( const FeRenderGeometry &image, CustomShaderEntry &entry, const FeRenderGeometry *compositor_source = nullptr, int compositor_flags = 0 );
	bool create_builtin_blend_shader_entry( int blend_mode, const FeRenderGeometry &image, CustomShaderEntry &entry );
	bool create_pbr_custom_shader_entry( const FeRenderGeometry &image, PbrCustomShaderEntry &entry );
	static void add_stencil_shader( std::size_t stencil_count, std::string &source,
		std::vector<CustomSamplerBinding> &samplers, int first_slot = 0, int blend_mode = FeBlend::None );
	bool get_stencil_sampler( const FeRenderGeometry &image, int index, SDL_GPUTextureSamplerBinding &binding );
	bool create_fast_builtin_shader_entry( int blend_mode, BuiltinShaderEntry &entry );
	static FragmentShaderSpec make_fragment_shader_spec( const FeRenderGeometry &image, const FeRenderGeometry *compositor_source = nullptr );
	static bool read_fragment_shader_source( const FragmentShaderSource &source, std::string &raw_source );
	static bool build_custom_fragment_shader_from_source(
		const FragmentShaderSpec &spec,
		const std::string &source_id,
		const std::string &raw_source,
		std::string &source_code,
		std::vector<CustomUniformBinding> &uniforms,
		std::vector<CustomSamplerBinding> &samplers, int compositor_flags = 0 );
	static bool build_compositor_source_shader( const FragmentShaderSource &source, const std::string &texture_function,
		const std::string &name, std::string &code, std::vector<CustomUniformBinding> &uniforms,
		std::vector<CustomSamplerBinding> &samplers );
	bool build_custom_vertex_shader(
		const FeRenderGeometry &image,
		std::string &source_code,
		std::vector<CustomUniformBinding> &uniforms );
	static bool build_custom_fragment_shader(
		const FragmentShaderSpec &spec,
		std::string &source_code,
		std::vector<CustomUniformBinding> &uniforms,
		std::vector<CustomSamplerBinding> &samplers, int compositor_flags = 0 );
	bool build_pbr_custom_fragment_shader(
		const FeRenderGeometry &image,
		const std::string &source_id,
		const std::string &raw_source,
		std::string &source_code,
		std::vector<CustomUniformBinding> &uniforms,
		std::vector<CustomSamplerBinding> &samplers );
	void build_custom_uniform_data(
		const FeRenderGeometry &image,
		const std::vector<CustomUniformBinding> &uniforms,
		std::vector<float> &data,
		const FeShader *shader = nullptr, const FeRenderGeometry *compositor_source = nullptr ) const;
	bool has_pending_textures( const FeRenderSurfaceFrame &surface ) const;
	bool render_surface_frames( SDL_GPUCommandBuffer *command_buffer, std::vector<SDL_GPUBuffer *> *temporary_pbr_buffers );
	bool render_prepared_geometry_batch(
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
		bool &drew_anything, bool *pending_compositor = nullptr, CompositorPlan *compositor_plan = nullptr );
	bool render_geometry_batch(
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
		bool &drew_anything, bool *pending_compositor = nullptr );
	SDL_GPUGraphicsPipeline *create_pipeline( const SDL_GPUGraphicsPipelineCreateInfo &info );
	SDL_GPUGraphicsPipeline *get_pipeline_variant( SDL_GPUGraphicsPipeline *pipeline,
		SDL_GPUTextureFormat format, SDL_GPUSampleCount samples, bool flip_y=false );
	void release_pipeline( SDL_GPUGraphicsPipeline *pipeline );
	bool restore_surface_color( SDL_GPUCommandBuffer *command_buffer,
		const FeRenderSurfaceFrame &surface, SurfaceEntry &entry );
	void release_image_pipeline();
	bool initialize_image_pipeline( SDL_GPUTextureFormat swapchain_format );
	void release_pbr_pipeline();
	bool initialize_pbr_pipeline( SDL_GPUTextureFormat swapchain_format );

	FeRenderFrame m_frame;
	unsigned long long m_texture_upload_frame = 0;
	Uint64 m_texture_upload_time = 0;
	FrameStats m_frame_stats;
	struct TextureKey
	{
		const void *id;
		bool mipmap;
		bool cube_map;
		bool premultiplied = false;

		bool operator<( const TextureKey &other ) const
		{
			return std::tie( id, mipmap, cube_map, premultiplied )
				< std::tie( other.id, other.mipmap, other.cube_map, other.premultiplied );
		}
	};
	std::map<TextureKey, TextureEntry> m_textures;
	std::map<TextureKey, unsigned long long> m_texture_failures;
	std::vector<TextureEntry> m_spare_textures;
	std::size_t m_spare_texture_bytes = 0;
	std::unordered_map<const void *, GeometryBufferEntry> m_geometry_buffers;
	std::unordered_map<const void *, SurfaceEntry> m_surfaces;
	std::unordered_map<SDL_GPUGraphicsPipeline *, PipelineEntry> m_pipeline_entries;
	std::vector<PreparedImage> m_prepared_images;
	std::vector<FeRenderVertex> m_vertex_stream;
	std::unordered_map<std::string, CustomShaderEntry> m_custom_shaders;
	std::unordered_map<std::string, std::string> m_custom_shader_sources;
	std::unordered_map<std::string, PbrCustomShaderEntry> m_pbr_custom_shaders;
	std::unordered_map<int, BuiltinShaderEntry> m_builtin_shaders;
	bool m_sdl_ready;
	bool m_owns_sdl_video;
	bool m_window_claimed;
	SDL_Window *m_window;
	SDL_GPUDevice *m_device;
	SDL_GPUGraphicsPipeline *m_mipmap_pipeline = nullptr;
	bool m_present_wait = false;
	bool m_gpu_fence_pacing = false;
	int m_frame_queue_size = 1;
	SDL_GPUCommandBuffer *m_present_command_buffer = nullptr;
	SDL_GPUTexture *m_swapchain_texture = nullptr;
	Uint32 m_swapchain_width = 0;
	Uint32 m_swapchain_height = 0;
	SDL_GPUBuffer *m_vertex_buffer;
	SDL_GPUBuffer *m_pbr_instance_buffer;
	SDL_GPUCommandBuffer *m_vertex_upload_command_buffer;
	SDL_GPUTransferBuffer *m_vertex_upload_transfer_buffer;
	Uint32 m_vertex_upload_transfer_buffer_size;
	bool m_vertex_upload_pending = false;
	std::vector<SDL_GPUBuffer *> m_vertex_upload_retired_buffers;
	Uint32 m_vertex_buffer_size;
	Uint32 m_pbr_instance_buffer_size;
	std::uint64_t m_vertex_buffer_signature;
	SDL_GPUShader *m_vertex_shader;
	SDL_GPUShader *m_custom_vertex_shader;
	SDL_GPUShader *m_mask_vertex_shader = nullptr;
	SDL_GPUShader *m_alpha_prepass_shader;
	SDL_GPUShader *m_fragment_shaders[FeBlend::None + 1];
	SDL_GPUShader *m_pbr_vertex_shader;
	SDL_GPUShader *m_pbr_fragment_shader;
	SDL_GPUShader *m_pbr_prepass_fragment_shader;
	SDL_GPUSampler *m_linear_sampler;
	SDL_GPUSampler *m_linear_repeat_sampler;
	SDL_GPUSampler *m_linear_cubemap_sampler;
	SDL_GPUSampler *m_linear_mipmap_sampler;
	SDL_GPUSampler *m_linear_mipmap_repeat_sampler;
	SDL_GPUSampler *m_linear_mipmap_cubemap_sampler;
	SDL_GPUSampler *m_isotropic_mipmap_sampler;
	SDL_GPUSampler *m_isotropic_mipmap_repeat_sampler;
	SDL_GPUSampler *m_isotropic_mipmap_cubemap_sampler;
	SDL_GPUSampler *m_font_mipmap_samplers[2]{};
	SDL_GPUSampler *m_nearest_sampler;
	SDL_GPUSampler *m_nearest_repeat_sampler;
	SDL_GPUSampler *m_nearest_mipmap_sampler;
	SDL_GPUSampler *m_nearest_mipmap_repeat_sampler;
	SDL_GPUGraphicsPipeline *m_blend_pipelines[DepthPipelineCount][FeBlend::None + 1];
	SDL_GPUGraphicsPipeline *m_alpha_prepass_pipeline;
	SDL_GPUGraphicsPipeline *m_pbr_prepass_pipelines[2];
	SDL_GPUGraphicsPipeline *m_pbr_pipelines[DepthPipelineCount][2][2];
	SDL_GPUTexture *m_white_texture;
	SDL_GPUTexture *m_white_cube_texture;
	SDL_GPUTexture *m_color_target_texture;
	int m_color_target_width;
	int m_color_target_height;
	SDL_GPUTexture *m_depth_texture;
	SDL_GPUTextureFormat m_depth_format;
	int m_depth_width;
	int m_depth_height;
	int m_anisotropy;
	SDL_GPUSampleCount m_sample_count;
	SDL_GPUTextureFormat m_swapchain_format;
	bool m_pipeline_attempted;
	bool m_has_submitted_frame;
};

#endif
