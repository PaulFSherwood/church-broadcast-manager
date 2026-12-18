// SPDX-License-Identifier: GPL-2.0-only
#include "url-validation.hpp"

#include <QRegularExpression>
#include <QSet>

namespace cbm {

// Require distinct name=value pairs even if a malformed rule was supplied.
static bool validQuery(const QString &query)
{
	static const QRegularExpression pair(QStringLiteral(R"(\A[A-Za-z0-9._~-]+=[A-Za-z0-9._~-]+\z)"));
	QSet<QString> names;
	for (const auto &item : query.split('&')) {
		if (!pair.match(item).hasMatch())
			return false;
		const auto name = item.left(item.indexOf('='));
		if (names.contains(name))
			return false;
		names.insert(name);
	}
	return true;
}

EndpointResult detail::parseAddress(const QString &address, Protocol protocol, QUrl &url)
{
	// Reject ambiguous spellings before QUrl can normalize them. Only literal
	// ASCII server routes are supported, with no user info, escapes or fragments.
	static const QRegularExpression characters(QStringLiteral(R"(\A[A-Za-z0-9._~:/?&=-]+\z)"));
	if (!characters.match(address).hasMatch())
		return EndpointResult::InvalidAddress;

	url = QUrl(address, QUrl::StrictMode);
	if (!url.isValid() || url.host().isEmpty() || url.isRelative())
		return EndpointResult::InvalidAddress;
	const bool https = protocol == Protocol::Https;
	if (url.scheme() != (https ? QStringLiteral("https") : QStringLiteral("rtmps")))
		return EndpointResult::UnsupportedProtocol;

	const auto host = url.host(QUrl::FullyEncoded);
	const auto path = url.path();
	const auto query = url.query();
	const int port = url.port(https ? 443 : -1);
	if (port <= 0 || (https && port != 443))
		return EndpointResult::UnauthorizedPort;

	// Only HTTPS may omit its default port. Reject ambiguous authorities.
	const auto authority = url.port() == -1 ? host : host + QLatin1Char(':') + QString::number(port);
	static const QRegularExpression dnsName(QStringLiteral(
		R"(\A(?:[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?\.)+[a-z]{2,63}\z)"));
	if (host.size() > 253 || !dnsName.match(host).hasMatch() ||
	    url.authority() != authority ||
	    url.toString(QUrl::FullyEncoded) != address)
		return EndpointResult::InvalidAddress;

	const auto segments = path.split('/');
	if (path.isEmpty() || path.contains(QStringLiteral("//")) || segments.contains(QStringLiteral(".")) ||
	    segments.contains(QStringLiteral("..")))
		return EndpointResult::UnauthorizedPath;
	if (url.hasQuery() && !validQuery(query))
		return EndpointResult::UnauthorizedQuery;
	return EndpointResult::Allowed;
}

EndpointResult validateEndpoint(const PlatformPolicies &policies, const QString &platformId, const QString &address)
{
	const auto platform = policies.constFind(platformId);
	if (platformId.isEmpty() || platform == policies.cend() || platform.value().isEmpty())
		return EndpointResult::UnverifiedPlatform;

	QUrl url;
	const auto result = detail::parseAddress(address, detail::Protocol::Rtmps, url);
	if (result != EndpointResult::Allowed)
		return result;
	const auto host = url.host(QUrl::FullyEncoded);
	const auto path = url.path();
	const auto query = url.query();
	const int port = url.port();

	// Narrow the candidates in order. Never combine parts of different rules.
	bool matchedHost = false;
	bool matchedPort = false;
	bool matchedPath = false;
	for (const auto &rule : platform.value()) {
		if (host != rule.host)
			continue;
		matchedHost = true;
		if (port != rule.port)
			continue;
		matchedPort = true;
		if (path != rule.path)
			continue;
		matchedPath = true;
		if (query == rule.query)
			return EndpointResult::Allowed;
	}
	if (!matchedHost)
		return EndpointResult::UnauthorizedHost;
	if (!matchedPort)
		return EndpointResult::UnauthorizedPort;
	return matchedPath ? EndpointResult::UnauthorizedQuery : EndpointResult::UnauthorizedPath;
}

} // namespace cbm
