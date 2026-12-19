// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. Local calendar and profile storage.
#include "schedule.hpp"
#include "destination-policy.hpp"
#include "platform-policy.hpp"
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <algorithm>

namespace cbm
{

static bool validId(const QString &value)
{
	const QUuid id(value);
	return !id.isNull() && id.toString(QUuid::WithoutBraces) == value;
}

QString eventTitle(const Event &event, QDate date)
{
	return QString(event.title).replace("{date}", QLocale().toString(date, "MMMM d, yyyy")).replace("{event_name}", event.name);
}

QString eventError(const Event &e)
{
	if (!validId(e.id) || e.name.trimmed().isEmpty() || e.title.trimmed().isEmpty())
		return "Enter an event name and a title.";
	if (!QTimeZone::isTimeZoneIdAvailable(e.zone))
		return "Choose a time zone from the list.";
	if (!e.first.isValid() || (e.until.isValid() && e.until < std::max(e.first, e.effectiveFrom)))
		return "Check the first and last dates.";
	if (!e.start.isValid() || !e.end.isValid() || (!e.overnight && e.end <= e.start) || (e.overnight && e.end > e.start))
		return "Choose a window of up to 24 hours. Select Next day for an overnight event.";
	if (e.repeat < Repeat::Once || e.repeat > Repeat::MonthWeekday || e.interval < 1 || e.interval > 12 || e.fold < Fold::Ask ||
	    e.fold > Fold::Second || e.weekdays < 0 || e.weekdays > 127)
		return "Check the repeat interval and clock settings.";
	if (e.repeat == Repeat::Weekly && !e.weekdays)
		return "Choose at least one weekday.";
	if ((!e.series.isEmpty() || e.original.isValid()) &&
	    (!validId(e.series) || !e.original.isValid() || e.repeat != Repeat::Once))
		return "Invalid occurrence reference.";
	if (e.destinations.isEmpty())
		return "Choose at least one stream destination.";
	for (auto it = e.destinations.cbegin(); it != e.destinations.cend(); ++it)
		if (!validId(it.key()) || it.value().isEmpty())
			return "Check the stream selection.";
	return {};
}

// Construct each wall time in its own zone. A day across a clock change can be 23 or 25 hours.
static QDateTime wallTime(QDate date, QTime time, const QTimeZone &zone, Fold fold, QString &issue)
{
	using Resolution = QDateTime::TransitionResolution;
	QDateTime exact(date, time, zone, Resolution::Reject);
	if (exact.isValid())
		return exact;
	QDateTime early(date, time, zone, Resolution::PreferBefore);
	QDateTime late(date, time, zone, Resolution::PreferAfter);
	if (early.date() != date || early.time() != time || late.date() != date || late.time() != time)
		issue = "Clock change skips this time. Change or skip this occurrence.";
	else if (fold == Fold::Ask)
		issue = "Clock repeats this time. Choose first or second.";
	else
		return fold == Fold::First ? early : late;
	return {};
}

QList<Occurrence> upcoming(const Event &e, const QDateTime &now, int count)
{
	QList<Occurrence> result;
	const QTimeZone zone(e.zone);
	if (!zone.isValid() || !now.isValid() || !e.first.isValid() || e.interval < 1 || count <= 0 ||
	    (e.repeat == Repeat::Weekly && !e.weekdays))
		return result;
	const auto today = now.toTimeZone(zone).date();
	const auto from = std::max({e.first, e.effectiveFrom, today.addDays(e.overnight ? -1 : 0)});
	const auto week = e.first.addDays(1 - e.first.dayOfWeek());
	const auto month = QDate(e.first.year(), e.first.month(), 1);
	const bool monthly = e.repeat == Repeat::MonthDate || e.repeat == Repeat::MonthWeekday;
	const bool weekly = e.repeat == Repeat::Weekly;
	const int distance = monthly  ? (from.year() - month.year()) * 12 + from.month() - month.month()
			     : weekly ? week.daysTo(from) / 7
				      : e.first.daysTo(from);
	int period = distance / e.interval * e.interval;
	// Bound expansion even for a fifth weekday that seldom occurs.
	for (int i = 0; i < 4800 && result.size() < count; ++i, period += e.interval) {
		QDate base = monthly ? month.addMonths(period) : weekly ? week.addDays(7LL * period) : e.first.addDays(period);
		if (e.repeat == Repeat::Once)
			base = e.first;
		if (!base.isValid() || (e.until.isValid() && base > e.until))
			break;
		if (monthly) {
			int day = e.first.day();
			if (e.repeat == Repeat::MonthWeekday)
				day = 1 + (e.first.dayOfWeek() - base.dayOfWeek() + 7) % 7 + 7 * ((day - 1) / 7);
			if (day > base.daysInMonth())
				continue;
			base = base.addDays(day - 1);
		}
		for (int d = 0; d < (weekly ? 7 : 1) && result.size() < count; ++d) {
			const auto date = base.addDays(d);
			if (date < from || (e.until.isValid() && date > e.until) || e.excluded.contains(date) ||
			    (weekly && !(e.weekdays & (1 << d))))
				continue;
			Occurrence occurrence;
			occurrence.date = date;
			occurrence.start = wallTime(date, e.start, zone, e.fold, occurrence.issue);
			occurrence.end = wallTime(date.addDays(e.overnight ? 1 : 0), e.end, zone, e.fold, occurrence.issue);
			if (occurrence.issue.isEmpty() && occurrence.end <= occurrence.start)
				occurrence.issue = "End must follow start in the selected zone.";
			if (occurrence.issue.isEmpty() ? occurrence.end > now : date >= today)
				result.append(occurrence);
		}
		if (e.repeat == Repeat::Once)
			break;
	}
	return result;
}

bool overlaps(const Occurrence &a, const Occurrence &b)
{
	return a.issue.isEmpty() && b.issue.isEmpty() && a.start < b.end && b.start < a.end;
}

void reviseSeries(Schedule &events, int index, QDate today, std::optional<Event> replacement)
{
	// Retain earlier local dates with their original time zone, stream choices and exceptions.
	auto previous = events.at(index);
	if (std::max(previous.first, previous.effectiveFrom) < today) {
		previous.until = today.addDays(-1);
		if (replacement) {
			previous.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
			replacement->effectiveFrom = today;
		}
		events.append(previous);
	}
	if (replacement)
		events[index] = *replacement;
	else
		events.removeAt(index);
}

QString StreamChoice::warning() const
{
	QStringList issues;
	if (disabled)
		issues << "disabled";
	if (credential == CredentialIssue::Missing)
		issues << "missing stream key";
	else if (credential == CredentialIssue::Expired)
		issues << "expired credentials";
	else if (credential == CredentialIssue::Inaccessible)
		issues << "check keyring or stream settings";
	if (!ready && issues.isEmpty())
		issues << "authorization required";
	return issues.join(" · ");
}

Streams scheduleStreams(obs_data_t *profile)
{
	Streams result;
	if (!profile)
		return result;
	const auto &platforms = platformDefinitions();
	const auto presets = streamingPresets(platforms);
	OBSDataArrayAutoRelease rows = obs_data_get_array(profile, "outputs");
	QSet<QUuid> seen;
	for (size_t i = 0; i < obs_data_array_count(rows); ++i) {
		OBSDataAutoRelease row = obs_data_array_item(rows, i);
		const QUuid id(QString::fromUtf8(obs_data_get_string(row, "cbm_id")));
		if (id.isNull() || seen.contains(id))
			return {};
		seen.insert(id);
		const auto name = QString::fromUtf8(obs_data_get_string(row, "name"));
		for (const auto &route : presets) {
			if (name.trimmed().isEmpty() || route.address != QString::fromUtf8(server(row)))
				continue;
			const auto ticket = ticketFor(row);
			const bool ready = !ticket.activation.isEmpty() && resolveDestination(rows, ticket).Get() == row.Get();
			const auto issue = hasCredential(row) ? CredentialIssue::NoneKnown
					   : *obs_data_get_string(row, "cbm_revision") ? CredentialIssue::Inaccessible
										       : CredentialIssue::Missing;
			result.insert(id.toString(QUuid::WithoutBraces),
				      {name, route.platformId, platforms.value(route.platformId).displayName, ready,
				       !obs_data_get_bool(row, "enabled"), issue});
		}
	}
	return result;
}

// Use arrays of objects because libobs drops scalar array entries on a JSON round trip.
static QJsonObject serialize(const Event &e)
{
	QJsonArray destinations, skipped;
	for (auto it = e.destinations.cbegin(); it != e.destinations.cend(); ++it)
		destinations.append(QJsonObject{{"id", it.key()}, {"platform", it.value()}});
	auto dates = e.excluded.values();
	std::sort(dates.begin(), dates.end());
	for (auto date : dates)
		skipped.append(QJsonObject{{"date", date.toString(Qt::ISODate)}});
	return {{"id", e.id},
		{"name", e.name},
		{"description", e.description},
		{"title", e.title},
		{"zone", QString::fromUtf8(e.zone)},
		{"first", e.first.toString(Qt::ISODate)},
		{"until", e.until.toString(Qt::ISODate)},
		{"effectiveFrom", e.effectiveFrom.toString(Qt::ISODate)},
		{"start", e.start.toString("HH:mm")},
		{"end", e.end.toString("HH:mm")},
		{"overnight", e.overnight},
		{"repeat", int(e.repeat)},
		{"interval", e.interval},
		{"weekdays", e.weekdays},
		{"fold", int(e.fold)},
		{"destinations", destinations},
		{"excluded", skipped},
		{"series", e.series},
		{"original", e.original.toString(Qt::ISODate)}};
}

std::optional<Schedule> parseSchedule(const QJsonObject &object)
{
	if (object.size() != 2 || object.value("version").toInt() != 1 || !object.value("events").isArray())
		return {};
	Schedule events;
	QSet<QString> ids, overrides;
	for (auto value : object.value("events").toArray()) {
		const auto item = value.toObject();
		Event e;
		e.id = item["id"].toString();
		e.name = item["name"].toString();
		e.description = item["description"].toString();
		e.title = item["title"].toString();
		e.zone = item["zone"].toString().toUtf8();
		e.first = QDate::fromString(item["first"].toString(), Qt::ISODate);
		e.until = QDate::fromString(item["until"].toString(), Qt::ISODate);
		e.effectiveFrom = QDate::fromString(item["effectiveFrom"].toString(), Qt::ISODate);
		e.start = QTime::fromString(item["start"].toString(), "HH:mm");
		e.end = QTime::fromString(item["end"].toString(), "HH:mm");
		e.overnight = item["overnight"].toBool();
		e.repeat = Repeat(item["repeat"].toInt());
		e.interval = item["interval"].toInt();
		e.weekdays = item["weekdays"].toInt();
		e.fold = Fold(item["fold"].toInt());
		e.series = item["series"].toString();
		e.original = QDate::fromString(item["original"].toString(), Qt::ISODate);
		for (const auto &ref : item["destinations"].toArray())
			e.destinations.insert(ref.toObject()["id"].toString(), ref.toObject()["platform"].toString());
		for (const auto &skip : item["excluded"].toArray()) {
			const auto date = QDate::fromString(skip.toObject()["date"].toString(), Qt::ISODate);
			if (!date.isValid())
				return {};
			e.excluded.insert(date);
		}
		// Refuse unknown fields, duplicate references, lossy conversions and malformed records.
		if (!eventError(e).isEmpty() || ids.contains(e.id) || serialize(e) != item)
			return {};
		ids.insert(e.id);
		if (!e.series.isEmpty()) {
			const auto key = e.series + e.original.toString(Qt::ISODate);
			if (overrides.contains(key))
				return {};
			overrides.insert(key);
		}
		events.append(e);
	}
	return events;
}

std::optional<Schedule> readSchedule(obs_data_t *profile)
{
	if (!profile)
		return {};
	if (!obs_data_has_user_value(profile, "cbm_schedule"))
		return Schedule{};
	OBSDataAutoRelease obj = obs_data_get_obj(profile, "cbm_schedule");
	if (!obj)
		return {};
	return parseSchedule(QJsonDocument::fromJson(obs_data_get_json(obj)).object());
}

bool writeSchedule(obs_data_t *draft, const Schedule &events)
{
	QJsonArray array;
	for (const auto &event : events)
		array.append(serialize(event));
	const QJsonObject plan{{"version", 1}, {"events", array}};
	if (!draft || !parseSchedule(plan))
		return false;
	OBSDataAutoRelease obj = obs_data_create_from_json(QJsonDocument(plan).toJson(QJsonDocument::Compact).constData());
	if (!obj || QJsonDocument::fromJson(obs_data_get_json(obj)).object() != plan)
		return false;
	obs_data_set_obj(draft, "cbm_schedule", obj);
	return true;
}
} // namespace cbm
