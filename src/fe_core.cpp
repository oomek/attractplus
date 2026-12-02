#include "fe_core.hpp"
#include "fe_base.hpp"
#include "fe_util.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#if defined(USE_LIBCURL) && defined(USE_LIBARCHIVE)
#include <archive.h>
#include <archive_entry.h>
#include <curl/curl.h>
#endif

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace
{
	const char *const default_update_branch = "4.x.x";
	const char *const content_revision_file = ".version";
	const char *const content_folders[] = {
		"intro", "layouts", "loader", "menu-art", "plugins", "romlists", "screensaver", "templates"
	};

	bool valid_name( const std::string &name )
	{
		return !name.empty() && name != "." && name != ".."
			&& name.find_first_not_of( "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._-" ) == std::string::npos;
	}

	bool content_entry( const std::string &name )
	{
		if ( !valid_name( name ) || name.front() == '.' ) return false;
		return lowercase( name ) != "updates";
	}

	std::string directory( const fs::path &path )
	{
		return path.generic_u8string() + '/';
	}

	bool within( const fs::path &path, const fs::path &root )
	{
		auto it = path.begin();
		for ( const auto &part : root )
		{
			if ( part.empty() ) continue;
			if ( it == path.end() ) return false;
#ifdef _WIN32
			if ( CompareStringOrdinal( it->c_str(), -1, part.c_str(), -1, TRUE ) != CSTR_EQUAL ) return false;
#else
			if ( *it != part ) return false;
#endif
			++it;
		}
		return true;
	}

	bool path_present( const fs::path &path )
	{
		std::error_code error;
		return fs::exists( path, error );
	}

	bool direct_path( const fs::path &path )
	{
		std::error_code error;
		const auto expected = fs::absolute( path, error ).lexically_normal();
		if ( error ) return false;
		const auto resolved = fs::weakly_canonical( expected, error );
		return !error && within( expected, resolved ) && within( resolved, expected );
	}

	std::vector<fs::path> children( const fs::path &path )
	{
		std::vector<fs::path> result;
		std::error_code error;
		for ( fs::directory_iterator it( path, error ), end; !error && it != end; it.increment( error ) )
			result.push_back( it->path() );
		return result;
	}

	bool read_text( const fs::path &path, std::string &text )
	{
		std::ifstream file( path, std::ios::binary );
		if ( !file ) return false;
		text.assign( std::istreambuf_iterator<char>( file ), {} );
		return !file.bad();
	}

	bool write_text( const fs::path &path, const std::string &text )
	{
		std::ofstream file( path, std::ios::binary );
		file << text;
		file.close();
		return bool( file );
	}

	bool contains_link( const fs::path &path )
	{
		if ( fs::is_symlink( fs::symlink_status( path ) ) ) return true;
		if ( fs::is_directory( path ) )
			for ( const auto &entry : fs::recursive_directory_iterator( path ) )
				if ( entry.is_symlink() ) return true;
		return false;
	}

	bool same_tree( const fs::path &first, const fs::path &second )
	{
		if ( fs::is_symlink( fs::symlink_status( first ) ) || fs::is_symlink( fs::symlink_status( second ) ) )
			return false;
		if ( fs::is_regular_file( first ) && fs::is_regular_file( second ) )
		{
			if ( fs::file_size( first ) != fs::file_size( second ) ) return false;
			std::ifstream a( first, std::ios::binary ), b( second, std::ios::binary );
			return a && b && std::equal( std::istreambuf_iterator<char>( a ), {},
				std::istreambuf_iterator<char>( b ), {} );
		}
		if ( !fs::is_directory( first ) || !fs::is_directory( second ) ) return false;
		const auto files = children( first );
		if ( files.size() != children( second ).size() ) return false;
		for ( const auto &file : files )
			if ( !same_tree( file, second / file.filename() ) ) return false;
		return true;
	}

	std::string fingerprint( const fs::path &path )
	{
		std::map<std::string, fs::path> files;
		if ( fs::is_regular_file( path ) )
			files.emplace( "", path );
		else
			for ( const auto &item : fs::recursive_directory_iterator( path ) )
			{
				if ( item.is_symlink() ) return {};
				if ( item.is_regular_file() )
					files.emplace( item.path().lexically_relative( path ).generic_u8string(), item.path() );
			}
		Uint32 hash = 0;
		std::uintmax_t bytes = 0;
		for ( const auto &item : files )
		{
			hash = SDL_crc32( hash, item.first.c_str(), item.first.size()+1 );
			std::ifstream file( item.second, std::ios::binary );
			if ( !file ) return {};
			char buffer[65536];
			while ( file.read( buffer, sizeof(buffer) ) || file.gcount() )
			{
				const auto count = file.gcount();
				hash = SDL_crc32( hash, buffer, count );
				bytes += count;
			}
			if ( file.bad() ) return {};
		}
		return std::to_string( files.size() ) + ':' + std::to_string( bytes ) + ':' + std::to_string( hash );
	}

	class UpdateLock
	{
	public:
		explicit UpdateLock( const fs::path &root, const char *name=".update-lock" )
		{
#ifdef _WIN32
			handle = CreateFileW( ( root / name ).c_str(), GENERIC_WRITE, 0,
				nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr );
#else
			handle = open( ( root / name ).c_str(), O_WRONLY | O_CREAT | O_NOFOLLOW, 0600 );
			if ( handle >= 0 && flock( handle, LOCK_EX | LOCK_NB ) != 0 )
			{
				close( handle );
				handle = -1;
			}
#endif
		}
		~UpdateLock()
		{
#ifdef _WIN32
			if ( *this ) CloseHandle( handle );
#else
			if ( *this ) close( handle );
#endif
		}
		explicit operator bool() const
		{
#ifdef _WIN32
			return handle != INVALID_HANDLE_VALUE;
#else
			return handle >= 0;
#endif
		}
	private:
#ifdef _WIN32
		HANDLE handle;
#else
		int handle;
#endif
	};

	void move_missing_files( const fs::path &source, const fs::path &target, const fs::path &skip={} )
	{
		auto entries = children( source );
		std::stable_partition( entries.begin(), entries.end(), []( const fs::path &entry ) { return entry.extension() != ".nut"; } );
		for ( const auto &entry : entries )
		{
			if ( entry == skip ) continue;
			const auto destination = target / entry.filename();
			const auto status = fs::symlink_status( destination );
			if ( !fs::exists( status ) )
				fs::rename( entry, destination );
			else if ( fs::is_directory( status ) && fs::is_directory( fs::symlink_status( entry ) ) )
			{
				move_missing_files( entry, destination );
				if ( fs::is_empty( entry ) ) fs::remove( entry );
			}
		}
	}

	void migrate_profile_config( const fs::path &source, const fs::path &user )
	{
		if ( !fs::is_directory( fs::symlink_status( source ) )
			|| !fs::is_directory( fs::symlink_status( user ) ) || contains_link( source ) ) return;

		const auto target = user / "config";
		const auto status = fs::symlink_status( target );
		if ( !fs::exists( status ) )
		{
			fs::rename( source, target );
			return;
		}
		if ( !fs::is_directory( status ) ) return;

		if ( fs::is_empty( source ) )
		{
			fs::remove( source );
			return;
		}

		const auto backups = user / "migration-backup";
		fs::create_directories( backups );
		if ( !fs::is_directory( fs::symlink_status( backups ) ) ) return;
		UpdateLock lock( backups, ".config-lock" );
		if ( !lock || !path_present( source ) ) return;

		move_missing_files( source, target );
		if ( fs::is_empty( source ) )
			fs::remove( source );
		else
		{
			auto backup = backups / "config";
			for ( int index=1; fs::exists( fs::symlink_status( backup ) ); ++index )
				backup = backups / ( "config." + std::to_string( index ) );
			fs::rename( source, backup );
		}
	}

	bool valid_core_path( const fs::path &path )
	{
		if ( path.empty() || path.has_root_path() ) return false;
		for ( const auto &part : path )
		{
			const auto segment = part.u8string();
			if ( segment.empty() || segment.back() == '.' || segment.back() == ' '
				|| segment.find_first_of( "\\:<>\"|?*" ) != std::string::npos
				|| std::any_of( segment.begin(), segment.end(), []( unsigned char ch ) { return ch < 32; } ) )
				return false;
			const auto stem = lowercase( segment.substr( 0, segment.find( '.' ) ) );
			if ( stem == "con" || stem == "prn" || stem == "aux" || stem == "nul"
				|| ( stem.size() == 4 && ( stem.compare( 0, 3, "com" ) == 0
					|| stem.compare( 0, 3, "lpt" ) == 0 ) && stem[3] >= '0' && stem[3] <= '9' ) )
				return false;
		}
		return true;
	}

	bool read_content_revision( const fs::path &path, std::string &revision, std::vector<fs::path> &files )
	{
		std::ifstream input( path, std::ios::binary );
		if ( !std::getline( input, revision ) ) return false;
		for ( std::string name; std::getline( input, name ); )
		{
			const auto relative = fs::u8path( name );
			if ( name.find( '\\' ) != std::string::npos || !valid_core_path( relative ) ) return false;
			files.push_back( relative );
		}
		return input.eof() && !input.bad();
	}

	std::string core_path_key( const fs::path &path )
	{
#ifdef _WIN32
		return lowercase( path.generic_u8string() );
#else
		return path.generic_u8string();
#endif
	}

	std::vector<fs::path> obsolete_core_entries( const fs::path &core, const std::vector<fs::path> &files )
	{
		std::set<std::string> expected, directories;
		for ( const auto &path : files )
		{
			expected.insert( core_path_key( path ) );
			for ( auto parent = path.parent_path(); !parent.empty(); parent = parent.parent_path() )
				directories.insert( core_path_key( parent ) );
		}
		std::vector<fs::path> obsolete;
		for ( fs::recursive_directory_iterator it( core ), end; it != end; ++it )
		{
			const auto relative = it->path().lexically_relative( core );
			if ( !content_entry( relative.begin()->u8string() ) )
			{
				it.disable_recursion_pending();
				continue;
			}
			const auto status = it->symlink_status();
			if ( !valid_core_path( relative ) || !direct_path( it->path() ) || fs::is_symlink( status ) )
				throw std::runtime_error( "Invalid managed core path: " + relative.u8string() );
			const auto key = core_path_key( relative );
			if ( fs::is_directory( status ) ? directories.count( key ) : fs::is_regular_file( status ) && expected.count( key ) ) continue;
			obsolete.push_back( it->path() );
			it.disable_recursion_pending();
		}
		return obsolete;
	}

	void finish_core_update( const fs::path &pending, const fs::path &core )
	{
		fs::rename( pending / content_revision_file, core / content_revision_file );
		fs::remove_all( pending );
		const auto staging = pending.parent_path();
		if ( fs::is_empty( staging ) ) fs::remove( staging );
	}

#if defined(USE_LIBCURL) && defined(USE_LIBARCHIVE)
	using CoreFiles = std::vector<std::pair<fs::path, std::string>>;
	using CoreModules = std::map<std::string, std::map<std::string, CoreFiles>>;

	bool valid_etag( const std::string &etag )
	{
		const std::size_t start = etag.compare( 0, 2, "W/" ) == 0 ? 2 : 0;
		return etag.size() > start+1 && etag[start] == '"' && etag.back() == '"'
			&& std::all_of( etag.begin()+start+1, etag.end()-1,
				[]( unsigned char ch ) { return ch > ' ' && ch < 127 && ch != '"'; } );
	}

	// Read GitHub's tar stream incrementally so we can stop at the end of core/.
	struct CoreArchive
	{
		CURL *request = curl_easy_init();
		CURLM *transfer = curl_multi_init();
		curl_slist *headers = nullptr;
		const std::atomic<bool> &stop;
		std::atomic<bool> &updating;
		std::vector<char> bytes;
		std::string etag;
		bool paused = false;
		bool attached = false;
		bool done = false;

		CoreArchive( const std::atomic<bool> &cancel, std::atomic<bool> &progress ) : stop( cancel ), updating( progress ) {}
		~CoreArchive()
		{
			if ( attached ) curl_multi_remove_handle( transfer, request );
			if ( transfer ) curl_multi_cleanup( transfer );
			if ( request ) curl_easy_cleanup( request );
			curl_slist_free_all( headers );
		}

		bool open( const std::string &url, const std::string &revision )
		{
			if ( !request || !transfer ) return false;
			if ( valid_etag( revision ) )
				headers = curl_slist_append( nullptr, ( "If-None-Match: " + revision ).c_str() );
			curl_easy_setopt( request, CURLOPT_URL, url.c_str() );
			curl_easy_setopt( request, CURLOPT_USERAGENT, "Attract-Mode-Plus" );
			curl_easy_setopt( request, CURLOPT_FOLLOWLOCATION, 1L );
			curl_easy_setopt( request, CURLOPT_FAILONERROR, 1L );
			curl_easy_setopt( request, CURLOPT_CONNECTTIMEOUT, 10L );
			curl_easy_setopt( request, CURLOPT_TIMEOUT, 60L );
			curl_easy_setopt( request, CURLOPT_NOSIGNAL, 1L );
			curl_easy_setopt( request, CURLOPT_HTTPHEADER, headers );
			curl_easy_setopt( request, CURLOPT_HEADERFUNCTION, &CoreArchive::header );
			curl_easy_setopt( request, CURLOPT_HEADERDATA, this );
			curl_easy_setopt( request, CURLOPT_WRITEFUNCTION, &CoreArchive::receive );
			curl_easy_setopt( request, CURLOPT_WRITEDATA, this );
			attached = curl_multi_add_handle( transfer, request ) == CURLM_OK;
			return attached;
		}

		long status() const
		{
			long code = 0;
			curl_easy_getinfo( request, CURLINFO_RESPONSE_CODE, &code );
			return code;
		}

		static std::size_t header( char *data, std::size_t size, std::size_t count, void *context )
		{
			auto &stream = *static_cast<CoreArchive *>( context );
			const std::string line( data, size * count );
			if ( line.compare( 0, 5, "HTTP/" ) == 0 ) stream.etag.clear();
			if ( lowercase( line.substr( 0, 5 ) ) == "etag:" )
			{
				const auto value = line.substr( 5 );
				stream.etag = trim( value.substr( 0, value.find_first_of( "\r\n" ) ) );
			}
			return size * count;
		}

		static std::size_t receive( char *data, std::size_t size, std::size_t count, void *context )
		{
			auto &stream = *static_cast<CoreArchive *>( context );
			if ( !stream.updating && stream.status() == 200 ) stream.updating = true;
			if ( stream.bytes.size() >= 65536 )
			{
				stream.paused = true;
				return CURL_WRITEFUNC_PAUSE;
			}
			stream.bytes.insert( stream.bytes.end(), data, data + size * count );
			return size * count;
		}

		static la_ssize_t read( struct archive *, void *context, const void **buffer )
		{
			auto &stream = *static_cast<CoreArchive *>( context );
			stream.bytes.clear();
			if ( stream.stop ) return -1;
			if ( stream.paused )
			{
				stream.paused = false;
				if ( curl_easy_pause( stream.request, CURLPAUSE_CONT ) != CURLE_OK ) return -1;
			}
			while ( stream.bytes.empty() && !stream.done )
			{
				int running = 0;
				if ( stream.stop || curl_multi_perform( stream.transfer, &running ) != CURLM_OK ) return -1;
				if ( !running )
				{
					stream.done = true;
					int remaining = 0;
					if ( const auto *result = curl_multi_info_read( stream.transfer, &remaining );
						result && result->data.result != CURLE_OK ) return -1;
				}
				else if ( stream.bytes.empty() && curl_multi_wait( stream.transfer, nullptr, 0, 100, nullptr ) != CURLM_OK )
					return -1;
			}
			*buffer = stream.bytes.data();
			return static_cast<la_ssize_t>( stream.bytes.size() );
		}
	};

	bool read_core_archive( struct archive *input, CoreFiles &content, CoreModules &modules,
		const std::atomic<bool> &stop )
	{
		std::set<std::string> names;
		struct archive_entry *entry;
		int status = ARCHIVE_EOF;
		bool found = false;
		while ( !stop && ( status = archive_read_next_header( input, &entry ) ) == ARCHIVE_OK )
		{
			const char *name = archive_entry_pathname_utf8( entry );
			if ( !name ) return false;
			const std::string full( name );
			const auto prefix = full.find( '/' );
			if ( prefix == std::string::npos ) continue;
			if ( full.compare( prefix+1, 5, "core/" ) != 0 )
			{
				if ( found ) break;
				continue;
			}
			found = true;
			if ( archive_entry_filetype( entry ) == AE_IFDIR ) continue;
			const auto relative = full.substr( prefix+6 );
			if ( relative.find( '\\' ) != std::string::npos ) return false;
			const auto path = fs::u8path( relative );
			if ( !valid_core_path( path ) || archive_entry_filetype( entry ) != AE_IFREG
				|| archive_entry_hardlink( entry ) || !names.insert( lowercase( relative ) ).second ) return false;
			auto part = path.begin();
			const auto top = part->u8string();
			if ( top[0] == '.' ) continue;
			CoreFiles *files = &content;
			if ( top == "modules" )
			{
				if ( ++part == path.end() ) return false;
				const auto module = (part++)->u8string();
				if ( !valid_name( module ) || part == path.end() ) return false;
				const auto version = (part++)->u8string();
				if ( FeModuleVersion::parse( version ).length != 3 || part == path.end() ) return false;
				files = &modules[module][version];
			}
			else if ( lowercase( top ) == "modules" || !content_entry( top ) ) return false;

			std::string data;
			char buffer[65536];
			la_ssize_t count;
			while ( ( count = archive_read_data( input, buffer, sizeof(buffer) ) ) > 0 )
				data.append( buffer, static_cast<std::size_t>( count ) );
			if ( count < 0 ) return false;
			files->emplace_back( path, std::move( data ) );
		}
		if ( stop || !found || ( status != ARCHIVE_OK && status != ARCHIVE_EOF ) ) return false;
		for ( const auto &[name, releases] : modules )
			for ( const auto &[version, files] : releases )
			{
				const auto entry = fs::u8path( "modules/" + name + '/' + version + "/module.nut" );
				if ( std::none_of( files.begin(), files.end(), [&]( const auto &file ) { return file.first == entry; } ) )
					return false;
			}
		return true;
	}

	void stage_core_file( const fs::path &target, const std::string &data )
	{
		fs::create_directories( target.parent_path() );
		if ( !write_text( target, data ) ) throw std::runtime_error( "Cannot write core file: " + target.u8string() );
	}

	bool same_core_file( const fs::path &path, const std::string &data )
	{
		std::error_code error;
		if ( !fs::is_regular_file( fs::symlink_status( path, error ) ) || fs::file_size( path ) != data.size() ) return false;
		std::ifstream input( path, std::ios::binary );
		return input && std::equal( std::istreambuf_iterator<char>( input ), {}, data.begin(), data.end() );
	}
#endif
}

#if defined(USE_LIBCURL) && defined(USE_LIBARCHIVE)
struct FeCore::UpdateSnapshot
{
	std::string revision;
	CoreFiles content;
	CoreModules modules;
};
#endif

FeModuleVersion FeModuleVersion::parse( const std::string &text )
{
	FeModuleVersion result;
	const char *first = text.data();
	const char *end = first + text.size();
	while ( first != end && result.length < 3 )
	{
		const auto parsed = std::from_chars( first, end, result.parts[result.length] );
		if ( parsed.ec != std::errc() || result.parts[result.length] < 0
			|| ( *first == '0' && parsed.ptr > first + 1 ) ) return {};
		++result.length;
		if ( parsed.ptr == end ) return result;
		if ( *parsed.ptr != '.' ) return {};
		first = parsed.ptr + 1;
	}
	return {};
}

bool FeModuleVersion::matches( const FeModuleVersion &release ) const
{
	if ( release.length != 3 ) return false;
	switch ( length )
	{
		case 0: return true;
		case 1: return release.parts[0] == parts[0];
		case 2: return release.parts[0] == parts[0] && release.parts[1] >= parts[1];
		case 3: return release.parts == parts;
	}
	return false;
}

std::string FeModuleVersion::str() const
{
	std::string result;
	for ( int i=0; i<length; ++i )
	{
		if ( i ) result += '.';
		result += std::to_string( parts[i] );
	}
	return result;
}

FeCore::FeCore( const std::string &profile, const std::string &bundled, const std::string &update_branch ) :
	m_profile( profile ),
	m_user_dir( profile + "user/" ),
	m_bundled( bundled.empty() ? fs::path() : fs::u8path( bundled ).lexically_normal() ),
#ifdef _WIN32
	m_managed( m_bundled.empty() ? fs::u8path( profile + "core" ) : m_bundled ),
#else
	m_managed( fs::u8path( profile + "core" ) ),
#endif
	m_update_branch( update_branch.empty() ? default_update_branch : update_branch )
{
	activate_updates();
}

FeCore::~FeCore()
{
	finish_update_check();
}

std::vector<std::string> FeCore::content_roots() const
{
	std::vector<std::string> roots{ m_user_dir, m_profile, directory( m_managed ) };
#ifndef SDL_PLATFORM_LINUX
	if ( !m_bundled.empty() && m_bundled != m_managed && !path_present( m_managed / content_revision_file ) )
		roots.push_back( directory( m_bundled ) );
#endif
	return roots;
}

bool FeCore::find( const std::string &path, std::string &result ) const
{
	for ( const auto &root : content_roots() )
		if ( path_exists( root + path ) )
		{
			result = root + path;
			return true;
		}
	return false;
}

std::string FeCore::revision_for( const std::string &path ) const
{
	if ( !within( fs::u8path( path ).lexically_normal(), m_managed ) ) return {};
	std::ifstream input( m_managed / content_revision_file, std::ios::binary );
	std::string revision;
	std::getline( input, revision );
	return revision;
}

bool FeCore::write_allowed( const std::string &path ) const
{
	std::error_code error;
	const auto resolved = fs::weakly_canonical( fs::absolute( fs::u8path( path ), error ), error );
	if ( error || resolved.empty() ) return false;
	for ( const auto &root : { m_managed, m_bundled } )
	{
		if ( root.empty() ) continue;
		const auto protected_root = fs::weakly_canonical( root, error );
		if ( error || within( resolved, protected_root ) || within( protected_root, resolved ) )
		{
			FeLog() << "Cannot modify core content: " << path << std::endl;
			return false;
		}
	}
	return true;
}

std::string FeCore::external_script_path( const std::string &path, const std::string &default_profile ) const
{
	std::error_code error;
	const auto absolute = fs::absolute( fs::u8path( path ), error );
	if ( error || !fs::is_regular_file( absolute, error ) ) return {};
	const auto normalized = absolute.lexically_normal();

	const char *base = SDL_GetBasePath();
	const std::string installation = base ? base : get_program_path();
	if ( installation.empty() ) return {};
	for ( const auto &root : { fs::u8path( m_profile ), m_managed, m_bundled,
		fs::u8path( default_profile ), fs::u8path( installation ) } )
	{
		if ( root.empty() ) continue;
		const auto absolute_root = fs::absolute( root, error ).lexically_normal();
		if ( error || within( normalized, absolute_root ) ) return {};
	}
	return absolute.u8string();
}

bool FeCore::managed_path( const fs::path &path ) const
{
	if ( !direct_path( path ) ) return false;
#ifndef _WIN32
	if ( !m_bundled.empty() )
	{
		std::error_code error;
		const auto bundled = fs::weakly_canonical( m_bundled, error );
		if ( error || within( fs::absolute( path ).lexically_normal(), bundled ) ) return false;
	}
#endif
	return true;
}

void FeCore::migrate()
{
	const auto user = fs::u8path( m_user_dir );
	const auto profile = fs::u8path( m_profile );
	const auto config = profile / "config";
	const auto backup = user / "migration-backup";
	const bool already_migrated = path_present( user / ".migrated" );
	if ( already_migrated && !path_present( config ) ) return;
	bool migrated = false;
	try
	{
		fs::create_directories( user );
		migrate_profile_config( config, user );
		if ( already_migrated ) return;
		std::set<std::string> known;
		if ( !m_bundled.empty() )
		{
			std::ifstream records( m_bundled / ".migration-fingerprints" );
			for ( std::string line; std::getline( records, line ); ) known.insert( line );
		}
		for ( const auto &module : children( profile / "modules" ) )
		{
			if ( !fs::is_directory( module ) || contains_link( module )
				|| !valid_name( module.filename().u8string() ) ) continue;
			for ( const auto &release : children( module ) )
			{
				if ( FeModuleVersion::parse( release.filename().u8string() ).length != 3
					|| !fs::is_regular_file( release / "module.nut" ) ) continue;
				const auto relative = release.lexically_relative( profile );
				const auto official = m_bundled / relative;
				if ( ( m_bundled.empty() || !path_present( official ) || !same_tree( release, official ) )
					&& !known.count( relative.generic_u8string() + '\t' + fingerprint( release ) ) ) continue;

				const auto target = m_managed / relative;
				const auto original = backup / relative;
				const auto staging = m_managed / "updates" / "import";
				if ( path_present( original ) || !managed_path( target ) || !managed_path( staging ) ) continue;
				if ( !path_present( target ) && ( m_bundled.empty() || !path_present( official ) ) )
				{
					fs::create_directories( m_managed );
					UpdateLock lock( m_managed );
					if ( !lock ) continue;
					fs::create_directories( target.parent_path() );
					fs::create_directories( staging.parent_path() );
					fs::remove_all( staging );
					fs::copy( release, staging, fs::copy_options::recursive );
					if ( !path_present( target ) ) fs::rename( staging, target );
					else fs::remove_all( staging );
					if ( fs::is_empty( staging.parent_path() ) ) fs::remove( staging.parent_path() );
				}
				fs::create_directories( original.parent_path() );
				fs::rename( release, original );
				migrated = true;
			}
			if ( fs::is_empty( module ) ) fs::remove( module );
		}
		auto folders = std::vector<std::string>( std::begin( content_folders ), std::end( content_folders ) );
		folders.insert( folders.end(), { "modules", "emulators", "cache", "stats", "scraper", "sounds", "overview", "history.idx" } );
		for ( const auto &category : folders )
		{
			const auto source = profile / category;
			const auto packages = children( source );
			std::set<std::string> overrides;
			for ( const auto &file : packages )
			{
				const auto name = file.filename();
				const auto official = m_bundled / category / name;
				const auto relative = category + '/' + name.u8string();
				if ( fs::is_symlink( fs::symlink_status( file ) ) ||
					( ( m_bundled.empty() || !path_present( official ) || !same_tree( file, official ) )
					&& !known.count( relative + '\t' + fingerprint( file ) ) ) )
					overrides.insert( name.stem().u8string() );
			}
			for ( const auto &file : packages )
			{
				const auto name = file.filename();
				const auto target = user / category / name;
				const auto original = backup / category / name;
				if ( path_present( original ) || contains_link( file ) ) continue;
				fs::create_directories( original.parent_path() );
				if ( !overrides.count( name.stem().u8string() ) )
					fs::rename( file, original );
				else
				{
					if ( !path_present( target ) )
					{
						fs::create_directories( target.parent_path() );
						const auto staging = backup / "copy";
						fs::remove_all( staging );
						fs::copy( file, staging, fs::copy_options::recursive | fs::copy_options::skip_symlinks );
						fs::rename( staging, target );
					}
					fs::rename( file, original );
				}
				migrated = true;
			}
			if ( path_present( source ) && fs::is_empty( source ) ) fs::remove( source );
		}
		for ( const auto *name : { "last_run.log", "rl_integration.txt" } )
			if ( path_present( profile / name ) && !path_present( user / name ) )
			{
				fs::rename( profile / name, user / name );
				migrated = true;
			}
		if ( migrated && !write_text( user / ".migrated", "4\n" ) )
			FeLog() << "Could not record core content migration" << std::endl;
	}
	catch ( const fs::filesystem_error &e )
	{
		FeLog() << "Cannot finish moving local content: " << e.what() << std::endl;
	}
}

int FeCore::bundled_major( const std::string &name, bool newest ) const
{
	if ( !m_bundled.empty() )
	{
		std::ifstream defaults( m_bundled / ".bundled-modules" );
		std::string module;
		int first, last;
		while ( defaults >> module >> first >> last )
			if ( module == name ) return newest ? last : first;
	}

	for ( const auto &root : { m_bundled, m_managed } )
	{
		if ( root.empty() ) continue;
		int major = -1;
		for ( const auto &version : children( root / "modules" / fs::u8path( name ) ) )
		{
			const auto release = FeModuleVersion::parse( version.filename().u8string() );
			if ( release.length != 3 ) continue;
			if ( major < 0 || ( newest ? release.parts[0] > major : release.parts[0] < major ) )
				major = release.parts[0];
		}
		if ( major >= 0 ) return major;
	}
	return -1;
}

bool FeCore::get_module( const std::string &name, const FeModuleVersion &request,
	bool newest_major, std::string &path, bool local_overrides, const std::string *loaded ) const
{
	if ( !valid_name( name ) ) return false;
	auto selection = request;
	if ( !selection.length )
	{
		const int major = bundled_major( name, newest_major );
		if ( major >= 0 ) selection = { { major, 0, 0 }, 1 };
	}
	if ( loaded && file_exists( *loaded ) )
	{
		const auto version = FeModuleVersion::parse( fs::u8path( *loaded ).parent_path().filename().u8string() );
		if ( selection.matches( version ) )
		{
			path = *loaded;
			return true;
		}
	}
	FeModuleVersion best;
	for ( const auto &root_name : content_roots() )
	{
		const auto root = fs::u8path( root_name );
		const bool local = root_name == m_user_dir || root_name == m_profile;
		if ( local && !local_overrides ) continue;
		for ( const auto &version : children( root / "modules" / fs::u8path( name ) ) )
		{
			const auto release = FeModuleVersion::parse( version.filename().u8string() );
			if ( !selection.matches( release ) || ( best.length && release.parts <= best.parts ) ) continue;
			const auto entry = version / "module.nut";
			if ( !file_exists( entry.u8string() ) ) continue;
			best = release;
			path = entry.u8string();
		}
		if ( local && best.length ) return true;
	}
	return best.length != 0;
}

fs::path FeCore::update_path( const char *name ) const
{
	return m_managed / "updates" / ( m_update_branch == default_update_branch ? name : m_update_branch + '-' + name );
}

bool FeCore::needs_initial_install() const
{
#ifdef SDL_PLATFORM_LINUX
	if ( path_present( m_managed / content_revision_file ) ) return false;
	for ( const auto &entry : children( m_managed ) )
		if ( content_entry( entry.filename().u8string() ) ) return false;
	return true;
#else
	return false;
#endif
}

void FeCore::stage_bundled_content()
{
#ifdef SDL_PLATFORM_LINUX
	if ( !needs_initial_install() || m_bundled.empty() ) return;
	const auto pending = update_path( "pending" );
	const auto work = update_path( "download" );
	if ( !managed_path( pending ) || !managed_path( work ) ) return;
	try
	{
		if ( !fs::is_directory( m_bundled ) ) return;
		fs::create_directories( m_managed );
		UpdateLock lock( m_managed );
		if ( !lock || !needs_initial_install() || path_present( pending / content_revision_file ) ) return;
		fs::remove_all( work );

		std::ostringstream record;
		record << '\n';
		for ( const auto &entry : fs::recursive_directory_iterator( m_bundled ) )
		{
			if ( entry.is_symlink() || !entry.is_regular_file() ) continue;
			const auto path = entry.path().lexically_relative( m_bundled );
			if ( !content_entry( path.begin()->u8string() ) ) continue;
			if ( !valid_core_path( path ) ) throw std::runtime_error( "Invalid bundled core path: " + path.u8string() );
			const auto target = work / path;
			fs::create_directories( target.parent_path() );
			fs::copy_file( entry.path(), target );
			record << path.generic_u8string() << '\n';
		}
		if ( !write_text( work / content_revision_file, record.str() ) )
			throw std::runtime_error( "Cannot write the bundled core revision" );
		fs::remove_all( pending );
		fs::rename( work, pending );
	}
	catch ( const std::exception &e )
	{
		FeLog() << "Cannot copy bundled core content: " << e.what() << std::endl;
	}
#endif
}

bool FeCore::activate_updates()
{
	if ( update_running() ) return false;
	const bool files_changed = m_reload_needed.exchange( false );
	const auto pending = update_path( "pending" );
	const auto marker = pending / content_revision_file;
	if ( !managed_path( pending ) || !path_present( marker ) ) return files_changed;
	try
	{
		UpdateLock lock( m_managed );
		if ( !lock || !path_present( marker ) ) return files_changed;
		if ( contains_link( pending ) ) throw std::runtime_error( "Link in staged core update" );
		std::string revision;
		std::vector<fs::path> files;
		if ( !read_content_revision( marker, revision, files ) ) throw std::runtime_error( "Invalid staged core revision" );
		for ( const auto &path : files )
		{
			std::error_code error;
			if ( !content_entry( path.begin()->u8string() ) ||
				( !fs::is_regular_file( pending / path, error ) && !fs::is_regular_file( m_managed / path, error ) ) )
				throw std::runtime_error( "Missing or invalid core update file: " + path.u8string() );
		}
		const auto obsolete = obsolete_core_entries( m_managed, files );
		for ( const auto &path : obsolete )
			if ( contains_link( path ) ) throw std::runtime_error( "Link in core content: " + path.u8string() );
		for ( const auto &path : obsolete ) fs::remove_all( path );
		for ( const auto &path : files )
		{
			if ( !path_present( pending / path ) ) continue;
			const auto target = m_managed / path;
			fs::create_directories( target.parent_path() );
			fs::rename( pending / path, target );
		}
		finish_core_update( pending, m_managed );
	}
	catch ( const std::exception &e )
	{
		FeLog() << "Cannot install core update: " << e.what() << std::endl;
	}
	return true;
}

void FeCore::start_update_check( const std::string &module, const FeModuleVersion &version )
{
#if defined(USE_LIBCURL) && defined(USE_LIBARCHIVE)
	if ( m_stop || update_running() || ( !module.empty() && !valid_name( module ) ) ) return;
	m_update_progress = 0;
	m_check = std::async( std::launch::async, [this, module, version]
	{
		stage_updates( module, version );
		m_updating = false;
	} );
#endif
}

bool FeCore::update_running() const
{
	return m_check.valid() && m_check.wait_for( std::chrono::seconds( 0 ) ) != std::future_status::ready;
}

void FeCore::finish_update_check()
{
	m_stop = true;
	if ( m_check.valid() ) m_check.wait();
}

#if defined(USE_LIBCURL) && defined(USE_LIBARCHIVE)
const FeCore::UpdateSnapshot *FeCore::get_update_snapshot( const std::string &current )
{
	if ( m_snapshot || m_stop ) return m_snapshot.get();

	FeDebug() << "Checking core updates from GitHub branch " << m_update_branch << std::endl;
	CoreArchive stream( m_stop, m_updating );
	const auto url = "https://codeload.github.com/oomek/attractplus/tar.gz/refs/heads/" + url_escape( m_update_branch );
	if ( !stream.open( url, current ) ) return nullptr;
	std::unique_ptr<archive, decltype(&archive_read_free)> input( archive_read_new(), archive_read_free );
	archive_read_support_filter_gzip( input.get() );
	archive_read_support_format_tar( input.get() );
	const auto opened = archive_read_open( input.get(), &stream, nullptr, &CoreArchive::read, nullptr );
	if ( stream.status() == 304 )
	{
		FeDebug() << "Core content is up to date" << std::endl;
		return nullptr;
	}

	auto snapshot = std::make_unique<UpdateSnapshot>();
	if ( opened != ARCHIVE_OK || stream.status() != 200
		|| !read_core_archive( input.get(), snapshot->content, snapshot->modules, m_stop ) )
	{
		if ( !m_stop ) FeLog() << "Cannot read core archive from GitHub branch " << m_update_branch
			<< " (HTTP " << stream.status() << ")" << std::endl;
		return nullptr;
	}
	if ( valid_etag( stream.etag ) ) snapshot->revision = stream.etag;
	m_snapshot = std::move( snapshot );
	return m_snapshot.get();
}
#endif

void FeCore::stage_updates( const std::string &required_module, const FeModuleVersion &required_version )
{
#if defined(USE_LIBCURL) && defined(USE_LIBARCHIVE)
	try
	{
		std::string revision;
		std::vector<fs::path> files;
		const auto revision_file = m_managed / content_revision_file;
		const bool current = read_content_revision( revision_file, revision, files )
			&& std::all_of( files.begin(), files.end(), [this]( const fs::path &path )
				{ return fs::is_regular_file( m_managed / path ); } );
		const auto *update = get_update_snapshot( required_module.empty() && current ? revision : std::string() );
		if ( !update || m_stop ) return;

		const auto pending = update_path( "pending" );
		const auto work = update_path( "download" );
		const auto staging = pending.parent_path();
		if ( !managed_path( pending ) || !managed_path( work ) ) return;
		fs::create_directories( m_managed );
		UpdateLock lock( m_managed );
		if ( !lock ) return;
		fs::remove_all( work );
		if ( path_present( staging ) && fs::is_empty( staging ) ) fs::remove( staging );

		std::map<std::string, const CoreFiles::value_type *> expected;
		for ( const auto &file : update->content ) expected.emplace( core_path_key( file.first ), &file );
		for ( const auto &[module, releases] : update->modules )
		{
			std::map<int, FeModuleVersion> latest;
			for ( const auto &release : releases )
			{
				const auto version = FeModuleVersion::parse( release.first );
				auto &candidate = latest[version.parts[0]];
				if ( !candidate.length || candidate.parts < version.parts ) candidate = version;
			}
			for ( const auto &[release, members] : releases )
			{
				const auto version = FeModuleVersion::parse( release );
				const bool newest = version.parts == latest.at( version.parts[0] ).parts;
				const bool exact = module == required_module && required_version.length == 3 && required_version.matches( version );
				const auto path = fs::path( "modules" ) / fs::u8path( module ) / release;
				std::error_code error;
				if ( !newest && !exact && !fs::is_directory( fs::symlink_status( m_managed / path, error ) )
					&& ( m_bundled.empty() || m_bundled == m_managed || !fs::is_directory( fs::symlink_status( m_bundled / path, error ) ) ) ) continue;
				for ( const auto &file : members ) expected.emplace( core_path_key( file.first ), &file );
			}
		}

		files.clear();
		std::ostringstream updated;
		updated << update->revision << '\n';
		std::vector<const CoreFiles::value_type *> staged_files;
		for ( const auto &[key, entry] : expected )
		{
			files.push_back( entry->first );
			updated << entry->first.generic_u8string() << '\n';
			if ( !same_core_file( m_managed / entry->first, entry->second ) ) staged_files.push_back( entry );
		}

		const bool defer = !obsolete_core_entries( m_managed, files ).empty()
			|| std::any_of( staged_files.begin(), staged_files.end(), [this]( const auto *file )
				{ return path_present( m_managed / file->first ); } );
		const auto record = updated.str();
		if ( !defer && staged_files.empty() && !path_present( pending ) && same_core_file( revision_file, record ) ) return;
		m_updating = true;
		std::size_t staged = 0;
		for ( const auto *file : staged_files )
		{
			stage_core_file( work / file->first, file->second );
			m_update_progress = static_cast<int>( std::min<std::size_t>( 99, ++staged * 100 / staged_files.size() ) );
		}
		stage_core_file( work / content_revision_file, record );

		if ( !m_stop )
		{
			if ( contains_link( pending ) ) throw std::runtime_error( "Link in staged core update" );
			fs::remove_all( pending );
			fs::rename( work, pending );
			move_missing_files( pending, m_managed, pending / content_revision_file );
			if ( !defer ) finish_core_update( pending, m_managed );
			if ( defer || !staged_files.empty() ) m_reload_needed = true;
			m_update_progress = 100;
		}
		fs::remove_all( work );
		if ( path_present( staging ) && fs::is_empty( staging ) ) fs::remove( staging );
	}
	catch ( const std::exception &e )
	{
		FeLog() << "Core update check failed: " << e.what() << std::endl;
	}
#endif
}
