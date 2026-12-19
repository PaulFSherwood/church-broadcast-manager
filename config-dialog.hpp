// Modified by Church Broadcast Manager on 2026-12-19. Add a profile-local Schedule page.
// Modified by the Church Broadcast Manager project on 2026-12-18. Isolate runtime names, configuration and diagnostics.
// Modified by the Church Broadcast Manager project on 2026-12-17. Disable delegated vertical streaming and restrict authorization to the current profile session.
// Modified by the Church Broadcast Manager project on 2026-12-17. Protect active controls and expose reviewed vertical settings.
// Modified by the Church Broadcast Manager project on 2026-12-17. Removed update and support controls.
#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QMainWindow>
#include <QTextEdit>
#include <obs-frontend-api.h>
#include <obs.hpp>
#include <QGroupBox>
#include <QListWidget>
#include <QSpinBox>
#include <QFormLayout>
#include <QRadioButton>
#include <QLabel>
#include <QIcon>
#include <QString>
#include <QToolButton>

namespace cbm {
class SchedulePage;
}

class CbmSettingsDialog : public QDialog {
	Q_OBJECT
	Q_PROPERTY(QIcon generalIcon READ GetGeneralIcon WRITE SetGeneralIcon DESIGNABLE true)
	Q_PROPERTY(QIcon appearanceIcon READ GetAppearanceIcon WRITE SetAppearanceIcon DESIGNABLE true)
	Q_PROPERTY(QIcon streamIcon READ GetStreamIcon WRITE SetStreamIcon DESIGNABLE true)
	Q_PROPERTY(QIcon outputIcon READ GetOutputIcon WRITE SetOutputIcon DESIGNABLE true)
	Q_PROPERTY(QIcon audioIcon READ GetAudioIcon WRITE SetAudioIcon DESIGNABLE true)
	Q_PROPERTY(QIcon videoIcon READ GetVideoIcon WRITE SetVideoIcon DESIGNABLE true)
	Q_PROPERTY(QIcon hotkeysIcon READ GetHotkeysIcon WRITE SetHotkeysIcon DESIGNABLE true)
	Q_PROPERTY(QIcon accessibilityIcon READ GetAccessibilityIcon WRITE SetAccessibilityIcon DESIGNABLE true)
	Q_PROPERTY(QIcon advancedIcon READ GetAdvancedIcon WRITE SetAdvancedIcon DESIGNABLE true)
private:
	QListWidget *listWidget;
	cbm::SchedulePage *schedule;

	QIcon GetGeneralIcon() const;
	QIcon GetAppearanceIcon() const;
	QIcon GetStreamIcon() const;
	QIcon GetOutputIcon() const;
	QIcon GetAudioIcon() const;
	QIcon GetVideoIcon() const;
	QIcon GetHotkeysIcon() const;
	QIcon GetAccessibilityIcon() const;
	QIcon GetAdvancedIcon() const;

	void AddServer(QFormLayout *outputsLayout, obs_data_t *settings, obs_data_array_t *outputs);
	void AddProperty(obs_properties_t *properties, obs_property_t *property, obs_data_t *settings, QFormLayout *layout);
	void RefreshProperties(obs_properties_t *properties, QFormLayout *layout);

	obs_data_t *main_settings = nullptr;
	void editStream(obs_data_t *row, const QString &name, const QString &server, const QString &key);
	QHash<QByteArray, QByteArray> replacements;

	std::map<obs_property_t *, QWidget *> encoder_property_widgets;
	std::map<QWidget *, obs_properties_t *> video_encoder_properties;
	std::map<QWidget *, obs_properties_t *> audio_encoder_properties;

	QFormLayout *mainOutputsLayout;

	QTextEdit *troubleshooterText;

	QToolButton *generalMainButton;
	QToolButton *generalVerticalButton;
	QToolButton *generalHelpButton;

private slots:
	void SetGeneralIcon(const QIcon &icon);
	void SetAppearanceIcon(const QIcon &icon);
	void SetStreamIcon(const QIcon &icon);
	void SetOutputIcon(const QIcon &icon);
	void SetAudioIcon(const QIcon &icon);
	void SetVideoIcon(const QIcon &icon);
	void SetHotkeysIcon(const QIcon &icon);
	void SetAccessibilityIcon(const QIcon &icon);
	void SetAdvancedIcon(const QIcon &icon);

public:
	CbmSettingsDialog(QMainWindow *parent = nullptr);
	~CbmSettingsDialog();

	void LoadSettings(obs_data_t *settings);
	const auto &draftKeys() const { return replacements; }
	QStringList activeMainOutputs;
	void LoadOutputStats(const std::vector<OBSOutput> &ownedOutputs, const std::vector<video_t *> &oldVideos);

public slots:
};
