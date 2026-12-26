if(NOT WIN32)
    return()
endif()
add_library(AstraImageFormats MODULE wic.cpp dds.cpp dds.h bc7.cpp formats.json)
target_link_libraries(AstraImageFormats PRIVATE Qt6::Core Qt6::Gui windowscodecs ole32 uuid)
set_target_properties(AstraImageFormats PROPERTIES
    AUTOMOC ON PREFIX "" qt_no_entrypoint TRUE
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/imageformats"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/imageformats")
install(TARGETS AstraImageFormats DESTINATION bin/imageformats)
add_subdirectory(bpg)
if(TARGET AstraBpg)
    add_dependencies(AstraImageFormats AstraBpg)
endif()
include(heif/heif.cmake)
add_subdirectory(exr)
if(TARGET AstraExr)
    add_dependencies(AstraImageFormats AstraExr)
endif()
set(ASTRA_PHOTO_PREFIX "" CACHE PATH "Static libjxl and OpenJPEG prefix")
if(ASTRA_PHOTO_PREFIX)
    add_subdirectory(pro)
    add_dependencies(AstraImageFormats AstraPhotoFormats)
endif()

# Explicit MinGW static prefix. The default build remains WIC-only.
set(ASTRA_AVIF_PREFIX "" CACHE PATH "Static libavif and dav1d prefix")
if(ASTRA_AVIF_PREFIX)
    foreach(file IN ITEMS include/avif/avif.h lib/libavif.a lib/libdav1d.a)
        if(NOT EXISTS "${ASTRA_AVIF_PREFIX}/${file}")
            message(FATAL_ERROR "Incomplete ASTRA_AVIF_PREFIX: missing ${file}")
        endif()
    endforeach()
    target_compile_definitions(AstraImageFormats PRIVATE ASTRA_USE_AVIF)
    target_include_directories(AstraImageFormats PRIVATE "${ASTRA_AVIF_PREFIX}/include")
    target_link_libraries(AstraImageFormats PRIVATE
        "${ASTRA_AVIF_PREFIX}/lib/libavif.a" "${ASTRA_AVIF_PREFIX}/lib/libdav1d.a")
    if(MINGW)
        target_link_options(AstraImageFormats PRIVATE -Wl,--gc-sections "$<$<NOT:$<CONFIG:Debug>>:-s>")
    endif()
    install(DIRECTORY licenses/ DESTINATION bin/licenses/AstraImageFormats)
endif()


