#include "fe_font.hpp"
#include "fe_font_stroke.hpp"
#include "fe_file.hpp"
#include "fe_base.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H
#include FT_OUTLINE_H
#include FT_BITMAP_H
#include FT_STROKER_H

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <string_view>

namespace
{
constexpr unsigned int FE_FONT_PAGE_MAX_SIZE = 16384;

unsigned long ft_read( FT_Stream rec, unsigned long offset, unsigned char *buffer, unsigned long count )
{
	auto *stream = static_cast<FeInputStream *>( rec->descriptor.pointer );
	if ( stream->seek( offset ) == offset )
	{
		if ( count > 0 )
			return static_cast<unsigned long>( stream->read( reinterpret_cast<char *>( buffer ), count ).value() );

		return 0;
	}

	return count > 0 ? 0 : 1;
}

void ft_close( FT_Stream )
{
}

std::uint64_t combine_glyph_key( float outlineThickness, bool bold, std::uint32_t index )
{
	return ( std::uint64_t{ static_cast<std::uint32_t>( static_cast<std::int32_t>( outlineThickness * 64.f )) } << 32 ) |
		( std::uint64_t{ bold } << 31 ) |
		index;
}
}

struct FeFont::FontHandles
{
	FontHandles() = default;
	~FontHandles()
	{
		FT_Stroker_Done( stroker );
		FT_Done_Face( face );
		FT_Done_FreeType( library );
	}

	FontHandles( const FontHandles & ) = delete;
	FontHandles &operator=( const FontHandles & ) = delete;

	FT_Library library{};
	FT_StreamRec streamRec{};
	FT_Face face{};
	FT_Stroker stroker{};
};

FeFont::Row::Row( unsigned int row_top, unsigned int row_height )
	: width( 0 ),
	  top( row_top ),
	  height( row_height )
{
}

FeFont::Page::Page( bool smooth, const FeFont *owner, unsigned int size )
	: texture_id{ owner, size, false },
	  rgba_texture_id{ owner, size, true },
	  width( 128 ),
	  height( 128 ),
	  nextRow( 3 ),
	  version( 1 )
{
	pixels.resize( static_cast<std::size_t>( width ) * height, 0 );
	for ( unsigned int y = 0; y < 2; ++y )
		for ( unsigned int x = 0; x < 2; ++x )
			pixels[ x + y * width ] = 255;
}

FeFont::FeFont()
	: m_isSmooth( true )
{
}

FeFont::~FeFont()
{
	cleanup();
}

std::size_t FeFont::memory_bytes() const
{
	std::size_t bytes = m_pixelBuffer.capacity() + ( m_unhinted ? m_unhinted->memory_bytes() : 0 );
	for ( const auto &page : m_pages )
		bytes += page.second.pixels.capacity() + page.second.glyphs.size() * sizeof( FeGlyph );
	return bytes;
}

void FeFont::clear()
{
	cleanup();
}

bool FeFont::openFromFile( const std::filesystem::path &filename )
{
	using namespace std::string_view_literals;
	cleanup();

	const auto stream = std::make_shared<FeFileInputStream>( filename.string() );
	if ( !stream->isOpen() )
	{
		FeLog() << "Failed to load font (failed to open file): " << std::strerror( errno ) << '\n'
			<< filename.string() << std::endl;
		return false;
	}

	if ( openFromStreamImpl( *stream, "file" ) )
	{
		m_stream = stream;
		return true;
	}

	FeLog() << filename.string() << std::endl;
	return false;
}

bool FeFont::openFromMemory( const void *data, std::size_t size_in_bytes )
{
	cleanup();
	if ( !data )
	{
		FeLog() << "Failed to load font from memory (provided data pointer is null)" << std::endl;
		return false;
	}

	const auto memory_stream = std::make_shared<FeMemoryInputStream>( data, size_in_bytes );
	if ( openFromStreamImpl( *memory_stream, "memory" ) )
	{
		m_stream = memory_stream;
		return true;
	}

	return false;
}

bool FeFont::openFromStream( FeInputStream &stream )
{
	if ( !stream.seek( 0 ).has_value() )
	{
		FeLog() << "Failed to seek font stream" << std::endl;
		return false;
	}

	return openFromStreamImpl( stream, "stream" );
}

bool FeFont::openFromStreamImpl( FeInputStream &stream, const std::string &type )
{
	cleanup();

	auto font_handles = std::make_shared<FontHandles>();
	if ( FT_Init_FreeType( &font_handles->library ) != 0 )
	{
		FeLog() << "Failed to load font from " << type << " (failed to initialize FreeType)" << std::endl;
		return false;
	}

	font_handles->streamRec.base = nullptr;
	font_handles->streamRec.size = static_cast<unsigned long>( stream.getSize().value() );
	font_handles->streamRec.pos = 0;
	font_handles->streamRec.descriptor.pointer = &stream;
	font_handles->streamRec.read = &ft_read;
	font_handles->streamRec.close = &ft_close;

	FT_Open_Args args = {};
	args.flags = FT_OPEN_STREAM;
	args.stream = &font_handles->streamRec;

	if ( FT_Open_Face( font_handles->library, &args, 0, &font_handles->face ) != 0 )
	{
		FeLog() << "Failed to load font from " << type << " (failed to create the font face)" << std::endl;
		return false;
	}

	if ( FT_Stroker_New( font_handles->library, &font_handles->stroker ) != 0 )
	{
		FeLog() << "Failed to load font from " << type << " (failed to create the stroker)" << std::endl;
		return false;
	}

	if ( FT_Select_Charmap( font_handles->face, FT_ENCODING_UNICODE ) != 0 )
	{
		FeLog() << "Failed to load font from " << type << " (failed to set the Unicode character set)" << std::endl;
		return false;
	}

	m_fontHandles = font_handles;
	return true;
}

void FeFont::cleanup()
{
	m_unhinted.reset();
	m_fontHandles.reset();
	m_pages.clear();
	std::vector<std::uint8_t>().swap( m_pixelBuffer );
	m_stream.reset();
}

bool FeFont::hasGlyph( char32_t codePoint ) const
{
	return FT_Get_Char_Index( m_fontHandles ? m_fontHandles->face : nullptr, codePoint ) != 0;
}

const FeGlyph &FeFont::getGlyph( char32_t codePoint, unsigned int characterSize, bool bold, float outlineThickness ) const
{
	GlyphTable &glyphs = loadPage( characterSize ).glyphs;
	const std::uint64_t key = combine_glyph_key(
		outlineThickness,
		bold,
		FT_Get_Char_Index( m_fontHandles ? m_fontHandles->face : nullptr, codePoint ) );

	GlyphTable::const_iterator it = glyphs.find( key );
	if ( it != glyphs.end() )
		return it->second;

	const FeGlyph glyph = loadGlyph( codePoint, characterSize, bold, outlineThickness );
	return glyphs.try_emplace( key, glyph ).first->second;
}

float FeFont::getKerning( std::uint32_t first, std::uint32_t second, unsigned int characterSize, bool bold ) const
{
	if ( first == 0 || second == 0 )
		return 0.0f;

	FT_Face face = m_fontHandles ? m_fontHandles->face : nullptr;
	if ( face && setCurrentSize( characterSize ) )
	{
		const FT_UInt index1 = FT_Get_Char_Index( face, first );
		const FT_UInt index2 = FT_Get_Char_Index( face, second );
		if ( !m_hinted && FT_IS_SCALABLE( face ) )
		{
			FT_Vector kerning{};
			FT_Get_Kerning( face, index1, index2, FT_KERNING_UNSCALED, &kerning );
			return static_cast<float>( kerning.x ) * characterSize / face->units_per_EM;
		}
		const float first_rsb = static_cast<float>( getGlyph( first, characterSize, bold ).rsbDelta );
		const float second_lsb = static_cast<float>( getGlyph( second, characterSize, bold ).lsbDelta );

		FT_Vector kerning = { 0, 0 };
		if ( FT_HAS_KERNING( face ) )
			FT_Get_Kerning( face, index1, index2, FT_KERNING_UNFITTED, &kerning );

		if ( !FT_IS_SCALABLE( face ) )
			return static_cast<float>( kerning.x );

		return std::floor( ( second_lsb - first_rsb + static_cast<float>( kerning.x ) + 32 ) / float{ 1 << 6 } );
	}

	return 0.0f;
}

float FeFont::getLineSpacing( unsigned int characterSize ) const
{
	FT_Face face = m_fontHandles ? m_fontHandles->face : nullptr;
	if ( face && setCurrentSize( characterSize ) )
		return !m_hinted && FT_IS_SCALABLE( face )
			? static_cast<float>( face->height ) * characterSize / face->units_per_EM
			: static_cast<float>( face->size->metrics.height ) / float{ 1 << 6 };
	return 0.0f;
}

float FeFont::getUnderlinePosition( unsigned int characterSize ) const
{
	FT_Face face = m_fontHandles ? m_fontHandles->face : nullptr;
	if ( face && setCurrentSize( characterSize ) )
	{
		if ( !FT_IS_SCALABLE( face ) )
			return static_cast<float>( characterSize ) / 10.0f;
		if ( !m_hinted )
			return -static_cast<float>( face->underline_position ) * characterSize / face->units_per_EM;

		return -static_cast<float>( FT_MulFix( face->underline_position, face->size->metrics.y_scale ) ) / float{ 1 << 6 };
	}
	return 0.0f;
}

float FeFont::getUnderlineThickness( unsigned int characterSize ) const
{
	FT_Face face = m_fontHandles ? m_fontHandles->face : nullptr;
	if ( face && setCurrentSize( characterSize ) )
	{
		if ( !FT_IS_SCALABLE( face ) )
			return static_cast<float>( characterSize ) / 14.0f;
		if ( !m_hinted )
			return static_cast<float>( face->underline_thickness ) * characterSize / face->units_per_EM;

		return static_cast<float>( FT_MulFix( face->underline_thickness, face->size->metrics.y_scale ) ) / float{ 1 << 6 };
	}
	return 0.0f;
}

const FeFont::TexturePageId *FeFont::getTexturePageId( unsigned int characterSize, bool rgba ) const
{
	const Page &page = loadPage( characterSize );
	return rgba ? &page.rgba_texture_id : &page.texture_id;
}

std::uint64_t FeFont::getTextureVersion( unsigned int characterSize ) const
{
	return loadPage( characterSize ).version;
}

bool FeFont::getTextureSize( unsigned int characterSize, unsigned int &width, unsigned int &height ) const
{
	const Page &page = loadPage( characterSize );
	width = page.width;
	height = page.height;
	return true;
}

bool FeFont::copyTexturePixels( unsigned int characterSize, std::vector<unsigned char> &pixels, unsigned int &width, unsigned int &height ) const
{
	const Page &page = loadPage( characterSize );
	pixels.resize( page.pixels.size() * 4 );
	return copyTexturePixelsTo( characterSize, pixels.data(), pixels.size(), width, height );
}

bool FeFont::copyTexturePixelsTo( unsigned int characterSize, void *pixels, std::size_t byte_count, unsigned int &width, unsigned int &height, bool rgba ) const
{
	const Page &page = loadPage( characterSize );
	width = page.width;
	height = page.height;

	const std::size_t count = page.pixels.size();
	const std::size_t required = count * ( rgba ? 4 : 1 );
	if ( !pixels )
		return true;
	if ( byte_count < required )
		return false;

	if ( rgba )
	{
		// Script shaders sample white RGB with glyph coverage in alpha.
		auto *output = static_cast<std::uint8_t *>( pixels );
		for ( std::size_t i = 0; i < count; ++i, output += 4 )
		{
			output[0] = output[1] = output[2] = 255;
			output[3] = page.pixels[i];
		}
	}
	else
		std::memcpy( pixels, page.pixels.data(), required );
	return true;
}

void FeFont::setSmooth( bool smooth )
{
	if ( smooth == m_isSmooth )
		return;

	m_isSmooth = smooth;
	if ( m_unhinted )
		m_unhinted->setSmooth( smooth );
}

const FeFont &FeFont::getUnhinted() const
{
	if ( !m_hinted )
		return *this;
	if ( !m_unhinted )
	{
		m_unhinted = std::make_unique<FeFont>();
		m_unhinted->m_fontHandles = m_fontHandles;
		m_unhinted->m_stream = m_stream;
		m_unhinted->m_isSmooth = m_isSmooth;
		m_unhinted->m_hinted = false;
		FT_Face face = m_fontHandles ? m_fontHandles->face : nullptr;
		if ( face && FT_IS_SCALABLE( face ) &&
			FT_Load_Char( face, 'X', FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP ) == 0 )
			m_unhinted->m_cap_height = static_cast<float>( face->glyph->metrics.height ) / face->units_per_EM;
	}
	return *m_unhinted;
}

bool FeFont::isSmooth() const
{
	return m_isSmooth;
}

FeFont::Page &FeFont::loadPage( unsigned int characterSize ) const
{
	return m_pages.try_emplace( characterSize, m_isSmooth, this, characterSize ).first->second;
}

FeGlyph FeFont::loadGlyph( char32_t codePoint, unsigned int characterSize, bool bold, float outlineThickness ) const
{
	FeGlyph glyph;
	if ( !m_fontHandles || !m_fontHandles->face )
		return glyph;

	FT_Face face = m_fontHandles->face;
	if ( !setCurrentSize( characterSize ) )
		return glyph;

	FT_Int32 flags = FT_LOAD_TARGET_NORMAL |
		( m_hinted ? FT_LOAD_FORCE_AUTOHINT : FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP );
	if ( outlineThickness != 0 )
		flags |= FT_LOAD_NO_BITMAP;
	if ( FT_Load_Char( face, codePoint, flags ) != 0 )
		return glyph;

	FT_Glyph glyph_desc = nullptr;
	if ( FT_Get_Glyph( face->glyph, &glyph_desc ) != 0 )
		return glyph;

	const FT_Pos weight = m_hinted ? 1 << 6 : static_cast<FT_Pos>( characterSize * 64.f / 30.f );
	const bool outline = ( glyph_desc->format == FT_GLYPH_FORMAT_OUTLINE );
	StrokeMask mask;
	if ( outline )
	{
		auto *outline_glyph = reinterpret_cast<FT_OutlineGlyph>( glyph_desc );
		if ( bold )
			FT_Outline_Embolden( &outline_glyph->outline, weight );

		if ( outlineThickness > 1.5f )
			mask = make_stroke_mask( glyph_desc->library, outline_glyph->outline, outlineThickness );

		if ( outlineThickness != 0 && mask.pixels.empty() )
		{
			FT_Stroker stroker = m_fontHandles->stroker;
			FT_Stroker_Set(
				stroker,
				static_cast<FT_Fixed>( outlineThickness * float{ 1 << 6 } ),
				FT_STROKER_LINECAP_ROUND,
				FT_STROKER_LINEJOIN_ROUND,
				0 );
			FT_Glyph_Stroke( &glyph_desc, stroker, true );
		}
	}

	FT_Bitmap mask_bitmap{};
	FT_BitmapGlyph bitmap_glyph = nullptr;
	if ( mask.pixels.empty() )
	{
		if ( FT_Glyph_To_Bitmap( &glyph_desc, FT_RENDER_MODE_NORMAL, nullptr, 1 ) )
		{
			FT_Done_Glyph( glyph_desc );
			return glyph;
		}
		bitmap_glyph = reinterpret_cast<FT_BitmapGlyph>( glyph_desc );
	}
	else
	{
		mask_bitmap.width = mask_bitmap.pitch = mask.width;
		mask_bitmap.rows = mask.height;
		mask_bitmap.buffer = mask.pixels.data();
		mask_bitmap.pixel_mode = FT_PIXEL_MODE_GRAY;
		mask_bitmap.num_grays = 256;
	}
	FT_Bitmap &bitmap = bitmap_glyph ? bitmap_glyph->bitmap : mask_bitmap;

	if ( !outline )
	{
		if ( bold )
			FT_Bitmap_Embolden( m_fontHandles->library, &bitmap, weight, weight );

		if ( outlineThickness != 0 )
			FeLog() << "Failed to outline glyph (no fallback available)" << std::endl;
	}

	glyph.advance = static_cast<float>( glyph_desc->advance.x >> 16 );
	if ( !m_hinted )
		glyph.advance = static_cast<float>( face->glyph->linearHoriAdvance ) / 65536.f;
	if ( bold )
		glyph.advance += m_hinted ? static_cast<float>( weight ) / float{ 1 << 6 } : characterSize / 30.f;

	glyph.lsbDelta = static_cast<int>( face->glyph->lsb_delta );
	glyph.rsbDelta = static_cast<int>( face->glyph->rsb_delta );

	Vec2u size( bitmap.width, bitmap.rows );
	if ( size.x > 0 && size.y > 0 )
	{
		const unsigned int padding = 2;
		size += 2u * Vec2u( padding, padding );

		Page &page = loadPage( characterSize );
		const IntRect glyph_rect = findGlyphRect( page, size );
		if ( glyph_rect.size.x <= 0 || glyph_rect.size.y <= 0 )
		{
			FT_Done_Glyph( glyph_desc );
			return glyph;
		}
		glyph.textureRect.position = {
			glyph_rect.position.x + static_cast<int>( padding ),
			glyph_rect.position.y + static_cast<int>( padding )
		};
		glyph.textureRect.size = {
			glyph_rect.size.x - static_cast<int>( padding * 2 ),
			glyph_rect.size.y - static_cast<int>( padding * 2 )
		};

		glyph.bounds.position = {
			static_cast<float>( bitmap_glyph ? bitmap_glyph->left : mask.left ),
			-static_cast<float>( bitmap_glyph ? bitmap_glyph->top : mask.top )
		};
		glyph.bounds.size = {
			static_cast<float>( bitmap.width ),
			static_cast<float>( bitmap.rows )
		};

		m_pixelBuffer.assign( static_cast<std::size_t>( size.x ) * size.y, 0 );

		const std::uint8_t *src = bitmap.buffer;
		if ( bitmap.pixel_mode == FT_PIXEL_MODE_MONO )
		{
			for ( unsigned int y = padding; y < size.y - padding; ++y )
			{
				for ( unsigned int x = padding; x < size.x - padding; ++x )
				{
					const std::size_t index = static_cast<std::size_t>( x + y * size.x );
					m_pixelBuffer[ index ] =
						( ( src[ ( x - padding ) / 8 ] ) & ( 1 << ( 7 - ( ( x - padding ) % 8 ) ) ) ) ? 255 : 0;
				}
				src += bitmap.pitch;
			}
		}
		else
		{
			for ( unsigned int y = padding; y < size.y - padding; ++y )
			{
				for ( unsigned int x = padding; x < size.x - padding; ++x )
				{
					const std::size_t index = static_cast<std::size_t>( x + y * size.x );
					m_pixelBuffer[ index ] = src[ x - padding ];
				}
				src += bitmap.pitch;
			}
		}

		const Vec2u dest(
			static_cast<unsigned int>( glyph.textureRect.position.x - static_cast<int>( padding ) ),
			static_cast<unsigned int>( glyph.textureRect.position.y - static_cast<int>( padding ) ) );
		const Vec2u update_size(
			static_cast<unsigned int>( glyph.textureRect.size.x + static_cast<int>( padding * 2 ) ),
			static_cast<unsigned int>( glyph.textureRect.size.y + static_cast<int>( padding * 2 ) ) );
		for ( unsigned int row = 0; row < update_size.y; ++row )
		{
			const std::size_t src_offset = static_cast<std::size_t>( row ) * update_size.x;
			const std::size_t dst_offset = static_cast<std::size_t>( dest.y + row ) * page.width + dest.x;
			std::memcpy( &page.pixels[ dst_offset ], &m_pixelBuffer[ src_offset ], update_size.x );
		}
		markPageDirty( page );
	}

	FT_Done_Glyph( glyph_desc );
	return glyph;
}

IntRect FeFont::findGlyphRect( Page &page, Vec2u size ) const
{
	if ( !m_hinted )
		page.nextRow += page.nextRow & 1u;
	Row *row = nullptr;
	float best_ratio = 0.0f;
	for ( std::vector<Row>::iterator it = page.rows.begin(); it != page.rows.end() && !row; ++it )
	{
		const float ratio = static_cast<float>( size.y ) / static_cast<float>( it->height );
		if ( ratio < 0.7f || ratio > 1.0f )
			continue;
		if ( size.x > page.width - it->width )
			continue;
		if ( ratio < best_ratio )
			continue;
		row = &*it;
		best_ratio = ratio;
	}

	if ( !row )
	{
		unsigned int row_height = size.y + size.y / 10;
		if ( !m_hinted )
			row_height += row_height & 1u;
		while ( ( page.nextRow + row_height >= page.height ) || ( size.x >= page.width ) )
		{
			const unsigned int max_size = FE_FONT_PAGE_MAX_SIZE;
			if ( ( page.width * 2 <= max_size ) && ( page.height * 2 <= max_size ) )
			{
				if ( !resizePage( page, page.width * 2, page.height * 2 ) )
				{
					FeLog() << "Failed to create new page texture" << std::endl;
					return {};
				}
			}
			else
			{
				FeLog() << "Failed to add a new character to the font: the maximum texture size has been reached" << std::endl;
				return {};
			}
		}

		page.rows.push_back( Row( page.nextRow, row_height ) );
		page.nextRow += row_height;
		row = &page.rows.back();
	}

	IntRect rect(
		static_cast<int>( row->width ),
		static_cast<int>( row->top ),
		static_cast<int>( size.x ),
		static_cast<int>( size.y ) );
	row->width += size.x;
	if ( !m_hinted )
		row->width += row->width & 1u;
	return rect;
}

bool FeFont::setCurrentSize( unsigned int characterSize ) const
{
	FT_Face face = m_fontHandles ? m_fontHandles->face : nullptr;
	if ( !face )
		return false;

	const FT_UShort current_size = face->size->metrics.x_ppem;
	if ( current_size != characterSize )
	{
		const FT_Error result = FT_Set_Pixel_Sizes( face, 0, characterSize );
		if ( result == FT_Err_Invalid_Pixel_Size )
		{
			if ( !FT_IS_SCALABLE( face ) )
			{
				FeLog() << "Failed to set bitmap font size to " << characterSize << '\n' << "Available sizes are: ";
				for ( int i = 0; i < face->num_fixed_sizes; ++i )
				{
					const long size = ( face->available_sizes[ i ].y_ppem + 32 ) >> 6;
					FeLog() << size << " ";
				}
				FeLog() << std::endl;
			}
			else
			{
				FeLog() << "Failed to set font size to " << characterSize << std::endl;
			}
		}

		return result == FT_Err_Ok;
	}

	return true;
}

bool FeFont::resizePage( Page &page, unsigned int width, unsigned int height ) const
{
	std::vector<std::uint8_t> new_pixels( static_cast<std::size_t>( width ) * height, 0 );

	for ( unsigned int y = 0; y < page.height; ++y )
	{
		const std::size_t src_offset = static_cast<std::size_t>( y ) * page.width;
		const std::size_t dst_offset = static_cast<std::size_t>( y ) * width;
		std::memcpy( &new_pixels[ dst_offset ], &page.pixels[ src_offset ], page.width );
	}

	page.width = width;
	page.height = height;
	page.pixels.swap( new_pixels );
	markPageDirty( page );
	return true;
}

void FeFont::markPageDirty( Page &page ) const
{
	++page.version;
}
