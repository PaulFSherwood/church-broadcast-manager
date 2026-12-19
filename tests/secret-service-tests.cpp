// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. Run only via secret-service-session.py.
#include <libsecret/secret.h>
#include "authorization-coordinator.hpp"
#include "secret-service-store.hpp"
#include "profile-credentials.hpp"
#include "destination-policy.hpp"

#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>

using namespace cbm;
using Change = AuthorizationCoordinator::Change;
using Status = AuthorizationStatus;

// No fallback to the developer's session if this executable is run directly.
static bool isolated(int expectedPid)
{
	const auto root = QDir::currentPath().toUtf8();
	struct stat info{};
	if (!root.startsWith("/tmp/cbm-vault-") || root != qgetenv("HOME") ||
	    qgetenv("DBUS_SESSION_BUS_ADDRESS") != "unix:path=" + root + "/bus" ||
	    qgetenv("XDG_RUNTIME_DIR") != root + "/XDG_RUNTIME_DIR" || qgetenv("XDG_DATA_HOME") != root + "/XDG_DATA_HOME" ||
	    lstat(root.constData(), &info) || !S_ISDIR(info.st_mode) || info.st_uid != getuid() || (info.st_mode & 077))
		return false;
	g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
	if (!bus)
		return false;
	g_autoptr(GError) error = nullptr;
	g_autoptr(GVariant) owner =
	    g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
					"GetConnectionUnixProcessID", g_variant_new("(s)", "org.freedesktop.secrets"),
					G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 2000, nullptr, &error);
	if (!owner)
		return expectedPid == 0 && g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_NAME_HAS_NO_OWNER);
	guint32 actual = 0;
	g_variant_get(owner, "(u)", &actual);
	return expectedPid > 0 && actual == guint32(expectedPid);
}

// Single test writer. Only the public revision crosses client process boundaries.
class Journal final : public AuthorizationJournal
{
public:
	bool tryLock() override { return true; }
	void unlock() override {}
	bool current(const StreamSnapshot &snapshot) const override { return snapshot == live; }
	bool commit(const StreamSnapshot &before, const StreamSnapshot &after) override
	{
		if (!current(before))
			return false;
		live = after;
		return true;
	}
	StreamSnapshot live;
};

// Exercise the native codec with malformed, foreign and truncated protected values.
class Codec : public NativeCredentialStore
{
public:
	using NativeCredentialStore::slotId;
	static bool checked(const CredentialRef &ref, const QByteArray &key)
	{
		auto bytes = encode({ref, key});
		auto other = ref;
		other.destinationId = QUuid::createUuid();
		return !bytes.isEmpty() && std::holds_alternative<Record>(decode(ref, bytes)) &&
		       std::holds_alternative<CredentialError>(decode(other, bytes)) &&
		       std::holds_alternative<CredentialError>(decode(ref, bytes.chopped(1))) &&
		       std::holds_alternative<CredentialError>(decode(ref, bytes + "x")) &&
		       std::holds_alternative<CredentialError>(decode(ref, QByteArray(maxRecordSize + 1, 'a')));
	}
};

static bool changeTestCollection(const CredentialRef &ref, bool lock)
{
	g_autoptr(SecretService) service =
	    secret_service_open_sync(SECRET_TYPE_SERVICE, "org.freedesktop.secrets", SECRET_SERVICE_OPEN_SESSION, nullptr, nullptr);
	if (!service)
		return false;
	g_autoptr(SecretCollection) collection =
	    secret_collection_for_alias_sync(service, SECRET_COLLECTION_DEFAULT, SECRET_COLLECTION_NONE, nullptr, nullptr);
	if (!collection)
		return false;
	if (lock) {
		GList targets{collection, nullptr, nullptr};
		return secret_service_lock_sync(service, &targets, nullptr, nullptr, nullptr) == 1;
	}
	// Create an invalid value under a chosen synthetic slot, optionally duplicating a valid item.
	g_autoptr(GHashTable) attrs = g_hash_table_new(g_str_hash, g_str_equal);
	auto slot = Codec::slotId(ref);
	g_hash_table_insert(attrs, const_cast<char *>("slot"), slot.data());
	g_hash_table_insert(attrs, const_cast<char *>("xdg:schema"),
			    const_cast<char *>("io.github.paulfsherwood.church-broadcast-manager.Credential"));
	g_autoptr(SecretValue) value = secret_value_new("invalid", 7, "application/octet-stream");
	g_autoptr(SecretItem) item = secret_item_create_sync(collection, nullptr, attrs, "Synthetic duplicate", value,
							     SECRET_ITEM_CREATE_NONE, nullptr, nullptr);
	return item != nullptr;
}

// Only a numeric failure location is returned to the parent, never key material or native error text.
#define CHECK(condition)                                                                                                           \
	do {                                                                                                                       \
		if (!(condition))                                                                                                  \
			return __LINE__;                                                                                           \
	} while (false)

// Run the actual disk journal across separate test clients, with no OBS frontend or output.
static int profileCheck(const QByteArray &mode, const QByteArray &key)
{
	const QString path = QDir::currentPath() + "/church-broadcast-manager/" + settingsFile;
	ProfileChoice choice;
	CHECK(loadConfig(path, &choice.snapshot));
	choice.index = mode == "save" ? ProfileChoice::createNew : 0;
	auto profile = chooseProfile(path, choice, "Private");
	CHECK(profile);
	ProfileCredentials vault(path, choice);
	CHECK(vault.refresh(profile));
	if (mode == "save") {
		OBSDataArrayAutoRelease rows = obs_data_array_create();
		for (int i = 0; i < 2; ++i) {
			OBSDataAutoRelease row = obs_data_create();
			CHECK(ensureDestinationId(row));
			obs_data_set_string(row, "name", i ? "Disabled" : "Approved");
			obs_data_set_string(row, "stream_server", "rtmps://a.rtmps.youtube.com:443/live2");
			obs_data_set_string(row, "cbm_draft", i ? "second" : "first");
			CHECK(setEnabled(row, i == 0));
			obs_data_array_push_back(rows, row);
		}
		obs_data_set_array(profile, "outputs", rows);
		CHECK(vault.save(profile, {{"first", key}, {"second", key + "-two"}}));
	}
	OBSDataArrayAutoRelease rows = obs_data_get_array(profile, "outputs");
	CHECK(obs_data_array_count(rows) == 2);
	OBSDataAutoRelease first = obs_data_array_item(rows, 0);
	OBSDataAutoRelease second = obs_data_array_item(rows, 1);
	CHECK(ticketFor(second).activation.isEmpty());
	CHECK(!vault.choice.snapshot.contains(key) && !vault.choice.snapshot.contains("cbm_available") &&
	      !vault.choice.snapshot.contains("cbm_draft") && !vault.choice.snapshot.contains("cbm_binding"));
	if (mode == "stopped" || mode == "locked") {
		CHECK(ticketFor(first).activation.isEmpty() && !hasCredential(second));
		CHECK(QByteArray(obs_data_get_string(first, "cbm_warning")).contains(mode == "locked" ? "locked" : "unavailable"));
		return 0;
	}
	CHECK(hasCredential(second) && !ticketFor(first).activation.isEmpty() && vault.read(first) == key);
	if (mode == "restart") {
		obs_data_set_int(first, "audio_track", 2);
		CHECK(ticketFor(first).activation.isEmpty() && vault.read(first).isEmpty());
		CHECK(vault.save(profile, {}));
		CHECK(ticketFor(first).activation.isEmpty() && hasCredential(first));
		CHECK(setEnabled(first, true) && vault.save(profile, {}) && vault.read(first) == key);
	}
	return 0;
}

int main(int argc, char **argv)
{
	CHECK(argc == 3);
	const QByteArray mode(argv[1]);
	const int pid = QByteArray(argv[2]).toInt();
	CHECK(isolated(pid));
	QByteArray key(64, '\0');
	CHECK(std::fread(key.data(), 1, 64, stdin) == 64);
	if (mode != "unavailable") {
		if (int failure = profileCheck(mode, key))
			return failure;
	}
	const QUuid profile("{0ea82be4-ccdd-4abb-8b75-cddbed4b07a0}");
	const QUuid destination("{891d56b4-aba3-420c-a414-b98003ecacb3}");
	const CredentialRef raw{profile, destination, {CredentialKind::StreamKey, "youtube", "synthetic"}};
	SecretServiceStore store;
	if (mode == "unavailable" || mode == "stopped") {
		CHECK(!pid && store.read(raw) == CredentialRead{CredentialError::Unavailable});
		CHECK(store.write(raw, key) == CredentialError::Unavailable);
		return 0;
	}
	CHECK(pid > 0);
	Journal journal;
	AuthorizationCoordinator auth(store, journal);
	auto session = auth.confirmProfile(QDir::currentPath(), profile);
	StreamSnapshot stream{auth.manualKey(destination, "youtube"),
			      {"Synthetic stream", "rtmps://a.rtmps.youtube.com:443/live2", {{"audio_track", 1}}},
			      {}};
	if (mode == "save") {
		CHECK(Codec::checked(raw, key));
		CHECK(store.read(raw) == CredentialRead{CredentialError::Missing});
		CHECK(!store.write(raw, key) && store.read(raw) == CredentialRead{key});
		CHECK(!store.write(raw, key + "-new") && store.read(raw) == CredentialRead{key + "-new"});
		CHECK(!store.remove(raw) && store.read(raw) == CredentialRead{CredentialError::Missing});
		CHECK(changeTestCollection(raw, false));
		CHECK(store.read(raw) == CredentialRead{CredentialError::Corrupt});
		CHECK(store.write(raw, key) == CredentialError::Corrupt);
		CHECK(store.remove(raw) == CredentialError::Corrupt);
		CHECK(store.read(raw) == CredentialRead{CredentialError::Corrupt});
		journal.live = stream;
		CHECK(auth.change(session, stream, Change::ReplaceKey, key) == Status::Saved);
		CHECK(auth.restore(session, stream).status == Status::Disabled);
		CHECK(auth.change(session, stream, Change::Approve) == Status::Saved);
		QSaveFile file("revision");
		CHECK(file.open(QIODevice::WriteOnly) && file.write(stream.revision.toRfc4122()) == 16 && file.commit());
		return 0;
	}
	QFile file("revision");
	CHECK(file.open(QIODevice::ReadOnly));
	stream.revision = QUuid::fromRfc4122(file.readAll());
	CHECK(!stream.revision.isNull());
	journal.live = stream;
	const auto restored = auth.restore(session, stream);
	CHECK(restored.status == Status::Ready && !restored.ticket.isNull());
	CHECK(auth.readForAttempt(session, stream, restored.ticket) == AuthorizationCoordinator::Attempt{key});
	if (mode == "lock") {
		CHECK(changeTestCollection(stream.ref, true));
		CHECK(profileCheck("locked", key) == 0);
		CHECK(auth.readForAttempt(session, stream, restored.ticket) == AuthorizationCoordinator::Attempt{Status::Locked});
		CHECK(auth.restore(session, stream).status == Status::Locked);
		CHECK(store.write(raw, key) == CredentialError::Locked);
	} else if (mode == "duplicate") {
		CHECK(changeTestCollection(stream.ref, false));
		CHECK(auth.restore(session, stream).status == Status::Ambiguous);
		CHECK(auth.change(session, stream, Change::Forget) == Status::Ambiguous);
	} else {
		CHECK(mode == "restore" || mode == "restart");
		auto changed = stream;
		changed.settings.output["audio_track"] = 2;
		journal.live = changed;
		CHECK(auth.restore(session, changed).status == Status::ReviewRequired);
		changed.settings.endpoint = "rtmps://b.rtmps.youtube.com:443/live2?backup=1";
		journal.live = changed;
		CHECK(auth.change(session, changed, Change::Approve) == Status::ReviewRequired);
		changed = stream;
		changed.ref = auth.manualKey(destination, "facebook");
		changed.settings.endpoint = "rtmps://rtmp-api.facebook.com:443/rtmp/";
		journal.live = changed;
		CHECK(auth.restore(session, changed).status == Status::Corrupt);
		journal.live = stream;
		const auto renewed = auth.restore(session, stream);
		CHECK(renewed.status == Status::Ready);
		store.cancel();
		CHECK(auth.readForAttempt(session, stream, renewed.ticket) == AuthorizationCoordinator::Attempt{Status::Stale});
	}
	return 0;
}
