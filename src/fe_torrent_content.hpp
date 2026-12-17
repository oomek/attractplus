/*
 *
 *  Attract-Mode frontend
 *  Copyright (C) 2014-16 Andrew Mickelson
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

// Torrent publication helpers for RetroArch/libretro content.
#pragma once

#include "fe_util.hpp"
#include "nowide/fstream.hpp"

#include <SDL3/SDL_loadso.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <utility>

#ifdef USE_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#endif

namespace FeTorrentContent
{
	namespace fs = std::filesystem;

	inline std::string lower( std::string text )
	{
		for ( char &ch : text )
			if ( ch >= 'A' && ch <= 'Z' ) ch += 'a' - 'A';
		return text;
	}

	struct Core
	{
		std::set<std::string> extensions;
		bool block_extract = false;
	};

	struct Probe
	{
		std::uintmax_t size;
		fs::file_time_type modified;
		Core core;
	};

	inline fs::path core_path( const FeEmulatorInfo &emulator )
	{
		const auto program = fs::u8path( emulator.get_info( FeEmulatorInfo::Executable ) );
		const auto executable = lower( program.filename().u8string() );
		if ( executable != "retroarch" && executable != "retroarch.exe" ) return {};

		const std::string args = emulator.get_info( FeEmulatorInfo::Command );
		std::vector<std::string> tokens;
		std::string token;
		bool quoted = false;
		for ( const unsigned char ch : args )
		{
			if ( ch == '"' ) quoted = !quoted;
			else if ( !quoted && std::isspace( ch ) )
			{
				if ( !token.empty() ) tokens.push_back( std::exchange( token, {} ) );
			}
			else token += static_cast<char>( ch );
		}
		if ( quoted ) throw std::runtime_error( "Unclosed quote in RetroArch arguments" );
		if ( !token.empty() ) tokens.push_back( token );
		std::string option;
		for ( std::size_t i = 0; i < tokens.size(); ++i )
		{
			const std::string &arg = tokens[i];
			if ( arg == "--" ) break;
			if ( arg == "-L" || arg == "--libretro" )
			{
				if ( ++i == tokens.size() ) throw std::runtime_error( "Missing RetroArch core path" );
				option = tokens[i];
			}
			else if ( arg.compare( 0, 11, "--libretro=" ) == 0 ) option = arg.substr( 11 );
			else if ( arg.compare( 0, 2, "-L" ) == 0 ) option = arg.substr( 2 );
		}
		if ( option.empty() ) return {};
		fs::path path = fs::u8path( option );
		if ( !path.is_absolute() )
		{
			const auto workdir = fs::u8path( emulator.get_info( FeEmulatorInfo::Working_dir ) );
			if ( !workdir.is_absolute() ) throw std::runtime_error( "Cannot resolve the RetroArch core path" );
			path = workdir / path;
		}
		// The Wizzard discovers installed cores in this directory. Do not
		// turn arbitrary DLL paths in launch arguments into in-process loads.
		const std::string filename = lower( path.filename().u8string() );
		const auto dot = filename.find_last_of( '.' );
		if ( !program.is_absolute() || dot == std::string::npos || dot < 9
			|| filename.compare( dot - 9, 9, "_libretro" ) != 0
			|| ( filename.substr( dot ) != ".dll" && filename.substr( dot ) != ".so" && filename.substr( dot ) != ".dylib" ) )
			throw std::runtime_error( "Expected an installed RetroArch core" );
		const auto core = fs::canonical( path );
		const auto cores = fs::canonical( program.parent_path() / "cores" );
		if ( core.parent_path() != cores || !fs::is_regular_file( core ) )
			throw std::runtime_error( "The selected core must be inside the RetroArch cores directory" );
		return core;
	}

	inline const Core &probe( const fs::path &path, std::map<fs::path, Probe> &cache )
	{
		const auto size = fs::file_size( path );
		const auto modified = fs::last_write_time( path );
		const auto found = cache.find( path );
		if ( found != cache.end() && found->second.size == size && found->second.modified == modified )
			return found->second.core;

		// Only load the configured core, never a library supplied by a torrent.
		std::unique_ptr<SDL_SharedObject, decltype( &SDL_UnloadObject )> module(
			SDL_LoadObject( path.u8string().c_str() ), SDL_UnloadObject );
		if ( !module ) throw std::runtime_error( "Could not load the selected RetroArch core: " + path.u8string() );
		// The public libretro retro_system_info ABI. No core initialization or content load.
		struct SystemInfo
		{
			const char *library_name, *library_version, *valid_extensions;
			bool need_fullpath, block_extract;
		};
		using GetSystemInfo = void (*)( SystemInfo * );
		using ApiVersion = unsigned (*)();
		const auto version = reinterpret_cast<ApiVersion>( SDL_LoadFunction( module.get(), "retro_api_version" ) );
		const auto get = reinterpret_cast<GetSystemInfo>( SDL_LoadFunction( module.get(), "retro_get_system_info" ) );
		if ( !version || version() != 1 || !get ) throw std::runtime_error( "Unsupported libretro core ABI" );
		SystemInfo info{};
		get( &info );
		Core core;
		core.block_extract = info.block_extract;
		std::istringstream list( info.valid_extensions ? info.valid_extensions : "" );
		std::string ext;
		while ( std::getline( list, ext, '|' ) )
			if ( !ext.empty() && ext.find_first_not_of( "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789" ) == std::string::npos )
				core.extensions.insert( "." + lower( ext ) );
		if ( core.extensions.empty() ) throw std::runtime_error( "The selected core reports no content formats" );
		return cache.insert_or_assign( path, Probe{ size, modified, std::move( core ) } ).first->second.core;
	}

#ifdef USE_LIBARCHIVE
	using Archive = std::unique_ptr<archive, decltype( &archive_read_free )>;

	inline Archive open_zip( const fs::path &path )
	{
		Archive zip( archive_read_new(), archive_read_free );
		if ( !zip ) throw std::runtime_error( "Could not allocate ZIP reader" );
		archive_read_support_format_zip( zip.get() );
#ifdef _WIN32
		const int result = archive_read_open_filename_w( zip.get(), path.c_str(), 128 * 1024 );
#else
		const int result = archive_read_open_filename( zip.get(), path.c_str(), 128 * 1024 );
#endif
		if ( result != ARCHIVE_OK ) throw std::runtime_error( "Could not open the verified ZIP" );
		return zip;
	}

	inline std::string entry_name( archive_entry *entry )
	{
		const char *name = archive_entry_pathname_utf8( entry );
		if ( !name ) name = archive_entry_pathname( entry );
		return name ? name : "";
	}

	struct Member
	{
		std::string name;
		std::uintmax_t size;
	};

	inline std::map<std::string, Member> members( const fs::path &path )
	{
		auto zip = open_zip( path );
		std::map<std::string, Member> files;
		archive_entry *entry = nullptr;
		unsigned count = 0;
		for ( int next; ( next = archive_read_next_header( zip.get(), &entry ) ) != ARCHIVE_EOF; )
		{
			if ( next != ARCHIVE_OK || ++count > 512 ) throw std::runtime_error( "Invalid ZIP member list" );
			if ( archive_entry_filetype( entry ) == AE_IFDIR ) continue;
			const std::string name = entry_name( entry );
			const auto size = archive_entry_size( entry );
			if ( !FeUtil::safe_relative_path( name ) || archive_entry_filetype( entry ) != AE_IFREG
				|| archive_entry_hardlink( entry ) || archive_entry_symlink( entry ) || size < 0
				|| !files.emplace( lower( name ), Member{ name, static_cast<std::uintmax_t>( size ) } ).second )
				throw std::runtime_error( "Unsafe or duplicate ZIP member" );
		}
		return files;
	}

	template <typename Write, typename Check>
	void stream_member( const fs::path &path, const Member &member, std::uintmax_t limit, Write write, Check check )
	{
		if ( !member.size || member.size > limit ) throw std::runtime_error( "Invalid extracted file size" );
		auto zip = open_zip( path );
		archive_entry *entry = nullptr;
		for ( int next; ( next = archive_read_next_header( zip.get(), &entry ) ) != ARCHIVE_EOF; )
		{
			check();
			if ( next != ARCHIVE_OK ) throw std::runtime_error( "Invalid ZIP header" );
			if ( entry_name( entry ) != member.name ) continue;
			std::array<char, 128 * 1024> buffer;
			std::uintmax_t total = 0;
			for ( ;; )
			{
				check();
				const auto count = archive_read_data( zip.get(), buffer.data(), buffer.size() );
				if ( count < 0 || static_cast<std::uintmax_t>( count ) > member.size - total )
					throw std::runtime_error( "ZIP verification failed during extraction" );
				if ( !count ) break;
				write( buffer.data(), static_cast<std::size_t>( count ) );
				total += static_cast<std::uintmax_t>( count );
			}
			if ( total != member.size ) throw std::runtime_error( "Extracted file size does not match the ZIP" );
			return;
		}
		throw std::runtime_error( "ZIP member not found" );
	}
#endif
}
