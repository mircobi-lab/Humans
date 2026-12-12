cmake_minimum_required(VERSION 3.16)
project(humans_multitraccia CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# LLAMA_DIR: sorgenti di llama.cpp (scaricati da GitHub Actions al commit fissato nel workflow).
# Senza LLAMA_DIR si compila solo la parte di conversione (--tokens-in), utile per i test.
set(LLAMA_DIR "" CACHE PATH "Cartella dei sorgenti di llama.cpp")

add_library(multitraccia_core STATIC src/amt.cpp src/export.cpp src/als.cpp)
target_include_directories(multitraccia_core PUBLIC src)
find_package(ZLIB REQUIRED)
target_link_libraries(multitraccia_core PUBLIC ZLIB::ZLIB)

add_executable(humans-midi src/main.cpp)
target_link_libraries(humans-midi PRIVATE multitraccia_core)

if(LLAMA_DIR)
    set(LLAMA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_SERVER OFF CACHE BOOL "" FORCE)
    set(LLAMA_CURL OFF CACHE BOOL "" FORCE)
    add_subdirectory(${LLAMA_DIR} llama.cpp EXCLUDE_FROM_ALL)
    target_link_libraries(humans-midi PRIVATE llama)
else()
    target_compile_definitions(humans-midi PRIVATE HUMANS_NO_LLAMA)
endif()

add_executable(test-decodifica test/test_decode.cpp)
target_link_libraries(test-decodifica PRIVATE multitraccia_core)

add_executable(test-als test/test_als.cpp)
target_link_libraries(test-als PRIVATE multitraccia_core)
