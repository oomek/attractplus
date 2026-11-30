#include "fe_core.hpp"
#include "fe_base.hpp"
#include "fe_util.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <map>
#include <set>
#include <SDL3/SDL_stdinc.h>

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
	const char *const content_folders[] = {
		"intro", "layouts", "loader", "menu-art", "plugins", "romlists", "screensaver", "templates"
	};

	bool valid_name( const std::string &name )
	{
		return !name.empty() && name != "." && name != ".."
			&& name.find_first_not_of( "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._-" ) == std::string::npos;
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

}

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

FeCore::FeCore( const std::string &profile, const std::string &bundled ) :
	m_profile( profile ),
	m_user_dir( profile + "user/" ),
	m_bundled( bundled.empty() ? fs::path() : fs::u8path( bundled ).lexically_normal() ),
#ifdef _WIN32
	m_managed( m_bundled.empty() ? fs::u8path( profile + "core" ) : m_bundled )
#else
	m_managed( fs::u8path( profile + "core" ) )
#endif
{
}

std::vector<std::string> FeCore::content_roots() const
{
	std::vector<std::string> roots{ m_user_dir, m_profile, directory( m_managed ) };
	if ( !m_bundled.empty() && m_bundled != m_managed )
		roots.push_back( directory( m_bundled ) );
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
