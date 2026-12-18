// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <obs.hpp>
#include <QString>
#include <string>
#include <util/config-file.h>

namespace cbm {

inline constexpr char settingsFile[] = "church-broadcast-manager.json";
inline constexpr char profileSection[] = "ChurchBroadcastManager";

// OBS owns profile persistence. Update only the CBM marker in memory.
[[nodiscard]] std::string updateProfileMarker(config_t *profile, const char *name);

// Only the path supplied by OBS for the current module is eligible.
// An absent file starts empty. A rejected path or foreign file returns null.
[[nodiscard]] OBSDataAutoRelease loadConfig(const QString &path);
[[nodiscard]] bool saveConfig(const QString &path, obs_data_t *config);

} // namespace cbm
