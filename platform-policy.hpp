// SPDX-License-Identifier: GPL-2.0-only
// Modified by Church Broadcast Manager on 2026-12-18. Identify the default server for new streams.
#pragma once

#include "endpoint-policy.hpp"

namespace cbm {

// Separate HTTPS rule types prevent an endpoint approved for one purpose
// from being passed as an endpoint for another. No credentials belong here.
enum class CredentialKind { None, AuthorizationCode, RefreshToken, AccessToken, StreamKey };

struct AuthenticationRule {
	QString method;
	QString host;
	QString path;
	QString publicQuery{};
	CredentialKind credential = CredentialKind::None;
};

struct ApiRule {
	QString method;
	QString host;
	QString path;
	QString publicQuery{};
};

struct BrowserLinkRule {
	QString host;
	QString path;
	QString publicQuery{};
};

struct PlatformCapabilities {
	bool supportsScheduling = false;
	bool supportsEarlyIngest = false;
	bool supportsScheduledPublishing = false;
	bool supportsManualPublishing = false;
	bool supportsAutomaticTermination = false;
};

struct PlatformDefinition {
	QString displayName;
	// The first configured route is the creation default. Never promote a backup during validation.
	QList<EndpointRule> streaming;
	QList<AuthenticationRule> authentication;
	QList<ApiRule> api;
	QList<BrowserLinkRule> browserLinks;
	PlatformCapabilities capabilities;
};

// The stable platform ID is the map key. Accounts reference it independently.
using PlatformDefinitions = QHash<QString, PlatformDefinition>;

// Per-destination consent is separate from the platform's permitted routes.
struct DestinationSelection {
	QString platformId;
	bool enabled = false;
};

struct StreamingPreset {
	QString platformId;
	QString address;
	bool isDefault = false;
};

[[nodiscard]] QList<StreamingPreset> streamingPresets(const PlatformDefinitions &definitions);
[[nodiscard]] const PlatformDefinitions &platformDefinitions();
[[nodiscard]] PlatformPolicies streamingPolicies(const PlatformDefinitions &definitions);
[[nodiscard]] bool allowsStreaming(const DestinationSelection &destination, const QString &address);

} // namespace cbm
