# rottools::ui_filemanagertree — filesystem browser panel built on FileTreeViewPanel and AsyncFileManager.
add_library(rottools_ui_filemanagertree STATIC
    FileManagerTreePanel.cpp
)
add_library(rottools::ui_filemanagertree ALIAS rottools_ui_filemanagertree)

target_include_directories(rottools_ui_filemanagertree PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(rottools_ui_filemanagertree PUBLIC cxx_std_20)
target_link_libraries(rottools_ui_filemanagertree
    PUBLIC
        rottools::ui_filetreeview
        rottools::asyncfilemanager
        rottools::ui_filemanagerclipboard
        rottools::helpers
        ${wxWidgets_LIBRARIES}
    PRIVATE
        rottools::ui_icons
)

if(ROTTOOLS_BUILD_LIB_APPS)
    add_executable(rottools_ui_filemanagertree_app main.cpp)
    target_link_libraries(rottools_ui_filemanagertree_app
        PRIVATE rottools::ui_filemanagertree ${wxWidgets_LIBRARIES}
    )
endif()
