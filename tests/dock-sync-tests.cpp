// SPDX-License-Identifier: GPL-2.0-only
// Linux offscreen fixture. Only libobs data and signal objects are real.
#include "multistream.hpp"
#include <obs-module.h>
#include <util/config-file.h>
#include <QApplication>
#include <QTemporaryDir>
#include <cstdio>
#include <cstdlib>
#include <utility>

struct obs_output {
	signal_handler_t *handler = nullptr;
	bool configured = false;
};
struct obs_service {};

namespace {
int checks = 0, starts = 0, stops = 0, forced = 0;
bool active = false, failNext = false;
QByteArray fileName;
obs_output native, fake[8];
obs_service service;
int created = 0;

void check(bool ok, const char *label)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Failed: %s\n", label);
		std::exit(1);
	}
}

void notify(obs_output_t *output, const char *signal, int code = OBS_OUTPUT_SUCCESS)
{
	calldata_t data{};
	calldata_set_ptr(&data, "output", output);
	calldata_set_int(&data, "code", code);
	signal_handler_signal(output->handler, signal, &data);
	calldata_free(&data);
	QApplication::processEvents();
}
} // namespace

// No native streaming or service setup is allowed in this executable.
void obs_frontend_streaming_start() { std::abort(); }
void obs_frontend_streaming_stop() { std::abort(); }
void obs_frontend_add_event_callback(obs_frontend_event_cb, void *) {}
void obs_frontend_remove_event_callback(obs_frontend_event_cb, void *) {}
char *obs_frontend_get_current_profile() { return bstrdup("Synthetic"); }
char *obs_frontend_get_current_profile_path() { return bstrdup("offline"); }
char *obs_module_get_config_path(obs_module_t *, const char *) { return bstrdup(fileName.constData()); }
bool obs_frontend_streaming_active() { return active; }
obs_output_t *obs_frontend_get_streaming_output() { return &native; }
config_t *obs_frontend_get_user_config() { return nullptr; }
config_t *obs_frontend_get_profile_config() { return nullptr; }
bool config_get_bool(config_t *, const char *, const char *) { return false; }
bool text_lookup_getstr(lookup_t *, const char *key, const char **result)
{
	*result = key;
	return true;
}
video_t *obs_get_video() { return nullptr; }
bool obs_get_video_info(obs_video_info *) { return false; }
obs_encoder_t *obs_output_get_video_encoder2(const obs_output_t *, size_t) { return nullptr; }
obs_encoder_t *obs_output_get_video_encoder(const obs_output_t *) { return reinterpret_cast<obs_encoder_t *>(&native); }
obs_encoder_t *obs_output_get_audio_encoder(const obs_output_t *, size_t) { return reinterpret_cast<obs_encoder_t *>(&native); }
void obs_output_set_video_encoder(obs_output_t *, obs_encoder_t *) {}
void obs_output_set_audio_encoder(obs_output_t *, obs_encoder_t *, size_t) {}
bool obs_output_active(const obs_output_t *) { return active; }
obs_service_t *obs_service_create(const char *, const char *, obs_data_t *, obs_data_t *) { return &service; }
void obs_service_release(obs_service_t *) {}
void obs_output_set_service(obs_output_t *, obs_service_t *) {}
obs_output_t *obs_output_get_ref(obs_output_t *output) { return output; }
void obs_output_release(obs_output_t *) {}
signal_handler_t *obs_output_get_signal_handler(const obs_output_t *output) { return output->handler; }
obs_output_t *obs_output_create(const char *, const char *, obs_data_t *, obs_data_t *)
{
	check(created < 8, "bounded fake outputs");
	auto output = &fake[created++];
	output->handler = signal_handler_create();
	signal_handler_add(output->handler, "void start(ptr output)");
	signal_handler_add(output->handler, "void stop(ptr output, int code)");
	return output;
}
void obs_output_set_reconnect_settings(obs_output_t *output, int count, int delay)
{
	output->configured = !count && !delay;
}
bool obs_output_start(obs_output_t *output)
{
	check(output != &native && output->configured, "only configured CBM transport");
	++starts;
	return !std::exchange(failNext, false);
}
void obs_output_stop(obs_output_t *output)
{
	check(output != &native, "no native stop");
	++stops;
}
void obs_output_force_stop(obs_output_t *output)
{
	check(output != &native, "no native force stop");
	++forced;
}

struct DockSyncTest {
	static void run()
	{
		CbmDock dock;
		auto event = [&](obs_frontend_event e) { CbmDock::frontend_event(e, &dock); };
		auto begin = [&] {
			event(OBS_FRONTEND_EVENT_STREAMING_STARTING);
			active = true;
			event(OBS_FRONTEND_EVENT_STREAMING_STARTED);
		};
		auto end = [&] {
			event(OBS_FRONTEND_EVENT_STREAMING_STOPPING);
			active = false;
			event(OBS_FRONTEND_EVENT_STREAMING_STOPPED);
		};
		dock.ready = true;
		dock.boundName = "Synthetic";
		dock.boundPath = "offline";
		dock.current_config = obs_data_create();
		OBSDataArrayAutoRelease rows = obs_data_array_create();
		obs_data_set_array(dock.current_config, "outputs", rows);
		for (const auto *name : {"First", "Second", "Disabled"}) {
			OBSDataAutoRelease row = obs_data_create();
			cbm::editDestination(row, name, "rtmps://a.rtmps.youtube.com:443/live2", "synthetic");
			if (obs_data_array_count(rows) < 2)
				check(cbm::setEnabled(row, true), "test authorization");
			obs_data_array_push_back(rows, row);
		}
		dock.LoadSettings();
		check(dock.streamRows.size() == 3 && !dock.syncEnabled->isChecked(), "default off");
		auto &a = dock.streamRows[0];
		auto &b = dock.streamRows[1];
		auto &c = dock.streamRows[2];
		check(!c.select->isEnabled() && !c.button->isEnabled() && c.status->text() == "Disabled", "disabled row");
		a.select->click();
		begin();
		QApplication::processEvents();
		check(!starts && !dock.syncEnabled->isEnabled(), "selection alone cannot start");
		end();
		dock.syncEnabled->click();
		begin();
		end();
		QApplication::processEvents();
		check(!starts && a.status->text() == "Cancelled", "stop cancels queued work");

		b.select->click();
		failNext = true;
		begin();
		event(OBS_FRONTEND_EVENT_STREAMING_STARTED);
		QApplication::processEvents();
		check(starts == 2 && a.status->text() == "Failed" && b.status->text() == "Starting", "failed peer isolated");
		notify(&fake[1], "start");
		check(b.status->text() == "Live", "live after signal");
		b.button->click();
		check(stops == 1 && b.status->text() == "Stopping", "individual stop");
		end();
		check(stops == 1, "no duplicate synchronized stop");
		notify(&fake[1], "stop");
		check(b.status->text() == "Stopped" && b.button->isEnabled(), "released after stop");

		begin();
		OBSDataAutoRelease first = obs_data_array_item(rows, 0);
		cbm::setEnabled(first, false);
		QApplication::processEvents();
		check(starts == 3 && a.status->text() == "Skipped", "revalidate queued grant");
		end();
		check(stops == 2, "stop remaining synchronized output");
		notify(&fake[2], "stop", OBS_OUTPUT_ERROR);
		check(b.status->text() == "Failed", "reported failure");

		// Preexisting manual ownership stays independent across the next cycle.
		active = true;
		b.button->click();
		notify(&fake[3], "start");
		begin();
		QApplication::processEvents();
		end();
		check(starts == 4 && stops == 2 && b.status->text() == "Live", "manual output remains independent");
		b.button->click();
		notify(&fake[3], "stop");
		begin();
		QApplication::processEvents();
		event(OBS_FRONTEND_EVENT_PROFILE_CHANGING);
		check(forced == 1 && !dock.syncEnabled->isChecked(), "profile transition revokes and forces shutdown");
		check(!b.button->isEnabled() && !b.select->isEnabled(), "detached stream cannot be rearmed");
		notify(&fake[4], "stop");
		check(dock.outputs.empty() && dock.streamRows.empty(), "only owned rows cleared");
	}
};

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	QTemporaryDir root;
	check(root.isValid(), "private synthetic home");
	fileName = (root.path() + "/church-broadcast-manager/church-broadcast-manager.json").toUtf8();
	DockSyncTest::run();
	for (int i = 0; i < created; ++i)
		signal_handler_destroy(fake[i].handler);
	std::printf("Passed %d dock synchronization checks\n", checks);
}
