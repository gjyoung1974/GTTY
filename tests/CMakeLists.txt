# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 gtty contributors
set(GTTY_CORE_TESTS test_baudot test_modem test_ml test_macros test_callsign test_wsjtx test_xmlrpc test_sockets test_cluster test_callbook test_cw test_cw_demod test_voter test_codec2 test_skimmer test_spots test_pskreporter test_fllog test_xlog test_line_breaks test_noise_floor test_rx_highlight test_trailing_noise test_sideband test_rig_width test_qsy_hold test_rx_during_tx test_audio_devices test_psk31 test_psk_modes test_olivia test_fldigi_rpc test_log test_transmitter test_dsp_io test_log_upload test_hf_channel test_cabrillo test_n1mm test_scoring test_scope_tube)
# The serial ports are tried on pseudo-terminals and on a made-up /dev, which Windows
# does not have: its serial code (src/core/rig/*_win.cpp) has no tests yet.
if(NOT WIN32)
  list(APPEND GTTY_CORE_TESTS test_ptt test_rig_decode_port test_serial_ports test_fsk_keyer test_tinyfsk_keyer test_winkeyer)
endif()
foreach(t ${GTTY_CORE_TESTS})
  add_executable(${t} ${t}.cpp)
  target_link_libraries(${t} PRIVATE gttycore)
  add_test(NAME ${t} COMMAND ${t})
endforeach()

# One device for receive and transmit (issue #91). Opens a real sound device, so it is opt-in:
# GTTY_TEST_AUDIO_DEVICE names the device, see the file.
add_executable(test_audio_same_device test_audio_same_device.cpp)
target_link_libraries(test_audio_same_device PRIVATE gttycore)
add_test(NAME test_audio_same_device COMMAND test_audio_same_device)
set_tests_properties(test_audio_same_device PROPERTIES SKIP_RETURN_CODE 77)

# Settings/profile storage lives in the GUI tree but needs only GLib.
pkg_check_modules(GLIB IMPORTED_TARGET glib-2.0)
if(GLIB_FOUND)
  add_executable(test_profiles test_profiles.cpp ${CMAKE_SOURCE_DIR}/src/gui/settings.cpp)
  target_include_directories(test_profiles PRIVATE ${CMAKE_SOURCE_DIR}/src/gui)
  target_link_libraries(test_profiles PRIVATE gttycore PkgConfig::GLIB)
  add_test(NAME test_profiles COMMAND test_profiles)
endif()

# The keyring behind the callbook password (src/gui/secret_store). It would write to the
# keyring of whoever runs the tests, so it is opt-in: GTTY_TEST_KEYRING=1, see the file.
pkg_check_modules(GIO IMPORTED_TARGET gio-2.0)
if(GIO_FOUND)
  if(GTTY_KEYRING AND WIN32)
    add_executable(test_secret_store test_secret_store.cpp ${CMAKE_SOURCE_DIR}/src/gui/secret_store_win.cpp)
  else()
    add_executable(test_secret_store test_secret_store.cpp ${CMAKE_SOURCE_DIR}/src/gui/secret_store.cpp)
  endif()
  target_include_directories(test_secret_store PRIVATE ${CMAKE_SOURCE_DIR}/src/gui)
  target_link_libraries(test_secret_store PRIVATE PkgConfig::GIO)
  if(GTTY_KEYRING AND WIN32)
  elseif(GTTY_KEYRING AND APPLE)
    target_compile_definitions(test_secret_store PRIVATE GTTY_HAVE_KEYCHAIN=1)
    target_link_libraries(test_secret_store PRIVATE "-framework Security" "-framework CoreFoundation")
  elseif(GTTY_KEYRING)
    pkg_check_modules(LIBSECRET IMPORTED_TARGET libsecret-1)
    if(LIBSECRET_FOUND)
      target_compile_definitions(test_secret_store PRIVATE GTTY_HAVE_LIBSECRET=1)
      target_link_libraries(test_secret_store PRIVATE PkgConfig::LIBSECRET)
    endif()
  endif()
  add_test(NAME test_secret_store COMMAND test_secret_store)
  set_tests_properties(test_secret_store PROPERTIES SKIP_RETURN_CODE 77)
endif()

# GTK text buffer behaviour of the receive panes. Needs a display: skipped without one.
pkg_check_modules(GTK4 IMPORTED_TARGET gtk4)
if(GTK4_FOUND)
  add_executable(test_text_append test_text_append.cpp)
  target_include_directories(test_text_append PRIVATE ${CMAKE_SOURCE_DIR}/src/gui)
  target_link_libraries(test_text_append PRIVATE gttycore PkgConfig::GTK4)
  add_test(NAME test_text_append COMMAND test_text_append)
  set_tests_properties(test_text_append PROPERTIES SKIP_RETURN_CODE 77)

  add_executable(test_xyscope test_xyscope.cpp ${CMAKE_SOURCE_DIR}/src/gui/xyscope.cpp)
  target_include_directories(test_xyscope PRIVATE ${CMAKE_SOURCE_DIR}/src/gui)
  target_link_libraries(test_xyscope PRIVATE gttycore PkgConfig::GTK4)
  add_test(NAME test_xyscope COMMAND test_xyscope)
  set_tests_properties(test_xyscope PROPERTIES SKIP_RETURN_CODE 77)
endif()

# gtty driven by Not1MM's own fldigi and rigctld clients (tests/integration).
# Starts a private gtty and a dummy radio, so it is opt-in under ctest:
#   GTTY_INTEGRATION=1 ctest --test-dir build -R not1mm
# and reports "skipped" otherwise, or when Not1MM or a display is missing.
find_package(Python3 COMPONENTS Interpreter)
# Everybody with a commit is in AUTHORS, which the About window shows. It runs in CI
# and reports "skipped" elsewhere; by hand: tools/check_authors.py --always
if(Python3_FOUND)
  add_test(NAME authors_current COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/check_authors.py)
  set_tests_properties(authors_current PROPERTIES SKIP_RETURN_CODE 77)
endif()
if(Python3_FOUND AND TARGET gtty AND NOT WIN32)   # they drive the Linux desktop's programs
  add_test(NAME not1mm_integration
           COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/integration/test_not1mm.py)
  set_tests_properties(not1mm_integration PROPERTIES
    SKIP_RETURN_CODE 77 TIMEOUT 400 LABELS integration
    ENVIRONMENT "GTTY_CTEST=1;GTTY_BIN=$<TARGET_FILE:gtty>")
  # gtty driven with TLF's sequence of fldigi calls.
  add_test(NAME tlf_integration
           COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/integration/test_tlf.py)
  set_tests_properties(tlf_integration PROPERTIES
    SKIP_RETURN_CODE 77 TIMEOUT 400 LABELS integration
    ENVIRONMENT "GTTY_CTEST=1;GTTY_BIN=$<TARGET_FILE:gtty>;GTTY_CLI=$<TARGET_FILE:gtty-cli>")
  # gtty polled with CQRLOG's fldigi remote calls, raw HTTP/1.0 and all.
  add_test(NAME cqrlog_integration
           COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/integration/test_cqrlog.py)
  set_tests_properties(cqrlog_integration PROPERTIES
    SKIP_RETURN_CODE 77 TIMEOUT 400 LABELS integration
    ENVIRONMENT "GTTY_CTEST=1;GTTY_BIN=$<TARGET_FILE:gtty>")
  # A logged QSO as QLog, KLog and WaveLogGate read it (WSJT-X UDP, fldigi's log.add_record).
  add_test(NAME log_forwarding
           COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/integration/test_log_forwarding.py)
  set_tests_properties(log_forwarding PROPERTIES
    SKIP_RETURN_CODE 77 TIMEOUT 400 LABELS integration
    ENVIRONMENT "GTTY_CTEST=1;GTTY_BIN=$<TARGET_FILE:gtty>")
  # A QSO logged in a contest: the N1MM Logger+ UDP packets, and the contest in the logbook.
  add_test(NAME contest
           COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/integration/test_contest.py)
  set_tests_properties(contest PROPERTIES
    SKIP_RETURN_CODE 77 TIMEOUT 400 LABELS integration
    ENVIRONMENT "GTTY_CTEST=1;GTTY_BIN=$<TARGET_FILE:gtty>")
  # QSOs logged in gtty as LoTW (a stand-in for tqsl), QRZ.com and Wavelog (an HTTP server) get them.
  add_test(NAME online_logs
           COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/integration/test_online_logs.py)
  set_tests_properties(online_logs PROPERTIES
    SKIP_RETURN_CODE 77 TIMEOUT 400 LABELS integration
    ENVIRONMENT "GTTY_CTEST=1;GTTY_BIN=$<TARGET_FILE:gtty>")
  # The skimmer's telnet spot feed as TLF, Not1MM and QLog read a DX cluster.
  add_test(NAME spot_feed
           COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/integration/test_spot_feed.py)
  set_tests_properties(spot_feed PROPERTIES
    SKIP_RETURN_CODE 77 TIMEOUT 400 LABELS integration
    ENVIRONMENT "GTTY_CTEST=1;GTTY_BIN=$<TARGET_FILE:gtty>;GTTY_CLI=$<TARGET_FILE:gtty-cli>")
  # The same pairing end to end: Not1MM's real window is driven with keystrokes.
  add_test(NAME not1mm_gui
           COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/integration/test_not1mm_gui.py)
  set_tests_properties(not1mm_gui PROPERTIES
    SKIP_RETURN_CODE 77 TIMEOUT 400 LABELS integration
    ENVIRONMENT "GTTY_CTEST=1;GTTY_BIN=$<TARGET_FILE:gtty>;GTTY_CLI=$<TARGET_FILE:gtty-cli>")
endif()

# The version every build reports is derived from git; see cmake/GttyVersion.cmake.
add_test(NAME version_detection
  COMMAND ${CMAKE_COMMAND} -DMOD=${CMAKE_SOURCE_DIR}/cmake/GttyVersion.cmake -P ${CMAKE_CURRENT_SOURCE_DIR}/version_detect_test.cmake)

# Decoder error rates on simulated HF channels: a measurement, not a ctest. See docs/development.md.
add_executable(bench_channel bench_channel.cpp)
target_link_libraries(bench_channel PRIVATE gttycore)

# A TinyFSK adapter on a pseudo-terminal for gtty to key (tinyfsk_sim.h, which the keyer's
# test uses too): a bench, not a ctest. See docs/development.md.
if(NOT WIN32)
  add_executable(tinyfsk_sim tinyfsk_sim.cpp)
  target_link_libraries(tinyfsk_sim PRIVATE Threads::Threads)
endif()

# Cross-compiled for Windows, the tests run under Wine (the toolchain file names it as
# the emulator), which finds the libraries' DLLs through WINEPATH.
if(WIN32 AND CMAKE_CROSSCOMPILING AND WIN_SYSROOT)
  get_property(gtty_tests DIRECTORY PROPERTY TESTS)
  foreach(t ${gtty_tests})
    set_property(TEST ${t} APPEND PROPERTY ENVIRONMENT "WINEPATH=${WIN_SYSROOT}/ucrt64/bin" "WINEDEBUG=-all")
  endforeach()
endif()
