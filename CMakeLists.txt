cmake_minimum_required(VERSION 3.16)

project(BraveImageDownloader LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Core Network)

add_executable(BraveImageDownloader
    main.cpp
)

target_link_libraries(BraveImageDownloader PRIVATE
    Qt6::Core
    Qt6::Network
)