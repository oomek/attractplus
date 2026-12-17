// Wizzard component downloads. Package policy and emulator matching live in the script.
#ifndef FE_WIZZARD_PACKAGE_HPP
#define FE_WIZZARD_PACKAGE_HPP

#include "fe_util.hpp"
#include "nowide/fstream.hpp"
#include <archive.h>
#include <archive_entry.h>
#include <curl/curl.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <stdexcept>

namespace FeWizzardPackage
{
	namespace fs = std::filesystem;

	inline bool ends_with( const std::string &value, const std::string &suffix )
	{
		return value.size() > suffix.size() &&
			value.compare( value.size() - suffix.size(), suffix.size(), suffix ) == 0;
	}

	inline std::string architecture( const fs::path &file )
	{
		nowide::ifstream in( file.u8string(), std::ios::binary );
		std::array<unsigned char, 64> b{};
		if ( !in.read( reinterpret_cast<char *>( b.data() ), b.size() ) ) return {};
		const auto word = [&]( int offset, bool little, int n )
		{
			uint32_t result = 0;
			for ( int i = 0; i < n; ++i )
				result = ( result << 8 ) | b[offset + ( little ? n - i - 1 : i )];
			return result;
		};
		if ( b[0] == 'M' && b[1] == 'Z' )
		{
			const auto pe = word( 60, true, 4 );
			if ( pe > 1024 * 1024 || !in.seekg( pe ) ||
				!in.read( reinterpret_cast<char *>( b.data() ), 6 ) || word( 0, true, 4 ) != 0x4550 ) return {};
			switch ( word( 4, true, 2 ) )
			{
				case 0x014c: return "x86";
				case 0x8664: return "x86_64";
				case 0xaa64: return "arm64";
			}
		}
		else if ( word( 0, false, 4 ) == 0x7f454c46 && ( b[5] == 1 || b[5] == 2 ) )
		{
			switch ( word( 18, b[5] == 1, 2 ) )
			{
				case 3: return "x86";
				case 62: return "x86_64";
				case 183: return "aarch64";
				case 40: return "armhf";
			}
		}
		else
		{
			switch ( word( 0, false, 4 ) )
			{
				case 0xcafebabe:
				case 0xcafebabf: return "universal";
				case 0xcffaedfe:
				case 0xfeedfacf:
					switch ( word( 4, b[0] == 0xcf, 4 ) )
					{
						case 0x01000007: return "x86_64";
						case 0x0100000c: return "arm64";
					}
			}
		}
		return {};
	}

	struct Transfer
	{
		std::atomic<bool> cancel{ false };
		std::atomic<unsigned> percent{ 0 };
	};

	struct Response
	{
		std::string body;
		std::size_t limit;
	};

	inline std::string fetch( const std::string &url, std::size_t limit, Transfer &transfer, bool optional = false )
	{
		if ( url.compare( 0, 8, "https://" ) != 0 || url.size() > 1024 ||
			url.find_first_of( "\\\r\n\t #" ) != std::string::npos )
			throw std::runtime_error( "Component packages require a valid HTTPS URL" );
		if ( transfer.cancel ) throw std::runtime_error( "Cancelled" );
		std::unique_ptr<CURL, decltype( &curl_easy_cleanup )> curl( curl_easy_init(), curl_easy_cleanup );
		if ( !curl ) throw std::runtime_error( "Could not start a component download" );
		Response response{ {}, limit };
		auto handle = curl.get();
		transfer.percent = 0;
		curl_easy_setopt( handle, CURLOPT_URL, url.c_str() );
		curl_easy_setopt( handle, CURLOPT_USERAGENT, "Attract-Mode-Plus" );
		curl_easy_setopt( handle, CURLOPT_NOSIGNAL, 1L );
		curl_easy_setopt( handle, CURLOPT_CONNECTTIMEOUT, 10L );
		curl_easy_setopt( handle, CURLOPT_TIMEOUT, 180L );
		curl_easy_setopt( handle, CURLOPT_FOLLOWLOCATION, 0L );
		curl_easy_setopt( handle, CURLOPT_NOPROGRESS, 0L );
		curl_easy_setopt( handle, CURLOPT_XFERINFODATA, &transfer );
		curl_easy_setopt( handle, CURLOPT_XFERINFOFUNCTION,
			+[]( void *data, curl_off_t total, curl_off_t have, curl_off_t, curl_off_t ) -> int
			{
				auto &progress = *static_cast<Transfer *>( data );
				if ( total > 0 && have <= total )
					progress.percent = static_cast<unsigned>( 100.0 * have / total );
				return progress.cancel ? 1 : 0;
			} );
		curl_easy_setopt( handle, CURLOPT_WRITEDATA, &response );
		curl_easy_setopt( handle, CURLOPT_WRITEFUNCTION,
			+[]( char *data, std::size_t size, std::size_t count, void *user ) -> std::size_t
			{
				auto &out = *static_cast<Response *>( user );
				if ( !size || count > ( out.limit - out.body.size() ) / size ) return 0;
				try { out.body.append( data, size * count ); }
				catch ( ... ) { return 0; }
				return size * count;
			} );
		const auto result = curl_easy_perform( handle );
		long status = 0;
		curl_easy_getinfo( handle, CURLINFO_RESPONSE_CODE, &status );
		if ( transfer.cancel ) throw std::runtime_error( "Cancelled" );
		if ( result == CURLE_OK && optional && ( status == 404 || status == 410 ) ) return {};
		if ( result != CURLE_OK || status != 200 || response.body.empty() )
			throw std::runtime_error( "Component download failed (" +
				( result == CURLE_OK ? "HTTP " + std::to_string( status ) :
					std::string( curl_easy_strerror( result ) ) ) + ")" );
		return std::move( response.body );
	}

	template <typename Visitor>
	void visit_zip( const std::string &bytes, const Transfer &transfer, Visitor visitor )
	{
		std::unique_ptr<archive, decltype( &archive_read_free )> zip( archive_read_new(), archive_read_free );
		if ( !zip || archive_read_support_format_zip( zip.get() ) != ARCHIVE_OK ||
			archive_read_open_memory( zip.get(), bytes.data(), bytes.size() ) != ARCHIVE_OK )
			throw std::runtime_error( "Invalid component ZIP" );
		archive_entry *entry = nullptr;
		int count = 0;
		for ( int result; ( result = archive_read_next_header( zip.get(), &entry ) ) != ARCHIVE_EOF; )
		{
			if ( transfer.cancel ) throw std::runtime_error( "Cancelled" );
			if ( result != ARCHIVE_OK || ++count > 4096 )
				throw std::runtime_error( "Invalid component ZIP member list" );
			const char *name = archive_entry_pathname( entry );
			if ( name && archive_entry_filetype( entry ) == AE_IFREG && !archive_entry_hardlink( entry ) &&
				!archive_entry_symlink( entry ) && std::string( name ).find_first_of( "/\\:" ) == std::string::npos )
				visitor( zip.get(), entry, std::string( name ) );
		}
	}

	inline std::string extract( archive *zip, archive_entry *entry, std::size_t limit )
	{
		const auto length = archive_entry_size( entry );
		if ( length <= 0 || static_cast<uint64_t>( length ) > limit )
			throw std::runtime_error( "Invalid component ZIP member size" );
		std::string bytes( static_cast<std::size_t>( length ), '\0' );
		std::size_t offset = 0;
		while ( offset < bytes.size() )
		{
			const auto n = archive_read_data( zip, bytes.data() + offset, bytes.size() - offset );
			if ( n <= 0 ) throw std::runtime_error( "Could not unpack component ZIP" );
			offset += static_cast<std::size_t>( n );
		}
		char leftover;
		if ( archive_read_data( zip, &leftover, 1 ) != 0 )
			throw std::runtime_error( "Component ZIP did not pass its integrity check" );
		return bytes;
	}

	inline bool occupied( const fs::path &path )
	{
		const auto type = fs::symlink_status( path ).type();
		return type != fs::file_type::not_found;
	}

	// Reserve a private staging directory on the target volume, then publish without replacing any file.
	inline bool publish( const fs::path &target, const std::string &bytes )
	{
		if ( occupied( target ) ) return false;
		const auto directory = target.parent_path();
		if ( !FeUtil::plain_directory( directory ) )
			throw std::runtime_error( "Component directory is missing or not a regular directory: " + directory.u8string() );
		const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
		const auto temp = directory / ( ".wizzard-package-" + std::to_string( stamp ) );
		if ( !fs::create_directory( temp ) ) throw std::runtime_error( "Could not stage component file" );
		struct Cleanup
		{
			fs::path dir;
			~Cleanup()
			{
				std::error_code error;
				fs::remove( dir / "component", error );
				fs::remove( dir, error );
			}
		} cleanup{ temp };
		const auto staged = temp / "component";
		nowide::ofstream file( staged.u8string(), std::ios::binary );
		file.write( bytes.data(), bytes.size() );
		file.close();
		if ( !file ) throw std::runtime_error( "Could not write component file" );
		std::error_code error;
#ifdef _WIN32
		if ( MoveFileExW( staged.c_str(), target.c_str(), 0 ) == 0 )
		{
			if ( GetLastError() == ERROR_ALREADY_EXISTS || GetLastError() == ERROR_FILE_EXISTS ) return false;
			throw std::runtime_error( "Could not publish component file: " + target.u8string() );
		}
#else
		fs::create_hard_link( staged, target, error );
		if ( error == std::errc::file_exists ) return false;
		if ( error ) throw std::runtime_error( "Could not publish component file: " + target.u8string() );
#endif
		return true;
	}
}

#endif

