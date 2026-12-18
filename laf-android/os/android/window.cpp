// LAF Android backend
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "os/android/window.h"

#include "gfx/color_space.h"
#include "gfx/rect.h"
#include "gfx/region.h"
#include "os/android/keys.h"
#include "os/android/system.h"
#include "os/event_queue.h"
#include "os/system.h"
#include "os/window_spec.h"

#include <algorithm>
#include <cmath>

#define LAF_ANDROID_DOUBLE_CLICK_TIMEOUT 300

namespace os {

// static
WindowAndroid* WindowAndroid::s_activeWindow = nullptr;

WindowAndroid* WindowAndroid::activeWindow()
{
  return s_activeWindow;
}

WindowAndroid* WindowAndroid::createOrGetWindow(const WindowSpec& spec)
{
  (void)spec;
  return s_activeWindow;
}

WindowAndroid::WindowAndroid(const WindowSpec& spec)
  : m_scale(std::max(1, spec.scale()))
  , m_transparent(spec.transparent())
{
  // Initial size: the spec is only a fallback. The real size always
  // comes from the ANativeWindow delivered by NativeActivity.
  if (!spec.contentRect().isEmpty())
    m_size = spec.contentRect().size();
  else if (!spec.frame().isEmpty())
    m_size = spec.frame().size();

  ANativeWindow* window = nullptr;
  int w = 0, h = 0;
  if (android_bridge::waitForNativeWindow(10000, &window, w, h) && window) {
    // waitForNativeWindow() returns an owned reference.
    m_nativeWindow = window;
    const int32_t nw = ANativeWindow_getWidth(window);
    const int32_t nh = ANativeWindow_getHeight(window);
    if (nw > 0 && nh > 0)
      m_size = gfx::Size(nw, nh);
    else if (w > 0 && h > 0)
      m_size = gfx::Size(w, h);
  }

  android_bridge::logInfo("WindowAndroid ctor: specScale=%d size=%dx%d native=%p",
                          spec.scale(),
                          m_size.w,
                          m_size.h,
                          (void*)m_nativeWindow);
  s_activeWindow = this;
}

WindowAndroid::~WindowAndroid()
{
  if (s_activeWindow == this)
    s_activeWindow = nullptr;
  if (m_nativeWindow) {
    ANativeWindow_release(m_nativeWindow);
    m_nativeWindow = nullptr;
  }
}

os::ScreenRef WindowAndroid::screen() const
{
  if (auto system = System::instance())
    return system->primaryScreen();
  return nullptr;
}

os::ColorSpaceRef WindowAndroid::colorSpace() const
{
  if (auto cs = Window::colorSpace())
    return cs;
  if (auto system = System::instance())
    return system->makeColorSpace(gfx::ColorSpace::MakeSRGB());
  return nullptr;
}

void WindowAndroid::setScale(int scale)
{
  m_scale = std::max(1, scale);
  onResize(clientSize());
}

void WindowAndroid::invalidateRegion(const gfx::Region& rgn)
{
  const gfx::Rect bounds = rgn.bounds();
  onPaint(gfx::Rect(bounds.x * m_scale, bounds.y * m_scale, bounds.w * m_scale, bounds.h * m_scale));
}

bool WindowAndroid::setCursor(NativeCursor cursor)
{
  // Android has no persistent mouse cursor (touch/stylus hover has
  // none either). Accept and ignore every cursor request.
  (void)cursor;
  return true;
}

bool WindowAndroid::setCursor(const CursorRef& cursor)
{
  if (!cursor)
    return setCursor(NativeCursor::Hidden);
  return true;
}

void WindowAndroid::setTextInput(bool state, const gfx::Point& screenCaretPos)
{
  (void)screenCaretPos;
  android_bridge::setSoftKeyboardVisible(state);
  if (auto system = SystemAndroid::instance())
    system->setTextInputState(state);
}

void WindowAndroid::applyNativeWindow(ANativeWindow* window, int width, int height)
{
  android_bridge::logInfo("applyNativeWindow: %p %dx%d (current %dx%d scale=%d)",
                          (void*)window, width, height, m_size.w, m_size.h, m_scale);
  ANativeWindow* previousWindow = m_nativeWindow;
  const bool windowChanged = (previousWindow != window);
  // Acquire the replacement before releasing the previous surface. Apart
  // from being safe for duplicate callbacks, this keeps the object alive
  // while the UI thread advances through its own lifecycle callbacks.
  if (window)
    ANativeWindow_acquire(window);
  m_nativeWindow = window;
  if (previousWindow)
    ANativeWindow_release(previousWindow);

  gfx::Size newSize(width, height);
  if (m_nativeWindow) {
    const int32_t nw = ANativeWindow_getWidth(m_nativeWindow);
    const int32_t nh = ANativeWindow_getHeight(m_nativeWindow);
    if (nw > 0 && nh > 0)
      newSize = gfx::Size(nw, nh);
  }
  if (newSize.w > 0 && newSize.h > 0) {
    const bool sizeChanged = (newSize != m_size);
    m_size = newSize;
    if (sizeChanged || windowChanged) {
      // Run the normal resize/configuration path once. In particular do
      // not fake a 1x1 size: that destroys and recreates the Skia surface
      // twice and produces blank frames on surface re-creation.
      onResize(m_size);
    }
    else {
      invalidate();
    }
  }
  else if (window) {
    // A new native surface with temporarily unknown dimensions still
    // needs a complete repaint using the existing logical size.
    invalidate();
  }
}

void WindowAndroid::applyResize(int width, int height)
{
  android_bridge::logInfo("applyResize: %dx%d (current %dx%d)", width, height, m_size.w, m_size.h);
  gfx::Size newSize(width, height);
  if (newSize.w <= 0 || newSize.h <= 0 || newSize == m_size)
    return;
  m_size = newSize;
  onResize(m_size);
}

void WindowAndroid::applyNativeWindowDestroyed(ANativeWindow* window)
{
  // Ignore a delayed destruction event for an older surface generation.
  if (m_nativeWindow && m_nativeWindow == window) {
    ANativeWindow_release(m_nativeWindow);
    m_nativeWindow = nullptr;
  }
}

bool WindowAndroid::isDoubleClickEvent(const Event& event) const
{
  const gfx::Point currentPos = event.position();
  return (m_doubleClickButton == event.button() &&
          base::current_tick() - m_doubleClickTick < LAF_ANDROID_DOUBLE_CLICK_TIMEOUT &&
          std::abs(currentPos.x - m_doubleClickStartPos.x) < kDoubleClickThreshold &&
          std::abs(currentPos.y - m_doubleClickStartPos.y) < kDoubleClickThreshold);
}

void WindowAndroid::handleDoubleClick(Event& ev)
{
  if (ev.type() == Event::MouseDown) {
    if (isDoubleClickEvent(ev)) {
      ev.setType(Event::MouseDoubleClick);
      m_doubleClickButton = Event::NoneButton;
    }
    else {
      m_doubleClickButton = ev.button();
      m_doubleClickTick = base::current_tick();
      m_doubleClickStartPos = ev.position();
    }
  }
}

namespace {

PointerType to_pointer_type(int32_t toolType)
{
  switch (toolType) {
    case AMOTION_EVENT_TOOL_TYPE_STYLUS: return PointerType::Pen;
    case AMOTION_EVENT_TOOL_TYPE_ERASER: return PointerType::Eraser;
    case AMOTION_EVENT_TOOL_TYPE_MOUSE: return PointerType::Mouse;
    case AMOTION_EVENT_TOOL_TYPE_FINGER: return PointerType::Touch;
    default: return PointerType::Mouse;
  }
}

} // anonymous namespace

void WindowAndroid::processMotionEvent(const android_bridge::NativeEvent& ne)
{
  static int motionCount = 0;
  if (++motionCount <= 10) {
    const int32_t act = ne.action & AMOTION_EVENT_ACTION_MASK;
    android_bridge::logInfo("motion #%d action=%d x=%.0f y=%.0f tool=%d ptrs=%d pressure=%.2f",
                            motionCount, act, ne.x, ne.y, ne.toolType, ne.pointerCount, ne.pressure);
  }
  const int32_t action = ne.action & AMOTION_EVENT_ACTION_MASK;
  const PointerType pointerType = to_pointer_type(ne.toolType);
  const bool isPen = (pointerType == PointerType::Pen || pointerType == PointerType::Eraser);
  const gfx::Point pos(int(ne.x) / m_scale, int(ne.y) / m_scale);
  const KeyModifiers modifiers = android_meta_to_modifiers(ne.metaState);

  if (auto system = SystemAndroid::instance())
    system->setMousePositionInternal(gfx::Point(int(ne.x), int(ne.y)));

  float pressure = ne.pressure;
  if (!isPen)
    pressure = (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL)
                 ? 0.0f
                 : 1.0f;
  else if (pressure <= 0.0f && action == AMOTION_EVENT_ACTION_DOWN)
    pressure = 0.5f;

  auto fillEvent = [&](Event& ev) {
    ev.setModifiers(modifiers);
    ev.setPosition(pos);
    ev.setPointerType(pointerType);
    ev.setPressure(pressure);
  };

  // Stylus side buttons: primary = right click, secondary = middle.
  auto buttonFromBits = [](int32_t bits) {
    if (bits & AMOTION_EVENT_BUTTON_STYLUS_PRIMARY)
      return Event::RightButton;
    if (bits & AMOTION_EVENT_BUTTON_STYLUS_SECONDARY)
      return Event::MiddleButton;
    return Event::LeftButton;
  };

  switch (action) {
    case AMOTION_EVENT_ACTION_DOWN: {
      // Aseprite's mouse routing tracks the widget under the mouse
      // on MouseMove; a bare touch DOWN (no prior move, as produced
      // by taps/synthetic input) would otherwise be dropped. Emit
      // the move first, like a real mouse entering the window.
      {
        Event moveEv;
        fillEvent(moveEv);
        moveEv.setType(Event::MouseMove);
        moveEv.setPressure(0.0f);
        queueEvent(moveEv);
      }
      Event ev;
      fillEvent(ev);
      ev.setType(Event::MouseDown);
      ev.setButton(buttonFromBits(ne.buttonState));
      m_activeButton = ev.button();
      m_lastMousePos = pos;
      m_hasLastMousePos = true;
      handleDoubleClick(ev);
      queueEvent(ev);
      break;
    }

    case AMOTION_EVENT_ACTION_POINTER_DOWN: {
      // Second finger landed: start pinch/pan tracking.
      const float dx = ne.x2 - ne.x;
      const float dy = ne.y2 - ne.y;
      m_pinchStartDist = std::sqrt(dx * dx + dy * dy);
      m_pinchLastDist = m_pinchStartDist;
      m_pinchActive = (m_pinchStartDist > 0.0f);
      m_panLastX = (ne.x + ne.x2) * 0.5f;
      m_panLastY = (ne.y + ne.y2) * 0.5f;
      m_panAccumY = 0.0f;
      m_panAccumX = 0.0f;
      break;
    }

    case AMOTION_EVENT_ACTION_POINTER_UP: {
      m_pinchActive = false;
      break;
    }

    case AMOTION_EVENT_ACTION_MOVE: {
      if (ne.pointerCount >= 2 && m_pinchActive) {
        const float dx = ne.x2 - ne.x;
        const float dy = ne.y2 - ne.y;
        const float dist = std::sqrt(dx * dx + dy * dy);
        const float midX = (ne.x + ne.x2) * 0.5f;
        const float midY = (ne.y + ne.y2) * 0.5f;

        // Aseprite treats magnification as a delta (zoom *= 1 + delta),
        // so report the change since the previous move, not since the
        // gesture start. Sending the start-relative ratio here made an
        // unmoved pinch double the zoom and then compound every move.
        if (m_pinchLastDist > 0.0f && dist > 0.0f) {
          const float delta = dist / m_pinchLastDist - 1.0f;
          if (std::abs(delta) > 0.001f) {
            Event ev;
            fillEvent(ev);
            ev.setType(Event::TouchMagnify);
            ev.setPosition(gfx::Point(int(midX) / m_scale, int(midY) / m_scale));
            ev.setMagnification(delta);
            queueEvent(ev);
          }
        }
        m_pinchLastDist = dist;

        m_panAccumX += (midX - m_panLastX);
        m_panLastX = midX;
        m_panAccumY += (midY - m_panLastY);
        m_panLastY = midY;
        const float threshold = 48.0f; // device pixels per wheel notch
        const gfx::Point midPos(int(midX) / m_scale, int(midY) / m_scale);
        while (m_panAccumY >= threshold || m_panAccumY <= -threshold) {
          Event ev;
          fillEvent(ev);
          ev.setType(Event::MouseWheel);
          ev.setPosition(midPos);
          ev.setPreciseWheel(true);
          ev.setWheelDelta(gfx::Point(0, m_panAccumY > 0 ? 1 : -1));
          queueEvent(ev);
          m_panAccumY += (m_panAccumY > 0 ? -threshold : threshold);
        }
        while (m_panAccumX >= threshold || m_panAccumX <= -threshold) {
          Event ev;
          fillEvent(ev);
          ev.setType(Event::MouseWheel);
          ev.setPosition(midPos);
          ev.setPreciseWheel(true);
          ev.setWheelDelta(gfx::Point(m_panAccumX > 0 ? 1 : -1, 0));
          queueEvent(ev);
          m_panAccumX += (m_panAccumX > 0 ? -threshold : threshold);
        }
        break;
      }

      if (m_hasLastMousePos && m_lastMousePos == pos && !isPen)
        break;
      m_lastMousePos = pos;
      m_hasLastMousePos = true;

      Event ev;
      fillEvent(ev);
      ev.setType(Event::MouseMove);
      queueEvent(ev);
      break;
    }

    case AMOTION_EVENT_ACTION_UP: {
      if (ne.pointerCount <= 1)
        m_pinchActive = false;
      Event ev;
      fillEvent(ev);
      ev.setType(Event::MouseUp);
      // Reuse the button from MouseDown: Android clears stylus
      // side-button bits by the time the release arrives.
      ev.setButton(m_activeButton != Event::NoneButton ? m_activeButton
                                                       : buttonFromBits(ne.buttonState));
      m_activeButton = Event::NoneButton;
      queueEvent(ev);
      if (!isPen) {
        // A finger/mouse contact has no hover trail: leave the window
        // so widgets don't keep a stale hover/brush preview.
        Event leave;
        fillEvent(leave);
        leave.setType(Event::MouseLeave);
        leave.setPressure(0.0f);
        queueEvent(leave);
        m_hasLastMousePos = false;
      }
      else {
        m_lastMousePos = pos;
        m_hasLastMousePos = true;
      }
      break;
    }

    case AMOTION_EVENT_ACTION_CANCEL: {
      m_pinchActive = false;
      Event ev;
      fillEvent(ev);
      ev.setType(Event::MouseUp);
      ev.setButton(m_activeButton != Event::NoneButton ? m_activeButton
                                                       : Event::LeftButton);
      m_activeButton = Event::NoneButton;
      queueEvent(ev);
      Event leave;
      fillEvent(leave);
      leave.setType(Event::MouseLeave);
      leave.setPressure(0.0f);
      queueEvent(leave);
      m_hasLastMousePos = false;
      break;
    }

    case AMOTION_EVENT_ACTION_HOVER_ENTER: {
      {
        Event enter;
        fillEvent(enter);
        enter.setType(Event::MouseEnter);
        enter.setPressure(0.0f);
        queueEvent(enter);
      }
      if (!(m_hasLastMousePos && m_lastMousePos == pos)) {
        Event ev;
        fillEvent(ev);
        ev.setType(Event::MouseMove);
        ev.setPressure(0.0f);
        queueEvent(ev);
      }
      m_lastMousePos = pos;
      m_hasLastMousePos = true;
      break;
    }

    case AMOTION_EVENT_ACTION_HOVER_EXIT:
    case AMOTION_EVENT_ACTION_OUTSIDE: {
      Event leave;
      fillEvent(leave);
      leave.setType(Event::MouseLeave);
      leave.setPressure(0.0f);
      queueEvent(leave);
      m_hasLastMousePos = false;
      m_pinchActive = false;
      break;
    }

    case AMOTION_EVENT_ACTION_BUTTON_PRESS: {
      // Stylus barrel button pressed (possibly while hovering).
      Event ev;
      fillEvent(ev);
      ev.setType(Event::MouseDown);
      ev.setPressure(0.0f);
      ev.setButton(buttonFromBits(ne.actionButton));
      m_activeButton = ev.button();
      m_lastMousePos = pos;
      m_hasLastMousePos = true;
      queueEvent(ev);
      break;
    }

    case AMOTION_EVENT_ACTION_BUTTON_RELEASE: {
      Event ev;
      fillEvent(ev);
      ev.setType(Event::MouseUp);
      ev.setPressure(0.0f);
      ev.setButton(m_activeButton != Event::NoneButton ? m_activeButton
                                                       : buttonFromBits(ne.actionButton));
      m_activeButton = Event::NoneButton;
      queueEvent(ev);
      break;
    }

    case AMOTION_EVENT_ACTION_HOVER_MOVE: {
      if (m_hasLastMousePos && m_lastMousePos == pos)
        break;
      m_lastMousePos = pos;
      m_hasLastMousePos = true;
      Event ev;
      fillEvent(ev);
      ev.setType(Event::MouseMove);
      ev.setPressure(0.0f);
      queueEvent(ev);
      break;
    }

    case AMOTION_EVENT_ACTION_SCROLL: {
      Event ev;
      fillEvent(ev);
      ev.setType(Event::MouseWheel);
      // Android reports +1 for a wheel notch away from the user,
      // which is -1 in laf wheel deltas (see WindowX11 Button4).
      ev.setWheelDelta(gfx::Point(int(std::lround(ne.hscroll)), int(-std::lround(ne.vscroll))));
      queueEvent(ev);
      break;
    }

    default:
      break;
  }
}

void WindowAndroid::processKeyEvent(const android_bridge::NativeEvent& ne)
{
  const KeyScancode scancode = android_keycode_to_scancode(ne.keycode);
  if (scancode == kKeyNil && ne.unicodeChar < 32)
    return;

  const bool down = (ne.action == AKEY_EVENT_ACTION_DOWN);
  KeyModifiers modifiers = android_meta_to_modifiers(ne.metaState);
  switch (scancode) {
    case kKeyLShift:
    case kKeyRShift:
      if (down) modifiers |= kKeyShiftModifier; else modifiers &= ~kKeyShiftModifier;
      break;
    case kKeyLControl:
    case kKeyRControl:
      if (down) modifiers |= kKeyCtrlModifier; else modifiers &= ~kKeyCtrlModifier;
      break;
    case kKeyAlt:
    case kKeyAltGr:
      if (down) modifiers |= kKeyAltModifier; else modifiers &= ~kKeyAltModifier;
      break;
    default:
      break;
  }

  if (scancode != kKeyNil) {
    if (auto system = SystemAndroid::instance())
      system->setKeyState(scancode, down, down ? ne.unicodeChar : 0);
  }

  Event ev;
  ev.setType(down ? Event::KeyDown : Event::KeyUp);
  ev.setScancode(scancode);
  ev.setModifiers(modifiers);
  if (down) {
    ev.setUnicodeChar(base::codepoint_t(ne.unicodeChar));
    ev.setRepeat(ne.repeatCount > 0 ? 1 : 0);
  }
  queueEvent(ev);
}

void WindowAndroid::processTextCommit(const std::string& utf8)
{
  const auto* p = reinterpret_cast<const unsigned char*>(utf8.data());
  const auto* end = p + utf8.size();
  while (p < end) {
    uint32_t cp = 0;
    if (*p < 0x80) {
      cp = *p++;
    }
    else if ((*p & 0xE0) == 0xC0 && p + 1 < end) {
      cp = ((uint32_t(p[0] & 0x1F) << 6) | uint32_t(p[1] & 0x3F));
      p += 2;
    }
    else if ((*p & 0xF0) == 0xE0 && p + 2 < end) {
      cp = ((uint32_t(p[0] & 0x0F) << 12) | (uint32_t(p[1] & 0x3F) << 6) | uint32_t(p[2] & 0x3F));
      p += 3;
    }
    else if ((*p & 0xF8) == 0xF0 && p + 3 < end) {
      cp = ((uint32_t(p[0] & 0x07) << 18) | (uint32_t(p[1] & 0x3F) << 12) |
            (uint32_t(p[2] & 0x3F) << 6) | uint32_t(p[3] & 0x3F));
      p += 4;
    }
    else {
      ++p;
      continue;
    }

    KeyScancode sc = kKeyNil;
    if (cp == '\n' || cp == '\r') {
      sc = kKeyEnter;
      cp = '\n';
    }
    else if (cp == '\t') {
      sc = kKeyTab;
    }
    else if (cp == ' ') {
      sc = kKeySpace;
    }
    else if (cp >= 'a' && cp <= 'z') {
      sc = KeyScancode(kKeyA + (cp - 'a'));
    }
    else if (cp >= 'A' && cp <= 'Z') {
      sc = KeyScancode(kKeyA + (cp - 'A'));
    }
    else if (cp >= '0' && cp <= '9') {
      sc = KeyScancode(kKey0 + (cp - '0'));
    }
    else if (cp < 32) {
      continue;
    }

    Event down;
    down.setType(Event::KeyDown);
    down.setScancode(sc);
    down.setModifiers(kKeyNoneModifier);
    down.setUnicodeChar(base::codepoint_t(cp));
    queueEvent(down);

    Event up;
    up.setType(Event::KeyUp);
    up.setScancode(sc);
    up.setModifiers(kKeyNoneModifier);
    queueEvent(up);
  }
}

} // namespace os
