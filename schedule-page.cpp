// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. Draft-only planner. No output control or provider access.
#include "schedule-page.hpp"
#include "visible-check.hpp"
#include <QMouseEvent>
#include <QStyledItemDelegate>
#include <QComboBox>
#include <QCompleter>
#include <QDateEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStyle>
#include <QTabBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace cbm
{

static QLabel *label(const QString &text)
{
	auto widget = new QLabel(text);
	widget->setTextFormat(Qt::PlainText);
	widget->setWordWrap(true);
	return widget;
}

static QString windowText(const Event &e, const Occurrence &o)
{
	auto date = QLocale().toString(o.date, "ddd, MMM d, yyyy");
	if (!o.issue.isEmpty())
		return date + " · " + e.start.toString("HH:mm") + " · " + QString::fromUtf8(e.zone);
	const auto format = QStringLiteral("h:mm AP t");
	return date + " · " + o.start.toString(format) + " – " + o.end.toString(e.overnight ? "MMM d, h:mm AP t" : format);
}

static QDateEdit *dateField(QDate date)
{
	auto field = new QDateEdit(date);
	field->setCalendarPopup(true);
	field->setDisplayFormat("MMM d, yyyy");
	return field;
}

class DestinationDelegate : public QStyledItemDelegate
{
public:
	explicit DestinationDelegate(QListWidget *list) : QStyledItemDelegate(list), view(list) {}

	QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
	{
		const int width = qMax(1, view->viewport()->width());
		const auto text = option.fontMetrics.boundingRect(QRect(0, 0, qMax(1, width - 42), 0),
								  Qt::TextWrapAnywhere | Qt::TextWordWrap, index.data().toString());
		return {width, qMax(20, text.height()) + 14};
	}

	void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
	{
		QStyleOptionViewItem row(option);
		initStyleOption(&row, index);
		row.features.setFlag(QStyleOptionViewItem::HasCheckIndicator, false);
		row.text.clear();
		view->style()->drawControl(QStyle::CE_ItemViewItem, &row, painter, view);
		QRect box(0, 0, 20, 20);
		box.moveCenter(QPoint(row.rect.left() + 17, row.rect.center().y()));
		paintCheck(*painter, box, row.palette.color(QPalette::Base), row.checkState == Qt::Checked);
		painter->save();
		painter->setFont(row.font);
		painter->setPen(row.palette.color(QPalette::Text));
		painter->drawText(row.rect.adjusted(35, 0, -7, 0), Qt::AlignVCenter | Qt::TextWrapAnywhere | Qt::TextWordWrap,
				  index.data().toString());
		painter->restore();
	}

	bool editorEvent(QEvent *event, QAbstractItemModel *model, const QStyleOptionViewItem &option,
			 const QModelIndex &index) override
	{
		if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseButtonRelease &&
		    event->type() != QEvent::MouseButtonDblClick)
			return QStyledItemDelegate::editorEvent(event, model, option, index);
		auto mouse = static_cast<QMouseEvent *>(event);
		if (mouse->button() != Qt::LeftButton || !option.rect.contains(mouse->position().toPoint()))
			return false;
		if (event->type() == QEvent::MouseButtonRelease) {
			const bool checked = index.data(Qt::CheckStateRole).toInt() == Qt::Checked;
			return model->setData(index, checked ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);
		}
		return true;
	}

private:
	QListWidget *view;
};

static const QString noneAvailable = QStringLiteral("No selected destinations are available.");

static QString streamText(const StreamChoice &stream)
{
	const auto warning = stream.warning();
	return stream.label + " · " + stream.name + "\n" + (warning.isEmpty() ? "Enabled this session" : "Not ready · " + warning);
}

static bool editEvent(QWidget *parent, Event &event, const Streams &streams, bool adding)
{
	QDialog dialog(parent);
	if (auto settings = qobject_cast<QDialog *>(parent->window()))
		QObject::connect(settings, &QDialog::rejected, &dialog, &QDialog::reject);
	dialog.setWindowTitle(adding ? "Add Event" : "Edit Event");
	dialog.resize(850, 510);
	auto layout = new QVBoxLayout(&dialog);
	layout->setContentsMargins(18, 16, 18, 16);
	auto columns = new QHBoxLayout;
	columns->setSpacing(16);
	layout->addLayout(columns, 1);
	auto details = new QGroupBox("Event details");
	auto form = new QFormLayout(details);
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	form->setVerticalSpacing(9);
	columns->addWidget(details, 1);

	auto name = new QLineEdit(event.name);
	name->setPlaceholderText("Sunday Morning");
	form->addRow("&Name", name);
	auto repeat = new QComboBox;
	repeat->addItems({"Special event · Once", "Daily", "Weekly", "Monthly · Same date", "Monthly · Same weekday position"});
	repeat->setCurrentIndex(int(event.repeat));
	repeat->setEnabled(event.series.isEmpty());
	form->addRow("&Repeat", repeat);
	auto date = dateField(event.first);
	form->addRow("&Date", date);
	auto start = new QTimeEdit(event.start);
	auto end = new QTimeEdit(event.end);
	start->setDisplayFormat("h:mm AP");
	end->setDisplayFormat("h:mm AP");
	end->setAccessibleName("End time");
	start->setAccessibleName("Start time");
	auto overnight = new VisibleCheckBox("Next day");
	overnight->setChecked(event.overnight);
	auto times = new QHBoxLayout;
	times->addWidget(start);
	times->addWidget(new QLabel("to"));
	times->addWidget(end);
	times->addWidget(overnight);
	form->addRow("Start", times);

	auto zone = new QComboBox;
	zone->setEditable(true);
	zone->setInsertPolicy(QComboBox::NoInsert);
	zone->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	for (const auto &id : QTimeZone::availableTimeZoneIds())
		zone->addItem(QString::fromUtf8(id));
	zone->setCurrentText(QString::fromUtf8(event.zone));
	zone->completer()->setCaseSensitivity(Qt::CaseInsensitive);
	zone->completer()->setFilterMode(Qt::MatchContains);
	form->addRow("Time &zone", zone);
	auto fold = new QComboBox;
	fold->addItems({"Ask if time repeats", "First occurrence", "Second occurrence"});
	fold->setCurrentIndex(int(event.fold));
	form->addRow("Clock change", fold);

	auto interval = new QSpinBox;
	interval->setRange(1, 12);
	interval->setValue(event.interval);
	auto limit = new VisibleCheckBox("Until");
	limit->setChecked(event.until.isValid());
	auto until = dateField(event.until.isValid() ? event.until : event.first.addMonths(3));
	until->setEnabled(limit->isChecked());
	QObject::connect(limit, &QCheckBox::toggled, until, &QWidget::setEnabled);
	auto cadence = new QHBoxLayout;
	cadence->addWidget(interval);
	cadence->addWidget(limit);
	cadence->addWidget(until);
	form->addRow("Every", cadence);
	QList<QToolButton *> days;
	auto week = new QHBoxLayout;
	week->setSpacing(3);
	for (int i = 0; i < 7; ++i) {
		auto day = new QToolButton;
		day->setText(QLocale().dayName(i + 1, QLocale::ShortFormat));
		day->setAccessibleName(QLocale().dayName(i + 1));
		day->setCheckable(true);
		day->setChecked(event.weekdays ? event.weekdays & (1 << i) : event.first.dayOfWeek() == i + 1);
		day->setFocusPolicy(Qt::StrongFocus);
		days << day;
		week->addWidget(day);
	}
	form->addRow("Days", week);
	// Follow changes to the first date until the operator chooses weekdays explicitly.
	bool manualDays = event.weekdays != 0;
	for (auto day : days)
		QObject::connect(day, &QToolButton::clicked, &dialog, [&] { manualDays = true; });
	QObject::connect(date, &QDateEdit::dateChanged, &dialog, [&](QDate selected) {
		if (!manualDays) {
			for (int i = 0; i < days.size(); ++i)
				days[i]->setChecked(i + 1 == selected.dayOfWeek());
		}
	});
	auto title = new QLineEdit(event.title);
	title->setToolTip("Use {event_name} and {date} to include the service and local date.");
	form->addRow("Title", title);
	auto description = new QPlainTextEdit(event.description);
	description->setMaximumHeight(65);
	form->addRow("Description", description);

	auto side = new QVBoxLayout;
	columns->addLayout(side, 1);
	auto group = new QGroupBox("Stream destinations");
	auto choices = new QVBoxLayout(group);
	auto destinations = new QListWidget;
	destinations->setItemDelegate(new DestinationDelegate(destinations));
	destinations->setResizeMode(QListView::Adjust);
	destinations->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	destinations->setSelectionMode(QAbstractItemView::NoSelection);
	destinations->setAccessibleName("Stream destinations");
	destinations->setWordWrap(true);
	choices->addWidget(destinations);
	for (auto it = streams.cbegin(); it != streams.cend(); ++it) {
		auto item = new QListWidgetItem(streamText(it.value()), destinations);
		item->setData(Qt::UserRole, it.key());
		item->setCheckState(event.destinations.value(it.key()) == it->platform ? Qt::Checked : Qt::Unchecked);
	}
	bool missing = false;
	for (auto it = event.destinations.cbegin(); it != event.destinations.cend(); ++it)
		missing |= streams.value(it.key()).platform != it.value();
	if (missing)
		choices->addWidget(
		    label("A stream is missing or changed. Saving replaces the selection with the checked streams."));
	auto availability = label(noneAvailable);
	availability->setStyleSheet("font-weight: bold;");
	choices->addWidget(availability);
	choices->addWidget(label(streams.isEmpty()
				     ? "Create a stream in Stream Outputs first."
				     : "Disabled streams can be scheduled. Selecting a stream leaves its permissions unchanged."));
	side->addWidget(group, 1);
	auto preview = new QGroupBox("Preview");
	auto previewLayout = new QVBoxLayout(preview);
	auto titlePreview = label({});
	titlePreview->setStyleSheet("font-weight: bold;");
	auto dates = label({});
	auto skip = new QPushButton("Skip this clock change");
	previewLayout->addWidget(titlePreview);
	previewLayout->addWidget(dates);
	previewLayout->addWidget(skip);
	side->addWidget(preview);
	auto status = label({});
	layout->addWidget(status);
	auto buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
	auto save = buttons->button(QDialogButtonBox::Save);
	save->setText(adding ? "Add to schedule" : "Save changes");
	layout->addWidget(buttons);

	Event draft = event;
	QDate invalidDate;
	auto update = [&] {
		draft.name = name->text().trimmed();
		draft.title = title->text().trimmed();
		draft.description = description->toPlainText();
		draft.first = date->date();
		draft.start = start->time();
		draft.end = end->time();
		draft.overnight = overnight->isChecked();
		draft.zone = zone->currentText().toUtf8();
		draft.fold = Fold(fold->currentIndex());
		draft.repeat = Repeat(repeat->currentIndex());
		const bool recurring = draft.repeat != Repeat::Once;
		if (!recurring)
			draft.excluded.clear();
		form->setRowVisible(cadence, recurring);
		form->setRowVisible(week, draft.repeat == Repeat::Weekly);
		interval->setSuffix(draft.repeat == Repeat::Daily    ? " day(s)"
				    : draft.repeat == Repeat::Weekly ? " week(s)"
								     : " month(s)");
		draft.interval = recurring ? interval->value() : 1;
		draft.until = recurring && limit->isChecked() ? until->date() : QDate();
		draft.weekdays = 0;
		for (int i = 0; i < 7; ++i)
			if (days[i]->isChecked() && draft.repeat == Repeat::Weekly)
				draft.weekdays |= 1 << i;
		draft.destinations.clear();
		bool available = false;
		for (int i = 0; i < destinations->count(); ++i) {
			auto item = destinations->item(i);
			const auto id = item->data(Qt::UserRole).toString();
			if (item->checkState() == Qt::Checked) {
				draft.destinations.insert(id, streams.value(id).platform);
				available |= streams.value(id).warning().isEmpty();
			}
		}
		availability->setVisible(!available);
		group->setTitle(QString("Stream destinations · %1 selected").arg(draft.destinations.size()));
		QString error = eventError(draft);
		const auto next = upcoming(draft, QDateTime::currentDateTimeUtc(), 3);
		titlePreview->setText(eventTitle(draft, next.isEmpty() ? draft.first : next.first().date));
		QStringList lines;
		invalidDate = {};
		for (const auto &o : next) {
			lines << windowText(draft, o);
			if (error.isEmpty() && !o.issue.isEmpty()) {
				error = o.issue;
				invalidDate = o.date;
			}
		}
		skip->setVisible(recurring && invalidDate.isValid());
		if (invalidDate.isValid())
			skip->setText("Skip " + invalidDate.toString(Qt::ISODate));
		if (next.isEmpty() && error.isEmpty())
			error = "No upcoming dates. Check the event window and repeat settings.";
		if (draft.repeat == Repeat::MonthDate || draft.repeat == Repeat::MonthWeekday)
			lines << "Months without this date or weekday position are skipped.";
		dates->setText(lines.join("\n"));
		status->setText(error.isEmpty() ? "Local plan only · Manual start required. Click OK in Settings to keep changes."
						: error);
		save->setEnabled(error.isEmpty());
	};
	QObject::connect(skip, &QPushButton::clicked, &dialog, [&] {
		if (invalidDate.isValid())
			draft.excluded.insert(invalidDate);
		update();
	});
	for (auto field : {name, title})
		QObject::connect(field, &QLineEdit::textChanged, &dialog, update);
	for (auto field : {date, until})
		QObject::connect(field, &QDateEdit::dateChanged, &dialog, update);
	for (auto field : {start, end})
		QObject::connect(field, &QTimeEdit::timeChanged, &dialog, update);
	for (auto field : {zone, repeat, fold})
		QObject::connect(field, &QComboBox::currentTextChanged, &dialog, update);
	for (auto field : {overnight, limit})
		QObject::connect(field, &QCheckBox::toggled, &dialog, update);
	for (auto day : days)
		QObject::connect(day, &QToolButton::toggled, &dialog, update);
	QObject::connect(interval, &QSpinBox::valueChanged, &dialog, update);
	QObject::connect(destinations, &QListWidget::itemChanged, &dialog, update);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
		update();
		if (save->isEnabled())
			dialog.accept();
	});
	update();
	if (dialog.exec() != QDialog::Accepted || !parent->isVisible())
		return false;
	event = draft;
	return true;
}

SchedulePage::SchedulePage(QWidget *parent) : QWidget(parent)
{
	auto layout = new QVBoxLayout(this);
	layout->setSpacing(10);
	auto top = new QHBoxLayout;
	auto heading = new QLabel("Schedule");
	auto font = heading->font();
	font.setPointSize(16);
	font.setBold(true);
	heading->setFont(font);
	top->addWidget(heading);
	top->addStretch();
	auto manage = new QPushButton("Manage streams");
	top->addWidget(manage);
	add = new QPushButton("+ Add Event");
	add->setAccessibleName("Add Event");
	add->setProperty("themeID", "addIconSmall");
	top->addWidget(add);
	layout->addLayout(top);
	layout->addWidget(label("Local plan · Manual start required. Saving an event never starts or publishes a stream."));
	tabs = new QTabBar;
	tabs->addTab("Upcoming");
	tabs->addTab("Manage events");
	tabs->setExpanding(false);
	layout->addWidget(tabs);
	list = new QTreeWidget;
	list->setAccessibleName("Scheduled events");
	list->setAlternatingRowColors(true);
	list->setWordWrap(true);
	list->setTextElideMode(Qt::ElideNone);
	list->setSelectionMode(QAbstractItemView::SingleSelection);
	list->setHeaderLabels({"Event and time", "Stream destinations", "Status"});
	list->header()->setStretchLastSection(false);
	list->header()->setSectionResizeMode(QHeaderView::Stretch);
	list->setStyleSheet("QTreeView::item { padding: 6px; }");
	layout->addWidget(list, 1);
	message = label({});
	layout->addWidget(message);
	auto actions = new QHBoxLayout;
	edit = new QPushButton("Edit");
	remove = new QPushButton("Cancel event");
	actions->addStretch();
	actions->addWidget(remove);
	actions->addWidget(edit);
	layout->addLayout(actions);
	connect(tabs, &QTabBar::currentChanged, this, [this] { refresh(); });
	connect(add, &QPushButton::clicked, this, [this] { modify(true, false); });
	connect(edit, &QPushButton::clicked, this, [this] { modify(false, false); });
	connect(remove, &QPushButton::clicked, this, [this] { modify(false, true); });
	connect(list, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) {
		if (!item->childCount())
			modify(false, false);
	});
	connect(manage, &QPushButton::clicked, this, [this] {
		if (auto nav = window()->findChild<QListWidget *>("settingsNavigation"))
			nav->setCurrentRow(1);
	});
}

void SchedulePage::setProfile(obs_data_t *draft)
{
	if (draft != profile)
		dirty = false;
	profile = draft;
	if (isVisible())
		refresh();
}

void SchedulePage::showEvent(QShowEvent *event)
{
	QWidget::showEvent(event);
	refresh();
}

static QString recurrence(const Event &event)
{
	if (event.repeat == Repeat::Once)
		return event.series.isEmpty() ? "Special event" : "Edited occurrence";
	const bool daily = event.repeat == Repeat::Daily;
	const bool weekly = event.repeat == Repeat::Weekly;
	QString text = daily ? "Daily" : weekly ? "Weekly" : "Monthly";
	if (event.interval > 1)
		text = QString("Every %1 %2").arg(event.interval).arg(daily ? "days" : weekly ? "weeks" : "months");
	if (weekly) {
		QStringList days;
		for (int day = 0; day < 7; ++day)
			if (event.weekdays & (1 << day))
				days << QLocale().dayName(day + 1, QLocale::ShortFormat);
		text += " · " + days.join(", ");
	} else if (event.repeat == Repeat::MonthDate) {
		text += QString(" · day %1").arg(event.first.day());
	} else if (event.repeat == Repeat::MonthWeekday) {
		const QStringList positions{"first", "second", "third", "fourth", "fifth"};
		text += " · " + positions.at((event.first.day() - 1) / 7) + " " + QLocale().dayName(event.first.dayOfWeek());
	}
	if (event.until.isValid())
		text += " · until " + event.until.toString(Qt::ISODate);
	return text;
}

void SchedulePage::refresh()
{
	QSet<QString> expanded;
	for (int i = 0; i < list->topLevelItemCount(); ++i) {
		auto item = list->topLevelItem(i);
		if (item->isExpanded())
			expanded.insert(item->data(0, Qt::UserRole + 2).toString());
	}
	list->clear();
	const auto plan = readSchedule(profile);
	const auto streams = scheduleStreams(profile);
	add->setEnabled(profile && plan.has_value());
	edit->setEnabled(false);
	remove->setEnabled(false);
	if (!profile || !plan) {
		message->setText("Schedule unavailable. Check your profile and saved events.");
		return;
	}
	const auto now = QDateTime::currentDateTimeUtc();
	const bool upcomingTab = tabs->currentIndex() == 0;
	list->setRootIsDecorated(upcomingTab);
	struct Row {
		int index;
		Occurrence when;
		QStringList conflicts;
	};
	QList<Row> rows;
	QMap<QString, int> series;
	for (int i = 0; i < plan->size(); ++i) {
		const auto &event = plan->at(i);
		if (upcomingTab) {
			if (event.repeat != Repeat::Once &&
			    (!event.until.isValid() || event.until >= now.toTimeZone(QTimeZone(event.zone)).date()))
				series.insert(event.id, i);
			for (const auto &o : upcoming(event, now, 12))
				rows.append({i, o, {}});
		} else if (!event.until.isValid() || event.until >= now.toTimeZone(QTimeZone(event.zone)).date()) {
			rows.append({i, upcoming(event, now, 1).value(0), {}});
		}
	}
	if (upcomingTab) {
		auto instant = [&](const Row &r) {
			if (r.when.start.isValid())
				return r.when.start;
			const auto &e = plan->at(r.index);
			return QDateTime(r.when.date, e.start, QTimeZone(e.zone));
		};
		std::stable_sort(rows.begin(), rows.end(), [&](const Row &a, const Row &b) { return instant(a) < instant(b); });
		for (int i = 0; i < rows.size(); ++i) {
			auto &a = rows[i];
			if (!a.when.issue.isEmpty())
				continue;
			for (int j = i + 1; j < rows.size() && instant(rows[j]) < a.when.end; ++j) {
				auto &b = rows[j];
				if (!overlaps(a.when, b.when))
					continue;
				const auto &left = plan->at(a.index);
				const auto &right = plan->at(b.index);
				QStringList shared;
				for (const auto &id : left.destinations.keys())
					if (right.destinations.contains(id))
						shared << streams.value(id).name;
				const auto suffix = shared.isEmpty() ? QString() : " · " + shared.join(", ");
				a.conflicts << right.name + suffix;
				b.conflicts << left.name + suffix;
			}
		}
	}
	QMap<int, QTreeWidgetItem *> parents;
	QSet<int> laterWarnings;
	for (const auto &r : rows) {
		const auto &event = plan->at(r.index);
		QStringList names, status;
		bool available = false;
		for (auto it = event.destinations.cbegin(); it != event.destinations.cend(); ++it) {
			const auto stream = streams.value(it.key());
			if (stream.platform != it.value()) {
				names << "Missing or changed stream";
				status << "Not ready · Review destinations";
			} else {
				names << stream.label + " · " + stream.name;
				const auto warning = stream.warning();
				if (warning.isEmpty())
					available = true;
				else
					status << "Not ready · " + stream.name + " · " + warning;
			}
		}
		if (!available)
			status.prepend(noneAvailable);
		if (!r.when.issue.isEmpty())
			status << r.when.issue;
		if (!r.conflicts.isEmpty())
			status << "Overlap with " + r.conflicts.join(", ");
		const QString when = r.when.date.isValid() ? windowText(event, r.when) : "No upcoming dates";
		const auto zone = QString::fromUtf8(event.zone);
		const auto warningIcon = style()->standardIcon(QStyle::SP_MessageBoxWarning);
		auto makeItem = [&](QString summary, int index, QDate date) {
			auto item = new QTreeWidgetItem(
			    QStringList{summary, names.join("\n"), status.isEmpty() ? "Manual start" : status.join("\n")});
			item->setData(0, Qt::UserRole, index);
			item->setData(0, Qt::UserRole + 1, date);
			if (!status.isEmpty())
				item->setIcon(2, warningIcon);
			return item;
		};
		// Rows are sorted by instant. The first child supplies the next window and its actual destinations.
		const int owner = series.value(event.series, r.index);
		const auto &rule = plan->at(owner);
		const bool recurring = rule.repeat != Repeat::Once;
		auto parent = parents.value(owner);
		if (!parent) {
			const QString title = recurring || !upcomingTab ? rule.name : eventTitle(event, r.when.date);
			const QString next =
			    recurring && r.when.date.isValid() ? (owner == r.index ? "Next · " : "Next (edited) · ") : "";
			parent = makeItem(title + "\n" + recurrence(rule) + "\n" + next + when + "\n" + zone, owner, {});
			list->addTopLevelItem(parent);
			parent->setData(0, Qt::UserRole + 2, rule.id);
			parents.insert(owner, parent);
		} else if (!status.isEmpty() && !laterWarnings.contains(owner) && parent->child(0)->text(2) != status.join("\n")) {
			laterWarnings.insert(owner);
			parent->setText(2, parent->text(2) + "\nReview later dates");
			parent->setIcon(2, warningIcon);
		}
		if (upcomingTab && recurring) {
			const auto title = eventTitle(event, r.when.date) + (owner == r.index ? "" : " · Edited");
			parent->addChild(makeItem(title + "\n" + when + "\n" + zone, r.index, r.when.date));
			if (expanded.contains(rule.id))
				parent->setExpanded(true);
		}
	}
	edit->setEnabled(!rows.isEmpty());
	remove->setEnabled(!rows.isEmpty());
	if (!rows.isEmpty())
		list->setCurrentItem(list->topLevelItem(0));
	if (streams.isEmpty())
		message->setText("Add a supported stream in Stream Outputs to plan an event. Disabled streams are allowed.");
	else if (rows.isEmpty())
		message->setText("No events here yet. Choose + Add Event to plan a service.");
	else
		message->setText(upcomingTab ? "Expand a series to see individual dates. Times shown in each event’s time zone."
					     : "Edit a series here or choose a single date in Upcoming.");
}

bool SchedulePage::confirmStreamChange(obs_data_t *row, bool removing)
{
	const auto plan = readSchedule(profile);
	if (!plan)
		return false;
	const auto id = QUuid(QString::fromUtf8(obs_data_get_string(row, "cbm_id"))).toString(QUuid::WithoutBraces);
	QStringList affected;
	for (const auto &event : *plan)
		if (event.destinations.contains(id) && !upcoming(event, QDateTime::currentDateTimeUtc(), 1).isEmpty())
			affected << event.name;
	if (affected.isEmpty())
		return true;
	const auto warning = removing
				 ? "Removing this stream leaves these events without this destination. Review them in Schedule."
				 : "This stream is used by these events. Changes may require you to enable it again.";
	QMessageBox box(QMessageBox::Question, "Scheduled stream", warning, QMessageBox::Ok | QMessageBox::Cancel, this);
	box.setTextFormat(Qt::PlainText);
	box.setInformativeText(affected.join("\n"));
	box.setDefaultButton(QMessageBox::Cancel);
	return box.exec() == QMessageBox::Ok && window()->isVisible();
}

void SchedulePage::modify(bool adding, bool cancel)
{
	auto plan = readSchedule(profile);
	if (!plan || (!adding && !list->currentItem()))
		return;
	const int index = adding ? -1 : list->currentItem()->data(0, Qt::UserRole).toInt();
	if (!adding && (index < 0 || index >= plan->size()))
		return;
	Event event = adding ? Event{} : plan->at(index);
	const auto date = adding ? QDate{} : list->currentItem()->data(0, Qt::UserRole + 1).toDate();
	const auto today = QDateTime::currentDateTimeUtc().toTimeZone(QTimeZone(event.zone)).date();
	const bool series = !adding && event.repeat != Repeat::Once;
	bool single = false;
	if (series) {
		QMessageBox scope(QMessageBox::Question, cancel ? "Cancel recurring event" : "Edit recurring event",
				  "Which dates should change?", QMessageBox::Cancel, this);
		scope.setTextFormat(Qt::PlainText);
		scope.setInformativeText(event.name + "\n" +
					 (date.isValid() ? date.toString(Qt::ISODate) : event.first.toString(Qt::ISODate)) + " · " +
					 QString::number(event.excluded.size()) +
					 " exceptions. Series changes apply from today. Separately edited dates stay independent.");
		auto one = date.isValid() ? scope.addButton("Only this occurrence", QMessageBox::ActionRole) : nullptr;
		auto all = scope.addButton("Entire series", QMessageBox::ActionRole);
		scope.exec();
		single = one && scope.clickedButton() == one;
		if ((!single && scope.clickedButton() != all) || !isVisible())
			return;
	}
	if (single) {
		(*plan)[index].excluded.insert(date);
		event.series = event.id;
		event.original = date;
		event.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		event.repeat = Repeat::Once;
		event.first = date;
		event.until = {};
		event.excluded.clear();
	}
	if (cancel) {
		QMessageBox confirm(QMessageBox::Question, "Cancel event", "Remove from the local schedule?",
				    QMessageBox::Yes | QMessageBox::No, this);
		confirm.setTextFormat(Qt::PlainText);
		confirm.setInformativeText(event.name + " · " +
					   (single			   ? date.toString(Qt::ISODate)
					    : event.repeat == Repeat::Once ? event.first.toString(Qt::ISODate)
									   : QString("Entire series")));
		confirm.setDefaultButton(QMessageBox::No);
		if (confirm.exec() != QMessageBox::Yes || !isVisible())
			return;
		if (series && !single)
			reviseSeries(*plan, index, today, std::nullopt);
		else if (!single)
			plan->removeAt(index);
	} else {
		if (!editEvent(this, event, scheduleStreams(profile), adding))
			return;
		if (adding || single)
			plan->append(event);
		else if (series)
			reviseSeries(*plan, index, today, event);
		else
			(*plan)[index] = event;
	}
	if (!writeSchedule(profile, *plan)) {
		QMessageBox::warning(this, "Schedule", "Could not validate the schedule. No changes applied.");
		return;
	}
	dirty = true;
	refresh();
}

} // namespace cbm
