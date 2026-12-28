cmake_minimum_required(VERSION 3.21)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(proton_retry_test LANGUAGES CXX)
    enable_testing()
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Core Network Test Gui Concurrent)
get_filename_component(_core "${CMAKE_CURRENT_SOURCE_DIR}/../../src/core" ABSOLUTE)
set(_isolated "${CMAKE_CURRENT_BINARY_DIR}/isolated")
file(MAKE_DIRECTORY "${_isolated}")
foreach(_file IN ITEMS job_orchestrator.cpp job_orchestrator.h job_orchestrator_completion.cpp job_orchestrator_progress.cpp job_orchestrator_retry.cpp)
    configure_file("${_core}/jobs/${_file}" "${_isolated}/${_file}" COPYONLY)
endforeach()
foreach(_file IN ITEMS install_session_service.cpp install_session_service.h)
    configure_file("${_core}/install/${_file}" "${_isolated}/${_file}" COPYONLY)
endforeach()
foreach(_file IN ITEMS settings_store.h proton_manager.h library_store.h install_analyzer.h plugin_host.h torrent_session.h)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/stubs/${_file}" "${_isolated}/${_file}" COPYONLY)
endforeach()
add_executable(test_proton_retry test_proton_retry.cpp stubs.cpp
    ${_isolated}/install_session_service.cpp ${_isolated}/install_session_service.h
    ${_isolated}/job_orchestrator.cpp ${_isolated}/job_orchestrator.h
    ${_isolated}/job_orchestrator_completion.cpp ${_isolated}/job_orchestrator_progress.cpp
    ${_isolated}/job_orchestrator_retry.cpp ${_isolated}/torrent_session.h
    ${_core}/jobs/job_store.cpp ${_core}/jobs/job_store.h
    ${_core}/jobs/job_model.cpp ${_core}/jobs/job_model.h
    ${_core}/jobs/http_download_session.cpp ${_core}/jobs/http_download_session.h
    ${_core}/jobs/job_display.cpp ${_core}/jobs/job_status.cpp ${_core}/jobs/job_kind.cpp
    ${_core}/install/install_kind.cpp)
target_include_directories(test_proton_retry PRIVATE ${_isolated} ${_core}/jobs ${_core}/catalog
    ${_core}/plugins ${_core}/install ${_core}/i18n ${_core}/util ${_core}/settings
    ${_core}/library ${_core}/runtime ${_core})
target_link_libraries(test_proton_retry PRIVATE Qt6::Core Qt6::Network Qt6::Test Qt6::Gui Qt6::Concurrent)
add_test(NAME test_proton_retry COMMAND test_proton_retry)

add_executable(test_http_streaming test_http_streaming.cpp
    ${_core}/jobs/http_download_session.cpp ${_core}/jobs/http_download_session.h)
target_include_directories(test_http_streaming PRIVATE ${_core}/jobs)
target_compile_definitions(test_http_streaming PRIVATE ARACHNEL_HTTP_STREAM_TEST=1)
target_link_libraries(test_http_streaming PRIVATE Qt6::Core Qt6::Network Qt6::Test)
add_test(NAME test_http_streaming COMMAND test_http_streaming)
