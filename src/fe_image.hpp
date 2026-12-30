/*
 *
 *  Attract-Mode frontend
 *  Copyright (C) 2013-15 Andrew Mickelson
 *
 *  This file is part of Attract-Mode.
 *
 *  Attract-Mode is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  Attract-Mode is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with Attract-Mode.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#ifndef FE_IMAGE_HPP
#define FE_IMAGE_HPP

#include <cstddef>
#include <memory>
#include <sqrat.h>
#include "fe_sprite.hpp"
#include "fe_sprite_legacy.hpp"
#include "fe_renderer.hpp"
#include "fe_align.hpp"
#include "fe_presentable.hpp"
#include "fe_blend.hpp"
#include "sqrat_array_wrapper.hpp"
#include "fe_audio_fx.hpp"

class FeSettings;
class FeRomInfo;
class FeMedia;
class FeImage;
class FeModel3D;
class FeText;
class FeListBox;
class FeRectangle;
class FeTextureContainer;
class FeImageLoaderEntry;
struct FeImageTexture;

enum FeVideoFlags
{
	VF_Normal			= 0,
	VF_DisableVideo	= 1 << 0,
	VF_NoLoop			= 1 << 1,
	VF_NoAutoStart		= 1 << 2,
	VF_NoAudio			= 1 << 3
};

class FeBaseTextureContainer
{
public:
	virtual ~FeBaseTextureContainer();

	virtual Vec2u get_texture_size() const=0;
	virtual const void *get_texture_source_id() const;
	virtual int get_texture_source_type() const;
	virtual bool is_texture_blocking() const;
	virtual bool is_premultiplied() const { return false; }
	virtual bool copy_pixels_rgba( std::vector<unsigned char> &pixels, unsigned int &width, unsigned int &height ) const;
	virtual bool copy_pixels_rgba_to( void *pixels, std::size_t pixel_count, unsigned int &width, unsigned int &height ) const;

	virtual void on_new_selection( FeSettings *feSettings )=0;
	virtual void on_end_navigation( FeSettings *feSettings )=0;

	virtual void on_new_list( FeSettings *, bool new_display )=0;

	virtual bool get_visible() const;
	virtual bool tick( FeSettings *feSettings, bool play_movies ); // returns true if redraw required

	virtual void set_play_state( bool play );
	virtual bool get_play_state() const;

	virtual void set_index_offset( int io, bool do_update=true );
	virtual int get_index_offset() const;
	virtual void set_filter_offset( int fo, bool do_update=true );
	virtual int get_filter_offset() const;

	virtual void set_video_flags( FeVideoFlags );
	virtual FeVideoFlags get_video_flags() const;
	virtual int get_video_duration() const;
	virtual int get_video_time() const;

	virtual void load_file( const char *n );
	virtual const char *get_file_name() const;
	virtual int get_type() const;
	virtual bool get_magic() const;
	virtual void set_trigger( int );
	virtual int get_trigger() const;

	virtual void transition_swap( FeBaseTextureContainer *o );
	virtual bool fix_masked_image();

	virtual void set_smooth( bool )=0;
	virtual bool get_smooth() const=0;

	virtual void set_mipmap( bool )=0;
	virtual bool get_mipmap() const=0;
	virtual void set_msaa( bool );
	virtual bool get_msaa() const;
	virtual void set_aniso( bool );
	virtual bool get_aniso() const;

	virtual void set_clear( bool );
	virtual bool get_clear() const;

	virtual void set_repeat( bool );
	virtual bool get_repeat() const;

	virtual void set_redraw( bool );
	virtual bool get_redraw() const;

	virtual void set_volume( float );
	virtual float get_volume() const;

	virtual void set_pan( float );
	virtual float get_pan() const;

	virtual float get_sample_aspect_ratio() const;

	// function for use with surface objects
	//
	virtual FePresentableParent *get_presentable_parent();

	void register_image( FeImage * );
	void unregister_image( FeImage * );

	virtual void release_audio( bool );
	virtual void on_redraw_surfaces();
	virtual bool is_volatile_texture() const;
	virtual unsigned long long get_texture_content_version() const;

protected:
	FeBaseTextureContainer();
	FeBaseTextureContainer( const FeBaseTextureContainer & );
	FeBaseTextureContainer &operator=( const FeBaseTextureContainer & );

	//
	// Return a pointer to the FeTextureContainer if this is that type of container
	//
	virtual FeTextureContainer *get_derived_texture_container();

	// call this to notify registered images that the texture has changed
	void notify_texture_change();
	void reset_subimg();

private:
	std::vector< FeImage * > m_images;

	friend class FeTextureContainer;
	friend class FeImage;
};

class FeTextureContainer : public FeBaseTextureContainer
{
	friend class FePresent;
public:
	FeTextureContainer( bool is_artwork, const std::string &name="", bool preload=false );

	~FeTextureContainer();

	Vec2u get_texture_size() const override;
	const void *get_texture_source_id() const override;
	int get_texture_source_type() const override;
	bool is_texture_blocking() const override;
	bool is_premultiplied() const override;
	bool copy_pixels_rgba( std::vector<unsigned char> &pixels, unsigned int &width, unsigned int &height ) const override;
	bool copy_pixels_rgba_to( void *pixels, std::size_t pixel_count, unsigned int &width, unsigned int &height ) const override;
	bool get_visible() const;

	void on_new_selection( FeSettings *feSettings );
	void on_end_navigation( FeSettings *feSettings );
	void on_new_list( FeSettings *, bool );

	bool tick( FeSettings *feSettings, bool play_movies ); // returns true if redraw required
	void set_play_state( bool play );
	bool get_play_state() const;

	void set_index_offset( int io, bool do_update );
	int get_index_offset() const;
	void set_filter_offset( int fo, bool do_update );
	int get_filter_offset() const;

	void set_video_flags( FeVideoFlags );
	FeVideoFlags get_video_flags() const;
	int get_video_duration() const;
	int get_video_time() const;

	void load_file( const char *n );
	const char *get_file_name() const;
	void load_file( const char *n, bool synchronous );
	int get_type() const;
	bool get_magic() const;
	void set_trigger( int );
	int get_trigger() const;

	void transition_swap( FeBaseTextureContainer *o );

	bool fix_masked_image();

	void set_smooth( bool );
	bool get_smooth() const;

	void release_audio( bool );

	void set_mipmap( bool );
	bool get_mipmap() const;
	void set_premultiply( bool );
	bool get_premultiply() const { return m_premultiply; }

	void set_repeat( bool );
	bool get_repeat() const;

	void set_volume( float );
	float get_volume() const;

	void set_pan( float );
	float get_pan() const;

	void set_fft_bands( int );
	int get_fft_bands() const;
	void clear_video_frame();

	float get_vu_mono() const;
	float get_vu_left() const;
	float get_vu_right() const;
	float get_sample() const;
	float get_sample_left() const;
	float get_sample_right() const;
	const std::vector<float> *get_fft_mono_ptr() const;
	const std::vector<float> *get_fft_left_ptr() const;
	const std::vector<float> *get_fft_right_ptr() const;

	float get_sample_aspect_ratio() const;
	bool is_volatile_texture() const;
	unsigned long long get_texture_content_version() const override;

	FeAudioEffectsManager& get_audio_effects() { return *m_audio_effects; };
	FeMedia *get_media() const;

protected:
	FeTextureContainer *get_derived_texture_container();

private:
	bool is_v4_script() const;
	FeTextureContainer &prepare();
	void discard_prepared();
	void swap_media( FeTextureContainer & );
	bool prepared_binding( FeRenderTextureBinding & ) const;
	bool prepared_ready() const;
	void start_movie( FeSettings * );
	int m_script_id;
	bool m_preload;
	bool m_premultiply = false;
	std::unique_ptr<FeTextureContainer> m_prepared;
	FeTextureContainer *m_reuse = nullptr;
	bool m_reserved = false;
	bool load_with_ffmpeg(
		const std::string &filename,
		bool is_image,
		bool synchronous=false );

	bool try_to_load(
		const std::string &filename,
		bool is_image=false,
		bool synchronous=false );

	void internal_update_selection( FeSettings *feSettings );
	bool load_next_artwork();
	void clear();
	void init_audio_effects();

	mutable std::vector<unsigned char> m_pixel_cache;
	mutable bool m_pixel_cache_valid;

	std::string m_art_name; // artwork label/template name (dynamic images)
	std::string m_file_name; // the name of the loaded file
	int m_index_offset;
	int m_filter_offset;
	int m_current_rom_index;
	int m_current_filter_index;

	enum Type { IsArtwork, IsDynamic, IsStatic };
	Type m_type;
	int m_art_update_trigger;
	FeMedia *m_movie;
	FeMedia *m_pending_movie;
	std::vector<std::string> m_video_files;
	std::vector<std::string> m_image_files;
	std::unique_ptr<FeRomInfo> m_rom_info;
	int m_movie_status; // 0=no play, 1=ready to play, >=PLAY_COUNT=playing
	FeVideoFlags m_video_flags;
	bool m_mipmap;
	bool m_smooth;
	float m_volume;
	float m_pan;
	int m_fft_bands;
	std::shared_ptr<FeImageLoaderEntry> m_entry;
	std::shared_ptr<FeImageTexture> m_image_texture;
	std::shared_ptr<FeImageLoaderEntry> m_previous_entry;
	std::shared_ptr<FeAudioEffectsManager> m_audio_effects;
	mutable std::vector<float> m_fft_mono;
	mutable std::vector<float> m_fft_left;
	mutable std::vector<float> m_fft_right;
	Vec2u m_texture_size;
	bool m_repeat;
	unsigned long long m_content_version;
};

class FeSurfaceTextureContainer : public FeBaseTextureContainer, public FePresentableParent
{
public:

	FeSurfaceTextureContainer( int width, int height, bool flip_y=false );
	~FeSurfaceTextureContainer();
	Vec2f get_grid_size() const override;
	bool get_flip_y() const { return m_flip_y; }

	Vec2u get_texture_size() const override;

	void on_new_selection( FeSettings *feSettings );
	void on_end_navigation( FeSettings *feSettings );
	void on_new_list( FeSettings *, bool );

	void on_redraw_surfaces();

	void set_smooth( bool );
	bool get_smooth() const;

	void set_mipmap( bool );
	bool get_mipmap() const;
	void set_msaa( bool ) override;
	bool get_msaa() const override;
	void set_aniso( bool ) override;
	bool get_aniso() const override;

	void set_clear( bool );
	bool get_clear() const;

	void set_repeat( bool );
	bool get_repeat() const;

	void set_redraw( bool );
	bool get_redraw() const;
	bool is_volatile_texture() const;
	int get_width() const;
	int get_height() const;

	FePresentableParent *get_presentable_parent();
	int get_type() const;

private:
	bool m_flip_y;
	bool m_clear;
	bool m_redraw;
	bool m_mipmap;
	bool m_msaa;
	bool m_aniso;
	bool m_repeat;
	bool m_smooth;
	Vec2u m_texture_size;

public:
	bool copy_pixels_rgba( std::vector<unsigned char> &pixels, unsigned int &width, unsigned int &height ) const override;
	bool copy_pixels_rgba_to( void *pixels, std::size_t pixel_count, unsigned int &width, unsigned int &height ) const override;
};

class FeImage : public FeBasePresentable
{
	friend class FeBaseTextureContainer;
	friend class FePresent;
	enum SubimgField { SubimgX = 1, SubimgY = 2, SubimgWidth = 4, SubimgHeight = 8, SubimgAll = 15 };
public:
	enum Fit
	{
		Fill,
		Contain,
		Cover,
		None
	};

	FeImage(
		FePresentableParent &p,
		FeBaseTextureContainer *,
		float x,
		float y,
		float w,
		float h
	);

	FeImage( FeImage *, FePresentableParent & ); // clone the given image (texture is not copied)
	~FeImage();

	const FeBaseTextureContainer *get_texture_container() const;
	int get_texture_width() const;
	int get_texture_height() const;
	bool get_loaded() const;
	void texture_changed( FeBaseTextureContainer *new_tex=NULL );

	void transition_swap( FeImage * );
	bool fix_masked_image();
	FePresentableParent *get_presentable_parent();
	FeGridView get_grid_view();
	template <typename T>
	void setSize( T w, T h ) { setSize( Vec2f( static_cast<float>( w ), static_cast<float>( h ) ) ); };
	void setSize( const Vec2f &s );
	Vec2f getSize() const;

	template <typename T>
	void setPosition( T x, T y ) { setPosition( Vec2f( static_cast<float>( x ), static_cast<float>( y ) ) );};
	void setPosition( const Vec2f & );
	Vec2f getPosition() const;

	void setRotation( float );
	float getRotation() const;

	void setColor( Color );
	Color getColor() const;

	void setIndexOffset( int );
	void rawset_index_offset( int io );
	int getIndexOffset() const;

	void setFilterOffset( int );
	void rawset_filter_offset( int fo );
	void on_group_update( bool update=true ) override;
	int get_effective_index_offset() const override;
	int get_effective_filter_offset() const override;
	int getFilterOffset() const;

	void setTextureRect( const FloatRect &, unsigned int fields = SubimgAll );
	FloatRect getTextureRect() const;
	Vec2u getTextureSize() const;

	// deprecated as of 1.3, use video_flags instead:
	void setMovieEnabled( bool );
	bool getMovieEnabled() const;

	void setVideoFlags( int f );
	int getVideoFlags() const;

	void setVideoPlaying( bool );
	bool getVideoPlaying() const;

	int getVideoDuration() const;
	int getVideoTime() const;

	void setFileName( const char * );
	const char *getFileName() const;
	int get_type() const;
	bool get_magic() const;

	void setTrigger( int );
	int getTrigger() const;

	void set_pos( float x, float y, float w, float h );
	void set_width( float w );
	float get_width() const;
	void set_height( float h );
	float get_height() const;

	void set_pan( float );
	float get_pan() const;

	float get_vu_mono() const;
	float get_vu_left() const;
	float get_vu_right() const;
	float get_sample() const;
	float get_sample_left() const;
	float get_sample_right() const;
	const SqratArrayWrapper& get_fft_array_mono() const;
	const SqratArrayWrapper& get_fft_array_left() const;
	const SqratArrayWrapper& get_fft_array_right() const;
	void set_fft_bands( int count );
	int get_fft_bands() const;

	void set_volume( float );
	float get_volume() const;

	void set_auto_width( bool w );
	bool get_auto_width() const;
	void set_auto_height( bool h );
	bool get_auto_height() const;

	void set_origin_x( float x );
	float get_origin_x() const;
	void set_origin_y( float y );
	float get_origin_y() const;

	void set_transform_origin( float x, float y );
	void set_transform_origin_type( int t );
	int get_transform_origin_type() const;
	void set_transform_origin_x( float x );
	float get_transform_origin_x() const;
	void set_transform_origin_y( float y );
	float get_transform_origin_y() const;

	void set_anchor( float x, float y );
	void set_anchor( float x, float y, float z );
	void set_anchor_type( int t );
	int get_anchor_type() const;
	void set_anchor_x( float x );
	float get_anchor_x() const;
	void set_anchor_y( float y );
	float get_anchor_y() const;
	void set_anchor_z( float z );
	float get_anchor_z() const;

	void set_crop( bool c );
	bool get_crop() const;
	void set_fit( int f );
	int get_fit() const;
	void set_fit_anchor( float x, float y );
	void set_fit_anchor_type( int t );
	int get_fit_anchor_type() const;
	void set_fit_anchor_x( float x );
	float get_fit_anchor_x() const;
	void set_fit_anchor_y( float y );
	float get_fit_anchor_y() const;
	float get_fit_x() const;
	float get_fit_y() const;
	float get_fit_width() const;
	float get_fit_height() const;

	void set_rotation_origin( float x, float y );
	void set_rotation_origin_type( int t );
	int get_rotation_origin_type() const;
	void set_rotation_origin( float x, float y, float z );
	void set_rotation_origin_x( float x );
	float get_rotation_origin_x() const;
	void set_rotation_origin_y( float y );
	float get_rotation_origin_y() const;
	void set_rotation_origin_z( float z );
	float get_rotation_origin_z() const;

	void set_skew_x( float x );
	float get_skew_x() const;
	void set_skew_y( float y );
	float get_skew_y() const;
	void set_pinch_x( float x );
	float get_pinch_x() const;
	void set_pinch_y( float y );
	float get_pinch_y() const;

	void set_border( int l, int t, int r, int b );
	int get_scale_style() const { return m_scale_style; }
	void set_scale_style( int mode );
	void set_border_all( int value ) { set_border( value, value, value, value ); }
	void set_border_left( int l );
	int get_border_left() const;
	void set_border_top( int t );
	int get_border_top() const;
	void set_border_right( int r );
	int get_border_right() const;
	void set_border_bottom( int b );
	int get_border_bottom() const;
	void set_border_scale( float s );
	float get_border_scale() const;
	const char *get_mask() const;
	void set_mask( const char * );
	bool get_letterbox() const;
	void set_letterbox( bool );
	void set_mask_border( int l, int t, int r, int b );
	void set_mask_border_all( int value ) { set_mask_border( value, value, value, value ); }
	void set_mask_border_left( int );
	int get_mask_border_left() const;
	void set_mask_border_top( int );
	int get_mask_border_top() const;
	void set_mask_border_right( int );
	int get_mask_border_right() const;
	void set_mask_border_bottom( int );
	int get_mask_border_bottom() const;
	void set_mask_border_scale( float );
	float get_mask_border_scale() const;
	void set_mask_padding( float l, float t, float r, float b );
	void set_mask_padding_all( float value ) { set_mask_padding( value, value, value, value ); }
	void set_mask_padding_left( float );
	float get_mask_padding_left() const;
	void set_mask_padding_top( float );
	float get_mask_padding_top() const;
	void set_mask_padding_right( float );
	float get_mask_padding_right() const;
	void set_mask_padding_bottom( float );
	float get_mask_padding_bottom() const;

	void set_padding( float l, float t, float r, float b );
	void set_padding_all( float value ) { set_padding( value, value, value, value ); }
	void set_padding_left( float l );
	float get_padding_left() const;
	void set_padding_top( float t );
	float get_padding_top() const;
	void set_padding_right( float r );
	float get_padding_right() const;
	void set_padding_bottom( float b );
	float get_padding_bottom() const;

	float get_sample_aspect_ratio() const;
	void set_force_aspect_ratio( float r );
	float get_force_aspect_ratio() const;
	void set_preserve_aspect_ratio( bool p );
	bool get_preserve_aspect_ratio() const;

	void set_subimg_x( float x );
	float get_subimg_x() const;
	void set_subimg_y( float y );
	float get_subimg_y() const;
	void set_subimg_width( float w );
	float get_subimg_width() const;
	void set_subimg_height( float h );
	float get_subimg_height() const;

	void set_mipmap( bool m );
	bool get_mipmap() const;
	void set_premultiply( bool );
	bool get_premultiply() const;
	void set_msaa( bool );
	bool get_msaa() const;
	void set_aniso( bool );
	bool get_aniso() const;
	void set_smooth( bool );
	bool get_smooth() const;

	void set_clear( bool );
	bool get_clear() const;
	void set_repeat( bool );
	bool get_repeat() const;
	void set_redraw( bool );
	bool get_redraw() const;
	void set_blend_mode( int b );
	int get_blend_mode() const;

	bool get_visible() const;
	bool build_render_geometry( FeRenderGeometry &geometry ) const;
	bool build_letterbox( FeRenderGeometry &background, const FeRenderGeometry &image ) const;
	void refresh_script_geometry() override;

	//
	// Callback functions for use with surface objects
	//
	FeImage *add_image( const char *,float, float, float, float );
	FeImage *add_image( const char *, float, float );
	FeImage *add_image( const char * );
	FeImage *add_artwork( const char *, float, float, float, float );
	FeImage *add_artwork( const char *, float, float );
	FeImage *add_artwork( const char * );
	FeModel3D *add_model_3d( const char * );
	FeImage *add_surface( float, float, float, float );
	FeImage *add_surface( float, float, float, float, int, int );
	FeImage *add_surface( float, float );
	FeGroup *add_group();
	FeGroup *add_group( float, float );
	FeGroup *add_group( float, float, float, float );
	FeImage *add_clone( FeImage * );
	FeText *add_text( const char *, float, float, float, float );
	FeListBox *add_listbox( float, float, float, float );
	FeRectangle *add_rectangle( float, float, float, float );

protected:
	FeBaseTextureContainer *m_tex;
	FeSprite m_sprite;
	FeSpriteLegacy m_sprite_legacy;
	unsigned int m_subimg_set;
	mutable std::vector<FeRenderVertex> m_render_vertices;
	Vec2f m_pos;
	Vec2f m_size;
	Vec2u m_auto_size;

	Vec3f m_origin;
	Vec2f m_transform_origin;
	FeAlign m_transform_origin_type;

	Vec3f m_anchor;
	FeAlign m_anchor_type;

	float m_rotation;
	Vec3f m_rotation_origin;
	FeAlign m_rotation_origin_type;

	bool m_crop;
	FeImage::Fit m_fit;
	Vec2f m_fit_anchor;
	FeAlign m_fit_anchor_type;

	FeBlend::Mode m_blend_mode;
	bool m_preserve_aspect_ratio;
	float m_force_aspect_ratio;

	FloatRect m_fit_rect;

	void on_transform_update() override;
	void scale();
	int resolveFit() const;
	float resolveAspectRatio() const;

private:
	friend class FeBasePresentable;
	struct GeometryPreview
	{
		FeImage &image;
		FeBaseTextureContainer *texture;
		FeSprite sprite, letterbox_sprite;
		Vec2f size, snap_offset;
		FloatRect fit_rect, mask_rect;
		int letterbox_fill;
		std::vector<FeRenderVertex> vertices, letterbox_vertices;
		GeometryPreview( FeImage &, FeBaseTextureContainer * );
		~GeometryPreview();
	};
	FeImage *selection_source() const;
	int m_scale_style = ScaleParent;
	std::vector<FeBasePresentable *> m_stencil_users;
	bool supports_stencil() const;
	bool build_stencil_plane( FeRenderImagePlane &plane, FeRenderImagePlane &mask ) const;
	std::string m_mask;
	std::shared_ptr<FeImageLoaderEntry> m_mask_entry;
	std::shared_ptr<FeImageTexture> m_mask_texture;
	IntEdges m_mask_border;
	FloatEdges m_mask_padding;
	float m_mask_border_scale = 1.f;
	bool m_letterbox = false;
	bool m_mask_failed = false;
	int m_mask_status = -1;
	int m_mask_script_id = -1;
	FloatRect m_mask_rect;
	int m_letterbox_fill = 0;
	FeSprite m_letterbox_sprite;
	mutable std::vector<FeRenderVertex> m_letterbox_vertices;
	bool update_mask();
	bool mask_binding( FeRenderTextureBinding & ) const;
	void build_mask_geometry( FeRenderGeometry &, const std::vector<FeRenderVertex> & ) const;
	std::vector<float> m_fft_data_zero;
	mutable SqratArrayWrapper m_fft_zero_wrapper;
	mutable SqratArrayWrapper m_fft_array_wrapper;

};

#endif
