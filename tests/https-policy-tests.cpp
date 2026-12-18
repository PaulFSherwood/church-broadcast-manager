// SPDX-License-Identifier: GPL-2.0-only
#include "https-policy.hpp"

#include <cstdio>

using namespace cbm;
using Kind = CredentialKind;
using Result = HttpsResult;

int main()
{
	int total = 0;
	int failed = 0;
	auto check = [&](const char *label, Result actual, Result expected) {
		++total;
		if (actual != expected) {
			std::fprintf(stderr, "FAIL %s (expected %d, got %d)\n", label, static_cast<int>(expected),
				     static_cast<int>(actual));
			++failed;
		}
	};

	// Same host across purposes, with separate approved routes. No real credentials.
	const QString host = "service.example.test";
	const QString origin = "https://" + host;
	PlatformDefinitions rules;
	auto &platform = rules["alpha"];
	platform.authentication = {{"GET", host, "/consent"},
				   {"POST", host, "/exchange", "", Kind::AuthorizationCode},
				   {"POST", host, "/refresh", "", Kind::RefreshToken}};
	platform.api = {{"GET", host, "/events", "part=id"}, {"POST", host, "/events"},
			{"GET", host, "/unsafe", "access_token=dummy"}};
	platform.browserLinks = {{host, "/help", "lang=en"}};
	rules["beta"].displayName = "Second platform";

	const CredentialBinding code{Kind::AuthorizationCode, "alpha", "one"};
	const CredentialBinding refresh{Kind::RefreshToken, "alpha", "one"};
	const CredentialBinding access{Kind::AccessToken, "alpha", "one"};
	const CredentialBinding stream{Kind::StreamKey, "alpha", "one"};
	const HttpsRequest consent{"alpha", "one", "GET", origin + "/consent", {}, true, host};
	const HttpsRequest exchange{"alpha", "one", "POST", origin + "/exchange", code, true, host};
	const HttpsRequest api{"alpha", "one", "GET", origin + "/events?part=id", access, true, host};
	const HttpsRequest help{"alpha", "", "GET", origin + "/help?lang=en", {}, true, host};
	check("consent", validateAuthentication(rules, consent), Result::Allowed);
	check("exchange", validateAuthentication(rules, exchange), Result::Allowed);
	auto request = exchange;
	request.credential = refresh;
	check("refresh on exchange", validateAuthentication(rules, request), Result::RouteDenied);
	request.address = origin + "/refresh";
	check("refresh", validateAuthentication(rules, request), Result::Allowed);
	check("API", validateApi(rules, api), Result::Allowed);
	check("browser", validateBrowserLink(rules, help), Result::Allowed);

	auto verifyPeer = [&](const HttpsRequest &valid, auto validator) {
		auto changed = valid;
		changed.certificateVerified = false;
		check("unverified certificate", validator(rules, changed), Result::UnverifiedPeer);
		changed = valid;
		changed.verifiedHostname.clear();
		check("unverified hostname", validator(rules, changed), Result::UnverifiedPeer);
		changed.verifiedHostname = "other.example.test";
		check("verification for a different host", validator(rules, changed), Result::UnverifiedPeer);
		changed = valid;
		changed.redirected = true;
		check("redirect to otherwise allowed target", validator(rules, changed), Result::RedirectDenied);
	};
	verifyPeer(exchange, validateAuthentication);
	verifyPeer(api, validateApi);
	verifyPeer(help, validateBrowserLink);
	check("default TLS state", validateApi(rules, {"alpha", "one", "GET", api.address, access}),
	      Result::UnverifiedPeer);

	for (const auto &binding : {code, refresh, access, stream}) {
		request = help;
		request.accountId = "one";
		request.credential = binding;
		check("credential on help", validateBrowserLink(rules, request), Result::CredentialDenied);
		request.address = consent.address;
		check("credential on consent", validateAuthentication(rules, request), Result::CredentialDenied);
		if (binding.kind != Kind::AccessToken) {
			request.address = api.address;
			check("wrong API credential", validateApi(rules, request), Result::CredentialDenied);
		} else {
			request.address = exchange.address;
			request.method = "POST";
			check("access token on exchange", validateAuthentication(rules, request), Result::CredentialDenied);
		}
	}
	request = exchange;
	request.credential = stream;
	check("stream key on exchange", validateAuthentication(rules, request), Result::CredentialDenied);
	request = api;
	request.credential = {};
	check("missing access token", validateApi(rules, request), Result::CredentialDenied);
	request = api;
	request.credential.accountId = "two";
	check("wrong account", validateApi(rules, request), Result::CredentialDenied);
	request.accountId = "two";
	check("independent second account", validateApi(rules, request), Result::Allowed);
	request.credential.platformId = "beta";
	check("wrong credential platform", validateApi(rules, request), Result::CredentialDenied);
	request.platformId = "beta";
	check("no platform fallback", validateApi(rules, request), Result::RouteDenied);
	request = exchange;
	request.accountId.clear();
	check("missing account", validateAuthentication(rules, request), Result::CredentialDenied);
	check("browser cannot use consent", validateBrowserLink(rules, consent), Result::RouteDenied);
	check("authentication cannot use help", validateAuthentication(rules, help), Result::RouteDenied);
	request = api;
	request.address = help.address;
	check("API cannot use help", validateApi(rules, request), Result::RouteDenied);
	request = help;
	request.method = "POST";
	check("browser POST", validateBrowserLink(rules, request), Result::RouteDenied);

	auto testAddress = [&](const char *label, const QString &url, Result expected) {
		auto changed = api;
		changed.address = url;
		check(label, validateApi(rules, changed), expected);
	};
	testAddress("explicit HTTPS port", origin + ":443/events?part=id", Result::Allowed);
	testAddress("plaintext", "http://service.example.test/events?part=id", Result::InvalidAddress);
	testAddress("wrong port", origin + ":8443/events?part=id", Result::InvalidAddress);
	testAddress("empty port", origin + ":/events?part=id", Result::InvalidAddress);
	testAddress("host suffix", origin + ".other.test/events?part=id", Result::RouteDenied);
	testAddress("subdomain", "https://extra.service.example.test/events?part=id", Result::RouteDenied);
	testAddress("embedded credentials", "https://user:dummy@service.example.test/events?part=id",
		    Result::InvalidAddress);
	testAddress("path suffix", origin + "/events/extra?part=id", Result::RouteDenied);
	testAddress("encoded path", origin + "/%65vents?part=id", Result::InvalidAddress);
	testAddress("dot segment", origin + "/x/../events?part=id", Result::InvalidAddress);
	testAddress("fragment", api.address + "#extra", Result::InvalidAddress);
	testAddress("omitted query", origin + "/events", Result::RouteDenied);
	testAddress("changed query", api.address + "s", Result::RouteDenied);
	testAddress("extra query", api.address + "&v=1", Result::RouteDenied);
	testAddress("duplicate query", api.address + "&part=id", Result::InvalidAddress);
	testAddress("credential in malformed policy", origin + "/unsafe?access_token=dummy", Result::InvalidAddress);
	request = api;
	request.method = "POST";
	check("cannot combine two rules", validateApi(rules, request), Result::RouteDenied);
	request.address = origin + "/events";
	check("exact POST", validateApi(rules, request), Result::Allowed);
	request.method = "post";
	check("case-sensitive method", validateApi(rules, request), Result::RouteDenied);

	const auto &production = platformDefinitions();
	for (const auto &id : production.keys()) {
		request = consent;
		request.platformId = id;
		check("no production authentication", validateAuthentication(production, request), Result::RouteDenied);
		request = api;
		request.platformId = request.credential.platformId = id;
		check("no production API", validateApi(production, request), Result::RouteDenied);
		request = help;
		request.platformId = id;
		check("no production browser link", validateBrowserLink(production, request), Result::RouteDenied);
	}

	std::printf("%d cases, %d failures\n", total, failed);
	return failed == 0 ? 0 : 1;
}
