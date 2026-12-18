// SPDX-License-Identifier: GPL-2.0-only
#include "runtime-config.hpp"
#include "destination-policy.hpp"
#include "cbm-version.hpp"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>
#include <filesystem>

static QByteArray contents(const QString &path)
{
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return {};
	return file.readAll();
}

static bool createFile(const QString &path, const QByteArray &data)
{
	QFile file(path);
	return file.open(QIODevice::WriteOnly | QIODevice::NewOnly) && file.write(data) == data.size();
}

int main()
{
	using namespace cbm;
	int total = 0, failed = 0;
	auto check = [&](bool ok, const char *label) {
		++total;
		if (!ok) {
			++failed;
			std::fprintf(stderr, "FAIL %s\n", label);
		}
	};

	QTemporaryDir root;
	if (!root.isValid())
		return 1;
	const QString other = root.filePath("aitum-multistream");
	const QString own = root.filePath(CBM_MODULE_NAME);
	const QString path = own + "/" + settingsFile;
	const QString foreign = other + "/config.json";
	const QByteArray sentinel = R"({"profiles":[{"name":"shared","outputs":[{"stream_key":"synthetic-foreign"}]}]})";
	if (!QDir().mkpath(other) || !createFile(foreign, sentinel) || !createFile(foreign + ".bak", sentinel))
		return 1;
	auto config = loadConfig(path);
	if (!config)
		return 1;
	check(!obs_data_has_user_value(config, "profiles"), "no inherited import");
	check(QString::fromUtf8(profileSection) == "ChurchBroadcastManager", "independent OBS profile section");
	config_t *host = nullptr;
	if (config_open_string(&host, "[AitumMultistream]\nProfileName=Foreign\n") != CONFIG_SUCCESS)
		return 1;
	check(updateProfileMarker(host, "First").empty(), "foreign profile marker ignored");
	check(updateProfileMarker(host, "Second") == "First", "own previous marker returned");
	check(QString::fromUtf8(config_get_string(host, profileSection, "ProfileName")) == "Second", "own marker updated");
	check(QString::fromUtf8(config_get_string(host, "AitumMultistream", "ProfileName")) == "Foreign",
	      "foreign marker preserved");
	config_close(host);
	auto denied = [&](const QString &candidate) {
		return !loadConfig(candidate) && !saveConfig(candidate, config);
	};
	check(denied(foreign), "foreign path");
	check(denied(other + "/" + settingsFile), "renamed module");
	check(denied(own + "/config.json"), "no legacy settings lookup");
	check(denied(QString()), "missing module path");

	OBSDataArrayAutoRelease profiles = obs_data_array_create();
	obs_data_set_array(config, "profiles", profiles);
	OBSDataAutoRelease profile = obs_data_create();
	obs_data_set_string(profile, "name", "shared");
	obs_data_array_push_back(profiles, profile);
	OBSDataArrayAutoRelease rows = obs_data_array_create();
	obs_data_set_array(profile, "outputs", rows);
	OBSDataAutoRelease row = obs_data_create();
	obs_data_array_push_back(rows, row);
	editDestination(row, "Synthetic", "rtmps://a.rtmps.youtube.com:443/live2", "synthetic-current");
	obs_data_set_string(row, "key", "synthetic-legacy");
	check(setEnabled(row, true), "fixture activated");
	const auto ticket = ticketFor(row);
	check(saveConfig(path, config), "first save");
	check(saveConfig(path, config), "replace owned settings");
	check(resolveDestination(rows, ticket) == row.Get(), "save preserves live activation");
	auto data = contents(path);
	check(data.contains("Synthetic") && !data.contains("synthetic-") && !data.contains("cbm_activation") &&
		      !data.contains("cbm_binding"), "save excludes keys and grants");
	auto loaded = loadConfig(path);
	OBSDataArrayAutoRelease savedProfiles = obs_data_get_array(loaded, "profiles");
	OBSDataAutoRelease saved = obs_data_array_item(savedProfiles, 0);
	OBSDataArrayAutoRelease savedRows = obs_data_get_array(saved, "outputs");
	check(obs_data_array_count(savedRows) == 1 && !resolveDestination(savedRows, ticket), "reload disabled");
	check(QDir(own).entryList(QDir::Files | QDir::Hidden).size() == 1, "no temporary or backup copies");

	QTemporaryDir invalid;
	if (!invalid.isValid())
		return 1;
	const auto invalidDir = invalid.filePath(CBM_MODULE_NAME);
	const auto invalidPath = invalidDir + "/" + settingsFile;
	if (!QDir().mkpath(invalidDir) || !createFile(invalidPath, sentinel))
		return 1;
	check(denied(invalidPath) && contents(invalidPath) == sentinel, "untagged file untouched");
	obs_data_set_string(config, "owner", "other");
	check(!saveConfig(path, config) && contents(path) == data, "invalid owner rejected");
	obs_data_set_string(config, "owner", CBM_MODULE_NAME);

	for (const QByteArray &field : {QByteArray("stream_key"), QByteArray("key")}) {
		QTemporaryDir injected;
		if (!injected.isValid())
			return 1;
		const auto folder = injected.filePath(CBM_MODULE_NAME);
		const auto candidate = folder + "/" + settingsFile;
		QByteArray payload = sentinel;
		payload.replace("stream_key", field);
		payload.insert(1, "\"owner\":\"" CBM_MODULE_NAME "\",");
		if (!QDir().mkpath(folder) || !createFile(candidate, payload))
			return 1;
		check(denied(candidate) && contents(candidate) == payload, "tagged plaintext file refused and preserved");
	}

#ifndef _WIN32
	QTemporaryDir links;
	if (!links.isValid())
		return 1;
	auto linkDir = links.filePath(CBM_MODULE_NAME);
	auto linkPath = linkDir + "/" + settingsFile;
	if (!QDir().mkpath(linkDir))
		return 1;
	check(QFile::link(foreign, linkPath) && denied(linkPath) && QFileInfo(linkPath).isSymLink(), "symlink rejected");
	if (!QFile::remove(linkPath))
		return 1;
	std::error_code error;
	std::filesystem::create_hard_link(QFileInfo(foreign).filesystemFilePath(), QFileInfo(linkPath).filesystemFilePath(), error);
	check(!error && denied(linkPath), "hard link rejected");
	QTemporaryDir redirected;
	if (!redirected.isValid())
		return 1;
	auto alias = redirected.filePath(CBM_MODULE_NAME);
	check(QFile::link(other, alias) && denied(alias + "/" + settingsFile) && !QFile::exists(other + "/" + settingsFile),
	      "redirected module directory rejected");
#endif
	check(contents(foreign) == sentinel && contents(foreign + ".bak") == sentinel, "foreign files unchanged");
	std::printf("%d isolation checks, %d failures\n", total, failed);
	return failed != 0;
}
