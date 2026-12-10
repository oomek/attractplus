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

#ifndef FE_WIZZARD_HPP
#define FE_WIZZARD_HPP

#include "fe_config.hpp"
#include "fe_input.hpp"

struct FeWizzardEmulatorRecipe
{
	std::string executable_name, args, system, extensions, required_file;
};

class FeWizzardMenu : public FeBaseConfigMenu
{
public:
	virtual ~FeWizzardMenu() = default;
	virtual const std::string &name() const = 0;
	virtual void prepare() = 0;
	virtual bool tick() = 0;
	virtual std::string artwork_progress() const = 0;
	virtual bool handle_signal( FeInputMap::Command command ) = 0;
	virtual bool take_settings_changed() = 0;
};

#endif
