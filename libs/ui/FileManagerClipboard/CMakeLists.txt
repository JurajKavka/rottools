# rottools::ui_filemanagerclipboard — process-local file Cut/Copy clipboard synced with wxTheClipboard.
add_library(rottools_ui_filemanagerclipboard STATIC
    FileManagerClipboard.cpp
)
add_library(rottools::ui_filemanagerclipboard ALIAS rottools_ui_filemanagerclipboard)

target_include_directories(rottools_ui_filemanagerclipboard PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(rottools_ui_filemanagerclipboard PUBLIC cxx_std_20)
target_link_libraries(rottools_ui_filemanagerclipboard
    PUBLIC ${wxWidgets_LIBRARIES}
)

if(ROTTOOLS_BUILD_LIB_APPS)
    add_executable(rottools_ui_filemanagerclipboard_app main.cpp)
    target_link_libraries(rottools_ui_filemanagerclipboard_app
        PRIVATE rottools::ui_filemanagerclipboard ${wxWidgets_LIBRARIES}
    )
endif()
