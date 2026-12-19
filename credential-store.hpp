// SPDX-License-Identifier: GPL-2.0-only
// Modified by Church Broadcast Manager on 2026-12-19. Bind saved approval to a protected stream record.
#pragma once

#include "https-policy.hpp"

#include <QByteArray>
#include <QJsonObject>
#include <QUuid>
#include <optional>
#include <utility>
#include <variant>

namespace cbm {

// IDs are opaque and stable across renames. Never use display names, URLs or
// credentials as lookup attributes. Each store owns its plugin namespace.
struct CredentialRef {
	QUuid profileId;
	QUuid destinationId;
	CredentialBinding binding;
	// Opaque scope derived from the confirmed configuration location. Empty for the original bytes-only API.
	QByteArray configuration{};

	bool operator==(const CredentialRef &other) const
	{
		return configuration == other.configuration && profileId == other.profileId && destinationId == other.destinationId &&
		       binding.platformId == other.binding.platformId && binding.accountId == other.binding.accountId &&
		       binding.kind == other.binding.kind;
	}
};

enum class CredentialError { InvalidRequest, Missing, Locked, Unavailable, AccessDenied, Corrupt, Failed, Ambiguous, Stale };
using CredentialRead = std::variant<CredentialError, QByteArray>;
using CredentialWrite = std::optional<CredentialError>; // Empty on success.

// Public destination settings only. Never put a key, permission or session ticket in this object.
struct ReviewedStream {
	QString name;
	QString endpoint;
	QJsonObject output;

	bool operator==(const ReviewedStream &other) const
	{
		return name == other.name && endpoint == other.endpoint && output == other.output;
	}
};

enum class SavedAuthorization { Pending, Disabled, Approved, Rejected };

struct StreamApproval {
	QUuid revision;
	ReviewedStream reviewed;
	SavedAuthorization state = SavedAuthorization::Pending;
	int version = 1;
};

// Call off the OBS UI thread. Never log secret bytes, cache a previous read
// on failure, or fall back to configuration files. Storage grants no consent.
class CredentialStore {
public:
	virtual ~CredentialStore() = default;

	[[nodiscard]] CredentialRead read(const CredentialRef &ref)
	{
		if (!valid(ref) || !ref.configuration.isEmpty())
			return CredentialError::InvalidRequest;
		auto result = load(ref);
		if (auto *record = std::get_if<Record>(&result)) {
			if (record->approval || !(record->ref == ref) || record->secret.trimmed().isEmpty())
				return CredentialError::Corrupt;
			return std::move(record->secret);
		}
		return std::get<CredentialError>(result);
	}

	[[nodiscard]] CredentialWrite write(const CredentialRef &ref, const QByteArray &secret)
	{
		if (!valid(ref) || !ref.configuration.isEmpty() || secret.trimmed().isEmpty())
			return CredentialError::InvalidRequest;
		return replace({ref, secret});
	}

	[[nodiscard]] CredentialWrite remove(const CredentialRef &ref)
	{
		if (!valid(ref) || !ref.configuration.isEmpty())
			return CredentialError::InvalidRequest;
		return erase(ref);
	}

protected:
	// Return the binding stored with the protected secret, never a copy of
	// the caller's requested binding. Keep scoped items separate from bytes-only items.
	// Both native adapters must reject multiple matches and replace only the exact slot.
	struct Record {
		CredentialRef ref;
		QByteArray secret;
		std::optional<StreamApproval> approval{};
	};
	using StoredRead = std::variant<CredentialError, Record>;

private:
	friend class AuthorizationCoordinator;
	static bool valid(const CredentialRef &ref)
	{
		const auto &binding = ref.binding;
		return !ref.profileId.isNull() && !ref.destinationId.isNull() && !binding.platformId.trimmed().isEmpty() &&
		       !binding.accountId.trimmed().isEmpty() &&
		       (binding.kind == CredentialKind::StreamKey || binding.kind == CredentialKind::RefreshToken);
	}

	virtual StoredRead load(const CredentialRef &ref) = 0;
	virtual CredentialWrite replace(const Record &record) = 0;
	virtual CredentialWrite erase(const CredentialRef &ref) = 0;
};

} // namespace cbm
