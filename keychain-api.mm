// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-20. No shared-group or file-based fallback.
#include "keychain-api.hpp"
#import <Security/SecTask.h>

namespace cbm::keychain {

#ifdef CBM_KEYCHAIN_PROBE
// Only the separate CI test bundle reports a numeric status. Never retain queries or data.
thread_local int probeStatus = 0;
#endif

NSString *applicationId()
{
	SecTaskRef task = SecTaskCreateFromSelf(nullptr);
	if (!task)
		return nil;
	id value = CFBridgingRelease(SecTaskCopyValueForEntitlement(task, CFSTR("com.apple.application-identifier"), nullptr));
	CFRelease(task);
	return [value isKindOfClass:NSString.class] ? value : nil;
}

OSStatus copy(NSDictionary *query, id *result)
{
	CFTypeRef value = nullptr;
	const auto status = SecItemCopyMatching((__bridge CFDictionaryRef)query, &value);
#ifdef CBM_KEYCHAIN_PROBE
	probeStatus = int(status);
#endif
	*result = CFBridgingRelease(value);
	return status;
}

OSStatus add(NSDictionary *attributes)
{
	const auto status = SecItemAdd((__bridge CFDictionaryRef)attributes, nullptr);
#ifdef CBM_KEYCHAIN_PROBE
	probeStatus = int(status);
#endif
	return status;
}

OSStatus update(NSDictionary *query, NSDictionary *changes)
{
	const auto status = SecItemUpdate((__bridge CFDictionaryRef)query, (__bridge CFDictionaryRef)changes);
#ifdef CBM_KEYCHAIN_PROBE
	probeStatus = int(status);
#endif
	return status;
}

OSStatus remove(NSDictionary *query)
{
	const auto status = SecItemDelete((__bridge CFDictionaryRef)query);
#ifdef CBM_KEYCHAIN_PROBE
	probeStatus = int(status);
#endif
	return status;
}

} // namespace cbm::keychain
