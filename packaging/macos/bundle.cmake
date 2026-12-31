# SurView.app and its disk image (src/CMakeLists.txt, SURVIEW_MAC_APP): what the program loads, found by CMake,
# comes along, is made to load only the app's own, and is signed ad hoc. As PatternFab's and MatterSense's.
# .github/workflows/mac.yml makes it.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(Qt6 REQUIRED COMPONENTS Gui)
foreach(needed CMAKE_OSX_DEPLOYMENT_TARGET SURVIEW_WGPU_DIR)
    if(NOT ${needed})
        message(FATAL_ERROR "SURVIEW_MAC_APP: say ${needed}")
    endif()
endforeach()

install(IMPORTED_RUNTIME_ARTIFACTS Qt6::QCocoaIntegrationPlugin
        RUNTIME_DEPENDENCY_SET surview_runtime LIBRARY DESTINATION PlugIns/platforms)
install(RUNTIME_DEPENDENCY_SET surview_runtime
        DESTINATION Frameworks
        PRE_EXCLUDE_REGEXES "^/usr/lib/" "^/System/"
        POST_EXCLUDE_REGEXES "^/usr/lib/" "^/System/")
# Looked for beside the program when a run asks for the graphics card, and never linked.
install(FILES ${SURVIEW_WGPU_DIR}/libwgpu_native.dylib DESTINATION Frameworks)
install(FILES ${SURVIEW_WGPU_DIR}/LICENSE.MIT ${SURVIEW_WGPU_DIR}/LICENSE.APACHE
        DESTINATION share/doc/libraries/wgpu-native)

install(FILES ${CMAKE_CURRENT_LIST_DIR}/qt.conf ${CMAKE_CURRENT_LIST_DIR}/SurView.icns DESTINATION Resources)
configure_file(${CMAKE_CURRENT_LIST_DIR}/Info.plist.in ${CMAKE_BINARY_DIR}/Info.plist @ONLY)
install(FILES ${CMAKE_BINARY_DIR}/Info.plist DESTINATION .)
install(CODE "
    set(contents \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}\")
    execute_process(COMMAND \"${Python3_EXECUTABLE}\" \"${CMAKE_SOURCE_DIR}/tools/macos/library-notices.py\"
                            \"\${contents}\" COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND \"${Python3_EXECUTABLE}\" \"${CMAKE_SOURCE_DIR}/tools/macos/fix-bundle.py\"
                            \"\${contents}/..\" COMMAND_ERROR_IS_FATAL ANY)")

set(CPACK_PACKAGE_NAME "SurView")
set(CPACK_PACKAGE_VENDOR "Katalyst Nord")
set(CPACK_PACKAGE_FILE_NAME "SurView-${PROJECT_VERSION}-macos-${CMAKE_SYSTEM_PROCESSOR}")
set(CPACK_GENERATOR "DragNDrop")
set(CPACK_PACKAGING_INSTALL_PREFIX "/SurView.app/Contents")
set(CPACK_DMG_VOLUME_NAME "SurView ${PROJECT_VERSION}")
set(CPACK_DMG_BACKGROUND_IMAGE "${CMAKE_CURRENT_LIST_DIR}/dmg-background.tiff")
set(CPACK_DMG_DS_STORE_SETUP_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/dmg-setup.scpt")
include(CPack)
