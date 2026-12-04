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

#include "fe_torrent.hpp"
#include "fe_settings.hpp"
#include "fe_util.hpp"

#include <sqrat.h>
#ifdef USE_LIBCURL
#include "fe_net.hpp"
#endif

#include <libtorrent/alert_types.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/settings_pack.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <future>
#include <map>
#include <optional>
#include <random>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif
#include <unistd.h>
#endif

struct FeTorrent::Impl
{
	explicit Impl( FeSettings &settings ) : m_settings( settings ) {}

	~Impl()
	{
#ifdef USE_LIBCURL
		for ( auto &entry : m_torrent_fetches ) *entry.second.cancelled = true;
		m_torrent_fetches.clear();
#endif
	}

	void tick()
	{
		m_torrents.poll();
#ifdef USE_LIBCURL
		reap_torrent_fetches();
#endif
	}

	FeSettings &m_settings;

	struct TorrentFile
	{
		int index;
		std::string member;
		std::int64_t size;
	};

	struct TorrentRomRoot
	{
		std::filesystem::path path;
		std::vector<std::string> extensions;
	};

	struct TorrentJob
	{
		libtorrent::torrent_handle handle;
		std::filesystem::path path;
		std::vector<TorrentFile> files;
		std::map<int, std::filesystem::path> published;
		bool flushing = false;
		bool ready = false;
	};

	struct Torrents
	{
		std::unique_ptr<libtorrent::session> session;
		std::filesystem::path stage;
		std::map<SQInteger, TorrentJob> jobs;
		std::map<libtorrent::torrent_handle, std::filesystem::path> deleting;
		SQInteger next_id = 1;
		bool dht_enabled = false;

		~Torrents()
		{
			session.reset();
			clean_stage( stage );
		}

		static void clean_stage( const std::filesystem::path &path )
		{
			if ( path.empty() ) return;
			std::error_code error;
			std::filesystem::remove_all( FeUtil::extended_path( path ), error );
			if ( error ) FeLog() << "Could not remove torrent staging: " << error.message() << std::endl;
		}

		void open( bool needs_dht )
		{
			namespace lt = libtorrent;
			if ( session )
			{
				if ( needs_dht && !dht_enabled )
				{
					lt::settings_pack settings;
					settings.set_bool( lt::settings_pack::enable_dht, true );
					session->apply_settings( settings );
					dht_enabled = true;
				}
				return;
			}
			if ( stage.empty() )
			{
				const std::filesystem::path temp = std::filesystem::temp_directory_path();
				std::random_device random;
				for ( int i = 0; i < 16; ++i )
				{
					const std::filesystem::path candidate = temp / ( "attractplus-torrent-" + std::to_string( random() ) );
					if ( !std::filesystem::create_directory( candidate ) ) continue;
					stage = candidate;
					break;
				}
				if ( stage.empty() ) throw std::runtime_error( "Could not allocate torrent staging" );
#ifndef _WIN32
				std::filesystem::permissions( stage, std::filesystem::perms::owner_all );
#endif
			}
			lt::settings_pack settings;
			// Private torrents cannot use peer discovery through DHT.
			settings.set_bool( lt::settings_pack::enable_dht, needs_dht );
			settings.set_int( lt::settings_pack::alert_mask,
				static_cast<int>( lt::alert_category::storage | lt::alert_category::status ) );
			settings.set_bool( lt::settings_pack::enable_upnp, false );
			settings.set_bool( lt::settings_pack::enable_natpmp, false );
			settings.set_bool( lt::settings_pack::enable_lsd, false );
			// Never unchoke download peers, including peers in the LAN class.
			settings.set_int( lt::settings_pack::unchoke_slots_limit, 0 );
			session = std::make_unique<lt::session>( settings );
			auto local = session->get_peer_class( lt::session::local_peer_class_id );
			local.ignore_unchoke_slots = false;
			session->set_peer_class( lt::session::local_peer_class_id, local );
			dht_enabled = needs_dht;
		}

		void poll()
		{
			namespace lt = libtorrent;
			if ( !session ) return;
			std::vector<lt::alert *> alerts;
			session->pop_alerts( &alerts );
			for ( const lt::alert *alert : alerts )
			{
				const auto *deleted = lt::alert_cast<lt::torrent_deleted_alert>( alert );
				const auto *failed = lt::alert_cast<lt::torrent_delete_failed_alert>( alert );
				if ( deleted || failed )
				{
					const auto it = deleting.find( deleted ? deleted->handle : failed->handle );
					if ( it != deleting.end() )
					{
						clean_stage( it->second );
						deleting.erase( it );
					}
					continue;
				}
				const auto *flushed = lt::alert_cast<lt::cache_flushed_alert>( alert );
				if ( !flushed ) continue;
				for ( auto &item : jobs )
				{
					TorrentJob &job = item.second;
					if ( job.handle != flushed->handle ) continue;
					if ( job.flushing ) job.ready = true;
					break;
				}
			}
		}
	};

	Torrents m_torrents;

#ifdef USE_LIBCURL
	struct TorrentFetch
	{
		std::shared_ptr<std::atomic<bool>> cancelled = std::make_shared<std::atomic<bool>>( false );
		std::future<std::pair<bool, std::string>> pending;
		std::optional<std::pair<bool, std::string>> result;
	};

	std::map<SQInteger, TorrentFetch> m_torrent_fetches;
	SQInteger m_next_fetch = 1;

	void reap_torrent_fetches()
	{
		for ( auto it = m_torrent_fetches.begin(); it != m_torrent_fetches.end(); )
		{
			TorrentFetch &fetch = it->second;
			if ( *fetch.cancelled && ( !fetch.pending.valid()
				|| fetch.pending.wait_for( std::chrono::seconds( 0 ) ) == std::future_status::ready ) )
				it = m_torrent_fetches.erase( it );
			else
				++it;
		}
	}

	SQInteger torrent_fetch( HSQUIRRELVM vm )
	{
		const SQChar *url = nullptr;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getstring( vm, 2, &url ) )
			|| ( std::strncmp( url, "https://", 8 ) && std::strncmp( url, "http://", 7 ) )
			|| std::strlen( url ) != static_cast<std::size_t>( sq_getsize( vm, 2 ) ) )
			return sq_throwerror( vm, "torrent.fetch requires an HTTP URL" );

		reap_torrent_fetches();
		if ( m_torrent_fetches.size() >= 4 )
			return sq_throwerror( vm, "Too many pending metadata requests" );
		try
		{
			TorrentFetch fetch;
			fetch.pending = std::async( std::launch::async, [url = std::string( url ), cancelled = fetch.cancelled] {
				FeNetTask task( url, 0 );
				long code = 0;
				const bool success = task.do_task( &code, 30, 64 * 1024 * 1024, cancelled.get() );
				int id;
				std::string data;
				task.grab_result( id, data );
				if ( !success && data.empty() )
					data = code ? "HTTP " + std::to_string( code ) : "Metadata request failed";
				return std::make_pair( success, std::move( data ) );
			} );
			const SQInteger id = m_next_fetch++;
			m_torrent_fetches.emplace( id, std::move( fetch ) );
			sq_pushinteger( vm, id );
			return 1;
		}
		catch ( const std::exception &e )
		{
			return sq_throwerror( vm, e.what() );
		}
	}

	SQInteger torrent_fetch_status( HSQUIRRELVM vm )
	{
		SQInteger id;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getinteger( vm, 2, &id ) ) )
			return sq_throwerror( vm, "torrent.fetch_status requires an id" );
		const auto it = m_torrent_fetches.find( id );
		if ( it == m_torrent_fetches.end() || *it->second.cancelled )
			return sq_throwerror( vm, "Unknown metadata request id" );

		TorrentFetch &fetch = it->second;
		if ( !fetch.result && fetch.pending.wait_for( std::chrono::seconds( 0 ) ) == std::future_status::ready )
		{
			try
			{
				fetch.result = fetch.pending.get();
			}
			catch ( const std::exception &e )
			{
				fetch.result = std::make_pair( false, std::string( e.what() ) );
			}
		}
		sq_newtable( vm );
		sq_pushstring( vm, "state", -1 );
		sq_pushstring( vm, !fetch.result ? "loading" : fetch.result->first ? "ready" : "error", -1 );
		sq_newslot( vm, -3, SQFalse );
		if ( fetch.result )
		{
			sq_pushstring( vm, fetch.result->first ? "bytes" : "error", -1 );
			sq_pushstring( vm, fetch.result->second.data(), fetch.result->second.size() );
			sq_newslot( vm, -3, SQFalse );
		}
		return 1;
	}

	SQInteger torrent_fetch_close( HSQUIRRELVM vm )
	{
		SQInteger id;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getinteger( vm, 2, &id ) ) )
			return sq_throwerror( vm, "torrent.fetch_close requires an id" );
		const auto it = m_torrent_fetches.find( id );
		if ( it == m_torrent_fetches.end() || *it->second.cancelled )
			return sq_throwerror( vm, "Unknown metadata request id" );
		*it->second.cancelled = true;
		reap_torrent_fetches();
		return 0;
	}
#endif

	static bool torrent_string( HSQUIRRELVM vm, SQInteger slot, std::string &out )
	{
		const SQChar *value = nullptr;
		if ( SQ_FAILED( sq_getstring( vm, slot, &value ) ) ) return false;
		out.assign( value, sq_getsize( vm, slot ) );
		return true;
	}

	static bool torrent_emulator_id( const std::string &name )
	{
		return name.find( '/' ) == std::string::npos && FeUtil::safe_relative_path( name );
	}

	SQInteger torrent_rom_exists( HSQUIRRELVM vm )
	{
		std::string emulator, name;
		if ( sq_gettop( vm ) != 3 || !torrent_string( vm, 2, emulator ) || !torrent_emulator_id( emulator )
			|| !torrent_string( vm, 3, name ) || !FeUtil::safe_relative_path( name ) )
			return sq_throwerror( vm, "torrent.rom_exists requires an emulator and relative ROM name" );
		try
		{
			const FeEmulatorInfo *emu = m_settings.get_emulator( emulator );
			if ( !emu ) return sq_throwerror( vm, "Emulator is not configured" );
			for ( const std::string &path : emu->get_paths() )
			{
				const auto base = FeUtil::emulator_rom_root( *emu, path, name ) / std::filesystem::u8path( name );
				for ( const std::string &extension : emu->get_extensions() )
				{
					const bool available = extension == FE_DIR_TOKEN ? directory_exists( base.u8string() )
						: file_exists( base.u8string() + extension );
					if ( !available ) continue;
					sq_pushbool( vm, SQTrue );
					return 1;
				}
			}
			sq_pushbool( vm, SQFalse );
			return 1;
		}
		catch ( const std::exception &e )
		{
			return sq_throwerror( vm, e.what() );
		}
	}

	static std::filesystem::path torrent_rom_destination( const TorrentRomRoot &root,
		const std::string &name, const std::string &extension, bool create )
	{
		namespace fs = std::filesystem;
		if ( !FeUtil::safe_relative_path( name ) || extension.size() < 2
			|| extension.front() != '.' || extension.find( '/' ) != std::string::npos
			|| !FeUtil::safe_relative_path( extension ) )
			throw std::runtime_error( "Invalid torrent ROM destination" );
		if ( std::find( root.extensions.begin(), root.extensions.end(), extension ) == root.extensions.end() )
			throw std::runtime_error( "ROM extension is not configured for this emulator" );
		if ( root.path.empty() ) throw std::runtime_error( "Emulator has no configured ROM folder" );
		if ( create ) fs::create_directories( root.path );
		fs::path parent = fs::canonical( root.path );
		const fs::path relative = fs::u8path( name + extension );
		for ( const fs::path &part : relative.parent_path() )
		{
			parent /= part;
			if ( create ) fs::create_directory( parent );
			if ( !FeUtil::plain_directory( parent ) )
				throw std::runtime_error( "ROM subfolders must be real directories" );
		}
		return parent / relative.filename();
	}

	static std::filesystem::path torrent_rom_destination( FeSettings &settings,
		const std::string &emulator, const std::string &name, const std::string &extension, bool create )
	{
		const FeEmulatorInfo *emu = settings.get_emulator( emulator );
		if ( !emu || emu->get_paths().empty() || emu->get_paths().front().empty()
			|| emu->get_paths().front().find( "[name]" ) != std::string::npos )
			throw std::runtime_error( "Torrent publishing requires a fixed ROM folder" );
		return torrent_rom_destination( { FeUtil::emulator_rom_root( *emu, emu->get_paths().front(), name ),
			emu->get_extensions() }, name, extension, create );
	}

	SQInteger torrent_publish( HSQUIRRELVM vm )
	{
		namespace fs = std::filesystem;
		SQInteger id;
		std::string member, emulator, name, extension;
		if ( sq_gettop( vm ) != 6 || SQ_FAILED( sq_getinteger( vm, 2, &id ) )
			|| !torrent_string( vm, 3, member )
			|| !torrent_string( vm, 4, emulator ) || !torrent_emulator_id( emulator )
			|| !torrent_string( vm, 5, name ) || !FeUtil::safe_relative_path( name )
			|| !torrent_string( vm, 6, extension ) || extension.size() < 2 || extension.front() != '.'
			|| extension.find( '/' ) != std::string::npos || !FeUtil::safe_relative_path( extension ) )
			return sq_throwerror( vm, "torrent.publish requires a job, member, emulator, ROM name and extension" );
		try
		{
			const auto it = m_torrents.jobs.find( id );
			if ( it == m_torrents.jobs.end() || !it->second.ready || it->second.handle.status().errc )
				return sq_throwerror( vm, "Torrent job is not ready" );
			TorrentJob &job = it->second;
			const auto file = std::find_if( job.files.begin(), job.files.end(),
				[&member]( const TorrentFile &entry ) { return entry.member == member; } );
			if ( file == job.files.end() ) return sq_throwerror( vm, "Torrent member was not selected" );

			const fs::path destination = torrent_rom_destination( m_settings, emulator, name, extension, true );
			const auto published = job.published.find( file->index );
			if ( published != job.published.end() )
			{
				if ( published->second == destination && FeUtil::plain_file( destination ) ) return 0;
				return sq_throwerror( vm, "This torrent member has already been installed" );
			}
			const fs::path source = FeUtil::extended_path( job.path / fs::u8path( file->member ) );
			if ( !FeUtil::plain_file( source ) || fs::file_size( source ) != static_cast<std::uintmax_t>( file->size ) )
				throw std::runtime_error( "Staged torrent file is missing or incomplete: " + name );

			// Copy on the target filesystem, then publish atomically without replacement.
			struct Temporary
			{
				fs::path dir, file;
				~Temporary()
				{
					std::error_code error;
					if ( !file.empty() ) fs::remove( file, error );
					if ( !dir.empty() ) fs::remove( dir, error );
				}
			} temp;
			std::random_device random;
			for ( int attempt = 0; attempt < 16; ++attempt )
			{
				const fs::path candidate = destination.parent_path() / ( ".attractplus-download-" + std::to_string( random() ) );
				if ( !fs::create_directory( candidate ) ) continue;
				temp.dir = candidate;
				break;
			}
			if ( temp.dir.empty() ) return sq_throwerror( vm, "Could not create temporary ROM file" );
			temp.file = temp.dir / "payload";
			std::error_code link_error;
			fs::create_hard_link( source, temp.file, link_error );
			if ( link_error ) fs::copy_file( source, temp.file );

#ifdef _WIN32
			if ( !MoveFileExW( temp.file.c_str(), destination.c_str(), 0 ) )
			{
				const DWORD error = GetLastError();
				throw std::system_error( error, std::system_category(), "Could not publish ROM without replacing it" );
			}
#else
			bool installed = false;
#ifdef __APPLE__
			installed = renamex_np( temp.file.c_str(), destination.c_str(), RENAME_EXCL ) == 0;
			if ( !installed && errno != ENOTSUP && errno != EINVAL )
				throw std::system_error( errno, std::generic_category(), "Could not publish ROM without replacing it" );
#elif defined( __linux__ ) && defined( SYS_renameat2 )
			constexpr unsigned rename_noreplace = 1; // Linux RENAME_NOREPLACE.
			installed = syscall( SYS_renameat2, AT_FDCWD, temp.file.c_str(), AT_FDCWD,
				destination.c_str(), rename_noreplace ) == 0;
			if ( !installed && errno != ENOSYS && errno != EOPNOTSUPP && errno != EINVAL )
				throw std::system_error( errno, std::generic_category(), "Could not publish ROM without replacing it" );
#endif
			if ( !installed ) fs::create_hard_link( temp.file, destination );
#endif

			// All libtorrent paths remain in staging. Closing this job may
			// safely delete every staged file without touching installed ROMs.
			job.published.emplace( file->index, destination );
			return 0;
		}
		catch ( const std::exception &e )
		{
			return sq_throwerror( vm, e.what() );
		}
	}

	SQInteger torrent_start( HSQUIRRELVM vm )
	{
		namespace lt = libtorrent;
		const SQChar *bytes = nullptr;
		const SQInteger argc = sq_gettop( vm );
		if ( argc < 3 || argc > 4 || SQ_FAILED( sq_getstring( vm, 2, &bytes ) )
			|| sq_gettype( vm, 3 ) != OT_ARRAY || sq_getsize( vm, 3 ) < 1 )
			return sq_throwerror( vm, "torrent.start requires .torrent bytes, member paths, and an optional infohash" );
		try
		{
			lt::error_code error;
			const auto info = std::make_shared<lt::torrent_info>(
				lt::span<const char>( bytes, sq_getsize( vm, 2 ) ), error, lt::from_span );
			if ( error ) return sq_throwerror( vm, error.message().c_str() );
			if ( argc >= 4 )
			{
				std::string expected;
				if ( !torrent_string( vm, 4, expected ) || expected.size() != 40
					|| !info->info_hashes().has_v1() )
					return sq_throwerror( vm, "Expected a hexadecimal v1 infohash" );
				const std::string digest = info->info_hashes().v1.to_string();
				const char *hex = "0123456789abcdef";
				for ( std::size_t i = 0; i < digest.size(); ++i )
				{
					const unsigned char byte = digest[i];
					const auto lower_hex = []( char c ) { return c >= 'A' && c <= 'F' ? c - 'A' + 'a' : c; };
					if ( lower_hex( expected[2 * i] ) != hex[byte >> 4]
						|| lower_hex( expected[2 * i + 1] ) != hex[byte & 15] )
						return sq_throwerror( vm, "Torrent v1 infohash does not match" );
				}
			}
			const lt::file_storage &storage = info->files();
			std::map<std::string, lt::file_index_t> members;
			lt::add_torrent_params params;
			params.ti = info;
			params.file_priorities.resize( storage.num_files(), lt::dont_download );
			for ( const lt::file_index_t index : storage.file_range() )
			{
				if ( storage.file_flags( index ) & lt::file_storage::flag_symlink )
					return sq_throwerror( vm, "Torrent symlinks are not supported" );
				if ( storage.pad_file_at( index ) || storage.file_size( index ) == 0 ) continue;
				const std::string member = std::filesystem::u8path( storage.file_path( index ) ).generic_u8string();
				if ( !FeUtil::safe_relative_path( member ) ) return sq_throwerror( vm, "Unsafe torrent member path" );
				if ( !members.emplace( member, index ).second )
					return sq_throwerror( vm, "Duplicate torrent member path" );
			}

			TorrentJob job;
			const SQInteger count = sq_getsize( vm, 3 );
			for ( SQInteger i = 0; i < count; ++i )
			{
				sq_pushinteger( vm, i );
				if ( SQ_FAILED( sq_get( vm, 3 ) ) ) return sq_throwerror( vm, "Could not read torrent member" );
				const SQChar *value = nullptr;
				if ( SQ_FAILED( sq_getstring( vm, -1, &value ) ) )
				{
					sq_pop( vm, 1 );
					return sq_throwerror( vm, "Torrent member paths must be strings" );
				}
				const std::string member( value, sq_getsize( vm, -1 ) );
				sq_pop( vm, 1 );
				const auto it = members.find( member );
				if ( it == members.end() ) return sq_throwerror( vm, "Selected torrent member was not found" );
				const lt::file_index_t index = it->second;
				if ( params.file_priorities[index] != lt::dont_download )
					return sq_throwerror( vm, "Selected torrent member was repeated" );
				params.file_priorities[index] = lt::default_priority;
				job.files.push_back( { static_cast<int>( index ), member, storage.file_size( index ) } );
			}

			m_torrents.open( !info->priv() );
			m_torrents.poll();
			const SQInteger id = m_torrents.next_id++;
			job.path = m_torrents.stage / std::to_string( id );
			params.save_path = job.path.u8string();
			params.flags &= ~( lt::torrent_flags::auto_managed | lt::torrent_flags::paused );
			params.flags |= lt::torrent_flags::duplicate_is_error;
			job.handle = m_torrents.session->add_torrent( params, error );
			if ( error ) return sq_throwerror( vm, error.message().c_str() );
			m_torrents.jobs.emplace( id, std::move( job ) );
			sq_pushinteger( vm, id );
			return 1;
		}
		catch ( const std::exception &e )
		{
			return sq_throwerror( vm, e.what() );
		}
	}

	SQInteger torrent_status( HSQUIRRELVM vm )
	{
		namespace lt = libtorrent;
		SQInteger id;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getinteger( vm, 2, &id ) ) )
			return sq_throwerror( vm, "torrent.status requires an id" );
		const auto it = m_torrents.jobs.find( id );
		if ( it == m_torrents.jobs.end() ) return sq_throwerror( vm, "Unknown torrent id" );
		try
		{
			m_torrents.poll();
			TorrentJob &job = it->second;
			const lt::torrent_status status = job.handle.status();
			const auto progress = job.handle.file_progress( lt::torrent_handle::piece_granularity );
			if ( !status.errc && !job.flushing && status.is_finished
				&& std::all_of( job.files.begin(), job.files.end(),
					[&progress]( const TorrentFile &file ) { return progress.at( file.index ) >= file.size; } ) )
			{
				job.flushing = true;
				// Wait for disk writes, without pausing the torrent and dropping its peers.
				job.handle.flush_cache();
			}
			Sqrat::Table result( vm );
			result.SetValue( "state", status.errc ? "error" : job.ready ? "ready" : "downloading" );
			result.SetValue( "download_rate", status.download_payload_rate );
			result.SetValue( "peers", status.num_peers );
			result.SetValue( "wanted_bytes", static_cast<SQInteger>( status.total_wanted ) );
			result.SetValue( "received_bytes", static_cast<SQInteger>( status.total_wanted_done ) );
			if ( status.errc ) result.SetValue( "error", status.errc.message().c_str() );
			Sqrat::Array files( vm );
			for ( const TorrentFile &file : job.files )
			{
				Sqrat::Table entry( vm );
				entry.SetValue( "member", file.member.c_str() );
				entry.SetValue( "size", static_cast<SQInteger>( file.size ) );
				entry.SetValue( "received", static_cast<SQInteger>( progress.at( file.index ) ) );
				if ( job.ready && !status.errc )
				{
					const auto published = job.published.find( file.index );
					const auto path = published == job.published.end()
						? job.path / std::filesystem::u8path( file.member ) : published->second;
					entry.SetValue( "staged_path", path.u8string().c_str() );
				}
				files.Append( entry );
			}
			result.Bind( "files", files );
			sq_pushobject( vm, result.GetObject() );
			return 1;
		}
		catch ( const std::exception &e )
		{
			return sq_throwerror( vm, e.what() );
		}
	}

	SQInteger torrent_close( HSQUIRRELVM vm )
	{
		SQInteger id;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getinteger( vm, 2, &id ) ) )
			return sq_throwerror( vm, "torrent.close requires an id" );
		const auto it = m_torrents.jobs.find( id );
		if ( it == m_torrents.jobs.end() ) return sq_throwerror( vm, "Unknown torrent id" );
		try
		{
			m_torrents.deleting.emplace( it->second.handle, it->second.path );
			m_torrents.session->remove_torrent( it->second.handle, libtorrent::session::delete_files );
			m_torrents.jobs.erase( it );
			return 0;
		}
		catch ( const std::exception &e )
		{
			return sq_throwerror( vm, e.what() );
		}
	}

	template <SQInteger ( Impl::*Callback )( HSQUIRRELVM )>
	void add_callback( Sqrat::Table &table, const char *name )
	{
		const HSQUIRRELVM vm = table.GetVM();
		sq_pushobject( vm, table.GetObject() );
		sq_pushstring( vm, name, -1 );
		sq_pushuserpointer( vm, this );
		sq_newclosure( vm, &invoke<Callback>, 1 );
		sq_newslot( vm, -3, SQFalse );
		sq_pop( vm, 1 );
	}

	template <SQInteger ( Impl::*Callback )( HSQUIRRELVM )>
	static SQInteger invoke( HSQUIRRELVM vm )
	{
		// Squirrel puts the closure's bound context after the script arguments.
		SQUserPointer context = nullptr;
		sq_getuserpointer( vm, -1, &context );
		sq_pop( vm, 1 );
		return ( static_cast<Impl *>( context )->*Callback )( vm );
	}

	void bind( Sqrat::Table &torrent )
	{
		add_callback<&Impl::torrent_start>( torrent, "start" );
		add_callback<&Impl::torrent_status>( torrent, "status" );
		add_callback<&Impl::torrent_close>( torrent, "close" );
#ifdef USE_LIBCURL
		add_callback<&Impl::torrent_fetch>( torrent, "fetch" );
		add_callback<&Impl::torrent_fetch_status>( torrent, "fetch_status" );
		add_callback<&Impl::torrent_fetch_close>( torrent, "fetch_close" );
#endif
		add_callback<&Impl::torrent_rom_exists>( torrent, "rom_exists" );
		add_callback<&Impl::torrent_publish>( torrent, "publish" );
	}
};

FeTorrent::FeTorrent( FeSettings &settings ) : m_impl( std::make_unique<Impl>( settings ) ) {}

FeTorrent::~FeTorrent() = default;

void FeTorrent::bind( Sqrat::Table &torrent )
{
	m_impl->bind( torrent );
}

void FeTorrent::tick()
{
	m_impl->tick();
}
