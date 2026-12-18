// SPDX-License-Identifier: GPL-2.0-only
#include "output-dialog.hpp"
#include <obs-module.h>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPushButton>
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
	CbmOutputDialog dialog(nullptr, {"Taken"});
	auto server = dialog.findChild<QComboBox *>();
	auto fields = dialog.findChildren<QLineEdit *>();
	auto save = dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save);
	check(!server->isEditable() && server->count() == 3, "only reviewed choices");
	check(server->findData(primary) >= 0 && server->findData(backup) >= 0 && server->findData(facebook) >= 0,
	      "exact routes including backup and trailing slash");
	check(server->currentIndex() == -1 && !save->isEnabled(), "no default selection");
	auto name = fields.at(0);
	auto key = fields.at(1);
	check(key->echoMode() == QLineEdit::Password, "key masked");
	server->setCurrentIndex(server->findData(primary));
	name->setText("Taken");
	key->setText("synthetic");
	check(!save->isEnabled(), "duplicate name");
	name->setText("Test");
	check(save->isEnabled(), "valid configuration");
	server->setCurrentIndex(server->findData(facebook));
	check(key->text().isEmpty() && !save->isEnabled(), "platform switch clears key");
	key->setText("   ");
	check(!save->isEnabled(), "blank key");
	key->setText("replacement");
	save->click();
	check(dialog.result() == QDialog::Accepted && dialog.outputServer == facebook && dialog.outputKey == "replacement",
	      "save selected route");
	CbmOutputDialog edit(nullptr, "Test", backup, "synthetic", {});
	check(edit.findChild<QComboBox *>()->currentData().toString() == backup &&
		      edit.findChildren<QLineEdit *>().at(1)->text() == "synthetic", "approved edit preserved");
	CbmOutputDialog legacy(nullptr, "Old", "rtmp://unapproved.invalid/live", "synthetic", {});
	check(legacy.findChild<QComboBox *>()->currentIndex() == -1 &&
		      legacy.findChildren<QLineEdit *>().at(1)->text().isEmpty(), "no fallback for legacy settings");
	legacy.reject();
	check(legacy.outputServer == "rtmp://unapproved.invalid/live" && legacy.outputKey == "synthetic", "cancel preserves data");
	std::printf("%d dialog checks, %d failures\n", total, failed);
	return failed != 0;
}
