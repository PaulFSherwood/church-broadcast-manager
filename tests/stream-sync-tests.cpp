// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-20. In-memory settings and simulated events only.
#include "stream-sync.hpp"

#include <cstdio>
#include <cstdlib>
#include <functional>

namespace {
using namespace cbm;
using Attempt = StreamSync::Attempt;
using Result = StreamSync::Result;
using Cycle = StreamSync::Cycle;

int checks = 0;
void check(bool ok, const char *description)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Failed: %s\n", description);
		std::exit(EXIT_FAILURE);
	}
}

struct Fixture {
	StreamSync sync;
	OBSDataAutoRelease profile = obs_data_create();
	OBSDataArrayAutoRelease rows = obs_data_array_create();
	OBSDataAutoRelease first = obs_data_create();
	OBSDataAutoRelease second = obs_data_create();
	quint64 generation = 1;
	bool active = true;
	bool credentials = true;
	bool transport = true;
	int reviews = 0, starts = 0, configurations = 0;
	std::function<void()> duringReview, duringConfigure, duringStart;

	Fixture()
	{
		const char *route = "rtmps://a.rtmps.youtube.com:443/live2";
		obs_data_set_array(profile, "outputs", rows);
		obs_data_array_push_back(rows, first);
		obs_data_array_push_back(rows, second);
		editDestination(first, "First", route, "synthetic-one");
		editDestination(second, "Second", route, "synthetic-two");
		check(setEnabled(first, true) && setEnabled(second, true), "authorize synthetic destinations");
	}

	StreamSync::Live view() const { return {generation, profile.Get(), active}; }

	Cycle prepare() { return sync.prepare(generation, profile, {ticketFor(first), ticketFor(second)}); }

	Attempt single()
	{
		const auto cycle = sync.prepare(generation, profile, {ticketFor(first)});
		const auto ready = sync.takeReady(cycle, view());
		check(ready.size() == 1, "one selected destination");
		return ready.front();
	}

	Result dispatch(const Attempt &attempt)
	{
		return sync.dispatch(
			attempt, [&] { return view(); },
			[&](const DestinationTicket &ticket) {
				++reviews;
				OBSDataAutoRelease settings;
				auto live = resolveDestination(rows, ticket);
				if (live && credentials) {
					settings = obs_data_create();
					obs_data_apply(settings, live);
				}
				if (duringReview)
					duringReview();
				return settings;
			},
			[&](int count, int delay) {
				check(count == 0 && delay == 0, "implicit retries disabled");
				++configurations;
				if (duringConfigure)
					duringConfigure();
			},
			[&] {
				++starts;
				if (duringStart)
					duringStart();
				return transport;
			});
	}
};

void sequencing()
{
	Fixture f;
	check(f.sync.takeReady(0, f.view()).empty(), "unmatched STARTED ignored");
	auto cycle = f.sync.prepare(f.generation, f.profile, {});
	check(!f.prepare() && f.sync.takeReady(cycle, f.view()).empty(), "cannot arm an empty selection midstream");
	check(f.sync.cancel(cycle).empty(), "no output to stop");
	cycle = f.prepare();
	check(f.sync.cancel(cycle).empty() && f.sync.takeReady(cycle, f.view()).empty(), "failed native start");
	cycle = f.prepare();
	f.active = false;
	check(f.sync.takeReady(cycle, f.view()).empty(), "inactive native output");
	f.active = true;
	check(f.sync.takeReady(cycle, f.view()).empty() && f.sync.cancel(cycle).empty(), "no late retry");
	auto ticket = ticketFor(f.first);
	cycle = f.sync.prepare(f.generation, f.profile, {ticket, ticket, {}});
	check(!f.prepare(), "duplicate STARTING cannot change selection");
	check(f.sync.takeReady(cycle - 1, f.view()).empty(), "old STARTED ignored");
	const auto ready = f.sync.takeReady(cycle, f.view());
	check(ready.size() == 1 && f.sync.takeReady(cycle, f.view()).empty(), "deduplicate selection and STARTED");
	auto altered = ready.front();
	altered.ticket = ticketFor(f.second);
	check(f.dispatch(altered) == Result::Blocked, "cannot substitute an unselected authorized destination");
	f.duringReview = [&] { check(f.dispatch(ready.front()) == Result::Blocked, "recursive dispatch blocked"); };
	check(f.dispatch(ready.front()) == Result::Started && f.dispatch(ready.front()) == Result::Blocked, "start once");
	check(f.reviews == 1 && f.configurations == 1 && f.starts == 1, "one review and one transport attempt");
	auto stops = f.sync.cancel(cycle);
	check(stops.size() == 1 && stops.front().ticket.destination == ticket.destination, "stop exactly the owned destination");
	check(f.sync.cancel(cycle).empty(), "duplicate STOPPED ignored");
}

void independentOutputs()
{
	Fixture f;
	auto cycle = f.prepare();
	auto ready = f.sync.takeReady(cycle, f.view());
	check(ready.size() == 2, "two eligible outputs");
	f.transport = false;
	check(f.dispatch(ready[0]) == Result::Failed && f.dispatch(ready[0]) == Result::Blocked, "failed start cannot retry");
	f.transport = true;
	check(f.dispatch(ready[1]) == Result::Started, "other output starts");
	auto stops = f.sync.cancel(cycle);
	check(stops.size() == 1 && stops[0].ticket.destination == ready[1].ticket.destination, "failed start never owned");
	const auto draining = stops.front();
	cycle = f.prepare();
	ready = f.sync.takeReady(cycle, f.view());
	check(ready.size() == 1 && ready.front().ticket.destination == ticketFor(f.first).destination, "draining output reserved");
	f.sync.finished(draining);
	check(f.sync.cancel(cycle).empty(), "no catch-up start after drain");
	cycle = f.prepare();
	ready = f.sync.takeReady(cycle, f.view());
	check(ready.size() == 2 && f.dispatch(ready[0]) == Result::Started && f.dispatch(ready[1]) == Result::Started,
	      "both start on a fresh cycle");
	f.sync.finished(draining);
	check(f.sync.cancel(draining.cycle).empty(), "stale stop cannot cancel a newer cycle");
	check(f.sync.stopOne(ready[0]) && !f.sync.stopOne(ready[0]), "independent stop issued once");
	stops = f.sync.cancel(cycle);
	check(stops.size() == 1 && stops[0].ticket.destination == ready[1].ticket.destination, "stop remaining peer only");

	Fixture peer;
	cycle = peer.prepare();
	ready = peer.sync.takeReady(cycle, peer.view());
	check(ready.size() == 2 && peer.dispatch(ready[0]) == Result::Started && peer.dispatch(ready[1]) == Result::Started,
	      "two live peers");
	peer.sync.finished(ready[0]);
	stops = peer.sync.cancel(cycle);
	check(stops.size() == 1 && stops[0].ticket.destination == ready[1].ticket.destination, "asynchronous failure isolated");
}

void authorization()
{
	Fixture f;
	const auto initial = ticketFor(f.first);
	setEnabled(f.first, false);
	auto cycle = f.sync.prepare(f.generation, f.profile, {initial, ticketFor(f.second)});
	setEnabled(f.first, true);
	setEnabled(f.second, false);
	check(f.sync.takeReady(cycle, f.view()).empty(), "disabled before selection or before STARTED");
	check(f.sync.cancel(cycle).empty(), "no unauthorized stop");
	setEnabled(f.second, true);
	cycle = f.prepare();
	const auto ready = f.sync.takeReady(cycle, f.view());
	check(ready.size() == 2, "fresh grants selected");
	f.credentials = false;
	check(f.dispatch(ready[0]) == Result::Blocked && !f.configurations, "unavailable credentials fail closed");
	f.credentials = true;
	check(f.dispatch(ready[1]) == Result::Started && f.starts == 1, "denial leaves peer eligible");

	for (const bool alias : {false, true}) {
		Fixture duplicate;
		auto id = QUuid(ticketFor(duplicate.first).destination);
		auto text = id.toByteArray(alias ? QUuid::WithoutBraces : QUuid::WithBraces);
		obs_data_set_string(duplicate.second, "cbm_id", text.constData());
		setEnabled(duplicate.second, true);
		cycle = duplicate.prepare();
		check(duplicate.sync.takeReady(cycle, duplicate.view()).empty(), "ambiguous UUID denied");
	}

	Fixture removed;
	const auto pending = removed.single();
	obs_data_array_erase(removed.rows, 0);
	check(removed.dispatch(pending) == Result::Blocked && removed.reviews == 0, "removed before credential lookup");

	Fixture stale;
	cycle = stale.prepare();
	++stale.generation;
	check(stale.sync.takeReady(cycle, stale.view()).empty(), "changed profile before STARTED");

	Fixture missing;
	cycle = missing.sync.prepare(missing.generation, nullptr, {ticketFor(missing.first)});
	check(missing.sync.takeReady(cycle, missing.view()).empty(), "cannot restore a missing profile midstream");

	Fixture collision;
	editDestination(collision.second, "First", server(collision.second), "synthetic");
	check(setEnabled(collision.second, true), "second valid grant with ambiguous name");
	cycle = collision.prepare();
	check(collision.sync.takeReady(cycle, collision.view()).empty(), "ambiguous names rejected by existing policy");
}

void stopAll()
{
	Fixture f;
	const auto cycle = f.prepare();
	const auto ready = f.sync.takeReady(cycle, f.view());
	check(ready.size() == 2 && f.dispatch(ready[0]) == Result::Started && f.dispatch(ready[1]) == Result::Started,
	      "two authorized starts");
	clearAuthorizations(f.profile);
	const auto stops = f.sync.cancel(cycle);
	check(stops.size() == 2 && stops[0].ticket.destination == ready[0].ticket.destination &&
	      stops[1].ticket.destination == ready[1].ticket.destination, "stop all owned outputs after revocation");
	check(f.sync.cancel(cycle).empty(), "stop all only once");

	Fixture partial;
	const auto next = partial.prepare();
	const auto batch = partial.sync.takeReady(next, partial.view());
	check(batch.size() == 2 && partial.dispatch(batch[0]) == Result::Started, "first started before cancellation");
	partial.duringReview = [&] {
		auto requests = partial.sync.cancel(next);
		check(requests.size() == 1 && requests.front().ticket.destination == batch[0].ticket.destination,
		      "cancel running peer during second review");
	};
	check(partial.dispatch(batch[1]) == Result::Blocked && partial.starts == 1, "pending peer cannot start after stop");
}

void interruptions()
{
	auto denyDuringReview = [](auto change, const char *reason) {
		Fixture f;
		const auto attempt = f.single();
		f.duringReview = [&] { change(f, attempt); };
		check(f.dispatch(attempt) == Result::Blocked && !f.starts && !f.configurations, reason);
	};
	denyDuringReview([](Fixture &f, const Attempt &) { ++f.generation; }, "profile transition");
	denyDuringReview([](Fixture &f, const Attempt &) { f.active = false; }, "native output ended");
	denyDuringReview([](Fixture &f, const Attempt &) { setEnabled(f.first, false); }, "authorization revoked");
	denyDuringReview([](Fixture &f, const Attempt &) { setEnabled(f.first, true); }, "replacement approval cannot revive old ticket");
	denyDuringReview([](Fixture &f, const Attempt &) { obs_data_set_string(f.first, "stream_key", "synthetic-change"); },
			 "key replaced");
	denyDuringReview([](Fixture &f, const Attempt &) { obs_data_set_string(f.first, "stream_server", "rtmp://invalid.test/live"); },
			 "unapproved route");
	denyDuringReview([](Fixture &f, const Attempt &) { obs_data_set_int(f.first, "bitrate", 123); }, "settings changed");
	denyDuringReview([](Fixture &f, const Attempt &a) { check(!f.sync.stopOne(a), "no handle during review"); },
			 "individual stop during lookup");
	denyDuringReview([](Fixture &f, const Attempt &a) {
		check(f.sync.cancel(a.cycle).empty(), "invalidate before stop");
		check(f.prepare() != a.cycle, "rapid restart gets a new cycle");
	}, "old review cannot resume in a new cycle");

	Fixture last;
	auto attempt = last.single();
	last.duringConfigure = [&] { setEnabled(last.first, false); };
	check(last.dispatch(attempt) == Result::Blocked && !last.starts, "final authorization check before transport");

	Fixture late;
	attempt = late.single();
	late.duringStart = [&] { check(late.sync.cancel(attempt.cycle).empty(), "no handle until start returns"); };
	check(late.dispatch(attempt) == Result::StopRequired, "late successful start requires immediate stop");
	check(!late.sync.stopOne(attempt) && late.sync.cancel(attempt.cycle).empty(), "no duplicate late stop");
}
} // namespace

int main()
{
	sequencing();
	independentOutputs();
	authorization();
	stopAll();
	interruptions();
	std::printf("Passed %d offline synchronization checks\n", checks);
}
