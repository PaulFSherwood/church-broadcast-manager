// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <QHash>
#include <QList>
#include <QString>

namespace cbm {

// Reviewed RTMPS server routes only. Never populate these from account settings.
struct EndpointRule {
	QString host;
	quint16 port = 0;
	QString path;
	QString query; // Exact public parameters without '?'. Empty forbids a query.
};

using PlatformPolicies = QHash<QString, QList<EndpointRule>>;

enum class EndpointResult {
	UnverifiedPlatform,
	InvalidAddress,
	UnsupportedProtocol,
	UnauthorizedHost,
	UnauthorizedPort,
	UnauthorizedPath,
	UnauthorizedQuery,
	Allowed,
};

// Validate the server URL before attaching credentials. Only the reason code
// may be used for diagnostics, since even a rejected URL may contain secrets.
[[nodiscard]] EndpointResult validateEndpoint(const PlatformPolicies &policies, const QString &platformId,
					      const QString &address);

} // namespace cbm
