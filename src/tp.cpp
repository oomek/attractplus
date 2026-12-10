/*
 *
 *  Attract-Mode frontend
 *  Copyright (C) 2013 Andrew Mickelson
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

#include "tp.hpp"
#include <iostream>
#include <cmath>
#include <algorithm>

#include "fe_util.hpp"
#include "fe_present.hpp"

namespace
{
	Vec2f rotate_point_around( const Vec2f &point, const Vec2f &origin, float degrees )
	{
		const float radians = degrees * ( 3.141592654f / 180.0f );
		const float sine = std::sin( radians );
		const float cosine = std::cos( radians );
		const Vec2f offset = point - origin;

		return Vec2f(
			origin.x + ( offset.x * cosine ) - ( offset.y * sine ),
			origin.y + ( offset.x * sine ) + ( offset.y * cosine ) );
	}

	Vec2f transform_bg_point( const Vec2f &position, float rotation, const Vec2f &local_point )
	{
		return rotate_point_around( position + local_point, position, rotation );
	}
}

FeTextPrimitive::FeTextPrimitive( )
	: m_texts( 1, FeJustifyText( *FePresent::script_get_fep()->get_default_font() ) ),
	m_bg_position( 0.0f, 0.0f ),
	m_bg_size( 0.0f, 0.0f ),
	m_bg_origin( 0.0f, 0.0f ),
	m_bg_color( Color::Transparent ),
	m_bg_outline_color( Color::Black ),
	m_bg_outline_thickness( 0.0f ),
	m_bg_rotation( 0.0f ),
	m_align( FeAlign::Centre ),
	m_case( None ),
	m_justify( FeJustifyText::None ),
	m_first_line( 1 ),
	m_lines( 1 ),
	m_lines_total( 1 ),
	m_margin( -1 ),
	m_outline( 0.0 ),
	m_line_spacing( 1.0 ),
	m_word_wrap( false ),
	m_needs_pos_set( false )
{
	setColor( Color::White );
	setBgOutlineColor( Color::Black );
	setBgColor( Color::Transparent );
}

FeTextPrimitive::FeTextPrimitive(
			const FeFont *font,
			Color colour,
			Color bgcolour,
			unsigned int charactersize,
			FeAlign align )
	: m_texts( 1, FeJustifyText( *font ) ),
	m_bg_position( 0.0f, 0.0f ),
	m_bg_size( 0.0f, 0.0f ),
	m_bg_origin( 0.0f, 0.0f ),
	m_bg_color( Color::Transparent ),
	m_bg_outline_color( Color::Black ),
	m_bg_outline_thickness( 0.0f ),
	m_bg_rotation( 0.0f ),
	m_align( FeAlign::Centre ),
	m_case( None ),
	m_justify( FeJustifyText::None ),
	m_first_line( 1 ),
	m_lines( 1 ),
	m_lines_total( 1 ),
	m_margin( -1 ),
	m_outline( 0.0 ),
	m_line_spacing( 1.0 ),
	m_word_wrap( false ),
	m_needs_pos_set( false )
{
	setAlignment( align );
	setColor( colour );
	setBgColor( bgcolour );
	setCharacterSize( charactersize );
}

FeTextPrimitive::FeTextPrimitive( const FeTextPrimitive &c )
{
	setFrom( c );
}

void FeTextPrimitive::setFrom( const FeTextPrimitive &c )
{
	m_bg_position = c.m_bg_position;
	m_bg_size = c.m_bg_size;
	m_bg_origin = c.m_bg_origin;
	m_bg_color = c.m_bg_color;
	m_bg_outline_color = c.m_bg_outline_color;
	m_bg_outline_thickness = c.m_bg_outline_thickness;
	m_bg_rotation = c.m_bg_rotation;
	m_texts = c.m_texts;
	m_align = c.m_align;
	m_case = c.m_case;
	m_justify = c.m_justify;
	m_first_line = c.m_first_line;
	m_lines = c.m_lines;
	m_lines_total = c.m_lines_total;
	m_margin = c.m_margin;
	m_outline = c.m_outline;
	m_line_spacing = c.m_line_spacing;
	m_word_wrap = c.m_word_wrap;
	m_alignment_snap = c.m_alignment_snap;
	m_needs_pos_set = c.m_needs_pos_set;
}

void FeTextPrimitive::setColor( Color c )
{
	for ( unsigned int i=0; i < m_texts.size(); i++ )
		m_texts[i].setFillColor( c );
}

Color FeTextPrimitive::getColor() const
{
	return m_texts[0].getFillColor();
}

void FeTextPrimitive::setBgColor( Color c )
{
	m_bg_color = c;
}

Color FeTextPrimitive::getBgColor() const
{
	return m_bg_color;
}

void FeTextPrimitive::setOutlineColor( Color c )
{
	for ( unsigned int i=0; i < m_texts.size(); i++ )
		m_texts[i].setOutlineColor( c );
}

Color FeTextPrimitive::getOutlineColor() const
{
	return m_texts[0].getOutlineColor();
}

void FeTextPrimitive::setBgOutlineColor( Color c )
{
	m_bg_outline_color = c;
}

Color FeTextPrimitive::getBgOutlineColor() const
{
	return m_bg_outline_color;
}

void FeTextPrimitive::fit_string(
			const std::basic_string<std::uint32_t> &s,
			int &position,
			int &first_char,
			int &last_char,
			bool &hard_wrap )
{
	// There is a special case where we edit the string in UI
	// We do not cut the trailing space in this situation
	//
	bool edit_mode( false );
	if (( position >= 0 ) && !m_word_wrap )
		edit_mode = true;

	if ( position < 0 )
		position = 0;

	// start from "position", "i" measures to right, "j" to the left
	int i( position );
	int j( position );
	int last_space( 0 );
	first_char = position;
	hard_wrap = false;

	const FeFont *font = getFont();
	unsigned int charsize = m_texts[0].getCharacterSize();
	float spacing = charsize;
	float width = m_bg_size.x / m_texts[0].getScale().x;

	float running_total( 0 );
	float running_width( 0 );
	float kerning( 0 );

	const FeGlyph *g = &font->getGlyph( s[i], charsize, m_texts[0].getStyle() & FeJustifyText::Bold );

	if ( font->getLineSpacing( spacing ) > spacing )
		spacing = font->getLineSpacing( spacing );

	if ( m_margin < 0 )
		width -= spacing;
	else
		width -= m_margin * 2.f / m_texts[0].getScale().x;

	if ( !edit_mode && font->isHinted() )
		running_total = -g->bounds.position.x;

	// We need to adjust the width to make sure that at least one character is displayed per line
	width = std::max( width, (float)g->bounds.size.x );

	while (( running_width <= width ) && (( i < (int)s.size() ) || ( !m_word_wrap && ( j > 0 ))))
	{
		if ( i < (int)s.size() )
		{
			if ( i > first_char )
			{
				kerning = font->getKerning( s[std::max( 0, i - 1 )], s[i], charsize );
				running_total += kerning;
			}

			g = &font->getGlyph( s[i], charsize, m_texts[0].getStyle() & FeJustifyText::Bold );
			running_width = std::max( running_width, running_total + ( font->isHinted()
				? g->bounds.position.x + g->bounds.size.x : g->advance ));
			running_total += g->advance;

			if ( s[i] == L' ' )
				last_space = i;

			if ( s[i] == L'\n' )
			{
				// If we encounter a newline character, we break the string there
				//
				last_char = i - 1;
				i++;
				position = i;
				hard_wrap = true;
				return;
			}

			i++;
		}

		if ( !m_word_wrap && ( j > 0 ) && ( running_width <= width ))
		{
			j--;
			kerning = font->getKerning( s[j], s[std::min( j + 1, (int)s.size() - 1 )], charsize );
			running_total += kerning;
			g = &font->getGlyph( s[j], charsize, m_texts[0].getStyle() & FeJustifyText::Bold );
			running_width = std::max( running_width, running_total + ( font->isHinted()
				? g->bounds.position.x + g->bounds.size.x : g->advance ));
			running_total += g->advance;
		}
	}

	first_char = j;

	// If we are word wrapping and found a space, then break at the space.
	// Otherwise, fit as much on this line as we can.
	//
	if (( last_space > 0 ) && m_word_wrap )
	{
		last_char = last_space - 1;
		i = last_space + 1;
	}
	else
	{
		if ( !edit_mode )
		{
			i--;
			last_char = i - 1;
			if ( last_char < 0 ) last_char = 0;
			if ( s[last_char] == L' ' ) last_char--;
		}
		else
		{
			if ( i < (int)s.size() ) i--;
			last_char = i - 1;
		}
	}

	position = i;
}

void FeTextPrimitive::setString( const std::string &t )
{
	//
	// UTF-8 character encoding is assumed.
	// Convert to UTF-32 before handing the string to the text layout engine.
	//
	std::basic_string<std::uint32_t> text = utf8_to_utf32( t );

	if ( m_case & Case::Lowercase )
		std::transform( text.begin(), text.end(), text.begin(), []( std::uint32_t c ) { return std::tolower( c ); } );

	if ( m_case & Case::Uppercase )
		std::transform( text.begin(), text.end(), text.begin(), []( std::uint32_t c ) { return std::toupper( c ); } );

	if ( m_case & Case::Capitalize )
	{
		bool start_word = true;
		for ( size_t i=0, n=text.size(); i<n; ++i )
		{
			if ( std::isspace( text[i] ) || ( std::ispunct( text[i] ) && text[i] != '_' ) )
				start_word = true;
			else if ( start_word )
			{
				text[i] = std::toupper( text[i] );
				start_word = false;
			}
		}
	}

	// We need to add one trailing space to the string
	// for the word wrap function to work properly
	//
	std::fill_n( back_inserter( text ), 1, L' ' );

	setString( text );
}

Vec2f FeTextPrimitive::setString(
			const std::basic_string<std::uint32_t> &t,
			int position )
{
	//
	// We count the total lines
	//
	m_lines_total = 1;

	int tmp_pos = -1;
	int tmp_first_char = 0;
	int tmp_last_char = 0;
	bool hard_wrap = false;
	std::vector<bool> newlines;

	if ( m_word_wrap && (int)t.size() > 1 )
	{
		while ( true )
		{
			if ( tmp_pos >= (int)t.size() ) break;
			fit_string( t, tmp_pos, tmp_first_char, tmp_last_char, hard_wrap );
			newlines.push_back( hard_wrap );
			m_lines_total++;
		}
		m_lines_total--;
	}

	//
	// Calculate the number of lines we can fit in our RectShape
	//
	const FeFont *font = getFont();
	float glyphSize = getGlyphSize();
	FloatRect rectSize( m_bg_position.x, m_bg_position.y, m_bg_size.x, m_bg_size.y );
	float spacing = getLineSpacingFactored( font, m_texts[0].getCharacterSize() * m_texts[0].getScale().y );

	float margin = ( m_margin < 0 )
		? font->getLineSpacing( m_texts[0].getCharacterSize() ) * m_texts[0].getScale().y
		: m_margin * 2.0;

	float fit_width = m_bg_size.x - margin;
	float fit_height = rectSize.size.y + spacing - glyphSize - margin;

	int max_lines = (int)floorf( fit_height / spacing );
	m_lines = std::clamp( max_lines, 1, m_lines_total );

	//
	// Cut the string if it is too big to fit our dimension
	//
	int first_char, last_char;
	int disp_cpos( position );

	if ( m_word_wrap )
		position = -1;

	if ( m_texts.size() > 1 )
		m_texts.resize( 1, FeJustifyText( *getFont() ) );

	//
	// We cut the first line of text here
	//
	fit_string( t, position, first_char, last_char, hard_wrap );

	if ( m_word_wrap )
	{
		if ( m_first_line > m_lines_total - m_lines + 1 ) m_first_line = std::max( 1, m_lines_total - m_lines + 1 );

		int actual_first_line = 1;
		while ( actual_first_line < m_first_line )
		{
			fit_string( t, position, first_char, last_char, hard_wrap );
			actual_first_line++;
		}
	}
	m_texts[0].setString(
		std::basic_string<std::uint32_t>(
			t.data() + first_char,
			t.data() + first_char + ( last_char - first_char + 1 ) ) );
	m_texts[0].setWidth( fit_width / m_texts[0].getScale().x );
	m_texts[0].setJustify(( !newlines.empty() && newlines[0] ) ? FeJustifyText::None : m_justify );

	disp_cpos -= first_char;

	//
	// If we are word wrapping calculate the rest of lines
	//
	if ( m_word_wrap )
	{
		//
		// We break the string to lines here starting from the second line
		//
		int actual_line_count = 1;
		for ( int i = 1; i < m_lines; i++ )
		{
			if ( position >= (int)t.size() ) break;
			fit_string( t, position, first_char, last_char, hard_wrap );
			m_texts.push_back( m_texts[0] );
			m_texts.back().setString(
				std::basic_string<std::uint32_t>(
					t.data() + first_char,
					t.data() + first_char + ( last_char - first_char + 1 ) ) );
			m_texts.back().setWidth( fit_width / m_texts[0].getScale().x );
			m_texts.back().setJustify( newlines[i] ? FeJustifyText::None : m_justify );
			actual_line_count++;
		}

		m_texts.back().setJustify( FeJustifyText::None ); // Don't justify last line
	}

	set_positions(); // We need to set the positions now for findCharacterPos() to work below

	// We apply kerning to cursor position
	if ( disp_cpos >= 0 )
	{
		int kerning = font->getKerning( m_texts[0].getString()[std::max( 0, disp_cpos - 1 )],
							            m_texts[0].getString()[disp_cpos],
							            m_texts[0].getCharacterSize() ) * m_texts[0].getScale().x;
	{
		const auto cursor_pos = m_texts[0].findCharacterPos( disp_cpos );
		return Vec2f( cursor_pos.x + kerning, cursor_pos.y );
	}
	}
	else
		return Vec2f( 0.0f, 0.0f );
}

void FeTextPrimitive::set_positions() const
{
	float charSize = m_texts[0].getCharacterSize() * m_texts[0].getScale().y;
	float spacing = charSize;
	float glyphSize = getGlyphSize();

	const FeFont *font = getFont();
	float margin = m_margin;
	if ( margin < 0.f )
		margin = font->isHinted() ? floorf( font->getLineSpacing( charSize ) / 2.f )
			: font->getLineSpacing( m_texts[0].getCharacterSize() ) * m_texts[0].getScale().y / 2.f;
	spacing = getLineSpacingFactored( font, spacing );

	const Vec2f rectPos( m_bg_position );
	const Vec2f rectTopLeft = rectPos - m_bg_origin;
	const FloatRect rectSize( rectTopLeft.x, rectTopLeft.y, m_bg_size.x, m_bg_size.y );
	FeAlign horizontal_align = m_align & ( FeAlign::Left | FeAlign::Right );
	FeAlign vertical_align = m_align & ( FeAlign::Top | FeAlign::Bottom );

	for ( int i=0; i < (int)m_texts.size(); i++ )
	{
		Vec2f textPos;

		// we need to account for the scaling that we have applied to our text...
		FloatRect textSize = m_texts[i].getLocalBounds();
		textSize.size.x *= m_texts[i].getScale().x;
		textSize.size.y *= m_texts[i].getScale().y;
		textSize.position.x *= m_texts[i].getScale().x;

		// outline compensation
		float outline = font->isHinted() ? ceilf( m_outline ) : m_outline;

		// set position x
		switch ( horizontal_align )
		{
			case FeAlign::Left:
				textPos.x = rectTopLeft.x - outline + margin;
				break;
			case FeAlign::Right:
				textPos.x = rectTopLeft.x + ( m_alignment_snap ? floorf( rectSize.size.x ) : rectSize.size.x ) - textSize.size.x + outline - margin;
				break;
			default:
			{
				const float offset = ( rectSize.size.x - textSize.size.x ) / 2.f;
				textPos.x = rectTopLeft.x + ( m_alignment_snap ? floorf( offset ) : offset );
				break;
			}
		}

		if ( font->isHinted() )
			textPos.x -= textSize.position.x;

		// set position y
		switch ( vertical_align )
		{
			case FeAlign::Top:
			{
				const float offset = spacing * i - charSize + glyphSize;
				textPos.y = rectTopLeft.y + ( m_alignment_snap ? ceilf( offset ) : offset ) + margin;
				break;
			}
			case FeAlign::Bottom:
			{
				const float offset = rectSize.size.y - charSize - spacing * ( m_texts.size() - i - 1 );
				textPos.y = rectTopLeft.y + ( m_alignment_snap ? floorf( offset ) : offset ) - margin;
				break;
			}
			default:
			{
				const float offset = spacing * i + ( rectSize.size.y + glyphSize - charSize * 2 - spacing * ( m_texts.size() - 1 ) + 0.5f ) / 2.f;
				textPos.y = rectTopLeft.y + ( m_alignment_snap ? floorf( offset ) : offset );
				break;
			}
		}

		const Vec2f transformed = rotate_point_around( textPos, rectPos, m_bg_rotation );
		m_texts[i].setPosition( transformed.x, transformed.y );
		m_texts[i].setRotation( m_bg_rotation );
	}

	m_needs_pos_set = false;
}

int FeTextPrimitive::getActualWidth()
{
	float w = 0;

	for ( unsigned int i=0; i < m_texts.size(); i++ )
	{
		FloatRect textSize = m_texts[i].getLocalBounds();
		textSize.size.x = ceilf( textSize.size.x * m_texts[i].getScale().x );

		if ( textSize.size.x > w )
			w = textSize.size.x;
	}

	return (int)w;
}

int FeTextPrimitive::getActualHeight()
{
	float h = 0;

	if ( m_texts.size() > 0 )
	{
		const FloatRect first = m_texts.front().getGlobalBounds();
		const FloatRect last = m_texts.back().getGlobalBounds();
		h = last.position.y + last.size.y - first.position.y;
	}

	return (int)h;
}

namespace
{
	void append_render_vertices(
		std::vector<FeRenderGeometry> &geometry,
		const std::vector<FeRenderVertex> &vertices,
		const FeJustifyText &text,
		const FeFont::TexturePageId *texture,
		const Vec2u texture_size,
		bool texture_smooth,
		std::uint64_t texture_version,
		float z, float outline_adjustment = 0.f )
	{
		if ( vertices.empty() )
			return;

		FeRenderGeometry drawable;
		drawable.texture_id = texture;
		drawable.texture_source_type = texture ? FeRenderTextureSourceFontPage : FeRenderTextureSourceNone;
		drawable.texture_repeated = false;
		drawable.texture_smooth = texture ? texture_smooth : true;
		drawable.texture_mipmap = texture && !text.getFont().isHinted();
		drawable.texture_width = texture ? static_cast<float>( texture_size.x ) : 1.0f;
		drawable.texture_height = texture ? static_cast<float>( texture_size.y ) : 1.0f;
		drawable.blend_mode = 0;
		drawable.shader = nullptr;
		drawable.custom_shader = false;
		drawable.textured = ( texture != nullptr );
		drawable.texture_dynamic = ( texture != nullptr );
		drawable.texture_content_version = texture_version;
		drawable.vertices.reserve( vertices.size() );

		for ( std::size_t i = 0; i < vertices.size(); ++i )
		{
			const FeRenderVertex &source = vertices[i];
			Vec2f point( source.x, source.y );
			if ( outline_adjustment != 0.f )
			{
				// The glyph and decoration quads are TL, TR, BL, BL, TR, BR.
				const std::size_t corner = i % 6;
				point.x += ( corner == 0 || corner == 2 || corner == 3 ) ? -outline_adjustment : outline_adjustment;
				point.y += ( corner == 0 || corner == 1 || corner == 4 ) ? -outline_adjustment : outline_adjustment;
			}
			const Vec2f position = text.transformPoint( point );

			FeRenderVertex vertex = {};
			vertex.x = position.x;
			vertex.y = position.y;
			vertex.z = z;
			vertex.u = source.u;
			vertex.v = source.v;
			vertex.r = source.r;
			vertex.g = source.g;
			vertex.b = source.b;
			vertex.a = source.a;
			drawable.vertices.push_back( vertex );
		}

		geometry.push_back( drawable );
	}
}

void FeTextPrimitive::append_render_geometry( std::vector<FeRenderGeometry> &geometry, float z, bool rgba ) const
{
	append_render_geometry( geometry, z, rgba, 0.f );
}

void FeTextPrimitive::append_render_geometry( std::vector<FeRenderGeometry> &geometry, float z, bool rgba, float outline ) const
{
	if ( m_needs_pos_set )
		set_positions();

	if ( m_bg_color.a > 0 || ( m_bg_outline_thickness != 0.0f && m_bg_outline_color.a > 0 ) )
	{
		FeRenderGeometry background;
		background.texture_id = nullptr;
		background.texture_width = 1.0f;
		background.texture_height = 1.0f;
		background.blend_mode = 0;
		background.shader = nullptr;
		background.custom_shader = false;
		background.textured = false;
		background.texture_dynamic = false;
		background.texture_mipmap = false;
		auto append_quad = [&]( const Vec2f &a, const Vec2f &b, const Vec2f &c, const Vec2f &d, const Color &color )
		{
			const Vec2f positions[6] = { a, b, c, c, b, d };
			for ( const Vec2f &position : positions )
			{
				FeRenderVertex vertex = {};
				vertex.x = position.x;
				vertex.y = position.y;
				vertex.z = z;
				vertex.u = 0.0f;
				vertex.v = 0.0f;
				vertex.r = color.r;
				vertex.g = color.g;
				vertex.b = color.b;
				vertex.a = color.a;
				background.vertices.push_back( vertex );
			}
		};

		if ( m_bg_outline_thickness != 0.0f && m_bg_outline_color.a > 0 )
		{
			const float inset_limit = 0.5f * std::min( std::abs( m_bg_size.x ), std::abs( m_bg_size.y ) );
			const float outline = std::max( m_bg_outline_thickness, -inset_limit );
			if ( outline != 0.0f )
			{
				const bool outward = outline > 0.0f;
				const Vec2f offset( std::copysign( outline, m_bg_size.x ), std::copysign( outline, m_bg_size.y ) );
				const Vec2f outer_pos = outward ? -offset : Vec2f( 0.0f, 0.0f );
				const Vec2f outer_size = outward ? m_bg_size + offset * 2.0f : m_bg_size;
				const Vec2f inner_pos = outward ? Vec2f( 0.0f, 0.0f ) : offset;
				const Vec2f inner_size = outward ? m_bg_size : m_bg_size - offset * 2.0f;

				const Vec2f o0 = transform_bg_point( m_bg_position, m_bg_rotation, outer_pos - m_bg_origin );
				const Vec2f o1 = transform_bg_point( m_bg_position, m_bg_rotation, Vec2f( outer_pos.x + outer_size.x, outer_pos.y ) - m_bg_origin );
				const Vec2f o2 = transform_bg_point( m_bg_position, m_bg_rotation, Vec2f( outer_pos.x, outer_pos.y + outer_size.y ) - m_bg_origin );
				const Vec2f o3 = transform_bg_point( m_bg_position, m_bg_rotation, outer_pos + outer_size - m_bg_origin );
				const Vec2f i0 = transform_bg_point( m_bg_position, m_bg_rotation, inner_pos - m_bg_origin );
				const Vec2f i1 = transform_bg_point( m_bg_position, m_bg_rotation, Vec2f( inner_pos.x + inner_size.x, inner_pos.y ) - m_bg_origin );
				const Vec2f i2 = transform_bg_point( m_bg_position, m_bg_rotation, Vec2f( inner_pos.x, inner_pos.y + inner_size.y ) - m_bg_origin );
				const Vec2f i3 = transform_bg_point( m_bg_position, m_bg_rotation, inner_pos + inner_size - m_bg_origin );

				background.vertices.reserve( background.vertices.size() + 24 );
				append_quad( o0, o1, i0, i1, m_bg_outline_color );
				append_quad( i2, i3, o2, o3, m_bg_outline_color );
				append_quad( o0, i0, o2, i2, m_bg_outline_color );
				append_quad( i1, o1, i3, o3, m_bg_outline_color );
			}
		}

		if ( m_bg_color.a > 0 )
		{
			background.vertices.reserve( background.vertices.size() + 6 );
			const Vec2f p0 = transform_bg_point( m_bg_position, m_bg_rotation, Vec2f( -m_bg_origin.x, -m_bg_origin.y ) );
			const Vec2f p1 = transform_bg_point( m_bg_position, m_bg_rotation, Vec2f( m_bg_size.x, 0.0f ) - m_bg_origin );
			const Vec2f p2 = transform_bg_point( m_bg_position, m_bg_rotation, Vec2f( 0.0f, m_bg_size.y ) - m_bg_origin );
			const Vec2f p3 = transform_bg_point( m_bg_position, m_bg_rotation, m_bg_size - m_bg_origin );
			append_quad( p0, p1, p2, p3, m_bg_color );
		}

		geometry.push_back( background );
	}

	for ( const FeJustifyText &text : m_texts )
	{
		const FeFont::TexturePageId *texture = text.getTexturePageId( rgba );
		const Vec2u texture_size = text.getTextureSize();
		const bool texture_smooth = text.getFont().isSmooth();
		const std::uint64_t texture_version = text.getTextureVersion();
		const float adjustment = ( outline > 0.f && m_outline > 0.f ) ? ( outline - m_outline ) / text.getScale().x : 0.f;
		append_render_vertices( geometry, text.getOutlineGeometry(), text, texture, texture_size, texture_smooth, texture_version, z, adjustment );
		append_render_vertices( geometry, text.getFillGeometry(), text, texture, texture_size, texture_smooth, texture_version, z );
	}
}

void FeTextPrimitive::setFont( const FeFont &font )
{
	for ( unsigned int i=0; i < m_texts.size(); i++ )
		m_texts[i].setFont( font );

	m_needs_pos_set = true;
}

const FeFont *FeTextPrimitive::getFont() const
{
	return &m_texts[0].getFont();
}

FloatRect FeTextPrimitive::getLocalBounds() const
{
	FloatRect textSize = m_texts[0].getLocalBounds();
	textSize.size.x *= m_texts[0].getScale().x;
	textSize.size.y *= m_texts[0].getScale().y;
	textSize.position.x *= m_texts[0].getScale().x;
	textSize.position.y *= m_texts[0].getScale().y;
	return textSize;
}

void FeTextPrimitive::setCharacterSize( unsigned int size )
{
	for ( unsigned int i=0; i < m_texts.size(); i++ )
		m_texts[i].setCharacterSize( size );

	m_needs_pos_set = true;
}

unsigned int FeTextPrimitive::getCharacterSize() const
{
	return ceilf( m_texts[0].getCharacterSize() * m_texts[0].getScale().y );
}

float FeTextPrimitive::getGlyphSize() const
{
	const FeFont *font = getFont();
	const int charSize = m_texts[0].getCharacterSize();
	if ( !font->isHinted() )
		return font->getCapHeight( charSize ) * m_texts[0].getScale().y;
	const FeGlyph *glyph = &font->getGlyph( L'X', charSize, m_texts[0].getStyle() & FeJustifyText::Bold );
	return floorf(glyph->bounds.size.y * m_texts[0].getScale().y);
}

void FeTextPrimitive::setCharacterSpacing( float factor )
{
	for ( unsigned int i=0; i < m_texts.size(); i++ )
		m_texts[i].setLetterSpacing( factor );

	m_needs_pos_set = true;
}

float FeTextPrimitive::getCharacterSpacing() const
{
	return m_texts[0].getLetterSpacing();
}

void FeTextPrimitive::setLineSpacing( float factor )
{
	m_line_spacing = ( factor > 0.0 ) ? factor : 0.0;
	m_needs_pos_set = true;
}

float FeTextPrimitive::getLineSpacing() const
{
	return m_line_spacing;
}

float FeTextPrimitive::getLineSpacingFactored( const FeFont *font, float charsize ) const
{
	if ( !font->isHinted() )
		return std::max( 1.f, font->getLineSpacing( m_texts[0].getCharacterSize() ) *
			m_texts[0].getScale().y * m_line_spacing );
	return std::max( 1.f, ceilf( font->getLineSpacing( charsize ) * m_line_spacing ));
}

Vec2f FeTextPrimitive::getPosition() const
{
	return m_bg_position;
}

Vec2f FeTextPrimitive::getSize() const
{
	return m_bg_size;
}

void FeTextPrimitive::setPosition( const Vec2f &p )
{
	m_bg_position = p;
	m_needs_pos_set = true;
}

void FeTextPrimitive::setSize( const Vec2f &s )
{
	m_bg_size = s;
	m_needs_pos_set = true;
}

Vec2f FeTextPrimitive::getOrigin() const
{
	return m_bg_origin;
}

void FeTextPrimitive::setOrigin( const Vec2f &o )
{
	m_bg_origin = o;
	m_needs_pos_set = true;
}

void FeTextPrimitive::setAlignment( FeAlign a )
{
	m_align = a;
	m_needs_pos_set = true;
}

void FeTextPrimitive::setAlignmentSnap( bool snap )
{
	if ( m_alignment_snap == snap ) return;
	m_alignment_snap = snap;
	m_needs_pos_set = true;
}

FeAlign FeTextPrimitive::getAlignment() const
{
	return m_align;
}

void FeTextPrimitive::setCase( Case c )
{
	m_case = c;
	m_needs_pos_set = true;
}

FeTextPrimitive::Case FeTextPrimitive::getCase() const
{
	return m_case;
}

void FeTextPrimitive::setStyle( int s )
{
	for ( unsigned int i=0; i < m_texts.size(); i++ )
		m_texts[i].setStyle( s );
}

void FeTextPrimitive::setJustify( int j )
{
	m_justify = j;
	m_needs_pos_set = true;
}

void FeTextPrimitive::setBgOutlineThickness( float t )
{
	m_bg_outline_thickness = t;
}

float FeTextPrimitive::getBgOutlineThickness()
{
	return m_bg_outline_thickness;
}

void FeTextPrimitive::setRotation( float r )
{
	m_bg_rotation = r;
	m_needs_pos_set = true;
}

float FeTextPrimitive::getRotation() const
{
	return m_bg_rotation;
}

int FeTextPrimitive::getStyle() const
{
	return m_texts[0].getStyle();
}

int FeTextPrimitive::getJustify() const
{
	return m_justify;
}

void FeTextPrimitive::setFirstLineHint( int line )
{
	if ( m_word_wrap )
		m_first_line = ( line < 1 ) ? 1 : line;
}

void FeTextPrimitive::setWordWrap( bool wrap )
{
	m_word_wrap = wrap;
	if ( !m_word_wrap ) m_first_line = 1;
}

bool FeTextPrimitive::getWordWrap()
{
	return m_word_wrap;
}

void FeTextPrimitive::setNoMargin( bool nomargin )
{
	m_margin = nomargin ? 0 : -1;
}

bool FeTextPrimitive::getNoMargin()
{
	return ( m_margin < 0 ) ? false : true;
}

void FeTextPrimitive::setMargin( int margin )
{
	m_margin = ( margin < 0 ) ? -1 : margin;
}

int FeTextPrimitive::getMargin()
{
	return m_margin;
}

void FeTextPrimitive::setOutlineThickness( float t, bool raster )
{
	if ( t < 0.0 ) t = 0.0;
	m_outline = raster ? t * m_texts[0].getScale().x : t;
	for ( unsigned int i=0; i < m_texts.size(); i++ )
		m_texts[i].setOutlineThickness( raster ? t : m_outline / m_texts[0].getScale().x );
}

float FeTextPrimitive::getOutlineThickness()
{
	return m_outline;
}

void FeTextPrimitive::setTextScale( const Vec2f &s )
{
	for ( unsigned int i=0; i < m_texts.size(); i++ )
		m_texts[i].setScale( { s.x, s.y } );

	// Re-apply outline since it relies on scale
	setOutlineThickness( getOutlineThickness() );
	m_needs_pos_set = true;
}

Vec2f FeTextPrimitive::getTextScale() const
{
	const auto scale = m_texts[0].getScale();
	return Vec2f( scale.x, scale.y );
}

int FeTextPrimitive::getFirstLineHint() const
{
	return m_first_line;
}

int FeTextPrimitive::getLines() const
{
	return m_lines;
}

int FeTextPrimitive::getLinesTotal() const
{
	return m_lines_total;
}

std::string FeTextPrimitive::getStringWrapped()
{
	std::string str;

	for ( unsigned int i=0; i < m_texts.size(); i++ )
	{
		const std::string utf8 = utf32_to_utf8( m_texts[i].getString() );
		str += utf8;
		str += "\n";
	}
	return str;
}
