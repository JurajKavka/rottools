# rottools::ui_csveditor — reusable fast virtualized CSV table editor panel.
add_library(rottools_ui_csveditor STATIC
    CsvCellEditorDialog.cpp
    CsvCellEditorDialogWx.cpp
    CsvEditCommand.cpp
    CsvEditor.cpp
    CsvGridTable.cpp
    CsvTableModel.cpp
    CsvUndoManager.cpp
)
add_library(rottools::ui_csveditor ALIAS rottools_ui_csveditor)

target_include_directories(rottools_ui_csveditor PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(rottools_ui_csveditor PUBLIC cxx_std_20)
target_link_libraries(rottools_ui_csveditor
    PUBLIC ${wxWidgets_LIBRARIES} rottools::csvparser rottools::helpers rottools::ui_keyboardbindings
           rottools::ui_scintillatexteditor
)

if(ROTTOOLS_BUILD_LIB_APPS)
    add_executable(rottools_ui_csveditor_app main.cpp)
    target_link_libraries(
        rottools_ui_csveditor_app
        PRIVATE rottools::ui_csveditor ${wxWidgets_LIBRARIES}
    )
endif()
