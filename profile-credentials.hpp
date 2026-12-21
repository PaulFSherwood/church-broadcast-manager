// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. One confirmed profile, serialized worker calls.
#pragma once

#include "authorization-coordinator.hpp"
#include "runtime-config.hpp"
#if defined(CBM_WITH_KEYCHAIN)
#include "keychain-store.hpp"
#else
#include "secret-service-store.hpp"
#endif
#include <atomic>

namespace cbm {

class ProfileCredentials final : private AuthorizationJournal {
public:
	ProfileCredentials(QString path, ProfileChoice selected);
	void cancel();
	bool refresh(obs_data_t *profile);
	bool save(obs_data_t *draft, const QHash<QByteArray, QByteArray> &keys);
	QByteArray read(obs_data_t *row);
	ProfileChoice choice;
	QString warning;

private:
	using Rows = QHash<QUuid, StreamSnapshot>;
	StreamSnapshot snapshot(obs_data_t *row) const;
	bool current(const StreamSnapshot &expected) const override;
	bool commit(const StreamSnapshot &expected, const StreamSnapshot &replacement) override;
	bool tryLock() override { return writer && !cancelled; }
	void unlock() override {} // The outer save holds the file lock for the whole batch.
	bool publish();
	bool update(StreamSnapshot &live, AuthorizationCoordinator::Change action, const QByteArray &key = {});

	const QString path;
#if defined(CBM_WITH_KEYCHAIN)
	KeychainStore store;
#else
	SecretServiceStore store;
#endif
	AuthorizationCoordinator coordinator{store, *this};
	QUuid session;
	Rows previous;
	QHash<QUuid, QUuid> tickets;
	OBSData working;
	bool writer = false;
	std::atomic_bool cancelled{false};
};

} // namespace cbm
