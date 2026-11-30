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

// Enable to debug for UserConfig, also requires FE_DEBUG
// #define FE_DEBUG_USERCONFIG

#include "fe_vm.hpp"
#include "fe_resource_cache.hpp"
#include "fe_animation.hpp"
#include "fe_settings.hpp"
#include "fe_present.hpp"
#include "fe_group.hpp"
#include "fe_text.hpp"
#include "fe_listbox.hpp"
#include "fe_rectangle.hpp"
#include "fe_image.hpp"
#include "fe_model_3d.hpp"
#include "fe_shader.hpp"
#include "fe_config.hpp"
#include "fe_overlay.hpp"
#include "fe_window.hpp"
#include "fe_blend.hpp"
#include "media.hpp"

#ifdef USE_LIBCURL
#include "fe_net.hpp"
#endif

#include "fe_util.hpp"
#include "fe_util_sq.hpp"
#include "image_loader.hpp"
#include "zip.hpp"

#include <sqrat.h>

#include <sqstdblob.h>
#include <sqstdio.h>
#include <sqstdmath.h>
#include <sqstdstring.h>
#include <sqstdsystem.h>

#include "nowide/fstream.hpp"
#include <iostream>
#include <stdio.h>
#include <ctime>
#include <cstring>
#include <stdarg.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <sstream>

#ifndef SDL_PLATFORM_WINDOWS
#include <sys/stat.h>
#include <errno.h>
#endif

namespace
{
	SQInteger script_presentable_factory( HSQUIRRELVM vm )
	{
		// Retain the instance returned by the original Sqrat factory. Returning
		// the same native pointer through Sqrat otherwise creates a new wrapper.
		const SQInteger count = sq_gettop( vm ) - 1;
		sq_push( vm, -1 );
		for ( SQInteger i = 1; i <= count; ++i ) sq_push( vm, i );
		if ( SQ_FAILED( sq_call( vm, count, SQTrue, SQTrue ) ) ) return SQ_ERROR;
		if ( Sqrat::Error::Instance().Occurred( vm ) )
			return sq_throwerror( vm, Sqrat::Error::Instance().Message( vm ).c_str() );
		if ( sq_gettype( vm, -1 ) == OT_INSTANCE )
		{
			auto *item = Sqrat::ClassType<FeBasePresentable>::GetInstance( vm, -1 );
			if ( item )
			{
				HSQOBJECT result;
				sq_getstackobj( vm, -1, &result );
				item->remember_script_object( Sqrat::Object( result, vm ) );
			}
		}
		return 1;
	}

	SQInteger script_grid_set_size( HSQUIRRELVM vm )
	{
		FeGridView *grid = Sqrat::ClassType<FeGridView>::GetInstance( vm, 1 );
		if ( !grid ) return sq_throwerror( vm, "set_size requires a grid" );
		SQInteger count = sq_gettop( vm ) - 1;
		if ( count != 1 && count != 2 && count != 4 )
			return sq_throwerror( vm, "set_size expects size, width/height or x/y/width/height" );
		SQFloat values[4];
		for ( SQInteger i = 0; i < count; ++i )
		{
			if ( SQ_FAILED( sq_getfloat( vm, i + 2, &values[i] )) || !std::isfinite( values[i] ))
				return sq_throwerror( vm, "set_size requires finite numbers" );
		}
		Vec2f offset = count == 4 ? Vec2f( values[0], values[1] ) : Vec2f( 0, 0 );
		Vec2f size = count == 1 ? Vec2f( values[0], values[0] )
			: count == 2 ? Vec2f( values[0], values[1] ) : Vec2f( values[2], values[3] );
		if ( size.x < 0 || size.y < 0 || ( count != 1 && ( size.x == 0 || size.y == 0 )))
			return sq_throwerror( vm, "set_size dimensions must be positive; use set_size(0) for pixels" );
		grid->set_range( offset, size );
		return 0;
	}

	SQInteger script_plugin_grid( HSQUIRRELVM vm )
	{
		const SQChar *key;
		if ( SQ_FAILED( sq_getstring( vm, 2, &key )) || strcmp( key, "grid" ) != 0 )
			return sq_throwerror( vm, "unknown plugin property" );
		FeVM *fev = static_cast<FeVM *>( sq_getforeignptr( vm ));
		if ( fev->get_script_id() < 0 ) return sq_throwerror( vm, "grid requires an active plugin" );
		Sqrat::PushVar( vm, FeGridView( &fev->get_layout_parent(), &fev->get_plugin_grid( fev->get_script_id() ) ));
		return 1;
	}

	SQInteger script_grid_constructor( HSQUIRRELVM vm )
	{
		return sq_throwerror( vm, "grids cannot be constructed by scripts" );
	}

	//
	// Squirrel callback functions
	//
	void printFunc(HSQUIRRELVM v, const SQChar *s, ...)
	{
		char buff[2048];
		va_list vl;
		va_start(vl, s);
		vsnprintf( buff, 2048, s, vl);
		va_end(vl);

		FeLog() << buff;
	}

	bool my_callback( const char *buffer, void *opaque )
	{
		try
		{
			Sqrat::Function *func = (Sqrat::Function *)opaque;

			if ( !func->IsNull() )
				func->Execute( buffer );

			return true; // return false to cancel callbacks
		}
		catch( const Sqrat::Exception &e )
		{
			FeLog() << "Script Error: " << e.Message() << std::endl;
		}

		return false;
	}

	Sqrat::Function get_magic_function( const std::string &magic )
	{
		Sqrat::Object environment = Sqrat::RootTable();
		size_t start = 0;
		size_t dot = magic.find( '.' );

		while ( dot != std::string::npos )
		{
			if ( dot == start )
				return Sqrat::Function();

			std::string name = magic.substr( start, dot - start );
			environment = environment.GetSlot( name.c_str() );
			if ( environment.IsNull() )
				return Sqrat::Function();

			start = dot + 1;
			dot = magic.find( '.', start );
		}

		if ( start == magic.size() )
			return Sqrat::Function();

		return Sqrat::Function( environment, magic.c_str() + start );
	}

	bool run_script( const std::string &path,
		const std::string &filename,
		bool silent=false, std::string *error=nullptr )
	{
		std::string path_to_run=path;
		try
		{
			Sqrat::Script sc;
			path_to_run += filename;

			if ( !path_exists( path_to_run ) )
				return false;

			sc.CompileFile( path_to_run );

			FeDebug() << "Running script: " << path_to_run << std::endl;
			sc.Run();
			FeDebug() << "Done script: " << path_to_run << std::endl;
		}
		catch( const Sqrat::Exception &e )
		{
			if ( error ) *error = e.Message();
			if ( !silent )
				FeLog() << "Script Error in " << path_to_run
					<< " - " << e.Message() << std::endl;
		}
		return true;
	}

	SQInteger zip_extract_file(HSQUIRRELVM vm)
	{
		if ( sq_gettop( vm ) != 3 )
			return sq_throwerror( vm, "two parameters expected" );

		// param 2 is archive name, 3 is filename
		const SQChar *archive;
		const SQChar *filename;

		if ( SQ_FAILED( sq_getstring( vm, 2, &archive ) ) )
			return sq_throwerror( vm, "incorrect archive parameter" );

		if ( SQ_FAILED( sq_getstring( vm, 3, &filename ) ) )
			return sq_throwerror( vm, "incorrect filename parameter" );

		std::string path;
		if ( is_relative_path( archive ) )
			path = FePresent::script_get_base_path() + archive;
		else
			path = archive;

		std::vector < char > buff;
		if ( !fe_zip_open_to_buff(
				path.c_str(),
				filename,
				buff ) )
			return sq_throwerror( vm, "error reading zip" );

		SQUserPointer my_ptr = sqstd_createblob( vm, buff.size() );
		memcpy( my_ptr, &(buff[0]), buff.size() );
		return 1;
	}

	SQInteger zip_get_dir(HSQUIRRELVM vm)
	{
		if ( sq_gettop( vm ) != 2 )
			return sq_throwerror( vm, "one parameter expected" );

		// param 2 is archive name
		const SQChar *archive;

		if ( SQ_FAILED( sq_getstring( vm, 2, &archive ) ) )
			return sq_throwerror( vm, "incorrect archive parameter" );

		std::string path;
		if ( is_relative_path( archive ) )
			path = FePresent::script_get_base_path() + archive;
		else
			path = archive;

		std::vector < std::string > res;

		// if we are given a directory, simply return the contents of
		// the directory
		//
		if ( directory_exists( path ) )
			get_basename_from_extension( res, path, "", false );
		else if ( is_supported_archive( path ) )
			fe_zip_get_dir( path.c_str(), res );

		sq_newarray( vm, 0 );

		for ( std::vector<std::string>::iterator itr=res.begin();
			itr != res.end(); ++itr )
		{
			sq_pushstring( vm, (*itr).c_str(), -1 );
			sq_arrayappend(vm, -2);
		}

		return 1;
	}

	std::string sq_join( Sqrat::Array arr, std::string delim )
	{
		std::string ret = "";
		for ( int i = 0, n = arr.Length(); i < n; i++ )
		{
			Sqrat::string e;
			arr.GetElement( i, e );
			if ( i > 0 ) ret += delim;
			ret += scstdstr( e.c_str() );
		}
		return ret;
	}

	void register_ease_enum()
	{
		Sqrat::Enumeration ease;
		ease
			.Const( _SC("Linear"), EaseLinear )
			.Const( _SC("Inertia"), EaseInertia )
			.Const( _SC("InQuad"), EaseInQuad )
			.Const( _SC("OutQuad"), EaseOutQuad )
			.Const( _SC("InOutQuad"), EaseInOutQuad )
			.Const( _SC("OutInQuad"), EaseOutInQuad )
			.Const( _SC("InCubic"), EaseInCubic )
			.Const( _SC("OutCubic"), EaseOutCubic )
			.Const( _SC("InOutCubic"), EaseInOutCubic )
			.Const( _SC("OutInCubic"), EaseOutInCubic )
			.Const( _SC("InQuart"), EaseInQuart )
			.Const( _SC("OutQuart"), EaseOutQuart )
			.Const( _SC("InOutQuart"), EaseInOutQuart )
			.Const( _SC("OutInQuart"), EaseOutInQuart )
			.Const( _SC("InQuint"), EaseInQuint )
			.Const( _SC("OutQuint"), EaseOutQuint )
			.Const( _SC("InOutQuint"), EaseInOutQuint )
			.Const( _SC("OutInQuint"), EaseOutInQuint )
			.Const( _SC("InSine"), EaseInSine )
			.Const( _SC("OutSine"), EaseOutSine )
			.Const( _SC("InOutSine"), EaseInOutSine )
			.Const( _SC("OutInSine"), EaseOutInSine )
			.Const( _SC("InExpo"), EaseInExpo )
			.Const( _SC("OutExpo"), EaseOutExpo )
			.Const( _SC("InOutExpo"), EaseInOutExpo )
			.Const( _SC("OutInExpo"), EaseOutInExpo )
			.Const( _SC("InExpo2"), EaseInExpo2 )
			.Const( _SC("OutExpo2"), EaseOutExpo2 )
			.Const( _SC("InOutExpo2"), EaseInOutExpo2 )
			.Const( _SC("OutInExpo2"), EaseOutInExpo2 )
			.Const( _SC("InCirc"), EaseInCirc )
			.Const( _SC("OutCirc"), EaseOutCirc )
			.Const( _SC("InOutCirc"), EaseInOutCirc )
			.Const( _SC("OutInCirc"), EaseOutInCirc )
			.Const( _SC("InBack"), EaseInBack )
			.Const( _SC("OutBack"), EaseOutBack )
			.Const( _SC("InOutBack"), EaseInOutBack )
			.Const( _SC("OutInBack"), EaseOutInBack )
			.Const( _SC("InBack2"), EaseInBack2 )
			.Const( _SC("OutBack2"), EaseOutBack2 )
			.Const( _SC("InOutBack2"), EaseInOutBack2 )
			.Const( _SC("OutInBack2"), EaseOutInBack2 )
			.Const( _SC("InBounce"), EaseInBounce )
			.Const( _SC("OutBounce"), EaseOutBounce )
			.Const( _SC("InOutBounce"), EaseInOutBounce )
			.Const( _SC("OutInBounce"), EaseOutInBounce )
			.Const( _SC("InBounce2"), EaseInBounce2 )
			.Const( _SC("OutBounce2"), EaseOutBounce2 )
			.Const( _SC("InOutBounce2"), EaseInOutBounce2 )
			.Const( _SC("OutInBounce2"), EaseOutInBounce2 )
			.Const( _SC("InElastic"), EaseInElastic )
			.Const( _SC("OutElastic"), EaseOutElastic )
			.Const( _SC("InOutElastic"), EaseInOutElastic )
			.Const( _SC("OutInElastic"), EaseOutInElastic )
			.Const( _SC("InElastic2"), EaseInElastic2 )
			.Const( _SC("OutElastic2"), EaseOutElastic2 )
			.Const( _SC("InOutElastic2"), EaseInOutElastic2 )
			.Const( _SC("OutInElastic2"), EaseOutInElastic2 )
			.Const( _SC("Bezier"), EaseBezier )
			.Const( _SC("Steps"), EaseSteps );

		Sqrat::ConstTable().Enum( _SC("Ease"), ease );
	}

};

FeCallback::FeCallback( int pid,
		const Sqrat::Object &env,
		const std::string &fn,
		FeSettings &fes )
	: m_sid( pid ),
	m_env( env ),
	m_fn( fn )
{
	// the layout/screensaver/intro will have a m_pid < 0
	if ( pid < 0 )
	{
		fes.get_path( FeSettings::Current,
			m_path,
			m_file );

		m_cfg = &(fes.get_current_config( FeSettings::Current ));
	}
	else // otherwise this is a plugin
	{
		const std::vector< FePlugInfo > &pg = fes.get_plugins();
		fes.get_plugin_full_path( pg[pid].get_name(), m_path, m_file );
		m_cfg = &(pg[pid]);
	}
}

Sqrat::Function &FeCallback::get_fn()
{
	if ( m_cached_fn.IsNull() )
		m_cached_fn = Sqrat::Function( m_env, m_fn.c_str() );

	return m_cached_fn;
}

const char *FeVM::transitionTypeStrings[] =
{
		"StartLayout",
		"EndLayout",
		"ToNewSelection",
		"FromOldSelection",
		"ToGame",
		"FromGame",
		"ToNewList",
		"EndNavigation",
		"ShowOverlay",
		"HideOverlay",
		"NewSelOverlay",
		"ChangedTag",
		"ToEndNavigation",
		"NewList",
		"NewSelection",
		NULL
};

struct TransitionTypeMapping
{
	const char *name;
	FeTransitionType value;
};

static const TransitionTypeMapping transitionTypeMappings[] =
{
	{ "StartLayout",      StartLayout },
	{ "EndLayout",        EndLayout },
	{ "ToNewSelection",   ToNewSelection },
	{ "FromOldSelection", FromOldSelection },
	{ "ToGame",           ToGame },
	{ "FromGame",         FromGame },
	{ "ToNewList",        ToNewList },
	{ "EndNavigation",    EndNavigation },
	{ "ShowOverlay",      ShowOverlay },
	{ "HideOverlay",      HideOverlay },
	{ "NewSelOverlay",    NewSelOverlay },
	{ "ChangedTag",       ChangedTag },
	{ "ToEndNavigation",  ToEndNavigation },
	{ "NewList",          NewList },
	{ "NewSelection",     NewSelection },
	{ NULL, (FeTransitionType)0 }
};

const char *FeVM::get_transition_name( FeTransitionType t )
{
	if ( t == 0 )
		return transitionTypeStrings[0];

	int index = (int)std::log2( (double)t );
	return transitionTypeStrings[index];
}

FeVM::FeVM( FeSettings &fes, FeWindow &wnd, FeMusic &ambient_sound, bool console_input )
	: FePresent( &fes, wnd ),
	m_overlay( NULL ),
	m_ambient_sound( ambient_sound ),
	m_redraw_triggered( false ),
	m_sort_zorder_triggered( false ),
	m_process_console_input( console_input ),
	m_script_cfg( NULL ),
	m_script_id( LayoutScript )
{
	srand( time( NULL ) );
	vm_init();

	Sqrat::Table fe;
	Sqrat::RootTable().Bind( _SC("fe"), fe );
	load_script_nv();
}

FeVM::~FeVM()
{
	clear_handlers();
	m_feSettings->save_state();
	save_script_nv();
	save_layout_nv();
	vm_close();
}

// Load fe.nv from file
void FeVM::load_script_nv() {
	std::string nv;
	read_file_content( m_feSettings->get_config_read_path( FE_SCRIPT_NV_FILE ), nv );
	sq_run_code( "fe.nv <- " + ( nv.empty() ? "{}" : nv ) );
}

// Save fe.nv to file
void FeVM::save_script_nv() {
	if ( !m_modules.error.empty() ) return;
	write_file_content( m_feSettings->get_user_dir() + FE_CFG_SUBDIR + FE_SCRIPT_NV_FILE, sq_slot_to_json( "fe.nv" ) );
}

// Load the fe.layout.nv for the current layout
void FeVM::load_layout_nv() {
	int idx = m_feSettings->get_current_display_index();

	if ( idx < 0 )
		m_last_layout = m_feSettings->get_info( FeSettings::MenuLayout );
	else
		m_last_layout = m_feSettings->get_display( idx )->get_layout();

	if ( m_last_layout.empty() || !m_modules.error.empty() )
		return;

	std::string layout_nv;
	read_file_content( m_feSettings->get_config_read_path( FE_LAYOUT_NV_FILE ), layout_nv );
	if ( layout_nv.empty() ) layout_nv = "{}";

	std::string key = sq_escape_string( m_last_layout );
	sq_run_code( "if (\"layout\" in fe) try { fe.layout.nv = " + layout_nv + "[\"" + key + "\"] } catch (err) { fe.layout.nv = {} }" );
}

namespace {
	std::string temp_id()
	{
		std::stringstream id;
		id << std::setfill('0') << "temp_"
			<< std::setw(10) << SqMath::random( 0, std::numeric_limits<int>::max() )
			<< std::setw(10) << SqMath::random( 0, std::numeric_limits<int>::max() );
		return id.str();
	}
}

// Save the fe.layout.nv for the *last loaded* layout
void FeVM::save_layout_nv() {
	if ( m_last_layout.empty() )
		return;

	std::string layout_nv;
	read_file_content( m_feSettings->get_config_read_path( FE_LAYOUT_NV_FILE ), layout_nv );
	if ( layout_nv.empty() ) layout_nv = "{}";

	// All layout nv's are stored in one table
	// - Rebuild the full table in a temp variable, save it, then remove it
	std::string temp = temp_id();
	std::string key = sq_escape_string( m_last_layout );
	sq_run_code( "try { " + temp + " <- " + layout_nv + "\n" + temp + "[\"" + key + "\"] <- fe.layout.nv } catch(err) {}" );
	std::string json = sq_slot_to_json( temp );
	if ( json.empty() )
		return;

	write_file_content( m_feSettings->get_user_dir() + FE_CFG_SUBDIR + FE_LAYOUT_NV_FILE, json );
	sq_run_code( "try { delete " + temp + " } catch (err) {}" );
}

void FeVM::set_overlay( FeOverlay *feo )
{
	m_overlay = feo;
}

void FeVM::clear_commands()
{
	while ( !m_posted_commands.empty() )
		m_posted_commands.pop();
}

void FeVM::post_command( FeInputMap::Command c )
{
	m_posted_commands.push( c );
}

bool FeVM::poll_command( FeInputMap::Command &c, std::optional<FeEvent> &ev, bool &from_ui )
{
	from_ui = false;
	ev = std::nullopt;
	if ( m_dispatching_command )
	{
		m_dispatching_command = false;
		m_navigation.reset();
		for ( auto it = m_command_navigation.rbegin(); it != m_command_navigation.rend(); ++it )
			m_navigation_queue.push_front( std::move( *it ) );
		m_command_navigation.clear();
	}
	if ( m_navigation && m_navigation->request.kind == FeNavigationRequest::Command )
	{
		m_dispatching_command = true;
		c = static_cast<FeInputMap::Command>( m_navigation->request.value );
		return true;
	}

	if ( !m_posted_commands.empty() )
	{
		c = ( FeInputMap::Command )m_posted_commands.front();
		m_posted_commands.pop();
		return true;
	}
	else if ( const std::optional event = m_window.pollEvent() )
	{
		if ( event.has_value() )
		{
			ev = event;

			c = m_feSettings->map_input( ev );

			from_ui = true;
			return true;
		}
	}

	return false;
}

void FeVM::clear_handlers()
{
	cancel_navigation();
	m_initial_navigation = true;
	FePresent::clear_layout();
	m_ticks.clear();
	m_trans.clear();
	m_sig_handlers.clear();
	clear_commands();
}

void FeVM::clear_layout()
{
	clear_handlers();
	m_overlay->init();
}

void FeVM::add_ticks_callback( Sqrat::Object func, const char *slot )
{
	lock_layout_version();
	m_ticks.push_back(
		FeCallback( m_script_id, func, slot, *m_feSettings ) );
}

void FeVM::add_transition_callback( Sqrat::Object func, const char *slot )
{
	lock_layout_version();
	m_trans.push_back(
		FeCallback( m_script_id, func, slot, *m_feSettings ) );
}

void FeVM::add_signal_handler( Sqrat::Object func, const char *slot )
{
	lock_layout_version();
	m_sig_handlers.push_back(
		FeCallback( m_script_id, func, slot, *m_feSettings ) );
}

void FeVM::remove_signal_handler( Sqrat::Object func, const char *slot )
{
	for ( std::vector<FeCallback>::iterator itr = m_sig_handlers.begin();
			itr != m_sig_handlers.end(); ++itr )
	{
		if (( (*itr).m_fn.compare( slot ) == 0 )
				&& ( fe_obj_compare( func.GetVM(), func.GetObject(), (*itr).m_env.GetObject() ) == 0 ))
		{
			m_sig_handlers.erase( itr );
			return;
		}
	}
}

void FeVM::vm_close()
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	if ( vm )
	{
		sq_close( vm );
		Sqrat::DefaultVM::Set( NULL );
	}
}

namespace {
	SQBool script_write_allowed( HSQUIRRELVM vm, const SQChar *path )
	{
		auto *frontend = static_cast<FeVM *>( sq_getforeignptr( vm ) );
		return !frontend || ( path && frontend->get_fes()->core().write_allowed( path ) );
	}

	void register_libs( HSQUIRRELVM vm )
	{
		sqstd_setfilewritecheck( script_write_allowed );
		sqstd_register_bloblib( vm );
		sqstd_register_iolib( vm );
		sqstd_register_mathlib( vm );
		sqstd_register_stringlib( vm );
		sqstd_register_systemlib( vm );

		fe_register_global_func( vm, zip_extract_file, "zip_extract_file" );
		fe_register_global_func( vm, zip_get_dir, "zip_get_dir" );

		Sqrat::RootTable rt = Sqrat::RootTable( vm );
		rt.Func( _SC("sign"), &SqMath::sign );
		rt.Func( _SC("round"), &SqMath::round );
		rt.Func( _SC("round2"), &SqMath::round2 );
		rt.Func( _SC("floor2"), &SqMath::floor2 );
		rt.Func( _SC("ceil2"), &SqMath::ceil2 );
		rt.Func( _SC("fract"), &SqMath::fract );
		rt.Func( _SC("clamp"), &SqMath::clamp );
		rt.Func( _SC("min"), &SqMath::min );
		rt.Func( _SC("max"), &SqMath::max );
		rt.Func( _SC("mix"), &SqMath::mix );
		rt.Func( _SC("randomf"), &SqMath::randomf );
		rt.Func( _SC("random"), &SqMath::random );
		rt.Func( _SC("modulo"), &SqMath::modulo );
		rt.Func( _SC("wrap"), &SqMath::modulo ); // alt
		rt.Func( _SC("hypot"), &SqMath::hypot );
		rt.Func( _SC("degrees"), &SqMath::degrees );
		rt.Func( _SC("radians"), &SqMath::radians );
		rt.Func( _SC("exp2"), &SqMath::exp2 );
		rt.Func( _SC("log2"), &SqMath::log2 );
		rt.Func( _SC("short"), &SqMath::short_dist );
		rt.Func( _SC("mix_short"), &SqMath::short_mix );

		rt.Func( _SC("join"), &sq_join );
		rt.Func( _SC("get_clipboard"), &FeVM::cb_get_clipboard );
		rt.Func( _SC("set_clipboard"), &FeVM::cb_set_clipboard );

		rt.Func( _SC("json_stringify"), &FeVM::cb_json_stringify );
		rt.Func( _SC("json_parse"), &FeVM::cb_json_parse );

		// Filesystem namespace
		Sqrat::Table fs( vm );
		rt.Bind( _SC("fs"), fs );
		fs.Func( _SC("path_expand"), &FeVM::cb_path_expand );
		fs.Func( _SC("path_test"), &FeVM::cb_path_test );
		fs.Func( _SC("get_file_mtime"), &FeVM::cb_get_file_mtime );
		fs.Func( _SC("set_file_mtime"), &FeVM::cb_set_file_mtime );
		fs.Func( _SC("copy_file"), &FeVM::cb_copy_file );
		fs.Func( _SC("read_file"), &FeVM::cb_read_file );
		fs.Func( _SC("write_file"), &FeVM::cb_write_file );
		fs.Func( _SC("append_file"), &FeVM::cb_append_file );
		fs.Func( _SC("get_dir"), &FeVM::cb_get_dir );
		fs.Func( _SC("make_dir"), &FeVM::cb_make_dir );

		Sqrat::Table ease( vm );
		rt.Bind( _SC("ease"), ease );
		ease.Func( _SC("linear"), &SqEase::linear );
		ease.Func( _SC("in_quad"), &SqEase::in_quad );
		ease.Func( _SC("in_cubic"), &SqEase::in_cubic );
		ease.Func( _SC("in_quart"), &SqEase::in_quart );
		ease.Func( _SC("in_quint"), &SqEase::in_quint );
		ease.Func( _SC("in_sine"), &SqEase::in_sine );
		ease.Func( _SC("in_expo"), &SqEase::in_expo );
		ease.Func( _SC("in_expo2"), &SqEase::in_expo2 );
		ease.Func( _SC("in_circ"), &SqEase::in_circ );
		ease.Overload<float (*)(float, float, float, float, float)>( _SC("in_elastic2"), &SqEase::in_elastic2 );
		ease.Overload<float (*)(float, float, float, float)>( _SC("in_elastic2"), &SqEase::in_elastic2 );
		ease.Overload<float (*)(float, float, float, float, float, float)>( _SC("in_elastic"), &SqEase::in_elastic );
		ease.Overload<float (*)(float, float, float, float)>( _SC("in_elastic"), &SqEase::in_elastic );
		ease.Overload<float (*)(float, float, float, float, float)>( _SC("in_back"), &SqEase::in_back );
		ease.Overload<float (*)(float, float, float, float)>( _SC("in_back"), &SqEase::in_back );
		ease.Func( _SC("in_back2"), &SqEase::in_back2 );
		ease.Func( _SC("in_bounce"), &SqEase::in_bounce );
		ease.Overload<float (*)(float, float, float, float, float)>( _SC("in_bounce2"), &SqEase::in_bounce2 );
		ease.Overload<float (*)(float, float, float, float)>( _SC("in_bounce2"), &SqEase::in_bounce2 );

		ease.Func( _SC("out_quad"), &SqEase::out_quad );
		ease.Func( _SC("out_cubic"), &SqEase::out_cubic );
		ease.Func( _SC("out_quart"), &SqEase::out_quart );
		ease.Func( _SC("out_quint"), &SqEase::out_quint );
		ease.Func( _SC("out_sine"), &SqEase::out_sine );
		ease.Func( _SC("out_expo"), &SqEase::out_expo );
		ease.Func( _SC("out_expo2"), &SqEase::out_expo2 );
		ease.Func( _SC("out_circ"), &SqEase::out_circ );
		ease.Overload<float (*)(float, float, float, float, float)>( _SC("out_elastic2"), &SqEase::out_elastic2 );
		ease.Overload<float (*)(float, float, float, float)>( _SC("out_elastic2"), &SqEase::out_elastic2 );
		ease.Overload<float (*)(float, float, float, float, float, float)>( _SC("out_elastic"), &SqEase::out_elastic );
		ease.Overload<float (*)(float, float, float, float)>( _SC("out_elastic"), &SqEase::out_elastic );
		ease.Overload<float (*)(float, float, float, float, float)>( _SC("out_back"), &SqEase::out_back );
		ease.Overload<float (*)(float, float, float, float)>( _SC("out_back"), &SqEase::out_back );
		ease.Func( _SC("out_back2"), &SqEase::out_back2 );
		ease.Func( _SC("out_bounce"), &SqEase::out_bounce );
		ease.Overload<float (*)(float, float, float, float, float)>( _SC("out_bounce2"), &SqEase::out_bounce2 );
		ease.Overload<float (*)(float, float, float, float)>( _SC("out_bounce2"), &SqEase::out_bounce2 );

		ease.Func( _SC("in_out_quad"), &SqEase::in_out_quad );
		ease.Func( _SC("in_out_cubic"), &SqEase::in_out_cubic );
		ease.Func( _SC("in_out_quart"), &SqEase::in_out_quart );
		ease.Func( _SC("in_out_quint"), &SqEase::in_out_quint );
		ease.Func( _SC("in_out_sine"), &SqEase::in_out_sine );
		ease.Func( _SC("in_out_expo"), &SqEase::in_out_expo );
		ease.Func( _SC("in_out_expo2"), &SqEase::in_out_expo2 );
		ease.Func( _SC("in_out_circ"), &SqEase::in_out_circ );
		ease.Overload<float (*)(float, float, float, float, float)>( _SC("in_out_elastic2"), &SqEase::in_out_elastic2 );
		ease.Overload<float (*)(float, float, float, float)>( _SC("in_out_elastic2"), &SqEase::in_out_elastic2 );
		ease.Overload<float (*)(float, float, float, float, float, float)>( _SC("in_out_elastic"), &SqEase::in_out_elastic );
		ease.Overload<float (*)(float, float, float, float)>( _SC("in_out_elastic"), &SqEase::in_out_elastic );
		ease.Overload<float (*)(float, float, float, float, float)>( _SC("in_out_back"), &SqEase::in_out_back );
		ease.Overload<float (*)(float, float, float, float)>( _SC("in_out_back"), &SqEase::in_out_back );
		ease.Func( _SC("in_out_back2"), &SqEase::in_out_back2 );
		ease.Func( _SC("in_out_bounce"), &SqEase::in_out_bounce );
		ease.Overload<float (*)(float, float, float, float, float)>( _SC("in_out_bounce2"), &SqEase::in_out_bounce2 );
		ease.Overload<float (*)(float, float, float, float)>( _SC("in_out_bounce2"), &SqEase::in_out_bounce2 );

		ease.Func( _SC("out_in_quad"), &SqEase::out_in_quad );
		ease.Func( _SC("out_in_cubic"), &SqEase::out_in_cubic );
		ease.Func( _SC("out_in_quart"), &SqEase::out_in_quart );
		ease.Func( _SC("out_in_quint"), &SqEase::out_in_quint );
		ease.Func( _SC("out_in_sine"), &SqEase::out_in_sine );
		ease.Func( _SC("out_in_expo"), &SqEase::out_in_expo );
		ease.Func( _SC("out_in_expo2"), &SqEase::out_in_expo2 );
		ease.Func( _SC("out_in_circ"), &SqEase::out_in_circ );
		ease.Overload<float (*)(float, float, float, float, float)>( _SC("out_in_elastic2"), &SqEase::out_in_elastic2 );
		ease.Overload<float (*)(float, float, float, float)>( _SC("out_in_elastic2"), &SqEase::out_in_elastic2 );
		ease.Overload<float (*)(float, float, float, float, float, float)>( _SC("out_in_elastic"), &SqEase::out_in_elastic );
		ease.Overload<float (*)(float, float, float, float)>( _SC("out_in_elastic"), &SqEase::out_in_elastic );
		ease.Overload<float (*)(float, float, float, float, float)>( _SC("out_in_back"), &SqEase::out_in_back );
		ease.Overload<float (*)(float, float, float, float)>( _SC("out_in_back"), &SqEase::out_in_back );
		ease.Func( _SC("out_in_back2"), &SqEase::out_in_back2 );
		ease.Func( _SC("out_in_bounce"), &SqEase::out_in_bounce );
		ease.Overload<float (*)(float, float, float, float, float)>( _SC("out_in_bounce2"), &SqEase::out_in_bounce2 );
		ease.Overload<float (*)(float, float, float, float)>( _SC("out_in_bounce2"), &SqEase::out_in_bounce2 );

		ease.Overload<float (*)(float, float, float, float, float)>( _SC("steps"), &SqEase::steps );
		ease.Overload<float (*)(float, float, float, float, float, int)>( _SC("steps"), &SqEase::steps );
		ease.Func( _SC("cubic_bezier"), &SqEase::cubic_bezier );

		Sqrat::Class<Regexp2> regexp2( vm, _SC("regexp2"));
		regexp2.Ctor<std::string>();
		regexp2.Ctor<std::string, std::string>();
		regexp2.Overload<Sqrat::Array(Regexp2::*)(std::string, int)>(_SC("capture"), &Regexp2::capture);
		regexp2.Overload<Sqrat::Array(Regexp2::*)(std::string)>(_SC("capture"), &Regexp2::capture);
		regexp2.Overload<Sqrat::Table(Regexp2::*)(std::string, int)>(_SC("search"), &Regexp2::search);
		regexp2.Overload<Sqrat::Table(Regexp2::*)(std::string)>(_SC("search"), &Regexp2::search);
		regexp2.Func(_SC("match"), &Regexp2::match);
		rt.Bind(_SC("regexp2"), regexp2);

		Sqrat::Class<SqVec2> vec2( vm, _SC("Vec2"));
		vec2.Ctor();
		vec2.Ctor<float, float>();
		vec2.Prop(_SC("x"), &SqVec2::get_x, &SqVec2::set_x);
		vec2.Prop(_SC("y"), &SqVec2::get_y, &SqVec2::set_y);
		vec2.Prop(_SC("len"), &SqVec2::get_len, &SqVec2::set_len );
		vec2.Prop(_SC("angle"), &SqVec2::get_angle, &SqVec2::set_angle );
		vec2.Func(_SC("_add"), &SqVec2::operator+);
		vec2.Func(_SC("_sub"), &SqVec2::operator-);
		vec2.Func(_SC("_mul"), &SqVec2::operator*);
		vec2.Func(_SC("_div"), &SqVec2::operator/);
		vec2.Func(_SC("_cmp"), &SqVec2::operator==);
		vec2.Func(_SC("_unm"), &SqVec2::invert);
		vec2.Func(_SC("_tostring"), &SqVec2::_tostring);
		vec2.Func(_SC("componentMul"), &SqVec2::componentMul);
		vec2.Func(_SC("componentDiv"), &SqVec2::componentDiv);
		vec2.Func(_SC("polar"), &SqVec2::polar);
		vec2.Func(_SC("cartesian"), &SqVec2::cartesian);
		vec2.Func(_SC("normalize"), &SqVec2::normalize);
		vec2.Func(_SC("perpendicular"), &SqVec2::perpendicular);
		vec2.Func(_SC("projectedOnto"), &SqVec2::projectedOnto);
		vec2.Func(_SC("mix"), &SqVec2::mix);
		vec2.Func(_SC("lengthSquared"), &SqVec2::lengthSquared);
		vec2.Func(_SC("angleTo"), &SqVec2::angleTo);
		vec2.Func(_SC("distance"), &SqVec2::distance);
		vec2.Func(_SC("dot"), &SqVec2::dot);
		vec2.Func(_SC("cross"), &SqVec2::cross);
		rt.Bind(_SC("Vec2"), vec2);
	}
}

void FeVM::vm_init()
{
	vm_close();
	HSQUIRRELVM vm = sq_open( 1024 );
	sq_setprintfunc( vm, printFunc, printFunc );
	sq_pushroottable( vm );
	sq_setforeignptr( vm, this );
	register_libs( vm );
	sqstd_seterrorhandlers( vm );
	Sqrat::DefaultVM::Set( vm );
}

void FeVM::update_filters_binding( Sqrat::Table &fe )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	Sqrat::Array filters( vm );
	fe.Bind( _SC("filters"), filters );
	filters.Resize( 0 );

	FeDisplayInfo *di = m_feSettings->get_display( m_feSettings->get_current_display_index() );
	if ( !di ) return;

	for ( int i=0,n=di->get_filter_count(); i<n; i++ )
		filters.Append( di->get_filter( i ) );
}

void FeVM::update_to_new_list( int var, bool reset_display )
{
	if ( reset_display && !uses_new_transitions() && !navigation_busy() )
	{
		Sqrat::Table fe( Sqrat::RootTable().GetSlot( _SC("fe") ) );
		update_filters_binding( fe );
	}
	refresh_list( var, reset_display );
}

namespace
{
	bool nesting_compare( FeBaseTextureContainer *one, FeBaseTextureContainer *two )
	{
		if ( one->get_presentable_parent() != NULL && two->get_presentable_parent() == NULL )
			return true;

		if ( one->get_presentable_parent() == NULL && two->get_presentable_parent() == NULL )
			return false;

		if ( one->get_presentable_parent() != NULL && two->get_presentable_parent() != NULL )
			return ( one->get_presentable_parent()->get_nesting_level() > two->get_presentable_parent()->get_nesting_level() );

		return false;
	}
};

bool FeVM::reload_after_core_update()
{
	if ( !m_feSettings->core().reload_needed() ) return false;

	switch ( m_feSettings->get_present_state() )
	{
	case FeSettings::Intro_Showing:
		if ( !load_intro() ) post_command( FeInputMap::EventStartup );
		break;
	case FeSettings::ScreenSaver_Showing:
		load_screensaver();
		break;
	case FeSettings::Layout_Showing:
		if ( m_feSettings->displays_count() > 0 ) load_layout();
		else m_feSettings->activate_core_update();
		break;
	}
	return true;
}

bool FeVM::on_new_layout()
{
	m_feSettings->activate_core_update();
	std::string nv;
	if ( m_modules.error.empty() )
		nv = sq_slot_to_json( "fe.nv" );
	else
		read_file_content( m_feSettings->get_config_read_path( FE_SCRIPT_NV_FILE ), nv );
	m_feSettings->save_state();
	save_script_nv();
	save_layout_nv();
	std::set<std::pair<std::string, std::string>> attempted;
	for ( ;; )
	{
		m_modules = {};
		m_modules.initializing = true;
		const bool loaded = run_layout_scripts( nv );
		m_modules.initializing = false;
		if ( m_modules.error.empty() ) return loaded;

		const std::string error = m_modules.error;
		const bool should_fetch = !m_modules.missing.empty()
			&& attempted.emplace( m_modules.missing, m_modules.request.str() ).second;
		clear_layout();
		set_transforms();
		if ( should_fetch )
		{
			auto &core = m_feSettings->core();
			if ( !m_overlay->wait_for_core_update() ) return false;
			m_feSettings->activate_core_update();
			std::string path;
			if ( core.get_module( m_modules.missing, m_modules.request, m_modules.newest_major, path ) ) continue;

			core.start_update_check( m_modules.missing, m_modules.request );
			if ( !m_overlay->wait_for_core_update() ) return false;
			m_feSettings->activate_core_update();
			if ( core.get_module( m_modules.missing, m_modules.request, m_modules.newest_major, path ) ) continue;
		}
		FeLog() << error << std::endl;
		m_overlay->common_basic_dialog( error, { _( "Ok" ) }, 0, 0 );
		return false;
	}
}

bool FeVM::run_layout_scripts( const std::string &nv )
{
	using namespace Sqrat;

	// Loaded layout settings prior to starting the layout
	m_feSettings->load_layout_params();

	const FeLayoutInfo &layout_params
		= m_feSettings->get_current_config( FeSettings::Current );


	// Squirrel VM gets reinitialized on each layout
	//
	vm_init();

	FeSettings::FePresentState ps = m_feSettings->get_present_state();

	// Set fe-related constants
	//

	ConstTable()
		.Const( _SC("FeVersion"), FE_VERSION)
		.Const( _SC("FeVersionNum"), FE_VERSION_NUM)
		.Const( _SC("FeLogLevel"), fe_get_log_level_string() )
		.Const( _SC("ScreenWidth"), (int)m_mon[0].size.x )
		.Const( _SC("ScreenHeight"), (int)m_mon[0].size.y )
		.Const( _SC("ScreenRefreshRate"), static_cast<int>( m_refresh_rate + 0.5 ) )
		.Const( _SC("ScreenSaverActive"), ( ps == FeSettings::ScreenSaver_Showing ) )
		.Const( _SC("IntroActive"), ( ps == FeSettings::Intro_Showing ) )
		.Const( _SC("OS"), get_OS_string() )
		.Const( _SC("ShadersAvailable"), fe_shaders_available() )
		.Const( _SC("FeConfigDirectory"), m_feSettings->get_config_dir().c_str() )
		.Const( _SC("FeUserDirectory"), m_feSettings->get_user_dir().c_str() )
		.Const( _SC("Infinity"), std::numeric_limits<float>::infinity())
#ifdef DATA_PATH
		.Const( _SC("FeDataDirectory"), DATA_PATH )
#else
		.Const( _SC("FeDataDirectory"), "" )
#endif
		.Const( _SC("Language"), m_feSettings->get_info( FeSettings::Language ).c_str() )

		.Enum( _SC("Style"), Enumeration()
			.Const( _SC("Regular"), FeJustifyText::Regular )
			.Const( _SC("Bold"), FeJustifyText::Bold )
			.Const( _SC("Italic"), FeJustifyText::Italic )
			.Const( _SC("Underlined"), FeJustifyText::Underlined )
			.Const( _SC("StrikeThrough"), FeJustifyText::StrikeThrough )
			)
		.Enum( _SC("Justify"), Enumeration()
			.Const( _SC("None"), FeJustifyText::None )
			.Const( _SC("Word"), FeJustifyText::Word )
			.Const( _SC("Character"), FeJustifyText::Character )
			)
		.Enum( _SC("Align"), Enumeration()
			.Const( _SC("Left"), FeAlign::Left )
			.Const( _SC("Centre"), FeAlign::Centre )
			.Const( _SC("Right"), FeAlign::Right )
			.Const( _SC("Top"), FeAlign::Top )
			.Const( _SC("Bottom"), FeAlign::Bottom )
			.Const( _SC("TopLeft"), FeAlign::TopLeft )
			.Const( _SC("TopCentre"), FeAlign::TopCentre )
			.Const( _SC("TopRight"), FeAlign::TopRight )
			.Const( _SC("BottomLeft"), FeAlign::BottomLeft )
			.Const( _SC("BottomCentre"), FeAlign::BottomCentre )
			.Const( _SC("BottomRight"), FeAlign::BottomRight )
			.Const( _SC("MiddleLeft"), FeAlign::MiddleLeft )
			.Const( _SC("MiddleCentre"), FeAlign::MiddleCentre )
			.Const( _SC("MiddleRight"), FeAlign::MiddleRight )
			)
		.Enum( _SC("Case"), Enumeration()
			.Const( _SC("None"), FeTextPrimitive::None )
			.Const( _SC("Uppercase"), FeTextPrimitive::Uppercase )
			.Const( _SC("Lowercase"), FeTextPrimitive::Lowercase )
			.Const( _SC("Capitalize"), FeTextPrimitive::Capitalize )
			)
		.Enum( _SC("ListAlign"), Enumeration()
			.Const( _SC("Selection"), 0 )
			.Const( _SC("Top"), FeAlign::Top )
			.Const( _SC("Middle"), FeAlign::Centre )
			.Const( _SC("Bottom"), FeAlign::Bottom )
			)
		.Enum( _SC("RotateScreen"), Enumeration()
			.Const( _SC("None"), FeSettings::RotateNone )
			.Const( _SC("Right"), FeSettings::RotateRight )
			.Const( _SC("Flip"), FeSettings::RotateFlip )
			.Const( _SC("Left"), FeSettings::RotateLeft )
			)
		.Enum( _SC("FromTo"), Enumeration()
			.Const( _SC("NoValue"), FromToNoValue )
			.Const( _SC("ScreenSaver"), FromToScreenSaver )
			.Const( _SC("Frontend"), FromToFrontend )
			)
		.Enum( _SC("Shader"), Enumeration()
			.Const( _SC("VertexAndFragment"), FeShader::VertexAndFragment )
			.Const( _SC("Vertex"), FeShader::Vertex )
			.Const( _SC("Fragment"), FeShader::Fragment )
			.Const( _SC("Empty"), FeShader::Empty )
			)
		.Enum( _SC("Vid"), Enumeration()
			.Const( _SC("Default"), VF_Normal )
			.Const( _SC("ImagesOnly"), VF_DisableVideo )
			.Const( _SC("NoAudio"), VF_NoAudio )
			.Const( _SC("NoAutoStart"), VF_NoAutoStart )
			.Const( _SC("NoLoop"), VF_NoLoop )
			)
		.Enum( _SC("Art"), Enumeration()
			.Const( _SC("Default"), AF_Default )
			.Const( _SC("ImagesOnly"), AF_ImagesOnly )
			.Const( _SC("FullList"), AF_FullList )
			)
		.Enum( _SC("Overlay"), Enumeration()
			.Const( "Custom", 0 )
			.Const( "Exit", FeInputMap::Exit )
			.Const( "Displays", FeInputMap::DisplaysMenu )
			.Const( "Filters", FeInputMap::FiltersMenu )
			.Const( "Tags", FeInputMap::ToggleTags )
			.Const( "Favourite", FeInputMap::ToggleFavourite )
			)
		.Enum( _SC("PathTest"), Enumeration()
			.Const( "IsFileOrDirectory", IsFileOrDirectory )
			.Const( "IsFile", IsFile )
			.Const( "IsDirectory", IsDirectory )
			.Const( "IsRelativePath", IsRelativePath )
			.Const( "IsSupportedArchive", IsSupportedArchive )
			.Const( "IsSupportedMedia", IsSupportedMedia )
			)
		.Enum( _SC("BlendMode"), Enumeration()
			.Const( _SC("Alpha"), FeBlend::Alpha )
			.Const( _SC("Add"), FeBlend::Add )
			.Const( _SC("Subtract"), FeBlend::Subtract )
			.Const( _SC("Screen"), FeBlend::Screen )
			.Const( _SC("Multiply"), FeBlend::Multiply )
			.Const( _SC("Overlay"), FeBlend::Overlay )
			.Const( _SC("Premultiplied"), FeBlend::Premultiplied )
			.Const( _SC("IgnoreAlpha"), FeBlend::IgnoreAlpha )
			.Const( _SC("InvertAlpha"), FeBlend::InvertAlpha )
			.Const( _SC("InvertRGB"), FeBlend::InvertRGB )
			.Const( _SC("None"), FeBlend::None )
			)
		.Enum( _SC("Scale"), Enumeration()
			.Const( _SC("None"), FeBasePresentable::ScaleNone )
			.Const( _SC("Parent"), FeBasePresentable::ScaleParent )
			.Const( _SC("Self"), FeBasePresentable::ScaleSelf )
			.Const( _SC("Both"), FeBasePresentable::ScaleBoth )
			)
		.Enum( _SC("Anchor"), Enumeration()
			.Const( _SC("Left"), FeAlign::Left )
			.Const( _SC("Centre"), FeAlign::Centre )
			.Const( _SC("Right"), FeAlign::Right )
			.Const( _SC("Top"), FeAlign::Top )
			.Const( _SC("Bottom"), FeAlign::Bottom )
			.Const( _SC("TopLeft"), FeAlign::TopLeft )
			.Const( _SC("TopRight"), FeAlign::TopRight )
			.Const( _SC("BottomLeft"), FeAlign::BottomLeft )
			.Const( _SC("BottomRight"), FeAlign::BottomRight )
			)
		.Enum( _SC("Origin"), Enumeration()
			.Const( _SC("Left"), FeAlign::Left )
			.Const( _SC("Centre"), FeAlign::Centre )
			.Const( _SC("Right"), FeAlign::Right )
			.Const( _SC("Top"), FeAlign::Top )
			.Const( _SC("Bottom"), FeAlign::Bottom )
			.Const( _SC("TopLeft"), FeAlign::TopLeft )
			.Const( _SC("TopRight"), FeAlign::TopRight )
			.Const( _SC("BottomLeft"), FeAlign::BottomLeft )
			.Const( _SC("BottomRight"), FeAlign::BottomRight )
			)
		.Enum( _SC("Rotation"), Enumeration()
			.Const( _SC("XYZ"), FeBasePresentable::XYZ )
			.Const( _SC("XZY"), FeBasePresentable::XZY )
			.Const( _SC("YXZ"), FeBasePresentable::YXZ )
			.Const( _SC("YZX"), FeBasePresentable::YZX )
			.Const( _SC("ZXY"), FeBasePresentable::ZXY )
			.Const( _SC("ZYX"), FeBasePresentable::ZYX )
			)
		.Enum( _SC("Fit"), Enumeration()
			.Const( _SC("Fill"), FeImage::Fill )
			.Const( _SC("Contain"), FeImage::Contain )
			.Const( _SC("Cover"), FeImage::Cover )
			.Const( _SC("None"), FeImage::None )
			)
		.Enum( _SC("Selection"), Enumeration()
			.Const( _SC("Static"), FeListBox::Static )
			.Const( _SC("Moving"), FeListBox::Moving )
			.Const( _SC("Paged"), FeListBox::Paged )
			.Const( _SC("Bounded"), FeListBox::Bounded )
			)
		.Enum( _SC("Jump"), Enumeration()
			.Const( _SC("Start"), SqJumpFlags::JumpStart )
			.Const( _SC("End"), SqJumpFlags::JumpEnd )
			.Const( _SC("None"), SqJumpFlags::JumpNone )
			.Const( _SC("Both"), SqJumpFlags::JumpBoth )
			)
		.Enum( _SC("Status"), Enumeration()
			.Const( _SC("Stopped"), FePlaybackStatusStopped )
			.Const( _SC("Paused"), FePlaybackStatusPaused )
			.Const( _SC("Playing"), FePlaybackStatusPlaying )
			.Const( _SC("Ended"), FePlaybackStatusEnded )
			)
		.Enum( _SC("Type"), Enumeration()
			.Const( _SC("Image"), FePresentableTypeImage )
			.Const( _SC("Artwork"), FePresentableTypeArtwork )
			.Const( _SC("Surface"), FePresentableTypeSurface )
			.Const( _SC("Text"), FePresentableTypeText )
			.Const( _SC("Listbox"), FePresentableTypeListbox )
			.Const( _SC("Rectangle"), FePresentableTypeRectangle )
			.Const( _SC("Group"), FePresentableTypeGroup )
			)
		.Enum( _SC("Direction"), Enumeration()
			.Const( _SC("Normal"), FeDirection::Normal )
			.Const( _SC("Reverse"), FeDirection::Reverse )
			.Const( _SC("Alternate"), FeDirection::Alternate )
			.Const( _SC("AlternateReverse"), FeDirection::AlternateReverse )
			)
		;
	register_ease_enum();

	Enumeration info;
	int i=0;
	while ( FeRomInfo::indexStrings[i] != NULL )
	{
		info.Const( FeRomInfo::indexStrings[i], i );
		i++;
	}
	info.Const( "System", FeRomInfo::LAST_INDEX ); // special cases with same value
	info.Const( "NoSort", FeRomInfo::LAST_INDEX ); //

	info.Const( "Overview", FeRomInfo::LAST_INDEX+1 ); //
	info.Const( "IsPaused", FeRomInfo::LAST_INDEX+2 ); //
	info.Const( "SortValue", FeRomInfo::LAST_INDEX+3 ); //
	ConstTable().Enum( _SC("Info"), info);

	Enumeration transition;
	i=0;
	while ( transitionTypeMappings[i].name != NULL )
	{
		transition.Const( transitionTypeMappings[i].name, transitionTypeMappings[i].value );
		i++;
	}
	ConstTable().Enum( _SC("Transition"), transition );

	// All frontend functionality is in the "fe" table in Squirrel
	//
	Table fe;
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();

	//
	// Define classes for fe objects that get exposed to Squirrel
	//

#define ANIM_PROP( name, getter, setter ) \
		.Prop( FeAnimation::animated_property( name, getter, setter ), getter, setter )

	fe.Bind( _SC("Animation"),
		Class<FeAnimationObject, CopyOnly<FeAnimationObject> >()
		.Prop(_SC("to"), &FeAnimationObject::get_to, &FeAnimationObject::set_to )
		.Prop(_SC("duration"), &FeAnimationObject::get_duration, &FeAnimationObject::set_duration )
		.Prop(_SC("time"), &FeAnimationObject::get_time, &FeAnimationObject::set_time )
		.Prop(_SC("ease"), &FeAnimationObject::get_ease, &FeAnimationObject::set_ease )
		.Prop(_SC("mass"), &FeAnimationObject::get_mass, &FeAnimationObject::set_mass )
		.Prop(_SC("period"), &FeAnimationObject::get_period, &FeAnimationObject::set_period )
		.Prop(_SC("amplitude"), &FeAnimationObject::get_amplitude, &FeAnimationObject::set_amplitude )
		.Prop(_SC("strength"), &FeAnimationObject::get_strength, &FeAnimationObject::set_strength )
		.Prop(_SC("x1"), &FeAnimationObject::get_x1, &FeAnimationObject::set_x1 )
		.Prop(_SC("y1"), &FeAnimationObject::get_y1, &FeAnimationObject::set_y1 )
		.Prop(_SC("x2"), &FeAnimationObject::get_x2, &FeAnimationObject::set_x2 )
		.Prop(_SC("y2"), &FeAnimationObject::get_y2, &FeAnimationObject::set_y2 )
		.Prop(_SC("steps"), &FeAnimationObject::get_steps, &FeAnimationObject::set_steps )
		.Prop(_SC("jump"), &FeAnimationObject::get_jump, &FeAnimationObject::set_jump )
		.Prop(_SC("play_count"), &FeAnimationObject::get_play_count, &FeAnimationObject::set_play_count )
		.Prop(_SC("direction"), &FeAnimationObject::get_direction, &FeAnimationObject::set_direction )
		.Prop(_SC("running"), &FeAnimationObject::get_running )
	);

	// Base Presentable Object Class
	//
	fe.Bind( _SC("Presentable"),
		Class<FeBasePresentable, NoConstructor>()
		.Prop(_SC("visible"),
			&FeBasePresentable::get_visible, &FeBasePresentable::set_visible )
		ANIM_PROP( _SC("x"), &FeBasePresentable::get_x, &FeBasePresentable::set_x )
		ANIM_PROP( _SC("y"), &FeBasePresentable::get_y, &FeBasePresentable::set_y )
		ANIM_PROP( _SC("z"), &FeBasePresentable::get_z, &FeBasePresentable::set_z )
		ANIM_PROP( _SC("width"), &FeBasePresentable::get_width, &FeBasePresentable::set_width )
		ANIM_PROP( _SC("height"), &FeBasePresentable::get_height, &FeBasePresentable::set_height )
		ANIM_PROP( _SC("rotation"), &FeBasePresentable::getRotation, &FeBasePresentable::setRotation )
		ANIM_PROP( _SC("rotation_x"), &FeBasePresentable::get_rotation_x, &FeBasePresentable::set_rotation_x )
		ANIM_PROP( _SC("rotation_y"), &FeBasePresentable::get_rotation_y, &FeBasePresentable::set_rotation_y )
		ANIM_PROP( _SC("rotation_z"), &FeBasePresentable::get_rotation_z, &FeBasePresentable::set_rotation_z )
		.Prop(_SC("rotation_order"), &FeBasePresentable::get_rotation_order, &FeBasePresentable::set_rotation_order )
		.Prop(_SC("zbuffer"), &FeBasePresentable::get_zbuffer, &FeBasePresentable::set_zbuffer )
		ANIM_PROP( _SC("red"), &FeBasePresentable::get_r, &FeBasePresentable::set_r )
		ANIM_PROP( _SC("green"), &FeBasePresentable::get_g, &FeBasePresentable::set_g )
		ANIM_PROP( _SC("blue"), &FeBasePresentable::get_b, &FeBasePresentable::set_b )
		ANIM_PROP( _SC("alpha"), &FeBasePresentable::get_a, &FeBasePresentable::set_a )
		.Prop(_SC("index_offset"), &FeBasePresentable::getIndexOffset, &FeBasePresentable::setIndexOffset )
		.Prop(_SC("filter_offset"), &FeBasePresentable::getFilterOffset, &FeBasePresentable::setFilterOffset )
		.Prop(_SC("shader"), &FeBasePresentable::script_get_shader, &FeBasePresentable::script_set_shader )
		.Prop(_SC("zorder"), &FeBasePresentable::get_zorder, &FeBasePresentable::set_zorder )
		.Prop(_SC("magic"), &FeBasePresentable::get_magic )
		.Prop(_SC("type"), &FeBasePresentable::get_type )
		.GlobalProp(_SC("group"), &FeBasePresentable::script_get_group, &FeBasePresentable::script_set_group )
		.GlobalProp(_SC("stencil"), &FeBasePresentable::script_get_stencil, &FeBasePresentable::script_set_stencil )
		.Prop(_SC("stencil_invert"), &FeBasePresentable::get_stencil_invert, &FeBasePresentable::set_stencil_invert )
		.Func(_SC("detach"), &FeBasePresentable::detach )
		.Overload<void (FeBasePresentable::*)(int, int, int)>(_SC("set_rgb"), &FeBasePresentable::set_rgb)
		.Overload<void (FeBasePresentable::*)(int, int, int, int)>(_SC("set_rgb"), &FeBasePresentable::set_rgb)
		.Overload<void (FeBasePresentable::*)(float, float)>(_SC("set_pos"), &FeBasePresentable::set_pos)
		.Overload<void (FeBasePresentable::*)(float, float, float, float)>(_SC("set_pos"), &FeBasePresentable::set_pos)
		.SquirrelFunc(_SC("move"), &FeAnimation::script_move)
	);

	fe.Bind( _SC("Image"),
		DerivedClass<FeImage, FeBasePresentable, NoConstructor>()
		.Prop( _SC("grid"), &FeImage::get_grid_view )
		ANIM_PROP( _SC("width"), &FeImage::get_width, &FeImage::set_width )
		ANIM_PROP( _SC("height"), &FeImage::get_height, &FeImage::set_height )
		.Prop(_SC("auto_width"), &FeImage::get_auto_width, &FeImage::set_auto_width )
		.Prop(_SC("auto_height"), &FeImage::get_auto_height, &FeImage::set_auto_height )
		ANIM_PROP( _SC("origin_x"), &FeImage::get_origin_x, &FeImage::set_origin_x )
		ANIM_PROP( _SC("origin_y"), &FeImage::get_origin_y, &FeImage::set_origin_y )
		.Prop(_SC("transform_origin"), &FeImage::get_transform_origin_type, &FeImage::set_transform_origin_type )
		ANIM_PROP( _SC("transform_origin_x"), &FeImage::get_transform_origin_x, &FeImage::set_transform_origin_x )
		ANIM_PROP( _SC("transform_origin_y"), &FeImage::get_transform_origin_y, &FeImage::set_transform_origin_y )
		.Prop(_SC("crop"), &FeImage::get_crop, &FeImage::set_crop )
		.Prop(_SC("fit"), &FeImage::get_fit, &FeImage::set_fit )
		.Prop(_SC("fit_anchor"), &FeImage::get_fit_anchor_type, &FeImage::set_fit_anchor_type )
		ANIM_PROP( _SC("fit_anchor_x"), &FeImage::get_fit_anchor_x, &FeImage::set_fit_anchor_x )
		ANIM_PROP( _SC("fit_anchor_y"), &FeImage::get_fit_anchor_y, &FeImage::set_fit_anchor_y )
		.Prop(_SC("fit_x"), &FeImage::get_fit_x )
		.Prop(_SC("fit_y"), &FeImage::get_fit_y )
		.Prop(_SC("fit_width"), &FeImage::get_fit_width )
		.Prop(_SC("fit_height"), &FeImage::get_fit_height )
		.Prop(_SC("anchor"), &FeImage::get_anchor_type, &FeImage::set_anchor_type )
		// "origin" deprecated as of 3.0.5, use the rotation_origin property instead
		.Prop(_SC("origin"), &FeImage::get_rotation_origin_type, &FeImage::set_rotation_origin_type )
		.Prop(_SC("rotation_origin"), &FeImage::get_rotation_origin_type, &FeImage::set_rotation_origin_type )
		ANIM_PROP( _SC("anchor_x"), &FeImage::get_anchor_x, &FeImage::set_anchor_x )
		ANIM_PROP( _SC("anchor_y"), &FeImage::get_anchor_y, &FeImage::set_anchor_y )
		ANIM_PROP( _SC("anchor_z"), &FeImage::get_anchor_z, &FeImage::set_anchor_z )
		ANIM_PROP( _SC("rotation_origin_x"), &FeImage::get_rotation_origin_x, &FeImage::set_rotation_origin_x )
		ANIM_PROP( _SC("rotation_origin_y"), &FeImage::get_rotation_origin_y, &FeImage::set_rotation_origin_y )
		ANIM_PROP( _SC("rotation_origin_z"), &FeImage::get_rotation_origin_z, &FeImage::set_rotation_origin_z )
		ANIM_PROP( _SC("skew_x"), &FeImage::get_skew_x, &FeImage::set_skew_x )
		ANIM_PROP( _SC("skew_y"), &FeImage::get_skew_y, &FeImage::set_skew_y )
		ANIM_PROP( _SC("pinch_x"), &FeImage::get_pinch_x, &FeImage::set_pinch_x )
		ANIM_PROP( _SC("pinch_y"), &FeImage::get_pinch_y, &FeImage::set_pinch_y )
		.Prop(_SC("texture_width"), &FeImage::get_texture_width )
		.Prop(_SC("texture_height"), &FeImage::get_texture_height )
		.Prop(_SC("loaded"), &FeImage::get_loaded )
		ANIM_PROP( _SC("subimg_x"), &FeImage::get_subimg_x, &FeImage::set_subimg_x )
		ANIM_PROP( _SC("subimg_y"), &FeImage::get_subimg_y, &FeImage::set_subimg_y )
		ANIM_PROP( _SC("subimg_width"), &FeImage::get_subimg_width, &FeImage::set_subimg_width )
		ANIM_PROP( _SC("subimg_height"), &FeImage::get_subimg_height, &FeImage::set_subimg_height )
		ANIM_PROP( _SC("force_aspect_ratio"), &FeImage::get_force_aspect_ratio, &FeImage::set_force_aspect_ratio )
		.Prop(_SC("sample_aspect_ratio"), &FeImage::get_sample_aspect_ratio )
		// "movie_enabled" deprecated as of version 1.3, use the video_flags property instead:
		.Prop(_SC("movie_enabled"), &FeImage::getMovieEnabled, &FeImage::setMovieEnabled )
		.Prop(_SC("video_flags"), &FeImage::getVideoFlags, &FeImage::setVideoFlags )
		.Prop(_SC("video_playing"), &FeImage::getVideoPlaying, &FeImage::setVideoPlaying )
		.Prop(_SC("video_duration"), &FeImage::getVideoDuration )
		.Prop(_SC("video_time"), &FeImage::getVideoTime )
		.Prop(_SC("preserve_aspect_ratio"), &FeImage::get_preserve_aspect_ratio, &FeImage::set_preserve_aspect_ratio )
		.Prop(_SC("file_name"), &FeImage::getFileName, &FeImage::setFileName )
		.Prop(_SC("trigger"), &FeImage::getTrigger, &FeImage::setTrigger )
		.Prop(_SC("smooth"), &FeImage::get_smooth, &FeImage::set_smooth )
		.Prop(_SC("blend_mode"), &FeImage::get_blend_mode, &FeImage::set_blend_mode )
		.Prop(_SC("mipmap"), &FeImage::get_mipmap, &FeImage::set_mipmap )
		.Prop(_SC("msaa"), &FeImage::get_msaa, &FeImage::set_msaa )
		.Prop(_SC("aniso"), &FeImage::get_aniso, &FeImage::set_aniso )
		ANIM_PROP( _SC("volume"), &FeImage::get_volume, &FeImage::set_volume )
		ANIM_PROP( _SC("pan"), &FeImage::get_pan, &FeImage::set_pan )
		.Prop(_SC("vu"), &FeImage::get_vu_mono )
		.Prop(_SC("vu_left"), &FeImage::get_vu_left )
		.Prop(_SC("vu_right"), &FeImage::get_vu_right )
		.Prop(_SC("sample"), &FeImage::get_sample )
		.Prop(_SC("sample_left"), &FeImage::get_sample_left )
		.Prop(_SC("sample_right"), &FeImage::get_sample_right )
		.Prop(_SC("fft"), &FeImage::get_fft_array_mono )
		.Prop(_SC("fft_left"), &FeImage::get_fft_array_left )
		.Prop(_SC("fft_right"), &FeImage::get_fft_array_right )
		.Prop(_SC("fft_bands"), &FeImage::get_fft_bands, &FeImage::set_fft_bands )
		.Prop(_SC("padding"), static_cast<float (FeImage::*)() const>( nullptr ), &FeImage::set_padding_all )
		ANIM_PROP( _SC("padding_left"), &FeImage::get_padding_left, &FeImage::set_padding_left )
		ANIM_PROP( _SC("padding_right"), &FeImage::get_padding_right, &FeImage::set_padding_right )
		ANIM_PROP( _SC("padding_top"), &FeImage::get_padding_top, &FeImage::set_padding_top )
		ANIM_PROP( _SC("padding_bottom"), &FeImage::get_padding_bottom, &FeImage::set_padding_bottom )
		.Prop(_SC("border"), static_cast<int (FeImage::*)() const>( nullptr ), &FeImage::set_border_all )
		ANIM_PROP( _SC("border_left"), &FeImage::get_border_left, &FeImage::set_border_left )
		ANIM_PROP( _SC("border_right"), &FeImage::get_border_right, &FeImage::set_border_right )
		ANIM_PROP( _SC("border_top"), &FeImage::get_border_top, &FeImage::set_border_top )
		ANIM_PROP( _SC("border_bottom"), &FeImage::get_border_bottom, &FeImage::set_border_bottom )
		ANIM_PROP( _SC("border_scale"), &FeImage::get_border_scale, &FeImage::set_border_scale )
		.Prop(_SC("mask"), &FeImage::get_mask, &FeImage::set_mask )
		.Prop(_SC("letterbox"), &FeImage::get_letterbox, &FeImage::set_letterbox )
		.Prop(_SC("scale_style"), &FeImage::get_scale_style, &FeImage::set_scale_style )
		.Prop(_SC("mask_padding"), static_cast<float (FeImage::*)() const>( nullptr ), &FeImage::set_mask_padding_all )
		ANIM_PROP( _SC("mask_padding_left"), &FeImage::get_mask_padding_left, &FeImage::set_mask_padding_left )
		ANIM_PROP( _SC("mask_padding_right"), &FeImage::get_mask_padding_right, &FeImage::set_mask_padding_right )
		ANIM_PROP( _SC("mask_padding_top"), &FeImage::get_mask_padding_top, &FeImage::set_mask_padding_top )
		ANIM_PROP( _SC("mask_padding_bottom"), &FeImage::get_mask_padding_bottom, &FeImage::set_mask_padding_bottom )
		.Prop(_SC("mask_border"), static_cast<int (FeImage::*)() const>( nullptr ), &FeImage::set_mask_border_all )
		ANIM_PROP( _SC("mask_border_left"), &FeImage::get_mask_border_left, &FeImage::set_mask_border_left )
		ANIM_PROP( _SC("mask_border_right"), &FeImage::get_mask_border_right, &FeImage::set_mask_border_right )
		ANIM_PROP( _SC("mask_border_top"), &FeImage::get_mask_border_top, &FeImage::set_mask_border_top )
		ANIM_PROP( _SC("mask_border_bottom"), &FeImage::get_mask_border_bottom, &FeImage::set_mask_border_bottom )
		ANIM_PROP( _SC("mask_border_scale"), &FeImage::get_mask_border_scale, &FeImage::set_mask_border_scale )
		.Overload<void (FeImage::*)(float, float)>(_SC("set_anchor"), &FeImage::set_anchor )
		.Overload<void (FeImage::*)(float, float, float)>(_SC("set_anchor"), &FeImage::set_anchor )
		.Func(_SC("set_fit_anchor"), &FeImage::set_fit_anchor )
		.Func(_SC("set_transform_origin"), &FeImage::set_transform_origin )
		// "set_origin" function deprecated as of 3.0.5, use the set_rotation_origin function instead
		.Overload<void (FeImage::*)(float, float)>(_SC("set_origin"), &FeImage::set_rotation_origin )
		.Overload<void (FeImage::*)(float, float, float)>(_SC("set_origin"), &FeImage::set_rotation_origin )
		.Overload<void (FeImage::*)(float, float)>(_SC("set_rotation_origin"), &FeImage::set_rotation_origin )
		.Overload<void (FeImage::*)(float, float, float)>(_SC("set_rotation_origin"), &FeImage::set_rotation_origin )
		.Func(_SC("set_border"), &FeImage::set_border )
		.Func(_SC("set_padding"), &FeImage::set_padding )
		.Func(_SC("set_mask_border"), &FeImage::set_mask_border )
		.Func(_SC("set_mask_padding"), &FeImage::set_mask_padding )
		.Func(_SC("swap"), &FeImage::transition_swap )
		.Func(_SC("rawset_index_offset"), &FeImage::rawset_index_offset )
		.Func(_SC("rawset_filter_offset"), &FeImage::rawset_filter_offset )
		.Func(_SC("fix_masked_image"), &FeImage::fix_masked_image )
		.Overload<void (FeImage::*)(float, float, float, float)>(_SC("set_pos"), &FeImage::set_pos)

		//
		// Surface-specific functionality:
		//
		.Overload<FeImage * (FeImage::*)(const char *, float, float, float, float)>(_SC("add_image"), &FeImage::add_image)
		.Overload<FeImage * (FeImage::*)(const char *, float, float)>(_SC("add_image"), &FeImage::add_image)
		.Overload<FeImage * (FeImage::*)(const char *)>(_SC("add_image"), &FeImage::add_image)
		.Overload<FeImage * (FeImage::*)(const char *, float, float, float, float)>(_SC("add_artwork"), &FeImage::add_artwork)
		.Overload<FeImage * (FeImage::*)(const char *, float, float)>(_SC("add_artwork"), &FeImage::add_artwork)
		.Overload<FeImage * (FeImage::*)(const char *)>(_SC("add_artwork"), &FeImage::add_artwork)
		.Prop( _SC("clear"), &FeImage::get_clear, &FeImage::set_clear )
		.Prop( _SC("repeat"), &FeImage::get_repeat, &FeImage::set_repeat )
		.Prop( _SC("redraw"), &FeImage::get_redraw, &FeImage::set_redraw )
		.Func( _SC("add_clone"), &FeImage::add_clone )
		.Func( _SC("add_text"), &FeImage::add_text )
		.Func( _SC("add_listbox"), &FeImage::add_listbox )
		.Func( _SC("add_rectangle"), &FeImage::add_rectangle )
		.Func( _SC("add_model_3d"), &FeImage::add_model_3d )
		.Overload<FeImage * (FeImage::*)(float, float, float, float, int, int)>(_SC("add_surface"), &FeImage::add_surface)
		.Overload<FeImage * (FeImage::*)(float, float, float, float)>(_SC("add_surface"), &FeImage::add_surface)
		.Overload<FeImage * (FeImage::*)(float, float)>(_SC("add_surface"), &FeImage::add_surface)
		.Overload<FeGroup * (FeImage::*)()>(_SC("add_group"), &FeImage::add_group)
		.Overload<FeGroup * (FeImage::*)(float, float)>(_SC("add_group"), &FeImage::add_group)
		.Overload<FeGroup * (FeImage::*)(float, float, float, float)>(_SC("add_group"), &FeImage::add_group)
	);

	fe.Bind( _SC("Group"), DerivedClass<FeGroup, FeBasePresentable, NoConstructor>()
		.Prop(_SC("grid"), &FeGroup::get_grid_view)
		.Prop(_SC("items"), &FeGroup::get_items)
		.GlobalFunc(_SC("add_item"), &FeGroup::script_add_item)
		.Func(_SC("remove_item"), &FeGroup::remove_item)
		.Func(_SC("detach_item"), &FeGroup::detach_item)
		.Prop(_SC("anchor"), &FeGroup::get_anchor_type, &FeGroup::set_anchor_type)
		ANIM_PROP(_SC("anchor_x"), &FeGroup::get_anchor_x, &FeGroup::set_anchor_x)
		ANIM_PROP(_SC("anchor_y"), &FeGroup::get_anchor_y, &FeGroup::set_anchor_y)
		ANIM_PROP(_SC("anchor_z"), &FeGroup::get_anchor_z, &FeGroup::set_anchor_z)
		.Prop(_SC("rotation_origin"), &FeGroup::get_rotation_origin_type, &FeGroup::set_rotation_origin_type)
		ANIM_PROP(_SC("rotation_origin_x"), &FeGroup::get_rotation_origin_x, &FeGroup::set_rotation_origin_x)
		ANIM_PROP(_SC("rotation_origin_y"), &FeGroup::get_rotation_origin_y, &FeGroup::set_rotation_origin_y)
		ANIM_PROP(_SC("rotation_origin_z"), &FeGroup::get_rotation_origin_z, &FeGroup::set_rotation_origin_z)
		.Prop(_SC("transform_origin"), &FeGroup::get_transform_origin_type, &FeGroup::set_transform_origin_type)
		ANIM_PROP(_SC("transform_origin_x"), &FeGroup::get_transform_origin_x, &FeGroup::set_transform_origin_x)
		ANIM_PROP(_SC("transform_origin_y"), &FeGroup::get_transform_origin_y, &FeGroup::set_transform_origin_y)
		.Overload<void (FeGroup::*)(float, float)>(_SC("set_anchor"), &FeGroup::set_anchor)
		.Overload<void (FeGroup::*)(float, float, float)>(_SC("set_anchor"), &FeGroup::set_anchor)
		.Overload<void (FeGroup::*)(float, float)>(_SC("set_rotation_origin"), &FeGroup::set_rotation_origin)
		.Overload<void (FeGroup::*)(float, float, float)>(_SC("set_rotation_origin"), &FeGroup::set_rotation_origin)
		.Func(_SC("set_transform_origin"), &FeGroup::set_transform_origin)
		.Overload<FeGroup * (FeGroup::*)()>(_SC("add_group"), &FeGroup::add_group)
		.Overload<FeGroup * (FeGroup::*)(float, float)>(_SC("add_group"), &FeGroup::add_group)
		.Overload<FeGroup * (FeGroup::*)(float, float, float, float)>(_SC("add_group"), &FeGroup::add_group)
		.Overload<FeImage * (FeGroup::*)(const char *)>(_SC("add_image"), &FeGroup::add_image)
		.Overload<FeImage * (FeGroup::*)(const char *, float, float)>(_SC("add_image"), &FeGroup::add_image)
		.Overload<FeImage * (FeGroup::*)(const char *, float, float, float, float)>(_SC("add_image"), &FeGroup::add_image)
		.Overload<FeImage * (FeGroup::*)(const char *)>(_SC("add_artwork"), &FeGroup::add_artwork)
		.Overload<FeImage * (FeGroup::*)(const char *, float, float)>(_SC("add_artwork"), &FeGroup::add_artwork)
		.Overload<FeImage * (FeGroup::*)(const char *, float, float, float, float)>(_SC("add_artwork"), &FeGroup::add_artwork)
		.Overload<FeText * (FeGroup::*)(const char *, float, float, float, float)>(_SC("add_text"), &FeGroup::add_text)
		.Overload<FeListBox * (FeGroup::*)(float, float, float, float)>(_SC("add_listbox"), &FeGroup::add_listbox)
		.Overload<FeRectangle * (FeGroup::*)(float, float, float, float)>(_SC("add_rectangle"), &FeGroup::add_rectangle)
		.Overload<FeModel3D * (FeGroup::*)(const char *)>(_SC("add_model_3d"), &FeGroup::add_model_3d)
		.Overload<Sqrat::Object (FeGroup::*)(FeBasePresentable *)>(_SC("add_clone"), &FeGroup::script_add_clone)
		.Overload<FeImage * (FeGroup::*)(float, float)>(_SC("add_surface"), &FeGroup::add_surface)
		.Overload<FeImage * (FeGroup::*)(float, float, float, float)>(_SC("add_surface"), &FeGroup::add_surface)
		.Overload<FeImage * (FeGroup::*)(float, float, float, float, int, int)>(_SC("add_surface"), &FeGroup::add_surface)
	);

	fe.Bind( _SC("Model3DObject"),
		Class<FeModel3DObject, NoConstructor>()
		.Prop(_SC("visible"), &FeModel3DObject::get_visible, &FeModel3DObject::set_visible )
		.Func(_SC("set_rgb"), &FeModel3DObject::set_rgb )
	);

	fe.Bind( _SC("Model3D"),
		DerivedClass<FeModel3D, FeBasePresentable, NoConstructor>()
		.Prop(_SC("anchor_x"), &FeModel3D::get_anchor_x, &FeModel3D::set_anchor_x )
		.Prop(_SC("anchor_y"), &FeModel3D::get_anchor_y, &FeModel3D::set_anchor_y )
		.Prop(_SC("anchor_z"), &FeModel3D::get_anchor_z, &FeModel3D::set_anchor_z )
		.Prop(_SC("depth"), &FeModel3D::get_depth, &FeModel3D::set_depth )
		.Prop(_SC("occlusion"), &FeModel3D::get_occlusion, &FeModel3D::set_occlusion )
		.Prop(_SC("file_name"), &FeModel3D::get_file_name )
		.Overload<void (FeModel3D::*)(float, float)>(_SC("set_anchor"), &FeModel3D::set_anchor )
		.Overload<void (FeModel3D::*)(float, float, float)>(_SC("set_anchor"), &FeModel3D::set_anchor )
		.Func(_SC("object"), &FeModel3D::object )
		.Func(_SC("get_material_artwork"), &FeModel3D::get_material_artwork )
		.Func(_SC("add_material_artwork"), &FeModel3D::add_material_artwork )
		.Func(_SC("add_material_image"), &FeModel3D::add_material_image )
		.Func(_SC("clear_material_texture"), &FeModel3D::clear_material_texture )
	);

	fe.Bind( _SC("MaterialArtwork"),
		Class<FeModel3DMaterialArtwork, NoConstructor>()
		.Prop(_SC("material_name"), &FeModel3DMaterialArtwork::get_material_name )
		.Prop(_SC("index_offset"), &FeModel3DMaterialArtwork::get_index_offset, &FeModel3DMaterialArtwork::set_index_offset )
		.Prop(_SC("filter_offset"), &FeModel3DMaterialArtwork::get_filter_offset, &FeModel3DMaterialArtwork::set_filter_offset )
		.Prop(_SC("movie_enabled"), &FeModel3DMaterialArtwork::get_movie_enabled, &FeModel3DMaterialArtwork::set_movie_enabled )
		.Prop(_SC("video_flags"), &FeModel3DMaterialArtwork::get_video_flags, &FeModel3DMaterialArtwork::set_video_flags )
		.Prop(_SC("video_playing"), &FeModel3DMaterialArtwork::get_video_playing, &FeModel3DMaterialArtwork::set_video_playing )
		.Prop(_SC("video_duration"), &FeModel3DMaterialArtwork::get_video_duration )
		.Prop(_SC("video_time"), &FeModel3DMaterialArtwork::get_video_time )
		.Prop(_SC("preserve_aspect_ratio"), &FeModel3DMaterialArtwork::get_preserve_aspect_ratio, &FeModel3DMaterialArtwork::set_preserve_aspect_ratio )
		.Prop(_SC("file_name"), &FeModel3DMaterialArtwork::get_file_name, &FeModel3DMaterialArtwork::set_file_name )
		.Prop(_SC("trigger"), &FeModel3DMaterialArtwork::get_trigger, &FeModel3DMaterialArtwork::set_trigger )
		.Prop(_SC("volume"), &FeModel3DMaterialArtwork::get_volume, &FeModel3DMaterialArtwork::set_volume )
		.Prop(_SC("pan"), &FeModel3DMaterialArtwork::get_pan, &FeModel3DMaterialArtwork::set_pan )
		.Prop(_SC("smooth"), &FeModel3DMaterialArtwork::get_smooth, &FeModel3DMaterialArtwork::set_smooth )
		.Prop(_SC("mipmap"), &FeModel3DMaterialArtwork::get_mipmap, &FeModel3DMaterialArtwork::set_mipmap )
		.Prop(_SC("repeat"), &FeModel3DMaterialArtwork::get_repeat, &FeModel3DMaterialArtwork::set_repeat )
		.Prop(_SC("sample_aspect_ratio"), &FeModel3DMaterialArtwork::get_sample_aspect_ratio )
		.Prop(_SC("shader"), &FeModel3DMaterialArtwork::get_shader, &FeModel3DMaterialArtwork::set_shader )
		.Func(_SC("rawset_index_offset"), &FeModel3DMaterialArtwork::rawset_index_offset )
		.Func(_SC("rawset_filter_offset"), &FeModel3DMaterialArtwork::rawset_filter_offset )
		.Func(_SC("set_artwork"), &FeModel3DMaterialArtwork::set_artwork )
		.Func(_SC("set_file"), &FeModel3DMaterialArtwork::set_file )
		.Func(_SC("clear"), &FeModel3DMaterialArtwork::clear )
	);

	fe.Bind( _SC("Text"),
		DerivedClass<FeText, FeBasePresentable, NoConstructor>()
		.Prop(_SC("msg"), &FeText::get_string, &FeText::set_string )
		.Prop(_SC("msg_wrapped"), &FeText::get_string_wrapped )
		.Prop(_SC("transform_origin"), &FeText::get_transform_origin_type, &FeText::set_transform_origin_type )
		ANIM_PROP( _SC("transform_origin_x"), &FeText::get_transform_origin_x, &FeText::set_transform_origin_x )
		ANIM_PROP( _SC("transform_origin_y"), &FeText::get_transform_origin_y, &FeText::set_transform_origin_y )
		.Prop(_SC("anchor"), &FeText::get_anchor_type, &FeText::set_anchor_type )
		.Prop(_SC("rotation_origin"), &FeText::get_rotation_origin_type, &FeText::set_rotation_origin_type )
		ANIM_PROP( _SC("anchor_x"), &FeText::get_anchor_x, &FeText::set_anchor_x )
		ANIM_PROP( _SC("anchor_y"), &FeText::get_anchor_y, &FeText::set_anchor_y )
		ANIM_PROP( _SC("rotation_origin_x"), &FeText::get_rotation_origin_x, &FeText::set_rotation_origin_x )
		ANIM_PROP( _SC("rotation_origin_y"), &FeText::get_rotation_origin_y, &FeText::set_rotation_origin_y )
		ANIM_PROP( _SC("bg_red"), &FeText::get_bg_red, &FeText::set_bg_red )
		ANIM_PROP( _SC("bg_green"), &FeText::get_bg_green, &FeText::set_bg_green )
		ANIM_PROP( _SC("bg_blue"), &FeText::get_bg_blue, &FeText::set_bg_blue )
		ANIM_PROP( _SC("bg_alpha"), &FeText::get_bg_alpha, &FeText::set_bg_alpha )
		ANIM_PROP( _SC("bg_outline_red"), &FeText::get_bg_outline_red, &FeText::set_bg_outline_red )
		ANIM_PROP( _SC("bg_outline_green"), &FeText::get_bg_outline_green, &FeText::set_bg_outline_green )
		ANIM_PROP( _SC("bg_outline_blue"), &FeText::get_bg_outline_blue, &FeText::set_bg_outline_blue )
		ANIM_PROP( _SC("bg_outline_alpha"), &FeText::get_bg_outline_alpha, &FeText::set_bg_outline_alpha )
		ANIM_PROP( _SC("outline_red"), &FeText::get_outline_red, &FeText::set_outline_red )
		ANIM_PROP( _SC("outline_green"), &FeText::get_outline_green, &FeText::set_outline_green )
		ANIM_PROP( _SC("outline_blue"), &FeText::get_outline_blue, &FeText::set_outline_blue )
		ANIM_PROP( _SC("outline_alpha"), &FeText::get_outline_alpha, &FeText::set_outline_alpha )
		// "charsize" deprecated, use the char_size property instead
		.Prop(_SC("charsize"), &FeText::get_charsize, &FeText::set_charsize )
		.Prop(_SC("char_size"), &FeText::get_charsize, &FeText::set_charsize )
		.Prop(_SC("scale_style"), &FeText::get_scale_style, &FeText::set_scale_style )
		.Prop(_SC("glyph_size"), &FeText::get_glyph_size )
		ANIM_PROP( _SC("char_spacing"), &FeText::get_spacing, &FeText::set_spacing )
		ANIM_PROP( _SC("line_spacing"), &FeText::get_line_spacing, &FeText::set_line_spacing )
		.Prop(_SC("line_height"), &FeText::get_line_height )
		.Prop(_SC("style"), &FeText::get_style, &FeText::set_style )
		.Prop(_SC("justify"), &FeText::get_justify, &FeText::set_justify )
		.Prop(_SC("align"), &FeText::get_align, &FeText::set_align )
		.Prop(_SC("case"), &FeText::get_case, &FeText::set_case )
		.Prop(_SC("word_wrap"), &FeText::get_word_wrap, &FeText::set_word_wrap )
		.Prop(_SC("first_line_hint"), &FeText::get_first_line_hint, &FeText::set_first_line_hint )
		.Prop(_SC("lines"), &FeText::get_lines )
		.Prop(_SC("lines_total"), &FeText::get_lines_total )
		.Prop(_SC("msg_width"), &FeText::get_actual_width )
		.Prop(_SC("msg_height"), &FeText::get_actual_height )
		.Prop(_SC("font"), &FeText::get_font, &FeText::set_font )
		// "nomargin" deprecated, use the margin property instead
		.Prop(_SC("nomargin"), &FeText::get_no_margin, &FeText::set_no_margin )
		ANIM_PROP( _SC("margin"), &FeText::get_margin, &FeText::set_margin )
		ANIM_PROP( _SC("outline"), &FeText::get_outline, &FeText::set_outline )
		ANIM_PROP( _SC("bg_outline"), &FeText::get_bg_outline, &FeText::set_bg_outline )
		.Func(_SC("set_transform_origin"), &FeText::set_transform_origin )
		.Func(_SC("set_anchor"), &FeText::set_anchor )
		.Func(_SC("set_rotation_origin"), &FeText::set_rotation_origin )
		.Func(_SC("get_cursor_pos"), &FeText::get_cursor_pos )
		.Overload<void (FeText::*)(int, int, int)>(_SC("set_bg_rgb"), &FeText::set_bg_rgb)
		.Overload<void (FeText::*)(int, int, int, int)>(_SC("set_bg_rgb"), &FeText::set_bg_rgb)
		.Overload<void (FeText::*)(int, int, int)>(_SC("set_bg_outline_rgb"), &FeText::set_bg_outline_rgb)
		.Overload<void (FeText::*)(int, int, int, int)>(_SC("set_bg_outline_rgb"), &FeText::set_bg_outline_rgb)
		.Overload<void (FeText::*)(int, int, int)>(_SC("set_outline_rgb"), &FeText::set_outline_rgb)
		.Overload<void (FeText::*)(int, int, int, int)>(_SC("set_outline_rgb"), &FeText::set_outline_rgb)
	);

	fe.Bind( _SC("ListBox"),
		DerivedClass<FeListBox, FeBasePresentable, NoConstructor>()
		.Prop(_SC("transform_origin"), &FeListBox::get_transform_origin_type, &FeListBox::set_transform_origin_type )
		ANIM_PROP( _SC("transform_origin_x"), &FeListBox::get_transform_origin_x, &FeListBox::set_transform_origin_x )
		ANIM_PROP( _SC("transform_origin_y"), &FeListBox::get_transform_origin_y, &FeListBox::set_transform_origin_y )
		.Prop(_SC("anchor"), &FeListBox::get_anchor_type, &FeListBox::set_anchor_type )
		.Prop(_SC("rotation_origin"), &FeListBox::get_rotation_origin_type, &FeListBox::set_rotation_origin_type )
		ANIM_PROP( _SC("anchor_x"), &FeListBox::get_anchor_x, &FeListBox::set_anchor_x )
		ANIM_PROP( _SC("anchor_y"), &FeListBox::get_anchor_y, &FeListBox::set_anchor_y )
		ANIM_PROP( _SC("rotation_origin_x"), &FeListBox::get_rotation_origin_x, &FeListBox::set_rotation_origin_x )
		ANIM_PROP( _SC("rotation_origin_y"), &FeListBox::get_rotation_origin_y, &FeListBox::set_rotation_origin_y )
		ANIM_PROP( _SC("bg_red"), &FeListBox::get_bg_red, &FeListBox::set_bg_red )
		ANIM_PROP( _SC("bg_green"), &FeListBox::get_bg_green, &FeListBox::set_bg_green )
		ANIM_PROP( _SC("bg_blue"), &FeListBox::get_bg_blue, &FeListBox::set_bg_blue )
		ANIM_PROP( _SC("bg_alpha"), &FeListBox::get_bg_alpha, &FeListBox::set_bg_alpha )
		ANIM_PROP( _SC("sel_red"), &FeListBox::get_sel_red, &FeListBox::set_sel_red )
		ANIM_PROP( _SC("sel_green"), &FeListBox::get_sel_green, &FeListBox::set_sel_green )
		ANIM_PROP( _SC("sel_blue"), &FeListBox::get_sel_blue, &FeListBox::set_sel_blue )
		ANIM_PROP( _SC("sel_alpha"), &FeListBox::get_sel_alpha, &FeListBox::set_sel_alpha )
		ANIM_PROP( _SC("selbg_red"), &FeListBox::get_sel_bg_red, &FeListBox::set_sel_bg_red ) // Deprectaed 3.2.3+, use sel_bg_red
		ANIM_PROP( _SC("selbg_green"), &FeListBox::get_sel_bg_green, &FeListBox::set_sel_bg_green ) // Deprectaed 3.2.3+, use sel_bg_green
		ANIM_PROP( _SC("selbg_blue"), &FeListBox::get_sel_bg_blue, &FeListBox::set_sel_bg_blue ) // Deprectaed 3.2.3+, use sel_bg_blue
		ANIM_PROP( _SC("selbg_alpha"), &FeListBox::get_sel_bg_alpha, &FeListBox::set_sel_bg_alpha ) // Deprectaed 3.2.3+, use sel_bg_alpha
		ANIM_PROP( _SC("sel_bg_red"), &FeListBox::get_sel_bg_red, &FeListBox::set_sel_bg_red )
		ANIM_PROP( _SC("sel_bg_green"), &FeListBox::get_sel_bg_green, &FeListBox::set_sel_bg_green )
		ANIM_PROP( _SC("sel_bg_blue"), &FeListBox::get_sel_bg_blue, &FeListBox::set_sel_bg_blue )
		ANIM_PROP( _SC("sel_bg_alpha"), &FeListBox::get_sel_bg_alpha, &FeListBox::set_sel_bg_alpha )
		ANIM_PROP( _SC("outline"), &FeListBox::get_outline, &FeListBox::set_outline )
		ANIM_PROP( _SC("outline_red"), &FeListBox::get_outline_red, &FeListBox::set_outline_red )
		ANIM_PROP( _SC("outline_green"), &FeListBox::get_outline_green, &FeListBox::set_outline_green )
		ANIM_PROP( _SC("outline_blue"), &FeListBox::get_outline_blue, &FeListBox::set_outline_blue )
		ANIM_PROP( _SC("outline_alpha"), &FeListBox::get_outline_alpha, &FeListBox::set_outline_alpha )
		ANIM_PROP( _SC("sel_outline"), &FeListBox::get_sel_outline, &FeListBox::set_sel_outline )
		ANIM_PROP( _SC("sel_outline_red"), &FeListBox::get_sel_outline_red, &FeListBox::set_sel_outline_red )
		ANIM_PROP( _SC("sel_outline_green"), &FeListBox::get_sel_outline_green, &FeListBox::set_sel_outline_green )
		ANIM_PROP( _SC("sel_outline_blue"), &FeListBox::get_sel_outline_blue, &FeListBox::set_sel_outline_blue )
		ANIM_PROP( _SC("sel_outline_alpha"), &FeListBox::get_sel_outline_alpha, &FeListBox::set_sel_outline_alpha )
		.Prop(_SC("rows"), &FeListBox::get_rows, &FeListBox::set_rows )
		.Prop(_SC("list_align"), &FeListBox::get_list_align, &FeListBox::set_list_align )
		.Prop(_SC("list_size"), &FeListBox::get_list_size )
		// "charsize" deprecated, use the char_size property instead
		.Prop(_SC("charsize"), &FeListBox::get_charsize, &FeListBox::set_charsize )
		.Prop(_SC("char_size"), &FeListBox::get_charsize, &FeListBox::set_charsize )
		.Prop(_SC("glyph_size"), &FeListBox::get_glyph_size )
		ANIM_PROP( _SC("char_spacing"), &FeListBox::get_spacing, &FeListBox::set_spacing )
		.Prop(_SC("style"), &FeListBox::get_style, &FeListBox::set_style )
		.Prop(_SC("justify"), &FeListBox::get_justify, &FeListBox::set_justify )
		.Prop(_SC("align"), &FeListBox::get_align, &FeListBox::set_align )
		.Prop(_SC("case"), &FeListBox::get_case, &FeListBox::set_case )
		.Prop(_SC("sel_style"), &FeListBox::getSelStyle, &FeListBox::setSelStyle )
		.Prop(_SC("sel_mode"), &FeListBox::get_selection_mode, &FeListBox::set_selection_mode )
		.Prop(_SC("sel_margin"), &FeListBox::get_selection_margin, &FeListBox::set_selection_margin )
		.Prop(_SC("sel_row"), &FeListBox::get_selected_row, &FeListBox::set_selected_row )
		.Prop(_SC("sel_y"), &FeListBox::get_sel_y )
		.Prop(_SC("row_height"), &FeListBox::get_row_height )
		.Prop(_SC("font"), &FeListBox::get_font, &FeListBox::set_font )
		// "nomargin" deprecated, use the margin property instead
		.Prop(_SC("nomargin"), &FeListBox::get_no_margin, &FeListBox::set_no_margin )
		ANIM_PROP( _SC("margin"), &FeListBox::get_margin, &FeListBox::set_margin )
		.Prop(_SC("format_string"), &FeListBox::get_format_string, &FeListBox::set_format_string )
		.Func(_SC("set_transform_origin"), &FeListBox::set_transform_origin )
		.Func(_SC("set_anchor"), &FeListBox::set_anchor )
		.Func(_SC("set_rotation_origin"), &FeListBox::set_rotation_origin )
		.Overload<void (FeListBox::*)(int, int, int)>(_SC("set_bg_rgb"), &FeListBox::set_bg_rgb)
		.Overload<void (FeListBox::*)(int, int, int, int)>(_SC("set_bg_rgb"), &FeListBox::set_bg_rgb)
		.Overload<void (FeListBox::*)(int, int, int)>(_SC("set_sel_rgb"), &FeListBox::set_sel_rgb)
		.Overload<void (FeListBox::*)(int, int, int, int)>(_SC("set_sel_rgb"), &FeListBox::set_sel_rgb)
		.Overload<void (FeListBox::*)(int, int, int)>(_SC("set_selbg_rgb"), &FeListBox::set_sel_bg_rgb) // Deprecated 3.2.3+, use set_sel_bg_rgb
		.Overload<void (FeListBox::*)(int, int, int, int)>(_SC("set_selbg_rgb"), &FeListBox::set_sel_bg_rgb) // Deprecated 3.2.3+, use set_sel_bg_rgb
		.Overload<void (FeListBox::*)(int, int, int)>(_SC("set_sel_bg_rgb"), &FeListBox::set_sel_bg_rgb)
		.Overload<void (FeListBox::*)(int, int, int, int)>(_SC("set_sel_bg_rgb"), &FeListBox::set_sel_bg_rgb)
		.Overload<void (FeListBox::*)(int, int, int)>(_SC("set_outline_rgb"), &FeListBox::set_outline_rgb)
		.Overload<void (FeListBox::*)(int, int, int, int)>(_SC("set_outline_rgb"), &FeListBox::set_outline_rgb)
		.Overload<void (FeListBox::*)(int, int, int)>(_SC("set_sel_outline_rgb"), &FeListBox::set_sel_outline_rgb)
		.Overload<void (FeListBox::*)(int, int, int, int)>(_SC("set_sel_outline_rgb"), &FeListBox::set_sel_outline_rgb)
	);

	fe.Bind( _SC("Rectangle"), DerivedClass<FeRectangle, FeBasePresentable, NoConstructor>()
		.Prop(_SC("scale_style"), &FeRectangle::get_scale_style, &FeRectangle::set_scale_style )
		ANIM_PROP( _SC("origin_x"), &FeRectangle::get_origin_x, &FeRectangle::set_origin_x )
		ANIM_PROP( _SC("origin_y"), &FeRectangle::get_origin_y, &FeRectangle::set_origin_y )
		.Prop(_SC("transform_origin"), &FeRectangle::get_transform_origin_type, &FeRectangle::set_transform_origin_type )
		ANIM_PROP( _SC("transform_origin_x"), &FeRectangle::get_transform_origin_x, &FeRectangle::set_transform_origin_x )
		ANIM_PROP( _SC("transform_origin_y"), &FeRectangle::get_transform_origin_y, &FeRectangle::set_transform_origin_y )
		.Prop(_SC("anchor"), &FeRectangle::get_anchor_type, &FeRectangle::set_anchor_type )
		// "origin" deprecated as of 3.0.5, use the rotation_origin property instead
		.Prop(_SC("origin"), &FeRectangle::get_rotation_origin_type, &FeRectangle::set_rotation_origin_type )
		.Prop(_SC("rotation_origin"), &FeRectangle::get_rotation_origin_type, &FeRectangle::set_rotation_origin_type )
		ANIM_PROP( _SC("anchor_x"), &FeRectangle::get_anchor_x, &FeRectangle::set_anchor_x )
		ANIM_PROP( _SC("anchor_y"), &FeRectangle::get_anchor_y, &FeRectangle::set_anchor_y )
		ANIM_PROP( _SC("rotation_origin_x"), &FeRectangle::get_rotation_origin_x, &FeRectangle::set_rotation_origin_x )
		ANIM_PROP( _SC("rotation_origin_y"), &FeRectangle::get_rotation_origin_y, &FeRectangle::set_rotation_origin_y )
		ANIM_PROP( _SC("outline"), &FeRectangle::get_outline, &FeRectangle::set_outline )
		ANIM_PROP( _SC("outline_red"), &FeRectangle::get_outline_red, &FeRectangle::set_outline_red )
		ANIM_PROP( _SC("outline_green"), &FeRectangle::get_outline_green, &FeRectangle::set_outline_green )
		ANIM_PROP( _SC("outline_blue"), &FeRectangle::get_outline_blue, &FeRectangle::set_outline_blue )
		ANIM_PROP( _SC("outline_alpha"), &FeRectangle::get_outline_alpha, &FeRectangle::set_outline_alpha )
		.Prop(_SC("corner_points"), &FeRectangle::get_corner_point_count, &FeRectangle::set_corner_point_count )
		ANIM_PROP( _SC("corner_radius_x"), &FeRectangle::get_corner_radius_x, &FeRectangle::set_corner_radius_x )
		ANIM_PROP( _SC("corner_radius_y"), &FeRectangle::get_corner_radius_y, &FeRectangle::set_corner_radius_y )
		ANIM_PROP( _SC("corner_radius"), &FeRectangle::get_corner_radius, &FeRectangle::set_corner_radius )
		.Overload<void (FeRectangle::*)(float, float)>(_SC("set_corner_radius"), &FeRectangle::set_corner_radius)
		ANIM_PROP( _SC("corner_ratio_x"), &FeRectangle::get_corner_ratio_x, &FeRectangle::set_corner_ratio_x )
		ANIM_PROP( _SC("corner_ratio_y"), &FeRectangle::get_corner_ratio_y, &FeRectangle::set_corner_ratio_y )
		ANIM_PROP( _SC("corner_ratio"), &FeRectangle::get_corner_ratio, &FeRectangle::set_corner_ratio )
		.Overload<void (FeRectangle::*)(float, float)>(_SC("set_corner_ratio"), &FeRectangle::set_corner_ratio)
		.Prop(_SC("blend_mode"), &FeRectangle::get_blend_mode, &FeRectangle::set_blend_mode )
		.Overload<void (FeRectangle::*)(int, int, int)>(_SC("set_outline_rgb"), &FeRectangle::set_outline_rgb)
		.Overload<void (FeRectangle::*)(int, int, int, int)>(_SC("set_outline_rgb"), &FeRectangle::set_outline_rgb)
		.Func(_SC("set_transform_origin"), &FeRectangle::set_transform_origin )
		.Func(_SC("set_anchor"), &FeRectangle::set_anchor )
		// "set_origin" function deprecated as of 3.0.5, use the set_rotation_origin function instead
		.Func(_SC("set_origin"), &FeRectangle::set_rotation_origin )
		.Func(_SC("set_rotation_origin"), &FeRectangle::set_rotation_origin )

	);

#undef ANIM_PROP

	fe.Bind( _SC("LayoutGlobals"), Class <FePresent, NoConstructor>()
		.Prop( _SC("version"), &FePresent::get_layout_version, &FePresent::set_layout_version )
		.Prop( _SC("width"), &FePresent::get_layout_width, &FePresent::set_layout_width )
		.Prop( _SC("height"), &FePresent::get_layout_height, &FePresent::set_layout_height )
		.Prop( _SC("font"), &FePresent::get_layout_font_name, &FePresent::set_layout_font_name )
		// orient property deprecated as of 1.3.2, use "base_rotation" instead
		.Prop( _SC("orient"), &FePresent::get_base_rotation, &FePresent::set_base_rotation )
		.Prop( _SC("base_rotation"), &FePresent::get_base_rotation, &FePresent::set_base_rotation )
		.Prop( _SC("toggle_rotation"), &FePresent::get_toggle_rotation, &FePresent::set_toggle_rotation )
		.Prop( _SC("page_size"), &FePresent::get_page_size, &FePresent::set_page_size )
		.Prop( _SC("perspective_fov"), &FePresent::get_perspective_fov, &FePresent::set_perspective_fov )
		.Prop( _SC("perspective_near"), &FePresent::get_perspective_near, &FePresent::set_perspective_near )
		.Prop( _SC("perspective_far"), &FePresent::get_perspective_far, &FePresent::set_perspective_far )
		.Prop( _SC("perspective_default_z"), &FePresent::get_perspective_default_z, &FePresent::set_perspective_default_z )
		.Prop(_SC("preserve_aspect_ratio"), &FePresent::get_preserve_aspect_ratio, &FePresent::set_preserve_aspect_ratio )
		.Prop(_SC("crop"), &FePresent::get_layout_crop, &FePresent::set_layout_crop )
		.Prop(_SC("time"), &FePresent::get_layout_ms )
		.Prop(_SC("frame_time"), &FePresent::get_layout_frame_time )
		.Prop(_SC("mouse_pointer"), &FePresent::get_mouse_pointer, &FePresent::set_mouse_pointer )
		.Func(_SC("redraw"), &FePresent::redraw )
	);

	fe.Bind( _SC("Scene3DGlobals"), Class <FePresent, NoConstructor>()
		.Prop( _SC("ambient_light"), &FePresent::get_3d_ambient_light, &FePresent::set_3d_ambient_light )
		.Prop( _SC("light"), &FePresent::get_3d_light, &FePresent::set_3d_light )
		.Prop( _SC("light_radius"), &FePresent::get_3d_light_radius, &FePresent::set_3d_light_radius )
		.Prop( _SC("cubemap"), &FePresent::get_3d_cubemap_filename, &FePresent::set_3d_cubemap_filename )
	);

	// Create a slot for fe.layout.nv data
	Sqrat::Table layoutGlobals( fe.GetSlot( _SC("LayoutGlobals") ) );
	layoutGlobals.SetValue( _SC("nv"), Table() );

	fe.Bind( _SC("CurrentList"), Class <FePresent, NoConstructor>()
		.Prop( _SC("name"), &FePresent::get_display_name )
		.Prop( _SC("display_index"), &FePresent::get_display_index )
		.Prop( _SC("index"), &FePresent::get_selection_index, &FePresent::set_selection_index )
		.Prop( _SC("filter_index"), &FePresent::get_filter_index, &FePresent::set_filter_index )
		.Prop( _SC("search_rule"), &FePresent::get_search_rule, &FePresent::set_search_rule )
		.Prop( _SC("size"), &FePresent::get_current_filter_size )
		.Prop( _SC("clones_list"), &FePresent::get_clones_list_showing )
		.Prop( _SC("tags"), &FePresent::get_tags_available )

		// The following are deprecated as of version 1.5 in favour of using the fe.filters array:
		.Prop( _SC("filter"), &FePresent::get_filter_name )	// deprecated as of 1.5
		.Prop( _SC("sort_by"), &FePresent::get_sort_by )		// deprecated as of 1.5
		.Prop( _SC("reverse_order"), &FePresent::get_reverse_order ) // deprecated as of 1.5
		.Prop( _SC("list_limit"), &FePresent::get_list_limit ) // deprecated as of 1.5
	);

	fe.Bind( _SC("Overlay"), Class <FeVM, NoConstructor>()
		.Prop( _SC("is_up"), &FeVM::overlay_is_on )
		.Prop( _SC("list_index"), &FeVM::overlay_get_list_index )
		.Prop( _SC("list_size"), &FeVM::overlay_get_list_size )
		.Overload<void (FeVM::*)(FeText *, FeListBox *)>(_SC("set_custom_controls"), &FeVM::overlay_set_custom_controls)
		.Overload<void (FeVM::*)(FeText *)>(_SC("set_custom_controls"), &FeVM::overlay_set_custom_controls)
		.Overload<void (FeVM::*)()>(_SC("set_custom_controls"), &FeVM::overlay_set_custom_controls)
//		.Func( _SC("set_custom_controls"), &FeVM::overlay_set_custom_controls)
		.Func( _SC("clear_custom_controls"), &FeVM::overlay_clear_custom_controls)
		.Overload<int (FeVM::*)(Array, const char *, int, int)>(_SC("list_dialog"), &FeVM::list_dialog)
		.Overload<int (FeVM::*)(Array, const char *, int)>(_SC("list_dialog"), &FeVM::list_dialog)
		.Overload<int (FeVM::*)(Array, const char *)>(_SC("list_dialog"), &FeVM::list_dialog)
		.Overload<int (FeVM::*)(Array)>(_SC("list_dialog"), &FeVM::list_dialog)
		.Func( _SC("edit_dialog"), &FeVM::edit_dialog )
		.Overload<bool (FeVM::*)(const char *, const char *)>( _SC("splash_message"), &FeVM::splash_message )
		.Overload<bool (FeVM::*)(const char *)>( _SC("splash_message"), &FeVM::splash_message )
	);

	fe.Bind( _SC("Sound"), Class <FeSound, NoConstructor>()
		.Prop( _SC("file_name"), &FeSound::get_file_name, &FeSound::set_file_name )
		.Prop( _SC("playing"), &FeSound::get_playing, &FeSound::set_playing )
		.Prop( _SC("rewind"), &FeSound::get_rewind, &FeSound::set_rewind )
		.Prop( _SC("status"), &FeSound::get_status )
		.Prop( _SC("status_msg"), &FeSound::get_status_msg )
		.Prop( _SC("loop"), &FeSound::get_loop, &FeSound::set_loop )
		.Prop( _SC("pitch"), &FeSound::get_pitch, &FeSound::set_pitch )
		.Prop( _SC("x"), &FeSound::get_x, &FeSound::set_x )
		.Prop( _SC("y"), &FeSound::get_y, &FeSound::set_y )
		.Prop( _SC("z"), &FeSound::get_z, &FeSound::set_z )
		.Prop( _SC("duration"), &FeSound::get_duration )
		.Prop( _SC("time"), &FeSound::get_time )
		.Prop( _SC("volume"), &FeSound::get_volume, &FeSound::set_volume )
		.Prop( _SC("pan"), &FeSound::get_pan, &FeSound::set_pan )
	);

	fe.Bind( _SC("Music"), Class <FeMusic, NoConstructor>()
		.Prop( _SC("file_name"), &FeMusic::get_file_name, &FeMusic::set_file_name )
		.Prop( _SC("playing"), &FeMusic::get_playing, &FeMusic::set_playing )
		.Prop( _SC("rewind"), &FeMusic::get_rewind, &FeMusic::set_rewind )
		.Prop( _SC("status"), &FeMusic::get_status )
		.Prop( _SC("status_msg"), &FeMusic::get_status_msg )
		.Prop( _SC("loop"), &FeMusic::get_loop, &FeMusic::set_loop )
		.Prop( _SC("pitch"), &FeMusic::get_pitch, &FeMusic::set_pitch )
		.Prop( _SC("x"), &FeMusic::get_x, &FeMusic::set_x )
		.Prop( _SC("y"), &FeMusic::get_y, &FeMusic::set_y )
		.Prop( _SC("z"), &FeMusic::get_z, &FeMusic::set_z )
		.Prop( _SC("duration"), &FeMusic::get_duration )
		.Prop( _SC("time"), &FeMusic::get_time, &FeMusic::set_time )
		.Prop( _SC("volume"), &FeMusic::get_volume, &FeMusic::set_volume )
		.Prop( _SC("pan"), &FeMusic::get_pan, &FeMusic::set_pan )
		.Prop( _SC("vu"), &FeMusic::get_vu_mono )
		.Prop( _SC("vu_left"), &FeMusic::get_vu_left )
		.Prop( _SC("vu_right"), &FeMusic::get_vu_right )
		.Prop( _SC("sample"), &FeMusic::get_sample )
		.Prop( _SC("sample_left"), &FeMusic::get_sample_left )
		.Prop( _SC("sample_right"), &FeMusic::get_sample_right )
		.Prop( _SC("fft"), &FeMusic::get_fft_array_mono )
		.Prop( _SC("fft_left"), &FeMusic::get_fft_array_left )
		.Prop( _SC("fft_right"), &FeMusic::get_fft_array_right )
		.Prop( _SC("fft_bands"), &FeMusic::get_fft_bands, &FeMusic::set_fft_bands )
		.Func( _SC("get_metadata"), &FeMusic::get_metadata )
	);

	fe.Bind( _SC("Shader"), Class <FeShader, NoConstructor>()
		.Prop( _SC("type"), &FeShader::get_type )
		.Overload<void (FeShader::*)(const char *, float)>(_SC("set_param"), &FeShader::set_param)
		.Overload<void (FeShader::*)(const char *, float, float)>(_SC("set_param"), &FeShader::set_param)
		.Overload<void (FeShader::*)(const char *, float, float, float)>(_SC("set_param"), &FeShader::set_param)
		.Overload<void (FeShader::*)(const char *, float, float, float, float)>(_SC("set_param"), &FeShader::set_param)
		.Overload<void (FeShader::*)(const char *)>( _SC("set_texture_param"), &FeShader::set_texture_param )
		.Overload<void (FeShader::*)(const char *, FeImage *)>( _SC("set_texture_param"), &FeShader::set_texture_param )
	);

	fe.Bind( _SC("Display"), Class <FeDisplayInfo, NoConstructor>()
		.Prop( _SC("name"), &FeDisplayInfo::get_name )
		.Prop( _SC("layout"), &FeDisplayInfo::get_layout )
		.Prop( _SC("romlist"), &FeDisplayInfo::get_romlist_name )
		.Prop( _SC("in_cycle"), &FeDisplayInfo::show_in_cycle )
		.Prop( _SC("in_menu"), &FeDisplayInfo::show_in_menu )
		.GlobalProp( _SC("size"), &FeVM::cb_get_display_size )
	);

	fe.Bind( _SC("Filter"), Class <FeFilter, NoConstructor>()
		.Prop( _SC("name"), &FeFilter::get_name )
		.Prop( _SC("index"), &FeFilter::get_rom_index )
		.Prop( _SC("size"), &FeFilter::get_size )
		.Prop( _SC("sort_by"), &FeFilter::get_sort_by )
		.Prop( _SC("reverse_order"), &FeFilter::get_reverse_order )
		.Prop( _SC("list_limit"), &FeFilter::get_list_limit )
	);

	fe.Bind( _SC("PresentableParent"), Class <FePresentableParent, NoConstructor>()
		.Prop( _SC("grid"), &FePresentableParent::get_grid_view )
		.Overload<FeGroup * (FePresentableParent::*)()>(_SC("add_group"), &FePresentableParent::add_group)
		.Overload<FeGroup * (FePresentableParent::*)(float, float)>(_SC("add_group"), &FePresentableParent::add_group)
		.Overload<FeGroup * (FePresentableParent::*)(float, float, float, float)>(_SC("add_group"), &FePresentableParent::add_group)
		.Overload<FeImage * (FePresentableParent::*)(const char *, float, float, float, float)>(_SC("add_image"), &FePresentableParent::add_image)
		.Overload<FeImage * (FePresentableParent::*)(const char *, float, float)>(_SC("add_image"), &FePresentableParent::add_image)
		.Overload<FeImage * (FePresentableParent::*)(const char *)>(_SC("add_image"), &FePresentableParent::add_image)
		.Overload<FeImage * (FePresentableParent::*)(const char *, float, float, float, float)>(_SC("add_artwork"), &FePresentableParent::add_artwork)
		.Overload<FeImage * (FePresentableParent::*)(const char *, float, float)>(_SC("add_artwork"), &FePresentableParent::add_artwork)
		.Overload<FeImage * (FePresentableParent::*)(const char *)>(_SC("add_artwork"), &FePresentableParent::add_artwork)
		.Func( _SC("add_model_3d"), &FePresentableParent::add_model_3d )
		.Func( _SC("add_clone"), &FePresentableParent::script_add_clone )
		.Func( _SC("add_text"), &FePresentableParent::add_text )
		.Func( _SC("add_listbox"), &FePresentableParent::add_listbox )
		.Func( _SC("add_rectangle"), &FePresentableParent::add_rectangle )
		.Overload<FeImage * (FePresentableParent::*)(float, float, float, float, int, int)>(_SC("add_surface"), &FePresentableParent::add_surface)
		.Overload<FeImage * (FePresentableParent::*)(float, float, float, float)>(_SC("add_surface"), &FePresentableParent::add_surface)
		.Overload<FeImage * (FePresentableParent::*)(float, float)>(_SC("add_surface"), &FePresentableParent::add_surface)
	);

	fe.Bind( _SC("Monitor"),
		DerivedClass<FeMonitor, FePresentableParent, NoConstructor>()
		.Prop( _SC("num"), &FeMonitor::get_num )
		.Prop( _SC("width"), &FeMonitor::get_width )
		.Prop( _SC("height"), &FeMonitor::get_height )
	);

	fe.Bind( _SC("Grid"), Class<FeGridView, CopyOnly<FeGridView> >()
		.SquirrelFunc( _SC("constructor"), script_grid_constructor )
		.SquirrelFunc( _SC("set_size"), script_grid_set_size )
		.GlobalProp( _SC("uniform"), &FeGridView::get_uniform, &FeGridView::set_uniform )
		.GlobalProp( _SC("centered"), &FeGridView::get_centered, &FeGridView::set_centered )
		.GlobalProp( _SC("pixel_snap"), &FeGridView::get_pixel_snap, &FeGridView::set_pixel_snap )
		.Prop( _SC("left"), &FeGridView::get_left )
		.Prop( _SC("top"), &FeGridView::get_top )
		.Prop( _SC("right"), &FeGridView::get_right )
		.Prop( _SC("bottom"), &FeGridView::get_bottom )
		.Prop( _SC("width"), &FeGridView::get_width )
		.Prop( _SC("height"), &FeGridView::get_height )
	);

	fe.Bind( _SC("Cache"), Class <FeResourceCache, NoConstructor>()
		.Prop( _SC("size"), &FeResourceCache::size )
		.Prop( _SC("max_size"), &FeResourceCache::limit )
		.Prop( _SC("bg_load"), &FeResourceCache::get_background_loading, &FeResourceCache::set_background_loading )
		.Func( _SC("add_image"), &FeResourceCache::add_image )
	);

	fe.Bind( _SC("ImageCache"), Class <FeImageLoader, NoConstructor>()
		.Prop( _SC("max_size"), &FeImageLoader::cache_max )
		.Prop( _SC("size"), &FeImageLoader::cache_size )
		.Prop( _SC("count"), &FeImageLoader::cache_count )
		.Func( _SC("add_image"), &FeImageLoader::cache_image )
		.Func( _SC("name_at"), &FeImageLoader::cache_get_name_at )
		.Func( _SC("size_at"), &FeImageLoader::cache_get_size_at )
		.Prop( _SC("bg_load"), &FeImageLoader::get_background_loading, &FeImageLoader::set_background_loading )
	);

	Sqrat::Class<SqratArrayWrapper> SqratWrapperClass( vm, _SC("SqratWrapperClass") );
	SqratWrapperClass.Func( _SC("_get"), &SqratArrayWrapper::_get );
	SqratWrapperClass.Func( _SC("_nexti"), &SqratArrayWrapper::_nexti );
	SqratWrapperClass.Func( _SC("len"), &SqratArrayWrapper::len );
	fe.Bind( _SC("SqratArrayWrapper"), SqratWrapperClass );

	//
	// Define functions that get exposed to Squirrel
	//
	fe.Overload<FeImage* (*)(const char *, float, float, float, float)>(_SC("add_image"), &FeVM::cb_add_image);
	fe.Overload<FeImage* (*)(const char *, float, float)>(_SC("add_image"), &FeVM::cb_add_image);
	fe.Overload<FeImage* (*)(const char *)>(_SC("add_image"), &FeVM::cb_add_image);

	fe.Overload<FeImage* (*)(const char *, float, float, float, float)>(_SC("add_artwork"), &FeVM::cb_add_artwork);
	fe.Overload<FeImage* (*)(const char *, float, float)>(_SC("add_artwork"), &FeVM::cb_add_artwork);
	fe.Overload<FeImage* (*)(const char *)>(_SC("add_artwork"), &FeVM::cb_add_artwork);
	fe.Func<FeModel3D* (*)(const char *)>(_SC("add_model_3d"), &FeVM::cb_add_model_3d);

	fe.Func( _SC("add_clone"), &FeVM::cb_add_clone_presentable );

	fe.Overload<FeText* (*)(const char *, float, float, float, float)>(_SC("add_text"), &FeVM::cb_add_text);
	fe.Func<FeListBox* (*)(float, float, float, float)>(_SC("add_listbox"), &FeVM::cb_add_listbox);
	fe.Func<FeRectangle* (*)(float, float, float, float)>(_SC("add_rectangle"), &FeVM::cb_add_rectangle);
	fe.Overload<FeImage* (*)(float, float, float, float, int, int)>(_SC("add_surface"), &FeVM::cb_add_surface);
	fe.Overload<FeImage* (*)(float, float, float, float)>(_SC("add_surface"), &FeVM::cb_add_surface);
	fe.Overload<FeImage* (*)(float, float)>(_SC("add_surface"), &FeVM::cb_add_surface);
	fe.Overload<FeGroup* (*)()>(_SC("add_group"), &FeVM::cb_add_group);
	fe.Overload<FeGroup* (*)(float, float)>(_SC("add_group"), &FeVM::cb_add_group);
	fe.Overload<FeGroup* (*)(float, float, float, float)>(_SC("add_group"), &FeVM::cb_add_group);
	for ( HSQOBJECT table : { fe.GetObject(), ClassType<FeGroup>::ClassObject(vm),
		ClassType<FeImage>::ClassObject(vm), ClassType<FePresentableParent>::ClassObject(vm) } )
		for ( const char *name : { "add_group", "add_image", "add_artwork", "add_clone",
			"add_text", "add_listbox", "add_rectangle", "add_surface", "add_model_3d", "add_item" } )
		{
			sq_pushobject( vm, table );
			sq_pushstring( vm, name, -1 );
			sq_pushstring( vm, name, -1 );
			if ( SQ_SUCCEEDED( sq_get( vm, -3 ) ) )
			{
				sq_newclosure( vm, script_presentable_factory, 1 );
				sq_newslot( vm, -3, SQFalse );
				sq_pop( vm, 1 );
			}
			else sq_pop( vm, 2 );
		}
	fe.Overload<FeSound* (*)(const char *, bool)>(_SC("add_sound"), &FeVM::cb_add_sound);
	fe.Overload<FeSound* (*)(const char *)>(_SC("add_sound"), &FeVM::cb_add_sound);
	fe.Overload<FeMusic* (*)(const char *)>(_SC("add_music"), &FeVM::cb_add_music);
	fe.Overload<FeShader* (*)(int, const char *, const char *)>(_SC("add_shader"), &FeVM::cb_add_shader);
	fe.Overload<FeShader* (*)(int, const char *)>(_SC("add_shader"), &FeVM::cb_add_shader);
	fe.Overload<FeShader* (*)(int)>(_SC("add_shader"), &FeVM::cb_add_shader);
	fe.Overload<FeShader* (*)(int, const char *, const char *)>(_SC("compile_shader"), &FeVM::cb_compile_shader);
	fe.Overload<FeShader* (*)(int, const char *)>(_SC("compile_shader"), &FeVM::cb_compile_shader);
	fe.Overload<FeShader* (*)(int)>(_SC("compile_shader"), &FeVM::cb_compile_shader);
	fe.Overload<void (*)(const char *)>(_SC("add_ticks_callback"), &FeVM::cb_add_ticks_callback);
	fe.Overload<void (*)(Object, const char *)>(_SC("add_ticks_callback"), &FeVM::cb_add_ticks_callback);
	fe.Overload<void (*)(const char *)>(_SC("add_transition_callback"), &FeVM::cb_add_transition_callback);
	fe.Overload<void (*)(Object, const char *)>(_SC("add_transition_callback"), &FeVM::cb_add_transition_callback);
	fe.Overload<void (*)(const char *)>(_SC("add_signal_handler"), &FeVM::cb_add_signal_handler);
	fe.Overload<void (*)(Object, const char *)>(_SC("add_signal_handler"), &FeVM::cb_add_signal_handler);
	fe.Overload<void (*)(const char *)>(_SC("remove_signal_handler"), &FeVM::cb_remove_signal_handler);
	fe.Overload<void (*)(Object, const char *)>(_SC("remove_signal_handler"), &FeVM::cb_remove_signal_handler);
	fe.Func<bool (*)(const char *)>(_SC("get_input_state"), &FeVM::cb_get_input_state);
	fe.Func<float (*)(const char *)>(_SC("get_input_pos"), &FeVM::cb_get_input_pos);
	fe.Func<bool (*)(const char *)>(_SC("do_nut"), &FeVM::do_nut);
	fe.SquirrelFunc( _SC("load_module"), &FeVM::load_module );
	fe.Func<void (*)(const char *)>(_SC("log"), &FeVM::print_to_console);
#ifdef USE_LIBCURL
	fe.Func<bool (*)(const char *, const char *)>(_SC("get_url"), &FeVM::get_url);
#endif
	// deprecated in 3.2.0, use `get_game_info` now
	fe.Overload<const char* (*)(int)>(_SC("game_info"), &FeVM::cb_get_game_info);
	fe.Overload<const char* (*)(int, int)>(_SC("game_info"), &FeVM::cb_get_game_info);
	fe.Overload<const char* (*)(int, int, int)>(_SC("game_info"), &FeVM::cb_get_game_info);
	// ---
	fe.Overload<const char* (*)(int)>(_SC("get_game_info"), &FeVM::cb_get_game_info);
	fe.Overload<const char* (*)(int, int)>(_SC("get_game_info"), &FeVM::cb_get_game_info);
	fe.Overload<const char* (*)(int, int, int)>(_SC("get_game_info"), &FeVM::cb_get_game_info);
	fe.Overload<bool (*)(int, const char *)>(_SC("set_game_info"), &FeVM::cb_set_game_info);
	fe.Overload<bool (*)(int, const char *, int)>(_SC("set_game_info"), &FeVM::cb_set_game_info);
	fe.Overload<bool (*)(int, const char *, int, int)>(_SC("set_game_info"), &FeVM::cb_set_game_info);
	fe.Overload<const char* (*)(const char *, int, int, int)>(_SC("get_art"), &FeVM::cb_get_art);
	fe.Overload<const char* (*)(const char *, int, int)>(_SC("get_art"), &FeVM::cb_get_art);
	fe.Overload<const char* (*)(const char *, int)>(_SC("get_art"), &FeVM::cb_get_art);
	fe.Overload<const char* (*)(const char *)>(_SC("get_art"), &FeVM::cb_get_art);
	fe.Overload<bool (*)(const char *, const char *, Object, const char *)>(_SC("plugin_command"), &FeVM::cb_plugin_command);
	fe.Overload<bool (*)(const char *, const char *, const char *)>(_SC("plugin_command"), &FeVM::cb_plugin_command);
	fe.Overload<bool (*)(const char *, const char *)>(_SC("plugin_command"), &FeVM::cb_plugin_command);
	fe.Func<bool (*)(const char *, const char *)>(_SC("plugin_command_bg"), &FeVM::cb_plugin_command_bg);
	// Deprecated: use fs.path_expand instead
	fe.Func<const char* (*)(const char *)>(_SC("path_expand"), &FeVM::cb_path_expand);
	// Deprecated: use fs.path_test instead
	fe.Func<bool (*)(const char *, int)>(_SC("path_test"), &FeVM::cb_path_test);
	// Deprecated: use fs.get_file_mtime instead
	fe.Func<time_t (*)(const char *)>(_SC("get_file_mtime"), &FeVM::cb_get_file_mtime);
	// Deprecated: use fs.set_file_mtime instead
	fe.Func<bool (*)(const char *, time_t)>(_SC("set_file_mtime"), &FeVM::cb_set_file_mtime);
	fe.Func<Table (*)()>(_SC("get_input_mappings"), &FeVM::cb_get_input_mappings);
	fe.Func<Table (*)()>(_SC("get_general_config"), &FeVM::cb_get_general_config);
	fe.Func<Table (*)()>(_SC("get_config"), &FeVM::cb_get_config);
	fe.Func<void (*)(Table)>(_SC("set_config"), &FeVM::cb_set_config);
	fe.Func<void (*)(const char *)>(_SC("signal"), &FeVM::cb_signal);
	fe.Overload<void (*)(int, bool, bool)>(_SC("set_display"), &FeVM::cb_set_display);
	fe.Overload<void (*)(int, bool)>(_SC("set_display"), &FeVM::cb_set_display);
	fe.Overload<void (*)(int)>(_SC("set_display"), &FeVM::cb_set_display);
	fe.Overload<const char *(*)(const char *, int, int)>(_SC("get_text"), &FeVM::cb_get_text);
	fe.Overload<const char *(*)(const char *, int)>(_SC("get_text"), &FeVM::cb_get_text);
	fe.Overload<const char *(*)(const char *)>(_SC("get_text"), &FeVM::cb_get_text);

	//
	// Define variables that get exposed to Squirrel
	//

	//
	// fe.displays
	//
	Array displays( vm );
	fe.Bind( _SC("displays"), displays );
	for ( int i=0, n=m_feSettings->displays_count(); i<n; i++ )
		displays.Append( m_feSettings->get_display( i ) );

	//
	// Note the fe.filters array also gets repopulated in call to FeVM::update_to_new_list(), since it
	// gets reset even when the layout itself isn't necessarily reloaded (i.e. when navigating between
	// displays that use the same layout)
	//
	update_filters_binding( fe );

	//
	// fe.monitors
	//
	Array monitors( vm );
	fe.Bind( _SC("monitors"), monitors );
	for ( int i=0, n=m_mon.size(); i<n; i++ )
		monitors.Append( &m_mon[i] );

	fe.SetInstance( _SC("layout"), (FePresent *)this );
	fe.SetValue( _SC("grid"), get_layout_grid() );
	fe.SetInstance( _SC("scene3d"), (FePresent *)this );
	fe.SetInstance( _SC("list"), (FePresent *)this );
	fe.SetInstance( _SC("overlay"), this );
	fe.SetInstance( _SC("ambient_sound"), &m_ambient_sound );

	FeImageLoader &il = FeImageLoader::get_ref();
	fe.SetInstance( _SC("cache"), &FeResourceCache::get() );
	fe.SetInstance( _SC("image_cache"), &il );
	Table plugin, plugin_delegate;
	plugin_delegate.SquirrelFunc( "_get", script_plugin_grid );
	sq_pushobject( vm, plugin.GetObject() );
	sq_pushobject( vm, plugin_delegate.GetObject() );
	sq_setdelegate( vm, -2 );
	sq_pop( vm, 1 );
	fe.SetValue( _SC("plugin"), plugin );

	// Each presentation object gets an instance in the
	// "obj" array available in Squirrel
	//
	Array obj( vm );
	fe.Bind( _SC("obj"), obj );
	RootTable().Bind( _SC("fe"),  fe );
	bind_frontend_version( fe );

	// We keep a "non-volatile" table for use by layouts/plugins, the
	// string content of which gets copied over from layout to layout
	//
	fe.SetValue( _SC("nv"), Table() );
	sq_run_code( "fe.nv <- " + (nv.empty() ? "{}" : nv) );

	load_layout_nv();

	auto run = [&]( const std::string &path, const std::string &file )
	{
		std::string detail;
		const bool found = run_script( path, file, true, &detail );
		if ( !detail.empty() && m_modules.error.empty() )
			FeLog() << "Script Error in " << path << file << " - " << detail << std::endl;
		return found;
	};

	//
	// Run any plugin script(s), skip for intro
	//
	if ( ps != FeSettings::Intro_Showing )
	{
		const std::vector< FePlugInfo > &plugins = m_feSettings->get_plugins();

		for ( int i=0; i<(int)plugins.size(); i++ )
		{
			// Don't run disabled plugins...
			if ( plugins[i].get_enabled() == false )
				continue;

			std::string plug_path, plug_name;
			m_feSettings->get_plugin_full_path(
					plugins[i].get_name(),
					plug_path,
					plug_name );

			if ( !plug_name.empty() )
			{
				fe.SetValue( _SC("script_dir"), plug_path );
				fe.SetValue( _SC("script_file"), plug_name );
				m_script_cfg = &(plugins[i]);
				m_script_id = i;
				m_script_options[i];

				run( plug_path, plug_name );
				if ( !m_modules.error.empty() )
				{
					m_script_cfg = nullptr;
					return false;
				}
				lock_layout_version();
			}
		}
	}

	FePresent *fep = FePresent::script_get_fep();

	//
	// Run the layout script
	//
	std::string path, filename;
	bool skip_layout = !m_feSettings->get_path( FeSettings::Current, path, filename );

	std::string rep_path( path );

	fe.SetValue( _SC("script_dir"), path );
	fe.SetValue( _SC("script_file"), filename );
	m_script_cfg = &layout_params;
	m_script_id = LayoutScript;
	m_script_options[LayoutScript];

	if ( filename.empty() )
	{
		if ( ps == FeSettings::Intro_Showing )
			return false; // silent fail if intro is not found
		else
		{
			// if there is no script file at this point,
			// we try loader script instead
			//
			m_feSettings->get_path( FeSettings::Loader,
				path, filename );

			fe.SetValue( _SC("loader_dir"), path );
		}
	}

	if ( skip_layout )
	{
		FeDisplayInfo *di = m_feSettings->get_display(
			m_feSettings->get_current_display_index() );

		if ( di )
			FeLog() << " ! Error opening layout: "
				<< di->get_info( FeDisplayInfo::Layout ) << std::endl;
	}
	else if ( !run( path, filename ) )
	{
		if ( ps == FeSettings::Intro_Showing )
			return false; // silent fail if intro is not found
		else
			FeLog() << " ! Script file not found: " << path << filename << std::endl;
	}


	lock_layout_version();
	fe.SetValue( _SC("script_dir"), "" );
	fe.SetValue( _SC("script_file"), "" );
	m_script_cfg = NULL;

	if ( !m_modules.error.empty() ) return false;

	if ( !skip_layout )
	{
		fep->set_layout_loaded( true );
		if ( ps == FeSettings::Layout_Showing )
			FeLog() << " - Loaded layout: " << rep_path << filename << std::endl;
	}

	// To avoid frame delay of nested surfaces we have to sort them here
	// so the most nested ones are redrawn first
	std::stable_sort( m_texturePool.begin(), m_texturePool.end(), nesting_compare );

	return true;
}

void FeVM::set_for_callback( const FeCallback &c )
{
	Sqrat::Table fe( Sqrat::RootTable().GetSlot( _SC("fe") ) );

	fe.SetValue( _SC("script_dir"), c.m_path );
	fe.SetValue( _SC("script_file"), c.m_file );

	m_script_cfg = c.m_cfg;
	m_script_id = c.m_sid;
}

bool FeVM::process_console_input()
{
	if ( !m_process_console_input )
		return false;

	std::string script;
	if ( !get_console_stdin( script ) )
		return false;

	bool retval=false;
	try
	{
		Sqrat::Script sc;
		sc.CompileString( script );
		sc.Run();

		retval = true;
	}
	catch( const Sqrat::Exception &e )
	{
		FeLog() << "Error: " << script << " - " << e.Message() << std::endl;
	}

	return retval;
}

bool FeVM::defer_command( FeInputMap::Command command )
{
	if ( m_dispatching_command || !navigation_busy() ) return false;
	switch ( command )
	{
	case FeInputMap::NextGame: case FeInputMap::PrevGame:
	case FeInputMap::NextPage: case FeInputMap::PrevPage:
	case FeInputMap::NextDisplay: case FeInputMap::PrevDisplay:
	case FeInputMap::NextFilter: case FeInputMap::PrevFilter:
	case FeInputMap::Exit: case FeInputMap::ExitToDesktop:
	case FeInputMap::ToggleMute: case FeInputMap::ScreenShot:
	case FeInputMap::LAST_COMMAND:
		return false;
	default:
		return queue_navigation( { FeNavigationRequest::Command, static_cast<int>( command ) } );
	}
}

bool FeVM::queue_navigation( FeNavigationRequest request )
{
	const bool initial = m_initial_navigation && request.kind == FeNavigationRequest::List;
	if ( initial ) m_initial_navigation = false;
	if ( !navigation_busy() && !uses_new_transitions() ) return false;
	const bool end = request.end_navigation;
	request.end_navigation = false;
	if ( m_dispatching_command )
	{
		m_command_navigation.push_back( std::move( request ) );
		if ( end ) m_command_navigation.push_back( { FeNavigationRequest::End } );
		return true;
	}
	if ( initial ) m_navigation_queue.push_front( std::move( request ) );
	else m_navigation_queue.push_back( std::move( request ) );
	if ( end ) m_navigation_queue.push_back( { FeNavigationRequest::End } );
	return true;
}

void FeVM::cancel_navigation()
{
	m_navigation.reset();
	m_navigation_queue.clear();
	m_command_navigation.clear();
	m_dispatching_command = false;
	for ( auto &script : m_script_options ) script.second.transition_version = -1;
	m_preparing_script = NoScript;
	discard_prepared_media();
}

void FeVM::start_transition_calls( TransitionScript &script, FeTransitionType type, int var )
{
	script.start = m_layout_time.getElapsedTime();
	script.started = false;
	script.remaining = 0;
	for ( std::size_t i = 0; i < m_trans.size(); ++i )
	{
		if ( m_trans[i].m_sid != script.id ) continue;
		m_navigation->calls.push_back( { m_trans[i], i, type, var } );
		++script.remaining;
	}
	std::stable_sort( m_navigation->calls.begin(), m_navigation->calls.end(),
		[]( const TransitionCall &a, const TransitionCall &b ) { return a.index < b.index; } );
}

bool FeVM::start_navigation()
{
	while ( !m_navigation_queue.empty() )
	{
		auto request = std::move( m_navigation_queue.front() );
		m_navigation_queue.pop_front();
		if ( request.kind == FeNavigationRequest::SelectionIndex )
		{
			request.value -= get_selection_index();
			request.kind = FeNavigationRequest::Selection;
		}
		if ( request.kind == FeNavigationRequest::Selection )
		{
			const int size = get_current_filter_size();
			if ( size <= 0 ) continue;
			if ( request.clamp )
			{
				const int index = get_selection_index();
				request.value = std::clamp( request.value, -index, size - index - 1 );
			}
			if ( !request.value ) continue;
		}
		m_navigation = std::make_unique<Navigation>();
		m_navigation->request = std::move( request );
		if ( m_navigation->request.kind == FeNavigationRequest::Command ) return true;
		for ( const auto &callback : m_trans ) m_script_options[callback.m_sid];
		for ( auto &entry : m_script_options )
		{
			entry.second.transition_version = entry.second.version;
			TransitionScript script{ entry.first, entry.second.version };
			if ( script.version < 4 && m_navigation->request.kind == FeNavigationRequest::Selection )
				script.phase = TransitionScript::Before;
			m_navigation->scripts.push_back( script );
		}
		for ( auto &script : m_navigation->scripts )
			if ( script.phase == TransitionScript::Before )
				start_transition_calls( script, ToNewSelection, m_navigation->request.value );
		return true;
	}
	return false;
}

void FeVM::advance_transition_calls()
{
	const FeTime now = m_layout_time.getElapsedTime();
	const auto frame = m_render_frame_serial;
	for ( auto &call : m_navigation->calls )
	{
		if ( call.finished || call.pass == m_navigation->pass ) continue;
		call.pass = m_navigation->pass;
		auto script = std::find_if( m_navigation->scripts.begin(), m_navigation->scripts.end(),
			[&call]( const TransitionScript &entry ) { return entry.id == call.callback.m_sid; } );
		if ( script == m_navigation->scripts.end() ) continue;
		if ( script->started && script->frame == frame ) continue;
		set_for_callback( call.callback );
		m_preparing_script = script->version >= 4 && script->phase == TransitionScript::Prepare ? script->id : NoScript;
		if ( call.type == ToNewList && script->id < 0 && !script->started ) m_feSettings->load_layout_params();
		bool keep = false;
		try
		{
			Sqrat::Function function = call.callback.get_fn();
			if ( !function.IsNull() )
				keep = function.Evaluate<bool>( static_cast<int>( call.type ), call.var,
					script->started ? static_cast<int>( ( now - script->start ).asMilliseconds() ) : 0 );
		}
		catch ( const Sqrat::Exception &error )
		{
			FeLog() << "Script Error in transition function: " << call.callback.m_fn << " - " << error.Message() << std::endl;
		}
		m_preparing_script = NoScript;
		if ( !keep ) { call.finished = true; --script->remaining; }
	}
	for ( auto &script : m_navigation->scripts )
	{
		script.frame = frame;
		script.started = true;
	}
	auto &calls = m_navigation->calls;
	calls.erase( std::remove_if( calls.begin(), calls.end(), []( const TransitionCall &call ) { return call.finished; } ), calls.end() );
}

void FeVM::advance_navigation()
{
	if ( m_advancing_navigation ) return;
	m_advancing_navigation = true;
	if ( !m_navigation && !start_navigation() ) { m_advancing_navigation = false; return; }
	if ( m_navigation->request.kind == FeNavigationRequest::Command ) { m_advancing_navigation = false; return; }
	++m_navigation->pass;
	for ( int pass = 0; pass < 3 && m_navigation; ++pass )
	{
		if ( !m_navigation->applied )
		{
			advance_transition_calls();
			if ( !m_navigation->calls.empty() ) break;
			auto &request = m_navigation->request;
			bool reload = false;
			switch ( request.kind )
			{
			case FeNavigationRequest::Selection:
				m_feSettings->step_current_selection( request.value ); break;
			case FeNavigationRequest::FilterIndex:
				request.value -= get_filter_index();
				[[fallthrough]];
			case FeNavigationRequest::Filter:
				reload = m_feSettings->navigate_filter( request.value );
				request.kind = FeNavigationRequest::List; break;
			case FeNavigationRequest::Display:
				reload = m_feSettings->navigate_display( request.value );
				request.kind = FeNavigationRequest::List;
				request.value = 0; request.reset = true; break;
			case FeNavigationRequest::DisplayIndex:
				reload = m_feSettings->set_display( request.value, request.stack_previous ) || request.reload;
				request.kind = FeNavigationRequest::List;
				request.value = 0; request.reset = true; break;
			case FeNavigationRequest::Search:
				m_feSettings->set_search_rule( request.text.c_str() );
				request.kind = FeNavigationRequest::List;
				request.reset = true; break;
			default: break;
			}
			if ( reload ) { load_layout(); break; }
			if ( request.reset )
			{
				Sqrat::Table fe( Sqrat::RootTable().GetSlot( _SC("fe") ) );
				update_filters_binding( fe );
			}
			const auto preparation = request.kind == FeNavigationRequest::Selection ? ToNewSelection :
				request.kind == FeNavigationRequest::End ? ToEndNavigation : ToNewList;
			update_to( preparation == ToEndNavigation ? EndNavigation : preparation, request.reset );
			m_navigation->applied = true;
			for ( auto &script : m_navigation->scripts )
			{
				script.phase = TransitionScript::Prepare;
				if ( script.version >= 4 ) start_transition_calls( script, preparation, request.value );
				else if ( request.notify ) start_transition_calls( script,
					preparation == ToNewSelection ? FromOldSelection : preparation == ToEndNavigation ? EndNavigation : ToNewList,
					preparation == ToNewSelection ? -request.value : request.value );
			}
		}
		advance_transition_calls();
		bool added = false, done = true;
		for ( auto &script : m_navigation->scripts )
		{
			if ( script.remaining ) { done = false; continue; }
			if ( script.phase == TransitionScript::Prepare )
			{
				if ( script.version < 4 ) script.phase = TransitionScript::Done;
				else
				{
					script.background = get_script_background_loading( script.id );
					script.phase = TransitionScript::Waiting;
				}
			}
			if ( script.phase == TransitionScript::Waiting && ( script.background || prepared_media_ready( script.id ) ) )
			{
				commit_prepared_media( script.id );
				script.phase = TransitionScript::Complete;
				const auto kind = m_navigation->request.kind;
				if ( kind != FeNavigationRequest::End )
				{
					const int previous = m_script_id;
					m_script_id = script.id;
					update_to( kind == FeNavigationRequest::Selection ? NewSelection : NewList, false, script.id );
					m_script_id = previous;
				}
				start_transition_calls( script, kind == FeNavigationRequest::Selection ? NewSelection :
					kind == FeNavigationRequest::End ? EndNavigation : NewList, m_navigation->request.value );
				added = true;
			}
			else if ( script.phase == TransitionScript::Complete ) script.phase = TransitionScript::Done;
			if ( script.phase != TransitionScript::Done ) done = false;
		}
		if ( done )
		{
			m_navigation.reset();
			for ( auto &script : m_script_options ) script.second.transition_version = -1;
			break;
		}
		if ( !added ) break;
	}
	m_advancing_navigation = false;
}

bool FeVM::on_tick()
{
	using namespace Sqrat;
	const bool navigating = navigation_busy();
	advance_navigation();
	bool redraw = process_console_input() || navigating || m_redraw_triggered;
	const auto resource_version = FeResourceCache::get().version();
	redraw = redraw || resource_version != m_resource_version;
	m_resource_version = resource_version;
	m_redraw_triggered = false;

	if ( FeAnimation::tick() )
		m_redraw_triggered = true;

	if ( m_sort_zorder_triggered )
	{
		sort_zorder();
		m_sort_zorder_triggered = false;
		redraw = true;
	}

	for ( std::vector<FeCallback>::iterator itr = m_ticks.begin();
		itr != m_ticks.end(); )
	{
		// Assumption: Ticks list is empty if no vm is active
		//
		ASSERT( DefaultVM::Get() );

		set_for_callback( *itr );
		bool remove=false;
		try
		{
			Function &func = (*itr).get_fn();
			if ( !func.IsNull() )
				func.Execute( m_layout_time_old.asMilliseconds() );
		}
		catch( const Exception &e )
		{
			FeLog() << "Script Error in tick function: " << (*itr).m_fn << " - "
					<< e.Message() << std::endl;

			// Knock out this entry.   If it causes a script error, we don't
			// want to call it anymore
			//
			remove=true;
		}

		if ( remove )
			itr = m_ticks.erase( itr );
		else
			++itr;
	}

	m_layout_time.tick();

	return redraw || m_redraw_triggered;
}

void FeVM::on_transition(
	FeTransitionType t,
	int var )
{
	using namespace Sqrat;

	FeDebug() << "[Transition] type=" << get_transition_name( t ) << ", var=" << var << std::endl;

	FeTime transition_start = m_layout_time_old;
	int ttime = 0;
	bool reload_layout = false;

	std::vector<FeCallback> callbacks( m_trans );
	std::vector<FeCallback *> worklist( callbacks.size() );
	for ( unsigned int i=0; i < callbacks.size(); i++ )
		worklist[i] = &callbacks[i];

	//
	// A registered transition callback stays in the worklist for as long
	// as it keeps returning true.
	//
	while ( !worklist.empty() )
	{
		// Assumption: Transition list is empty if no vm is active
		//
		ASSERT( DefaultVM::Get() );

		if (( ttime > 0 ) && ( m_window.isOpen() ))
		{
			FeTime current_time = m_layout_time.getElapsedTime();
			ttime = ( current_time - transition_start ).asMilliseconds();
			m_frame_time = ( current_time - m_layout_time_old ).asSeconds() * 1000.0f;
			m_layout_time_old = current_time;

			FeAnimation::tick();
		}

		//
		// Call each remaining transition callback on each pass through
		// the worklist
		//
		for ( std::vector<FeCallback *>::iterator itr=worklist.begin();
			itr != worklist.end(); )
		{
			set_for_callback( *(*itr) );

  			// Update per_display layout params when transitioning to a new list
			// Only for layout callbacks (not plugins)
			if ( t == ToNewList && (*itr)->m_sid < 0 )
				m_feSettings->load_layout_params();

			bool keep=false;
			try
			{
				Function &func = (*itr)->get_fn();
				if ( !func.IsNull() )
				{
					keep = func.Evaluate<bool>(
						(int)t,
						var,
						ttime );
				}
			}
			catch( const Exception &e )
			{
				FeLog() << "Script Error in transition function: " << (*itr)->m_fn
						<< " - " << e.Message() << std::endl;
			}

			if ( !keep )
				itr = worklist.erase( itr );
			else
				++itr;
		}

		// redraw while blocked, and once more when a blocked transition releases
		//
		if (( !worklist.empty() || ( ttime > 0 )) && ( m_window.isOpen() ))
		{
			if ( m_sort_zorder_triggered )
			{
				sort_zorder();
				m_sort_zorder_triggered = false;
			}

			video_tick();

			redraw_surfaces();
			submit_render_frame();
			m_window.clear();
			m_window.display();
			m_layout_time.tick();
			ttime = ( m_layout_time.getElapsedTime() - transition_start ).asMilliseconds();

			//
			// Empty the event buffer during a blocked transition
			// - Otherwise keypresses bank up and are dumped on the frontend when the worklist is complete
			// - Historically this also avoided flicker on some Linux multi-monitor setups during
			//   animated transitions.
			//
			while ( const std::optional ev = m_window.pollEvent() )
			{
				if ( const auto* resize = ev->getIf<FeEvent::Resized>() )
				{
					m_window.on_resize( Vec2u( resize->size.x, resize->size.y ) );
					reload_layout = true;
				}
			}
		}
	}

	if ( reload_layout )
		post_command( FeInputMap::ReloadLayout );
}

bool FeVM::script_handle_event( FeInputMap::Command c )
{
	using namespace Sqrat;

	for ( std::vector<FeCallback>::iterator itr = m_sig_handlers.begin();
		itr != m_sig_handlers.end(); ++itr )
	{
		// Assumption: Handlers list is empty if no vm is active
		//
		ASSERT( DefaultVM::Get() );
		set_for_callback( *itr );

		try
		{
			Function &func = (*itr).get_fn();
			if (( !func.IsNull() )
					&& ( func.Evaluate<bool>( FeInputMap::commandStrings[ c ] )))
				return true;
		}
		catch( const Exception &e )
		{
			FeLog() << "Script Error in signal handler: " << (*itr).m_fn << " - "
					<< e.Message() << std::endl;
		}
	}

	return false;
}

int FeVM::list_dialog(
	Sqrat::Array t,
	const char *title,
	int default_sel,
	int cancel_sel,
	FeInputMap::Command extra_exit
)
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();

	if ( m_overlay->overlay_is_on() )
		return cancel_sel;

	std::vector < std::string > list_entries;

	Sqrat::Object::iterator it;
	while ( t.Next( it ) )
	{
		std::string value;
		fe_get_object_string( vm, it.getValue(), value );

		list_entries.push_back( value );
	}

	int retval;

	if ( list_entries.size() > 2 )
	{
		retval = m_overlay->common_list_dialog(
				std::string( title ),
				list_entries,
				default_sel,
				cancel_sel,
				extra_exit );
	}
	else
	{
		retval = m_overlay->common_basic_dialog(
				std::string( title ),
				list_entries,
				default_sel,
				cancel_sel,
				extra_exit );
	}

	FeInputMap::Command menu_command = m_overlay->get_menu_command();
	if ( menu_command != FeInputMap::Command::Back )
	{
		m_overlay->clear_menu_command();
		post_command( menu_command );
	}

	return retval;
}

int FeVM::list_dialog( Sqrat::Array t, const char *title, int default_sel, int cancel_sel )
{
	return list_dialog( t, title, default_sel, cancel_sel, FeInputMap::LAST_COMMAND );
}

int FeVM::list_dialog( Sqrat::Array t, const char *title, int default_sel )
{
	return list_dialog( t, title, default_sel, -1 );
}

int FeVM::list_dialog( Sqrat::Array t, const char *title )
{
	return list_dialog( t, title, 0 );
}

int FeVM::list_dialog( Sqrat::Array t )
{
	return list_dialog( t, "" );
}

const char *FeVM::edit_dialog( const char *msg, const char *txt )
{
	static std::string local_copy;
	local_copy = txt;

	if ( !m_overlay->overlay_is_on() )
		m_overlay->edit_dialog( msg, local_copy );

	return local_copy.c_str();
}

bool FeVM::overlay_is_on()
{
	return m_overlay->overlay_is_on();
}

int FeVM::overlay_get_list_index()
{
	return m_overlay->overlay_get_list_index();
}

int FeVM::overlay_get_list_size()
{
	return m_overlay->overlay_get_list_size();
}

void FeVM::overlay_set_custom_controls( FeText *caption, FeListBox *opts )
{
	if ( !m_feSettings->get_info_bool( m_feSettings->CustomOverlay ) )
		return overlay_clear_custom_controls();

	m_overlay_caption = caption;
	m_overlay_lb = opts;
	m_custom_overlay = true;
}

void FeVM::overlay_set_custom_controls( FeText *caption )
{
	overlay_set_custom_controls( caption, NULL );
}

void FeVM::overlay_set_custom_controls()
{
	overlay_set_custom_controls( NULL, NULL );
}

void FeVM::overlay_clear_custom_controls()
{
	m_overlay_caption = NULL;
	m_overlay_lb = NULL;
	m_custom_overlay = false;
}

bool FeVM::splash_message( const char *msg, const char *aux )
{
	m_overlay->splash_message( msg, aux );
	return m_overlay->check_for_cancel();
}

bool FeVM::splash_message( const char *msg )
{
	return splash_message( msg, "" );
}

//
// Script static functions
//
FePresent *FePresent::script_get_fep()
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	if ( vm )
		return (FePresent *)sq_getforeignptr( vm );

	return NULL;
}

bool FePresent::script_process_magic_strings( std::string &str,
		int filter_offset,
		int index_offset )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	if ( !vm )
		return false;

	const char *TOK = "[!";
	int TOK_LEN = 2;
	bool processed = false;

	size_t pos = str.find( TOK );
	while ( pos != std::string::npos )
	{
		size_t end = str.find_first_of( ']', pos + TOK_LEN );
		if ( end == std::string::npos )
			break;

		std::string magic = str.substr( pos + TOK_LEN, end-pos-TOK_LEN );

		try
		{
			Sqrat::Function func = get_magic_function( magic );
			if ( !func.IsNull() )
			{
				std::string result;

				switch ( fe_get_num_params( vm, func.GetFunc(), func.GetEnv() ) )
				{
				case 2:
					result = func.Evaluate<std::string>( index_offset, filter_offset );
					break;
				case 1:
					result = func.Evaluate<std::string>( index_offset );
					break;
				default:
					result = func.Evaluate<std::string>();
					break;
				}

				str.replace( pos, end-pos+1, result );
				pos += result.size();
				processed = true;
			}
			else
			{
				FeDebug() << "Potential magic string ignored, no corresponding function in script: "
					<< TOK << magic << "]" << std::endl;

				pos += TOK_LEN;
			}
		}
		catch( const Sqrat::Exception &e )
		{
			FeLog() << "Script Error in magic string function: "
				<< magic << " - "
				<< e.Message() << std::endl;

			// Skip the magic token that's causing an error to avoid throwing an exception
			pos += TOK_LEN;
		}

		pos = str.find( TOK, pos );
	}

	return processed;
}

//
//
//
class FeConfigVM
{
private:
	HSQUIRRELVM m_stored_vm;
	HSQUIRRELVM m_vm;
	FeVM::ModuleState m_saved_modules;

public:
	FeConfigVM(
		const FeScriptConfigurable &configurable,
		const std::string &script_path,
		const std::string &script_file,
		bool limited=false )
	{
		m_stored_vm = Sqrat::DefaultVM::Get();
		FeVM *fe_vm = (FeVM *)sq_getforeignptr( m_stored_vm );
		m_saved_modules = std::move( fe_vm->m_modules );
		fe_vm->m_modules = {};

		m_vm = sq_open( 1024 );
		sq_setforeignptr( m_vm, fe_vm );
		sq_setprintfunc( m_vm, printFunc, printFunc );
		sq_pushroottable( m_vm );

		if ( !limited )
		{
			register_libs( m_vm );

#if defined(FE_DEBUG) && defined(FE_DEBUG_USERCONFIG)
			// THIS ERROR HANDLER IS INTENTIONALLY DISABLED
			// FeConfigVM runs scripts in "config mode" with a limited environment
			// purely to fetch the UserConfig class within for rendering layout options.
			//
			// Enable only to debug UserConfig issues, and expect messages such as:
			// "AN ERROR HAS OCCURED [the index 'plugin' does not exist]"
			sqstd_seterrorhandlers( m_vm );
#endif
		}

		Sqrat::DefaultVM::Set( m_vm );

		Sqrat::ConstTable()
			.Const( _SC("FeVersion"), FE_VERSION)
			.Const( _SC("FeVersionNum"), FE_VERSION_NUM)
			.Const( _SC("FeLogLevel"), fe_get_log_level_string() )
			.Const( _SC("OS"), get_OS_string() )
			.Const( _SC("ShadersAvailable"), fe_shaders_available() )
			.Enum( _SC("Status"), Sqrat::Enumeration()
				.Const( _SC("Stopped"), FePlaybackStatusStopped )
				.Const( _SC("Paused"), FePlaybackStatusPaused )
				.Const( _SC("Playing"), FePlaybackStatusPlaying )
				.Const( _SC("Ended"), FePlaybackStatusEnded )
			)
			.Enum( _SC("PathTest"), Sqrat::Enumeration()
				.Const( "IsFile", FeVM::IsFile )
				.Const( "IsDirectory", FeVM::IsDirectory )
				.Const( "IsFileOrDirectory", FeVM::IsFileOrDirectory )
				.Const( "IsRelativePath", FeVM::IsRelativePath )
				.Const( "IsSupportedArchive", FeVM::IsSupportedArchive )
				.Const( "IsSupportedMedia", FeVM::IsSupportedMedia )
			);
		register_ease_enum();

		Sqrat::ConstTable().Const( _SC("FeConfigDirectory"), fe_vm->m_feSettings->get_config_dir().c_str() );
		Sqrat::ConstTable().Const( _SC("FeUserDirectory"), fe_vm->m_feSettings->get_user_dir().c_str() );

		Sqrat::Table fe;
		HSQUIRRELVM vm = Sqrat::DefaultVM::Get();

		if ( !limited )
		{
			//
			// We only expose a very limited set of frontend functionality
			// to scripts when they are run in the config mode
			//
			fe.Bind( _SC("Overlay"), Sqrat::Class <FeVM, Sqrat::NoConstructor>()
				.Prop( _SC("is_up"), &FeVM::overlay_is_on )
				.Prop( _SC("list_index"), &FeVM::overlay_get_list_index )
				.Prop( _SC("list_size"), &FeVM::overlay_get_list_size )
				.Overload<bool (FeVM::*)(const char *, const char *)>( _SC("splash_message"), &FeVM::splash_message )
				.Overload<bool (FeVM::*)(const char *)>( _SC("splash_message"), &FeVM::splash_message )
			);

			fe.SetInstance( _SC("overlay"), fe_vm );

			fe.Bind( _SC("Display"), Sqrat::Class <FeDisplayInfo, Sqrat::NoConstructor>()
				.Prop( _SC("name"), &FeDisplayInfo::get_name )
				.Prop( _SC("layout"), &FeDisplayInfo::get_layout )
				.Prop( _SC("romlist"), &FeDisplayInfo::get_romlist_name )
				.Prop( _SC("in_cycle"), &FeDisplayInfo::show_in_cycle )
				.Prop( _SC("in_menu"), &FeDisplayInfo::show_in_menu )
				.GlobalProp( _SC("size"), &FeVM::cb_get_display_size )
			);

			fe.Bind( _SC("Filter"), Sqrat::Class <FeFilter, Sqrat::NoConstructor>()
				.Prop( _SC("name"), &FeFilter::get_name )
				.Prop( _SC("index"), &FeFilter::get_rom_index )
				.Prop( _SC("size"), &FeFilter::get_size )
				.Prop( _SC("sort_by"), &FeFilter::get_sort_by )
				.Prop( _SC("reverse_order"), &FeFilter::get_reverse_order )
				.Prop( _SC("list_limit"), &FeFilter::get_list_limit )
			);

			fe.Bind( _SC("Monitor"), Sqrat::Class <FeMonitor, Sqrat::NoConstructor>()
				.Prop( _SC("num"), &FeMonitor::get_num )
				.Prop( _SC("width"), &FeMonitor::get_width )
				.Prop( _SC("height"), &FeMonitor::get_height )
			);

			//
			// fe.displays
			//
			Sqrat::Array displays( vm );
			fe.Bind( _SC("displays"), displays );
			for ( int i=0, n=fe_vm->m_feSettings->displays_count(); i<n; i++ )
				displays.Append( fe_vm->m_feSettings->get_display( i ) );

			//
			// fe.filters
			//
			fe_vm->update_filters_binding( fe );

			Sqrat::Array monitors( vm );
			fe.Bind( _SC("monitors"), monitors );
			for ( int i=0, n=fe_vm->m_mon.size(); i<n; i++ )
				monitors.Append( &(fe_vm->m_mon[i]) );

			fe.Overload<bool (*)(const char *, const char *, Sqrat::Object, const char *)>(_SC("plugin_command"), &FeVM::cb_plugin_command);
			fe.Overload<bool (*)(const char *, const char *, const char *)>(_SC("plugin_command"), &FeVM::cb_plugin_command);
			fe.Overload<bool (*)(const char *, const char *)>(_SC("plugin_command"), &FeVM::cb_plugin_command);
			fe.SquirrelFunc( _SC("load_module"), &FeVM::load_module );
			fe.Func<bool (*)(const char *)>(_SC("do_nut"), &FeVM::do_nut);
			fe.Func<void (*)(const char *)>(_SC("log"), &FeVM::print_to_console);
			// Deprecated: use fs.path_expand instead
			fe.Func<const char* (*)(const char *)>(_SC("path_expand"), &FeVM::cb_path_expand);
			// Deprecated: use fs.path_test instead
			fe.Func<bool (*)(const char *, int)>(_SC("path_test"), &FeVM::cb_path_test);
			// Deprecated: use fs.get_file_mtime instead
			fe.Func<time_t (*)(const char *)>(_SC("get_file_mtime"), &FeVM::cb_get_file_mtime);
			// Deprecated: use fs.set_file_mtime instead
			fe.Func<bool (*)(const char *, time_t)>(_SC("set_file_mtime"), &FeVM::cb_set_file_mtime);
			fe.Overload<const char *(*)(const char *, int, int)>(_SC("get_text"), &FeVM::cb_get_text);
			fe.Overload<const char *(*)(const char *, int)>(_SC("get_text"), &FeVM::cb_get_text);
			fe.Overload<const char *(*)(const char *)>(_SC("get_text"), &FeVM::cb_get_text);
			fe.Func<Sqrat::Table (*)()>(_SC("get_general_config"), &FeVM::cb_get_general_config);
		}

		Sqrat::RootTable().Bind( _SC("fe"), fe );
		FeVM::bind_frontend_version( fe );

		// Load nv data for the config to use
		fe.SetValue( _SC("nv"), Sqrat::Table() );
		Sqrat::Table layout;
		fe.SetValue( _SC("layout"), layout ); // mock-layout for nv table
		layout.SetValue( _SC("version"), 3 );
		layout.SetValue( _SC("nv"), Sqrat::Table() );
		fe_vm->load_script_nv();
		fe_vm->load_layout_nv();

		std::string path = script_path;
		std::string file = script_file;
		fe.SetValue( _SC("script_dir"), path );
		fe.SetValue( _SC("script_file"), file );
		fe_vm->m_script_cfg = &configurable;

		if ( file.empty() )
		{
			// if there is no script file at this point,
			// we try loader script instead
			fe_vm->m_feSettings->get_path( FeSettings::Loader,
				path, file );

			fe.SetValue( _SC("loader_dir"), path );
		}

		run_script( path, file, true );
	};

	~FeConfigVM()
	{
		// Save nv changes to disk
		FeVM *fe_vm = (FeVM *)sq_getforeignptr( m_stored_vm );
		fe_vm->m_modules = std::move( m_saved_modules );
		fe_vm->save_script_nv();
		fe_vm->save_layout_nv();

		// reset to our usual VM and close the temp vm
		Sqrat::DefaultVM::Set( m_stored_vm );
		sq_close( m_vm );

		// Reload the nv in the main vm in case it was changed
		fe_vm->load_script_nv();
		fe_vm->load_layout_nv();
	};

	HSQUIRRELVM &get_vm() { return m_vm; };
};

void FeVM::script_run_config_function(
		FeScriptConfigurable &configurable,
		const std::string &script_path,
		const std::string &script_file,
		const std::string &func_name,
		std::string &return_message )
{
	FeConfigVM config_vm( configurable, script_path, script_file );
	HSQUIRRELVM vm = config_vm.get_vm();
	sqstd_seterrorhandlers( vm );

	Sqrat::Function func( Sqrat::RootTable(), func_name.c_str() );

	if ( !func.IsNull() )
	{
		std::string help_msg;
		try
		{
			// Call function from config is_function attribute
			Sqrat::Table config = cb_get_config();
			help_msg = func.Evaluate<std::string>( config );

			// Save config back into configurable
			Sqrat::Object::iterator it;
			while ( config.Next( it ) )
			{
				std::string key;
				std::string value;
				fe_get_object_string( vm, it.getKey(), key );
				fe_get_object_string( vm, it.getValue(), value );

				std::string prev;
				if ( configurable.get_param( key, prev ) )
					configurable.set_param( key, value );
			}
		}
		catch( const Sqrat::Exception &e )
		{
			return_message = "Script error";
			FeLog() << "Script Error in " << script_file
				<< " - " << e.Message() << std::endl;
		}

		if ( !help_msg.empty() )
			return_message = help_msg;
	}
	else
	{
		return_message = "Script error: Function not found";
		FeLog() << "Script Error in " << script_file
			<< " - Function not found: " << func_name << std::endl;
	}

}

void FeVM::script_get_config_options(
		std::string &gen_help,
		const std::string &script_path,
		const std::string &script_file )
{
	if ( !script_path.empty() )
	{
		FeScriptConfigurable ignored;
		FeConfigVM config_vm( ignored, script_path, script_file, true );

		Sqrat::Object uConfig = Sqrat::RootTable().GetSlot( "UserConfig" );
		if ( !uConfig.IsNull() )
		{
			fe_get_attribute_string(config_vm.get_vm(), uConfig.GetObject(), "", "help", gen_help );
		}
	}
}

void FeVM::script_get_config_options(
		FeConfigContext &ctx,
		std::string &gen_help,
		FeScriptConfigurable &configurable,
		const std::string &script_path,
		const std::string &script_file )
{
	if ( !script_path.empty() )
	{
		FeConfigVM config_vm( configurable, script_path, script_file );
		HSQUIRRELVM vm = config_vm.get_vm();

		Sqrat::Object uConfig = Sqrat::RootTable().GetSlot( _SC("UserConfig") );
		if ( !uConfig.IsNull() )
		{
			fe_get_attribute_string( vm, uConfig.GetObject(), "", "help", gen_help );

			// Now Construct the UI elements for plugin/layout specific configuration
			//
			std::multimap<int,FeMenuOpt> my_opts;

			Sqrat::Object::iterator it;
			while ( uConfig.Next( it ) )
			{
				HSQOBJECT obj = uConfig.GetObject();
				std::string o_value = "", o_label = "";
				std::string key = "", value = "", label = "", help = "", options = "";
				bool is_input = false, is_func = false, is_info = false, per_display = false;
				int order = -1;

				// use the default value from the script if a value has not already been configured
				//
				fe_get_object_string( vm, it.getKey(), key );
				fe_get_object_string( vm, uConfig.GetSlot( key.c_str() ), o_value );
				fe_get_attribute_string( vm, obj, key, "label", o_label);
				fe_get_attribute_string( vm, obj, key, "help", help);
				fe_get_attribute_string( vm, obj, key, "options", options);
				fe_get_attribute_int( vm, obj, key, "order", order);
				fe_get_attribute_bool( vm, obj, key, "is_input", is_input);
				fe_get_attribute_bool( vm, obj, key, "is_function", is_func);
				fe_get_attribute_bool( vm, obj, key, "is_info", is_info);
				fe_get_attribute_bool( vm, obj, key, "per_display", per_display );

				if ( !configurable.get_param( key, value ) ) value = o_value;
				label = !o_label.empty() ? o_label : key;

				std::multimap<int,FeMenuOpt>::iterator itx;
				if ( !options.empty() )
				{
					std::vector<std::string> options_list;
					size_t pos=0;
					do
					{
						std::string temp;
						token_helper( options, pos, temp, "," );
						options_list.push_back(_( temp ));
					} while ( pos < options.size() );

					itx = my_opts.insert(
						std::pair<int, FeMenuOpt>( order, FeMenuOpt(Opt::LIST, _( label ), value, help, 0, key ) )
					);

					(*itx).second.append_vlist( options_list );
				}
				else if ( is_input )
				{
					itx = my_opts.insert(
						std::pair<int, FeMenuOpt>( order, FeMenuOpt(Opt::RELOAD, _( label ), value, help, 1, key ) )
					);
				}
				else if ( is_func )
				{
					itx = my_opts.insert(
						std::pair<int, FeMenuOpt>( order, FeMenuOpt(Opt::MENU, _( label ), "", help, 2, o_value ) )
					);
				}
				else if ( is_info )
				{
					itx = my_opts.insert(
						std::pair<int, FeMenuOpt>( order, FeMenuOpt(Opt::INFO, _( o_label ), o_value, help, 0, "" ) )
					);
				}
				else
				{
					itx = my_opts.insert(
						std::pair<int, FeMenuOpt>( order, FeMenuOpt(Opt::EDIT, _( label ), value, help, 0, key ) )
					);
				}

				if ( per_display )
				{
					// Nice and hacky, we put an "%" at start of opaque_str if this is a "per display"
					// option.  fe_config picks this up and deals with it accordingly
					//
					std::string temp = (*itx).second.opaque_str;
					(*itx).second.opaque_str = "%";
					(*itx).second.opaque_str += temp;
				}
			}

			for ( std::multimap<int,FeMenuOpt>::iterator itr = my_opts.begin(); itr != my_opts.end(); ++itr )
				ctx.opt_list.push_back( (*itr).second );
		}
	}
}

namespace
{
	struct generate_ui_info_struct
	{
		FeOverlay *ov;
		std::string emu;
	};

	bool generate_ui_update( void *d, int i, const std::string &aux )
	{
		generate_ui_info_struct *gi = (generate_ui_info_struct *)d;

		gi->ov->splash_message( _( "Generating Romlist" ) + "\n" + gi->emu + " " + as_str( i ) + "%", aux );
		return !gi->ov->check_for_cancel();
	}
};

bool FeVM::setup_wizard()
{
	FeLog() << "Performing emulator auto-detection" << std::endl;
	m_overlay->splash_message( _( "Please Wait" ) );

	std::string path, fname;
	if ( !m_feSettings->get_emulator_setup_script( path, fname ) )
	{
		FeLog() << "Cannot find emulator setup script." << std::endl;
		return false;
	}

	FeScriptConfigurable ignored;
	FeConfigVM config_vm( ignored, path, fname );

	Sqrat::Object etg = Sqrat::RootTable().GetSlot( "emulators_to_generate" );
	if ( etg.IsNull() )
	{
		FeDebug() << "Error running emulator setup script." << std::endl;
		return false;
	}

	std::vector < std::string > emus_to_import;

	Sqrat::Object::iterator it;
	while ( etg.Next( it ) )
	{
		std::string value;
		fe_get_object_string( Sqrat::DefaultVM::Get(), it.getValue(), value );
		emus_to_import.push_back( value );
	}

	if ( emus_to_import.empty() )
	{
		FeLog() << "No emulators found" << std::endl;
		m_overlay->common_basic_dialog( _( "No emulators found" ), { _( "Ok" ) }, 0, 0 );
		return false;
	}

	int n = (int)emus_to_import.size();
	int m = 3; // max number of emulators to display in message

	std::vector<std::string> emu_slice(emus_to_import.begin(), emus_to_import.begin() + std::min(n, m));

	std::string msg = ( n == 1 ) ? _( "Found 1 emulator" ) : _( "Found $1 emulators", { as_str( n ) } );
	msg += "\n" + str_join( emu_slice, ", ");
	if (n > m) msg += ", " + _( "+$1 more", { as_str(n-m) });
	FeLog() << "Found " << n << " emulator(s)" << std::endl;

	// return 0 if user confirms import
	if ( m_overlay->common_basic_dialog( msg, { _( "Import" ), _( "Cancel" ) }, 0, 1, FeInputMap::Exit ) != 0 )
	{
		FeLog() << "Cancelled emulator auto-detection import" << std::endl;
		return false;
	}

	std::string read_base = m_feSettings->get_user_dir();
	read_base += FE_TEMPLATE_EMULATOR_SUBDIR;

	std::string write_base = m_feSettings->get_user_dir();
	write_base += FE_EMULATOR_SUBDIR;

	// Ensure the emulator directory exists before writing files
	confirm_directory( m_feSettings->get_user_dir(), FE_EMULATOR_SUBDIR );

	bool cancelled=false;
	for ( std::vector<std::string>::iterator itr = emus_to_import.begin();
		!cancelled && (itr != emus_to_import.end()); ++itr )
	{
		// Overwrite emulator config file with template which has just been generated
		//
		FeEmulatorInfo emu( *itr );
		fname = (*itr);
		fname += FE_EMULATOR_FILE_EXTENSION;

		emu.load_from_file( read_base + fname );
		emu.save( write_base + fname );

		// Build romlist
		//
		std::vector<std::string> emu_list( 1, (*itr) );
		std::string ignored;

		struct generate_ui_info_struct gi;
		gi.ov = m_overlay;
		gi.emu = emu_list[0];

		//
		// Note: We purposefully disable scraping from the network at startup,
		//
		cancelled = !m_feSettings->build_romlist( emu_list, emu_list[0], generate_ui_update, &gi, ignored, false );
		if ( cancelled )
			FeLog() << "Error building romlist for: " << (*itr) << std::endl;

		// Create Display
		//
		if ( !m_feSettings->check_romlist_configured( emu_list[0] ) )
		{
			FeDisplayInfo *new_disp = m_feSettings->create_display( emu_list[0] );
			new_disp->set_info( FeDisplayInfo::Romlist, emu_list[ 0 ] );
		}
	}

	m_feSettings->save();
	m_feSettings->set_display( 0 );

	FeLog() << "Done auto-detecting emulators" << std::endl;

	return true;
}

FeImage* FeVM::cb_add_image(const char *n, float x, float y, float w, float h )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	FeImage *ret = fev->add_image( false, n, x, y, w, h, fev->m_mon[0] );

	// Add the image to the "fe.obj" array in Squirrel
	//
	Sqrat::Object fe( Sqrat::RootTable().GetSlot( _SC("fe") ) );
	Sqrat::Array obj( fe.GetSlot( _SC("obj") ) );
	obj.Append( ret );

	return ret;
}

FeImage* FeVM::cb_add_image(const char *n, float x, float y )
{
	return cb_add_image( n, x, y, 0, 0 );
}

FeImage* FeVM::cb_add_image(const char *n )
{
	return cb_add_image( n, 0, 0, 0, 0 );
}

FeImage* FeVM::cb_add_artwork(const char *n, float x, float y, float w, float h )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	FeImage *ret = fev->add_image( true, n, x, y, w, h, fev->m_mon[0] );

	// Add the image to the "fe.obj" array in Squirrel
	//
	Sqrat::Object fe( Sqrat::RootTable().GetSlot( _SC("fe") ) );
	Sqrat::Array obj( fe.GetSlot( _SC("obj") ) );
	obj.Append( ret );

	return ret;
}

FeImage* FeVM::cb_add_artwork(const char *n, float x, float y )
{
	return cb_add_artwork( n, x, y, 0, 0 );
}

FeImage* FeVM::cb_add_artwork(const char *n )
{
	return cb_add_artwork( n, 0, 0, 0, 0 );
}

FeModel3D *FeVM::cb_add_model_3d( const char *n )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	FeModel3D *ret = fev->add_model_3d( n, fev->m_mon[0] );

	Sqrat::Object fe( Sqrat::RootTable().GetSlot( _SC("fe") ) );
	Sqrat::Array obj( fe.GetSlot( _SC("obj") ) );
	obj.Append( ret );

	return ret;
}

Sqrat::Object FeVM::cb_add_clone_presentable( FeBasePresentable *o )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	if ( !fev || !o )
		return Sqrat::Object();

	Sqrat::Object ret_obj;
	if ( FeImage *image = dynamic_cast<FeImage *>( o ) )
	{
		FeImage *ret = fev->add_clone( image, fev->m_mon[0] );
		if ( ret )
			ret_obj = Sqrat::Object( ret, vm );
	}
	else if ( FeModel3D *model = dynamic_cast<FeModel3D *>( o ) )
	{
		FeModel3D *ret = fev->add_clone( model, fev->m_mon[0] );
		if ( ret )
			ret_obj = Sqrat::Object( ret, vm );
	}

	if ( ret_obj.IsNull() )
		return ret_obj;

	Sqrat::Object fe( Sqrat::RootTable().GetSlot( _SC("fe") ) );
	Sqrat::Array obj( fe.GetSlot( _SC("obj") ) );
	obj.Append( ret_obj );

	return ret_obj;
}

FeText* FeVM::cb_add_text(const char *n, float x, float y, float w, float h )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	FeText *ret = fev->add_text( n, x, y, w, h, fev->m_mon[0] );

	// Add the text to the "fe.obj" array in Squirrel
	//
	Sqrat::Object fe( Sqrat::RootTable().GetSlot( _SC("fe") ) );
	Sqrat::Array obj( fe.GetSlot( _SC("obj") ) );
	obj.Append( ret );

	return ret;
}

FeListBox* FeVM::cb_add_listbox(float x, float y, float w, float h )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	FeListBox *ret = fev->add_listbox( x, y, w, h, fev->m_mon[0] );

	// Add the listbox to the "fe.obj" array in Squirrel
	//
	Sqrat::Object fe ( Sqrat::RootTable().GetSlot( _SC("fe") ) );
	Sqrat::Array obj( fe.GetSlot( _SC("obj") ) );
	obj.Append( ret );

	return ret;
}

FeRectangle* FeVM::cb_add_rectangle( float x, float y, float w, float h )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	FeRectangle *ret = fev->add_rectangle( x, y, w, h, fev->m_mon[0] );

	// Add the rectangle to the "fe.obj" array in Squirrel
	//
	Sqrat::Object fe ( Sqrat::RootTable().GetSlot( _SC("fe") ) );
	Sqrat::Array obj( fe.GetSlot( _SC("obj") ) );
	obj.Append( ret );

	return ret;
}

FeImage* FeVM::cb_add_surface( float w, float h )
{
	return cb_add_surface( 0, 0, w, h );
}

FeImage* FeVM::cb_add_surface( float x, float y, float w, float h )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	FeImage *ret = fev->m_mon[0].add_surface( x, y, w, h );

	// Add the surface to the "fe.obj" array in Squirrel
	//
	Sqrat::Object fe ( Sqrat::RootTable().GetSlot( _SC("fe") ) );
	Sqrat::Array obj( fe.GetSlot( _SC("obj") ) );
	obj.Append( ret );

	return ret;
}

FeImage* FeVM::cb_add_surface( float x, float y, float w, float h, int texture_width, int texture_height )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	FeImage *ret = fev->add_surface( x, y, w, h, texture_width, texture_height, fev->m_mon[0] );

	// Add the surface to the "fe.obj" array in Squirrel
	//
	Sqrat::Object fe ( Sqrat::RootTable().GetSlot( _SC("fe") ) );
	Sqrat::Array obj( fe.GetSlot( _SC("obj") ) );
	obj.Append( ret );

	return ret;
}

FeGroup *FeVM::cb_add_group()
{
	auto *present = static_cast<FeVM *>( sq_getforeignptr( Sqrat::DefaultVM::Get() ) );
	auto *group = present->m_mon[0].add_group();
	Sqrat::Array( Sqrat::RootTable().GetSlot("fe").GetSlot("obj") ).Append( group );
	return group;
}

FeGroup *FeVM::cb_add_group( float w, float h ) { return cb_add_group( 0, 0, w, h ); }

FeGroup *FeVM::cb_add_group( float x, float y, float w, float h )
{
	auto *present = static_cast<FeVM *>( sq_getforeignptr( Sqrat::DefaultVM::Get() ) );
	auto *group = present->m_mon[0].add_group( x, y, w, h );
	if ( group ) Sqrat::Array( Sqrat::RootTable().GetSlot("fe").GetSlot("obj") ).Append( group );
	return group;
}

FeSound* FeVM::cb_add_sound( const char *s, bool reuse )
{
	FeLog() << "! NOTE: reuse parameter in fe.add_sound is deprecated." << std::endl;

	return cb_add_sound( s );
}

FeSound* FeVM::cb_add_sound( const char *s )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	return fev->add_sound( s );
	//
	// We assume the script will keep a reference to the sound
	//
}

FeMusic* FeVM::cb_add_music( const char *s )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	return fev->add_music( s );
}

FeShader* FeVM::cb_add_shader( int type, const char *shader1, const char *shader2 )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	return fev->add_shader( (FeShader::Type)type, shader1, shader2 );
	//
	// We assume the script will keep a reference to the shader
	//
}

FeShader* FeVM::cb_add_shader( int type, const char *shader1 )
{
	return cb_add_shader( type, shader1, NULL );
}

FeShader* FeVM::cb_add_shader( int type )
{
	return cb_add_shader( type, NULL, NULL );
}

FeShader* FeVM::cb_compile_shader( int type, const char *shader1, const char *shader2 )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	return fev->compile_shader( (FeShader::Type)type, shader1, shader2 );
	//
	// We assume the script will keep a reference to the shader
	//
}

FeShader* FeVM::cb_compile_shader( int type, const char *shader1 )
{
	return cb_compile_shader( type, shader1, NULL );
}

FeShader* FeVM::cb_compile_shader( int type )
{
	return cb_compile_shader( type, NULL, NULL );
}

void FeVM::cb_add_ticks_callback( Sqrat::Object obj, const char *slot )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	fev->add_ticks_callback( obj, slot );
}

void FeVM::cb_add_ticks_callback( const char *n )
{
	Sqrat::RootTable rt;
	cb_add_ticks_callback( rt, n );
}

void FeVM::cb_add_transition_callback( Sqrat::Object obj, const char *slot )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	fev->add_transition_callback( obj, slot );
}

void FeVM::cb_add_transition_callback( const char *n )
{
	Sqrat::RootTable rt;
	cb_add_transition_callback( rt, n );
}

void FeVM::cb_add_signal_handler( Sqrat::Object obj, const char *slot )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	fev->add_signal_handler( obj, slot );
}

void FeVM::cb_add_signal_handler( const char *n )
{
	Sqrat::RootTable rt;
	cb_add_signal_handler( rt, n );
}

void FeVM::cb_remove_signal_handler( Sqrat::Object obj, const char *slot )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	fev->remove_signal_handler( obj, slot );
}

void FeVM::cb_remove_signal_handler( const char *n )
{
	Sqrat::RootTable rt;
	cb_remove_signal_handler( rt, n );
}

bool FeVM::cb_get_input_state( const char *input )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	if ( !fev->m_window.hasFocus() )
		return false;

	//
	// Prevent processing input when overlay is on
	//
	if ( fev->m_overlay->overlay_is_on() )
		return false;

	//
	// First test if a command has been provided
	//
	for ( int i=0; i<FeInputMap::LAST_COMMAND; i++ )
	{
		if ( strcmp( input, FeInputMap::commandStrings[i] ) == 0 )
			return fev->m_feSettings->get_current_state( (FeInputMap::Command)i );
	}

	//
	// Special inputs
	//
	if ( strcmp( input, "CapsLock" ) == 0 )
	{
		return get_capslock_state();
	}
	else if ( strcmp( input, "Shift" ) == 0 )
	{
		// Returns true if either shift active
		if ( fev->m_feSettings->get_key_state( "LShift" ) ) return true;
		if ( fev->m_feSettings->get_key_state( "RShift" ) ) return true;
		return false;
	}
	else if ( strcmp( input, "Control" ) == 0 )
	{
		// Returns true if either control active
		if ( fev->m_feSettings->get_key_state( "LControl" ) ) return true;
		if ( fev->m_feSettings->get_key_state( "RControl" ) ) return true;
		return false;
	}
	else if ( strcmp( input, "Alt" ) == 0 )
	{
		// Returns true if either alt active
		if ( fev->m_feSettings->get_key_state( "LAlt" ) ) return true;
		if ( fev->m_feSettings->get_key_state( "RAlt" ) ) return true;
		return false;
	}
	else if ( strcmp( input, "System" ) == 0 )
	{
		// Returns true if either system active
		if ( fev->m_feSettings->get_key_state( "LSystem" ) ) return true;
		if ( fev->m_feSettings->get_key_state( "RSystem" ) ) return true;
		return false;
	}

	//
	// If not, then test based on it being an input string
	//
	return FeInputMapEntry( input ).get_current_state( fev->m_feSettings->get_joy_thresh() );
}

float FeVM::cb_get_input_pos( const char *input )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );
	if ( !input )
		return 0.0f;

	bool mouse_x = ( strcmp( input, "Mouse Left" ) == 0 ) || ( strcmp( input, "Mouse Right" ) == 0 );
	bool mouse_y = ( strcmp( input, "Mouse Up" ) == 0 ) || ( strcmp( input, "Mouse Down" ) == 0 );
	if ( mouse_x || mouse_y )
	{
		Vec2f pos = fev->get_transform().getInverse().transformPoint(
			Vec2f( fev->m_window.get_mouse_position() ));
		FePresentableParent &parent = fev->get_layout_parent();
		pos = parent.get_grid( fev->get_script_id() ).transform( parent.get_grid_size() ).inverse_position( pos );
		return mouse_x ? pos.x : pos.y;
	}

	return FeInputSingle( input ).get_current_pos( fev->m_window );
}

// return false if file not found
bool FeVM::internal_do_nut( const std::string &work_dir,
			const std::string &script_file )
{
	std::string path;

	if ( is_relative_path( script_file ) )
		path = work_dir;

	return run_script( path, script_file );
}

bool FeVM::do_nut( const char *script_file )
{
	std::string path;

	if ( is_relative_path( script_file ))
	{
		Sqrat::Table fe( Sqrat::RootTable().GetSlot( _SC( "fe" )));
		Sqrat::Object script_dir = fe.GetSlot( _SC( "script_dir" ));
		fe_get_object_string( Sqrat::DefaultVM::Get(), script_dir.GetObject(), path );
	}

	bool found = internal_do_nut( path, script_file );

	if ( !found )
		FeLog() << "Error, file not found: " << path << script_file << std::endl;

	return found;
}

void FeVM::bind_frontend_version( Sqrat::Table &fe )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	Sqrat::Table delegate( vm );
	delegate.SquirrelFunc( _SC("_get"), &FeVM::get_frontend_version );
	delegate.SquirrelFunc( _SC("_set"), &FeVM::set_frontend_version );
	sq_pushobject( vm, fe.GetObject() );
	sq_pushobject( vm, delegate.GetObject() );
	sq_setdelegate( vm, -2 );
	sq_pop( vm, 1 );
	fe.SetValue( _SC("module_dir"), "" );
	fe.SetValue( _SC("module_file"), "" );
}

SQInteger FeVM::get_frontend_version( HSQUIRRELVM vm )
{
	const SQChar *key;
	if ( SQ_FAILED( sq_getstring( vm, 2, &key ) ) || std::strcmp( key, "version" ) )
	{
		sq_pushnull( vm );
		return sq_throwobject( vm );
	}
	auto &fev = *static_cast<FeVM *>( sq_getforeignptr( vm ) );
	auto &versions = fev.m_modules.frontend_versions;
	const auto version = versions.find( fev.m_script_id );
	sq_pushinteger( vm, version == versions.end() ? 0 : version->second );
	return 1;
}

SQInteger FeVM::set_frontend_version( HSQUIRRELVM vm )
{
	const SQChar *key;
	if ( SQ_FAILED( sq_getstring( vm, 2, &key ) ) || std::strcmp( key, "version" ) )
	{
		sq_pushnull( vm );
		return sq_throwobject( vm );
	}
	auto &fev = *static_cast<FeVM *>( sq_getforeignptr( vm ) );
	SQInteger version;
	if ( fev.m_modules.depth ) return sq_throwerror( vm, _SC("Set fe.version in the calling script") );
	if ( sq_gettype( vm, 3 ) != OT_INTEGER || SQ_FAILED( sq_getinteger( vm, 3, &version ) )
		|| version <= 0 || version > std::numeric_limits<int>::max() )
		return sq_throwerror( vm, _SC("fe.version requires a positive frontend version number") );
	if ( version > FE_VERSION_NUM )
	{
		const std::string message = "Script requires AM+ version " + std::to_string( version )
			+ " or newer. Running version: " + FE_VERSION + '.';
		if ( fev.m_modules.initializing && fev.m_modules.error.empty() ) fev.m_modules.error = message;
		return sq_throwerror( vm, message.c_str() );
	}
	fev.m_modules.frontend_versions[fev.m_script_id] = static_cast<int>( version );
	return 0;
}

SQInteger FeVM::load_module( HSQUIRRELVM vm )
{
	auto &fev = *static_cast<FeVM *>( sq_getforeignptr( vm ) );
	auto &state = fev.m_modules;
	auto invalid_argument = [&]( const char *error )
	{
		if ( state.initializing && state.error.empty() ) state.error = error;
		return sq_throwerror( vm, error );
	};
	const SQChar *name;
	const auto argc = sq_gettop( vm );
	if ( argc < 2 || argc > 3 || SQ_FAILED( sq_getstring( vm, 2, &name ) ) )
		return invalid_argument( "fe.load_module expects a name and optional version" );

	FeModuleVersion request;
	if ( argc == 3 )
	{
		if ( sq_gettype( vm, 3 ) == OT_INTEGER )
		{
			SQInteger major;
			sq_getinteger( vm, 3, &major );
			request = FeModuleVersion::parse( std::to_string( major ) );
		}
		else if ( sq_gettype( vm, 3 ) == OT_STRING )
		{
			const SQChar *value;
			sq_getstring( vm, 3, &value );
			request = FeModuleVersion::parse( value );
		}
		if ( !request.length ) return invalid_argument( "Invalid module version" );
	}

	fev.lock_layout_version();
	const bool newest = state.frontend_versions.count( fev.m_script_id ) != 0;
	std::string module( name );
	std::replace( module.begin(), module.end(), '\\', '/' );
	const auto slash = module.find( '/' );
	std::string id = module.substr( 0, slash );
	if ( tail_compare( id, ".nut" ) ) id.resize( id.size()-4 );
	const std::string suffix = slash == std::string::npos ? "" : module.substr( slash+1 );
	std::string path, dir, file;
	std::string package;
	if ( !request.length && fev.m_feSettings->get_module_path( module, dir, file ) )
	{
		path = dir + file;
		if ( suffix.empty() ) package = path;
	}
	else if ( !suffix.empty() && request.length )
		return sq_throwerror( vm, _SC("Module paths do not accept a version") );
	else
	{
		const auto selected = state.loaded.find( id );
		const auto *loaded = selected == state.loaded.end() ? nullptr : &selected->second;
		if ( loaded && ( !suffix.empty() || ( !request.length && loaded->default_requests[newest] ) ) )
			path = loaded->path;
		else
			fev.m_feSettings->core().get_module( id, request, newest, path, true,
				loaded ? &loaded->path : nullptr );
		if ( !path.empty() )
		{
			package = path;
			const auto entry = std::filesystem::u8path( path );
			if ( !suffix.empty() )
			{
				auto relative = std::filesystem::u8path( suffix );
				for ( const auto &part : relative )
					if ( part == ".." ) return sq_throwerror( vm, _SC("Invalid module path") );
				if ( relative.has_root_path() ) return sq_throwerror( vm, _SC("Invalid module path") );
				if ( suffix != id + ".nut" && suffix != "module.nut" )
				{
					if ( relative.extension().empty() ) relative += ".nut";
					path = ( entry.parent_path() / relative ).u8string();
				}
			}
		}
	}

	const std::string requirement = request.length ? " " + request.str() : "";
	auto failure = [&]( const std::string &error, bool missing )
	{
		if ( state.initializing && state.error.empty() )
		{
			state.error = error;
			if ( missing )
			{
				state.missing = id;
				state.request = request;
				state.newest_major = newest;
			}
		}
		return sq_throwerror( vm, error.c_str() );
	};

	if ( path.empty() || !file_exists( path ) )
		return failure( "Required module is unavailable: " + module + requirement, suffix.empty() );
	if ( !package.empty() )
	{
		const auto selected = state.loaded.try_emplace( id, ModuleState::LoadedModule{ package } );
		if ( selected.first->second.path != package )
			return failure( "Conflicting module versions requested for " + id, false );
		if ( suffix.empty() && !request.length ) selected.first->second.default_requests[newest] = true;
	}
	if ( !state.running.insert( path ).second )
		return failure( "Circular module loading: " + module, false );

	const auto slash_pos = path.find_last_of( "/\\" );
	dir = path.substr( 0, slash_pos+1 );
	file = path.substr( slash_pos+1 );
	Sqrat::Table fe( Sqrat::RootTable().GetSlot( _SC("fe") ) );
	auto previous_dir = fe.GetSlot( _SC("module_dir") );
	auto previous_file = fe.GetSlot( _SC("module_file") );
	fe.SetValue( _SC("module_dir"), dir );
	fe.SetValue( _SC("module_file"), file );
	std::string error;
	++state.depth;
	run_script( dir, file, true, &error );
	state.running.erase( path );
	if ( --state.depth )
	{
		fe.Bind( _SC("module_dir"), previous_dir );
		fe.Bind( _SC("module_file"), previous_file );
	}
	if ( !error.empty() ) return failure( "Error loading module " + module + requirement + "\n" + error, false );
	sq_pushbool( vm, SQTrue );
	return 1;
}

#ifdef USE_LIBCURL
bool FeVM::get_url( const char *url, const char *path )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );
	std::string script_path;
	int script_id = fev->get_script_id();
	if ( script_id < 0 )
		fev->m_feSettings->get_path( FeSettings::Current, script_path );
	else
		fev->m_feSettings->get_plugin_full_path( script_id, script_path );

	std::string file_url = url;
	std::string file_path = path;
	if ( is_relative_path( file_path )) file_path = script_path + file_path;
	if ( !script_write_allowed( vm, file_path.c_str() ) ) return false;
	FeNetTask my_task( file_url, file_path, FeNetTask::SpecialFileTask );
	return my_task.do_task();
}
#endif

void FeVM::print_to_console( const char *str )
{
	FeLog() << str << std::endl;
}


bool FeVM::cb_plugin_command( const char *command,
		const char *args,
		Sqrat::Object obj,
		const char *fn )
{
	Sqrat::Function func( obj, fn );
	return run_program( clean_path( command ),
				args, "", my_callback, (void *)&func );
}

bool FeVM::cb_plugin_command( const char *command,
		const char *args,
		const char *fn )
{
	Sqrat::RootTable rt;
	return cb_plugin_command( command, args, rt, fn );
}

bool FeVM::cb_plugin_command( const char *command, const char *args )
{
	return run_program( clean_path( command ), args, "" );
}

bool FeVM::cb_plugin_command_bg( const char *command, const char *args )
{
	return run_program( clean_path( command ), args, "", NULL, NULL, false );
}

const char *FeVM::cb_path_expand( const char *path )
{
		static std::string internal_str;

		internal_str = absolute_path( clean_path( path ) );
		return internal_str.c_str();
}

bool FeVM::cb_path_test( const char *path, int flag )
{
	std::string p( path );

	switch ( flag )
	{
	case IsFileOrDirectory:
		return check_path( p ) & ( IsFile | IsDirectory );

	case IsFile:
		return check_path( p ) & IsFile;

	case IsDirectory:
		return check_path( p ) & IsDirectory;

	case IsRelativePath:
		return is_relative_path( p );

	case IsSupportedArchive:
		return is_supported_archive( p );

	case IsSupportedMedia:
		return FeMedia::is_supported_media_file( p );

	default:
		FeLog() << "Error, unrecognized path_test flag: " << flag << std::endl;
		return false;
	}
}

time_t FeVM::cb_get_file_mtime( const char *file )
{
	return get_file_mtime( file );
}

bool FeVM::cb_set_file_mtime( const char *file, time_t mtime )
{
	return script_write_allowed( Sqrat::DefaultVM::Get(), file ) && set_file_mtime( file, mtime );
}

bool FeVM::cb_copy_file( const char *src, const char *dst )
{
	return script_write_allowed( Sqrat::DefaultVM::Get(), dst ) && copy_file( src, dst );
}

const char *FeVM::cb_read_file( const char *src )
{
	static std::string content;
	if ( !read_file_content( src, content ) ) content.clear();
	return content.c_str();
}

bool FeVM::cb_write_file( const char *dst, const char *content )
{
	return script_write_allowed( Sqrat::DefaultVM::Get(), dst ) && write_file_content( dst, content );
}

bool FeVM::cb_append_file( const char *dst, const char *content )
{
	return script_write_allowed( Sqrat::DefaultVM::Get(), dst ) && append_file_content( dst, content );
}

Sqrat::Array FeVM::cb_get_dir( const char *path )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();

	std::string full_path;
	if ( is_relative_path( path ) )
	{
		// Get the script directory for relative paths
		Sqrat::Table fe( Sqrat::RootTable().GetSlot( _SC("fe") ) );
		Sqrat::Object script_dir = fe.GetSlot( _SC("script_dir") );
		fe_get_object_string( vm, script_dir.GetObject(), full_path );
		full_path += path;
	}
	else
	{
		full_path = path;
	}

	std::vector<std::string> res;

	// If we are given a directory, return the contents of the directory
	if ( directory_exists( full_path ))
		get_basename_from_extension( res, full_path, "", false );
	else if ( is_supported_archive( full_path ))
		fe_zip_get_dir( full_path.c_str(), res );

	Sqrat::Array retval( vm );
	for ( std::vector<std::string>::iterator itr = res.begin(); itr != res.end(); ++itr )
		retval.Append( (*itr).c_str() );

	return retval;
}

bool FeVM::cb_make_dir( const char *path )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();

	std::string full_path;
	if ( is_relative_path( path ))
	{
		Sqrat::Table fe( Sqrat::RootTable().GetSlot( _SC("fe") ));
		Sqrat::Object script_dir = fe.GetSlot( _SC("script_dir") );
		fe_get_object_string( vm, script_dir.GetObject(), full_path );
		full_path += path;
	}
	else
		full_path = path;

	full_path = clean_path( full_path );
	if ( !script_write_allowed( vm, full_path.c_str() ) ) return false;

#ifdef SDL_PLATFORM_WINDOWS
	std::wstring wide_path = nowide::widen( full_path );

	if ( CreateDirectoryW( wide_path.c_str(), NULL ) != 0 )
		return true;

	DWORD error = GetLastError();
	if ( error == ERROR_ALREADY_EXISTS )
	{
		DWORD attrs = GetFileAttributesW( wide_path.c_str() );
		if ( attrs != INVALID_FILE_ATTRIBUTES && ( attrs & FILE_ATTRIBUTE_DIRECTORY ))
			return true;
	}

	FeLog() << "Failed to create directory: " << full_path << " (error: " << error << ")" << std::endl;
	return false;
#else
	mode_t mode = 0755; // rwxr-xr-x permissions

	if ( mkdir( full_path.c_str(), mode ) == 0 )
		return true;

	if ( errno == EEXIST )
	{
		struct stat st;
		if ( stat( full_path.c_str(), &st ) == 0 && S_ISDIR( st.st_mode ))
			return true;
	}

	FeLog() << "Failed to create directory: " << full_path << " (error: " << errno << ")" << std::endl;
	return false;
#endif
}

const char *FeVM::cb_get_game_info( int index, int offset, int filter_offset )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	if (( index > FeRomInfo::LAST_INDEX+3 ) || ( index < 0 ))
	{
		// TODO: the better thing to do would be to raise a squirrel error here
		//
		FeLog() << "get_game_info(): index out of range" << std::endl;
		return "";
	}

	static std::string retval;
	retval.clear();

	switch ( index )
	{
	case FeRomInfo::LAST_INDEX:
		{
			std::string emu_name = fev->m_feSettings->get_rom_info( filter_offset, offset, FeRomInfo::Emulator );
			FeEmulatorInfo *emu = fev->m_feSettings->get_emulator( emu_name );

			retval.clear();
			if ( emu )
				retval = emu->get_info( FeEmulatorInfo::System );

		}
		break;

	case FeRomInfo::LAST_INDEX+1: // Overview
		{
			int filter_index = fev->m_feSettings->get_filter_index_from_offset( filter_offset );

			fev->m_feSettings->get_game_overview_absolute( filter_index,
				fev->m_feSettings->get_rom_index( filter_index, offset ),
				retval );

		}
		break;

	case FeRomInfo::LAST_INDEX+2: // IsPaused
		if ( fev->m_window.has_running_process() && fev->m_feSettings->is_last_launch( filter_offset, offset ) )
			retval = "1";
		break;

	case FeRomInfo::LAST_INDEX+3: // SortValue
		{
			FeRomInfo::Index sort_by;
			bool reverse_sort;
			int list_limit;

			fev->m_feSettings->get_current_sort( sort_by, reverse_sort, list_limit );

			retval = fev->m_feSettings->get_rom_info( filter_offset, offset,
				( sort_by == FeRomInfo::LAST_INDEX ) ? FeRomInfo::Title : sort_by );
		}
		break;

	default:
		retval = fev->m_feSettings->get_rom_info( filter_offset, offset, (FeRomInfo::Index)index );
		break;
	}

	return retval.c_str();
}

const char *FeVM::cb_get_game_info( int index, int offset )
{
	return cb_get_game_info( index, offset, 0 );
}

const char *FeVM::cb_get_game_info( int index )
{
	return cb_get_game_info( index, 0, 0 );
}

//
// Updates game info using the most convenient method
// - No transitions or updates are called after the update
// - The user must manually signal a reload to fetch the updated info
//
bool FeVM::cb_set_game_info( int index, const char *value, int offset, int filter_offset )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	if (( index >= FeRomInfo::FileIsAvailable ) || ( index < 0 ))
	{
		// TODO: the better thing to do would be to raise a squirrel error here
		FeLog() << "set_game_info(): index out of range" << std::endl;
		return false;
	}

	// Exit early if no change
	std::string value_str = as_str( value );
	FeRomInfo *original = fev->m_feSettings->get_rom_offset( filter_offset, offset );
	if ( !original )
		return false;

	if ( original->get_info( (FeRomInfo::Index)index ) == value_str )
		return true;

	if ( (FeRomInfo::Index)index == FeRomInfo::Tags )
		fev->m_feSettings->replace_tags_offset( value_str, filter_offset, offset );
	else if ( (FeRomInfo::Index)index == FeRomInfo::Favourite )
		fev->m_feSettings->set_fav_offset( value_str == "1" || value_str == "true", filter_offset, offset );
	else if ( FeRomInfo::isStat( (FeRomInfo::Index)index ) )
	{
		original->set_info( (FeRomInfo::Index)index, value_str );
		fev->m_feSettings->update_stats_offset( 0, 0, filter_offset, offset );
	}
	else
	{
		// updating all other rom info is SLOW
		FeRomInfo replacement( *original );
		replacement.set_info( (FeRomInfo::Index)index, value );
		fev->m_feSettings->update_romlist_after_edit( *original, replacement );
	}

	return true;
}

bool FeVM::cb_set_game_info( int index, const char *value, int offset )
{
	return cb_set_game_info( index, value, offset, 0 );
}

bool FeVM::cb_set_game_info( int index, const char *value )
{
	return cb_set_game_info( index, value, 0, 0 );
}

const char *FeVM::cb_get_art( const char *art, int index_offset, int filter_offset, int art_flags )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );
	FeSettings *fes = fev->m_feSettings;
	int filter_index = fes->get_filter_index_from_offset( filter_offset );

	FeRomInfo *rom = fes->get_rom_absolute( filter_index,
			fes->get_rom_index( filter_index, index_offset ) );

	static std::string retval;
	retval.clear();

	if ( !rom )
		return retval.c_str();

	std::vector<std::string> vid_list, image_list;
	fes->get_best_artwork_file(
			*rom,
			art,
			vid_list,
			image_list,
			(art_flags&AF_ImagesOnly) );

	if ( art_flags&AF_FullList )
	{
		std::vector<std::string>::iterator itr;
		if ( !(art_flags&AF_ImagesOnly) &&  !vid_list.empty() )
		{
			for ( itr=vid_list.begin(); itr!=vid_list.end(); ++itr )
			{
				if ( !retval.empty() )
					retval += ";";

				// see note below re: need for absolute path
				retval += absolute_path( *itr );
			}
		}
		else
		{
			for ( itr=image_list.begin(); itr!=image_list.end(); ++itr )
			{
				if ( !retval.empty() )
					retval += ";";

				// see note below re: need for absolute path
				retval += absolute_path( *itr );
			}
		}
	}
	else
	{
		if ( !(art_flags&AF_ImagesOnly) &&  !vid_list.empty() )
			retval = vid_list.front();
		else if ( !image_list.empty() )
			retval = image_list.front();

		// We force our return value to an absolute path, to work
		// around the frontends tendency to assume that relative
		// paths are relative to the layout directory.
		//
		// We are almost certain that is not the case here...
		//
		retval = absolute_path( retval );
	}

	return retval.c_str();
}

const char *FeVM::cb_get_art( const char *art, int index_offset, int filter_index )
{
	return cb_get_art( art, index_offset, filter_index, AF_Default );
}

const char *FeVM::cb_get_art( const char *art, int index_offset )
{
	return cb_get_art( art, index_offset, 0, AF_Default );
}

const char *FeVM::cb_get_art( const char *art )
{
	return cb_get_art( art, 0, 0, AF_Default );
}

Sqrat::Table FeVM::cb_get_input_mappings()
{
	Sqrat::Table retval;
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );
	FeSettings *fes = fev->m_feSettings;
	std::vector<FeMapping> mappings;
	fes->get_input_mappings( mappings );

	for ( auto mapping : mappings ) {
		std::string signal = FeInputMap::commandStrings[mapping.command];
		Sqrat::Array keys( vm );
		for ( auto input : mapping.input_list )
			keys.Append( input );
		retval.SetValue( scsqchar( signal ), keys );
	}

	return retval;
}

Sqrat::Table FeVM::cb_get_general_config()
{
	Sqrat::Table retval;
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );
	FeSettings *fes = fev->m_feSettings;

	int i = 0;
	while ( FeSettings::configSettingStrings[i] != NULL )
	{
		std::string key = FeSettings::configSettingStrings[i];
		std::string value = fes->get_info( i );
		retval.SetValue( key.c_str(), value.c_str() );
		i++;
	}

	retval.SetValue( _SC("image_cache_mbytes"), fes->get_info( FeSettings::CacheMBytes ) );

	return retval;
}

Sqrat::Table FeVM::cb_get_config()
{
	Sqrat::Object uConfig = Sqrat::RootTable().GetSlot( "UserConfig" );
	if ( uConfig.IsNull() )
		return NULL;

	Sqrat::Table retval;
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	Sqrat::Object::iterator it;
	while ( uConfig.Next( it ) )
	{
		std::string key, value;
		fe_get_object_string( vm, it.getKey(), key );

		// use the default value from the script if a value has
		// not already been configured
		//
		if ( !fev->m_script_cfg || !fev->m_script_cfg->get_param( key, value ) )
		{
			fe_get_object_string( vm, it.getValue(), value );
		}

		retval.SetValue( key.c_str(), value.c_str() );
	}

	return retval;
}

void FeVM::cb_set_config( Sqrat::Table config )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );
	FeSettings *fes = fev->m_feSettings;

	int display_index = fes->get_current_display_index();
	FeDisplayInfo *display = NULL;
	FeLayoutInfo *layout = NULL;

	if ( display_index < 0 )
	{
		// Displays Menu
		display = NULL;
		if ( !fes->has_custom_displays_menu() ) return;
		layout = &fes->get_layout_config( fes->get_info( FeSettings::MenuLayout ) );
	}
	else
	{
		display = fes->get_display( display_index );
		layout = &fes->get_layout_config( display->get_info( FeDisplayInfo::Layout ) );
	}

	Sqrat::Object::iterator it;
	while ( config.Next( it ) )
	{
		std::string key;
		std::string value;
		fe_get_object_string( vm, it.getKey(), key );
		fe_get_object_string( vm, it.getValue(), value );
		layout->set_param( key, value );
	}

	fes->save();
}

void FeVM::cb_signal( const char *sig )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );

	//
	// Prevent signal processing when the overlay is on
	//
	if ( fev->m_overlay->overlay_is_on() )
		return;

	FeInputMap::Command c = FeInputMap::string_to_command( sig );
	if ( c != FeInputMap::LAST_COMMAND )
	{
		//
		// Post the command so it can be handled the next time we are processing events...
		//
		fev->post_command( c );
		return;
	}

	FeLog() << "Error, unrecognized signal: " << sig << std::endl;
}

void FeVM::cb_set_display( int idx, bool stack_previous, bool reload )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );
	FeSettings *fes = fev->m_feSettings;

	if ( idx >= fes->displays_count() )
		idx = fes->displays_count()-1;
	if ( idx < 0 )
		idx = 0;
	FeNavigationRequest request{ FeNavigationRequest::DisplayIndex, idx };
	request.stack_previous = stack_previous;
	request.reload = reload;
	if ( fev->queue_navigation( std::move( request ) ) ) return;

	if ( fes->set_display( idx, stack_previous ) || reload )
	{
		// Updating filters here allows `set_display` to be run in a tight-loop for romlist parsing
		Sqrat::Table fe( Sqrat::RootTable().GetSlot( _SC("fe") ) );
		fev->update_filters_binding( fe );
		fev->post_command( FeInputMap::ReloadLayout );
	}
	else
		fev->update_to_new_list( 0, true );
}

void FeVM::cb_set_display( int idx, bool stack_previous  )
{
	cb_set_display( idx, stack_previous, true );
}


void FeVM::cb_set_display( int idx )
{
	cb_set_display( idx, false, true );
}

int FeVM::cb_get_display_size( FeDisplayInfo *display )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );
	return display ? fev->m_feSettings->get_display_size( *display ) : -1;
}

const char *FeVM::cb_get_text( const char *t, int index_offset, int filter_offset )
{
	HSQUIRRELVM vm = Sqrat::DefaultVM::Get();
	FeVM *fev = (FeVM *)sq_getforeignptr( vm );
	FeSettings *fes = fev->m_feSettings;

	std::string translation = _( t );
	fes->do_text_substitutions( translation, filter_offset, index_offset);

	static std::string retval;
	retval = translation;
	return retval.c_str();
}

const char *FeVM::cb_get_text( const char *t, int index_offset )
{
	return cb_get_text( t, index_offset, 0 );
}

const char *FeVM::cb_get_text( const char *t )
{
	return cb_get_text( t, 0, 0 );
}

const char *FeVM::cb_get_clipboard()
{
	// NOTE: squirrel requires "const char *" return types
	// however, returning a c_str() value is dangerous since the string it points to gets destroyed
	// the workaround is to use a static string
	static std::string retval;
	retval = clipboard_get_content();
	return retval.c_str();
}

void FeVM::cb_set_clipboard( const char *value )
{
	clipboard_set_content( as_str( value ) );
}

const char *FeVM::cb_json_stringify( const Sqrat::Object obj )
{
	// Use our custom json strigify
	static std::string json;
	json = sq_obj_to_json( obj.GetObject() );
	return json.c_str();
}

Sqrat::Object FeVM::cb_json_parse( const char *value )
{
	// Squirrel accepts JSON, so attempt to assign it to a temp var and return it
	std::string temp = temp_id();
	sq_run_code( "try { " + temp + " <- " + value + " } catch (err) { " + temp + " <- null }" );
	Sqrat::Object obj = Sqrat::RootTable().GetSlot( scsqchar( temp ) );
	sq_run_code( "try { delete " + temp + " } catch (err) {}" );
	return obj;
}

// Draw the default layout when the user layout is empty
void FeVM::init_with_default_layout()
{
	float flw = m_layoutSize.x;
	float flh = m_layoutSize.y;

	// Background movie artwork
	FeImage *img = cb_add_artwork( "snap", 0, 0, flw, flh );
	img->setColor( Color( 255, 255, 255, 70 ) );

	// Game listbox
	cb_add_listbox( 0, 0, flw, flh );
}

void FeVM::set_audio_loudness( bool enabled )
{
	// Call base class to update audio normalisers in FeMusic and FeImage
	FePresent::set_audio_loudness( enabled );

	if ( auto normaliser = m_ambient_sound.get_audio_effects().get_normaliser() )
		normaliser->set_enabled( enabled );
}
