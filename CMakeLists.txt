# Modified by Church Broadcast Manager on 2026-12-20. Check the CI SDK and keep runner paths out of the module.
# Modified by Church Broadcast Manager on 2026-12-19. Build the optional Linux Secret Service adapter and isolated checks.
# Modified by Church Broadcast Manager on 2026-12-19. Compile shared authorization and synthetic restart checks.
# Modified by Church Broadcast Manager on 2026-12-19. Build the local Schedule tab and offline checks.
# Modified by Church Broadcast Manager on 2026-12-18. Exercise the stream chooser with its bundled icons.
# Modified by the Church Broadcast Manager project on 2026-12-18. Isolate runtime names, configuration and diagnostics.
# Modified by the Church Broadcast Manager project on 2026-12-18. Establish independent build, module and package identity.
# Modified by the Church Broadcast Manager project on 2026-12-18. Add offline credential interface tests.
# Modified by the Church Broadcast Manager project on 2026-12-18. Test the approved RTMPS destination editor offline.
# Modified by the Church Broadcast Manager project on 2026-12-17. Added explicit destination enablement controls.
# Modified by the Church Broadcast Manager project on 2026-12-17. Removed the updater and direct libcurl dependency.
# Modified by the Church Broadcast Manager project on 2026-12-18. Added RTMPS and HTTPS policies and offline tests.
# --- Detect if the plugin is build out of tree or not ---
if(CMAKE_PROJECT_NAME STREQUAL "obs-studio")
  set(BUILD_OUT_OF_TREE OFF)
else()
  set(BUILD_OUT_OF_TREE ON)
  cmake_minimum_required(VERSION 3.28...3.30)
endif()
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version})
string(JSON CBM_DISPLAY_NAME GET "${buildspec}" displayName)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/buildspec.json")

include(compilerconfig)
include(defaults)
include(helpers)

add_library(${PROJECT_NAME} MODULE)

target_link_libraries(${PROJECT_NAME} PRIVATE OBS::libobs)

if(BUILD_OUT_OF_TREE)
  find_package(libobs REQUIRED)
  find_package(obs-frontend-api REQUIRED)
  if(CBM_CI_SDK_ROOT)
    foreach(package IN ITEMS libobs obs-frontend-api)
      cmake_path(IS_PREFIX CBM_CI_SDK_ROOT "${${package}_DIR}" NORMALIZE from_sdk)
      if(NOT from_sdk OR NOT "${${package}_VERSION}" VERSION_EQUAL "33.0.3")
        message(FATAL_ERROR "CI requires ${package} 33.0.3 from the pinned SDK")
      endif()
      message(STATUS "Verified ${package} ${${package}_VERSION}")
    endforeach()
    # Tests must still be able to load the extracted SDK on the runner.
    set_property(TARGET ${PROJECT_NAME} PROPERTY SKIP_BUILD_RPATH TRUE)
  endif()
  target_link_libraries(${PROJECT_NAME} PRIVATE OBS::obs-frontend-api)
else()
  target_link_libraries(${PROJECT_NAME} PRIVATE OBS::frontend-api)
endif()

find_package(Qt6 COMPONENTS Widgets Core)
target_link_libraries(${PROJECT_NAME} PRIVATE Qt6::Core Qt6::Widgets)
if((OS_LINUX OR OS_FREEBSD OR OS_OPENBSD) AND Qt6_VERSION VERSION_LESS "6.9.0")
	find_package(Qt6 COMPONENTS GuiPrivate)
	target_link_libraries(${PROJECT_NAME} PRIVATE Qt::GuiPrivate)
endif()

target_compile_options(
${PROJECT_NAME} PRIVATE $<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-quoted-include-in-framework-header
                                -Wno-comma>)
set_target_properties(${PROJECT_NAME} PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_target_properties(
${PROJECT_NAME}
PROPERTIES AUTOMOC ON
            AUTOUIC ON
            AUTORCC ON)

configure_file(version.h.in "${CMAKE_CURRENT_BINARY_DIR}/cbm-version.hpp")
target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

if(OS_WINDOWS)
  configure_file(cmake/windows/resources/installer-Windows.iss.in "${CMAKE_CURRENT_BINARY_DIR}/installer-Windows.generated.iss")
endif()

target_sources(${PROJECT_NAME} PRIVATE
  authorization-coordinator.cpp
  authorization-coordinator.hpp
  credential-store.hpp
  schedule.cpp
  schedule.hpp
  schedule-page.cpp
  schedule-page.hpp
  runtime-config.cpp
  runtime-config.hpp
  destination-policy.cpp
  destination-policy.hpp
  endpoint-policy.cpp
  endpoint-policy.hpp
  url-validation.hpp
  https-policy.cpp
  https-policy.hpp
  platform-policy.cpp
  platform-policy.hpp
  config-dialog.cpp
  config-utils.cpp
  output-dialog.cpp
  multistream.cpp
	resources.qrc
	config-dialog.hpp
	config-utils.hpp
	output-dialog.hpp
    multistream.hpp)

if(BUILD_OUT_OF_TREE)
  set_target_properties_plugin(${PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})
  target_add_resource(${PROJECT_NAME} "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
  option(CBM_BUILD_TESTS "Build offline endpoint policy tests" OFF)
  if(CBM_BUILD_TESTS)
    enable_testing()
    add_executable(schedule-tests tests/schedule-tests.cpp schedule.cpp schedule-page.cpp runtime-config.cpp
                   destination-policy.cpp platform-policy.cpp endpoint-policy.cpp)
    target_include_directories(schedule-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(schedule-tests PRIVATE Qt6::Widgets OBS::libobs)
    add_test(NAME schedule COMMAND schedule-tests)
    set_tests_properties(schedule PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(runtime-config-tests tests/runtime-config-tests.cpp runtime-config.cpp schedule.cpp destination-policy.cpp platform-policy.cpp endpoint-policy.cpp)
    target_include_directories(runtime-config-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(runtime-config-tests PRIVATE Qt6::Core OBS::libobs)
    add_test(NAME runtime-config COMMAND runtime-config-tests)
    add_test(NAME plugin-identity COMMAND "${CMAKE_COMMAND}"
      "-DMODULE_NAME=$<TARGET_FILE_BASE_NAME:${PROJECT_NAME}>"
      "-DMODULE_VERSION=${PROJECT_VERSION}"
      "-DBUNDLE_ID=${MACOS_BUNDLEID}"
      "-DAPP_ID=${UUID_APP}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/plugin-identity.cmake")
    add_executable(credential-store-tests tests/credential-store-tests.cpp credential-store.hpp)
    target_include_directories(credential-store-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(credential-store-tests PRIVATE Qt6::Core)
    add_test(NAME credential-store COMMAND credential-store-tests)
    add_executable(authorization-tests tests/authorization-tests.cpp authorization-coordinator.cpp
                   platform-policy.cpp endpoint-policy.cpp)
    target_include_directories(authorization-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(authorization-tests PRIVATE Qt6::Core)
    add_test(NAME authorization COMMAND authorization-tests)
    add_executable(output-dialog-tests tests/output-dialog-tests.cpp output-dialog.cpp output-dialog.hpp
                   config-utils.cpp resources.qrc platform-policy.cpp endpoint-policy.cpp)
    set_target_properties(output-dialog-tests PROPERTIES AUTOMOC ON AUTORCC ON)
    target_include_directories(output-dialog-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(output-dialog-tests PRIVATE Qt6::Widgets OBS::libobs)
    add_test(NAME output-dialog COMMAND output-dialog-tests)
    set_tests_properties(output-dialog PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(stream-sync-tests tests/stream-sync-tests.cpp stream-sync.hpp destination-policy.cpp platform-policy.cpp endpoint-policy.cpp)
    target_include_directories(stream-sync-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(stream-sync-tests PRIVATE Qt6::Core OBS::libobs)
    add_test(NAME stream-sync COMMAND stream-sync-tests)
    if(OS_LINUX)
      # Exercise the dock with a simulated frontend and transport, without an OBS process.
      get_target_property(dock_sources ${PROJECT_NAME} SOURCES)
      add_executable(dock-sync-tests tests/dock-sync-tests.cpp ${dock_sources})
      set_target_properties(dock-sync-tests PROPERTIES AUTOMOC ON AUTORCC ON)
      target_compile_definitions(dock-sync-tests PRIVATE CBM_DOCK_TEST=1)
      target_include_directories(dock-sync-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
      target_link_libraries(dock-sync-tests PRIVATE Qt6::Widgets OBS::libobs OBS::obs-frontend-api)
      add_test(NAME dock-sync COMMAND dock-sync-tests)
      set_tests_properties(dock-sync PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
    add_executable(destination-policy-tests tests/destination-policy-tests.cpp destination-policy.cpp platform-policy.cpp endpoint-policy.cpp)
    target_include_directories(destination-policy-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(destination-policy-tests PRIVATE Qt6::Core OBS::libobs)
    add_test(NAME destination-policy COMMAND destination-policy-tests)
    add_executable(endpoint-policy-tests tests/endpoint-policy-tests.cpp endpoint-policy.cpp)
    target_include_directories(endpoint-policy-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(endpoint-policy-tests PRIVATE Qt6::Core)
    add_test(NAME endpoint-policy COMMAND endpoint-policy-tests)
    add_executable(platform-policy-tests tests/platform-policy-tests.cpp platform-policy.cpp endpoint-policy.cpp)
    target_include_directories(platform-policy-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(platform-policy-tests PRIVATE Qt6::Core)
    add_test(NAME platform-policy COMMAND platform-policy-tests)
    add_executable(https-policy-tests tests/https-policy-tests.cpp https-policy.cpp platform-policy.cpp endpoint-policy.cpp)
    target_include_directories(https-policy-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(https-policy-tests PRIVATE Qt6::Core)
    add_test(NAME https-policy COMMAND https-policy-tests)
  endif()
else()
	set_target_properties_obs(${PROJECT_NAME} PROPERTIES FOLDER "plugins/church-broadcast-manager" PREFIX "")
endif()

if(OS_LINUX)
  option(CBM_WITH_SECRET_SERVICE "Compile the Linux Secret Service adapter" OFF)
  if(CBM_WITH_SECRET_SERVICE)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LIBSECRET REQUIRED IMPORTED_TARGET libsecret-1>=0.20)
    set(cbm_secret_sources native-credential-store.cpp native-credential-store.hpp
                           secret-service-store.cpp secret-service-store.hpp)
    target_sources(${PROJECT_NAME} PRIVATE ${cbm_secret_sources} profile-credentials.cpp profile-credentials.hpp)
    target_compile_definitions(${PROJECT_NAME} PRIVATE CBM_WITH_NATIVE_CREDENTIALS=1)
    target_link_libraries(${PROJECT_NAME} PRIVATE PkgConfig::LIBSECRET)
    if(BUILD_OUT_OF_TREE AND CBM_BUILD_TESTS)
      find_package(Python3 REQUIRED COMPONENTS Interpreter)
      add_executable(secret-service-tests tests/secret-service-tests.cpp ${cbm_secret_sources}
                     profile-credentials.cpp runtime-config.cpp schedule.cpp destination-policy.cpp
                     authorization-coordinator.cpp platform-policy.cpp endpoint-policy.cpp)
      target_include_directories(secret-service-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
      target_link_libraries(secret-service-tests PRIVATE Qt6::Core OBS::libobs PkgConfig::LIBSECRET)
      add_test(NAME secret-service COMMAND "${Python3_EXECUTABLE}" -I
               "${CMAKE_CURRENT_SOURCE_DIR}/tests/secret-service-session.py" "$<TARGET_FILE:secret-service-tests>")
      set_tests_properties(secret-service PROPERTIES TIMEOUT 90)
    endif()
  endif()
elseif(OS_MACOS)
  option(CBM_WITH_KEYCHAIN "Use the signed OBS host's data protection Keychain" OFF)
  if(CBM_WITH_KEYCHAIN)
    enable_language(OBJCXX)
    find_library(cbm_security Security REQUIRED)
    find_library(cbm_corefoundation CoreFoundation REQUIRED)
    find_library(cbm_foundation Foundation REQUIRED)
    find_library(cbm_auth LocalAuthentication REQUIRED)

    function(cbm_keychain target)
      target_sources(${target} PRIVATE keychain-store.mm native-credential-store.cpp)
      target_compile_definitions(${target} PRIVATE CBM_WITH_NATIVE_CREDENTIALS=1 CBM_WITH_KEYCHAIN=1)
      target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
      set_target_properties(${target} PROPERTIES OBJCXX_STANDARD 17 OBJCXX_STANDARD_REQUIRED YES)
      target_link_libraries(${target} PRIVATE ${cbm_security} ${cbm_corefoundation} ${cbm_foundation} ${cbm_auth})
    endfunction()

    cbm_keychain(${PROJECT_NAME})
    target_sources(${PROJECT_NAME} PRIVATE keychain-api.mm profile-credentials.cpp)
    if(BUILD_OUT_OF_TREE AND CBM_BUILD_TESTS)
      # No SecItem implementation is linked into the simulated test executable.
      add_executable(keychain-tests tests/keychain-tests.mm profile-credentials.cpp runtime-config.cpp schedule.cpp
                     destination-policy.cpp authorization-coordinator.cpp platform-policy.cpp endpoint-policy.cpp)
      cbm_keychain(keychain-tests)
      target_include_directories(keychain-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
      target_link_libraries(keychain-tests PRIVATE Qt6::Core OBS::libobs)
      add_test(NAME keychain COMMAND keychain-tests)

      option(CBM_BUILD_KEYCHAIN_PROBE "Build the isolated CI-only OBS test bundle" OFF)
      if(CBM_BUILD_KEYCHAIN_PROBE)
        add_library(cbm-keychain-probe MODULE EXCLUDE_FROM_ALL tests/keychain-host.cpp keychain-api.mm)
        cbm_keychain(cbm-keychain-probe)
        target_compile_definitions(cbm-keychain-probe PRIVATE CBM_KEYCHAIN_PROBE=1)
        target_include_directories(cbm-keychain-probe PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
        target_link_libraries(cbm-keychain-probe PRIVATE Qt6::Core OBS::libobs)
        set_target_properties(cbm-keychain-probe PROPERTIES BUNDLE TRUE BUNDLE_EXTENSION plugin
          XCODE_ATTRIBUTE_PRODUCT_NAME cbm-keychain-probe
          XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER io.github.paulfsherwood.cbm-keychain-probe
          XCODE_ATTRIBUTE_GENERATE_INFOPLIST_FILE YES)
      endif()
    endif()
  endif()
endif()
