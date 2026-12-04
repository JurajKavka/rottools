add_library(rottools_ui_keyboardbindings STATIC KeyboardBindings.cpp)
add_library(rottools::ui_keyboardbindings ALIAS rottools_ui_keyboardbindings)

target_include_directories(rottools_ui_keyboardbindings PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(rottools_ui_keyboardbindings PUBLIC cxx_std_20)
target_link_libraries(rottools_ui_keyboardbindings PUBLIC ${wxWidgets_LIBRARIES})

if(ROTTOOLS_BUILD_LIB_APPS)
    add_executable(rottools_ui_keyboardbindings_app main.cpp)
    target_link_libraries(rottools_ui_keyboardbindings_app PRIVATE rottools::ui_keyboardbindings)
endif()
