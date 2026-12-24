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
#include "fe_torrent_content.hpp"
#include "nowide/fstream.hpp"
#include "nowide/convert.hpp"
#include "zip.hpp"
#ifdef USE_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#endif

#include <sqrat.h>
#include <sqstdblob.h>
#ifdef USE_LIBCURL
#include "fe_net.hpp"
#endif

#include <libtorrent/alert_types.hpp>
#include <libtorrent/hasher.hpp>
#include <libtorrent/hex.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/bencode.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/settings_pack.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <future>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>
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

namespace
{
	// Only the worker runs tasks. Polling or dropping a packaged-task future
	// never joins the worker or waits for disk or network I/O.
	class TorrentWorker
	{
	private:
		std::mutex m_mutex;
		std::condition_variable m_wake;
		std::deque<std::packaged_task<void()>> m_tasks;
		bool m_stopping = false;
		std::thread m_thread;

		void run()
		{
			for ( ;; )
			{
				std::packaged_task<void()> task;
				{
					std::unique_lock<std::mutex> lock( m_mutex );
					m_wake.wait( lock, [this] { return m_stopping || !m_tasks.empty(); } );
					if ( m_stopping ) return;
					task = std::move( m_tasks.front() );
					m_tasks.pop_front();
				}
				task();
			}
		}

	public:
		TorrentWorker() = default;

		~TorrentWorker()
		{
			{
				std::lock_guard<std::mutex> lock( m_mutex );
				m_stopping = true;
			}
			m_wake.notify_one();
			if ( m_thread.joinable() ) m_thread.join();
		}

		template <typename Task>
		auto submit( Task task )
		{
			using Result = decltype( task() );
			std::packaged_task<Result()> request( std::move( task ) );
			auto result = request.get_future();
			{
				std::lock_guard<std::mutex> lock( m_mutex );
				if ( m_tasks.size() >= 64 ) throw std::runtime_error( "Torrent worker queue is full" );
				if ( !m_thread.joinable() ) m_thread = std::thread( &TorrentWorker::run, this );
				m_tasks.emplace_back( std::move( request ) );
			}
			m_wake.notify_one();
			return result;
		}
	};
}

struct FeTorrent::Impl
{
	std::function<bool( const std::string & )> m_confirm_install;

	Impl( FeSettings &settings, const std::filesystem::path &cache, std::function<bool( const std::string & )> confirm_install )
		: m_confirm_install( std::move( confirm_install ) ), m_settings( &settings ),
		  m_torrent_cache( cache ) {}

	Impl( const std::string &user_dir, const std::filesystem::path &cache, std::function<bool( const std::string & )> confirm_install )
		: m_confirm_install( std::move( confirm_install ) ), m_worker_user_dir( user_dir ),
		  m_torrent_cache( cache ) {}

	explicit Impl( const std::filesystem::path &cache ) : m_torrent_cache( cache ) {}

	~Impl()
	{
		for ( auto &entry : m_rom_scans ) entry.second.cancelled->store( true );
		for ( auto &entry : m_publish_cancellations ) entry.second->store( true );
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

	FeSettings *m_settings = nullptr;
	bool m_local = false;
	const std::string m_worker_user_dir;
	const std::filesystem::path m_torrent_cache;

	mutable std::optional<FeEmulatorInfo> m_worker_emulator;
	std::optional<FeEmulatorInfo> m_command_emulator;
	std::map<std::filesystem::path, FeTorrentContent::Probe> m_core_probes;
	std::shared_ptr<std::atomic_bool> m_publish_cancelled;

	const FeEmulatorInfo *find_emulator( const std::string &id ) const
	{
		if ( m_settings ) return m_settings->get_emulator( id );
		if ( !m_worker_user_dir.empty() )
		{
			if ( m_worker_emulator && m_worker_emulator->get_info( FeEmulatorInfo::Name ) == id )
				return &*m_worker_emulator;
			FeEmulatorInfo config( id );
			if ( !config.load_from_file( m_worker_user_dir + FE_EMULATOR_SUBDIR + id + FE_EMULATOR_FILE_EXTENSION ) )
				return nullptr;
			m_worker_emulator = std::move( config );
			return &*m_worker_emulator;
		}
		return m_command_emulator ? &*m_command_emulator : nullptr;
	}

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
		std::map<std::string, libtorrent::file_index_t> members;
		std::map<int, std::filesystem::path> published;
		std::set<int> ready_members;
		std::optional<int> focus;
		std::set<int> flushing_members;
		std::optional<std::size_t> flushing_selection;
		std::vector<libtorrent::download_priority_t> priorities;
		bool rolling = false;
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

		void open( bool needs_dht, const std::filesystem::path &cache )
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
				if ( cache.empty() ) throw std::runtime_error( "No profile cache for torrent staging" );
				const auto parent = cache.parent_path();
				std::filesystem::create_directory( parent );
				if ( !FeUtil::plain_directory( parent ) ) throw std::runtime_error( "Invalid profile cache directory" );
				std::filesystem::create_directory( cache );
				if ( !FeUtil::plain_directory( cache ) ) throw std::runtime_error( "Invalid torrent staging directory" );
				std::random_device random;
				for ( int i = 0; i < 16; ++i )
				{
					const std::filesystem::path candidate = cache / ( "session-" + std::to_string( random() ) );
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
			settings.set_int( lt::settings_pack::max_metadata_size, 64 * 1024 * 1024 );
			// Explicit flushes and successful deletions always post alerts. Disable
			// automatic storage flush alerts so they cannot acknowledge a later request.
			settings.set_int( lt::settings_pack::alert_mask,
				static_cast<int>( lt::alert_category::error | lt::alert_category::status ) );
			settings.set_bool( lt::settings_pack::enable_upnp, false );
			settings.set_bool( lt::settings_pack::enable_natpmp, false );
			settings.set_bool( lt::settings_pack::enable_lsd, false );
			// A rolling selection can briefly finish before its next files are
			// added. Do not disconnect idle seeds during that handoff.
			settings.set_bool( lt::settings_pack::close_redundant_connections, false );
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
					if ( !job.flushing_members.empty() )
					{
						job.ready_members.merge( job.flushing_members );
						job.flushing_members.clear();
					}
					else if ( job.flushing_selection )
					{
						job.ready = *job.flushing_selection == job.files.size();
						job.flushing_selection.reset();
					}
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

	static std::string magnet_metadata( const std::string &uri, const std::filesystem::path &cache,
		const std::atomic_bool &cancelled )
	{
		namespace lt = libtorrent;
		auto params = lt::parse_magnet_uri( uri );
		if ( !params.info_hashes.has_v1() ) throw std::runtime_error( "Expected a v1 magnet" );
		const auto file = cache / ( lt::aux::to_hex( params.info_hashes.v1.to_string() ) + ".torrent" );
		if ( FeUtil::plain_file( file ) && std::filesystem::file_size( file ) <= 64 * 1024 * 1024 )
		{
			nowide::ifstream in( file.u8string(), std::ios::binary );
			std::string bytes( std::filesystem::file_size( file ), '\0' );
			if ( in.read( bytes.data(), bytes.size() ) )
			{
				lt::error_code error;
				lt::torrent_info info( lt::span<const char>( bytes.data(), bytes.size() ), error, lt::from_span );
				if ( !error && info.info_hashes().v1 == params.info_hashes.v1 ) return bytes;
			}
		}
		Torrents metadata;
		metadata.open( true, cache );
		params.save_path = metadata.stage.u8string();
		params.flags &= ~( lt::torrent_flags::auto_managed | lt::torrent_flags::paused );
		// stop_when_ready would pause at metadata discovery. Keep every
		// payload file deselected, including files learned from the magnet.
		params.file_priorities.clear();
		params.flags |= lt::torrent_flags::upload_mode | lt::torrent_flags::default_dont_download;
		const auto handle = metadata.session->add_torrent( params );
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 45 );
		while ( !cancelled && std::chrono::steady_clock::now() < deadline )
		{
			if ( const auto info = handle.torrent_file() )
			{
				const auto section = info->info_section();
				lt::entry torrent;
				torrent["info"] = lt::entry::preformatted_type( section.begin(), section.end() );
				for ( const auto &tracker : params.trackers )
				{
					lt::entry tier;
					tier.list().emplace_back( tracker );
					torrent["announce-list"].list().push_back( std::move( tier ) );
				}
				std::string bytes;
				lt::bencode( std::back_inserter( bytes ), torrent );
				const auto temp = metadata.stage / "metadata.tmp";
				nowide::ofstream out( temp.u8string(), std::ios::binary );
				out.write( bytes.data(), bytes.size() );
				out.close();
				std::error_code error;
				if ( out ) std::filesystem::rename( temp, file, error );
				return bytes;
			}
			const auto status = handle.status( {} );
			if ( status.errc ) throw std::runtime_error( status.errc.message() );
			metadata.poll();
			std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
		}
		throw std::runtime_error( cancelled ? "Cancelled" : "Magnet metadata timed out" );
	}

	SQInteger torrent_fetch( HSQUIRRELVM vm )
	{
		const SQChar *url = nullptr;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getstring( vm, 2, &url ) )
			|| ( std::strncmp( url, "https://", 8 ) && std::strncmp( url, "http://", 7 )
				&& ( !m_local || std::strncmp( url, "magnet:?xt=urn:btih:", 20 ) ) )
			|| std::strlen( url ) != static_cast<std::size_t>( sq_getsize( vm, 2 ) ) )
			return sq_throwerror( vm, "Expected an HTTP URL or local Wizzard magnet" );

		reap_torrent_fetches();
		if ( m_torrent_fetches.size() >= 4 )
			return sq_throwerror( vm, "Too many pending metadata requests" );
		try
		{
			TorrentFetch fetch;
			fetch.pending = std::async( std::launch::async, [url = std::string( url ), cancelled = fetch.cancelled, cache = m_torrent_cache] {
				if ( url.compare( 0, 7, "magnet:" ) == 0 )
					return std::make_pair( true, magnet_metadata( url, cache, *cancelled ) );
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
		SQBool include_bytes = SQTrue;
		const SQInteger argc = sq_gettop( vm );
		if ( ( argc != 2 && argc != 3 ) || SQ_FAILED( sq_getinteger( vm, 2, &id ) )
			|| ( argc == 3 && SQ_FAILED( sq_getbool( vm, 3, &include_bytes ) ) ) )
			return sq_throwerror( vm, "torrent.fetch_status requires an id and optional include-bytes flag" );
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
		if ( fetch.result && ( include_bytes || !fetch.result->first ) )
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

	static bool rom_exists( const FeEmulatorInfo &emu, const std::string &name )
	{
		for ( const std::string &path : emu.get_paths() )
		{
			const auto base = FeUtil::emulator_rom_root( emu, path, name ) / std::filesystem::u8path( name );
			if ( name.compare( 0, 5, "MAME/" ) == 0 && name.size() > 4 && name.compare( name.size() - 4, 4, ".chd" ) == 0 )
			{
				if ( FeUtil::plain_file( base ) ) return true;
				continue;
			}
			for ( const std::string &extension : emu.get_extensions() )
			{
				if ( extension == FE_DIR_TOKEN && name.compare( 0, 5, "MAME/" ) == 0 ) continue;
				const bool available = extension == FE_DIR_TOKEN ? directory_exists( base.u8string() )
					: file_exists( base.u8string() + extension );
				if ( available ) return true;
			}
		}
		return false;
	}

	// A CHD's internal digest doesn't change if compressed hunks are damaged.
	// Hash the actual file, sharing unchanged results between scans this session.
	static std::string chd_file_hash( const std::filesystem::path &path, const std::atomic_bool &cancel,
		bool reuse = false )
	{
		namespace fs = std::filesystem;
		struct Result
		{
			fs::file_time_type modified;
			std::uintmax_t size;
			std::string hash;
		};
		static std::mutex mutex;
		static std::map<fs::path, Result> cache;
		const auto modified = fs::last_write_time( path );
		const auto size = fs::file_size( path );
		if ( reuse )
		{
			std::lock_guard<std::mutex> lock( mutex );
			const auto it = cache.find( path );
			if ( it != cache.end() && it->second.modified == modified && it->second.size == size )
				return it->second.hash;
		}
		nowide::ifstream in( path.u8string(), std::ios::binary );
		libtorrent::hasher digest;
		char buffer[65536];
		std::uintmax_t read = 0;
		while ( in )
		{
			if ( cancel ) throw std::runtime_error( "Cancelled" );
			in.read( buffer, sizeof( buffer ) );
			read += in.gcount();
			if ( in.gcount() ) digest.update( buffer, static_cast<int>( in.gcount() ) );
		}
		if ( !in.eof() || in.bad() || read != size || fs::last_write_time( path ) != modified || fs::file_size( path ) != size )
			throw std::runtime_error( "Could not verify CHD: " + path.u8string() );
		const auto hash = libtorrent::aux::to_hex( digest.final().to_string() );
		if ( reuse )
		{
			std::lock_guard<std::mutex> lock( mutex );
			cache[path] = { modified, size, hash };
		}
		return hash;
	}

	using RomPresence = std::variant<bool, std::string>;
	struct RomScan
	{
		std::shared_ptr<std::atomic<bool>> cancelled = std::make_shared<std::atomic<bool>>( false );
		std::future<std::vector<RomPresence>> result;
	};

	std::map<SQInteger, RomScan> m_rom_scans;
	SQInteger m_next_rom_scan = 1;
	TorrentWorker m_rom_scan_worker;

	SQInteger torrent_rom_scan( HSQUIRRELVM vm )
	{
		std::string emulator;
		SQBool hash_disks = SQFalse, hash_zips = SQFalse;
		const auto argc = sq_gettop( vm );
		if ( argc < 3 || argc > 5 || ( argc >= 4 && ( !m_local || SQ_FAILED( sq_getbool( vm, 4, &hash_disks ) ) ) )
			|| ( argc == 5 && SQ_FAILED( sq_getbool( vm, 5, &hash_zips ) ) )
			|| !torrent_string( vm, 2, emulator ) || !torrent_emulator_id( emulator )
			|| sq_gettype( vm, 3 ) != OT_ARRAY )
			return sq_throwerror( vm, "torrent.rom_scan requires an emulator and relative ROM names" );
		const SQInteger count = sq_getsize( vm, 3 );
		if ( count < 1 || count > 256 || m_rom_scans.size() >= 8 )
			return sq_throwerror( vm, "Expected 1 to 256 ROM names and fewer than eight active scans" );
		try
		{
			std::vector<std::string> names;
			names.reserve( count );
			for ( SQInteger i = 0; i < count; ++i )
			{
				sq_pushinteger( vm, i );
				if ( SQ_FAILED( sq_get( vm, 3 ) ) ) return sq_throwerror( vm, "Could not read ROM name" );
				std::string name;
				const bool valid = torrent_string( vm, -1, name ) && FeUtil::safe_relative_path( name );
				sq_pop( vm, 1 );
				if ( !valid ) return sq_throwerror( vm, "Expected a relative ROM name" );
				names.push_back( std::move( name ) );
			}
			const FeEmulatorInfo *emu = find_emulator( emulator );
			if ( !emu ) return sq_throwerror( vm, "Emulator is not configured" );
			RomScan scan;
			scan.result = m_rom_scan_worker.submit( [emulator = *emu, names = std::move( names ), cancelled = scan.cancelled, hash_disks, hash_zips] {
				std::vector<RomPresence> found;
				found.reserve( names.size() );
				for ( const std::string &name : names )
				{
					if ( cancelled->load() ) break;
					const bool disk = name.size() > 4 && name.compare( name.size() - 4, 4, ".chd" ) == 0;
					if ( name.compare( 0, 5, "MAME/" ) == 0 && ( disk ? hash_disks : hash_zips ) )
					{
						found.emplace_back( false );
						for ( const auto &path : emulator.get_paths() )
						{
							const auto file = FeUtil::emulator_rom_root( emulator, path, name ) / std::filesystem::u8path( disk ? name : name + ".zip" );
							if ( !FeUtil::plain_file( file ) ) continue;
							if ( disk ) found.back() = chd_file_hash( file, *cancelled, true );
							else
							{
#ifdef USE_LIBARCHIVE
								std::set<std::string> missing;
								found.back() = FeTorrent::check_zip( file.u8string(), missing, *cancelled );
#else
								throw std::runtime_error( "ZIP verification requires libarchive" );
#endif
							}
							break;
						}
					}
					else found.emplace_back( rom_exists( emulator, name ) );
				}
				return found;
			} );
			const SQInteger id = m_next_rom_scan++;
			m_rom_scans.emplace( id, std::move( scan ) );
			sq_pushinteger( vm, id );
			return 1;
		}
		catch ( const std::exception &e )
		{
			return sq_throwerror( vm, e.what() );
		}
	}

	SQInteger torrent_rom_scan_take( HSQUIRRELVM vm )
	{
		SQInteger id;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getinteger( vm, 2, &id ) ) )
			return sq_throwerror( vm, "torrent.rom_scan_take requires a scan id" );
		const auto it = m_rom_scans.find( id );
		if ( it == m_rom_scans.end() ) return sq_throwerror( vm, "Unknown ROM scan id" );
		if ( it->second.result.wait_for( std::chrono::seconds( 0 ) ) != std::future_status::ready )
		{
			sq_pushnull( vm );
			return 1;
		}
		auto result = std::move( it->second.result );
		m_rom_scans.erase( it );
		try
		{
			const auto found = result.get();
			sq_newarray( vm, 0 );
			for ( const auto &available : found )
			{
				if ( const auto *hash = std::get_if<std::string>( &available ) )
					sq_pushstring( vm, hash->c_str(), -1 );
				else sq_pushbool( vm, std::get<bool>( available ) );
				sq_arrayappend( vm, -2 );
			}
			return 1;
		}
		catch ( const std::exception &e )
		{
			return sq_throwerror( vm, e.what() );
		}
	}

	SQInteger torrent_rom_scan_close( HSQUIRRELVM vm )
	{
		SQInteger id;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getinteger( vm, 2, &id ) ) )
			return sq_throwerror( vm, "torrent.rom_scan_close requires a scan id" );
		const auto it = m_rom_scans.find( id );
		if ( it != m_rom_scans.end() )
		{
			it->second.cancelled->store( true );
			m_rom_scans.erase( it );
		}
		return 0;
	}

	SQInteger torrent_rom_exists( HSQUIRRELVM vm )
	{
		std::string emulator, name;
		if ( sq_gettop( vm ) != 3 || !torrent_string( vm, 2, emulator ) || !torrent_emulator_id( emulator )
			|| !torrent_string( vm, 3, name ) || !FeUtil::safe_relative_path( name ) )
			return sq_throwerror( vm, "torrent.rom_exists requires an emulator and relative ROM name" );
		try
		{
			const FeEmulatorInfo *emu = find_emulator( emulator );
			if ( !emu ) return sq_throwerror( vm, "Emulator is not configured" );
			sq_pushbool( vm, rom_exists( *emu, name ) );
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

	std::filesystem::path torrent_rom_destination( const std::string &emulator,
		const std::string &name, const std::string &extension, bool create ) const
	{
		const FeEmulatorInfo *emu = find_emulator( emulator );
		if ( !emu || emu->get_paths().empty() || emu->get_paths().front().empty()
			|| emu->get_paths().front().find( "[name]" ) != std::string::npos )
			throw std::runtime_error( "Torrent publishing requires a fixed ROM folder" );
		return torrent_rom_destination( { FeUtil::emulator_rom_root( *emu, emu->get_paths().front(), name ),
			emu->get_extensions() }, name, extension, create );
	}

	// Stage on the target filesystem and publish atomically without replacement.
	struct PublishFile
	{
		std::filesystem::path dir, file;

		explicit PublishFile( const std::filesystem::path &destination )
		{
			std::random_device random;
			for ( int attempt = 0; attempt < 16; ++attempt )
			{
				dir = destination.parent_path() / ( ".attractplus-download-" + std::to_string( random() ) );
				file = dir / "payload";
				if ( std::filesystem::create_directory( dir ) ) return;
			}
			throw std::runtime_error( "Could not create temporary download file" );
		}

		~PublishFile()
		{
			std::error_code error;
			std::filesystem::remove( file, error );
			std::filesystem::remove( dir, error );
		}

		void commit( const std::filesystem::path &destination ) const
		{
#ifdef _WIN32
			if ( !MoveFileExW( file.c_str(), destination.c_str(), 0 ) )
				throw std::system_error( GetLastError(), std::system_category(), "Could not publish without replacing the destination" );
#else
#ifdef __APPLE__
			if ( renamex_np( file.c_str(), destination.c_str(), RENAME_EXCL ) == 0 ) return;
			if ( errno != ENOTSUP && errno != EINVAL )
				throw std::system_error( errno, std::generic_category(), "Could not publish without replacing the destination" );
#elif defined( __linux__ ) && defined( SYS_renameat2 )
			constexpr unsigned rename_noreplace = 1; // Linux RENAME_NOREPLACE.
			if ( syscall( SYS_renameat2, AT_FDCWD, file.c_str(), AT_FDCWD, destination.c_str(), rename_noreplace ) == 0 ) return;
			if ( errno != ENOSYS && errno != EOPNOTSUPP && errno != EINVAL )
				throw std::system_error( errno, std::generic_category(), "Could not publish without replacing the destination" );
#endif
			std::filesystem::create_hard_link( file, destination );
#endif
		}
	};

	static std::string torrent_status_error( const TorrentJob &job, const libtorrent::torrent_status &status )
	{
		std::string message = status.errc.message();
		const auto info = job.handle.torrent_file();
		if ( info && status.error_file >= libtorrent::file_index_t( 0 ) && status.error_file < info->files().end_file() )
			message += " (" + info->files().file_path( status.error_file ) + ")";
		return message;
	}


#ifdef USE_LIBARCHIVE
	std::filesystem::path publish_archive_content( const std::filesystem::path &source,
		const std::string &emulator, const std::string &name, const FeTorrentContent::Core &core )
	{
		namespace fs = std::filesystem;
		using namespace FeTorrentContent;
		constexpr std::uintmax_t max_content = 64ULL * 1024 * 1024 * 1024;
		const auto check = [this] {
			if ( m_publish_cancelled && m_publish_cancelled->load() ) throw std::runtime_error( "Download cancelled" );
		};
		if ( !core.block_extract && !core.extensions.count( ".cue" ) ) return {};
		check();
		const auto entries = members( source );
		std::vector<Member> cue, supported;
		for ( const auto &entry : entries )
		{
			const std::string ext = fs::u8path( entry.first ).extension().u8string();
			if ( ext == ".cue" ) cue.push_back( entry.second );
			if ( core.extensions.count( ext ) && ext != ".m3u" && ext != ".cue" )
				supported.push_back( entry.second );
		}

		const auto extract = [&]( const Member &member, const fs::path &target ) {
			nowide::ofstream output( target.u8string(), std::ios::binary );
			if ( !output ) throw std::runtime_error( "Could not create extracted content" );
			stream_member( source, member, max_content, [&]( const char *bytes, std::size_t length ) {
				output.write( bytes, length );
				if ( !output ) throw std::runtime_error( "Could not write extracted content" );
			}, check );
			output.close();
			if ( !output ) throw std::runtime_error( "Could not finish extracted content" );
		};

		if ( cue.empty() || !core.extensions.count( ".cue" ) )
		{
			if ( !core.block_extract && cue.empty() ) return {};
			// An unsupported cue cannot be replaced with one of its raw tracks.
			if ( !cue.empty() )
				supported.erase( std::remove_if( supported.begin(), supported.end(), []( const Member &entry ) {
					const auto ext = fs::u8path( lower( entry.name ) ).extension().u8string();
					return ext != ".chd" && ext != ".iso";
				} ), supported.end() );
			if ( supported.size() != 1 ) throw std::runtime_error( "ZIP does not contain one unambiguous file supported by the selected core" );
			const auto &member = supported.front();
			const auto ext = fs::u8path( lower( member.name ) ).extension().u8string();
			const auto destination = fs::path( FeUtil::extended_path( torrent_rom_destination( emulator, name, ext, true ) ) );
			const PublishFile temp( destination );
			extract( member, temp.file );
			check();
			temp.commit( destination );
			return destination;
		}

		if ( cue.size() != 1 ) throw std::runtime_error( "ZIP contains multiple disc cue sheets" );
		const auto destination = FeUtil::extended_path( torrent_rom_destination( emulator, name, ".cue", true ) );
		const auto stem = destination.stem().u8string();
		std::string text;
		stream_member( source, cue.front(), 256 * 1024, [&]( const char *bytes, std::size_t length ) {
			text.append( bytes, length );
		}, check );
		if ( text.compare( 0, 3, "\xef\xbb\xbf" ) == 0 ) text.erase( 0, 3 );
		if ( text.find( '\0' ) != std::string::npos ) throw std::runtime_error( "Invalid disc cue sheet" );
		std::istringstream lines( text );
		std::string line, rewritten;
		std::map<std::string, std::string> refs;
		std::vector<std::pair<Member, fs::path>> tracks;
		std::uintmax_t total = 0;
		while ( std::getline( lines, line ) )
		{
			if ( !line.empty() && line.back() == '\r' ) line.pop_back();
			const auto start = line.find_first_not_of( " \t" );
			if ( start != std::string::npos )
			{
				const auto end = line.find_first_of( " \t", start );
				const auto directive = lower( line.substr( start, end - start ) );
				if ( directive == "cdtextfile" ) throw std::runtime_error( "External CD-TEXT files are not supported" );
				if ( directive == "file" )
				{
					const auto first = line.find_first_not_of( " \t", end );
					if ( first == std::string::npos ) throw std::runtime_error( "Missing cue track name" );
					const bool quoted = line[first] == '"';
					const auto last = quoted ? line.find( '"', first + 1 ) : line.find_first_of( " \t", first );
					if ( last == std::string::npos ) throw std::runtime_error( "Invalid cue track name" );
					std::string ref = line.substr( first + quoted, last - first - quoted );
					std::replace( ref.begin(), ref.end(), '\\', '/' );
					if ( !FeUtil::safe_relative_path( ref ) ) throw std::runtime_error( "Unsafe cue track path" );
					const auto base = fs::u8path( cue.front().name ).parent_path();
					const auto key = lower( ( base / fs::u8path( ref ) ).generic_u8string() );
					const auto match = entries.find( key );
					if ( match == entries.end() ) throw std::runtime_error( "Missing cue track: " + ref );
					const auto type_start = line.find_first_not_of( " \t", last + quoted );
					if ( type_start == std::string::npos ) throw std::runtime_error( "Missing cue track type" );
					const auto type_end = line.find_last_not_of( " \t" );
					const auto type = lower( line.substr( type_start, type_end - type_start + 1 ) );
					if ( type != "binary" && type != "motorola" && type != "wave" && type != "mp3" && type != "aiff" )
						throw std::runtime_error( "Unsupported cue track type" );
					auto target = refs.find( key );
					if ( target == refs.end() )
					{
						const auto ext = fs::u8path( key ).extension().u8string();
						if ( ext != ".bin" && ext != ".img" && ext != ".iso" && ext != ".wav" && ext != ".mp3" && ext != ".aiff" )
							throw std::runtime_error( "Unsupported cue track extension" );
						if ( tracks.size() >= 99 || match->second.size > max_content - total )
							throw std::runtime_error( "Disc set exceeds extraction limits" );
						total += match->second.size;
						const std::string leaf = stem + ".track-" + std::to_string( tracks.size() + 1 ) + ext;
						target = refs.emplace( key, leaf ).first;
						tracks.emplace_back( match->second, destination.parent_path() / fs::u8path( leaf ) );
					}
					line = "FILE \"" + target->second + "\" " + line.substr( type_start, type_end - type_start + 1 );
				}
			}
			rewritten += line + "\n";
		}
		if ( tracks.empty() ) throw std::runtime_error( "Cue sheet has no tracks" );
		auto sbi = fs::u8path( cue.front().name );
		sbi.replace_extension( ".sbi" );
		const auto patch = entries.find( lower( sbi.generic_u8string() ) );
		if ( patch != entries.end() )
		{
			if ( patch->second.size > 1024 * 1024 ) throw std::runtime_error( "Invalid disc subchannel patch" );
			tracks.emplace_back( patch->second, destination.parent_path() / fs::u8path( stem + ".sbi" ) );
		}
		const PublishFile temp( destination );
		std::vector<std::unique_ptr<PublishFile>> staged;
		for ( const auto &track : tracks )
		{
			staged.emplace_back( std::make_unique<PublishFile>( track.second ) );
			extract( track.first, staged.back()->file );
		}
		nowide::ofstream output( temp.file.u8string(), std::ios::binary );
		output << rewritten;
		output.close();
		if ( !output ) throw std::runtime_error( "Could not write the disc cue sheet" );
		check();
		std::size_t committed = 0;
		try
		{
			for ( ; committed < staged.size(); ++committed ) staged[committed]->commit( tracks[committed].second );
			temp.commit( destination );
		}
		catch ( ... )
		{
			// Until the cue is committed, none of its tracks is a launch target.
			std::error_code error;
			while ( committed ) fs::remove( tracks[--committed].second, error );
			throw;
		}
		return destination;
	}
#endif

	SQInteger torrent_publish( HSQUIRRELVM vm )
	{
		namespace fs = std::filesystem;
		SQInteger id;
		std::string member, emulator, name, extension, expected, previous;
		const bool replace = sq_gettop( vm ) == 8;
		const bool verify = replace || sq_gettop( vm ) == 7;
		if ( ( !verify && sq_gettop( vm ) != 6 ) || SQ_FAILED( sq_getinteger( vm, 2, &id ) )
			|| !torrent_string( vm, 3, member )
			|| !torrent_string( vm, 4, emulator ) || !torrent_emulator_id( emulator )
			|| !torrent_string( vm, 5, name ) || !FeUtil::safe_relative_path( name )
			|| !torrent_string( vm, 6, extension ) || extension.size() < 2 || extension.front() != '.'
			|| extension.find( '/' ) != std::string::npos || !FeUtil::safe_relative_path( extension ) )
			return sq_throwerror( vm, "torrent.publish requires a job, member, emulator, ROM name and extension" );
		const bool disk = extension == ".chd" && name.compare( 0, 5, "MAME/" ) == 0
			&& name.size() > 4 && name.compare( name.size() - 4, 4, extension ) == 0;
		if ( disk && !verify ) return sq_throwerror( vm, "Missing CHD digest" );
		std::string file_hash;
		if ( disk && sq_gettype( vm, 7 ) == OT_ARRAY )
		{
			if ( sq_getsize( vm, 7 ) != 2 ) return sq_throwerror( vm, "Expected CHD and file SHA-1 values" );
			for ( int i = 0; i < 2; ++i )
			{
				sq_pushinteger( vm, i );
				if ( SQ_FAILED( sq_get( vm, 7 ) ) || sq_getsize( vm, -1 ) != 40
					|| !torrent_string( vm, -1, i ? file_hash : expected ) )
					return sq_throwerror( vm, "Invalid CHD digest" );
				sq_pop( vm, 1 );
			}
		}
		else if ( verify && ( ( extension != ".zip" && !disk ) || !torrent_string( vm, 7, expected ) || expected.size() != ( disk ? 40 : 64 ) ) )
			return sq_throwerror( vm, "Invalid ROM archive member hash" );
		if ( replace && ( !m_publish_cancelled || !torrent_string( vm, 8, previous ) || previous.size() != expected.size()
			|| previous == expected || name.compare( 0, 5, "MAME/" ) != 0 ) )
			return sq_throwerror( vm, "Invalid MAME archive update" );
		try
		{
			const auto it = m_torrents.jobs.find( id );
			if ( it == m_torrents.jobs.end() ) return sq_throwerror( vm, "Torrent job no longer exists" );
			TorrentJob &job = it->second;
			const auto status = job.handle.status( {} );
			if ( status.errc ) return sq_throwerror( vm, torrent_status_error( job, status ).c_str() );
			const auto file = std::find_if( job.files.begin(), job.files.end(),
				[&member]( const TorrentFile &entry ) { return entry.member == member; } );
			if ( file == job.files.end() ) return sq_throwerror( vm, "Torrent member was not selected" );
			if ( !job.ready && !job.ready_members.count( file->index ) )
				return sq_throwerror( vm, "Torrent member is not ready" );

			const auto published = job.published.find( file->index );
			if ( disk ) name.resize( name.size() - 4 );
			if ( published != job.published.end() )
			{
				const auto expected = torrent_rom_destination( emulator, name, extension, false );
				if ( published->second == expected && FeUtil::plain_file( expected ) ) return 0;
				// Merged and split releases can share a verified disk in one batch.
				if ( !disk ) return sq_throwerror( vm, "This torrent member has already been installed" );
			}
			const fs::path source = FeUtil::extended_path( job.path / fs::u8path( file->member ) );
			if ( !FeUtil::plain_file( source ) || fs::file_size( source ) != static_cast<std::uintmax_t>( file->size ) )
				throw std::runtime_error( "Staged torrent file is missing or incomplete: " + name );

			if ( m_publish_cancelled && m_publish_cancelled->load() ) throw std::runtime_error( "Download cancelled" );
			if ( verify )
			{
#ifdef USE_LIBARCHIVE
				std::set<std::string> missing;
				const std::atomic<bool> cancel{ false };
				if ( disk ) FeTorrent::check_chd( source.u8string(), missing, expected );
				else FeTorrent::check_zip( source.u8string(), missing, m_publish_cancelled ? *m_publish_cancelled : cancel, expected );
#else
				throw std::runtime_error( "ZIP verification requires libarchive" );
#endif
			}
			if ( m_command_emulator && FeTorrentContent::lower( extension ) == ".zip" )
			{
				const auto core_path = FeTorrentContent::core_path( *m_command_emulator );
				if ( !core_path.empty() )
				{
					const auto &core = FeTorrentContent::probe( core_path, m_core_probes );
					if ( !core.extensions.count( ".zip" ) )
					{
#ifdef USE_LIBARCHIVE
						const auto extracted = publish_archive_content( source, emulator, name, core );
						if ( !extracted.empty() )
						{
							job.published.emplace( file->index, extracted );
							return 0;
						}
#else
						if ( core.block_extract ) throw std::runtime_error( "This build cannot extract content for the selected core" );
#endif
					}
				}
			}
			const fs::path destination = torrent_rom_destination( emulator, name, extension, true );
			const PublishFile temp( destination );
			std::error_code link_error;
			fs::create_hard_link( source, temp.file, link_error );
			if ( link_error ) fs::copy_file( source, temp.file );
			if ( !file_hash.empty() )
			{
				const std::atomic_bool cancel{ false };
				if ( chd_file_hash( temp.file, m_publish_cancelled ? *m_publish_cancelled : cancel ) != file_hash )
					throw std::runtime_error( "CHD file checksum mismatch" );
			}
			if ( m_publish_cancelled && *m_publish_cancelled ) throw std::runtime_error( "Download cancelled" );
			if ( replace )
			{
#ifdef USE_LIBARCHIVE
				// Only replace the outdated file inspected before this download.
				if ( !FeUtil::plain_file( destination ) ) throw std::runtime_error( "MAME archive changed during download" );
				std::set<std::string> missing;
				if ( !file_hash.empty() )
				{
					if ( chd_file_hash( destination, *m_publish_cancelled ) != previous )
						throw std::runtime_error( "CHD changed during download" );
				}
				else if ( disk ) FeTorrent::check_chd( destination.u8string(), missing, previous );
				else FeTorrent::check_zip( destination.u8string(), missing, *m_publish_cancelled, previous );
				if ( m_publish_cancelled->load() ) throw std::runtime_error( "Download cancelled" );
				fs::rename( temp.file, destination );
#else
				throw std::runtime_error( "ZIP verification requires libarchive" );
#endif
			}
			else temp.commit( destination );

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

	// Publish an ordered playlist of existing ROMs in the emulator's configured store.
	SQInteger publish_playlist( HSQUIRRELVM vm )
	{
		namespace fs = std::filesystem;
		std::string emulator, name;
		if ( sq_gettop( vm ) != 4 || !torrent_string( vm, 2, emulator ) || !torrent_emulator_id( emulator )
			|| !torrent_string( vm, 3, name ) || !FeUtil::safe_relative_path( name ) || sq_gettype( vm, 4 ) != OT_ARRAY )
			return sq_throwerror( vm, "publish_playlist requires an emulator, relative ROM name and ordered disk names" );
		const SQInteger count = sq_getsize( vm, 4 );
		if ( count < 2 || count > 64 ) return sq_throwerror( vm, "Expected 2 to 64 playlist disks" );
		try
		{
			const auto *emu = find_emulator( emulator );
			if ( !emu ) throw std::runtime_error( "Emulator is not configured" );
			const auto &extensions = emu->get_extensions();
			if ( std::find( extensions.begin(), extensions.end(), ".m3u" ) == extensions.end() )
				throw std::runtime_error( "Enable .m3u in this emulator's ROM extensions" );
			std::vector<fs::path> disks;
			for ( SQInteger i = 0; i < count; ++i )
			{
				std::string disk;
				sq_pushinteger( vm, i );
				if ( SQ_FAILED( sq_get( vm, 4 ) ) || !torrent_string( vm, -1, disk ) || !FeUtil::safe_relative_path( disk )
					|| lowercase( disk ) == lowercase( name ) )
					return sq_throwerror( vm, "Invalid playlist disk name" );
				sq_pop( vm, 1 );

				fs::path image;
				for ( const auto &rompath : emu->get_paths() )
				{
					const auto root = FeUtil::emulator_rom_root( *emu, rompath, disk );
					for ( const auto &ext : extensions )
					{
						if ( ext.empty() || ext == FE_DIR_TOKEN || lowercase( ext ) == ".m3u" ) continue;
						const auto relative = disk + ext;
						if ( !FeUtil::safe_relative_path( relative ) ) continue;
						const auto file = FeUtil::extended_path( root / fs::u8path( relative ) );
						if ( !FeUtil::plain_file( file ) ) continue;
						const auto canonical = fs::canonical( file );
						const auto within = canonical.lexically_relative( fs::canonical( FeUtil::extended_path( root ) ) );
						if ( within.empty() || !FeUtil::safe_relative_path( within.generic_u8string() ) ) continue;
						image = canonical;
						break;
					}
					if ( !image.empty() ) break;
				}
				if ( image.empty() ) throw std::runtime_error( "Missing playlist disk: " + disk );
				if ( std::find( disks.begin(), disks.end(), image ) != disks.end() )
					throw std::runtime_error( "A disk occurs twice in the playlist: " + disk );
				disks.push_back( std::move( image ) );
			}

			const fs::path destination = torrent_rom_destination( emulator, name, ".m3u", true );
			const fs::path parent = fs::canonical( FeUtil::extended_path( destination.parent_path() ) );
			std::string contents;
			for ( const auto &image : disks )
			{
				const auto relative = image.lexically_relative( parent );
				std::string line = !relative.empty() && FeUtil::safe_relative_path( relative.generic_u8string() )
					? relative.generic_u8string() : image.generic_u8string();
#ifdef _WIN32
				if ( line.compare( 0, 8, "//?/UNC/" ) == 0 ) line.replace( 0, 8, "//" );
				else if ( line.compare( 0, 4, "//?/" ) == 0 ) line.erase( 0, 4 );
#endif
				if ( line.find_first_of( "#|\r\n" ) != std::string::npos || line.front() == ' ' || line.back() == ' ' )
					throw std::runtime_error( "Disk path cannot be represented in an M3U playlist: " + line );
				contents += line + '\n';
			}
			const auto target = FeUtil::extended_path( destination );
			for ( const auto &ext : extensions )
			{
				if ( ext == ".m3u" ) continue;
				const auto other = destination.stem().u8string() + ( ext == FE_DIR_TOKEN ? "" : ext );
				if ( other.find( '/' ) == std::string::npos && FeUtil::safe_relative_path( other )
					&& fs::exists( parent / fs::u8path( other ) ) )
					throw std::runtime_error( "Another ROM uses the playlist's name: " + name );
			}
			if ( FeUtil::plain_file( target ) )
			{
				nowide::ifstream input( target.u8string(), std::ios::binary );
				std::string existing( contents.size() + 1, '\0' );
				input.read( existing.data(), existing.size() );
				existing.resize( input.gcount() );
				if ( input.eof() && !input.bad() && existing == contents ) return 0;
				throw std::runtime_error( "A different playlist already exists: " + destination.u8string() );
			}
			const PublishFile temp( target );
			nowide::ofstream output( temp.file.u8string(), std::ios::binary );
			output << contents;
			output.close();
			if ( !output ) throw std::runtime_error( "Could not write playlist: " + destination.u8string() );
			temp.commit( target );
			return 0;
		}
		catch ( const std::exception &error )
		{
			return sq_throwerror( vm, error.what() );
		}
	}

	// Expose only ZIPs selected and verified by this Wizzard's torrent job.
	static constexpr std::uintmax_t zip_limit = 8 * 1024 * 1024;

	std::string staged_zip( SQInteger id, const std::string &member )
	{
		namespace fs = std::filesystem;
		const auto it = m_torrents.jobs.find( id );
		if ( it == m_torrents.jobs.end() || !it->second.ready || it->second.handle.status().errc )
			throw std::runtime_error( "Torrent job is not ready" );
		const TorrentJob &job = it->second;
		const auto file = std::find_if( job.files.begin(), job.files.end(),
			[&member]( const TorrentFile &entry ) { return entry.member == member; } );
		if ( file == job.files.end() || job.published.count( file->index ) )
			throw std::runtime_error( "ZIP is not a staged torrent member" );
		const auto relative = fs::u8path( file->member );
		if ( relative.extension() != ".zip" || file->size <= 0 ||
			static_cast<std::uintmax_t>( file->size ) > zip_limit )
			throw std::runtime_error( "Expected a staged ZIP of at most 8 MiB" );
		const auto path = FeUtil::extended_path( job.path / relative );
		if ( !FeUtil::plain_file( path ) || fs::file_size( path ) != static_cast<std::uintmax_t>( file->size ) )
			throw std::runtime_error( "Staged ZIP is missing or incomplete" );
		return path.u8string();
	}

	SQInteger torrent_zip_get_dir( HSQUIRRELVM vm )
	{
		SQInteger id;
		std::string member;
		if ( sq_gettop( vm ) != 3 || SQ_FAILED( sq_getinteger( vm, 2, &id ) ) || !torrent_string( vm, 3, member ) )
			return sq_throwerror( vm, "zip_get_dir requires a torrent job and staged ZIP member" );
		try
		{
			std::vector<std::string> entries;
			if ( !fe_zip_get_dir( staged_zip( id, member ).c_str(), entries ) )
				return sq_throwerror( vm, "Could not list staged ZIP" );
			Sqrat::Array result( vm );
			for ( const auto &entry : entries )
				result.Append( entry );
			sq_pushobject( vm, result.GetObject() );
			return 1;
		}
		catch ( const std::exception &error )
		{
			return sq_throwerror( vm, error.what() );
		}
	}

	SQInteger torrent_zip_extract_file( HSQUIRRELVM vm )
	{
		SQInteger id;
		std::string member, entry;
		if ( sq_gettop( vm ) != 4 || SQ_FAILED( sq_getinteger( vm, 2, &id ) )
			|| !torrent_string( vm, 3, member ) || !torrent_string( vm, 4, entry ) || entry.empty() )
			return sq_throwerror( vm, "zip_extract_file requires a torrent job, staged ZIP member, and entry name" );
		try
		{
			std::vector<char> bytes;
			if ( !fe_zip_open_to_buff( staged_zip( id, member ).c_str(), entry.c_str(), bytes, zip_limit ) )
				return sq_throwerror( vm, "Could not extract staged ZIP entry (8 MiB limit)" );
			auto *blob = sqstd_createblob( vm, static_cast<SQInteger>( bytes.size() ) );
			if ( !bytes.empty() ) std::memcpy( blob, bytes.data(), bytes.size() );
			return 1;
		}
		catch ( const std::exception &error )
		{
			return sq_throwerror( vm, error.what() );
		}
	}

	static bool matches_sha1( const std::vector<char> &bytes, const std::string &sha1 )
	{
		return libtorrent::aux::to_hex( libtorrent::hasher( bytes.data(), static_cast<int>( bytes.size() ) ).final().to_string() ) == sha1;
	}

	static std::filesystem::path firmware_parent( const std::filesystem::path &root,
		const std::filesystem::path &subdir, bool create )
	{
		namespace fs = std::filesystem;
		auto parent = root;
		for ( const auto &part : subdir )
		{
			parent /= part;
			const auto path = FeUtil::extended_path( parent );
			std::error_code error;
			const auto status = fs::symlink_status( path, error );
			if ( status.type() == fs::file_type::not_found
				&& ( !error || error == std::errc::no_such_file_or_directory ) )
			{
				if ( !create ) continue;
				fs::create_directory( path );
			}
			if ( !FeUtil::plain_directory( path ) ) throw std::runtime_error( "Invalid firmware subdirectory" );
		}
		return parent;
	}

	// With no job, check the destination. With a job, offer to install an exact match.
	SQInteger firmware( HSQUIRRELVM vm )
	{
		namespace fs = std::filesystem;
		const auto argc = sq_gettop( vm );
		SQInteger size, id = 0;
		std::string folder, name, sha1, member;
		if ( ( argc != 5 && argc != 7 )
			|| !torrent_string( vm, 2, folder ) || folder.empty() || folder.find_first_of( "\r\n" ) != std::string::npos
			|| folder.find( '\0' ) != std::string::npos
			|| !torrent_string( vm, 3, name ) || !FeUtil::safe_relative_path( name ) || name.front() == '.'
			|| SQ_FAILED( sq_getinteger( vm, 4, &size ) ) || size <= 0 || static_cast<std::uintmax_t>( size ) > zip_limit
			|| !torrent_string( vm, 5, sha1 ) || sha1.size() != 40 || sha1.find_first_not_of( "0123456789abcdef" ) != std::string::npos
			|| ( argc == 7 && ( SQ_FAILED( sq_getinteger( vm, 6, &id ) ) || !torrent_string( vm, 7, member ) ) ) )
			return sq_throwerror( vm, "Invalid firmware request" );
		try
		{
			const auto root = fs::u8path( folder );
			if ( !root.is_absolute() ) throw std::runtime_error( "Firmware directory must be an absolute path" );
			const auto base = fs::canonical( root );
			if ( !FeUtil::plain_directory( base ) ) throw std::runtime_error( "Invalid firmware directory" );
			const auto relative = fs::u8path( name );
			const auto parent = firmware_parent( base, relative.parent_path(), false );
			const auto destination = parent / relative.filename();
			const auto target = FeUtil::extended_path( destination );
			const auto expected_size = static_cast<std::size_t>( size );
			std::vector<char> bytes;

			std::error_code error;
			const auto status = fs::symlink_status( target, error );
			if ( status.type() != fs::file_type::not_found || ( error && error != std::errc::no_such_file_or_directory ) )
			{
				if ( FeUtil::plain_file( target ) && fs::file_size( target ) == expected_size )
				{
					nowide::ifstream input( target.u8string(), std::ios::binary );
					bytes.resize( expected_size + 1 );
					input.read( bytes.data(), bytes.size() );
					bytes.resize( input.gcount() );
					if ( input.eof() && !input.bad() && bytes.size() == expected_size && matches_sha1( bytes, sha1 ) )
					{
						sq_pushbool( vm, SQTrue );
						return 1;
					}
				}
				throw std::runtime_error( "Existing firmware has different bytes or could not be verified: " + destination.u8string() );
			}
			if ( argc == 5 )
			{
				sq_pushbool( vm, SQFalse );
				return 1;
			}
			if ( !m_confirm_install ) throw std::runtime_error( "Firmware installation is unavailable" );
			const std::string zip = staged_zip( id, member );
			std::vector<std::string> entries;
			if ( !fe_zip_get_dir( zip.c_str(), entries ) || entries.size() > 128 )
				throw std::runtime_error( "Could not read firmware ZIP directory" );
			for ( const auto &entry : entries )
			{
				if ( entry.empty() || entry.back() == '/' || entry.find( '\0' ) != std::string::npos ) continue;
				if ( !fe_zip_open_to_buff( zip.c_str(), entry.c_str(), bytes, expected_size )
					|| bytes.size() != expected_size || !matches_sha1( bytes, sha1 ) ) continue;
				if ( !m_confirm_install( destination.u8string() ) )
				{
					sq_pushbool( vm, SQFalse );
					return 1;
				}
				if ( fs::canonical( root ) != base || !FeUtil::plain_directory( base ) )
					throw std::runtime_error( "Firmware directory changed during confirmation" );
				firmware_parent( base, relative.parent_path(), true );
				const PublishFile temp( target );
				nowide::ofstream output( temp.file.u8string(), std::ios::binary );
				output.write( bytes.data(), bytes.size() );
				output.close();
				if ( !output ) throw std::runtime_error( "Could not write verified firmware" );
				temp.commit( target );
				sq_pushbool( vm, SQTrue );
				return 1;
			}
			throw std::runtime_error( "Firmware ZIP does not contain the expected size and SHA-1: " + name );
		}
		catch ( const std::exception &error )
		{
			return sq_throwerror( vm, error.what() );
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

			job.members = std::move( members );
			job.priorities.assign( params.file_priorities.begin(), params.file_priorities.end() );
			m_torrents.open( !info->priv(), m_torrent_cache );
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

	SQInteger torrent_focus( HSQUIRRELVM vm )
	{
		namespace lt = libtorrent;
		SQInteger id;
		std::string member;
		if ( sq_gettop( vm ) != 3 || SQ_FAILED( sq_getinteger( vm, 2, &id ) )
			|| ( sq_gettype( vm, 3 ) != OT_NULL && !torrent_string( vm, 3, member ) ) )
			return sq_throwerror( vm, "torrent.focus requires a job and member or null" );
		const auto it = m_torrents.jobs.find( id );
		if ( it == m_torrents.jobs.end() ) return sq_throwerror( vm, "Unknown torrent id" );
		try
		{
			TorrentJob &job = it->second;
			const auto info = job.handle.torrent_file();
			if ( !info ) return sq_throwerror( vm, "Torrent metadata is unavailable" );
			const auto &storage = info->files();
			std::optional<int> focus;
			if ( sq_gettype( vm, 3 ) != OT_NULL )
			{
				const auto selected = std::find_if( job.files.begin(), job.files.end(),
					[&member]( const TorrentFile &file ) { return file.member == member; } );
				if ( selected != job.files.end() ) focus = selected->index;
				else
				{
					const auto entry = job.members.find( member );
					if ( entry == job.members.end() ) return sq_throwerror( vm, "Torrent member was not found" );
					focus = static_cast<int>( entry->second );
					job.files.push_back( { *focus, member, storage.file_size( entry->second ) } );
					job.ready = false;
				}
			}
			if ( job.focus == focus ) return 0;
			if ( job.focus ) job.priorities[*job.focus] = lt::default_priority;
			if ( focus ) job.priorities[*focus] = lt::top_priority;
			job.handle.prioritize_files( job.priorities );
			job.focus = focus;
			return 0;
		}
		catch ( const std::exception &e )
		{
			return sq_throwerror( vm, e.what() );
		}
	}

	SQInteger torrent_set_paused( HSQUIRRELVM vm )
	{
		SQInteger id;
		SQBool paused;
		if ( sq_gettop( vm ) != 3 || SQ_FAILED( sq_getinteger( vm, 2, &id ) )
			|| SQ_FAILED( sq_getbool( vm, 3, &paused ) ) )
			return sq_throwerror( vm, "torrent.set_paused requires a job and boolean" );
		const auto it = m_torrents.jobs.find( id );
		if ( it == m_torrents.jobs.end() ) return sq_throwerror( vm, "Unknown torrent id" );
		try
		{
			if ( paused ) it->second.handle.pause();
			else it->second.handle.resume();
			return 0;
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
			const lt::torrent_status status = job.handle.status( {} );
			const auto progress = job.handle.file_progress( lt::torrent_handle::piece_granularity );
			if ( !status.errc && !job.ready && job.flushing_members.empty() && !job.flushing_selection )
			{
				if ( !job.rolling && status.is_finished && std::all_of( job.files.begin(), job.files.end(),
					[&progress]( const TorrentFile &file ) { return progress.at( file.index ) >= file.size; } ) )
					job.flushing_selection = job.files.size();
				else if ( job.rolling || job.focus )
				{
					// Only hash-verified pieces count. A flush fences all files in this snapshot.
					for ( const TorrentFile &file : job.files )
						if ( ( job.rolling || ( job.focus && file.index == *job.focus ) )
							&& !job.ready_members.count( file.index ) && progress.at( file.index ) >= file.size )
							job.flushing_members.insert( file.index );
				}
				if ( job.flushing_selection || !job.flushing_members.empty() ) job.handle.flush_cache();
			}
			Sqrat::Table result( vm );
			result.SetValue( "state", status.errc ? "error" : job.ready ? "ready" : "downloading" );
			result.SetValue( "download_rate", status.download_payload_rate );
			result.SetValue( "peers", status.num_peers );
			result.SetValue( "wanted_bytes", static_cast<SQInteger>( status.total_wanted ) );
			result.SetValue( "received_bytes", static_cast<SQInteger>( status.total_wanted_done ) );
			if ( status.errc ) result.SetValue( "error", torrent_status_error( job, status ).c_str() );
			Sqrat::Array files( vm );
			for ( const TorrentFile &file : job.files )
			{
				Sqrat::Table entry( vm );
				entry.SetValue( "member", file.member.c_str() );
				entry.SetValue( "size", static_cast<SQInteger>( file.size ) );
				entry.SetValue( "received", static_cast<SQInteger>( progress.at( file.index ) ) );
				const bool ready = !status.errc && ( job.ready || job.ready_members.count( file.index ) );
				entry.SetValue( "ready", ready );
				if ( ready )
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

	// This VM and its torrent session are used only by the command worker.
	// Calls from the frontend copy their arguments and poll a future; neither VM is shared.
	struct CommandValue
	{
		using Array = std::vector<CommandValue>;
		using Table = std::map<std::string, CommandValue>;
		std::variant<std::monostate, bool, SQInteger, std::string, Array, Table> value;
	};

	struct ResolvedMetainfo
	{
		std::string bytes;
		std::shared_ptr<libtorrent::torrent_info> info;
	};

	struct CommandBackend
	{
		std::map<std::string, ResolvedMetainfo> resolved;
		std::deque<std::string> resolution_order;
		std::unique_ptr<Impl> torrent;
		std::unique_ptr<SQVM, decltype( &sq_close )> vm{ nullptr, sq_close };
	};

	CommandBackend m_command_backend;
	std::map<SQInteger, std::future<CommandValue>> m_command_results;
	std::map<SQInteger, std::shared_ptr<std::atomic_bool>> m_publish_cancellations;
	SQInteger m_next_command = 1;
	TorrentWorker m_command_worker;

	static CommandValue read_command_value( HSQUIRRELVM vm, SQInteger slot, int depth = 0 )
	{
		if ( depth > 5 ) throw std::runtime_error( "Unsupported nested torrent command value" );
		if ( slot < 0 ) slot = sq_gettop( vm ) + slot + 1;
		switch ( sq_gettype( vm, slot ) )
		{
		case OT_NULL: return {};
		case OT_BOOL:
		{
			SQBool value = SQFalse;
			sq_getbool( vm, slot, &value );
			return { value != SQFalse };
		}
		case OT_INTEGER:
		{
			SQInteger value = 0;
			sq_getinteger( vm, slot, &value );
			return { value };
		}
		case OT_STRING:
		{
			std::string value;
			torrent_string( vm, slot, value );
			return { std::move( value ) };
		}
		case OT_ARRAY:
		{
			CommandValue::Array values;
			const SQInteger size = sq_getsize( vm, slot );
			if ( size > 512 ) throw std::runtime_error( "Torrent command array is too large" );
			values.reserve( size );
			for ( SQInteger i = 0; i < size; ++i )
			{
				sq_pushinteger( vm, i );
				if ( SQ_FAILED( sq_get( vm, slot ) ) ) throw std::runtime_error( "Invalid torrent command array" );
				values.push_back( read_command_value( vm, -1, depth + 1 ) );
				sq_pop( vm, 1 );
			}
			return { std::move( values ) };
		}
		case OT_TABLE:
		{
			CommandValue::Table values;
			sq_pushnull( vm );
			while ( SQ_SUCCEEDED( sq_next( vm, slot ) ) )
			{
				std::string key;
				if ( !torrent_string( vm, -2, key ) ) throw std::runtime_error( "Invalid torrent command result key" );
				values.emplace( std::move( key ), read_command_value( vm, -1, depth + 1 ) );
				sq_pop( vm, 2 );
			}
			sq_pop( vm, 1 );
			return { std::move( values ) };
		}
		default: throw std::runtime_error( "Unsupported torrent command value" );
		}
	}

	static void push_command_value( HSQUIRRELVM vm, const CommandValue &command )
	{
		const auto &value = command.value;
		if ( const auto *item = std::get_if<bool>( &value ) ) sq_pushbool( vm, *item );
		else if ( const auto *item = std::get_if<SQInteger>( &value ) ) sq_pushinteger( vm, *item );
		else if ( const auto *item = std::get_if<std::string>( &value ) ) sq_pushstring( vm, item->data(), item->size() );
		else if ( const auto *items = std::get_if<CommandValue::Array>( &value ) )
		{
			sq_newarray( vm, 0 );
			for ( const CommandValue &entry : *items )
			{
				push_command_value( vm, entry );
				sq_arrayappend( vm, -2 );
			}
		}
		else if ( const auto *items = std::get_if<CommandValue::Table>( &value ) )
		{
			sq_newtable( vm );
			for ( const auto &entry : *items )
			{
				sq_pushstring( vm, entry.first.data(), entry.first.size() );
				push_command_value( vm, entry.second );
				sq_newslot( vm, -3, SQFalse );
			}
		}
		else sq_pushnull( vm );
	}

	SQInteger torrent_publish_missing( HSQUIRRELVM vm )
	{
		std::string emulator, name;
		if ( ( sq_gettop( vm ) < 6 || sq_gettop( vm ) > 8 ) || !torrent_string( vm, 4, emulator ) || !torrent_emulator_id( emulator )
			|| !torrent_string( vm, 5, name ) || !FeUtil::safe_relative_path( name ) )
			return sq_throwerror( vm, "Invalid torrent ROM destination" );
		try
		{
			const FeEmulatorInfo *emu = find_emulator( emulator );
			if ( !emu ) return sq_throwerror( vm, "Emulator is not configured" );
			if ( sq_gettop( vm ) != 8 && rom_exists( *emu, name ) )
			{
				if ( sq_gettop( vm ) == 7 && sq_gettype( vm, 7 ) == OT_ARRAY )
					return sq_throwerror( vm, "CHD appeared during download. Retry to verify it." );
				return 0;
			}
			return torrent_publish( vm );
		}
		catch ( const std::exception &e )
		{
			return sq_throwerror( vm, e.what() );
		}
	}

	static const std::string &command_string( const CommandValue &value )
	{
		const auto *text = std::get_if<std::string>( &value.value );
		if ( !text ) throw std::runtime_error( "Torrent command requires a string" );
		return *text;
	}

	static CommandValue::Table matching_members( const libtorrent::torrent_info &info,
		const std::set<std::string> &wanted )
	{
		CommandValue::Table matches;
		if ( wanted.empty() ) return matches;
		const auto &storage = info.files();
		const std::string prefix = info.name() + "/";
		for ( const auto index : storage.file_range() )
		{
			if ( storage.pad_file_at( index ) || storage.file_size( index ) <= 0
				|| ( storage.file_flags( index ) & libtorrent::file_storage::flag_symlink ) ) continue;
			const std::string member = std::filesystem::u8path( storage.file_path( index ) ).generic_u8string();
			if ( member.compare( 0, prefix.size(), prefix ) != 0 ) continue;
			const std::string path = member.substr( prefix.size() );
			if ( !wanted.count( path ) || !FeUtil::safe_relative_path( member ) ) continue;
			CommandValue::Table entry;
			entry.emplace( "member", CommandValue{ member } );
			entry.emplace( "size", CommandValue{ static_cast<SQInteger>( storage.file_size( index ) ) } );
			if ( !matches.emplace( path, CommandValue{ std::move( entry ) } ).second )
				throw std::runtime_error( "Duplicate torrent member path" );
		}
		return matches;
	}

	CommandValue resolve_metainfo( const std::string &method, CommandValue::Array &args )
	{
		const bool fresh = method == "resolve";
		if ( args.size() != ( fresh ? 3 : 2 ) )
			throw std::runtime_error( "Invalid torrent metainfo lookup" );
		const std::string &hash = command_string( args[fresh ? 1 : 0] );
		const auto *paths = std::get_if<CommandValue::Array>( &args.back().value );
		if ( !paths || paths->empty() || paths->size() > 257 )
			throw std::runtime_error( "Expected one to 257 torrent paths" );
		std::set<std::string> wanted;
		for ( const CommandValue &value : *paths )
		{
			const std::string &path = command_string( value );
			if ( !FeUtil::safe_relative_path( path ) ) throw std::runtime_error( "Unsafe torrent member path" );
			wanted.insert( path );
		}
		auto &resolved = m_command_backend.resolved;
		auto &order = m_command_backend.resolution_order;
		if ( fresh )
		{
			auto *bytes = std::get_if<std::string>( &args.front().value );
			if ( !bytes || bytes->empty() ) throw std::runtime_error( "Missing torrent metadata" );
			libtorrent::error_code error;
			auto info = std::make_shared<libtorrent::torrent_info>(
				libtorrent::span<const char>( bytes->data(), bytes->size() ), error, libtorrent::from_span );
			if ( error ) throw std::runtime_error( error.message() );
			if ( !info->info_hashes().has_v1() ||
				libtorrent::aux::to_hex( info->info_hashes().v1.to_string() ) != hash )
				throw std::runtime_error( "Torrent v1 infohash does not match" );
			if ( !resolved.count( hash ) ) order.push_back( hash );
			resolved[hash] = { std::move( *bytes ), std::move( info ) };
			while ( order.size() > 3 )
			{
				resolved.erase( order.front() );
				order.pop_front();
			}
		}
		const auto it = resolved.find( hash );
		if ( it == resolved.end() ) throw std::runtime_error( "Torrent metadata is no longer cached" );
		return { matching_members( *it->second.info, wanted ) };
	}

	static void advance_job( TorrentJob &job, const CommandValue::Array &add, const CommandValue::Array &retire )
	{
		namespace lt = libtorrent;
		const auto info = job.handle.torrent_file();
		if ( !info ) throw std::runtime_error( "Torrent metadata is unavailable" );
		std::set<std::string> retiring;
		for ( const CommandValue &value : retire )
			if ( !retiring.insert( command_string( value ) ).second )
				throw std::runtime_error( "Duplicate retired torrent member" );
		for ( const TorrentFile &file : job.files )
			if ( retiring.count( file.member ) && !job.ready && !job.ready_members.count( file.index ) )
				throw std::runtime_error( "Cannot retire an unverified torrent member" );

		std::set<std::string> requested;
		for ( const CommandValue &value : add )
		{
			const std::string &member = command_string( value );
			if ( !FeUtil::safe_relative_path( member ) || !requested.insert( member ).second )
				throw std::runtime_error( "Invalid added torrent member" );
		}
		std::vector<TorrentFile> additions;
		for ( const std::string &member : requested )
		{
			const auto entry = job.members.find( member );
			if ( entry == job.members.end() ) throw std::runtime_error( "Added torrent member was not found" );
			const int index = static_cast<int>( entry->second );
			if ( std::any_of( job.files.begin(), job.files.end(),
				[index]( const TorrentFile &file ) { return file.index == index; } ) )
				throw std::runtime_error( "Torrent member is already active" );
			additions.push_back( { index, member, info->files().file_size( entry->second ) } );
		}

		job.rolling = true;
		job.files.erase( std::remove_if( job.files.begin(), job.files.end(),
			[&job, &retiring]( const TorrentFile &file ) {
				if ( !retiring.count( file.member ) ) return false;
				job.ready_members.erase( file.index );
				return true;
			} ), job.files.end() );
		if ( !additions.empty() )
		{
			job.ready = false;
			for ( TorrentFile &file : additions )
			{
				job.priorities[file.index] = lt::default_priority;
				job.files.push_back( std::move( file ) );
			}
			// Keep completed files selected until close: the peer session and its
			// verified pieces stay intact while the active window advances.
			job.handle.prioritize_files( job.priorities );
		}
	}

	CommandValue run_command( const std::string &method, CommandValue::Array &args,
		std::optional<FeEmulatorInfo> &emulator, const std::shared_ptr<std::atomic_bool> &cancelled )
	{
		if ( method == "resolve" || method == "resolve_cached" ) return resolve_metainfo( method, args );
		if ( !m_command_backend.vm )
		{
			m_command_backend.vm.reset( sq_open( 256 ) );
			if ( !m_command_backend.vm ) throw std::runtime_error( "Could not open torrent worker VM" );
			m_command_backend.torrent = std::make_unique<Impl>( m_torrent_cache );
			HSQUIRRELVM vm = m_command_backend.vm.get();
			Sqrat::Table table( vm );
			Impl &backend = *m_command_backend.torrent;
			backend.add_callback<&Impl::torrent_start>( table, "start" );
			backend.add_callback<&Impl::torrent_status>( table, "status" );
			backend.add_callback<&Impl::torrent_focus>( table, "focus" );
			backend.add_callback<&Impl::torrent_set_paused>( table, "set_paused" );
			backend.add_callback<&Impl::torrent_close>( table, "close" );
			backend.add_callback<&Impl::torrent_rom_exists>( table, "rom_exists" );
			backend.add_callback<&Impl::torrent_publish_missing>( table, "publish_missing" );
			Sqrat::RootTable( vm ).Bind( "torrent", table );
		}
		if ( method == "advance" )
		{
			const auto *id = args.size() == 3 ? std::get_if<SQInteger>( &args[0].value ) : nullptr;
			if ( !id ) throw std::runtime_error( "Invalid torrent advance request" );
			auto &jobs = m_command_backend.torrent->m_torrents.jobs;
			const auto job = jobs.find( *id );
			if ( job == jobs.end() ) throw std::runtime_error( "Unknown torrent id" );
			const auto *add = std::get_if<CommandValue::Array>( &args[1].value );
			const auto *retire = std::get_if<CommandValue::Array>( &args[2].value );
			if ( !add || !retire || add->size() > 128 || retire->size() > 128 )
				throw std::runtime_error( "Torrent advance accepts at most 128 members per list" );
			advance_job( job->second, *add, *retire );
			return {};
		}
		if ( method == "find_member" || method == "find_members" )
		{
			const auto *id = args.size() == 2 ? std::get_if<SQInteger>( &args[0].value ) : nullptr;
			if ( !id ) throw std::runtime_error( "Invalid torrent member lookup" );
			const auto &jobs = m_command_backend.torrent->m_torrents.jobs;
			const auto job = jobs.find( *id );
			if ( job == jobs.end() ) throw std::runtime_error( "Unknown torrent id" );
			const auto info = job->second.handle.torrent_file();
			if ( !info ) throw std::runtime_error( "Torrent metadata is unavailable" );
			const std::string prefix = info->name() + "/";
			const auto lookup = [&job, &info, &prefix]( const CommandValue &value ) -> CommandValue {
				const std::string &path = command_string( value );
				if ( !FeUtil::safe_relative_path( path ) ) throw std::runtime_error( "Unsafe torrent member path" );
				const auto entry = job->second.members.find( prefix + path );
				if ( entry == job->second.members.end() ) return {};
				CommandValue::Table result;
				result.emplace( "member", CommandValue{ entry->first } );
				result.emplace( "size", CommandValue{
					static_cast<SQInteger>( info->files().file_size( entry->second ) ) } );
				return { std::move( result ) };
			};
			if ( method == "find_member" ) return lookup( args[1] );
			const auto *paths = std::get_if<CommandValue::Array>( &args[1].value );
			if ( !paths || paths->size() > 256 ) throw std::runtime_error( "Expected up to 256 torrent paths" );
			CommandValue::Table matches;
			for ( const CommandValue &value : *paths )
			{
				auto entry = lookup( value );
				if ( !std::holds_alternative<std::monostate>( entry.value ) )
					matches.emplace( command_string( value ), std::move( entry ) );
			}
			return { std::move( matches ) };
		}

		m_command_backend.torrent->m_command_emulator = std::move( emulator );
		m_command_backend.torrent->m_publish_cancelled = cancelled;
		m_command_backend.torrent->tick();
		HSQUIRRELVM vm = m_command_backend.vm.get();
		struct StackReset
		{
			HSQUIRRELVM vm;
			~StackReset() { sq_settop( vm, 0 ); }
		} reset{ vm };
		sq_pushroottable( vm );
		sq_pushstring( vm, "torrent", -1 );
		if ( SQ_FAILED( sq_get( vm, -2 ) ) ) throw std::runtime_error( "Torrent worker is unavailable" );
		const std::string *prepared = nullptr;
		bool rolling = false;
		if ( method == "start_resolved" )
		{
			if ( args.size() == 3 )
			{
				const auto *flag = std::get_if<bool>( &args.back().value );
				if ( !flag ) throw std::runtime_error( "Invalid resolved torrent mode" );
				rolling = *flag;
				args.pop_back();
			}
			if ( args.size() != 2 ) throw std::runtime_error( "Invalid resolved torrent start" );
			const auto it = m_command_backend.resolved.find( command_string( args[0] ) );
			if ( it == m_command_backend.resolved.end() ) throw std::runtime_error( "Torrent metadata is no longer cached" );
			prepared = &it->second.bytes;
		}
		sq_pushstring( vm, prepared ? "start" : method.c_str(), -1 );
		if ( SQ_FAILED( sq_get( vm, -2 ) ) ) throw std::runtime_error( "Unknown torrent worker command" );
		sq_push( vm, -2 );
		for ( std::size_t i = 0; i < args.size(); ++i )
		{
			if ( prepared && i == 0 ) sq_pushstring( vm, prepared->data(), prepared->size() );
			else push_command_value( vm, args[i] );
		}
		if ( SQ_FAILED( sq_call( vm, args.size() + 1, SQTrue, SQFalse ) ) )
		{
			sq_getlasterror( vm );
			std::string error;
			if ( !torrent_string( vm, -1, error ) ) error = "Torrent worker command failed";
			throw std::runtime_error( error );
		}
		auto result = read_command_value( vm, -1 );
		if ( rolling )
		{
			const auto id = std::get<SQInteger>( result.value );
			m_command_backend.torrent->m_torrents.jobs.at( id ).rolling = true;
		}
		return result;
	}

	SQInteger torrent_submit( HSQUIRRELVM vm )
	{
		std::string method;
		if ( ( !m_settings && m_worker_user_dir.empty() ) || sq_gettop( vm ) != 3 || !torrent_string( vm, 2, method ) || sq_gettype( vm, 3 ) != OT_ARRAY )
			return sq_throwerror( vm, "torrent.submit requires a command and argument array" );
		if ( method != "start" && method != "status" && method != "focus" && method != "set_paused"
			&& method != "close" && method != "rom_exists" && method != "publish_missing"
			&& method != "resolve" && method != "resolve_cached" && method != "start_resolved"
			&& method != "find_member" && method != "find_members" && method != "advance" )
			return sq_throwerror( vm, "Unknown torrent worker command" );
		if ( m_command_results.size() >= 64 ) return sq_throwerror( vm, "Too many pending torrent commands" );
		try
		{
			auto value = read_command_value( vm, 3 );
			auto args = std::get<CommandValue::Array>( std::move( value.value ) );
			if ( method == "resolve" )
			{
#ifdef USE_LIBCURL
				const auto *fetch_id = args.size() == 3 ? std::get_if<SQInteger>( &args[0].value ) : nullptr;
				if ( !fetch_id ) return sq_throwerror( vm, "Expected a completed torrent metadata request" );
				const auto fetch = m_torrent_fetches.find( *fetch_id );
				if ( fetch == m_torrent_fetches.end() || !fetch->second.result || !fetch->second.result->first )
					return sq_throwerror( vm, "Torrent metadata is not ready" );
				args[0].value = std::move( fetch->second.result->second );
				m_torrent_fetches.erase( fetch );
#else
				return sq_throwerror( vm, "Torrent metadata fetch is unavailable" );
#endif
			}
			std::optional<FeEmulatorInfo> emulator;
			if ( method == "publish_missing" || method == "rom_exists" )
			{
				const std::size_t count = method == "publish_missing" ? ( m_local && args.size() == 7 ? 7 : args.size() == 6 ? 6 : 5 ) : 2;
				const std::size_t slot = method == "publish_missing" ? 2 : 0;
				const auto *id = args.size() == count ? std::get_if<std::string>( &args[slot].value ) : nullptr;
				if ( !id || !torrent_emulator_id( *id ) ) return sq_throwerror( vm, "Invalid emulator id" );
				const auto *configured = find_emulator( *id );
				if ( !configured ) return sq_throwerror( vm, "Emulator is not configured" );
				emulator = *configured;
			}
			const SQInteger id = m_next_command++;
			const auto cancelled = method == "publish_missing" ? std::make_shared<std::atomic_bool>( false ) : nullptr;
			m_command_results.emplace( id, m_command_worker.submit(
				[this, method = std::move( method ), args = std::move( args ), emulator = std::move( emulator ), cancelled]() mutable {
					return run_command( method, args, emulator, cancelled );
				} ) );
			if ( cancelled ) m_publish_cancellations.emplace( id, cancelled );
			sq_pushinteger( vm, id );
			return 1;
		}
		catch ( const std::exception &e )
		{
			return sq_throwerror( vm, e.what() );
		}
	}

	SQInteger torrent_take( HSQUIRRELVM vm )
	{
		SQInteger id;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getinteger( vm, 2, &id ) ) )
			return sq_throwerror( vm, "torrent.take requires a command id" );
		const auto it = m_command_results.find( id );
		if ( it == m_command_results.end() ) return sq_throwerror( vm, "Unknown torrent command id" );
		if ( it->second.wait_for( std::chrono::seconds( 0 ) ) != std::future_status::ready )
		{
			sq_pushnull( vm );
			return 1;
		}
		auto result = std::move( it->second );
		m_command_results.erase( it );
		m_publish_cancellations.erase( id );
		try
		{
			sq_newtable( vm );
			sq_pushstring( vm, "value", -1 );
			push_command_value( vm, result.get() );
			sq_newslot( vm, -3, SQFalse );
			return 1;
		}
		catch ( const std::exception &e )
		{
			return sq_throwerror( vm, e.what() );
		}
	}

	SQInteger torrent_forget( HSQUIRRELVM vm )
	{
		SQInteger id;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getinteger( vm, 2, &id ) ) )
			return sq_throwerror( vm, "torrent.forget requires a command id" );
		const auto cancelled = m_publish_cancellations.find( id );
		if ( cancelled != m_publish_cancellations.end() )
		{
			cancelled->second->store( true );
			m_publish_cancellations.erase( cancelled );
		}
		m_command_results.erase( id );
		return 0;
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

	void bind( Sqrat::Table &torrent, bool local )
	{
		m_local = local;
		add_callback<&Impl::torrent_start>( torrent, "start" );
		add_callback<&Impl::torrent_submit>( torrent, "submit" );
		add_callback<&Impl::torrent_take>( torrent, "take" );
		add_callback<&Impl::torrent_forget>( torrent, "forget" );
		add_callback<&Impl::torrent_status>( torrent, "status" );
		add_callback<&Impl::torrent_focus>( torrent, "focus" );
		add_callback<&Impl::torrent_set_paused>( torrent, "set_paused" );
		add_callback<&Impl::torrent_close>( torrent, "close" );
#ifdef USE_LIBCURL
		add_callback<&Impl::torrent_fetch>( torrent, "fetch" );
		add_callback<&Impl::torrent_fetch_status>( torrent, "fetch_status" );
		add_callback<&Impl::torrent_fetch_close>( torrent, "fetch_close" );
#endif
		add_callback<&Impl::torrent_rom_exists>( torrent, "rom_exists" );
		add_callback<&Impl::torrent_rom_scan>( torrent, "rom_scan" );
		add_callback<&Impl::torrent_rom_scan_take>( torrent, "rom_scan_take" );
		add_callback<&Impl::torrent_rom_scan_close>( torrent, "rom_scan_close" );
		add_callback<&Impl::torrent_publish>( torrent, "publish" );
		add_callback<&Impl::torrent_zip_get_dir>( torrent, "zip_get_dir" );
		add_callback<&Impl::torrent_zip_extract_file>( torrent, "zip_extract_file" );
		if ( local )
		{
			add_callback<&Impl::firmware>( torrent, "firmware" );
			add_callback<&Impl::publish_playlist>( torrent, "publish_playlist" );
		}
	}
};

FeTorrent::FeTorrent( FeSettings &settings, const std::filesystem::path &cache, std::function<bool( const std::string & )> confirm_install )
	: m_impl( std::make_unique<Impl>( settings, cache, std::move( confirm_install ) ) ) {}

FeTorrent::FeTorrent( const std::string &user_dir, const std::filesystem::path &cache,
	std::function<bool( const std::string & )> confirm_install )
	: m_impl( std::make_unique<Impl>( user_dir, cache, std::move( confirm_install ) ) ) {}

FeTorrent::~FeTorrent() = default;

std::string FeTorrent::sha256( const char *data, int size )
{
	return libtorrent::aux::to_hex( libtorrent::hasher256( data, size ).final().to_string() );
}

#ifdef USE_LIBARCHIVE
std::string FeTorrent::member_hash( const std::set<std::string> &members )
{
	libtorrent::hasher256 digest;
	for ( const auto &hash : members )
		digest.update( hash.data(), static_cast<int>( hash.size() ) );
	return libtorrent::aux::to_hex( digest.final().to_string() );
}

std::string FeTorrent::check_chd( const std::string &path, std::set<std::string> &missing,
	const std::string &expected )
{
	// MAME identifies a CHD by the SHA-1 stored in its header, not the compressed bytes.
	nowide::ifstream in( path, std::ios::binary );
	char header[124];
	if ( !in.read( header, 16 ) || std::memcmp( header, "MComprHD", 8 )
		|| std::memcmp( header + 8, "\0\0\0", 3 ) || std::memcmp( header + 12, "\0\0\0", 3 ) )
		throw std::runtime_error( "Invalid CHD header: " + path );
	const int version = header[15];
	const int length = version == 5 ? 124 : version == 4 ? 108 : version == 3 ? 120 : 0;
	if ( !length || header[11] != length || !in.read( header + 16, length - 16 ) )
		throw std::runtime_error( "Unsupported or incomplete CHD header: " + path );
	const auto hash = libtorrent::aux::to_hex( std::string( header + ( version == 5 ? 84 : version == 4 ? 48 : 80 ), 20 ) );
	if ( !expected.empty() && hash != expected ) throw std::runtime_error( "CHD digest mismatch: " + path );
	missing.erase( hash );
	return hash;
}

std::string FeTorrent::check_zip( const std::string &path, std::set<std::string> &missing,
	const std::atomic<bool> &cancel, const std::string &expected )
{
	std::set<std::string> members;
	std::unique_ptr<archive, decltype( &archive_read_free )> zip( archive_read_new(), archive_read_free );
	if ( !zip || archive_read_support_format_zip( zip.get() ) != ARCHIVE_OK
#ifdef SDL_PLATFORM_WINDOWS
		|| archive_read_open_filename_w( zip.get(), nowide::widen( path ).c_str(), 65536 ) != ARCHIVE_OK )
#else
		|| archive_read_open_filename( zip.get(), path.c_str(), 65536 ) != ARCHIVE_OK )
#endif
		throw std::runtime_error( "Could not open ROM archive: " + path );

	archive_entry *entry = nullptr;
	std::uint64_t total = 0;
	char buffer[65536];
	for ( int status; ( status = archive_read_next_header( zip.get(), &entry ) ) != ARCHIVE_EOF; )
	{
		if ( status != ARCHIVE_OK ) throw std::runtime_error( "Invalid ROM archive: " + path );
		if ( archive_entry_filetype( entry ) != AE_IFREG ) continue;
		libtorrent::hasher hash;
		while ( auto count = archive_read_data( zip.get(), buffer, sizeof( buffer ) ) )
		{
			if ( cancel ) throw std::runtime_error( "Cancelled" );
			if ( count < 0 || ( total += count ) > 8ull * 1024 * 1024 * 1024 )
				throw std::runtime_error( "Invalid or oversized ROM archive: " + path );
			hash.update( buffer, static_cast<int>( count ) );
		}
		const auto sha1 = libtorrent::aux::to_hex( hash.final().to_string() );
		missing.erase( sha1 );
		members.insert( sha1 );
	}
	const auto hash = member_hash( members );
	if ( !expected.empty() && hash != expected )
		throw std::runtime_error( "ZIP contents do not match the MAME catalog" );
	return hash;
}
#endif

void FeTorrent::refresh_emulators()
{
	m_impl->m_worker_emulator.reset();
}

void FeTorrent::bind( Sqrat::Table &torrent, bool local )
{
	m_impl->bind( torrent, local );
}

void FeTorrent::tick()
{
	m_impl->tick();
}
