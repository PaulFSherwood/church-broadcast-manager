// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "endpoint-policy.hpp"
#include <QUrl>

namespace cbm::detail {

// Syntax only. Callers must still check the appropriate platform allowlist.
enum class Protocol { Rtmps, Https };
EndpointResult parseAddress(const QString &address, Protocol protocol, QUrl &url);

} // namespace cbm::detail
