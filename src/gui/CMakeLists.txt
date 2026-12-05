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
  prefs_dialog.cpp
  secret_store.cpp
)
target_link_libraries(gtty PRIVATE gttycore PkgConfig::GTK4 PkgConfig::ADW)
# The callbook password goes to the system keyring where there is one to build against:
# the Secret Service (libsecret) on Linux, the Keychain on macOS. Without, it stays in
# the configuration file.
if(GTTY_KEYRING AND APPLE)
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
install(FILES ${CMAKE_SOURCE_DIR}/data/io.github.gtty.desktop DESTINATION share/applications)
install(FILES ${CMAKE_SOURCE_DIR}/data/io.github.gtty.svg DESTINATION share/icons/hicolor/scalable/apps)
# PNG rendering of the SVG: AppImage .DirIcon must be a PNG, and some launchers want a bitmap.
install(FILES ${CMAKE_SOURCE_DIR}/data/io.github.gtty.png DESTINATION share/icons/hicolor/256x256/apps)
install(FILES ${GTTY_GENERATED_DIR}/io.github.gtty.metainfo.xml DESTINATION share/metainfo)
