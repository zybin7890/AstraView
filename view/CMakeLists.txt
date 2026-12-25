find_package(Qt6 6.4 REQUIRED COMPONENTS PrintSupport)
if(WIN32)
    set(ZLIB_USE_STATIC_LIBS ON)
endif()
find_package(ZLIB REQUIRED)
add_library(astra_view_engine STATIC
    pixels.c pixels.h
    source.cpp source.h
    exif.cpp
    artwork.h clip.cpp photoshop.cpp
    operations.cpp operations.h
)
target_link_libraries(astra_view_engine PUBLIC Qt6::Core Qt6::Gui PRIVATE ZLIB::ZLIB)
target_include_directories(astra_view_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
add_library(astra_view_ui STATIC
    design.cpp design.h
    canvas.cpp canvas.h
    filmstrip.cpp filmstrip.h
    panels.cpp panels.h
    converter.cpp converter.h
    window.cpp window.h
    commands.cpp chrome.cpp settings.cpp popups.cpp
)
target_link_libraries(astra_view_ui PUBLIC astra_view_engine Qt6::Widgets Qt6::Concurrent Qt6::PrintSupport)
if(WIN32)
    target_link_libraries(astra_view_ui PRIVATE dwmapi dxgi)
endif()
add_executable(AstraView WIN32 main.cpp)
target_compile_definitions(AstraView PRIVATE ASTRA_VIEW_VERSION="${PROJECT_VERSION}")
target_link_libraries(AstraView PRIVATE astra_view_ui Qt6::Network)
if(BUILD_TESTING)
    add_executable(astra_view_test tests/test_view.cpp)
    target_link_libraries(astra_view_test PRIVATE astra_view_ui Qt6::Test)
    add_test(NAME view_workflows COMMAND astra_view_test)
    set_tests_properties(view_workflows PROPERTIES TIMEOUT 120)
endif()
