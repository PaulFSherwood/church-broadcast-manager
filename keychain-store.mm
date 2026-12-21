// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-20. Worker-only, device-local Keychain records.
#include "keychain-api.hpp"
#import <LocalAuthentication/LocalAuthentication.h>
#include "keychain-store.hpp"

#include <QScopeGuard>
#include <mutex>

namespace cbm {

struct KeychainStore::State {
	std::mutex mutex;
	LAContext *active = nil;
	bool cancelled = false;
};

KeychainStore::KeychainStore() : state(std::make_unique<State>()) {}
KeychainStore::~KeychainStore() = default;

void KeychainStore::cancel()
{
	LAContext *context;
	{
		std::lock_guard lock(state->mutex);
		state->cancelled = true;
		context = state->active;
	}
	[context invalidate];
}

static CredentialError failure(OSStatus status)
{
	switch (status) {
	case errSecInteractionNotAllowed: return CredentialError::Locked;
	case errSecNotAvailable: return CredentialError::Unavailable;
	case errSecMissingEntitlement:
	case errSecAuthFailed:
	case errSecUserCanceled: return CredentialError::AccessDenied;
	case errSecDuplicateItem: return CredentialError::Ambiguous;
	case errSecDecode: return CredentialError::Corrupt;
	case errSecItemNotFound: return CredentialError::Stale; // Disappeared after selection.
	default: return CredentialError::Failed;
	}
}

CredentialStore::StoredRead KeychainStore::load(const CredentialRef &ref)
{
	Record record{ref, {}};
	if (auto error = access(Operation::Read, record))
		return *error;
	return record;
}

CredentialWrite KeychainStore::replace(const Record &record)
{
	auto next = record;
	return access(Operation::Replace, next);
}

CredentialWrite KeychainStore::erase(const CredentialRef &ref)
{
	Record record{ref, {}};
	return access(Operation::Erase, record);
}

CredentialWrite KeychainStore::access(Operation op, Record &record)
{
	@autoreleasepool {
		NSString *group = keychain::applicationId();
		// The host, not the plugin bundle, owns the application identifier.
		NSArray<NSString *> *parts = [group componentsSeparatedByString:@"."];
		if (parts.count != 4 || !parts.firstObject.length || ![group hasSuffix:@".com.obsproject.obs-studio"])
			return CredentialError::AccessDenied;

		LAContext *context = [[LAContext alloc] init];
		if (!context)
			return CredentialError::Unavailable;
		context.interactionNotAllowed = YES;
		{
			std::lock_guard lock(state->mutex);
			if (state->cancelled || state->active)
				return CredentialError::Stale;
			state->active = context;
		}
		const auto finish = qScopeGuard([&] {
			std::lock_guard lock(state->mutex);
			state->active = nil;
		});
		auto cancelled = [&] {
			std::lock_guard lock(state->mutex);
			return state->cancelled;
		};

		const auto slot = slotId(record.ref);
		NSString *account = [NSString stringWithUTF8String:slot.constData()];
		NSMutableDictionary *query = [@{
			(__bridge id)kSecClass : (__bridge id)kSecClassGenericPassword,
			(__bridge id)kSecAttrService : @"io.github.paulfsherwood.church-broadcast-manager.Credential",
			(__bridge id)kSecAttrAccount : account,
			(__bridge id)kSecAttrAccessGroup : group,
			(__bridge id)kSecUseDataProtectionKeychain : @YES,
			(__bridge id)kSecAttrSynchronizable : @NO,
			(__bridge id)kSecUseAuthenticationContext : context,
		} mutableCopy];

		// Enumerate only this exact slot, without requesting any password data.
		NSMutableDictionary *lookup = [query mutableCopy];
		lookup[(__bridge id)kSecMatchLimit] = (__bridge id)kSecMatchLimitAll;
		lookup[(__bridge id)kSecReturnPersistentRef] = @YES;
		id refs = nil;
		OSStatus status = keychain::copy(lookup, &refs);
		if (cancelled())
			return CredentialError::Stale;
		const bool missing = status == errSecItemNotFound;
		if (missing && op != Operation::Replace)
			return CredentialError::Missing;
		if (!missing) {
			if (status != errSecSuccess)
				return failure(status);
			if (![refs isKindOfClass:NSArray.class] || [refs count] != 1)
				return CredentialError::Ambiguous;
			NSData *persistent = [refs firstObject];
			if (![persistent isKindOfClass:NSData.class] || !persistent.length)
				return CredentialError::Corrupt;

			// Pin every subsequent operation to that same item and original scope.
			query[(__bridge id)kSecValuePersistentRef] = persistent;
			NSMutableDictionary *read = [query mutableCopy];
			read[(__bridge id)kSecReturnAttributes] = @YES;
			read[(__bridge id)kSecReturnData] = @YES;
			id result = nil;
			status = keychain::copy(read, &result);
			if (cancelled())
				return CredentialError::Stale;
			if (status != errSecSuccess)
				return failure(status);
			if (![result isKindOfClass:NSDictionary.class])
				return CredentialError::Corrupt;
			NSDictionary *item = result;
			for (id field in @[ (__bridge id)kSecAttrService, (__bridge id)kSecAttrAccount,
					    (__bridge id)kSecAttrAccessGroup ])
				if (![item[field] isEqual:query[field]])
					return CredentialError::Corrupt;
			if (![item[(__bridge id)kSecAttrAccessible] isEqual:(__bridge id)kSecAttrAccessibleWhenUnlockedThisDeviceOnly] ||
			    [item[(__bridge id)kSecAttrSynchronizable] boolValue])
				return CredentialError::AccessDenied;
			NSData *data = item[(__bridge id)kSecValueData];
			if (![data isKindOfClass:NSData.class] || !data.length || data.length > NSUInteger(maxRecordSize))
				return CredentialError::Corrupt;
			auto saved = decode(record.ref, QByteArray(static_cast<const char *>(data.bytes), qsizetype(data.length)));
			if (auto error = std::get_if<CredentialError>(&saved))
				return *error;
			if (op == Operation::Read) {
				record = std::move(std::get<Record>(saved));
				return cancelled() ? CredentialWrite{CredentialError::Stale} : CredentialWrite{};
			}
		}

		if (cancelled())
			return CredentialError::Stale;
		if (op == Operation::Erase) {
			status = keychain::remove(query);
		} else {
			const auto bytes = encode(record);
			if (bytes.isEmpty())
				return CredentialError::InvalidRequest;
			NSData *data = [NSData dataWithBytes:bytes.constData() length:NSUInteger(bytes.size())];
			if (missing) {
				query[(__bridge id)kSecAttrAccessible] = (__bridge id)kSecAttrAccessibleWhenUnlockedThisDeviceOnly;
				query[(__bridge id)kSecValueData] = data;
				status = keychain::add(query);
			} else {
				status = keychain::update(query, @{(__bridge id)kSecValueData : data});
			}
		}
		// A cancelled native write may have completed. The coordinator retains
		// its deny journal until it can verify a write and publish the revision.
		if (cancelled())
			return CredentialError::Stale;
		if (status != errSecSuccess)
			return failure(status);
		return {};
	}
}

} // namespace cbm
