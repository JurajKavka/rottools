# rottools::ui_printlayoutdialog — reusable dialog for choosing print font size and margins.
add_library(rottools_ui_printlayoutdialog STATIC
    PrintLayoutDialog.cpp
    PrintLayoutDialogWx.cpp
)
add_library(rottools::ui_printlayoutdialog ALIAS rottools_ui_printlayoutdialog)

target_include_directories(rottools_ui_printlayoutdialog PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(rottools_ui_printlayoutdialog PUBLIC cxx_std_20)
target_link_libraries(rottools_ui_printlayoutdialog PUBLIC ${wxWidgets_LIBRARIES})

if(ROTTOOLS_BUILD_LIB_APPS)
    add_executable(rottools_ui_printlayoutdialog_app main.cpp)
    target_link_libraries(rottools_ui_printlayoutdialog_app
        PRIVATE rottools::ui_printlayoutdialog ${wxWidgets_LIBRARIES}
    )
endif()
