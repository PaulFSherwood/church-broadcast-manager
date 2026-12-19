// Modified by Church Broadcast Manager on 2026-12-18. Allow translated stream labels to fit.
// Modified by the Church Broadcast Manager project on 2026-12-18. Isolate runtime names, configuration and diagnostics.
// Modified by the Church Broadcast Manager project on 2026-12-18. Match platform icons only to exact reviewed presets.
// Modified by the Church Broadcast Manager project on 2026-12-17. Removed the donation icon helper.
#include "config-utils.hpp"
#include "platform-policy.hpp"

#include <QPushButton>
#include <QString>
#include <QFormLayout>
#include <QGroupBox>
#include <QComboBox>
#include <QAbstractButton>
#include <QWidget>
#include <QIcon>
#include <QToolButton>

#include "obs.h"
#include "obs-module.h"
#include "obs-frontend-api.h"
#include <util/dstr.h>

// Generate buttons for default/custom stuff
QPushButton *ConfigUtils::generateButton(QString buttonText)
{
	auto styles = QString::fromUtf8("QPushButton[unselected=\"true\"] { background: pink; }");

	auto button = new QPushButton(buttonText);
	button->setStyleSheet(styles);

	return button;
}

// Generate settings groupbox
QGroupBox *ConfigUtils::generateSettingsGroupBox(QString headingText)
{
	auto group = headingText == nullptr ? new QGroupBox : new QGroupBox(headingText);
	//	group->setProperty("altColor", QVariant(true));

	return group;
}

// Generate menu button
QToolButton *ConfigUtils::generateMenuButton(QString title, QIcon icon)
{
	auto button = new QToolButton;

	button->setText(title);
	button->setIcon(icon);
	button->setIconSize(QSize(32, 32));
	button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
	button->setStyleSheet(
		"min-width: 110px; min-height: 90px; max-height: 90px; padding-top: 16px; font-weight: bold;");

	return button;
}

// For setting the active property stuff on buttons
void ConfigUtils::updateButtonStyles(QPushButton *defaultButton, QPushButton *customButton, int activeIndex)
{
	defaultButton->setProperty("unselected", activeIndex != 0 ? true : false);
	customButton->setProperty("unselected", activeIndex != 1 ? true : false);
}

// Platform icons deciphered from endpoints
QIcon ConfigUtils::getPlatformIconFromEndpoint(QString endpoint)
{
	static const auto presets = cbm::streamingPresets(cbm::platformDefinitions());
	for (const auto &preset : presets) {
		if (endpoint == preset.address) {
			QIcon icon(QStringLiteral(":/church-broadcast-manager/media/") + preset.platformId + QStringLiteral(".png"));
			if (!icon.isNull())
				return icon;
		}
	}
	return QIcon(":/church-broadcast-manager/media/unknown.png");
}
