find_package(Qt6 REQUIRED COMPONENTS Test)

include(${PROJECT_SOURCE_DIR}/cmake/ArachnelPluginSdk.cmake)
arachnel_plugin_sdk_init(${PROJECT_SOURCE_DIR})
target_link_libraries(arachnel_plugin_sdk PUBLIC Qt6::Concurrent)

add_library(fake_plugin MODULE fake_plugin/fake_plugin.cpp)
# The SDK export file is pulled in explicitly so the version symbol is not dropped.
target_sources(fake_plugin PRIVATE ${PROJECT_SOURCE_DIR}/src/core/plugins/plugin_api.cpp)
target_link_libraries(fake_plugin PRIVATE arachnel_plugin_sdk)
if(WIN32)
    set_target_properties(fake_plugin PROPERTIES PREFIX "")
endif()

set(_core ${PROJECT_SOURCE_DIR}/src/core)

function(arachnel_add_test name)
    qt_add_executable(${name} ${name}.cpp ${ARGN})
    target_include_directories(${name} PRIVATE ${ARACHNEL_CORE_INCLUDE_DIRS})
    target_link_libraries(${name} PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

arachnel_add_test(test_plugin_install_queue ${_core}/plugins/plugin_install_queue.cpp)
arachnel_add_test(test_plugin_archive_tools)
arachnel_add_test(test_catalog_source_count)

arachnel_add_test(test_catalog_links
    ${_core}/catalog/catalog_parser.cpp
    ${_core}/catalog/catalog_model.cpp
    ${_core}/catalog/catalog_types.cpp
    ${_core}/catalog/catalog_genre_normalize.cpp
    ${_core}/install/install_kind.cpp
)

arachnel_add_test(test_catalog_model
    ${_core}/catalog/catalog_model.cpp
    ${_core}/catalog/catalog_types.cpp
    ${_core}/catalog/catalog_genre_normalize.cpp
    ${_core}/install/install_kind.cpp
)
target_link_libraries(test_catalog_model PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick)

arachnel_add_test(test_catalog_recycling
    ${_core}/catalog/catalog_parser.cpp
    ${_core}/catalog/catalog_model.cpp
    ${_core}/catalog/catalog_types.cpp
    ${_core}/catalog/catalog_genre_normalize.cpp
    ${_core}/catalog/catalog_filter_service.cpp
    ${_core}/catalog/catalog_search_utils.cpp
    ${_core}/install/install_kind.cpp
)
target_link_libraries(test_catalog_recycling PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Concurrent)
target_compile_definitions(test_catalog_recycling PRIVATE
    CATALOG_TEST_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    CATALOG_TEST_MATERIAL_DIR="${CMAKE_BINARY_DIR}/qml_modules"
)
add_dependencies(test_catalog_recycling qml_materialplugin)
set_tests_properties(test_catalog_recycling PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

get_filename_component(_qt_prefix "${Qt6Core_DIR}/../../.." ABSOLUTE)
find_program(ARACHNEL_QML_TEST_RUNNER NAMES qmltestrunner
    HINTS "${_qt_prefix}/bin" "${_qt_prefix}/libexec")
if(ARACHNEL_QML_TEST_RUNNER)
    foreach(_scale IN ITEMS 1 1.25)
        string(REPLACE "." "_" _scale_name "${_scale}")
        add_test(NAME test_catalog_filter_${_scale_name}
            COMMAND ${CMAKE_COMMAND}
                "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
                "-DSTAGE_DIR=${CMAKE_CURRENT_BINARY_DIR}/catalog_filter_${_scale_name}"
                "-DMATERIAL_QML_DIR=${CMAKE_BINARY_DIR}/qml_modules"
                "-DMATERIAL_BINARY_DIR=${CMAKE_BINARY_DIR}"
                "-DQML_RUNNER=${ARACHNEL_QML_TEST_RUNNER}"
                "-DSCALE_FACTOR=${_scale}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/catalog_filter/run.cmake")
        add_test(NAME test_discover_adult_${_scale_name}
            COMMAND ${CMAKE_COMMAND}
                "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
                "-DSTAGE_DIR=${CMAKE_CURRENT_BINARY_DIR}/discover_adult_${_scale_name}"
                "-DMATERIAL_QML_DIR=${CMAKE_BINARY_DIR}/qml_modules"
                "-DMATERIAL_BINARY_DIR=${CMAKE_BINARY_DIR}"
                "-DQML_RUNNER=${ARACHNEL_QML_TEST_RUNNER}"
                "-DSCALE_FACTOR=${_scale}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/discover_adult/run.cmake")
        add_test(NAME test_game1_tracking_${_scale_name}
            COMMAND ${CMAKE_COMMAND}
                "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
                "-DSTAGE_DIR=${CMAKE_CURRENT_BINARY_DIR}/game1_tracking_${_scale_name}"
                "-DMATERIAL_QML_DIR=${CMAKE_BINARY_DIR}/qml_modules"
                "-DMATERIAL_BINARY_DIR=${CMAKE_BINARY_DIR}"
                "-DQML_RUNNER=${ARACHNEL_QML_TEST_RUNNER}"
                "-DSCALE_FACTOR=${_scale}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/qml/game1_tracking/run.cmake")
    endforeach()
    add_test(NAME test_downloads_page
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "-DSTAGE_DIR=${CMAKE_CURRENT_BINARY_DIR}/downloads_page"
            "-DMATERIAL_QML_DIR=${CMAKE_BINARY_DIR}/qml_modules"
            "-DMATERIAL_BINARY_DIR=${CMAKE_BINARY_DIR}"
            "-DQML_RUNNER=${ARACHNEL_QML_TEST_RUNNER}"
            "-DSCALE_FACTOR=1"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/downloads_page/run.cmake")
else()
    message(WARNING "qmltestrunner not found; catalog filter GUI tests are unavailable")
endif()

arachnel_add_test(test_catalog_adult
    ${_core}/catalog/catalog_parser.cpp
    ${_core}/catalog/catalog_model.cpp
    ${_core}/catalog/catalog_types.cpp
    ${_core}/catalog/catalog_genre_normalize.cpp
    ${_core}/catalog/catalog_filter_service.cpp
    ${_core}/catalog/catalog_search_utils.cpp
    ${_core}/install/install_kind.cpp
)
target_link_libraries(test_catalog_adult PRIVATE Qt6::Concurrent)

arachnel_add_test(test_catalog_filter_service
    ${_core}/catalog/catalog_model.cpp
    ${_core}/catalog/catalog_types.cpp
    ${_core}/catalog/catalog_genre_normalize.cpp
    ${_core}/catalog/catalog_filter_service.cpp
    ${_core}/catalog/catalog_search_utils.cpp
    ${_core}/install/install_kind.cpp
)
target_link_libraries(test_catalog_filter_service PRIVATE Qt6::Concurrent)

arachnel_add_test(test_online_fix_overlay
    ${_core}/install/online_fix_overlay.cpp
    ${_core}/util/file_utils.cpp
)

arachnel_add_test(test_trailer_cache_audio ${_core}/catalog/trailer_cache.cpp
    ${_core}/catalog/trailer_cache_hls.cpp ${_core}/catalog/trailer_cache_hls_finish.cpp)
target_link_libraries(test_trailer_cache_audio PRIVATE Qt6::Network)
if(ARACHNEL_ENABLE_TRAILER_REMUX)
    target_sources(test_trailer_cache_audio PRIVATE
        ${_core}/catalog/trailer_cache_remux.cpp ${_core}/catalog/trailer_cache_remux_input.cpp)
    target_compile_definitions(test_trailer_cache_audio PRIVATE ARACHNEL_ENABLE_TRAILER_REMUX=1 ARACHNEL_CACHE_REMUX_TESTING=1)
    target_link_libraries(test_trailer_cache_audio PRIVATE Qt6::Concurrent arachnel_trailer_remux)
endif()

arachnel_add_test(test_trailer_cache_remux_input ${_core}/catalog/trailer_cache_remux_input.cpp)

arachnel_add_test(test_plugin_host
    ${_core}/plugins/plugin_host.cpp
    ${_core}/plugins/plugin_host_async.cpp
    ${_core}/plugins/plugin_host_packages.cpp
    ${_core}/plugins/plugin_catalog_json.cpp
    ${_core}/plugins/plugin_version.cpp
    ${_core}/catalog/catalog_disk_cache.cpp
    ${_core}/catalog/catalog_parser.cpp
    ${_core}/catalog/catalog_types.cpp
    ${_core}/catalog/catalog_genre_normalize.cpp
    ${_core}/install/install_kind.cpp
    ${_core}/install/install_analysis.cpp
    ${_core}/install/install_heuristics.cpp
    ${_core}/util/file_utils.cpp
)
target_link_libraries(test_plugin_host PRIVATE Qt6::Gui Qt6::Network Qt6::Concurrent)
target_compile_definitions(test_plugin_host PRIVATE
    ARACHNEL_PLUGIN_HOST_TEST_ROOT
    FAKE_PLUGIN_FILE="$<TARGET_FILE:fake_plugin>"
    FAKE_PLUGIN_MANIFEST="${CMAKE_CURRENT_SOURCE_DIR}/fake_plugin/plugin.json"
    CMAKE_PROGRAM="${CMAKE_COMMAND}"
)
add_dependencies(test_plugin_host fake_plugin)

arachnel_add_test(test_manual_install_executable
    ${_core}/install/install_heuristics.cpp
    ${_core}/install/install_analysis.cpp
    ${_core}/install/install_kind.cpp
)

arachnel_add_test(test_shell_game_match)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(NAME test_xcb_fallback_loader
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/test_xcb_fallback_loader.sh" "${CMAKE_CXX_COMPILER}")
endif()

arachnel_add_test(test_heal_windows_install_layout ${_core}/util/file_utils.cpp)

arachnel_add_test(test_heal_unity_atomic ${_core}/util/file_utils.cpp)

arachnel_add_test(test_proton_wined3d
    ${_core}/settings/settings_store.cpp
    ${_core}/settings/settings_store_persistence.cpp
    ${_core}/library/storage_library.cpp
    ${_core}/library/storage_library_model.cpp
    ${_core}/plugins/source_plugin_model.cpp
)

arachnel_add_test(test_proton_requirement)

arachnel_add_test(test_storage_library_label ${_core}/library/storage_library.cpp)

arachnel_add_test(test_runtime_vc_prefix ${_core}/runtime/runtime_manifest_probe.cpp)
target_include_directories(test_runtime_vc_prefix PRIVATE ${_core}/runtime)
set_target_properties(test_runtime_vc_prefix PROPERTIES AUTOMOC ON)

arachnel_add_test(test_app_updater_request
    ${_core}/settings/app_updater.cpp
    ${_core}/settings/app_updater.h
)
set_target_properties(test_app_updater_request PROPERTIES AUTOMOC ON)
target_compile_definitions(test_app_updater_request PRIVATE ARACHNEL_APP_UPDATER_TEST=1)
target_link_libraries(test_app_updater_request PRIVATE Qt6::Network Qt6::Gui)

qt_add_executable(test_torrent_lifecycle
    torrent_completion/test_torrent_lifecycle.cpp
    torrent_completion/isolated_torrent_settings.cpp
    ${_core}/torrent/torrent_session.h
    ${_core}/torrent/torrent_session.cpp
    ${_core}/torrent/torrent_session_poll.cpp
)
set_target_properties(test_torrent_lifecycle PROPERTIES AUTOMOC ON)
target_include_directories(test_torrent_lifecycle PRIVATE ${_core}/torrent)
target_compile_definitions(test_torrent_lifecycle PRIVATE ARACHNEL_TORRENT_ISOLATED_TEST=1)
target_link_libraries(test_torrent_lifecycle PRIVATE Qt6::Core Qt6::Test)
if(TARGET PkgConfig::LIBTORRENT)
    target_link_libraries(test_torrent_lifecycle PRIVATE PkgConfig::LIBTORRENT)
elseif(TARGET torrent-rasterbar)
    target_link_libraries(test_torrent_lifecycle PRIVATE torrent-rasterbar)
    get_target_property(_torrent_type torrent-rasterbar TYPE)
    if(WIN32 AND _torrent_type STREQUAL "SHARED_LIBRARY")
        add_custom_command(TARGET test_torrent_lifecycle POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:torrent-rasterbar>" "$<TARGET_FILE_DIR:test_torrent_lifecycle>"
        )
    endif()
else()
    message(FATAL_ERROR "Application libtorrent target is unavailable for test_torrent_lifecycle")
endif()
add_test(NAME test_torrent_lifecycle COMMAND test_torrent_lifecycle)

if(WIN32)
    add_executable(test_shell_game_fixture test_shell_game_fixture.cpp)
    arachnel_add_test(test_shell_game_win
        ${_core}/launch/process_launcher.cpp
        ${_core}/launch/process_tracker.cpp
    )
    target_include_directories(test_shell_game_win PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
    target_link_libraries(test_shell_game_win PRIVATE shell32)
    add_dependencies(test_shell_game_win test_shell_game_fixture)
endif()

add_subdirectory(proton_retry)
