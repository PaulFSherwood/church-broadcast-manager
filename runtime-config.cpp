// SPDX-License-Identifier: GPL-2.0-only
// Modified by Church Broadcast Manager on 2026-12-19. Validate profile schedules and stream identities.
#include "schedule.hpp"
#include "runtime-config.hpp"
#include "cbm-version.hpp"
#include "destination-policy.hpp"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QUuid>
#include <QFileInfo>
#include <QSaveFile>
#include <cstring>
#include <filesystem>

namespace cbm {

// Count object members before duplicate keys can disappear in the JSON parsers.
static qsizetype members(const QJsonValue &value)
{
	qsizetype count = 0;
	if (value.isObject()) {
		const auto object = value.toObject();
		count += object.size();
		for (const auto &child : object)
			count += members(child);
	} else if (value.isArray()) {
		for (const auto &child : value.toArray())
			count += members(child);
	}
	return count;
}

static bool validProfiles(const QByteArray &bytes)
{
	const auto root = QJsonDocument::fromJson(bytes).object();
	qsizetype separators = 0;
	bool quoted = false;
	for (qsizetype i = 0; i < bytes.size(); ++i) {
		if (quoted && bytes[i] == '\\')
			++i;
		else if (bytes[i] == '"')
			quoted = !quoted;
		else if (!quoted && bytes[i] == ':')
			++separators;
	}
	if (separators != members(root) || root.size() != 2 || root.value("owner").toString() != CBM_MODULE_NAME ||
	    !root.value("profiles").isArray())
		return false;
	QSet<QUuid> ids;
	QSet<QString> legacy;
	for (const auto &entry : root.value("profiles").toArray()) {
		const auto item = entry.toObject();
		const auto label = item.value("name").toString();
		if (label.trimmed().isEmpty() || label.contains(QChar::Null))
			return false;
		if (item.contains("cbm_profile_id")) {
			const auto text = item.value("cbm_profile_id").toString();
			const QUuid id(text);
			if (id.isNull() || id.toString(QUuid::WithoutBraces) != text || ids.contains(id))
				return false;
			ids.insert(id);
		} else {
			if (legacy.contains(label))
				return false;
			legacy.insert(label);
		}
		if (item.contains("outputs") && !item.value("outputs").isArray())
			return false;
		if (item.contains("cbm_schedule") && (!item.contains("cbm_profile_id") ||
						      !parseSchedule(item.value("cbm_schedule").toObject())))
			return false;
		QSet<QUuid> destinations;
		for (const auto &value : item.value("outputs").toArray()) {
			const auto row = value.toObject();
			if (row.contains("cbm_id")) {
				const QUuid id(row.value("cbm_id").toString());
				if (id.isNull() || destinations.contains(id))
					return false;
				destinations.insert(id);
			}
			if (row.contains("cbm_revision") &&
			    (QUuid(row.value("cbm_revision").toString()).isNull() || !row.contains("cbm_id") ||
			     !item.contains("cbm_profile_id")))
				return false;
			if (row.contains("cbm_pending") && !row.value("cbm_pending").isBool())
				return false;
			if (row.isEmpty() || row.contains("key") || row.contains("stream_key") ||
			    row.contains("cbm_available") || row.contains("cbm_warning") || row.contains("cbm_draft") ||
			    row.contains("cbm_binding") || row.contains("cbm_activation") ||
			    (row.contains("enabled") && (!row.value("enabled").isBool() || row.value("enabled").toBool())))
				return false;
		}
	}
	return true;
}

void revokeProfile(obs_data_t *profile)
{
	if (!profile)
		return;
	OBSDataArrayAutoRelease rows = obs_data_get_array(profile, "outputs");
	for (size_t i = 0; i < obs_data_array_count(rows); ++i) {
		OBSDataAutoRelease row = obs_data_array_item(rows, i);
		setEnabled(row, false);
		obs_data_erase(row, "stream_key");
		obs_data_erase(row, "key");
		obs_data_erase(row, "cbm_available");
		obs_data_erase(row, "cbm_warning");
		obs_data_erase(row, "cbm_draft");
	}
}

OBSDataAutoRelease chooseProfile(const QString &path, ProfileChoice &choice, const QString &name)
{
	QByteArray bytes;
	auto config = loadConfig(path, &bytes);
	if (!config || bytes != choice.snapshot || name.trimmed().isEmpty() || name.contains(QChar::Null) ||
	    choice.index < ProfileChoice::createNew || !choice.id.isEmpty())
		return {};
	OBSDataArrayAutoRelease list = obs_data_get_array(config, "profiles");
	OBSDataAutoRelease profile;
	if (choice.index == ProfileChoice::createNew) {
		profile = obs_data_create();
	} else {
		if (size_t(choice.index) >= obs_data_array_count(list))
			return {};
		profile = obs_data_array_item(list, choice.index);
		if (!profile)
			return {};
	}
	choice.id = obs_data_get_string(profile, "cbm_profile_id");
	if (choice.id.isEmpty())
		choice.id = QUuid::createUuid().toByteArray(QUuid::WithoutBraces);
	obs_data_set_string(profile, "cbm_profile_id", choice.id.constData());
	obs_data_set_string(profile, "name", name.toUtf8().constData());
	revokeProfile(profile);
	// Adopt legacy rows in the selected in-memory draft only. Cancel leaves disk untouched.
	OBSDataArrayAutoRelease rows = obs_data_get_array(profile, "outputs");
	for (size_t i = 0; i < obs_data_array_count(rows); ++i) {
		OBSDataAutoRelease row = obs_data_array_item(rows, i);
		if (!ensureDestinationId(row))
			return {};
	}
	return profile;
}

bool commitProfile(const QString &path, ProfileChoice &choice, obs_data_t *draft)
{
	QByteArray bytes;
	auto config = loadConfig(path, &bytes);
	if (!config || !draft || bytes != choice.snapshot || choice.id.isEmpty() ||
	    choice.id != obs_data_get_string(draft, "cbm_profile_id") || choice.index < ProfileChoice::createNew)
		return false;
	OBSDataArrayAutoRelease list = obs_data_get_array(config, "profiles");
	if (!list) {
		list = obs_data_array_create();
		obs_data_set_array(config, "profiles", list);
	}
	const int index = choice.index == ProfileChoice::createNew ? static_cast<int>(obs_data_array_count(list)) : choice.index;
	if (choice.index == ProfileChoice::createNew) {
		obs_data_array_push_back(list, draft);
	} else {
		if (size_t(index) >= obs_data_array_count(list))
			return false;
		OBSDataAutoRelease original = obs_data_array_item(list, index);
		const QByteArray id = obs_data_get_string(original, "cbm_profile_id");
		if (!id.isEmpty() && id != choice.id)
			return false;
		obs_data_array_erase(list, index);
		obs_data_array_insert(list, index, draft);
	}
	if (!saveConfig(path, config, &bytes, &choice.snapshot, index))
		return false;
	choice.index = index;
	return true;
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

OBSDataAutoRelease loadConfig(const QString &path, QByteArray *snapshot)
{
	if (snapshot)
		snapshot->clear();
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
	if (input.error() != QFileDevice::NoError || bytes.contains('\0') || !validProfiles(bytes))
		return {};
	OBSDataAutoRelease settings = obs_data_create_from_json(bytes.constData());
	if (!ownedConfig(settings))
		return {};

	// Refuse lossy conversion, including profile entries dropped by the OBS parser.
	const char *roundTrip = obs_data_get_json(settings);
	if (!roundTrip || QJsonDocument::fromJson(roundTrip) != QJsonDocument::fromJson(bytes))
		return {};
	if (snapshot)
		*snapshot = bytes;
	return settings;
}

bool saveConfig(const QString &path, obs_data_t *config, const QByteArray *expected, QByteArray *written, int edited)
{
	QByteArray current;
	if (!ownedConfig(config) || !loadConfig(path, &current) || (expected && *expected != current))
		return false;

	// Only serialize detached copies. No session grants or stream keys belong
	// in the new settings file, including profiles other than the active one.
	OBSDataAutoRelease disk = obs_data_create();
	obs_data_set_string(disk, "owner", CBM_MODULE_NAME);
	OBSDataArrayAutoRelease profiles = obs_data_get_array(config, "profiles");
	OBSDataArrayAutoRelease copies = obs_data_array_create();
	for (size_t i = 0; i < obs_data_array_count(profiles); ++i) {
		OBSDataAutoRelease profile = obs_data_array_item(profiles, i);
		if (expected && edited >= 0 && i != size_t(edited)) {
			obs_data_array_push_back(copies, profile);
			continue;
		}
		OBSDataAutoRelease copy = obs_data_create();
		obs_data_apply(copy, profile);
		clearAuthorizations(copy); // Detached destination rows only.
		revokeProfile(copy);
		obs_data_array_push_back(copies, copy);
	}
	obs_data_set_array(disk, "profiles", copies);

	const auto json = obs_data_get_json(disk);
	if (!json || !validProfiles(json) || !QDir().mkpath(QFileInfo(path).absolutePath()) || !ownedPath(QFileInfo(path)))
		return false;
	if (expected && edited >= 0) {
		const auto prior = QJsonDocument::fromJson(*expected).object().value("profiles").toArray();
		const auto next = QJsonDocument::fromJson(json).object().value("profiles").toArray();
		if (edited > prior.size() || next.size() != prior.size() + (edited == prior.size() ? 1 : 0))
			return false;
		for (int i = 0; i < prior.size(); ++i)
			if (i != edited && prior.at(i) != next.at(i))
				return false;
	}
	QSaveFile output(path);
	output.setDirectWriteFallback(false);
	if (!output.open(QIODevice::WriteOnly))
		return false;
	const auto size = static_cast<qint64>(std::strlen(json));
	if (output.write(json, size) != size || !output.commit())
		return false;
	if (written)
		*written = QByteArray(json, size);
	return true;
}

} // namespace cbm
