// LAF Android backend
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifndef OS_ANDROID_APP_GLUE_INCLUDED
#define OS_ANDROID_APP_GLUE_INCLUDED
#pragma once

#include <android/native_activity.h>

extern "C" {

// Entry point called by android.app.NativeActivity (the
// android.app.lib_name meta-data points at libaseprite.so, so the
// framework dlsym()s this symbol).
extern void ANativeActivity_onCreate(ANativeActivity* activity,
                                     void* savedState,
                                     size_t savedStateSize);

} // extern "C"

#endif
