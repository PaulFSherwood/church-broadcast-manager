// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. Synthetic secrets stay in the test process.
#include "authorization-coordinator.hpp"

#include <QFile>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
#include <QTemporaryDir>
#include <cstdio>
#include <functional>

using namespace cbm;
using Status = AuthorizationStatus;
using Change = AuthorizationCoordinator::Change;

// The fake vault outlives each coordinator, as a native service would outlive OBS.
class TestVault final : public CredentialStore
{
public:
	QHash<QUuid, Record> records;
	std::optional<CredentialError> failure;
	std::function<void()> onRead;
	int failWrite = 0;
	int failRead = 0;
	int reads = 0;
	bool lieAboutWrite = false;

private:
	StoredRead load(const CredentialRef &ref) override
	{
		++reads;
		if (failRead > 0 && --failRead == 0)
			return CredentialError::Unavailable;
		if (onRead)
			std::exchange(onRead, {})();
		if (failure)
			return *failure;
		if (!records.contains(ref.destinationId))
			return CredentialError::Missing;
		// Deliberately return wrong bindings to test the coordinator independently.
		return records.value(ref.destinationId);
	}

	CredentialWrite replace(const Record &value) override
	{
		if (failure)
			return failure;
		if (failWrite > 0 && --failWrite == 0)
			return CredentialError::Failed;
		if (!lieAboutWrite)
			records.insert(value.ref.destinationId, value);
		return {};
	}

	CredentialWrite erase(const CredentialRef &ref) override
	{
		if (failure)
			return failure;
		records.remove(ref.destinationId);
		return {};
	}
};

// Only the public snapshot is disk-backed. It has no API for receiving a key.
class TestJournal final : public AuthorizationJournal
{
public:
	explicit TestJournal(QString path) : directory(path), lock(path + "/writer.lock") {}
	int failCommit = 0;
	bool tryLock() override { return lock.tryLock(0); }
	void unlock() override { lock.unlock(); }

	QByteArray bytes(const StreamSnapshot &s) const
	{
		QFile file(path(s));
		if (!file.open(QIODevice::ReadOnly))
			return {};
		return file.readAll();
	}

	bool put(const StreamSnapshot &s)
	{
		QSaveFile file(path(s));
		const auto data = encode(s);
		return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
	}

	bool current(const StreamSnapshot &s) const override { return bytes(s) == encode(s); }

	bool commit(const StreamSnapshot &before, const StreamSnapshot &after) override
	{
		if (failCommit > 0 && --failCommit == 0)
			return false;
		return lock.isLocked() && current(before) && put(after);
	}

	StreamSnapshot reopen(const CredentialRef &ref) const
	{
		StreamSnapshot s{ref, {}, {}};
		const auto json = QJsonDocument::fromJson(bytes(s)).object();
		s.settings = {json["name"].toString(), json["endpoint"].toString(), json["output"].toObject()};
		s.revision = QUuid(json["revision"].toString());
		s.pending = json["pending"].toBool();
		return s;
	}

private:
	QString directory;
	QLockFile lock;
	QString path(const StreamSnapshot &s) const { return directory + "/" + s.ref.destinationId.toString() + ".json"; }

	static QByteArray encode(const StreamSnapshot &s)
	{
		return QJsonDocument(QJsonObject{{"profile", s.ref.profileId.toString()},
						 {"destination", s.ref.destinationId.toString()},
						 {"platform", s.ref.binding.platformId},
						 {"name", s.settings.name},
						 {"endpoint", s.settings.endpoint},
						 {"output", s.settings.output},
						 {"revision", s.revision.toString()},
						 {"pending", s.pending}})
		    .toJson(QJsonDocument::Compact);
	}
};

static int checks = 0, failures = 0;
static void check(bool passed, const char *label)
{
	++checks;
	if (!passed) {
		std::fprintf(stderr, "Failed: %s\n", label);
		++failures;
	}
}

int main()
{
	QTemporaryDir dir;
	if (!dir.isValid())
		return 1;
	const auto profile = QUuid::createUuid();
	const auto first = QUuid::createUuid(), second = QUuid::createUuid();
	const auto key = QByteArray("synthetic-") + QUuid::createUuid().toByteArray();
	const auto rotated = QByteArray("synthetic-") + QUuid::createUuid().toByteArray();
	const auto primary = QStringLiteral("rtmps://a.rtmps.youtube.com:443/live2");
	const auto backup = QStringLiteral("rtmps://b.rtmps.youtube.com:443/live2?backup=1");
	TestVault vault;
	QUuid previousTicket, previousSession;
	{
		TestJournal journal(dir.path());
		AuthorizationCoordinator setup(vault, journal);
		previousSession = setup.confirmProfile(dir.path(), profile);
		StreamSnapshot a{setup.manualKey(first, "youtube"), {"Morning", primary, {{"audio_track", 1}}}, {}};
		StreamSnapshot b{setup.manualKey(second, "youtube"), {"Evening", primary, {}}, {}};
		check(journal.put(a) && journal.put(b), "create public destinations");
		check(setup.restore(previousSession, a).status == Status::Missing && vault.reads == 0, "legacy stream needs a key");
		check(setup.change(previousSession, a, Change::ReplaceKey, " ") == Status::Corrupt, "blank key rejected");
		check(setup.change(previousSession, a, Change::ReplaceKey, key) == Status::Saved &&
			  setup.change(previousSession, b, Change::ReplaceKey, rotated) == Status::Saved,
		      "save two keys");
		check(setup.restore(previousSession, a).status == Status::Disabled, "saving never enables");
		check(setup.change(previousSession, a, Change::Approve) == Status::Saved, "explicit approval");
		previousTicket = setup.restore(previousSession, a).ticket;
		check(!previousTicket.isNull(), "fresh ticket after approval");
		check(!journal.bytes(a).contains(key) && !journal.bytes(b).contains(rotated) &&
			  !journal.bytes(a).contains(previousTicket.toByteArray()) && !journal.bytes(a).contains("approved"),
		      "no keys, session tickets or consent in public JSON");
		check(vault.read(a.ref) == CredentialRead{CredentialError::InvalidRequest} &&
			  vault.write(a.ref, rotated) == CredentialError::InvalidRequest &&
			  vault.remove(a.ref) == CredentialError::InvalidRequest,
		      "bytes-only API cannot bypass saved consent");
	}

	TestJournal disk(dir.path());
	AuthorizationCoordinator coordinator(vault, disk);
	const auto priorReads = vault.reads;
	check(coordinator.restore({}, {}).status == Status::Unconfirmed && vault.reads == priorReads, "passive startup");
	auto session = coordinator.confirmProfile(dir.path(), profile);
	auto a = disk.reopen(coordinator.manualKey(first, "youtube"));
	auto b = disk.reopen(coordinator.manualKey(second, "youtube"));
	auto restored = coordinator.restore(session, a);
	check(restored.status == Status::Ready && !restored.ticket.isNull() && restored.ticket != previousTicket &&
		  session != previousSession,
	      "restart restores unchanged approval with fresh ticket");
	check(coordinator.restore(session, b).status == Status::Disabled, "disabled stays disabled on restart");
	check(coordinator.readForAttempt(session, a, previousTicket) == AuthorizationCoordinator::Attempt{Status::Stale},
	      "prior session ticket cannot dispatch");
	check(coordinator.readForAttempt(session, a, restored.ticket) == AuthorizationCoordinator::Attempt{key},
	      "explicit attempt obtains original synthetic key");
	check(coordinator.restore(previousSession, a).status == Status::Stale, "old session cannot restore");

	for (auto pair : {std::pair{CredentialError::Locked, Status::Locked},
			  {CredentialError::Unavailable, Status::Unavailable},
			  {CredentialError::AccessDenied, Status::AccessDenied},
			  {CredentialError::Ambiguous, Status::Ambiguous},
			  {CredentialError::Corrupt, Status::Corrupt},
			  {CredentialError::Missing, Status::Missing},
			  {CredentialError::Failed, Status::Failed}}) {
		auto ticket = coordinator.restore(session, a).ticket;
		vault.failure = pair.first;
		check(coordinator.readForAttempt(session, a, ticket) == AuthorizationCoordinator::Attempt{pair.second},
		      "failed fresh read cannot use a cached key");
		vault.failure.reset();
		check(coordinator.readForAttempt(session, a, ticket) == AuthorizationCoordinator::Attempt{Status::Stale},
		      "failure invalidates ticket even after recovery");
		vault.failure = pair.first;
		auto denied = coordinator.restore(session, a);
		check(denied.ticket.isNull() && denied.status == pair.second, "restore exposes reason without permission");
		vault.failure.reset();
	}

	const auto original = vault.records[first];
	auto corrupt = [&](auto tamper) {
		tamper(vault.records[first]);
		check(coordinator.restore(session, a).status == Status::Corrupt, "wrong protected metadata or key");
		vault.records[first] = original;
	};
	corrupt([](auto &r) { r.ref.profileId = QUuid::createUuid(); });
	corrupt([](auto &r) { r.ref.destinationId = QUuid::createUuid(); });
	corrupt([](auto &r) { r.ref.configuration.clear(); });
	corrupt([](auto &r) { r.ref.binding.platformId = "facebook"; });
	corrupt([](auto &r) { r.ref.binding.accountId = "another"; });
	corrupt([](auto &r) { r.ref.binding.kind = CredentialKind::RefreshToken; });
	corrupt([](auto &r) { r.approval.reset(); });
	corrupt([](auto &r) { r.approval->version = 99; });
	corrupt([](auto &r) { r.secret.clear(); });
	corrupt([](auto &r) { r.secret.append('\0'); });

	auto edited = a;
	edited.settings.name = "Renamed";
	check(disk.put(edited) && coordinator.restore(session, edited).status == Status::ReviewRequired, "rename requires consent");
	edited = a;
	edited.settings.output["audio_track"] = 2;
	check(disk.put(edited) && coordinator.restore(session, edited).status == Status::ReviewRequired, "encoder change");
	edited.settings.output["nested"] = QJsonObject{{"stream_key", "invalid"}};
	const auto readsBeforeInvalid = vault.reads;
	check(coordinator.restore(session, edited).ticket.isNull() && vault.reads == readsBeforeInvalid,
	      "invalid fields cannot reach the vault");
	edited = a;
	edited.settings.endpoint = "rtmps://unapproved.example/stream";
	check(disk.put(edited) && coordinator.restore(session, edited).ticket.isNull(), "unapproved endpoint");
	edited.settings.endpoint = backup;
	check(disk.put(edited) && coordinator.change(session, edited, Change::Approve) == Status::ReviewRequired,
	      "even approved backup requires a new key");
	check(disk.put(a), "restore unchanged public snapshot");
	auto mutableCopy = a;
	vault.onRead = [&] {
		mutableCopy.settings.name = "Different";
		check(disk.put(mutableCopy), "simulate an edit during approval");
	};
	check(coordinator.change(session, mutableCopy, Change::Approve) == Status::Stale &&
		  vault.records[first].approval->revision == a.revision && disk.put(a),
	      "approval cannot migrate to a new draft during a lookup");
	vault.onRead = [&] { check(disk.put(edited), "simulate a concurrent public edit"); };
	check(coordinator.restore(session, a).status == Status::Stale && disk.put(a), "restore rechecks disk after lookup");
	vault.onRead = [&] { coordinator.leaveProfile(); };
	check(coordinator.restore(session, a).ticket.isNull(), "late restore discarded after profile transition");
	session = coordinator.confirmProfile(dir.path(), QUuid::createUuid());
	check(coordinator.restore(session, a).ticket.isNull(), "different profile cannot inherit approval");
	session = coordinator.confirmProfile(dir.path() + "/copy", profile);
	check(coordinator.restore(session, a).ticket.isNull(), "copied location cannot inherit approval");
	session = coordinator.confirmProfile(dir.path(), profile);
	auto ticket = coordinator.restore(session, a).ticket;
	vault.onRead = [&] { coordinator.leaveProfile(); };
	check(coordinator.readForAttempt(session, a, ticket) == AuthorizationCoordinator::Attempt{Status::Stale},
	      "transition during dispatch read");
	session = coordinator.confirmProfile(dir.path(), profile);

	const auto old = a;
	ticket = coordinator.restore(session, a).ticket;
	check(coordinator.change(session, a, Change::ReplaceKey, rotated) == Status::Saved &&
		  coordinator.restore(session, a).status == Status::Disabled,
	      "rotation requires new approval");
	check(coordinator.change(session, a, Change::Reject, {}, ticket) == Status::Stale, "stale rejection ignored");
	check(disk.put(old) && coordinator.restore(session, old).ticket.isNull() && disk.put(a),
	      "old JSON cannot restore approval");
	check(coordinator.change(session, a, Change::Approve) == Status::Saved, "approve replacement");
	ticket = coordinator.restore(session, a).ticket;
	check(coordinator.readForAttempt(session, a, ticket) == AuthorizationCoordinator::Attempt{rotated}, "use only new key");
	check(coordinator.change(session, a, Change::Reject, {}, ticket) == Status::Saved, "record confirmed rejection");
	check(coordinator.restore(session, a).status == Status::Rejected &&
		  coordinator.change(session, a, Change::Approve) == Status::Rejected,
	      "reject survives retries until replacement");
	check(coordinator.change(session, a, Change::ReplaceKey, key) == Status::Saved &&
		  coordinator.change(session, a, Change::Approve) == Status::Saved,
	      "replace rejected key and reapprove");

	ticket = coordinator.restore(session, a).ticket;
	vault.failure = CredentialError::Locked;
	check(coordinator.change(session, a, Change::Disable) == Status::Locked && a.pending,
	      "locked disable leaves durable warning");
	vault.failure.reset();
	AuthorizationCoordinator reboot(vault, disk);
	auto after = reboot.confirmProfile(dir.path(), profile);
	a = disk.reopen(reboot.manualKey(first, "youtube"));
	check(reboot.restore(after, a).status == Status::Pending, "restart with incomplete revocation blocks use");
	check(reboot.change(after, a, Change::Disable) == Status::Saved && reboot.restore(after, a).status == Status::Disabled &&
		  vault.records[first].secret == key,
	      "disable retains saved key");
	check(reboot.change(after, a, Change::Approve) == Status::Saved, "approval after disable");
	check(reboot.readForAttempt(after, a, ticket) == AuthorizationCoordinator::Attempt{Status::Stale}, "stale after re-enable");

	TestJournal competing(dir.path());
	check(competing.tryLock() && reboot.change(after, a, Change::Disable) == Status::Failed &&
		  reboot.restore(after, a).ticket.isNull(),
	      "writer contention blocks access");
	competing.unlock();
	check(reboot.change(after, a, Change::Disable) == Status::Saved, "retry pending disable");
	check(reboot.change(after, a, Change::Approve) == Status::Saved, "prepare interrupted rotation");
	vault.failWrite = 1;
	check(reboot.change(after, a, Change::ReplaceKey, rotated) == Status::Failed &&
		  reboot.restore(after, a).status == Status::Pending && vault.records[first].secret == key,
	      "failed first protected write cannot silently reactivate old key");
	check(reboot.change(after, a, Change::Disable) == Status::Saved, "reconcile pending change");
	vault.failRead = 3; // Read existing, verify pending, then fail to verify the final approval.
	check(reboot.change(after, a, Change::Approve) == Status::Unavailable &&
		  vault.records[first].approval->state == SavedAuthorization::Approved,
	      "availability lost during final verification");
	{
		AuthorizationCoordinator restart(vault, disk);
		auto confirmed = restart.confirmProfile(dir.path(), profile);
		auto reopened = disk.reopen(restart.manualKey(first, "youtube"));
		check(restart.restore(confirmed, reopened).status == Status::Pending &&
			  restart.change(confirmed, reopened, Change::Approve) == Status::Pending,
		      "unverified final approval remains blocked after restart");
	}
	check(reboot.change(after, a, Change::Disable) == Status::Saved, "reconcile uncertain approval");
	disk.failCommit = 2;
	check(reboot.change(after, a, Change::Approve) == Status::Failed && reboot.restore(after, a).status == Status::Pending,
	      "failed final journal commit leaves marker");
	check(reboot.change(after, a, Change::Disable) == Status::Saved, "recover from final journal failure");
	vault.lieAboutWrite = true;
	check(reboot.change(after, a, Change::Approve) == Status::Corrupt, "verify protected writes");
	vault.lieAboutWrite = false;
	disk.failCommit = 1;
	check(reboot.change(after, a, Change::Approve) == Status::Failed && reboot.restore(after, a).status == Status::Pending,
	      "interruption after protected pending write");
	check(reboot.change(after, a, Change::ReplaceKey, key) == Status::Saved, "explicit recovery");
	vault.failWrite = 2;
	check(reboot.change(after, a, Change::Approve) == Status::Failed && reboot.restore(after, a).status == Status::Pending,
	      "interruption after public revision write");
	check(reboot.change(after, a, Change::Forget) == Status::Saved && reboot.restore(after, a).status == Status::Missing &&
		  !vault.records.contains(first),
	      "forget removes protected value");
	check(disk.put(old) && reboot.restore(after, old).status == Status::Missing, "replayed deleted destination");
	check(reboot.restore(after, b).status == Status::Disabled && vault.records[second].secret == rotated,
	      "independent destination unchanged");
	check(!disk.bytes(a).contains("synthetic-") && !disk.bytes(b).contains("synthetic-"),
	      "no synthetic markers after rotation and recovery");
	std::printf("%d authorization checks, %d failures\n", checks, failures);
	return failures != 0;
}
