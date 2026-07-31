cmake_minimum_required(VERSION 3.13)
project(akalana CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Threads REQUIRED)

# bitboard.h s'appuie sur des builtins GCC/Clang (__builtin_popcountll,
# __builtin_ctzll, __builtin_clzll, __builtin_bswap64) : ce projet ne compile
# pas avec MSVC en l'état (voir CLAUDE.md). Utiliser g++/clang++, ou un
# toolchain MinGW sous Windows.
add_executable(akalana_ufi
    bitboard.cpp
    evaluate.cpp
    fanorona.cpp
    movegen.cpp
    movepicker.cpp
    notation.cpp
    search.cpp
    tt.cpp
    uci.cpp
    main.cpp
)

target_link_libraries(akalana_ufi PRIVATE Threads::Threads)

if(MINGW)
    # Sans ça, l'exe dépend au runtime de libgcc_s_seh-1.dll/libstdc++-6.dll/
    # libwinpthread-1.dll (fournies par MSYS2/MinGW mais absentes du PATH
    # d'un poste qui n'a pas cette installation) : on les lie statiquement
    # pour obtenir un binaire autonome.
    target_link_options(akalana_ufi PRIVATE -static-libgcc -static-libstdc++ -static)
endif()
