// LAF Android backend
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifndef OS_ANDROID_KEYS_INCLUDED
#define OS_ANDROID_KEYS_INCLUDED
#pragma once

#include "os/keys.h"

#include <android/input.h>

namespace os {

// Maps an Android AKEYCODE_* to a laf KeyScancode (kKeyNil if unmapped).
KeyScancode android_keycode_to_scancode(int32_t keycode);

// Maps AMETA_* bits (AKeyEvent/AInputEvent meta state) to laf modifiers.
KeyModifiers android_meta_to_modifiers(int32_t metaState);

// Unicode character for a keycode+metaState pair. The NDK exposes no
// AKeyEvent_getUnicodeChar(), so this implements the US layout:
// letters follow Shift XOR CapsLock, digits/punctuation follow Shift.
int32_t android_keycode_to_unicode(int32_t keycode, int32_t metaState);

} // namespace os

#endif
