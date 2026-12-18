// SPDX-License-Identifier: GPL-2.0-only
#include "https-policy.hpp"
#include "url-validation.hpp"

namespace cbm {
namespace {

bool validBinding(const HttpsRequest &request)
{
	const auto &binding = request.credential;
	if (binding.kind == CredentialKind::None)
		return binding.platformId.isEmpty() && binding.accountId.isEmpty();
	return binding.platformId == request.platformId && !request.accountId.trimmed().isEmpty() &&
	       binding.accountId == request.accountId;
}

// Only explicitly supported public names can appear in a fixed query.
// This also excludes credentials and callback URLs in misconfigured rules.
bool publicParametersOnly(const QString &query)
{
	if (query.isEmpty())
		return true;
	for (const auto &pair : query.split('&')) {
		const auto name = pair.section('=', 0, 0);
		if (name != "part" && name != "lang" && name != "v")
			return false;
	}
	return true;
}

bool matchesOperation(const AuthenticationRule &rule, const HttpsRequest &request)
{
	return rule.method == request.method && rule.credential == request.credential.kind;
}

bool matchesOperation(const ApiRule &rule, const HttpsRequest &request)
{
	return rule.method == request.method;
}

bool matchesOperation(const BrowserLinkRule &, const HttpsRequest &request)
{
	return request.method == "GET";
}

template<typename Rule>
HttpsResult validate(const PlatformDefinitions &definitions, const HttpsRequest &request,
		     QList<Rule> PlatformDefinition::*category)
{
	const auto platform = definitions.constFind(request.platformId);
	if (request.platformId.isEmpty() || platform == definitions.cend())
		return HttpsResult::UnverifiedPlatform;
	if (request.redirected)
		return HttpsResult::RedirectDenied;
	if (!request.certificateVerified || request.verifiedHostname.isEmpty())
		return HttpsResult::UnverifiedPeer;
	if (!validBinding(request))
		return HttpsResult::CredentialDenied;

	QUrl url;
	if (detail::parseAddress(request.address, detail::Protocol::Https, url) != EndpointResult::Allowed ||
	    !publicParametersOnly(url.query()))
		return HttpsResult::InvalidAddress;
	const auto host = url.host(QUrl::FullyEncoded);
	for (const auto &rule : platform.value().*category) {
		if (rule.host == host && rule.path == url.path() &&
		    rule.publicQuery == url.query() && matchesOperation(rule, request))
			return request.verifiedHostname == host ? HttpsResult::Allowed : HttpsResult::UnverifiedPeer;
	}
	return HttpsResult::RouteDenied;
}

} // namespace

HttpsResult validateAuthentication(const PlatformDefinitions &definitions, const HttpsRequest &request)
{
	const auto kind = request.credential.kind;
	const bool consent = request.method == "GET" && kind == CredentialKind::None;
	const bool exchange = request.method == "POST" &&
			      (kind == CredentialKind::AuthorizationCode || kind == CredentialKind::RefreshToken);
	if (!consent && !exchange)
		return HttpsResult::CredentialDenied;
	return validate(definitions, request, &PlatformDefinition::authentication);
}

HttpsResult validateApi(const PlatformDefinitions &definitions, const HttpsRequest &request)
{
	if (request.credential.kind != CredentialKind::AccessToken)
		return HttpsResult::CredentialDenied;
	if (request.method != "GET" && request.method != "POST" && request.method != "PUT" &&
	    request.method != "PATCH" && request.method != "DELETE")
		return HttpsResult::RouteDenied;
	return validate(definitions, request, &PlatformDefinition::api);
}

HttpsResult validateBrowserLink(const PlatformDefinitions &definitions, const HttpsRequest &request)
{
	if (request.credential.kind != CredentialKind::None)
		return HttpsResult::CredentialDenied;
	return validate(definitions, request, &PlatformDefinition::browserLinks);
}

} // namespace cbm
