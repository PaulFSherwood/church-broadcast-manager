// SPDX-License-Identifier: GPL-2.0-only
#include "runtime-config.hpp"
#include "destination-policy.hpp"
#include "cbm-version.hpp"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>
#include <filesystem>
#include <vector>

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
	// First use never creates an implicit association or an OBS profile file.
	QTemporaryDir fresh;
	if (!fresh.isValid())
		return 1;
	const auto freshPath = fresh.filePath(CBM_MODULE_NAME) + "/" + settingsFile;
	ProfileChoice initial;
	check(!chooseProfile(freshPath, initial, "New") && !QFile::exists(freshPath), "no implicit profile on first use");
	initial.index = ProfileChoice::createNew;
	auto created = chooseProfile(freshPath, initial, "New");
	check(created && commitProfile(freshPath, initial, created) && loadConfig(freshPath),
	      "explicit new profile survives first save");
	const auto unchanged = contents(freshPath);
	ProfileChoice missingName{unchanged, 0, {}};
	check(!chooseProfile(freshPath, missingName, " ") && contents(freshPath) == unchanged,
	      "missing active name leaves stored settings untouched");

	// A legacy record can only be adopted by explicitly selecting it.
	ProfileChoice first{data, 0, {}};
	auto adopted = chooseProfile(path, first, "shared");
	if (!adopted || !commitProfile(path, first, adopted))
		return 1;
	check(!first.id.isEmpty() && first.snapshot == contents(path), "legacy selection persisted with UUID");
	ProfileChoice restart{contents(path), 0, {}};
	auto reopened = chooseProfile(path, restart, "shared");
	if (!reopened)
		return 1;
	OBSDataArrayAutoRelease restored = obs_data_get_array(reopened, "outputs");
	OBSDataAutoRelease output = obs_data_array_item(restored, 0);
	check(first.id == restart.id && output && !resolveDestination(restored, ticket) &&
		      !obs_data_has_user_value(output, "stream_key"), "restart preserves ID without credentials or grants");
	if (!output)
		return 1;
	editDestination(output, "Synthetic", "rtmps://a.rtmps.youtube.com:443/live2", "synthetic-switch");
	check(setEnabled(output, true), "enable before switch");
	const auto pending = ticketFor(output);
	struct FakeOutput {
		int output;
		bool stopping = false;
	};
	std::vector<FakeOutput> owned{{1}, {2}};
	std::vector<int> stops;
	auto stop = [&](int handle) {
		check(!resolveDestination(restored, pending) && !obs_data_has_user_value(output, "stream_key"),
		      "revoke authorization and key before stopping owned output");
		stops.push_back(handle);
	};
	leaveProfile(reopened, owned, stop);
	leaveProfile(nullptr, owned, stop);
	check(stops == std::vector<int>{1, 2} && owned[0].stopping && owned[1].stopping,
	      "paired transition events request one stop per owned output");
	owned.push_back({3});
	leaveProfile(nullptr, owned, stop);
	check(stops == std::vector<int>{1, 2, 3}, "orphaned output stops even without a bound profile");
	check(!resolveDestination(restored, pending) && !obs_data_has_user_value(output, "stream_key"),
	      "switch revokes pending ticket and removes key even through old row references");

	ProfileChoice rename{contents(path), 0, {}};
	auto renamed = chooseProfile(path, rename, "Renamed");
	check(renamed && rename.id == first.id && contents(path) == first.snapshot, "cancelled rename leaves disk untouched");
	if (!renamed || !commitProfile(path, rename, renamed))
		return 1;
	check(!commitProfile(path, restart, reopened) && contents(path) == rename.snapshot, "stale draft rejected");
	ProfileChoice duplicate{contents(path), ProfileChoice::createNew, {}};
	auto empty = chooseProfile(path, duplicate, "Duplicate");
	check(empty && duplicate.id != rename.id && !obs_data_has_user_value(empty, "outputs"),
	      "duplicate starts with a fresh ID and no destinations");
	if (!empty || !commitProfile(path, duplicate, empty))
		return 1;
	auto both = loadConfig(path);
	OBSDataArrayAutoRelease records = obs_data_get_array(both, "profiles");
	OBSDataAutoRelease source = obs_data_array_item(records, 0);
	OBSDataAutoRelease second = obs_data_array_item(records, 1);
	OBSDataArrayAutoRelease retained = obs_data_get_array(source, "outputs");
	check(obs_data_array_count(records) == 2 && rename.id == obs_data_get_string(source, "cbm_profile_id") &&
		      QByteArray(obs_data_get_string(source, "name")) == "Renamed" &&
		      duplicate.id == obs_data_get_string(second, "cbm_profile_id") &&
		      obs_data_array_count(retained) == 1 && !resolveDestination(retained, pending),
	      "rename and duplication preserve original disabled settings");
	ProfileChoice invalidChoice{contents(path), 2, {}};
	check(!chooseProfile(path, invalidChoice, "Renamed"), "unknown selection never falls back to label");
	ProfileChoice switched{contents(path), 0, {}};
	auto original = chooseProfile(path, switched, "Renamed");
	check(original && switched.id == first.id, "explicit switch back restores same UUID");

	auto wrongSelection = switched;
	wrongSelection.index = 1;
	const auto intact = contents(path);
	check(!commitProfile(path, wrongSelection, original) && contents(path) == intact,
	      "UUID mismatch cannot overwrite another profile");
	ProfileChoice sameName{intact, ProfileChoice::createNew, {}};
	auto separate = chooseProfile(path, sameName, "Renamed");
	check(separate && sameName.id != first.id && !obs_data_has_user_value(separate, "outputs") &&
		      commitProfile(path, sameName, separate), "same display label never selects an existing record");
	ProfileChoice stale{intact, 0, {}};
	check(!chooseProfile(path, stale, "Renamed"), "selection from stale snapshot rejected");
	const QByteArray prefix = "{\"owner\":\"" CBM_MODULE_NAME "\",\"profiles\":";
	const QByteArray record = "{\"name\":\"A\",\"cbm_profile_id\":\"" + first.id + "\"}";
	for (const QByteArray &body : QList<QByteArray>{
		     "[", "{}", "[null]", R"([{"name":"A","name":"B"}])", R"([{"name":"A"},{"name":"A"}])",
		     R"([{"name":"A","cbm_profile_id":"bad"}])", R"([{"name":"A","outputs":{}}])",
		     R"([{"name":"A","outputs":[{"enabled":true}]}])", "[" + record + "," + record + "]"}) {
		QTemporaryDir broken;
		const auto dir = broken.filePath(CBM_MODULE_NAME);
		const auto file = dir + "/" + settingsFile;
		const auto payload = prefix + body + "}";
		if (!broken.isValid() || !QDir().mkpath(dir) || !createFile(file, payload))
			return 1;
		ProfileChoice rejected{payload, 0, {}};
		check(denied(file) && !chooseProfile(file, rejected, "A") && contents(file) == payload,
		      "corrupt or ambiguous settings refused without replacement");
	}
	std::printf("%d isolation checks, %d failures\n", total, failed);
	return failed != 0;
}
