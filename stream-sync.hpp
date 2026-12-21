// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-20. Offline coordination of manual stream events.
#pragma once

#include "destination-policy.hpp"

#include <QScopeGuard>
#include <QUuid>
#include <algorithm>
#include <vector>

namespace cbm {

// All calls run on one thread. A review (confirmation or credential lookup) can
// process nested events. Keep only tickets across that wait, never rows or keys.
class StreamSync {
public:
	StreamSync() = default;
	StreamSync(const StreamSync &) = delete;
	StreamSync &operator=(const StreamSync &) = delete;

	using Cycle = quint64;
	struct Attempt {
		Cycle cycle;
		DestinationTicket ticket;
	};
	struct Live {
		quint64 generation;
		obs_data_t *profile;
		bool nativeActive;
	};
	enum class Result { Blocked, Failed, Started, StopRequired };

	// STARTING. Pass an empty selection when synchronization is not armed.
	// A duplicate notification cannot replace the original selection.
	[[nodiscard]] Cycle prepare(quint64 generation, obs_data_t *profile, const std::vector<DestinationTicket> &selected)
	{
		if (phase != Phase::Idle)
			return 0;
		phase = Phase::Waiting;
		profileGeneration = generation;
		++cycle;
		for (const auto &ticket : selected) {
			if (eligible(profile, ticket) && !containsDestination(pending, ticket))
				pending.push_back({cycle, ticket});
		}
		return cycle;
	}

	// STARTED. Consume this event before the caller begins any nested work.
	std::vector<Attempt> takeReady(Cycle source, Live live)
	{
		if (source != cycle || phase != Phase::Waiting)
			return {};
		phase = Phase::Running;
		if (!current(source, live))
			pending.clear();
		pending.erase(std::remove_if(pending.begin(), pending.end(), [&](const Attempt &attempt) {
			return !eligible(live.profile, attempt.ticket);
		}), pending.end());
		return pending;
	}

	// review returns detached, reviewed settings only after successful credential
	// verification and confirmation. Supply a fresh live view after it returns.
	// The last two callbacks are synchronous, as in startAuthorizedAttempt.
	template<typename Current, typename Review, typename Configure, typename Start>
	[[nodiscard]] Result dispatch(const Attempt attempt, Current view, Review review, Configure configure, Start start)
	{
		if (phase != Phase::Running || !consume(pending, attempt))
			return Result::Blocked;
		const auto before = view();
		if (!current(attempt.cycle, before) || !eligible(before.profile, attempt.ticket))
			return Result::Blocked;

		// Reserve the destination while a nested event can cancel this review
		// or begin a new cycle. No iterator survives a callback.
		inFlight.push_back({attempt, false});
		const auto release = qScopeGuard([&] { discard(inFlight, attempt); });
		auto reviewed = review(attempt.ticket);
		const auto after = view();
		if (!reviewed || !canStart(attempt, after))
			return Result::Blocked;

		bool attempted = false;
		const bool started = startAuthorizedAttempt(after.profile, attempt.ticket, reviewed, configure, [&] {
			const auto live = view();
			if (!canStart(attempt, live))
				return false;
			attempted = true;
			return start();
		});
		if (!started)
			return attempted ? Result::Failed : Result::Blocked;

		// A nested stop during start could not see this output. The caller must
		// stop that exact handle immediately and acknowledge its eventual end.
		const auto live = view();
		const bool keep = canStart(attempt, live);
		owned.push_back({attempt, !keep});
		return keep ? Result::Started : Result::StopRequired;
	}

	// STOPPING, STOPPED, failed native start or profile detachment. Invalidate
	// outstanding reviews before returning each owned stop request exactly once.
	[[nodiscard]] std::vector<Attempt> cancel(Cycle source)
	{
		if (phase == Phase::Idle || source != cycle)
			return {};
		phase = Phase::Idle;
		pending.clear();
		std::vector<Attempt> stops;
		for (auto &entry : owned) {
			if (entry.attempt.cycle == source && !entry.stopping) {
				entry.stopping = true;
				stops.push_back(entry.attempt);
			}
		}
		return stops;
	}

	// One destination can stop or fail independently. Retain its reservation
	// until the matching output actually ends, even across a rapid restart.
	[[nodiscard]] bool stopOne(const Attempt &attempt)
	{
		if (consume(pending, attempt))
			return false; // No output was started.
		for (auto &entry : inFlight) {
			if (same(entry.attempt, attempt)) {
				entry.stopping = true;
				return false;
			}
		}
		for (auto &entry : owned) {
			if (same(entry.attempt, attempt) && !entry.stopping) {
				entry.stopping = true;
				return true;
			}
		}
		return false;
	}

	void finished(const Attempt &attempt) { discard(owned, attempt); }

private:
	enum class Phase { Idle, Waiting, Running };
	struct Output {
		Attempt attempt;
		bool stopping;
	};
	Phase phase = Phase::Idle;
	Cycle cycle = 0;
	quint64 profileGeneration = 0;
	std::vector<Attempt> pending;
	std::vector<Output> inFlight;
	std::vector<Output> owned;

	static void discard(std::vector<Output> &list, const Attempt &attempt)
	{
		list.erase(std::remove_if(list.begin(), list.end(), [&](const Output &entry) {
			return same(entry.attempt, attempt);
		}), list.end());
	}

	bool current(Cycle source, Live live) const
	{
		return phase == Phase::Running && source == cycle && live.generation == profileGeneration &&
		       live.profile && live.nativeActive;
	}

	static bool same(const Attempt &a, const Attempt &b)
	{
		return a.cycle == b.cycle && a.ticket.destination == b.ticket.destination &&
		       a.ticket.activation == b.ticket.activation;
	}

	static bool consume(std::vector<Attempt> &list, const Attempt &attempt)
	{
		const auto it = std::find_if(list.begin(), list.end(), [&](const Attempt &item) { return same(item, attempt); });
		if (it == list.end())
			return false;
		list.erase(it);
		return true;
	}

	static bool containsDestination(const std::vector<Attempt> &list, const DestinationTicket &ticket)
	{
		return std::any_of(list.begin(), list.end(), [&](const Attempt &item) {
			return QUuid(item.ticket.destination) == QUuid(ticket.destination);
		});
	}

	bool canStart(const Attempt &attempt, Live live) const
	{
		return current(attempt.cycle, live) && eligible(live.profile, attempt.ticket, attempt.cycle);
	}

	bool eligible(obs_data_t *profile, const DestinationTicket &ticket, Cycle self = 0) const
	{
		const QUuid id(ticket.destination);
		if (!profile || id.isNull())
			return false;
		for (const auto &entry : inFlight)
			if (QUuid(entry.attempt.ticket.destination) == id && (entry.attempt.cycle != self || entry.stopping))
				return false;
		for (const auto &entry : owned)
			if (QUuid(entry.attempt.ticket.destination) == id)
				return false;
		OBSDataArrayAutoRelease rows = obs_data_get_array(profile, "outputs");
		if (!resolveDestination(rows, ticket))
			return false;
		// The same UUID can also be spelled without braces or in another case.
		for (size_t i = 0; i < obs_data_array_count(rows); ++i) {
			OBSDataAutoRelease row = obs_data_array_item(rows, i);
			const auto other = QString::fromUtf8(obs_data_get_string(row, "cbm_id"));
			if (other != ticket.destination && QUuid(other) == id)
				return false;
		}
		return true;
	}
};

} // namespace cbm
