// SPDX-License-Identifier: GPL-2.0-only
// The synthetic test executable supplies its own implementation at link time.
#pragma once

#import <Foundation/Foundation.h>
#import <Security/Security.h>

namespace cbm::keychain {

NSString *applicationId();
OSStatus copy(NSDictionary *query, id *result);
OSStatus add(NSDictionary *attributes);
OSStatus update(NSDictionary *query, NSDictionary *changes);
OSStatus remove(NSDictionary *query);

} // namespace cbm::keychain
