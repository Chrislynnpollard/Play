cmake_minimum_required(VERSION 3.16)
project(VideoPlayerEditor LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt5 COMPONENTS Widgets Multimedia MultimediaWidgets REQUIRED)
find_package(PkgConfig REQUIRED)

pkg_check_modules(FFMPEG REQUIRED libavformat libavcodec libavutil libswscale libswresample)

add_executable(VideoPlayerEditor
    main.cpp
    mainwindow.cpp
    mainwindow.h
)

target_include_directories(VideoPlayerEditor PRIVATE ${FFMPEG_INCLUDE_DIRS})

target_link_libraries(VideoPlayerEditor PRIVATE
    Qt5::Widgets
    Qt5::Multimedia
    Qt5::MultimediaWidgets
    ${FFMPEG_LIBRARIES}
)

target_compile_options(VideoPlayerEditor PRIVATE ${FFMPEG_CFLAGS_OTHER})
