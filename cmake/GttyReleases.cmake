# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 gtty contributors
# The <release> entries of the AppStream metainfo, from git, so that a release needs no
# text written by hand: tag the commit and the entry describes it.
#
#   gtty_release_notes(<source dir>)      after gtty_detect_version()
#
# sets GTTY_RELEASES_XML in the caller's scope:
#   * the version being built, described by the subjects of the commits since the tag
#     before it (merges and commits that change only tests, CI, documentation or
#     housekeeping left out; the newest 20). Between tags it is marked as a development
#     release.
#   * the ten tags before it, each with its date and a link to its release page. A tag
#     with a higher version than the build's own is left out: it is on a branch that
#     HEAD does not descend from, and would be a newer release listed under this one.
# Without git (a source tarball) there is the one entry, pointing at the release page.
function(gtty_release_notes source_dir)
  set(site "https://github.com/gjyoung1974/GTTY/releases")
  set(items "")
  set(older "")
  set(details "${site}")
  find_program(GTTY_GIT_EXECUTABLE git)
  if(GTTY_GIT_EXECUTABLE AND EXISTS "${source_dir}/.git" AND NOT GTTY_VERSION_OVERRIDE AND "$ENV{GTTY_VERSION_OVERRIDE}" STREQUAL "")
    set(git ${GTTY_GIT_EXECUTABLE} -c safe.directory=* -C "${source_dir}")
    # The tag this build is on, if it is on one, and the tag its changes are counted from.
    execute_process(COMMAND ${git} describe --tags --match "v[0-9]*" --exact-match HEAD
      OUTPUT_VARIABLE this_tag RESULT_VARIABLE rc OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(rc EQUAL 0)
      set(details "${site}/tag/${this_tag}")
      execute_process(COMMAND ${git} describe --tags --match "v[0-9]*" --abbrev=0 HEAD^
        OUTPUT_VARIABLE since RESULT_VARIABLE rc OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    else()
      set(this_tag "")
      execute_process(COMMAND ${git} describe --tags --match "v[0-9]*" --abbrev=0 HEAD
        OUTPUT_VARIABLE since RESULT_VARIABLE rc OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    endif()
    if(rc EQUAL 0 AND since)
      set(range "${since}..HEAD")
    else()
      set(range "HEAD")
    endif()
    # Subjects between two control characters, so that the text can be escaped for XML
    # as one string: a CMake list would come apart at every ';' and '[' in a subject.
    string(ASCII 1 open)
    string(ASCII 2 close)
    execute_process(COMMAND ${git} log --no-merges -n 20 --invert-grep -E
        "--grep=^(test|tests|ci|chore|docs|doc|build|style)(\\(.*\\))?:" "--format=%x01%s%x02" ${range}
      OUTPUT_VARIABLE items RESULT_VARIABLE rc OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(NOT rc EQUAL 0)
      set(items "")
    endif()
    string(REPLACE "&" "&amp;" items "${items}")
    string(REPLACE "<" "&lt;" items "${items}")
    string(REPLACE ">" "&gt;" items "${items}")
    # "feature: upload QSOs" reads better to a user as "upload QSOs".
    string(REGEX REPLACE "${open}[a-z]+(\\([^)]*\\))?!?: *" "${open}" items "${items}")
    string(REPLACE "${open}" "          <li>" items "${items}")
    string(REPLACE "${close}" "</li>" items "${items}")

    execute_process(COMMAND ${git} for-each-ref --sort=-v:refname
        "--format=    <release version=\"%(refname:lstrip=2)\" date=\"%(creatordate:short)\"><url type=\"details\">${site}/tag/%(refname:lstrip=2)</url></release>"
        "refs/tags/v[0-9]*"
      OUTPUT_VARIABLE all_tags RESULT_VARIABLE rc OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(NOT rc EQUAL 0)
      set(all_tags "")
    endif()
    # The ten newest that are not newer than this build. The build's own tag has the
    # entry above, with the description.
    string(REPLACE "\n" ";" all_tags "${all_tags}")
    set(older "")
    set(count 0)
    foreach(line IN LISTS all_tags)
      if(count EQUAL 10)
        break()
      endif()
      if(NOT line MATCHES "version=\"(v([0-9]+(\\.[0-9]+)*)[^\"]*)\"")
        continue()
      endif()
      if(CMAKE_MATCH_1 STREQUAL this_tag OR CMAKE_MATCH_2 VERSION_GREATER GTTY_VERSION_NUMERIC)
        continue()
      endif()
      string(APPEND older "${line}\n")
      math(EXPR count "${count} + 1")
    endforeach()
    string(REPLACE "version=\"v" "version=\"" older "${older}")
    string(STRIP "${older}" older)
  endif()

  if(GTTY_VERSION_PACKAGE MATCHES "\\+")
    set(type " type=\"development\"")
  else()
    set(type "")
  endif()
  set(xml "    <release version=\"${GTTY_VERSION_PACKAGE}\" date=\"${GTTY_VERSION_DATE}\"${type}>\n      <description>\n")
  if(items)
    string(APPEND xml "        <ul>\n${items}\n        </ul>\n")
  else()
    string(APPEND xml "        <p>The changes in this release are listed on its release page.</p>\n")
  endif()
  string(APPEND xml "      </description>\n      <url type=\"details\">${details}</url>\n    </release>")
  if(older)
    string(APPEND xml "\n    ${older}")
  endif()
  set(GTTY_RELEASES_XML "${xml}" PARENT_SCOPE)
endfunction()
