// SPDX-License-Identifier: GPL-2.0-only
// Modified by Church Broadcast Manager on 2026-12-18. Cover platform selection and stream defaults.
#include "output-dialog.hpp"
#include <obs-module.h>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPushButton>
#include <QToolButton>
#include <cstdio>

// Offline widget test. No OBS runtime or service catalog is loaded.
const char *obs_module_text(const char *text)
{
	return text;
}

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	int total = 0, failed = 0;
	auto check = [&](bool result, const char *label) {
		++total;
		if (!result) {
			++failed;
			std::fprintf(stderr, "Failed: %s\n", label);
		}
	};
	const QString primary = "rtmps://a.rtmps.youtube.com:443/live2";
	const QString backup = "rtmps://b.rtmps.youtube.com:443/live2?backup=1";
	const QString facebook = "rtmps://rtmp-api.facebook.com:443/rtmp/";
	QDialog settings;
	CbmPlatformDialog chooser(&settings);
	const auto tiles = chooser.findChildren<QToolButton *>();
	check(tiles.size() == 2, "only supported platforms are selectable");
	QStringList labels;
	for (auto tile : tiles) {
		labels << tile->text();
		check(!tile->icon().pixmap(48, 48).isNull(), "bundled platform icon");
		if (tile->text() == "YouTube")
			tile->click();
	}
	check(labels.contains("YouTube") && labels.contains("Facebook"), "supported labels");
	check(chooser.result() == QDialog::Accepted && chooser.platformId == "youtube", "tile returns platform ID");
	CbmPlatformDialog cancelled(&settings);
	cancelled.reject();
	check(cancelled.platformId.isEmpty(), "cancel selects no platform");
	CbmOutputDialog dialog(nullptr, chooser.platformId, {"Taken"});
	auto server = dialog.findChild<QComboBox *>();
	auto fields = dialog.findChildren<QLineEdit *>();
	auto save = dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save);
	check(!server->isEditable() && server->count() == 2 && server->findData(facebook) < 0, "YouTube only");
	check(server->currentData() == primary && server->findData(backup) >= 0 && !save->isEnabled(), "primary by default");
	auto name = fields.at(0);
	auto key = fields.at(1);
	check(key->echoMode() == QLineEdit::Password, "key masked");
	name->setText("Taken");
	key->setText("synthetic");
	check(!save->isEnabled(), "duplicate name");
	name->setText("Test");
	check(save->isEnabled(), "valid configuration");
	server->setCurrentIndex(server->findData(backup));
	check(key->text().isEmpty() && !save->isEnabled(), "server change clears key");
	key->setText("   ");
	check(!save->isEnabled(), "blank key");
	key->setText("replacement");
	save->click();
	check(dialog.result() == QDialog::Accepted && dialog.outputServer == backup && dialog.outputKey == "replacement",
	      "save selected route");
	CbmOutputDialog fb(nullptr, "facebook", {});
	auto fbServer = fb.findChild<QComboBox *>();
	check(!fbServer->isEditable() && fbServer->count() == 1 && fbServer->currentData() == facebook, "Facebook default");
	auto fbKey = fb.findChildren<QLineEdit *>().at(1);
	fbKey->setText("synthetic");
	for (auto button : fb.findChildren<QPushButton *>())
		if (button->text() == "BackButton")
			button->click();
	check(fb.result() == CbmOutputDialog::Back && fbKey->text().isEmpty() && fb.outputKey.isEmpty(), "back discards key");
	CbmOutputDialog unsupported(nullptr, "unknown", {});
	unsupported.findChildren<QLineEdit *>().at(0)->setText("Test");
	unsupported.findChildren<QLineEdit *>().at(1)->setText("synthetic");
	check(!unsupported.findChild<QComboBox *>()->count() &&
		      !unsupported.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->isEnabled(),
	      "unknown platform cannot create a stream");
	CbmOutputDialog interrupted(&settings, "youtube", {});
	interrupted.show();
	settings.reject();
	check(!interrupted.isVisible() && interrupted.result() == QDialog::Rejected, "parent rejection closes draft");
	CbmOutputDialog edit(nullptr, "Test", backup, "synthetic", {});
	check(edit.findChild<QComboBox *>()->currentData().toString() == backup &&
		      edit.findChildren<QLineEdit *>().at(1)->text() == "synthetic", "approved edit preserved");
	edit.findChild<QComboBox *>()->setCurrentIndex(edit.findChild<QComboBox *>()->findData(facebook));
	check(edit.findChildren<QLineEdit *>().at(1)->text().isEmpty(), "platform switch clears key on edit");
	CbmOutputDialog legacy(nullptr, "Old", "rtmp://unapproved.invalid/live", "synthetic", {});
	check(legacy.findChild<QComboBox *>()->currentIndex() == -1 &&
		      legacy.findChildren<QLineEdit *>().at(1)->text().isEmpty(), "no fallback for legacy settings");
	legacy.reject();
	check(legacy.outputServer == "rtmp://unapproved.invalid/live" && legacy.outputKey == "synthetic", "cancel preserves data");
	std::printf("%d dialog checks, %d failures\n", total, failed);
	return failed != 0;
}
