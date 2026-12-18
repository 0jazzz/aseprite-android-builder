# LAF Android backend integration fragment.
#
# This file is documentation/reference for patches/0001-laf-android-backend.patch:
# the build script copies laf-android/os/android/*, laf-android/os/skia/* and
# laf-android/dlgs/* into the staging copy and applies the patch, which makes
# the equivalent changes in laf/os/CMakeLists.txt, laf/dlgs/CMakeLists.txt,
# laf/clip/CMakeLists.txt, laf/base/CMakeLists.txt, laf/cmake/FindSkia.cmake,
# laf/os/common/event_queue.cpp, laf/os/skia/skia_system.h and
# laf/os/skia/skia_window.h.
#
# For convenience, when this fragment is included from a build (e.g. via
# -DCMAKE_PROJECT_INCLUDE), it registers the Android backend sources with
# laf-os if the target already exists. The supported, tested path is the
# patch + overlay used by scripts/build_aseprite_android.ps1.
if(ANDROID AND TARGET laf-os)
  set(_laf_android_sources
    ${CMAKE_CURRENT_LIST_DIR}/../os/android/system.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../os/android/window.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../os/android/event_queue.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../os/android/keys.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../os/android/screen.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../os/android/app_glue.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../os/skia/skia_window_android.cpp)
  target_sources(laf-os PRIVATE ${_laf_android_sources})
  target_link_libraries(laf-os android log)
endif()
