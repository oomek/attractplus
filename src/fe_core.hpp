#ifndef FE_CORE_HPP
#define FE_CORE_HPP

#include <array>
#include <atomic>
#include <filesystem>
#include <future>
#include <memory>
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
	FeCore( const std::string &profile, const std::string &bundled, const std::string &update_branch={} );
	~FeCore();

	const std::string &user_dir() const { return m_user_dir; }
	std::vector<std::string> content_roots() const;
	bool find( const std::string &path, std::string &result ) const;
	std::string revision_for( const std::string &path ) const;
	bool write_allowed( const std::string &path ) const;
	std::string external_script_path( const std::string &path, const std::string &default_profile ) const;
	void migrate();
	bool needs_initial_install() const;
	void stage_bundled_content();

	bool get_module( const std::string &name, const FeModuleVersion &request,
		bool newest_major, std::string &path, bool local_overrides=true, const std::string *loaded=nullptr ) const;
	void start_update_check( const std::string &module={}, const FeModuleVersion &version={} );
	bool update_running() const;
	bool updating() const { return m_updating; }
	int update_progress() const { return m_update_progress; }
	bool reload_needed() const { return m_reload_needed && !update_running(); }
	void finish_update_check();
	bool activate_updates();

private:
	std::string m_profile;
	std::string m_user_dir;
	std::filesystem::path m_bundled;
	std::filesystem::path m_managed;
	std::string m_update_branch;
	std::future<void> m_check;
	std::atomic<bool> m_stop{false};
	std::atomic<bool> m_updating{false};
	std::atomic<int> m_update_progress{0};
	std::atomic<bool> m_reload_needed{false};
#if defined(USE_LIBCURL) && defined(USE_LIBARCHIVE)
	struct UpdateSnapshot;
	std::unique_ptr<UpdateSnapshot> m_snapshot;

	const UpdateSnapshot *get_update_snapshot( const std::string &current );
#endif

	int bundled_major( const std::string &name, bool newest ) const;
	bool managed_path( const std::filesystem::path &path ) const;
	std::filesystem::path update_path( const char *name ) const;
	void stage_updates( const std::string &module, const FeModuleVersion &version );
};

#endif
