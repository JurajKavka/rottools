# rottools::ui_filemanagertree — filesystem browser child component built on FileTreeViewPanel.
add_library(rottools_ui_filemanagertree STATIC
    FileManagerTreePanel.cpp
)
add_library(rottools::ui_filemanagertree ALIAS rottools_ui_filemanagertree)

target_include_directories(rottools_ui_filemanagertree PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(rottools_ui_filemanagertree PUBLIC cxx_std_20)
target_link_libraries(rottools_ui_filemanagertree
    PUBLIC rottools::ui_filetreeview rottools::dirscan rottools::helpers ${wxWidgets_LIBRARIES}
    PRIVATE rottools::filemanager
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND wxWidgets_VERSION_STRING VERSION_LESS 3.3.3)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0)
    target_link_libraries(rottools_ui_filemanagertree PRIVATE PkgConfig::GIO)
endif()

if(ROTTOOLS_BUILD_LIB_APPS)
    add_executable(rottools_ui_filemanagertree_app main.cpp)
    target_link_libraries(rottools_ui_filemanagertree_app PRIVATE rottools::ui_filemanagertree ${wxWidgets_LIBRARIES})
endif()
