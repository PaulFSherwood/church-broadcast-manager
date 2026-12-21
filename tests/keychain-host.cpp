// SPDX-License-Identifier: GPL-2.0-only
// CI-only OBS bundle. Never packaged with CBM. No frontend or output calls.
#include "keychain-store.hpp"

#include <obs-module.h>
#include <QSaveFile>
#include <thread>

OBS_DECLARE_MODULE()

using namespace cbm;

static QByteArray probe()
{
	const CredentialRef ref{QUuid::createUuid(), QUuid::createUuid(),
				{CredentialKind::StreamKey, "synthetic", "host-probe"}};
	const auto value = QUuid::createUuid().toByteArray();
	KeychainStore first;
	if (first.read(ref) != CredentialRead{CredentialError::Missing})
		return "initial-lookup-failed";
	if (auto error = first.write(ref, value))
		return "add-failed-" + QByteArray::number(int(*error));

	KeychainStore reopened;
	QByteArray result = "passed";
	if (reopened.read(ref) != CredentialRead{value})
		result = "read-failed";
	else if (reopened.write(ref, value + "-updated") || first.read(ref) != CredentialRead{value + "-updated"})
		result = "update-failed";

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
