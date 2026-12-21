// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-20. No shared-group or file-based fallback.
#include "keychain-api.hpp"
#import <Security/SecTask.h>

namespace cbm::keychain {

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
	*result = CFBridgingRelease(value);
	return status;
}

OSStatus add(NSDictionary *attributes)
{
	return SecItemAdd((__bridge CFDictionaryRef)attributes, nullptr);
}

OSStatus update(NSDictionary *query, NSDictionary *changes)
{
	return SecItemUpdate((__bridge CFDictionaryRef)query, (__bridge CFDictionaryRef)changes);
}

OSStatus remove(NSDictionary *query)
{
	return SecItemDelete((__bridge CFDictionaryRef)query);
}

} // namespace cbm::keychain
