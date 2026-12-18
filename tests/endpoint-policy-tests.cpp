// SPDX-License-Identifier: GPL-2.0-only
#include "endpoint-policy.hpp"

#include <cstdio>

using cbm::EndpointResult;
using cbm::PlatformPolicies;

int main()
{
	using Result = EndpointResult;
	const PlatformPolicies policies{
		{"alpha", {{"ingest.example.test", 443, "/live", ""},
			   {"ingest.example.test", 8443, "/alternate/", ""},
			   {"backup.example.test", 443, "/live", "backup=1"}}},
		{"beta", {{"other.example.test", 443, "/live", ""}}},
		{"pending", {}},
		{"malformed", {{"ingest.example.test", 443, "/live", "mode=1&mode=2"},
			       {"ingest.example.test", 443, "/live/../live", ""},
			       {"*.example.test", 443, "/live", ""}}},
	};
	const QString primary = QStringLiteral("rtmps://ingest.example.test:443/live");
	const QString backup = QStringLiteral("rtmps://backup.example.test:443/live?backup=1");
	int total = 0;
	int failed = 0;
	// Test names are fixed labels. Do not print URLs, even on failure.
	auto check = [&](const char *name, Result actual, Result expected) {
		++total;
		if (actual != expected) {
			std::fprintf(stderr, "FAIL %s (expected %d, got %d)\n", name, static_cast<int>(expected),
				     static_cast<int>(actual));
			++failed;
		}
	};
	auto alpha = [&](const char *name, const QString &address, Result expected) {
		check(name, cbm::validateEndpoint(policies, "alpha", address), expected);
	};

	check("no policy", cbm::validateEndpoint({}, "alpha", primary), Result::UnverifiedPlatform);
	check("empty platform", cbm::validateEndpoint(policies, "", primary), Result::UnverifiedPlatform);
	check("unknown platform", cbm::validateEndpoint(policies, "unknown", primary), Result::UnverifiedPlatform);
	check("no routes", cbm::validateEndpoint(policies, "pending", primary), Result::UnverifiedPlatform);
	check("wrong platform", cbm::validateEndpoint(policies, "beta", primary), Result::UnauthorizedHost);
	check("independent platform", cbm::validateEndpoint(policies, "beta", "rtmps://other.example.test:443/live"),
	      Result::Allowed);
	check("duplicate names in policy", cbm::validateEndpoint(policies, "malformed", primary + "?mode=1&mode=2"),
	      Result::UnauthorizedQuery);
	check("dot segments in policy", cbm::validateEndpoint(policies, "malformed", primary + "/../live"),
	      Result::UnauthorizedPath);
	check("wildcard rule", cbm::validateEndpoint(policies, "malformed", "rtmps://extra.example.test:443/live"),
	      Result::UnauthorizedHost);
	alpha("primary", primary, Result::Allowed);
	alpha("backup", backup, Result::Allowed);
	alpha("alternate", "rtmps://ingest.example.test:8443/alternate/", Result::Allowed);
	alpha("mixed routes", "rtmps://ingest.example.test:8443/live", Result::UnauthorizedPath);
	alpha("mixed queries", primary + "?backup=1", Result::UnauthorizedQuery);
	alpha("missing required query", "rtmps://backup.example.test:443/live", Result::UnauthorizedQuery);
	alpha("wrong value", "rtmps://backup.example.test:443/live?backup=0", Result::UnauthorizedQuery);
	alpha("duplicate parameter", backup + "&backup=1", Result::UnauthorizedQuery);
	alpha("extra parameter", backup + "&extra=1", Result::UnauthorizedQuery);
	alpha("empty query", primary + "?", Result::UnauthorizedQuery);
	alpha("empty address", "", Result::InvalidAddress);
	alpha("missing host", "rtmps:///live", Result::InvalidAddress);
	alpha("relative", "//ingest.example.test:443/live", Result::InvalidAddress);
	alpha("plaintext", "rtmp://ingest.example.test:443/live", Result::UnsupportedProtocol);
	alpha("other protocol", "https://ingest.example.test:443/live", Result::UnsupportedProtocol);
	alpha("missing port", "rtmps://ingest.example.test/live", Result::UnauthorizedPort);
	alpha("wrong port", "rtmps://ingest.example.test:80/live", Result::UnauthorizedPort);
	alpha("padded port", "rtmps://ingest.example.test:0443/live", Result::InvalidAddress);
	alpha("port overflow", "rtmps://ingest.example.test:65536/live", Result::InvalidAddress);
	alpha("subdomain", "rtmps://extra.ingest.example.test:443/live", Result::UnauthorizedHost);
	alpha("lookalike suffix", "rtmps://ingest.example.test.other.test:443/live", Result::UnauthorizedHost);
	alpha("host in path", "rtmps://other.example.test:443/ingest.example.test/live", Result::UnauthorizedHost);
	alpha("trailing dot", "rtmps://ingest.example.test.:443/live", Result::InvalidAddress);
	alpha("noncanonical case", "rtmps://INGEST.example.test:443/live", Result::InvalidAddress);
	alpha("encoded host", "rtmps://%69ngest.example.test:443/live", Result::InvalidAddress);
	alpha("non-ASCII dot", "rtmps://ingest\u3002example.test:443/live", Result::InvalidAddress);
	alpha("IP literal", "rtmps://192.0.2.1:443/live", Result::InvalidAddress);
	alpha("user info", "rtmps://user:dummy@ingest.example.test:443/live", Result::InvalidAddress);
	alpha("empty user info", "rtmps://@ingest.example.test:443/live", Result::InvalidAddress);
	alpha("host as user info", "rtmps://ingest.example.test@other.example.test:443/live", Result::InvalidAddress);
	alpha("fragment", primary + "#fragment", Result::InvalidAddress);
	alpha("backslash", primary + "\\other", Result::InvalidAddress);
	alpha("whitespace", " " + primary, Result::InvalidAddress);
	alpha("line break", primary + "\n", Result::InvalidAddress);
	alpha("embedded NUL", primary + QChar(0) + "extra", Result::InvalidAddress);
	alpha("extra path", primary + "/extra", Result::UnauthorizedPath);
	alpha("case-sensitive path", "rtmps://ingest.example.test:443/Live", Result::UnauthorizedPath);
	alpha("dot segments", primary + "/../live", Result::UnauthorizedPath);
	alpha("escaped path", "rtmps://ingest.example.test:443/%6cive", Result::InvalidAddress);
	alpha("encoded query", backup + "%26extra=1", Result::InvalidAddress);

	std::printf("%d cases, %d failures\n", total, failed);
	return failed == 0 ? 0 : 1;
}
