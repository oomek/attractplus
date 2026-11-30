#ifndef FE_CACHE_HPP
#define FE_CACHE_HPP

#include "fe_romlist.hpp"
#include "fe_settings.hpp"
#include "fe_util.hpp"

#include <algorithm>

#include "cereal/cereal.hpp"
#include <cereal/types/list.hpp>
#include <cereal/types/map.hpp>
#include <cereal/types/vector.hpp>

class FeCache
{
private:
	static FeSettings* m_feSettings;
	static std::string m_cache_path;
	static std::map<std::string, std::map<std::string, std::vector<std::string>>> m_stats_cache;
	static int m_indent;

	static void debug(
		std::string value,
		std::string filename = "",
		bool success = true
	);

	static void _debug();

	static std::string get_romlistmeta_filename(
		const FeRomList &romlist
	);

	static std::string get_display_filename(
		const FeDisplayInfo &display
	);

	static std::string get_available_filename(
		const FeRomList &romlist
	);

	static std::string get_romlist_filename(
		const FeRomList &romlist
	);

	static std::string get_globalfilter_filename(
		const FeDisplayInfo &display
	);

	static std::string get_filter_filename(
		const FeDisplayInfo &display,
		const int filter_index
	);

	static std::string get_stats_filename(
		const std::string &emulator
	);

	// ----------------------------------------------------------------------------------

	template <typename T>
	static bool save_cache(
		const std::string &filename,
		const T &info
	);

	template <typename T>
	static bool load_cache(
		const std::string &filename,
		T &info
	);

	static void delete_cache(
		const std::string &filename
	);

	// ----------------------------------------------------------------------------------

	static bool save_romlistmeta(
		const FeRomList &romlist,
		std::map<std::string, std::string> &info
	);

	static bool load_romlistmeta(
		const FeRomList &romlist,
		std::map<std::string, std::string> &info
	);

	static void invalidate_romlistmeta(
		const FeRomList &romlist
	);

	static void get_romlistmeta_data(
		const FeRomList &romlist,
		std::map<std::string, std::string> &data
	);

	// ----------------------------------------------------------------------------------

	static bool save_display(
		const FeDisplayInfo &display,
		std::map<std::string, std::string> &info
	);

	static bool load_display(
		const FeDisplayInfo &display,
		std::map<std::string, std::string> &info
	);

	static void invalidate_display(
		const FeDisplayInfo &display
	);

	static void get_display_metadata(
		FeDisplayInfo &display,
		FeRomList &romlist,
		std::map<std::string, std::string> &data
	);

	// ----------------------------------------------------------------------------------

	static void invalidate_available(
		const FeRomList &romlist
	);

	static void invalidate_romlist(
		const FeRomList &romlist
	);

	static void invalidate_globalfilter(
		const FeDisplayInfo &display
	);

	static void invalidate_filter(
		const FeDisplayInfo &display,
		const int filter_index
	);

	static std::string get_filter_id(
		const FeFilter *filter, bool rules_only=false
	);

	// ----------------------------------------------------------------------------------

	static bool save_stats(
		const std::string &emulator
	);

	static bool load_stats(
		const std::string &emulator
	);

	static void invalidate_stats(
		const std::string &emulator
	);

	static bool validate_stats(
		const std::string &path,
		const std::string &emulator
	);

public:
	struct DisplaySizeKey
	{
		std::string source;
		std::string rules;
		std::string inputs;

		bool operator==( const DisplaySizeKey &other ) const
		{
			return source == other.source && rules == other.rules && inputs == other.inputs;
		}
	};

	static DisplaySizeKey display_size_key( FeRomList &, const FeCore *, const FeFilter *, bool group_clones );
	static int read_display_size( const FeRomList &, const DisplaySizeKey & );
	static void save_display_size( const FeRomList &, const DisplaySizeKey &, int );

	static void set_settings(
		FeSettings *fes
	);
	static const std::string &get_cache_path() { return m_cache_path; }

	// ----------------------------------------------------------------------------------

	static bool validate_romlistmeta(
		FeRomList &romlist
	);

	// ----------------------------------------------------------------------------------

	static bool save_display(
		FeDisplayInfo &display,
		FeRomList &romlist
	);

	static bool validate_display(
		FeDisplayInfo &display,
		FeRomList &romlist
	);

	// ----------------------------------------------------------------------------------

	static bool save_available(
		const FeRomList &romlist,
		std::map<std::string, std::vector<std::string>> &emu_roms
	);

	static bool load_available(
		const FeRomList &romlist,
		std::map<std::string, std::vector<std::string>> &emu_roms
	);

	static bool validate_available(
		FeRomList &romlist,
		std::map<std::string, std::vector<std::string>> &emu_roms
	);

	// ----------------------------------------------------------------------------------

	static bool save_romlist(
		const FeRomList &romlist
	);

	static bool load_romlist(
		FeRomList &romlist
	);

	// ----------------------------------------------------------------------------------

	static bool save_globalfilter(
		const FeDisplayInfo &display,
		const FeRomList &romlist
	);

	static bool load_globalfilter(
		const FeDisplayInfo &display,
		FeRomList &romlist
	);

	// ----------------------------------------------------------------------------------

	static bool save_filter(
		FeDisplayInfo &display,
		const FeFilterEntry &entry,
		const int filter_index
	);

	static bool load_filter(
		FeDisplayInfo &display,
		FeFilterEntry &entry,
		const int filter_index,
		const std::map<int, FeRomInfo*> &lookup
	);

	// ----------------------------------------------------------------------------------

	static void invalidate_rominfo(
		const FeRomList &romlist,
		const std::set<FeRomInfo::Index> targets
	);

	// ----------------------------------------------------------------------------------

	static void clear_stats();

	static bool set_stats_info(
		const std::string &path,
		const std::vector<std::string> &rominfo
	);

	static bool get_stats_info(
		const std::string &path,
		std::vector<std::string> &rominfo
	);

};

// Cache class used to save versioned map<string,string> data
class FeCacheMap
{
private:
	std::map<std::string, std::string> &m_data;
public:
	FeCacheMap ( std::map<std::string, std::string> &data ): m_data( data ) {};
	template<class Archive>
	void serialize( Archive &archive, std::uint32_t const version )
	{
		if ( version != FE_CACHE_VERSION ) throw "Invalid FeCacheMap cache";
		archive( m_data );
	}
};

CEREAL_CLASS_VERSION( FeCacheMap, FE_CACHE_VERSION );

// Cache class used to save versioned map<string,vector<string>> data
class FeCacheList
{
private:
	std::map<std::string, std::vector<std::string>> &m_data;
public:
	FeCacheList ( std::map<std::string, std::vector<std::string>> &data ): m_data( data ) {};
	template<class Archive>
	void serialize( Archive &archive, std::uint32_t const version )
	{
		if ( version != FE_CACHE_VERSION ) throw "Invalid FeCacheList cache";
		archive( m_data );
	}
};

CEREAL_CLASS_VERSION( FeCacheList, FE_CACHE_VERSION );

#endif
