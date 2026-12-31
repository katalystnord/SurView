# The Windows installer, of the folder tools/windows/make-package.sh has laid out and that script calls:
#   cmake -S packaging/windows -B <build> -DSTAGE=<folder> -DVERSION=<version>   and then cpack
# As MatterSense's and GridForge's: for everyone or for the user alone, and not signed by a paid certificate.
cmake_minimum_required(VERSION 3.21)
project(SurViewInstaller VERSION ${VERSION} LANGUAGES NONE)
install(DIRECTORY "${STAGE}/" DESTINATION .)

# NSIS.template.in is CPack's own script with one change: it asks for whom to install.
list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}")
set(CPACK_PACKAGE_NAME "SurView")
set(CPACK_PACKAGE_VENDOR "Katalyst Nord")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Movement and strain from pictures")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "SurView ${PROJECT_VERSION}")
set(CPACK_PACKAGE_INSTALL_REGISTRY_KEY "SurView ${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "SurView-${PROJECT_VERSION}-windows-x86_64")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/../../LICENSE")
set(CPACK_GENERATOR "NSIS")
set(CPACK_NSIS_DISPLAY_NAME "SurView DIC ${PROJECT_VERSION}")
set(CPACK_NSIS_PACKAGE_NAME "SurView DIC ${PROJECT_VERSION}")
set(CPACK_NSIS_COMPRESSOR "/SOLID lzma")
set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
set(CPACK_NSIS_MANIFEST_DPI_AWARE ON)
set(CPACK_NSIS_EXECUTABLES_DIRECTORY "bin")
set(CPACK_NSIS_MENU_LINKS "bin/SurView.exe" "SurView DIC ${PROJECT_VERSION}")
set(CPACK_NSIS_MUI_FINISHPAGE_RUN "SurView.exe")
set(CPACK_NSIS_MUI_ICON "${CMAKE_CURRENT_SOURCE_DIR}/surview.ico")
set(CPACK_NSIS_MUI_UNIICON "${CMAKE_CURRENT_SOURCE_DIR}/surview.ico")
# Four backslashes: CPack writes the value into its own config, read again.
set(CPACK_NSIS_INSTALLED_ICON_NAME "bin\\\\SurView.exe")
set(CPACK_NSIS_URL_INFO_ABOUT "https://github.com/katalystnord/SurView")
include(CPack)
