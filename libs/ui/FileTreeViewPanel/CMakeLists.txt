# rottools::ui_filetreeview — reusable multi-column tree/list UI panel.
add_library(rottools_ui_filetreeview STATIC
    FileTreeViewModel.cpp
    FileTreeViewPanel.cpp
    FileTreeViewPanelWx.cpp
)
add_library(rottools::ui_filetreeview ALIAS rottools_ui_filetreeview)

target_include_directories(rottools_ui_filetreeview PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(rottools_ui_filetreeview PUBLIC cxx_std_20)
target_link_libraries(rottools_ui_filetreeview
    PUBLIC rottools::helpers rottools::ui_keyboardbindings ${wxWidgets_LIBRARIES}
    PRIVATE rottools::ui_icons
)

if(ROTTOOLS_BUILD_LIB_APPS)
    add_executable(rottools_ui_filetreeview_app main.cpp)
    target_link_libraries(rottools_ui_filetreeview_app
        PRIVATE rottools::ui_filetreeview rottools::ui_icons ${wxWidgets_LIBRARIES}
    )
endif()
