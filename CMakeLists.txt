cmake_minimum_required(VERSION 3.21)
project(SurPlayDownloader VERSION 1.0.1.3 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network Concurrent)

add_executable(SurPlayDownloader WIN32
    src/main.cpp
    src/mainwindow.h  src/mainwindow.cpp
    src/mainwindow_ui.cpp
    src/mainwindow_query.cpp
    src/mainwindow_update.cpp
    src/mw_helpers.h
    src/theme.h       src/theme.cpp
    src/widgets.h     src/widgets.cpp
    src/util.h        src/util.cpp
    src/downloader.h  src/downloader.cpp
    src/mojang.h      src/mojang.cpp
    src/loaders.h     src/loaders.cpp
    src/modrinth.h    src/modrinth.cpp
    src/updater.h     src/updater.cpp
)

target_link_libraries(SurPlayDownloader PRIVATE
    Qt6::Widgets Qt6::Network Qt6::Concurrent)

target_compile_definitions(SurPlayDownloader PRIVATE
    APP_VERSION_STR="1.0.1.3 Beta"
    QT_NO_CAST_FROM_ASCII_DISABLED)
