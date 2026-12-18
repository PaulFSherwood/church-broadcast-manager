// SPDX-License-Identifier: GPL-2.0-only
#include "runtime-config.hpp"
#include "cbm-version.hpp"
#include "destination-policy.hpp"

#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <cstring>
#include <filesystem>

namespace cbm {

std::string updateProfileMarker(config_t *profile, const char *name)
{
	if (!profile || !name || !*name)
		return {};
	const char *previous = config_get_string(profile, profileSection, "ProfileName");
	const std::string original = previous ? previous : "";
	if (original != name)
		config_set_string(profile, profileSection, "ProfileName", name);
	return original;
}

static bool ownedPath(const QFileInfo &file)
{
	const QFileInfo directory(file.absolutePath());
	if (!file.isAbsolute() || file.fileName() != QString::fromUtf8(settingsFile) ||
	    directory.fileName() != QStringLiteral(CBM_MODULE_NAME) || directory.isSymLink() || directory.isJunction() ||
	    (directory.exists() && !directory.isDir()) || file.isSymLink() || file.isJunction())
		return false;

	if (!file.exists())
		return true;

	std::error_code error;
	return file.isFile() && std::filesystem::hard_link_count(file.filesystemFilePath(), error) == 1 && !error;
}

static bool ownedConfig(obs_data_t *config)
{
	return config && !strcmp(obs_data_get_string(config, "owner"), CBM_MODULE_NAME);
}

OBSDataAutoRelease loadConfig(const QString &path)
{
	const QFileInfo file(path);
	if (!ownedPath(file))
		return {};
	if (!file.exists()) {
		OBSDataAutoRelease empty = obs_data_create();
		obs_data_set_string(empty, "owner", CBM_MODULE_NAME);
		return empty;
	}

	QFile input(path);
	if (!input.open(QIODevice::ReadOnly))
		return {};
	const auto bytes = input.readAll();
	if (input.error() != QFileDevice::NoError || bytes.contains('\0'))
		return {};
	OBSDataAutoRelease settings = obs_data_create_from_json(bytes.constData());
	if (!ownedConfig(settings))
		return {};

	// A copied or edited settings file must never supply credentials.
	OBSDataArrayAutoRelease profiles = obs_data_get_array(settings, "profiles");
	for (size_t i = 0; i < obs_data_array_count(profiles); ++i) {
		OBSDataAutoRelease profile = obs_data_array_item(profiles, i);
		OBSDataArrayAutoRelease rows = obs_data_get_array(profile, "outputs");
		for (size_t j = 0; j < obs_data_array_count(rows); ++j) {
			OBSDataAutoRelease row = obs_data_array_item(rows, j);
			if (obs_data_has_user_value(row, "stream_key") || obs_data_has_user_value(row, "key"))
				return {};
		}
	}
	return settings;
}

bool saveConfig(const QString &path, obs_data_t *config)
{
	if (!ownedConfig(config) || !loadConfig(path))
		return false;

	// Only serialize detached copies. No session grants or stream keys belong
	// in the new settings file, including profiles other than the active one.
	OBSDataAutoRelease disk = obs_data_create();
	obs_data_set_string(disk, "owner", CBM_MODULE_NAME);
	OBSDataArrayAutoRelease profiles = obs_data_get_array(config, "profiles");
	OBSDataArrayAutoRelease copies = obs_data_array_create();
	for (size_t i = 0; i < obs_data_array_count(profiles); ++i) {
		OBSDataAutoRelease profile = obs_data_array_item(profiles, i);
		OBSDataAutoRelease copy = obs_data_create();
		obs_data_apply(copy, profile);
		clearAuthorizations(copy);
		OBSDataArrayAutoRelease rows = obs_data_get_array(copy, "outputs");
		for (size_t j = 0; j < obs_data_array_count(rows); ++j) {
			OBSDataAutoRelease row = obs_data_array_item(rows, j);
			obs_data_erase(row, "stream_key");
			obs_data_erase(row, "key");
		}
		obs_data_array_push_back(copies, copy);
	}
	obs_data_set_array(disk, "profiles", copies);

	const auto json = obs_data_get_json(disk);
	if (!json || !*json || !QDir().mkpath(QFileInfo(path).absolutePath()) || !ownedPath(QFileInfo(path)))
		return false;
	QSaveFile output(path);
	output.setDirectWriteFallback(false);
	if (!output.open(QIODevice::WriteOnly))
		return false;
	const auto size = static_cast<qint64>(std::strlen(json));
	return output.write(json, size) == size && output.commit();
}

} // namespace cbm
