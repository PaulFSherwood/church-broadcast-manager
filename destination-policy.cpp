// SPDX-License-Identifier: GPL-2.0-only
// Modified by Church Broadcast Manager on 2026-12-19. Separate permanent IDs from activation.
#include "destination-policy.hpp"
#include "platform-policy.hpp"

#include <QJsonDocument>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>
#include <QUuid>
#include <cstring>
#include <utility>

namespace cbm {

const char *server(obs_data_t *row)
{
	return obs_data_get_string(row, obs_data_has_user_value(row, "stream_server") ? "stream_server" : "server");
}

const char *streamKey(obs_data_t *row)
{
	return obs_data_get_string(row, obs_data_has_user_value(row, "stream_key") ? "stream_key" : "key");
}

bool hasCredential(obs_data_t *row)
{
	return obs_data_get_bool(row, "cbm_available") || *obs_data_get_string(row, "cbm_draft") ||
	       !QString::fromUtf8(streamKey(row)).trimmed().isEmpty();
}

QString destinationPlatform(obs_data_t *row)
{
	if (QString::fromUtf8(obs_data_get_string(row, "name")).trimmed().isEmpty())
		return {};

	const auto address = QString::fromUtf8(server(row));
	const auto &platforms = platformDefinitions();
	QString match;
	for (auto it = platforms.cbegin(); it != platforms.cend(); ++it) {
		if (allowsStreaming({it.key(), true}, address)) {
			if (!match.isEmpty())
				return {};
			match = it.key();
		}
	}
	return match;
}

bool configured(obs_data_t *row)
{
	return hasCredential(row) && !destinationPlatform(row).isEmpty();
}

// The session tag is independent of durable approval. Never serialize key bytes to JSON.
static QByteArray binding(obs_data_t *row)
{
	static const QByteArray sessionKey = [] {
		quint32 words[8];
		QRandomGenerator::system()->fillRange(words);
		return QByteArray(reinterpret_cast<const char *>(words), sizeof(words));
	}();

	OBSDataAutoRelease copy = obs_data_create();
	obs_data_apply(copy, row);
	obs_data_erase(copy, "cbm_binding");
	obs_data_erase(copy, "expanded");
	obs_data_erase(copy, "stream_key");
	obs_data_erase(copy, "key");
	const char *json = obs_data_get_json(copy);
	if (!json || !*json)
		return {};
	// OBS can reorder fields when applying settings to an existing object.
	const auto document = QJsonDocument::fromJson(json);
	if (!document.isObject())
		return {};
	auto payload = document.toJson(QJsonDocument::Compact);
	for (auto field : {"stream_key", "key"}) {
		payload.append(obs_data_has_user_value(row, field) ? '\1' : '\0');
		payload.append(obs_data_get_string(row, field)).append('\0');
	}
	return QMessageAuthenticationCode::hash(payload, sessionKey, QCryptographicHash::Sha256).toHex();
}

void clearAuthorizations(obs_data_t *profile)
{
	OBSDataArrayAutoRelease rows = obs_data_get_array(profile, "outputs");
	if (!rows)
		return;
	auto copy = copyDestinations(rows, false);
	for (size_t i = 0; i < obs_data_array_count(copy); ++i) {
		OBSDataAutoRelease row = obs_data_array_item(copy, i);
		setEnabled(row, false);
	}
	obs_data_set_array(profile, "outputs", copy);
}

bool ensureDestinationId(obs_data_t *row)
{
	if (!row)
		return false;
	if (!obs_data_has_user_value(row, "cbm_id"))
		obs_data_set_string(row, "cbm_id", QUuid::createUuid().toByteArray().constData());
	return !QUuid(QString::fromUtf8(obs_data_get_string(row, "cbm_id"))).isNull();
}

bool setEnabled(obs_data_t *row, bool enabled)
{
	obs_data_set_bool(row, "enabled", false);
	obs_data_erase(row, "cbm_activation");
	obs_data_erase(row, "cbm_binding");
	if (!enabled)
		return true;

	const auto platform = destinationPlatform(row);
	if (!hasCredential(row) || platform.isEmpty() || !ensureDestinationId(row))
		return false;
	obs_data_set_string(row, "cbm_platform", platform.toUtf8().constData());
	obs_data_set_string(row, "cbm_activation", QUuid::createUuid().toByteArray().constData());
	obs_data_set_bool(row, "enabled", true);
	const auto tag = binding(row);
	if (tag.isEmpty()) {
		obs_data_set_bool(row, "enabled", false);
		obs_data_erase(row, "cbm_activation");
		return false;
	}
	obs_data_set_string(row, "cbm_binding", tag.constData());
	return true;
}

void editDestination(obs_data_t *row, const QString &name, const QString &address, const QString &key)
{
	ensureDestinationId(row);
	if (name != QString::fromUtf8(obs_data_get_string(row, "name")) || address != QString::fromUtf8(server(row)) ||
	    key != QString::fromUtf8(streamKey(row)))
		setEnabled(row, false);
	obs_data_set_string(row, "name", name.toUtf8().constData());
	obs_data_set_string(row, "stream_server", address.toUtf8().constData());
	obs_data_set_string(row, "stream_key", key.toUtf8().constData());
}

DestinationTicket ticketFor(obs_data_t *row)
{
	if (!row || !obs_data_get_bool(row, "enabled"))
		return {};
	DestinationTicket ticket{QString::fromUtf8(obs_data_get_string(row, "cbm_id")),
				 QString::fromUtf8(obs_data_get_string(row, "cbm_activation"))};
	const auto platform = destinationPlatform(row);
	if (QUuid(ticket.destination).isNull() || QUuid(ticket.activation).isNull() || platform.isEmpty() ||
	    !hasCredential(row) || platform != QString::fromUtf8(obs_data_get_string(row, "cbm_platform")))
		return {};
	const auto tag = binding(row);
	if (tag.isEmpty() || tag != obs_data_get_string(row, "cbm_binding"))
		return {};
	return ticket;
}

OBSDataAutoRelease resolveDestination(obs_data_array_t *rows, const DestinationTicket &ticket)
{
	if (!rows || ticket.destination.isEmpty() || ticket.activation.isEmpty())
		return {};
	OBSDataAutoRelease match;
	for (size_t i = 0; i < obs_data_array_count(rows); ++i) {
		OBSDataAutoRelease row = obs_data_array_item(rows, i);
		if (ticket.destination != QString::fromUtf8(obs_data_get_string(row, "cbm_id")))
			continue;
		if (match || ticketFor(row).activation != ticket.activation)
			return {};
		match = std::move(row);
	}
	// The inherited output controls address streams by name.
	if (match) {
		for (size_t i = 0; i < obs_data_array_count(rows); ++i) {
			OBSDataAutoRelease row = obs_data_array_item(rows, i);
			if (row.Get() != match.Get() && !strcmp(obs_data_get_string(row, "name"), obs_data_get_string(match, "name")))
				return {};
		}
	}
	return match;
}

bool matchesReviewedDestination(obs_data_t *live, obs_data_t *reviewed)
{
	if (!live || !reviewed)
		return false;
	const auto current = ticketFor(live);
	const auto saved = ticketFor(reviewed);
	return !current.activation.isEmpty() && current.activation == saved.activation && current.destination == saved.destination &&
	       !strcmp(obs_data_get_string(live, "name"), obs_data_get_string(reviewed, "name")) &&
	       !strcmp(server(live), server(reviewed)) && !strcmp(streamKey(live), streamKey(reviewed));
}

OBSDataArrayAutoRelease copyDestinations(obs_data_array_t *rows, bool importing)
{
	OBSDataArrayAutoRelease copy = obs_data_array_create();
	for (size_t i = 0; i < obs_data_array_count(rows); ++i) {
		OBSDataAutoRelease row = obs_data_array_item(rows, i);
		OBSDataAutoRelease draft = obs_data_create();
		obs_data_apply(draft, row);
		if (importing) {
			setEnabled(draft, false);
			obs_data_erase(draft, "cbm_id");
			ensureDestinationId(draft);
		}
		obs_data_array_push_back(copy, draft);
	}
	return copy;
}

} // namespace cbm
