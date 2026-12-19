// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. Profile-local planning only.
#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QTimeZone>
#include <QUuid>
#include <obs.hpp>
#include <optional>

namespace cbm
{
enum class Repeat { Once, Daily, Weekly, MonthDate, MonthWeekday };
enum class Fold { Ask, First, Second };

struct Event {
	QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
	QString name, description;
	QString title = QStringLiteral("{event_name} — {date}");
	QByteArray zone = QTimeZone::systemTimeZoneId();
	QDate first = QDate::currentDate(), until;
	QDate effectiveFrom; // Keep the original cadence when revising an existing series.
	QTime start{11, 0}, end{12, 0};
	bool overnight = false;
	Repeat repeat = Repeat::Once;
	int interval = 1;
	int weekdays = 0; // Monday is bit zero.
	Fold fold = Fold::Ask;
	QMap<QString, QString> destinations; // Stable UUID to reviewed platform ID.
	QSet<QDate> excluded;
	QString series; // A rescheduled occurrence retains its original series and date.
	QDate original;
};

struct Occurrence {
	QDate date;
	QDateTime start, end;
	QString issue;
};

enum class CredentialIssue { NoneKnown, Missing, Expired, Inaccessible };
struct StreamChoice {
	QString name, platform, label;
	bool ready = false;
	bool disabled = true;
	CredentialIssue credential = CredentialIssue::NoneKnown;
	QString warning() const;
};
using Streams = QMap<QString, StreamChoice>;
using Schedule = QList<Event>;

QString eventTitle(const Event &event, QDate date);
QString eventError(const Event &event);
QList<Occurrence> upcoming(const Event &event, const QDateTime &now, int count);
bool overlaps(const Occurrence &a, const Occurrence &b);
void reviseSeries(Schedule &events, int index, QDate today, std::optional<Event> replacement);
Streams scheduleStreams(obs_data_t *profile);
std::optional<Schedule> parseSchedule(const QJsonObject &object);
std::optional<Schedule> readSchedule(obs_data_t *profile);
bool writeSchedule(obs_data_t *draft, const Schedule &events);
} // namespace cbm
