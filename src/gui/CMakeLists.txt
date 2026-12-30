# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 gtty contributors
add_executable(gtty
  main.cpp
  settings.cpp
  waterfall.cpp
  xyscope.cpp
  main_window.cpp
  main_window_ui.cpp
  main_window_tx.cpp
  main_window_log.cpp
  main_window_sidebar.cpp
  main_window_rpc.cpp
  main_window_gridtracker.cpp
  main_window_upload.cpp
  log_dialog.cpp
  prefs_dialog.cpp
)
target_link_libraries(gtty PRIVATE gttycore PkgConfig::GTK4 PkgConfig::ADW)
# The About window's names: gtty_authors.h, which the gtty_version target writes from AUTHORS.
target_include_directories(gtty PRIVATE ${GTTY_GENERATED_DIR})
add_dependencies(gtty gtty_version)
# The callbook password goes to the system keyring where there is one to build against:
# the Secret Service (libsecret) on Linux, the Keychain on macOS. Without, it stays in
# the configuration file.
if(WIN32)
  # A window program (no console behind it; main.cpp finds the console again when it was
  # started from one), with its icon and manifest compiled in.
  set_target_properties(gtty PROPERTIES WIN32_EXECUTABLE TRUE)
  target_sources(gtty PRIVATE ${CMAKE_SOURCE_DIR}/packaging/windows/gtty.rc)
  set_source_files_properties(${CMAKE_SOURCE_DIR}/packaging/windows/gtty.rc PROPERTIES
    COMPILE_FLAGS "-I${CMAKE_SOURCE_DIR}/packaging/windows"
    OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/packaging/windows/gtty.ico;${CMAKE_SOURCE_DIR}/packaging/windows/gtty.exe.manifest")
endif()
# The keyring: the Credential Manager on Windows (always there), else secret_store.cpp
# with whichever of its backends the build finds.
if(GTTY_KEYRING AND WIN32)
  target_sources(gtty PRIVATE secret_store_win.cpp)
else()
  target_sources(gtty PRIVATE secret_store.cpp)
endif()
if(GTTY_KEYRING AND WIN32)
elseif(GTTY_KEYRING AND APPLE)
  target_compile_definitions(gtty PRIVATE GTTY_HAVE_KEYCHAIN=1)
  target_link_libraries(gtty PRIVATE "-framework Security" "-framework CoreFoundation")
elseif(GTTY_KEYRING)
  pkg_check_modules(LIBSECRET IMPORTED_TARGET libsecret-1)
  if(LIBSECRET_FOUND)
    target_compile_definitions(gtty PRIVATE GTTY_HAVE_LIBSECRET=1)
    target_link_libraries(gtty PRIVATE PkgConfig::LIBSECRET)
  else()
    message(STATUS "libsecret not found; the callbook password will be kept in the configuration file (libsecret-1-dev).")
  endif()
endif()
install(TARGETS gtty RUNTIME DESTINATION bin)
if(WIN32)
  return()   # the rest is for the Linux desktop: packaging/build-winzip.sh makes the Windows folder
endif()
install(FILES ${CMAKE_SOURCE_DIR}/data/io.github.gtty.desktop DESTINATION share/applications)
install(FILES ${CMAKE_SOURCE_DIR}/data/io.github.gtty.svg DESTINATION share/icons/hicolor/scalable/apps)
# PNG rendering of the SVG: AppImage .DirIcon must be a PNG, and some launchers want a bitmap.
install(FILES ${CMAKE_SOURCE_DIR}/data/io.github.gtty.png DESTINATION share/icons/hicolor/256x256/apps)
install(FILES ${GTTY_GENERATED_DIR}/io.github.gtty.metainfo.xml DESTINATION share/metainfo)
