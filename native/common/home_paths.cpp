#include "home_paths.h"

#include <cstdlib>

#if defined(__unix__) || defined(__APPLE__)
#include <pwd.h>
#include <unistd.h>
#endif

namespace scite_host {

namespace {

std::string non_empty_env(const char *name) {
  const char *val = std::getenv(name);
  if (val && val[0] != '\0') {
    return val;
  }
  return {};
}

std::string user_root_dir() {
  if (std::string home = non_empty_env("HOME"); !home.empty()) {
    return home;
  }
#if defined(__unix__) || defined(__APPLE__)
  if (const struct passwd *pw = getpwuid(getuid()); pw && pw->pw_dir && pw->pw_dir[0] != '\0') {
    return pw->pw_dir;
  }
#endif
  return {};
}

} // namespace

std::string platform_default_scite_app_dir() {
  const std::string root = user_root_dir();
#if defined(__APPLE__)
  if (!root.empty()) {
    return root + "/Library/Application Support/SciTE++";
  }
  return "SciTE++";
#else
  if (std::string xdg = non_empty_env("XDG_CONFIG_HOME"); !xdg.empty()) {
    return xdg + "/SciTE++";
  }
  if (!root.empty()) {
    return root + "/.config/SciTE++";
  }
  return "SciTE++";
#endif
}

ResolvedHomes resolve_homes(const char *config_default_home,
                            const char *config_user_home,
                            const std::string &app_data_fallback) {
  ResolvedHomes out;
  const std::string env_home = non_empty_env("SciTE_HOME");
  const std::string env_user_home = non_empty_env("SciTE_USERHOME");

  if (config_default_home && config_default_home[0] != '\0') {
    out.default_home = config_default_home;
  } else if (!env_home.empty()) {
    out.default_home = env_home;
  } else {
    out.default_home = app_data_fallback;
  }

  if (config_user_home && config_user_home[0] != '\0') {
    out.user_home = config_user_home;
  } else if (!env_user_home.empty()) {
    out.user_home = env_user_home;
  } else if (!env_home.empty()) {
    out.user_home = env_home;
  } else {
    out.user_home = app_data_fallback;
  }

  return out;
}

} // namespace scite_host
