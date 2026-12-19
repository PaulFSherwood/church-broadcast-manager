// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <obs.hpp>
#include <QString>
#include <QByteArray>

namespace cbm {

inline constexpr char settingsFile[] = "church-broadcast-manager.json";

// A choice applies only to this exact CBM snapshot. A new record has no source.
struct ProfileChoice {
	QByteArray snapshot;
	static constexpr int unselected = -2;
	static constexpr int createNew = -1;
	int index = unselected;
	QByteArray id;
};

[[nodiscard]] OBSDataAutoRelease chooseProfile(const QString &path, ProfileChoice &choice, const QString &name);
[[nodiscard]] bool commitProfile(const QString &path, ProfileChoice &choice, obs_data_t *draft);
void revokeProfile(obs_data_t *profile);

// Stop callbacks are queued to the UI thread. Keep the owned handles until
// those callbacks finish, including when CHANGING is followed by CHANGED.
template<typename Outputs, typename Stop>
void leaveProfile(obs_data_t *profile, Outputs &owned, Stop stop)
{
	revokeProfile(profile);
	for (auto &entry : owned) {
		if (!entry.stopping) {
			entry.stopping = true;
			stop(entry.output);
		}
	}
}

// Only the path supplied by OBS for the current module is eligible.
// An absent file starts empty. A rejected path or foreign file returns null.
[[nodiscard]] OBSDataAutoRelease loadConfig(const QString &path, QByteArray *snapshot = nullptr);
[[nodiscard]] bool saveConfig(const QString &path, obs_data_t *config, const QByteArray *expected = nullptr,
			      QByteArray *written = nullptr, int edited = -1);

} // namespace cbm
