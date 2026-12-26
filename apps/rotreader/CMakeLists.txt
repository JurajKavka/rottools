include(RotToolsVersion)
include(RotToolsPackaging)

add_executable(rotreader
    AgentPrompts.cpp
    main.cpp
    MainFrame.cpp
    MainFrameWx.cpp
    PrintPreviewCss.cpp
)

target_compile_features(rotreader PRIVATE cxx_std_20)
target_link_libraries(rotreader PRIVATE
    rottools::bookmark_store
    rottools::ui_webview
    rottools::ui_markdownpreview
    rottools::ui_htmlsource
    rottools::ui_textfilepreviewdialog
    rottools::ui_csvfilepreviewdialog
    rottools::ui_printlayoutdialog
    rottools::ui_markdowneditor
    rottools::ui_filemanagertree
    rottools::ui_filedrop
    rottools::md2html
    rottools::fswatcher
    rottools::appconfig
    rottools::syntaxhighlighter
    rottools::helpers
    ${wxWidgets_LIBRARIES}
)

# ./VERSION is the single source of truth -> generated "version.h" + ${ROTREADER_VERSION}
rottools_apply_version(rotreader ROTREADER "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")

# Install rules + per-OS CPack packaging (.dmg / .deb+.tar.gz / NSIS+.zip)
rottools_package_app(
    TARGET       rotreader
    DISPLAY_NAME "ROT Reader"
    EXE_NAME     rotreader
    BUNDLE_ID    com.jurajkavka.rotreader
    VERSION      "${ROTREADER_VERSION}"
    VENDOR       "Juraj Kavka"
    DESCRIPTION  "A native Markdown reader (and editor)"
    ICON_DIR     "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons"
    DESKTOP_CATEGORIES "Utility;TextTools;"
)
