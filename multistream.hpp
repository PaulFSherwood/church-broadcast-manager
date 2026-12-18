// Modified by the Church Broadcast Manager project on 2026-12-18. Isolate runtime names, configuration and diagnostics.
// Modified by the Church Broadcast Manager project on 2026-12-17. Disable delegated vertical streaming and restrict authorization to the current profile session.
// Modified by the Church Broadcast Manager project on 2026-12-17. Added explicit destination enablement controls.
// Modified by the Church Broadcast Manager project on 2026-12-17. Removed updater, promotional UI and plugin-specific WebSocket declarations.
#pragma once

#include "config-dialog.hpp"
#include "destination-policy.hpp"
#include <QPointer>
#include <obs.h>
#include <obs-frontend-api.h>
#include <QFrame>
#include <QPushButton>
#include <QString>
#include <QTimer>
#include <QVBoxLayout>

class CbmSettingsDialog;

class CbmDock : public QFrame {
	Q_OBJECT

private:
	CbmSettingsDialog *configDialog = nullptr;

	obs_data_t *current_config = nullptr;

	QVBoxLayout *mainLayout = nullptr;
	QVBoxLayout *mainCanvasLayout = nullptr;
	QVBoxLayout *mainCanvasOutputLayout = nullptr;
	QPushButton *mainStreamButton = nullptr;
	QPushButton *configButton = nullptr;

	QTimer videoCheckTimer;
	video_t *mainVideo = nullptr;
	std::vector<video_t *> oldVideo;

	std::vector<std::tuple<std::string, obs_output_t *, QPointer<QPushButton>>> outputs;
	bool exiting = false;

	void LoadSettingsFile();
	void LoadSettings();
	void LoadOutput(obs_data_t *data);
	void SaveSettings();

	bool StartOutput(const cbm::DestinationTicket &ticket, QPushButton *streamButton);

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
