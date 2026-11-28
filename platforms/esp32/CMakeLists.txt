cmake_minimum_required(VERSION 3.20)

# This is an ESP-IDF project, intentionally separate from the host/Web CMake
# entry point at the repository root.
get_filename_component(MOTO_REPOSITORY_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(MOTO_LVGL_COMPONENT_DIR "${MOTO_REPOSITORY_ROOT}/third_party/lvgl")
set(MOTO_LV_CONF_PATH "${MOTO_REPOSITORY_ROOT}/config/lv_conf.h")

# esp_lvgl_adapter 0.6.4 cannot discover the version of an override_path LVGL
# component during ESP-IDF's early requirements pass.  The component supports
# LVGL_VERSION as its explicit, inherited override; keep it pinned to the same
# checkout declared in main/idf_component.yml.
set(ENV{LVGL_VERSION} "9.5.0")

if(NOT EXISTS "${MOTO_LVGL_COMPONENT_DIR}/CMakeLists.txt")
    message(FATAL_ERROR
        "LVGL submodule is missing. Run: git submodule update --init --recursive")
endif()

if(NOT EXISTS "${MOTO_LV_CONF_PATH}")
    message(FATAL_ERROR "Shared LVGL configuration not found: ${MOTO_LV_CONF_PATH}")
endif()

if(NOT DEFINED ENV{IDF_PATH} OR
   NOT EXISTS "$ENV{IDF_PATH}/tools/cmake/project.cmake")
    message(FATAL_ERROR
        "ESP-IDF is not exported. Source ESP-IDF's export.sh before configuring.")
endif()

# main/idf_component.yml overrides lvgl/lvgl to this exact checkout. Keeping
# the source selection in the Component Manager prevents the Waveshare BSP
# from resolving a second LVGL component while Web and firmware still share
# one lv_conf.h.
add_compile_definitions(LV_CONF_PATH="${MOTO_LV_CONF_PATH}")

if(NOT DEFINED IDF_TARGET)
    set(IDF_TARGET "esp32s3" CACHE STRING "ESP-IDF chip target")
endif()

set(PROJECT_VER "0.2.1")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# The Component Manager resolves relative overrides in idf_component.yml, but
# its lock-file reader has no manifest context to resolve a relative local
# source. Give it a build-local copy and keep the committed lock portable.
set(moto_source_lock "${CMAKE_CURRENT_LIST_DIR}/dependencies.lock")
set(moto_build_lock "${CMAKE_BINARY_DIR}/motogps-dependencies.lock")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${moto_source_lock}")
file(READ "${moto_source_lock}" moto_lock_contents)
string(REPLACE "\r\n" "\n" moto_lock_contents "${moto_lock_contents}")
set(moto_portable_lvgl_path "      path: ../../third_party/lvgl\n")
string(FIND "${moto_lock_contents}" "${moto_portable_lvgl_path}" moto_lvgl_path_index)
if(moto_lvgl_path_index EQUAL -1)
    message(FATAL_ERROR "dependencies.lock must use ../../third_party/lvgl for its LVGL source.")
endif()
string(REPLACE "'" "''" moto_lvgl_yaml_path "${MOTO_LVGL_COMPONENT_DIR}")
string(REPLACE "${moto_portable_lvgl_path}" "      path: '${moto_lvgl_yaml_path}'\n"
       moto_lock_contents "${moto_lock_contents}")
file(CONFIGURE OUTPUT "${moto_build_lock}" CONTENT "${moto_lock_contents}" @ONLY)
idf_build_set_property(DEPENDENCIES_LOCK "${moto_build_lock}")

project(moto_gps_esp32)
