// Modified by Church Broadcast Manager on 2026-12-19. Size the dock for its streams and allow scrolling.
// Modified by the Church Broadcast Manager project on 2026-12-18. Revoke on profile transitions and require explicit identity.
// Modified by the Church Broadcast Manager project on 2026-12-18. Isolate runtime names, configuration and diagnostics.
// Modified by the Church Broadcast Manager project on 2026-12-18. Establish independent build, module and package identity.
// Modified by the Church Broadcast Manager project on 2026-12-18. Use only the RTMP output for authorized RTMPS routes.
// Modified by the Church Broadcast Manager project on 2026-12-17. Disable delegated vertical streaming and restrict authorization to the current profile session.
// Modified by the Church Broadcast Manager project on 2026-12-17. Revalidate each owned output attempt and disable implicit retries.
// Modified by the Church Broadcast Manager project on 2026-12-17. Added explicit destination enablement controls.
// Modified by the Church Broadcast Manager project on 2026-12-17. Removed updater, telemetry, promotions and plugin-specific WebSocket controls and events.
#include "config-utils.hpp"
#include "multistream.hpp"
#include "obs-module.h"
#include "cbm-version.hpp"
#include "runtime-config.hpp"
#include <obs-frontend-api.h>
#include <QGroupBox>
#include <QLabel>
#include <QInputDialog>
#include <QEventLoop>
#include <QThread>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include "stream-scroll-area.hpp"
#include <QVBoxLayout>
#include <util/config-file.h>
#include <util/platform.h>

OBS_DECLARE_MODULE()
OBS_MODULE_AUTHOR(CBM_AUTHOR " (based on Aitum Multistream by Aitum and Exeldro)");
OBS_MODULE_USE_DEFAULT_LOCALE(CBM_MODULE_NAME, "en-US")

static QString moduleSettingsPath();
static CbmDock *multistream_dock = nullptr;

bool obs_module_load(void)
{
	blog(LOG_INFO, "[Church Broadcast Manager] loaded version %s", PROJECT_VERSION);

	const auto main_window = static_cast<QMainWindow *>(obs_frontend_get_main_window());
	multistream_dock = new CbmDock(main_window);
	if (!obs_frontend_add_dock_by_id("ChurchBroadcastManagerDock", CBM_DISPLAY_NAME, multistream_dock)) {
		blog(LOG_ERROR, "[Church Broadcast Manager] Dock registration failed");
		delete multistream_dock;
		return false;
	}
	return true;
}

void obs_module_unload()
{
	if (multistream_dock) {
		delete multistream_dock;
	}
}

const char *obs_module_name(void)
{
	return CBM_DISPLAY_NAME;
}

void RemoveWidget(QWidget *widget);

void RemoveLayoutItem(QLayoutItem *item)
{
	if (!item) {
		return;
	}
	RemoveWidget(item->widget());
	if (item->layout()) {
		while (QLayoutItem *item2 = item->layout()->takeAt(0)) {
			RemoveLayoutItem(item2);
		}
	}
	delete item;
}

void RemoveWidget(QWidget *widget)
{
	if (!widget) {
		return;
	}
	if (widget->layout()) {
		auto l = widget->layout();
		QLayoutItem *item;
		while (l->count() > 0 && (item = l->takeAt(0))) {
			RemoveLayoutItem(item);
		}
		delete l;
	}
	delete widget;
}

// Output button styling
void CbmDock::outputButtonStyle(QPushButton *button)
{
	button->setMinimumHeight(24);
	if (button->property("cbmDestinationDisabled").toBool())
		button->setEnabled(button->isChecked());

	std::string baseStyles = "min-width: 30px; padding: 2px 10px; border-width: 2px;";

	button->setStyleSheet(QString::fromUtf8(baseStyles + (button->isChecked() ? "background: rgb(0,210,153);" : "")));

	button->setIcon(button->isChecked() ? streamActiveIcon : streamInactiveIcon);
}

// Common styling things here
auto canvasGroupStyle = QString("padding: 0px 0px 0px 0px;");                          // Main Canvas
auto canvasGroupHeaderStyle = QString("padding: 0px 0px 0px 0px; font-weight: bold;"); // header of each group
auto outputTitleStyle = QString("QLabel{}");                                           // "Built -in stream"
auto outputGroupStyle = QString("background-color: %1; padding: 0px;")
				.arg(QPalette().color(QPalette::ColorRole::Mid).name(QColor::HexRgb)); // wrapper around above

auto outputPlatformIconSize = 36;

config_t *get_user_config(void)
{
	return obs_frontend_get_user_config();
}

CbmDock::CbmDock(QWidget *parent) : QFrame(parent)
{
	setMinimumSize(260, 150);
	setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
	// Main layout
	mainLayout = new QVBoxLayout;
	mainLayout->setContentsMargins(0, 0, 0, 0);
	setLayout(mainLayout);

	auto t = new QWidget;
	auto tl = new QVBoxLayout;
	tl->setSpacing(8); // between canvas groups
	tl->setContentsMargins(0, 0, 0, 0);
	t->setStyleSheet(QString("padding: 0px; margin:0px;"));
	t->setLayout(tl);

	// Group for built in canvas
	auto mainCanvasGroup = new QGroupBox;
	mainCanvasGroup->setStyleSheet(canvasGroupStyle);

	mainCanvasLayout = new QVBoxLayout;
	mainCanvasLayout->setSpacing(4); // between outputs on main canvas

	// Layout for header row
	auto mainCanvasTitleRowLayout = new QHBoxLayout;

	auto mainCanvasLabel = new QLabel(QString::fromUtf8(obs_module_text("MainCanvas")));
	mainCanvasLabel->setStyleSheet(canvasGroupHeaderStyle);
	mainCanvasTitleRowLayout->addWidget(mainCanvasLabel);

	mainCanvasLayout->addLayout(mainCanvasTitleRowLayout);

	// We store the actual outputs here
	mainCanvasOutputLayout = new QVBoxLayout;
	mainCanvasOutputLayout->setSpacing(4); // between outputs on main canvas

	auto mainStreamGroup = new QGroupBox;
	mainStreamGroup->setStyleSheet(outputGroupStyle);

	auto mainStreamLayout = new QVBoxLayout;

	auto l2 = new QHBoxLayout;

	// Label for built in stream
	auto bisHeaderLabel = new QLabel(QString::fromUtf8(obs_module_text("BuiltinStream")));
	bisHeaderLabel->setStyleSheet(outputTitleStyle);

	l2->addWidget(bisHeaderLabel, 1);

	mainStreamButton = new QPushButton;
	mainStreamButton->setObjectName(QStringLiteral("cbmMainStream"));
	mainStreamButton->setIcon(streamInactiveIcon);
	mainStreamButton->setCheckable(true);
	mainStreamButton->setChecked(false);

	outputButtonStyle(mainStreamButton);

	connect(mainStreamButton, &QPushButton::clicked, [this] {
		const auto config = get_user_config();
		if (obs_frontend_streaming_active()) {
			bool stop = true;
			bool warnBeforeStreamStop = config_get_bool(config, "BasicWindow", "WarnBeforeStoppingStream");
			if (warnBeforeStreamStop && isVisible()) {
				auto button = QMessageBox::question(
					this, QString::fromUtf8(obs_frontend_get_locale_string("ConfirmStop.Title")),
					QString::fromUtf8(obs_frontend_get_locale_string("ConfirmStop.Text")),
					QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
				if (button == QMessageBox::No) {
					stop = false;
				}
			}
			if (stop) {
				obs_frontend_streaming_stop();
				mainStreamButton->setChecked(false);
			} else {
				mainStreamButton->setChecked(true);
			}
		} else {
			bool warnBeforeStreamStart = config_get_bool(config, "BasicWindow", "WarnBeforeStartingStream");
			if (warnBeforeStreamStart && isVisible()) {
				auto button = QMessageBox::question(
					this, QString::fromUtf8(obs_frontend_get_locale_string("ConfirmStart.Title")),
					QString::fromUtf8(obs_frontend_get_locale_string("ConfirmStart.Text")),
					QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
				if (button == QMessageBox::No) {
					mainStreamButton->setChecked(false);
				} else {
					obs_frontend_streaming_start();
				}
			} else {
				obs_frontend_streaming_start();
			}
			mainStreamButton->setChecked(true);
		}
		outputButtonStyle(mainStreamButton);
	});
	//streamButton->setSizePolicy(sp2);
	mainStreamButton->setToolTip(QString::fromUtf8(obs_module_text("Stream")));
	l2->addWidget(mainStreamButton);
	mainStreamLayout->addLayout(l2);

	mainStreamGroup->setLayout(mainStreamLayout);

	mainCanvasOutputLayout->addWidget(mainStreamGroup);

	mainCanvasLayout->addLayout(mainCanvasOutputLayout);
	mainCanvasGroup->setLayout(mainCanvasLayout);

	tl->addWidget(mainCanvasGroup);

	tl->addStretch(1);

	mainLayout->addWidget(new cbm::StreamScrollArea(t), 1);

	// Bottom Button Row
	auto buttonRow = new QHBoxLayout;
	buttonRow->setContentsMargins(8, 6, 8, 4);
	buttonRow->setSpacing(8);

	// Config Button
	configButton = new QPushButton;
	configButton->setMinimumHeight(30);
	configButton->setProperty("themeID", "configIconSmall");
	configButton->setProperty("class", "icon-gear");
	configButton->setFlat(true);
	configButton->setAutoDefault(false);
	//configButton->setSizePolicy(sp2);
	configButton->setToolTip(QString::fromUtf8(obs_module_text("BroadcastManagerSettings")));
	QPushButton::connect(configButton, &QPushButton::clicked, [this] {
		const bool alreadyBound = current_config && ProfileMatches();
		if (configDialog || !SelectProfile())
			return;
		const auto opened = generation;
		CbmSettingsDialog editor((QMainWindow *)obs_frontend_get_main_window());
		configDialog = &editor;
		OBSData originalProfile = current_config;
		auto settings = obs_data_create();
		if (current_config) {
			obs_data_apply(settings, current_config);
			OBSDataArrayAutoRelease rows = obs_data_get_array(current_config, "outputs");
			if (rows)
				obs_data_set_array(settings, "outputs", cbm::copyDestinations(rows, false));
		}
		// Selection is blocked while any CBM output is still in flight.
		editor.LoadOutputStats({}, oldVideo);
		editor.LoadSettings(settings);
		editor.setResult(QDialog::Rejected);
		// The modal event loop can process a profile switch while editing.
		const bool accepted = editor.exec() == QDialog::Accepted;
		configDialog = nullptr;
		if (generation == opened && current_config == originalProfile.Get()) {
			bool valid = ProfileMatches();
			QString problem = tr("Settings changed or could not be saved. Check the CBM file.");
			if (valid && accepted) {
#ifdef CBM_WITH_NATIVE_CREDENTIALS
				valid = runCredentials([settings, keys = editor.draftKeys()](auto &vault) {
					return vault.save(settings, keys);
				});
				if (credentials && !credentials->warning.isEmpty())
					problem = credentials->warning;
#else
				valid = cbm::commitProfile(moduleSettingsPath(), choice, settings);
#endif
			}
			if (!valid && generation == opened) {
				DetachProfile();
				QMessageBox::warning(this, tr("CBM disabled"), problem);
			} else if (valid && accepted) {
				obs_data_release(current_config);
				current_config = settings;
				obs_data_addref(current_config);
				LoadSettings();
			} else if (!alreadyBound && generation == opened) {
				DetachProfile();
			}
		}
		obs_data_release(settings);
	});

	buttonRow->addWidget(configButton);

	mainLayout->addLayout(buttonRow);

	obs_frontend_add_event_callback(frontend_event, this);

	mainVideo = obs_get_video();
	connect(&videoCheckTimer, &QTimer::timeout, [this] {
		if (exiting) {
			return;
		}
		if (obs_get_video() != mainVideo) {
			oldVideo.push_back(mainVideo);
			mainVideo = obs_get_video();
			for (auto it = outputs.begin(); it != outputs.end(); it++) {
				auto venc = obs_output_get_video_encoder(it->output);
				if (venc && !obs_encoder_active(venc)) {
					obs_encoder_set_video(venc, mainVideo);
				}
			}
		}

		int idx = 0;
		while (auto item = mainCanvasOutputLayout->itemAt(idx++)) {
			auto streamGroup = item->widget();
			if (idx == 1) {
				auto active = obs_frontend_streaming_active();
				foreach(QObject * c, streamGroup->children())
				{
					std::string cn = c->metaObject()->className();
					if (cn == "QPushButton") {
						auto pb = (QPushButton *)c;
						if (pb->isChecked() != active) {
							pb->setChecked(active);
							outputButtonStyle(pb);
						}
					}
				}
				continue;
			}
			std::string name = streamGroup->property("cbmDestinationName").toString().toUtf8().constData();
			if (name.empty()) {
				continue;
			}
			for (auto it = outputs.begin(); it != outputs.end(); it++) {
				if (it->name != name) {
					continue;
				}

				auto active = obs_output_active(it->output);
				foreach(QObject * c, streamGroup->children())
				{
					std::string cn = c->metaObject()->className();
					if (cn == "QPushButton") {
						auto pb = (QPushButton *)c;
						if (pb->isChecked() != active) {
							pb->setChecked(active);
							outputButtonStyle(pb);
						}
					}
				}
			}
		}

	});
	videoCheckTimer.start(500);
	configButton->setEnabled(false);
}

void CbmDock::ReleaseOutput(const OwnedOutput &entry)
{
	auto signal = obs_output_get_signal_handler(entry.output);
	signal_handler_disconnect(signal, "start", stream_output_start, this);
	signal_handler_disconnect(signal, "stop", stream_output_stop, this);
	obs_output_release(entry.output);
	obs_service_release(entry.service);
}

CbmDock::~CbmDock()
{
	videoCheckTimer.stop();
	obs_frontend_remove_event_callback(frontend_event, this);
	cbm::leaveProfile(current_config, outputs, obs_output_force_stop);
	for (const auto &entry : outputs)
		ReleaseOutput(entry);
	obs_data_release(current_config);
	multistream_dock = nullptr;
}

void CbmDock::frontend_event(enum obs_frontend_event event, void *private_data)
{
	auto md = (CbmDock *)private_data;
	if (event == OBS_FRONTEND_EVENT_PROFILE_CHANGING || event == OBS_FRONTEND_EVENT_PROFILE_CHANGED ||
	    event == OBS_FRONTEND_EVENT_PROFILE_RENAMED || event == OBS_FRONTEND_EVENT_FINISHED_LOADING ||
	    event == OBS_FRONTEND_EVENT_EXIT) {
		md->exiting = event == OBS_FRONTEND_EVENT_EXIT;
		md->ready = !md->exiting && event != OBS_FRONTEND_EVENT_PROFILE_CHANGING;
		md->configButton->setEnabled(md->ready);
		md->DetachProfile();
	} else if (event == OBS_FRONTEND_EVENT_STREAMING_STARTING || event == OBS_FRONTEND_EVENT_STREAMING_STARTED) {
		md->mainStreamButton->setChecked(true);
		md->outputButtonStyle(md->mainStreamButton);
		md->mainStreamButton->setIcon(md->streamActiveIcon);
		md->storeMainStreamEncoders();
	} else if (event == OBS_FRONTEND_EVENT_STREAMING_STOPPING || event == OBS_FRONTEND_EVENT_STREAMING_STOPPED) {
		md->mainStreamButton->setChecked(false);
		md->outputButtonStyle(md->mainStreamButton);
	}
}

static QString moduleSettingsPath()
{
	char *raw = obs_module_config_path(cbm::settingsFile);
	const auto path = QString::fromUtf8(raw);
	bfree(raw);
	return path;
}

static bool activeProfile(QString &name, QString &path)
{
	char *rawName = obs_frontend_get_current_profile();
	char *rawPath = obs_frontend_get_current_profile_path();
	name = QString::fromUtf8(rawName);
	path = QString::fromUtf8(rawPath);
	bfree(rawName);
	bfree(rawPath);
	return !name.trimmed().isEmpty() && !path.trimmed().isEmpty();
}

bool CbmDock::ProfileMatches() const
{
	QString name, path;
	QByteArray bytes;
	return ready && current_config && activeProfile(name, path) && name == boundName && path == boundPath &&
	       cbm::loadConfig(moduleSettingsPath(), &bytes) && bytes == choice.snapshot;
}

void CbmDock::DetachProfile()
{
	++generation;
#ifdef CBM_WITH_NATIVE_CREDENTIALS
	if (credentials)
		credentials->cancel();
	credentials.reset();
#endif
	// Drop delayed frames too. Only this dock's successfully started outputs
	// are in this collection. Native OBS streaming is independent.
	cbm::leaveProfile(current_config, outputs, obs_output_force_stop);
	obs_data_release(current_config);
	current_config = nullptr;
	choice = {};
	boundName.clear();
	boundPath.clear();
	if (configDialog)
		configDialog->reject();
	// The last queued stop callback clears the old controls.
	if (!exiting && outputs.empty())
		LoadSettings();
}

#ifdef CBM_WITH_NATIVE_CREDENTIALS
// Keep the UI responsive to profile changes while serializing vault calls.
// Only detached rows reach the worker. Drain it before releasing those rows.
bool CbmDock::runCredentials(std::function<bool(cbm::ProfileCredentials &)> task)
{
	if (busy || !credentials)
		return false;
	busy = true;
	auto vault = credentials;
	const auto started = generation;
	bool ok = false;
	QEventLoop wait;
	QTimer timeout;
	timeout.setSingleShot(true);
	connect(&timeout, &QTimer::timeout, &wait, [vault] { vault->cancel(); });
	std::unique_ptr<QThread> worker(QThread::create([&] { ok = task(*vault); }));
	connect(worker.get(), &QThread::finished, &wait, &QEventLoop::quit, Qt::QueuedConnection);
	timeout.start(30000);
	worker->start();
	wait.exec(QEventLoop::ExcludeUserInputEvents);
	worker->wait();
	busy = false;
	if (!ok || generation != started || credentials != vault || !timeout.isActive())
		return false;
	choice = vault->choice;
	return ProfileMatches();
}

bool CbmDock::refreshCredentials()
{
	OBSDataAutoRelease copy = obs_data_create();
	obs_data_apply(copy, current_config);
	cbm::clearAuthorizations(copy);
	const auto opened = generation;
	if (!runCredentials([&](auto &vault) { return vault.refresh(copy); })) {
		if (opened == generation) {
			DetachProfile();
			QMessageBox::warning(this, tr("CBM disabled"), tr("Could not verify settings or secure storage. Reopen CBM settings."));
		}
		return false;
	}
	obs_data_release(current_config);
	current_config = copy.Get();
	obs_data_addref(current_config);
	LoadSettings();
	return true;
}
#endif

bool CbmDock::SelectProfile()
{
	if (!ready || !outputs.empty()) {
		QMessageBox::warning(this, tr("CBM settings"), tr("Wait for profile loading and active outputs to finish."));
		return false;
	}
#ifdef CBM_WITH_NATIVE_CREDENTIALS
	if (busy)
		return false;
	if (current_config && ProfileMatches())
		return refreshCredentials();
#else
	if (current_config && ProfileMatches())
		return true;
#endif
	DetachProfile();
	const auto start = generation;
	QString name, path;
	cbm::ProfileChoice pending;
	auto config = cbm::loadConfig(moduleSettingsPath(), &pending.snapshot);
	if (!config || !activeProfile(name, path)) {
		QMessageBox::warning(this, tr("CBM disabled"), tr("Check the active OBS profile and CBM settings file."));
		return false;
	}
	OBSDataArrayAutoRelease list = obs_data_get_array(config, "profiles");
	QStringList options{tr("Choose an action"), tr("Create a separate empty CBM profile")};
	for (size_t i = 0; i < obs_data_array_count(list); ++i) {
		OBSDataAutoRelease item = obs_data_array_item(list, i);
		const auto id = QString::fromUtf8(obs_data_get_string(item, "cbm_profile_id"));
		options << tr("%1. %2 [%3]").arg(i + 1).arg(QString::fromUtf8(obs_data_get_string(item, "name")),
							   id.isEmpty() ? tr("legacy") : id);
	}
	bool ok = false;
	const auto result = QInputDialog::getItem(this, tr("CBM profile"), tr("OBS profile %1 — choose settings").arg(name.toHtmlEscaped()),
						  options, 0, false, &ok);
	const int selected = options.indexOf(result);
	if (!ok || selected < 1 || generation != start)
		return false;
	pending.index = selected == 1 ? cbm::ProfileChoice::createNew : selected - 2;
	if (pending.index >= 0 &&
	    QMessageBox::question(this, tr("Confirm profile identity"),
				  tr("Is this the same profile, possibly renamed? Saving updates this record. "
				     "For a duplicate, cancel and create a separate empty profile."),
				  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
		return false;
	QString now, location;
	if (generation != start || !ready || !outputs.empty() || !activeProfile(now, location) || now != name || location != path)
		return false;
	auto profile = cbm::chooseProfile(moduleSettingsPath(), pending, name);
	if (!profile) {
		QMessageBox::warning(this, tr("CBM disabled"), tr("Settings changed or are invalid. Review the CBM file."));
		return false;
	}
	choice = pending;
	boundName = name;
	boundPath = path;
	current_config = profile.Get();
	obs_data_addref(current_config);
#ifdef CBM_WITH_NATIVE_CREDENTIALS
	credentials = std::make_shared<cbm::ProfileCredentials>(moduleSettingsPath(), choice);
	return refreshCredentials();
#else
	LoadSettings();
	return true;
#endif
}

void CbmDock::LoadSettings()
{

	auto outputs2 = current_config ? obs_data_get_array(current_config, "outputs") : nullptr;
	int idx = 1;
	while (auto item = mainCanvasOutputLayout->itemAt(idx)) {
		auto streamGroup = item->widget();
		mainCanvasOutputLayout->removeWidget(streamGroup);
		// A profile change may arrive inside the button's confirmation dialog.
		streamGroup->setEnabled(false);
		streamGroup->hide();
		streamGroup->deleteLater();
	}

	obs_data_array_enum(
		outputs2,
		[](obs_data_t *data2, void *param) {
			auto d = (CbmDock *)param;
			d->LoadOutput(data2);
		},
		this);
	obs_data_array_release(outputs2);
}

void CbmDock::LoadOutput(obs_data_t *output_data)
{
	auto nameChars = obs_data_get_string(output_data, "name");
	auto name = QString::fromUtf8(nameChars);
	{
		for (int i = 1; i < mainCanvasOutputLayout->count(); i++) {
			auto item = mainCanvasOutputLayout->itemAt(i);
			auto oName = item->widget()->property("cbmDestinationName").toString();
			if (oName == name) {
				return;
			}
		}
	}
	auto streamButton = new QPushButton;
	auto streamGroup = new QGroupBox;
	streamGroup->setStyleSheet(outputGroupStyle);
	streamGroup->setProperty("cbmDestinationName", name);
	auto streamLayout = new QVBoxLayout;

	auto l2 = new QHBoxLayout;

	auto endpoint = QString::fromUtf8(cbm::server(output_data));
	auto platformIconLabel = new QLabel;
	auto platformIcon = ConfigUtils::getPlatformIconFromEndpoint(endpoint);

	platformIconLabel->setPixmap(platformIcon.pixmap(outputPlatformIconSize, outputPlatformIconSize));

	l2->addWidget(platformIconLabel);

	const auto ticket = cbm::ticketFor(output_data);
	const bool disabled = ticket.activation.isEmpty();
	streamButton->setProperty("cbmDestinationDisabled", disabled);
	if (disabled)
		name += QStringLiteral(" — ") + QString::fromUtf8(obs_frontend_get_locale_string("PluginManager.Status.Disabled"));
	auto streamName = new QLabel(name);
	streamName->setTextFormat(Qt::PlainText);
	streamName->setToolTip(QString::fromUtf8(obs_data_get_string(output_data, "cbm_warning")));
	streamName->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
	l2->addWidget(streamName, 1);

	streamButton->setMinimumHeight(30);
	streamButton->setObjectName(QStringLiteral("cbmDestinationStream"));
	streamButton->setIcon(streamInactiveIcon);
	streamButton->setCheckable(true);
	streamButton->setChecked(false);
	outputButtonStyle(streamButton);

	{
		connect(streamButton, &QPushButton::clicked, this, [this, streamButton, output_name = std::string(nameChars), ticket] {
			QPointer<QPushButton> guard(streamButton); // A nested dialog may outlive this row.
			const auto clicked = generation;
			if (streamButton->isChecked()) {
				blog(LOG_INFO, "[Church Broadcast Manager] start stream clicked '%s'",
				     output_name.c_str());
				if (!StartOutput(ticket, streamButton) && guard) {
					streamButton->setChecked(false);
				}
			} else {
				bool stop = true;
				bool warnBeforeStreamStop =
					config_get_bool(get_user_config(), "BasicWindow", "WarnBeforeStoppingStream");
				if (warnBeforeStreamStop && isVisible()) {
					auto button = QMessageBox::question(
						this, QString::fromUtf8(obs_frontend_get_locale_string("ConfirmStop.Title")),
						QString::fromUtf8(obs_frontend_get_locale_string("ConfirmStop.Text")),
						QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
					if (button == QMessageBox::No) {
						stop = false;
					}
				}
				if (!guard || clicked != generation)
					return;
				if (stop) {
					for (const auto &entry : outputs) {
						if (entry.button == streamButton && !entry.stopping)
							obs_output_stop(entry.output);
					}
				} else {
					streamButton->setChecked(true);
				}
			}
			if (guard)
				outputButtonStyle(streamButton);
		});
	}
	//streamButton->setSizePolicy(sp2);
	streamButton->setToolTip(QString::fromUtf8(obs_module_text("Stream")));
	l2->addWidget(streamButton);
	streamLayout->addLayout(l2);

	streamGroup->setLayout(streamLayout);

	mainCanvasOutputLayout->addWidget(streamGroup);
}

bool CbmDock::StartOutput(const cbm::DestinationTicket &ticket, QPushButton *streamButton)
{
	const auto requested = generation;
	if (!ProfileMatches()) {
		DetachProfile();
		blog(LOG_ERROR, "[Church Broadcast Manager] Profile verification failed. Reopen CBM settings.");
		return false;
	}
	bool warnBeforeStreamStart = config_get_bool(get_user_config(), "BasicWindow", "WarnBeforeStartingStream");
	if (warnBeforeStreamStart && isVisible()) {
		auto button = QMessageBox::question(this, QString::fromUtf8(obs_frontend_get_locale_string("ConfirmStart.Title")),
						    QString::fromUtf8(obs_frontend_get_locale_string("ConfirmStart.Text")),
						    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
		if (button == QMessageBox::No) {
			return false;
		}
	}

	if (generation != requested)
		return false;
	if (!ProfileMatches()) {
		DetachProfile();
		return false;
	}
	OBSDataArrayAutoRelease rows = obs_data_get_array(current_config, "outputs");
	auto reviewed = cbm::resolveDestination(rows, ticket);
	if (!reviewed)
		return false;

	// Keep the service inputs independent of any later edits to the live row.
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_apply(settings, reviewed);
#ifdef CBM_WITH_NATIVE_CREDENTIALS
	QByteArray key;
	QPointer<QPushButton> guard(streamButton);
	const bool verifiedKey = runCredentials([&](auto &vault) {
		key = vault.read(settings);
		return !key.isEmpty();
	});
	if (!verifiedKey || !guard || !cbm::matchesReviewedDestination(reviewed, settings)) {
		if (generation == requested) {
			const auto reason = credentials ? credentials->warning : QString();
			cbm::setEnabled(reviewed, false);
			if (outputs.empty())
				LoadSettings();
			QMessageBox::warning(this, tr("Stream disabled"),
					     reason.isEmpty() ? tr("Reopen CBM settings to check credentials.") : reason);
		}
		return false;
	}
#endif

	const char *name = obs_data_get_string(settings, "name");
	for (const auto &entry : outputs)
		if (entry.name == name)
			return false;
	obs_encoder_t *venc = nullptr;
	obs_encoder_t *aenc = nullptr;
	auto advanced = obs_data_get_bool(settings, "advanced");
	if (advanced) {
		auto venc_name = obs_data_get_string(settings, "video_encoder");
		if (!venc_name || venc_name[0] == '\0') {
			//use main encoder
			auto main_output = obs_frontend_get_streaming_output();
			if (!obs_output_active(main_output)) {
				obs_output_release(main_output);
				blog(LOG_WARNING, "[Church Broadcast Manager] failed to start stream '%s' because main was not started",
				     obs_data_get_string(settings, "name"));
				QMessageBox::warning(this, QString::fromUtf8(obs_module_text("MainOutputNotActive")),
						     QString::fromUtf8(obs_module_text("MainOutputNotActive")));
				return false;
			}
			auto vei = (int)obs_data_get_int(settings, "video_encoder_index");
			venc = obs_output_get_video_encoder2(main_output, vei);
			obs_output_release(main_output);
			if (!venc) {
				blog(LOG_WARNING,
				     "[Church Broadcast Manager] failed to start stream '%s' because encoder index %d was not found",
				     obs_data_get_string(settings, "name"), vei);
				QMessageBox::warning(this, QString::fromUtf8(obs_module_text("MainOutputEncoderIndexNotFound")),
						     QString::fromUtf8(obs_module_text("MainOutputEncoderIndexNotFound")));
				return false;
			}
		} else {
			obs_data_t *s = nullptr;
			auto ves = obs_data_get_obj(settings, "video_encoder_settings");
			if (ves) {
				s = obs_data_create();
				obs_data_apply(s, ves);
				obs_data_release(ves);
			}
			const auto video_encoder_name = CBM_MODULE_NAME ".video_encoder." + ticket.destination.toStdString();
			venc = obs_video_encoder_create(venc_name, video_encoder_name.c_str(), s, nullptr);
			obs_data_release(s);
			obs_encoder_set_video(venc, obs_get_video());
			auto divisor = obs_data_get_int(settings, "frame_rate_divisor");
			if (divisor > 1) {
				obs_encoder_set_frame_rate_divisor(venc, (uint32_t)divisor);
			}

			bool scale = obs_data_get_bool(settings, "scale");
			if (scale) {
				obs_encoder_set_scaled_size(venc, (uint32_t)obs_data_get_int(settings, "width"),
							    (uint32_t)obs_data_get_int(settings, "height"));
				obs_encoder_set_gpu_scale_type(venc, (obs_scale_type)obs_data_get_int(settings, "scale_type"));
			}
		}
		auto aenc_name = obs_data_get_string(settings, "audio_encoder");
		if (!aenc_name || aenc_name[0] == '\0') {
			//use main encoder
			auto main_output = obs_frontend_get_streaming_output();
			if (!obs_output_active(main_output)) {
				obs_output_release(main_output);
				blog(LOG_WARNING, "[Church Broadcast Manager] failed to start stream '%s' because main was not started",
				     obs_data_get_string(settings, "name"));
				QMessageBox::warning(this, QString::fromUtf8(obs_module_text("MainOutputNotActive")),
						     QString::fromUtf8(obs_module_text("MainOutputNotActive")));
				return false;
			}
			auto aei = (int)obs_data_get_int(settings, "audio_encoder_index");
			aenc = obs_output_get_audio_encoder(main_output, aei);
			obs_output_release(main_output);
			if (!aenc) {
				blog(LOG_WARNING,
				     "[Church Broadcast Manager] failed to start stream '%s' because encoder index %d was not found",
				     obs_data_get_string(settings, "name"), aei);
				QMessageBox::warning(this, QString::fromUtf8(obs_module_text("MainOutputEncoderIndexNotFound")),
						     QString::fromUtf8(obs_module_text("MainOutputEncoderIndexNotFound")));
				return false;
			}
		} else {
			obs_data_t *s = nullptr;
			auto aes = obs_data_get_obj(settings, "audio_encoder_settings");
			if (aes) {
				s = obs_data_create();
				obs_data_apply(s, aes);
				obs_data_release(aes);
			}
			const auto audio_encoder_name = CBM_MODULE_NAME ".audio_encoder." + ticket.destination.toStdString();
			aenc = obs_audio_encoder_create(aenc_name, audio_encoder_name.c_str(), s,
							obs_data_get_int(settings, "audio_track"), nullptr);
			obs_data_release(s);
			obs_encoder_set_audio(aenc, obs_get_audio());
		}
	} else {
		auto main_output = obs_frontend_get_streaming_output();
		venc = main_output ? obs_output_get_video_encoder(main_output) : nullptr;
		if (!venc || !obs_output_active(main_output)) {
			obs_output_release(main_output);
			blog(LOG_WARNING, "[Church Broadcast Manager] failed to start stream '%s' because main was not started",
			     obs_data_get_string(settings, "name"));
			QMessageBox::warning(this, QString::fromUtf8(obs_module_text("MainOutputNotActive")),
					     QString::fromUtf8(obs_module_text("MainOutputNotActive")));
			return false;
		}

		aenc = obs_output_get_audio_encoder(main_output, 0);
		obs_output_release(main_output);
	}
	if (!aenc || !venc) {
		return false;
	}
	auto server = cbm::server(settings);
	auto s = obs_data_create();
	obs_data_set_string(s, "server", server);
#ifdef CBM_WITH_NATIVE_CREDENTIALS
	obs_data_set_string(s, "key", key.constData());
	key.fill(0);
#else
	obs_data_set_string(s, "key", cbm::streamKey(settings));
#endif
	const auto service_name = CBM_MODULE_NAME ".service." + ticket.destination.toStdString();
	auto service = obs_service_create("rtmp_custom", service_name.c_str(), s, nullptr);
	obs_data_release(s);
	if (!service)
		return false;

	// OBS handles RTMPS through rtmp_output. Never guess a transport from the URL.
	const auto output_name = CBM_MODULE_NAME ".output." + ticket.destination.toStdString();
	auto output = obs_output_create("rtmp_output", output_name.c_str(), nullptr, nullptr);
	if (!output) {
		obs_service_release(service);
		return false;
	}
	obs_output_set_service(output, service);

	config_t *config = obs_frontend_get_profile_config();
	if (config) {
		obs_data_t *output_settings = obs_data_create();
		obs_data_set_string(output_settings, "bind_ip", config_get_string(config, "Output", "BindIP"));
		obs_data_set_string(output_settings, "ip_family", config_get_string(config, "Output", "IPFamily"));
		obs_output_update(output, output_settings);
		obs_data_release(output_settings);

		bool useDelay = config_get_bool(config, "Output", "DelayEnable");
		auto delaySec = (uint32_t)config_get_int(config, "Output", "DelaySec");
		bool preserveDelay = config_get_bool(config, "Output", "DelayPreserve");
		obs_output_set_delay(output, useDelay ? delaySec : 0, preserveDelay ? OBS_OUTPUT_DELAY_PRESERVE : 0);
	}

	signal_handler_t *signal = obs_output_get_signal_handler(output);
	signal_handler_connect(signal, "start", stream_output_start, this);
	signal_handler_connect(signal, "stop", stream_output_stop, this);

	//for (size_t i = 0; i < MAX_OUTPUT_VIDEO_ENCODERS; i++) {
	//auto venc = obs_output_get_video_encoder2(main_output, 0);
	//for (size_t i = 0; i < MAX_OUTPUT_AUDIO_ENCODERS; i++) {
	//obs_output_get_audio_encoder(main_output, 0);

	obs_output_set_video_encoder(output, venc);
	obs_output_set_audio_encoder(output, aenc, 0);

	const bool verified = generation == requested && ProfileMatches();
	if (!verified && generation == requested)
		DetachProfile();
	const bool started = verified && cbm::startAuthorizedAttempt(
		current_config, ticket, settings,
		[output](int count, int seconds) { obs_output_set_reconnect_settings(output, count, seconds); },
		[output] { return obs_output_start(output); });
	if (!started) {
		signal_handler_disconnect(signal, "start", stream_output_start, this);
		signal_handler_disconnect(signal, "stop", stream_output_stop, this);
		obs_output_release(output);
		obs_service_release(service);
		return false;
	}

	outputs.push_back({name, output, service, streamButton});
	if (generation != requested) {
		outputs.back().stopping = true;
		obs_output_force_stop(output);
		return false;
	}

	return true;
}

// OBS can signal from worker threads. Hold a reference across dispatch and
// access the collection and Qt controls only on the dock thread.
void CbmDock::stream_output_start(void *data, calldata_t *calldata)
{
	auto md = static_cast<CbmDock *>(data);
	OBSOutput output = static_cast<obs_output_t *>(calldata_ptr(calldata, "output"));
	QMetaObject::invokeMethod(md, [md, output] {
		for (const auto &entry : md->outputs) {
			if (entry.output != output.Get())
				continue;
			if (entry.stopping) {
				// A start that completed after revocation must also stop.
				obs_output_force_stop(entry.output);
			} else if (entry.button) {
				entry.button->setChecked(true);
				md->outputButtonStyle(entry.button);
			}
			break;
		}
	}, Qt::QueuedConnection);
}

void CbmDock::stream_output_stop(void *data, calldata_t *calldata)
{
	auto md = static_cast<CbmDock *>(data);
	OBSOutput output = static_cast<obs_output_t *>(calldata_ptr(calldata, "output"));
	QMetaObject::invokeMethod(md, [md, output] {
		for (auto it = md->outputs.begin(); it != md->outputs.end(); ++it) {
			if (it->output != output.Get())
				continue;
			if (!md->exiting && it->button) {
				it->button->setChecked(false);
				md->outputButtonStyle(it->button);
			}
			md->ReleaseOutput(*it);
			md->outputs.erase(it);
			if (!md->current_config && md->outputs.empty() && !md->exiting)
				md->LoadSettings();
			break;
		}
	}, Qt::QueuedConnection);
}

void CbmDock::storeMainStreamEncoders()
{
	if (!current_config) {
		return;
	}
	struct obs_video_info ovi = {0};
	obs_get_video_info(&ovi);
	double fps = ovi.fps_den > 0 ? (double)ovi.fps_num / (double)ovi.fps_den : 0.0;
	auto output = obs_frontend_get_streaming_output();
	bool found = false;
	for (auto i = 0; i < MAX_OUTPUT_VIDEO_ENCODERS; i++) {
		auto encoder = obs_output_get_video_encoder2(output, i);
		QString settingName = QString::fromUtf8("video_encoder_description") + QString::number(i);
		if (encoder) {
			found = true;
			auto mainEncoderDescription = QString::number(obs_encoder_get_width(encoder)) + "x" +
						      QString::number(obs_encoder_get_height(encoder));
			auto divisor = obs_encoder_get_frame_rate_divisor(encoder);
			if (divisor > 0) {
				mainEncoderDescription +=
					QString::fromUtf8(" ") + QString::number(fps / divisor, 'g', 4) + QString::fromUtf8("fps");
			}

			auto settings = obs_encoder_get_settings(encoder);
			auto bitrate = settings ? obs_data_get_int(settings, "bitrate") : 0;
			if (bitrate > 0) {
				mainEncoderDescription +=
					QString::fromUtf8(" ") + QString::number(bitrate) + QString::fromUtf8("Kbps");
			}
			obs_data_release(settings);

			obs_data_set_string(current_config, settingName.toUtf8().constData(),
					    mainEncoderDescription.toUtf8().constData());

		} else if (found && obs_data_has_user_value(current_config, settingName.toUtf8().constData())) {
			obs_data_unset_user_value(current_config, settingName.toUtf8().constData());
		}
	}
	obs_output_release(output);
}
