// LAF Android backend
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifndef OS_ANDROID_SCREEN_INCLUDED
#define OS_ANDROID_SCREEN_INCLUDED
#pragma once

#include "os/screen.h"

namespace os {

// The single fullscreen display of the Android device. Bounds come
// from the ANativeWindow, so rotation/resize is tracked live.
class ScreenAndroid : public Screen {
public:
  bool isPrimary() const override { return true; }
  gfx::Rect bounds() const override;
  gfx::Rect workarea() const override { return bounds(); }
  os::ColorSpaceRef colorSpace() const override;
  void* nativeHandle() const override { return nullptr; }
};

} // namespace os

#endif
