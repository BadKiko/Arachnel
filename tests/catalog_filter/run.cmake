if(NOT SOURCE_DIR OR NOT STAGE_DIR OR NOT MATERIAL_QML_DIR OR NOT QML_RUNNER OR NOT SCALE_FACTOR)
    message(FATAL_ERROR "Missing catalog filter test paths or scale")
endif()

file(MAKE_DIRECTORY "${STAGE_DIR}/components" "${STAGE_DIR}/Arachnel/Core")
file(COPY "${SOURCE_DIR}/qml/components/" DESTINATION "${STAGE_DIR}/components"
     FILES_MATCHING PATTERN "*.qml")
configure_file("${SOURCE_DIR}/qml/theme/AppMotion.qml" "${STAGE_DIR}/components/AppMotion.qml" COPYONLY)
configure_file("${SOURCE_DIR}/tests/catalog_filter/Appearance.qml" "${STAGE_DIR}/components/Appearance.qml" COPYONLY)
configure_file("${SOURCE_DIR}/tests/catalog_filter/Core.qml" "${STAGE_DIR}/Arachnel/Core/Core.qml" COPYONLY)
configure_file("${SOURCE_DIR}/tests/catalog_filter/tst_catalog_filter.qml" "${STAGE_DIR}/tst_catalog_filter.qml" COPYONLY)
file(WRITE "${STAGE_DIR}/components/qmldir"
     "singleton AppMotion 1.0 AppMotion.qml\nsingleton Appearance 1.0 Appearance.qml\n")
file(WRITE "${STAGE_DIR}/Arachnel/Core/qmldir" "module Arachnel.Core\nsingleton Core 1.0 Core.qml\n")

if(WIN32 AND MATERIAL_BINARY_DIR)
    set(ENV{PATH} "${MATERIAL_BINARY_DIR};$ENV{PATH}")
endif()
set(ENV{QT_QPA_PLATFORM} "offscreen")
set(ENV{QT_SCALE_FACTOR} "${SCALE_FACTOR}")
execute_process(COMMAND "${QML_RUNNER}" -input "${STAGE_DIR}/tst_catalog_filter.qml"
                -import "${STAGE_DIR}" -import "${MATERIAL_QML_DIR}"
                -o "${STAGE_DIR}/results.txt,txt"
                RESULT_VARIABLE result)
if(EXISTS "${STAGE_DIR}/results.txt")
    file(READ "${STAGE_DIR}/results.txt" output)
    message("${output}")
endif()
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Catalog filter test failed: ${result}")
endif()
