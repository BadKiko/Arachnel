if(NOT SOURCE_DIR OR NOT STAGE_DIR OR NOT MATERIAL_QML_DIR OR NOT QML_RUNNER OR NOT SCALE_FACTOR)
    message(FATAL_ERROR "Missing game tracking test paths or scale")
endif()

set(FIXTURE_DIR "${SOURCE_DIR}/tests/qml/game1_tracking")
file(MAKE_DIRECTORY "${STAGE_DIR}" "${STAGE_DIR}/profile/home"
     "${STAGE_DIR}/profile/config" "${STAGE_DIR}/profile/data"
     "${STAGE_DIR}/profile/cache" "${STAGE_DIR}/profile/state"
     "${STAGE_DIR}/profile/runtime" "${STAGE_DIR}/profile/temp")
# Recreate the module tree so removed fixture files cannot survive a rerun.
file(REMOVE_RECURSE "${STAGE_DIR}/Arachnel")
file(COPY "${FIXTURE_DIR}/Arachnel" DESTINATION "${STAGE_DIR}")
configure_file("${FIXTURE_DIR}/GamePoster.qml" "${STAGE_DIR}/GamePoster.qml" COPYONLY)
configure_file("${FIXTURE_DIR}/tst_tracking.qml" "${STAGE_DIR}/tst_tracking.qml" COPYONLY)
configure_file("${SOURCE_DIR}/qml/components/RunningGameBar.qml"
               "${STAGE_DIR}/RunningGameBar.qml" COPYONLY)
file(REMOVE "${STAGE_DIR}/results.txt")

if(WIN32 AND MATERIAL_BINARY_DIR)
    set(ENV{PATH} "${MATERIAL_BINARY_DIR};$ENV{PATH}")
endif()
set(ENV{HOME} "${STAGE_DIR}/profile/home")
set(ENV{USERPROFILE} "${STAGE_DIR}/profile/home")
set(ENV{APPDATA} "${STAGE_DIR}/profile/config")
set(ENV{LOCALAPPDATA} "${STAGE_DIR}/profile/data")
set(ENV{XDG_CONFIG_HOME} "${STAGE_DIR}/profile/config")
set(ENV{XDG_DATA_HOME} "${STAGE_DIR}/profile/data")
set(ENV{XDG_CACHE_HOME} "${STAGE_DIR}/profile/cache")
set(ENV{XDG_STATE_HOME} "${STAGE_DIR}/profile/state")
set(ENV{XDG_RUNTIME_DIR} "${STAGE_DIR}/profile/runtime")
set(ENV{TMPDIR} "${STAGE_DIR}/profile/temp")
set(ENV{TMP} "${STAGE_DIR}/profile/temp")
set(ENV{TEMP} "${STAGE_DIR}/profile/temp")
set(ENV{QT_QPA_PLATFORM} "offscreen")
set(ENV{QT_SCALE_FACTOR} "${SCALE_FACTOR}")
if(UNIX)
    file(CHMOD "${STAGE_DIR}/profile/runtime" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endif()

execute_process(COMMAND "${QML_RUNNER}" -input "${STAGE_DIR}/tst_tracking.qml"
                -import "${STAGE_DIR}" -import "${MATERIAL_QML_DIR}"
                -o "${STAGE_DIR}/results.txt,txt"
                RESULT_VARIABLE result)
if(EXISTS "${STAGE_DIR}/results.txt")
    file(READ "${STAGE_DIR}/results.txt" output)
    message("${output}")
else()
    message(FATAL_ERROR "Game tracking test did not produce results: ${result}")
endif()
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Game tracking test failed: ${result}")
endif()
