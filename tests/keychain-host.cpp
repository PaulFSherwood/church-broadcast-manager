// SPDX-License-Identifier: GPL-2.0-only
// CI-only OBS bundle. Never packaged with CBM. No frontend or output calls.
#include "keychain-store.hpp"

#include <obs-module.h>
#include <QSaveFile>
#include <thread>

OBS_DECLARE_MODULE()

using namespace cbm;

namespace cbm::keychain {
extern thread_local int probeStatus;
}

static QByteArray failed(const QByteArray &step, CredentialError error)
{
	return step + "-error-" + QByteArray::number(int(error)) + "-status-" + QByteArray::number(keychain::probeStatus);
}

static QByteArray probe()
{
	const CredentialRef ref{QUuid::createUuid(), QUuid::createUuid(),
				{CredentialKind::StreamKey, "synthetic", "host-probe"}};
	const auto value = QUuid::createUuid().toByteArray();
	KeychainStore first;
	const auto initial = first.read(ref);
	if (initial != CredentialRead{CredentialError::Missing})
		return failed("lookup", std::holds_alternative<CredentialError>(initial) ? std::get<CredentialError>(initial)
										   : CredentialError::Ambiguous);
	if (auto error = first.write(ref, value))
		return failed("add", *error);

	KeychainStore reopened;
	QByteArray result = "passed";
	const auto restored = reopened.read(ref);
	if (auto error = std::get_if<CredentialError>(&restored))
		result = failed("read", *error);
	else if (restored != CredentialRead{value})
		result = failed("read", CredentialError::Corrupt);
	else if (auto error = reopened.write(ref, value + "-updated"))
		result = failed("update", *error);
	else if (first.read(ref) != CredentialRead{value + "-updated"})
		result = failed("verify", CredentialError::Corrupt);

	// Only remove this run's freshly generated slot. The runner is disposable.
	if (first.remove(ref) || first.read(ref) != CredentialRead{CredentialError::Missing})
		return result + "-cleanup-failed";
	return result;
}

bool obs_module_load(void)
{
	if (qgetenv("CBM_CI_PROBE") != "signed-obs-33.0.3" || qgetenv("GITHUB_ACTIONS") != "true")
		return false;
	const auto path = qEnvironmentVariable("CBM_PROBE_RESULT");
	if (path.isEmpty())
		return false;
	std::thread worker([&] {
		const auto result = probe();
		QSaveFile file(path);
		if (file.open(QIODevice::WriteOnly) && file.write(result) == result.size())
			file.commit();
	});
	worker.join();
	return true;
}
