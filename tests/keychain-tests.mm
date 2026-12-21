// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-20. No native SecItem calls or persistent secrets.
#include "keychain-api.hpp"
#import <LocalAuthentication/LocalAuthentication.h>
#include "profile-credentials.hpp"
#include "destination-policy.hpp"

#include <QTemporaryDir>
#include <cstdio>

using namespace cbm;

// This binary links the real adapter to a private in-memory implementation.
// Validate scope on every call, including writes and deletion.
namespace cbm::keychain {

static NSString *identity = @"SYNTHETIC1.com.obsproject.obs-studio";
static NSMutableDictionary<NSString *, NSMutableDictionary *> *items;
static OSStatus fault = errSecSuccess;
static bool duplicate = false;
static bool valid = true;
static int calls = 0;
static KeychainStore *cancelWrite = nullptr;

NSString *applicationId()
{
	return identity;
}

static NSString *check(NSDictionary *q)
{
	++calls;
	NSString *account = q[(__bridge id)kSecAttrAccount];
	LAContext *context = q[(__bridge id)kSecUseAuthenticationContext];
	valid &= [q[(__bridge id)kSecClass] isEqual:(__bridge id)kSecClassGenericPassword] &&
		 [q[(__bridge id)kSecAttrService] isEqual:@"io.github.paulfsherwood.church-broadcast-manager.Credential"] &&
		 [q[(__bridge id)kSecAttrAccessGroup] isEqual:identity] &&
		 [q[(__bridge id)kSecUseDataProtectionKeychain] isEqual:@YES] &&
		 [q[(__bridge id)kSecAttrSynchronizable] isEqual:@NO] && context.interactionNotAllowed &&
		 account.length == 64 && [account rangeOfCharacterFromSet:
			 [[NSCharacterSet characterSetWithCharactersInString:@"0123456789abcdef"] invertedSet]].location == NSNotFound;
	return account;
}

static NSData *reference(NSString *account)
{
	return [account dataUsingEncoding:NSUTF8StringEncoding];
}

OSStatus copy(NSDictionary *q, id *result)
{
	NSString *account = check(q);
	if (fault)
		return fault;
	NSDictionary *item = items[account];
	if (!item)
		return errSecItemNotFound;
	NSData *ref = reference(account);
	if (q[(__bridge id)kSecReturnPersistentRef]) {
		valid &= [q[(__bridge id)kSecMatchLimit] isEqual:(__bridge id)kSecMatchLimitAll] &&
			 !q[(__bridge id)kSecReturnData];
		*result = duplicate ? @[ ref, ref ] : @[ ref ];
	} else {
		valid &= [q[(__bridge id)kSecValuePersistentRef] isEqual:ref] &&
			 [q[(__bridge id)kSecReturnAttributes] isEqual:@YES] && [q[(__bridge id)kSecReturnData] isEqual:@YES];
		*result = [item copy];
	}
	return errSecSuccess;
}

OSStatus add(NSDictionary *q)
{
	NSString *account = check(q);
	if (items[account])
		return errSecDuplicateItem;
	valid &= [q[(__bridge id)kSecAttrAccessible] isEqual:(__bridge id)kSecAttrAccessibleWhenUnlockedThisDeviceOnly];
	items[account] = [q mutableCopy];
	[items[account] removeObjectForKey:(__bridge id)kSecUseAuthenticationContext];
	return errSecSuccess;
}

OSStatus update(NSDictionary *q, NSDictionary *changes)
{
	NSString *account = check(q);
	valid &= [q[(__bridge id)kSecValuePersistentRef] isEqual:reference(account)] && changes.count == 1 &&
		 changes[(__bridge id)kSecValueData] != nil;
	if (!items[account])
		return errSecItemNotFound;
	[items[account] addEntriesFromDictionary:changes];
	if (cancelWrite)
		cancelWrite->cancel();
	return errSecSuccess;
}

OSStatus remove(NSDictionary *q)
{
	NSString *account = check(q);
	valid &= [q[(__bridge id)kSecValuePersistentRef] isEqual:reference(account)];
	[items removeObjectForKey:account];
	return errSecSuccess;
}

} // namespace cbm::keychain

// Report only the failure location. Do not stringify a secret or a dictionary.
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "Check failed at line %d\n", __LINE__); return 1; } } while (false)

static int adapter()
{
	using namespace cbm::keychain;
	using Error = CredentialError;
	KeychainStore store;
	CredentialRef ref{QUuid::createUuid(), QUuid::createUuid(), {CredentialKind::StreamKey, "youtube", "fixture"}};
	const auto secret = QUuid::createUuid().toByteArray();
	NSString *saved = identity;
	identity = nil;
	CHECK(store.write(ref, secret) == Error::AccessDenied);
	identity = @"SYNTHETIC1.other.host";
	CHECK(store.read(ref) == CredentialRead{Error::AccessDenied} && calls == 0);
	identity = saved;
	CHECK(store.read(ref) == CredentialRead{Error::Missing});
	CHECK(!store.write(ref, secret) && store.read(ref) == CredentialRead{secret});
	auto other = ref;
	other.profileId = QUuid::createUuid();
	CHECK(store.read(other) == CredentialRead{Error::Missing});
	duplicate = true;
	CHECK(store.read(ref) == CredentialRead{Error::Ambiguous});
	CHECK(store.remove(ref) == Error::Ambiguous && store.write(ref, secret) == Error::Ambiguous);
	duplicate = false;
	fault = errSecMissingEntitlement;
	CHECK(store.read(ref) == CredentialRead{Error::AccessDenied});
	fault = errSecNotAvailable;
	CHECK(store.write(ref, secret) == Error::Unavailable);
	fault = errSecSuccess;
	NSMutableDictionary *item = items.allValues.firstObject;
	item[(__bridge id)kSecAttrSynchronizable] = @YES;
	CHECK(store.read(ref) == CredentialRead{Error::AccessDenied});
	item[(__bridge id)kSecAttrSynchronizable] = @NO;
	NSData *original = item[(__bridge id)kSecValueData];
	item[(__bridge id)kSecValueData] = [NSData data];
	CHECK(store.write(ref, secret) == Error::Corrupt && store.remove(ref) == Error::Corrupt);
	item[(__bridge id)kSecValueData] = original;
	CHECK(!store.write(other, secret));
	for (NSMutableDictionary *row in items.allValues)
		row[(__bridge id)kSecValueData] = original;
	CHECK(store.read(other) == CredentialRead{Error::Corrupt});
	CHECK(!store.remove(ref) && store.read(ref) == CredentialRead{Error::Missing});
	CHECK(!store.write(ref, secret));
	cancelWrite = &store;
	CHECK(store.write(ref, secret + "-new") == Error::Stale);
	cancelWrite = nullptr;
	CHECK(store.read(ref) == CredentialRead{Error::Stale});
	CHECK(valid);
	return 0;
}

static int profiles()
{
	QTemporaryDir home;
	CHECK(home.isValid());
	const auto path = home.filePath(QStringLiteral("church-broadcast-manager/") + settingsFile);
	const auto key = QUuid::createUuid().toByteArray();
	for (int pass = 0; pass < 3; ++pass) {
		ProfileChoice choice;
		CHECK(loadConfig(path, &choice.snapshot));
		choice.index = pass ? 0 : ProfileChoice::createNew;
		auto profile = chooseProfile(path, choice, "Synthetic");
		CHECK(profile);
		ProfileCredentials vault(path, choice);
		keychain::fault = pass == 2 ? errSecInteractionNotAllowed : errSecSuccess;
		CHECK(vault.refresh(profile));
		if (!pass) {
			OBSDataArrayAutoRelease draft = obs_data_array_create();
			for (int i = 0; i < 2; ++i) {
				OBSDataAutoRelease row = obs_data_create();
				CHECK(ensureDestinationId(row));
				obs_data_set_string(row, "name", i ? "Disabled" : "Approved");
				obs_data_set_string(row, "stream_server", "rtmps://a.rtmps.youtube.com:443/live2");
				obs_data_set_string(row, "cbm_draft", i ? "second" : "first");
				CHECK(setEnabled(row, i == 0));
				obs_data_array_push_back(draft, row);
			}
			obs_data_set_array(profile, "outputs", draft);
			CHECK(vault.save(profile, {{"first", key}, {"second", key + "-two"}}));
		}
		OBSDataArrayAutoRelease rows = obs_data_get_array(profile, "outputs");
		CHECK(obs_data_array_count(rows) == 2);
		OBSDataAutoRelease first = obs_data_array_item(rows, 0);
		OBSDataAutoRelease second = obs_data_array_item(rows, 1);
		CHECK(ticketFor(second).activation.isEmpty() && !vault.choice.snapshot.contains(key));
		if (pass == 2) {
			CHECK(ticketFor(first).activation.isEmpty() && !hasCredential(second) && vault.read(first).isEmpty());
			CHECK(QByteArray(obs_data_get_string(first, "cbm_warning")).contains("Keychain"));
			continue;
		}
		CHECK(!ticketFor(first).activation.isEmpty() && vault.read(first) == key && hasCredential(second));
		if (pass == 1) {
			obs_data_set_int(first, "audio_track", 2);
			CHECK(vault.read(first).isEmpty() && vault.save(profile, {}));
			CHECK(ticketFor(first).activation.isEmpty() && hasCredential(first));
			CHECK(setEnabled(first, true) && vault.save(profile, {}) && vault.read(first) == key);
			keychain::fault = errSecNotAvailable;
			CHECK(vault.read(first).isEmpty());
			keychain::fault = errSecSuccess;
			CHECK(vault.read(first).isEmpty());
		}
	}
	CHECK(keychain::valid);
	return 0;
}

int main()
{
	@autoreleasepool {
		keychain::items = [NSMutableDictionary dictionary];
		CHECK(adapter() == 0);
		[keychain::items removeAllObjects];
		return profiles();
	}
}
