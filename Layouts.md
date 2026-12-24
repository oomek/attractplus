# <img src="https://github.com/oomek/attractplus/blob/master/resources/images/Logo.png?raw=true" width="40" align="left"> Attract-Mode Plus Coding Reference

> Get the [_AM+ Squirrel_][extension] extension for VS Code
> <br><sup><sub>A suite of support tools to enhance your AM+ development experience. Code completions, highlighting, linting, formatting, and more!</sub></sup>

[extension]: https://marketplace.visualstudio.com/items?itemName=chadnaut.am-squirrel

## Contents

> Features unique to Attract-Mode Plus are marked with a 🔶 symbol.

-  [Overview](#overview)
   -  [Layout](#layout)
   -  [Intro](#intro)
   -  [Screensaver](#screensaver)
   -  [Plugin](#plugin)
   -  [Wizzard script](#wizzard-script)
   -  [Module](#module)
   -  [Squirrel Language](#squirrel-language)
-  [Common Structures](#common-structures)
   -  [Magic Tokens](#magic-tokens)
   -  [User Config](#user-config)
   -  [Grid coordinates](#grid-coordinates)
   -  [Drawable style scaling](#drawable-style-scaling)
   -  [Drawable stencils](#drawable-stencils)
-  [Functions](#functions)
   -  [`fe.add_image()`](#feadd_image)
   -  [`fe.add_artwork()`](#feadd_artwork)
   -  [`fe.add_surface()`](#feadd_surface)
   -  [`fe.add_group()`](#feadd_group)
   -  [`fe.add_clone()`](#feadd_clone)
   -  [`fe.add_text()`](#feadd_text)
   -  [`fe.add_listbox()`](#feadd_listbox)
   -  [`fe.add_rectangle()`](#feadd_rectangle-) 🔶
   -  [`fe.add_shader()`](#feadd_shader)
   -  [`fe.compile_shader()`](#fecompile_shader-) 🔶
   -  [`fe.add_sound()`](#feadd_sound)
   -  [`fe.add_music()`](#feadd_music-) 🔶
   -  [`fe.add_ticks_callback()`](#feadd_ticks_callback)
   -  [`fe.add_transition_callback()`](#feadd_transition_callback)
   -  [`fe.get_game_info()`](#feget_game_info)
   -  [`fe.set_game_info()`](#feset_game_info) 🔶
   -  [`fe.get_art()`](#feget_art)
   -  [`fe.get_input_state()`](#feget_input_state)
   -  [`fe.get_input_pos()`](#feget_input_pos)
   -  [`fe.signal()`](#fesignal)
   -  [`fe.set_display()`](#feset_display)
   -  [`fe.add_signal_handler()`](#feadd_signal_handler)
   -  [`fe.remove_signal_handler()`](#feremove_signal_handler)
   -  [`fe.do_nut()`](#fedo_nut)
   -  [`fe.load_module()`](#feload_module)
   -  [`fe.plugin_command()`](#feplugin_command)
   -  [`fe.plugin_command_bg()`](#feplugin_command_bg)
   -  [`fe.get_input_mappings()`](#feget_input_mappings-) 🔶
   -  [`fe.get_general_config()`](#feget_general_config-) 🔶
   -  [`fe.get_config()`](#feget_config)
   -  [`fe.set_config()`](#feset_config) 🔶
   -  [`fe.get_text()`](#feget_text)
   -  [`fe.get_url()`](#feget_url-) 🔶
   -  [`fe.log()`](#felog-) 🔶
-  [Objects and Variables](#objects-and-variables)
   -  [`fe.ambient_sound`](#feambient_sound)
   -  [`fe.layout`](#felayout)
   -  [`fe.grid`](#fegrid)
   -  [`fe.plugin`](#feplugin)
   -  [`fe.list`](#felist)
   -  [`fe.cache`](#fecache)
   -  [`fe.overlay`](#feoverlay)
   -  [`fe.obj`](#feobj)
   -  [`fe.displays`](#fedisplays)
   -  [`fe.filters`](#fefilters)
   -  [`fe.monitors`](#femonitors)
   -  [`fe.script_dir`](#fescript_dir)
   -  [`fe.script_file`](#fescript_file)
   -  [`fe.module_dir`](#femodule_dir)
   -  [`fe.nv`](#fenv)
-  [Classes](#classes)
   -  [`fe.LayoutGlobals`](#felayoutglobals)
   -  [`fe.Grid`](#fegrid-1)
   -  [`fe.CurrentList`](#fecurrentlist)
   -  [`fe.Cache`](#fecache-1)
   -  [`fe.Overlay`](#feoverlay-1)
   -  [`fe.Display`](#fedisplay)
   -  [`fe.Filter`](#fefilter)
   -  [`fe.Monitor`](#femonitor)
   -  [`fe.Group`](#fegroup)
   -  [`fe.Image`](#feimage)
   -  [`fe.Text`](#fetext)
   -  [`fe.ListBox`](#felistbox)
   -  [`fe.Rectangle`](#ferectangle-) 🔶
   -  [`fe.Sound`](#fesound)
   -  [`fe.Music`](#femusic-) 🔶
   -  [`fe.Shader`](#feshader)
-  [File System Functions](#file-system-functions)
   -  [`fs.path_expand()`](#fspath_expand)
   -  [`fs.path_test()`](#fspath_test)
   -  [`fs.get_file_mtime()`](#fsget_file_mtime-) 🔶
   -  [`fs.set_file_mtime()`](#fsset_file_mtime-) 🔶
   -  [`fs.get_dir()`](#fsget_dir-) 🔶
   -  [`fs.make_dir()`](#fsmake_dir-) 🔶
   -  [`fs.copy_file()`](#fscopy_file-) 🔶
   -  [`fs.read_file()`](#fsread_file-) 🔶
   -  [`fs.write_file()`](#fswrite_file-) 🔶
   -  [`fs.append_file()`](#fsappend_file-) 🔶
-  [Constants](#constants)
-  [Language Extensions](#language-extensions)
   -  [Math](#math-) 🔶
   -  [Vector](#vector-) 🔶
   -  [Easing](#easing-) 🔶
   -  [Animation](#animation-) 🔶

---

## Overview

This reference describes version 4 behavior unless marked **Legacy (version 3)**. Enable it by placing `fe.layout.version = 4` first in each layout or plugin script. Included files and modules use the layout or plugin's version.

### Layout

Layouts define what gets displayed to the user. They consist of a `layout.nut` file and a collection of related resources (images, other scripts, etc.). Layouts are located in the `layouts/` directory, each in its own separate subdirectory or [archive](#language-extensions).

Layouts can have one or more `layout*.nut` files, which may be cycled between using the "Next/Previous Layout" commands.

Use [`fe.grid.set_size()`](#grid-coordinates) to choose the layout's coordinate range. The layout keeps its native pixel dimensions.

```squirrel
fe.layout.version = 4
fe.grid.set_size(100)

// Background movie artwork
local img = fe.add_artwork( "snap", 0, 0, 100, 100 )
img.alpha = 70

// Game listbox
local lb = fe.add_listbox( 0, 0, 100, 100 )
```

> _The default Layout - it doesn't get much simpler than this!_

### Intro

The `Intro` is a Layout that gets run when the frontend first starts, and exits as soon as any action is triggered, such as pressing the select button. The Intro script is located at `intro/intro.nut`.

### Screensaver

The `Screensaver` is a Layout that gets loaded after a user-configured period of inactivity. The Screensaver script is located at `screensaver/screensaver.nut`.

### Plugin

Plugins are Layouts that provide additional features to _every_ Display. Plugins are located in the `plugins/` directory, in a single `.nut` file, or in their own subdirectory (or archive) with a file named `plugin.nut`.

### Wizzard script

Pass an external `.nut` file or HTTP/HTTPS URL with `--wizzard` or `-z`. AM+ runs its top-level code once when the window opens and adds the filename without `.nut` at the top of Configure. The script keeps its state across layout and configuration reloads. Local and URL-loaded scripts have the same API. Run only scripts and URLs you trust.

-  `wizzard_menu()` is optional. Return an array of tables with a `label` and an optional `action` function or `items` array for a submenu. AM+ calls `wizzard_menu()` when you open the entry and supplies Back at every level. Actions without a pill take no arguments. A submenu may provide an optional `on_back` function that takes no arguments and runs when its Back row is chosen or the Back input is pressed. Return `"stay"` to keep the submenu open, `"root"` to return to the Wizzard root, or nothing to go back normally.
-  Set `items` to a function returning an array to build a submenu when it opens. A row with only a `label` displays information. A boolean `selected` displays a pill, and on an action row the callback receives the toggled value. Return `"root"` from an action to return to the main Wizzard menu.
-  `wizzard_tick(elapsed_ms)` is optional. It runs on the frontend thread and receives milliseconds since the script started. Return promptly so the frontend can process input and redraw.
-  `fe.overlay.list_dialog(options, title)` is available at startup and in menu actions. Pass an array of options and a title. The dialog returns the selected index, or `-1` on Back.
-  Wizzard scripts can use the normal `fe.add_signal_handler()` and `fe.remove_signal_handler()` signatures. Wizzard handlers receive frontend signals before layout and plugin handlers. Return `true` to consume a signal, or `false` to pass it on. Configure dialogs keep handling their own input.
-  Wizzard scripts can call `fe.wizzard.get_selection()`. It returns null when no game is selected, or a table with `name`, `title`, `emulator`, `romlist`, `paused` and `opens_clone_group`. When the emulator has ROM paths and extensions configured, `rom_available` reports an exact file or directory match on disk, without using cached availability.
-  Wizzard scripts can use `fe.log()`, `fe.plugin_command_bg()`, `FeConfigDirectory`, and `FeUserDirectory`.
-  `fe.wizzard.progress(title, detail, percent)` shows progress and returns false if the user cancels. Call `fe.wizzard.get_text(url)` after starting progress to read an HTTP or HTTPS response. It throws on cancellation or request failure.
-  `fe.wizzard.set_status_text(text)` sets temporary status text in the top-right corner without opening a dialog. Pass an empty string to clear it.
-  `fe.wizzard.run_progress(title, detail, callback)` opens a cancellable wizard progress dialog. The callback receives elapsed wizard time in milliseconds and returns true to continue or false to finish. Call `fe.wizzard.progress(title, detail, percent)` inside it to update the dialog; pass `-1` to show a phase without a percentage. `run_progress` returns false if cancelled. The callback should do only short, non-blocking work.
-  AM+ exposes `fe.wizzard.torrent`. `start(bytes, members[, expected_v1_infohash])` takes raw .torrent metadata and exact, slash-separated payload paths (including the torrent root for multi-file torrents), and returns a job ID. The optional 40-character hex v1 infohash must match the metadata. `status(id)` returns the state, download rate in bytes per second, peer count and file progress. The job-wide counters wanted_bytes and received_bytes cover the full pieces needed by the selection, including received blocks in pieces that are not yet verified. Files receive a `staged_path` when the selected transfer is ready. `close(id)` cancels or releases the job and discards its staging.
-  With libcurl, `fe.wizzard.torrent.fetch(url)` starts a bounded background HTTP(S) request and returns a request ID. `fetch_status(id)` returns `{state="loading"}`, `{state="ready", bytes=...}` or `{state="error", error=...}`. `fetch_close(id)` releases the result or cancels the request. The bytes may contain NULs.
   Local Wizzards can also pass a v1 magnet URI to fetch torrent metadata from peers without selecting any files.
-  `fe.wizzard.torrent.rom_exists(emulator, name)` checks the given relative ROM name against that emulator's configured ROM paths and extensions. `publish(id, member, emulator, name, extension)` copies a ready, selected member to the first configured ROM folder (a fixed folder, not a `[name]` path), using an extension listed for that emulator. It creates needed subfolders, never overwrites an existing file, and leaves the staged copy until `close(id)`. This API never launches a game.
-  For a locally loaded Wizzard, `fe.wizzard.get_selection(true)` includes the selected emulator's `executable`, `args` and `workdir` when configured. This includes per-game executable and argument overrides. Arguments still contain launch tokens. When an exact ROM match is available, `rom_path` contains its path.
-  Locally loaded Wizzards can use `fe.wizzard.read_config(path)` to read an absolute `.cfg` or `.opt` file up to 1 MiB. It returns null when the file is absent.
-  With libcurl and libarchive, local Wizzards can call `fe.wizzard.read_catalog(bytes, sha256, prefix)` to verify a gzip catalog and read its `source`, `assets` and `releases`. The prefix filters asset and release IDs. Pass a fourth argument to cache the verified catalog by name. Use the same name with empty bytes and checksum to read the cached catalog, or get null if unavailable.
   Each asset includes `member_hash`, the SHA-256 of its sorted, unique SHA-1 strings joined without separators. Pass it as the optional last argument to `fe.wizzard.torrent.publish` or the `publish_missing` worker command to verify a ZIP before installation.
   For a local Wizzard, `publish_missing` also accepts the previous member hash after the expected hash for a ZIP under `MAME/`. It replaces the old ZIP only if both hashes match their respective files.
-  `fe.wizzard.mame_info()` returns the saved MAME executable and version, or null before setup. Pass a software list name for compatible machines and their filters, or an empty string for arcade ROM hashes. Pass a second argument with the release short name to get its sorted, unique SHA-1 values in `hashes`.
-  `fe.wizzard.mame_info("")` also returns `dependencies` mapping machines to BIOS and device ROM sets, and `requirements` mapping those sets and software list hosts to their SHA-1 values. `fe.wizzard.mame_info("", machine).dependencies` lists the sets for one machine.
   Machine and software list queries include `disks` keyed by release, mapping each required disk name to its SHA-1. `disk_titles` contains available machine descriptions.
   AM+ saves each Wizzard's cache under `user/cache/` using its lowercase name, for example `user/cache/minerva/`. MAME machine and software list data are reused until the MAME version changes.
-  `fe.wizzard.set_launch_system(emulator, name, system)` sets `LaunchSystem` in memory for the selected release with a launch profile. An optional fourth argument sets `LaunchName`, returned as `launch_name` by `get_selection()`. For arcade games pass an empty system and the machine name.
-  `fe.wizzard.verify_roms(emulator, names, hashes)` checks ZIP contents and CHD header SHA-1 values under the emulator's ROM paths. Pass relative names without the ZIP extension and include the CHD extension. It returns true when all required SHA-1 hashes are present. With an optional fourth argument of true, a mismatch returns each ZIP member hash or CHD header digest in input order.
-  `fe.wizzard.read_chds(key, bytes, info_hash)` reads a compressed CHD DAT and returns the torrent info hash and a `paths` table indexed by disk SHA-1. Keys starting with `software-` include the software list prefix in the index. Pass empty bytes and hash to reuse the cached catalog or get null on a cache miss.
   Pass true as the fourth argument for a dir2dat archive. The result includes a `files` table indexed by relative path with `size` and `sha1` strings for each CHD.
   For files under `MAME/`, include `.chd` in the relative name. Pass the expected CHD header SHA-1 or `[header_sha1, file_sha1]` to `torrent.publish` or `publish_missing`. A local Wizzard can supply the previous file SHA-1 after the pair to replace a damaged CHD only if it is unchanged.
-  `fe.wizzard.torrent.rom_scan(emulator, names)` checks up to 256 relative ROM names on a worker. Poll `rom_scan_take(id)` for an ordered boolean array. A local Wizzard can pass true as the third scan argument to get full file SHA-1 strings for existing CHDs under `MAME/`. Pass true as the fourth argument for ZIP member hashes under `MAME/`. A null result means pending. `rom_scan_close(id)` cancels without waiting.
-  `fe.wizzard.torrent.submit(command, args)` schedules a command on a worker-owned torrent session. Poll `take(id)` for a table with a `value` field, or `null` when pending. `forget(id)` drops a result without cancelling the command. Worker job IDs belong to that session and must be used with subsequent worker commands.
-  `fe.wizzard.torrent.focus(job, member)` prioritizes a torrent member, selecting it if necessary. Pass `null` to restore normal priorities without discarding progress. A member's `ready` flag from `torrent.status(job)` means its contents are hash-checked and flushed to disk, so it can be published before other members finish.
-  `fe.wizzard.torrent.set_paused(job, paused)` pauses or resumes a torrent without closing the job or discarding staged files.
-  Poll `torrent.fetch_status(id, false)` to check whether a fetch is ready without copying its response into the script. Use `submit("resolve", [fetch_id, infohash, paths])` to hand completed torrent metadata to the worker. It validates the v1 hash and returns only matched relative paths with member names and sizes. `resolve_cached` takes an infohash and paths; `start_resolved` takes an infohash and selected members. `find_member` takes a worker job ID and a relative path.
-  `start_resolved` accepts an optional rolling flag. In rolling mode, individual verified and flushed members become ready while the job keeps downloading. `find_members(job, paths)` resolves a bounded list within that torrent. `advance(job, added_members, retired_members)` changes the active window without closing the torrent. Retire only verified members; retirement stops reporting their status, not retaining their downloaded data.
-  Locally loaded Wizzards can use `fe.wizzard.torrent.publish_playlist(emulator, name, disks)` to create an M3U in the first configured ROM folder. Pass an ordered array of 2 to 64 relative ROM names without extensions. The emulator must have `.m3u` configured and every disk must already exist in its ROM folders. An identical playlist is reused. The API never replaces a file.
-  `fe.wizzard.torrent.zip_get_dir(job, member)` lists entries in a verified, selected torrent ZIP. `zip_extract_file(job, member, entry)` returns the raw entry bytes as a blob. The ZIP and each extraction are limited to 8 MiB.
-  Locally loaded Wizzards can use `fe.wizzard.torrent.firmware(directory, filename, size, sha1[, job, member])` to check for one firmware file in an existing absolute directory. It returns true for an exact size and lowercase SHA-1 match, false when absent, and throws if an existing file differs. With a verified staged ZIP, a locally loaded Wizzard can ask AM+ to find a byte match and request approval of the full destination before installing. Cancelling returns false. It never replaces a file.
-  `fe.wizzard.get_imports()` returns the saved systems keyed by ID. Each has a `title`, `versions`, and `rows`. `fe.wizzard.save_system(id, title, versions, rows)` creates a Display and romlist or appends new rows to an existing Wizzard system. Use a lowercase ID with letters, digits, or hyphens. Rows contain `name`, `title`, and `clone` strings. Additional string, array, and table fields are stored in `user/config/wizzard.json`. The ID is used for each row's `Emulator` and the romlist filename.
   When `fe.wizzard.refresh_mame` is available, a local Wizzard can pass true as the fifth argument to replace the imported MAME collections in `rows`. Update MAME Collections moves each collection from `MAME/<version>/` to `MAME/` and keeps other collections intact. If both folders exist, the update stops before replacing any files.

```squirrel
function wizzard_menu()
{
    return [
        { label = "About", items = [
            { label = "Show Message", action = function() { fe.overlay.list_dialog(["OK"], "Wizzard") } }
        ] }
    ]
}

fe.overlay.list_dialog(["OK"], "Wizzard")
```

A locally loaded Wizzard can call `fe.wizzard.configure_emulator(system_id, recipes)`
from a menu action. The recipe table may contain `windows`, `macos`, and `linux`
entries. Each entry provides `executable` (the basename), `args` (including
`[romfilename]`, or `[launchname]` with `[rompath]` or `[romdir]`), `romext`, and optional
`system`, `required_file` and `profile` fields.
A required file must be relative to the executable's folder. AM+ asks for
the full executable path, substitutes `[exedir]` in the arguments, and shows
the command for approval before saving. Existing ROM paths and artwork
are kept. Wizzards loaded from a URL cannot configure executable commands.

When `fe.wizzard.shared_rom_files` is present, imported rows can set four
optional romlist fields. Layouts can read them with `fe.game_info()`.

| Imported row | Romlist field | Use |
| --- | --- | --- |
| `rom_file` | `Info.RomFile` | Exact path relative to the emulator's ROM folder, without the extension. Defaults to `Name` for file lookup. |
| `launch_name` | `Info.LaunchName` | Value of `[launchname]` in emulator arguments. Defaults to `[name]`. |
| `launch_system` | `Info.LaunchSystem` | Value of `[launchsystem]` for this release. Empty if omitted. |
| `launch_profile` | `Info.LaunchProfile` | Selects the emulator recipe's `profile` for ROM lookup and launch. Empty uses the default emulator. |

For example, with `Emulator` set to `atari2600` and `LaunchProfile` set to
`mame`, AM+ uses `emulators/atari2600--mame.cfg` for that release.
`[romfilename]` resolves the physical file. `[romdir]` is its containing
folder with a trailing separator. Statistics and artwork still
use the original `Emulator` and `Name`, even when releases share a file.

### Module

Modules are shared Squirrel libraries loaded with [`fe.load_module()`](#feload_module). Official releases use `core/modules/<name>/<version>/module.nut`. Custom modules in `user/modules/` can use the same structure, a single `.nut` file, or a folder containing `module.nut`.

---

## Squirrel Language

Attract-Mode Plus Layouts are written in [Squirrel](http://www.squirrel-lang.org/), a high level imperative, object-oriented programming language. Squirrel's syntax is similar to C/C++/Java, but the language has a very dynamic nature like Python/Lua. For more information on programming in Squirrel consult the following resources:

-  [Squirrel 3.0 Reference Manual](http://www.squirrel-lang.org/doc/squirrel3.html)
-  [Squirrel 3.0 Standard Library Manual](https://web.archive.org/web/20210730072847/http://www.squirrel-lang.org/doc/sqstdlib3.html)
-  [Introduction to Squirrel Programming](https://github.com/mickelson/attract/wiki/Introduction-to-Squirrel-Programming)
-  [AM+ Squirrel VSCode Extension][extension]

---

## Common Structures

### Magic Tokens

[`fe.Image`](#feimage) names, as well as the messages displayed by [`fe.Text`](#fetext) and [`fe.Listbox`](#felistbox) objects, can contain one or more _Magic Tokens_. _Magic Tokens_ are enclosed in square brackets, and the frontend automatically updates them as the user navigates the layout. For example, a Text message set to `"[Title]"` will be automatically updated with the appropriate game's Title.

```squirrel
// A Text element that displays the current game's Title as well as it's List position
fe.add_text( "[Title] - [ListEntry] of [ListSize]", 0, 0, 400, 20 )
```

The following _Magic Tokens_ are supported:

-  List
   -  `[DisplayName]` - The name of the Display
   -  `[DisplaySize]` - The number of items after applying the display's global filter. With Group Clones enabled, each clone group counts once. In the Displays Menu, the count is for the display on that row. Expands to an empty string on the Exit row or when the count is unavailable.
   -  `[FilterName]` - The name of the Filter
   -  `[ListSize]` - The number of items in the list
   -  `[SortName]` - The attribute the list was sorted by
   -  `[Search]` - The search rule applied to the list
-  Game
   -  `[Name]` - The short name of the game
   -  `[Title]` - The formatted name of the game
   -  `[TitleLetter]` - The capitalised first letter of the formatted name of the game
   -  `[TitleFull]` - The full pre-formatted name of the game
   -  `[Emulator]` - The emulator to use for the game
   -  `[CloneOf]` - The short name of the game's parent
   -  `[Year]` - The year for the game
   -  `[Manufacturer]` - The manufacturer of the game
   -  `[Category]` - The category for the game
   -  `[Players]` - The number of players for the game
   -  `[Rotation]` - The display rotation for the game
   -  `[Control]` - The primary control for the game
   -  `[Status]` - The emulation status for the game
   -  `[DisplayCount]` - The number of displays used by the game
   -  `[DisplayType]` - The display type for the game
   -  `[AltRomname]` - The alternative rom name for the game
   -  `[AltTitle]` - The alternative title for the game
   -  `[Extra]` - The extra information for the game
   -  `[Buttons]` - The number of buttons used by the game
   -  `[Series]` - The series the game belongs to
   -  `[Language]` - The language used by the game
   -  `[Region]` - The region the game belongs to
   -  `[Rating]` - The age rating for the game
   -  `[Overview]` - The overview description for the game
   -  `[System]` - The first System name for the game's emulator
   -  `[SystemN]` - The last System name for the game's emulator
   -  `[ListEntry]` - The index of the game within the list
   -  `[SortValue]` - The value used to sort the game in the list
-  Tags
   -  `[Favourite]` - The string `1` if the game has the favourite status
   -  `[FavouriteStar]` - The `★` icon if the game has the favourite status
   -  `[FavouriteStarAlt]` - The `☆` icon if the game has the favourite status
   -  `[FavouriteHeart]` - The `♥` icon if the game has the favourite status
   -  `[FavouriteHeartAlt]` - The `♡` icon if the game has the favourite status
   -  `[Tags]` - The tags attached to the game, delimited by `;` semicolons
   -  `[TagList]` - The tags attached to the game, formatted with `🏷` icons
-  Stats
   -  `[PlayedCount]` - The number of times the game has been played
   -  `[PlayedTime]` - The duration in seconds the game has been played in total
   -  `[PlayedLast]` - The timestamp the game was last played
   -  `[PlayedAgo]` - The last played date formatted relative to now, for example: `5 Minutes Ago`
   -  `[PlayedSession]` - The duration in seconds the game was played in the last session
   -  `[PlayedLongest]` - The duration in seconds of the longest play session
   -  `[Score]` - The user score for the game. Range is `[0.0...5.0]`
   -  `[ScoreStar]` - The score displayed as a number of stars, for example: `★★★`
   -  `[ScoreStarAlt]` - The score displayed as a number of stars plus empty slots, for example: `★★★☆☆`
   -  `[Votes]` - The total number of user votes for the game

#### Custom Magic Token Functions

_Magic Tokens_ can also run user-defined functions in the form `[!token_function]` or `[!namespace.token_function]`. When used, Attract-Mode Plus resolves the corresponding function from the Squirrel root table or namespace. The function may contain up to two parameters, and must return a string value to replace the _Magic Token_.

-  `index_offset` - The offset (from the current selection) of the game.
-  `filter_offset` - The offset (from the current filter) of the filter.

```squirrel
// Return the first word in the Manufacturer name
function manufacturer_name()
{
  local m = fe.get_game_info( Info.Manufacturer )
  return split( m, " " )[0]
}

// An Image element based on the Manufacturer name (ie: "Atari.png", "Nintendo.png")
fe.add_image( "[!manufacturer_name].png", 0, 0 )
```

```squirrel
// Return a copyright message if both Manufacturer and Year exist
// Otherwise just return the Manufacturer's name
function copyright( index_offset, filter_offset )
{
  local m = fe.get_game_info( Info.Manufacturer, index_offset, filter_offset )
  local y = fe.get_game_info( Info.Year, index_offset, filter_offset )

  if (( m.len() > 0 ) && ( y.len() > 0 ))
  {
	 return "Copyright " + y + ", " + m
  }

  return m
}

// A Text element displaying the copyright
fe.add_text( "[!copyright]", 0, 0, 400, 20 )
```

---

### User Config

Configuration settings can be added to a layout/plugin/screensaver/intro to provide users with customization options.

Configurations are defined by a `UserConfig` class at the top of your script, where each property is an individual setting. Properties should be prefixed with an `</ attribute />` that describes how they are displayed, and their values can be retrieved using [`fe.get_config()`](#feget_config) or updated using [`fe.set_config()`](#feset_config-).

```squirrel
class UserConfig </ help="Description" /> {
  </ label="Choice", order=1, options="Yes,No" /> opt = "Yes"
  </ label="String", order=2 /> val = "Default"
}

local config = fe.get_config()
// config = { opt = "Yes", val = "Default" }
```

**Properties**

-  `label` - [string] Text for the setting list item, if omitted the property id is used.
-  `help` - [string] The message to display in the footer when the setting is selected.
-  `order` - [integer] The list order of the setting.
-  `per_display` - [boolean] When `true` the setting value will be unique to each display.

The attribute may use **one** of the following properties to define its type:

-  `options` - [string] Present the user with a choice, for example: `"Yes,No"`.
-  `is_input` - [boolean] Prompt the user to press a key.
-  `is_function` - [boolean] Call the function named by the property, see example below.
-  `is_info` - [boolean] A readonly setting used for headings or separators.
-  If none of the above are used a text input for keyboard entry will be displayed.

**Callback**

-  The `is_function` callback should be in the following form:

```squirrel
class UserConfig </ help="Description" /> {
	</ label="String", order=1 /> val = "Default"
	</ label="Action", order=2, is_function=true /> func = "callback"
}

// The parameter contains the fe.get_config() table
function callback( config )
{
	// The config may be updated
	config.val = ( config.val == "Default" ) ? "Changed" : "Default"

	// The returned string is displayed in the help section
	return "Success"
}
```

---

### Grid coordinates

Use `fe.grid.set_size()` to define layout coordinates without overriding the layout's pixel dimensions. Drawable positions and sizes then use those coordinates.

By default, coordinates are in pixels starting at `(0, 0)`, with uniform scaling, centering and snapping disabled. `set_size()` changes the coordinate range and starting point while preserving `uniform`, `centered` and `pixel_snap`. The one- and two-argument forms start at `(0, 0)`; the four-argument form sets the starting point as well as the width and height. Use `set_size(0)` to return to pixels starting at `(0, 0)`.

With `uniform = false` (the default), the specified range covers the whole layout. Horizontal and vertical units can have different pixel sizes:

```squirrel
fe.grid.set_size(1)             // x: 0..1, y: 0..1
fe.grid.set_size(200, 100)      // x: 0..200, y: 0..100
fe.grid.set_size(-1, -2, 2, 4) // x: -1..1, y: -2..2
```

Set `uniform = true` for equally sized horizontal and vertical units. With `set_size(size)`, the shorter layout dimension spans `0..size`; the longer dimension extends beyond that range.

```squirrel
fe.grid.set_size(100)
fe.grid.uniform = true
fe.grid.pixel_snap = true
local rec = fe.add_rectangle(10, 10, 10, 10)
rec.x += 5
fe.log(rec.x) // 15
```

In a native `1280 x 960` window, one unit in this example is `9.6` pixels and the rectangle is `96 x 96` pixels. Grid coordinates are ordinary Squirrel numbers. Reading an explicitly set position or size returns its grid value, including fractions. Pixel snapping affects the rendered result; small updates such as `rec.x -= 0.001` accumulate in grid units.

For a rectangular uniform grid, AM+ uses a single pixel scale that fits the specified rectangle inside the layout. `centered = true` centers that rectangle. It has no effect when uniform scaling is disabled or coordinates are in pixels.

```squirrel
fe.grid.set_size(-1, -1, 2, 2)
fe.grid.uniform = true
fe.grid.centered = true
```

The shorter dimension now spans `-1..1`; the longer dimension extends equally on both sides. In a native `1280 x 960` window, the visible bounds are approximately `-1.333..1.333` horizontally and `-1..1` vertically. In portrait, the vertical range is the longer one.

Read `fe.grid.left`, `fe.grid.top`, `fe.grid.right` and `fe.grid.bottom` for the visible edges. `fe.grid.width` and `fe.grid.height` include any space beyond a uniform grid's specified range. `set_size()` leaves the layout's pixel dimensions unchanged.

Use `fe.grid` for the layout's grid and `surface.grid` for a surface's internal grid. Both provide the full visible bounds and dimensions:

```squirrel
local background = fe.add_rectangle(fe.grid.left, fe.grid.top, fe.grid.width, fe.grid.height)

local surface = fe.add_surface(10, 10, 80, 50)
surface.grid.set_size(100)
local surface_background = surface.add_rectangle(surface.grid.left, surface.grid.top, surface.grid.width, surface.grid.height)
```

`surface.width` and `surface.height` describe its displayed size in the enclosing grid. `surface.grid.width` and `surface.grid.height` describe its internal drawing area, including any space beyond a centered uniform grid. Grid dimensions are read-only; change the coordinate range with `set_size()`.

For example, two panes can cover the full layout in landscape or portrait:

```squirrel
fe.grid.set_size(100)
fe.grid.uniform = true
fe.grid.centered = true

local pane1 = fe.add_rectangle(fe.grid.left, fe.grid.top, 20, fe.grid.height)
local pane2 = fe.add_rectangle(fe.grid.left + 20, fe.grid.top,
    fe.grid.width - 20, fe.grid.height)
```

Grid coordinates apply to drawable creation, `x`, `y`, `width`, `height` and both `set_pos()` forms. Text and listbox character sizes, margins and outlines, and rectangle outlines, use vertical grid units. Automatic character sizing and margins retain their existing meaning; negative rectangle outlines draw inward. Text measurements and listbox row heights are returned in grid coordinates. Texture dimensions and texture sampling coordinates remain pixels. Other properties keep their documented units, such as degrees for rotation and `[0..255]` for colors.

Use `fe.grid.set_size()`, `surface.grid.set_size()`, `group.grid.set_size()`, `monitor.grid.set_size()` or `fe.plugin.grid.set_size()` to define coordinates, and their `.grid` objects to control scaling, centering and snapping. A group's grid uses its current bounds; a surface's grid uses its texture dimensions. Their own position and displayed size use the grid in which they were added. Each group and surface has independent grid settings, initially in pixels.

```squirrel
fe.grid.set_size(100)
fe.grid.uniform = false
local surface = fe.add_surface(10, 10, 80, 80)
surface.grid.set_size(100)
surface.add_rectangle(10, 10, 20, 20)
```

The surface occupies 80% of the layout on each axis, and its rectangle occupies 20% of the texture on each axis. Its texture is allocated from its displayed pixel size, using the snapped edges when the enclosing grid has `pixel_snap` enabled. Resizing the surface later leaves the texture dimensions and its children's grid unchanged. Use the six-argument `add_surface()` form when a specific texture resolution is needed.

`fe.monitors[0]` shares the layout grid. Additional monitors have independent grids. In a plugin, configure `fe.plugin`:

```squirrel
// Inside a plugin:
fe.plugin.grid.set_size(100)
fe.plugin.grid.uniform = true
fe.plugin.grid.centered = true
local badge = fe.add_rectangle(0, 0, 10, 10)
```

Plugin drawables added to a monitor use that plugin's grid and the monitor's dimensions. Plugin grids are independent of the layout and of other plugins, including in callbacks and animations. `fe.grid` always refers to the layout grid; `fe.plugin.grid` provides the plugin's bounds and dimensions using the layout's pixel dimensions. `fe.layout.width` and `fe.layout.height` always return the layout's pixel dimensions. Children added to a surface use the surface's grid.

Changing a grid repositions existing drawables from their stored coordinates. Animation destinations use the same units as the corresponding property; grid changes preserve animation progress. Clones keep their coordinates and use the grid where the clone is added. Surface clones share their texture and child grid.

All `set_size()` arguments must be finite numbers. Width and height must be positive, except for `set_size(0)`. The three boolean properties require `true` or `false`.

---

### Drawable style scaling

Use `scale_style` to choose what scales the style of an image, rectangle or text.

| Mode | Drawable `width` and `height` | Parent grid |
| --- | --- | --- |
| `Scale.None` | No | No |
| `Scale.Parent` | No | Yes |
| `Scale.Self` | Yes | No |
| `Scale.Both` | Yes | Yes |

The parent grid at creation supplies the fixed style units for `Scale.None` and `Scale.Self`. Scaling with the drawable uses the smaller ratio between its current and initial dimensions. Each dimension uses its first nonzero value as the reference. The drawable's position and bounds always follow its parent grid.

The setting affects image and mask border thickness and padding, rectangle outlines and fixed corner radii, and text size and outlines. Image and mask borders still select slices in source pixels. The displayed slices and fixed corner radii can shrink to fit small bounds. `corner_ratio` always uses the rectangle's current dimensions.

For image and mask borders and padding, a resizable layout grid uses the monitor's desktop size as its reference. `Scale.Parent` and `Scale.Both` let the window resize scale the rendered borders and padding with the grid.

---

### Drawable stencils

All drawables support `stencil`. Set it to an [`fe.Image`](#feimage) to draw only inside that image's shape. Set `stencil_invert` to `true` to draw only outside the shape. The defaults are `null` and `false`. Setting `stencil` to `null` disables the stencil without changing `stencil_invert`.

The stencil applies to everything the drawable renders, including text, outlines and backgrounds. A group's stencil applies to its children except the stencil image itself. Use nested groups to combine stencils. Only areas allowed by all stencils are drawn.

The shape follows the source's texture alpha, geometry, padding, 9-slice borders, `mask` and `letterbox`. Its `visible`, `alpha`, colour, `shader` and own `stencil` are ignored. The drawable keeps its own colour, opacity and shader.

Both objects must belong to the same monitor or surface. The source requires `BlendMode.Alpha`. Repeated source textures, subimages, cropping and legacy pinch/skew are unsupported. Enable anti-aliasing for smooth edges.

Use a rounded `mask` on the snap, trim the title to its shape and remove the same shape from the shadow.

```squirrel
local shadow = fe.add_image("shadow.png", 90, 90, 420, 320)
local snap = fe.add_artwork("snap", 100, 100, 400, 300)
snap.preserve_aspect_ratio = true
snap.letterbox = true
snap.mask = "mask.png"

local title = fe.add_text("[Title]", 100, 350, 400, 50)
title.bg_alpha = 200
title.stencil = snap
shadow.stencil = snap
shadow.stencil_invert = true
```

---

## Functions

Drawable positions and sizes use [grid coordinates](#grid-coordinates). Layout drawables use the layout grid. Plugin drawables use their plugin's grid. Drawables added to a group, or surface use that parent's grid. With the default grid, these values are pixels.

### `fe.add_image()`

```squirrel
fe.add_image( name )
fe.add_image( name, x, y )
fe.add_image( name, x, y, w, h )
```

Adds an image or video to the end of the draw list.

The default `blend_mode` for images is `BlendMode.Alpha`

**Parameters**

-  `name` - The name of an image/video file to show. If a relative path is provided (i.e. `"bg.png"`) it is assumed to be relative to the current layout directory (or the plugin directory, if called from a plugin script). If a relative path is provided and the layout/plugin is contained in an archive, Attract-Mode Plus will open the corresponding file stored inside of the archive. Supported image formats are: `PNG`, `JPEG`, `GIF`, `BMP` and `TGA`. Videos can be in any format supported by FFmpeg. One or more [_Magic Tokens_](#magic-tokens) can be used in the name, in which case Attract-Mode Plus will automatically update the image/video file appropriately in response to user navigation. For example `"man/[Manufacturer]"` will load the file corresponding to the manufacturer's name from the man subdirectory of the layout/plugin (example: `"man/Konami.png"`). When Magic Tokens are used, the file extension specified in `name` is ignored (if present) and Attract-Mode Plus will load any supported media file that matches the Magic Token.
-  `x` - The x position of the image (in grid coordinates).
-  `y` - The y position of the image (in grid coordinates).
-  `w` - The width of the image (in grid coordinates). Default value is `0`, which enables `auto_width`.
-  `h` - The height of the image (in grid coordinates). Default value is `0`, which enables `auto_height`.

**Return Value**

-  An instance of the class [`fe.Image`](#feimage) which can be used to interact with the added image/video.

---

### `fe.add_artwork()`

```squirrel
fe.add_artwork( label )
fe.add_artwork( label, x, y )
fe.add_artwork( label, x, y, w, h )
```

Add an artwork to the end of the draw list. The image/video displayed in an artwork is updated automatically whenever the user changes the game selection.

The default `blend_mode` for artwork is `BlendMode.Alpha`

**Parameters**

-  `label` - The label of the artwork to display. This should correspond to an artwork configured in Attract-Mode Plus (artworks are configured per emulator in the config menu) or scraped using the scraper. Standard artwork labels are: `"snap"`, `"marquee"`, `"flyer"`, `"wheel"`, and `"fanart"`.
-  `x` - The x position of the artwork (in grid coordinates).
-  `y` - The y position of the artwork (in grid coordinates).
-  `w` - The width of the artwork (in grid coordinates). Default value is `0`, which enables `auto_width`.
-  `h` - The height of the artwork (in grid coordinates). Default value is `0`, which enables `auto_height`.

**Return Value**

-  An instance of the class [`fe.Image`](#feimage) which can be used to interact with the added artwork.

---

### `fe.add_surface()`

```squirrel
fe.add_surface( w, h )
fe.add_surface( x, y, w, h ) 🔶
fe.add_surface( x, y, w, h, texture_width, texture_height ) 🔶
```

Add a surface to the end of the draw list. A surface is an off-screen texture upon which you can draw other [`Image`](#feadd_image), [`Artwork`](#feadd_artwork), [`Text`](#feadd_text), [`Listbox`](#feadd_listbox) and [`Surface`](#feadd_surface) objects. The resulting texture is treated as a static image by Attract-Mode Plus which can in turn have image effects applied to it (`scale`, `position`, `pinch`, `skew`, `shaders`, etc) when it is drawn.

Without explicit texture dimensions, the texture is allocated from the displayed size in pixels at creation, rounded to whole pixels. The six-argument form lets you choose the texture resolution separately. A surface's texture size is fixed upon creation; later changes to `width` or `height` change its displayed size only.

The default `blend_mode` for surfaces is `BlendMode.Premultiplied`

**Parameters**

-  `x` - The x coordinate of the top left corner of the surface (in grid coordinates).
-  `y` - The y coordinate of the top left corner of the surface (in grid coordinates).
-  `w` - The displayed width of the surface (in grid coordinates).
-  `h` - The displayed height of the surface (in grid coordinates).
-  `texture_width`, `texture_height` - Optional texture dimensions in pixels, used only by the six-argument form.

The surface's position and displayed size use the grid in which it is added. Its children use the surface's own grid, which is based on the texture dimensions. See [Grid coordinates](#grid-coordinates).

**Return Value**

-  An instance of the class [`fe.Image`](#feimage) which can be used to interact with the added surface.

---

### `fe.add_group()`

```squirrel
fe.add_group()
fe.add_group( w, h )
fe.add_group( x, y, w, h )
```

Add a [`Group`](#fegroup) to the end of the draw list. A group transforms its children directly, without creating a surface texture. Groups can contain images, artwork, text, listboxes, rectangles, surfaces and other groups. Monitors, surfaces and groups also support `add_group()`.

`w` and `h` set the group's bounds in the parent's grid coordinates. Both must be positive. Without arguments, width and height use the parent's current coordinate dimensions. Position defaults to `( 0, 0 )`. Each group has its own grid, which defaults to pixels.

```squirrel
local group = fe.add_group( 400, 200 )
local img = group.add_image( "image.png", 10, 20, 80, 40 )
group.x = 100
group.grid.set_size( 400, 200 )
group.width = 800 // img.x remains 10. Its effective x is 120
```

Changing `width` or `height` leaves child pixel coordinates and sizes unchanged. Use `group.grid.set_size( w, h )` to map a coordinate range into the current group bounds. Children resolve their positions and sizes through that grid before drawing, so text retains its glyph proportions, images use their fit settings, and nine-patch borders retain their thickness. `group.grid.set_size( 0 )` restores pixels. Unlike in surfaces children can draw outside the group bounds.

---

### `fe.add_clone()`

```squirrel
fe.add_clone( img )
```

Clone an image, artwork or surface object and add the clone to the back of the draw list. The texture pixel data of the original and clone is shared as a result. Mask settings are copied. Stencil settings are copied when the clone is on the same monitor or surface. Each object's settings can then be changed separately.

**Parameters**

-  `img` - The image, artwork or surface object to clone. This needs to be an instance of the class [`fe.Image`](#feimage).

**Return Value**

-  An instance of the class [`fe.Image`](#feimage) which can be used to interact with the added clone.

---

### `fe.add_text()`

```squirrel
fe.add_text( msg, x, y, w, h )
```

Add a text label to the end of the draw list.

**Parameters**

-  `msg` - The text to display. [_Magic Tokens_](#magic-tokens) can be used here, in which case Attract-Mode Plus will dynamically update the msg in response to navigation.
-  `x` - The x coordinate of the top left corner of the text (in grid coordinates).
-  `y` - The y coordinate of the top left corner of the text (in grid coordinates).
-  `w` - The width of the text (in grid coordinates).
-  `h` - The height of the text (in grid coordinates).

**Return Value**

-  An instance of the class [`fe.Text`](#fetext) which can be used to interact with the added text.

---

### `fe.add_listbox()`

```squirrel
fe.add_listbox( x, y, w, h )
```

Add a listbox to the end of the draw list.

**Parameters**

-  `x` - The x coordinate of the top left corner of the listbox (in grid coordinates).
-  `y` - The y coordinate of the top left corner of the listbox (in grid coordinates).
-  `w` - The width of the listbox (in grid coordinates).
-  `h` - The height of the listbox (in grid coordinates).

**Return Value**

-  An instance of the class [`fe.ListBox`](#felistbox) which can be used to
   interact with the added text.

---

### `fe.add_rectangle()` 🔶

```squirrel
fe.add_rectangle( x, y, w, h )
```

Add a rectangle to the end of the draw list.

**Parameters**

-  `x` - The x coordinate of the top left corner of the rectangle (in grid coordinates).
-  `y` - The y coordinate of the top left corner of the rectangle (in grid coordinates).
-  `w` - The width of the rectangle (in grid coordinates).
-  `h` - The height of the rectangle (in grid coordinates).

**Return Value**

-  An instance of the class [`fe.Rectangle`](#ferectangle-) which can be used to interact with the added rectangle.

---

### `fe.add_shader()`

```squirrel
fe.add_shader( type, file1, file2 )
fe.add_shader( type, file1 )
fe.add_shader( type )
```

Compile a GLSL shader from the given file(s) for use in the layout. Also see [`fe.compile_shader()`](#fecompile_shader-).

Shaders compile in the background. When `fe.cache.bg_load = false`, shaders added during initialization or in `ToNewList`, `ToNewSelection` or `ToEndNavigation` finish compiling before the corresponding `NewList`, `NewSelection` or `EndNavigation` callbacks run.

**Legacy (version 3):** Shaders compile synchronously on first use and can block drawing.

**Parameters**

-  `type` - The type of shader to add. Can be one of the following values:
   -  `Shader.VertexAndFragment` - Add a combined vertex and fragment shader
   -  `Shader.Vertex` - Add a vertex shader
   -  `Shader.Fragment` - Add a fragment shader
   -  `Shader.Empty` - Add an empty shader. An object's shader property can be set to an empty shader to stop using a shader on that object where one was set previously.
-  `file1` - The name of the shader file located in the layout/plugin directory. For the VertexAndFragment type, this should be the vertex shader.
-  `file2` - This parameter is only used with the VertexAndFragment type, and should be the name of the fragment shader file located in the layout/plugin directory.

**Return Value**

-  An instance of the class [`fe.Shader`](#feshader) which can be used to interact with the added shader.

**GLSL Shaders**

-  Texture coordinates start at the top-left corner **Legacy (`fe.layout.version = 3`, the default):** Surface coordinates start at the bottom-left corner. Image coordinates start at the top-left corner.
-  The minimal vertex shader expected is as follows:

   ```glsl
   void main()
   {
     // transform the vertex position
     gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;

     // transform the texture coordinates
     gl_TexCoord[0] = gl_TextureMatrix[0] * gl_MultiTexCoord0;

     // forward the vertex color
     gl_FrontColor = gl_Color;
   }
   ```

-  The minimal fragment shader expected is as follows:

   ```glsl
   uniform sampler2D texture;

   void main()
   {
     // lookup the pixel in the texture
     vec4 pixel = texture2D(texture, gl_TexCoord[0].xy);

     // multiply it by the color
     gl_FragColor = gl_Color * pixel;
   }
   ```

**Notes**

Attract-Mode Plus reuses compiled shader files from `cache/shaders/sdl3/` across launches. To clear this cache, close Attract-Mode Plus and delete the files in that directory. They are recreated when needed.

---

### `fe.add_sound()`

```squirrel
fe.add_sound( name )
```

Add a sound file that can then be played by Attract-Mode Plus. For short sounds, stored in RAM. For playing long audio tracks use [`fe.add_music()`](#feadd_music-).

Sounds are decoded into RAM and cached for reuse. Each `fe.Sound` object keeps its own playback position and settings.

`fe.add_sound()` and assignments to `sound.file_name` load in the background. `sound.duration` is `0` until loading finishes. Setting `sound.playing = true` while loading starts playback when ready. Sound loading does not delay `NewList`, `NewSelection` or `EndNavigation`.

**Legacy (version 3):** Loading blocks until it finishes.

**Parameters**

-  `name` - The name of the sound file. If a relative path is provided, it is treated as relative to the directory for the layout/plugin that called this function.

**Return Value**

-  An instance of the class [`fe.Sound`](#fesound) which can be used to interact with the sound.

---

### `fe.add_music()` 🔶

```squirrel
fe.add_music( name )
```

Add an audio track that can then be played by Attract-Mode Plus. For long audio tracks, streamed from disk. For playing short sounds use [`fe.add_sound()`](#feadd_sound).

Music always streams from disk and is not cached, regardless of duration. Each `fe.Music` object keeps its own playback position and settings.

Opening a track runs in the background, so `duration` and `get_metadata()` may initially return `0` or an empty string.

**Legacy (version 3):** Opening a track blocks until it finishes.

**Parameters**

-  `name` - The name of the audio track file. If a relative path is provided, it is treated as relative to the directory for the layout/plugin that called this function.

**Return Value**

-  An instance of the class [`fe.Music`](#femusic-) which can be used to interact with the sound.

---

### `fe.add_ticks_callback()`

```squirrel
fe.add_ticks_callback( environment, function_name )
fe.add_ticks_callback( function_name )
```

The single parameter passed to the tick function is the amount of time (in milliseconds) since the layout began. Register a function in your script to get "tick" callbacks. Tick callbacks occur continuously during the running of the frontend.

**Parameters**

-  `environment` - The squirrel object that the function is associated with (default value: the root table of the squirrel vm)
-  `function_name` - A string naming the function to be called.

**Return Value**

-  None.

**Callback**

-  The function that is registered should be in the following form:

   ```squirrel
   function tick( tick_time )
   {
     // do stuff...
   }
   ```

---

### `fe.add_transition_callback()`

🔶 **Attract-Mode Plus 4.0.0 introduces a new transition system with asynchronous artwork loading.**

To enable the new system, make this the first line of your script:

```squirrel
fe.layout.version = 4
```
<br>

#### Version 4 transitions

##### Preparing artwork - do not animate here

| Transition | When | `var` |
| --- | --- | --- |
| `Transition.ToNewList` | Initial load or list/filter change | The filter index offset of the filter being transitioned to (i.e. `-1` when moving back one filter, `1` when moving forward) if known, otherwise var is `0` |
| `Transition.ToNewSelection` | Selection changes | The index offset of the selection being transitioned to (i.e. `-1` when moving back one position in the list, `1` when moving forward one position, `2` when moving forward two positions, etc.) |
| `Transition.ToEndNavigation` | Navigation stops | `0` |

Artwork loads during `ToNewList`, `ToNewSelection` and `ToEndNavigation`. To load a specific image or video, assign its filename to `image.file_name`, for example `image.file_name = fe.get_art("snap")`.

These callbacks use the new selection or list. Reading `file_name`, `texture_width` or `texture_height` still returns the values for the image or video currently displayed.

##### Animate when artwork is ready

| Transition | Preparation transition | `var` |
| --- | --- | --- |
| `Transition.NewList` | `ToNewList` | Same filter offset |
| `Transition.NewSelection` | `ToNewSelection` | Same index offset |
| `Transition.EndNavigation` | `ToEndNavigation` | `0` |

With `fe.cache.bg_load = false` (default), these callbacks wait for images and videos requested during initialization or the matching preparation callbacks to load. Images and the first video frames are ready to draw; `texture_width` and `texture_height` are available. Failed loads have zero dimensions. Videos stay silent while loading, and `Vid.NoAutoStart` prevents automatic playback.

With `fe.cache.bg_load = true`, these callbacks run without waiting, so new images, videos and their dimensions may not be ready yet. The value of `bg_load` is checked after the matching `ToNewList`, `ToNewSelection` or `ToEndNavigation` callbacks finish. After initialization, assignments to `file_name` outside those callbacks also load in the background, without delaying `NewList`, `NewSelection` or `EndNavigation`.

Each layout or plugin sets its own `fe.layout.version` and `fe.cache.bg_load`; included modules use the same settings. Images and videos added during initialization load before the first `NewList` callback when `bg_load = false`.

**Examples**

Prepare an explicit snap, then fade it in over 200 ms using [`move()`](#animation-) without blocking navigation:

```squirrel
fe.layout.version = 4
local snap = fe.add_image( "", 0, 0, 640, 480 )

function artwork_transition( ttype, var, transition_time )
{
    if ( ttype == Transition.ToNewList || ttype == Transition.ToNewSelection )
        snap.file_name = fe.get_art( "snap" )

    if ( ttype == Transition.NewList || ttype == Transition.NewSelection )
    {
        snap.alpha = 0
        snap.move( "alpha", 255, 200, Ease.Linear )
    }
    return false
}
fe.add_transition_callback( "artwork_transition" )
```

For automatic artwork, use `fe.add_artwork("snap")`; the frontend loads it without a `file_name` assignment. To load a specific file only after navigation stops, use these branches inside your callback instead:

```squirrel
if ( ttype == Transition.ToEndNavigation )
    snap.file_name = fe.get_art( "snap" )
if ( ttype == Transition.EndNavigation )
    fe.log( snap.texture_width + " x " + snap.texture_height )
```

**Callback registration**

```squirrel
fe.add_transition_callback( environment, function_name )
fe.add_transition_callback( function_name )
```

- `environment` - Object containing the callback; defaults to the VM root table.
- `function_name` - Name of a function accepting `(ttype, var, transition_time)`.
- `transition_time` - Milliseconds since this transition began, starting at zero. Time spent loading artwork before `NewList`, `NewSelection` or `EndNavigation` does not count towards their animation time.

Use `return true` to repeat the callback; use `return false` or omit the return statement to finish it. Prefer [`move()`](#animation-) for animations to avoid blocking navigation by animating inside the callback and returning `true`.

<br>

#### Version 3 legacy transitions

Scripts without `fe.layout.version` use version 3 for compatibility. Artwork loading **blocks the UI by default and can cause stuttering**. Filename assignments return with dimensions available. `fe.cache.bg_load = true` enables legacy background image loading.

`FromOldSelection` is replaced by `NewSelection` in version 4.

| Transition | Context | `var` |
| --- | --- | --- |
| `Transition.ToNewList` | New list | The filter index offset of the filter being transitioned to (i.e. `-1` when moving back one filter, `1` when moving forward) if known, otherwise var is `0` |
| `Transition.ToNewSelection` | Old selection | The index offset of the selection being transitioned to (i.e. `-1` when moving back one position in the list, `1` when moving forward one position, `2` when moving forward two positions, etc.) |
| `Transition.FromOldSelection` | New selection | The index offset of the selection being transitioned from (i.e. `1` after moving back one position in the list, `-1` after moving forward one position, `-2` after moving forward two positions, etc.) |
| `Transition.EndNavigation` | Navigation has stopped | `FromTo.NoValue` |

<br>

#### Transitions shared by all versions

| Transition | When | `var` |
| --- | --- | --- |
| `Transition.StartLayout` | Layout starts | `FromTo.Frontend`, `FromTo.ScreenSaver` or `FromTo.NoValue` |
| `Transition.EndLayout` | Layout ends | `FromTo.Frontend`, `FromTo.ScreenSaver` or `FromTo.NoValue` |
| `Transition.ToGame` | Before launching a game | `FromTo.NoValue` |
| `Transition.FromGame` | After returning from a game | `FromTo.NoValue` |
| `Transition.ShowOverlay` | Overlay opens | `Overlay.Custom`, `Overlay.Exit`, `Overlay.Favourite`, `Overlay.Displays`, `Overlay.Filters` or `Overlay.Tags` |
| `Transition.HideOverlay` | Overlay closes | `FromTo.NoValue` |
| `Transition.NewSelOverlay` | Overlay selection changes | New selection index |
| `Transition.ChangedTag` | Favourite status or tags change | `Info.Favourite` or `Info.Tags` |

For layout start/end, `FromTo.Frontend` means frontend startup/shutdown, `FromTo.ScreenSaver` means returning from/entering the screensaver, and `FromTo.NoValue` covers other layout changes.

---

### `fe.compile_shader()` 🔶

```squirrel
fe.compile_shader( type, shader1, shader2 )
fe.compile_shader( type, shader1 )
fe.compile_shader( type )
```

Compile a GLSL shader from the given shader code for use in the layout. Uses the same [background compilation and loading behavior](#feadd_shader) as `fe.add_shader()`.

**Parameters**

-  `type` - The type of shader to add. Can be one of the following values:
   -  `Shader.VertexAndFragment` - Add a combined vertex and fragment shader
   -  `Shader.Vertex` - Add a vertex shader
   -  `Shader.Fragment` - Add a fragment shader
   -  `Shader.Empty` - Add an empty shader. An object's shader property can be set to an empty shader to stop using a shader on that object where one was set previously.
-  `shader1` - A string containing shader code. For the VertexAndFragment type, this should be the vertex shader.
-  `shader2` - This parameter is only used with the VertexAndFragment type, and should be a string containing the fragment shader code.

**Return Value**

-  An instance of the class [`fe.Shader`](#feshader) which can be used to interact with the added shader.

**Notes**

You should avoid "baking" variables into compiled shaders and use `uniforms` instead. While compiling dynamic shaders can avoid costly code branches, using this method to spawn *thousands* of unique shaders should be avoided. See the notes in [`fe.add_shader()`](#feadd_shader).

---

### `fe.get_game_info()`

```squirrel
fe.get_game_info( id )
fe.get_game_info( id, index_offset )
fe.get_game_info( id, index_offset, filter_offset )
```

Get information about the selected game.

**Parameters**

-  `id` - Id of the information attribute to get. Can be one of the following values:
   -  `Info.Name`
   -  `Info.Title`
   -  `Info.Emulator`
   -  `Info.CloneOf`
   -  `Info.Year`
   -  `Info.Manufacturer`
   -  `Info.Category`
   -  `Info.Players`
   -  `Info.Rotation`
   -  `Info.Control`
   -  `Info.Status`
   -  `Info.DisplayCount`
   -  `Info.DisplayType`
   -  `Info.AltRomname`
   -  `Info.AltTitle`
   -  `Info.Extra`
   -  `Info.Buttons`
   -  `Info.Series`
   -  `Info.Language`
   -  `Info.Region`
   -  `Info.Rating`
   -  `Info.Favourite`
   -  `Info.Tags`
   -  `Info.PlayedCount`
   -  `Info.PlayedTime`
   -  `Info.PlayedLast`
   -  `Info.PlayedSession`
   -  `Info.PlayedLongest`
   -  `Info.Score`
   -  `Info.Votes`
   -  `Info.FileIsAvailable`
   -  `Info.System`
   -  `Info.Overview`
   -  `Info.IsPaused`
   -  `Info.SortValue`
-  `index_offset` - The offset (from the current selection) of the game to retrieve info on. i.e. `-1` = previous game, `0` = current game, `1` = next game, and so on. Default value is `0`.
-  `filter_offset` - The offset (from the current filter) of the filter containing the selection to retrieve info on. i.e. `-1` = previous filter, `0` = current filter. Default value is `0`.

**Return Value**

-  A string containing the requested information.

**Notes**

-  The `Info.IsPaused` attribute is `1` if the game is currently paused by the frontend, and an empty string if it is not.

---

### `fe.set_game_info()`

```squirrel
fe.set_game_info( id, value )
fe.set_game_info( id, value, index_offset )
fe.set_game_info( id, value, index_offset, filter_offset )
```

Set information about the selected game.

**Parameters**

-  `id` - Id of the information attribute to set. Can be one of the following values:
   -  `Info.Name`
   -  `Info.Title`
   -  `Info.Emulator`
   -  `Info.CloneOf`
   -  `Info.Year`
   -  `Info.Manufacturer`
   -  `Info.Category`
   -  `Info.Players`
   -  `Info.Rotation`
   -  `Info.Control`
   -  `Info.Status`
   -  `Info.DisplayCount`
   -  `Info.DisplayType`
   -  `Info.AltRomname`
   -  `Info.AltTitle`
   -  `Info.Extra`
   -  `Info.Buttons`
   -  `Info.Series`
   -  `Info.Language`
   -  `Info.Region`
   -  `Info.Rating`
   -  `Info.Favourite`
   -  `Info.Tags`
   -  `Info.PlayedCount`
   -  `Info.PlayedTime`
   -  `Info.PlayedLast`
   -  `Info.PlayedSession`
   -  `Info.PlayedLongest`
   -  `Info.Score`
   -  `Info.Votes`
-  `value` - The value to set.
-  `index_offset` - The offset (from the current selection) of the game to update info for. i.e. `-1` = previous game, `0` = current game, `1` = next game, and so on. Default value is `0`.
-  `filter_offset` - The offset (from the current filter) of the filter containing the selection to update info for. i.e. `-1` = previous filter, `0` = current filter. Default value is `0`.

**Return Value**

-  True if the value was successfully set.

**Notes**

-  Modifying game information does not reload the current Filter, or fire any related Transitions. If the change is expected to modify the list then `fe.signal("reload_config")` should be called afterward.

---

### `fe.get_art()`

```squirrel
fe.get_art( label )
fe.get_art( label, index_offset )
fe.get_art( label, index_offset, filter_offset )
fe.get_art( label, index_offset, filter_offset, flags )
```

Get the filename of an artwork for the selected game.

**Parameters**

-  `label` - The label of the artwork to retrieve. This should correspond to an artwork configured in Attract-Mode Plus (artworks are configured per emulator in the config menu) or scraped using the scraper. Standard artwork labels are: `"snap"`, `"marquee"`, `"flyer"`, `"wheel"`, and `"fanart"`.
-  `index_offset` - The offset (from the current selection) of the game to retrieve the filename for. i.e. `-1` = previous game, `0` = current game, `1` = next game, and so on. Default value is `0`.
-  `filter_offset` - The offset (from the current filter) of the filter containing the selection to retrieve the filename for. i.e. `-1` = previous filter, `0` = current filter. Default value is `0`.
-  `flags` - Flags to control the filename that gets returned. Can be set
   to any combination of none or more of the following (i.e. `Art.ImagesOnly | Art.FullList`):
   -  `Art.Default` - Return single match, video or image
   -  `Art.ImagesOnly` - Only return an image match (no video)
   -  `Art.FullList` - Return a full list of the matches made (if multiples available). Names are returned in a single string, semicolon separated

**Return Value**

-  A string containing the filename of the requested artwork. If no file is found, an empty string is returned. If the artwork is contained in an archive, then both the archive path and the internal path are returned, separated by a pipe `|` character: `"<archive_path>|<content_path>"`

---

### `fe.get_input_state()`

```squirrel
fe.get_input_state( input_id )
```

Check if a specific keyboard key, mouse button, joystick button or joystick direction is currently pressed, or check if any input mapped to a particular frontend action is pressed.

**Parameters**

-  `input_id` - [string] the input to test. This can be a string in the same format as used in the attract.cfg file for input mappings. For example, `"LControl"` will check the left control key, `"Joy0 Up"` will check the up direction on the first joystick, `"Mouse MiddleButton"` will check the middle mouse button, and `"select"` will check for any input mapped to the game select button.

**Return Value**

-  `true` if input is pressed, `false` otherwise.

---

### `fe.get_input_pos()`

```squirrel
fe.get_input_pos( input_id )
```

Return the current joystick axis position, mouse position or mouse wheel delta.

**Parameters**

-  `input_id` - [string] the input to test. The format of this string is the same as that used in the `attract.cfg` file. For example, `"Joy0 Up"` is the up direction on the first joystick, `"Mouse Up"` is the y position of the mouse, and `"Mouse WheelUp"` is the delta of an upward mouse wheel scroll.

**Return Value**

-  Joystick axes return a position in `[0...100]`.
-  `"Mouse Left"` and `"Mouse Right"` return the mouse's x position; `"Mouse Up"` and `"Mouse Down"` return its y position. Mouse positions use the layout grid, or the plugin grid when called from a plugin.
-  Mouse wheel inputs return the scroll delta.

---

### `fe.signal()`

```squirrel
fe.signal( signal_str )
```

Signal that a particular frontend action should occur.

**Parameters**

-  `signal_str` - The action to signal for. Can be one of the following strings:
   -  `"back"`
   -  `"up"`
   -  `"down"`
   -  `"left"`
   -  `"right"`
   -  `"select"`
   -  `"prev_game"`
   -  `"next_game"`
   -  `"prev_page"`
   -  `"next_page"`
   -  `"prev_display"`
   -  `"next_display"`
   -  `"displays_menu"`
   -  `"prev_filter"`
   -  `"next_filter"`
   -  `"filters_menu"`
   -  `"prev_layout"`
   -  `"next_layout"`
   -  `"toggle_movie"`
   -  `"toggle_mute"`
   -  `"toggle_rotate_right"`
   -  `"toggle_flip"`
   -  `"toggle_rotate_left"`
   -  `"exit"`
   -  `"exit_to_desktop"`
   -  `"screenshot"`
   -  `"configure"`
   -  `"random_game"`
   -  `"replay_last_game"`
   -  `"add_favourite"`
   -  `"prev_favourite"`
   -  `"next_favourite"`
   -  `"add_tags"`
   -  `"screen_saver"`
   -  `"prev_letter"`
   -  `"next_letter"`
   -  `"intro"`
   -  `"custom1"`
   -  `"custom2"`
   -  `"custom3"`
   -  `"custom4"`
   -  `"custom5"`
   -  `"custom6"`
   -  `"custom7"`
   -  `"custom8"`
   -  `"custom9"`
   -  `"custom10"`
   -  `"reset_window"`
   -  `"reload_layout"`
   -  `"reload_config"`

**Return Value**

-  None.

---

### `fe.set_display()`

```squirrel
fe.set_display( index, stack_previous, reload ) 🔶
fe.set_display( index, stack_previous )
fe.set_display( index )
```

Change to the display at the specified index. This should align with the index of the [`fe.displays`](#fedisplays) array that contains the intended display.

**Parameters**

-  `index` - The index of the display to change to. This should correspond to the index in the [`fe.displays`](#fedisplays) array of the intended new display. The index for the current display is stored in [`fe.list.display_index`](#fecurrentlist).
-  `stack_previous` - [boolean] if set to `true`, the new display is stacked on the current one, so that when the user selects the `"Back"` UI button the frontend will navigate back to the earlier display. Default value is `false`.
-  `reload` 🔶 - [boolean] if set to `false` and the current display shares the same layout file the layout is not reloaded. Default value is `true`.

**Return Value**

-  None.

---

### `fe.add_signal_handler()`

```squirrel
fe.add_signal_handler( environment, function_name )
fe.add_signal_handler( function_name )
```

Register a function in your script to handle signals. Signals are sent whenever a mapped control is used by the user or whenever a layout or plugin script uses the [`fe.signal()`](#fesignal) function.

**Parameters**

-  `environment` - The squirrel object that the function is associated with (default value: the root table of the squirrel vm)
-  `function_name` - A string naming the signal handler function to be added.

**Return Value**

-  None.

**Callback**

-  The function that is registered should be in the following form:

   ```squirrel
   function handler( signal_str )
   {
     local no_more_processing = false

     // do stuff...

     if ( no_more_processing )
     {
   	 return true
     }

     return false
   }
   ```

The `signal_str` parameter passed to the handler function is a string that identifies the signal that has been given. This string will correspond to the `signal_str` parameter values of [`fe.signal()`](#fesignal)

The signal handler function should return a boolean value. It should return `true` if no more processing should be done on this signal. It should return `false` if signal processing is to continue, in which case this signal will be dealt with in the default manner by the frontend.

---

### `fe.remove_signal_handler()`

```squirrel
fe.remove_signal_handler( environment, function_name )
fe.remove_signal_handler( function_name )
```

Remove a signal handler that has been added with the [`fe.add_signal_handler()`](#feadd_signal_handler) function.

**Parameters**

-  `environment` - The squirrel object that the signal handler function is associated with (default value: the root table of the squirrel vm)
-  `function_name` - A string naming the signal handler function to remove.

**Return Value**

-  None.

---

### `fe.do_nut()`

```squirrel
fe.do_nut( name )
```

Execute another Squirrel script.

**Parameters**

-  `name` - The name of the script file. If a relative path is provided, it is treated as relative to the directory for the layout/plugin that called this function.

**Return Value**

-  `true` if the file was loaded, `false` if it was not found.

---

### `fe.load_module()`

```squirrel
fe.load_module( name )
fe.load_module( name, version )
```

Loads a required module. A missing or incompatible module raises a load error. When AM+ can download a matching official release, initialization restarts after installation.

**Parameters**

-  `name` - The module name. A path relative to `modules/` can also load a local module script.
-  `version` - Optional. `2` or `"2"` selects the newest installed 2.x release. `"2.5"` requires 2.5.0 or newer within 2.x. `"2.5.0"` selects that exact release.

With no version argument, a compatible custom module takes precedence. For official modules, setting [`fe.version`](#feversion) selects the newest bundled major. Otherwise AM+ selects the oldest bundled major. Within that major, AM+ loads the latest installed release.

**Return Value**

-  `true` when the module loads.

### `fe.version`

Set the minimum AM+ version using the same integer format as `FeVersionNum`. For example, `fe.version = 400` requires AM+ 4.0.0 or newer. Declare it before loading modules. `fe.layout.version` selects the layout model independently.

---

### `fe.plugin_command()`

```squirrel
fe.plugin_command( executable, arg_string )
fe.plugin_command( executable, arg_string, environment, callback_function )
fe.plugin_command( executable, arg_string, callback_function )
```

Execute a command and wait until the command is done.

**Parameters**

-  `executable` - The name of the executable to run.
-  `arg_string` - The arguments to pass when running the executable.
-  `environment` - The squirrel object that the callback function is associated with.
-  `callback_function` - A string containing the name of the function in Squirrel to call with any output that the executable provides on stdout.

**Return Value**

-  None.

**Callback**

-  The function should be in the following form:

   ```squirrel
   function callback_function( op )
   {
     // do stuff...
   }
   ```

   If provided, this function will get called repeatedly with chunks of the command output in `op`.

**Notes**

-  `op` is not necessarily aligned with the start and the end of the lines of output from the command. In any one call `op` may contain data from multiple lines and that may begin or end in the middle of a line.

---

### `fe.plugin_command_bg()`

```squirrel
fe.plugin_command_bg( executable, arg_string )
```

Execute a command in the background and return immediately.

**Parameters**

-  `executable` - The name of the executable to run.
-  `arg_string` - The arguments to pass when running the executable.

**Return Value**

-  None.

---

### `fe.get_input_mappings()` 🔶

```squirrel
fe.get_input_mappings()
```

Get the Attract-Mode Plus Control input mappings.

**Parameters**

-  None.

**Return Value**

-  A table containing the Attract-Mode Plus `control` settings, in the format:

```squirrel
{
	signal = ["input1", "input2+input3"]
}
```

---

### `fe.get_general_config()` 🔶

```squirrel
fe.get_general_config()
```

Get the Attract-Mode Plus general configuration settings.

**Parameters**

-  None.

**Return Value**

-  A table containing the Attract-Mode Plus `general` configuration settings.

---

### `fe.get_config()`

```squirrel
fe.get_config()
```

Get the user configured settings for this layout/plugin/screensaver/intro.

**Parameters**

-  None.

**Return Value**

-  A table containing the [User Config](#user-config) settings.

**Notes**

-  This function will _not_ return valid settings when called from a callback function registered with [`fe.add_ticks_callback()`](#feadd_ticks_callback), [`fe.add_transition_callback()`](#feadd_transition_callback) or [`fe.add_signal_handler()`](#feadd_signal_handler).

---

### `fe.set_config()` 🔶

```squirrel
fe.set_config( config )
```

Set the user configured settings for this layout/plugin/screensaver/intro.

**Parameters**

-  A table containing the [User Config](#user-config) settings.

**Return Value**

-  None.

---

### `fe.get_text()`

```squirrel
fe.get_text( text )
fe.get_text( text, index_offset )
fe.get_text( text, index_offset, filter_offset )
```

Translate the given `text` into the user's language, then perform [_Magic Tokens_](#magic-tokens) replacement. Available translations are limited to the content found within the GUI, and if no matches are found the given text will be used.

**Parameters**

-  `text` - The text string to translate.
-  `index_offset` - The offset (from the current selection) of the game to use for _Magic Tokens_. i.e. `-1` = previous game, `0` = current game, `1` = next game, and so on. Default value is `0`.
-  `filter_offset` - The offset (from the current filter) of the filter containing the selection to use for _Magic Tokens_. i.e. `-1` = previous filter, `0` = current filter. Default value is `0`.

**Return Value**

-  A string containing the translated text.

---

### `fe.get_url()` 🔶

```squirrel
fe.get_url( url, file_path )
```

Download a file from provided url address. When `file_path` is relative the file will be saved to the layout's folder.

**Parameters**

-  `url` - An internet address of the file to download.
-  `file_path` - A destination folder set as an absolute path, or a relative path inside the layout's folder.

---

### `fe.log()` 🔶

```squirrel
fe.log( text )
```

Print a string into the console. It's an alternative to Squirrel `print()` function, which does not always show up immediately.

**Parameters**

-  `text` - A string of text to print in the console

---

## Objects and Variables

### `fe.ambient_sound`

An instance of the [`fe.Music`](#femusic-) class and can be used to control the ambient audio track.

### `fe.layout`

An instance of the [`fe.LayoutGlobals`](#felayoutglobals) class and is where global layout settings are stored.

### `fe.grid`

The layout's [`fe.Grid`](#fegrid-1) instance. Its bounds, dimensions and settings stay current when the layout or grid changes. Inside a plugin, `fe.grid` still refers to the layout grid.

### `fe.plugin`

A shared table for plugin data. Its [grid settings](#grid-coordinates) are independent for each plugin and also apply inside that plugin's callbacks. Custom table entries remain shared. Use `fe.plugin.grid.set_size()` to define plugin coordinates and `fe.plugin.grid` to access its [`fe.Grid`](#fegrid-1) settings, bounds and dimensions. A stored grid reference continues to refer to that plugin's grid. These are available from plugins and their callbacks.

### `fe.list`

An instance of the [`fe.CurrentList`](#fecurrentlist) class and is where current display settings are stored.

### `fe.cache`

An instance of the [`fe.Cache`](#fecache-1) class that provides script access to the unified resource cache.

### `fe.overlay`

An instance of the [`fe.Overlay`](#feoverlay-1) class and is where overlay functionality may be accessed.

### `fe.obj`

Contains the Attract-Mode Plus draw list. It is an array of [`fe.Image`](#feimage), [`fe.Text`](#fetext), [`fe.ListBox`](#felistbox), and [`fe.Rectangle`](#ferectangle-) instances.

### `fe.displays`

Contains information on the available displays. It is an array of [`fe.Display`](#fedisplay) instances.

### `fe.filters`

Contains information on the available filters. It is an array of [`fe.Filter`](#fefilter) instances.

### `fe.monitors`

An array of [`fe.Monitor`](#femonitor) instances, and provides the mechanism for interacting with the various monitors in a multi-monitor setup. There will always be at least one entry in this list, and the first entry will always be the _primary_ monitor.

### `fe.script_dir`

When Attract-Mode Plus runs a layout or plugin script, `fe.script_dir` is set to the layout or plugin's directory.

### `fe.script_file`

When Attract-Mode Plus runs a layout or plugin script, `fe.script_file` is set to the name of the layout or plugin script file.

### `fe.module_dir`

When Attract-Mode Plus runs a module script, `fe.module_dir` is set to the module's directory.

### `fe.nv`

A table that can be used for persistent data storage, `fe.nv` is accessible to all Layouts, Modules and Plugins. The table is automatically loaded on startup, and saved to disk on shutdown, layout change, and after control inputs. All basic types can be stored: `boolean`, `integer`, `float`, `string`, `array` and `table`.

---

## Classes

### `fe.LayoutGlobals`

This class is a container for global layout settings. The instance of this class is the [`fe.layout`](#felayout) object. This class cannot be otherwise instantiated in a script.

**Properties**

-  `version` - Get/set the layout or plugin's transition version. Set to `4` or higher to enable [asynchronous artwork loading and version 4 transitions](#version-4-transitions). Included files/modules use the same setting. Each selection change, list change or end of navigation uses the version set before its first callback. **Legacy (version 3):** Defaults to `3` when not set.
-  `width` - Get/set the layout width in pixels. Use `fe.grid.width` for its width in grid coordinates.
-  `height` - Get/set the layout height in pixels. Use `fe.grid.height` for its height in grid coordinates.
-  `font` - Get/set the filename of the font which will be used for text and listbox objects in this layout.
-  `base_rotation` - Get the base orientation of Attract-Mode Plus which is in Settings. This property cannot be set from the script. This can be one of the following values:
   -  `RotateScreen.None` (default)
   -  `RotateScreen.Right`
   -  `RotateScreen.Flip`
   -  `RotateScreen.Left`
-  `toggle_rotation` - Get/set the "toggle" orientation of the layout. The toggle rotation is added to the rotation set in general settings to determine what the actual rotation is at any given time. The user can change this value using the Rotation Toggle inputs. This can be one of the following values:
   -  `RotateScreen.None` (default)
   -  `RotateScreen.Right`
   -  `RotateScreen.Flip`
   -  `RotateScreen.Left`
-  `page_size` - Get/set the number of entries to jump each time the `"Next Page"` or `"Previous Page"` button is pressed.
-  `preserve_aspect_ratio` - Get/set whether the overall layout aspect ratio should be preserved by the frontend. Default value is `false`.
-  `crop` 🔶 - Get/set whether the layout is clipped to its monitor and layout bounds. Default value is `true`.
-  `time` - Get the number of milliseconds that the layout has been showing.
-  `mouse_pointer` 🔶 - When set to `true` mouse pointer will be visible.
-  `nv` 🔶 - A table that can be used for persistent data storage, much like [`fe.nv`](#fenv) - but only available to the current Layout.

**Member Functions**

-  `redraw()` 🔶 - Adds the ability to process `tick()` and redraw the screen during computationally intensive loops in transition and signal callbacks. DO NOT call this function inside `tick()` callback. It will result in an infinite loop and the frontend will crash.

**Notes**

-  For new layouts, define coordinates with `fe.grid.set_size()` and keep the native pixel dimensions. `width` and `height` always read and write pixels, including inside plugins. Their assignments remain supported for compatibility with older layouts. Use `fe.grid.width` and `fe.grid.height` to read grid dimensions.
-  The actual rotation of the layout can be determined using the following equation: `( fe.layout.base_rotation + fe.layout.toggle_rotation ) % 4`

---

### `fe.Grid`

Access a grid through `fe.grid`, `surface.grid`, `fe.monitors[n].grid` or `fe.plugin.grid`. A stored grid reference stays current when its settings or pixel dimensions change. This class cannot be instantiated in a script.

**Properties**

-  `left`, `top`, `right`, `bottom` - Read-only visible bounds in grid coordinates.
-  `width`, `height` - Read-only visible dimensions in grid coordinates: `right - left` and `bottom - top`.
-  `uniform` - Get/set equal horizontal and vertical grid-unit sizes. Default is `false`.
-  `centered` - Get/set centering of the specified uniform grid range. Inactive in pixels or with nonuniform scaling. Default is `false`.
-  `pixel_snap` - Get/set snapping of rendered geometry, including text and listbox alignment. Position and size properties retain fractional grid coordinates. Default is `false`.

**Member Functions**

-  `set_size(size)` - Start at `(0, 0)` with the given size on both axes. Use `0` for pixels (the default).
-  `set_size(width, height)` - Start at `(0, 0)` with independent axis sizes.
-  `set_size(x, y, width, height)` - Set the grid's starting point, width and height.

Call `fe.grid.set_size()`, `surface.grid.set_size()`, `monitor.grid.set_size()` or `fe.plugin.grid.set_size()`. See [Grid coordinates](#grid-coordinates) for scaling, centering and reading property values.

### `fe.CurrentList`

This class is a container for status information regarding the current display. The instance of this class is the [`fe.list`](#felist) object. This class cannot be otherwise instantiated in a script.

**Properties**

-  `name` - Get the name of the current display.
-  `display_index` - Get the index of the current display. Use the [`fe.set_display()`](#feset_display) function if you want to change the current display. If this value is less than `0`, then the "Displays Menu" (with a custom layout) is currently showing.
-  `filter_index` - Get/set the index of the currently selected filter, see [`fe.filters`](#fefilters) for the list of available filters.
-  `index` - Get/set the index of the currently selected game.
-  `search_rule` - Get/set the search rule applied to the current game list. If you set this and the resulting search finds no results, then the current game list remains displayed in its entirety. If there are results, then those results are shown instead, until search_rule is cleared or the user navigates away from the display/filter.
-  `size` - Get the size of the current game list. If a search rule has been applied, this will be the number of matches found (if any)
-  `clones_list` 🔶 - Returns `true` if the current list contains game clones.
-  `tags` 🔶 - Returns array containing the available tags for the current list.

---

### `fe.Cache`

This class provides access to the unified resource cache through [`fe.cache`](#fecache). It cannot be instantiated in a script.

Images, sounds, fonts and compiled shaders are kept in the unified resource cache for reuse. Images are cached as GPU textures, so a cached image does not need to be read, decoded or uploaded again. Caching does not keep a second copy of the decoded image in RAM.

Playback from `fe.Music` and video artwork is not cached.

The **Cache Size** setting (`cache_mbytes` in `attract.cfg`) limits the total cache size for these items. The least recently used items are removed first, but items still in use or loaded for the next transition are kept. Their memory usage may exceed the limit. Setting the limit to `0` disables caching of unused items; background loading continues.

Image uploads use two additional 32 MiB buffers outside this limit.

**Properties**

-  `size` - Get the total tracked memory used by cached images, sounds, fonts and compiled shaders (in bytes), including image mipmaps.
-  `max_size` - Get the configured size limit for the unified resource cache (in bytes).
-  `bg_load` - Get/set the layout/plugin's artwork loading behavior; included modules use the same setting. Default `false`: `NewList`, `NewSelection` and `EndNavigation` wait for artwork requested during initialization or their matching preparation callbacks. Setting to `true` runs them without waiting. Artwork loads in the background in both cases; filename assignments outside initialization and preparation do not delay these callbacks. See [version 4 transitions](#version-4-transitions).

**Member Functions**

-  `add_image( filename )` - Queue `filename` for caching, or mark a cached image as "most recently used". If filename is contained in an archive, the parameter should be formatted: `"<archive_name>|<filename>"`

**Legacy (version 3):** Images load synchronously by default. `bg_load = true` enables background image loading.

---

### `fe.Overlay`

This class is a container for overlay functionality. The instance of this class is the [`fe.overlay`](#feoverlay) object. This class cannot be otherwise instantiated in a script.

**Properties**

-  `is_up` - Get whether the overlay is currently being displayed (i.e. config mode, etc).
-  `list_index` - Returns the index of the overlay option that is currently selected.
-  `list_size` - Get the size of the overlay options list.

**Member Functions**

-  `set_custom_controls( caption_text, options_listbox )`
-  `set_custom_controls( caption_text )`
-  `set_custom_controls()` - Customise the overlay used for Display, Filter, Tag and Exit menus. The `caption_text` parameter is the [`fe.Text`](#fetext) object used to display the caption (i.e. `"Exit Attract-Mode Plus?"`). The `options_listbox` parameter is the [`fe.Listbox`](#felistbox) object used to display the overlay options. The `Configure > Settings > Custom Overlay` setting must be enabled to allow custom controls.
-  `clear_custom_controls()` - Tell the frontend that the layout will NOT do any custom control handling for overlay menus. This will result in the frontend using its built-in default menus instead for overlays.
-  `list_dialog( options, title, default_sel, cancel_sel )`
-  `list_dialog( options, title, default_sel )`
-  `list_dialog( options, title )`
-  `list_dialog( options )` - The list_dialog function prompts the user with a menu containing a list of options, returning the index of the selection. The `options` parameter is an array of strings that are the menu options to display in the list. The `title` parameter is a caption for the list. `default_sel` is the index of the entry to be selected initially (default is `0`). `cancel_sel` is the index to return if the user cancels (default is `-1`). The return value is the index selected by the user.
-  `edit_dialog( msg, text )` - Prompt the user to input/edit text. The `msg` parameter is the prompt caption. `text` is the initial text to be edited. The return value a the string of text as edited by the user.
-  `splash_message( msg, footer_msg )`
-  `splash_message( msg )` - Immediately provide text feedback to the user. This could be useful during computationally-intensive operations. The `footer_msg` text is displayed in the footer.

---

### `fe.Display`

This class is a container for information about the available displays. Instances of this class are contained in the [`fe.displays`](#fedisplays) array. This class cannot otherwise be instantiated in a script.

**Properties**

-  `name` - Get the name of the display.
-  `layout` - Get the layout used by this display.
-  `romlist` - Get the romlist used by this display.
-  `in_cycle` - Get whether the display is shown in the prev display/next display cycle.
-  `in_menu` - Get whether the display is shown in the "Displays Menu"
-  `size` - Get the number of items after applying the display's global filter. With Group Clones enabled, each clone group counts once. Returns `-1` when the count is unavailable.

---

### `fe.Filter`

This class is a container for information about the available filters. Instances of this class are contained in the [`fe.filters`](#fefilters) array. This class cannot otherwise be instantiated in a script.

**Properties**

-  `name` - Get the filter name.
-  `index` - Get the index of the currently selected game in this filter.
-  `size` - Get the size of the game list in this filter.
-  `sort_by` - Get the attribute that the game list has been sorted by. Will be equal to one of the following values:
   -  `Info.NoSort`
   -  `Info.Name`
   -  `Info.Title`
   -  `Info.Emulator`
   -  `Info.CloneOf`
   -  `Info.Year`
   -  `Info.Manufacturer`
   -  `Info.Category`
   -  `Info.Players`
   -  `Info.Rotation`
   -  `Info.Control`
   -  `Info.Status`
   -  `Info.DisplayCount`
   -  `Info.DisplayType`
   -  `Info.AltRomname`
   -  `Info.AltTitle`
   -  `Info.Extra`
   -  `Info.Buttons`
   -  `Info.Series`
   -  `Info.Language`
   -  `Info.Region`
   -  `Info.Rating`
   -  `Info.Favourite`
   -  `Info.Tags`
   -  `Info.PlayedCount`
   -  `Info.PlayedTime`
   -  `Info.PlayedLast`
   -  `Info.PlayedSession`
   -  `Info.PlayedLongest`
   -  `Info.Score`
   -  `Info.Votes`
   -  `Info.FileIsAvailable`
-  `reverse_order` - [boolean] Will be equal to `true` if the list order has been reversed.
-  `list_limit` - Get the value of the list limit applied to the filter game list.

---

### `fe.Monitor`

Each monitor supports the [grid functions and properties](#grid-coordinates). `fe.monitors[0]` shares `fe.layout` settings; additional monitors have independent grids based on their own dimensions.

This class represents a monitor in Attract-Mode Plus, and provides the interface to the extra monitors in a multi-monitor setup. Instances of this class are contained in the [`fe.monitors`](#femonitors) array. This class cannot otherwise be instantiated in a script.

**Properties**

-  `num` - Get the monitor number.
-  `width` - Get the monitor width in pixels, regardless of its grid settings. Use `grid.width` for its width in grid coordinates.
-  `height` - Get the monitor height in pixels, regardless of its grid settings. Use `grid.height` for its height in grid coordinates.
-  `grid` - Read-only access to the monitor's [`fe.Grid`](#fegrid-1).

**Member Functions**

-  `add_image()` - Add an image to the end of this monitor's draw list, see [`fe.add_image()`](#feadd_image).
-  `add_artwork()` - Add an artwork to the end of this monitor's draw list, see [`fe.add_artwork()`](#feadd_artwork).
-  `add_clone()` - Add a clone to the end of this monitor's draw list, see [`fe.add_clone()`](#feadd_clone).
-  `add_text()` - Add a text to the end of this monitor's draw list, see [`fe.add_text()`](#feadd_text).
-  `add_listbox()` - Add a listbox to the end of this monitor's draw list, see [`fe.add_listbox()`](#feadd_listbox).
-  `add_surface()` - Add a surface to the end of this monitor's draw list, see [`fe.add_surface()`](#feadd_surface).
-  `add_rectangle()` - Add a rectangle to the end of this monitor's draw list, see [`fe.add_rectangle()`](#feadd_rectangle-).

**Notes**

-  As of this writing, multiple monitor support has not been implemented for the `OS X` version of Attract-Mode Plus.
-  The first entry in the [`fe.monitors`](#femonitors) array is always the _primary_ display for the system.

---

### `fe.Group`

The class representing a group of drawables in Attract-Mode Plus. Instances of this class are returned by [`fe.add_group()`](#feadd_group) and the corresponding `add_group()` functions on monitors, surfaces and groups. This class cannot be otherwise instantiated in a script.

**Properties**

-  `x` - Get/set the x position of the group (in the parent's grid coordinates).
-  `y` - Get/set the y position of the group (in the parent's grid coordinates).
-  `width` - Get/set the width of the group (in the parent's grid coordinates).
-  `height` - Get/set the height of the group (in the parent's grid coordinates).
-  `grid` - Read-only access to the group's [`fe.Grid`](#fegrid-1). It controls the coordinates of its children and defaults to pixels.
-  `visible` - Get/set whether the group is visible (boolean). Default value is `true`. Hiding the group hides its children without changing their `visible` values.
-  `stencil` - Get/set the image used as a stencil for this group's children. See [Drawable stencils](#drawable-stencils).
-  `stencil_invert` - Get/set whether to draw outside the stencil instead of inside. Default is `false`.
-  `type` - Get the group object type. Returns `Type.Group`.
-  `rotation` - Get/set rotation around the z axis in degrees. Default value is `0`.
-  `rotation_order` - Get/set the order in which the axes are rotated. Default value is `Rotation.XYZ`.
-  `red` - Get/set the red colour level applied to each child. Range is `[0...255]`. Default value is `255`.
-  `green` - Get/set the green colour level applied to each child. Range is `[0...255]`. Default value is `255`.
-  `blue` - Get/set the blue colour level applied to each child. Range is `[0...255]`. Default value is `255`.
-  `alpha` - Get/set the alpha level applied to each child. Range is `[0...255]`. Default value is `255`.
-  `index_offset` - Get/set the offset added to each child's `index_offset`. Default value is `0`. See Notes below.
-  `filter_offset` - Get/set the offset added to each child's `filter_offset`. Default value is `0`. See Notes below.
-  `anchor` - Get/set the anchor for position and size. Uses the same `Anchor` modes as [`fe.Image`](#feimage). Default value is `Anchor.TopLeft`.
-  `anchor_x` - Get/set the x position of the anchor as a fraction of the width. Default value is `0.0`.
-  `anchor_y` - Get/set the y position of the anchor as a fraction of the height. Default value is `0.0`.
-  `rotation_origin` - Get/set the midpoint for rotation. Uses the same `Origin` modes as [`fe.Image`](#feimage). Default value is `Origin.TopLeft`.
-  `rotation_origin_x` - Get/set the x position of the rotation origin as a fraction of the width. Default value is `0.0`.
-  `rotation_origin_y` - Get/set the y position of the rotation origin as a fraction of the height. Default value is `0.0`.
-  `transform_origin` - Get/set the shared midpoint for position, size and rotation. Setting it updates both the anchor and rotation origin. Default value is `Origin.TopLeft`.
-  `transform_origin_x` - Get/set the x component of the shared midpoint as a fraction of the width. Default value is `0.0`.
-  `transform_origin_y` - Get/set the y component of the shared midpoint as a fraction of the height. Default value is `0.0`.
-  `zorder` - Get/set the group's order as a single block in its parent's draw list. Default value is `0`. Children are ordered within the group.
-  `group` - Get/set the parent group. Set to `null` to return to the containing monitor or surface. This property is available on all drawables.
-  `items` - Get an array of the group's direct children in draw order. Editing the array does not change group membership.

**Member Functions**

-  `add_item( obj )` - Move an existing object into the group, retaining its local properties. Assigning `obj.group = group` has the same effect. Adding an existing member is harmless.
-  `remove_item( obj )` - Remove a direct child from all ancestor groups, retaining its local values. Assigning `obj.group = null` has the same effect. The object returns to the containing monitor or surface.
-  `detach_item( obj )` - Remove a direct child while preserving its current transform, tint, visibility and selection. `obj.detach()` is available on all drawable types and has the same effect.
-  `detach()` - Remove this group from its parent group, following the same rules as `detach_item()`.
-  `set_rgb( r, g, b, a? )` - Set the red, green, blue and optionally alpha colour values. Range is `[0...255]`.
-  `set_pos( x, y )` - Set the group position (in the parent's grid coordinates).
-  `set_pos( x, y, width, height )` - Set the group position and size (in the parent's grid coordinates).
-  `set_anchor( x, y )` - Set the anchor for position and size. Use `0.5` for the centre of either axis in x and y.
-  `set_rotation_origin( x, y )` - Set the midpoint for rotation. Use `0.5` for the centre of either axis in x and y.
-  `set_transform_origin( x, y )` - Set the x and y coordinates of both the anchor and the rotation origin.
-  `move( property )` - Get the animation object for a numeric property. See [Animation](#animation-) for the other forms.
-  `add_image()` - Add an image to this group, see [`fe.add_image()`](#feadd_image).
-  `add_artwork()` - Add artwork to this group, see [`fe.add_artwork()`](#feadd_artwork).
-  `add_clone()` - Add a clone to this group, see [`fe.add_clone()`](#feadd_clone).
-  `add_text()` - Add text to this group, see [`fe.add_text()`](#feadd_text).
-  `add_listbox()` - Add a listbox to this group, see [`fe.add_listbox()`](#feadd_listbox).
-  `add_rectangle()` - Add a rectangle to this group, see [`fe.add_rectangle()`](#feadd_rectangle-).
-  `add_surface()` - Add a surface to this group, see [`fe.add_surface()`](#feadd_surface).
-  `add_group()` - Add a nested group, see [`fe.add_group()`](#feadd_group).

**Notes**

-  An object can join a group on the same monitor or inside the same surface. A group cannot contain itself, even through nested groups.
-  Moving an object to another group or removing it with `remove_item()` keeps its property values and running animations. For example, `x` and `y` keep their values, but the object can appear in a different place because those coordinates are relative to its new parent.
-  The group's transforms apply to its children while their property values remain local. The group's width and height set the bounds used by its grid. If rotation takes the group out of alignment with the screen, its children keep their fractional positions and sizes even with `grid.pixel_snap` enabled.
-  Group selection offsets apply to artwork, dynamic image filenames, text and listboxes. For example, a group with `index_offset = 45` and an image with `index_offset = 1` display index `46`. Clones follow the original image's selection. To offset objects inside a surface, put them in a group inside that surface.
-  Detaching keeps the object's on-screen position, size and rotation, along with its inherited tint, visibility and selection offsets. `x` and `y` use the destination parent's coordinates after detaching. Position animations stop, and other animations continue.
-  When removed or detached, an object is placed after the outermost group it belonged to and takes that group's `zorder`.

---

### `fe.Image`

The class representing an image in Attract-Mode Plus. Instances of this class are returned by the [`fe.add_image()`](#feadd_image), [`fe.add_artwork()`](#feadd_artwork), [`fe.add_surface()`](#feadd_surface) and [`fe.add_clone()`](#feadd_clone) functions and also appear in the [`fe.obj`](#feobj) array (the Attract-Mode Plus draw list). This class cannot be otherwise instantiated in a script.

**Properties**

-  `x` - Get/set the x position of the image (in grid coordinates).
-  `y` - Get/set the y position of the image (in grid coordinates).
-  `width` - Get/set the width of the image (in grid coordinates). Setting this property will set `auto_width` to `false`. See [Notes](#artwork-notes).
-  `height` - Get/set the height of the image (in grid coordinates). Setting this property will set `auto_height` to `false`. See [Notes](#artwork-notes).
-  `grid` - Surface only: read-only access to its internal [`fe.Grid`](#fegrid-1). Its dimensions use the surface's texture, independently of the surface's displayed size.
-  `auto_width` 🔶 - Get/set if using automatic width, which updates `width` to match the current texture. Default is `true`.
-  `auto_height` 🔶 - Get/set if using automatic height, which updates `height` to match the current texture. Default is `true`.
-  `visible` - Get/set whether image is visible (boolean). Default value is `true`.
-  `type` - Get the image object type. Images return `Type.Image`, artwork returns `Type.Artwork`, and surfaces return `Type.Surface`.
-  `magic` - Get whether the image object uses [_Magic Tokens_](#magic-tokens) (boolean).
-  `rotation` - Get/set rotation of image around its rotation origin. Range is `[0...360]`. Default value is `0`.
-  `red` - Get/set red colour level for image. Range is `[0...255]`. Default value is `255`.
-  `green` - Get/set green colour level for image. Range is `[0...255]`. Default value is `255`.
-  `blue` - Get/set blue colour level for image. Range is `[0...255]`. Default value is `255`.
-  `alpha` - Get/set alpha level for image. Range is `[0...255]`. Default value is `255`.
-  `index_offset` - Get/set offset from current selection for the artwork/ dynamic image to display. For example, set to `-1` for the image corresponding to the previous list entry, or `1` for the next list entry, etc. Default value is `0`.
-  `filter_offset` - Get/set filter offset from current filter for the artwork/dynamic image to display. For example, set to `-1` for an image indexed in the previous filter, or `1` for the next filter, etc. Default value is `0`.
-  `skew_x` - Get/set the amount of x-direction image skew (in layout coordinates). Default value is `0`. Use a negative value to skew the image to the left instead.
-  `skew_y` - Get/set the amount of y-direction image skew (in layout coordinates). Default value is `0`. Use a negative value to skew the image up instead.
-  `pinch_x` - Get/set the amount of x-direction image pinch (in layout coordinates). Default value is `0`. Use a negative value to expand towards the bottom instead.
-  `pinch_y` - Get/set the amount of y-direction image pinch (in layout coordinates). Default value is `0`. Use a negative value to expand towards the right instead.
-  `texture_width` - Get the width of the image texture (in pixels), see [Notes](#artwork-notes).
-  `texture_height` - Get the height of the image texture (in pixels), see [Notes](#artwork-notes).
-  `subimg_x` - Get/set the x position of top left corner of the image texture sub-rectangle to display. Default value is `0`.
-  `subimg_y` - Get/set the y position of top left corner of the image texture sub-rectangle to display. Default value is `0`.
-  `subimg_width` - Get/set the width of the image texture sub-rectangle to display. Default value is `texture_width`.
-  `subimg_height` - Get/set the height of the image texture sub-rectangle to display. Default value is `texture_height`.
-  `fit` 🔶 - Get/set the texture fitting method. Can be set to one of the following modes:
   -  `Fit.None` - The texture remains unscaled.
   -  `Fit.Fill` (default) - The texture is stretched to fill the entire image.
   -  `Fit.Contain` - The texture is resized to fit within the image while maintaining its aspect-ratio. Letter-boxing may occur.
   -  `Fit.Cover` - The texture is resized to completely cover the image while maintaining its aspect-ratio. Cropping may occur where the texture overlaps.
-  `fit_anchor` 🔶 - Set the anchor for textures that don't fill the image, usually `Fit.Contain` and `Fit.Cover`. See the available modes for `anchor` below. Default is `Anchor.Centre`.
-  `fit_anchor_x` 🔶 - Get/set the x position of the texture anchor. Range is `[0.0...1.0]`. Default value is `0.5`.
-  `fit_anchor_y` 🔶 - Get/set the y position of the texture anchor. Range is `[0.0...1.0]`. Default value is `0.5`.
-  `fit_x` 🔶 - Get the rendered texture x position in pixels, relative to the image.
-  `fit_y` 🔶 - Get the rendered texture y position in pixels, relative to the image.
-  `fit_width` 🔶 - Get the rendered texture width in pixels.
-  `fit_height` 🔶 - Get the rendered texture height in pixels.
-  `crop` 🔶 - [boolean] Get/set whether textures using `Fit.Cover` have their overlap clipped. Default value is `true`.
-  `letterbox` 🔶 - Get/set black letterboxing around the image when `preserve_aspect_ratio` is `true`. Default is `false` (transparent).
-  `sample_aspect_ratio` - Get the [pixel aspect ratio](https://en.wikipedia.org/wiki/Pixel_aspect_ratio) of the texture, which is the width of a pixel divided by its height. Commonly found in CRT video sources, as they usually contain non-square pixels.
-  `force_aspect_ratio` 🔶 - Get/set the aspect ratio to use for the texture. Forces a texture to display at the given aspect ratio. Default is `0`, which disables it.
-  `preserve_aspect_ratio` - Get/set whether the `sample_aspect_ratio` or `forced_aspect_ratio` is to be preserved. Default value is `false`.
-  `origin_x` - (deprecated) Get/set the x origin in pixels for position, scale, and rotation. Other anchor and origin properties will be offset by this value. Default is `( 0, 0 )` (top-left corner).
-  `origin_y` - (deprecated) Get/set the y origin in pixels for position, scale, and rotation. Other anchor and origin properties will be offset by this value. Default is `( 0, 0 )` (top-left corner).
-  `transform_origin` 🔶 - Get/set the origin for position, scale and rotation. Can be set to one of the following modes:
   -  `Origin.Left`
   -  `Origin.Centre`
   -  `Origin.Right`
   -  `Origin.Top`
   -  `Origin.Bottom`
   -  `Origin.TopLeft` (default)
   -  `Origin.TopRight`
   -  `Origin.BottomLeft`
   -  `Origin.BottomRight`
-  `anchor` 🔶 - Get/set the midpoint for position and scale. Can be set to one of the following modes:
   -  `Anchor.Left`
   -  `Anchor.Centre`
   -  `Anchor.Right`
   -  `Anchor.Top`
   -  `Anchor.Bottom`
   -  `Anchor.TopLeft` (default)
   -  `Anchor.TopRight`
   -  `Anchor.BottomLeft`
   -  `Anchor.BottomRight`
-  `rotation_origin` 🔶 - Set the midpoint for rotation. Can be set to one of the following modes:
   -  `Origin.Left`
   -  `Origin.Centre`
   -  `Origin.Right`
   -  `Origin.Top`
   -  `Origin.Bottom`
   -  `Origin.TopLeft` (default)
   -  `Origin.TopRight`
   -  `Origin.BottomLeft`
   -  `Origin.BottomRight`
   -  `Anchor` and `Origin` values are bitmaskable for example `Anchor.Left | Anchor.Top` is equivalent to `Anchor.TopLeft`.
-  `transform_origin_x` 🔶 - Get/set the x position of the midpoint for position, scale, and rotation. This value will become invalid if `anchor_x` or `rotation_origin_x` is manually changed afterward. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `transform_origin_y` 🔶 - Get/set the y position of the midpoint for position, scale, and rotation. This value will become invalid if `anchor_y` or `rotation_origin_y` is manually changed afterward. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `anchor_x` 🔶 - Get/set the x position of the midpoint for position and scale. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `anchor_y` 🔶 - Get/set the y position of the midpoint for position and scale. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `rotation_origin_x` 🔶 - Get/set the x position of the midpoint for rotation. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `rotation_origin_y` 🔶 - Get/set the y position of the midpoint for rotation. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `video_flags` - _[image & artwork only]_ Get/set video flags for this object. These flags allow you to override the default video playback behaviour. Can be set to any combination of none or more of the following (i.e. `Vid.NoAudio | Vid.NoLoop`):
   -  `Vid.Default`
   -  `Vid.ImagesOnly` (disable video playback, display images instead)
   -  `Vid.NoAudio` (silence the audio track)
   -  `Vid.NoAutoStart` (don't automatically start video playback)
   -  `Vid.NoLoop` (don't loop video playback)
-  `video_playing` - _[image & artwork only]_ [boolean] Get/set whether video is currently playing in this artwork. Video decoding and its audio track run in the background; audio continues during slow layout callbacks. Displayed frames update when the frontend can render again. Automatic loops rewind on the background producer and reuse its audio stream. Setting this to `false` stops both tracks; setting it to `true` restarts playback from the beginning.
-  `video_duration` - Get the video duration (in milliseconds).
-  `video_time` - Get the current video playback time (in milliseconds). For videos with audio, this follows audio consumption. Muting the audio track keeps the playback clock running.
-  `file_name` - _[image & artwork only]_ Get/set the name of the image/video file being shown. If you set this on an artwork or a dynamic image object it will get reset the next time the user changes the game selection. If file_name is contained in an archive, this string should be formatted: "<archive_name>|<filename>". Setting this in `ToNewList`, `ToNewSelection` or `ToEndNavigation` loads the next image or video. Reading `file_name`, `texture_width` or `texture_height` in those callbacks still returns the values for the image or video currently displayed.
-  `loaded` - _[image & artwork only]_ Get the current image, or video loading status.
-  `shader` - Get/set the GLSL shader for this image. This can only be set to an instance of the class [`fe.Shader`](#feshader).
-  `trigger` - Get/set the transition that starts loading artwork/dynamic images. Default `Transition.ToNewSelection`; set `Transition.ToEndNavigation` to load when navigation stops. With `fe.cache.bg_load = false`, the new artwork is ready before the matching `NewSelection` or `EndNavigation` callbacks.
-  `smooth` - Get/set whether the image is to be smoothed. Default value can be configured in `attract.cfg`.
-  `stencil` - Get/set the image used as a stencil for this image. See [Drawable stencils](#drawable-stencils).
-  `stencil_invert` - Get/set whether to draw outside the stencil instead of inside. Default is `false`.
-  `zorder` - Get/set the Image's order in the applicable draw list. Objects with a lower zorder are drawn first, so that when objects overlap, the one with the higher zorder is drawn on top. Default value is `0`.
-  `blend_mode` - Get/set the blend mode for this image. Can have one of the following values:
   -  `BlendMode.Alpha` (default for images and artwork)
   -  `BlendMode.Add`
   -  `BlendMode.Screen`
   -  `BlendMode.Multiply`
   -  `BlendMode.Overlay`
   -  `BlendMode.Premultiplied` (default for surfaces)
   -  `BlendMode.IgnoreAlpha` - Blend source color over the destination while keeping the destination alpha mask unchanged.
   -  `BlendMode.InvertAlpha` - Use the source alpha to cut into the destination alpha.
   -  `BlendMode.InvertRGB` - Use the source colour to invert the destination colour.
   -  `BlendMode.None`
-  `mipmap` - Get/set the automatic generation of mipmap for the image/artwork/video. Setting this to `true` greatly improves the quality of scaled down images. The default value is `false`. It's advised to force anisotropic filtering in the display driver settings if the Image with auto generated mipmap is scaled by the ratio that is not isotropic.
-  `volume` 🔶 - Get/set the volume of played video. Range is `[0...100]`
-  `pan` 🔶 - Get/set the audio panning, which positions the sound within the stereo field from left to right. Default value is `0.0`, which is centre. Range is `[-1.0...1.0]`.
-  `vu` 🔶 - _[video only]_ Get the current VU meter value in mono. Range is `[0.0...1.0]`.
-  `vu_left` 🔶 - _[video only]_ Get the current VU meter value for the left audio channel. Range is `[0.0...1.0]`.
-  `vu_right` 🔶 - _[video only]_ Get the current VU meter value for the right audio channel. Range is `[0.0...1.0]`.
-  `sample` 🔶 - _[video only]_ Get the current mono audio sample value. A low-pass filter is added to attenuate high frequencies for better visualisation. Range is `[-1.0...1.0]`.
-  `sample_left` 🔶 _[video only]_ - Get the left channel of `sample`. Range is `[-1.0...1.0]`.
-  `sample_right` 🔶 _[video only]_ - Get the right channel of `sample`. Range is `[-1.0...1.0]`.
-  `fft` 🔶 - _[video only]_ Get the [Fast Fourier Transform](https://en.wikipedia.org/wiki/Fast_Fourier_transform) data for mono audio as an array of float values. Range is `[0.0...1.0]`. Size of the array is defined by `fft_bands`.
-  `fft_left` 🔶 - _[video only]_ Get the Fast Fourier Transform data for the left audio channel as an array of float values. Range is `[0.0...1.0]`. Size of the array is defined by `fft_bands`.
-  `fft_right` 🔶 - _[video only]_ Get the Fast Fourier Transform data for the right audio channel as an array of float values. Range is `[0.0...1.0]`. Size of the array is defined by `fft_bands`.
-  `fft_bands` 🔶 - _[video only]_ Get/set the Fast Fourier Transform band count. Range is `[2...128]` Default value is `32`.
-  `repeat` 🔶 - Enables texture repeat when set to `true`. Default value is `false`. To see the effect `subimg_width/height` must be set larger than `texture_width/height`
-  `border_scale` 🔶 - Get/set the scaling factor of the border defined by `set_border()`. Default value is `1.0`.
-  `scale_style` 🔶 - Get/set how rendered image and mask borders and padding scale. Default is `Scale.Parent`. See [Drawable style scaling](#drawable-style-scaling).
-  `clear` 🔶 - _[surface only]_ When set to `false` surface is not cleared before the next frame. This can be used for various accumulative effects.
-  `msaa` 🔶 - _[surface only]_ Get/set whether rendering into the surface uses the global anti-aliasing setting. Set to `false` to disable MSAA for this surface. Default value is `true`.
-  `aniso` 🔶 - _[surface only]_ Get/set whether sampling the finished surface texture uses the global anisotropic filtering setting. Set to `false` to disable anisotropic filtering for this surface texture. This does not affect filtering of its contents. Default value is `true`.
-  `redraw` 🔶 - _[surface only]_ When set to `false` surface's content is not redrawn which gives optimization opportunity for hidden surfaces. This in conjunction with `clear = false` can be used to freeze surface's content.
-  `border` 🔶 - Set all four 9-slice region sizes to the same value in pixels.
-  `border_left` 🔶 - Get/set the left 9-slice region size in pixels. Default is `0`.
-  `border_top` 🔶 - Get/set the top 9-slice region size in pixels. Default is `0`.
-  `border_right` 🔶 - Get/set the right 9-slice region size in pixels. Default is `0`.
-  `border_bottom` 🔶 - Get/set the bottom 9-slice region size in pixels. Default is `0`.
-  `padding` 🔶 - Set all four padding offsets to the same value in pixels.
-  `padding_left` 🔶 - Get/set the left padding offset in pixels. Extends the texture beyond the image boundary. Default is `0`.
-  `padding_top` 🔶 - Get/set the top padding offset in pixels. Extends the texture beyond the image boundary. Default is `0`.
-  `padding_right` 🔶 - Get/set the right padding offset in pixels. Extends the texture beyond the image boundary. Default is `0`.
-  `padding_bottom` 🔶 - Get/set the bottom padding offset in pixels. Extends the texture beyond the image boundary. Default is `0`.
-  `mask` 🔶 - Get/set the opacity mask image filename. White reveals the image, black hides it; brightness is multiplied by alpha. Relative paths use the layout/plugin directory. Default is `""`, which disables masking.
-  `mask_border` 🔶 - Set all four mask 9-slice region sizes to the same value in source pixels.
-  `mask_border_left` 🔶 - Get/set the left mask 9-slice region size in source pixels. Default is `0`.
-  `mask_border_top` 🔶 - Get/set the top mask 9-slice region size in source pixels. Default is `0`.
-  `mask_border_right` 🔶 - Get/set the right mask 9-slice region size in source pixels. Default is `0`.
-  `mask_border_bottom` 🔶 - Get/set the bottom mask 9-slice region size in source pixels. Default is `0`.
-  `mask_border_scale` 🔶 - Get/set the scaling factor of the borders defined by `set_mask_border()`. Default is `1.0`.
-  `mask_padding` 🔶 - Set all four mask padding offsets to the same value in pixels.
-  `mask_padding_left` 🔶 - Get/set the left mask padding offset in pixels. Default is `0`.
-  `mask_padding_top` 🔶 - Get/set the top mask padding offset in pixels. Default is `0`.
-  `mask_padding_right` 🔶 - Get/set the right mask padding offset in pixels. Default is `0`.
-  `mask_padding_bottom` 🔶 - Get/set the bottom mask padding offset in pixels. Default is `0`.

**Member Functions**

-  `set_rgb( r, g, b, a? )` - Set the red, green, blue, and optionally alpha colour values for the image. Range is `[0...255]`.
-  `set_pos( x, y )` - Set the image position (in grid coordinates).
-  `set_pos( x, y, width, height )` - Set the image position and size (in grid coordinates).
-  `set_fit_anchor( x, y )` 🔶 - Set the texture anchor, x and y are in `[0.0...1.0]` range, centre is `( 0.5, 0.5 )`
-  `set_transform_origin( x, y )` 🔶 - Set the midpoint for position, scale, and rotation, x and y are in `[0.0...1.0]` range, centre is `( 0.5, 0.5 )`
-  `set_anchor( x, y )` 🔶 - Set the midpoint for position and scale, x and y are in `[0.0...1.0]` range, centre is `( 0.5, 0.5 )`
-  `set_rotation_origin( x, y )` 🔶 - Set the midpoint for rotation, x and y are in `[0.0...1.0]` range, centre is `( 0.5, 0.5 )`
-  `swap( other_img )` - Swap the texture contents of this object (and all of its clones) with the contents of `other_img` (and all of its clones). If an image or artwork is swapped, its video attributes (`video_flags` and `video_playing`) will be swapped as well. Masks are not swapped.
-  `set_border( left, top, right, bottom )` 🔶 - Set the border size in pixels for [9-slice scaling](https://en.wikipedia.org/wiki/9-slice_scaling). The borders define constrained regions at the edges of the image, while the centre region scales normally. Note that pinch has no effect when borders are set.
-  `set_padding( left, top, right, bottom )` 🔶 - Set the padding offsets in pixels that extend the texture beyond its original dimensions. Offsets may be fractional.
-  `set_mask_border( left, top, right, bottom )` 🔶 - Set the mask's 9-slice border sizes in source pixels.
-  `set_mask_padding( left, top, right, bottom )` 🔶 - Set the mask padding offsets in pixels. Positive values expand the mask; negative values shrink it. Offsets may be fractional.
-  `fix_masked_image()` - Makes all pixels matching the colour of the top left pixel transparent. This call waits for image pixels and may reload the image file.
-  `add_image()` - _[surface only]_ Add an image to the end of this surface's draw list, see [`fe.add_image()`](#feadd_image).
-  `add_artwork()` - _[surface only]_ Add an artwork to the end of this surface's draw list, see [`fe.add_artwork()`](#feadd_artwork).
-  `add_clone()` - _[surface only]_ Add a clone to the end of this surface's draw list, see [`fe.add_clone()`](#feadd_clone).
-  `add_text()` - _[surface only]_ Add a text to the end of this surface's draw list, see [`fe.add_text()`](#feadd_text).
-  `add_listbox()` - _[surface only]_ Add a listbox to the end of this surface's draw list, see [`fe.add_listbox()`](#feadd_listbox).
-  `add_surface()` - _[surface only]_ Add a surface to the end of this surface's draw list, see [`fe.add_surface()`](#feadd_surface).
-  `add_rectangle()` - _[surface only]_ Add a rectangle to the end of this surface's draw list, see [`fe.add_rectangle()`](#feadd_rectangle-).

<a name="artwork-notes">**Notes**</a>

-  Using a negative `width` or `height` will flip the image about its anchor point. To flip an image in-place, set its `subimg` properties in a `NewList`, `NewSelection` or `EndNavigation` callback once it is ready:
   ```squirrel
   // flip img vertically
   img.subimg_height = img.texture_height * -1
   img.subimg_y = img.texture_height
   ```
-  Artwork and dynamic images (images with [_Magic Tokens_](#magic-tokens)) load after layout/plugin initialization. With `fe.cache.bg_load = false`, read `texture_width` and `texture_height` in `NewList`, `NewSelection` or `EndNavigation`. See [version 4 transitions](#version-4-transitions).
-  Clones use the `fe.layout.version` and `fe.cache.bg_load` settings of the layout or plugin that created the original image. If no artwork can be loaded, the image is empty with zero dimensions.
-  When navigation moves the same artwork between grid positions with matching playback settings, the frontend reuses the loaded image or video and keeps its playback position. `Vid.ImagesOnly` selects still images; clearing that flag allows videos again.

   ```squirrel
   fe.layout.version = 4
   local art = fe.add_artwork( "snap" )
   function artwork_transition( ttype, var, transition_time )
   {
     if ( ttype == Transition.NewList || ttype == Transition.NewSelection )
     {
       art.subimg_height = art.texture_height * -1
       art.subimg_y = art.texture_height
     }
     return false
   }
   fe.add_transition_callback( "artwork_transition" )
   ```
-  **Legacy (version 3):** With `fe.cache.bg_load = false`, filename assignments block until loading finishes and dimensions are available. Read automatic artwork dimensions in `ToNewList` or `FromOldSelection`. Use `trigger = Transition.EndNavigation` to update artwork when navigation stops; this setting is also accepted in version 4.
- Pinch is achieved by subdividing the texture polygon into a triangle-strip, and scaling it towards one end. This results in a distorted image, and "ripple" artifacts on large pinches. For nicer results try the `perspective` module - see its Readme for more information.
- When `pinch_x`, `pinch_y`, `skew_x`, or `skew_y` value is non 0, the image uses legacy rendering compatible with these effects in earlier versions. In this mode, `rotation` (also exposed as `rotation_z`) still applies, while `rotation_x`, `rotation_y`, and `rotation_order` have no effect. Their values are retained and apply again when all four pinch/skew values return to 0. A non 0 pinch value selects legacy rendering even when borders suppress its visible effect.

---

### `fe.Text`

The class representing a text label in Attract-Mode Plus. Instances of this class are returned by the [`fe.add_text()`](#feadd_text) functions and also appear in the [`fe.obj`](#feobj) array (the Attract-Mode Plus draw list). This class cannot be otherwise instantiated in a script.

**Properties**

-  `msg` - Get/set the text label's message. [_Magic Tokens_](#magic-tokens) can be used here.
-  `msg_wrapped` - Get the text label's message after word wrapping.
-  `x` - Get/set x position of top left corner (in grid coordinates).
-  `y` - Get/set y position of top left corner (in grid coordinates).
-  `width` - Get/set width of text (in grid coordinates).
-  `height` - Get/set height of text (in grid coordinates).
-  `visible` - Get/set whether text is visible (boolean). Default value is `true`.
-  `stencil` - Get/set the image used as a stencil for the text, outline and background. See [Drawable stencils](#drawable-stencils).
-  `stencil_invert` - Get/set whether to draw outside the stencil instead of inside. Default is `false`.
-  `type` - Get the text object type. Text returns `Type.Text`.
-  `magic` - Get whether `msg` used a valid [_Magic Token_](#magic-tokens) during the last text update (boolean).
-  `rotation` - Get/set rotation of text. Range is `[0...360]`. Default value is `0`.
-  `transform_origin` 🔶 - Get/set the midpoint for position, scale, and rotation. Can be set to one of the following modes:
   -  `Origin.Left`
   -  `Origin.Centre`
   -  `Origin.Right`
   -  `Origin.Top`
   -  `Origin.Bottom`
   -  `Origin.TopLeft` (default)
   -  `Origin.TopRight`
   -  `Origin.BottomLeft`
   -  `Origin.BottomRight`
-  `anchor` 🔶 - Set the midpoint for position and scale. Can be set to one of the following modes:
   -  `Anchor.Left`
   -  `Anchor.Centre`
   -  `Anchor.Right`
   -  `Anchor.Top`
   -  `Anchor.Bottom`
   -  `Anchor.TopLeft` (default)
   -  `Anchor.TopRight`
   -  `Anchor.BottomLeft`
   -  `Anchor.BottomRight`
-  `rotation_origin` 🔶 - Set the midpoint for rotation. Can be set to one of the following modes:
   -  `Origin.Left`
   -  `Origin.Centre`
   -  `Origin.Right`
   -  `Origin.Top`
   -  `Origin.Bottom`
   -  `Origin.TopLeft` (default)
   -  `Origin.TopRight`
   -  `Origin.BottomLeft`
   -  `Origin.BottomRight`
   -  `Anchor` and `Origin` values are bitmaskable for example `Anchor.Left | Anchor.Top` is equivalent to `Anchor.TopLeft`.
-  `transform_origin_x` 🔶 - Get/set the x position of the midpoint for position, scale, and rotation. This value will become invalid if `anchor_x` or `rotation_origin_x` is manually changed afterward. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `transform_origin_y` 🔶 - Get/set the y position of the midpoint for position, scale, and rotation. This value will become invalid if `anchor_y` or `rotation_origin_y` is manually changed afterward. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `anchor_x` 🔶 - Get/set the x position of the midpoint for position and scale. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `anchor_y` 🔶 - Get/set the y position of the midpoint for position and scale. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `rotation_origin_x` 🔶 - Get/set the x position of the midpoint for rotation. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `rotation_origin_y` 🔶 - Get/set the y position of the midpoint for rotation. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `index_offset` - Get/set offset from current game selection for text info to display. For example, set to `-1` to show text info for the previous list entry, or `1` for the next list entry. Default value is `0`.
-  `filter_offset` - Get/set filter offset from current filter for the text info to display. For example, set to `-1` to show text info for a selection in the previous filter, or `1` for the next filter, etc. Default value is `0`.
-  `red` - Get/set red colour level for the text. Range is `[0...255]`. Default value is `255`.
-  `green` - Get/set green colour level for the text. Range is `[0...255]`. Default value is `255`.
-  `blue` - Get/set blue colour level for the text. Range is `[0...255]`. Default value is `255`.
-  `alpha` - Get/set alpha level for the text. Range is `[0...255]`. Default value is `255`.
-  `bg_red` - Get/set red colour level for the text background. Range is `[0...255]`. Default value is `0`.
-  `bg_green` - Get/set green colour level for the text background. Range is `[0...255]`. Default value is `0`.
-  `bg_blue` - Get/set blue colour level for the text background. Range is `[0...255]`. Default value is `0`.
-  `bg_alpha` - Get/set alpha level for the text background. Range is `[0...255]`. Default value is `0` (transparent).
-  `outline_red` - Get/set red colour level for the text outline. Range is `[0...255]`. Default value is `0`.
-  `outline_green` - Get/set green colour level for the text outline. Range is `[0...255]`. Default value is `0`.
-  `outline_blue` - Get/set blue colour level for the text outline. Range is `[0...255]`. Default value is `0`.
-  `outline_alpha` - Get/set alpha level for the text outline. Range is `[0...255]`. Default value is `255`.
-  `bg_outline_red` - Get/set red colour level for the text background outline. Range is `[0...255]`. Default value is `0`.
-  `bg_outline_green` - Get/set green colour level for the text background outline. Range is `[0...255]`. Default value is `0`.
-  `bg_outline_blue` - Get/set blue colour level for the text background outline. Range is `[0...255]`. Default value is `0`.
-  `bg_outline_alpha` - Get/set alpha level for the text background outline. Range is `[0...255]`. Default value is `0` (transparent).
-  `char_size` - Get/set the forced character size in vertical grid units. Set to `0` or a negative value to choose the character size from the current `height`. The default of `-1` uses the initial `height`.
-  `scale_style` - Get/set how text size and outlines scale. Default is `Scale.Parent`. See [Drawable style scaling](#drawable-style-scaling).
-  `glyph_size` - Get the height of the capital letter in vertical grid units. Useful if you want to set the textbox height to match the letter height.
-  `char_spacing` - Get/set the spacing factor between letters. Default value is `1.0`.
-  `line_spacing` - Get/set the spacing factor between lines. Default value is `1.0` At values `0.75` or lower letters start to overlap. For uppercase texts it's around `0.5` It's advised to use this property with the new align modes.
-  `outline` 🔶 - Get/set the thickness of the outline applied to the text, in vertical grid units. Default value is `0.0`.
-  `bg_outline` 🔶 - Get/set the thickness of the background outline in vertical grid units. Negative values draw inward and are limited to half the shorter side. Default value is `0.0`.
-  `style` - Get/set the text style. Can be a combination of one or more of the following (i.e. `Style.Bold | Style.Italic`):
   -  `Style.Regular` (default)
   -  `Style.Bold`
   -  `Style.Italic`
   -  `Style.Underlined`
   -  `Style.StrikeThrough` 🔶
-  `justify` 🔶 - Get/set the text justification. Can be one of the following values:
   -  `Justify.None` - No justification (default)
   -  `Justify.Word` - Increase space between words to fill line.
   -  `Justify.Character` - Increase space between characters to fill line.
-  `align` - Get/set the text alignment. Can be one of the following values:
   -  `Align.Left`
   -  `Align.Centre` (default)
   -  `Align.Right`
   -  `Align.Top`
   -  `Align.Bottom`
   -  `Align.TopLeft`
   -  `Align.TopRight`
   -  `Align.BottomLeft`
   -  `Align.BottomRight`
   -  `Align` values are bitmaskable for example `Align.Left | Align.Top` is equivalent to `Align.TopLeft`.
-  `case` - Get/set the displayed message case. Can be one or more of the following values:
   -  `Case.None` (default)
   -  `Case.Uppercase`
   -  `Case.Lowercase`
   -  `Case.Capitalize`
-  `word_wrap` - Get/set whether word wrapping is enabled in this text (boolean). Default is `false`.
-  `msg_width` - Get the width of the text message, in grid coordinates.
-  `msg_height` 🔶 - Get the height of the text message, in grid coordinates.
-  `lines` 🔶 - Get the maximum line count that can be fitted inside the text box.
-  `lines_total` 🔶 - Get the total line count of the formatted text message.
-  `line_height` 🔶 - Get the distance between two lines of text in vertical grid units.
-  `first_line_hint` 🔶 - Get/set the line in the formatted text that is shown as first line in the text object
-  `font` - Get/set the filename of the font used for this text. If not set default font is used.
-  `margin` - Get/set the margin spacing to sides of the text, in vertical grid units. Default value is `-1` which calculates the margin based on the `char_size`.
-  `shader` - Get/set the GLSL shader for this text. This can only be set to an instance of the class [`fe.Shader`](#feshader).
-  `zorder` - Get/set the Text's order in the applicable draw list. Objects with a lower zorder are drawn first, so that when objects overlap, the one with the higher zorder is drawn on top. Default value is `0`.

**Member Functions**

-  `get_cursor_pos( index )` - Return the cursor `x` position relative to the object in grid coordinates for the given index. Does not work when `word_wrap` is `true`. Range is `[0...msg.len()]`
-  `set_rgb( r, g, b, a? )` - Set the red, green, blue, and optionally alpha colour values for the text. Range is `[0...255]`.
-  `set_bg_rgb( r, g, b, a? )` - Set the red, green, blue, and optionally alpha colour values for the text background. Range is `[0...255]`.
-  `set_outline_rgb( r, g, b, a? )` 🔶 - Set the red, green, blue, and optionally alpha colour values for the text outline. Range is `[0...255]`.
-  `set_bg_outline_rgb( r, g, b, a? )` 🔶 - Set the red, green, blue, and optionally alpha colour values for the outline of the text background. Range is `[0...255]`.
-  `set_pos( x, y )` - Set the text position (in grid coordinates).
-  `set_pos( x, y, width, height )` - Set the text position and size (in grid coordinates).
-  `set_transform_origin( x, y )` 🔶 - Set the midpoint for position, scale, and rotation, x and y are in `[0.0...1.0]` range, centre is `( 0.5, 0.5 )`.
-  `set_anchor( x, y )` 🔶 - Set the midpoint for position and scale, x and y are in `[0.0...1.0]` range, centre is `( 0.5, 0.5 )`.
-  `set_rotation_origin( x, y )` 🔶 - Set the midpoint for rotation, x and y are in `[0.0...1.0]` range, centre is `( 0.5, 0.5 )`.

---

### `fe.ListBox`

The class representing the listbox in Attract-Mode Plus. Instances of this class are returned by the [`fe.add_listbox()`](#feadd_listbox) functions and also appear in the [`fe.obj`](#feobj) array (the Attract-Mode Plus draw list). This class cannot be otherwise instantiated in a script.

**Properties**

-  `x` - Get/set x position of top left corner (in grid coordinates).
-  `y` - Get/set y position of top left corner (in grid coordinates).
-  `width` - Get/set width of listbox (in grid coordinates).
-  `height` - Get/set height of listbox (in grid coordinates).
-  `visible` - Get/set whether listbox is visible (boolean). Default value is `true`.
-  `stencil` - Get/set the image used as a stencil for this listbox. See [Drawable stencils](#drawable-stencils).
-  `stencil_invert` - Get/set whether to draw outside the stencil instead of inside. Default is `false`.
-  `type` - Get the listbox object type. Listboxes return `Type.Listbox`.
-  `magic` - Get whether the object uses [_Magic Tokens_](#magic-tokens) (boolean). Listboxes return `false`.
-  `rotation` - Get/set rotation of listbox. Range is `[0...360]`. Default value is `0`.
-  `transform_origin` 🔶 - Get/set the midpoint for position, scale, and rotation. Can be set to one of the following modes:
   -  `Origin.Left`
   -  `Origin.Centre`
   -  `Origin.Right`
   -  `Origin.Top`
   -  `Origin.Bottom`
   -  `Origin.TopLeft` (default)
   -  `Origin.TopRight`
   -  `Origin.BottomLeft`
   -  `Origin.BottomRight`
-  `anchor` 🔶 - Set the midpoint for position and scale. Can be set to one of the following modes:
   -  `Anchor.Left`
   -  `Anchor.Centre`
   -  `Anchor.Right`
   -  `Anchor.Top`
   -  `Anchor.Bottom`
   -  `Anchor.TopLeft` (default)
   -  `Anchor.TopRight`
   -  `Anchor.BottomLeft`
   -  `Anchor.BottomRight`
-  `rotation_origin` 🔶 - Set the midpoint for rotation. Can be set to one of the following modes:
   -  `Origin.Left`
   -  `Origin.Centre`
   -  `Origin.Right`
   -  `Origin.Top`
   -  `Origin.Bottom`
   -  `Origin.TopLeft` (default)
   -  `Origin.TopRight`
   -  `Origin.BottomLeft`
   -  `Origin.BottomRight`
   -  `Anchor` and `Origin` values are bitmaskable for example `Anchor.Left | Anchor.Top` is equivalent to `Anchor.TopLeft`.
-  `transform_origin_x` 🔶 - Get/set the x position of the midpoint for position, scale, and rotation. This value will become invalid if `anchor_x` or `rotation_origin_x` is manually changed afterward. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `transform_origin_y` 🔶 - Get/set the y position of the midpoint for position, scale, and rotation. This value will become invalid if `anchor_y` or `rotation_origin_y` is manually changed afterward. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `anchor_x` 🔶 - Get/set the x position of the midpoint for position and scale. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `anchor_y` 🔶 - Get/set the y position of the midpoint for position and scale. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `rotation_origin_x` 🔶 - Get/set the x position of the midpoint for rotation. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `rotation_origin_y` 🔶 - Get/set the y position of the midpoint for rotation. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `red` - Get/set red colour level for text. Range is `[0...255]`. Default value is `255`.
-  `green` - Get/set green colour level for text. Range is `[0...255]`. Default value is `255`.
-  `blue` - Get/set blue colour level for text. Range is `[0...255]`. Default value is `255`.
-  `alpha` - Get/set alpha level for text. Range is `[0...255]`. Default value is `255`.
-  `index_offset` - Offset from the current selection used as this listbox's virtual selection. This changes displayed rows and highlighting without changing the frontend selection. Group offsets are added. Default is `0`. Custom lists retain their own selection.
-  `filter_offset` - Get/set filter offset from current filter for the text info to display. For example, set to `-1` to show info for the previous filter, or `1` for the next filter, etc. Default value is `0`.
-  `bg_red` - Get/set red colour level for the background. Range is `[0...255]`. Default value is `0`.
-  `bg_green` - Get/set green colour level for the background. Range is `[0...255]`. Default value is `0`.
-  `bg_blue` - Get/set blue colour level for the background. Range is `[0...255]`. Default value is `0`.
-  `bg_alpha` - Get/set alpha level for the background. Range is `[0...255]`. Default value is `0` (transparent).
-  `sel_red` - Get/set red colour level for the selection text. Range is `[0...255]`. Default value is `255`.
-  `sel_green` - Get/set green colour level for the selection text. Range is `[0...255]`. Default value is `255`.
-  `sel_blue` - Get/set blue colour level for the selection text. Range is `[0...255]`. Default value is `0`.
-  `sel_alpha` - Get/set alpha level for the selection text. Range is `[0...255]`. Default value is `255`.
-  `sel_bg_red` - Get/set red colour level for the selection background. Range is `[0...255]`. Default value is `0`.
-  `sel_bg_green` - Get/set green colour level for the selection background. Range is `[0...255]`. Default value is `0`.
-  `sel_bg_blue` - Get/set blue colour level for the selection background. Range is `[0...255]`. Default value is `255`.
-  `sel_bg_alpha` - Get/set alpha level for the selection background. Range is `[0...255]`. Default value is `255`.
-  `outline_red` - Get/set red colour level for the text outline. Range is `[0...255]`. Default value is `0`.
-  `outline_green` - Get/set green colour level for the text outline. Range is `[0...255]`. Default value is `0`.
-  `outline_blue` - Get/set blue colour level for the text outline. Range is `[0...255]`. Default value is `0`.
-  `outline_alpha` - Get/set alpha level for the text outline. Range is `[0...255]`. Default value is `255`.
-  `sel_outline_red` - Get/set red colour level for the selection text outline. Range is `[0...255]`. Default value is `0`.
-  `sel_outline_green` - Get/set green colour level for the selection text outline. Range is `[0...255]`. Default value is `0`.
-  `sel_outline_blue` - Get/set blue colour level for the selection text outline. Range is `[0...255]`. Default value is `0`.
-  `sel_outline_alpha` - Get/set alpha level for the selection text outline. Range is `[0...255]`. Default value is `255`.
-  `rows` - Get/set the number of listbox rows. Default value is `11`.
-  `list_align` - Get/set the row alignment for the `Selection.Moving` mode. Only affects listbox's where `list_size` is less than the number of `rows`.
   -  `ListAlign.Top` (default) - Aligns options to the top.
   -  `ListAlign.Middle` - Aligns options to the middle.
   -  `ListAlign.Bottom` - Aligns options to the bottom.
   -  `ListAlign.Selection` - Aligns options to keep `sel_row` in-place during list change (with respect to `sel_margin` and `list_size`).
-  `list_size` - Get the size of the list shown by the listbox. When the listbox is assigned as an overlay custom control this property will return the number of options available in the overlay dialog. This property is updated during `Transition.ShowOverlay`
-  `char_size` - Get/set the forced character size in vertical grid units. If this is `<= 0` then Attract-Mode Plus will auto-size based on the value of `height`/`rows`. Default value is `-1`.
-  `glyph_size` - Get the height of the capital letter in vertical grid units.
-  `char_spacing` - Get/set the spacing factor between letters. Default value is `1.0`.
-  `outline` 🔶 - Get/set the thickness of the outline applied to the text, in vertical grid units. Default value is `0.0`.
-  `sel_outline` 🔶 - Get/set the thickness of the outline applied to the selection text, in vertical grid units. Default value is `0.0`.
-  `style` - Get/set the text style. Can be a combination of one or more of the following (i.e. `Style.Bold | Style.Italic`):
   -  `Style.Regular` (default)
   -  `Style.Bold`
   -  `Style.Italic`
   -  `Style.Underlined`
   -  `Style.StrikeThrough` 🔶
-  `sel_style` - Get/set the selection text style. Can be a combination of one or more of the following (i.e. `Style.Bold | Style.Italic`):
   -  `Style.Regular` (default)
   -  `Style.Bold`
   -  `Style.Italic`
   -  `Style.Underlined`
   -  `Style.StrikeThrough` 🔶
-  `justify` 🔶 - Get/set the text justification. Can be one of the following values:
   -  `Justify.None` - No justification (default)
   -  `Justify.Word` - Increase space between words to fill line.
   -  `Justify.Character` - Increase space between characters to fill line.
-  `align` - Get/set the text alignment. Can be one of the following values:
   -  `Align.Left`
   -  `Align.Centre` (default)
   -  `Align.Right`
   -  `Align.Top`
   -  `Align.Bottom`
   -  `Align.TopLeft`
   -  `Align.TopRight`
   -  `Align.BottomLeft`
   -  `Align.BottomRight`
   -  `Align` values are bitmaskable for example `Align.Left | Align.Top` is equivalent to `Align.TopLeft`.
-  `case` - Get/set the displayed message case. Can be one or more of the following values:
   -  `Case.None` (default)
   -  `Case.Uppercase`
   -  `Case.Lowercase`
   -  `Case.Capitalize`
-  `sel_mode` 🔶 - Get/set the selection mode. Controls how the listbox behaves when navigating. Can be one of the following values:
   -  `Selection.Static` (default) - The selection remains fixed at the `sel_row` (middle by default) while the list scrolls.
   -  `Selection.Moving` - The selection moves freely, and the list scrolls when the `sel_margin` is reached. When the list edge is reached the selection enters the margin.
   -  `Selection.Bounded` - Identical to `Selection.Moving` except the selection is always bounded by the margin.
   -  `Selection.Paged` - The selection moves freely until it reaches the `sel_margin`, at which point the list scrolls _one page_ and the selection resets to the opposite margin.
-  `sel_margin` 🔶 - Get/set the selection margin for `Selection.Moving` and `Selection.Paged` modes. The list will scroll when the selection is this many rows away from the edges.
-  `sel_row` 🔶 - Get/set the index of the row that is currently selected, with respect to `sel_margin` and `list_size`. Has no effect in `Selection.Paged` mode. Defaults to the middle row.
-  `sel_y` 🔶 - Get the y position of the selected row within the listbox, in grid coordinates.
-  `row_height` 🔶 - Get the height of a single row in the listbox, in vertical grid units.
-  `font` - Get/set the filename of the font used for this listbox. If not set default font is used.
-  `margin` - Get/set the margin spacing to sides of the text, in vertical grid units. Default value is `-1` which calculates the margin based on the `char_size`.
-  `format_string` - Get/set the format for the text to display in each list entry. [_Magic Tokens_](#magic-tokens) can be used here. If empty, game titles will be displayed (i.e. the same behaviour as if set to `"[Title]"`). Default is an empty value.
-  `shader` - Get/set the GLSL shader for this listbox. This can only be set to an instance of the class [`fe.Shader`](#feshader).
-  `zorder` - Get/set the listbox's order in the applicable draw list. Objects with a lower zorder are drawn first, so that when objects overlap, the one with the higher zorder is drawn on top. Default value is `0`.

**Member Functions**

-  `set_rgb( r, g, b, a? )` - Set the red, green, blue, and optionally alpha colour values for the text. Range is `[0...255]`.
-  `set_bg_rgb( r, g, b, a? )` - Set the red, green, blue, and optionally alpha colour values for the text background. Range is `[0...255]`.
-  `set_outline_rgb( r, g, b, a? )` 🔶 - Set the red, green, blue, and optionally alpha colour values for the text outline. Range is `[0...255]`.
-  `set_sel_rgb( r, g, b, a? )` - Set the red, green, blue, and optionally alpha colour values for the selection text. Range is `[0...255]`.
-  `set_sel_bg_rgb( r, g, b, a? )` - Set the red, green, blue, and optionally alpha colour values for the selection background. Range is `[0...255]`.
-  `set_sel_outline_rgb( r, g, b, a? )` 🔶 - Set the red, green, blue, and optionally alpha colour values for the selection text outline. Range is `[0...255]`.
-  `set_pos( x, y )` - Set the listbox position (in grid coordinates).
-  `set_pos( x, y, width, height )` - Set the listbox position and size (in grid coordinates).
-  `set_transform_origin( x, y )` 🔶 - Set the midpoint for position, scale, and rotation, x and y are in `[0.0...1.0]` range, centre is `( 0.5, 0.5 )`.
-  `set_anchor( x, y )` 🔶 - Set the midpoint for position and scale, x and y are in `[0.0...1.0]` range, centre is `( 0.5, 0.5 )`.
-  `set_rotation_origin( x, y )` 🔶 - Set the midpoint for rotation, x and y are in `[0.0...1.0]` range, centre is `( 0.5, 0.5 )`.

---

### `fe.Rectangle` 🔶

The class representing a rectangle in Attract-Mode Plus. Instances of this class are returned by the [`fe.add_rectangle()`](#feadd_rectangle-) function and also appear in the [`fe.obj`](#feobj) array (the Attract-Mode Plus draw list). This class cannot be otherwise instantiated in a script.

**Properties**

-  `x` - Get/set the x position of the rectangle (in grid coordinates).
-  `y` - Get/set the y position of the rectangle (in grid coordinates).
-  `width` - Get/set the width of the rectangle (in grid coordinates).
-  `height` - Get/set the height of the rectangle (in grid coordinates).
-  `visible` - Get/set whether the rectangle is visible (boolean). Default value is `true`.
-  `stencil` - Get/set the image used as a stencil for this rectangle. See [Drawable stencils](#drawable-stencils).
-  `stencil_invert` - Get/set whether to draw outside the stencil instead of inside. Default is `false`.
-  `type` - Get the rectangle object type. Rectangles return `Type.Rectangle`.
-  `magic` - Get whether the object uses [_Magic Tokens_](#magic-tokens) (boolean). Rectangles return `false`.
-  `rotation` - Get/set rotation of the rectangle around its origin. Range is `[0...360]`. Default value is `0`.
-  `red` - Get/set red colour level for the rectangle. Range is `[0...255]`. Default value is `255`.
-  `green` - Get/set green colour level for the rectangle. Range is `[0...255]`. Default value is `255`.
-  `blue` - Get/set blue colour level for the rectangle. Range is `[0...255]`. Default value is `255`.
-  `alpha` - Get/set alpha level for the rectangle. Range is `[0...255]`. Default value is `255`.
-  `outline` - Get/set the thickness of the outline applied to the rectangle, in vertical grid units. Negative values draw inward and are limited to half the shorter side. Default value is `0.0`.
-  `scale_style` 🔶 - Get/set how `outline` and `corner_radius` scale. Default is `Scale.Parent`. See [Drawable style scaling](#drawable-style-scaling).
-  `outline_red` - Get/set red colour level for the rectangle's outline. Range is `[0...255]`. Default value is `255`.
-  `outline_green` - Get/set green colour level for the rectangle's outline. Range is `[0...255]`. Default value is `255`.
-  `outline_blue` - Get/set blue colour level for the rectangle's outline. Range is `[0...255]`. Default value is `255`.
-  `outline_alpha` - Get/set alpha level for the rectangle's outline. Range is `[0...255]`. Default value is `255`.
-  `origin_x` - (deprecated) Get/set the x position of the local origin for the rectangle. The origin defines the centre point for any positioning or rotation of the rectangle. Default origin in `( 0, 0 )` (top-left corner).
-  `origin_y` - (deprecated) Get/set the y position of the local origin for the rectangle. The origin defines the centre point for any positioning or rotation of the rectangle. Default origin is `( 0, 0 )` (top-left corner).
-  `transform_origin` - Get/set the midpoint for position, scale, and rotation. Can be set to one of the following modes:
   -  `Origin.Left`
   -  `Origin.Centre`
   -  `Origin.Right`
   -  `Origin.Top`
   -  `Origin.Bottom`
   -  `Origin.TopLeft` (default)
   -  `Origin.TopRight`
   -  `Origin.BottomLeft`
   -  `Origin.BottomRight`
-  `anchor` Set the midpoint for position and scale. Can be set to one of the following modes:
   -  `Anchor.Left`
   -  `Anchor.Centre`
   -  `Anchor.Right`
   -  `Anchor.Top`
   -  `Anchor.Bottom`
   -  `Anchor.TopLeft` (default)
   -  `Anchor.TopRight`
   -  `Anchor.BottomLeft`
   -  `Anchor.BottomRight`
-  `rotation_origin` Set the midpoint for rotation Can be set to one of the following modes:
   -  `Origin.Left`
   -  `Origin.Centre`
   -  `Origin.Right`
   -  `Origin.Top`
   -  `Origin.Bottom`
   -  `Origin.TopLeft` (default)
   -  `Origin.TopRight`
   -  `Origin.BottomLeft`
   -  `Origin.BottomRight`
   -  `Anchor` and `Origin` values are bitmaskable for example `Anchor.Left | Anchor.Top` is equivalent to `Anchor.TopLeft`.
-  `transform_origin_x` - Get/set the x position of the midpoint for position, scale, and rotation. This value will become invalid if `anchor_x` or `rotation_origin_x` is manually changed afterward. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `transform_origin_y` - Get/set the y position of the midpoint for position, scale, and rotation. This value will become invalid if `anchor_y` or `rotation_origin_y` is manually changed afterward. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `anchor_x` - Get/set the x position of the midpoint for position and scale. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `anchor_y` - Get/set the y position of the midpoint for position and scale. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `rotation_origin_x` - Get/set the x position of the midpoint for rotation. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `rotation_origin_y` - Get/set the y position of the midpoint for rotation. Range is `[0.0...1.0]`. Default value is `0.0`, centre is `0.5`
-  `corner_radius` - Get/set the corner radius in vertical grid units. This property will adjust the radius to preserve corner roundness when set. Default value is `0.0`.
-  `corner_radius_x` - Get/set the corner x radius in horizontal grid units. Default value is `0.0`.
-  `corner_radius_y` - Get/set the corner y radius in vertical grid units. Default value is `0.0`.
-  `corner_ratio` - Get/set the corner radius as a fraction of the smallest side. This property will adjust the radius to preserve corner roundness when set. Range is `[0.0...0.5]`. Default value is `0.0`.
-  `corner_ratio_x` - Get/set the corner x radius as a fraction of the width. Range is `[0.0...0.5]`. Default value is `0.0`.
-  `corner_ratio_y` - Get/set the corner y radius as a fraction of the height. Range is `[0.0...0.5]`. Default value is `0.0`.
-  `corner_points` - Get/set the number of points used to draw the corner radius. More points produce smooth curves, while fewer points result in flat bevels. Range is `[1...32]`. Default value is `12`.
-  `shader` - Get/set the GLSL shader for this rectangle. This can only be set to an instance of the class [`fe.Shader`](#feshader).
-  `zorder` - Get/set the rectangles's order in the applicable draw list. Objects with a lower zorder are drawn first, so that when objects overlap, the one with the higher zorder is drawn on top. Default value is `0`.
-  `blend_mode` - Get/set the blend mode for this rectangle. Can have one of the following values:
   -  `BlendMode.Alpha`
   -  `BlendMode.Add`
   -  `BlendMode.Screen`
   -  `BlendMode.Multiply`
   -  `BlendMode.Overlay`
   -  `BlendMode.Premultiplied`
   -  `BlendMode.IgnoreAlpha` - Blend source color over the destination while keeping the destination alpha mask unchanged.
   -  `BlendMode.InvertAlpha` - Use the source alpha to cut into the destination alpha.
   -  `BlendMode.InvertRGB` - Use the source colour to invert the destination colour.
   -  `BlendMode.None`

**Member Functions**

-  `set_rgb( r, g, b, a? )` - Set the red, green, blue, and optionally alpha colour values for the rectangle. Range is `[0...255]`.
-  `set_pos( x, y )` - Set the rectangle position (in grid coordinates).
-  `set_pos( x, y, width, height )` - Set the rectangle position and size (in grid coordinates).
-  `set_outline_rgb( r, g, b, a? )` - Set the red, green, blue, and optionally alpha colour values for the rectangle outline. Range is `[0...255]`.
-  `set_transform_origin( x, y )` - Set the midpoint for position, scale, and rotation, x and y are in `[0.0...1.0]` range, centre is `( 0.5, 0.5 )`.
-  `set_anchor( x, y )` - Set the midpoint for position and scale x and y are in `[0.0...1.0]` range, centre is `( 0.5, 0.5 )`.
-  `set_rotation_origin( x, y )` - Set the midpoint for rotation x and y are in `[0.0...1.0]` range, centre is `( 0.5, 0.5 )`.
-  `set_corner_radius( x, y )` - Set the corner x and y radius in horizontal and vertical grid units.
-  `set_corner_ratio( x, y )` - Set the corner x and y radius as a fraction of the width and height. Range is `[0.0...0.5]`.

---

### `fe.Sound`

The class representing a sound object. Instances of this class are returned by the [`fe.add_sound()`](#feadd_sound) function. This class cannot be otherwise instantiated in a script.

**Properties**

-  `file_name` - Get/set the sound filename. Assigning a filename stops playback and resets `time` to `0`, while preserving volume, pan, pitch and loop settings. Relative filenames use the directory of the layout or plugin making the assignment. An empty filename clears the sound; failed loads leave `file_name` empty.
-  `volume` 🔶 - Get/set the volume of played sound. Range is `[0...100]`.
-  `pan` 🔶 - Get/set the audio panning, which positions the sound within the stereo field from left to right. Default value is `0.0`, which is centre. Range is `[-1.0...1.0]`.
-  `playing` - Get/set whether the sound should play (boolean). While loading, `true` requests playback when ready and `false` cancels that request.
-  `rewind` - Get/set how the `playing` property behaves (boolean). If `true`, `playing` behaves as play/stop and setting `playing` to `false` rewinds to the beginning. If `false`, `playing` behaves as play/pause and setting `playing` to `true` resumes from the current position. Default value is `true`.
-  `status` - Get the current playback status. Can have one of the following values:
   -  `Status.Stopped`
   -  `Status.Paused`
   -  `Status.Playing`
   -  `Status.Ended`
-  `status_msg` - Get the current playback status as the translated string for `"Stopped"`, `"Paused"`, `"Playing"` or `"Ended"`.
-  `loop` - Get/set whether the sound should be looped (boolean). Default value is `false`.
-  `pitch` - Get/set the sound pitch (float). Default value is `1`.
-  `x` - Get/set the x position of the sound. Default value is `0`.
-  `y` - Get/set the y position of the sound. Default value is `0`.
-  `z` - Get/set the z position of the sound. Default value is `0`.
-  `duration` - Get the sound duration (in milliseconds). Returns `0` while loading.
-  `time` - Get the time that the sound is current at (in milliseconds).

---

### `fe.Music` 🔶

The class representing an audio track. Instances of this class are returned by the [`fe.add_music()`](#feadd_music-) function. This is also the class for the `fe.ambient_sound` object. Object of this class cannot be otherwise instantiated in a script.

**Properties**

-  `file_name` - Get/set the audio track filename.
-  `volume` - Get/set the volume of played audio track. Range is `[0...100]`
-  `pan` - Get/set the audio panning, which positions the sound within the stereo field from left to right. Default value is `0.0`, which is centre. Range is `[-1.0...1.0]`.
-  `playing` - Get/set whether the audio track is currently playing (boolean).
-  `rewind` - Get/set how the `playing` property behaves (boolean). If `true`, `playing` behaves as play/stop and setting `playing` to `false` rewinds to the beginning. If `false`, `playing` behaves as play/pause and setting `playing` to `true` resumes from the current position. Default value is `true`.
-  `status` - Get the current playback status. Can have one of the following values:
   -  `Status.Stopped`
   -  `Status.Paused`
   -  `Status.Playing`
   -  `Status.Ended`
-  `status_msg` - Get the current playback status as the translated string for `"Stopped"`, `"Paused"`, `"Playing"` or `"Ended"`.
-  `loop` - Get/set whether the audio track should be looped (boolean). Default value is `false`.
-  `pitch` - Get/set the audio track pitch (float). Default value is `1`.
-  `x` - Get/set the x position of the audio track. Default value is `0`.
-  `y` - Get/set the y position of the audio track. Default value is `0`.
-  `z` - Get/set the z position of the audio track. Default value is `0`.
-  `duration` - Get the audio track duration (in milliseconds).
-  `time` - Get/set the time that the audio track is current at (in milliseconds).
-  `vu` - Get the current VU meter value in mono. Range is `[0.0...1.0]`.
-  `vu_left` - Get the current VU meter value for the left audio channel. Range is `[0.0...1.0]`.
-  `vu_right` - Get the current VU meter value for the right audio channel. Range is `[0.0...1.0]`.
-  `sample` - Get the current mono audio sample value. A low-pass filter is added to attenuate high frequencies for better visualisation. Range is `[-1.0...1.0]`.
-  `sample_left` - Get the left channel of `sample`. Range is `[-1.0...1.0]`.
-  `sample_right` - Get the right channel of `sample`. Range is `[-1.0...1.0]`.
-  `fft` - Get the Fast Fourier Transform data for mono audio as an array of float values. Range is `[0.0...1.0]`. Size of the array is defined by `fft_bands`.
-  `fft_left` - Get the Fast Fourier Transform data for the left audio channel as an array of float values. Range is `[0.0...1.0]`. Size of the array is defined by `fft_bands`.
-  `fft_right` - Get the Fast Fourier Transform data for the right audio channel as an array of float values. Range is `[0.0...1.0]`. Size of the array is defined by `fft_bands`.
-  `fft_bands` - Get/set the Fast Fourier Transform band count. Range is `[2...128]` Default value is `32`.

**Member Functions**

-  `get_metadata( tag )` - Get the meta data (if available in the source file) that corresponds to the specified tag (i.e. `"artist"`, `"album"`, etc.)

---

### `fe.Shader`

The class representing a GLSL shader. Instances of this class are returned by the [`fe.add_shader()`](#feadd_shader) and [`fe.compile_shader()`](#fecompile_shader-) functions. This class cannot be otherwise instantiated in a script.

Float and vector uniforms may have GLSL initializers, such as `uniform vec2 size = vec2(1.0);`. The initializer is used until `set_param()` supplies a value; an explicit zero overrides it. Multiple uniforms may share a declaration, including vector initializers containing commas.

**Properties**

-  `type` - Get the shader type. Can be one of the following values:
   -  `Shader.VertexAndFragment`
   -  `Shader.Vertex`
   -  `Shader.Fragment`
   -  `Shader.Empty`

**Member Functions**

-  `set_param( name, f )` - Set the float variable (float GLSL type) with the specified name to the value of `f`.
-  `set_param( name, f1, f2 )` - Set the 2-component vector variable (vec2 GLSL type) with the specified name to `(f1, f2)`.
-  `set_param( name, f1, f2, f3 )` - Set the 3-component vector variable (vec3 GLSL type) with the specified name to `(f1, f2, f3)`.
-  `set_param( name, f1, f2, f3, f4 )` - Set the 4-component vector variable (vec4 GLSL type) with the specified name to `(f1, f2, f3, f4)`.
-  `set_texture_param( name )` - Set the texture variable (sampler2D GLSL type) with the specified `name`. The texture used will be the texture for whatever object ([`fe.Image`](#feimage), [`fe.Text`](#fetext), [`fe.Listbox`](#felistbox)) the shader is drawing.
-  `set_texture_param( name, image )` - Set the texture variable (sampler2D GLSL type) with the specified `name` to the texture contained in `image`. `image` must be an instance of the [`fe.Image`](#feimage) class.

---

## File System Functions

### `fs.path_expand()`

```squirrel
fs.path_expand( path )
```

Expand the given path name. A leading `~` or `$HOME` token will be become the user's home directory. On Windows systems, a leading `%SYSTEMROOT%` token will become the path to the Windows directory and a leading `%PROGRAMFILES%` or `%PROGRAMFILES(X86)%` will become the path to the applicable Windows `Program Files` directory. For full list of Windows environment variables follow this [link](https://learn.microsoft.com/en-us/windows/deployment/usmt/usmt-recognized-environment-variables)

**Parameters**

-  `path` - The path string to expand.

**Return Value**

-  The expansion of path.

---

### `fs.path_test()`

```squirrel
fs.path_test( path, flag )
```

Check whether the specified path has the status indicated by `flag`.

**Parameters**

-  `path` - The path to test.
-  `flag` - What to test for. Can be one of the following values:
   -  `PathTest.IsFileOrDirectory`
   -  `PathTest.IsFile`
   -  `PathTest.IsDirectory`
   -  `PathTest.IsRelativePath`
   -  `PathTest.IsSupportedArchive`
   -  `PathTest.IsSupportedMedia`

**Return Value**

-  (boolean) result.

---

### `fs.get_file_mtime()` 🔶

```squirrel
fs.get_file_mtime( filename )
```

Returns the modified time of the given file.

**Parameters**

-  `filename` - The file to get the modified time of.

**Return Value**

-  An integer containing the GMT timestamp.

---

### `fs.set_file_mtime()` 🔶

```squirrel
fs.set_file_mtime( filename )
```

Sets the modified time of the given file.

**Parameters**

-  `filename` - The file to set the modified time of.

**Return Value**

-  `true` if succeeded, `false` otherwise.

---

### `fs.get_dir()` 🔶

```squirrel
fs.get_dir( folder )
```

Return an array of the filenames contained in `folder`.

**Parameters**

-  `folder` - Path of the folder to be read.

**Return Value**

-  An array of the filenames contained in the folder.

---

### `fs.make_dir()` 🔶

```squirrel
fs.make_dir( folder )
```

Create a folder in the given location.

**Parameters**

-  `folder` - Path of the folder to be created.

**Return Value**

-  `true` if succeeded, `false` otherwise.

---

### `fs.copy_file()` 🔶

```squirrel
fs.copy_file( src_file, dst_file )
```

Copy file from source to destination.

**Parameters**

-  `src_file` - Path of the source file to be copied.
-  `dst_file` - Path of the destination file including the filename.

**Return Value**

-  `true` if succeeded, `false` otherwise.

---

### `fs.read_file()` 🔶

```squirrel
fs.read_file( src_file )
```

Returns the contents of the given file.

**Parameters**

-  `src_file` - Path of the file to be read.

**Return Value**

-  `string` containing the file contents.

---

### `fs.write_file()` 🔶

```squirrel
fs.write_file( dst_file, contents )
```

Write the contents to the given file, overwriting any existing content.

**Parameters**

-  `dst_file` - Path of the file to write.
-  `contents` - String to write to the file.

**Return Value**

-  `true` if succeeded, `false` otherwise.

---

### `fs.append_file()` 🔶

```squirrel
fs.append_file( dst_file, contents )
```

Write the contents to the given file, appending any existing content.

**Parameters**

-  `dst_file` - Path of the file to append.
-  `contents` - String to append to the file.

**Return Value**

-  `true` if succeeded, `false` otherwise.

---

## Constants

-  `FeVersion` - [string] The current Attract-Mode Plus version.
-  `FeVersionNum` - [int] The current Attract-Mode Plus version.
-  `FeLogLevel` - [string] The current loglevel, will be one of: `"silent"`, `"info"`, or `"debug"`.
-  `FeConfigDirectory` - [string] The profile root, or the directory selected by `--config`.
-  `FeUserDirectory` - [string] The writable `user/` directory, including a trailing separator. Use it for files generated by layouts and plugins. AM+ file APIs treat official content directories as read-only.
-  `IntroActive` - [boolean] `true` if the intro is active, `false` otherwise.
-  `Language` - [string] The configured language.
-  `OS` - [string] The Operating System that Attract-Mode Plus is running under, will be one of: `"Windows"`, `"OSX"`, `"FreeBSD"`, `"Linux"`, or `"Unknown"`.
-  `ScreenWidth` - [int] The screen width in pixels.
-  `ScreenHeight` - [int] The screen height in pixels.
-  `ScreenRefreshRate` - [int] The refresh rate of the main screen in Hz.
-  `ScreenSaverActive` - [boolean] `true` if the screen saver is active, `false` otherwise.
-  `ShadersAvailable` - [boolean] `true` if GLSL shaders are available on this system, `false` otherwise.

---

## Language Extensions

Attract-Mode Plus includes all [Squirrel Standard Library](https://web.archive.org/web/20210730072847/http://www.squirrel-lang.org/doc/sqstdlib3.html) methods, as well as the following custom extensions:

-  `zip_extract_archive( zipfile, filename )` - Open a specified `zipfile` archive file and extract `filename` from it, returning the contents as a squirrel blob. Supported formats are: `.zip` `.7z` `.rar` `.tar.gz` `.tar.bz2` `.tar`
-  `zip_get_dir( zipfile )` - Return an array of the filenames contained in the `zipfile` archive file.
-  `regexp2( pattern, flags )` 🔶 - A class which evaluates regular expressions using the C++ regular expression engine. Recommended over the standard `regexp` class as it contains considerable improvements. Flags are optional, accepts `"i"` for case-insensitive matches.
-  `join( arr, delim )` 🔶 - Returns a string containing concatenated array values separated with the given delimiter.
-  `get_clipboard()` 🔶 - Returns the contents of the OS clipboard.
-  `set_clipboard( value )` 🔶 - Sets the contents of the OS clipboard.
-  `json_parse( string )` 🔶 - Convert a JSON string into an object.
-  `json_stringify( object )` 🔶 - Convert an object into a JSON string.

---

### Math 🔶

In addition to the standard `Math` library, the following methods are included:

-  `ceil2( x )` - Ceils `x` to the nearest even integer
-  `clamp( x, min, max )` - Clamps `x` between `min` and `max` (inclusive)
-  `degrees( r )` - Converts `r` from radians to degrees
-  `exp2( x )` - Return `2` raised to the power of `x` (more performant than `pow( 2, x )`)
-  `floor2( x )` - Floors `x` to the nearest even integer
-  `fract( x )` - Returns a fractional part of `x`
-  `hypot( x, y )` - Returns the hypotenuse of `x, y`
-  `log2( x )` - Returns the base `2` logarithm of a number
-  `max( a, b )` - Returns the largest `a` or `b`
-  `min( a, b )` - Returns the smallest `a` or `b`
-  `mix( a, b, x )` - Returns a blend between `a` and `b`, using a mixing ratio `x`
-  `mix_short( a, b, m, x )` - Returns a blend of the shortest _wrapped_ distance between `a` and `b`, using a mixing ratio `x` and wrapping modulo `m`
-  `modulo( v, m )` - Modulo of `v` with correct handling of negative numbers
-  `radians( d )` - Converts `d` from degrees to radians
-  `random( min, max )` - Returns a random integer in a range defined by `min` and `max` (inclusive)
-  `randomf( min, max )` - Returns a random float in a range defined by `min` and `max` (inclusive)
-  `round( x )` - Rounds `x` to the nearest integer
-  `round2( x )` - Rounds `x` to the nearest even integer
-  `short( a, b, m )` - Returns the shortest _wrapped_ distance between `a` and `b`, using wrapping modulo `m`
-  `round2( x )` - Rounds `x` to the nearest even integer
-  `sign( x )` - Returns `1` when `x > 0`, returns `-1` when `x < 0`, returns `0` when `x == 0`

---

### Vector 🔶

```squirrel
Vec2()
Vec2( x, y )
```

All standard operators work with 2D Vectors.

```squirrel
local a = Vec2( 1, 2 )
local b = Vec2( 3, 4 )

local c = a + b
fe.log( c ) // 4.000, 6.000

local d = c * 2.0
fe.log( d ) // 8.000, 12.000
```

-  `x` - Get/set the Vectors x coordinate (contains length for polar Vector)
-  `y` - Get/set the Vectors y coordinate (contains angle for polar Vector)
-  `len` - Get/set the length of the Vector
-  `angle` - Get/set the angle of the Vector in radians
-  `componentMul( v )` - Return the Vector by multiplied by the components of the given vector
-  `componentDiv( v )` - Return the Vector by divided by the components of the given vector
-  `polar()` - Return the Vector represented in polar coordinates
-  `cartesian()` - Return the Vector represented in cartesian coordinates
-  `normalize()` - Return the normalized Vector
-  `perpendicular()` - Return a perpendicular Vector
-  `projectedOnto( v )` - Return the Vector projected onto the given Vector
-  `mix( v, x )` - Return a mix of the Vector with the given Vector
-  `lengthSquared()` - Return the Vector length squared, more performant than `len` (used for comparisons)
-  `angleTo( v )` - Return the angle between the given Vector in radians
-  `distance( v )` - Return the distance to the given Vector
-  `dot( v )` - Return the dot product with the given Vector
-  `cross( v )` - Return the cross product with the given Vector

---

### Easing 🔶

[Easing functions](https://easings.net/) specify the rate of change of a parameter over time. Easing in animation is a transition method that modifies motion to make it less pronounced and jarring. All [Penner Easings](http://robertpenner.com/easing/) are included, plus a few common extras.

**Methods**

The easing methods belong to a global object named `ease`, such as `ease.out_cubic( t, b, c, d )`

| In            | Out            | InOut             | OutIn             | Params                       |
| ------------- | -------------- | ----------------- | ----------------- | ---------------------------- |
| `in_quad`     | `out_quad`     | `in_out_quad`     | `out_in_quad`     | `t, b, c, d`                 |
| `in_cubic`    | `out_cubic`    | `in_out_cubic`    | `out_in_cubic`    | `t, b, c, d`                 |
| `in_quart`    | `out_quart`    | `in_out_quart`    | `out_in_quart`    | `t, b, c, d`                 |
| `in_quint`    | `out_quint`    | `in_out_quint`    | `out_in_quint`    | `t, b, c, d`                 |
| `in_sine`     | `out_sine`     | `in_out_sine`     | `out_in_sine`     | `t, b, c, d`                 |
| `in_expo`     | `out_expo`     | `in_out_expo`     | `out_in_expo`     | `t, b, c, d`                 |
| `in_expo2`    | `out_expo2`    | `in_out_expo2`    | `out_in_expo2`    | `t, b, c, d`                 |
| `in_circ`     | `out_circ`     | `in_out_circ`     | `out_in_circ`     | `t, b, c, d`                 |
| `in_bounce`   | `out_bounce`   | `in_out_bounce`   | `out_in_bounce`   | `t, b, c, d`                 |
| `in_bounce2`  | `out_bounce2`  | `in_out_bounce2`  | `out_in_bounce2`  | `t, b, c, d, p`              |
| `in_back`     | `out_back`     | `in_out_back`     | `out_in_back`     | `t, b, c, d, s`              |
| `in_back2`    | `out_back2`    | `in_out_back2`    | `out_in_back2`    | `t, b, c, d`                 |
| `in_elastic`  | `out_elastic`  | `in_out_elastic`  | `out_in_elastic`  | `t, b, c, d, a, p`           |
| `in_elastic2` | `out_elastic2` | `in_out_elastic2` | `out_in_elastic2` | `t, b, c, d, p`              |
| `linear`      |                |                   |                   | `t, b, c, d`                 |
| `bezier`      |                |                   |                   | `t, b, c, d, x1, y1, x2, y2` |
| `steps`       |                |                   |                   | `t, b, c, d, s, j`           |

**Parameters**

The following parameters are common to all easing functions:

-  `t` - Current time, where `t` is in the range `[0...d]`
-  `b` - Beginning value, when `t == 0` the method returns `b`
-  `c` - Change in value, when `t == d` the method returns `b + c`
-  `d` - Duration, the maximum value of `t`

**Extra Parameters**

-  `bounce2`
   -  `p` - _(optional)_ Period of the bounce. Default is `0.5`
-  `back`
   -  `s` - _(optional)_ Strength of the overshoot. Default is `1.70158`
-  `elastic`
   -  `a` - _(optional)_ Amplitude of the wave. Default is `0.0`
   -  `p` - _(optional)_ Period of the wave. Default is `d * 0.3`
-  `elastic2`
   -  `p` - _(optional)_ Period of the wave. Default is `0.3`
-  `bezier`
   -  `x1, y1` - The first [control point](https://cubic-bezier.com), in the range `[0.0...1.0], [0.0...1.0]`
   -  `x2, y2` - The second control point, in the range `[0.0...1.0], [0.0...1.0]`
   -  Additional control points exist at `0.0, 0.0` and `1.0, 1.0` to complete the ease
-  `steps`
   -  `s` - [int] Number of steps
   -  `j` - _(optional)_ [Step position](https://developer.mozilla.org/en-US/docs/Web/CSS/Reference/Values/easing-function/steps#description). Defaults to `Jump.End`. May be one of the following:
      -  `Jump.Start` - The first step happens when the ease begins
      -  `Jump.End` - The last step happens when the ease ends
      -  `Jump.None` - Neither start nor end jumps occur
      -  `Jump.Both` - Both start and end jumps occur

**Example**

```squirrel
local d = 10
for (local t=0; t<=d; t++)
{
	fe.log(t + " = " + ease.out_cubic(t, 0, 1, d))
}

// 0 = 0
// 1 = 0.271
// 2 = 0.488
// 3 = 0.657
// 4 = 0.784
// 5 = 0.875
// 6 = 0.936
// 7 = 0.973
// 8 = 0.992
// 9 = 0.999
// 10 = 1
```

The results show the beginning value `b = 0` changing by `c = 1`, using a `cubic` algorithm to decelerate the change as `t` approaches `d`.

---

### Animation 🔶

Images, artwork, surfaces, clones, text, listboxes, and rectangles provide `move()` for animating a numeric property. Positions and sizes use the same [grid coordinates](#grid-coordinates) as their constructors and setters. Other properties use their normal units, such as degrees for rotation.

**Member Functions**

-  `move( property )` - Return the animation object for `property`.
-  `move( property, to, duration, ease )` - Animate `property` to `to` over `duration` milliseconds and return its animation object.
-  `move( property, to, duration, function_name )` - Animate using a named easing callback in the root table.
-  `move( property, to, duration, environment, function_name )` - Animate using a named easing callback in `environment`.

For example:

```squirrel
fe.grid.set_size(100)
local rec = fe.add_rectangle(10, 10, 10, 10)
rec.move("x", 70, 750, Ease.OutCubic)
```

An easing callback receives `( t, b, c, d )`: iteration time in milliseconds, original start value, change from start to destination, and duration. It returns the animated value. Reverse playback runs `t` backward from `d` to `0`, keeping `b` and `c` unchanged, so an ease-out curve becomes ease-in on the return trip. Built-in `Ease.Inertia` instead swaps the endpoints and keeps time moving forward.

The returned animation object has these properties:

-  `to` - Final value, in the animated property's units. Assigning a value starts or restarts the animation.
-  `duration` - Duration in milliseconds. Default is `1000`.
-  `time` - Playhead in milliseconds. Negative values delay the start.
-  `ease` - An `Ease` constant. Default is `Ease.Inertia`.
-  `mass`, `period`, `amplitude`, `strength`, `x1`, `y1`, `x2`, `y2`, `steps`, and `jump` - Optional parameters for the corresponding easing modes.
-  `play_count` - Number of iterations. It can be fractional or `Infinite`; default is `1`.
-  `direction` - `Direction.Normal`, `Direction.Reverse`, `Direction.Alternate`, or `Direction.AlternateReverse`.
-  `running` - `true` while the animation is active.

Common properties include `x`, `y`, `width`, `height`, `rotation`, `red`, `green`, `blue`, and `alpha`. Drawable-specific geometry, colour, and effect properties are also supported. Directly assigning an animated geometry property stops that property's animation and keeps the assigned value.

Enable `pixel_snap` in the grid used by the animated drawable to snap its final position and size to pixel boundaries. Intermediate animation frames remain smooth. Changing grid settings refreshes the displayed geometry without restarting or cancelling the animation.
