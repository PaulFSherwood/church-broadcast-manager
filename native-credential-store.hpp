// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. Shared native record format and opaque lookup identifier.
#pragma once

#include "credential-store.hpp"

namespace cbm
{

// Native providers store the entire binary record as one protected value.
// The public lookup identifier alone never establishes ownership or permission.
class NativeCredentialStore : public CredentialStore
{
protected:
	static constexpr qsizetype maxRecordSize = 256 * 1024;
	static QByteArray slotId(const CredentialRef &ref);
	static QByteArray encode(const Record &record);
	static StoredRead decode(const CredentialRef &requested, const QByteArray &bytes);
};

} // namespace cbm
