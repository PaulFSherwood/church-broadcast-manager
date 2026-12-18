// SPDX-License-Identifier: GPL-2.0-only
#include "credential-store.hpp"

#include <algorithm>
#include <cstdio>
#include <vector>

using namespace cbm;

namespace {

// Synthetic records only. This test double is never linked into the plugin.
class SyntheticStore final : public CredentialStore {
public:
	std::optional<CredentialError> failure;
	bool wrongBinding = false;
	bool emptyRecord = false;
	int calls = 0;

private:
	std::vector<Record> records;

	auto find(const CredentialRef &ref)
	{
		return std::find_if(records.begin(), records.end(), [&](const Record &record) { return record.ref == ref; });
	}

	StoredRead load(const CredentialRef &ref) override
	{
		++calls;
		if (failure)
			return *failure;
		auto it = find(ref);
		if (it == records.end())
			return CredentialError::Missing;
		auto result = *it;
		if (wrongBinding)
			result.ref.binding.accountId = "wrong";
		if (emptyRecord)
			result.secret.clear();
		return result;
	}

	CredentialWrite replace(const Record &record) override
	{
		++calls;
		if (failure)
			return failure;
		auto it = find(record.ref);
		if (it == records.end())
			records.push_back(record);
		else
			*it = record;
		return {};
	}

	CredentialWrite erase(const CredentialRef &ref) override
	{
		++calls;
		if (failure)
			return failure;
		auto it = find(ref);
		if (it == records.end())
			return CredentialError::Missing;
		records.erase(it);
		return {};
	}
};

} // namespace

int main()
{
	int total = 0, failed = 0;
	auto check = [&](bool passed, const char *label) {
		++total;
		if (!passed) {
			++failed;
			std::fprintf(stderr, "Failed: %s\n", label);
		}
	};
	SyntheticStore store;
	const CredentialRef ref{QUuid::createUuid(), QUuid::createUuid(), {CredentialKind::StreamKey, "example", "one"}};
	const QByteArray initial("synthetic-first");
	const QByteArray rotated("synthetic-replacement");
	const QByteArray independent("synthetic-independent");
	const CredentialRead missing = CredentialError::Missing;
	const auto invalid = CredentialError::InvalidRequest;
	auto reject = [&](const CredentialRef &bad) {
		check(store.read(bad) == CredentialRead{invalid} && store.write(bad, initial) == invalid &&
			      store.remove(bad) == invalid, "invalid reference rejected");
	};
	auto profile = ref, destination = ref, platform = ref, account = ref, kind = ref;
	profile.profileId = QUuid();
	destination.destinationId = QUuid();
	platform.binding.platformId.clear();
	account.binding.accountId = " ";
	for (const auto &bad : {profile, destination, platform, account})
		reject(bad);
	for (auto transient : {CredentialKind::None, CredentialKind::AuthorizationCode, CredentialKind::AccessToken}) {
		kind.binding.kind = transient;
		reject(kind);
	}
	check(store.write(ref, {}) == invalid && store.write(ref, "  ") == invalid, "empty secret rejected");
	check(store.calls == 0, "invalid requests never reach backend");
	check(store.read(ref) == missing, "missing secret");
	check(!store.write(ref, initial) && store.read(ref) == CredentialRead{initial}, "save and read");

	profile.profileId = QUuid::createUuid();
	destination.destinationId = QUuid::createUuid();
	platform.binding.platformId = "another";
	account.binding.accountId = "two";
	kind.binding.kind = CredentialKind::RefreshToken;
	const auto others = {profile, destination, platform, account, kind};
	for (const auto &other : others) {
		check(store.read(other) == missing, "no cross-scope read");
		check(!store.write(other, independent), "independent record");
	}
	check(!store.write(ref, rotated) && store.read(ref) == CredentialRead{rotated}, "rotate");
	for (auto error : {CredentialError::Locked, CredentialError::Unavailable, CredentialError::AccessDenied,
			   CredentialError::Failed}) {
		store.failure = error;
		check(store.read(ref) == CredentialRead{error}, "failure returns no secret");
		check(store.write(ref, initial) == error && store.remove(ref) == error, "mutation failure propagated");
	}
	store.failure.reset();
	check(store.read(ref) == CredentialRead{rotated}, "failed mutations preserve record");
	store.wrongBinding = true;
	check(store.read(ref) == CredentialRead{CredentialError::Corrupt}, "mismatched protected record denied");
	store.wrongBinding = false;
	store.emptyRecord = true;
	check(store.read(ref) == CredentialRead{CredentialError::Corrupt}, "empty protected record denied");
	store.emptyRecord = false;
	check(!store.remove(ref) && store.read(ref) == missing, "remove");
	check(store.remove(ref) == CredentialError::Missing, "remove missing");
	for (const auto &other : others)
		check(store.read(other) == CredentialRead{independent}, "unrelated credentials preserved");
	std::printf("%d credential checks, %d failures\n", total, failed);
	return failed != 0;
}
