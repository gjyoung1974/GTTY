# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 gtty contributors
# cmake -DMOD=<cmake/GttyVersion.cmake> -P version_detect_test.cmake
# Checks how a "git describe" string becomes the three version forms. The describe string
# is fed in through GTTY_VERSION_OVERRIDE, so the test does not depend on the checkout.
include("${MOD}")
set(failures 0)
function(expect describe display numeric package)
  set(GTTY_VERSION_OVERRIDE "${describe}")
  gtty_detect_version("${CMAKE_CURRENT_LIST_DIR}/no-such-directory")
  if(NOT GTTY_VERSION STREQUAL display OR NOT GTTY_VERSION_NUMERIC STREQUAL numeric OR NOT GTTY_VERSION_PACKAGE STREQUAL package)
    message(SEND_ERROR "${describe}: got ${GTTY_VERSION} / ${GTTY_VERSION_NUMERIC} / ${GTTY_VERSION_PACKAGE}, "
                       "expected ${display} / ${numeric} / ${package}")
  endif()
endfunction()
expect("v0.2.8"                  "0.2.8"                  "0.2.8"  "0.2.8")
expect("0.2.8"                   "0.2.8"                  "0.2.8"  "0.2.8")
expect("v0.2.8-3-g1a2b3c4"       "0.2.8-3-g1a2b3c4"       "0.2.8"  "0.2.8+3.g1a2b3c4")
expect("v0.2.8-dirty"            "0.2.8-dirty"            "0.2.8"  "0.2.8+dirty")
expect("v0.2.8-3-g1a2b3c4-dirty" "0.2.8-3-g1a2b3c4-dirty" "0.2.8"  "0.2.8+3.g1a2b3c4.dirty")
expect("v10.20.30"               "10.20.30"               "10.20.30" "10.20.30")
expect("1a2b3c4"                 "1a2b3c4"                "0.0.0"  "0.0.0+g1a2b3c4")
expect("1a2b3c4-dirty"           "1a2b3c4-dirty"          "0.0.0"  "0.0.0+g1a2b3c4.dirty")
expect("2026.11-custom"          "2026.11-custom"         "0.0.0"  "2026.11-custom")

# A source archive, as a CI job without git gets it. In a job for a version tag the tag
# wins over the archive's description, which can be from before the tag existed.
set(archive "${CMAKE_CURRENT_BINARY_DIR}/version-detect-archive")
file(MAKE_DIRECTORY "${archive}")
file(WRITE "${archive}/.git_archival.txt" "describe: v0.6.3-5-gd9ca825\ncommit: d9ca825\ndate: 2026-12-26\n")
function(expect_archive ref_type ref_name package)
  unset(GTTY_VERSION_OVERRIDE)
  set(ENV{GTTY_VERSION_OVERRIDE} "")
  set(ENV{GITHUB_REF_TYPE} "${ref_type}")
  set(ENV{GITHUB_REF_NAME} "${ref_name}")
  gtty_detect_version("${archive}")
  if(NOT GTTY_VERSION_PACKAGE STREQUAL package)
    message(SEND_ERROR "archive, ${ref_type} ${ref_name}: got ${GTTY_VERSION_PACKAGE}, expected ${package}")
  endif()
endfunction()
expect_archive(""       ""        "0.6.3+5.gd9ca825")
expect_archive("branch" "main"    "0.6.3+5.gd9ca825")
expect_archive("tag"    "v0.6.4"  "0.6.4")
expect_archive("tag"    "nightly" "0.6.3+5.gd9ca825")
file(REMOVE_RECURSE "${archive}")
