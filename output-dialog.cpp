// Modified by Church Broadcast Manager on 2026-12-18. Choose a platform before configuring a stream.
// Modified by the Church Broadcast Manager project on 2026-12-18. Use independent Qt class identifiers.
// Modified by the Church Broadcast Manager project on 2026-12-18. Replace inherited service presets with approved RTMPS routes.
#include "output-dialog.hpp"
#include "config-utils.hpp"
#include "platform-policy.hpp"

#include <obs-module.h>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

static QString textFor(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

CbmPlatformDialog::CbmPlatformDialog(QDialog *parent) : QDialog(parent)
{
	setWindowTitle(textFor("ChoosePlatform"));
	auto layout = new QVBoxLayout(this);
	layout->setContentsMargins(22, 20, 22, 16);
	layout->setSpacing(16);
	auto choices = new QHBoxLayout;
	choices->setSpacing(12);
	layout->addLayout(choices);

	const auto &platforms = cbm::platformDefinitions();
	const auto routes = cbm::streamingPresets(platforms);
	for (const auto &route : routes) {
		if (!route.isDefault)
			continue;
		const auto id = route.platformId;
		auto tile = new QToolButton(this);
		tile->setText(platforms.value(id).displayName);
		tile->setIcon(ConfigUtils::getPlatformIconFromEndpoint(route.address));
		tile->setIconSize(QSize(48, 48));
		tile->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
		tile->setMinimumSize(152, 108);
		tile->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
		tile->setFocusPolicy(Qt::StrongFocus);
		connect(tile, &QToolButton::clicked, this, [this, id] {
			platformId = id;
			accept();
		});
		choices->addWidget(tile);
	}
	auto note = new QLabel(textFor("UnsupportedPlatforms"));
	note->setWordWrap(true);
	layout->addWidget(note);
	auto buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	layout->addWidget(buttons);
	if (parent)
		connect(parent, &QDialog::rejected, this, &QDialog::reject);
}

CbmOutputDialog::CbmOutputDialog(QDialog *parent, const QString &platformId, const QStringList &otherNames) : QDialog(parent)
{
	buildForm(false, otherNames, platformId);
}

CbmOutputDialog::CbmOutputDialog(QDialog *parent, QString name, QString server, QString key, QStringList otherNames,
				 bool retainStored)
	: QDialog(parent), outputName(name), outputServer(server), outputKey(key)
{
	buildForm(true, otherNames, {}, retainStored);
}

void CbmOutputDialog::buildForm(bool editing, const QStringList &otherNames, const QString &platformId, bool retainStored)
{
	setWindowTitle(textFor(editing ? "EditOutputWindowTitle" : "NewOutputWindowTitle"));
	setMinimumWidth(420);
	auto form = new QFormLayout(this);
	form->setContentsMargins(22, 20, 22, 16);
	form->setVerticalSpacing(12);
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	const auto &platforms = cbm::platformDefinitions();
	auto routes = cbm::streamingPresets(platforms);
	if (!editing) {
		routes.removeIf([&](const auto &route) { return route.platformId != platformId; });
		if (routes.isEmpty() || !routes.first().isDefault) {
			form->addRow(new QLabel(textFor("UnsupportedPlatforms")));
			routes.clear();
		} else {
			auto heading = new QLabel(platforms.value(platformId).displayName);
			auto font = heading->font();
			font.setBold(true);
			heading->setFont(font);
			auto icon = ConfigUtils::getPlatformIconFromEndpoint(routes.first().address);
			auto logo = new QLabel;
			logo->setPixmap(icon.pixmap(32, 32));
			form->addRow(logo, heading);
		}
	}
	auto name = new QLineEdit(outputName);
	auto server = new QComboBox;
	auto key = new QLineEdit;
	key->setEchoMode(QLineEdit::Password);
	form->addRow(textFor("OutputName"), name);
	form->addRow(textFor("Server"), server);
	form->addRow(textFor("CustomStreamKey"), key);
#ifdef CBM_WITH_NATIVE_CREDENTIALS
	auto hint = new QLabel(retainStored ? tr("Leave blank to keep the key for this server. Changing the key requires renewed approval.")
					  : tr("Save to secure storage when you accept Settings. Enable the stream to authorize it."));
#else
	auto hint = new QLabel(textFor("SessionKeyHint"));
#endif
	hint->setWordWrap(true);
	form->addRow(hint);

	for (const auto &route : routes) {
		const auto label = editing ? platforms.value(route.platformId).displayName + QStringLiteral(" — ") + route.address
					   : textFor(route.isDefault ? "PrimaryServer" : "BackupServer");
		server->addItem(label, route.address);
		server->setItemData(server->count() - 1, route.address, Qt::ToolTipRole);
	}
	server->setPlaceholderText(tr("Select a streaming destination"));
	server->setCurrentIndex(editing ? server->findData(outputServer) : (routes.isEmpty() ? -1 : 0));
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
	save->setText(textFor(editing ? "SaveOutput" : "CreateOutput"));
	if (!editing) {
		auto back = buttons->addButton(textFor("BackButton"), QDialogButtonBox::ResetRole);
		connect(back, &QPushButton::clicked, this, [this, key] {
			key->clear();
			done(Back);
		});
	}
	if (auto owner = qobject_cast<QDialog *>(parentWidget()))
		connect(owner, &QDialog::rejected, this, &QDialog::reject);
	form->addRow(buttons);

	auto valid = [name, server, key, otherNames, routes, retainStored, original = outputServer] {
		const int index = server->currentIndex();
		return index >= 0 && index < routes.size() && routes[index].address == server->currentData().toString() &&
		       !name->text().trimmed().isEmpty() && !otherNames.contains(name->text()) &&
		       (!key->text().trimmed().isEmpty() ||
			(retainStored && key->text().isEmpty() && server->currentData().toString() == original));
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
