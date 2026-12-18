// Modified by the Church Broadcast Manager project on 2026-12-18. Use independent Qt class identifiers.
// Modified by the Church Broadcast Manager project on 2026-12-18. Replace inherited service presets with approved RTMPS routes.
#include "output-dialog.hpp"
#include "platform-policy.hpp"

#include <obs-module.h>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

CbmOutputDialog::CbmOutputDialog(QDialog *parent, QStringList otherNames) : QDialog(parent)
{
	buildForm(false, otherNames);
}

CbmOutputDialog::CbmOutputDialog(QDialog *parent, QString name, QString server, QString key, QStringList otherNames)
	: QDialog(parent), outputName(name), outputServer(server), outputKey(key)
{
	buildForm(true, otherNames);
}

void CbmOutputDialog::buildForm(bool editing, const QStringList &otherNames)
{
	setWindowTitle(QString::fromUtf8(obs_module_text(editing ? "EditOutputWindowTitle" : "NewOutputWindowTitle")));
	auto form = new QFormLayout(this);
	auto name = new QLineEdit(outputName);
	auto server = new QComboBox;
	auto key = new QLineEdit;
	key->setEchoMode(QLineEdit::Password);
	key->setPlaceholderText(tr("Session only. Re-enter after restarting OBS or reloading the profile."));
	form->addRow(QString::fromUtf8(obs_module_text("OutputName")), name);
	form->addRow(QString::fromUtf8(obs_module_text("Server")), server);
	form->addRow(QString::fromUtf8(obs_module_text("CustomStreamKey")), key);

	const auto &platforms = cbm::platformDefinitions();
	const auto routes = cbm::streamingPresets(platforms);
	for (const auto &route : routes) {
		const auto label = platforms.value(route.platformId).displayName + QStringLiteral(" — ") + route.address;
		server->addItem(label, route.address);
	}
	server->setPlaceholderText(tr("Select a streaming destination"));
	server->setCurrentIndex(server->findData(outputServer));
	if (server->currentIndex() >= 0) {
		key->setText(outputKey);
	} else if (editing) {
		auto warning = new QLabel(tr("This server is not approved. Select an approved server and enter a new key, "
					     "or cancel to keep the existing settings."));
		warning->setWordWrap(true);
		form->addRow(warning);
	}

	auto buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
	auto save = buttons->button(QDialogButtonBox::Save);
	save->setText(QString::fromUtf8(obs_module_text(editing ? "SaveOutput" : "CreateOutput")));
	form->addRow(buttons);

	auto valid = [name, server, key, otherNames, routes] {
		const int index = server->currentIndex();
		return index >= 0 && index < routes.size() && routes[index].address == server->currentData().toString() &&
		       !name->text().trimmed().isEmpty() && !otherNames.contains(name->text()) &&
		       !key->text().trimmed().isEmpty();
	};
	auto update = [save, valid] { save->setEnabled(valid()); };
	connect(name, &QLineEdit::textChanged, this, update);
	connect(key, &QLineEdit::textChanged, this, update);
	connect(server, &QComboBox::currentIndexChanged, this, [key, update] {
		// Never transfer credentials when a different route is selected.
		key->setText(QString());
		update();
	});
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	connect(buttons, &QDialogButtonBox::accepted, this, [this, valid, name, server, key] {
		if (!valid())
			return;
		outputName = name->text();
		outputServer = server->currentData().toString();
		outputKey = key->text();
		accept();
	});
	update();
}
