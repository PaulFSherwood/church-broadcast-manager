// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-20. Credential adapter for the signed OBS host.
#pragma once

#include "native-credential-store.hpp"
#include <memory>

namespace cbm {

class KeychainStore final : public NativeCredentialStore {
public:
	KeychainStore();
	~KeychainStore() override;
	void cancel();

private:
	struct State;
	std::unique_ptr<State> state;
	enum class Operation { Read, Replace, Erase };
	CredentialWrite access(Operation op, Record &record);
	StoredRead load(const CredentialRef &ref) override;
	CredentialWrite replace(const Record &record) override;
	CredentialWrite erase(const CredentialRef &ref) override;
};

} // namespace cbm
