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

#include "fe_wizzard.hpp"
#include "fe_vm.hpp"
#include "fe_overlay.hpp"
#include "fe_window.hpp"
#include "fe_settings.hpp"
#include "fe_torrent.hpp"
#include "fe_util.hpp"
#include "fe_util_sq.hpp"

#ifdef USE_LIBCURL
#include "fe_net.hpp"
#include "stb_image.h"
#include <curl/curl.h>
#endif

#include <sqrat.h>
#include <sqstdblob.h>
#include <sqstdio.h>
#include <sqstdmath.h>
#include <sqstdstring.h>
#include "rapidjson/document.h"
#include "rapidjson/stringbuffer.h"
#include "rapidjson/writer.h"
#include "nowide/fstream.hpp"
#include "nowide/cstdlib.hpp"

#if defined(USE_LIBCURL) && defined(USE_LIBARCHIVE)
#include "fe_wizzard_package.hpp"
#include <cereal/archives/binary.hpp>
#include <cereal/types/map.hpp>
#include <cereal/types/set.hpp>
#include <cereal/types/string.hpp>
#include <cereal/types/utility.hpp>
#include <cereal/types/vector.hpp>
#include <expat.h>
#include <SDL3/SDL_process.h>
#ifdef SDL_PLATFORM_MACOS
#include <sys/sysctl.h>
#endif
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <filesystem>
#include <future>
#include <map>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <utility>
#include <vector>


extern const char *FE_DISPLAYS_FILE;

namespace
{
	constexpr std::size_t wizzard_max_bytes = 1024 * 1024;

	bool read_wizzard_index( const std::string &path, rapidjson::Document &index )
	{
		std::error_code error;
		if ( !std::filesystem::exists( std::filesystem::u8path( path ), error ) )
		{
			index.SetObject();
			return !error;
		}
		nowide::ifstream input( path.c_str(), std::ios::binary );
		if ( !input ) return false;
		const std::string text( ( std::istreambuf_iterator<char>( input ) ), {} );
		index.Parse<rapidjson::kParseIterativeFlag>( text.data(), text.size() );
		return !input.bad() && !index.HasParseError() && index.IsObject();
	}

	bool read_wizzard_index( const FeSettings &settings, rapidjson::Document &index )
	{
		return read_wizzard_index( settings.get_user_dir() + FE_CFG_SUBDIR + "wizzard.json", index );
	}

	void push_wizzard_json( HSQUIRRELVM vm, const rapidjson::Value &value, int depth = 0, bool scalars = false )
	{
		if ( depth < 16 && value.IsObject() )
		{
			sq_newtable( vm );
			for ( auto member = value.MemberBegin(); member != value.MemberEnd(); ++member )
			{
				sq_pushstring( vm, member->name.GetString(), member->name.GetStringLength() );
				push_wizzard_json( vm, member->value, depth + 1, scalars );
				sq_newslot( vm, -3, SQFalse );
			}
		}
		else if ( depth < 16 && value.IsArray() )
		{
			sq_newarray( vm, 0 );
			for ( const auto &entry : value.GetArray() )
			{
				push_wizzard_json( vm, entry, depth + 1, scalars );
				sq_arrayappend( vm, -2 );
			}
		}
		else if ( value.IsString() )
			sq_pushstring( vm, value.GetString(), value.GetStringLength() );
		else if ( scalars && value.IsBool() )
			sq_pushbool( vm, value.GetBool() );
		else if ( scalars && value.IsInt64() )
			sq_pushinteger( vm, static_cast<SQInteger>( value.GetInt64() ) );
		else if ( scalars && value.IsDouble() )
			sq_pushfloat( vm, static_cast<SQFloat>( value.GetDouble() ) );
		else
			sq_pushnull( vm );
	}

	bool read_wizzard_json( const Sqrat::Object &object, rapidjson::Value &value,
		rapidjson::Document::AllocatorType &allocator, int depth = 0, bool scalars = false )
	{
		if ( depth >= 16 ) return false;
		if ( object.GetType() == OT_STRING )
		{
			const auto text = object.Cast<std::string>();
			value.SetString( text.data(), text.size(), allocator );
			return true;
		}
		if ( scalars )
		{
			switch ( object.GetType() )
			{
			case OT_NULL: value.SetNull(); return true;
			case OT_BOOL: value.SetBool( object.Cast<bool>() ); return true;
			case OT_INTEGER: value.SetInt64( object.Cast<SQInteger>() ); return true;
			case OT_FLOAT: value.SetDouble( object.Cast<SQFloat>() ); return true;
			default: break;
			}
		}
		if ( object.GetType() != OT_TABLE && object.GetType() != OT_ARRAY ) return false;
		if ( object.GetType() == OT_TABLE ) value.SetObject();
		else value.SetArray();
		Sqrat::Object::iterator entry;
		while ( object.Next( entry ) )
		{
			rapidjson::Value child;
			const auto vm = object.GetVM();
			if ( !read_wizzard_json( Sqrat::Object( entry.getValue(), vm ), child, allocator, depth + 1, scalars ) )
				return false;
			if ( value.IsArray() )
				value.PushBack( child, allocator );
			else
			{
				rapidjson::Value key;
				if ( !read_wizzard_json( Sqrat::Object( entry.getKey(), vm ), key, allocator, depth + 1 ) || !key.IsString() )
					return false;
				value.AddMember( key, child, allocator );
			}
		}
		return true;
	}

	std::string wizzard_field( const rapidjson::Value &value, const char *name )
	{
		if ( !value.IsObject() ) return {};
		const auto field = value.FindMember( name );
		if ( field == value.MemberEnd() || !field->value.IsString() ) return {};
		return { field->value.GetString(), field->value.GetStringLength() };
	}

	bool wizzard_id( const std::string &id )
	{
		return !id.empty() && id.size() <= 100
			&& id.find_first_not_of( "abcdefghijklmnopqrstuvwxyz0123456789-" ) == std::string::npos;
	}

	bool wizzard_line( const std::string &text )
	{
		return text.find_first_of( "\r\n" ) == std::string::npos && text.find( '\0' ) == std::string::npos;
	}

	bool wizzard_launch_token( const std::string &name, const char *extra )
	{
		const std::string chars = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";
		return !name.empty() && name.size() <= 128 && chars.find( name.front() ) != std::string::npos
			&& name.find_first_not_of( chars + extra ) == std::string::npos;
	}

	bool wizzard_filename( const std::string &filename, std::string &name )
	{
		if ( filename.size() <= 4 || lowercase( filename.substr( filename.size() - 4 ) ) != ".nut" )
			return false;

		name = filename.substr( 0, filename.size() - 4 );
		return FeUtil::safe_relative_path( name ) && name.find( '/' ) == std::string::npos;
	}

	bool read_wizzard( FeSettings &settings, const std::string &source,
		std::string &filename, std::string &name, std::string &script )
	{
		const auto scheme = source.find( "://" );
		if ( scheme != std::string::npos && scheme > 1 )
		{
			const auto protocol = lowercase( source.substr( 0, scheme ) );
			if ( protocol != "http" && protocol != "https" ) return false;

#ifdef USE_LIBCURL
			const auto path = source.substr( 0, source.find_first_of( "?#" ) );
			if ( path.find( '/', scheme + 3 ) == std::string::npos ) return false;
			filename = path_filename( path );
			int length = 0;
			char *decoded = curl_easy_unescape( nullptr, filename.c_str(), 0, &length );
			if ( !decoded ) return false;
			filename.assign( decoded, length );
			curl_free( decoded );
			if ( filename.find_first_of( "/\\\r\n" ) != std::string::npos
				|| filename.find( '\0' ) != std::string::npos || !wizzard_filename( filename, name ) )
				return false;

			FeNetTask task( source, 0 );
			if ( !task.do_task( nullptr, 10, wizzard_max_bytes ) ) return false;
			int id;
			task.grab_result( id, script );
			return true;
#else
			FeLog() << "Wizzard URLs require libcurl." << std::endl;
			return false;
#endif
		}

		const std::string path = clean_path( source );
		filename = std::filesystem::u8path( path ).filename().u8string();
		if ( !wizzard_filename( filename, name ) ) return false;

		const auto external = settings.core().external_script_path( path,
#ifdef SDL_PLATFORM_WINDOWS
			""
#else
			clean_path( FE_DEFAULT_CFG_PATH )
#endif
		);
		if ( external.empty() ) return false;

		nowide::ifstream input( external.c_str(), std::ios::binary );
		if ( !input ) return false;
		script.resize( wizzard_max_bytes + 1 );
		input.read( script.data(), script.size() );
		script.resize( input.gcount() );
		return input.eof() && !input.bad() && script.size() <= wizzard_max_bytes;
	}
}

class FeWizzard final : public FeWizzardMenu
{
	enum class MenuAction { Default, Root, Stay };

	class Menu : public FeBaseConfigMenu
	{
		struct Item
		{
			std::string label;
			Sqrat::Object action;
			std::unique_ptr<Menu> submenu;
			std::optional<bool> selected;
		};

		FeWizzard &m_wizzard;
		std::string m_title;
		std::vector<Item> m_items;
		Sqrat::Object m_source;
		Sqrat::Object m_on_back;
		int m_depth;

	public:
		Menu( FeWizzard &wizzard, const std::string &title, int depth = 0 )
			: m_wizzard( wizzard ), m_title( title ), m_depth( depth ) {}
		void set_source( const Sqrat::Object &source ) { m_source = source; }

		bool read( const Sqrat::Object &items )
		{
			if ( items.GetType() != OT_ARRAY || m_depth >= 16 ) return false;
			const Sqrat::Array array( items );
			for ( SQInteger i = 0, size = array.Length(); i < size; ++i )
			{
				const auto entry = array.GetSlot( i );
				if ( entry.GetType() != OT_TABLE ) return false;
				const auto label = entry.GetSlot( "label" );
				const auto action = entry.GetSlot( "action" );
				const auto children = entry.GetSlot( "items" );
				const auto selected = entry.GetSlot( "selected" );
				const auto on_back = entry.GetSlot( "on_back" );
				if ( !on_back.IsNull() && ( children.IsNull() ||
					( on_back.GetType() != OT_CLOSURE && on_back.GetType() != OT_NATIVECLOSURE ) ) ) return false;
				if ( label.GetType() != OT_STRING || ( !action.IsNull() && !children.IsNull() ) ) return false;

				Item item;
				item.label = label.Cast<std::string>();
				if ( item.label.empty() ) return false;
				if ( selected.GetType() == OT_BOOL ) item.selected = selected.Cast<bool>();
				else if ( !selected.IsNull() ) return false;
				if ( !action.IsNull() )
				{
					if ( action.GetType() != OT_CLOSURE && action.GetType() != OT_NATIVECLOSURE ) return false;
					item.action = action;
				}
				else if ( !children.IsNull() )
				{
					if ( children.GetType() != OT_ARRAY && children.GetType() != OT_CLOSURE
						&& children.GetType() != OT_NATIVECLOSURE ) return false;
					item.submenu = std::make_unique<Menu>( m_wizzard, item.label, m_depth + 1 );
					item.submenu->set_source( children );
					item.submenu->m_on_back = on_back;
				}
				m_items.push_back( std::move( item ) );
			}
			return true;
		}

		void get_options( FeConfigContext &ctx ) override
		{
			m_items.clear();
			if ( !m_source.IsNull() )
			{
				auto items = m_source.GetType() == OT_ARRAY ? m_source : m_wizzard.call_items( m_source );
				if ( !read( items ) )
				{
					FeLog() << "Invalid Wizzard menu: " << m_title << std::endl;
					m_items.clear();
				}
			}
			const bool has_pills = std::any_of( m_items.begin(), m_items.end(),
				[]( const Item &item ) { return item.selected.has_value(); } );
			ctx.set_style( has_pills ? FeConfigContext::EditList : FeConfigContext::SelectionList, m_title );
			for ( const auto &item : m_items )
			{
				auto *option = ctx.add_opt( item.submenu || !item.action.IsNull() ? Opt::MENU : Opt::INFO, item.label,
					item.selected ? std::string( *item.selected ? FE_YES_ICON : FE_NO_ICON ) : std::string() );
				option->value_read_only = item.submenu && item.selected.has_value();
			}
			FeBaseConfigMenu::get_options( ctx );
		}

		bool on_option_select( FeConfigContext &ctx, FeBaseConfigMenu *&submenu ) override
		{
			if ( ctx.curr_opt().type == Opt::DEFAULTEXIT && !m_on_back.IsNull() )
			{
				const auto result = m_wizzard.run_action( m_on_back, std::nullopt );
				ctx.return_to_wizzard = result == MenuAction::Root;
				return result != MenuAction::Stay;
			}
			if ( ctx.curr_opt().type != Opt::MENU ) return true;
			auto &item = m_items[ctx.curr_sel];
			if ( item.submenu ) submenu = item.submenu.get();
			else
			{
				ctx.return_to_wizzard = m_wizzard.run_action( item.action, item.selected ) == MenuAction::Root;
				ctx.update_req = item.selected.has_value();
			}
			return true;
		}
	};

	// Squirrel references must be destroyed before the VM.
	std::unique_ptr<SQVM, decltype( &sq_close )> m_vm{ sq_open( 1024 ), sq_close };
	FeOverlay &m_overlay;
	FeWindow &m_window;
	FeSettings &m_settings;
	const std::string m_name;
	const std::filesystem::path m_cache = std::filesystem::absolute( std::filesystem::u8path( m_settings.get_user_dir() ) )
		/ FE_CACHE_SUBDIR / std::filesystem::u8path( lowercase( m_name ) );
	const bool m_local;
	struct SignalHandler
	{
		Sqrat::Object environment;
		std::string name;
	};

	std::vector<std::shared_ptr<SignalHandler>> m_signal_handlers;
	std::optional<Sqrat::Function> m_tick;
	FeClock m_clock;
	bool m_allow_dialog = false;
	bool m_running_action = false;
	bool m_settings_changed = false;
	bool m_cancelled = false;
	bool m_progress_active = false;
	std::string m_progress_title, m_progress_detail;
	std::string m_status_text;
	bool m_status_changed = false;
	int m_progress_percent = 0;
	Menu m_menu;

	bool confirm_firmware( const std::string &destination )
	{
		if ( !m_local || m_progress_active || !m_window.isOpen() ) return false;
		const int selection = m_overlay.common_list_dialog(
			"Install verified firmware?\nRequested by: " + m_name + "\n" + destination,
			{ "Install", "Cancel" }, 1, 1 );
		m_overlay.clear_menu_command();
		if ( selection == FeOverlay::ExitToDesktop ) m_window.close();
		return selection == 0;
	}

	FeTorrent m_torrent{ m_settings, m_cache, [this]( const std::string &destination ) {
		return confirm_firmware( destination );
	} };

	struct WorkerMessage
	{
		SQInteger id = 0;
		std::string name;
		rapidjson::Document data;
	};
	std::mutex m_worker_mutex;
	std::condition_variable m_worker_wake;
	std::deque<WorkerMessage> m_worker_messages;
	std::map<std::string, std::string> m_worker_status;
	std::thread m_worker;
	std::atomic<bool> m_worker_stop{ false };
	bool m_worker_failed = false;
	SQInteger m_worker_next = 1;
	SQInteger m_worker_active = 0;
	std::atomic<SQInteger> m_worker_cancel{ 0 };
	std::optional<bool> m_worker_approval;
	std::string m_worker_confirmation;

	static SQInteger worker_post( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *name = nullptr;
		HSQOBJECT data;
		if ( sq_gettop( vm ) != 3 || SQ_FAILED( sq_getstring( vm, 2, &name ) )
			|| SQ_FAILED( sq_getstackobj( vm, 3, &data ) ) )
			return sq_throwerror( vm, "worker_post requires a command and its arguments" );
		try
		{
			WorkerMessage message;
			message.name = name;
			if ( message.name.size() > 64 || !read_wizzard_json( Sqrat::Object( data, vm ),
				message.data, message.data.GetAllocator(), 0, true ) )
				return sq_throwerror( vm, "Invalid Wizzard worker message" );
			SQInteger id;
			{
				std::lock_guard<std::mutex> lock( self.m_worker_mutex );
				if ( self.m_worker_failed || !self.m_worker.joinable() )
					return sq_throwerror( vm, "Wizzard worker is unavailable" );
				if ( self.m_worker_messages.size() >= 8 ) return sq_throwerror( vm, "Wizzard worker mailbox is full" );
				id = message.id = self.m_worker_next++;
				self.m_worker_messages.push_back( std::move( message ) );
			}
			self.m_worker_wake.notify_one();
			sq_pushinteger( vm, id );
			return 1;
		}
		catch ( const std::exception &e ) { return sq_throwerror( vm, e.what() ); }
	}

	static SQInteger worker_status( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *key = nullptr;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getstring( vm, 2, &key ) ) )
			return sq_throwerror( vm, "worker_status requires a status name" );
		std::string status;
		{
			std::lock_guard<std::mutex> lock( self.m_worker_mutex );
			if ( std::strcmp( key, "error" ) == 0 && self.m_worker_failed ) status = "Background task failed (see AM+ log)";
			else if ( std::strcmp( key, "confirmation" ) == 0 ) status = self.m_worker_confirmation;
			else if ( std::strcmp( key, "pending" ) == 0 ) status = ( self.m_worker_active || !self.m_worker_messages.empty() ) ? "1" : "";
			else
			{
				const auto entry = self.m_worker_status.find( key );
				if ( entry != self.m_worker_status.end() ) status = entry->second;
			}
		}
		sq_pushstring( vm, status.data(), status.size() );
		return 1;
	}

	static SQInteger worker_update( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *key = nullptr, *value = nullptr;
		if ( sq_gettop( vm ) != 3 || SQ_FAILED( sq_getstring( vm, 2, &key ) )
			|| SQ_FAILED( sq_getstring( vm, 3, &value ) ) || sq_getsize( vm, 2 ) > 64 || sq_getsize( vm, 3 ) > 1024 )
			return sq_throwerror( vm, "worker_update requires a short name and text" );
		std::lock_guard<std::mutex> lock( self.m_worker_mutex );
		if ( self.m_worker_status.size() >= 32 && !self.m_worker_status.count( key ) )
			return sq_throwerror( vm, "Wizzard worker status is full" );
		self.m_worker_status[key] = value;
		return 0;
	}

	static SQInteger worker_cancel( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		SQInteger id;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getinteger( vm, 2, &id ) ) || id <= 0 )
			return sq_throwerror( vm, "worker_cancel requires a request ID" );
		{
			std::lock_guard<std::mutex> lock( self.m_worker_mutex );
			self.m_worker_cancel.store( id );
		}
		self.m_worker_wake.notify_one();
		return 0;
	}

	static SQInteger worker_cancelled( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		SQInteger id;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getinteger( vm, 2, &id ) ) || id <= 0 )
			return sq_throwerror( vm, "worker_cancelled requires a request ID" );
		sq_pushbool( vm, self.m_worker_stop.load() || self.m_worker_cancel.load() == id );
		return 1;
	}

	static SQInteger worker_confirm( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		std::string destination;
		{
			std::lock_guard<std::mutex> lock( self.m_worker_mutex );
			destination = self.m_worker_confirmation;
		}
		if ( destination.empty() ) return 0;
		const bool approved = self.confirm_firmware( destination );
		{
			std::lock_guard<std::mutex> lock( self.m_worker_mutex );
			if ( !self.m_worker_confirmation.empty() ) self.m_worker_approval = approved;
		}
		self.m_worker_wake.notify_one();
		return 0;
	}

	static SQInteger worker_wait( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		std::unique_lock<std::mutex> lock( self.m_worker_mutex );
		if ( !self.m_worker_stop.load() )
			self.m_worker_wake.wait_for( lock, std::chrono::milliseconds( 20 ) );
		sq_pushinteger( vm, static_cast<SQInteger>( self.m_clock.getElapsedTime().asMilliseconds() ) );
		return 1;
	}

	void run_worker( const std::string &script, const std::string &filename,
		const std::string &user_dir )
	{
		try
		{
			std::unique_ptr<SQVM, decltype( &sq_close )> owner( sq_open( 1024 ), sq_close );
			const auto vm = owner.get();
			if ( !vm ) throw std::runtime_error( "Could not create Wizzard worker VM" );
			sq_setforeignptr( vm, this );
			sq_setprintfunc( vm, fe_sq_print, fe_sq_print );
			sqstd_seterrorhandlers( vm );
			sq_pushroottable( vm );
			sqstd_register_bloblib( vm );
			sqstd_register_mathlib( vm );
			sqstd_register_stringlib( vm );
			sq_pop( vm, 1 );
			FeTorrent torrent_backend( user_dir, m_cache, [this]( const std::string &destination ) {
				std::unique_lock<std::mutex> lock( m_worker_mutex );
				m_worker_confirmation = destination;
				m_worker_approval.reset();
				m_worker_wake.wait( lock, [this] {
					return m_worker_stop.load() || m_worker_approval.has_value() ||
						m_worker_cancel.load() == m_worker_active;
				} );
				m_worker_confirmation.clear();
				return !m_worker_stop.load() && m_worker_cancel.load() != m_worker_active &&
					m_worker_approval.value_or( false );
			} );

			Sqrat::RootTable root( vm );
			Sqrat::Table fe( vm ), wizzard( vm ), torrent( vm );
			wizzard.SetValue( "worker_context", true );
			if ( m_local ) wizzard.SetValue( "refresh_mame", true );
			wizzard.SquirrelFunc( "worker_update", &worker_update );
			wizzard.SquirrelFunc( "worker_cancelled", &worker_cancelled );
			wizzard.SquirrelFunc( "worker_wait", &worker_wait );
			wizzard.SquirrelFunc( "open_import_scan", &open_import_scan );
			wizzard.SquirrelFunc( "take_import_scan", &take_import_scan );
			wizzard.SquirrelFunc( "close_import_scan", &close_import_scan );
			torrent_backend.bind( torrent, m_local );
			wizzard.Bind( "torrent", torrent );
			fe.Bind( "wizzard", wizzard );
			fe.Func( "log", &FeVM::print_to_console );
			root.Bind( "fe", fe );
			if ( SQ_FAILED( sq_compilebuffer( vm, script.data(), script.size(), filename.c_str(), SQTrue ) ) )
				throw std::runtime_error( "Could not compile Wizzard worker" );
			sq_pushroottable( vm );
			if ( SQ_FAILED( sq_call( vm, 1, SQFalse, SQTrue ) ) )
				throw std::runtime_error( "Could not initialize Wizzard worker" );
			sq_pop( vm, 1 );

			const auto handler = root.GetSlot( "wizzard_worker" );
			while ( !m_worker_stop.load() )
			{
				WorkerMessage message;
				{
					std::unique_lock<std::mutex> lock( m_worker_mutex );
					m_worker_wake.wait_for( lock, std::chrono::milliseconds( 8 ), [this] {
						return m_worker_stop.load() || !m_worker_messages.empty();
					} );
					if ( m_worker_stop.load() ) break;
					if ( !m_worker_messages.empty() )
					{
						message = std::move( m_worker_messages.front() );
						m_worker_messages.pop_front();
						m_worker_active = message.id;
					}
				}
				if ( message.id ) torrent_backend.refresh_emulators();
				torrent_backend.tick();
				sq_pushobject( vm, handler.GetObject() );
				sq_pushroottable( vm );
				sq_pushinteger( vm, static_cast<SQInteger>( m_clock.getElapsedTime().asMilliseconds() ) );
				sq_pushinteger( vm, message.id );
				sq_pushstring( vm, message.name.data(), message.name.size() );
				push_wizzard_json( vm, message.data, 0, true );
				if ( SQ_FAILED( sq_call( vm, 5, SQFalse, SQTrue ) ) )
					throw std::runtime_error( "Wizzard worker callback failed" );
				sq_pop( vm, 1 );
				if ( message.id )
				{
					std::lock_guard<std::mutex> lock( m_worker_mutex );
					m_worker_active = 0;
				}
			}
		}
		catch ( const std::exception &e )
		{
			FeLog() << "Wizzard worker error in " << m_name << ": " << e.what() << std::endl;
			std::lock_guard<std::mutex> lock( m_worker_mutex );
			m_worker_failed = true;
			m_worker_active = 0;
			m_worker_messages.clear();
			m_worker_status.clear();
			m_worker_confirmation.clear();
		}
	}

	bool show_progress( const std::string &status = {} )
	{
		while ( const auto event = m_window.pollEvent() )
		{
			const auto command = m_settings.map_input( event );
			if ( command == FeInputMap::ExitToDesktop )
			{
				m_window.close();
				m_cancelled = true;
				break;
			}
			if ( command == FeInputMap::Back || command == FeInputMap::Exit )
				m_cancelled = true;
		}
		if ( m_cancelled || !m_window.isOpen() ) return false;
		std::string title = m_progress_title;
		if ( m_progress_percent >= 0 )
		{
			if ( m_progress_active )
			{
				const int filled = m_progress_percent / 5;
				title += "\n[" + std::string( filled, '=' ) + std::string( 20 - filled, ' ' ) + "] ";
			}
			else
				title += "\n";
			title += std::to_string( m_progress_percent ) + "%";
		}
		m_overlay.splash_message( title, status.empty() ? m_progress_detail : m_progress_detail + "  " + status );
		return true;
	}

	static SQInteger update_signal_handler( HSQUIRRELVM vm, bool add )
	{
		FeWizzard &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );

		const SQInteger count = sq_gettop( vm );
		const SQChar *name = nullptr;
		if ( ( count != 2 && count != 3 ) || SQ_FAILED( sq_getstring( vm, count, &name ) ) )
			return sq_throwerror( vm, "Expected a function name or an environment and function name" );

		Sqrat::Object environment = Sqrat::RootTable( vm );
		if ( count == 3 )
		{
			HSQOBJECT object;
			sq_getstackobj( vm, 2, &object );
			environment = Sqrat::Object( object, vm );
		}

		if ( add )
			self.m_signal_handlers.push_back( std::make_shared<SignalHandler>( SignalHandler{ environment, name } ) );
		else
		{
			for ( auto it = self.m_signal_handlers.begin(); it != self.m_signal_handlers.end(); ++it )
			{
				if ( (*it)->name == name && fe_obj_compare( vm, environment.GetObject(), (*it)->environment.GetObject() ) == 0 )
				{
					self.m_signal_handlers.erase( it );
					break;
				}
			}
		}
		return 0;
	}

	static SQInteger add_signal_handler( HSQUIRRELVM vm )
	{
		return update_signal_handler( vm, true );
	}

	static SQInteger remove_signal_handler( HSQUIRRELVM vm )
	{
		return update_signal_handler( vm, false );
	}

	static SQInteger progress( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *title = nullptr, *detail = nullptr;
		SQInteger percent = 0;
		if ( ( !self.m_allow_dialog && !self.m_progress_active ) || sq_gettop( vm ) != 4
			|| SQ_FAILED( sq_getstring( vm, 2, &title ) ) || SQ_FAILED( sq_getstring( vm, 3, &detail ) )
			|| SQ_FAILED( sq_getinteger( vm, 4, &percent ) ) )
			return sq_throwerror( vm, "progress requires a title, detail and percentage" );
		self.m_progress_title = title;
		self.m_progress_detail = detail;
		self.m_progress_percent = static_cast<int>( std::clamp<SQInteger>( percent,
			self.m_progress_active ? -1 : 0, 100 ) );
		sq_pushbool( vm, self.m_progress_active ? !self.m_cancelled : self.show_progress() );
		return 1;
	}

	static SQInteger set_status_text( HSQUIRRELVM vm )
	{
		FeWizzard &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *text = nullptr;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getstring( vm, 2, &text ) ) )
			return sq_throwerror( vm, "set_status_text requires a string" );
		if ( self.m_status_text != text )
		{
			self.m_status_text = text;
			self.m_status_changed = true;
		}
		return 0;
	}

	static SQInteger run_progress( HSQUIRRELVM vm )
	{
		FeWizzard &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *title = nullptr, *detail = nullptr;
		if ( self.m_progress_active || sq_gettop( vm ) != 4
			|| SQ_FAILED( sq_getstring( vm, 2, &title ) ) || SQ_FAILED( sq_getstring( vm, 3, &detail ) )
			|| ( sq_gettype( vm, 4 ) != OT_CLOSURE && sq_gettype( vm, 4 ) != OT_NATIVECLOSURE ) )
			return sq_throwerror( vm, "run_progress requires a title, detail and callback" );

		struct Restore
		{
			FeWizzard &wizard;
			bool cancelled = wizard.m_cancelled;
			std::string title = std::move( wizard.m_progress_title );
			std::string detail = std::move( wizard.m_progress_detail );
			int percent = wizard.m_progress_percent;
			~Restore()
			{
				wizard.m_progress_active = false;
				wizard.m_cancelled = cancelled;
				wizard.m_progress_title = std::move( title );
				wizard.m_progress_detail = std::move( detail );
				wizard.m_progress_percent = percent;
			}
		} restore{ self };
		self.m_progress_active = true;
		self.m_cancelled = false;
		self.m_progress_title = title;
		self.m_progress_detail = detail;
		self.m_progress_percent = -1;

		SQBool pending = SQTrue;
		while ( self.show_progress() )
		{
			if ( !pending )
			{
				sq_pushbool( vm, SQTrue );
				return 1;
			}
			sq_push( vm, 4 );
			sq_pushroottable( vm );
			sq_pushinteger( vm, static_cast<SQInteger>( self.m_clock.getElapsedTime().asMilliseconds() ) );
			if ( SQ_FAILED( sq_call( vm, 2, SQTrue, SQFalse ) ) )
			{
				sq_getlasterror( vm );
				return sq_throwobject( vm );
			}
			if ( SQ_FAILED( sq_getbool( vm, -1, &pending ) ) )
				return sq_throwerror( vm, "run_progress callback must return a boolean" );
			sq_pop( vm, 2 );
			std::this_thread::sleep_for( std::chrono::milliseconds( 50 ) );
		}

		sq_pushbool( vm, SQFalse );
		return 1;
	}

	static SQInteger get_text( HSQUIRRELVM vm )
	{
#ifdef USE_LIBCURL
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *url = nullptr;
		if ( ( !self.m_allow_dialog && !( self.m_local && self.m_progress_active ) )
			|| self.m_progress_title.empty() || sq_gettop( vm ) != 2
			|| SQ_FAILED( sq_getstring( vm, 2, &url ) )
			|| ( std::strncmp( url, "https://", 8 ) && std::strncmp( url, "http://", 7 ) ) )
			return sq_throwerror( vm, "get_text requires a progress dialog and an HTTP URL" );
		if ( self.m_cancelled ) return sq_throwerror( vm, "Cancelled" );

		std::atomic<bool> cancelled{ false };
		FeNetTask::TransferProgress progress;
		FeNetTask task( url, 0 );
		const auto started = std::chrono::steady_clock::now();
		long http_code = 0;
		auto pending = std::async( std::launch::async, [&task, &cancelled, &progress, &http_code] {
			return task.do_task( &http_code, 180, 64 * 1024 * 1024, &cancelled, &progress );
		} );
		while ( pending.wait_for( std::chrono::milliseconds( 60 ) ) != std::future_status::ready )
		{
			const auto received = progress.received.load();
			const auto total = progress.total.load();
			std::string status;
			if ( !received )
			{
				const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
					std::chrono::steady_clock::now() - started ).count();
				status = "Waiting for response (" + std::to_string( elapsed ) + " s)";
			}
			else if ( total && received <= total )
				status = std::to_string( received * 100 / total ) + "% received";
			else
				status = std::to_string( received / 1024 ) + " KiB received";

			if ( !self.show_progress( status ) ) cancelled = true;
		}
		const bool success = pending.get();
		if ( self.m_cancelled ) return sq_throwerror( vm, "Cancelled" );
		int id;
		std::string text;
		task.grab_result( id, text );
		if ( !success )
		{
			std::string error = "Could not read the listing";
			if ( http_code ) error += " (HTTP " + std::to_string( http_code ) + ")";
			else if ( !text.empty() ) error += ": " + text;
			return sq_throwerror( vm, error.c_str() );
		}
		sq_pushstring( vm, text.data(), text.size() );
		return 1;
#else
		return sq_throwerror( vm, "Wizzard requests require libcurl" );
#endif
	}

#ifdef USE_LIBCURL
	struct ArtworkTarget
	{
		std::string system;
		std::filesystem::path directory;
	};
	struct ArtworkRequest
	{
		std::string url;
		std::vector<ArtworkTarget> targets;
	};
	std::deque<ArtworkRequest> m_artwork_queue;
	std::optional<ArtworkRequest> m_artwork_current;
	std::shared_ptr<std::atomic<bool>> m_artwork_cancel = std::make_shared<std::atomic<bool>>( false );
	std::future<std::string> m_artwork_fetch;
	std::string m_artwork_image;
	std::string m_artwork_extension;
	std::size_t m_artwork_done = 0, m_artwork_total = 0;
	bool m_artwork_redraw = false;

	static bool artwork_name( const std::string &name )
	{
		if ( name.empty() || name.size() > 1024 || !wizzard_line( name )
			|| name.find_first_of( "\\:<>\"|?*" ) != std::string::npos )
			return false;
		const auto path = std::filesystem::u8path( name );
		if ( path.has_root_path() || path.lexically_normal() != path ) return false;
		for ( const auto &part : path )
		{
			const auto text = part.u8string();
			if ( text.empty() || text == "." || text == ".." || text.back() == '.' || text.back() == ' '
				|| std::any_of( text.begin(), text.end(), []( unsigned char c ) { return c < 32; } ) )
				return false;
			const auto stem = lowercase( text.substr( 0, text.find( '.' ) ) );
			if ( stem == "con" || stem == "prn" || stem == "aux" || stem == "nul"
				|| ( stem.size() == 4 && ( stem.compare( 0, 3, "com" ) == 0 || stem.compare( 0, 3, "lpt" ) == 0 )
					&& stem[3] >= '0' && stem[3] <= '9' ) )
				return false;
		}
		return true;
	}

	bool artwork_missing( const ArtworkTarget &target )
	{
		namespace fs = std::filesystem;
		if ( !m_settings.wizzard_system_exists( target.system ) ) return false;
		const auto user = fs::u8path( m_settings.get_user_dir() );
		const auto directory = user / target.directory;
		std::error_code ec;
		auto path = user;
		for ( const auto &part : target.directory )
		{
			path /= part;
			const auto status = fs::symlink_status( path, ec );
			if ( ec == std::errc::no_such_file_or_directory ) break;
			if ( ec || !fs::is_directory( status ) || fs::is_symlink( status ) ) return false;
		}
		if ( !m_settings.core().write_allowed( directory.u8string() ) ) return false;
		const auto parent = directory.parent_path();
		ec.clear();
		if ( !fs::is_directory( parent, ec ) ) return ec == std::errc::no_such_file_or_directory || !ec;
		const auto base = lowercase( directory.filename().u8string() );
		for ( fs::directory_iterator it( parent, ec ), end; !ec && it != end; it.increment( ec ) )
		{
			const auto entry = lowercase( it->path().filename().u8string() );
			// Keep both flat artwork and existing per-game artwork directories.
			if ( entry == base || entry.compare( 0, base.size() + 1, base + "." ) == 0 ) return false;
		}
		return !ec;
	}

	bool install_artwork( const ArtworkTarget &target )
	{
		namespace fs = std::filesystem;
		if ( !artwork_missing( target ) ) return false;
		const auto directory = fs::u8path( m_settings.get_user_dir() ) / target.directory;
		const auto temporary = directory / ".artwork-tmp";
		std::error_code ec;
		fs::create_directories( directory, ec );
		if ( ec || !fs::create_directory( temporary, ec ) ) return false;
		const auto staging = temporary / "image";
		bool installed = false;
		{
			nowide::ofstream file( staging.u8string(), std::ios::binary );
			file.write( m_artwork_image.data(), m_artwork_image.size() );
			file.close();
			if ( file ) installed = fs::copy_file( staging, directory / ( "artwork" + m_artwork_extension ), ec );
		}
		fs::remove( staging, ec );
		fs::remove( temporary, ec );
		if ( !installed ) fs::remove( directory, ec ); // Only removes an empty directory.
		return installed;
	}

	bool tick_artwork()
	{
		if ( !m_artwork_current )
		{
			if ( m_artwork_queue.empty() ) return std::exchange( m_artwork_redraw, false );
			m_artwork_current.emplace( std::move( m_artwork_queue.front() ) );
			m_artwork_queue.pop_front();
			auto &targets = m_artwork_current->targets;
			targets.erase( std::remove_if( targets.begin(), targets.end(),
				[this]( const ArtworkTarget &target ) { return !artwork_missing( target ); } ), targets.end() );
			if ( !targets.empty() )
				m_artwork_fetch = std::async( std::launch::async, [url = m_artwork_current->url, cancel = m_artwork_cancel] {
					FeNetTask task( url, 0 );
					std::string bytes;
					int id;
					if ( task.do_task( nullptr, 15, 8 * 1024 * 1024, cancel.get() ) ) task.grab_result( id, bytes );
					return bytes;
				} );
			return true;
		}

		if ( m_artwork_fetch.valid() )
		{
			if ( m_artwork_fetch.wait_for( std::chrono::milliseconds( 0 ) ) != std::future_status::ready )
				return false;
			m_artwork_image = m_artwork_fetch.get();
			const auto *bytes = reinterpret_cast<const unsigned char *>( m_artwork_image.data() );
			int w = 0, h = 0, channels = 0;
			if ( m_artwork_image.size() >= 8 && !std::memcmp( bytes, "\x89PNG\r\n\x1a\n", 8 ) )
				m_artwork_extension = ".png";
			else if ( m_artwork_image.size() >= 3 && bytes[0] == 0xff && bytes[1] == 0xd8 && bytes[2] == 0xff )
				m_artwork_extension = ".jpg";
			else
				m_artwork_extension.clear();
			if ( m_artwork_extension.empty()
				|| !stbi_info_from_memory( bytes, static_cast<int>( m_artwork_image.size() ), &w, &h, &channels )
				|| w <= 0 || h <= 0 || w > 4096 || h > 4096 )
				m_artwork_current->targets.clear();
		}

		auto &targets = m_artwork_current->targets;
		bool changed = false;
		for ( unsigned int i = 0; i < 4 && !targets.empty(); ++i )
		{
			changed = install_artwork( targets.back() ) || changed;
			targets.pop_back();
		}
		if ( changed ) m_settings.invalidate_artwork_paths();
		if ( !targets.empty() ) return changed;
		m_artwork_current.reset();
		m_artwork_image.clear();
		++m_artwork_done;
		return true;
	}
#endif

	static SQInteger queue_artwork( HSQUIRRELVM vm )
	{
#ifdef USE_LIBCURL
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *system = nullptr;
		HSQOBJECT argument;
		if ( !self.m_allow_dialog || self.m_cancelled || sq_gettop( vm ) != 3
			|| SQ_FAILED( sq_getstring( vm, 2, &system ) ) || !wizzard_id( system )
			|| sq_gettype( vm, 3 ) != OT_ARRAY || sq_getsize( vm, 3 ) > 30000
			|| !self.m_settings.wizzard_system_exists( system ) )
			return sq_throwerror( vm, "Invalid Wizzard artwork queue" );

		rapidjson::Document index, jobs;
		if ( !read_wizzard_index( self.m_settings, index ) )
			return sq_throwerror( vm, "Could not read Wizzard imports" );
		const auto entry = index.FindMember( system );
		if ( entry == index.MemberEnd() || !entry->value.IsObject() ||
			!entry->value.HasMember( "rows" ) || !entry->value["rows"].IsArray() )
			return sq_throwerror( vm, "Unknown Wizzard artwork system" );
		std::set<std::string> names;
		for ( const auto &row : entry->value["rows"].GetArray() )
			names.insert( wizzard_field( row, "name" ) );

		sq_getstackobj( vm, 3, &argument );
		if ( !read_wizzard_json( Sqrat::Object( argument, vm ), jobs, jobs.GetAllocator() ) )
			return sq_throwerror( vm, "Invalid Wizzard artwork jobs" );
		std::map<std::string, std::vector<ArtworkTarget>> grouped;
		std::set<std::string> destinations;
		unsigned int provider_jobs = 0;
		for ( const auto &job : jobs.GetArray() )
		{
			const auto name = wizzard_field( job, "name" );
			const auto label = wizzard_field( job, "label" );
			if ( !job.IsObject() ) return sq_throwerror( vm, "Invalid Wizzard artwork job" );
			auto url = wizzard_field( job, "url" );
			if ( job.HasMember( "provider" ) )
			{
				const auto provider = wizzard_field( job, "provider" );
				const auto reference = wizzard_field( job, "reference" );
				if ( !url.empty() || provider.empty() || reference.empty()
					|| reference.size() > 256 || ++provider_jobs > 500 )
					return sq_throwerror( vm, "Invalid Wizzard artwork source" );
				url = self.m_settings.artwork_source_url( provider, reference, label );
			}
			if ( names.count( name ) == 0 || !artwork_name( name ) || !wizzard_id( label ) || label == "overview"
				|| !wizzard_line( url ) || url.size() > 4096
				|| ( url.compare( 0, 8, "https://" ) != 0 && url.compare( 0, 7, "http://" ) != 0 ) )
				return sq_throwerror( vm, "Invalid Wizzard artwork job" );
			const auto directory = std::string( FE_SCRAPER_SUBDIR ) + system + "/" + label + "/" + name;
			if ( destinations.insert( lowercase( directory ) ).second )
				grouped[url].push_back( { system, std::filesystem::u8path( directory ) } );
		}
		if ( !self.m_artwork_current && self.m_artwork_queue.empty() )
			self.m_artwork_done = self.m_artwork_total = 0;
		if ( self.m_artwork_queue.size() + grouped.size() > 30000 )
			return sq_throwerror( vm, "Wizzard artwork queue is full" );
		for ( auto &[url, targets] : grouped )
			self.m_artwork_queue.push_back( { url, std::move( targets ) } );
		self.m_artwork_total += grouped.size();
		self.m_artwork_redraw = !grouped.empty();
		sq_pushinteger( vm, grouped.size() );
		return 1;
#else
		return sq_throwerror( vm, "Wizzard requests require libcurl" );
#endif
	}

	static SQInteger get_selection( HSQUIRRELVM vm )
	{
		FeWizzard &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		SQBool launch_details = SQFalse;
		if ( sq_gettop( vm ) == 2 ) sq_getbool( vm, 2, &launch_details );
		const bool include_launch = self.m_local && launch_details;
		FeSettings &settings = self.m_settings;
		const FeRomInfo *rom = settings.get_current_display_index() >= 0
			&& settings.get_present_state() == FeSettings::Layout_Showing
			? settings.get_rom_offset( 0, 0 ) : nullptr;
		if ( !rom )
		{
			sq_pushnull( vm );
			return 1;
		}

		const std::string &name = rom->get_info( FeRomInfo::Romname );
		const std::string &emulator = rom->get_info( FeRomInfo::Emulator );
		const bool paused = self.m_window.has_running_process() && settings.is_last_launch( 0, 0 );
		Sqrat::Table result( vm );
		result.SetValue( "name", name.c_str() );
		result.SetValue( "title", rom->get_info( FeRomInfo::Title ).c_str() );
		result.SetValue( "emulator", emulator.c_str() );
		if ( !rom->get_info( FeRomInfo::LaunchProfile ).empty() )
		{
			result.SetValue( "launch_profile", rom->get_info( FeRomInfo::LaunchProfile ) );
			result.SetValue( "launch_name", rom->get_info( FeRomInfo::LaunchName ) );
		}
		result.SetValue( "romlist", settings.get_display( settings.get_current_display_index() )->get_romlist_name().c_str() );
		result.SetValue( "paused", paused );
		result.SetValue( "opens_clone_group", settings.selection_opens_clone_group() );

		const std::string launch_emulator = rom->get_launch_emulator();
		const FeEmulatorInfo *emu = launch_emulator.empty() ? nullptr : settings.get_emulator( launch_emulator );
		if ( emu && include_launch )
		{
			const auto &executable = settings.get_game_extra( FeSettings::Executable );
			const auto &args = settings.get_game_extra( FeSettings::Arguments );
			result.SetValue( "executable", clean_path( executable.empty() ? emu->get_info( FeEmulatorInfo::Executable ) : executable ) );
			result.SetValue( "args", args.empty() ? emu->get_info( FeEmulatorInfo::Command ) : args );
			result.SetValue( "workdir", clean_path( emu->get_info( FeEmulatorInfo::Working_dir ) ) );
		}
		const std::string &rom_file = rom->get_rom_file();
		if ( emu && !rom_file.empty() && !emu->get_paths().empty() && !emu->get_extensions().empty() )
		{
			bool available = false;
			for ( const std::string &path : emu->get_paths() )
			{
				std::string root = emu->clean_path_with_wd( path, true );
				perform_substitution( root, "[name]", name );
				const std::string base = root + rom_file;
				for ( const std::string &extension : emu->get_extensions() )
				{
					available = extension == FE_DIR_TOKEN ? directory_exists( base ) : file_exists( base + extension );
					if ( available )
					{
						if ( include_launch ) result.SetValue( "rom_path", extension == FE_DIR_TOKEN ? base : base + extension );
						break;
					}
				}
				if ( available ) break;
			}
			result.SetValue( "rom_available", available );
		}

		sq_pushobject( vm, result.GetObject() );
		return 1;
	}

	static SQInteger read_config_file( HSQUIRRELVM vm, bool configured_core_info )
	{
		namespace fs = std::filesystem;
		const SQChar *filename = nullptr;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getstring( vm, 2, &filename ) )
			|| !wizzard_line( std::string( filename, sq_getsize( vm, 2 ) ) ) )
			return sq_throwerror( vm, "read_config requires a configuration filename" );
		try
		{
			const auto path = fs::u8path( filename );
			const auto extension = lowercase( path.extension().u8string() );
			const bool core_info = extension == ".info";
			const auto filename = lowercase( path.filename().u8string() );
			const std::string suffix = "_libretro.info";
			if ( !path.is_absolute() || ( extension != ".cfg" && extension != ".opt" && !core_info )
				|| ( configured_core_info && !core_info )
				|| ( core_info && ( ( !configured_core_info && path.parent_path().filename() != "info" )
					|| filename.size() <= suffix.size()
					|| filename.compare( filename.size() - suffix.size(), suffix.size(), suffix ) != 0 ) ) )
				throw std::runtime_error( "Expected an absolute configuration or libretro core info filename" );
			const auto file = FeUtil::extended_path( path );
			std::error_code error;
			const auto status = fs::symlink_status( file, error );
			if ( status.type() == fs::file_type::not_found && ( !error || error == std::errc::no_such_file_or_directory ) )
			{
				sq_pushnull( vm );
				return 1;
			}
			if ( !FeUtil::plain_file( file ) ) throw std::runtime_error( "Invalid configuration file: " + path.u8string() );
			const int limit = core_info ? 16 * 1024 : 1024 * 1024;
			nowide::ifstream input( file.u8string(), std::ios::binary );
			std::string text( limit + 1, '\0' );
			input.read( text.data(), text.size() );
			text.resize( input.gcount() );
			if ( !input.eof() || input.bad() || text.size() > limit || text.find( '\0' ) != std::string::npos )
				throw std::runtime_error( "Could not read configuration file: " + path.u8string() );
			sq_pushstring( vm, text.data(), text.size() );
			return 1;
		}
		catch ( const std::exception &error )
		{
			return sq_throwerror( vm, error.what() );
		}
	}

	static SQInteger read_config( HSQUIRRELVM vm ) { return read_config_file( vm, false ); }
	static SQInteger package_core_info( HSQUIRRELVM vm ) { return read_config_file( vm, true ); }

	static SQInteger get_imports( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		rapidjson::Document index;
		if ( !read_wizzard_index( self.m_settings, index ) )
			return sq_throwerror( vm, "Could not read user/config/wizzard.json" );
		for ( auto it = index.MemberBegin(); it != index.MemberEnd(); )
		{
			const std::string id( it->name.GetString(), it->name.GetStringLength() );
			if ( wizzard_id( id ) && self.m_settings.wizzard_system_exists( id ) ) ++it;
			else it = index.EraseMember( it );
		}
		push_wizzard_json( vm, index );
		return 1;
	}

	static SQInteger get_import_summary( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		rapidjson::Document index;
		if ( !read_wizzard_index( self.m_settings, index ) )
			return sq_throwerror( vm, "Could not read user/config/wizzard.json" );
		sq_newtable( vm );
		for ( auto it = index.MemberBegin(); it != index.MemberEnd(); ++it )
		{
			const std::string id( it->name.GetString(), it->name.GetStringLength() );
			if ( !wizzard_id( id ) || !self.m_settings.wizzard_system_exists( id ) || !it->value.IsObject() )
				continue;
			const auto title = it->value.FindMember( "title" );
			const auto versions = it->value.FindMember( "versions" );
			if ( title == it->value.MemberEnd() || !title->value.IsString()
				|| versions == it->value.MemberEnd() || !versions->value.IsArray() )
				continue;

			sq_pushstring( vm, id.c_str(), id.size() );
			sq_newtable( vm );
			sq_pushstring( vm, "title", -1 );
			push_wizzard_json( vm, title->value );
			sq_newslot( vm, -3, SQFalse );
			sq_pushstring( vm, "versions", -1 );
			push_wizzard_json( vm, versions->value );
			sq_newslot( vm, -3, SQFalse );
			sq_newslot( vm, -3, SQFalse );
		}
		return 1;
	}

	static SQInteger get_import_rows( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *id = nullptr, *name = nullptr;
		const SQInteger argc = sq_gettop( vm );
		if ( ( argc != 2 && argc != 3 ) || SQ_FAILED( sq_getstring( vm, 2, &id ) )
			|| !wizzard_id( id ) || ( argc == 3 && SQ_FAILED( sq_getstring( vm, 3, &name ) ) ) )
			return sq_throwerror( vm, "get_import_rows requires a system ID and an optional ROM name" );
		if ( self.m_settings.wizzard_system_exists( id ) )
		{
			rapidjson::Document index;
			if ( !read_wizzard_index( self.m_settings, index ) )
				return sq_throwerror( vm, "Could not read user/config/wizzard.json" );
			const auto system = index.FindMember( id );
			if ( system != index.MemberEnd() && system->value.IsObject() )
			{
				const auto rows = system->value.FindMember( "rows" );
				if ( rows != system->value.MemberEnd() && rows->value.IsArray() )
				{
					if ( !name )
					{
						push_wizzard_json( vm, rows->value, 2 );
						return 1;
					}
					for ( const auto &row : rows->value.GetArray() )
					{
						if ( !row.IsObject() ) continue;
						const auto field = row.FindMember( "name" );
						if ( field == row.MemberEnd() || !field->value.IsString()
							|| std::strcmp( name, field->value.GetString() ) != 0 )
							continue;
						push_wizzard_json( vm, row, 3 );
						return 1;
					}
				}
			}
		}
		if ( name ) sq_pushnull( vm );
		else sq_newarray( vm, 0 );
		return 1;
	}

	struct ImportScan
	{
		rapidjson::Document index;
		const rapidjson::Value *rows = nullptr;
		rapidjson::SizeType offset = 0;
	};

	struct ImportReader
	{
		std::future<std::unique_ptr<ImportScan>> load;
		std::unique_ptr<ImportScan> scan;
	};
	ImportReader m_frontend_reader, m_worker_reader;
	std::string m_index_path;

	ImportReader &import_reader( HSQUIRRELVM vm )
	{
		return vm == m_vm.get() ? m_frontend_reader : m_worker_reader;
	}

	static SQInteger open_import_scan( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		auto &reader = self.import_reader( vm );
		const SQChar *id = nullptr;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getstring( vm, 2, &id ) ) || !wizzard_id( id ) )
			return sq_throwerror( vm, "open_import_scan requires a system ID" );
		try
		{
			if ( reader.load.valid() )
			{
				if ( reader.load.wait_for( std::chrono::seconds( 0 ) ) != std::future_status::ready )
					return sq_throwerror( vm, "The previous import scan is still closing" );
				reader.load = {};
			}
			reader.scan.reset();
			const std::string path = self.m_index_path;
			reader.load = std::async( std::launch::async, [path, system = std::string( id )] {
				auto scan = std::make_unique<ImportScan>();
				if ( !read_wizzard_index( path, scan->index ) )
					throw std::runtime_error( "Could not read user/config/wizzard.json" );
				const auto entry = scan->index.FindMember( system.c_str() );
				if ( entry != scan->index.MemberEnd() && entry->value.IsObject() )
				{
					const auto rows = entry->value.FindMember( "rows" );
					if ( rows != entry->value.MemberEnd() && rows->value.IsArray() ) scan->rows = &rows->value;
				}
				return scan;
			} );
			return 0;
		}
		catch ( const std::exception &e ) { return sq_throwerror( vm, e.what() ); }
	}

	static SQInteger take_import_scan( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		auto &reader = self.import_reader( vm );
		SQInteger limit;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getinteger( vm, 2, &limit ) ) || limit < 1 || limit > 64 )
			return sq_throwerror( vm, "take_import_scan requires a page size from 1 to 64" );
		try
		{
			if ( reader.load.valid() )
			{
				if ( reader.load.wait_for( std::chrono::seconds( 0 ) ) != std::future_status::ready )
				{
					sq_pushnull( vm );
					return 1;
				}
				reader.scan = reader.load.get();
			}
			if ( !reader.scan ) return sq_throwerror( vm, "No import scan is open" );

			auto &scan = *reader.scan;
			const auto total = scan.rows ? scan.rows->Size() : 0;
			const auto end = std::min( total, scan.offset + static_cast<rapidjson::SizeType>( limit ) );
			sq_newtable( vm );
			sq_pushstring( vm, "total", -1 );
			sq_pushinteger( vm, total );
			sq_newslot( vm, -3, SQFalse );
			sq_pushstring( vm, "rows", -1 );
			sq_newarray( vm, 0 );
			for ( ; scan.offset < end; ++scan.offset )
			{
				push_wizzard_json( vm, ( *scan.rows )[scan.offset], 3 );
				sq_arrayappend( vm, -2 );
			}
			sq_newslot( vm, -3, SQFalse );
			return 1;
		}
		catch ( const std::exception &e ) { return sq_throwerror( vm, e.what() ); }
	}

	static SQInteger close_import_scan( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		auto &reader = self.import_reader( vm );
		reader.scan.reset();
		// Do not destroy an unfinished std::async future on the frame thread.
		if ( reader.load.valid() &&
			reader.load.wait_for( std::chrono::seconds( 0 ) ) == std::future_status::ready )
			reader.load = {};
		return 0;
	}

	static SQInteger save_system( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *id = nullptr, *title = nullptr;
		HSQOBJECT versions, rows;
		SQBool refresh = SQFalse;
		if ( !self.m_allow_dialog || self.m_cancelled
			|| ( sq_gettop( vm ) != 5 && ( sq_gettop( vm ) != 6 || !self.m_local || SQ_FAILED( sq_getbool( vm, 6, &refresh ) ) ) )
			|| SQ_FAILED( sq_getstring( vm, 2, &id ) ) || SQ_FAILED( sq_getstring( vm, 3, &title ) )
			|| !wizzard_id( id ) || !*title || !wizzard_line( title )
			|| sq_gettype( vm, 4 ) != OT_ARRAY || sq_gettype( vm, 5 ) != OT_ARRAY )
			return sq_throwerror( vm, "Invalid Wizzard system" );
		sq_getstackobj( vm, 4, &versions );
		sq_getstackobj( vm, 5, &rows );

		rapidjson::Document index;
		if ( !read_wizzard_index( self.m_settings, index ) )
			return sq_throwerror( vm, "Could not read user/config/wizzard.json" );
		auto &alloc = index.GetAllocator();
		rapidjson::Value new_versions, new_rows;
		if ( !read_wizzard_json( Sqrat::Object( versions, vm ), new_versions, alloc )
			|| !read_wizzard_json( Sqrat::Object( rows, vm ), new_rows, alloc ) )
			return sq_throwerror( vm, "Invalid Wizzard import data" );

		auto old = index.FindMember( id );
		const bool updating = old != index.MemberEnd() && self.m_settings.wizzard_system_exists( id );
		rapidjson::Value record( rapidjson::kObjectType );
		if ( updating )
		{
			if ( !old->value.IsObject() || !old->value.HasMember( "rows" ) || !old->value["rows"].IsArray()
				|| !old->value.HasMember( "versions" ) || !old->value["versions"].IsArray() )
				return sq_throwerror( vm, "Invalid existing Wizzard system" );
			record.Swap( old->value );
		}
		else
		{
			record.AddMember( "title", rapidjson::Value( title, alloc ), alloc );
			record.AddMember( "versions", rapidjson::Value( rapidjson::kArrayType ), alloc );
			record.AddMember( "rows", rapidjson::Value( rapidjson::kArrayType ), alloc );
		}
		for ( auto &version : new_versions.GetArray() )
		{
			if ( !version.IsString() ) return sq_throwerror( vm, "Invalid Wizzard version" );
			if ( std::find( record["versions"].Begin(), record["versions"].End(), version ) == record["versions"].End() )
				record["versions"].PushBack( version, alloc );
		}

		// A refresh replaces only the imported MAME rows in the requested collections.
		std::map<std::string, std::string> replaced;
		if ( refresh )
		{
			if ( !updating || new_rows.Empty() ) return sq_throwerror( vm, "No MAME releases to update" );
			std::set<std::string> collections;
			for ( const auto &row : new_rows.GetArray() )
			{
				const auto key = wizzard_field( row, "version" );
				if ( ( key != "arcade-merged" && key != "arcade-split"
						&& !( ( key.find( "software-merged/" ) == 0 || key.find( "software-split/" ) == 0 )
							&& wizzard_launch_token( key.substr( key.find( '/' ) + 1 ), "-" ) ) )
					|| wizzard_field( row, "launch_profile" ) != "mame"
					|| wizzard_field( row, "rom_file" ).find( "MAME/" + key + "/" ) != 0 )
					return sq_throwerror( vm, "Invalid MAME collection update" );
				collections.insert( key );
			}
			auto &old_rows = record["rows"];
			auto end = std::remove_if( old_rows.Begin(), old_rows.End(), [&]( const auto &row ) {
				const auto key = wizzard_field( row, "version" );
				if ( !collections.count( key ) || wizzard_field( row, "launch_profile" ) != "mame" ) return false;
				const auto version = wizzard_field( row, "mame_version" );
				const auto folder = version + "/" + key;
				const bool legacy = version.size() > 2 && version.find( "0." ) == 0
					&& version.find_first_not_of( "0123456789", 2 ) == std::string::npos
					&& wizzard_field( row, "rom_file" ).find( "MAME/" + folder + "/" ) == 0;
				replaced.emplace( wizzard_field( row, "name" ), legacy ? folder : "" );
				return true;
			} );
			old_rows.Erase( end, old_rows.End() );
		}
		std::set<std::string> names;
		FeRomInfoListType romlist;
		for ( auto &row : new_rows.GetArray() )
		{
			const auto name = wizzard_field( row, "name" );
			const auto game_title = wizzard_field( row, "title" );
			const auto clone = wizzard_field( row, "clone" );
			const auto path = std::filesystem::u8path( name );
			if ( name.empty() || game_title.empty() || !wizzard_line( name ) || !wizzard_line( game_title )
				|| !wizzard_line( clone ) || path.has_root_path() || path.lexically_normal() != path
				|| name.find_first_of( "\\:" ) != std::string::npos
				|| std::find( path.begin(), path.end(), std::filesystem::path( ".." ) ) != path.end()
				|| !names.insert( lowercase( name ) ).second )
				return sq_throwerror( vm, "Invalid or duplicate Wizzard game name" );

			FeRomInfo game( name );
			game.set_info( FeRomInfo::Title, game_title );
			game.set_info( FeRomInfo::Emulator, id );
			game.set_info( FeRomInfo::Cloneof, clone );
			const auto rom_file = wizzard_field( row, "rom_file" );
			const auto launch_name = wizzard_field( row, "launch_name" );
			const auto launch_system = wizzard_field( row, "launch_system" );
			const auto launch_profile = wizzard_field( row, "launch_profile" );
			if ( ( !rom_file.empty() && ( !FeUtil::safe_relative_path( rom_file ) || !wizzard_line( rom_file )
					|| rom_file.find( '"' ) != std::string::npos ) )
				|| ( !launch_name.empty() && !wizzard_launch_token( launch_name, ".-:" ) )
				|| ( !launch_system.empty() && !wizzard_launch_token( launch_system, ".-" ) )
				|| ( !launch_profile.empty() && ( launch_profile.size() > 32 || !wizzard_id( launch_profile )
					|| launch_profile.find( "--" ) != std::string::npos
					|| std::string_view( id ).size() + launch_profile.size() + 2 > 100 ) ) )
				return sq_throwerror( vm, "Invalid Wizzard ROM file or launch identifier" );
			game.set_info( FeRomInfo::RomFile, rom_file );
			game.set_info( FeRomInfo::LaunchName, launch_name );
			game.set_info( FeRomInfo::LaunchSystem, launch_system );
			game.set_info( FeRomInfo::LaunchProfile, launch_profile );
			const auto metadata = row.FindMember( "metadata" );
			if ( metadata != row.MemberEnd() && metadata->value.IsObject() )
			{
				static constexpr std::pair<const char *, FeRomInfo::Index> fields[] = {
					{ "year", FeRomInfo::Year },
					{ "manufacturer", FeRomInfo::Manufacturer },
					{ "category", FeRomInfo::Category },
					{ "players", FeRomInfo::Players },
				};
				for ( const auto &[key, field] : fields )
				{
					const auto value = wizzard_field( metadata->value, key );
					if ( !value.empty() && wizzard_line( value ) )
						game.set_info( field, value );
				}
			}
			romlist.push_back( std::move( game ) );
			record["rows"].PushBack( row, alloc );
		}
		if ( romlist.empty() && !updating ) return sq_throwerror( vm, "No games found for this system" );
		if ( old == index.MemberEnd() ) index.AddMember( rapidjson::Value( id, alloc ), record, alloc );
		else old->value.Swap( record );

		rapidjson::StringBuffer buffer;
		rapidjson::Writer<rapidjson::StringBuffer> writer( buffer );
		index.Accept( writer );
		std::string error;
		if ( !self.m_settings.save_wizzard_system( id, title, updating, romlist, buffer.GetString(), error, replaced ) )
			return sq_throwerror( vm, error.c_str() );
		self.m_settings_changed = true;
		return 0;
	}

	// A wizard may rediscover components only beside an executable chosen by the user.
	static bool emulator_component_name( const std::string &name )
	{
		return !name.empty() && name.size() <= 128 && name != "." && name != ".."
			&& name.find_first_not_of( "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-" ) == std::string::npos;
	}

	std::filesystem::path emulator_path_setting( const std::string &name ) const
	{
		namespace fs = std::filesystem;
		if ( !emulator_component_name( m_name ) || !emulator_component_name( name ) )
			throw std::runtime_error( "Invalid wizard or executable name" );
		const auto folder = fs::u8path( m_settings.get_user_dir() + FE_CFG_SUBDIR );
		const auto file = folder / ( "wizzard-executable-" + m_name + "-" + name + ".txt" );
		if ( !m_settings.core().write_allowed( file.u8string() ) )
			throw std::runtime_error( "Executable setting must be inside the AM+ profile" );
		return file;
	}

	std::string saved_emulator_path( const std::string &name ) const
	{
		namespace fs = std::filesystem;
		const auto path = emulator_path_setting( name );
		std::error_code error;
		const auto status = fs::symlink_status( path, error );
		if ( !fs::exists( status ) && ( !error || error == std::errc::no_such_file_or_directory ) ) return {};
		if ( error || !fs::is_regular_file( status ) || fs::file_size( path ) > 4096 )
			throw std::runtime_error( "Invalid wizard executable setting" );
		nowide::ifstream input( path.u8string(), std::ios::binary );
		std::string value{ std::istreambuf_iterator<char>( input ), {} };
		if ( !input || !wizzard_line( value ) ) throw std::runtime_error( "Could not read wizard executable setting" );
		return value;
	}

	static SQInteger emulator_path( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *name = nullptr;
		SQBool edit = SQFalse;
		if ( sq_gettop( vm ) != 3 || SQ_FAILED( sq_getstring( vm, 2, &name ) )
			|| SQ_FAILED( sq_getbool( vm, 3, &edit ) ) || ( edit && !self.m_running_action ) )
			return sq_throwerror( vm, "Invalid wizard executable setting request" );
		try
		{
			namespace fs = std::filesystem;
			std::string value = self.saved_emulator_path( name );
			if ( edit )
			{
				const std::string title = std::string( "Enter the full path to " ) + name;
				const bool accepted = self.m_overlay.edit_dialog( title, value );
				self.m_overlay.clear_menu_command();
				if ( !accepted )
				{
					sq_pushnull( vm );
					return 1;
				}
				FeSettings::WizzardEmulatorRecipe recipe;
				recipe.executable_name = name;
				std::string path, args, error;
				if ( !self.m_settings.resolve_wizzard_emulator( recipe, value, path, args, error ) )
					return sq_throwerror( vm, error.c_str() );
				const auto file = self.emulator_path_setting( name );
				const auto temp = fs::u8path( file.u8string() + ".tmp" );
				std::error_code status_error;
				if ( fs::exists( fs::symlink_status( temp, status_error ) )
					|| ( status_error && status_error != std::errc::no_such_file_or_directory ) )
					return sq_throwerror( vm, "Could not stage wizard executable setting" );
				nowide::ofstream out( temp.u8string(), std::ios::binary );
				out << path;
				out.close();
				bool saved = !!out;
				if ( saved )
				{
#ifdef _WIN32
					saved = MoveFileExW( temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING ) != 0;
#else
					fs::rename( temp, file, status_error );
					saved = !status_error;
#endif
				}
				if ( !saved )
				{
					fs::remove( temp, status_error );
					return sq_throwerror( vm, "Could not save wizard executable setting" );
				}
				value = path;
			}
			sq_pushstring( vm, value.c_str(), value.size() );
			return 1;
		}
		catch ( const std::exception &error )
		{
			return sq_throwerror( vm, error.what() );
		}
	}

	static SQInteger emulator_components( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *name = nullptr, *binary_dir = nullptr, *info_dir = nullptr, *suffix = nullptr;
		if ( !self.m_running_action || sq_gettop( vm ) != 5 || SQ_FAILED( sq_getstring( vm, 2, &name ) )
			|| SQ_FAILED( sq_getstring( vm, 3, &binary_dir ) ) || !emulator_component_name( binary_dir )
			|| SQ_FAILED( sq_getstring( vm, 4, &info_dir ) ) || !emulator_component_name( info_dir )
			|| SQ_FAILED( sq_getstring( vm, 5, &suffix ) ) || !emulator_component_name( suffix ) )
			return sq_throwerror( vm, "Invalid emulator component request" );
		try
		{
			namespace fs = std::filesystem;
			Sqrat::Array result( vm );
			const auto saved = self.saved_emulator_path( name );
			if ( !saved.empty() )
			{
				FeSettings::WizzardEmulatorRecipe recipe;
				recipe.executable_name = name;
				std::string executable, args, error;
				if ( !self.m_settings.resolve_wizzard_emulator( recipe, saved, executable, args, error ) )
					return sq_throwerror( vm, error.c_str() );
				const auto folder = fs::u8path( executable ).parent_path();
				const auto binaries = folder / binary_dir;
				const auto metadata = folder / info_dir;
				std::error_code status_error;
				if ( fs::is_directory( fs::symlink_status( binaries, status_error ) )
					&& fs::is_directory( fs::symlink_status( metadata, status_error ) )
					&& fs::canonical( binaries ).parent_path() == fs::canonical( folder )
					&& fs::canonical( metadata ).parent_path() == fs::canonical( folder ) )
				{
					const std::string ending = suffix;
					for ( const auto &entry : fs::directory_iterator( binaries ) )
					{
						if ( result.Length() >= 2048 ) break;
						const auto leaf = entry.path().filename().u8string();
						if ( !emulator_component_name( leaf ) || leaf.size() <= ending.size()
							|| leaf.compare( leaf.size() - ending.size(), ending.size(), ending ) != 0
							|| !fs::is_regular_file( entry.symlink_status() ) ) continue;
						const auto path = metadata / ( entry.path().stem().u8string() + ".info" );
						if ( !fs::is_regular_file( fs::symlink_status( path, status_error ) ) || fs::file_size( path ) > 16384 ) continue;
						nowide::ifstream in( path.u8string(), std::ios::binary );
						char bytes[ 16385 ];
						in.read( bytes, sizeof( bytes ) );
						const auto length = in.gcount();
						if ( !in.eof() || in.bad() || length == 0 || std::find( bytes, bytes + length, '\0' ) != bytes + length )
							continue;
						Sqrat::Table item( vm );
						item.SetValue( "file", ( fs::path( binary_dir ) / leaf ).generic_u8string() );
						item.SetValue( "info", std::string( bytes, length ) );
						result.Append( item );
					}
				}
			}
			sq_pushobject( vm, result.GetObject() );
			return 1;
		}
		catch ( const std::exception &error )
		{
			return sq_throwerror( vm, error.what() );
		}
	}

#if defined(USE_LIBCURL) && defined(USE_LIBARCHIVE)
	template <typename Function>
	auto package_progress( const std::string &title, Function function )
	{
		FeWizzardPackage::Transfer transfer;
		const auto previous_title = std::exchange( m_progress_title, title );
		const auto previous_detail = std::exchange( m_progress_detail, {} );
		const auto previous_percent = std::exchange( m_progress_percent, -1 );
		const bool previous_cancel = std::exchange( m_cancelled, false );
		struct Restore
		{
			FeWizzard &self;
			std::string title, detail;
			int percent;
			bool cancelled;
			~Restore()
			{
				self.m_progress_title = std::move( title );
				self.m_progress_detail = std::move( detail );
				self.m_progress_percent = percent;
				self.m_cancelled = cancelled;
			}
		} restore{ *this, previous_title, previous_detail, previous_percent, previous_cancel };
		auto pending = std::async( std::launch::async, function, std::ref( transfer ) );
		while ( pending.wait_for( std::chrono::milliseconds( 40 ) ) != std::future_status::ready )
		{
			if ( transfer.cancel ) continue;
			const auto percent = transfer.percent.load();
			if ( !show_progress( percent > 0 && percent < 100 ? std::to_string( percent ) + "%" : "" ) )
				transfer.cancel = true;
		}
		return pending.get();
	}

	static SQInteger read_catalog( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const char *bytes, *digest, *prefix;
		const char *cache = nullptr;
		const auto argc = sq_gettop( vm );
		if ( ( argc != 4 && argc != 5 ) || SQ_FAILED( sq_getstring( vm, 2, &bytes ) )
			|| SQ_FAILED( sq_getstring( vm, 3, &digest ) ) || SQ_FAILED( sq_getstring( vm, 4, &prefix ) )
			|| ( argc == 5 && ( SQ_FAILED( sq_getstring( vm, 5, &cache ) ) || !wizzard_launch_token( cache, ".-" ) ) )
			|| sq_getsize( vm, 2 ) > 25 * 1024 * 1024 )
			return sq_throwerror( vm, "Expected compressed catalog, SHA-256 and collection prefix" );
		int size = sq_getsize( vm, 2 );
		try
		{
			std::string cached;
			const auto file = self.m_cache / ( std::string( "catalog-" ) + ( cache ? cache : "" ) + ".bin" );
			if ( cache && !size )
			{
				if ( !MameInfo::read_cache( file, cache, cached, 25 * 1024 * 1024 ) )
				{
					sq_pushnull( vm );
					return 1;
				}
				bytes = cached.data();
				size = cached.size();
			}
			std::string json;
			rapidjson::Document data;
			self.package_progress( "Reading ROM catalog...", [&]( FeWizzardPackage::Transfer &transfer ) {
				if ( ( cached.empty() || *digest ) && FeTorrent::sha256( bytes, size ) != digest )
					throw std::runtime_error( "ROM catalog checksum mismatch" );
				std::unique_ptr<archive, decltype( &archive_read_free )> input( archive_read_new(), archive_read_free );
				archive_entry *entry = nullptr;
				if ( !input || archive_read_support_format_raw( input.get() ) != ARCHIVE_OK
					|| archive_read_support_filter_gzip( input.get() ) != ARCHIVE_OK
					|| archive_read_open_memory( input.get(), bytes, size ) != ARCHIVE_OK
					|| archive_read_next_header( input.get(), &entry ) != ARCHIVE_OK )
					throw std::runtime_error( "Invalid compressed catalog" );
				char buffer[65536];
				while ( auto count = archive_read_data( input.get(), buffer, sizeof( buffer ) ) )
				{
					if ( transfer.cancel ) throw std::runtime_error( "Cancelled" );
					if ( count < 0 || json.size() + count > 256 * 1024 * 1024 )
						throw std::runtime_error( "Invalid ROM catalog size" );
					json.append( buffer, count );
				}
				data.ParseInsitu<rapidjson::kParseIterativeFlag | rapidjson::kParseValidateEncodingFlag>( json.data() );
				if ( data.HasParseError() || !data.IsObject() || !data.HasMember( "source" ) )
					throw std::runtime_error( "Invalid ROM catalog" );
				for ( const auto *field : { "assets", "releases" } )
				{
					if ( !data.HasMember( field ) || !data[field].IsObject() )
						throw std::runtime_error( "Incomplete ROM catalog" );
					auto &rows = data[field];
					for ( auto it = rows.MemberBegin(); it != rows.MemberEnd(); )
					{
						if ( std::strncmp( it->name.GetString(), prefix, std::strlen( prefix ) ) )
							it = rows.RemoveMember( it );
						else ++it;
					}
				}
				// Keep a compact identity for each ZIP, including shared clone archives.
				for ( auto &asset : data["assets"].GetObject() )
				{
					auto &zip = asset.value;
					if ( !zip.IsObject() || !zip.HasMember( "members" ) || !zip["members"].IsObject()
						|| zip.HasMember( "member_hash" ) )
						throw std::runtime_error( "Invalid ROM catalog archive" );
					std::set<std::string> members;
					for ( const auto &entry : zip["members"].GetObject() )
					{
						if ( !entry.value.IsString() || entry.value.GetStringLength() != 40 )
							throw std::runtime_error( "Invalid ROM catalog member" );
						members.insert( entry.value.GetString() );
					}
					const auto hash = FeTorrent::member_hash( members );
					zip.AddMember( "member_hash", rapidjson::Value( hash.c_str(), data.GetAllocator() ), data.GetAllocator() );
				}
				if ( cache && cached.empty() ) MameInfo::write_cache( file, cache, std::string( bytes, size ) );
			} );
			push_wizzard_json( vm, data, 0, true );
			return 1;
		}
		catch ( const std::exception &error ) { return sq_throwerror( vm, error.what() ); }
	}

	// Cache machine definitions once and software lists as systems are added.
	struct MameInfo
	{
		std::string executable, version, machine, software_list;
		std::filesystem::file_time_type modified;
		std::map<std::string, std::vector<std::pair<std::string, std::string>>> lists;
		std::map<std::string, std::set<std::string>> roms, dependencies, devices;
		std::map<std::string, std::string> parents;
		std::map<std::string, std::map<std::string, std::string>> disks;
		std::map<std::string, std::string> disk_titles;
		std::map<std::string, std::pair<std::string, std::string>> disk_files;
		bool dir2dat = false;
		std::string title;
		bool description = false;
		std::set<std::string> firmware;

		static void text( void *context, const char *value, int length )
		{
			auto &info = *static_cast<MameInfo *>( context );
			if ( info.description && info.title.size() < 1024 ) info.title.append( value, length );
		}

		static void start( void *context, const char *tag, const char **attributes )
		{
			auto &info = *static_cast<MameInfo *>( context );
			const auto attr = [attributes]( const char *key ) -> std::string {
				for ( auto a = attributes; *a; a += 2 )
					if ( !std::strcmp( *a, key ) ) return a[1];
				return {};
			};
			if ( info.dir2dat )
			{
				if ( !std::strcmp( tag, "machine" ) ) info.machine = attr( "name" );
				else if ( !std::strcmp( tag, "rom" ) )
				{
					auto path = info.machine + "/" + attr( "name" );
					std::replace( path.begin(), path.end(), '\\', '/' );
					if ( path.size() > 4 && path.compare( path.size() - 4, 4, ".chd" ) == 0 )
						info.disk_files[path] = { attr( "size" ), attr( "sha1" ) };
				}
				return;
			}
			info.description = !std::strcmp( tag, "description" );
			if ( info.description ) info.title.clear();
			else if ( !std::strcmp( tag, "softwarelist" ) && info.machine.empty() )
				info.software_list = attr( "name" );
			else if ( !std::strcmp( tag, "software" ) )
				info.machine = attr( "name" );
			else if ( !std::strcmp( tag, "mame" ) )
			{
				info.version = attr( "build" );
				info.version = info.version.substr( 0, info.version.find( ' ' ) );
			}
			else if ( !std::strcmp( tag, "machine" ) )
			{
				info.machine = attr( "name" );
				if ( attr( "runnable" ) == "no" || attr( "isbios" ) == "yes" )
					info.firmware.insert( info.machine );
				const auto parent = attr( "romof" );
				if ( !parent.empty() )
				{
					info.parents[info.machine] = parent;
					info.devices.try_emplace( info.machine );
				}
			}
			else if ( !info.machine.empty() && !std::strcmp( tag, "device_ref" ) )
				info.devices[info.machine].insert( attr( "name" ) );
			else if ( !info.machine.empty() && !std::strcmp( tag, "softwarelist" ) && !info.firmware.count( info.machine ) )
				info.lists[attr( "name" )].emplace_back( info.machine, attr( "filter" ) );
			else if ( !info.machine.empty() && !std::strcmp( tag, "rom" ) && !attr( "sha1" ).empty() )
				info.roms[info.machine].insert( attr( "sha1" ) );
			else if ( !info.machine.empty() && !std::strcmp( tag, "disk" ) && !attr( "sha1" ).empty()
				&& attr( "optional" ) != "yes" )
			{
				info.disks[info.machine][attr( "name" )] = attr( "sha1" );
				if ( !info.title.empty() ) info.disk_titles[info.machine] = info.title;
			}
		}

		void resolve_dependencies()
		{
			// The release already names its parent ZIPs. Follow romof through
			// clones to the BIOS, without importing another game's devices.
			for ( const auto &[name, refs] : devices )
			{
				if ( firmware.count( name ) ) continue;
				std::set<std::string> seen, required;
				std::vector<std::string> pending{ name };
				while ( !pending.empty() )
				{
					auto current = pending.back();
					pending.pop_back();
					if ( !seen.insert( current ).second ) continue;
					if ( current != name && firmware.count( current ) && roms.count( current ) )
						required.insert( current );
					if ( current == name || firmware.count( current ) )
					{
						const auto it = devices.find( current );
						if ( it != devices.end() ) pending.insert( pending.end(), it->second.begin(), it->second.end() );
					}
					const auto parent = parents.find( current );
					if ( parent != parents.end() ) pending.push_back( parent->second );
				}
				if ( !required.empty() ) dependencies.emplace( name, std::move( required ) );
			}
			devices.clear();
			parents.clear();
		}

		void query( FeWizzardPackage::Transfer &transfer, const char *option, const char *filter = nullptr )
		{
			const char *args[] = { executable.c_str(), "-noreadconfig", option, filter, nullptr };
			const auto props = SDL_CreateProperties();
			SDL_SetPointerProperty( props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args );
			SDL_SetNumberProperty( props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP );
			SDL_SetNumberProperty( props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL );
			SDL_SetStringProperty( props, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING,
				std::filesystem::u8path( executable ).parent_path().u8string().c_str() );
			std::unique_ptr<SDL_Process, decltype( &SDL_DestroyProcess )> process(
				SDL_CreateProcessWithProperties( props ), SDL_DestroyProcess );
			SDL_DestroyProperties( props );
			if ( !process ) throw std::runtime_error( "Could not start MAME" );
			std::unique_ptr<XML_ParserStruct, decltype( &XML_ParserFree )> parser( XML_ParserCreate( nullptr ), XML_ParserFree );
			XML_SetUserData( parser.get(), this );
			XML_SetStartElementHandler( parser.get(), start );
			XML_SetCharacterDataHandler( parser.get(), text );
			XML_SetEndElementHandler( parser.get(), []( void *context, const char * ) {
				static_cast<MameInfo *>( context )->description = false;
			} );
			auto *output = SDL_GetProcessOutput( process.get() );
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes( 2 );
			char buffer[65536];
			while ( output && !transfer.cancel && std::chrono::steady_clock::now() < deadline )
			{
				const auto count = SDL_ReadIO( output, buffer, sizeof( buffer ) );
				if ( !count && SDL_GetIOStatus( output ) == SDL_IO_STATUS_NOT_READY )
				{
					std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
					continue;
				}
				if ( !std::strcmp( option, "-version" ) )
				{
					version.append( buffer, count );
					if ( version.size() > 256 ) break;
					if ( count ) continue;
					version = version.substr( 0, version.find_first_of( " \r\n" ) );
					if ( !version.empty() && version.find_first_not_of( "0123456789." ) == std::string::npos ) return;
					break;
				}
				if ( XML_Parse( parser.get(), buffer, count, !count ) == XML_STATUS_ERROR ) break;
				if ( !count && ( filter ? software_list == filter : !version.empty() && !lists.empty() ) ) return;
				if ( !count ) break;
			}
			SDL_KillProcess( process.get(), true );
			throw std::runtime_error( transfer.cancel ? "Cancelled" : "Could not read MAME definitions" );
		}

		void read_software( FeWizzardPackage::Transfer &transfer, const char *list )
		{
			const auto file = std::filesystem::u8path( executable ).parent_path() / "hash" / ( std::string( list ) + ".xml" );
			nowide::ifstream input( file.u8string(), std::ios::binary );
			if ( !input ) return query( transfer, "-getsoftlist", list );
			std::unique_ptr<XML_ParserStruct, decltype( &XML_ParserFree )> parser( XML_ParserCreate( nullptr ), XML_ParserFree );
			XML_SetUserData( parser.get(), this );
			XML_SetStartElementHandler( parser.get(), start );
			char buffer[65536];
			while ( input && !transfer.cancel )
			{
				input.read( buffer, sizeof( buffer ) );
				if ( XML_Parse( parser.get(), buffer, input.gcount(), input.eof() ) == XML_STATUS_ERROR ) break;
				if ( input.eof() && software_list == list ) return;
			}
			throw std::runtime_error( transfer.cancel ? "Cancelled" : "Could not read " + file.u8string() );
		}

		static bool read_cache( const std::filesystem::path &file, const std::string &key,
			std::string &data, std::size_t limit )
		{
			try
			{
				if ( !FeUtil::plain_file( file ) || std::filesystem::file_size( file ) > limit + 256 ) return false;
				nowide::ifstream in( file.u8string(), std::ios::binary );
				std::string header, digest;
				if ( !std::getline( in, header ) || header != "AM+ MAME 2 " + key || !std::getline( in, digest ) ) return false;
				const auto size = std::filesystem::file_size( file );
				const auto offset = static_cast<std::size_t>( in.tellg() );
				if ( offset >= size || size - offset > limit ) return false;
				data.resize( size - offset );
				if ( !in.read( data.data(), data.size() ) || FeTorrent::sha256( data.data(), data.size() ) != digest ) return false;
				FeDebug() << "Loaded MAME cache: " << file.u8string() << std::endl;
				return true;
			}
			catch ( const std::exception & ) { return false; }
		}

		bool load( const std::filesystem::path &file, const std::string &key )
		{
			std::string data;
			if ( !read_cache( file, key, data, 256 * 1024 * 1024 ) ) return false;
			try
			{
				std::istringstream stream( data, std::ios::binary );
				cereal::BinaryInputArchive archive( stream );
				archive( lists, roms, firmware, dependencies, disks, disk_titles );
				return true;
			}
			catch ( const std::exception &error )
			{
				lists.clear();
				roms.clear();
				firmware.clear();
				dependencies.clear();
				disks.clear();
				disk_titles.clear();
				FeDebug() << "Could not read MAME cache: " << error.what() << std::endl;
				return false;
			}
		}

		void save( const std::filesystem::path &file, const std::string &key ) const
		{
			std::ostringstream stream( std::ios::binary );
			cereal::BinaryOutputArchive archive( stream );
			archive( lists, roms, firmware, dependencies, disks, disk_titles );
			write_cache( file, key, stream.str() );
		}

		static void write_cache( const std::filesystem::path &file, const std::string &key, const std::string &data )
		{
			namespace fs = std::filesystem;
			try
			{
				const auto dir = file.parent_path();
				fs::create_directory( dir.parent_path() );
				if ( !FeUtil::plain_directory( dir.parent_path() ) ) throw std::runtime_error( "Invalid profile cache directory" );
				fs::create_directory( dir );
				if ( !FeUtil::plain_directory( dir ) ) throw std::runtime_error( "Invalid Wizzard cache directory" );
				auto temp = file;
				temp += ".tmp";
				if ( fs::is_symlink( temp ) || ( fs::exists( temp ) && !FeUtil::plain_file( temp ) ) )
					throw std::runtime_error( "Invalid temporary cache file" );
				nowide::ofstream out( temp.u8string(), std::ios::binary );
				out << "AM+ MAME 2 " << key << '\n' << FeTorrent::sha256( data.data(), data.size() ) << '\n' << data;
				out.close();
				if ( !out ) throw std::runtime_error( "Could not write MAME cache" );
				fs::rename( temp, file );
				FeDebug() << "Saved MAME cache: " << file.u8string() << std::endl;
			}
			catch ( const std::exception &error )
			{
				FeLog() << "Could not save MAME cache: " << error.what() << std::endl;
			}
		}
	} m_mame;
	std::map<std::string, MameInfo> m_software;

	static SQInteger read_chds( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const char *key, *bytes, *hash;
		SQBool files = SQFalse;
		if ( ( sq_gettop( vm ) != 4 && ( sq_gettop( vm ) != 5 || SQ_FAILED( sq_getbool( vm, 5, &files ) ) ) )
			|| SQ_FAILED( sq_getstring( vm, 2, &key ) ) || !wizzard_launch_token( key, ".-" )
			|| SQ_FAILED( sq_getstring( vm, 3, &bytes ) ) || SQ_FAILED( sq_getstring( vm, 4, &hash ) )
			|| sq_getsize( vm, 3 ) > 16 * 1024 * 1024 )
			return sq_throwerror( vm, "Expected CHD catalog name, DAT ZIP and info hash" );
		try
		{
			const auto file = self.m_cache / ( std::string( files ? "chd-files-" : "chd-" ) + key + ".bin" );
			const bool fresh = sq_getsize( vm, 3 ) != 0;
			std::string data;
			if ( fresh ) data = std::string( hash ) + std::string( bytes, sq_getsize( vm, 3 ) );
			else if ( !MameInfo::read_cache( file, key, data, 16 * 1024 * 1024 + 40 ) )
			{
				sq_pushnull( vm );
				return 1;
			}
			if ( data.size() <= 40 || ( fresh && sq_getsize( vm, 4 ) != 40 )
				|| data.find_first_not_of( "0123456789abcdef" ) < 40 )
				throw std::runtime_error( "Invalid CHD info hash" );
			std::unique_ptr<archive, decltype( &archive_read_free )> zip( archive_read_new(), archive_read_free );
			if ( !zip || archive_read_support_format_zip( zip.get() ) != ARCHIVE_OK
				|| archive_read_open_memory( zip.get(), data.data() + 40, data.size() - 40 ) != ARCHIVE_OK )
				throw std::runtime_error( "Invalid CHD catalog" );
			Sqrat::Table result( vm ), paths( vm );
			result.SetValue( "info_hash", data.substr( 0, 40 ) );
			archive_entry *entry = nullptr;
			char buffer[65536];
			int status, count = 0;
			std::size_t total = 0;
			while ( ( status = archive_read_next_header( zip.get(), &entry ) ) == ARCHIVE_OK )
			{
				const auto name = std::filesystem::u8path( archive_entry_pathname( entry ) ).stem().u8string();
				const auto prefix = std::string( key ).find( "software-" ) == 0 ? name + "/" : "";
				MameInfo dat;
				dat.dir2dat = files;
				std::unique_ptr<XML_ParserStruct, decltype( &XML_ParserFree )> parser( XML_ParserCreate( nullptr ), XML_ParserFree );
				XML_SetUserData( parser.get(), &dat );
				XML_SetStartElementHandler( parser.get(), MameInfo::start );
				for ( ;; )
				{
					const auto size = archive_read_data( zip.get(), buffer, sizeof( buffer ) );
					if ( size < 0 || ( total += size ) > 64 * 1024 * 1024
						|| XML_Parse( parser.get(), buffer, size, !size ) == XML_STATUS_ERROR )
						throw std::runtime_error( "Invalid CHD definitions" );
					if ( !size ) break;
				}
				for ( const auto &[path, digest] : dat.disk_files )
				{
					const auto &[size, sha1] = digest;
					if ( !FeUtil::safe_relative_path( path ) || sha1.size() != 40
						|| sha1.find_first_not_of( "0123456789abcdef" ) != std::string::npos
						|| size.empty() || size.size() > 18 || size.find_first_not_of( "0123456789" ) != std::string::npos )
						throw std::runtime_error( "Invalid CHD file record" );
					Sqrat::Table record( vm );
					record.SetValue( "size", size );
					record.SetValue( "sha1", sha1 );
					paths.Bind( path.c_str(), record );
					++count;
				}
				for ( const auto &[machine, disks] : dat.disks )
					for ( const auto &[disk, sha1] : disks )
					{
						const auto path = prefix + machine + "/" + disk + ".chd";
						if ( !FeUtil::safe_relative_path( path ) || sha1.size() != 40 )
							throw std::runtime_error( "Invalid CHD path or digest" );
						paths.SetValue( ( prefix + sha1 ).c_str(), path );
						++count;
					}
			}
			if ( status != ARCHIVE_EOF || !count ) throw std::runtime_error( "Incomplete CHD catalog" );
			if ( fresh ) MameInfo::write_cache( file, key, data );
			result.Bind( files ? "files" : "paths", paths );
			sq_pushobject( vm, result.GetObject() );
			return 1;
		}
		catch ( const std::exception &error ) { return sq_throwerror( vm, error.what() ); }
	}

	static SQInteger mame_info( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const char *list = nullptr, *release = nullptr;
		const auto argc = sq_gettop( vm );
		if ( argc > 3 || ( argc >= 2 && ( SQ_FAILED( sq_getstring( vm, 2, &list ) )
			|| ( *list && !wizzard_launch_token( list, "-" ) ) ) )
			|| ( argc == 3 && ( SQ_FAILED( sq_getstring( vm, 3, &release ) ) || !wizzard_launch_token( release, ".-" ) ) ) )
			return sq_throwerror( vm, "Expected a software list name or an empty string and an optional release" );
		try
		{
#ifdef SDL_PLATFORM_WINDOWS
			const std::string name = "mame.exe";
#else
			const std::string name = "mame";
#endif
			const auto saved = self.saved_emulator_path( name );
			if ( saved.empty() ) { sq_pushnull( vm ); return 1; }
			const auto path = std::filesystem::u8path( saved );
			if ( !path.is_absolute() || lowercase( path.filename().u8string() ) != name )
				return sq_throwerror( vm, "Invalid MAME executable" );
			const auto modified = std::filesystem::last_write_time( path );
			auto &info = self.m_mame;
			if ( info.executable != saved || info.modified != modified )
			{
				MameInfo next;
				next.executable = saved;
				next.modified = modified;
				self.package_progress( "Checking MAME...", [&]( FeWizzardPackage::Transfer &transfer ) {
					next.query( transfer, "-version" );
					const auto file = self.m_cache / "mame.bin";
					if ( !next.load( file, "disks " + next.version ) )
					{
						FeDebug() << "Scanning MAME " << next.version << " machines" << std::endl;
						next.query( transfer, "-listxml" );
						next.resolve_dependencies();
						next.save( file, "disks " + next.version );
					}
				} );
				info = std::move( next );
				self.m_software.clear();
			}
			if ( list && *list && !self.m_software.count( list ) && info.lists.count( list ) )
			{
				MameInfo software;
				software.executable = saved;
				self.package_progress( "Checking software list...", [&]( FeWizzardPackage::Transfer &transfer ) {
					const auto file = self.m_cache / ( std::string( "mame-" ) + list + ".bin" );
					if ( !software.load( file, "disks " + info.version ) )
					{
						FeDebug() << "Scanning MAME software list: " << list << std::endl;
						software.read_software( transfer, list );
						software.save( file, "disks " + info.version );
					}
				} );
				self.m_software.emplace( list, std::move( software ) );
			}
			Sqrat::Table result( vm );
			result.SetValue( "version", info.version );
			result.SetValue( "executable", saved );
			sq_pushobject( vm, result.GetObject() );
			if ( !list ) return 1;
			const auto &definitions = *list ? self.m_software[list] : info;
			Sqrat::Table disks( vm ), titles( vm );
			for ( const auto &[name, files] : definitions.disks )
			{
				if ( ( release && name != release ) || definitions.firmware.count( name ) ) continue;
				Sqrat::Table values( vm );
				for ( const auto &[file, hash] : files ) values.SetValue( file.c_str(), hash );
				disks.Bind( name.c_str(), values );
				const auto title = definitions.disk_titles.find( name );
				if ( title != definitions.disk_titles.end() ) titles.SetValue( name.c_str(), title->second );
			}
			result.Bind( "disks", disks );
			result.Bind( "disk_titles", titles );
			const auto push_strings = [vm]( const std::set<std::string> &values ) {
				sq_newarray( vm, 0 );
				for ( const auto &value : values )
				{
					sq_pushstring( vm, value.c_str(), -1 );
					sq_arrayappend( vm, -2 );
				}
			};
			if ( release )
			{
				const auto &roms = *list ? self.m_software[list].roms : info.roms;
				sq_pushstring( vm, "hashes", -1 );
				const auto it = roms.find( release );
				if ( it != roms.end() ) push_strings( it->second );
				else sq_newarray( vm, 0 );
				sq_newslot( vm, -3, SQFalse );
				if ( !*list )
				{
					sq_pushstring( vm, "dependencies", -1 );
					const auto deps = info.dependencies.find( release );
					if ( deps != info.dependencies.end() ) push_strings( deps->second );
					else sq_newarray( vm, 0 );
					sq_newslot( vm, -3, SQFalse );
					return 1;
				}
			}
			if ( *list )
			{
				sq_pushstring( vm, "machines", -1 );
				sq_newarray( vm, 0 );
				for ( const auto &machine : info.lists[list] )
				{
					sq_newarray( vm, 0 );
					sq_pushstring( vm, machine.first.c_str(), -1 );
					sq_arrayappend( vm, -2 );
					sq_pushstring( vm, machine.second.c_str(), -1 );
					sq_arrayappend( vm, -2 );
					sq_arrayappend( vm, -2 );
				}
			}
			else
			{
				sq_pushstring( vm, "dependencies", -1 );
				sq_newtable( vm );
				for ( const auto &machine : info.dependencies )
				{
					sq_pushstring( vm, machine.first.c_str(), -1 );
					push_strings( machine.second );
					sq_newslot( vm, -3, SQFalse );
				}
				sq_newslot( vm, -3, SQFalse );
				auto required = info.firmware;
				for ( const auto &list : info.lists )
					for ( const auto &host : list.second ) required.insert( host.first );
				sq_pushstring( vm, "requirements", -1 );
				sq_newtable( vm );
				for ( const auto &name : required )
				{
					const auto it = info.roms.find( name );
					if ( it == info.roms.end() ) continue;
					sq_pushstring( vm, name.c_str(), -1 );
					push_strings( it->second );
					sq_newslot( vm, -3, SQFalse );
				}
				sq_newslot( vm, -3, SQFalse );
				sq_pushstring( vm, "roms", -1 );
				sq_newtable( vm );
				for ( const auto &machine : info.roms )
				{
					if ( info.firmware.count( machine.first ) ) continue;
					sq_pushstring( vm, machine.first.c_str(), -1 );
					push_strings( machine.second );
					sq_newslot( vm, -3, SQFalse );
				}
			}
			sq_newslot( vm, -3, SQFalse );
			return 1;
		}
		catch ( const std::exception &error ) { return sq_throwerror( vm, error.what() ); }
	}

	static SQInteger verify_roms( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const char *id;
		SQBool inspect = SQFalse;
		if ( ( sq_gettop( vm ) != 4 && ( sq_gettop( vm ) != 5 || SQ_FAILED( sq_getbool( vm, 5, &inspect ) ) ) )
			|| SQ_FAILED( sq_getstring( vm, 2, &id ) ) || !wizzard_id( id )
			|| sq_gettype( vm, 3 ) != OT_ARRAY || sq_gettype( vm, 4 ) != OT_ARRAY )
			return sq_throwerror( vm, "Expected emulator, ROM names and member hashes" );
		const auto *emu = self.m_settings.get_emulator( id );
		if ( !emu ) return sq_throwerror( vm, "Emulator is not configured" );
		try
		{
			std::vector<std::string> names;
			std::set<std::string> missing;
			for ( int slot : { 3, 4 } )
			{
				const auto count = sq_getsize( vm, slot );
				if ( count < 1 || count > ( slot == 3 ? 256 : 65536 ) )
					return sq_throwerror( vm, "Invalid ROM verification list" );
				for ( SQInteger i = 0; i < count; ++i )
				{
					sq_pushinteger( vm, i );
					const char *value;
					if ( SQ_FAILED( sq_get( vm, slot ) ) || SQ_FAILED( sq_getstring( vm, -1, &value ) ) )
						return sq_throwerror( vm, "Invalid ROM verification entry" );
					if ( slot == 4 ) missing.insert( value );
					else if ( FeUtil::safe_relative_path( value ) ) names.emplace_back( value );
					else return sq_throwerror( vm, "Expected a relative ROM name" );
					sq_pop( vm, 1 );
				}
			}
			std::vector<std::string> archives;
			self.package_progress( "Verifying ROMs...", [&]( FeWizzardPackage::Transfer &transfer ) {
				namespace fs = std::filesystem;
				for ( const auto &name : names )
				{
					std::string file;
					const bool disk = name.size() > 4 && name.compare( name.size() - 4, 4, ".chd" ) == 0;
					for ( const auto &path : emu->get_paths() )
					{
						const auto media = FeUtil::emulator_rom_root( *emu, path, name ) / fs::u8path( disk ? name : name + ".zip" );
						if ( FeUtil::plain_file( media ) ) { file = media.u8string(); break; }
					}
					if ( file.empty() ) throw std::runtime_error( "Missing MAME file: " + name );
					archives.push_back( disk ? FeTorrent::check_chd( file, missing )
						: FeTorrent::check_zip( file, missing, transfer.cancel ) );
				}
			} );
			if ( inspect && !missing.empty() )
			{
				sq_newarray( vm, 0 );
				for ( const auto &hash : archives )
				{
					sq_pushstring( vm, hash.c_str(), -1 );
					sq_arrayappend( vm, -2 );
				}
			}
			else sq_pushbool( vm, missing.empty() );
			return 1;
		}
		catch ( const std::exception &error ) { return sq_throwerror( vm, error.what() ); }
	}

	static SQInteger set_launch_system( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const char *id, *name, *system, *launch = nullptr;
		auto *rom = self.m_settings.get_present_state() == FeSettings::Layout_Showing
			? self.m_settings.get_rom_offset( 0, 0 ) : nullptr;
		if ( !rom || ( sq_gettop( vm ) != 4 && ( sq_gettop( vm ) != 5 || SQ_FAILED( sq_getstring( vm, 5, &launch ) )
				|| !wizzard_launch_token( launch, ".-:" ) ) ) || SQ_FAILED( sq_getstring( vm, 2, &id ) )
			|| SQ_FAILED( sq_getstring( vm, 3, &name ) ) || SQ_FAILED( sq_getstring( vm, 4, &system ) )
			|| rom->get_info( FeRomInfo::Emulator ) != id || rom->get_info( FeRomInfo::Romname ) != name
			|| rom->get_info( FeRomInfo::LaunchProfile ).empty() || ( ( !launch || *system ) && !wizzard_launch_token( system, ".-" ) ) )
			return sq_throwerror( vm, "Invalid launch system or changed selection" );
		rom->set_info( FeRomInfo::LaunchSystem, system );
		if ( launch ) rom->set_info( FeRomInfo::LaunchName, launch );
		return 0;
	}

	static SQInteger package_architecture( HSQUIRRELVM vm )
	{
		const SQChar *path = nullptr;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getstring( vm, 2, &path ) ) )
			return sq_throwerror( vm, "Expected the emulator executable path" );
		try
		{
			auto architecture = FeWizzardPackage::architecture( std::filesystem::u8path( path ) );
#ifdef SDL_PLATFORM_MACOS
			int arm = 0;
			std::size_t size = sizeof( arm );
			if ( architecture == "universal" )
				architecture = sysctlbyname( "hw.optional.arm64", &arm, &size, nullptr, 0 ) == 0 && arm
					? "arm64" : "x86_64";
#endif
			sq_pushstring( vm, architecture.c_str(), architecture.size() );
			return 1;
		}
		catch ( const std::exception &error ) { return sq_throwerror( vm, error.what() ); }
	}

	static SQInteger package_path( HSQUIRRELVM vm )
	{
		const SQChar *path = nullptr;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getstring( vm, 2, &path ) ) )
			return sq_throwerror( vm, "Expected a path" );
		std::string expanded = path;
#ifndef SDL_PLATFORM_WINDOWS
		const char *xdg = nowide::getenv( "XDG_CONFIG_HOME" );
		if ( expanded.compare( 0, 17, "$XDG_CONFIG_HOME/" ) == 0 )
			expanded.replace( 0, 16, xdg && *xdg ? xdg : "~/.config" );
#endif
		expanded = clean_path( expanded );
		sq_pushstring( vm, expanded.c_str(), expanded.size() );
		return 1;
	}

	static SQInteger package_file_exists( HSQUIRRELVM vm )
	{
		const SQChar *path = nullptr;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getstring( vm, 2, &path ) ) )
			return sq_throwerror( vm, "Expected an absolute path" );
		try
		{
			const auto file = std::filesystem::u8path( path );
			sq_pushbool( vm, file.is_absolute() && FeUtil::plain_file( file ) );
			return 1;
		}
		catch ( const std::exception &error ) { return sq_throwerror( vm, error.what() ); }
	}

	static SQInteger package_components( HSQUIRRELVM vm )
	{
		namespace fs = std::filesystem;
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *bin = nullptr, *info = nullptr, *suffix = nullptr, *feed = nullptr, *manifest = nullptr;
		if ( sq_gettop( vm ) != 6 || SQ_FAILED( sq_getstring( vm, 2, &bin ) )
			|| SQ_FAILED( sq_getstring( vm, 3, &info ) ) || SQ_FAILED( sq_getstring( vm, 4, &suffix ) )
			|| !emulator_component_name( suffix ) || SQ_FAILED( sq_getstring( vm, 5, &feed ) )
			|| SQ_FAILED( sq_getstring( vm, 6, &manifest ) ) )
			return sq_throwerror( vm, "Invalid component catalog request" );
		try
		{
			using namespace FeWizzardPackage;
			const auto binaries = fs::u8path( bin ), metadata = fs::u8path( info );
			if ( !binaries.is_absolute() || !metadata.is_absolute() )
				throw std::runtime_error( "Component directories must be absolute" );
			struct Entry { std::string info, crc; bool installed = false; };
			const auto entries = self.package_progress( "Checking emulator components", [&]( Transfer &transfer )
			{
				std::map<std::string, Entry> entries;
				if ( fs::is_directory( binaries ) )
				{
					for ( const auto &file : fs::directory_iterator( binaries ) )
					{
						if ( transfer.cancel ) throw std::runtime_error( "Cancelled" );
						const auto leaf = file.path().filename().u8string();
						if ( !emulator_component_name( leaf ) || !ends_with( leaf, suffix ) ||
							!FeUtil::plain_file( file.path() ) ) continue;
						auto &entry = entries[leaf];
						entry.installed = true;
						const auto path = metadata / ( file.path().stem().u8string() + ".info" );
						if ( FeUtil::plain_file( path ) && fs::file_size( path ) <= 16384 )
						{
							nowide::ifstream in( path.u8string(), std::ios::binary );
							entry.info.assign( std::istreambuf_iterator<char>( in ), {} );
							if ( !in || entry.info.find( '\0' ) != std::string::npos ) entry.info.clear();
						}
					}
				}
				if ( !*feed || !*manifest ) return entries;
				std::istringstream index( fetch( feed, 1024 * 1024, transfer ) );
				std::string line;
				while ( std::getline( index, line ) )
				{
					if ( transfer.cancel ) throw std::runtime_error( "Cancelled" );
					std::istringstream row( line );
					std::string date, crc, name, extra;
					if ( !( row >> date >> crc >> name ) || row >> extra || crc.size() != 8 ||
						crc.find_first_not_of( "0123456789abcdefABCDEF" ) != std::string::npos ||
						!emulator_component_name( name ) || !ends_with( name, std::string( suffix ) + ".zip" ) )
						continue;
					name.resize( name.size() - 4 );
					entries[name].crc = lowercase( crc );
				}
				if ( entries.empty() ) throw std::runtime_error( "No packages in the component feed" );
				const auto bytes = fetch( manifest, 8 * 1024 * 1024, transfer );
				const std::string extension = fs::u8path( suffix ).extension().u8string();
				visit_zip( bytes, transfer, [&]( archive *zip, archive_entry *member, const std::string &name )
				{
					if ( !ends_with( name, ".info" ) ) return;
					const auto entry = entries.find( name.substr( 0, name.size() - 5 ) + extension );
					if ( entry != entries.end() && entry->second.info.empty() )
					{
						auto text = extract( zip, member, 16384 );
						if ( text.find( '\0' ) == std::string::npos ) entry->second.info = std::move( text );
					}
				} );
				return entries;
			} );
			Sqrat::Array result( vm );
			for ( const auto &[name, entry] : entries )
			{
				if ( entry.info.empty() ) continue;
				Sqrat::Table item( vm );
				item.SetValue( "file", ( binaries / name ).generic_u8string() );
				item.SetValue( "leaf", name );
				item.SetValue( "info", entry.info );
				item.SetValue( "installed", entry.installed );
				item.SetValue( "crc", entry.crc );
				result.Append( item );
			}
			sq_pushobject( vm, result.GetObject() );
			return 1;
		}
		catch ( const std::exception &error ) { return sq_throwerror( vm, error.what() ); }
	}

	static SQInteger package_install( HSQUIRRELVM vm )
	{
		namespace fs = std::filesystem;
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *source = nullptr, *file = nullptr, *metadata = nullptr, *info = nullptr, *crc = nullptr;
		const auto top = sq_gettop( vm );
		if ( top != 6 || SQ_FAILED( sq_getstring( vm, 2, &source ) ) ||
			SQ_FAILED( sq_getstring( vm, 3, &file ) ) || SQ_FAILED( sq_getstring( vm, 4, &metadata ) ) ||
			SQ_FAILED( sq_getstring( vm, 5, &info ) ) || SQ_FAILED( sq_getstring( vm, 6, &crc ) ) ||
			sq_getsize( vm, 5 ) <= 0 || sq_getsize( vm, 5 ) > 16384 )
			return sq_throwerror( vm, "Invalid component installation request" );
		try
		{
			using namespace FeWizzardPackage;
			const auto target = fs::u8path( file ), meta = fs::u8path( metadata );
			const auto leaf = target.filename().u8string();
			const auto extension = target.extension().u8string();
			const std::string url = source, expected = crc, info_text( info, sq_getsize( vm, 5 ) );
			if ( info_text.find( '\0' ) != std::string::npos ) throw std::runtime_error( "Invalid component info" );
			if ( !target.is_absolute() || !meta.is_absolute() || !emulator_component_name( leaf ) ||
				( extension != ".so" && extension != ".dylib" && extension != ".dll" ) ||
				meta.filename().u8string() != target.stem().u8string() + ".info" ||
				expected.size() != 8 || expected.find_first_not_of( "0123456789abcdef" ) != std::string::npos ||
				!ends_with( url, "/" + leaf + ".zip" ) || !wizzard_line( url ) || !wizzard_line( file ) ||
				!wizzard_line( metadata ) )
				throw std::runtime_error( "Invalid component source or destination" );
			const int selection = self.m_overlay.common_list_dialog(
				"Download and install " + leaf + "?\n" + url + "\n" + target.u8string(),
				{ "Install", "Cancel" }, 1, 1 );
			self.m_overlay.clear_menu_command();
			if ( selection == FeOverlay::ExitToDesktop ) self.m_window.close();
			if ( selection != 0 ) { sq_pushbool( vm, SQFalse ); return 1; }
			const auto success = self.package_progress( "Installing " + leaf, [&]( Transfer &transfer )
			{
				if ( occupied( target ) ) throw std::runtime_error( "Component already exists; nothing overwritten" );
				for ( const auto &directory : { target.parent_path(), meta.parent_path() } )
				{
					if ( !occupied( directory ) && FeUtil::plain_directory( directory.parent_path() ) )
						fs::create_directory( directory );
					if ( !FeUtil::plain_directory( directory ) )
						throw std::runtime_error( "Use writable Cores and Core Info directories in the emulator settings" );
				}
				auto package = fetch( url, 384ull * 1024 * 1024, transfer );
				std::string binary;
				visit_zip( package, transfer, [&]( archive *zip, archive_entry *entry, const std::string &name )
				{
					if ( name != leaf ) return;
					if ( !binary.empty() ) throw std::runtime_error( "Duplicate library in component ZIP" );
					binary = extract( zip, entry, 512ull * 1024 * 1024 );
				} );
				std::string().swap( package );
				if ( binary.empty() || lowercase( get_crc32( binary.data(), static_cast<int>( binary.size() ) ) ) != expected )
					throw std::runtime_error( "Component does not match the official feed checksum; try again" );
				const auto signature = fetch( url.substr( 0, url.size() - 4 ) + ".sig", 4096, transfer, true );
				if ( transfer.cancel ) throw std::runtime_error( "Cancelled" );
				const auto sig = fs::u8path( target.u8string() + ".sig" );
				const bool added_signature = !signature.empty() && publish( sig, signature );
				if ( !added_signature && occupied( sig ) )
				{
					if ( signature.empty() || !FeUtil::plain_file( sig ) || fs::file_size( sig ) != signature.size() )
						throw std::runtime_error( "A different signature already exists for this component; nothing overwritten" );
					nowide::ifstream in( sig.u8string(), std::ios::binary );
					const std::string existing( std::istreambuf_iterator<char>( in ), {} );
					if ( existing != signature )
						throw std::runtime_error( "A different signature already exists for this component; nothing overwritten" );
				}
				bool added_info = false;
				try
				{
					added_info = publish( meta, info_text );
					if ( !added_info && !FeUtil::plain_file( meta ) )
						throw std::runtime_error( "Invalid existing component info file" );
					if ( !publish( target, binary ) )
						throw std::runtime_error( "Component already exists; nothing overwritten" );
				}
				catch ( ... )
				{
					std::error_code error;
					if ( added_info ) fs::remove( meta, error );
					if ( added_signature ) fs::remove( sig, error );
					throw;
				}
				return true;
			} );
			sq_pushbool( vm, success );
			return 1;
		}
		catch ( const std::exception &error ) { return sq_throwerror( vm, error.what() ); }
	}
#endif


	static SQInteger has_emulator_config( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *id = nullptr;
		if ( sq_gettop( vm ) != 2 || SQ_FAILED( sq_getstring( vm, 2, &id ) ) || !wizzard_id( id ) )
			return sq_throwerror( vm, "Invalid wizard emulator ID" );
		sq_pushbool( vm, self.m_settings.has_wizzard_emulator_config( id ) );
		return 1;
	}

	// The entered path confirms first-time setup; replacing existing settings needs a separate review.
	static SQInteger configure_emulator( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *id = nullptr;
		const auto argc = sq_gettop( vm );
		SQBool use_saved = SQFalse;
		if ( !self.m_running_action || self.m_cancelled || ( argc != 3 && argc != 4 )
			|| SQ_FAILED( sq_getstring( vm, 2, &id ) ) || !wizzard_id( id ) || sq_gettype( vm, 3 ) != OT_TABLE
			|| ( argc == 4 && SQ_FAILED( sq_getbool( vm, 4, &use_saved ) ) ) )
			return sq_throwerror( vm, "Invalid Wizzard emulator request" );

#ifdef SDL_PLATFORM_WINDOWS
		const char *platform = "windows";
#elif defined(SDL_PLATFORM_MACOS)
		const char *platform = "macos";
#else
		const char *platform = "linux";
#endif
		sq_pushstring( vm, platform, -1 );
		if ( SQ_FAILED( sq_rawget( vm, 3 ) ) || sq_gettype( vm, -1 ) != OT_TABLE )
			return sq_throwerror( vm, "No emulator recipe for this platform" );
		const SQInteger recipe_slot = sq_gettop( vm );
		const auto read_field = [&]( const char *field, std::string &out, SQInteger limit, bool optional = false )
		{
			sq_pushstring( vm, field, -1 );
			if ( SQ_FAILED( sq_rawget( vm, recipe_slot ) ) ) return optional;
			const SQChar *text = nullptr;
			const auto length = sq_getsize( vm, -1 );
			const bool valid = SQ_SUCCEEDED( sq_getstring( vm, -1, &text ) ) && length >= 0 && length <= limit;
			if ( valid ) out.assign( text, length );
			sq_pop( vm, 1 );
			return valid && std::none_of( out.begin(), out.end(), []( unsigned char c ) { return c < 32 || c == 127; } );
		};
		FeSettings::WizzardEmulatorRecipe recipe;
		std::string profile;
		if ( !read_field( "profile", profile, 32, true )
			|| ( !profile.empty() && ( !wizzard_id( profile ) || profile.find( "--" ) != std::string::npos
				|| strlen( id ) + profile.size() + 2 > 100 ) ) )
			return sq_throwerror( vm, "Invalid Wizzard emulator profile" );
		if ( !read_field( "executable", recipe.executable_name, 128 ) || recipe.executable_name.empty()
			|| recipe.executable_name.find_first_of( "/\\:\"" ) != std::string::npos
			|| !read_field( "args", recipe.args, 384 )
			|| ( recipe.args.find( "[romfilename]" ) == std::string::npos
				&& ( ( recipe.args.find( "[rompath]" ) == std::string::npos && recipe.args.find( "[romdir]" ) == std::string::npos )
					|| recipe.args.find( "[launchname]" ) == std::string::npos ) )
			|| !read_field( "romext", recipe.extensions, 256 ) || recipe.extensions.empty()
			|| !read_field( "system", recipe.system, 128, true )
			|| !read_field( "required_file", recipe.required_file, 256, true ) )
			return sq_throwerror( vm, "Invalid embedded emulator recipe" );
		sq_pop( vm, 1 );

		rapidjson::Document index;
		if ( !read_wizzard_index( self.m_settings, index ) )
			return sq_throwerror( vm, "Could not read user/config/wizzard.json" );
		const auto record = index.FindMember( id );
		if ( record == index.MemberEnd() || !self.m_settings.wizzard_system_exists( id ) )
			return sq_throwerror( vm, "Add the system before configuring its emulator" );
		const auto title = wizzard_field( record->value, "title" );
		if ( title.empty() || !wizzard_line( title ) )
			return sq_throwerror( vm, "Invalid existing Wizzard system" );

		std::string error, input;
		if ( use_saved )
		{
			try { input = self.saved_emulator_path( recipe.executable_name ); }
			catch ( const std::exception &exception ) { return sq_throwerror( vm, exception.what() ); }
			if ( input.empty() ) return sq_throwerror( vm, "Set the emulator executable path first" );
		}
		else
		{
			const bool accepted = self.m_overlay.edit_dialog( title + "\nEnter the full path to " + recipe.executable_name, input );
			self.m_overlay.clear_menu_command();
			if ( !accepted )
			{
				sq_pushbool( vm, SQFalse );
				return 1;
			}
		}

		std::string executable, args;
		if ( !self.m_settings.resolve_wizzard_emulator( recipe, input, executable, args, error ) )
			return sq_throwerror( vm, error.c_str() );

		const std::string config_id = profile.empty() ? id : std::string( id ) + "--" + profile;
		const bool replace = self.m_settings.has_wizzard_emulator_config( config_id );
		if ( replace )
		{
			const std::string prompt = "Replace emulator configuration for " + title
				+ "?\nRequested by: " + self.m_name + "\nExecutable: " + executable + "\nArguments: " + args
				+ "\nROM paths and artwork stay unchanged.";
			const int selection = self.m_overlay.common_list_dialog( prompt, { "Replace configuration", "Cancel" }, 1, 1 );
			self.m_overlay.clear_menu_command();
			if ( selection == FeOverlay::ExitToDesktop ) self.m_window.close();
			if ( selection != 0 )
			{
				sq_pushbool( vm, SQFalse );
				return 1;
			}
		}

		if ( !self.m_settings.configure_wizzard_emulator( id, config_id, executable, args,
			recipe.system, recipe.extensions, replace, error ) )
			return sq_throwerror( vm, error.c_str() );
		self.m_settings_changed = true;
		sq_pushbool( vm, SQTrue );
		return 1;
	}

	// A failed configuration update must not leave half of the system deleted.
	struct RemovalStash
	{
		using Path = std::filesystem::path;
		Path path;
		std::vector<std::pair<Path, Path>> moves;
		bool committed = false;

		explicit RemovalStash( const Path &profile )
		{
			const auto base = std::filesystem::canonical( profile );
			const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
			for ( int i = 0; i < 16; ++i )
			{
				const auto candidate = base / ( ".wizzard-remove-" + std::to_string( stamp ) + "-" + std::to_string( i ) );
				if ( !std::filesystem::create_directory( candidate ) ) continue;
				path = candidate;
				return;
			}
			throw std::runtime_error( "Could not reserve temporary space for system removal" );
		}

		void add( const Path &source )
		{
			const auto target = path / std::to_string( moves.size() );
			moves.emplace_back( source, target );
			std::error_code error;
			std::filesystem::rename( source, target, error );
			if ( error )
			{
				moves.pop_back();
				throw std::system_error( error, "Could not set aside " + source.u8string() );
			}
		}

		template <typename Progress>
		void finish( Progress progress )
		{
			committed = true;
			std::size_t done = 0;
			for ( const auto &move : moves )
			{
				std::filesystem::remove( move.second );
				progress( ++done, moves.size() );
			}
			std::filesystem::remove( path );
		}

		~RemovalStash()
		{
			if ( committed ) return;
			for ( auto it = moves.rbegin(); it != moves.rend(); ++it )
			{
				std::error_code error;
				if ( std::filesystem::exists( it->first, error ) || error )
				{
					FeLog() << "Could not roll back Wizzard removal; kept " << it->second.u8string() << std::endl;
					continue;
				}
				std::filesystem::rename( it->second, it->first, error );
				if ( error )
					FeLog() << "Could not roll back Wizzard removal; kept " << it->second.u8string() << std::endl;
			}
			std::error_code error;
			std::filesystem::remove( path, error );
		}
	};

	template <typename Progress>
	static std::vector<std::filesystem::path> system_rom_files( FeSettings &settings, const std::string &id,
		const rapidjson::Value &record, Progress progress )
	{
		namespace fs = std::filesystem;
		const auto parent = fs::canonical( fs::u8path( settings.get_user_dir() ) ) / "roms";
		const auto root = parent / id;
		if ( !fs::exists( fs::symlink_status( root ) ) ) return {};
		if ( !FeUtil::plain_directory( parent ) || !FeUtil::plain_directory( root ) )
			throw std::runtime_error( "Cannot remove ROMs through a linked folder" );
		const auto rows = record.FindMember( "rows" );
		if ( rows == record.MemberEnd() || !rows->value.IsArray() )
			throw std::runtime_error( "Cannot identify this system's ROMs" );

		std::set<std::string> names;
		std::set<std::string> owned_emulators{ id };
		for ( const auto &row : rows->value.GetArray() )
		{
			const auto rom_file = wizzard_field( row, "rom_file" );
			const auto name = rom_file.empty() ? wizzard_field( row, "name" ) : rom_file;
			if ( FeUtil::safe_relative_path( name ) ) names.insert( name );
			const auto profile = wizzard_field( row, "launch_profile" );
			if ( wizzard_id( profile ) && profile.find( "--" ) == std::string::npos )
				owned_emulators.insert( id + "--" + profile );
		}
		std::set<std::string> extensions{ ".zip", ".7z" };
		if ( const auto *emu = settings.get_emulator( id ) )
			for ( const auto &ext : emu->get_extensions() )
				if ( ext.size() > 1 && ext.front() == '.' && ext.find( '/' ) == std::string::npos
					&& FeUtil::safe_relative_path( ext ) )
					extensions.insert( lowercase( ext ) );

		// If a second emulator points at this system's dedicated ROM tree,
		// conservatively leave it intact instead of deleting files it can use.
		std::vector<std::string> emulators;
		settings.get_list_of_emulators( emulators );
		for ( const auto &other : emulators )
		{
			if ( owned_emulators.count( other ) ) continue;
			const auto *emu = settings.get_emulator( other );
			if ( !emu ) continue;
			for ( const auto &path : emu->get_paths() )
			{
				const auto base = FeUtil::emulator_rom_root( *emu, path, "" );
				if ( base.empty() ) continue;
				std::error_code error;
				const auto other_root = fs::weakly_canonical( base, error );
				if ( error ) continue;
				const auto prefix = other_root.lexically_relative( root );
				const auto reverse = root.lexically_relative( other_root );
				if ( ( !prefix.empty() && *prefix.begin() != ".." )
					|| ( !reverse.empty() && *reverse.begin() != ".." ) )
					throw std::runtime_error( "Another emulator shares this ROM folder; no files were removed" );
			}
		}

		std::vector<fs::path> result;
		std::size_t checked = 0;
		for ( auto it = fs::recursive_directory_iterator( root ); it != fs::recursive_directory_iterator(); ++it )
		{
			if ( ++checked % 64 == 0 ) progress( checked );
			const auto path = it->path();
			const auto relative = path.lexically_relative( root );
			if ( FeUtil::plain_directory( path ) ) continue;
			it.disable_recursion_pending();
			if ( !FeUtil::plain_file( path ) ) continue;
			const auto extension = path.extension().u8string();
			if ( !extensions.count( lowercase( extension ) ) ) continue;
			auto no_extension = relative;
			no_extension.replace_extension();
			if ( names.count( no_extension.generic_u8string() ) )
				result.push_back( path );
		}
		return result;
	}

	static SQInteger remove_system( HSQUIRRELVM vm )
	{
		auto &self = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		const SQChar *id = nullptr;
		SQBool remove_files = SQFalse;
		const auto argc = sq_gettop( vm );
		if ( !self.m_running_action || self.m_cancelled || ( argc != 2 && argc != 3 )
			|| SQ_FAILED( sq_getstring( vm, 2, &id ) ) || !wizzard_id( id )
			|| ( argc == 3 && SQ_FAILED( sq_getbool( vm, 3, &remove_files ) ) ) )
			return sq_throwerror( vm, "Invalid Wizzard removal" );

		rapidjson::Document index;
		if ( !read_wizzard_index( self.m_settings, index ) )
			return sq_throwerror( vm, "Could not read user/config/wizzard.json" );
		auto record = index.FindMember( id );
		if ( record == index.MemberEnd() || !self.m_settings.wizzard_system_exists( id ) )
			return sq_throwerror( vm, "This system was not imported by a Wizzard" );
		const auto title = wizzard_field( record->value, "title" );
		if ( title.empty() || !wizzard_line( title ) )
			return sq_throwerror( vm, "Invalid existing Wizzard system" );

		const int selection = self.m_overlay.common_list_dialog( "Remove " + title + "?",
			{ remove_files ? "Delete system, ROMs and emulator config"
				: "Remove display and romlist (keep ROMs and artwork)", "Cancel" }, 1, 1 );
		self.m_overlay.clear_menu_command();
		if ( selection == FeOverlay::ExitToDesktop ) self.m_window.close();
		if ( selection != 0 )
		{
			sq_pushbool( vm, SQFalse );
			return 1;
		}

		const std::string heading = "Removing " + title;
		std::chrono::steady_clock::time_point next_frame{};
		const auto progress = [&]( const std::string &detail, bool force = false )
		{
			const auto now = std::chrono::steady_clock::now();
			if ( !self.m_window.isOpen() || ( !force && now < next_frame ) ) return;
			next_frame = now + std::chrono::milliseconds( 100 );
			// Keep the window responding without dispatching input into the
			// menu until this confirmed transaction has finished.
			SDL_PumpEvents();
			self.m_overlay.splash_message( heading, detail, false );
		};
		const auto file_progress = [&]( const char *stage, std::size_t done, std::size_t total )
		{
			progress( std::string( stage ) + " " + std::to_string( done ) + " / "
				+ std::to_string( total ) + " files", done == 0 || done == total );
		};

		try
		{
			progress( "Checking system files...", true );
			std::unique_ptr<RemovalStash> stash;
			if ( remove_files )
			{
				const auto &user_dir = self.m_settings.get_user_dir();
				const auto roms = system_rom_files( self.m_settings, id, record->value,
					[&]( std::size_t checked ) { progress( "Checking files... " + std::to_string( checked ) + " checked" ); } );
				const auto profile = std::filesystem::canonical( std::filesystem::u8path( user_dir ) );
				std::set<std::string> configs{ id };
				const auto rows = record->value.FindMember( "rows" );
				if ( rows != record->value.MemberEnd() && rows->value.IsArray() )
					for ( const auto &row : rows->value.GetArray() )
					{
						const auto suffix = wizzard_field( row, "launch_profile" );
						if ( wizzard_id( suffix ) && suffix.find( "--" ) == std::string::npos )
							configs.insert( std::string( id ) + "--" + suffix );
					}
				std::vector<std::filesystem::path> emulator_files;
				for ( const auto &config : configs )
				{
					const auto path = profile / "emulators" / ( config + ".cfg" );
					if ( !std::filesystem::exists( std::filesystem::symlink_status( path ) ) ) continue;
					if ( !FeUtil::plain_directory( path.parent_path() ) || !FeUtil::plain_file( path ) )
						throw std::runtime_error( "Emulator config is not a regular file in this profile" );
					emulator_files.push_back( path );
				}
				const bool has_config = !emulator_files.empty();
				if ( has_config )
				{
					const auto lists = profile / "romlists";
					if ( !FeUtil::plain_directory( lists ) )
						throw std::runtime_error( "Cannot check shared emulator configurations through a linked folder" );
					for ( const auto &entry : std::filesystem::directory_iterator( lists ) )
					{
						const auto file = entry.path();
						if ( file.extension() != ".txt" || lowercase( file.stem().u8string() ) == id
							|| !FeUtil::plain_file( file ) )
							continue;
						nowide::ifstream input( file.u8string(), std::ios::binary );
						for ( std::string line; std::getline( input, line ); )
						{
							if ( line.empty() || line.front() == '#' ) continue;
							const auto first = line.find( ';' );
							if ( first == std::string::npos ) continue;
							const auto second = line.find( ';', first + 1 );
							if ( second == std::string::npos ) continue;
							const auto third = line.find( ';', second + 1 );
							if ( configs.count( lowercase( line.substr( second + 1, third - second - 1 ) ) ) )
								throw std::runtime_error( "Another romlist uses this emulator; no files were removed" );
						}
						if ( !input.eof() || input.bad() )
							throw std::runtime_error( "Could not check whether another romlist uses this emulator" );
					}
				}
				stash = std::make_unique<RemovalStash>( profile );
				const std::size_t count = roms.size() + emulator_files.size();
				file_progress( "Preparing", 0, count );
				std::size_t done = 0;
				for ( const auto &rom : roms )
				{
					stash->add( rom );
					if ( ++done % 32 == 0 || done == count ) file_progress( "Preparing", done, count );
				}
				for ( const auto &path : emulator_files )
				{
					stash->add( path );
					file_progress( "Preparing", ++done, count );
				}
			}
			progress( "Removing the display and romlist...", true );
			index.EraseMember( record );
			rapidjson::StringBuffer buffer;
			rapidjson::Writer<rapidjson::StringBuffer> writer( buffer );
			index.Accept( writer );
			std::string error;
			if ( !self.m_settings.remove_wizzard_system( id, title, buffer.GetString(), error ) )
				return sq_throwerror( vm, error.c_str() );

			self.m_settings_changed = true;
			if ( stash )
			{
				file_progress( "Deleting", 0, stash->moves.size() );
				stash->finish( [&]( std::size_t done, std::size_t count )
				{
					if ( done % 32 == 0 || done == count ) file_progress( "Deleting", done, count );
				} );
				progress( "Tidying empty folders...", true );
				// Remove empty ROM directories, but leave unregistered files and other systems alone.
				namespace fs = std::filesystem;
				const auto root = fs::u8path( self.m_settings.get_user_dir() ) / "roms" / id;
				if ( FeUtil::plain_directory( root ) )
				{
					std::vector<fs::path> empty_candidates;
					for ( auto it = fs::recursive_directory_iterator( root, fs::directory_options::skip_permission_denied );
						it != fs::recursive_directory_iterator(); ++it )
					{
						if ( FeUtil::plain_directory( it->path() ) ) empty_candidates.push_back( it->path() );
						else it.disable_recursion_pending();
					}
					std::error_code ignored;
					for ( auto it = empty_candidates.rbegin(); it != empty_candidates.rend(); ++it )
						fs::remove( *it, ignored );
					fs::remove( root, ignored );
				}
			}
			sq_pushbool( vm, SQTrue );
			return 1;
		}
		catch ( const std::exception &e )
		{
			return sq_throwerror( vm, e.what() );
		}
	}

	static SQInteger list_dialog( HSQUIRRELVM vm )
	{
		auto &wizzard = *static_cast<FeWizzard *>( sq_getforeignptr( vm ) );
		if ( !wizzard.m_allow_dialog )
			return sq_throwerror( vm, "list_dialog is available during startup and menu actions" );

		const SQChar *title = nullptr;
		if ( sq_gettop( vm ) != 3 || sq_gettype( vm, 2 ) != OT_ARRAY
			|| SQ_FAILED( sq_getstring( vm, 3, &title ) ) )
			return sq_throwerror( vm, "list_dialog requires an options array and a title" );
		HSQOBJECT options;
		sq_getstackobj( vm, 2, &options );
		const Sqrat::Array array( options, vm );
		int selection = -1;
		if ( array.Length() > 0 && wizzard.m_window.isOpen() )
		{
			selection = fe_show_script_list_dialog( wizzard.m_overlay, array, title, 0, -1, FeInputMap::LAST_COMMAND );
			wizzard.m_overlay.clear_menu_command();
			if ( selection == FeOverlay::ExitToDesktop ) wizzard.m_window.close();
		}
		sq_pushinteger( vm, selection );
		return 1;
	}

	Sqrat::Object call_items( const Sqrat::Object &function )
	{
		const auto vm = m_vm.get();
		const auto top = sq_gettop( vm );
		sq_pushobject( vm, function.GetObject() );
		sq_pushroottable( vm );
		HSQOBJECT result;
		sq_resetobject( &result );
		if ( SQ_SUCCEEDED( sq_call( vm, 1, SQTrue, SQTrue ) ) ) sq_getstackobj( vm, -1, &result );
		Sqrat::Object items( result, vm );
		sq_settop( vm, top );
		return items;
	}

	MenuAction run_action( const Sqrat::Object &action, std::optional<bool> selected )
	{
		HSQUIRRELVM vm = m_vm.get();
		const auto top = sq_gettop( vm );
		m_allow_dialog = true;
		m_running_action = true;
		m_cancelled = false;
		m_progress_title.clear();
		sq_pushobject( vm, action.GetObject() );
		sq_pushroottable( vm );
		if ( selected ) sq_pushbool( vm, !*selected );
		MenuAction result = MenuAction::Default;
		if ( SQ_FAILED( sq_call( vm, selected ? 2 : 1, SQTrue, SQTrue ) ) )
			FeLog() << "Wizzard action error in " << m_name << ": " << Sqrat::LastErrorString( vm ) << std::endl;
		else
		{
			const SQChar *value = nullptr;
			if ( sq_gettype( vm, -1 ) == OT_STRING && SQ_SUCCEEDED( sq_getstring( vm, -1, &value ) ) )
			{
				if ( std::strcmp( value, "root" ) == 0 ) result = MenuAction::Root;
				else if ( std::strcmp( value, "stay" ) == 0 ) result = MenuAction::Stay;
			}
		}
		sq_settop( vm, top );
		m_allow_dialog = false;
		m_running_action = false;
		return result;
	}

public:
	FeWizzard( FeOverlay &overlay, FeWindow &window, FeSettings &settings, const std::string &name, bool local )
		: m_overlay( overlay ), m_window( window ), m_settings( settings ), m_name( name ), m_local( local ),
			m_menu( *this, name ) {}

	const std::string &name() const override { return m_name; }
	~FeWizzard() override
	{
		{
			std::lock_guard<std::mutex> lock( m_worker_mutex );
			m_worker_stop.store( true );
		}
		m_worker_wake.notify_one();
		if ( m_worker.joinable() ) m_worker.join();
#ifdef USE_LIBCURL
		m_artwork_cancel->store( true );
#endif
	}

	std::string status_text() const override
	{
		if ( !m_status_text.empty() ) return m_status_text;
#ifdef USE_LIBCURL
		if ( m_artwork_done < m_artwork_total )
			return "Artwork: " + std::to_string( m_artwork_done ) + "/" + std::to_string( m_artwork_total );
#endif
		return {};
	}

	bool take_settings_changed() override { return std::exchange( m_settings_changed, false ); }

	bool start( const FeSettings &settings, const std::string &filename, std::string &script )
	{
		HSQUIRRELVM vm = m_vm.get();
		if ( !vm ) return false;
		sq_setforeignptr( vm, this );
		sq_setprintfunc( vm, fe_sq_print, fe_sq_print );
		sqstd_seterrorhandlers( vm );
		sq_pushroottable( vm );
		sqstd_register_bloblib( vm );
		sqstd_register_mathlib( vm );
		sqstd_register_stringlib( vm );
		sq_pop( vm, 1 );

		Sqrat::ConstTable( vm )
			.Const( "FeConfigDirectory", settings.get_config_dir().c_str() )
			.Const( "FeUserDirectory", settings.get_user_dir().c_str() );
		Sqrat::RootTable root( vm );
		Sqrat::Table fe( vm ), overlay( vm );
		overlay.SquirrelFunc( "list_dialog", &list_dialog );
		fe.Bind( "overlay", overlay );
		Sqrat::Table wizzard( vm );
		wizzard.SquirrelFunc( "worker_post", &worker_post );
		wizzard.SquirrelFunc( "worker_status", &worker_status );
		wizzard.SquirrelFunc( "worker_cancel", &worker_cancel );
		wizzard.SquirrelFunc( "worker_confirm", &worker_confirm );
		m_index_path = settings.get_user_dir() + FE_CFG_SUBDIR + "wizzard.json";
		wizzard.SquirrelFunc( "progress", &progress );
		wizzard.SquirrelFunc( "set_status_text", &set_status_text );
		wizzard.SquirrelFunc( "run_progress", &run_progress );
		wizzard.SquirrelFunc( "get_text", &get_text );
		wizzard.SquirrelFunc( "queue_artwork", &queue_artwork );
		wizzard.SquirrelFunc( "get_imports", &get_imports );
		wizzard.SquirrelFunc( "get_import_summary", &get_import_summary );
		wizzard.SquirrelFunc( "get_import_rows", &get_import_rows );
		wizzard.SquirrelFunc( "open_import_scan", &open_import_scan );
		wizzard.SquirrelFunc( "take_import_scan", &take_import_scan );
		wizzard.SquirrelFunc( "close_import_scan", &close_import_scan );
		wizzard.SquirrelFunc( "save_system", &save_system );
		wizzard.SquirrelFunc( "remove_system", &remove_system );
		wizzard.SetValue( "full_system_removal", true );
		wizzard.SetValue( "shared_rom_files", true );
		wizzard.SquirrelFunc( "configure_emulator", &configure_emulator );
		wizzard.SquirrelFunc( "emulator_path", &emulator_path );
		wizzard.SquirrelFunc( "emulator_components", &emulator_components );
#if defined(USE_LIBCURL) && defined(USE_LIBARCHIVE)
		if ( m_local )
		{
			wizzard.SquirrelFunc( "read_catalog", &read_catalog );
			wizzard.SquirrelFunc( "read_chds", &read_chds );
			wizzard.SquirrelFunc( "verify_roms", &verify_roms );
			wizzard.SquirrelFunc( "mame_info", &mame_info );
			wizzard.SetValue( "refresh_mame", true );
			wizzard.SquirrelFunc( "set_launch_system", &set_launch_system );
			wizzard.SquirrelFunc( "package_components", &package_components );
			wizzard.SquirrelFunc( "package_architecture", &package_architecture );
			wizzard.SquirrelFunc( "package_path", &package_path );
			wizzard.SquirrelFunc( "package_file_exists", &package_file_exists );
			wizzard.SquirrelFunc( "package_install", &package_install );
			wizzard.SquirrelFunc( "package_core_info", &package_core_info );
		}
#endif
		wizzard.SquirrelFunc( "has_emulator_config", &has_emulator_config );
		wizzard.SetValue( "platform",
#ifdef SDL_PLATFORM_WINDOWS
			"windows"
#elif defined(SDL_PLATFORM_MACOS)
			"macos"
#else
			"linux"
#endif
		);
		wizzard.SquirrelFunc( "get_selection", &get_selection );
		if ( m_local ) wizzard.SquirrelFunc( "read_config", &read_config );
		Sqrat::Table torrent( vm );
		m_torrent.bind( torrent, m_local );
		wizzard.Bind( "torrent", torrent );
		fe.Bind( "wizzard", wizzard );
		fe.SquirrelFunc( "add_signal_handler", &add_signal_handler );
		fe.SquirrelFunc( "remove_signal_handler", &remove_signal_handler );
		fe.Func( "log", &FeVM::print_to_console );
		fe.Func( "plugin_command_bg", &FeVM::cb_plugin_command_bg );
		root.Bind( "fe", fe );

		if ( script.compare( 0, 3, "\xef\xbb\xbf" ) == 0 ) script.erase( 0, 3 );
		if ( script.empty() || script.find( '\0' ) != std::string::npos )
		{
			FeLog() << "Wizzard source must contain Squirrel text: " << filename << std::endl;
			return false;
		}

		m_allow_dialog = true;
		if ( SQ_FAILED( sq_compilebuffer( vm, script.data(), script.size(), filename.c_str(), SQTrue ) ) )
			return false;
		sq_pushroottable( vm );
		if ( SQ_FAILED( sq_call( vm, 1, SQFalse, SQTrue ) ) ) return false;
		sq_pop( vm, 1 );
		m_allow_dialog = false;
		const auto tick = root.GetSlot( "wizzard_tick" );
		if ( tick.GetType() == OT_CLOSURE || tick.GetType() == OT_NATIVECLOSURE )
			m_tick.emplace( root, "wizzard_tick" );
		else if ( !tick.IsNull() )
			FeLog() << "Wizzard wizzard_tick must be a function: " << m_name << std::endl;
		if ( root.GetSlot( "wizzard_worker" ).GetType() == OT_CLOSURE )
		{
			try
			{
				m_worker = std::thread( [this, script, filename, user_dir = settings.get_user_dir()] {
					run_worker( script, filename, user_dir );
				} );
			}
			catch ( const std::exception &e )
			{
				m_worker_failed = true;
				FeLog() << "Could not start Wizzard worker: " << e.what() << std::endl;
			}
		}
		return true;
	}

	bool handle_signal( FeInputMap::Command command ) override
	{
		if ( m_allow_dialog || m_signal_handlers.empty() ) return false;

		// A handler may register or remove callbacks during dispatch.
		const auto handlers = m_signal_handlers;
		for ( const auto &handler : handlers )
		{
			if ( std::find( m_signal_handlers.begin(), m_signal_handlers.end(), handler ) == m_signal_handlers.end() )
				continue;
			try
			{
				Sqrat::Function function( handler->environment, handler->name.c_str() );
				if ( !function.IsNull() && function.Evaluate<bool>( FeInputMap::commandStrings[command] ) )
					return true;
			}
			catch ( const Sqrat::Exception &e )
			{
				FeLog() << "Wizzard signal handler error in " << m_name << ": " << handler->name
					<< " - " << e.Message() << std::endl;
			}
		}
		return false;
	}

	bool tick() override
	{
		m_torrent.tick();
		bool redraw = false;
#ifdef USE_LIBCURL
		if ( !m_allow_dialog ) redraw = tick_artwork();
#endif
		if ( m_allow_dialog || m_progress_active || !m_tick )
			return std::exchange( m_status_changed, false ) || redraw;
		try
		{
			m_tick->Execute( static_cast<SQInteger>( m_clock.getElapsedTime().asMilliseconds() ) );
		}
		catch ( const Sqrat::Exception &e )
		{
			FeLog() << "Wizzard tick error in " << m_name << ": " << e.Message() << std::endl;
			m_tick.reset();
		}
		return std::exchange( m_status_changed, false ) || redraw;
	}

	void prepare() override
	{
		m_menu.set_source( Sqrat::RootTable( m_vm.get() ).GetSlot( "wizzard_menu" ) );
	}

	void get_options( FeConfigContext &ctx ) override { m_menu.get_options( ctx ); }

	bool on_option_select( FeConfigContext &ctx, FeBaseConfigMenu *&submenu ) override
	{
		return m_menu.on_option_select( ctx, submenu );
	}
};

void FeVM::start_wizzard( const std::string &source )
{
	if ( source.empty() ) return;
	std::string filename, name, script;
	try
	{
		if ( read_wizzard( *m_feSettings, source, filename, name, script ) )
		{
			const auto scheme = source.find( "://" );
			const bool local = scheme == std::string::npos || scheme <= 1;
			auto wizzard = std::make_unique<FeWizzard>( *m_overlay, m_window, *m_feSettings, name, local );
			if ( wizzard->start( *m_feSettings, filename, script ) )
			{
				m_wizzard = std::move( wizzard );
				FeDebug() << "Started Wizzard: " << filename << std::endl;
			}
			else
				FeLog() << "Could not start Wizzard: " << filename << std::endl;
			return;
		}
	}
	catch ( const std::filesystem::filesystem_error &e )
	{
		FeDebug() << e.what() << std::endl;
	}
	FeLog() << "Could not load Wizzard from an external .nut file or HTTP URL: "
		<< source.substr( 0, source.find_first_of( "?#" ) ) << std::endl;
}

FeWizzardMenu *FeVM::wizzard_menu()
{
	return m_wizzard.get();
}

bool FeSettings::selection_opens_clone_group()
{
	if ( !m_group_clones || m_clone_index >= 0 )
		return false;

	const int filter = get_current_filter_index();
	int index = get_rom_index( filter, 0 );
	if ( !m_current_search.empty() )
	{
		const FeRomInfo *rom = get_rom_absolute( filter, index );
		if ( !rom ) return false;
		for ( int i = 0; i < m_rl.filter_size( filter ); ++i )
		{
			if ( m_rl.lookup( filter, i ) == *rom )
			{
				index = i;
				break;
			}
		}
	}

	if ( index < 0 ) return false;
	std::vector<FeRomInfo *> group;
	m_rl.get_clone_group( filter, index, group );
	return group.size() > 1;
}

bool FeSettings::wizzard_system_exists( const std::string &id ) const
{
	return check_romlist_configured( id )
		&& file_exists( get_user_dir() + FE_ROMLIST_SUBDIR + id + FE_ROMLIST_FILE_EXTENSION );
}

namespace
{
	namespace fs = std::filesystem;

	struct WizzardOutput
	{
		fs::path path, temp, backup;
		bool erase = false, backed_up = false, published = false, move_folder = false;
	};

	bool prepare_wizzard_output( const std::string &filename, bool erase,
		std::vector<WizzardOutput> &output, std::string &error )
	{
		WizzardOutput file{ fs::u8path( filename ), fs::u8path( filename + ".wizzard-tmp" ),
			fs::u8path( filename + ".wizzard-bak" ), erase };
		std::error_code ec;
		fs::create_directories( file.path.parent_path(), ec );
		if ( ec || fs::exists( file.temp, ec ) || ec || fs::exists( file.backup, ec ) || ec
			|| ( fs::exists( file.path, ec ) && !fs::is_regular_file( file.path, ec ) ) || ec )
		{
			error = "Could not prepare " + filename;
			return false;
		}
		output.push_back( std::move( file ) );
		return true;
	}

	bool publish_wizzard_output( std::vector<WizzardOutput> &output, bool saved, std::string &error )
	{
		std::error_code ec;
		if ( saved )
		{
			for ( auto &file : output )
			{
				if ( file.move_folder )
				{
					if ( fs::exists( fs::symlink_status( file.path, ec ) ) )
						ec = std::make_error_code( std::errc::file_exists );
					else if ( !ec || ec == std::errc::no_such_file_or_directory )
						fs::rename( file.temp, file.path, ec );
					if ( ec )
					{
						saved = false;
						break;
					}
					file.published = true;
					continue;
				}
				if ( fs::exists( file.path, ec ) && !ec )
				{
					fs::rename( file.path, file.backup, ec );
					file.backed_up = !ec;
				}
				if ( !ec && !file.erase ) fs::rename( file.temp, file.path, ec );
				if ( ec )
				{
					saved = false;
					break;
				}
				file.published = !file.erase;
			}
		}

		if ( !saved )
		{
			error = ec ? ec.message() : "Could not write Wizzard files";
			for ( auto it = output.rbegin(); it != output.rend(); ++it )
			{
				if ( it->move_folder )
				{
					if ( it->published ) fs::rename( it->path, it->temp, ec );
					if ( it->published && ec ) FeLog() << "Could not restore " << it->temp.u8string() << std::endl;
					continue;
				}
				if ( it->published ) fs::remove( it->path, ec );
				if ( it->backed_up )
				{
					fs::rename( it->backup, it->path, ec );
					if ( ec ) FeLog() << "Could not restore " << it->path.u8string() << std::endl;
				}
				if ( !it->erase ) fs::remove( it->temp, ec );
			}
			return false;
		}

		for ( const auto &file : output )
		{
			if ( file.backed_up ) fs::remove( file.backup, ec );
			if ( file.move_folder )
			{
				// Remove empty legacy parents only. Other collections may still use them.
				const auto parent = file.temp.parent_path();
				fs::remove( parent, ec );
				if ( parent.filename().u8string().find( "software-" ) == 0 ) fs::remove( parent.parent_path(), ec );
			}
		}
		return true;
	}

	bool write_wizzard_index( const fs::path &path, const std::string &index )
	{
		nowide::ofstream file( path.u8string().c_str(), std::ios::binary );
		file << index;
		file.close();
		return !!file;
	}
}

bool FeSettings::save_wizzard_system( const std::string &id, const std::string &title, bool updating,
	FeRomInfoListType &rows, const std::string &index, std::string &error,
	const std::map<std::string, std::string> &replaced )
{
	const std::string romlist = get_user_dir() + FE_ROMLIST_SUBDIR + id + FE_ROMLIST_FILE_EXTENSION;
	const std::string config = get_user_dir() + FE_CFG_SUBDIR;
	std::string existing;
	if ( !updating && ( check_duplicate_display_name( title ) || check_romlist_configured( id )
		|| resolve_content( existing, FE_ROMLIST_SUBDIR, id + FE_ROMLIST_FILE_EXTENSION ) ) )
	{
		error = "A Display or romlist with this name already exists";
		return false;
	}

	if ( updating )
	{
		nowide::ifstream input( romlist.c_str() );
		std::set<std::string> names;
		FeRomInfoListType previous;
		for ( std::string line, name, value; std::getline( input, line ); )
		{
			if ( !line_to_setting_and_value( line, name, value, ";" ) ) continue;
			FeRomInfo entry( name );
			entry.process_setting( name, value, romlist );
			if ( replaced.count( name ) && entry.get_info( FeRomInfo::LaunchProfile ) == "mame" ) continue;
			names.insert( lowercase( name ) );
			previous.push_back( std::move( entry ) );
		}
		if ( !input.eof() || input.bad() )
		{
			error = "Could not read the existing romlist";
			return false;
		}
		for ( const auto &row : rows )
		{
			if ( names.count( lowercase( row.get_info( FeRomInfo::Romname ) ) ) )
			{
				error = "A game name is already in the romlist";
				return false;
			}
		}
		previous.insert( previous.end(), rows.begin(), rows.end() );
		rows.swap( previous );
	}

	std::vector<WizzardOutput> output;
	if ( !prepare_wizzard_output( romlist, false, output, error )
		|| ( !updating && !prepare_wizzard_output( config + FE_DISPLAYS_FILE, false, output, error ) )
		|| !prepare_wizzard_output( config + "wizzard.json", false, output, error ) )
		return false;

	// Move each old collection once, together with the romlist and Wizzard index.
	std::set<std::string> folders;
	for ( const auto &item : replaced )
		if ( !item.second.empty() ) folders.insert( item.second );
	try
	{
		for ( const auto &folder : folders )
		{
			const auto roms = fs::canonical( fs::u8path( get_user_dir() ) ) / "roms";
			const auto root = roms / id / "MAME";
			const auto source = root / fs::u8path( folder );
			const auto target = root / fs::u8path( folder.substr( folder.find( '/' ) + 1 ) );
			if ( !fs::exists( source ) ) continue;
			for ( auto path = source; path != roms.parent_path(); path = path.parent_path() )
				if ( !FeUtil::plain_directory( path ) ) throw std::runtime_error( "Cannot move a linked MAME folder" );
			if ( target.parent_path() != root ) fs::create_directory( target.parent_path() );
			if ( !FeUtil::plain_directory( target.parent_path() ) || fs::exists( fs::symlink_status( target ) ) )
				throw std::runtime_error( "Cannot merge MAME folders: " + target.u8string() );
			output.push_back( { target, source, {}, false, false, false, true } );
		}
	}
	catch ( const std::exception &e )
	{
		error = e.what();
		return false;
	}
	const int previous_display = m_current_display;
	if ( !updating ) create_display( title )->set_info( FeDisplayInfo::Romlist, id );
	bool saved = write_romlist( output.front().temp.u8string(), rows );
	if ( saved && !updating ) saved = write_displays_configs( output[1].temp.u8string() );
	if ( saved ) saved = write_wizzard_index( output[updating ? 1 : 2].temp, index );

	if ( !publish_wizzard_output( output, saved, error ) )
	{
		if ( !updating )
		{
			m_displays.pop_back();
			m_current_display = previous_display;
		}
		return false;
	}

	if ( !updating && m_displays.size() == 1 )
	{
		m_current_display = m_selected_display = m_actual_display_index = 0;
		construct_display_maps();
	}
	invalidate_display_sizes();
	return true;
}

bool FeSettings::resolve_wizzard_emulator( const WizzardEmulatorRecipe &recipe, const std::string &input,
	std::string &executable, std::string &args, std::string &error ) const
{
	std::string value = clean_str( input );
	if ( value.size() > 1 && value.front() == '"' && value.back() == '"' )
		value = value.substr( 1, value.size() - 2 );
	if ( value.find_first_of( "\";[]$%\r\n" ) != std::string::npos || value.find( '\0' ) != std::string::npos )
	{
		error = "Enter a valid full path to the emulator executable";
		return false;
	}
	const auto path = fs::u8path( value ).lexically_normal();
	std::error_code ec;
#ifdef SDL_PLATFORM_WINDOWS
	const bool expected_name = lowercase( path.filename().u8string() ) == lowercase( recipe.executable_name );
#else
	const bool expected_name = path.filename().u8string() == recipe.executable_name;
#endif
	if ( !path.is_absolute() || !expected_name || !fs::is_regular_file( path, ec ) || ec )
	{
		error = "Enter the full path to " + recipe.executable_name;
		return false;
	}
	const auto folder = path.parent_path();
	if ( !recipe.required_file.empty() )
	{
		const auto &entry = recipe.required_file;
		const auto relative = fs::u8path( entry );
		if ( relative.empty() || relative.has_root_path() || entry.find_first_of( ":\r\n" ) != std::string::npos
			|| std::find( relative.begin(), relative.end(), fs::path( ".." ) ) != relative.end() )
		{
			error = "Invalid required file in emulator template";
			return false;
		}
		if ( !fs::is_regular_file( folder / relative, ec ) || ec )
		{
			error = "Required file not found beside the emulator: " + entry;
			return false;
		}
	}
	executable = path.u8string();
	args = recipe.args;
	perform_substitution( args, "[exedir]", folder.generic_u8string() );
	return true;
}

bool FeSettings::has_wizzard_emulator_config( const std::string &id )
{
	const std::string target = get_user_dir() + FE_EMULATOR_SUBDIR + id + FE_EMULATOR_FILE_EXTENSION;
	std::error_code ec;
	return fs::exists( fs::symlink_status( fs::u8path( target ), ec ) ) || get_emulator( id );
}

bool FeSettings::configure_wizzard_emulator( const std::string &id, const std::string &config_id, const std::string &executable,
	const std::string &args, const std::string &system, const std::string &extensions,
	bool replace, std::string &error )
{
	const std::string target = get_user_dir() + FE_EMULATOR_SUBDIR + config_id + FE_EMULATOR_FILE_EXTENSION;
	const std::string roms = ( fs::u8path( get_user_dir() ) / "roms" / id ).generic_u8string() + "/";
	const auto workdir = fs::u8path( executable ).parent_path().u8string();
	std::error_code ec;
	const auto user_dir = fs::weakly_canonical( fs::u8path( get_user_dir() ), ec );
	if ( ec || !m_core.write_allowed( target ) )
	{
		error = "Could not resolve the emulator configuration in this profile";
		return false;
	}
	const auto resolved = fs::weakly_canonical( fs::u8path( target ), ec );
	if ( ec || resolved.parent_path().parent_path() != user_dir || roms.find_first_of( ";\r\n" ) != std::string::npos )
	{
		error = "The emulator configuration path is not writable in this profile";
		return false;
	}
	const auto status = fs::symlink_status( fs::u8path( target ), ec );
	const bool local = fs::exists( status );
	if ( ( ec && ec != std::errc::no_such_file_or_directory ) || ( local && !fs::is_regular_file( status ) ) )
	{
		error = "The emulator configuration must be a regular file in this profile";
		return false;
	}
	auto *cached = get_emulator( config_id );
	if ( !replace && ( local || cached ) )
	{
		error = "This system already has an emulator configuration; replacement was not confirmed";
		return false;
	}
	if ( replace && !local )
	{
		error = "No editable emulator configuration was found in this profile";
		return false;
	}

	const std::pair<std::string, std::string> preset[] = {
		{ "executable", executable }, { "args", args }, { "workdir", workdir },
		{ "romext", extensions }, { "system", system }
	};
	std::ostringstream config;
	std::set<std::string> written;
	bool has_rompath = false;
	if ( local )
	{
		nowide::ifstream input( target );
		for ( std::string line, key, value; std::getline( input, line ); )
		{
			if ( line_to_setting_and_value( line, key, value ) )
			{
				const auto *entry = std::find_if( std::begin( preset ), std::end( preset ),
					[&key]( const auto &setting ) { return key == setting.first; } );
				if ( entry != std::end( preset ) )
				{
					if ( written.insert( key ).second ) config << key << ' ' << entry->second << '\n';
					continue;
				}
				if ( key == "rompath" ) has_rompath = true;
			}
			config << line << '\n';
		}
		if ( !input.eof() || input.bad() )
		{
			error = "Could not read the existing emulator configuration";
			return false;
		}
	}
	else
		config << "# Generated by the AM+ Wizzard\n";
	for ( const auto &setting : preset )
		if ( !written.count( setting.first ) ) config << setting.first << ' ' << setting.second << '\n';
	if ( !has_rompath ) config << "rompath " << roms << '\n';

	std::vector<WizzardOutput> output;
	if ( !prepare_wizzard_output( target, false, output, error ) ) return false;
	nowide::ofstream file( output.front().temp.u8string() );
	file << config.str();
	file.close();
	FeEmulatorInfo updated( config_id );
	if ( !publish_wizzard_output( output, !!file && updated.load_from_file( output.front().temp.u8string() ), error ) )
		return false;
	if ( cached ) *cached = std::move( updated );
	return true;
}

bool FeSettings::remove_wizzard_system( const std::string &id, const std::string &title,
	const std::string &index, std::string &error )
{
	int display_index = -1;
	for ( int i = 0; i < (int)m_displays.size(); ++i )
	{
		const auto &display = m_displays[i];
		if ( lowercase( display.get_info( FeDisplayInfo::Romlist ) ) != id ) continue;
		if ( display_index >= 0 || display.get_info( FeDisplayInfo::Name ) != title )
		{
			error = "The romlist is shared or its Display has been renamed";
			return false;
		}
		display_index = i;
	}

	const std::string romlist = get_user_dir() + FE_ROMLIST_SUBDIR + id + FE_ROMLIST_FILE_EXTENSION;
	const std::string config = get_user_dir() + FE_CFG_SUBDIR;
	std::error_code ec;
	if ( display_index < 0 || !fs::is_regular_file( fs::symlink_status( fs::u8path( romlist ), ec ) ) || ec )
	{
		error = "Could not locate the imported Display and romlist";
		return false;
	}
	const auto user_dir = fs::weakly_canonical( fs::u8path( get_user_dir() ), ec );
	if ( ec )
	{
		error = "Could not resolve the Wizzard profile";
		return false;
	}
	for ( const auto &path : { romlist, config + FE_DISPLAYS_FILE, config + "wizzard.json" } )
	{
		const auto resolved = fs::weakly_canonical( fs::u8path( path ), ec );
		if ( ec || resolved.parent_path().parent_path() != user_dir || !m_core.write_allowed( path ) )
		{
			error = "The imported system files are not writable in this profile";
			return false;
		}
	}

	std::vector<WizzardOutput> output;
	if ( !prepare_wizzard_output( config + FE_DISPLAYS_FILE, false, output, error )
		|| !prepare_wizzard_output( config + "wizzard.json", false, output, error )
		|| !prepare_wizzard_output( romlist, true, output, error ) )
		return false;

	const int previous_display = m_current_display;
	const FeDisplayInfo display = m_displays[display_index];
	delete_display( display_index );
	const bool saved = write_displays_configs( output[0].temp.u8string() )
		&& write_wizzard_index( output[1].temp, index );
	if ( !publish_wizzard_output( output, saved, error ) )
	{
		m_displays.insert( m_displays.begin() + display_index, display );
		m_current_display = previous_display;
		return false;
	}
	auto rebase = [display_index, this]( int &index )
	{
		if ( index > display_index ) --index;
		else if ( index == display_index ) index = m_displays.empty() ? -1 : m_current_display;
	};
	rebase( m_selected_display );
	rebase( m_actual_display_index );
	rebase( m_last_launch_display );
	m_display_stack.clear();
	// The configuration dialog still ticks the old layout until it closes.
	// Rebuild display indexes now, rather than waiting for the next layout.
	construct_display_maps();
	m_rl.clear_emulators();
	return true;
}

