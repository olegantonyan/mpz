# GUI tests drive the real widgets. Separate target and ctest label: they need a
# display, a session bus and an audio sink, so the plain unit run neither builds
# nor executes them.
add_custom_target(build_gui_tests)

function(mpz_add_gui_test name)
  mpz_test_target(${name})
  target_compile_definitions(${name} PRIVATE
    AUDIO_FIXTURES_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/replaygain")
  add_dependencies(build_gui_tests ${name})
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES
    LABELS gui
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

mpz_add_gui_test(tst_mainwindow)
mpz_add_gui_test(tst_playlists)
mpz_add_gui_test(tst_playlisttracks)
mpz_add_gui_test(tst_library)
mpz_add_gui_test(tst_fileopen)

# The only way to exercise the hand-off in main.cpp is to run the real binary.
mpz_add_gui_test(tst_singleinstance)
add_dependencies(tst_singleinstance ${CMAKE_PROJECT_NAME})
target_compile_definitions(tst_singleinstance PRIVATE
  MPZ_BINARY="$<TARGET_FILE:${CMAKE_PROJECT_NAME}>")

mpz_add_gui_test(tst_shortcutseditor)
mpz_add_gui_test(tst_tageditor)
mpz_add_gui_test(tst_settingsdialog)
mpz_add_gui_test(tst_trackinfo)
mpz_add_gui_test(tst_playbackcontroller)
if(APPLE)
  # The Darwin QMediaPlayer backend needs the Cocoa event loop for playback notifications.
  set_tests_properties(tst_playbackcontroller PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=cocoa")
  if(NOT ENABLE_GAPLESS)
    set_tests_properties(tst_mainwindow PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=cocoa")
  endif()
endif()
if(ENABLE_GAPLESS)
  mpz_add_gui_test(tst_gaplesstrackend)
endif()
mpz_add_gui_test(tst_devicesmenu)
mpz_add_gui_test(tst_smalldialogs)
