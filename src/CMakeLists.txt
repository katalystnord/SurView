# SurView is built as two libraries plus a thin executable, rather than as one
# monolithic target, so the tests link the SAME code the application runs. A
# test that links a re-compiled copy, or a re-implementation, is testing
# something the user never gets.

# --- core: the measurement half, no widgets -------------------------------
add_library(surview_core STATIC
    core/CoordinateFrame.cpp
    core/CoordinateFrame.h
    core/Correlation.cpp
    core/Correlation.h
    core/DicChallenge.cpp
    core/DicChallenge.h
    core/Examples.cpp
    core/Examples.h
    core/CaptureTime.cpp
    core/CaptureTime.h
    core/FrameTime.cpp
    core/FrameForce.cpp
    core/FrameForce.h
    core/ImagePairs.cpp
    core/ImagePairs.h
    core/StereoCalibration.cpp
    core/StereoMatch.cpp
    core/StereoMatch.h
    core/StereoRunner.cpp
    core/StereoRunner.h
    core/SpaceResult.cpp
    core/SpaceResult.h
    core/CarriedCamera.cpp
    core/CarriedCamera.h
    core/BoardStill.cpp
    core/BoardStill.h
    core/SideOverlap.cpp
    core/SideOverlap.h
    core/OneCamera.cpp
    core/OneCamera.h
    core/PatternSearch.cpp
    core/PatternSearch.h
    core/CamerasMoved.cpp
    core/Visits.cpp
    core/StereoSurface.cpp
    core/ViewNetwork.cpp
    core/ViewNetwork.h
    core/TwoCameras.cpp
    core/TwoCameras.h
    core/CamerasMoved.h
    core/Visits.h
    core/PhotoCamera.h
    core/StereoSurface.h
    core/StereoCalibration.h
    core/CalibrationFile.cpp
    core/CalibrationFile.h
    core/CalibrationBoard.cpp
    core/CalibrationBoard.h
    core/TestRecord.cpp
    core/TestRecord.h
    core/Landmark.cpp
    core/MarkerScale.cpp
    core/MeasurementGoal.cpp
    core/MarkerScale.h
    core/Marks.cpp
    core/StereoMarks.cpp
    core/MarkAgainstMap.cpp
    core/VolumeCracks.cpp
    core/MarkStrain.cpp
    core/Marks.h
    core/Landmark.h
    core/FrameTime.h
    core/FieldExport.cpp
    core/FieldExport.h
    core/FieldLayout.cpp
    core/FieldLayout.h
    core/FieldMesh.cpp
    core/FieldMesh.h
    core/ImageDecode.cpp
    core/ImageDecode.h
    core/ImagePairing.cpp
    core/ImagePairing.h
    core/ImageRecord.cpp
    core/ImageRecord.h
    core/KnownAnswer.cpp
    core/KnownAnswer.h
    core/PoiGrid.cpp
    core/PoiGrid.h
    core/Project.cpp
    core/Project.h
    core/PixelReadout.cpp
    core/PixelReadout.h
    core/PointReadout.cpp
    core/PointReadout.h
    core/SequenceRunner.cpp
    core/SequenceRunner.h
    core/NextStep.cpp
    core/NextStep.h
    core/Sequence.cpp
    core/Sequence.h
    core/ReferenceUpdate.cpp
    core/ReferenceUpdate.h
    core/RetryReach.cpp
    core/RetryReach.h
    core/Recovery.cpp
    core/Recovery.h
    core/Series.cpp
    core/Series.h
    core/PhotoLook.cpp
    core/PhotoLook.h
    core/CodeMarkers.cpp
    core/CodeMarkers.h
    core/SessionAlignment.cpp
    core/SessionAlignment.h
    core/Roi.cpp
    core/Roi.h
    core/RoiDetect.cpp
    core/RoiDetect.h
    core/SpeckleQuality.h
    core/SubsetOverlay.cpp
    core/Relief.cpp
    core/SurfaceShape.cpp
    core/SurfaceShape.h
    core/SubsetOverlay.h
    core/SpatialResolution.cpp
    core/SpatialResolution.h
    core/Clipping.cpp
    core/ChangedLight.cpp
    core/ChangedPattern.cpp
    core/CrackSearch.cpp
    core/CrackSearch.h
    core/ChangedLight.h
    core/ChangedPattern.h
    core/MatchError.cpp
    core/MatchError.h
    core/Clipping.h
    core/Masking.cpp
    core/CarriedCuts.cpp
    core/Masking.h
    core/Cautions.cpp
    core/Cautions.h
    core/Defaults.cpp
    core/Defaults.h
    core/DisplacementArrows.cpp
    core/DisplacementArrows.h
    core/ViewFit.cpp
    core/ViewFit.h
    core/TurnSearch.cpp
    core/TurnSearch.h
    core/EmdFile.cpp
    core/EmdFile.h
    core/ScanFile.cpp
    core/ScanFile.h
    core/Volume.cpp
    core/Volume.h
    core/CompoundFile.cpp
    core/CompoundFile.h
    core/RadiographFile.cpp
    core/RadiographFile.h
    core/Shadow.cpp
    core/Shadow.h
    core/RadiographStrain.cpp
    core/RadiographStrain.h
    core/RadiographSeries.cpp
    core/RadiographSeries.h
    core/GraphicsCard.cpp
    core/GraphicsCard.h
    core/VolumeBlocks.cpp
    core/VolumeBlocks.h
    core/VolumeCorrelation.cpp
    core/VolumeCorrelation.h
    core/VolumeMaterial.cpp
    core/VolumeMaterial.h
    core/VolumePair.cpp
    core/VolumePair.h
    core/VolumeSeries.cpp
    core/VolumeError.cpp
    core/VolumeSeries.h
    core/VolumeExport.cpp
    core/VolumeExport.h
    core/StrainError.cpp
    core/ChangedMaterial.cpp
    core/ChangedMaterial.h
    core/ScannerDrift.cpp
    core/ScannerDrift.h
    core/SameGround.cpp
    core/StrainError.h
    core/StrainFit.cpp
    core/StrainFit.h
)

# Headers are included by their path from src/ (e.g. "core/ImageRecord.h").
target_include_directories(surview_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(surview_core PUBLIC
    opencorr
    Qt6::Core
    ${VTK_LIBRARIES}
)

# --- gui: the widgets ------------------------------------------------------
add_library(surview_gui STATIC
    # The application icon, compiled in. See surview.qrc for why it is a
    # resource rather than a file found beside the binary.
    surview.qrc
    ${CMAKE_SOURCE_DIR}/resources/icons/icons.qrc
    gui/Look.cpp
    gui/Look.h
    gui/ColorMap.cpp
    gui/ColorMap.h
    gui/MainWindow.cpp
    gui/MainWindowProject.cpp
    gui/MainWindowAnalysis.cpp
    gui/MainWindowFrames.cpp
    gui/MainWindowCameras.cpp
    gui/MainWindowRegion.cpp
    gui/MainWindowImages.cpp
    gui/MainWindowRun.cpp
    gui/MainWindowExport.cpp
    gui/MainWindowRows.h
    gui/MainWindow.h
    gui/CalibrationWindow.cpp
    gui/CalibrationWindow.h
    gui/SliceView.cpp
    gui/SliceView.h
    gui/MarkView.cpp
    gui/MarkView.h
    gui/MarksWindow.cpp
    gui/MarksWindow.h
    gui/VolumeWindow.cpp
    gui/VolumeWindow.h
    gui/RadiographWindow.cpp
    gui/RadiographWindow.h
    gui/DotPicture.cpp
    gui/DotPicture.h
    gui/BreakingRow.cpp
    gui/CollapsibleSection.cpp
    gui/CollapsibleSection.h
    gui/ComparisonWindow.cpp
    gui/ComparisonWindow.h
    gui/FieldColours.cpp
    gui/Figure.cpp
    gui/FigureWindow.cpp
    gui/FieldColours.h
    gui/FieldView.cpp
    gui/GraphicsCheck.cpp
    gui/GraphicsCheck.h
    gui/FlipWindow.cpp
    gui/FlipWindow.h
    gui/ReliefWindow.cpp
    gui/ReliefWindow.h
    gui/SurfaceWindow.cpp
    gui/SurfaceWindow.h
    gui/FieldView.h
    gui/NoteLabel.h
    gui/PanelScrollArea.h
    gui/ImageViewport.cpp
    gui/ImageViewportField.cpp
    gui/ImageViewportMarks.cpp
    gui/ImageViewportPointer.cpp
    gui/ImageViewportRegion.cpp
    gui/ImageViewport.h
    gui/PlotPanel.cpp
    gui/PlotPanel.h
    gui/PointPanel.cpp
    gui/SettingsWindow.cpp
    gui/SettingsWindow.h
    gui/PointPanel.h
    gui/RecordPanel.cpp
    gui/RecordPanel.h
)

target_link_libraries(surview_gui PUBLIC
    surview_core
    Qt6::Widgets
    Qt6::OpenGLWidgets
)

target_compile_definitions(surview_gui PUBLIC
    SURVIEW_VERSION="${PROJECT_VERSION}"
    # The engine commit this build is pinned to, compiled in so an exported
    # field can name what measured it. Read from cmake/opencorr.pin, the same
    # single source the configure-time check and tools/check-engine.sh use.
    SURVIEW_OPENCORR_PIN="${SURVIEW_OPENCORR_PIN}"
)

# --- the application ------------------------------------------------------
add_executable(SurView main.cpp)
# ⚑ On Windows the engine, OpenCV and HDF5 are given a file's name in the country's own letters, and a
# folder in any others cannot be opened. This asks Windows for UTF-8, in every program made here.
if(WIN32)
    target_sources(surview_core INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/utf8.rc)
endif()

target_link_libraries(SurView PRIVATE surview_gui)
# Without this Windows opens a console window beside it.
set_target_properties(SurView PROPERTIES WIN32_EXECUTABLE ON)
if(WIN32)
    target_sources(SurView PRIVATE ${CMAKE_SOURCE_DIR}/packaging/windows/surview.rc)
endif()

vtk_module_autoinit(
    TARGETS SurView surview_core surview_gui
    MODULES ${VTK_LIBRARIES}
)

# --- installing ------------------------------------------------------------
# ⚑ The example data is part of the application, not a developer convenience.
# Left out of the install, a packaged SurView starts at an empty window with an
# Open Example menu that finds nothing, and a first-time reader has to go and
# obtain speckle images before the software can do anything at all.
#
# The layout matches what core/Examples.cpp looks for: share/surview/examples
# beside the bin directory.
include(GNUInstallDirs)

option(SURVIEW_MAC_APP "macOS: install as SurView.app, with every library it loads" OFF)
if(APPLE AND SURVIEW_MAC_APP)
    install(TARGETS SurView RUNTIME_DEPENDENCY_SET surview_runtime RUNTIME DESTINATION MacOS)
    set(CMAKE_INSTALL_DOCDIR share/doc/surview)
else()
    install(TARGETS SurView RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

# ⚑ The desktop entry and the icon are what turn an installed tree into an
# application a desktop can OFFER, rather than a binary somebody has to know the
# path of. Both are also what an AppImage is built from: linuxdeploy reads the
# .desktop for the name and the Exec line, and takes the icon from here.
install(FILES ${CMAKE_SOURCE_DIR}/packaging/surview.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES ${CMAKE_SOURCE_DIR}/packaging/surview.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)

install(DIRECTORY ${CMAKE_SOURCE_DIR}/examples/
        DESTINATION ${CMAKE_INSTALL_DATADIR}/surview/examples)

install(FILES ${CMAKE_SOURCE_DIR}/LICENSE ${CMAKE_SOURCE_DIR}/README.md
        DESTINATION ${CMAKE_INSTALL_DOCDIR})
# The tools' icons are ParaView's, compiled in; its license asks for its notice to go along.
install(FILES ${CMAKE_SOURCE_DIR}/resources/icons/paraview/Copyright.txt ${CMAKE_SOURCE_DIR}/resources/icons/README.md
        DESTINATION ${CMAKE_INSTALL_DOCDIR}/icons)
# The engine is linked in, and the libraries it carries ask for their notices to go
# along with a program.
install(FILES ${SURVIEW_OPENCORR_DIR}/LICENSE ${SURVIEW_OPENCORR_DIR}/THIRD-PARTY-LICENSES.md
        DESTINATION ${CMAKE_INSTALL_DOCDIR}/OpenCorr)

if(APPLE AND SURVIEW_MAC_APP)
    # ⚑ The engine names all of OpenCV, and a Mac keeps what is named though nothing uses it: its video part
    # brought FFmpeg, and x264 and x265, which are under the GPL.
    target_link_options(SurView PRIVATE -Wl,-dead_strip_dylibs)
    include(${CMAKE_SOURCE_DIR}/packaging/macos/bundle.cmake)
endif()
