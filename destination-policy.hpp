// SPDX-License-Identifier: GPL-2.0-only
// Modified by Church Broadcast Manager on 2026-12-19. Identify disabled destinations.
#pragma once

#include <obs.hpp>
#include <QString>

namespace cbm {

// Pending work retains these IDs only. Resolve against current settings
// on the UI thread immediately before every start or retry.
struct DestinationTicket {
	QString destination;
	QString activation;
};

const char *server(obs_data_t *row);
const char *streamKey(obs_data_t *row);
QString destinationPlatform(obs_data_t *row);
bool hasCredential(obs_data_t *row);
bool ensureDestinationId(obs_data_t *row);
void clearAuthorizations(obs_data_t *profile);
bool configured(obs_data_t *row);
bool setEnabled(obs_data_t *row, bool enabled);
void editDestination(obs_data_t *row, const QString &name, const QString &address, const QString &key);
DestinationTicket ticketFor(obs_data_t *row);
OBSDataAutoRelease resolveDestination(obs_data_array_t *rows, const DestinationTicket &ticket);
bool matchesReviewedDestination(obs_data_t *live, obs_data_t *reviewed);
OBSDataArrayAutoRelease copyDestinations(obs_data_array_t *rows, bool importing);

// One attempt per call. A future retry controller must submit the original
// ticket through StartOutput again, rebuilding the output from current settings.
template<typename ConfigureRetries, typename Start>
bool startAuthorizedAttempt(obs_data_t *profile, const DestinationTicket &ticket, obs_data_t *prepared,
			    ConfigureRetries configureRetries, Start start)
{
	if (!profile || !prepared)
		return false;

	OBSDataArrayAutoRelease rows = obs_data_get_array(profile, "outputs");
	auto live = resolveDestination(rows, ticket);
	if (!matchesReviewedDestination(live, prepared))
		return false;

	configureRetries(0, 0);
	return start();
}

} // namespace cbm
