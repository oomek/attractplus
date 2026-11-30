/*
################################################################################

Arch - Vertical v2.0
Wheel 2.0.0 module preset

by Oomek - Radek Dutkiewicz 2026
https://github.com/oomek/attract-extra

################################################################################
*/

local preset =
{
	function init()
	{
		// DEFAULT WHEEL PROPEETIES
		//
		x <- parent.width - parent.height * 0.25
		y <- parent.height * 0.5
		height <- parent.height
		slots <- 11
		speed <- 500
		artwork_label <- "wheel"
		video_flags <- Vid.ImagesOnly
		preserve_aspect_ratio <- true


		// DEFAULT PRESET PROPERTIES
		//

		// Curvature of the arch. Negative reverses the arch direction, Can not be 0
		arch <- 90

		// Dynamic slot size based on slot count and ratio
		slot_aspect_ratio <- 2.0
		slot_scale <- 1.0

		// Static slot size, set to > 0 to override dynamic scaling
		slot_width <- 0
		slot_height <- 0

		// Selected slot scale and it's neighbours
		sel_slot_scale <- 1.0
		sel_slot_scale_spread <- 1.0

		scale_fix <- false

		// Slot arrays filled in update()
		slot.x <- []
		slot.width <- []
		slot.height <- []
		slot.transform_origin_x <- []
		slot.rotation <- []
	}

	function update()
	{
		arch = clamp( arch, -180, 180 )
		if ( arch == 0 ) return

		local height_fixed = height

		if ( scale_fix )
			height_fixed *= 1.0 / sin( arch * ( slots - 2.0 ) / ( slots - 1.0 ) * PI / 360.0 )
		else
			height_fixed *= 1.0 / ( sin( arch * 1.0 / ( slots - 1.0 ) * PI / 360.0 ) * ( slots - 2.0 ))

		local angle = arch / ( slots * 2.0 - 2.0 )
		local half_height = sin( angle * PI / 180.0 ) * height_fixed * 0.5

		local slot_w = 0
		local slot_h = 0

		if ( slot_height == 0 ) slot_h = half_height * 2.0
		else slot_h = slot_height

		if ( slot_width == 0 ) slot_w = slot_h * slot_aspect_ratio
		else slot_w = slot_width

		local slot_ar = slot_w / slot_h * ::sign( arch )

		local offset = half_height * slot_ar + half_height / tan( angle * PI / 180.0 )
		for ( local i = 0; i < slots; i++ )
		{
			local sel_scale = max( sel_slot_scale - fabs(( i - ( slots / 2 )) * ( sel_slot_scale - 1.0 ) / sel_slot_scale_spread ), 1.0 )
			local width = slot_w * slot_scale * sel_scale
			slot.x[i] = offset
			slot.width[i] = width
			slot.height[i] = slot_h * slot_scale * sel_scale
			slot.transform_origin_x[i] = width != 0 ? 0.5 + offset / width : 0.5
			slot.rotation[i] = arch * 0.5 - ( i * angle * 2.0 ) // no spread
		}

		local dr = 0
		for ( local i = slots / 2 + 1; i < slots; i++ )
		{
			dr += ( slot.height[i-1] / slot_h + slot.height[i] / slot_h ) / 2.0 * angle - angle
			slot.rotation[i] -= dr * 2.0
		}
		local dr = 0
		for ( local i = slots / 2 - 1; i >= 0; i-- )
		{
			dr += ( slot.height[i+1] / slot_h + slot.height[i] / slot_h ) / 2.0 * angle - angle
			slot.rotation[i] += dr * 2.0
		}
	}
}
return preset
