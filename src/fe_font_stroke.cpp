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

#include "fe_font_stroke.hpp"

#include FT_OUTLINE_H
#include "clipper2/clipper.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <type_traits>

namespace
{
using namespace Clipper2Lib;

struct Point
{
	double x, y;

	Point operator+( Point p ) const { return { x + p.x, y + p.y }; }
	Point operator-( Point p ) const { return { x - p.x, y - p.y }; }
	Point operator*( double k ) const { return { x * k, y * k }; }
	double dot( Point p ) const { return x * p.x + y * p.y; }
};

Point pixels( const FT_Vector &p ) { return { p.x / 64.0, p.y / 64.0 }; }

double distance_squared( Point p, Point a, Point b )
{
	const Point ab = b - a;
	const double length = ab.dot( ab );
	const Point offset = p - a;
	const Point closest = length > 0 ? offset - ab * std::clamp( offset.dot( ab ) / length, 0.0, 1.0 ) : offset;
	return closest.dot( closest );
}

struct Contours
{
	static constexpr double tolerance_squared = 1.0 / 64;
	Point current{};
	Paths64 paths;

	void line( Point to )
	{
		const Point64 point( std::llround( to.x * 1024 ), std::llround( to.y * 1024 ));
		auto &path = paths.back();
		if ( path.empty() || path.back() != point ) path.push_back( point );
		current = to;
	}

	void quadratic( Point a, Point b, Point c, int depth = 0 )
	{
		if ( distance_squared( b, a, c ) <= tolerance_squared || depth == 12 )
		{
			line( c );
			return;
		}
		const Point ab = ( a + b ) * 0.5, bc = ( b + c ) * 0.5;
		const Point mid = ( ab + bc ) * 0.5;
		quadratic( a, ab, mid, depth + 1 );
		quadratic( mid, bc, c, depth + 1 );
	}

	void cubic( Point a, Point b, Point c, Point d, int depth = 0 )
	{
		if ( std::max( distance_squared( b, a, d ), distance_squared( c, a, d )) <= tolerance_squared || depth == 12 )
		{
			line( d );
			return;
		}
		const Point ab = ( a + b ) * 0.5, bc = ( b + c ) * 0.5, cd = ( c + d ) * 0.5;
		const Point abc = ( ab + bc ) * 0.5, bcd = ( bc + cd ) * 0.5;
		const Point mid = ( abc + bcd ) * 0.5;
		cubic( a, ab, abc, mid, depth + 1 );
		cubic( mid, bcd, cd, d, depth + 1 );
	}
};

constexpr FT_Outline_Funcs outline_functions{
	[]( const FT_Vector *to, void *user ){
		auto &c = *static_cast<Contours *>( user );
		c.paths.emplace_back();
		c.line( pixels( *to ));
		return 0;
	},
	[]( const FT_Vector *to, void *user ){
		static_cast<Contours *>( user )->line( pixels( *to ));
		return 0;
	},
	[]( const FT_Vector *control, const FT_Vector *to, void *user ){
		auto &c = *static_cast<Contours *>( user );
		c.quadratic( c.current, pixels( *control ), pixels( *to ));
		return 0;
	},
	[]( const FT_Vector *one, const FT_Vector *two, const FT_Vector *to, void *user ){
		auto &c = *static_cast<Contours *>( user );
		c.cubic( c.current, pixels( *one ), pixels( *two ), pixels( *to ));
		return 0;
	},
	0, 0
};

struct Interval { double left, right; };

struct Segment
{
	Point a, b;
	struct Edge { double lo, hi, slope, base; };
	std::array<Edge, 4> edges;
	unsigned count = 0;
	double low, high, xmin, xmax;

	Segment( Point a, Point b, double radius ) : a( a ), b( b ),
		low( std::min( a.y, b.y ) - radius ), high( std::max( a.y, b.y ) + radius ),
		xmin( std::min( a.x, b.x ) - radius ), xmax( std::max( a.x, b.x ) + radius )
	{
		const Point ab = b - a;
		const Point n = Point{ -ab.y, ab.x } * ( radius / std::sqrt( ab.dot( ab ) ));
		const std::array<Point, 4> corners{ a + n, b + n, b - n, a - n };
		for ( unsigned i = 0; i < corners.size(); ++i )
		{
			const Point p = corners[i], q = corners[( i + 1 ) % corners.size()];
			if ( p.y == q.y ) continue;
			const double slope = ( q.x - p.x ) / ( q.y - p.y );
			edges[count++] = { std::min( p.y, q.y ), std::max( p.y, q.y ), slope, p.x - p.y * slope };
		}
	}

	Interval slice( double y, double radius_squared ) const
	{
		Interval range{ std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity() };
		for ( const Point center : { a, b } )
		{
			const double dy = y - center.y;
			const double dx_squared = radius_squared - dy * dy;
			if ( dx_squared < 0 ) continue;
			const double dx = std::sqrt( dx_squared );
			range.left = std::min( range.left, center.x - dx );
			range.right = std::max( range.right, center.x + dx );
		}
		for ( unsigned i = 0; i < count; ++i )
		{
			const Edge &e = edges[i];
			if ( y < e.lo || y > e.hi ) continue;
			const double x = e.base + y * e.slope;
			range.left = std::min( range.left, x );
			range.right = std::max( range.right, x );
		}
		return range;
	}
};

// Record fractional coverage at the ends and a range increment for the inner pixels.
void add_coverage( Interval area, int left, int width, std::vector<float> &edge, std::vector<int> &delta )
{
	const double a = std::clamp( area.left - left, 0.0, static_cast<double>( width ));
	const double b = std::clamp( area.right - left, a, static_cast<double>( width ));
	if ( a == b ) return;
	const int first = static_cast<int>( a ), last = static_cast<int>( b );
	if ( first == last )
	{
		edge[first] += static_cast<float>( b - a );
		return;
	}
	edge[first] += static_cast<float>( 1.0 + first - a );
	edge[last] += static_cast<float>( b - last );
	++delta[first + 1];
	--delta[last];
}

// A round stroke is the union of the capsules swept along each segment.
StrokeMask scanline_stroke_mask( const Paths64 &paths, double radius )
{
	std::vector<Segment> segments;
	std::size_t count = 0;
	for ( const Path64 &path : paths ) count += path.size();
	if ( count > 4096 ) return {};
	segments.reserve( count );
	for ( const Path64 &path : paths )
	{
		if ( path.size() < 2 ) continue;
		Point64 prev = path.back();
		for ( const Point64 &next : path )
		{
			if ( prev != next )
				segments.emplace_back( Point{ prev.x / 1024.0, prev.y / 1024.0 },
					Point{ next.x / 1024.0, next.y / 1024.0 }, radius );
			prev = next;
		}
	}
	if ( segments.empty() ) return {};

	double left = segments.front().a.x, right = left;
	double bottom = segments.front().low, top = segments.front().high;
	for ( const Segment &segment : segments )
	{
		left = std::min( { left, segment.a.x, segment.b.x } );
		right = std::max( { right, segment.a.x, segment.b.x } );
		bottom = std::min( bottom, segment.low );
		top = std::max( top, segment.high );
	}
	StrokeMask bitmap;
	bitmap.left = static_cast<int>( std::floor( left - radius ));
	bitmap.top = static_cast<int>( std::ceil( top ));
	bitmap.width = static_cast<int>( std::ceil( right + radius )) - bitmap.left;
	bitmap.height = bitmap.top - static_cast<int>( std::floor( bottom ));
	if ( bitmap.width <= 0 || bitmap.height <= 0 || bitmap.width > 16380 || bitmap.height > 16380 || static_cast<std::size_t>( bitmap.width ) * bitmap.height > 16777216
		|| segments.size() * static_cast<std::size_t>( bitmap.height ) > 4194304 ) return {};
	bitmap.pixels.resize( static_cast<std::size_t>( bitmap.width ) * bitmap.height );

	constexpr int samples = 2;
	const double r2 = radius * radius;
	std::vector<Interval> intervals;
	intervals.reserve( segments.size() );
	std::vector<float> edge( bitmap.width + 1 );
	std::vector<int> delta( bitmap.width + 1 );
	for ( int row = 0; row < bitmap.height; ++row )
	{
		std::fill( edge.begin(), edge.end(), 0.f );
		std::fill( delta.begin(), delta.end(), 0 );
		for ( int sample = 0; sample < samples; ++sample )
		{
			const double y = bitmap.top - row - ( sample + 0.5 ) / samples;
			intervals.clear();

			for ( const Segment &segment : segments )
			{
				if ( y < segment.low || y > segment.high ) continue;
				if ( !intervals.empty() && intervals.back().left <= segment.xmin && intervals.back().right >= segment.xmax ) continue;
				const Interval slice = segment.slice( y, r2 );
				if ( slice.left >= slice.right ) continue;
				if ( !intervals.empty() && slice.left <= intervals.back().right && slice.right >= intervals.back().left )
				{
					intervals.back().left = std::min( intervals.back().left, slice.left );
					intervals.back().right = std::max( intervals.back().right, slice.right );
				}
				else intervals.push_back( slice );
			}
			if ( intervals.empty() ) continue;
			if ( intervals.size() > 1 )
				std::sort( intervals.begin(), intervals.end(), []( Interval a, Interval b ){ return a.left < b.left; } );
			Interval area = intervals.front();
			for ( std::size_t i = 1; i < intervals.size(); ++i )
			{
				const Interval next = intervals[i];
				if ( next.left > area.right )
				{
					add_coverage( area, bitmap.left, bitmap.width, edge, delta );
					area = next;
				}
				else area.right = std::max( area.right, next.right );
			}
			add_coverage( area, bitmap.left, bitmap.width, edge, delta );
		}
		int interior = 0;
		for ( int col = 0; col < bitmap.width; ++col )
		{
			interior += delta[col];
			const float alpha = ( interior + edge[col] ) * ( 255.f / samples );
			bitmap.pixels[static_cast<std::size_t>( row ) * bitmap.width + col] =
				static_cast<std::uint8_t>( std::clamp( static_cast<int>( alpha + 0.5f ), 0, 255 ));
		}
	}
	return bitmap;
}

// Select the offset method when the stroke can close across a whole contour.
bool stroke_spans_contour( const FT_Outline &outline, double radius )
{
	const double diameter = radius * 128.0;
	int first = 0;
	for ( int contour = 0; contour < outline.n_contours; ++contour )
	{
		const int last = outline.contours[contour];
		FT_Vector low = outline.points[first], high = low;
		for ( int i = first + 1; i <= last; ++i )
		{
			const FT_Vector p = outline.points[i];
			low.x = std::min( low.x, p.x );
			high.x = std::max( high.x, p.x );
			low.y = std::min( low.y, p.y );
			high.y = std::max( high.y, p.y );
		}
		if ( std::min( high.x - low.x, high.y - low.y ) <= diameter ) return true;
		first = last + 1;
	}
	return false;
}
}

StrokeMask make_stroke_mask( FT_Library library, const FT_Outline &outline, float thickness )
{
	using namespace Clipper2Lib;
	// Match the 26.6 radius passed to the FreeType stroker.
	const double radius = std::floor( thickness * 64.0 ) / 64.0;
	// Very wide masks are faster through the existing polygon offset path.
	constexpr double scanline_max_radius = 32.0;
	if ( radius <= 0 || radius > 8190 ) return {};
	if ( radius > scanline_max_radius && !stroke_spans_contour( outline, radius ) ) return {};

	Contours contours;
	FT_Outline copy = outline;
	if ( FT_Outline_Decompose( &copy, &outline_functions, &contours )) return {};
	if ( radius <= scanline_max_radius )
	{
		StrokeMask mask = scanline_stroke_mask( contours.paths, radius );
		if ( !mask.pixels.empty() ) return mask;
		if ( !stroke_spans_contour( outline, radius ) ) return {};
	}
	auto filled = Union( contours.paths, ( outline.flags & FT_OUTLINE_EVEN_ODD_FILL ) ? FillRule::EvenOdd : FillRule::NonZero );
	if ( filled.empty() ) return {};
	const auto bounds = GetBounds( filled );
	const double offset = radius * 1024;
	const bool interior_can_survive = std::min( bounds.Width(), bounds.Height() ) > 2 * offset;
	if ( !interior_can_survive )
		filled.erase( std::remove_if( filled.begin(), filled.end(),
			[]( const Path64 &path ){ return !IsPositive( path ); } ), filled.end() );
	auto stroke = InflatePaths( filled, offset, JoinType::Round, EndType::Polygon, 2, 128 );
	if ( interior_can_survive )
	{
		const auto inside = InflatePaths( filled, -offset, JoinType::Round, EndType::Polygon, 2, 128 );
		// Opposite winding excludes the interior of thick stems from the stroke.
		for ( const auto &path : inside )
			stroke.emplace_back( path.rbegin(), path.rend() );
	}
	if ( stroke.empty() ) return {};
	const auto box = GetBounds( stroke );
	StrokeMask mask;
	mask.left = static_cast<int>( std::floor( box.left / 1024.0 ));
	mask.top = static_cast<int>( std::ceil( box.bottom / 1024.0 ));
	mask.width = static_cast<int>( std::ceil( box.right / 1024.0 )) - mask.left;
	const int bottom = static_cast<int>( std::floor( box.top / 1024.0 ));
	mask.height = mask.top - bottom;
	if ( mask.width <= 0 || mask.height <= 0 || mask.width > 16380 || mask.height > 16380 ) return {};
	std::vector<FT_Vector> points;
	std::vector<std::remove_pointer_t<decltype( FT_Outline::tags )>> tags;
	std::vector<std::remove_pointer_t<decltype( FT_Outline::contours )>> ends;
	for ( const auto &path : stroke )
	{
		if ( path.size() < 3 ) continue;
		for ( const auto &p : path )
			points.push_back({ std::lround( p.x / 16.0 ) - 64L * mask.left,
							   std::lround( p.y / 16.0 ) - 64L * bottom });
		if ( points.size() > 32767 ) return {};
		ends.push_back( static_cast<short>( points.size() - 1 ));
	}
	tags.resize( points.size(), FT_CURVE_TAG_ON );
	FT_Outline result{};
	result.n_points = static_cast<short>( points.size() );
	result.n_contours = static_cast<short>( ends.size() );
	result.points = points.data();
	result.tags = tags.data();
	result.contours = ends.data();
	mask.pixels.resize( static_cast<size_t>( mask.width ) * mask.height );
	FT_Bitmap bitmap{};
	bitmap.width = bitmap.pitch = mask.width;
	bitmap.rows = mask.height;
	bitmap.pixel_mode = FT_PIXEL_MODE_GRAY;
	bitmap.num_grays = 256;
	bitmap.buffer = mask.pixels.data();
	if ( FT_Outline_Get_Bitmap( library, &result, &bitmap )) return {};
	return mask;
}
