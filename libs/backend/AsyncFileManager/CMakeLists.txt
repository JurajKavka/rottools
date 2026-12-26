# rottools::asyncfilemanager — asynchronous, event-driven file manager backend.
find_package(Threads REQUIRED)

set(ROTTOOLS_ASYNC_FM_SOURCES
    AsyncFileManager.cpp
    PlatformFs.cpp
)

if(APPLE)
    enable_language(OBJCXX)
    list(APPEND ROTTOOLS_ASYNC_FM_SOURCES PlatformMacTrash.mm)
endif()

add_library(rottools_asyncfilemanager STATIC ${ROTTOOLS_ASYNC_FM_SOURCES})
add_library(rottools::asyncfilemanager ALIAS rottools_asyncfilemanager)

target_include_directories(rottools_asyncfilemanager PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(rottools_asyncfilemanager PUBLIC cxx_std_20)
target_link_libraries(rottools_asyncfilemanager
    PUBLIC rottools::helpers ${wxWidgets_LIBRARIES}
    PRIVATE Threads::Threads
)

if(APPLE)
    # Link by framework name rather than a resolved SDK path so CMake does not
    # inject -F<sdk>/System/Library/Frameworks and defeat system-header warning
    # suppression on Apple's own SDK headers.
    target_link_libraries(rottools_asyncfilemanager PRIVATE "-framework Foundation")
    set_target_properties(rottools_asyncfilemanager PROPERTIES
        OBJCXX_STANDARD 20
        OBJCXX_STANDARD_REQUIRED YES
        OBJCXX_EXTENSIONS NO
    )
elseif(WIN32)
    target_link_libraries(rottools_asyncfilemanager PRIVATE ole32 shell32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(ROTTOOLS_GIO QUIET IMPORTED_TARGET gio-2.0)
        if(ROTTOOLS_GIO_FOUND)
            target_compile_definitions(rottools_asyncfilemanager PRIVATE ROTTOOLS_HAVE_GIO=1)
            target_link_libraries(rottools_asyncfilemanager PRIVATE PkgConfig::ROTTOOLS_GIO)
        endif()
    endif()
endif()

if(ROTTOOLS_BUILD_LIB_APPS)
    add_executable(rottools_asyncfilemanager_app main.cpp)
    target_link_libraries(rottools_asyncfilemanager_app
        PRIVATE rottools::asyncfilemanager rottools::helpers ${wxWidgets_LIBRARIES}
    )
endif()
