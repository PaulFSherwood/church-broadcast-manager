// SPDX-License-Identifier: GPL-2.0-only
// Modified by Church Broadcast Manager on 2026-12-18. Preserve the configured default through route filtering.
#include "platform-policy.hpp"
#include <QStringList>

namespace cbm {

const PlatformDefinitions &platformDefinitions()
{
	// Streaming only. Approval of a route never enables a destination.
	// https://github.com/obsproject/obs-studio/blob/33.0.2/plugins/rtmp-services/data/services.json
	static const PlatformDefinitions definitions = [] {
		PlatformDefinitions platforms;
		auto &youtube = platforms[QStringLiteral("youtube")];
		youtube.displayName = QStringLiteral("YouTube");
		youtube.streaming = {{"a.rtmps.youtube.com", 443, "/live2", ""},
				     {"b.rtmps.youtube.com", 443, "/live2", "backup=1"}};

		auto &facebook = platforms[QStringLiteral("facebook")];
		facebook.displayName = QStringLiteral("Facebook");
		facebook.streaming = {{"rtmp-api.facebook.com", 443, "/rtmp/", ""}};
		return platforms;
	}();
	return definitions;
}

PlatformPolicies streamingPolicies(const PlatformDefinitions &definitions)
{
	PlatformPolicies policies;
	for (auto it = definitions.cbegin(); it != definitions.cend(); ++it) {
		if (!it.key().isEmpty() && !it.value().streaming.isEmpty())
			policies.insert(it.key(), it.value().streaming);
	}
	return policies;
}

QList<StreamingPreset> streamingPresets(const PlatformDefinitions &definitions)
{
	const auto policies = streamingPolicies(definitions);
	QStringList ids = policies.keys();
	ids.sort();
	QList<StreamingPreset> presets;
	QHash<QString, int> occurrences;
	for (const auto &id : ids) {
		const auto &rules = policies[id];
		for (qsizetype index = 0; index < rules.size(); ++index) {
			const auto &rule = rules[index];
			auto address = QStringLiteral("rtmps://") + rule.host + ":" + QString::number(rule.port) + rule.path;
			if (!rule.query.isEmpty())
				address += "?" + rule.query;
			if (validateEndpoint(policies, id, address) == EndpointResult::Allowed) {
				presets.append({id, address, index == 0});
				++occurrences[address];
			}
		}
	}
	// A stored URL must resolve to exactly one platform.
	presets.removeIf([&](const StreamingPreset &preset) { return occurrences.value(preset.address) != 1; });
	return presets;
}

bool allowsStreaming(const DestinationSelection &destination, const QString &address)
{
	if (!destination.enabled)
		return false;
	static const auto routes = streamingPolicies(platformDefinitions());
	return validateEndpoint(routes, destination.platformId, address) == EndpointResult::Allowed;
}

} // namespace cbm
