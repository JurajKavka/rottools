# rotfm — a simple native dual-pane file manager prototype.
include(RotToolsVersion)
include(RotToolsPackaging)

add_executable(rotfm
    AsyncOperationBar.cpp
    FileCommanderDialogs.cpp
    FilePanePanel.cpp
    main.cpp
    MainFrame.cpp
)

target_compile_features(rotfm PRIVATE cxx_std_20)
target_link_libraries(rotfm PRIVATE
    rottools::ui_filemanagertree
    rottools::ui_filetreeview
    rottools::ui_textfilepreviewdialog
    rottools::ui_keyboardbindings
    rottools::asyncfilemanager
    rottools::syntaxhighlighter
    rottools::fswatcher
    rottools::appconfig
    rottools::helpers
    ${wxWidgets_LIBRARIES}
)

# ./VERSION is the single source of truth -> generated "version.h" + ${ROTFM_VERSION}
rottools_apply_version(rotfm ROTFM "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")

# Install rules + per-OS CPack packaging (.dmg / .deb+.tar.gz / NSIS+.zip).
rottools_package_app(
    TARGET       rotfm
    DISPLAY_NAME "ROT FM"
    EXE_NAME     rotfm
    BUNDLE_ID    com.jurajkavka.rotfm
    VERSION      "${ROTFM_VERSION}"
    VENDOR       "Juraj Kavka"
    DESCRIPTION  "A simple native dual-pane file manager"
    ICON_DIR     "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons"
    DESKTOP_CATEGORIES "System;FileTools;FileManager;Utility;"
)
