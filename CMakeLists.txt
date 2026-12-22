cmake_minimum_required(VERSION 3.22)
project(usb_glucose_reader_contour_next)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)


set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

include(FetchContent)
set(LIBUSB_INSTALL_TARGETS OFF CACHE BOOL "" FORCE)
set(LIBUSB_ENABLE_UDEV OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
        hidapi
        GIT_REPOSITORY https://github.com/libusb/hidapi.git
        GIT_TAG        master
)

set(CMAKE_POLICY_VERSION_MINIMUM 3.10)
FetchContent_Declare(
        argh
        GIT_REPOSITORY https://github.com/adishavit/argh.git
        GIT_TAG        master
)

# Disable argh's own tests and examples so they don't clutter your build
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(hidapi argh)


add_executable(usb_glucose_reader_contour_next main.cpp
)

target_include_directories(usb_glucose_reader_contour_next PRIVATE "${argh_INCLUDE_DIR}")

target_link_libraries(usb_glucose_reader_contour_next PRIVATE
        hidapi::hidapi
        argh
)