// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. Offline planner tests, no OBS frontend or network.
#include "schedule-page.hpp"
#include "stream-scroll-area.hpp"
#include "visible-check.hpp"
#include "destination-policy.hpp"
#include "runtime-config.hpp"
#include "cbm-version.hpp"
#include <QApplication>
#include <QComboBox>
#include <QMessageBox>
#include <QDialog>
#include <QDateEdit>
#include <QFile>
#include <QJsonDocument>
#include <QLineEdit>
#include <QListWidget>
#include <QLabel>
#include <QGroupBox>
#include <QMainWindow>
#include <QMouseEvent>
#include <QScrollBar>
#include <QVBoxLayout>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>
#include <cstdio>

using namespace cbm;

static QPushButton *button(QWidget *parent, const QString &name)
{
	for (auto b : parent->findChildren<QPushButton *>())
		if (b->text() == name)
			return b;
	return nullptr;
}

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	int total = 0, failures = 0;
	auto check = [&](bool value, const char *reason) {
		++total;
		if (!value) {
			++failures;
			std::fprintf(stderr, "Failed: %s\n", reason);
		}
	};
	Event e;
	e.name = "Morning";
	e.zone = "America/Denver";
	e.first = QDate(2027, 3, 7);
	e.start = QTime(11, 0);
	e.end = QTime(12, 0);
	const auto now = QDateTime(QDate(2027, 1, 1), QTime(0, 0), QTimeZone::utc());
	check(upcoming(e, now, 3).size() == 1, "special event occurs once");
	check(upcoming(e, now.addYears(1), 3).isEmpty(), "past event excluded");
	check(!eventError(e).isEmpty(), "destination required");
	e.repeat = Repeat::Weekly;
	e.weekdays = 64;
	auto dates = upcoming(e, now, 3);
	if (dates.size() != 3)
		return 1;
	check(dates[1].date == QDate(2027, 3, 14) && dates[1].start.time() == e.start, "weekly retains wall clock");
	check(dates[0].start.secsTo(dates[1].start) == 167 * 3600, "DST adjusts UTC start");
	e.weekdays |= 1;
	e.interval = 2;
	dates = upcoming(e, now, 3);
	check(dates.size() == 3 && dates[1].date == QDate(2027, 3, 15), "multiple weekdays and interval");
	e.excluded.insert(e.first);
	e.until = QDate(2027, 3, 15);
	check(upcoming(e, now, 10).size() == 1, "exception and inclusive series end");
	e.excluded.clear();
	e.until = {};
	e.interval = 1;
	e.repeat = Repeat::Daily;
	e.first = QDate(2027, 3, 14);
	e.start = QTime(2, 15);
	e.end = QTime(3, 30);
	dates = upcoming(e, now, 2);
	check(dates.size() == 2 && !dates.first().issue.isEmpty() && dates.last().issue.isEmpty(), "spring gap requires repair");
	e.first = QDate(2027, 11, 7);
	e.start = QTime(1, 15);
	check(!upcoming(e, now, 1).first().issue.isEmpty(), "autumn fold requires explicit choice");
	e.fold = Fold::First;
	const auto early = upcoming(e, now, 1).first();
	e.fold = Fold::Second;
	const auto late = upcoming(e, now, 1).first();
	check(early.start.secsTo(late.start) == 3600 && overlaps(early, late), "ambiguous times select distinct instants");
	e.start = e.end;
	e.end = QTime(4, 0);
	check(!overlaps(late, upcoming(e, now, 1).first()), "touching windows allowed");
	e.start = QTime(23, 15);
	e.end = QTime(1, 15);
	e.overnight = true;
	check(upcoming(e, now, 1).first().end.date() == e.first.addDays(1), "overnight ends next date");
	e.first = QDate(2027, 1, 31);
	e.repeat = Repeat::MonthDate;
	dates = upcoming(e, now, 2);
	check(dates.size() == 2 && dates.last().date == QDate(2027, 3, 31), "missing monthly date skips February");
	e.repeat = Repeat::MonthWeekday;
	dates = upcoming(e, now, 2);
	check(dates.size() == 2 && dates.last().date == QDate(2027, 5, 30), "monthly fifth Sunday");
	e.zone = "Invalid/Zone";
	check(upcoming(e, now, 1).isEmpty() && !eventError(e).isEmpty(), "unknown zone refused");
	e.zone = "America/Denver";

	QTemporaryDir dir;
	const auto path = dir.filePath(CBM_MODULE_NAME "/" + QString::fromUtf8(settingsFile));
	ProfileChoice selection;
	selection.index = ProfileChoice::createNew;
	auto profile = chooseProfile(path, selection, "Service");
	if (!dir.isValid() || !profile)
		return 1;
	OBSDataArrayAutoRelease outputs = obs_data_array_create();
	obs_data_set_array(profile, "outputs", outputs);
	OBSDataAutoRelease row = obs_data_create();
	const auto route = "rtmps://a.rtmps.youtube.com:443/live2";
	editDestination(row, "Sanctuary", route, "synthetic-key");
	obs_data_array_push_back(outputs, row);
	auto streams = scheduleStreams(profile);
	if (streams.size() != 1)
		return 1;
	const auto id = streams.firstKey();
	auto expired = streams.first();
	expired.credential = CredentialIssue::Expired;
	check(expired.warning().contains("expired") && !streams.first().warning().contains("expired"),
	      "only report expiry when known");
	check(!QUuid(id).isNull() && !streams.first().ready && ticketFor(row).activation.isEmpty(),
	      "permanent ID before activation");
	e.destinations.insert(id, "youtube");
	check(writeSchedule(profile, {e}), "disabled stream can be scheduled");
	check(!writeSchedule(profile, {e, e}), "reject duplicate event identity");
	check(setEnabled(row, true) && scheduleStreams(profile).first().ready, "session status reflects activation");
	editDestination(row, "Renamed", route, "synthetic-key");
	check(scheduleStreams(profile).firstKey() == id && !scheduleStreams(profile).first().ready,
	      "rename retains ID and revokes grant");
	check(commitProfile(path, selection, profile), "save schedule to disk");
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return 1;
	const auto disk = file.readAll();
	file.close();
	check(!disk.contains("synthetic-key") && !disk.contains("cbm_activation"), "no credentials or grants");
	ProfileChoice restart{disk, 0, {}};
	auto reloaded = chooseProfile(path, restart, "Service");
	if (!reloaded)
		return 1;
	auto plan = readSchedule(reloaded);
	check(scheduleStreams(reloaded).value(id).warning().contains("missing stream key"), "missing credential after restart");
	check(plan && plan->size() == 1 && plan->first().destinations.contains(id) && plan->first().id == e.id &&
		  plan->first().zone == e.zone && scheduleStreams(reloaded).value(id).name == "Renamed",
	      "rename and restart preserve links");
	ProfileChoice duplicate{disk, ProfileChoice::createNew, {}};
	auto separate = chooseProfile(path, duplicate, "Duplicate");
	check(separate && readSchedule(separate)->isEmpty(), "new profile has no schedules");
	OBSDataAutoRelease sameName = obs_data_create();
	editDestination(sameName, "Renamed", route, "synthetic-key");
	obs_data_array_erase(outputs, 0);
	obs_data_array_push_back(outputs, sameName);
	check(!scheduleStreams(profile).contains(id), "same-name replacement does not inherit association");
	obs_data_array_push_back(outputs, sameName);
	check(scheduleStreams(profile).isEmpty() && !commitProfile(path, selection, profile), "duplicate stream UUID rejected");

	SchedulePage page;
	page.setProfile(reloaded);
	page.resize(760, 460);
	page.show();
	app.processEvents();
	auto add = button(&page, "+ Add Event");
	if (!add || !add->isEnabled())
		return 1;
	QTimer::singleShot(0, [&] {
		auto editor = qobject_cast<QDialog *>(QApplication::activeModalWidget());
		if (!editor)
			return;
		auto options = editor->findChild<QListWidget *>();
		auto save = button(editor, "Add to schedule");
		auto name = editor->findChild<QLineEdit *>();
		if (!options || !options->count() || !save || !name) {
			editor->reject();
			return;
		}
		check(!save->isEnabled() && options->item(0)->text().contains("Not ready"), "disabled visible and unselected");
		name->setText("Special service");
		auto date = editor->findChild<QDateEdit *>();
		date->setDate(QDate::currentDate().addDays(3));
		bool start = false, unavailable = false;
		for (auto label : editor->findChildren<QLabel *>()) {
			start |= label->text() == "Start";
			unavailable |= label->isVisible() && label->text().contains("No selected destinations");
		}
		check(start && unavailable && options->item(0)->text().contains("missing stream key"),
		      "start and availability labels");
		auto item = options->item(0);
		auto click = [&](int x) {
			QPoint pos(x, options->visualItemRect(item).center().y());
			for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
				QMouseEvent mouse(type, pos, options->viewport()->mapToGlobal(pos), Qt::LeftButton,
						  type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
				QApplication::sendEvent(options->viewport(), &mouse);
			}
		};
		for (QColor background : {QColor(Qt::white), QColor(Qt::black)}) {
			auto palette = options->palette();
			palette.setColor(QPalette::Base, background);
			palette.setColor(QPalette::Window, background);
			const QColor ink = background == Qt::white ? Qt::black : Qt::white;
			palette.setColor(QPalette::Text, ink);
			VisibleCheckBox box("Next day");
			box.setPalette(palette);
			box.resize(box.sizeHint());
			auto off = box.grab().toImage();
			box.setChecked(true);
			auto on = box.grab().toImage();
			const int side = qRound(18 * on.devicePixelRatio());
			const int top = (on.height() - side) / 2;
			int inverted = 0;
			for (int y = top; y < top + side; ++y)
				for (int x = 0; x < side; ++x)
					if (off.pixelColor(x, y) == background && on.pixelColor(x, y) == ink)
						++inverted;
			check(inverted > side * side / 4, "checkbox fill contrasts around the tick in both palettes");
			options->setPalette(palette);
			auto before = options->viewport()->grab().toImage();
			click(options->viewport()->width() - 4);
			auto after = options->viewport()->grab().toImage();
			const auto center = options->visualItemRect(item).center().y();
			const auto scale = after.devicePixelRatio();
			const auto mark = QRectF(9 * scale, (center - 8) * scale, 16 * scale, 16 * scale).toRect();
			check(item->checkState() == Qt::Checked && before.copy(mark) != after.copy(mark),
			      "click at far edge changes visible indicator");
			click(17);
			check(item->checkState() == Qt::Unchecked, "indicator toggles once");
		}
		options->setCurrentItem(item);
		QKeyEvent space(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
		QApplication::sendEvent(options, &space);
		check(item->checkState() == Qt::Checked, "keyboard toggles selection");
		check(save->isEnabled(), "editor accepts disabled stream");
		if (save->isEnabled())
			save->click();
		else
			editor->reject();
	});
	add->click();
	auto preview = page.findChild<QTreeWidget *>();
	check(page.changed() && readSchedule(reloaded)->size() == 2 && preview && preview->topLevelItemCount() >= 1,
	      "UI adds draft and previews it");
	check(!scheduleStreams(reloaded).first().ready, "scheduling never enables a destination");
	check(commitProfile(path, restart, reloaded), "save edited plan");
	ProfileChoice again{restart.snapshot, 0, {}};
	auto saved = chooseProfile(path, again, "Service");
	check(saved && readSchedule(saved)->size() == 2, "UI save persists across reopen");

	// Exercise the actual occurrence actions with a deterministic future weekly series.
	Event series;
	series.name = "Weekly";
	series.first = QDate::currentDate().addDays(7);
	series.zone = "America/Denver";
	series.destinations.insert(id, "youtube");
	series.repeat = Repeat::Weekly;
	series.weekdays = 1 << (series.first.dayOfWeek() - 1);
	Schedule revised{series};
	auto later = series;
	later.name = "Evening";
	const auto changeDate = series.first.addDays(4);
	reviseSeries(revised, 0, changeDate, later);
	check(revised.size() == 2 && revised.last().until == changeDate.addDays(-1) && revised.last().name == "Weekly" &&
		  revised.first().effectiveFrom == changeDate && revised.first().id == series.id,
	      "series edits retain past dates");
	reviseSeries(revised, 0, changeDate, std::nullopt);
	check(revised.size() == 1 && revised.first().name == "Weekly", "cancelling revised series preserves history");
	if (!writeSchedule(saved, {series}))
		return 1;
	page.setProfile(saved);
	auto root = preview->topLevelItem(0);
	if (!root || !root->child(0))
		return 1;
	check(preview->topLevelItemCount() == 1 && root->childCount() == 12 && !root->isExpanded() &&
		  root->text(0).contains("Weekly ·") && root->text(0).contains("Next ·") &&
		  root->text(2).contains("No selected destinations") && root->text(2).contains("missing stream key"),
	      "one weekly row with next date and disabled status");
	root->setExpanded(true);
	preview->setCurrentItem(root->child(0));
	auto chooseOne = [] {
		auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
		if (box && button(box, "Only this occurrence"))
			button(box, "Only this occurrence")->click();
		else if (box)
			box->reject();
	};
	QTimer::singleShot(0, [&] {
		chooseOne();
		QTimer::singleShot(0, [&] {
			auto modal = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			if (!modal)
				return;
			modal->findChild<QLineEdit *>()->setText("Moved service");
			modal->findChild<QDateEdit *>()->setDate(series.first.addDays(1));
			if (auto save = button(modal, "Save changes"); save && save->isEnabled())
				save->click();
			else
				modal->reject();
		});
	});
	button(&page, "Edit")->click();
	auto changed = readSchedule(saved);
	check(changed && changed->size() == 2 && changed->first().excluded.contains(series.first) &&
		  changed->last().original == series.first && changed->last().series == series.id &&
		  changed->last().first == series.first.addDays(1),
	      "edit one date without duplicating the original");
	if (!changed || changed->size() != 2)
		return 1;
	root = preview->topLevelItem(0);
	check(preview->topLevelItemCount() == 1 && root->isExpanded() && root->child(0)->text(0).contains("Moved service"),
	      "edited occurrence stays under its expanded series");
	preview->setCurrentItem(root->child(1));
	QTimer::singleShot(0, [&] {
		chooseOne();
		QTimer::singleShot(0, [] {
			auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
			if (box && box->button(QMessageBox::Yes))
				box->button(QMessageBox::Yes)->click();
		});
	});
	button(&page, "Cancel event")->click();
	check(commitProfile(path, again, saved), "persist exceptions");
	ProfileChoice inspect{again.snapshot, 0, {}};
	auto finalProfile = chooseProfile(path, inspect, "Renamed profile");
	auto finalPlan = readSchedule(finalProfile);
	check(finalPlan && finalPlan->size() == 2 && finalPlan->first().excluded.contains(series.first.addDays(7)) &&
		  finalPlan->last().name == "Moved service",
	      "single cancellation and moved service survive reload");

	// Missing legacy UUIDs are adopted in memory and only persisted on explicit save.
	QTemporaryDir legacy;
	const auto legacyPath = legacy.filePath(CBM_MODULE_NAME "/" + QString::fromUtf8(settingsFile));
	ProfileChoice legacyChoice;
	legacyChoice.index = ProfileChoice::createNew;
	auto oldProfile = chooseProfile(legacyPath, legacyChoice, "Legacy");
	OBSDataArrayAutoRelease oldRows = obs_data_array_create();
	OBSDataAutoRelease oldRow = obs_data_create();
	obs_data_set_string(oldRow, "name", "Legacy");
	obs_data_set_string(oldRow, "server", route);
	obs_data_array_push_back(oldRows, oldRow);
	obs_data_set_array(oldProfile, "outputs", oldRows);
	if (!commitProfile(legacyPath, legacyChoice, oldProfile))
		return 1;
	ProfileChoice adopt{legacyChoice.snapshot, 0, {}};
	auto migrated = chooseProfile(legacyPath, adopt, "Legacy");
	auto migratedStreams = scheduleStreams(migrated);
	check(migratedStreams.size() == 1 && !migratedStreams.first().ready && !legacyChoice.snapshot.contains("cbm_id") &&
		  commitProfile(legacyPath, adopt, migrated) && adopt.snapshot.contains("cbm_id"),
	      "legacy ID independent of grant");
	auto invalid = again.snapshot;
	invalid.replace("America/Denver", "Invalid/Zone");
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(invalid) != invalid.size())
		return 1;
	file.close();
	check(!loadConfig(path) && !commitProfile(path, again, saved), "invalid schedule blocks overwrite");
	QWidget frame;
	auto layout = new QVBoxLayout(&frame);
	auto content = new QWidget;
	auto stack = new QVBoxLayout(content);
	stack->addWidget(new QLabel("OBS stream"));
	auto scroll = new StreamScrollArea(content);
	layout->addWidget(scroll);
	frame.resize(270, 160);
	frame.show();
	app.processEvents();
	const auto initial = frame.sizeHint();
	const auto available = frame.screen()->availableGeometry();
	const QSize limit(qRound(available.width() * 0.65), available.height());
	const auto initialScroll = scroll->sizeHint();
	const auto manual = frame.size();
	auto extra = new QLabel(QString(120, 'W'));
	extra->setMinimumHeight(260);
	stack->addWidget(extra);
	app.processEvents();
	app.processEvents();
	check(initialScroll.width() >= qMin(420, limit.width()) && frame.sizeHint().height() > initial.height() &&
		      (frame.sizeHint().width() > initial.width() || initialScroll.width() == limit.width()) &&
		      scroll->sizeHint().boundedTo(limit) == scroll->sizeHint(),
	      "preferred dock size grows until capped by available screen space");
	check(frame.size() == manual && scroll->horizontalScrollBar()->maximum() && scroll->verticalScrollBar()->maximum(),
	      "manual layout preserved and overflow scrollable");
	delete extra;
	app.processEvents();
	app.processEvents();
	check(frame.sizeHint() == initial && frame.size() == manual, "preferred dock size shrinks on removal");

	QMainWindow host;
	host.setCentralWidget(new QWidget);
	QDockWidget dock("CBM", &host);
	auto panel = new QWidget;
	auto column = new QVBoxLayout(panel);
	auto canvas = new QWidget;
	auto groups = new QVBoxLayout(canvas);
	auto group = new QGroupBox;
	auto rows = new QVBoxLayout(group);
	rows->setSpacing(4);
	rows->addWidget(new QLabel("Built-in stream"));
	groups->addWidget(group);
	groups->addStretch();
	auto area = new StreamScrollArea(canvas);
	column->addWidget(area, 1);
	auto settings = new QPushButton("Settings");
	column->addWidget(settings);
	dock.setWidget(panel);
	host.addDockWidget(Qt::LeftDockWidgetArea, &dock);
	host.resize(380, 240);
	host.show();
	auto settle = [&] {
		// Nested layouts post requests before the deferred measurement.
		for (int pass = 0; pass < 6; ++pass)
			app.processEvents();
	};
	auto addRow = [&](int height) {
		auto row = new QGroupBox;
		row->setFixedHeight(height);
		rows->addWidget(row);
		return row;
	};
	settle();
	const int docked = dock.height();
	auto firstRow = addRow(38);
	settle();
	check(!dock.isFloating() && dock.height() == docked, "OBS manages the docked layout");
	delete firstRow;
	settle();
	dock.setFloating(true);
	dock.resize(290, 176);
	dock.move(available.left() + 10, available.bottom() - dock.frameGeometry().height());
	settle();
	const auto original = dock.size();
	firstRow = addRow(38);
	settle();
	check(dock.size() == original + QSize(0, 42) && dock.frameGeometry().bottom() <= available.bottom() &&
		      !area->verticalScrollBar()->isVisible(),
	      "floating dock grows one row with spacing and stays on screen");
	// Simulate a save that replaces all rows, including an existing one.
	delete firstRow;
	firstRow = addRow(38);
	auto secondRow = addRow(43);
	settle();
	check(dock.height() == original.height() + 42 + 47, "only the net added row changes the height");
	auto overflow = addRow(available.height());
	settle();
	check(dock.frameGeometry().height() == available.height() && dock.frameGeometry().top() == available.top() &&
		      area->verticalScrollBar()->isVisible() && settings->isVisible() &&
		      dock.rect().contains(settings->mapTo(&dock, settings->rect().bottomRight())),
	      "scroll only at screen height with settings visible");
	delete overflow;
	settle();
	check(dock.height() == original.height() + 89 && !area->verticalScrollBar()->isVisible(),
	      "removing overflow restores the uncapped height");
	dock.resize(301, original.height() + 65);
	settle();
	delete secondRow;
	settle();
	check(dock.size() == QSize(301, original.height() + 18), "manual dimensions become the next floating baseline");
	dock.setFloating(false);
	settle();
	const auto restored = dock.geometry();
	addRow(available.height());
	settle();
	check(!dock.isFloating() && dock.geometry() == restored && area->verticalScrollBar()->isVisible(),
	      "redocked overflow stays within the OBS layout");
	std::printf("%d schedule checks, %d failures\n", total, failures);
	return failures != 0;
}
