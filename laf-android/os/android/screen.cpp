// LAF Android backend
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "os/android/screen.h"

#include "gfx/color_space.h"
#include "os/android/native_bridge.h"
#include "os/system.h"

namespace os {

gfx::Rect ScreenAndroid::bounds() const
{
  int w = 0, h = 0;
  android_bridge::windowSize(w, h);
  if (w <= 0 || h <= 0) {
    w = 1920;
    h = 1200;
  }
  return gfx::Rect(0, 0, w, h);
}

os::ColorSpaceRef ScreenAndroid::colorSpace() const
{
  if (auto system = System::instance())
    return system->makeColorSpace(gfx::ColorSpace::MakeSRGB());
  return nullptr;
}

} // namespace os
