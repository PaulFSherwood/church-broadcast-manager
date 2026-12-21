// Modified by the Church Broadcast Manager project on 2026-12-18. Track explicit CBM profile choices.
// Modified by the Church Broadcast Manager project on 2026-12-18. Isolate runtime names, configuration and diagnostics.
// Modified by the Church Broadcast Manager project on 2026-12-17. Disable delegated vertical streaming and restrict authorization to the current profile session.
// Modified by the Church Broadcast Manager project on 2026-12-17. Added explicit destination enablement controls.
// Modified by the Church Broadcast Manager project on 2026-12-17. Removed updater, promotional UI and plugin-specific WebSocket declarations.
#pragma once

#include "config-dialog.hpp"
#include "destination-policy.hpp"
#include "runtime-config.hpp"
#include "stream-sync.hpp"
#include <QCheckBox>
#include <QLabel>
#include <optional>
#ifdef CBM_WITH_NATIVE_CREDENTIALS
#include "profile-credentials.hpp"
#include <functional>
#endif
#include <QPointer>
#include <obs.h>
#include <obs-frontend-api.h>
#include <QFrame>
#include <QPushButton>
#include <QString>
#include <QTimer>
#include <QVBoxLayout>
#include <string>
#include <vector>

class CbmSettingsDialog;

class CbmDock : public QFrame {
	Q_OBJECT
#ifdef CBM_DOCK_TEST
	friend struct DockSyncTest;
#endif

private:
	QPointer<CbmSettingsDialog> configDialog;
	cbm::ProfileChoice choice;
#ifdef CBM_WITH_NATIVE_CREDENTIALS
	std::shared_ptr<cbm::ProfileCredentials> credentials;
	bool busy = false;
	bool runCredentials(std::function<bool(cbm::ProfileCredentials &)> task);
	bool refreshCredentials();
#endif
	QString boundName, boundPath;
	quint64 generation = 0;
	bool ready = false;

	obs_data_t *current_config = nullptr;

	QVBoxLayout *mainLayout = nullptr;
	QVBoxLayout *mainCanvasLayout = nullptr;
	QVBoxLayout *mainCanvasOutputLayout = nullptr;
	QPushButton *mainStreamButton = nullptr;
	QLabel *nativeStatus = nullptr;
	QPushButton *configButton = nullptr;

	using Attempt = cbm::StreamSync::Attempt;
	using Cycle = cbm::StreamSync::Cycle;
	struct StreamRow {
		cbm::DestinationTicket ticket;
		QPointer<QCheckBox> select;
		QPointer<QLabel> status;
		QPointer<QPushButton> button;
		Cycle waiting = 0;
	};
	std::vector<StreamRow> streamRows;
	QCheckBox *syncEnabled = nullptr;
	QLabel *syncSummary = nullptr;
	cbm::StreamSync streamSync;
	Cycle cycle = 0;
	bool nativeBusy = false;
	bool preparing = false;
	void RefreshSyncControls();
	void PrepareSync();
	void DispatchSync(Cycle source);
	void CancelSync(bool revoking);
	void SetStatus(QPushButton *button, const QString &text);

	QTimer videoCheckTimer;
	video_t *mainVideo = nullptr;
	std::vector<video_t *> oldVideo;

	struct OwnedOutput {
		std::string name;
		obs_output_t *output;
		obs_service_t *service;
		QPointer<QPushButton> button;
		bool stopping = false;
		bool stopRequested = false;
		std::optional<Attempt> synced;
	};
	std::vector<OwnedOutput> outputs;
	void StopOutput(OwnedOutput &entry);
	void ReleaseOutput(const OwnedOutput &entry);
	bool exiting = false;

	bool SelectProfile();
	bool ProfileMatches() const;
	void DetachProfile();
	void LoadSettings();
	void LoadOutput(obs_data_t *data);

	bool StartOutput(const cbm::DestinationTicket &ticket, QPushButton *streamButton,
			 std::optional<Attempt> synced = std::nullopt);
	bool PrepareOutput(const cbm::DestinationTicket &ticket, OwnedOutput &entry, OBSDataAutoRelease &settings);

	void outputButtonStyle(QPushButton *button);

	void storeMainStreamEncoders();

	QIcon streamActiveIcon = QIcon(":/church-broadcast-manager/media/streaming.svg");
	QIcon streamInactiveIcon = QIcon(":/church-broadcast-manager/media/stream.svg");

	static void frontend_event(enum obs_frontend_event event, void *private_data);

	static void stream_output_stop(void *data, calldata_t *calldata);
	static void stream_output_start(void *data, calldata_t *calldata);

public:
	CbmDock(QWidget *parent = nullptr);
	~CbmDock();
};
