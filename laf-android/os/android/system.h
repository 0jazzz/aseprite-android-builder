// LAF Android backend
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifndef OS_ANDROID_SYSTEM_INCLUDED
#define OS_ANDROID_SYSTEM_INCLUDED
#pragma once

#include "os/android/native_bridge.h"
#include "os/common/system.h"

#include <array>
#include <atomic>

namespace os {

class WindowAndroid;

// Android platform system. The SkiaSystem template derives from this
// class (see skia_system.h), exactly like SystemX11 on Linux. Only
// platform-specific behaviour lives here; Skia surface/window creation
// is provided by SkiaSystem/SkiaWindowAndroid.
class SystemAndroid : public CommonSystem {
public:
  static Ref<SystemAndroid> instance() { return Ref<SystemAndroid>(System::instance()); }

  ~SystemAndroid();

  bool isKeyPressed(KeyScancode scancode) override;
  void resetKeyPressed() override;
  int getUnicodeFromScancode(KeyScancode scancode) override;

  gfx::Point mousePosition() const override { return m_mousePosition; }
  void setMousePosition(const gfx::Point& screenPosition) override {}
  gfx::Color getColorFromScreen(const gfx::Point& screenPosition) const override
  {
    return gfx::ColorNone;
  }

  ScreenRef primaryScreen() override;
  void listScreens(ScreenList& screens) override;

  void setTextInput(bool state, const gfx::Point& screenCaretPos) override;

  // Called on the worker thread when a hardware/soft key event is
  // converted (from WindowAndroid::processKeyEvent).
  void setKeyState(KeyScancode scancode, bool pressed, int unicodeChar = 0);
  void setMousePositionInternal(const gfx::Point& position) { m_mousePosition = position; }
  bool textInput() const { return m_textInput; }
  void setTextInputState(bool state) { m_textInput = state; }

private:
  std::array<std::atomic<bool>, kKeyScancodes> m_keyPressed{};
  std::array<std::atomic<int>, kKeyScancodes> m_keyUnicode{};
  gfx::Point m_mousePosition;
  bool m_textInput = false;
};

} // namespace os

#endif
