# One executable per subject, each registered with CTest. Named for what it
# covers, so a failure names the thing that broke before anyone opens a file.
#
# Test names inside these binaries are named for the CASE, not the function --
# `a region touching the image edge keeps its subsets inside`, not
# `buildPoiGrid returns cells`. A design doc reads as satisfied; a named red
# test does not.

# ⚑ Temporary files go beside the build, not to /tmp. A test that is stopped
# midway (a timeout, a mutation run) cannot remove its own, and where /tmp is
# kept in memory, as on many Linux systems, they pile up there.
# Several tests run at once. Each taking every processor, and waiting for its threads at full speed, made one of 12 seconds
# need more than 300 on a busy computer.
# ⚑ Never more than there are cores: Eigen's threads wait for each other without letting go of theirs, and on
# a Mac with three cores calibrating two cameras took nine minutes with eight.
cmake_host_system_information(RESULT surview_threads QUERY NUMBER_OF_LOGICAL_CORES)
if(surview_threads GREATER 8 OR surview_threads LESS 1)
    set(surview_threads 8)
endif()
set(SURVIEW_TEST_THREADS "OMP_NUM_THREADS=${surview_threads};OMP_WAIT_POLICY=passive;LP_NUM_THREADS=${surview_threads}")
set(SURVIEW_TEST_TMP ${CMAKE_CURRENT_BINARY_DIR}/tmp)
file(MAKE_DIRECTORY ${SURVIEW_TEST_TMP})

# Unit tests: no widgets, no display, no engine images. Fast enough that there
# is never a reason to skip them.
set(SURVIEW_UNIT_TESTS
    test_roi
    test_coordinate_frame
    test_poi_grid
    test_image_record
    test_image_pairing
    test_image_decode
    test_field_layout
    test_next_step
    test_field_mesh
    test_field_export
    test_field_csv
    test_frame_time
    test_landmark
    test_measurement_goal
    test_frame_force
    test_roi_engine_boundary
    test_roi_detect
    test_solver_choices
    test_chunking
    test_sequence
    test_reference_update
    test_recovery
    test_retry_reach
    test_series
    test_sequence_runner
    test_strain_fit
    test_spatial_resolution
    test_clipping
    test_cautions
    test_defaults
    test_view_fit
    test_displacement_arrows
    test_grid_margin
    test_strain_measure
    test_uncertainty_measure
    test_changed_light
    test_changed_pattern
    test_crack_search
    test_match_error
    test_strain_error
    test_point_readout
    test_pixel_readout
    test_examples
    test_known_answer
    test_subset_overlay
    test_measured_accuracy
    test_project
    test_speckle_quality
    test_stopped_run
    test_run_refusals
    test_cross_validation
    test_masked_subsets
    test_carried_cuts
    test_separate_sessions
    test_code_markers
    test_marks
    test_mark_against_map
    test_volume_cracks
    test_mark_strain
    test_stereo_marks
    test_relief
    test_photo_look
    test_calibration_board
    test_image_pairs
    test_stereo_calibration
    test_calibration_file
    test_stereo_surface
    test_view_network
    test_board_still
    test_one_camera
    test_one_camera_round
    test_one_camera_cracks
    test_side_overlap
    test_carried_camera
    test_volume
    test_volume_series
    test_scanner_drift
    test_changed_material
    test_scan_files
    test_radiograph_file
    test_shadow
    test_radiograph_strain
    test_radiograph_series
    test_volume_blocks
    test_graphics_card
    test_volume_material
    test_stereo_match
    test_stereo_measure
    test_cameras_moved
    test_cameras_turned
    test_visits
    test_two_cameras
    test_surface_shape
)

foreach(test_name ${SURVIEW_UNIT_TESTS})
    add_executable(${test_name} ${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE surview_core Qt6::Test)
    add_test(NAME ${test_name} COMMAND ${test_name})
    # Fixtures are found by an absolute path compiled in, so a test binary runs
    # correctly from any working directory -- including ctest's.
    target_compile_definitions(${test_name} PRIVATE
        SURVIEW_TEST_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
        # The accuracy cases measure the example data that SHIPS, against the
        # answer that ships beside it. Pointed at the source tree rather than a
        # copy, so the thing under test is the thing a user gets.
        SURVIEW_EXAMPLES="${CMAKE_SOURCE_DIR}/examples"
        # The engine's own published photographs and answers.
        SURVIEW_ENGINE_SOURCE="${SURVIEW_OPENCORR_DIR}")
    # Unit tests must not need a display; offscreen makes that a fact rather
    # than a hope, and makes them run identically on a headless machine.
    set_tests_properties(${test_name} PROPERTIES
        ENVIRONMENT "TMPDIR=${SURVIEW_TEST_TMP};${SURVIEW_TEST_THREADS};QT_QPA_PLATFORM=offscreen")
endforeach()

# One at a time, whatever ctest -j says: they hold many photographs, and nine beside each other
# once took a whole computer's memory (2026-12-27).
set_tests_properties(test_one_camera test_one_camera_round test_one_camera_cracks test_stereo_match test_stereo_measure test_cameras_moved test_two_cameras test_stereo_marks
    test_stereo_calibration PROPERTIES RESOURCE_LOCK many_photographs)

# The calibration window has no OpenGL in it, so it runs offscreen with the unit
# tests rather than with the walkthrough.
add_executable(test_calibration_window test_calibration_window.cpp)
target_link_libraries(test_calibration_window PRIVATE surview_gui Qt6::Test)
target_compile_definitions(test_calibration_window PRIVATE
    SURVIEW_TEST_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
add_test(NAME test_calibration_window COMMAND test_calibration_window)
add_executable(test_color_maps test_color_maps.cpp)
target_link_libraries(test_color_maps PRIVATE surview_gui Qt6::Test)
target_compile_definitions(test_color_maps PRIVATE SURVIEW_SOURCES="${CMAKE_SOURCE_DIR}/src")
add_test(NAME test_color_maps COMMAND test_color_maps)
add_executable(test_figure test_figure.cpp)
target_link_libraries(test_figure PRIVATE surview_gui Qt6::Test)
add_test(NAME test_figure COMMAND test_figure)
add_executable(test_graphics_check test_graphics_check.cpp)
target_link_libraries(test_graphics_check PRIVATE surview_gui Qt6::Test)
add_test(NAME test_graphics_check COMMAND test_graphics_check)
add_executable(test_marks_window test_marks_window.cpp)
target_link_libraries(test_marks_window PRIVATE surview_gui Qt6::Test)
add_test(NAME test_marks_window COMMAND test_marks_window)
add_executable(test_volume_window test_volume_window.cpp)
target_link_libraries(test_volume_window PRIVATE surview_gui Qt6::Test)
target_compile_definitions(test_volume_window PRIVATE
    SURVIEW_TEST_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
add_test(NAME test_volume_window COMMAND test_volume_window)
add_executable(test_radiograph_window test_radiograph_window.cpp)
target_link_libraries(test_radiograph_window PRIVATE surview_gui Qt6::Test)
add_test(NAME test_radiograph_window COMMAND test_radiograph_window)
set_tests_properties(test_color_maps test_figure test_calibration_window test_radiograph_window test_volume_window test_marks_window test_graphics_check PROPERTIES
    ENVIRONMENT "TMPDIR=${SURVIEW_TEST_TMP};${SURVIEW_TEST_THREADS};QT_QPA_PLATFORM=offscreen")

# The library a graphics card is reached through, for the tests that ask for one; they run on Mesa's
# software driver and are skipped without it. ../OpenCorr/tools/fetch-wgpu-native.sh fetches it.
find_library(SURVIEW_WGPU_NATIVE wgpu_native HINTS ${SURVIEW_OPENCORR_DIR}/build/wgpu-native/lib)
if(SURVIEW_WGPU_NATIVE)
    set_property(TEST test_graphics_card test_volume_window APPEND PROPERTY
        ENVIRONMENT "OPENCORR_WGPU_NATIVE=${SURVIEW_WGPU_NATIVE}")
endif()

vtk_module_autoinit(
    TARGETS ${SURVIEW_UNIT_TESTS} test_color_maps test_figure test_calibration_window test_radiograph_window test_volume_window test_marks_window
    MODULES ${VTK_LIBRARIES}
)

# Walkthrough tests: the real MainWindow, driven the way a user drives it.
# These are the analogue of an end-to-end suite -- they answer "can this be done
# from what is on screen", which no unit test can.
add_executable(test_workspace_walkthrough test_workspace_walkthrough.cpp)
target_link_libraries(test_workspace_walkthrough PRIVATE surview_gui Qt6::Test)
target_compile_definitions(test_workspace_walkthrough PRIVATE
    SURVIEW_EXAMPLES="${CMAKE_SOURCE_DIR}/examples"
    SURVIEW_TEST_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
# The same, with two cameras. Apart, so the two run side by side.
add_executable(test_two_camera_window test_two_camera_window.cpp)
target_link_libraries(test_two_camera_window PRIVATE surview_gui Qt6::Test)
target_compile_definitions(test_two_camera_window PRIVATE
    SURVIEW_TEST_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")

add_executable(test_visit_window test_visit_window.cpp)
target_link_libraries(test_visit_window PRIVATE surview_gui Qt6::Test)
target_compile_definitions(test_visit_window PRIVATE
    SURVIEW_TEST_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
# And with one, carried around.
add_executable(test_carried_window test_carried_window.cpp)
target_link_libraries(test_carried_window PRIVATE surview_gui Qt6::Test)
target_compile_definitions(test_carried_window PRIVATE
    SURVIEW_TEST_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
add_executable(test_window_state test_window_state.cpp)
target_link_libraries(test_window_state PRIVATE surview_gui Qt6::Test)
target_compile_definitions(test_window_state PRIVATE
    SURVIEW_TEST_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
set(SURVIEW_WINDOW_TESTS test_workspace_walkthrough test_two_camera_window test_carried_window test_window_state test_visit_window)

# ⚑ HEADLESS BY CONSTRUCTION, not by how the suite is invoked.
#
# This test calls show() on a real main window. Registered plainly, it inherits
# whatever DISPLAY the developer happens to have, and running `ctest` throws
# windows onto their desktop mid-session -- which is exactly what happened the
# first time this suite was run. Wrapping the command means the test carries its
# own private display with it, so `ctest`, a hook, and CI all behave the same.
#
# It cannot simply run offscreen: QT_QPA_PLATFORM=offscreen crashes the VTK
# OpenGL widget outright, and even if it did not, mapping a click to an image
# pixel goes through the renderer's real projection -- the thing these tests
# exist to check. A software-rendered X server is the lightest environment that
# still exercises it honestly.
option(SURVIEW_TESTS_HEADLESS
       "Run the walkthrough tests on a private X server instead of your desktop" ON)

find_program(SURVIEW_XVFB_RUN xvfb-run)

if(SURVIEW_TESTS_HEADLESS AND SURVIEW_XVFB_RUN)
    # -a picks a free display number, so parallel runs cannot collide. The
    # screen is given explicitly because xvfb-run's default is 8-bit, which is
    # not enough for the GL context.
    foreach(name IN LISTS SURVIEW_WINDOW_TESTS)
        add_test(NAME ${name}
                 COMMAND ${SURVIEW_XVFB_RUN} -a -s "-screen 0 1600x1000x24"
                         $<TARGET_FILE:${name}>)
    endforeach()
else()
    if(SURVIEW_TESTS_HEADLESS)
        message(WARNING
            "xvfb-run not found: the walkthrough tests will open windows on the "
            "current display. Install xvfb to keep `ctest` headless.")
    endif()
    foreach(name IN LISTS SURVIEW_WINDOW_TESTS)
        add_test(NAME ${name} COMMAND ${name})
    endforeach()
endif()

# Software GL, so the result does not depend on the machine's graphics driver.
# WAYLAND_DISPLAY is cleared so Qt uses the X server provided above rather than
# reaching past it to a compositor.
# The label is what the Windows and macOS builds leave out by (.github/workflows/desktop.yml).
set_tests_properties(${SURVIEW_WINDOW_TESTS} PROPERTIES
    LABELS needs_x11
    ENVIRONMENT "TMPDIR=${SURVIEW_TEST_TMP};${SURVIEW_TEST_THREADS};LIBGL_ALWAYS_SOFTWARE=1;QT_QPA_PLATFORM=xcb;WAYLAND_DISPLAY=")

set_tests_properties(test_two_camera_window test_carried_window PROPERTIES RESOURCE_LOCK many_photographs)

vtk_module_autoinit(
    TARGETS ${SURVIEW_WINDOW_TESTS}
    MODULES ${VTK_LIBRARIES}
)


# Not a test: tools/measure/, which measures a sequence headlessly and writes
# every point as a table, so a field can be checked outside the window.
add_executable(surview_measure ${CMAKE_SOURCE_DIR}/tools/measure/surview_measure.cpp)
target_link_libraries(surview_measure PRIVATE surview_core)
add_executable(surview_measure_volume ${CMAKE_SOURCE_DIR}/tools/measure/surview_measure_volume.cpp)
target_link_libraries(surview_measure_volume PRIVATE surview_core)
add_executable(surview_creep ${CMAKE_SOURCE_DIR}/tools/measure/surview_creep.cpp)
target_link_libraries(surview_creep PRIVATE surview_core ${OpenCV_LIBS})
add_executable(surview_creep_two ${CMAKE_SOURCE_DIR}/tools/measure/surview_creep_two.cpp)
target_link_libraries(surview_creep_two PRIVATE surview_core ${OpenCV_LIBS})
add_executable(surview_creep_scan ${CMAKE_SOURCE_DIR}/tools/measure/surview_creep_scan.cpp)
target_link_libraries(surview_creep_scan PRIVATE surview_core ${OpenCV_LIBS})
add_executable(surview_radiograph_materials ${CMAKE_SOURCE_DIR}/tools/measure/surview_radiograph_materials.cpp)
target_link_libraries(surview_radiograph_materials PRIVATE surview_core ${OpenCV_LIBS})

# A computer without a screen may ask which version it has: a package's check does.
# ⚑ Without XDG_RUNTIME_DIR too: through it Qt finds the screen of whoever runs this. Checked: it fails with Qt asked first.
if(UNIX AND NOT APPLE)
    add_test(NAME the_version_is_told_without_a_screen
             COMMAND ${CMAKE_COMMAND} -E env --unset=DISPLAY --unset=WAYLAND_DISPLAY --unset=QT_QPA_PLATFORM --unset=XDG_RUNTIME_DIR
                     $<TARGET_FILE:SurView> --version)
    set_tests_properties(the_version_is_told_without_a_screen PROPERTIES
        PASS_REGULAR_EXPRESSION "SurView DIC ${PROJECT_VERSION}")
endif()

# The Mac package's check of licenses, which needs no Mac to be tested.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
    add_test(NAME a_library_under_the_gpl_is_refused
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/test_library_notices.py)
endif()
