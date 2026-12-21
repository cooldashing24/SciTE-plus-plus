#ifndef SCITE_COMMON_HOME_PATHS_H
#define SCITE_COMMON_HOME_PATHS_H

#include <string>

namespace scite_host {

struct ResolvedHomes {
  std::string default_home;
  std::string user_home;
};

/**
 * Resolve SciTE++ default and user home directories.
 *
 * Precedence:
 *   default_home: config_default_home -> $SciTE_HOME -> app_data_fallback
 *   user_home:    config_user_home    -> $SciTE_USERHOME -> $SciTE_HOME -> app_data_fallback
 *
 * Never returns org.scintilla.SciTE paths (EXC-003).
 */
ResolvedHomes resolve_homes(const char *config_default_home,
                            const char *config_user_home,
                            const std::string &app_data_fallback);

/** Default SciTE++-owned application support path derived from HOME/passwd. */
std::string platform_default_scite_app_dir();

} // namespace scite_host

#endif
