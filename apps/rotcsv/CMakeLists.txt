# rotcsv — a native CSV table and source editor.
include(RotToolsVersion)
include(RotToolsPackaging)

add_executable(rotcsv
    main.cpp
    MainFrame.cpp
    MainFrameWx.cpp
)

target_compile_features(rotcsv PRIVATE cxx_std_20)
target_link_libraries(rotcsv PRIVATE
    rottools::bookmark_store
    rottools::ui_csveditor
    rottools::ui_scintillatexteditor
    rottools::ui_filetree
    rottools::ui_filedrop
    rottools::csvparser
    rottools::fswatcher
    rottools::appconfig
    rottools::helpers
    ${wxWidgets_LIBRARIES}
)

# ./VERSION is the single source of truth -> generated "version.h" + ${ROTCSV_VERSION}
rottools_apply_version(rotcsv ROTCSV "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")

# Install rules + per-OS CPack packaging (.dmg / .deb+.tar.gz / NSIS+.zip).
rottools_package_app(
    TARGET       rotcsv
    DISPLAY_NAME "ROT Csv"
    EXE_NAME     rotcsv
    BUNDLE_ID    com.jurajkavka.rotcsv
    VERSION      "${ROTCSV_VERSION}"
    VENDOR       "Juraj Kavka"
    DESCRIPTION  "A native CSV table and source editor"
    ICON_DIR     "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons"
    DESKTOP_CATEGORIES "Utility;Office;"
)

# Advertise rotcsv in Windows' Open with list for .csv files without changing
# the user's current defaults.
if(WIN32)
    set(CPACK_VERBATIM_VARIABLES TRUE CACHE INTERNAL "")
    set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS [[
        WriteRegStr HKCR "com.jurajkavka.rotcsv.csv" "" "ROT Csv Document"
        WriteRegStr HKCR "com.jurajkavka.rotcsv.csv\DefaultIcon" "" "$INSTDIR\rotcsv.exe,0"
        WriteRegStr HKCR "com.jurajkavka.rotcsv.csv\shell\open\command" "" '"$INSTDIR\rotcsv.exe" "%1"'
        WriteRegStr HKCR ".csv\OpenWithProgids" "com.jurajkavka.rotcsv.csv" ""
        System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, i 0, i 0)'
    ]] CACHE INTERNAL "")
    set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS [[
        DeleteRegValue HKCR ".csv\OpenWithProgids" "com.jurajkavka.rotcsv.csv"
        DeleteRegKey HKCR "com.jurajkavka.rotcsv.csv"
        System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, i 0, i 0)'
    ]] CACHE INTERNAL "")
endif()
