// LAF Android backend
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "os/android/system.h"

#include "os/android/screen.h"
#include "os/android/window.h"

namespace os {

SystemAndroid::~SystemAndroid()
{
  destroyInstance();
}

bool SystemAndroid::isKeyPressed(KeyScancode scancode)
{
  if (scancode < 0 || scancode >= kKeyScancodes)
    return false;
  return m_keyPressed[size_t(scancode)].load(std::memory_order_relaxed);
}

void SystemAndroid::resetKeyPressed()
{
  for (auto& pressed : m_keyPressed)
    pressed.store(false, std::memory_order_relaxed);
}

int SystemAndroid::getUnicodeFromScancode(KeyScancode scancode)
{
  if (scancode < 0 || scancode >= kKeyScancodes)
    return 0;
  return m_keyUnicode[size_t(scancode)].load(std::memory_order_relaxed);
}

void SystemAndroid::setKeyState(KeyScancode scancode, bool pressed, int unicodeChar)
{
  if (scancode < 0 || scancode >= kKeyScancodes)
    return;
  m_keyPressed[size_t(scancode)].store(pressed, std::memory_order_relaxed);
  if (unicodeChar != 0)
    m_keyUnicode[size_t(scancode)].store(unicodeChar, std::memory_order_relaxed);
}

ScreenRef SystemAndroid::primaryScreen()
{
  return make_ref<ScreenAndroid>();
}

void SystemAndroid::listScreens(ScreenList& screens)
{
  screens.push_back(make_ref<ScreenAndroid>());
}

void SystemAndroid::setTextInput(bool state, const gfx::Point& screenCaretPos)
{
  // Note: SkiaSystem::setTextInput() forwards to the default window
  // (WindowAndroid::setTextInput), which toggles the soft keyboard.
  // Keeping the flag here too lets the event queue know that key
  // repeats are meaningful text input, like WindowX11::textInput().
  m_textInput = state;
  (void)screenCaretPos;
}

} // namespace os
