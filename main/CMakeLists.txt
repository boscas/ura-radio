file(GLOB SOURCES "*.cpp" "core/*.cpp" "ui/*.cpp" "ui/fonts/*.c")

idf_component_register(
    SRCS ${SOURCES}
    INCLUDE_DIRS "." "ui/fonts"
    EMBED_TXTFILES "web/index.html")
# brez REQUIRES: komponenta "main" samodejno uporablja vse komponente IDF

# knjižnice znotraj cspot sprožijo opozorila, ki jih novejši GCC šteje za napake
idf_build_set_property(COMPILE_OPTIONS "-Wno-error;-Wno-sizeof-array-div;-Wno-overloaded-virtual" APPEND)

# cspot (Spotify Connect) in bell (dekoderji); brez vgrajenih zvočnih izhodov
set(BUILD_SHARED_LIBS OFF)
set(BUILD_TESTING OFF)
set(BELL_DISABLE_SINKS ON CACHE BOOL "" FORCE)
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../cspot/cspot" ${CMAKE_CURRENT_BINARY_DIR}/cspot)
target_link_libraries(${COMPONENT_LIB} PUBLIC cspot)
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++20>)
