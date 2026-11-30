/*
################################################################################

Attract-Mode Frontend - Wheel module v2.0.0
Provides an animated artwork strip

by Oomek - Radek Dutkiewicz 2026
https://github.com/oomek/attract-extra

################################################################################


INITIALIZATION:
--------------------------------------------------------------------------------
local wheel = fe.add_wheel( preset )

preset can be one of the following:

string - for example "arch-vertical"
  Loads a preset from the module's presets/ folder (no extension)
  EXAMPLE:local wheel = fe.add_wheel( "arch-vertical" )


file path - for example "my_wheel.nut"
  Loads a wheel preset from the layout folder
  EXAMPLE: local wheel = fe.add_wheel( "my_wheel.nut" )


table - for example my_preset defined inside the layout code as local table
  EXAMPLE: local wheel = fe.add_wheel( my_preset )
  See EXAMPLES section to learn preset table structure


WHEEL PROPERTIES:
--------------------------------------------------------------------------------
x/y
  The position of the wheel centre in the parent's grid.

width/height
  The displayed size of the wheel in the parent's grid.
  Default: the parent's coordinate dimensions

grid (preset)
  Grid settings defined in init(), with 0,0 at the wheel centre.
  Example: grid <- { width = 3, height = 3 }
  Optional settings: uniform, centered, pixel_snap
  Default: the parent's coordinate dimensions, centred on 0,0

slot_grid (preset)
  Grid settings for the contents of each slot, starting at 0,0.
  Example: slot_grid <- { width = 4, height = 3, uniform = true, centered = true }
  Default: width = 1, height = 1

items (preset)
  An ordered array of slot item tables defined in init().
  Each slot, including buffer slots, gets the same item definitions.
  See SLOT ITEMS for supported types and properties.
  Default: one artwork using artwork_label

alpha
  The overall alpha transparency of the wheel (0-255).
  This affects all slots proportionally.
  Default: 255

speed
  The animation speed in milliseconds for wheel transitions.
  Lower values = faster animation.
  Default: 500

slots
  Total number of slots in the wheel ( including 2 slots on edges that fade to alpha 0 )
  Default: 9 (set in preset or config)

buffer (fe.layout.version = 4 only)
  Extra hidden slots on each side for loading artwork before it enters the wheel.
  These stay at position 0,0 with alpha 0 and need no slot array entries.
  They are excluded from wheel.slots and wheel.slot.
  Default: 1
  In layout v3, the effective buffer is 0.

artwork_label
  The artwork identifier to display in the wheel slots.
  Examples: "snap", "wheel", "marquee", "flyer", etc.
  Default: "snap"

video_flags
  Video playback flags for artwork. Can be combined with | operator.
  Default: Vid.Default

blend_mode
  The blending mode for slots.
  Default: BlendMode.Alpha

zorder
  The wheel's order as one block in its parent's draw list.
  Default: 0

zorder_offset
  Offset applied to the z-order calculation of slots.
  Affects which slot appears on top.
  Default: 0

index_offset
  Default: 0 ( current game is in the middle slot )

preserve_aspect_ratio
  If true, slot images maintain their aspect ratio.
  If false, images stretch to fill slot dimensions.
  Default: false

trigger
  Default: Transition.ToNewSelection

acceleration
  Enable/disable wheel scrolling acceleration when holding navigation keys.
  When true, allows faster scrolling when AM+ accelerates navigation.
  When false, enforces the speed limit even during fast navigation.
  Default: true

anchor
  The main wheel group's anchor. Uses native Anchor values.
  Default: Anchor.Centre


READ-ONLY PROPERTIES:
--------------------------------------------------------------------------------
group
  The main group containing the wheel slots.

grid
  The main group's grid. For a centred 3 by 3 grid, use:
  wheel.grid.set_size( -1.5, -1.5, 3, 3 )

spinning
  Returns true if the wheel is currently animating, false otherwise.
  Useful for hiding UI items during wheel animation.

sel_slot
  Access to the selected slot's group properties and methods.
  sel_slot.group is the native group. sel_slot.items is a table keyed by item ids.
  For example, wheel.sel_slot.items.glow accesses id = "glow".

slots
  Number of slot groups in the wheel, excluding buffer slots.

slot
  Array of slot groups, accessible as wheel.slot[0].
  Access a slot's artwork, text and other children through wheel.slot[0].items.
  Each slot's grid uses slot_grid, or spans 0 to 1 on both axes by default.



PRESET-SPECIFIC PROPERTIES:
--------------------------------------------------------------------------------
Presets may define additional properties. Access them directly on the wheel object.
Example for arch-vertical preset:

arch
  Curvature of the arch in degrees (-180 to 180).
  Negative values reverse the arch direction.
  Default: 90

slot_aspect_ratio
  Width to height ratio.
  Default: 2.0

slot_scale
  Global scale multiplier for all slots.
  Default: 1.0

slot_width
  Fixed width for slots. Set to > 0 to override dynamic sizing.
  Default: 0

slot_height
  Fixed height for slots. Set to > 0 to override dynamic sizing.
  Default: 0

sel_slot_scale
  Scale multiplier for the selected slot.
  Default: 1.0

sel_slot_scale_spread
  How many neighboring slots are affected by sel_slot_scale.
  Default: 1.0

scale_fix
  false - slots remain same size
  true - slots scale with arch to maintain constant wheel height
  Default: false


SLOT ITEMS:
--------------------------------------------------------------------------------
Define items in init() using these types:

  artwork - label selects the artwork, defaulting to artwork_label
  image - file_name selects an image or video
  text - msg sets the text, including magic tokens
  rectangle - adds a rectangle

id optionally names an item with a unique string.
cutout and clip accept an id from the same slot, an image instance or null.
Referenced items can appear before or after the item using them.
sel_slot = true hides the item outside the selected slot.

Other fields set native drawable properties in slot_grid coordinates.
Position defaults to 0,0 and size defaults to the slot grid's width and height.
Images inherit the wheel's video_flags, blend_mode and preserve_aspect_ratio
unless overridden in their item table.

Example with a 4 by 3 slot grid:

  items <- [
    { type = "artwork", id = "preview", label = "snap" },
    { type = "artwork", label = "wheel", width = 4, height = 1 },
    { type = "text", msg = "[Title]", y = 2.5, height = 0.5, clip = "preview" },
    { type = "image", file_name = "frame.png", cutout = "preview" }
  ]

Each artwork keeps its own label. Text follows the slot's selection offset.
Items start in array order and can use zorder to change their draw order.
Static grid presets only need init(), without an update() function.


SLOT ARRAYS:
--------------------------------------------------------------------------------
Presets define slot arrays that control slot properties per position.
Positions, sizes and origin offsets use the wheel's grid coordinates.
Common slot arrays include:

  slot.x[] - X position for each slot
  slot.y[] - Y position for each slot
  slot.width[] - Width for each slot
  slot.height[] - Height for each slot
  slot.alpha[] - Alpha transparency for each slot (0-255)
  slot.rotation[] - Rotation angle for each slot
  slot.anchor[] - Anchor value for each slot. Default: Anchor.Centre.
  slot.rotation_origin[] - Origin value for each slot. Defaults to its anchor.
  slot.transform_origin[] - Sets both the anchor and rotation origin.
  slot.transform_origin_x[] - Shared horizontal origin as a fraction of slot width.
  slot.transform_origin_y[] - Shared vertical origin as a fraction of slot height.

Set a slot property to a single value to use it for all slots, for example
slot.height <- 1 or slot.anchor <- Anchor.Bottom.

Origin and anchor enums are converted to coordinates before interpolation.
Explicit _x and _y arrays override their enum. Anchor and rotation origin
values take precedence over the corresponding transform origin values.
These arrays are automatically interpolated during wheel animation.
The selected slot's initial width and height are the shared style reference
for items with scale_style = Scale.None.


EXAMPLES:
--------------------------------------------------------------------------------

LEVEL 1 - Loading a predefined preset:
--------------------------------------
fe.load_module("wheel", 2)

local wheel = fe.add_wheel( "arch-vertical" )

// Set wheel properties
wheel.x = fe.layout.width * 0.8
wheel.y = fe.layout.height / 2
wheel.speed = 800
wheel.artwork_label = "snap"
wheel.preserve_aspect_ratio = false

// Set preset-specific properties
wheel.arch = 100
wheel.sel_slot_scale = 1.5


LEVEL 2 - Modifying a preset:
-----------------------------
fe.load_module("wheel", 2)

local preset =
{
	function init()
	{
		// Load base preset from the module's presets/ folder
		preset <- "arch-vertical"

		// Override wheel properties
		slots <- 15
		speed <- 600

		// Override preset properties
		arch <- 80
		sel_slot_scale <- 2.0
		sel_slot_scale_spread <- 3
	}
}

local wheel = fe.add_wheel( preset )


LEVEL 3 - Animating preset properties with Inertia
---------------------------------------------------
fe.load_module("wheel", 2)
fe.load_module("inertia")

local wheel = fe.add_wheel( "arch-vertical" )
wheel.speed = 500

// Bind Inertia to wheel preset properties
wheel = Inertia( wheel, 1000, "sel_slot_scale", "alpha" )
wheel.to_sel_slot_scale = 2.0
wheel.to_alpha = 50
wheel.delay_alpha = 1500

fe.add_transition_callback( "on_transition" )
function on_transition( ttype, var, ttime )
{
	switch ( ttype )
	{
		case Transition.FromOldSelection:
			wheel.to_sel_slot_scale = 1.0
			wheel.delay_sel_slot_scale = 400
			wheel.to_alpha = 255
			wheel.delay_alpha = 0
			break

		case Transition.EndNavigation:
			wheel.to_sel_slot_scale = 2.0
			wheel.delay_sel_slot_scale = 0
			wheel.to_alpha = 50
			wheel.delay_alpha = 1500
			break
	}
}


LEVEL 4 - Creating a custom preset
----------------------------------
fe.load_module("wheel", 2)

local my_preset =
{
	function init()
	{
		// Wheel properties
		x <- parent.width / 2
		y <- parent.height / 2
		width <- parent.width
		haight <- parent.height
		slots <- 7
		speed <- 400
		artwork_label <- "snap"
		preserve_aspect_ratio <- false
		video_flags <- Vid.ImagesOnly
		anchor <- Anchor.Centre

		// Custom preset properties
		slot_scale <- 1.0

		// Declare slot arrays
		slot.x <- []
		slot.width <- []
		slot.height <- []
		slot.alpha <- [0,150,150,255,150,150,0]
	}

	function update()
	{
		local slot_size = parent.width / (slots - 2)

		// Populate slot arrays based on properties
		for ( local i = 0; i < slots; i++ )
		{
			slot.x[i] = slot_size * ( i - slots / 2 )
			slot.width[i] = slot_size * slot_scale
			slot.height[i] = slot_size * slot_scale
			slot.alpha[i] = 255
		}
	}
}

local wheel = fe.add_wheel( my_preset )

fe.add_ticks_callback( "on_tick" )
function on_tick ( ttime )
{
	wheel.slot_scale = sin( ttime * 0.002 ) * 0.1 + 1.0
}


NOTES:
--------------------------------------------------------------------------------
- First and last slots always fade to alpha 0
- The selected slot's video_flags removes Vid.NoAudio flag when navigation ends
- Changing preset properties triggers automatic update() if the function exists
- Page size is automatically adjusted based on slots count
- Layout v4: navigation runs independently of artwork loading
- Artwork that arrives after entering the strip fades in over 100 ms

################################################################################
*/

if ( FeVersionNum < 400 ) { fe.log( "ERROR: Wheel 2.0.0 requires Attract-Mode Plus 4.0.0 or newer" ); return }
fe.load_module( "inertia" )

class Wheel
{
	static VERSION = 400
	static PRESETS_DIR = ::fe.module_dir + "presets/"
	static SCRIPT_DIR = ::fe.script_dir
	static SELECTION_SPEED = ::fe.get_general_config().selection_speed_ms.tointeger()
	FRAME_TIME = null

	// properties
	group = null

	// locals
	cfg = null
	preset = null
	slot_values = null
	anchor_reader = null
	surface = null
	parent = null
	use_v4 = null
	anim = null
	anim_int = null
	slots_array = null
	item_cfg = null
	wheel_slots_array = null
	buffer_slots_array = null
	load_alpha = null
	load_pending = null
	queue = null
	queue_next = null
	queue_load = null
	wheel_idx = null
	max_idx_offset = null
	end_idx_old = null
	end_idx_offset = null
	end_navigation = null
	selected_slot_idx = null
	slot_reference_size = null
	selection_time_old = null
	resync = null
	sel_slot = null


	constructor( ... )
	{
		use_v4 = ::fe.layout.version >= 4

		// Variable arguments parser
		local config = ""

		if ( vargv.len() == 1 )
		{
			config = vargv[0]
			parent = ::fe.layout
			surface = ::fe
		}
		else if ( vargv.len() == 2 )
		{
			config = vargv[0]
			parent = vargv[1]
			surface = vargv[1]
		}
		else
			throw "add_wheel: Wrong number of parameters\n"

		// Config / Preset Loader
		if ( typeof config == "string" )
		{
			if ( ends_with( config, ".nut" ))
				cfg = ::dofile( SCRIPT_DIR + config, true )
			else
				cfg = ::dofile( PRESETS_DIR + config + ".nut", true )

			cfg.slot <- {}
			cfg.parent <- parent
			cfg.init()
		}
		else
		{
			cfg = config
			cfg.slot <- {}
			cfg.parent <- parent
			cfg.init()
		}

		if ( "preset" in cfg )
		{
			preset = ::dofile( PRESETS_DIR + cfg.preset + ".nut", true )
			delete cfg.preset
			preset.slot <- {}
			preset.parent <- parent
			preset.init()
		}

		// Copying preset parameters to config
		if ( preset )
			foreach ( k, v in preset )
				if ( !( k in cfg ) && k != "slot" && typeof v != "function" )
					cfg[k] <- preset[k]

		// Parsing Wheel's properties
		group = surface.add_group()
		group.set_transform_origin( 0.5, 0.5 )
		if ( !("anchor" in cfg )) cfg.anchor <- Anchor.Centre
		foreach ( name in ["x", "y", "width", "height", "alpha", "anchor"] )
			if ( name in cfg ) group[name] = cfg[name]

		local grid_width = group.width
		local grid_height = group.height
		group.grid.centered = true
		if ( "grid" in cfg )
		{
			if ( "width" in cfg.grid ) grid_width = cfg.grid.width
			if ( "height" in cfg.grid ) grid_height = cfg.grid.height
			foreach ( name, value in cfg.grid )
				if ( name != "width" && name != "height" ) group.grid[name] = value
		}
		group.grid.set_size( -grid_width * 0.5, -grid_height * 0.5, grid_width, grid_height )

		// Parsing Wheel's config
		if ( !("slots" in cfg )) cfg.slots <- 9
		if ( !("buffer" in cfg )) cfg.buffer <- 1
		if ( !("speed" in cfg )) cfg.speed <- 500
		if ( !("artwork_label" in cfg )) cfg.artwork_label <- "snap"
		if ( !("video_flags" in cfg )) cfg.video_flags <- Vid.Default
		if ( !("blend_mode" in cfg )) cfg.blend_mode <- BlendMode.Alpha
		if ( !("zorder" in cfg )) cfg.zorder <- 0
		if ( !("zorder_offset" in cfg )) cfg.zorder_offset <- 0
		if ( !("index_offset" in cfg )) cfg.index_offset <- 0
		if ( !("preserve_aspect_ratio" in cfg )) cfg.preserve_aspect_ratio <- false
		if ( !("slot_grid" in cfg )) cfg.slot_grid <- {}
		if ( !("items" in cfg )) cfg.items <- [{ type = "artwork" }]
		if ( !("trigger" in cfg )) cfg.trigger <- Transition.ToNewSelection
		if ( !("acceleration" in cfg )) cfg.acceleration <- true
		if ( !("preset" in cfg )) cfg.preset <- ""
		group.zorder = cfg.zorder

		// Copying updated config parameters back to preset
		if ( preset )
			foreach ( k, v in cfg )
				if ( k != "slot" && typeof v != "function" )
					preset[k] <- cfg[k]

		update_slot_values()

		// Initializing locals
		anim = ::Inertia( 0.0, cfg.speed, 0.0 )
		anim.mass = 1.0
		anim_int = 0
		slots_array = []
		item_cfg = {}
		buffer_slots_array = []
		load_alpha = ::array( cfg.slots, 1.0 )
		load_pending = ::array( cfg.slots, false )
		queue = []
		queue_next = 0
		queue_load = 0
		wheel_idx = 0
		max_idx_offset = cfg.slots / 2
		end_idx_old = 0
		end_idx_offset = 0
		end_navigation = true
		selected_slot_idx = max_idx_offset - cfg.index_offset
		selection_time_old = 0
		resync = false
		FRAME_TIME = 1000 / ScreenRefreshRate

		// Setting alpha of offside slots to 0
		slot_values.alpha[0] = 0
		slot_values.alpha[cfg.slots - 1] = 0

		// Use one authored size as the style reference for every slot.
		slot_reference_size = [1, 1]
		foreach ( axis, name in ["width", "height"] )
			if ( name in slot_values && selected_slot_idx >= 0 && selected_slot_idx < slot_values[name].len() )
			{
				local size = ::fabs( slot_values[name][selected_slot_idx] )
				if ( size > 0 ) slot_reference_size[axis] = size
			}

		// Creating an array of slots_array
		for ( local i = 0; i < cfg.slots; i++ )
		{
			local s = create_slot( i == selected_slot_idx )
			s.zorder =  max_idx_offset - ::abs( i + cfg.zorder_offset - max_idx_offset ) + ::abs( cfg.zorder_offset )
			slots_array.push( s )
		}

		// To be accessed by the layout
		wheel_slots_array = slots_array.slice(0)
		resize_buffer( cfg.buffer )

		// Binding callbacks
		::fe.add_ticks_callback( this, "on_tick" )
		::fe.add_transition_callback( this, "on_transition" )
	}
}

function Wheel::create_slot( selected = false )
{
	local s = group.add_group( slot_reference_size[0], slot_reference_size[1] )
	local items = []
	local ids = {}
	local grid_width = ( "width" in cfg.slot_grid ) ? cfg.slot_grid.width : 1
	local grid_height = ( "height" in cfg.slot_grid ) ? cfg.slot_grid.height : 1
	s.grid.set_size( grid_width, grid_height )
	foreach ( name, value in cfg.slot_grid )
		if ( name != "width" && name != "height" ) s.grid[name] = value

	foreach ( definition in cfg.items )
	{
		local item = null
		switch ( definition.type )
		{
			case "artwork":
			case "image":
				item = s.add_image( definition.type == "image" ? definition.file_name : "", 0, 0, grid_width, grid_height )
				item.video_flags = cfg.video_flags
				item.preserve_aspect_ratio = cfg.preserve_aspect_ratio
				item.mipmap = true
				item.blend_mode = cfg.blend_mode
				break

			case "text":
				item = s.add_text( definition.msg, 0, 0, grid_width, grid_height )
				break

			case "rectangle":
				item = s.add_rectangle( 0, 0, grid_width, grid_height )
				break

			default:
				throw "add_wheel: Unknown item type: " + definition.type + "\n"
		}

		foreach ( name, value in definition )
			if ( name != "type" && name != "id" && name != "label" && name != "file_name" && name != "msg" && name != "cutout" && name != "clip" && name != "sel_slot" ) item[name] = value
		if ( !selected && ( "sel_slot" in definition ) && definition.sel_slot ) item.visible = false
		if ( "id" in definition )
		{
			if ( typeof definition.id != "string" ) throw "add_wheel: Item id must be a string\n"
			if ( definition.id in ids ) throw "add_wheel: Duplicate item id: " + definition.id + "\n"
			ids[definition.id] <- item
		}
		items.push( item )
		item_cfg[item] <- definition
	}
	foreach ( i, item in items )
		foreach ( name in ["cutout", "clip"] )
			if ( name in cfg.items[i] )
			{
				local source = cfg.items[i][name]
				if ( typeof source == "string" )
				{
					if ( !( source in ids ) ) throw "add_wheel: Unknown " + name + " id: " + source + "\n"
					source = ids[source]
				}
				item[name] = source
			}
	if ( selected )
		sel_slot = { group = s, items = ids }.setdelegate({
			function _get( name )
			{
				local value = s[name]
				return typeof value == "function" ? value.bindenv( s ) : value
			}
			function _set( name, value ) { s[name] = value }
		})
	return s
}

function Wheel::set_video_flags( slot, mute )
{
	foreach ( item in slot.items )
		if ( item.type == Type.Image )
		{
			local definition = ( item in item_cfg ) ? item_cfg[item] : null
			local flags = definition && ( "video_flags" in definition ) ? definition.video_flags : cfg.video_flags
			item.video_flags = mute ? flags | Vid.NoAudio : flags
		}
}

function Wheel::on_transition( ttype, var, ttime )
{
	if ( ttype == Transition.ToNewList )
	{
		reload_slots()
	}
	else if ( use_v4 && ttype == Transition.NewList )
	{
		if ( ::fe.cache.bg_load ) return false
		for ( local i = 0; i < slots_array.len(); i++ )
		{
			load_alpha[i] = 1.0
			load_pending[i] = false
		}
	}

	else if ( ttype == ( use_v4 ? Transition.ToNewSelection : Transition.FromOldSelection ) )
	{
		if ( ::fe.list.size > 0 )
		{
			local offset = use_v4 ? var : -var
			if ( cfg.trigger == Transition.ToNewSelection )
			{
				foreach ( s in slots_array )
					set_video_flags( s, true )

				if ( ::abs( offset ) == 1 )
					queue.push( offset )
				else
					queue.push( idx2off( offset, 0 ) )
				end_navigation = false
			}
			else end_idx_offset += offset
		}
	}

	else if ( ttype == Transition.EndNavigation )
	{
		if ( ::fe.list.size > 0 )
		{
			if ( cfg.trigger == ttype )
			{
				foreach ( s in slots_array )
					set_video_flags( s, true )

				if ( ::abs( end_idx_offset ) == 1 )
					queue.push( end_idx_offset )
				else
					queue.push( idx2off( end_idx_old + end_idx_offset, end_idx_old ) )
			}

			end_idx_old = ::fe.layout.index
			end_idx_offset = 0
			end_navigation = true
		}
	}

	return false
}

function Wheel::update_slot_values()
{
	local configs = [preset, cfg]
	foreach ( config in configs )
		if ( config )
			foreach ( name, values in config.slot )
				if (( typeof values == "array" || typeof values == "table" ) && values.len() == 0 )
					config.slot[name] = ::array( cfg.slots, 0.0 )

	foreach ( config in configs )
		if ( config && "update" in config ) config.update()

	slot_values = {}
	foreach ( config in configs )
		if ( config )
			foreach ( name, values in config.slot )
			{
				local type = typeof values
				if ( type == "array" || type == "table" )
					slot_values[name] <- values.len() ? values : ::array( cfg.slots, 0.0 )
				else
					slot_values[name] <- ::array( cfg.slots, values )
			}
	if ( !( "alpha" in slot_values )) slot_values.alpha <- ::array( cfg.slots, 255 )

	foreach ( name in ["anchor", "rotation_origin", "transform_origin"] )
	{
		if ( !( name in slot_values )) continue
		local values = slot_values[name]
		delete slot_values[name]

		local x = name + "_x", y = name + "_y"
		if ( x in slot_values && y in slot_values ) continue
		if ( anchor_reader == null )
		{
			anchor_reader = group.add_group( 1, 1 )
			anchor_reader.visible = false
		}

		local xs = [], ys = []
		foreach ( value in values )
		{
			local anchor = value.tointeger()
			if ( anchor_reader.anchor != anchor ) anchor_reader.anchor = anchor
			xs.push( anchor_reader.anchor_x )
			ys.push( anchor_reader.anchor_y )
		}
		if ( !( x in slot_values )) slot_values[x] <- xs
		if ( !( y in slot_values )) slot_values[y] <- ys
	}

	local centre = ::array( cfg.slots, 0.5 )
	foreach ( suffix in ["_x", "_y"] )
	{
		local anchor = "anchor" + suffix
		local rotation = "rotation_origin" + suffix
		local transform = "transform_origin" + suffix
		local shared = ( transform in slot_values ) ? slot_values[transform] : null
		if ( !( anchor in slot_values )) slot_values[anchor] <- shared != null ? shared : centre
		if ( !( rotation in slot_values )) slot_values[rotation] <- shared != null ? shared : slot_values[anchor]
		if ( shared != null ) delete slot_values[transform]
	}
}

function Wheel::on_tick( ttime )
{
	if ( ::fe.list.size == 0 ) return

	// ANIMATING THE WHEEL
	if ( queue_load == 0 && queue_next == 0 ) resync = false

	if ( queue.len() > 0 )
		if ( resync == false || (( ::sign( queue[0] ) == ::sign( -anim.velocity ) ) && ( ::sign( queue[0] ) == ::sign( queue_next ) || ( queue_next == 0 ))))
			queue_next += queue.remove(0)

	if ( queue_next != 0 )
	{
		if ( cfg.acceleration || ::fe.layout.time - selection_time_old > SELECTION_SPEED )
		{
			selection_time_old = ::fe.layout.time
			local dir = ::sign( queue_next )
			if ( ::abs( queue_next + queue_load ) > slots_array.len() )
			{
				local jump = queue_next + queue_load - slots_array.len() * dir
				wheel_idx = ::modulo( wheel_idx + jump, ::fe.list.size )
				queue_next -= jump
				resync = true
			}
			if ( queue_next != 0 )
			{
				anim.from += dir
				anim_int -= dir
				queue_load += dir
				queue_next -= dir
			}
		}
	}

	// Handling audio flags
	if ( end_navigation == true && wheel_idx == ::fe.layout.index && queue_load == 0 )
	{
		set_video_flags( sel_slot.group, false )
		end_navigation = false
	}

	// LOADING ARTWORK
	if ( anim.get + anim_int <= -0.5 && ( anim.velocity < 0.0 || cfg.speed < FRAME_TIME ))
	{
		swap_slots( 1 )
		anim_int++
		queue_load--
		wheel_idx++
		wheel_idx = ::modulo( wheel_idx, ::fe.list.size )
		load_slot( slots_array[slots_array.len() - 1],
			idx2off( wheel_idx + cfg.slots - 1 - max_idx_offset + cfg.buffer + cfg.index_offset, ::fe.list.index ),
			0 )
	}
	if ( anim.get + anim_int >= 0.5 && ( anim.velocity > 0.0 || cfg.speed < FRAME_TIME ))
	{
		swap_slots( -1 )
		anim_int--
		queue_load++
		wheel_idx--
		wheel_idx = ::modulo( wheel_idx, ::fe.list.size )
		load_slot( slots_array[0],
			idx2off( wheel_idx - max_idx_offset - cfg.buffer + cfg.index_offset, ::fe.list.index ),
			0 )
	}

	// SETTING PROPERTIES
	local mix_amount = anim.get % 1.0
	if ( anim.get <= 0 ) mix_amount += 1
	local mix_idx2 = ::floor( 0.5 - mix_amount )
	local mix_idx1 = mix_idx2 + 1

	// Applying interpolated values to slots
	for ( local i = 0; i < cfg.slots; i++ )
	{
		local idx1 = ::modulo( mix_idx1 + i, cfg.slots )
		local idx2 = ::modulo( mix_idx2 + i, cfg.slots )
		local s = wheel_slots_array[i]

		foreach ( name, prop in slot_values )
		{
			local value = ::mix( prop[idx2], prop[idx1], mix_amount )
			if ( name in s.__getTable )
			{
				if ( s[name] != value ) s[name] = value
			}
			else
				foreach ( item in s.items )
					if ( name in item.__setTable ) item[name] = value
		}

		if ( !( "x" in slot_values )) s.x = 0
		if ( !( "y" in slot_values )) s.y = 0
	}

	for ( local i = 0; i < slots_array.len(); i++ )
	{
		slots_array[i].index_offset = idx2off( wheel_idx + i - cfg.buffer - max_idx_offset + cfg.index_offset, ::fe.list.index )
		if ( i < cfg.buffer || i >= cfg.buffer + cfg.slots )
		{
			slots_array[i].x = 0
			slots_array[i].y = 0
			slots_array[i].alpha = 0
			slots_array[i].visible = false
		}
		if ( load_pending[i] )
		{
			load_pending[i] = false
			foreach ( item in slots_array[i].items )
				if ( item.type == Type.Image && item.file_name != "" && !item.loaded ) load_pending[i] = true
			if ( !load_pending[i] && slots_array[i].alpha == 0 ) load_alpha[i] = 1.0
		}
		if ( !load_pending[i] ) load_alpha[i] = ::min( load_alpha[i] + ::fe.layout.frame_time / 100.0, 1.0 )
		slots_array[i].alpha *= load_alpha[i]
		slots_array[i].visible = slots_array[i].alpha > 0 // Do not draw slots with alpha 0
	}
}

function Wheel::_get( idx )
{
	switch ( idx )
	{
		case "slots":
			return wheel_slots_array.len()

		case "buffer":
			return cfg.buffer

		case "slot":
			return wheel_slots_array

		case "x":
		case "y":
		case "width":
		case "height":
		case "alpha":
		case "anchor":
		case "zorder":
		case "grid":
			return group[idx]

		case "spinning":
			return anim.get != 0

		default:
			if ( idx in this ) return idx
			else if ( idx in preset ) return preset[idx]
			else if ( idx in cfg ) return cfg[idx]
	}
}

function Wheel::_set( idx, val )
{
	switch ( idx )
	{
		case "x":
		case "y":
		case "width":
		case "height":
		case "alpha":
		case "anchor":
			group[idx] = val
			break

		case "speed":
			cfg.speed = val
			anim.time = val
			break

		case "buffer":
			resize_buffer( val )
			reload_slots()
			break

		case "preserve_aspect_ratio":
			cfg.preserve_aspect_ratio = val
			foreach( s in slots_array )
				foreach ( item in s.items )
					if ( idx in item.__setTable ) item[idx] = val
			break

		case "zorder":
			cfg.zorder = val
			group.zorder = val
			break

		default:
			if ( idx in this ) idx = val
			else if ( idx in preset ) preset[idx] = val
			else if ( idx in cfg ) cfg[idx] = val
			else if ( idx in slots_array[0].__getTable ) foreach( s in slots_array ) s[idx] = val
			else
				foreach ( s in slots_array )
					foreach ( item in s.items )
						if ( idx in item.__setTable ) item[idx] = val
			if ( ( preset && "update" in preset ) || "update" in cfg ) update_slot_values()
	}

	// Reset the alpha of edge slots in case the preset ovverrides it in update()
	slot_values.alpha[0] = 0
	slot_values.alpha[cfg.slots - 1] = 0
}

function Wheel::reload_slots()
{
	::fe.list.page_size = ::min( cfg.slots, ::max( ::fe.list.size / 2, 1 ))
	wheel_idx = ::fe.list.index
	end_idx_old = ::fe.list.index
	end_idx_offset = 0
	anim_int = 0
	anim.set = 0.0
	queue.clear()
	queue_next = 0
	queue_load = 0

	for ( local i = 0; i < slots_array.len(); i++ )
	{
		load_slot( slots_array[i],
			i - cfg.buffer - max_idx_offset + cfg.index_offset,
			0 )
	}

	set_video_flags( sel_slot.group, false )
}

function Wheel::load_slot( slot, index_offset, filter_offset )
{
	slot.index_offset = index_offset
	slot.filter_offset = filter_offset
	set_video_flags( slot, true )

	local i = slots_array.find( slot )
	load_pending[i] = false
	foreach ( item in slot.items )
	{
		if ( item.type != Type.Image ) continue
		local definition = ( item in item_cfg ) ? item_cfg[item] : null
		if ( definition && definition.type == "artwork" )
		{
			local label = ( "label" in definition ) ? definition.label : cfg.artwork_label
			local filename = ::fe.get_art( label,
				index_offset + item.index_offset,
				filter_offset + item.filter_offset,
				item.video_flags & Art.ImagesOnly )
			if ( item.file_name != filename ) item.file_name = filename
			if ( filename != "" && !item.loaded ) load_pending[i] = true
		}
		else if ( item.file_name != "" && !item.loaded ) load_pending[i] = true
	}
	load_alpha[i] = load_pending[i] ? 0.0 : 1.0
}

function Wheel::resize_buffer( count )
{
	cfg.buffer = use_v4 ? ::max( count.tointeger(), 0 ) : 0
	foreach ( s in slots_array )
		if ( wheel_slots_array.find( s ) == null )
		{
			foreach ( item in s.items )
				if (( item in item_cfg ) && item_cfg[item].type == "artwork" ) item.file_name = ""
			s.visible = false
			buffer_slots_array.push( s )
		}
	slots_array = []
	for ( local side = 0; side < 2; side++ )
	{
		if ( side == 1 ) slots_array.extend( wheel_slots_array )
		for ( local i = 0; i < cfg.buffer; i++ )
		{
			local s = buffer_slots_array.len() ? buffer_slots_array.pop() : create_slot()
			s.x = 0
			s.y = 0
			s.alpha = 0
			s.visible = false
			set_video_flags( s, true )
			slots_array.push( s )
		}
	}
	load_alpha = ::array( slots_array.len(), 1.0 )
	load_pending = ::array( slots_array.len(), false )
}

function Wheel::idx2off( new, old )
{
	local positive = ::modulo( new - old, ::fe.list.size )
	local negative = ::modulo( old - new, ::fe.list.size )
	if ( positive > negative )
		return -negative
	else
		return positive
}

function Wheel::swap_slots( dir )
{
	if ( dir == 1 )
		for ( local i = 1; i < slots_array.len(); i++ ) swap_slot( i, i - 1 )
	else
		for ( local i = slots_array.len() - 1; i > 0; i-- ) swap_slot( i, i - 1 )
}

function Wheel::swap_slot( a, b )
{
	local items_a = slots_array[a].items
	local items_b = slots_array[b].items
	foreach ( i, item in items_a )
		if ( item.type == Type.Image && i < items_b.len() && items_b[i].type == Type.Image ) item.swap( items_b[i] )
	local alpha = load_alpha[a]
	load_alpha[a] = load_alpha[b]
	load_alpha[b] = alpha
	local pending = load_pending[a]
	load_pending[a] = load_pending[b]
	load_pending[b] = pending
}

function Wheel::ends_with( name, string )
{
	if ( name.slice( name.len() - string.len(), name.len()) == string )
		return true
	else
		return false
}

// Binding the wheel to fe
fe.add_wheel <- Wheel
