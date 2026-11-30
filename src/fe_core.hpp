#ifndef FE_CORE_HPP
#define FE_CORE_HPP

#include <array>
#include <filesystem>
#include <string>
#include <vector>

struct FeModuleVersion
{
	std::array<int, 3> parts{};
	int length = 0;

	static FeModuleVersion parse( const std::string &text );
	bool matches( const FeModuleVersion &release ) const;
	std::string str() const;
};

class FeCore
{
public:
	FeCore( const std::string &profile, const std::string &bundled );

	const std::string &user_dir() const { return m_user_dir; }
	std::vector<std::string> content_roots() const;
	bool find( const std::string &path, std::string &result ) const;
	bool write_allowed( const std::string &path ) const;
	void migrate();

	bool get_module( const std::string &name, const FeModuleVersion &request,
		bool newest_major, std::string &path, bool local_overrides=true, const std::string *loaded=nullptr ) const;

private:
	std::string m_profile;
	std::string m_user_dir;
	std::filesystem::path m_bundled;
	std::filesystem::path m_managed;

	int bundled_major( const std::string &name, bool newest ) const;
	bool managed_path( const std::filesystem::path &path ) const;
};

#endif
