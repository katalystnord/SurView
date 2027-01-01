cmake_minimum_required(VERSION 3.21)
project(SurView VERSION 0.10.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets OpenGLWidgets Test)

# Some distro VTK builds (e.g. Ubuntu's VTK 9.5) are compiled against system
# libraries and re-export them through their imported targets, but leave it to
# the consuming project to locate them. Find them up front so VTK's config
# succeeds.
find_package(MPI QUIET)

# VTK::jsoncpp's link interface names JsonCpp::JsonCpp, which nothing defines
# unless the consumer asks for it. The gap only shows once another subdirectory
# is added to the build (the engine, below): CMake validates imported link
# interfaces at generate time, so the error surfaces after "Configuring done"
# and blames the find_package(VTK) line where the target was defined.
find_package(jsoncpp QUIET)

find_package(VTK REQUIRED COMPONENTS
    CommonCore
    CommonDataModel
    RenderingCore
    RenderingOpenGL2      # OpenGL backend + object-factory overrides (rendering)
    InteractionStyle      # vtkInteractorStyleImage (2D pan/zoom in the viewport)
    FiltersCore           # vtkPolyDataNormals (light on a measured surface)
    ImagingCore           # vtkImageMapToColors (field scalars -> displayed colour)
    RenderingAnnotation   # vtkScalarBarActor (the field's colour scale)
    zlib                  # packed NIfTI and NRRD volumes, through the zlib VTK carries
    IOImage               # vtkImageReader2Factory (TIFF/PNG/JPEG speckle images)
    hdf5                  # the .emd volumes tomviz saves, through the HDF5 VTK carries
    IOXML                 # vtkXMLUnstructuredGridWriter (.vtu field export)
    GUISupportQt          # QVTKOpenGLNativeWidget (VTK inside a Qt widget)
    # Charting for the plot panel. VTK's own, not Qt Charts: Qt Charts is
    # GPL-3.0-only and using it would force SurView's own licence to GPL, which
    # the build constraint in CLAUDE.md rules out. vtkChartXY is BSD-3-Clause
    # and imposes nothing.
    ChartsCore            # vtkChartXY, vtkPlotLine, vtkPlotPoints
    ViewsContext2D        # vtkContextView (a chart inside a render window)
    RenderingContextOpenGL2  # the 2D context's OpenGL backend
)

# Coverage instrumentation. Off by default and built into a separate directory
# by tools/coverage.sh, because --coverage changes the object code: measuring
# coverage and producing the binaries anyone runs are different jobs, and doing
# both from one build directory means never being sure which you have.
option(SURVIEW_COVERAGE "Build with gcov instrumentation (see tools/coverage.sh)" OFF)
if(SURVIEW_COVERAGE)
    # -O0 so line and branch counts correspond to the source as written; an
    # optimised build merges and elides lines, and the report then describes
    # something the reader cannot point at.
    add_compile_options(--coverage -O0 -g)
    add_link_options(--coverage)
endif()

# ⚑ ADDRESS AND UNDEFINED-BEHAVIOUR SANITIZERS, for the class no assertion can
# reach. A read or write one element past the end of a vector returns whatever
# sits there and changes nothing downstream: no test can see it, and the
# mutation sweep of 2026-09-10/11 reported dozens of exactly that shape as
# survivors with a note beside each saying no case was coming. This is what
# closes them, by catching the access itself rather than its consequences.
#
# ⚑ LEAK DETECTION IS OFF, deliberately, and that is a scoping decision rather
# than a convenience. Qt and VTK hold singletons and caches alive to exit by
# design, so LeakSanitizer in this application reports their housekeeping at a
# volume that buries anything of ours. The target class here is memory ERRORS -
# out-of-bounds, use-after-free, undefined arithmetic - which ASan and UBSan
# report exactly. Leaks in our own code are a separate job needing a
# suppression file for the toolkits, and are not what the survivors are made of.
# (The engine fork has no Qt or VTK, so its own sanitizer run keeps leaks ON and
# found one immediately.)
#
# Off by default and built into its own directory, for the same reason coverage
# is: the instrumentation changes the object code.
option(SURVIEW_SANITIZE "Build with address and undefined-behaviour sanitizers (see tools/sanitize.sh)" OFF)
if(SURVIEW_SANITIZE)
    # -fno-sanitize-recover is what makes this a test rather than a log: without
    # it UBSan prints a diagnostic, carries on, and the suite stays green while
    # telling the truth where nobody reads it.
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all
                        -fno-omit-frame-pointer -g -O1)
    add_link_options(-fsanitize=address,undefined)
    add_compile_definitions(SURVIEW_MEMORY_CHECKED)
endif()

# Optimized unless asked otherwise. CMake's own default is no optimization at
# all, and the solver runs about seventy times slower that way (measured
# 2026-12-23), so anyone who built from source without naming a build type got a
# demo of the tool, and the suite spent its time there. It is also what the
# AppImage ships, so it is what the tests should be testing. Instrumented builds
# set their own level above. For a debugger: -DCMAKE_BUILD_TYPE=Debug.
get_property(surview_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT surview_multi_config AND NOT CMAKE_BUILD_TYPE
   AND NOT SURVIEW_COVERAGE AND NOT SURVIEW_SANITIZE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Which OpenCorr engine commit this build is verified against. Advisory: it
# reports drift and continues. Full three-way check: tools/check-engine.sh
include(cmake/OpenCorrPin.cmake)

# The engine is built from the pinned checkout rather than a system package:
# there is no released OpenCorr to depend on, and building it here is what makes
# the recorded SHA mean something about this binary.
if(NOT IS_DIRECTORY "${SURVIEW_OPENCORR_DIR}/src")
    message(FATAL_ERROR
        "OpenCorr sources not found at ${SURVIEW_OPENCORR_DIR}.\n"
        "SurView builds the engine from a checkout of katalystnord/OpenCorr; "
        "clone it beside this repo or pass -DSURVIEW_OPENCORR_DIR=<path>.")
endif()
add_subdirectory("${SURVIEW_OPENCORR_DIR}" opencorr EXCLUDE_FROM_ALL)

add_subdirectory(src)

# Tests are part of the build by default, not an opt-in extra. A suite that has
# to be asked for is a suite that stops being run. `tools/run-tests.sh` is the
# single entry point; it drives this and the engine's own suite together.
option(SURVIEW_BUILD_TESTS "Build SurView's test suite" ON)
if(SURVIEW_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
