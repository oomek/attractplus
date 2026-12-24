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

#ifndef FE_TORRENT_HPP
#define FE_TORRENT_HPP

#include <functional>
#include <filesystem>
#include <atomic>
#include <set>
#include <memory>
#include <string>

class FeSettings;

namespace Sqrat
{
	class Table;
}

class FeTorrent
{
	struct Impl;
	std::unique_ptr<Impl> m_impl;

public:
	FeTorrent( FeSettings &settings, const std::filesystem::path &cache, std::function<bool( const std::string & )> confirm_install );
	FeTorrent( const std::string &user_dir, const std::filesystem::path &cache, std::function<bool( const std::string & )> confirm_install );
	~FeTorrent();
	static std::string sha256( const char *data, int size );
#ifdef USE_LIBARCHIVE
	static std::string member_hash( const std::set<std::string> &members );
	static std::string check_chd( const std::string &path, std::set<std::string> &missing,
		const std::string &expected = {} );
	static std::string check_zip( const std::string &path, std::set<std::string> &missing,
		const std::atomic<bool> &cancel, const std::string &expected = {} );
#endif
	void refresh_emulators();

	void bind( Sqrat::Table &torrent, bool local = false );
	void tick();
};

#endif
