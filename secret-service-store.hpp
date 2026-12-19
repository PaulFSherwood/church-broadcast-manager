// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. Linux Secret Service backend.
#pragma once

#include "native-credential-store.hpp"
#include <memory>

namespace cbm
{

// Synchronous worker-side operations only. Never prompt to unlock during a lookup.
class SecretServiceStore final : public NativeCredentialStore
{
public:
	SecretServiceStore();
	~SecretServiceStore() override;
	SecretServiceStore(const SecretServiceStore &) = delete;
	SecretServiceStore &operator=(const SecretServiceStore &) = delete;
	void cancel(); // Cancel outstanding work before draining the worker.

private:
	enum class Operation { Read, Write, Erase };
	struct Context;
	std::unique_ptr<Context> context;
	CredentialWrite access(Operation operation, Record &record);
	StoredRead load(const CredentialRef &ref) override;
	CredentialWrite replace(const Record &record) override;
	CredentialWrite erase(const CredentialRef &ref) override;
};

} // namespace cbm
