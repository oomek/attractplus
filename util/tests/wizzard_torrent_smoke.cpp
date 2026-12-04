#include "fe_overlay.hpp"
#include "fe_settings.hpp"
#include "fe_sound.hpp"
#include "fe_vm.hpp"
#include "fe_window.hpp"
#include "fe_wizzard.hpp"

#include <chrono>
#include <filesystem>
#include <string_view>
#include <thread>

int main( int argc, char **argv )
{
	if ( argc != 4 && ( argc != 5 || std::string_view( argv[4] ) != "--two-transfers" ) ) return 2;

	FeSettings settings( argv[1] );
	settings.load();
	FeEmulatorInfo *fixture = settings.create_emulator( "torrent-fixture", "" );
	fixture->process_setting( "rompath", argv[2], "fixture" );
	fixture->process_setting( "romext", ".zip", "fixture" );
	// Production restores only from configured emulator roots.
	const auto emulators = std::filesystem::u8path( settings.get_user_dir() ) / "emulators";
	std::filesystem::create_directories( emulators );
	fixture->save( ( emulators / "torrent-fixture.cfg" ).u8string() );

	FeWindow window( settings );
	FeSoundSystem sound( &settings );
	FeVM vm( settings, window, sound.get_ambient_sound(), false );
	FeOverlay overlay( window, settings, vm, sound );
	vm.set_overlay( &overlay );
	vm.start_wizzard( argv[3] );
	if ( !vm.wizzard_menu() ) return 3;

	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds( argc == 5 ? 18 : 8 );
	while ( vm.wizzard_menu() && std::chrono::steady_clock::now() < deadline )
	{
		vm.wizzard_menu()->tick();
		std::this_thread::sleep_for( std::chrono::milliseconds( 50 ) );
	}
	return 0;
}
