# SPDX-License-Identifier: GPL-2.0-only
# Keep the IDs stable through branding changes and repository moves.
file(READ "${CMAKE_CURRENT_LIST_DIR}/../data/manifest.json" manifest)
file(READ "${CMAKE_CURRENT_LIST_DIR}/../buildspec.json" spec)
string(JSON manifest_name GET "${manifest}" name)
string(JSON manifest_version GET "${manifest}" version)
string(JSON manifest_title GET "${manifest}" display_name)
string(JSON manifest_id GET "${manifest}" id)
string(JSON title GET "${spec}" displayName)

if(NOT MODULE_NAME STREQUAL "church-broadcast-manager" OR NOT MODULE_NAME STREQUAL manifest_name)
  message(FATAL_ERROR "OBS module and manifest names must match the independent module name")
endif()
if(NOT MODULE_VERSION STREQUAL manifest_version OR NOT title STREQUAL manifest_title)
  message(FATAL_ERROR "Manifest version or display name differs from the build")
endif()
if(NOT BUNDLE_ID STREQUAL "io.github.paulfsherwood.church-broadcast-manager")
  message(FATAL_ERROR "Unexpected macOS bundle or package identifier")
endif()

# UUIDv5 names are fixed at the verified origin, without the Git transport suffix.
set(origin "https://github.com/PaulFSherwood/church-broadcast-manager")
set(url_namespace "6ba7b811-9dad-11d1-80b4-00c04fd430c8")
string(UUID expected_manifest NAMESPACE "${url_namespace}" NAME "${origin}#obs-module" TYPE SHA1)
string(UUID expected_windows NAMESPACE "${url_namespace}" NAME "${origin}#windows-installer" TYPE SHA1 UPPER)
if(NOT manifest_id STREQUAL expected_manifest OR NOT APP_ID STREQUAL expected_windows)
  message(FATAL_ERROR "Unexpected OBS manifest UUID or Windows installer AppId")
endif()
