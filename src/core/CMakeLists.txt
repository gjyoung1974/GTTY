# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 gtty contributors
add_library(gttycore STATIC
  baudot.cpp
  version.cpp
  dsp/resampler.cpp
  dsp/spectrum.cpp
  dsp/hf_channel.cpp
  modem/rtty_modulator.cpp
  modem/matched_filter_demod.cpp
  modem/decoder_bank.cpp
  modem/correlator_demod.cpp
  modem/ml_demod.cpp
  modem/codec2_demod.cpp
  modem/voter.cpp
  modem/skimmer.cpp
  modem/cw.cpp
  modem/cw_demod.cpp
  modem/cwsweep/morse.cpp
  modem/cwsweep/lm.cpp
  modem/cwsweep/stft.cpp
  modem/cwsweep/keyer.cpp
  modem/cwsweep/decoder.cpp
  modem/cwsweep/softdecoder.cpp
  modem/cwsweep/callsign.cpp
  modem/cwsweep/engine.cpp
  modem/varicode.cpp
  modem/psk_demod.cpp
  modem/psk_skimmer.cpp
  modem/psk_modulator.cpp
  modem/olivia.cpp
  modem/olivia_modulator.cpp
  modem/olivia_demod.cpp
  audio/audio_engine.cpp
  audio/wav_file.cpp
  rig/rig_control.cpp
  log/logbook.cpp
  log/adif.cpp
  log/callsign.cpp
  log/rx_highlight.cpp
  log/grid.cpp
  log/callbook.cpp
  log/log_upload.cpp
  log/contest.cpp
  log/cabrillo.cpp
  log/cty.cpp
  log/scoring.cpp
  net/wsjtx_udp.cpp
  net/xmlrpc_server.cpp
  net/contest_clicks.cpp
  net/fldigi_rpc.cpp
  net/cluster_client.cpp
  net/fllog_client.cpp
  net/xlog_client.cpp
  net/spot_server.cpp
  net/psk_reporter.cpp
  net/n1mm_udp.cpp
  macros.cpp
  transmitter.cpp
  receiver.cpp
)
# The serial port is the part written per system: termios on Linux and macOS, the Win32
# comm functions on Windows, where starting a program (TQSL) has a file of its own too.
if(WIN32)
  target_sources(gttycore PRIVATE
    rig/serial_win.cpp
    rig/fsk_keyer_win.cpp
    rig/tinyfsk_keyer_win.cpp
    rig/winkeyer_win.cpp
    rig/serial_ptt_win.cpp
    rig/rig_decode_port_win.cpp
    rig/serial_ports_win.cpp
    log/run_program_win.cpp)
  target_link_libraries(gttycore PUBLIC ws2_32 winmm)
else()
  target_sources(gttycore PRIVATE
    rig/fsk_keyer.cpp
    rig/tinyfsk_keyer.cpp
    rig/winkeyer.cpp
    rig/serial_ptt.cpp
    rig/rig_decode_port.cpp
    rig/serial_ports.cpp)
endif()
target_include_directories(gttycore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(gttycore PUBLIC
  PkgConfig::HAMLIB PkgConfig::PORTAUDIO PkgConfig::FFTW3F
  PkgConfig::SAMPLERATE PkgConfig::SNDFILE PkgConfig::SQLITE3
  Threads::Threads)
# The codec2 comparison decoder: the FSK modem that codec2 removed in 2.0.0, built from the
# copy in modem/horus_fsk (README.md there). Third-party C: its warnings are not ours.
add_library(gtty_horus_fsk OBJECT
  modem/horus_fsk/fsk.c
  modem/horus_fsk/kiss_fft.c
  modem/horus_fsk/kiss_fftr.c)
target_compile_definitions(gtty_horus_fsk PRIVATE GTTY_FSK_TONE_MAGNITUDES=1)
target_compile_options(gtty_horus_fsk PRIVATE -w)
set_target_properties(gtty_horus_fsk PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_sources(gttycore PRIVATE $<TARGET_OBJECTS:gtty_horus_fsk>)
target_compile_definitions(gttycore PRIVATE GTTY_HAVE_CODEC2=1)
if(ALSA_FOUND)
  target_link_libraries(gttycore PRIVATE PkgConfig::ALSA)
  target_compile_definitions(gttycore PRIVATE GTTY_HAVE_ALSA=1)
endif()
if(PULSE_FOUND)
  target_link_libraries(gttycore PRIVATE PkgConfig::PULSE)
  target_compile_definitions(gttycore PRIVATE GTTY_HAVE_PULSE=1)
endif()
if(CURL_FOUND)
  target_link_libraries(gttycore PUBLIC PkgConfig::CURL)
  target_compile_definitions(gttycore PRIVATE GTTY_HAVE_CURL=1)
endif()

# version.cpp includes the header the gtty_version target writes from git.
target_include_directories(gttycore PRIVATE ${GTTY_GENERATED_DIR})
add_dependencies(gttycore gtty_version)
