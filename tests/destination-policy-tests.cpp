// SPDX-License-Identifier: GPL-2.0-only
#include "destination-policy.hpp"
#include <cstdio>

int main()
{
	using namespace cbm;
	int cases = 0, failures = 0;
	auto check = [&](bool pass, const char *label) {
		++cases;
		if (!pass) {
			++failures;
			fprintf(stderr, "Failed: %s\n", label);
		}
	};
	const char *route = "rtmps://a.rtmps.youtube.com:443/live2";
	OBSDataAutoRelease profile = obs_data_create();
	OBSDataArrayAutoRelease rows = obs_data_array_create();
	obs_data_set_array(profile, "outputs", rows);
	OBSDataAutoRelease first = obs_data_create();
	OBSDataAutoRelease second = obs_data_create();
	obs_data_array_push_back(rows, first);
	obs_data_array_push_back(rows, second);
	obs_data_set_string(first, "name", "First");
	obs_data_set_string(first, "server", route);
	obs_data_set_string(first, "key", "synthetic");
	obs_data_set_int(first, "bitrate", 5000);
	obs_data_set_bool(first, "enabled", true);
	check(ticketFor(first).activation.isEmpty(), "legacy flag does not grant consent");
	editDestination(second, "Second", route, "synthetic2");
	check(ticketFor(second).activation.isEmpty(), "new destination disabled");
	check(setEnabled(first, true), "activate legacy destination explicitly");
	auto pending = ticketFor(first);
	OBSDataAutoRelease disk = obs_data_create();
	obs_data_apply(disk, profile);
	clearAuthorizations(disk);
	OBSDataArrayAutoRelease clean = obs_data_get_array(disk, "outputs");
	OBSDataAutoRelease stored = obs_data_array_item(clean, 0);
	check(!resolveDestination(clean, pending) && !obs_data_has_user_value(stored, "cbm_activation") &&
	      !obs_data_has_user_value(stored, "cbm_binding"), "saved settings contain no grant");
	check(obs_data_get_int(stored, "bitrate") == 5000 && !strcmp(streamKey(stored), "synthetic"),
	      "saving preserves destination data");
	obs_data_set_bool(stored, "enabled", true);
	obs_data_set_string(stored, "cbm_activation", pending.activation.toUtf8().constData());
	check(!resolveDestination(clean, pending), "copied activation ID insufficient");
	obs_data_set_string(stored, "cbm_binding", obs_data_get_string(first, "cbm_binding"));
	clearAuthorizations(disk);
	OBSDataArrayAutoRelease loaded = obs_data_get_array(disk, "outputs");
	check(!resolveDestination(loaded, pending), "full grant replay rejected at profile load");
	auto altered = copyDestinations(rows, false);
	OBSDataAutoRelease changed = obs_data_array_item(altered, 0);
	check(resolveDestination(altered, pending) == changed.Get(), "draft copy preserves consent");
	auto tamper = [&](const char *field, const char *value) {
		obs_data_set_string(changed, field, value);
		check(!resolveDestination(altered, pending) && ticketFor(changed).activation.isEmpty(), field);
		obs_data_apply(changed, first);
		check(resolveDestination(altered, pending) == changed.Get(), "restoring settings restores exact binding");
	};
	tamper("name", "Changed");
	tamper("server", "rtmps://b.rtmps.youtube.com:443/live2?backup=1");
	tamper("key", "changed");
	tamper("cbm_platform", "facebook");
	tamper("cbm_activation", "{11111111-1111-4111-8111-111111111111}");
	tamper("cbm_id", "{11111111-1111-4111-8111-111111111111}");
	tamper("cbm_binding", "forged");
	obs_data_set_int(changed, "bitrate", 6000);
	check(!resolveDestination(altered, pending), "encoder changes invalidate authorization");
	obs_data_apply(changed, first);
	obs_data_set_bool(changed, "expanded", true);
	check(resolveDestination(altered, pending) == changed.Get(), "display expansion preserves consent");
	check(resolveDestination(rows, pending) == first.Get(), "resolve first");
	check(ticketFor(second).activation.isEmpty(), "independent defaults");
	OBSDataAutoRelease encoder = obs_data_create();
	obs_data_set_string(encoder, "preset", "initial");
	obs_data_set_obj(second, "video_encoder_settings", encoder);
	setEnabled(second, true);
	const auto initial = ticketFor(second);
	obs_data_set_string(encoder, "preset", "changed");
	check(!initial.activation.isEmpty() && !resolveDestination(rows, initial), "nested setting tampering denied");
	setEnabled(second, true);
	auto other = ticketFor(second);
	OBSDataAutoRelease reload = obs_data_create_from_json(obs_data_get_json(profile));
	OBSDataArrayAutoRelease restored = obs_data_get_array(reload, "outputs");
	auto saved = resolveDestination(restored, pending);
	check(saved && obs_data_get_int(saved, "bitrate") == 5000 && !strcmp(streamKey(saved), "synthetic"), "save and reload");
	check(matchesReviewedDestination(saved, first), "matching external settings");
	obs_data_set_string(saved, "stream_key", "external-change");
	check(!matchesReviewedDestination(saved, first), "external key changed");
	check(!resolveDestination(restored, pending), "modern key override rejected before preparation");
	obs_data_erase(saved, "stream_key");
	obs_data_set_string(saved, "stream_server", "rtmps://b.rtmps.youtube.com:443/live2?backup=1");
	check(!matchesReviewedDestination(saved, first), "external route changed");
	check(!resolveDestination(restored, pending), "modern endpoint override rejected before preparation");
	// Simulate repeated dispatch through the production gate without network I/O.
	int starts = 0;
	int configurations = 0;
	bool retriesDisabled = false;
	bool transportResult = true;
	auto attempt = [&] {
		retriesDisabled = false;
		return startAuthorizedAttempt(
			reload, pending, first,
			[&](int count, int seconds) {
				++configurations;
				retriesDisabled = count == 0 && seconds == 0;
			},
			[&] {
				++starts;
				return retriesDisabled && transportResult;
			});
	};
	check(!attempt(), "changed approved route blocked before dispatch");
	obs_data_erase(saved, "stream_server");
	check(attempt() && starts == 1, "implicit reconnect disabled before start");
	transportResult = false;
	check(!attempt() && starts == 2, "failed transport result propagated");
	transportResult = true;
	check(attempt() && starts == 3 && configurations == 3, "controlled retry checks current authorization");
	obs_data_set_string(saved, "stream_key", "changed");
	check(!attempt(), "key changed during preparation");
	obs_data_erase(saved, "stream_key");
	obs_data_set_string(saved, "stream_server", "rtmp://unapproved.invalid/live");
	check(!attempt(), "unapproved retry route denied");
	obs_data_erase(saved, "stream_server");
	setEnabled(saved, false);
	check(!attempt(), "disabled before retry");
	setEnabled(saved, true);
	check(!attempt(), "old retry denied after reactivation");
	obs_data_array_erase(restored, 0);
	check(!attempt() && starts == 3 && configurations == 3, "removed destination cannot reach transport");

	auto imported = copyDestinations(rows, true);
	check(!resolveDestination(imported, pending), "import drops consent");
	auto draft = copyDestinations(rows, false);
	auto edited = resolveDestination(draft, pending);
	setEnabled(edited, false);
	check(!matchesReviewedDestination(first, edited), "stale vertical response after disable");
	check(!resolveDestination(draft, pending), "disabled draft rejects pending work");
	check(resolveDestination(rows, pending) == first.Get(), "cancel preserves original");
	setEnabled(first, false);
	check(!resolveDestination(rows, pending), "disabled before dispatch");
	check(resolveDestination(rows, other) == second.Get(), "other account still enabled");
	OBSDataAutoRelease disabled = obs_data_create_from_json(obs_data_get_json(profile));
	OBSDataArrayAutoRelease after = obs_data_get_array(disabled, "outputs");
	check(!resolveDestination(after, pending), "disable persisted");
	setEnabled(first, true);
	auto fresh = ticketFor(first);
	check(fresh.destination == pending.destination && !resolveDestination(rows, pending), "reactivation rejects stale retry");
	check(resolveDestination(rows, fresh) == first.Get(), "fresh activation");
	editDestination(first, "First", route, "changed");
	check(!resolveDestination(rows, fresh), "key edit revokes");
	setEnabled(first, true);
	editDestination(first, "First", "rtmps://b.rtmps.youtube.com:443/live2?backup=1", "changed");
	check(ticketFor(first).activation.isEmpty(), "approved route change revokes");
	editDestination(first, "First", "rtmps://unapproved.invalid/live", "changed");
	check(!setEnabled(first, true), "unapproved endpoint");
	editDestination(first, "First", route, "");
	check(!setEnabled(first, true), "empty key never falls back to legacy value");
	editDestination(first, "First", route, "changed");
	setEnabled(first, true);
	fresh = ticketFor(first);
	obs_data_array_erase(rows, 0);
	OBSDataAutoRelease updated = obs_data_create_from_json(obs_data_get_json(profile));
	OBSDataArrayAutoRelease remaining = obs_data_get_array(updated, "outputs");
	check(!resolveDestination(remaining, fresh) && resolveDestination(remaining, other), "removal persisted");
	check(!resolveDestination(rows, fresh), "removed before dispatch");
	OBSDataAutoRelease replacement = obs_data_create();
	editDestination(replacement, "First", route, "changed");
	setEnabled(replacement, true);
	obs_data_array_push_back(rows, replacement);
	check(!resolveDestination(rows, fresh), "same name replacement");
	obs_data_array_push_back(rows, first);
	check(!resolveDestination(rows, fresh), "duplicate name");
	obs_data_array_push_back(rows, second);
	check(!resolveDestination(rows, other), "duplicate ID");
	printf("%d destination checks, %d failures\n", cases, failures);
	return failures != 0;
}
