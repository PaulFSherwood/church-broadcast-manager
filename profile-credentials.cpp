// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-20. Public profile journal and native credential storage.
#include "profile-credentials.hpp"
#include "destination-policy.hpp"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QScopeGuard>

namespace cbm {

using Status = AuthorizationStatus;
using Change = AuthorizationCoordinator::Change;

static QString message(Status status)
{
	switch (status) {
	case Status::Ready:
	case Status::Disabled: return {};
	case Status::Missing: return "Missing stream key. Edit this stream to enter one.";
#ifdef CBM_WITH_KEYCHAIN
	case Status::Locked: return "Keychain requires interaction. Unlock your Mac and reopen CBM settings.";
	case Status::Unavailable: return "Keychain unavailable. Check your macOS login and reopen CBM settings.";
	case Status::AccessDenied: return "Keychain access denied. Check the signed OBS application and its permissions.";
#else
	case Status::Locked: return "Keyring locked. Unlock it and reopen CBM settings.";
	case Status::Unavailable: return "Keyring unavailable. Restore Secret Service and reopen CBM settings.";
	case Status::AccessDenied: return "Keyring access denied. Check permissions and reopen CBM settings.";
#endif
	case Status::Rejected: return "Key rejected. Replace the key and authorize again.";
	case Status::Pending: return "Incomplete credential change. Review and replace the key.";
	case Status::ReviewRequired: return "Settings changed. Review and authorize again or replace the key.";
	case Status::Ambiguous: return "Multiple credential matches. Resolve the conflict before use.";
	case Status::Corrupt: return "Invalid credential record. Check secure storage.";
	default: return "Credential verification failed. Reopen CBM settings.";
	}
}

ProfileCredentials::ProfileCredentials(QString file, ProfileChoice selected)
	: choice(std::move(selected)), path(std::move(file))
{
}

void ProfileCredentials::cancel()
{
	cancelled = true;
	store.cancel();
}

StreamSnapshot ProfileCredentials::snapshot(obs_data_t *row) const
{
	OBSDataAutoRelease copy = obs_data_create();
	obs_data_apply(copy, row);
	for (auto field : {"key", "stream_key", "enabled", "cbm_binding", "cbm_activation", "cbm_available",
			   "cbm_warning", "cbm_draft", "expanded", "cbm_revision", "cbm_pending", "cbm_platform"})
		obs_data_erase(copy, field);
	const auto json = obs_data_get_json(copy);
	if (!json)
		return {};
	const auto settings = QJsonDocument::fromJson(json).object();
	const QUuid id(settings.value("cbm_id").toString());
	return {coordinator.manualKey(id, destinationPlatform(row)),
		{settings.value("name").toString(), QString::fromUtf8(server(row)), settings},
		QUuid(QString::fromUtf8(obs_data_get_string(row, "cbm_revision"))), obs_data_get_bool(row, "cbm_pending")};
}

static OBSDataAutoRelease findRow(obs_data_t *profile, const QUuid &id)
{
	OBSDataArrayAutoRelease rows = obs_data_get_array(profile, "outputs");
	for (size_t i = 0; i < obs_data_array_count(rows); ++i) {
		OBSDataAutoRelease row = obs_data_array_item(rows, i);
		if (QUuid(QString::fromUtf8(obs_data_get_string(row, "cbm_id"))) == id)
			return row;
	}
	return {};
}

bool ProfileCredentials::current(const StreamSnapshot &expected) const
{
	QByteArray bytes;
	if (cancelled || !loadConfig(path, &bytes) || bytes != choice.snapshot)
		return false;
	auto row = findRow(working, expected.ref.destinationId);
	return row && snapshot(row) == expected;
}

bool ProfileCredentials::publish()
{
	return writer && !cancelled && commitProfile(path, choice, working);
}

bool ProfileCredentials::commit(const StreamSnapshot &expected, const StreamSnapshot &replacement)
{
	if (!current(expected))
		return false;
	auto row = findRow(working, expected.ref.destinationId);
	if (replacement.revision.isNull())
		obs_data_erase(row, "cbm_revision");
	else
		obs_data_set_string(row, "cbm_revision", replacement.revision.toByteArray().constData());
	obs_data_set_bool(row, "cbm_pending", replacement.pending);
	return publish();
}

bool ProfileCredentials::refresh(obs_data_t *profile)
{
	warning.clear();
	previous.clear();
	tickets.clear();
	const auto directory = QFileInfo(path).dir();
	if (session.isNull()) {
		if (!QDir().mkpath(directory.absolutePath()))
			return false;
		session = coordinator.confirmProfile(directory.canonicalPath(), QUuid::fromString(choice.id));
	}
	if (session.isNull() || cancelled)
		return false;
	// The journal keeps an independent, public copy. Neither the UI nor profile
	// transition callbacks may mutate it while the worker is checking the vault.
	OBSDataAutoRelease clean = obs_data_create();
	obs_data_apply(clean, profile);
	clearAuthorizations(clean);
	revokeProfile(clean);
	working = clean.Get();
	revokeProfile(profile);
	OBSDataArrayAutoRelease rows = obs_data_get_array(profile, "outputs");
	for (size_t i = 0; i < obs_data_array_count(rows); ++i) {
		OBSDataAutoRelease row = obs_data_array_item(rows, i);
		const auto live = snapshot(row);
		const auto id = live.ref.destinationId;
		if (id.isNull() || previous.contains(id) || cancelled)
			return false;
		previous.insert(id, live);
		auto result = coordinator.restore(session, live);
		if (result.status == Status::Ready || result.status == Status::Disabled || result.status == Status::ReviewRequired)
			obs_data_set_bool(row, "cbm_available", true);
		if (result.status == Status::Ready) {
			if (!setEnabled(row, true))
				return false;
			tickets.insert(id, result.ticket);
		}
		const auto reason = message(result.status);
		if (!reason.isEmpty())
			obs_data_set_string(row, "cbm_warning", reason.toUtf8().constData());
	}
	return !cancelled;
}

bool ProfileCredentials::update(StreamSnapshot &live, Change action, const QByteArray &key)
{
	const auto status = coordinator.change(session, live, action, key);
	if (status == Status::Saved)
		return true;
	warning = message(status) + " Changes may be incomplete. Check saved settings before continuing.";
	return false;
}

bool ProfileCredentials::save(obs_data_t *draft, const QHash<QByteArray, QByteArray> &keys)
{
	QLockFile lock(path + ".lock");
	lock.setStaleLockTime(0);
	if (cancelled || !lock.tryLock(0))
		return false;
	writer = true;
	const auto release = qScopeGuard([this] { writer = false; });

	Rows next;
	QHash<QUuid, QByteArray> replacements;
	QSet<QUuid> enable, disable;
	OBSDataArrayAutoRelease rows = obs_data_get_array(draft, "outputs");
	for (size_t i = 0; i < obs_data_array_count(rows); ++i) {
		OBSDataAutoRelease row = obs_data_array_item(rows, i);
		auto live = snapshot(row);
		const auto id = live.ref.destinationId;
		if (id.isNull() || next.contains(id))
			return false;
		const auto old = previous.value(id);
		const QByteArray token = obs_data_get_string(row, "cbm_draft");
		const bool approved = !ticketFor(row).activation.isEmpty();
		if (!token.isEmpty()) {
			if (keys.value(token).isEmpty())
				return false;
			replacements.insert(id, keys.value(token));
		} else if (!old.revision.isNull() && !(old.settings == live.settings)) {
			if (old.settings.endpoint != live.settings.endpoint)
				return false; // A different server always needs a new key.
			disable.insert(id);
		}
		if (tickets.contains(id) && !approved)
			disable.insert(id);
		if (approved && (!tickets.contains(id) || replacements.contains(id) || disable.contains(id)))
			enable.insert(id);
		// Persist all deny markers in the first atomic public write, including
		// changes to later rows if a multi-stream save is interrupted.
		if (replacements.contains(id) || disable.contains(id)) {
			live.pending = true;
			obs_data_set_bool(row, "cbm_pending", true);
		}
		next.insert(id, live);
	}

	// Forget against the old binding while its public record still exists.
	for (auto old : std::as_const(previous)) {
		const auto id = old.ref.destinationId;
		if ((!next.contains(id) || !(old.ref == next.value(id).ref)) && (!old.revision.isNull() || old.pending))
			if (!update(old, Change::Forget))
				return false;
	}

	revokeProfile(draft);
	working = draft;
	if (!publish())
		return false;
	for (auto live : std::as_const(next)) {
		const auto id = live.ref.destinationId;
		if (replacements.contains(id)) {
			if (!update(live, Change::ReplaceKey, replacements.value(id)))
				return false;
		} else if (disable.contains(id) && !update(live, Change::Disable)) {
			return false;
		}
		if (enable.contains(id) && !update(live, Change::Approve))
			return false;
	}
	return refresh(draft);
}

QByteArray ProfileCredentials::read(obs_data_t *row)
{
	const auto live = snapshot(row);
	const auto id = live.ref.destinationId;
	auto value = coordinator.readForAttempt(session, live, tickets.value(id));
	if (auto key = std::get_if<QByteArray>(&value))
		return std::move(*key);
	warning = message(std::get<Status>(value));
	tickets.remove(id);
	return {};
}

} // namespace cbm
