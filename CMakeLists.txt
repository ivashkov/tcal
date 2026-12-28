cmake_minimum_required(VERSION 3.20)
project(tcal VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(CORE REQUIRED IMPORTED_TARGET sqlite3 cairo libsoup-3.0 glib-2.0)
pkg_check_modules(UI REQUIRED IMPORTED_TARGET gtk4 shumate-1.0)
find_package(Threads REQUIRED)

add_compile_options(-Wall -Wextra -Wno-missing-field-initializers)

add_library(tcal_core STATIC src/fit.cpp src/db.cpp src/thumbnail.cpp src/importer.cpp)
target_include_directories(tcal_core PUBLIC src)
target_link_libraries(tcal_core PUBLIC PkgConfig::CORE)

add_executable(tcal src/main.cpp src/window.cpp src/list_view.cpp src/calendar_view.cpp
                    src/detail_view.cpp)
target_link_libraries(tcal PRIVATE tcal_core PkgConfig::UI Threads::Threads)

enable_testing()
add_executable(test_core tests/test_core.cpp)
target_link_libraries(test_core PRIVATE tcal_core)
add_test(NAME core COMMAND test_core)

add_executable(make_samples tests/make_samples.cpp)
target_link_libraries(make_samples PRIVATE tcal_core)

include(GNUInstallDirs)
install(TARGETS tcal)
install(FILES data/tcal.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
# Generated at install time so Exec points into the prefix actually used (--prefix).
install(CODE "
  set(TCAL_EXEC \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/tcal\")
  configure_file(\"${CMAKE_CURRENT_SOURCE_DIR}/data/tcal.desktop.in\"
                 \"${CMAKE_CURRENT_BINARY_DIR}/tcal.desktop\" @ONLY)
  file(INSTALL \"${CMAKE_CURRENT_BINARY_DIR}/tcal.desktop\"
       DESTINATION \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/applications\")
")
