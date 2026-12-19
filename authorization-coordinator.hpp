// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. Shared policy for native stream credentials.
#pragma once

#include "credential-store.hpp"
#include <QHash>
#include <QSet>

namespace cbm
{

// The public side of a save. A pending marker can deny access but can never authorize it.
struct StreamSnapshot {
	CredentialRef ref;
	ReviewedStream settings;
	QUuid revision;
	bool pending = false;

	bool operator==(const StreamSnapshot &other) const
	{
		return ref == other.ref && settings == other.settings && revision == other.revision && pending == other.pending;
	}
};

// The future configuration adapter must serialize writers across processes, compare against
// the live, unambiguous profile and save atomically. No protected data crosses this boundary.
class AuthorizationJournal
{
public:
	virtual ~AuthorizationJournal() = default;
	virtual bool tryLock() = 0;
	virtual void unlock() = 0;
	virtual bool current(const StreamSnapshot &snapshot) const = 0;
	virtual bool commit(const StreamSnapshot &expected, const StreamSnapshot &replacement) = 0;
};

enum class AuthorizationStatus {
	Unconfirmed,
	Stale,
	Missing,
	Locked,
	Unavailable,
	AccessDenied,
	Ambiguous,
	Corrupt,
	Failed,
	Pending,
	Disabled,
	ReviewRequired,
	Rejected,
	Saved,
	Ready
};

struct AuthorizationResult {
	AuthorizationStatus status;
	QUuid ticket{}; // Ephemeral. Never put this in the public snapshot.
};

// Call on one serialized worker. Capture the session when queuing work, invalidate it
// on transitions and recheck it at the UI boundary before acting on a completion.
class AuthorizationCoordinator
{
public:
	AuthorizationCoordinator(CredentialStore &store, AuthorizationJournal &journal) : store(store), journal(journal) {}
	AuthorizationCoordinator(const AuthorizationCoordinator &) = delete;
	AuthorizationCoordinator &operator=(const AuthorizationCoordinator &) = delete;

	// Invoke only after explicit profile confirmation. No name-based lookup.
	[[nodiscard]] QUuid confirmProfile(const QString &canonicalDirectory, const QUuid &profileId);
	void leaveProfile();
	[[nodiscard]] CredentialRef manualKey(const QUuid &destination, const QString &platform) const;
	[[nodiscard]] AuthorizationResult restore(const QUuid &session, const StreamSnapshot &live);
	using Attempt = std::variant<AuthorizationStatus, QByteArray>;
	[[nodiscard]] Attempt readForAttempt(const QUuid &session, const StreamSnapshot &live, const QUuid &ticket);

	enum class Change { ReplaceKey, Approve, Disable, Reject, Forget };
	// ReplaceKey always saves disabled. Reject requires the ticket of the failed attempt.
	// On return, live reflects the last public write, including an interrupted save.
	[[nodiscard]] AuthorizationStatus change(const QUuid &session, StreamSnapshot &live, Change action,
						 const QByteArray &replacement = {}, const QUuid &attempt = {});

private:
	using Record = CredentialStore::Record;
	using Checked = std::variant<AuthorizationStatus, Record>;
	struct Grant {
		StreamSnapshot snapshot;
		QUuid ticket;
	};
	[[nodiscard]] bool valid(const QUuid &session, const StreamSnapshot &live) const;
	[[nodiscard]] bool active(const StreamSnapshot &live, const QUuid &ticket) const;
	[[nodiscard]] Checked fetch(const CredentialRef &ref);
	[[nodiscard]] Checked authorized(const QUuid &session, const StreamSnapshot &live);

	CredentialStore &store;
	AuthorizationJournal &journal;
	QUuid sessionId, profile;
	QByteArray configuration;
	QHash<QUuid, Grant> grants;
	QSet<QUuid> blocked;
};

} // namespace cbm
