find_package(Qt6 6.4 REQUIRED COMPONENTS PrintSupport)
if(WIN32)
    set(ZLIB_USE_STATIC_LIBS ON)
endif()
find_package(ZLIB REQUIRED)
add_library(astra_view_rasters STATIC
    rasters.cpp rasters.h rasters.json apng.cpp qoi.cpp
)
target_compile_definitions(astra_view_rasters PRIVATE QT_STATICPLUGIN)
target_link_libraries(astra_view_rasters PRIVATE Qt6::Core Qt6::Gui ZLIB::ZLIB)
add_library(astra_view_engine STATIC
    pixels.c pixels.h
    source.cpp source.h
    exif.cpp
    prompt.cpp prompt.h promptgraph.cpp
    artwork.h clip.cpp photoshop.cpp
    operations.cpp operations.h
)
target_link_libraries(astra_view_engine PUBLIC Qt6::Core Qt6::Gui PRIVATE ZLIB::ZLIB astra_view_rasters)
target_include_directories(astra_view_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
add_library(astra_view_ui STATIC
    design.cpp design.h
    canvas.cpp canvas.h
    filmstrip.cpp filmstrip.h
    panels.cpp panels.h
    promptdialog.cpp
    converter.cpp converter.h
    window.cpp window.h
    commands.cpp chrome.cpp settings.cpp popups.cpp
)
target_link_libraries(astra_view_ui PUBLIC astra_view_engine Qt6::Widgets Qt6::Concurrent Qt6::PrintSupport)
if(WIN32)
    target_sources(astra_view_ui PRIVATE monitor.cpp monitor.h)
    target_link_libraries(astra_view_ui PRIVATE dwmapi dxgi gdi32)
    if(ASTRA_AVIF_PREFIX AND Qt6_VERSION VERSION_GREATER_EQUAL 6.8)
        target_compile_definitions(astra_view_engine PUBLIC ASTRA_VIEW_HDR)
        target_sources(astra_view_engine PRIVATE hdr.cpp hdr.h)
        target_sources(astra_view_ui PRIVATE hdrdisplay.cpp hdrdisplay.h hdrdialog.cpp hdrdialog.h)
        target_link_libraries(astra_view_ui PRIVATE d3d11)
    endif()
endif()
add_executable(AstraView WIN32 main.cpp)
target_compile_definitions(AstraView PRIVATE ASTRA_VIEW_VERSION="${PROJECT_VERSION}")
target_link_libraries(AstraView PRIVATE astra_view_ui Qt6::Network)
if(BUILD_TESTING)
    if(WIN32)
        add_executable(astra_view_jxr_dds_test tests/test_jxr_dds.cpp)
        target_link_libraries(astra_view_jxr_dds_test PRIVATE astra_view_ui Qt6::Test)
        add_dependencies(astra_view_jxr_dds_test AstraImageFormats)
        add_test(NAME view_jxr_dds COMMAND astra_view_jxr_dds_test)
        set_tests_properties(view_jxr_dds PROPERTIES TIMEOUT 90)
        add_executable(astra_view_monitor_test tests/test_monitor.cpp)
        target_link_libraries(astra_view_monitor_test PRIVATE astra_view_ui Qt6::Test)
        add_dependencies(astra_view_monitor_test AstraImageFormats)
        add_test(NAME view_monitor COMMAND astra_view_monitor_test)
        set_tests_properties(view_monitor PROPERTIES TIMEOUT 45)
    endif()
    add_executable(astra_view_test tests/test_view.cpp)
    target_link_libraries(astra_view_test PRIVATE astra_view_ui Qt6::Test ZLIB::ZLIB)
    add_test(NAME view_workflows COMMAND astra_view_test)
    set_tests_properties(view_workflows PROPERTIES TIMEOUT 120)
    add_executable(astra_view_prompt_test tests/test_prompts.cpp)
    target_link_libraries(astra_view_prompt_test PRIVATE astra_view_ui Qt6::Test ZLIB::ZLIB)
    add_test(NAME view_prompts COMMAND astra_view_prompt_test)
    set_tests_properties(view_prompts PROPERTIES TIMEOUT 90 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(WIN32 AND ASTRA_AVIF_PREFIX AND Qt6_VERSION VERSION_GREATER_EQUAL 6.8)
        add_dependencies(astra_view_test AstraImageFormats)
        add_executable(astra_view_hdr_test tests/test_hdr.cpp tests/hdrfixtures.h)
        target_link_libraries(astra_view_hdr_test PRIVATE astra_view_ui Qt6::Test)
        add_dependencies(astra_view_hdr_test AstraImageFormats)
        add_test(NAME view_hdr COMMAND astra_view_hdr_test)
        set_tests_properties(view_hdr PROPERTIES TIMEOUT 90)
    endif()
endif()
