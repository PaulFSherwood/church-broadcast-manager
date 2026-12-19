// SPDX-License-Identifier: GPL-2.0-only
// Modified by Church Broadcast Manager on 2026-12-18. Check default selection after filtering.
#include "platform-policy.hpp"

#include <cstdio>
#include <type_traits>

using namespace cbm;

static_assert(!std::is_convertible_v<AuthenticationRule, ApiRule>);
static_assert(!std::is_convertible_v<ApiRule, BrowserLinkRule>);
static_assert(!std::is_convertible_v<BrowserLinkRule, AuthenticationRule>);

int main()
{
	int total = 0;
	int failed = 0;
	auto check = [&](bool passed, const char *label) {
		++total;
		if (!passed) {
			std::fprintf(stderr, "FAIL %s\n", label);
			++failed;
		}
	};
	const auto &production = platformDefinitions();
	check(production.value("youtube").displayName == "YouTube", "YouTube definition");
	check(production.value("facebook").displayName == "Facebook", "Facebook definition");
	check(!production.contains("unknown"), "no fallback platform");
	const auto liveRules = streamingPolicies(production);
	check(liveRules.size() == 2, "only two platforms have streaming grants");
	check(liveRules.value("youtube").size() == 2, "only primary and backup");
	check(liveRules.value("facebook").size() == 1, "only Facebook ingest");

	auto extended = production;
	extended["extended"].displayName = "Future";
	extended["extended"].streaming = {{"video.example.invalid", 443, "/live", ""}};
	auto presets = streamingPresets(extended);
	check(presets.size() == 4, "additional platform appears without UI changes");
	extended["unverified"].displayName = "No rules";
	check(streamingPresets(extended).size() == 4, "no routes without streaming rules");
	extended["malformed"].streaming = {{"bad@host.invalid", 443, "/live", ""}};
	check(streamingPresets(extended).size() == 4, "invalid route excluded");
	extended["ambiguous"].streaming = extended.value("youtube").streaming;
	check(streamingPresets(extended).size() == 2, "ambiguous routes excluded");
	auto conflict = production;
	conflict["duplicate"].streaming.append(production.value("youtube").streaming.first());
	const auto filtered = streamingPresets(conflict);
	check(filtered.size() == 2 && filtered.last().platformId == "youtube" && !filtered.last().isDefault,
	      "ambiguous primary never promotes backup");

	auto checkDefaults = [&](const PlatformDefinition &platform) {
		check(platform.authentication.isEmpty(), "no authentication routes");
		check(platform.api.isEmpty(), "no API routes");
		check(platform.browserLinks.isEmpty(), "no browser links");
		const auto &flags = platform.capabilities;
		check(!flags.supportsScheduling, "scheduling disabled");
		check(!flags.supportsEarlyIngest, "early ingest disabled");
		check(!flags.supportsScheduledPublishing, "scheduled publishing disabled");
		check(!flags.supportsManualPublishing, "manual publishing disabled");
		check(!flags.supportsAutomaticTermination, "termination disabled");
	};
	for (const auto &platform : production)
		checkDefaults(platform);

	PlatformDefinitions synthetic;
	auto &future = synthetic["future"];
	checkDefaults(future);
	check(future.streaming.isEmpty(), "no streaming routes by default");
	future.displayName = QStringLiteral("Shared label");
	const QString host = QStringLiteral("ingest.example.test");
	const QString address = QStringLiteral("rtmps://ingest.example.test:443/live");
	future.authentication.append(AuthenticationRule{"POST", host, "/live"});
	check(future.api.isEmpty() && future.browserLinks.isEmpty(), "authentication grants no API or browser access");
	future.api.append(ApiRule{"GET", host, "/live"});
	check(future.browserLinks.isEmpty(), "API grants no browser access");
	future.browserLinks.append(BrowserLinkRule{host, "/live"});
	check(streamingPolicies(synthetic).isEmpty(), "HTTPS permissions grant no streaming access");

	future.streaming.append(EndpointRule{host, 443, "/live", ""});
	synthetic["second"].displayName = QStringLiteral("Shared label");
	synthetic[""].streaming.append(EndpointRule{host, 443, "/live", ""});
	const auto routes = streamingPolicies(synthetic);
	check(routes.size() == 1 && routes.contains("future"), "only explicitly configured platform IDs");
	check(validateEndpoint(routes, "future", address) == EndpointResult::Allowed, "synthetic platform route");
	check(validateEndpoint(routes, "second", address) == EndpointResult::UnverifiedPlatform, "no shared grants");
	check(validateEndpoint(routes, "unknown", address) == EndpointResult::UnverifiedPlatform, "unknown denied");
	check(validateEndpoint(routes, "Future", address) == EndpointResult::UnverifiedPlatform, "exact platform ID");
	check(validateEndpoint(routes, "future", "rtmp://ingest.example.test:443/live") ==
		      EndpointResult::UnsupportedProtocol,
	      "encrypted streaming required");

	// Offline fixtures from OBS Studio 33.0.2. Keep these independent of production grants.
	// https://github.com/obsproject/obs-studio/blob/33.0.2/plugins/rtmp-services/data/services.json
	// https://developers.google.com/youtube/v3/live/guides/rtmps-ingestion
	// https://developers.facebook.com/docs/live-video-api/guides/streaming/
	const QString primary = QStringLiteral("rtmps://a.rtmps.youtube.com:443/live2");
	const QString backup = QStringLiteral("rtmps://b.rtmps.youtube.com:443/live2?backup=1");
	const QString facebook = QStringLiteral("rtmps://rtmp-api.facebook.com:443/rtmp/");

	auto checkRoute = [&](const QString &platform, const QString &other, const QString &url) {
		using Result = EndpointResult;
		DestinationSelection first{platform};
		const DestinationSelection second{platform};
		check(!allowsStreaming(first, url), "approved route still disabled by default");
		first.enabled = true;
		check(allowsStreaming(first, url), "explicitly enabled destination");
		check(!allowsStreaming(second, url), "second destination remains disabled");
		check(!allowsStreaming({other, true}, url), "consent cannot override platform");
		check(!allowsStreaming(first, url + "/extra"), "consent cannot override route");
		first.enabled = false;
		check(!allowsStreaming(first, url), "revoked consent");
		check(validateEndpoint(liveRules, platform, url) == Result::Allowed, "exact catalog route");
		check(validateEndpoint(liveRules, other, url) == Result::UnauthorizedHost, "wrong platform");
		check(validateEndpoint(liveRules, platform, QString(url).replace(":443/", ".example.test:443/")) ==
			      Result::UnauthorizedHost,
		      "lookalike host");
		check(validateEndpoint(liveRules, platform, QString(url).replace(":443/", ":8443/")) ==
			      Result::UnauthorizedPort,
		      "wrong ingest port");
		check(validateEndpoint(liveRules, platform, QString(url).replace(":443/", ":443/extra/")) ==
			      Result::UnauthorizedPath,
		      "wrong ingest path");
		check(validateEndpoint(liveRules, platform, QString(url).replace("rtmps:", "rtmp:")) ==
			      Result::UnsupportedProtocol,
		      "plaintext downgrade");
	};
	checkRoute("youtube", "facebook", primary);
	checkRoute("youtube", "facebook", backup);
	checkRoute("facebook", "youtube", facebook);
	check(validateEndpoint(liveRules, "youtube", primary + "?backup=1") == EndpointResult::UnauthorizedQuery,
	      "backup flag on primary");
	check(validateEndpoint(liveRules, "youtube", backup.section('?', 0, 0)) == EndpointResult::UnauthorizedQuery,
	      "missing backup flag");
	check(validateEndpoint(liveRules, "youtube", backup.chopped(1) + "0") == EndpointResult::UnauthorizedQuery,
	      "changed backup flag");
	check(validateEndpoint(liveRules, "youtube", backup + "&backup=1") == EndpointResult::UnauthorizedQuery,
	      "duplicate backup flag");
	check(validateEndpoint(liveRules, "youtube", backup + "&extra=1") == EndpointResult::UnauthorizedQuery,
	      "additional backup parameter");
	check(validateEndpoint(liveRules, "facebook", facebook + "?backup=1") == EndpointResult::UnauthorizedQuery,
	      "YouTube parameter on Facebook");
	check(validateEndpoint(liveRules, "facebook", facebook.chopped(1)) == EndpointResult::UnauthorizedPath,
	      "Facebook trailing slash required");
	check(!allowsStreaming({"unknown", true}, primary), "unknown platform denied even when enabled");

	std::printf("%d cases, %d failures\n", total, failed);
	return failed == 0 ? 0 : 1;
}
