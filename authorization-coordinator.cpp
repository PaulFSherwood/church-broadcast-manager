// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. No output, provider or native vault dependencies.
#include "authorization-coordinator.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QScopeGuard>

namespace cbm
{

using Status = AuthorizationStatus;

static Status failure(CredentialError error)
{
	switch (error) {
	case CredentialError::Missing: return Status::Missing;
	case CredentialError::Locked: return Status::Locked;
	case CredentialError::Unavailable: return Status::Unavailable;
	case CredentialError::AccessDenied: return Status::AccessDenied;
	case CredentialError::Ambiguous: return Status::Ambiguous;
	case CredentialError::Stale: return Status::Stale;
	case CredentialError::Corrupt:
	case CredentialError::InvalidRequest: return Status::Corrupt;
	case CredentialError::Failed: return Status::Failed;
	}
	return Status::Failed;
}

static bool publicSettings(const QJsonValue &value)
{
	if (value.isArray()) {
		for (const auto &item : value.toArray())
			if (!publicSettings(item))
				return false;
	} else if (value.isObject()) {
		const auto object = value.toObject();
		for (auto it = object.begin(); it != object.end(); ++it) {
			const auto key = it.key().toLower();
			if (key == "key" || key == "stream_key" || key == "password" || key == "token" || key == "cbm_binding" ||
			    key == "cbm_activation" || key == "enabled" || !publicSettings(it.value()))
				return false;
		}
	}
	return true;
}

QUuid AuthorizationCoordinator::confirmProfile(const QString &canonicalDirectory, const QUuid &profileId)
{
	leaveProfile();
	if (profileId.isNull() || !QDir::isAbsolutePath(canonicalDirectory) || canonicalDirectory.contains(QChar::Null) ||
	    QDir::cleanPath(canonicalDirectory) != canonicalDirectory)
		return {};
	configuration = QCryptographicHash::hash(canonicalDirectory.toUtf8(), QCryptographicHash::Sha256);
	profile = profileId;
	sessionId = QUuid::createUuid();
	return sessionId;
}

void AuthorizationCoordinator::leaveProfile()
{
	grants.clear();
	sessionId = {};
	profile = {};
	configuration.clear();
}

CredentialRef AuthorizationCoordinator::manualKey(const QUuid &destination, const QString &platform) const
{
	if (sessionId.isNull() || destination.isNull())
		return {};
	return {profile,
		destination,
		{CredentialKind::StreamKey, platform, "local-stream:" + destination.toString(QUuid::WithoutBraces)},
		configuration};
}

bool AuthorizationCoordinator::valid(const QUuid &session, const StreamSnapshot &live) const
{
	const auto &ref = live.ref;
	return !session.isNull() && session == sessionId && CredentialStore::valid(ref) &&
	       ref == manualKey(ref.destinationId, ref.binding.platformId) && !live.settings.name.trimmed().isEmpty() &&
	       !live.settings.name.contains(QChar::Null) && publicSettings(live.settings.output) &&
	       allowsStreaming({ref.binding.platformId, true}, live.settings.endpoint);
}

bool AuthorizationCoordinator::active(const StreamSnapshot &live, const QUuid &ticket) const
{
	const auto it = grants.constFind(live.ref.destinationId);
	return !ticket.isNull() && it != grants.cend() && it->ticket == ticket && it->snapshot == live;
}

AuthorizationCoordinator::Checked AuthorizationCoordinator::fetch(const CredentialRef &ref)
{
	auto value = store.load(ref);
	if (auto error = std::get_if<CredentialError>(&value))
		return failure(*error);
	auto &record = std::get<Record>(value);
	if (!(record.ref == ref) || !record.approval || record.approval->version != 1 || record.approval->revision.isNull() ||
	    record.secret.trimmed().isEmpty() || record.secret.contains('\0') ||
	    record.approval->state < SavedAuthorization::Pending || record.approval->state > SavedAuthorization::Rejected)
		return Status::Corrupt;
	return std::move(record);
}

AuthorizationCoordinator::Checked AuthorizationCoordinator::authorized(const QUuid &session, const StreamSnapshot &live)
{
	if (sessionId.isNull())
		return Status::Unconfirmed;
	if (!valid(session, live) || !journal.current(live))
		return Status::Stale;
	if (live.pending || blocked.contains(live.ref.destinationId))
		return Status::Pending;
	if (live.revision.isNull())
		return Status::Missing;
	// Vault calls may yield to a profile transition or a settings edit.
	const auto request = live;
	auto result = fetch(request.ref);
	if (!(request == live) || !valid(session, live) || !journal.current(live))
		return Status::Stale;
	if (auto error = std::get_if<Status>(&result))
		return *error;
	const auto &approval = *std::get<Record>(result).approval;
	if (approval.state == SavedAuthorization::Pending)
		return Status::Pending;
	if (approval.revision != live.revision || !(approval.reviewed == live.settings))
		return Status::ReviewRequired;
	if (approval.state == SavedAuthorization::Rejected)
		return Status::Rejected;
	if (approval.state != SavedAuthorization::Approved)
		return Status::Disabled;
	return result;
}

AuthorizationResult AuthorizationCoordinator::restore(const QUuid &session, const StreamSnapshot &live)
{
	if (session != sessionId)
		return {sessionId.isNull() ? Status::Unconfirmed : Status::Stale};
	const auto id = live.ref.destinationId;
	grants.remove(id);
	auto result = authorized(session, live);
	if (auto error = std::get_if<Status>(&result))
		return {*error};
	const auto ticket = QUuid::createUuid();
	grants.insert(id, {live, ticket});
	return {Status::Ready, ticket};
}

AuthorizationCoordinator::Attempt AuthorizationCoordinator::readForAttempt(const QUuid &session, const StreamSnapshot &live,
									   const QUuid &ticket)
{
	if (session != sessionId || !active(live, ticket))
		return Status::Stale;
	auto result = authorized(session, live);
	if (auto error = std::get_if<Status>(&result)) {
		if (active(live, ticket))
			grants.remove(live.ref.destinationId);
		return *error;
	}
	if (!active(live, ticket))
		return Status::Stale;
	return std::move(std::get<Record>(result).secret);
}

AuthorizationStatus AuthorizationCoordinator::change(const QUuid &session, StreamSnapshot &target, Change action,
						     const QByteArray &replacement, const QUuid &attempt)
{
	auto live = target;
	if (!valid(session, live) || !journal.current(live))
		return Status::Stale;
	if (action < Change::ReplaceKey || action > Change::Forget)
		return Status::Corrupt;
	if (action == Change::Reject && !active(live, attempt))
		return Status::Stale;
	if (action == Change::ReplaceKey && (replacement.trimmed().isEmpty() || replacement.contains('\0')))
		return Status::Corrupt;
	if (action == Change::Approve && (live.pending || blocked.contains(live.ref.destinationId)))
		return Status::Pending;

	const auto id = live.ref.destinationId;
	grants.remove(id);
	if (!journal.tryLock()) {
		if (action != Change::Approve)
			blocked.insert(id);
		return Status::Failed;
	}
	const auto unlock = qScopeGuard([this] { journal.unlock(); });
	auto current = [&] { return target == live && valid(session, live) && journal.current(live); };
	auto publish = [&](QUuid revision, bool pending) {
		StreamSnapshot next{live.ref, live.settings, revision, pending};
		if (!current() || !journal.commit(live, next) || !(target == live) || session != sessionId)
			return false;
		live = next;
		target = next;
		return true;
	};

	// Record a deny-only marker even if the vault cannot be reached to revoke its old approval.
	if (action != Change::Approve && !live.pending && !publish(live.revision, true)) {
		blocked.insert(id);
		return Status::Failed;
	}
	if (!current())
		return Status::Stale;
	auto existing = fetch(live.ref);
	if (!current())
		return Status::Stale;
	auto old = std::get_if<Record>(&existing);
	if (!old) {
		auto error = std::get<Status>(existing);
		if (error != Status::Missing || (action != Change::ReplaceKey && action != Change::Forget))
			return error;
	}
	if (action == Change::Forget) {
		if (old) {
			if (auto error = store.erase(live.ref))
				return failure(*error);
			auto check = fetch(live.ref);
			if (!std::holds_alternative<Status>(check) || std::get<Status>(check) != Status::Missing)
				return Status::Failed;
		}
		if (!publish({}, false))
			return Status::Failed;
		blocked.remove(id);
		return Status::Saved;
	}

	SavedAuthorization state = SavedAuthorization::Disabled;
	if (action != Change::ReplaceKey) {
		const auto &prior = *old->approval;
		if (prior.revision != live.revision || prior.reviewed.endpoint != live.settings.endpoint)
			return Status::ReviewRequired;
		if (prior.state == SavedAuthorization::Pending)
			return Status::Pending;
		if (prior.state == SavedAuthorization::Rejected)
			return Status::Rejected;
		if (action == Change::Approve)
			state = SavedAuthorization::Approved;
		if (action == Change::Reject)
			state = SavedAuthorization::Rejected;
	}

	Record next{live.ref, old && action != Change::ReplaceKey ? old->secret : replacement,
		    StreamApproval{QUuid::createUuid(), live.settings}};
	auto writeVerified = [&]() -> std::optional<Status> {
		if (!current())
			return Status::Stale;
		if (auto error = store.replace(next))
			return failure(*error);
		auto check = fetch(live.ref);
		if (auto error = std::get_if<Status>(&check))
			return *error;
		const auto &saved = std::get<Record>(check);
		if (saved.secret != next.secret || saved.approval->revision != next.approval->revision ||
		    saved.approval->state != next.approval->state || !(saved.approval->reviewed == live.settings))
			return Status::Corrupt;
		return {};
	};

	// A crash between writes leaves a pending record or a mismatched revision, never a usable partial save.
	if (auto error = writeVerified())
		return *error;
	// Keep the deny marker until the final protected state has also been read back.
	if (!publish(next.approval->revision, true))
		return Status::Failed;
	next.approval->state = state;
	if (auto error = writeVerified())
		return *error;
	if (!publish(next.approval->revision, false))
		return Status::Failed;
	blocked.remove(id);
	return Status::Saved;
}

} // namespace cbm
