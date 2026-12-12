# rotdiff — a native Git split-diff code review prototype.
include(RotToolsVersion)
include(RotToolsPackaging)

add_executable(rotdiff
    ChangedFilesPanel.cpp
    DiffEditorPanel.cpp
    DiffEngine.cpp
    DiffSplitPanel.cpp
    GitRepository.cpp
    main.cpp
    MainFrame.cpp
)

target_compile_features(rotdiff PRIVATE cxx_std_20)
target_link_libraries(rotdiff PRIVATE
    rottools::ui_scintillatexteditor
    rottools::ui_filetreeview
    rottools::ui_keyboardbindings
    rottools::syntaxhighlighter
    rottools::fswatcher
    rottools::appconfig
    rottools::helpers
    ${wxWidgets_LIBRARIES}
)

# ./VERSION is the single source of truth -> generated "version.h" + ${ROTDIFF_VERSION}
rottools_apply_version(rotdiff ROTDIFF "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")

# Install rules + per-OS CPack packaging (.dmg / .deb+.tar.gz / NSIS+.zip).
rottools_package_app(
    TARGET       rotdiff
    DISPLAY_NAME "ROT Diff"
    EXE_NAME     rotdiff
    BUNDLE_ID    com.jurajkavka.rotdiff
    VERSION      "${ROTDIFF_VERSION}"
    VENDOR       "Juraj Kavka"
    DESCRIPTION  "A native Git split-diff code review utility"
    ICON_DIR     "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons"
    DESKTOP_CATEGORIES "Development;Utility;"
)
