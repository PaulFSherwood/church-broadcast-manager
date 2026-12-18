// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "platform-policy.hpp"

namespace cbm {

// Metadata only. The credential store must supply the binding, never the URL.
struct CredentialBinding {
	CredentialKind kind = CredentialKind::None;
	QString platformId;
	QString accountId;
};

// Only the transport may report successful verification for the current peer.
// Leave the verified name empty for unknown, skipped or failed hostname checks.
struct HttpsRequest {
	QString platformId;
	QString accountId;
	QString method;
	QString address;
	CredentialBinding credential{};
	bool certificateVerified = false;
	QString verifiedHostname{};
	bool redirected = false;
};

enum class HttpsResult {
	UnverifiedPlatform,
	RedirectDenied,
	UnverifiedPeer,
	InvalidAddress,
	CredentialDenied,
	RouteDenied,
	Allowed,
};

[[nodiscard]] HttpsResult validateAuthentication(const PlatformDefinitions &definitions, const HttpsRequest &request);
[[nodiscard]] HttpsResult validateApi(const PlatformDefinitions &definitions, const HttpsRequest &request);
[[nodiscard]] HttpsResult validateBrowserLink(const PlatformDefinitions &definitions, const HttpsRequest &request);

} // namespace cbm
