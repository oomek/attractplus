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

#include "fe_image.hpp"
#include "fe_util.hpp"
#include "fe_settings.hpp"
#include "fe_shader.hpp"
#include "fe_present.hpp"
#include "fe_model_3d.hpp"
#include "fe_blend.hpp"
#include "fe_sdl3_gpu.hpp"
#include "fe_vm.hpp"
#include "fe_audio_fx.hpp"
#include "fe_sprite.hpp"
#include "zip.hpp"
#include "image_loader.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

#include "media.hpp"

FeBaseTextureContainer::FeBaseTextureContainer()
{
}

FeBaseTextureContainer::~FeBaseTextureContainer()
{
}

const void *FeBaseTextureContainer::get_texture_source_id() const
{
	return this;
}

int FeBaseTextureContainer::get_texture_source_type() const
{
	return FeRenderTextureSourceContainer;
}

bool FeBaseTextureContainer::is_texture_blocking() const
{
	return false;
}

bool FeBaseTextureContainer::copy_pixels_rgba( std::vector<unsigned char> &, unsigned int &, unsigned int & ) const
{
	return false;
}

bool FeBaseTextureContainer::copy_pixels_rgba_to( void *, std::size_t, unsigned int &, unsigned int & ) const
{
	return false;
}

bool FeBaseTextureContainer::get_visible() const
{
	return true;
}

void FeBaseTextureContainer::set_play_state( bool play )
{
}

bool FeBaseTextureContainer::get_play_state() const
{
	return false;
}

void FeBaseTextureContainer::set_index_offset( int io, bool do_update )
{
}

int FeBaseTextureContainer::get_index_offset() const
{
	return 0;
}

void FeBaseTextureContainer::set_filter_offset( int fo, bool do_update )
{
}

int FeBaseTextureContainer::get_filter_offset() const
{
	return 0;
}

void FeBaseTextureContainer::set_video_flags( FeVideoFlags f )
{
}

FeVideoFlags FeBaseTextureContainer::get_video_flags() const
{
	return VF_Normal;
}

int FeBaseTextureContainer::get_video_duration() const
{
	return 0;
}

int FeBaseTextureContainer::get_video_time() const
{
	return 0;
}

void FeBaseTextureContainer::load_file( const char *n )
{
}

const char *FeBaseTextureContainer::get_file_name() const
{
	return NULL;
}

int FeBaseTextureContainer::get_type() const
{
	return 0;
}

bool FeBaseTextureContainer::get_magic() const
{
	return false;
}

void FeBaseTextureContainer::set_trigger( int t )
{
}

int FeBaseTextureContainer::get_trigger() const
{
	return ToNewSelection;
}

void FeBaseTextureContainer::set_mipmap( bool m )
{
}

bool FeBaseTextureContainer::get_mipmap() const
{
	return false;
}

void FeBaseTextureContainer::set_msaa( bool )
{
}

bool FeBaseTextureContainer::get_msaa() const
{
	return true;
}

void FeBaseTextureContainer::set_aniso( bool )
{
}

bool FeBaseTextureContainer::get_aniso() const
{
	return true;
}

void FeBaseTextureContainer::set_clear( bool c )
{
}

bool FeBaseTextureContainer::get_clear() const
{
	return false;
}

void FeBaseTextureContainer::set_repeat( bool r )
{
}

bool FeBaseTextureContainer::get_repeat() const
{
	return false;
}

void FeBaseTextureContainer::set_redraw( bool r )
{
}

bool FeBaseTextureContainer::get_redraw() const
{
	return false;
}

void FeBaseTextureContainer::set_volume( float v )
{
}

float FeBaseTextureContainer::get_volume() const
{
	return 0.0;
}

void FeBaseTextureContainer::set_pan( float p )
{
}

float FeBaseTextureContainer::get_pan() const
{
	return 0.0;
}

float FeBaseTextureContainer::get_sample_aspect_ratio() const
{
	return 1.0;
}

void FeBaseTextureContainer::transition_swap( FeBaseTextureContainer *o )
{
	//
	// Swap image lists
	//
	m_images.swap( o->m_images );

	//
	// Now update the images to point at their new parent textures.
	// texture_changed() will also cause them to update their FeSprite
	// accordingly
	//
	std::vector< FeImage * >::iterator itr;

	for ( itr = m_images.begin(); itr != m_images.end(); ++itr )
		(*itr)->texture_changed( this );

	for ( itr = o->m_images.begin(); itr != o->m_images.end(); ++itr )
		(*itr)->texture_changed( o );
}

bool FeBaseTextureContainer::fix_masked_image()
{
	return false;
}

bool FeBaseTextureContainer::tick( FeSettings *feSettings, bool play_movies )
{
	return false;
}

FeTextureContainer *FeBaseTextureContainer::get_derived_texture_container()
{
	return NULL;
}

FePresentableParent *FeBaseTextureContainer::get_presentable_parent()
{
	return NULL;
}

void FeBaseTextureContainer::register_image( FeImage *img )
{
	m_images.push_back( img );
}

void FeBaseTextureContainer::unregister_image( FeImage *img )
{
	m_images.erase( std::remove( m_images.begin(), m_images.end(), img ), m_images.end() );
}

void FeBaseTextureContainer::notify_texture_change()
{
	for ( std::vector<FeImage *>::iterator itr=m_images.begin();
			itr != m_images.end(); ++itr )
		(*itr)->texture_changed();
}

void FeBaseTextureContainer::reset_subimg()
{
	// The incoming media starts uncropped; keep the active geometry until it arrives.
	for ( auto *image : m_images ) image->m_subimg_set = 0;
}

void FeBaseTextureContainer::release_audio( bool )
{
}

void FeBaseTextureContainer::on_redraw_surfaces()
{
}

bool FeBaseTextureContainer::is_volatile_texture() const
{
	return false;
}

unsigned long long FeBaseTextureContainer::get_texture_content_version() const
{
	return 0;
}

namespace
{
	//
	// The number of "ticks" after a video is first loaded before
	// playing starts.  This should be 3 or higher (freezing has
	// been experienced at 2 when returning from games).
	//
	const int PLAY_COUNT=5;
	constexpr float FE_DEGREES_TO_RADIANS = 3.14159265358979323846f / 180.0f;

	unsigned long long next_texture_content_version()
	{
		static std::atomic<unsigned long long> version( 1 );
		return version.fetch_add( 1, std::memory_order_relaxed );
	}
};

FeTextureContainer::FeTextureContainer(
	bool is_artwork,
	const std::string &art_name,
	bool preload )
	: m_script_id( FePresent::script_get_fep() ? FePresent::script_get_fep()->get_script_id() : LayoutScript ),
	m_preload( preload ),
	m_index_offset( 0 ),
	m_filter_offset( 0 ),
	m_current_rom_index( -1 ),
	m_current_filter_index( -1 ),
	m_art_update_trigger( ToNewSelection ),
	m_movie( NULL ),
	m_pending_movie( NULL ),
	m_movie_status( -1 ),
	m_video_flags( VF_Normal ),
	m_mipmap( false ),
	m_smooth( false ),
	m_pixel_cache_valid( false ),
	m_texture_size( 0, 0 ),
	m_repeat( false ),
	m_volume( 100.0 ),
	m_pan( 0.0 ),
	m_fft_bands( 32 ),
	m_entry(),
	m_content_version( next_texture_content_version() )
{
	if ( !m_preload ) init_audio_effects();

	if ( is_artwork )
	{
		m_type = IsArtwork;
		m_art_name = art_name.empty() ? FE_DEFAULT_ARTWORK : art_name;
	}
	else if ( art_name.find_first_of( "[" ) != std::string::npos )
	{
		m_type = IsDynamic;
		m_art_name = clean_path( art_name );
	}
	else
		m_type = IsStatic;
}

void FeTextureContainer::init_audio_effects()
{
	FeImageLoader::get_ref().reap( std::move( m_audio_effects ) );
	FePresent *fep = FePresent::script_get_fep();
	m_audio_effects = FeAudioEffectsManager::create_media(
		fep ? fep->get_fes()->get_play_volume( FeSoundInfo::Movie ) / 100.0f : 1.0f,
		fep ? fep->get_fes()->get_loudness() : true );
}

FeTextureContainer::~FeTextureContainer()
{
	discard_prepared();
	clear();
	FeImageLoader::get_ref().release_entry( &m_previous_entry );
	FeImageLoader::get_ref().reap( std::move( m_audio_effects ) );
}

bool FeTextureContainer::is_v4_script() const
{
	auto *present = FePresent::script_get_fep();
	return m_preload || ( present && present->get_script_version( m_script_id ) >= 4 );
}

bool FeTextureContainer::is_texture_blocking() const
{
	auto *present = FePresent::script_get_fep();
	return !is_v4_script() && !( present && present->get_script_background_loading( m_script_id ) );
}

FeTextureContainer &FeTextureContainer::prepare()
{
	if ( !m_prepared )
	{
		m_prepared = std::make_unique<FeTextureContainer>( false, "", true );
		m_prepared->m_audio_effects = m_audio_effects;
		m_prepared->m_script_id = m_script_id;
	}
	auto &next = *m_prepared;
	next.m_type = m_type;
	next.m_art_name = m_art_name;
	next.m_index_offset = m_index_offset;
	next.m_filter_offset = m_filter_offset;
	next.m_art_update_trigger = m_art_update_trigger;
	next.m_video_flags = m_video_flags;
	next.m_volume = m_volume;
	next.m_pan = m_pan;
	next.m_fft_bands = m_fft_bands;
	next.m_mipmap = m_mipmap;
	next.m_premultiply = m_premultiply;
	next.m_smooth = m_smooth;
	next.m_repeat = m_repeat;
	return next;
}

void FeTextureContainer::discard_prepared()
{
	if ( m_reuse ) m_reuse->m_reserved = false;
	m_reuse = nullptr;
	if ( !m_prepared ) return;
	m_prepared->clear();
	FeImageLoader::get_ref().reap( std::shared_ptr<FeTextureContainer>( m_prepared.release() ) );
}

void FeTextureContainer::swap_media( FeTextureContainer &other )
{
	std::swap( m_current_rom_index, other.m_current_rom_index );
	std::swap( m_current_filter_index, other.m_current_filter_index );
	std::swap( m_file_name, other.m_file_name );
	std::swap( m_movie, other.m_movie );
	std::swap( m_pending_movie, other.m_pending_movie );
	std::swap( m_movie_status, other.m_movie_status );
	std::swap( m_audio_effects, other.m_audio_effects );
	std::swap( m_video_files, other.m_video_files );
	std::swap( m_image_files, other.m_image_files );
	std::swap( m_rom_info, other.m_rom_info );
	std::swap( m_entry, other.m_entry );
	std::swap( m_image_texture, other.m_image_texture );
	std::swap( m_previous_entry, other.m_previous_entry );
	std::swap( m_texture_size, other.m_texture_size );
	std::swap( m_content_version, other.m_content_version );
	std::swap( m_pixel_cache, other.m_pixel_cache );
	std::swap( m_pixel_cache_valid, other.m_pixel_cache_valid );
}

bool FeTextureContainer::prepared_ready() const
{
	const auto *next = m_reuse ? m_reuse : m_prepared.get();
	if ( !next ) return true;
	if ( next->m_pending_movie || ( next->m_entry && ( !next->m_entry->is_loaded() || !next->m_texture_size.x ) ) ) return false;
	if ( next->m_movie )
	{
		unsigned int width = 0, height = 0;
		if ( next->m_movie->get_video_frame_dimensions( width, height ) && width && height )
			return next->m_movie->get_video_frame_serial() != 0;
	}
	return true;
}

bool FeTextureContainer::prepared_binding( FeRenderTextureBinding &binding ) const
{
	if ( !m_prepared || !prepared_ready() ) return false;
	const auto *next = m_reuse ? m_reuse : m_prepared.get();
	const auto size = next->get_texture_size();
	if ( !size.x || !size.y ) return false;
	binding.texture_id = next->get_texture_source_id();
	binding.texture_source_type = next->get_texture_source_type();
	binding.width = size.x;
	binding.height = size.y;
	binding.mipmap = m_mipmap;
	binding.premultiplied = next->is_premultiplied() || ( m_reuse && next->m_entry && m_premultiply );
	binding.content_version = next->get_texture_content_version();
	return true;
}

bool FeTextureContainer::get_visible() const
{
	if ( m_entry && !m_entry->is_loaded() )
		return false;

	return true;
}

bool FeTextureContainer::fix_masked_image()
{
	if ( m_entry )
	{
		auto &loader = FeImageLoader::get_ref();
		const bool premultiply = is_premultiplied();
		auto image = loader.mask_image( m_entry, m_mipmap, premultiply );
		if ( !image ) return false;
		loader.release_entry( &m_entry );
		m_entry = std::move( image );
		m_image_texture = loader.prepare_image( m_entry, m_mipmap, false, false, premultiply );
		m_content_version = next_texture_content_version();
		notify_texture_change();
		return true;
	}
	unsigned int width = 0;
	unsigned int height = 0;
	std::vector<unsigned char> pixels;
	if ( !copy_pixels_rgba( pixels, width, height ) )
		return false;

	if (( width == 0 ) || ( height == 0 ) || pixels.size() < 4 )
		return false;

	const unsigned char mask_r = pixels[0];
	const unsigned char mask_g = pixels[1];
	const unsigned char mask_b = pixels[2];
	const unsigned char mask_a = pixels[3];
	const std::size_t pixel_count = static_cast<std::size_t>( width ) * static_cast<std::size_t>( height );
	if ( pixels.size() < pixel_count * 4 )
		return false;

	for ( std::size_t i = 0; i < pixel_count; ++i )
	{
		const std::size_t offset = i * 4;
		if ( pixels[offset] == mask_r
			&& pixels[offset + 1] == mask_g
			&& pixels[offset + 2] == mask_b
			&& pixels[offset + 3] == mask_a )
		{
			pixels[offset + 3] = 0;
		}
	}

	FeImageLoader::get_ref().release_entry( &m_entry );
	m_pixel_cache = std::move( pixels );
	m_pixel_cache_valid = true;
	m_texture_size = { width, height };
	m_content_version = next_texture_content_version();
	notify_texture_change();
	return true;
}

struct RGBAPixel { std::uint8_t r,g,b,a; };
static std::vector<RGBAPixel> s_black_pixels;

bool FeTextureContainer::load_with_ffmpeg(
	const std::string &filename,
	bool is_image,
	bool synchronous )
{
	std::string loaded_name;
	bool res=false;

	loaded_name = filename;
	if ( loaded_name.compare( m_file_name ) == 0 )
		return true;

	clear();

	if ( !is_image && is_v4_script() && !synchronous )
	{
		m_pending_movie = new FeMedia( FeMedia::AudioVideo, m_audio_effects );
		m_pending_movie->open_async( "", loaded_name, true );
		m_movie_status = ( m_video_flags & VF_NoAutoStart ) ? 0 : 1;
		m_file_name = loaded_name;
		return true;
	}
	init_audio_effects();
	if ( !file_exists( loaded_name ) )
		return false;
	m_movie = new FeMedia( FeMedia::AudioVideo, m_audio_effects );
	res = m_movie->open( "", loaded_name );

	if ( !res )
	{
		FeLog() << "ERROR loading video: "
			<< loaded_name << std::endl;

		delete m_movie;
		m_movie = NULL;
		return false;
	}

	if ( m_movie )
		m_movie->set_fft_bands( m_fft_bands );

	if ( is_image && (!m_movie->is_multiframe()) )
	{
		m_movie_status = -1; // don't play if there is only one frame

		// if there is only one frame, then we can update the texture immediately
		// (the frame will have been preloaded) and delete our movie object now
		delete m_movie;
		m_movie = NULL;
	}
	else if (m_video_flags & VF_NoAutoStart)
		m_movie_status = 0; // 0=loaded but not on track to play
	else
		m_movie_status = 1; // 1=on track to be played

	unsigned int width = 0;
	unsigned int height = 0;
	if ( m_movie && m_movie->get_video_frame_dimensions( width, height ) )
		m_texture_size = { width, height };

	if ( res && !is_image )
	{
		m_pixel_cache.clear();
		m_pixel_cache_valid = false;
	}
	else
	{
		m_pixel_cache_valid = false;
	}
	m_file_name = loaded_name;
	m_content_version = next_texture_content_version();

	return true;
}

bool FeTextureContainer::try_to_load(
	const std::string &filename,
	bool is_image,
	bool synchronous )
{
	std::string loaded_name;

	if ( !is_image && FeMedia::is_supported_media_file( filename ) )
		return load_with_ffmpeg( filename, false, synchronous );

	FeImageLoader &il = FeImageLoader::get_ref();

	loaded_name = filename;
	if ( loaded_name.compare( m_file_name ) == 0 )
		return true;

	clear();


	auto *present = FePresent::script_get_fep();
	il.load_image_from_file( loaded_name, &m_entry,
		!synchronous && ( is_v4_script() || ( present && present->get_script_background_loading( m_script_id ) ) ),
		m_mipmap, &m_image_texture, !is_v4_script(), m_premultiply );
	m_file_name = loaded_name;
	if ( m_entry && m_entry->is_loaded() )
	{
		if ( m_entry->failed() )
		{
			clear();
			return false;
		}
		m_texture_size = { static_cast<unsigned int>( m_entry->get_width() ), static_cast<unsigned int>( m_entry->get_height() ) };
	}
	m_content_version = next_texture_content_version();

	return true;
}

Vec2u FeTextureContainer::get_texture_size() const
{
	if ( m_movie )
	{
		unsigned int width = 0;
		unsigned int height = 0;
		if ( m_movie->get_video_frame_dimensions( width, height ) && width > 0 && height > 0 )
			return { width, height };
	}

	if ( m_entry )
	{
		const unsigned int width = static_cast<unsigned int>( m_entry->get_width() );
		const unsigned int height = static_cast<unsigned int>( m_entry->get_height() );
		if ( width > 0 && height > 0 )
			return { width, height };
	}

	if ( m_texture_size.x > 0 && m_texture_size.y > 0 )
		return m_texture_size;

	return Vec2u();
}

const void *FeTextureContainer::get_texture_source_id() const
{
	if ( m_movie )
		return m_movie;
	if ( m_entry )
		return m_entry.get();
	return this;
}

int FeTextureContainer::get_texture_source_type() const
{
	if ( m_movie )
		return FeRenderTextureSourceMedia;
	return m_entry ? FeRenderTextureSourceImage : FeRenderTextureSourceContainer;
}

void FeTextureContainer::on_new_selection( FeSettings *feSettings )
{
	if (( m_type != IsStatic ) && ( m_art_update_trigger == ToNewSelection ))
		internal_update_selection( feSettings );
}

void FeTextureContainer::on_new_list( FeSettings *feSettings, bool new_display )
{
	if ( new_display )
	{
		m_current_filter_index=-1;
		if ( m_prepared ) m_prepared->m_current_filter_index = -1;
	}

	if (( m_type != IsStatic ) && ( m_art_update_trigger == EndNavigation || m_art_update_trigger == ToEndNavigation ))
		internal_update_selection( feSettings );
}

void FeTextureContainer::on_end_navigation( FeSettings *feSettings )
{
	if (( m_type != IsStatic ) && ( m_art_update_trigger == EndNavigation || m_art_update_trigger == ToEndNavigation ))
		internal_update_selection( feSettings );
}

void FeTextureContainer::internal_update_selection( FeSettings *feSettings )
{
	int filter_index = feSettings->get_filter_index_from_offset( m_filter_offset );
	int rom_index = feSettings->get_rom_index( filter_index, m_index_offset );
	auto *present = FePresent::script_get_fep();
	if ( !m_preload && is_v4_script() && ( present->is_preparing( m_script_id ) || !present->is_layout_loaded() ) )
	{
		if ( m_current_rom_index == rom_index && m_current_filter_index == filter_index )
		{
			discard_prepared();
			return;
		}
		if ( m_reuse && m_reuse->m_current_rom_index == rom_index && m_reuse->m_current_filter_index == filter_index ) return;
		if ( m_reuse ) { m_reuse->m_reserved = false; m_reuse = nullptr; }
		if ( m_current_rom_index >= 0 || !m_file_name.empty() ) reset_subimg();
		prepare().internal_update_selection( feSettings );
		return;
	}

	//
	// Optimization opportunity: We could already be showing the artwork for rom_index if the
	// layout uses the image swap() function... if we are, then there is no need to do anything...
	//
	if (( m_current_rom_index == rom_index )
				&& ( m_current_filter_index == filter_index ))
	{
#ifdef FE_DEBUG
		FeDebug() << "Texture internal update optimization: " << m_file_name
			<< " not reloaded." << std::endl;
#endif
		return;
	}

	if ( m_current_rom_index >= 0 || !m_file_name.empty() ) reset_subimg();
	m_current_rom_index = rom_index;
	m_current_filter_index = filter_index;

	std::vector<std::string> vid_list;
	std::vector<std::string> image_list;
	std::unique_ptr<FeRomInfo> rom_info;

	if ( m_type == IsArtwork )
	{
		FeRomInfo *rom	= feSettings->get_rom_absolute( filter_index, rom_index );
		if ( !rom )
			return;

		feSettings->get_best_artwork_file( *rom,
			m_art_name,
			vid_list,
			image_list,
			(m_video_flags & VF_DisableVideo) );
		if ( !vid_list.empty() && image_list.empty() )
		{
			if ( is_v4_script() ) rom_info = std::make_unique<FeRomInfo>( *rom );
			else
			{
				std::vector<std::string> ignored;
				feSettings->get_best_artwork_file( *rom, m_art_name, ignored, image_list, true );
			}
		}
	}
	else if ( m_type == IsDynamic )
	{
		std::string work = m_art_name;
		FePresent::script_process_magic_strings( work,
				m_filter_offset,
				m_index_offset );

		feSettings->get_best_dynamic_image_file( filter_index,
			rom_index,
			work,
			vid_list,
			image_list );
	}

	if ( m_video_flags & VF_DisableVideo )
		vid_list.clear();
	m_video_files = std::move( vid_list );
	m_image_files = std::move( image_list );
	load_next_artwork();
	m_rom_info = std::move( rom_info );
	notify_texture_change();
}

bool FeTextureContainer::load_next_artwork()
{
	while ( !m_video_files.empty() )
	{
		const std::string filename = m_video_files.front();
		m_video_files.erase( m_video_files.begin() );
		if ( try_to_load( filename ) )
			return true;
	}
	while ( !m_image_files.empty() )
	{
		const std::string filename = m_image_files.front();
		m_image_files.erase( m_image_files.begin() );
		if ( try_to_load( filename, true ) )
			return true;
	}
	clear();
	return false;
}

bool FeTextureContainer::tick( FeSettings *feSettings, bool play_movies )
{
	bool loaded = false;
	if ( m_prepared && !m_reuse )
	{
		loaded = m_prepared->tick( feSettings, false );
	}
	FeImageLoader::get_ref().release_entry( &m_previous_entry );
	if ( m_pending_movie )
	{
		const int result = m_pending_movie->get_open_result();
		if ( result == 0 )
			return false;
		if ( result < 0 )
		{
			if ( m_rom_info )
			{
				std::vector<std::string> ignored;
				feSettings->get_best_artwork_file( *m_rom_info, m_art_name, ignored, m_image_files, true );
			}
			clear();
			load_next_artwork();
			notify_texture_change();
			return true;
		}
		m_movie = m_pending_movie;
		m_pending_movie = NULL;
		FeImageLoader::get_ref().reap( std::move( m_audio_effects ) );
		m_audio_effects = m_movie->get_audio_effects();
		m_video_files.clear();
		m_image_files.clear();
		m_rom_info.reset();
		m_movie->set_fft_bands( m_fft_bands );
		// Opening already ran in the background; no scrolling delay is needed.
		m_movie_status = m_movie_status > 0 ? PLAY_COUNT : 0;
		unsigned int width = 0, height = 0;
		if ( m_movie->get_video_frame_dimensions( width, height ) )
			m_texture_size = { width, height };
		m_content_version = next_texture_content_version();
		notify_texture_change();
		loaded = true;
	}
	//
	// We have an m_entry if the image is being loaded in the background
	//
	if ( m_entry && m_texture_size.x == 0 && m_entry->is_loaded() )
	{
		if ( m_entry->failed() )
		{
			clear();
			load_next_artwork();
		}
		else
		{
			m_texture_size = { static_cast<unsigned int>( m_entry->get_width() ), static_cast<unsigned int>( m_entry->get_height() ) };
			m_content_version = next_texture_content_version();
			m_video_files.clear();
			m_image_files.clear();
		}
		notify_texture_change();
		return true;
	}

	if ( !m_movie )
		return loaded;

	m_audio_effects->update_all();

	if ( !play_movies || (m_video_flags & VF_DisableVideo) )
		return loaded;

	if ( m_movie_status > 0 && m_movie_status < PLAY_COUNT && !is_v4_script() )
	{
		// Legacy scrolling delays playback; prepared version-4 media is ready.
		m_movie_status++;
		return false;
	}
	start_movie( feSettings );
	if ( m_movie_status > 0 && !(m_video_flags & VF_NoLoop) && !m_movie->is_playing() )
		m_movie->play();

	if ( m_movie->tick() )
	{
		m_content_version = next_texture_content_version();
		m_pixel_cache.clear();
		m_pixel_cache_valid = false;
		return true;
	}

	return loaded;
}

void FeTextureContainer::start_movie( FeSettings *feSettings )
{
	if ( !m_movie || (m_video_flags & VF_DisableVideo) ) return;
	const float volume = m_video_flags & VF_NoAudio ? 0.f
		: m_volume * feSettings->get_play_volume( FeSoundInfo::Movie ) / 100.0;
	if ( volume != m_movie->getVolume() ) m_movie->setVolume( volume );
	if ( m_pan != m_movie->getPan() ) m_movie->setPan( m_pan );
	if ( m_movie_status > 0 && m_movie_status <= PLAY_COUNT )
	{
		m_movie_status = PLAY_COUNT + 1;
		m_movie->play();
	}
}

void FeTextureContainer::set_play_state( bool play )
{
	if ( m_prepared ) m_prepared->set_play_state( play );
	if ( m_pending_movie )
	{
		m_movie_status = play ? 1 : 0;
		return;
	}
	if (m_movie)
	{
		if ( play == get_play_state() )
			return;

		if ( m_movie_status > PLAY_COUNT )
		{
			if ( play )
			{
				m_movie->stop();
				m_movie->play();
			}
			else
			{
				m_movie->stop();
				m_movie_status = 0;
			}
		}
		else if ( m_movie_status >= 0 )
		{
			// m_movie_status is 0 if a movie is loaded but the VF_NoAutoStart flag is set.
			// If movie is in this state and user wants to play then put it on track to be played.
			//
			if (( m_movie_status == 0 ) && ( play ))
				m_movie_status = 1;
			else if ( !play )
				m_movie_status = 0;
		}
	}
}

bool FeTextureContainer::get_play_state() const
{
	if ( m_movie )
	{
		if ( m_movie_status > PLAY_COUNT )
			return m_movie->is_playing();
		else
			// if status > 0, we are in the process of starting to play
			return ( m_movie_status > 0 );
	}

	return false;
}

void FeTextureContainer::set_index_offset( int io, bool do_update )
{
	if ( m_index_offset != io || m_file_name.empty() )
	{
		m_index_offset = io;

		if ( do_update )
			FePresent::script_do_update( this, true );
	}
}

int FeTextureContainer::get_index_offset() const
{
	return m_index_offset;
}

void FeTextureContainer::set_filter_offset( int fo, bool do_update )
{
	if ( m_filter_offset != fo || m_file_name.empty() )
	{
		m_filter_offset = fo;

		if ( do_update )
			FePresent::script_do_update( this, true );
	}
}

int FeTextureContainer::get_filter_offset() const
{
	return m_filter_offset;
}

void FeTextureContainer::set_video_flags( FeVideoFlags f )
{
	const bool was_disabled = ( m_video_flags & VF_DisableVideo ) != 0;
	m_video_flags = f;
	if ( m_prepared ) m_prepared->set_video_flags( f );
	if ( m_type == IsArtwork && was_disabled != ( ( f & VF_DisableVideo ) != 0 ) && FePresent::script_get_fep() )
	{
		FePresent::script_do_update( this, true );
		return;
	}
	if ( m_pending_movie )
	{
		if ( f & ( VF_DisableVideo | VF_NoAutoStart ) )
			m_movie_status = 0;
		else if ( was_disabled )
			m_movie_status = 1;
	}

	if ( m_movie )
	{
		if ( f & VF_DisableVideo )
		{
			m_movie->stop();
			m_movie_status = 0;
		}
		else if ( was_disabled && !( f & VF_NoAutoStart ) )
			m_movie_status = 1;
		if ( m_movie_status > 0 && m_video_flags & VF_NoAutoStart )
			m_movie_status = 0;
	}
}

FeVideoFlags FeTextureContainer::get_video_flags() const
{
	return m_video_flags;
}

int FeTextureContainer::get_video_duration() const
{
	if ( m_movie )
		return m_movie->get_duration().asMilliseconds();

	return 0;
}

int FeTextureContainer::get_video_time() const
{
	if ( m_movie )
		return m_movie->get_video_time().asMilliseconds();

	return 0;
}

void FeTextureContainer::load_file( const char *n )
{
	load_file( n, false );
}

void FeTextureContainer::load_file( const char *n, bool synchronous )
{
	auto *present = FePresent::script_get_fep();
	if ( !m_preload ) reset_subimg();
	if ( !synchronous && !m_preload && is_v4_script() && present && ( present->is_preparing( m_script_id ) || !present->is_layout_loaded() ) )
	{
		if ( m_reuse ) { m_reuse->m_reserved = false; m_reuse = nullptr; }
		prepare().load_file( n );
		return;
	}
	if ( !m_preload ) discard_prepared();
	m_video_files.clear();
	m_image_files.clear();
	m_rom_info.reset();
	std::string filename = clean_path( n );

	if ( filename.empty() )
	{
		clear();
		notify_texture_change();
		return;
	}

	if ( is_relative_path( filename ) )
		filename = FePresent::script_get_base_path() + filename;

	bool is_image=tail_compare( filename, FE_ART_EXTENSIONS );
	try_to_load( filename, is_image, synchronous );
	notify_texture_change();
}

const char *FeTextureContainer::get_file_name() const
{
	return m_file_name.c_str();
}

int FeTextureContainer::get_type() const
{
	return m_type == IsArtwork ? FePresentableTypeArtwork : FePresentableTypeImage;
}

bool FeTextureContainer::get_magic() const
{
	return m_type == IsDynamic;
}

void FeTextureContainer::set_trigger( int t )
{
	m_art_update_trigger = t;
}

int FeTextureContainer::get_trigger() const
{
	return m_art_update_trigger;
}


void FeTextureContainer::transition_swap( FeBaseTextureContainer *o )
{
	FeTextureContainer *o_up = o->get_derived_texture_container();
	if ( o_up )
	{
		m_art_name.swap( o_up->m_art_name );
		std::swap( m_index_offset, o_up->m_index_offset );
		std::swap( m_filter_offset, o_up->m_filter_offset );
		std::swap( m_type, o_up->m_type );
		std::swap( m_art_update_trigger, o_up->m_art_update_trigger );
		m_prepared.swap( o_up->m_prepared );
		std::swap( m_reuse, o_up->m_reuse );
	}

	FeBaseTextureContainer::transition_swap( o );
}

FeTextureContainer *FeTextureContainer::get_derived_texture_container()
{
	return this;
}

void FeTextureContainer::clear()
{
	m_rom_info.reset();
	m_image_texture.reset();
	FeImageLoader::get_ref().release_entry( &m_previous_entry );
	m_previous_entry = std::move( m_entry );
	m_movie_status = -1;
	m_file_name.clear();
	m_pixel_cache.clear();
	m_pixel_cache_valid = false;
	m_texture_size = { 0, 0 };
	m_content_version = next_texture_content_version();

	// If a movie is running, close it...
	if ( m_pending_movie )
	{
		FeImageLoader::get_ref().reap_video( m_pending_movie );
		m_pending_movie = NULL;
	}
	if ( m_movie )
	{
		FeImageLoader &il = FeImageLoader::get_ref();
		il.reap_video( m_movie );
		m_movie=NULL;
	}

	if ( m_entry )
	{
		FeImageLoader &il = FeImageLoader::get_ref();
		il.release_entry( &m_entry );
	}
}

bool FeTextureContainer::copy_pixels_rgba( std::vector<unsigned char> &pixels, unsigned int &width, unsigned int &height ) const
{
	if ( m_movie && m_movie->copy_video_frame_rgba( pixels, width, height ) )
		return true;

	if ( m_entry && m_entry->is_loaded() )
	{
		width = static_cast<unsigned int>( m_entry->get_width() );
		height = static_cast<unsigned int>( m_entry->get_height() );
		if ( width == 0 || height == 0 )
			return false;

		return m_entry->copy_pixels( pixels );
	}

	width = m_texture_size.x;
	height = m_texture_size.y;
	if ( width == 0 || height == 0 )
		return false;

	if ( m_pixel_cache_valid )
	{
		pixels = m_pixel_cache;
		return !pixels.empty();
	}

	return false;
}

bool FeTextureContainer::copy_pixels_rgba_to( void *pixels, std::size_t pixel_count, unsigned int &width, unsigned int &height ) const
{
	if ( m_movie )
	{
		if ( !pixels )
			return m_movie->get_video_frame_dimensions( width, height );

		return m_movie->copy_video_frame_rgba_to( pixels, pixel_count, width, height );
	}

	if ( m_entry && m_entry->is_loaded() )
	{
		width = static_cast<unsigned int>( m_entry->get_width() );
		height = static_cast<unsigned int>( m_entry->get_height() );
		if ( width == 0 || height == 0 )
			return false;

		if ( !pixels )
			return true;

		const std::size_t data_size = static_cast<std::size_t>( width ) * static_cast<std::size_t>( height ) * 4;
		if ( pixel_count < data_size )
			return false;

		std::vector<unsigned char> source;
		if ( !m_entry->copy_pixels( source ) ) return false;
		std::memcpy( pixels, source.data(), data_size );
		return true;
	}

	width = m_texture_size.x;
	height = m_texture_size.y;
	if ( width == 0 || height == 0 )
		return false;

	if ( !pixels )
		return true;

	const std::size_t data_size = static_cast<std::size_t>( width ) * static_cast<std::size_t>( height ) * 4;
	if ( pixel_count < data_size )
		return false;

	if ( m_pixel_cache_valid )
	{
		if ( m_pixel_cache.size() < data_size )
			return false;

		std::memcpy( pixels, m_pixel_cache.data(), data_size );
		return true;
	}

	return false;
}

void FeTextureContainer::set_smooth( bool s )
{
	m_smooth = s;
}

bool FeTextureContainer::get_smooth() const
{
	return m_smooth;
}

void FeTextureContainer::set_mipmap( bool m )
{
	m_mipmap = m;
	if ( m_entry ) m_image_texture = FeImageLoader::get_ref().prepare_image( m_entry, m, false, false, is_premultiplied() );
}

bool FeTextureContainer::get_mipmap() const
{
	return m_mipmap;
}

bool FeTextureContainer::is_premultiplied() const
{
	return m_entry && m_image_texture && m_image_texture->premultiplied;
}

void FeTextureContainer::set_premultiply( bool enabled )
{
	auto &loader = FeImageLoader::get_ref();
	if ( enabled && !loader.can_premultiply() )
	{
		FeLog() << "SDL: GPU image premultiplication unavailable" << std::endl;
		return;
	}
	m_premultiply = enabled;
	if ( m_prepared ) m_prepared->set_premultiply( enabled );
	if ( enabled && m_entry && !is_premultiplied() )
	{
		auto texture = loader.prepare_image( m_entry, m_mipmap, false, false, true );
		if ( texture ) m_image_texture = std::move( texture );
		FePresent::script_flag_redraw();
	}
}

void FeTextureContainer::set_repeat( bool r )
{
	m_repeat = r;
}

bool FeTextureContainer::get_repeat() const
{
	return m_repeat;
}

void FeTextureContainer::set_volume( float v )
{
	if ( v == m_volume ) return;

	if ( v < 0.0 ) v = 0.0;
	if ( v > 100.0 ) v = 100.0;
	m_volume = v;
	if ( m_prepared ) m_prepared->set_volume( v );
}

float FeTextureContainer::get_volume() const
{
	return m_volume;
}

void FeTextureContainer::set_pan( float p )
{
	if ( p == m_pan ) return;
	m_pan = std::clamp( p, -1.0f, 1.0f );
	if ( m_prepared ) m_prepared->set_pan( m_pan );
}

float FeTextureContainer::get_pan() const
{
	return m_pan;
}

void FeTextureContainer::set_fft_bands( int count )
{
	m_fft_bands = count;
	if ( m_prepared ) m_prepared->set_fft_bands( count );

	if ( m_movie )
		m_movie->set_fft_bands( count );
}

int FeTextureContainer::get_fft_bands() const
{
	if ( m_movie )
		return m_movie->get_fft_bands();
	else
		return m_fft_bands;
}

void FeTextureContainer::clear_video_frame()
{
	if ( m_movie )
		m_movie->clear_video_frame();
}

float FeTextureContainer::get_sample_aspect_ratio() const
{
	if ( m_movie )
		return m_movie->get_aspect_ratio();
	return 1.f;
}

bool FeTextureContainer::is_volatile_texture() const
{
	return ( m_movie != NULL );
}

unsigned long long FeTextureContainer::get_texture_content_version() const
{
	if ( m_entry && m_entry->is_loaded() )
		return m_entry->get_version();
	return m_content_version;
}

FeMedia *FeTextureContainer::get_media() const
{
	return m_movie;
}

void FeTextureContainer::release_audio( bool state )
{
}

float FeTextureContainer::get_vu_mono() const
{
	if ( !m_movie ) return 0.0f;
	auto* visualiser = m_audio_effects->get_effect<FeAudioVisualiser>();
	return visualiser ? visualiser->get_vu_mono() : 0.0f;
}

float FeTextureContainer::get_vu_left() const
{
	if ( !m_movie ) return 0.0f;
	auto* visualiser = m_audio_effects->get_effect<FeAudioVisualiser>();
	return visualiser ? visualiser->get_vu_left() : 0.0f;
}

float FeTextureContainer::get_vu_right() const
{
	if ( !m_movie ) return 0.0f;
	auto* visualiser = m_audio_effects->get_effect<FeAudioVisualiser>();
	return visualiser ? visualiser->get_vu_right() : 0.0f;
}

float FeTextureContainer::get_sample() const
{
	return m_movie ? m_movie->get_sample() : 0.0f;
}

float FeTextureContainer::get_sample_left() const
{
	return m_movie ? m_movie->get_sample_left() : 0.0f;
}

float FeTextureContainer::get_sample_right() const
{
	return m_movie ? m_movie->get_sample_right() : 0.0f;
}

const std::vector<float> *FeTextureContainer::get_fft_mono_ptr() const
{
	if ( !m_movie )
	{
		m_fft_mono.assign( m_fft_bands, 0.0f );
		return &m_fft_mono;
	}
	auto* visualiser = m_audio_effects->get_effect<FeAudioVisualiser>();
	if ( !visualiser )
		return nullptr;
	// Script array views outlive a media change. Keep their storage on the
	// texture container rather than on the retired producer's effects.
	m_fft_mono = *visualiser->get_fft_mono_ptr();
	return &m_fft_mono;
}

const std::vector<float> *FeTextureContainer::get_fft_left_ptr() const
{
	if ( !m_movie )
	{
		m_fft_left.assign( m_fft_bands, 0.0f );
		return &m_fft_left;
	}
	auto* visualiser = m_audio_effects->get_effect<FeAudioVisualiser>();
	if ( !visualiser )
		return nullptr;
	m_fft_left = *visualiser->get_fft_left_ptr();
	return &m_fft_left;
}

const std::vector<float> *FeTextureContainer::get_fft_right_ptr() const
{
	if ( !m_movie )
	{
		m_fft_right.assign( m_fft_bands, 0.0f );
		return &m_fft_right;
	}
	auto* visualiser = m_audio_effects->get_effect<FeAudioVisualiser>();
	if ( !visualiser )
		return nullptr;
	m_fft_right = *visualiser->get_fft_right_ptr();
	return &m_fft_right;
}

Vec2f FeSurfaceTextureContainer::get_grid_size() const
{
	return Vec2f( get_texture_size() );
}

FeSurfaceTextureContainer::FeSurfaceTextureContainer( int width, int height, bool flip_y )
	: m_flip_y( flip_y ),
	m_clear( true ),
	m_redraw( true ),
	m_mipmap( false ),
	m_msaa( true ),
	m_aniso( true ),
	m_repeat( false ),
	m_smooth( false ),
	m_texture_size(
		( width > 0 && height > 0 ) ? static_cast<unsigned int>( width ) : 0,
		( width > 0 && height > 0 ) ? static_cast<unsigned int>( height ) : 0 )
{
}

bool FeSurfaceTextureContainer::copy_pixels_rgba( std::vector<unsigned char> &pixels, unsigned int &width, unsigned int &height ) const
{
	FePresent *fep = FePresent::script_get_fep();
	if ( fep )
	{
		std::vector<std::uint8_t> sdl_pixels;
		int sdl_width = 0;
		int sdl_height = 0;
		if ( fep->get_gpu_context().capture_surface_rgba( this, sdl_pixels, sdl_width, sdl_height ) )
		{
			width = static_cast<unsigned int>( sdl_width );
			height = static_cast<unsigned int>( sdl_height );
			pixels.assign( sdl_pixels.begin(), sdl_pixels.end() );
			if ( m_flip_y )
			{
				const std::size_t row = static_cast<std::size_t>( width ) * 4;
				for ( unsigned int y = 0; y < height / 2; ++y )
					std::swap_ranges( pixels.begin() + y * row, pixels.begin() + ( y + 1 ) * row,
						pixels.begin() + ( height - 1 - y ) * row );
			}
			return true;
		}
	}
	return false;
}

bool FeSurfaceTextureContainer::copy_pixels_rgba_to( void *pixels, std::size_t pixel_count, unsigned int &width, unsigned int &height ) const
{
	std::vector<unsigned char> rgba;
	if ( !copy_pixels_rgba( rgba, width, height ) )
		return false;
	if ( !pixels )
		return true;
	if ( pixel_count < rgba.size() )
		return false;
	std::memcpy( pixels, rgba.data(), rgba.size() );
	return true;
}

FeSurfaceTextureContainer::~FeSurfaceTextureContainer()
{
	while ( !elements.empty() )
	{
		FeBasePresentable *p = elements.back();
		elements.pop_back();
		delete p;
	}
}

Vec2u FeSurfaceTextureContainer::get_texture_size() const
{
	return m_texture_size;
}

void FeSurfaceTextureContainer::on_new_selection( FeSettings *s )
{
	update_elements( s, false );
}

void FeSurfaceTextureContainer::on_end_navigation( FeSettings *feSettings )
{
}

void FeSurfaceTextureContainer::on_new_list( FeSettings *s, bool )
{
	//
	// We don't do any scaling of the objects when they are being drawn
	// to the surface.
	//
	update_elements( s, true );
}

void FeSurfaceTextureContainer::on_redraw_surfaces()
{
}

void FeSurfaceTextureContainer::set_smooth( bool s )
{
	m_smooth = s;
}

bool FeSurfaceTextureContainer::get_smooth() const
{
	return m_smooth;
}

void FeSurfaceTextureContainer::set_mipmap( bool m )
{
	m_mipmap = m;
}

bool FeSurfaceTextureContainer::get_mipmap() const
{
	return m_mipmap;
}

void FeSurfaceTextureContainer::set_msaa( bool m )
{
	m_msaa = m;
}

bool FeSurfaceTextureContainer::get_msaa() const
{
	return m_msaa;
}

void FeSurfaceTextureContainer::set_aniso( bool a )
{
	m_aniso = a;
}

bool FeSurfaceTextureContainer::get_aniso() const
{
	return m_aniso;
}

void FeSurfaceTextureContainer::set_clear( bool c )
{
	m_clear = c;
}

bool FeSurfaceTextureContainer::get_clear() const
{
	return m_clear;
}

void FeSurfaceTextureContainer::set_repeat( bool r )
{
	m_repeat = r;
}

bool FeSurfaceTextureContainer::get_repeat() const
{
	return m_repeat;
}

void FeSurfaceTextureContainer::set_redraw( bool r )
{
	m_redraw = r;
}

bool FeSurfaceTextureContainer::get_redraw() const
{
	return m_redraw;
}

bool FeSurfaceTextureContainer::is_volatile_texture() const
{
	return true;
}

int FeSurfaceTextureContainer::get_width() const
{
	return static_cast<int>( m_texture_size.x );
}

int FeSurfaceTextureContainer::get_height() const
{
	return static_cast<int>( m_texture_size.y );
}

FePresentableParent *FeSurfaceTextureContainer::get_presentable_parent()
{
	return this;
}

int FeSurfaceTextureContainer::get_type() const
{
	return FePresentableTypeSurface;
}

FeImage::FeImage(
	FePresentableParent &p,
	FeBaseTextureContainer *tc,
	float x,
	float y,
	float w,
	float h
):
	FeBasePresentable( p ),
	m_tex( tc ),
	m_sprite(),
	m_sprite_legacy(),
	m_subimg_set( 0 ),
	m_pos( x, y ),
	m_size( w, h ),
	m_auto_size( w == 0, h == 0 ),
	m_origin( 0.f, 0.f, 0.f ),
	m_transform_origin( 0.f, 0.f ),
	m_transform_origin_type( FeAlign::TopLeft ),
	m_anchor( 0.f, 0.f, 0.f ),
	m_anchor_type( FeAlign::TopLeft ),
	m_rotation( 0.0 ),
	m_rotation_origin( 0.f, 0.f, 0.f ),
	m_rotation_origin_type( FeAlign::TopLeft ),
	m_crop( true ),
	m_fit( Fill ),
	m_fit_anchor( 0.5f, 0.5f ),
	m_fit_anchor_type( FeAlign::Centre ),
	m_blend_mode( FeBlend::Alpha ),
	m_preserve_aspect_ratio( false ),
	m_force_aspect_ratio( 0.0 ),
	m_fft_data_zero( FeAudioVisualiser::FFT_BANDS_MAX, 0.0f ),
	m_fft_zero_wrapper( &m_fft_data_zero ),
	m_fft_array_wrapper( &m_fft_data_zero )
{
	ASSERT( m_tex );
	if ( auto *present = FePresent::script_get_fep() ) m_mask_script_id = present->get_script_id();
	m_tex->register_image( this );
	scale();
}

FeImage::FeImage( FeImage *o, FePresentableParent &p ):
	FeBasePresentable( o, p ),
	m_tex( o->m_tex ),
	m_sprite( o->m_sprite ),
	m_sprite_legacy( o->m_sprite_legacy ),
	m_subimg_set( o->m_subimg_set ),
	m_pos( o->m_pos ),
	m_size( o->m_size ),
	m_auto_size( o->m_auto_size ),
	m_origin( o->m_origin ),
	m_transform_origin( o->m_transform_origin ),
	m_transform_origin_type( o->m_transform_origin_type ),
	m_anchor( o->m_anchor ),
	m_anchor_type( o->m_anchor_type ),
	m_rotation( o->m_rotation ),
	m_rotation_origin( o->m_rotation_origin ),
	m_rotation_origin_type( o->m_rotation_origin_type ),
	m_crop( o->m_crop ),
	m_fit( o->m_fit ),
	m_fit_anchor( o->m_fit_anchor ),
	m_fit_anchor_type( o->m_fit_anchor_type ),
	m_blend_mode( o->m_blend_mode ),
	m_preserve_aspect_ratio( o->m_preserve_aspect_ratio ),
	m_force_aspect_ratio( o->m_force_aspect_ratio ),
	m_fft_data_zero( FeAudioVisualiser::FFT_BANDS_MAX, 0.0f ),
	m_fft_zero_wrapper( &m_fft_data_zero ),
	m_fft_array_wrapper( &m_fft_data_zero )
{
	m_mask = o->m_mask;
	m_mask_entry = o->m_mask_entry;
	m_mask_texture = o->m_mask_texture;
	m_mask_border = o->m_mask_border;
	m_mask_padding = o->m_mask_padding;
	m_mask_border_scale = o->m_mask_border_scale;
	m_scale_style = o->m_scale_style;
	m_letterbox = o->m_letterbox;
	m_mask_rect = o->m_mask_rect;
	m_letterbox_fill = o->m_letterbox_fill;
	m_letterbox_sprite = o->m_letterbox_sprite;
	if ( auto *present = FePresent::script_get_fep() )
	{
		m_mask_script_id = present->get_script_id();
		if ( !m_mask.empty() || m_letterbox ) present->m_masked_images.insert( this );
	}
	set_visible( o->get_visible() );
	set_z( o->get_z() );
	script_set_shader( o->get_shader() );
	set_rotation_x( o->get_rotation_x() );
	set_rotation_y( o->get_rotation_y() );
	set_rotation_order( o->get_rotation_order() );
	set_zorder( o->get_zorder() );
	set_zbuffer( o->get_zbuffer() );
	set_smooth( o->get_smooth() );
	m_tex->register_image( this );
}

FeImage::~FeImage()
{
	while ( !m_stencil_users.empty() ) m_stencil_users.back()->set_stencil( nullptr );
	m_tex->unregister_image( this );
	if ( auto *present = FePresent::script_get_fep() ) present->m_masked_images.erase( this );
	FeImageLoader::get_ref().release_entry( &m_mask_entry );
	FeImageLoader::get_ref().reap( std::move( m_mask_texture ) );
}

const FeBaseTextureContainer *FeImage::get_texture_container() const
{
	return m_tex;
}

bool FeImage::get_visible() const
{
	if ( !FeBasePresentable::get_visible() || !m_tex )
		return false;

	return m_tex->get_visible();

}

void FeImage::texture_changed( FeBaseTextureContainer *new_tex )
{
	if ( new_tex )
	{
		if ( new_tex != m_tex ) m_subimg_set = 0;
		m_tex = new_tex;
	}

	const Vec2u size = m_tex->get_texture_size();
	// A background load can finish after the script has selected a sprite.
	FloatRect rect = m_sprite.getTextureRect();
	if ( !( m_subimg_set & SubimgX ) ) rect.position.x = 0.f;
	if ( !( m_subimg_set & SubimgY ) ) rect.position.y = 0.f;
	if ( !( m_subimg_set & SubimgWidth ) ) rect.size.x = static_cast<float>( size.x );
	if ( !( m_subimg_set & SubimgHeight ) ) rect.size.y = static_cast<float>( size.y );
	m_sprite.setTextureRect( rect );

	scale();
}

FeImage::GeometryPreview::GeometryPreview( FeImage &target, FeBaseTextureContainer *next )
	: image( target ), texture( target.m_tex ), sprite( target.m_sprite ),
	letterbox_sprite( target.m_letterbox_sprite ), size( target.m_size ),
	snap_offset( target.m_snap_offset ), fit_rect( target.m_fit_rect ),
	mask_rect( target.m_mask_rect ), letterbox_fill( target.m_letterbox_fill ),
	vertices( std::move( target.m_render_vertices ) ), letterbox_vertices( std::move( target.m_letterbox_vertices ) )
{
	image.m_tex = next;
	image.texture_changed();
}

FeImage::GeometryPreview::~GeometryPreview()
{
	image.m_tex = texture;
	image.m_sprite = sprite;
	image.m_letterbox_sprite = letterbox_sprite;
	image.m_size = size;
	image.m_snap_offset = snap_offset;
	image.m_fit_rect = fit_rect;
	image.m_mask_rect = mask_rect;
	image.m_letterbox_fill = letterbox_fill;
	image.m_render_vertices = std::move( vertices );
	image.m_letterbox_vertices = std::move( letterbox_vertices );
}

void FeImage::on_transform_update()
{
	scale();
}

FeImage *FeImage::selection_source() const
{
	// The original image registers before its clones.
	return m_tex->m_images.front();
}

int FeImage::getIndexOffset() const
{
	return selection_source()->m_index_offset;
}

int FeImage::getFilterOffset() const
{
	return selection_source()->m_filter_offset;
}

int FeImage::get_effective_index_offset() const
{
	return selection_source()->FeBasePresentable::get_effective_index_offset();
}

int FeImage::get_effective_filter_offset() const
{
	return selection_source()->FeBasePresentable::get_effective_filter_offset();
}

void FeImage::setIndexOffset( int io )
{
	auto *source = selection_source();
	source->m_index_offset = io;
	source->on_group_update();
}

void FeImage::setFilterOffset( int fo )
{
	auto *source = selection_source();
	source->m_filter_offset = fo;
	source->on_group_update();
}

void FeImage::rawset_index_offset( int io )
{
	auto *source = selection_source();
	source->m_index_offset = io;
	source->on_group_update( false );
}

void FeImage::rawset_filter_offset( int fo )
{
	auto *source = selection_source();
	source->m_filter_offset = fo;
	source->on_group_update( false );
}

void FeImage::on_group_update( bool update )
{
	if ( this != selection_source() ) return;
	auto *texture = m_tex->get_derived_texture_container();
	if ( !texture ) return; // A surface's contents have their own selection context.
	const int index = get_effective_index_offset();
	const int filter = get_effective_filter_offset();
	const bool changed = index != texture->get_index_offset() || filter != texture->get_filter_offset();
	texture->set_index_offset( index, false );
	texture->set_filter_offset( filter, false );
	if ( update && ( changed || !texture->get_file_name()[0] ) )
		FePresent::script_do_update( texture, true );
}

bool FeImage::fix_masked_image()
{
	return m_tex->fix_masked_image();
}

bool FeImage::supports_stencil() const
{
	return m_subimg_set == 0 && m_blend_mode == FeBlend::Alpha
		&& !m_tex->get_repeat() && !m_sprite_legacy.is_active()
		&& m_sprite.getCrop() == FloatEdges();
}

bool FeImage::build_stencil_plane( FeRenderImagePlane &result, FeRenderImagePlane &mask_plane ) const
{
	const Vec2u texture_size = m_tex->get_texture_size();
	if ( texture_size.x == 0 || texture_size.y == 0 )
		return false;
	result.texture.texture_id = m_tex->get_texture_source_id();
	result.texture.texture_source_type = m_tex->get_texture_source_type();
	result.texture.width = static_cast<float>( texture_size.x );
	result.texture.height = static_cast<float>( texture_size.y );
	result.texture.smooth = m_tex->get_smooth();
	result.texture.mipmap = m_tex->get_mipmap();
	result.texture.premultiplied = m_tex->is_premultiplied();
	result.texture.dynamic = m_tex->is_volatile_texture();
	result.texture.blocking = m_tex->is_texture_blocking();
	result.texture.content_version = m_tex->get_texture_content_version();
	std::vector<FeRenderVertex> vertices;
	m_sprite.append_render_vertices( vertices, get_z() - m_anchor.z, Vec2f(), true );
	if ( vertices.size() < 3 )
		return false;
	// Use the actual padded mesh, including its clamped border scale.
	std::size_t corners[] = { 0, 0, 0 };
	for ( std::size_t i = 1; i < vertices.size(); ++i )
	{
		if ( vertices[i].u1 > vertices[corners[1]].u1 ) corners[1] = i;
		if ( vertices[i].v1 > vertices[corners[2]].v1 ) corners[2] = i;
	}
	for ( int i = 0; i < 3; ++i )
	{
		const FeRenderVertex &point = vertices[corners[i]];
		result.points[i * 3] = point.x;
		result.points[i * 3 + 1] = point.y;
		result.points[i * 3 + 2] = point.z;
	}
	const IntEdges &border = m_sprite.getBorder();
	const Vec2f scale = m_sprite.getScale();
	const float padding_scale = m_sprite.getPaddingScale( Vec2f(
		std::abs( scale.x * texture_size.x ), std::abs( scale.y * texture_size.y ) ) );
	const float width = vertices[corners[1]].u1 - vertices[0].u1;
	const float height = vertices[corners[2]].v1 - vertices[0].v1;
	const int borders[] = { border.left, border.top, border.right, border.bottom };
	for ( int i = 0; i < 4; ++i )
	{
		const float size = i % 2 == 0 ? width : height;
		result.source_border[i] = static_cast<float>( borders[i] ) / ( i % 2 == 0 ? texture_size.x : texture_size.y );
		result.dest_border[i] = size > 0.0f ? borders[i] * padding_scale / size : 0.0f;
	}
	if ( !m_mask.empty() || m_letterbox )
	{
		FeRenderGeometry mask;
		build_mask_geometry( mask, vertices );
		mask_plane.texture = mask.mask_texture;
		if ( !m_mask.empty() && !mask_plane.texture.texture_id ) return false;
		mask_plane.fill = m_letterbox ? m_letterbox_fill : 0;
		bool padded = m_mask_padding.left > 0 || m_mask_padding.top > 0 || m_mask_padding.right > 0 || m_mask_padding.bottom > 0;
		mask_plane.clip = !m_letterbox
			? ( padded ? FeRenderCoverageSharedAlphaEdge : 0 )
			: ( mask_plane.fill == 0 && ( padded || m_sprite.getPadding() != FloatEdges() ) ? FeRenderCoverageImageRect : 0 );
		mask_plane.empty = mask.mask_rect[2] <= 0.f || mask.mask_rect[3] <= 0.f;
		if ( !mask_plane.empty )
		{
			const float *points = m_letterbox ? mask.mask_points : result.points;
			const float extent[] = { m_letterbox ? mask.mask_size[0] : width, m_letterbox ? mask.mask_size[1] : height };
			if ( extent[0] <= 0.f || extent[1] <= 0.f ) return false;
			const float left = mask.mask_rect[0] - ( m_letterbox ? 0.f : vertices[0].u1 );
			const float top = mask.mask_rect[1] - ( m_letterbox ? 0.f : vertices[0].v1 );
			for ( int i = 0; i < 3; ++i )
				for ( int axis = 0; axis < 3; ++axis )
					mask_plane.points[i * 3 + axis] = points[axis]
						+ ( points[3 + axis] - points[axis] ) * ( left + ( i == 1 ? mask.mask_rect[2] : 0.f ) ) / extent[0]
						+ ( points[6 + axis] - points[axis] ) * ( top + ( i == 2 ? mask.mask_rect[3] : 0.f ) ) / extent[1];
			if ( mask_plane.texture.texture_id ) for ( int i = 0; i < 4; ++i )
			{
				mask_plane.source_border[i] = mask.mask_border[i] / ( i % 2 == 0 ? mask.mask_texture.width : mask.mask_texture.height );
				mask_plane.dest_border[i] = mask.mask_border[i] * mask.mask_scale / mask.mask_rect[2 + i % 2];
			}
		}
	}
	const auto transform = get_draw_transform();
	for ( auto *plane : { &result, &mask_plane } )
		if ( plane->texture.texture_id || plane->fill )
			for ( int i = 0; i < 3; ++i )
			{
				float *point = plane->points + i * 3;
				Vec3f p = transform.transform_point( Vec3f( point[0], point[1], point[2] ) );
				point[0] = p.x; point[1] = p.y; point[2] = p.z;
			}
	return result.texture.texture_id != nullptr;
}

bool FeImage::build_render_geometry( FeRenderGeometry &geometry ) const
{
	geometry.clear();

	const Vec2u texture_size = m_tex->get_texture_size();
	if ( texture_size.x == 0 || texture_size.y == 0 )
		return false;
	// Match the samples on both sides of a shared edge, including translucent outlines.
	const FeImage *cutout = get_stencil_invert() ? get_stencil() : nullptr;
	if ( ( cutout || !m_stencil_users.empty() ) && supports_stencil() )
	{
		if ( cutout && cutout->supports_stencil() )
		{
			if ( !cutout->build_stencil_plane( geometry.cutout_plane, geometry.cutout_mask_plane ) )
				return false;
			geometry.cutout_mode |= FeRenderCutoutApply;
			geometry.cutout_id = cutout;
		}
		for ( const auto *user : m_stencil_users )
		{
			if ( !user->get_stencil_invert() ) continue;
			const auto *image = dynamic_cast<const FeImage *>( user );
			if ( image && image->supports_stencil() )
			{
				geometry.cutout_mode |= FeRenderCutoutSource;
				break;
			}
		}
		if ( geometry.cutout_mode != 0 && !build_stencil_plane( geometry.image_plane, geometry.image_mask_plane ) )
			return false;
	}

	if ( m_sprite_legacy.is_active() )
		m_sprite_legacy.append_render_vertices( m_sprite, m_render_vertices, get_z() - m_anchor.z, !m_mask.empty() || m_letterbox );
	else
		m_sprite.append_render_vertices( m_render_vertices, get_z() - m_anchor.z,
			geometry.cutout_mode != 0 ? Vec2f( texture_size.x, texture_size.y ) : Vec2f(), !m_mask.empty() || m_letterbox );

	if ( m_render_vertices.empty() )
		return false;
	// Preserve bottom-left surface UVs for layout version 3.
	const auto *surface = dynamic_cast<const FeSurfaceTextureContainer *>( m_tex );
	if ( surface && surface->get_flip_y() )
		for ( auto &vertex : m_render_vertices )
			vertex.v = static_cast<float>( texture_size.y ) - vertex.v;
	// The frontend consumes the frame before building these vertices again.
	geometry.external_vertices = m_render_vertices.data();
	geometry.external_vertex_count = m_render_vertices.size();

	geometry.image_id = this;
	geometry.texture_id = m_tex->get_texture_source_id();
	geometry.texture_source_type = m_tex->get_texture_source_type();
	geometry.texture_repeated = m_tex->get_repeat();
	geometry.texture_smooth = m_tex->get_smooth();
	geometry.texture_mipmap = m_tex->get_mipmap();
	geometry.texture_aniso = m_tex->get_aniso();
	geometry.texture_width = static_cast<float>( texture_size.x );
	geometry.texture_height = static_cast<float>( texture_size.y );
	geometry.texture_premultiplied = m_tex->is_premultiplied();
	geometry.blend_mode = m_blend_mode;
	geometry.zbuffer = get_zbuffer();
	geometry.shader = get_shader();
	if ( geometry.shader && geometry.shader->get_type() == FeShader::Empty ) geometry.shader = nullptr;
	geometry.custom_shader = ( geometry.shader != nullptr );
	geometry.textured = true;
	geometry.texture_dynamic = m_tex->is_volatile_texture();
	geometry.texture_blocking = m_tex->is_texture_blocking();
	geometry.texture_content_version = m_tex->get_texture_content_version();
	if ( !m_mask.empty() || m_letterbox ) build_mask_geometry( geometry, m_render_vertices );
	return true;
}

bool FeImage::build_letterbox( FeRenderGeometry &background, const FeRenderGeometry &image ) const
{
	if ( !m_letterbox || m_letterbox_vertices.size() < 6 || m_render_vertices.empty() )
		return false;

	background = image;
	background.external_vertices = nullptr;
	background.external_vertex_count = 0;
	background.vertices.clear();
	const int corners[] = { 0, 2, 5, 1, 0 };
	float minimum[] = { m_render_vertices[0].u1, m_render_vertices[0].v1 };
	float maximum[] = { minimum[0], minimum[1] };
	for ( const auto &vertex : m_render_vertices )
	{
		minimum[0] = std::min( minimum[0], vertex.u1 );
		minimum[1] = std::min( minimum[1], vertex.v1 );
		maximum[0] = std::max( maximum[0], vertex.u1 );
		maximum[1] = std::max( maximum[1], vertex.v1 );
	}
	if ( maximum[0] <= minimum[0] || maximum[1] <= minimum[1] )
	{
		background.vertices = m_letterbox_vertices;
		for ( auto &vertex : background.vertices )
		{
			vertex.nx = vertex.ny = 1.f;
			vertex.a = m_sprite.getColor().a;
		}
		return true;
	}

	// Stitch every perimeter segment, including the legacy strip subdivisions.
	// Inner vertices are copied verbatim so rasterization uses identical edges.
	for ( int side = 0; side < 4; ++side )
	{
		const bool vertical = side % 2;
		std::vector<FeRenderVertex> edge;
		for ( std::size_t i = 0; i < m_render_vertices.size(); ++i )
		{
			auto vertex = m_render_vertices[i];
			if ( ( vertical ? vertex.u1 : vertex.v1 ) ==
				( side == 0 || side == 3 ? minimum[!vertical] : maximum[!vertical] ) )
			{
				vertex.nz = static_cast<float>( i );
				edge.push_back( vertex );
			}
		}
		std::sort( edge.begin(), edge.end(), [vertical, side]( const FeRenderVertex &a, const FeRenderVertex &b )
			{ return side < 2 ? ( vertical ? a.v1 < b.v1 : a.u1 < b.u1 ) :
				( vertical ? a.v1 > b.v1 : a.u1 > b.u1 ); } );
		edge.erase( std::unique( edge.begin(), edge.end(), [vertical]( const FeRenderVertex &a, const FeRenderVertex &b )
			{ return vertical ? a.v1 == b.v1 : a.u1 == b.u1; } ), edge.end() );
		const auto &first = m_letterbox_vertices[corners[side]];
		const auto &last = m_letterbox_vertices[corners[side + 1]];
		const auto &opposite = m_letterbox_vertices[corners[( side + 3 ) % 4]];
		const float dx = opposite.x - first.x, dy = opposite.y - first.y, dz = opposite.z - first.z;
		for ( std::size_t i = 1; i < edge.size(); ++i )
		{
			FeRenderVertex quad[4] = { edge[i - 1], edge[i], first, last };
			float gap = 0.f;
			for ( int j = 0; j < 2; ++j )
			{
				float t = ( ( vertical ? quad[j].v1 : quad[j].u1 ) - minimum[vertical] ) /
					( maximum[vertical] - minimum[vertical] );
				if ( side >= 2 ) t = 1.f - t;
				if ( t == 1.f ) quad[j + 2] = last;
				else if ( t != 0.f )
				{
					quad[j + 2].x = first.x + ( last.x - first.x ) * t;
					quad[j + 2].y = first.y + ( last.y - first.y ) * t;
					quad[j + 2].z = first.z + ( last.z - first.z ) * t;
				}
				gap = std::max( gap, ( quad[j].x - quad[j + 2].x ) * dx +
					( quad[j].y - quad[j + 2].y ) * dy + ( quad[j].z - quad[j + 2].z ) * dz );
				// Private fill flags: black fragment, and an independent outer vertex.
				quad[j].nx = quad[j + 2].nx = 1.f;
				quad[j + 2].ny = 1.f;
				quad[j + 2].a = m_sprite.getColor().a;
			}
			// Projection and vertex shaders can expose edges that coincide locally.
			if ( gap <= .0001f && get_rotation_x() == 0.f && get_rotation_y() == 0.f &&
				!( image.shader && image.shader->get_type() == FeShader::VertexAndFragment ) ) continue;
			const int triangles[] = { 0, 2, 1, 1, 2, 3 };
			for ( int index : triangles ) background.vertices.push_back( quad[index] );
		}
	}
	return !background.vertices.empty();
}

void FeImage::scale()
{
	// The texture size is the actual pixel dimensions of the image
	FloatRect texture_rect = m_sprite.getTextureRect();
	Vec2f tex_size(
		std::abs( texture_rect.size.x ),
		std::abs( texture_rect.size.y )
	);

	// Exit early if the texture size is invalid
	if (( tex_size.x == 0 ) || ( tex_size.y == 0 ))
		return;

	Vec2f render_pos = m_pos;
	Vec2f render_size = m_size;
	snap_draw_geometry( render_pos, render_size );
	// Prepare some ratios and sizes
	Vec2f size( std::abs( render_size.x ), std::abs( render_size.y ) );
	float img_ratio = size.x / size.y;
	float tex_ratio = tex_size.x / tex_size.y;
	float par_ratio = resolveAspectRatio();

	Vec2f par_size = par_ratio > 1.0f
		? Vec2f( tex_size.y * par_ratio, tex_size.y )
		: Vec2f( tex_size.x, tex_size.x / par_ratio );

	Vec2f goal_size = m_preserve_aspect_ratio ? par_size : tex_size;
	float goal_ratio = m_preserve_aspect_ratio ? par_ratio : tex_ratio;

	// Select the size according to the `fit` required
	switch ( resolveFit() )
	{
		default:
		case Fill:
			if ( m_auto_size.x && m_auto_size.y ) {
				size = goal_size;
			} else if ( m_auto_size.x ) {
				size.x = tex_size.x * size.y / tex_size.x * goal_ratio;
			} else if ( m_auto_size.y ) {
				size.y = tex_size.y * size.x / tex_size.y / goal_ratio;
			}
			break;
		case None:
			size = goal_size;
			break;
		case Contain:
			if ( goal_ratio > img_ratio ) {
				size.y = size.x / goal_ratio;
			} else {
				size.x = size.y * goal_ratio;
			}
			break;
		case Cover:
			if ( goal_ratio > img_ratio ) {
				size.x = size.y * goal_ratio;
			} else {
				size.y = size.x / goal_ratio;
			}
			break;
	}

	// Determine which way the image is flipped
	Vec2f flip( m_size.x < 0 ? -1.0f : 1.0f, m_size.y < 0 ? -1.0f : 1.0f );
	if ( m_auto_size.x && flip.y == -1 ) flip.x = -1;
	if ( m_auto_size.y && flip.x == -1 ) flip.y = -1;

	// Flip the resulting size to match the image flip
	size.x *= flip.x;
	size.y *= flip.y;

	Vec2f scale(
		size.x / tex_size.x,
		size.y / tex_size.y
	);

	// If auto-sizing set the calculated values back into m_size
	if ( m_auto_size.x ) render_size.x = m_size.x = size.x;
	if ( m_auto_size.y ) render_size.y = m_size.y = size.y;

	// Anchor the texture, most common for Fit.Contain where the texture is smaller than the image
	Vec2f offset(
		( render_size.x - size.x ) * m_fit_anchor.x,
		( render_size.y - size.y ) * m_fit_anchor.y
	);
	m_mask_rect = FloatRect( Vec2f( 0.f, 0.f ),
		Vec2f( std::abs( render_size.x ), std::abs( render_size.y ) ) );
	m_letterbox_fill = ( std::abs( size.x ) < std::abs( render_size.x ) ? FeRenderCoverageLetterboxX : 0 ) |
		( std::abs( size.y ) < std::abs( render_size.y ) ? FeRenderCoverageLetterboxY : 0 );
	if ( m_letterbox )
	{
		// Letterboxing uses the image bounds independently of artwork fitting.
		m_letterbox_sprite.setTextureRect( m_mask_rect );
		m_letterbox_sprite.setScale( flip );
		m_letterbox_sprite.setPosition( render_pos + Vec2f(
			( m_rotation_origin.x - m_anchor.x ) * render_size.x,
			( m_rotation_origin.y - m_anchor.y ) * render_size.y ) );
		m_letterbox_sprite.setOrigin( Vec3f(
			( m_origin.x + m_rotation_origin.x * render_size.x ) / flip.x,
			( m_origin.y + m_rotation_origin.y * render_size.y ) / flip.y,
			m_origin.z + m_rotation_origin.z ) );
		m_letterbox_sprite.setRotation( m_rotation );
		m_letterbox_sprite.setRotationX( get_rotation_x() );
		m_letterbox_sprite.setRotationY( get_rotation_y() );
		m_letterbox_sprite.setRotationOrder( get_rotation_order() );
	}

	// The crop property instructs the sprite to reduce size to hide the texture overlap
	FloatEdges crop = !m_crop
		? FloatEdges( 0, 0, 0, 0)
		: FloatEdges(
			std::max( 0.f, (-offset.x) * flip.x ),
			std::max( 0.f, (-offset.y) * flip.y ),
			std::max( 0.f, (( offset.x + size.x - render_size.x )) * flip.x ),
			std::max( 0.f, (( offset.y + size.y - render_size.y )) * flip.y )
		);

	// Translate the texture to match the desired position
	const float radians = m_rotation * FE_DEGREES_TO_RADIANS;
	const float cos_rotation = std::cos( radians );
	const float sin_rotation = std::sin( radians );
	Vec2f pos_rotation = offset.length() > 0.0
		? Vec2f(
			( offset.x * cos_rotation ) - ( offset.y * sin_rotation ),
			( offset.x * sin_rotation ) + ( offset.y * cos_rotation ) )
		: Vec2f( 0.0f, 0.0f );

	Vec2f pos = render_pos;
	pos += pos_rotation;
	pos += Vec2f(
		( m_rotation_origin.x - m_anchor.x ) * render_size.x,
		( m_rotation_origin.y - m_anchor.y ) * render_size.y
	);

	Vec3f origin(
		( m_origin.x + m_rotation_origin.x * render_size.x ) / scale.x,
		( m_origin.y + m_rotation_origin.y * render_size.y ) / scale.y,
		m_origin.z + m_rotation_origin.z
	);

	m_sprite.setCrop( crop );
	m_sprite.setScale( scale, style_scale_factor( m_scale_style ) );

	// Populate the fit_rect so users can get the resulting image dimensions
	const FloatEdges& padding = m_sprite.getPadding();
	float padding_scale = m_sprite.getPaddingScale( Vec2f(
		std::abs( tex_size.x * scale.x ),
		std::abs( tex_size.y * scale.y )
	));
	Vec2f scaled_padding(
		( padding.left + padding.right ) * padding_scale,
		( padding.top + padding.bottom ) * padding_scale
	);
	Vec2f scaled_padding_origin(
		padding.left * padding_scale,
		padding.top * padding_scale
	);
	m_fit_rect = FloatRect(
		Vec2f(
			pos.x - pos_rotation.x + offset.x - ( origin.x * scale.x ) + (( crop.left - scaled_padding_origin.x ) * flip.x ) - m_pos.x,
			pos.y - pos_rotation.y + offset.y - ( origin.y * scale.y ) + (( crop.top - scaled_padding_origin.y ) * flip.y ) - m_pos.y
		),
		Vec2f(
			( tex_size.x * scale.x ) + (( scaled_padding.x - crop.left - crop.right ) * flip.x ),
			( tex_size.y * scale.y ) + (( scaled_padding.y - crop.top - crop.bottom ) * flip.y )
		)
	);
	m_snap_offset = m_fit_rect.position;
	Vec2f snapped_pos = snap_draw_position( pos );
	m_fit_rect.position += snapped_pos - pos;
	pos = snapped_pos;

	// Apply the fitted offset in the rotated plane, rather than translating
	// it in screen space after the X/Y rotations.
	if ( get_rotation_x() != 0.f || get_rotation_y() != 0.f )
	{
		pos -= pos_rotation;
		origin.x -= offset.x / scale.x;
		origin.y -= offset.y / scale.y;
	}

	// Apply the transformations
	m_sprite.setPosition( pos );
	m_sprite.setRotation( m_rotation );
	m_sprite.setRotationX( get_rotation_x() );
	m_sprite.setRotationY( get_rotation_y() );
	m_sprite.setRotationOrder( get_rotation_order() );
	m_sprite.setOrigin( origin );
}

Vec2f FeImage::getPosition() const
{
	return Vec2f( m_pos.x, m_pos.y );
}

Vec2f FeImage::getSize() const
{
	return Vec2f( m_size.x, m_size.y );
}

bool FeImage::get_auto_width() const
{
	return m_auto_size.x;
}

bool FeImage::get_auto_height() const
{
	return m_auto_size.y;
}

float FeImage::get_width() const
{
	return FeBasePresentable::get_width();
}

float FeImage::get_height() const
{
	return FeBasePresentable::get_height();
}

void FeImage::set_auto_width( bool w )
{
	if ( m_auto_size.x != w )
	{
		m_auto_size.x = w;
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_auto_height( bool h )
{
	if ( m_auto_size.y != h )
	{
		m_auto_size.y = h;
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_width( float w )
{
	m_auto_size.x = false;
	FeBasePresentable::set_width( w );
}

void FeImage::set_height( float h )
{
	m_auto_size.y = false;
	FeBasePresentable::set_height( h );
}

void FeImage::set_pos( float x, float y, float w, float h )
{
	m_auto_size.x = false;
	m_auto_size.y = false;
	FeBasePresentable::set_pos( x, y, w, h );
}

void FeImage::refresh_script_geometry()
{
	FeBasePresentable::refresh_script_geometry();
	scale();
}

void FeImage::setSize( const Vec2f &s )
{
	if ( s.x != m_size.x || s.y != m_size.y )
	{
		m_size = s;
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::setPosition( const Vec2f &p )
{
	if ( p.x != m_pos.x || p.y != m_pos.y )
	{
		m_pos = p;
		scale();
		FePresent::script_flag_redraw();
	}
}

float FeImage::getRotation() const
{
	return m_rotation;
}

void FeImage::setRotation( float r )
{
	if ( r != m_rotation )
	{
		m_rotation = r;
		scale();
		FePresent::script_flag_redraw();
	}
}

Color FeImage::getColor() const
{
	return m_sprite.getColor();
}

void FeImage::setColor( Color c )
{
	if ( c != m_sprite.getColor() )
	{
		m_sprite.setColor( c );
		FePresent::script_flag_redraw();
	}
}

Vec2u FeImage::getTextureSize() const
{
	return m_tex->get_texture_size();
}

FloatRect FeImage::getTextureRect() const
{
	return m_sprite.getTextureRect();
}

void FeImage::setTextureRect( const FloatRect &r, unsigned int fields )
{
	m_subimg_set |= fields;
	if ( r != m_sprite.getTextureRect() )
	{
		m_sprite.setTextureRect( r );
		scale();
		FePresent::script_flag_redraw();
	}
}

int FeImage::getVideoFlags() const
{
	return (int)m_tex->get_video_flags();
}

void FeImage::setVideoFlags( int f )
{
	if ( f == getVideoFlags() )
		return;

	m_tex->set_video_flags( (FeVideoFlags)f );
}

bool FeImage::getVideoPlaying() const
{
	return m_tex->get_play_state();
}

void FeImage::setVideoPlaying( bool f )
{
	m_tex->set_play_state( f );
}

int FeImage::getVideoDuration() const
{
	return m_tex->get_video_duration();
}

int FeImage::getVideoTime() const
{
	return m_tex->get_video_time();
}

const char *FeImage::getFileName() const
{
	return m_tex->get_file_name();
}

int FeImage::get_type() const
{
	return m_tex ? m_tex->get_type() : 0;
}

bool FeImage::get_magic() const
{
	return m_tex && m_tex->get_magic();
}

void FeImage::setFileName( const char *n )
{
	std::string filename = n;

	m_tex->load_file( filename.c_str() );
}

int FeImage::getTrigger() const
{
	return m_tex->get_trigger();
}

void FeImage::setTrigger( int t )
{
	m_tex->set_trigger( t );
}

bool FeImage::getMovieEnabled() const
{
	return !(m_tex->get_video_flags() & VF_DisableVideo );
}

void FeImage::setMovieEnabled( bool f )
{
	int c = (int)m_tex->get_video_flags();

	if ( f )
		c |= VF_DisableVideo;
	else
		c &= ~VF_DisableVideo;

	m_tex->set_video_flags( (FeVideoFlags)c );
}

float FeImage::get_origin_x() const
{
	return m_origin.x;
}

float FeImage::get_origin_y() const
{
	return m_origin.y;
}

int FeImage::get_transform_origin_type() const
{
	return m_transform_origin_type;
}

int FeImage::get_anchor_type() const
{
	return m_anchor_type;
}

int FeImage::get_fit_anchor_type() const
{
	return m_fit_anchor_type;
}

int FeImage::get_rotation_origin_type() const
{
	return m_rotation_origin_type;
}

float FeImage::get_transform_origin_x() const
{
	return m_transform_origin.x;
}

float FeImage::get_transform_origin_y() const
{
	return m_transform_origin.y;
}

float FeImage::get_anchor_x() const
{
	return m_anchor.x;
}

float FeImage::get_anchor_y() const
{
	return m_anchor.y;
}

float FeImage::get_anchor_z() const
{
	return m_anchor.z;
}

bool FeImage::get_crop() const
{
	return m_crop;
}

int FeImage::get_fit() const
{
	return m_fit;
}

// Special cases where the fit-type should be forced depending on other properties
int FeImage::resolveFit() const
{
	// Auto-size makes the image match the texture size
	if ( m_auto_size.x || m_auto_size.y )
		return Fill;

	// When using border Fill must be used to correctly position the texture
	IntEdges b = m_sprite.getBorder();
	if ( b.left || b.top || b.right || b.bottom )
		return Fill;

	// Replace legacy combination Fill + PAR with Contain
	if ((m_fit == Fill) && m_preserve_aspect_ratio && !m_auto_size.x && !m_auto_size.y)
		return Contain;

	return m_fit;
}

float FeImage::get_fit_anchor_x() const
{
	return m_fit_anchor.x;
}

float FeImage::get_fit_anchor_y() const
{
	return m_fit_anchor.y;
}

float FeImage::get_fit_x() const
{
	return m_fit_rect.position.x;
}

float FeImage::get_fit_y() const
{
	return m_fit_rect.position.y;
}

float FeImage::get_fit_width() const
{
	return m_fit_rect.size.x;
}

float FeImage::get_fit_height() const
{
	return m_fit_rect.size.y;
}

float FeImage::get_rotation_origin_x() const
{
	return m_rotation_origin.x;
}

float FeImage::get_rotation_origin_y() const
{
	return m_rotation_origin.y;
}

float FeImage::get_rotation_origin_z() const
{
	return m_rotation_origin.z;
}

float FeImage::get_skew_x() const
{
	return m_sprite_legacy.getSkewX();
}

float FeImage::get_skew_y() const
{
	return m_sprite_legacy.getSkewY();
}

float FeImage::get_pinch_x() const
{
	return m_sprite_legacy.getPinchX();
}

float FeImage::get_pinch_y() const
{
	return m_sprite_legacy.getPinchY();
}

void FeImage::set_origin_x( float x )
{
	if ( x != m_origin.x )
	{
		m_origin.x = x;
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_origin_y( float y )
{
	if ( y != m_origin.y )
	{
		m_origin.y = y;
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_transform_origin( float x, float y )
{
	if (
		x != m_transform_origin.x || x != m_anchor.x || x != m_rotation_origin.x ||
		y != m_transform_origin.y || y != m_anchor.y || y != m_rotation_origin.y
	)
	{
		m_transform_origin = Vec2f( x, y );
		m_anchor = Vec3f( x, y, m_anchor.z );
		m_rotation_origin = Vec3f( x, y, m_rotation_origin.z );
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_transform_origin_type( int t )
{
	m_transform_origin_type = static_cast<FeAlign>( t );
	Vec2f a = align_type_to_vector( t );
	set_transform_origin( a.x, a.y );
}

void FeImage::set_anchor( float x, float y )
{
	set_anchor( x, y, m_anchor.z );
}

void FeImage::set_anchor( float x, float y, float z )
{
	if ( x != m_anchor.x || y != m_anchor.y || z != m_anchor.z )
	{
		m_anchor = Vec3f( x, y, z );
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_anchor_type( int t )
{
	m_anchor_type = static_cast<FeAlign>( t );
	Vec2f a = align_type_to_vector( t );
	set_anchor( a.x, a.y, get_anchor_z() );
}

void FeImage::set_fit_anchor( float x, float y )
{
	if ( x != m_fit_anchor.x || y != m_fit_anchor.y )
	{
		m_fit_anchor = Vec2f( x, y );
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_fit_anchor_type( int t )
{
	m_fit_anchor_type = static_cast<FeAlign>( t );
	Vec2f a = align_type_to_vector( t );
	set_fit_anchor( a.x, a.y );
}

void FeImage::set_rotation_origin( float x, float y )
{
	set_rotation_origin( x, y, m_rotation_origin.z );
}

void FeImage::set_rotation_origin_type( int t )
{
	m_rotation_origin_type = static_cast<FeAlign>( t );
	Vec2f o = align_type_to_vector( t );
	set_rotation_origin( o.x, o.y, get_rotation_origin_z() );
}

void FeImage::set_transform_origin_x( float x )
{
	if ( x != m_transform_origin.x || x != m_anchor.x || x != m_rotation_origin.x )
	{
		m_transform_origin.x = x;
		m_anchor.x = x;
		m_rotation_origin.x = x;
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_transform_origin_y( float y )
{
	if ( y != m_transform_origin.y || y != m_anchor.y || y != m_rotation_origin.y )
	{
		m_transform_origin.y = y;
		m_anchor.y = y;
		m_rotation_origin.y = y;
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_anchor_x( float x )
{
	set_anchor( x, get_anchor_y() );
}

void FeImage::set_anchor_y( float y )
{
	set_anchor( get_anchor_x(), y );
}

void FeImage::set_anchor_z( float z )
{
	set_anchor( get_anchor_x(), get_anchor_y(), z );
}

void FeImage::set_crop( bool c )
{
	if ( c == m_crop ) return;
	m_crop = c;
	scale();
	FePresent::script_flag_redraw();
}

void FeImage::set_fit( int f )
{
	if ( f == m_fit ) return;
	m_fit = (FeImage::Fit)f;
	scale();
	FePresent::script_flag_redraw();
}

void FeImage::set_fit_anchor_x( float x )
{
	set_fit_anchor( x, get_fit_anchor_y() );
}

void FeImage::set_fit_anchor_y( float y )
{
	set_fit_anchor( get_fit_anchor_x(), y );
}

void FeImage::set_rotation_origin_x( float x )
{
	set_rotation_origin( x, get_rotation_origin_y() );
}

void FeImage::set_rotation_origin_y( float y )
{
	set_rotation_origin( get_rotation_origin_x(), y );
}

void FeImage::set_rotation_origin( float x, float y, float z )
{
	if ( x != m_rotation_origin.x || y != m_rotation_origin.y || z != m_rotation_origin.z )
	{
		m_rotation_origin = Vec3f( x, y, z );
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_rotation_origin_z( float z )
{
	set_rotation_origin( get_rotation_origin_x(), get_rotation_origin_y(), z );
}

void FeImage::set_skew_x( float x )
{
	if ( x != m_sprite_legacy.getSkewX() )
	{
		m_sprite_legacy.setSkewX( x );
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_skew_y( float y )
{
	if ( y != m_sprite_legacy.getSkewY() )
	{
		m_sprite_legacy.setSkewY( y );
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_pinch_x( float x )
{
	if ( x != m_sprite_legacy.getPinchX() )
	{
		m_sprite_legacy.setPinchX( x );
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_pinch_y( float y )
{
	if ( y != m_sprite_legacy.getPinchY() )
	{
		m_sprite_legacy.setPinchY( y );
		FePresent::script_flag_redraw();
	}
}

int FeImage::get_texture_width() const
{
	return getTextureSize().x;
}

int FeImage::get_texture_height() const
{
	return getTextureSize().y;
}

bool FeImage::get_loaded() const
{
	auto *present = FePresent::script_get_fep();
	return present && present->texture_loaded( *m_tex );
}

float FeImage::get_subimg_x() const
{
	return getTextureRect().position.x;
}

float FeImage::get_subimg_y() const
{
	return getTextureRect().position.y;
}

float FeImage::get_subimg_width() const
{
	return getTextureRect().size.x;
}

float FeImage::get_subimg_height() const
{
	return getTextureRect().size.y;
}

float FeImage::resolveAspectRatio() const
{
	if ( resolveFit() == Fill && !m_auto_size.x && !m_auto_size.y )
		return abs( m_size.x / m_size.y );

	if ( m_force_aspect_ratio )
		return m_force_aspect_ratio;

	FloatRect r = getTextureRect();
	float tex_ratio = r.size.x / r.size.y;

	if ( get_preserve_aspect_ratio() )
		return tex_ratio * get_sample_aspect_ratio();

	return tex_ratio;
}

float FeImage::get_force_aspect_ratio() const
{
	return m_force_aspect_ratio;
}

float FeImage::get_sample_aspect_ratio() const
{
	return m_tex->get_sample_aspect_ratio();
}

bool FeImage::get_preserve_aspect_ratio() const
{
	return m_preserve_aspect_ratio;
}

void FeImage::set_subimg_x( float x )
{
	FloatRect r = getTextureRect();
	r.position.x=x;
	setTextureRect( r, SubimgX );
}

void FeImage::set_subimg_y( float y )
{
	FloatRect r = getTextureRect();
	r.position.y=y;
	setTextureRect( r, SubimgY );
}

void FeImage::set_subimg_width( float w )
{
	FloatRect r = getTextureRect();
	r.size.x=w;
	setTextureRect( r, SubimgWidth );
}

void FeImage::set_subimg_height( float h )
{
	FloatRect r = getTextureRect();
	r.size.y=h;
	setTextureRect( r, SubimgHeight );
}

void FeImage::set_force_aspect_ratio( float r )
{
	r = abs( r );
	if ( r != m_force_aspect_ratio )
	{
		m_force_aspect_ratio = r;
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_preserve_aspect_ratio( bool p )
{
	if ( p != m_preserve_aspect_ratio )
	{
		m_preserve_aspect_ratio = p;
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_mipmap( bool m )
{
	if ( m != get_mipmap() && !m_mask.empty() ) FePresent::script_flag_redraw();
	m_tex->set_mipmap( m );
}

bool FeImage::get_mipmap() const
{
	return m_tex->get_mipmap();
}

void FeImage::set_premultiply( bool enabled )
{
	if ( auto *texture = m_tex->get_derived_texture_container() ) texture->set_premultiply( enabled );
}

bool FeImage::get_premultiply() const
{
	const auto *texture = m_tex->get_derived_texture_container();
	return texture && texture->get_premultiply();
}

void FeImage::set_msaa( bool m )
{
	m_tex->set_msaa( m );
	FePresent::script_flag_redraw();
}

bool FeImage::get_msaa() const
{
	return m_tex->get_msaa();
}

void FeImage::set_aniso( bool a )
{
	m_tex->set_aniso( a );
	FePresent::script_flag_redraw();
}

bool FeImage::get_aniso() const
{
	return m_tex->get_aniso();
}

void FeImage::set_clear( bool c )
{
	m_tex->set_clear( c );
}

bool FeImage::get_clear() const
{
	return m_tex->get_clear();
}

void FeImage::set_repeat( bool r )
{
	m_tex->set_repeat( r );
}

bool FeImage::get_repeat() const
{
	return m_tex->get_repeat();
}

void FeImage::set_redraw( bool r )
{
	m_tex->set_redraw( r );
}

bool FeImage::get_redraw() const
{
	return m_tex->get_redraw();
}

void FeImage::set_volume( float v )
{
	m_tex->set_volume( v );
}

float FeImage::get_volume() const
{
	return m_tex->get_volume();
}

void FeImage::set_pan( float p )
{
	m_tex->set_pan( p );
}

float FeImage::get_pan() const
{
	return m_tex->get_pan();
}

float FeImage::get_vu_mono() const
{
	FeTextureContainer *tc = dynamic_cast<FeTextureContainer*>(m_tex);
	return tc ? tc->get_vu_mono() : 0.0f;
}

float FeImage::get_vu_left() const
{
	FeTextureContainer *tc = dynamic_cast<FeTextureContainer*>(m_tex);
	return tc ? tc->get_vu_left() : 0.0f;
}

float FeImage::get_vu_right() const
{
	FeTextureContainer *tc = dynamic_cast<FeTextureContainer*>(m_tex);
	return tc ? tc->get_vu_right() : 0.0f;
}

float FeImage::get_sample() const
{
	FeTextureContainer *tc = dynamic_cast<FeTextureContainer*>(m_tex);
	return tc ? tc->get_sample() : 0.0f;
}

float FeImage::get_sample_left() const
{
	FeTextureContainer *tc = dynamic_cast<FeTextureContainer*>(m_tex);
	return tc ? tc->get_sample_left() : 0.0f;
}

float FeImage::get_sample_right() const
{
	FeTextureContainer *tc = dynamic_cast<FeTextureContainer*>(m_tex);
	return tc ? tc->get_sample_right() : 0.0f;
}

const SqratArrayWrapper& FeImage::get_fft_array_mono() const
{
	FeTextureContainer *tc = dynamic_cast<FeTextureContainer*>( m_tex );
	if ( tc )
	{
		if ( const auto* ptr = tc->get_fft_mono_ptr() )
		{
			m_fft_array_wrapper.set_data( ptr );
			return m_fft_array_wrapper;
		}
	}

	return m_fft_zero_wrapper;
}

const SqratArrayWrapper& FeImage::get_fft_array_left() const
{
	FeTextureContainer *tc = dynamic_cast<FeTextureContainer*>( m_tex );
	if ( tc )
	{
		if ( const auto* ptr = tc->get_fft_left_ptr() )
		{
			m_fft_array_wrapper.set_data( ptr );
			return m_fft_array_wrapper;
		}
	}

	return m_fft_zero_wrapper;
}

const SqratArrayWrapper& FeImage::get_fft_array_right() const
{
	FeTextureContainer *tc = dynamic_cast<FeTextureContainer*>( m_tex );
	if ( tc )
	{
		if ( const auto* ptr = tc->get_fft_right_ptr() )
		{
			m_fft_array_wrapper.set_data( ptr );
			return m_fft_array_wrapper;
		}
	}

	return m_fft_zero_wrapper;
}

void FeImage::transition_swap( FeImage *o )
{
	// if we're pointing at the same texture, don't do anything
	//
	if ( m_tex == o->m_tex )
		return;

	// otherwise swap the textures
	//
	m_tex->transition_swap( o->m_tex );
}

void FeImage::set_smooth( bool s )
{
	if ( s != get_smooth() && !m_mask.empty() ) FePresent::script_flag_redraw();
	m_tex->set_smooth( s );
}

bool FeImage::get_smooth() const
{
	return m_tex->get_smooth();
}

int FeImage::get_blend_mode() const
{
	return (FeBlend::Mode)m_blend_mode;
}

void FeImage::set_blend_mode( int b )
{
	if ( m_blend_mode == b ) return;
	m_blend_mode = (FeBlend::Mode)b;
	FePresent::script_flag_redraw();
}

FeImage *FeImage::add_image(const char *n, float x, float y, float w, float h)
{
	FePresentableParent *p = m_tex->get_presentable_parent();
	if ( p )
		return p->add_image( n, x, y, w, h );

	return NULL;
}

FeImage *FeImage::add_image(const char *n, float x, float y )
{
	return add_image( n, x, y, 0, 0 );
}

FeImage *FeImage::add_image(const char *n )
{
	return add_image( n, 0, 0, 0, 0 );
}

FeImage *FeImage::add_artwork(const char *l, float x, float y, float w, float h )
{
	FePresentableParent *p = m_tex->get_presentable_parent();
	if ( p )
		return p->add_artwork( l, x, y, w, h );

	return NULL;
}

FeImage *FeImage::add_artwork(const char *l, float x, float y)
{
	return add_artwork( l, x, y, 0, 0 );
}

FeImage *FeImage::add_artwork(const char *l )
{
	return add_artwork( l, 0, 0, 0, 0 );
}

FeModel3D *FeImage::add_model_3d(const char *n)
{
	FePresentableParent *p = m_tex->get_presentable_parent();
	if ( p )
		return p->add_model_3d( n );

	return NULL;
}

FeImage *FeImage::add_clone(FeImage *i )
{
	FePresentableParent *p = m_tex->get_presentable_parent();
	if ( p )
		return p->add_clone( i );

	return NULL;
}

FeText *FeImage::add_text(const char *t, float x, float y, float w, float h)
{
	FePresentableParent *p = m_tex->get_presentable_parent();
	if ( p )
		return p->add_text( t, x, y, w, h );

	return NULL;
}

FeListBox *FeImage::add_listbox(float x, float y, float w, float h)
{
	FePresentableParent *p = m_tex->get_presentable_parent();
	if ( p )
		return p->add_listbox( x, y, w, h );

	return NULL;
}

FeRectangle *FeImage::add_rectangle(float x, float y, float w, float h)
{
	FePresentableParent *p = m_tex->get_presentable_parent();
	if ( p )
		return p->add_rectangle( x, y, w, h );

	return NULL;
}

FeImage *FeImage::add_surface(float w, float h)
{
	return add_surface( 0, 0, w, h );
}

FeImage *FeImage::add_surface(float x, float y, float w, float h)
{
	FePresentableParent *p = m_tex->get_presentable_parent();
	if ( p )
		return p->add_surface( x, y, w, h );

	return NULL;
}

FeImage *FeImage::add_surface(float x, float y, float w, float h, int texture_width, int texture_height)
{
	FePresentableParent *p = m_tex->get_presentable_parent();
	if ( p )
		return p->add_surface( x, y, w, h, texture_width, texture_height );

	return NULL;
}

FeGridView FeImage::get_grid_view()
{
	FePresentableParent *parent = get_presentable_parent();
	if ( !parent )
	{
		Sqrat::Error::Instance().Throw( Sqrat::DefaultVM::Get(), "grid requires a surface" );
		return FeGridView( NULL, NULL );
	}
	return parent->get_grid_view();
}

FeGroup *FeImage::add_group()
{
	auto *parent = get_presentable_parent();
	return parent ? parent->add_group() : nullptr;
}

FeGroup *FeImage::add_group( float w, float h )
{
	return add_group( 0, 0, w, h );
}

FeGroup *FeImage::add_group( float x, float y, float w, float h )
{
	auto *parent = get_presentable_parent();
	return parent ? parent->add_group( x, y, w, h ) : nullptr;
}

FePresentableParent *FeImage::get_presentable_parent()
{
	return m_tex->get_presentable_parent();
}

const char *FeImage::get_mask() const { return m_mask.c_str(); }

void FeImage::set_mask( const char *filename )
{
	const std::string name = filename ? filename : "";
	if ( name == m_mask ) return;
	auto &loader = FeImageLoader::get_ref();
	loader.release_entry( &m_mask_entry );
	loader.reap( std::move( m_mask_texture ) );
	m_mask = name;
	m_mask_failed = false;
	m_mask_status = -1;
	auto *present = FePresent::script_get_fep();
	if ( present )
	{
		if ( name.empty() && !m_letterbox ) present->m_masked_images.erase( this );
		else present->m_masked_images.insert( this );
	}
	if ( !name.empty() )
	{
		std::string path = clean_path( name );
		if ( is_relative_path( path ) ) path = FePresent::script_get_base_path() + path;
		const bool v4 = present && present->get_script_version( m_mask_script_id ) >= 4;
		loader.load_image_from_file( path, &m_mask_entry,
			v4 || ( present && present->get_script_background_loading( m_mask_script_id ) ),
			get_mipmap(), &m_mask_texture, !v4 );
		update_mask();
	}
	scale();
	FePresent::script_flag_redraw();
}

bool FeImage::update_mask()
{
	if ( m_mask.empty() ) return false;
	auto &loader = FeImageLoader::get_ref();
	if ( m_mask_entry ) m_mask_texture = loader.prepare_image( m_mask_entry, get_mipmap(), false );
	int status = 0;
	if ( !m_mask_entry || m_mask_entry->failed() ||
		( m_mask_texture && m_mask_texture->status == FeImageTexture::Failed ) ) status = 2;
	else if ( m_mask_texture && m_mask_texture->status == FeImageTexture::Ready ) status = 1;
	if ( status == 2 && !m_mask_failed )
	{
		// Decode failures already include the filename in the loader's error.
		if ( !m_mask_entry || !m_mask_entry->failed() )
			FeLog() << "Error uploading image mask: " << m_mask << std::endl;
		m_mask_failed = true;
	}
	if ( status == 1 )
	{
		auto *present = FePresent::script_get_fep();
		if ( present && !present->m_window.get_gpu_context().prepare_shader( get_shader(), true, get_blend_mode() ) ) status = 0;
	}
	const bool changed = status != m_mask_status;
	m_mask_status = status;
	return changed;
}

bool FeImage::mask_binding( FeRenderTextureBinding &binding ) const
{
	binding.clear();
	if ( !m_mask_entry || !m_mask_entry->is_loaded() || m_mask_entry->failed() ) return false;
	binding.texture_id = m_mask_entry.get();
	binding.texture_source_type = FeRenderTextureSourceImage;
	binding.width = static_cast<float>( m_mask_entry->get_width() );
	binding.height = static_cast<float>( m_mask_entry->get_height() );
	binding.smooth = get_smooth();
	binding.mipmap = get_mipmap();
	binding.content_version = m_mask_entry->get_version();
	auto *present = FePresent::script_get_fep();
	binding.blocking = present && present->get_script_version( m_mask_script_id ) < 4 &&
		!present->get_script_background_loading( m_mask_script_id );
	return true;
}

void FeImage::build_mask_geometry( FeRenderGeometry &geometry, const std::vector<FeRenderVertex> &vertices ) const
{
	geometry.mask_enabled = !m_mask.empty();
	geometry.letterbox = m_letterbox;
	mask_binding( geometry.mask_texture );
	FloatRect rect = m_mask_rect;
	if ( !m_letterbox )
	{
		float left = vertices[0].u1, right = left;
		float top = vertices[0].v1, bottom = top;
		for ( const auto &vertex : vertices )
		{
			left = std::min( left, vertex.u1 ); right = std::max( right, vertex.u1 );
			top = std::min( top, vertex.v1 ); bottom = std::max( bottom, vertex.v1 );
		}
		rect = FloatRect( Vec2f( left, top ), Vec2f( right - left, bottom - top ) );
	}
	else
	{
		m_letterbox_sprite.append_render_vertices( m_letterbox_vertices, get_z() - m_anchor.z );
		if ( m_letterbox_vertices.size() >= 3 )
		{
			const int corners[] = { 0, 2, 1 };
			for ( int i = 0; i < 3; ++i )
			{
				geometry.mask_points[i * 3] = m_letterbox_vertices[corners[i]].x;
				geometry.mask_points[i * 3 + 1] = m_letterbox_vertices[corners[i]].y;
				geometry.mask_points[i * 3 + 2] = m_letterbox_vertices[corners[i]].z;
			}
		}
		geometry.mask_size[0] = rect.size.x;
		geometry.mask_size[1] = rect.size.y;
	}
	if ( !geometry.mask_enabled )
	{
		geometry.mask_rect[0] = rect.position.x;
		geometry.mask_rect[1] = rect.position.y;
		geometry.mask_rect[2] = rect.size.x;
		geometry.mask_rect[3] = rect.size.y;
		return;
	}
	float *border = geometry.mask_border;
	border[0] = static_cast<float>( m_mask_border.left );
	border[1] = static_cast<float>( m_mask_border.top );
	border[2] = static_cast<float>( m_mask_border.right );
	border[3] = static_cast<float>( m_mask_border.bottom );
	const float source_width = geometry.mask_texture.width;
	const float source_height = geometry.mask_texture.height;
	if ( border[0] + border[2] > source_width )
	{
		const float ratio = source_width / ( border[0] + border[2] );
		border[0] *= ratio; border[2] *= ratio;
	}
	if ( border[1] + border[3] > source_height )
	{
		const float ratio = source_height / ( border[1] + border[3] );
		border[1] *= ratio; border[3] *= ratio;
	}
	float scale = ( m_mask_border.left || m_mask_border.top || m_mask_border.right || m_mask_border.bottom )
		? m_mask_border_scale : 1.f;
	scale *= m_sprite.getStyleScale();
	const float x = border[0] + border[2] - m_mask_padding.left - m_mask_padding.right;
	const float y = border[1] + border[3] - m_mask_padding.top - m_mask_padding.bottom;
	if ( x > 0.f ) scale = std::min( scale, rect.size.x / x );
	if ( y > 0.f ) scale = std::min( scale, rect.size.y / y );
	geometry.mask_scale = scale;
	geometry.mask_rect[0] = rect.position.x - m_mask_padding.left * scale;
	geometry.mask_rect[1] = rect.position.y - m_mask_padding.top * scale;
	geometry.mask_rect[2] = std::max( 0.f, rect.size.x + ( m_mask_padding.left + m_mask_padding.right ) * scale );
	geometry.mask_rect[3] = std::max( 0.f, rect.size.y + ( m_mask_padding.top + m_mask_padding.bottom ) * scale );
}

bool FeImage::get_letterbox() const { return m_letterbox; }
void FeImage::set_letterbox( bool value )
{
	if ( value == m_letterbox ) return;
	m_letterbox = value;
	if ( auto *present = FePresent::script_get_fep() )
	{
		if ( value || !m_mask.empty() ) present->m_masked_images.insert( this );
		else present->m_masked_images.erase( this );
	}
	scale();
	FePresent::script_flag_redraw();
}

void FeImage::set_mask_border( int l, int t, int r, int b )
{
	const IntEdges border( std::max( 0, l ), std::max( 0, t ), std::max( 0, r ), std::max( 0, b ) );
	if ( border == m_mask_border ) return;
	m_mask_border = border;
	FePresent::script_flag_redraw();
}

void FeImage::set_mask_padding( float l, float t, float r, float b )
{
	const FloatEdges padding( l, t, r, b );
	if ( padding == m_mask_padding ) return;
	m_mask_padding = padding;
	FePresent::script_flag_redraw();
}

float FeImage::get_mask_border_scale() const { return m_mask_border_scale; }
void FeImage::set_mask_border_scale( float scale )
{
	scale = std::isfinite( scale ) ? std::max( 0.f, scale ) : 0.f;
	if ( scale == m_mask_border_scale ) return;
	m_mask_border_scale = scale;
	FePresent::script_flag_redraw();
}

int FeImage::get_mask_border_left() const { return m_mask_border.left; }
int FeImage::get_mask_border_top() const { return m_mask_border.top; }
int FeImage::get_mask_border_right() const { return m_mask_border.right; }
int FeImage::get_mask_border_bottom() const { return m_mask_border.bottom; }
void FeImage::set_mask_border_left( int l ) { set_mask_border( l, m_mask_border.top, m_mask_border.right, m_mask_border.bottom ); }
void FeImage::set_mask_border_top( int t ) { set_mask_border( m_mask_border.left, t, m_mask_border.right, m_mask_border.bottom ); }
void FeImage::set_mask_border_right( int r ) { set_mask_border( m_mask_border.left, m_mask_border.top, r, m_mask_border.bottom ); }
void FeImage::set_mask_border_bottom( int b ) { set_mask_border( m_mask_border.left, m_mask_border.top, m_mask_border.right, b ); }
float FeImage::get_mask_padding_left() const { return m_mask_padding.left; }
float FeImage::get_mask_padding_top() const { return m_mask_padding.top; }
float FeImage::get_mask_padding_right() const { return m_mask_padding.right; }
float FeImage::get_mask_padding_bottom() const { return m_mask_padding.bottom; }
void FeImage::set_mask_padding_left( float l ) { set_mask_padding( l, m_mask_padding.top, m_mask_padding.right, m_mask_padding.bottom ); }
void FeImage::set_mask_padding_top( float t ) { set_mask_padding( m_mask_padding.left, t, m_mask_padding.right, m_mask_padding.bottom ); }
void FeImage::set_mask_padding_right( float r ) { set_mask_padding( m_mask_padding.left, m_mask_padding.top, r, m_mask_padding.bottom ); }
void FeImage::set_mask_padding_bottom( float b ) { set_mask_padding( m_mask_padding.left, m_mask_padding.top, m_mask_padding.right, b ); }

void FeImage::set_border( int l, int t, int r, int b )
{
	IntEdges border( std::max(0, l), std::max(0, t), std::max(0, r), std::max(0, b) );
	if ( border != m_sprite.getBorder() )
	{
		m_sprite.setBorder( border );
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_padding( float l, float t, float r, float b )
{
	FloatEdges padding( l, t, r, b );
	if ( padding != m_sprite.getPadding() )
	{
		m_sprite.setPadding( padding );
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_border_scale( float s )
{
	if ( s != m_sprite.getBorderScale() )
	{
		m_sprite.setBorderScale( s );
		scale();
		FePresent::script_flag_redraw();
	}
}

void FeImage::set_scale_style( int mode )
{
	if ( mode < ScaleNone || mode > ScaleBoth || m_scale_style == mode ) return;
	m_scale_style = mode;
	scale();
	FePresent::script_flag_redraw();
}

float FeImage::get_padding_left() const
{
	return m_sprite.getPadding().left;
}

float FeImage::get_padding_top() const
{
	return m_sprite.getPadding().top;
}

float FeImage::get_padding_right() const
{
	return m_sprite.getPadding().right;
}

float FeImage::get_padding_bottom() const
{
	return m_sprite.getPadding().bottom;
}

void FeImage::set_padding_left( float l )
{
	FloatEdges padding = m_sprite.getPadding();
	set_padding( l, padding.top, padding.right, padding.bottom );
}

void FeImage::set_padding_top( float t )
{
	FloatEdges padding = m_sprite.getPadding();
	set_padding( padding.left, t, padding.right, padding.bottom );
}

void FeImage::set_padding_right( float r )
{
	FloatEdges padding = m_sprite.getPadding();
	set_padding( padding.left, padding.top, r, padding.bottom );
}

void FeImage::set_padding_bottom( float b )
{
	FloatEdges padding = m_sprite.getPadding();
	set_padding( padding.left, padding.top, padding.right, b );
}

int FeImage::get_border_left() const
{
	return m_sprite.getBorder().left;
}

int FeImage::get_border_top() const
{
	return m_sprite.getBorder().top;
}

int FeImage::get_border_right() const
{
	return m_sprite.getBorder().right;
}

int FeImage::get_border_bottom() const
{
	return m_sprite.getBorder().bottom;
}

void FeImage::set_border_left( int l )
{
	IntEdges border = m_sprite.getBorder();
	set_border( l, border.top, border.right, border.bottom );
}

void FeImage::set_border_top( int t )
{
	IntEdges border = m_sprite.getBorder();
	set_border( border.left, t, border.right, border.bottom );
}

void FeImage::set_border_right( int r )
{
	IntEdges border = m_sprite.getBorder();
	set_border( border.left, border.top, r, border.bottom );
}

void FeImage::set_border_bottom( int b )
{
	IntEdges border = m_sprite.getBorder();
	set_border( border.left, border.top, border.right, b );
}

float FeImage::get_border_scale() const
{
	return m_sprite.getBorderScale();
}

void FeImage::set_fft_bands( int count )
{
	FeTextureContainer *tc = dynamic_cast<FeTextureContainer*>( m_tex );
	if ( tc )
		tc->set_fft_bands( count );
}

int FeImage::get_fft_bands() const
{
	FeTextureContainer *tc = dynamic_cast<FeTextureContainer*>( m_tex );
	if ( tc )
		return tc->get_fft_bands();

	return 32;
}
