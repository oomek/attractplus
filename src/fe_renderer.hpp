#ifndef FE_RENDERER_HPP
#define FE_RENDERER_HPP

#include <cstdint>
#include <vector>
#include "fe_types.hpp"
class FeShader;

struct FeRenderMatrix4
{
	float m[16];

	static FeRenderMatrix4 identity();
	static FeRenderMatrix4 perspective( float fov_y_degrees, float aspect_ratio, float near_plane, float far_plane );
	FeRenderMatrix4 operator*( const FeRenderMatrix4 &other ) const;
	FeRenderMatrix4 &translate( const Vec3f &offset );
	FeRenderMatrix4 &scale( const Vec3f &factors );
	FeRenderMatrix4 &rotate( float x, float y, float z, int order );
	Vec3f transform_point( const Vec3f &point ) const;
	bool normal_matrix( float *out ) const;
	bool is_identity() const;
};

struct FePerspectiveCamera
{
	float fov_y_degrees;
	float near_plane;
	float far_plane;
	float default_plane_z;
	bool flip_y;
	FeRenderMatrix4 projection;

	FePerspectiveCamera();
	void update_projection( float viewport_width, float viewport_height );
};

struct FeRenderVertex
{
	float x;
	float y;
	float z;
	float u;
	float v;
	float u1;
	float v1;
	float nx;
	float ny;
	float nz;
	float tx;
	float ty;
	float tz;
	float tw;
	std::uint8_t r;
	std::uint8_t g;
	std::uint8_t b;
	std::uint8_t a;
};

enum FeRenderTextureSourceType
{
	FeRenderTextureSourceNone = 0,
	FeRenderTextureSourceContainer,
	FeRenderTextureSourceFontPage,
	FeRenderTextureSourceRawRgba,
	FeRenderTextureSourceMedia,
	FeRenderTextureSourceImage
};

constexpr int FE_RENDER_PBR_TEXTURE_COUNT = 6;
constexpr int FE_RENDER_PBR_CUBEMAP_TEXTURE_INDEX = 5;

struct FeRenderRawTextureSource
{
	const unsigned char *pixels;
	unsigned int width;
	unsigned int height;
};

enum FeRenderGeometryKind
{
	FeRenderGeometryLegacy2d = 0,
	FeRenderGeometryObjectPbr
};

enum FeRenderPbrAlphaMode
{
	FeRenderPbrAlphaOpaque = 0,
	FeRenderPbrAlphaMask,
	FeRenderPbrAlphaBlend
};

enum FeRenderPbrLightType
{
	FeRenderPbrLightDirectional = 0,
	FeRenderPbrLightPoint,
	FeRenderPbrLightSpot
};

struct FeRenderTextureBinding
{
	const void *texture_id;
	int texture_source_type;
	bool repeated;
	bool smooth;
	bool mipmap;
	bool premultiplied;
	bool aniso;
	bool dynamic;
	bool blocking;
	float width;
	float height;
	std::uint64_t content_version;
	float offset_u;
	float offset_v;
	float scale_u;
	float scale_v;
	float fit_scale_u;
	float fit_scale_v;
	int texcoord_set;

	FeRenderTextureBinding();
	void clear();
};

struct FeRenderPbrLight
{
	int type;
	float color[3];
	float intensity;
	float position[3];
	float direction[3];
	float range;
	float inner_cone_cos;
	float outer_cone_cos;
	float radius;

	FeRenderPbrLight();
	void clear();
};

struct FeRenderPbrMaterial
{
	FeRenderTextureBinding base_color_texture;
	FeRenderTextureBinding metallic_roughness_texture;
	FeRenderTextureBinding normal_texture;
	FeRenderTextureBinding occlusion_texture;
	FeRenderTextureBinding emissive_texture;
	FeRenderTextureBinding cubemap_texture;
	const FeShader *artwork_shader;
	float base_color_factor[4];
	float emissive_factor[3];
	float metallic_factor;
	float roughness_factor;
	float ior;
	float normal_scale;
	float occlusion_strength;
	float alpha_cutoff;
	int alpha_mode;
	bool artwork_shader_emissive;
	bool use_base_color_alpha;
	bool unlit;
	bool double_sided;

	FeRenderPbrMaterial();
	void clear();
};

struct FeRenderPbrInstance
{
	float model_matrix[16];
	float normal_matrix[9];

	FeRenderPbrInstance();
	void clear();
};

enum FeRenderCutoutMode
{
	FeRenderCutoutSource = 1,
	FeRenderCutoutApply = 2
};

enum FeRenderCoverageMode
{
	FeRenderCoverageLetterboxX = 1 << 0,
	FeRenderCoverageLetterboxY = 1 << 1,
	FeRenderCoverageLetterboxAxes = FeRenderCoverageLetterboxX | FeRenderCoverageLetterboxY,
	FeRenderCoverageSharedAlphaEdge = 1 << 2,
	FeRenderCoverageImageRect = 1 << 3
};

struct FeRenderImagePlane
{
	FeRenderTextureBinding texture;
	float points[9] = {};
	float source_border[4] = {};
	float dest_border[4] = {};
	int fill = 0; // FeRenderCoverageMode letterbox axes.
	int clip = 0; // FeRenderCoverageMode clipping flags.
	bool empty = false;
};

struct FeRenderGeometry
{
	struct Stencil
	{
		const void *source;
		bool invert;
		FeRenderImagePlane image;
		FeRenderImagePlane mask;
		bool complementary = false;
		float inside_color[4] = {};
		float outside_color[4] = {};

		bool operator==( const Stencil &other ) const
		{
			return source == other.source && invert == other.invert;
		}
	};
	std::vector<Stencil> stencils;
	std::uint64_t hash_stencils( std::uint64_t hash ) const;
	std::vector<FeRenderVertex> vertices;
	std::vector<FeRenderPbrInstance> pbr_instances;
	const FeRenderVertex *external_vertices;
	std::size_t external_vertex_count;
	const void *external_vertex_id;
	int geometry_kind;
	const void *texture_id;
	int texture_source_type;
	bool texture_repeated;
	bool texture_smooth;
	bool texture_mipmap;
	bool texture_premultiplied;
	bool texture_aniso;
	float texture_width;
	float texture_height;
	bool clip_enabled;
	int clip_x;
	int clip_y;
	int clip_width;
	int clip_height;
	int blend_mode;
	int cutout_mode;
	// Drawable identities, independent of shared textures or geometry.
	const void *image_id = nullptr;
	const void *cutout_id = nullptr;
	FeRenderImagePlane image_plane;
	FeRenderImagePlane cutout_plane;
	FeRenderImagePlane image_mask_plane;
	FeRenderImagePlane cutout_mask_plane;
	bool zbuffer;
	bool translucent_depth_prepass;
	std::uintptr_t pbr_collapse_group;
	const FeShader *shader;
	bool custom_shader;
	bool textured;
	bool texture_dynamic;
	bool texture_blocking;
	std::uint64_t texture_content_version;
	bool mask_enabled = false;
	bool letterbox = false;
	FeRenderTextureBinding mask_texture;
	// Local pixel rectangle, source slice edges and destination slice scale.
	float mask_rect[4] = {};
	float mask_border[4] = {};
	float mask_scale = 1.f;
	// Unfitted mask plane: top-left, top-right and bottom-left world positions.
	float mask_points[9] = {};
	float mask_size[2] = {};
	FeRenderPbrMaterial pbr_material;
	int light_count;
	FeRenderPbrLight lights[4];
	float ambient_color[3];
	float ambient_light;
	float model_matrix[16];
	float normal_matrix[9];

	FeRenderGeometry();
	void clear();
	bool uses_mask_shader() const { return mask_enabled || letterbox; }
	bool has_external_vertices() const;
	bool has_pbr_instances() const;
	const FeRenderVertex *get_vertex_data() const;
	std::size_t get_vertex_count() const;
};

struct FeRenderSurfaceFrame
{
	const void *surface_id;
	const void *surface_texture_id;
	int surface_texture_source_type;
	int nesting_level;
	FePerspectiveCamera camera;
	std::vector<FeRenderGeometry> geometry;
	std::vector<const void *> dependencies;
	int width;
	int height;
	bool mipmapped;
	bool msaa;
	bool clear;
	bool redraw;
	bool dynamic_content;
	std::uint64_t geometry_signature;
	std::uint64_t content_signature;

	FeRenderSurfaceFrame();
	void clear_frame();
};

struct FeRenderFrame
{
	FePerspectiveCamera camera;
	std::vector<FeRenderGeometry> images;
	std::vector<FeRenderSurfaceFrame> surfaces;
	std::vector<FeRenderTextureBinding> preloads;
	int viewport_width;
	int viewport_height;
	int antialiasing;
	int anisotropic;
	unsigned long long frame_number;
	unsigned long long image_count;

	FeRenderFrame();
	void clear();
};

#endif
