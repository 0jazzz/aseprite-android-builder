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

#define LAF_ANDROID_DOUBLE_CLICK_TIMEOUT 250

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

  m_leftInsetPx = std::max(0, android_bridge::leftInsetPx());
  ANativeWindow* window = nullptr;
  int w = 0, h = 0;
  if (android_bridge::waitForNativeWindow(10000, &window, w, h) && window) {
    // waitForNativeWindow() returns an owned reference.
    m_nativeWindow = window;
    const int32_t nw = ANativeWindow_getWidth(window);
    const int32_t nh = ANativeWindow_getHeight(window);
    if (nw > 0 && nh > 0)
      m_physicalSize = gfx::Size(nw, nh);
    else if (w > 0 && h > 0)
      m_physicalSize = gfx::Size(w, h);
    m_size = gfx::Size(std::max(64, m_physicalSize.w - m_leftInsetPx), m_physicalSize.h);
  }
  else {
    m_physicalSize = m_size;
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

  gfx::Size physSize(width, height);
  if (m_nativeWindow) {
    const int32_t nw = ANativeWindow_getWidth(m_nativeWindow);
    const int32_t nh = ANativeWindow_getHeight(m_nativeWindow);
    if (nw > 0 && nh > 0)
      physSize = gfx::Size(nw, nh);
  }
  if (physSize.w > 0 && physSize.h > 0) {
    m_physicalSize = physSize;
    m_leftInsetPx = std::max(0, android_bridge::leftInsetPx());
    const gfx::Size newSize(std::max(64, physSize.w - m_leftInsetPx), physSize.h);
    const bool sizeChanged = (newSize != m_size);
    m_size = newSize;
    if (sizeChanged || windowChanged) {
      onResize(m_size);
    }
    else {
      invalidate();
    }
  }
  else if (window) {
    invalidate();
  }
}

void WindowAndroid::applyResize(int width, int height)
{
  android_bridge::logInfo("applyResize: %dx%d (current %dx%d)", width, height, m_size.w, m_size.h);
  if (width <= 0 || height <= 0)
    return;
  m_physicalSize = gfx::Size(width, height);
  m_leftInsetPx = std::max(0, android_bridge::leftInsetPx());
  const gfx::Size newSize(std::max(64, width - m_leftInsetPx), height);
  if (newSize == m_size)
    return;
  m_size = newSize;
  onResize(m_size);
}

void WindowAndroid::applyLeftInset(int insetPx)
{
  const int clamped = std::max(0, insetPx);
  if (clamped == m_leftInsetPx)
    return;
  m_leftInsetPx = clamped;
  if (m_physicalSize.w > 0 && m_physicalSize.h > 0) {
    const gfx::Size newSize(std::max(64, m_physicalSize.w - m_leftInsetPx), m_physicalSize.h);
    if (newSize != m_size) {
      m_size = newSize;
      android_bridge::logInfo("applyLeftInset: inset=%d -> size=%dx%d",
                              m_leftInsetPx, m_size.w, m_size.h);
      onResize(m_size);
    }
  }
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
  const bool isFinger = (pointerType == PointerType::Touch);

  // Track stylus touch & hover proximity for palm rejection (both native UI & Java rail).
  if (isPen) {
    android_bridge::setLastInputWasFinger(false);
    m_lastStylusActiveTick = base::current_tick();
    if (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_MOVE) {
      m_stylusTouching = true;
      m_pendingHoverLeave = false;
    }
    else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
      m_stylusTouching = false;
    }
    else if (action == AMOTION_EVENT_ACTION_HOVER_ENTER || action == AMOTION_EVENT_ACTION_HOVER_MOVE) {
      m_stylusHovering = true;
      m_pendingHoverLeave = false;
    }
    else if (action == AMOTION_EVENT_ACTION_HOVER_EXIT || action == AMOTION_EVENT_ACTION_OUTSIDE) {
      m_stylusHovering = false;
    }
    android_bridge::setStylusProximityActive(m_stylusTouching || m_stylusHovering);
  }
  else if (isFinger) {
    android_bridge::setLastInputWasFinger(true);
    if (android_bridge::palmRejectOnHover()) {
      // Reject ALL finger/palm touches on canvas & UI while stylus is touching,
      // hovering, or within a 220ms post-lift grace period.
      const bool stylusRecent = (m_lastStylusActiveTick > 0) &&
                                (base::current_tick() - m_lastStylusActiveTick < 220);
      if (m_stylusTouching || m_stylusHovering || stylusRecent)
        return;
    }
  }
  else {
    android_bridge::setLastInputWasFinger(false);
  }

  // Ignore raw touches that land inside the reserved left Tablet icon rail.
  if (m_leftInsetPx > 0 && int(ne.x) < m_leftInsetPx && !m_touchPanning && !m_pinchActive && m_activeButton == Event::NoneButton)
    return;

  const int adjX = std::max(0, int(ne.x) - m_leftInsetPx);
  const int adjY = std::max(0, std::min(int(ne.y), m_size.h - 1));
  const gfx::Point pos(adjX / m_scale, adjY / m_scale);
  const int32_t combinedMeta = ne.metaState | android_bridge::stickyMetaState();
  const KeyModifiers modifiers = android_meta_to_modifiers(combinedMeta);

  if (auto system = SystemAndroid::instance())
    system->setMousePositionInternal(gfx::Point(adjX, adjY));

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

  auto emitCtrlKey = [&](KeyScancode key) {
    Event d;
    d.setType(Event::KeyDown);
    d.setScancode(key);
    d.setModifiers(kKeyCtrlModifier);
    queueEvent(d);
    Event u;
    u.setType(Event::KeyUp);
    u.setScancode(key);
    u.setModifiers(kKeyNoneModifier);
    queueEvent(u);
  };

  switch (action) {
    case AMOTION_EVENT_ACTION_DOWN: {
      m_multiTapMaxPointers = 1;
      m_multiTapStartTick = base::current_tick();
      m_multiTapStartX = ne.x;
      m_multiTapStartY = ne.y;
      m_multiTapMoved = false;

      // Stylus-only drawing mode: defer finger MouseDown until lift (tap)
      // or drag (smooth pan), so fingers click UI and pan/zoom without
      // ever leaving accidental paint strokes on the canvas.
      if (isFinger && android_bridge::stylusOnlyDraw()) {
        m_touchDeferred = true;
        m_touchPanning = false;
        m_touchStartPos = pos;
        m_touchPanLastX = ne.x;
        m_touchPanLastY = ne.y;
        m_touchPanAccumX = 0.0f;
        m_touchPanAccumY = 0.0f;
        m_lastMousePos = pos;
        m_hasLastMousePos = true;
        break;
      }

      m_touchDeferred = false;
      m_touchPanning = false;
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
      // Cancel any pending single-finger deferred tap/pan when a 2nd/3rd finger lands.
      m_touchDeferred = false;
      m_touchPanning = false;
      if (ne.pointerCount > m_multiTapMaxPointers)
        m_multiTapMaxPointers = ne.pointerCount;
      // Second finger landed: start pinch/pan tracking.
      const float dx = ne.x2 - ne.x;
      const float dy = ne.y2 - ne.y;
      m_pinchStartDist = std::sqrt(dx * dx + dy * dy);
      m_pinchRefDist = m_pinchStartDist;
      m_pinchActive = (m_pinchStartDist > 0.0f);
      m_panLastX = (ne.x + ne.x2) * 0.5f;
      m_panLastY = (ne.y + ne.y2) * 0.5f;
      m_panAccumY = 0.0f;
      m_panAccumX = 0.0f;

      // Move Aseprite's mouse_widget directly to the pinch midpoint BEFORE any
      // TouchMagnify or MouseWheel arrives, so pinching on the canvas NEVER
      // accidentally zooms the Color Palette or previously-focused panel!
      const gfx::Point midPos(
        std::max(0, int(m_panLastX) - m_leftInsetPx) / m_scale,
        std::max(0, std::min(int(m_panLastY), m_size.h - 1)) / m_scale);
      Event mv;
      fillEvent(mv);
      mv.setPosition(midPos);
      mv.setType(Event::MouseMove);
      mv.setPressure(0.0f);
      queueEvent(mv);
      m_lastMousePos = midPos;
      m_hasLastMousePos = true;
      break;
    }

    case AMOTION_EVENT_ACTION_POINTER_UP: {
      m_pinchActive = false;
      break;
    }

    case AMOTION_EVENT_ACTION_MOVE: {
      if (std::abs(ne.x - m_multiTapStartX) > 24.0f || std::abs(ne.y - m_multiTapStartY) > 24.0f)
        m_multiTapMoved = true;

      if (ne.pointerCount >= 2 && m_pinchActive) {
        const float dx = ne.x2 - ne.x;
        const float dy = ne.y2 - ne.y;
        const float dist = std::sqrt(dx * dx + dy * dy);
        const float midX = (ne.x + ne.x2) * 0.5f;
        const float midY = (ne.y + ne.y2) * 0.5f;
        const gfx::Point midPos(
          std::max(0, int(midX) - m_leftInsetPx) / m_scale,
          std::max(0, std::min(int(midY), m_size.h - 1)) / m_scale);

        // Smooth cumulative pinch-to-zoom: NEVER reset m_pinchRefDist until a
        // zoom step actually fires, so zero pinch motion is lost on 120-240Hz
        // displays and Aseprite's quantized Zoom::fromScale() steps cleanly!
        if (m_pinchRefDist > 12.0f && dist > 12.0f) {
          const float delta = (dist / m_pinchRefDist) - 1.0f;
          if (std::abs(delta) >= 0.11f) {
            m_multiTapMoved = true;
            const double mag = std::clamp(double(delta) * 2.1, -0.55, 1.05);
            Event ev;
            fillEvent(ev);
            ev.setType(Event::TouchMagnify);
            ev.setPosition(midPos);
            ev.setMagnification(mag);
            queueEvent(ev);
            m_pinchRefDist = dist;
          }
        }

        // True 1:1 logical-pixel 2-finger pan via preciseWheel.
        m_panAccumX += (midX - m_panLastX);
        m_panLastX = midX;
        m_panAccumY += (midY - m_panLastY);
        m_panLastY = midY;
        const int stepX = int(m_panAccumX / float(m_scale));
        const int stepY = int(m_panAccumY / float(m_scale));
        if (stepX != 0 || stepY != 0) {
          m_multiTapMoved = true;
          Event ev;
          fillEvent(ev);
          ev.setType(Event::MouseWheel);
          ev.setPosition(midPos);
          ev.setPreciseWheel(true);
          ev.setWheelDelta(gfx::Point(-stepX, -stepY));
          queueEvent(ev);
          m_panAccumX -= float(stepX * m_scale);
          m_panAccumY -= float(stepY * m_scale);
        }
        break;
      }

      // Stylus-only mode: single-finger drag pans canvas smoothly 1:1 without painting.
      if (m_touchDeferred) {
        if (!m_touchPanning) {
          const int dx = pos.x - m_touchStartPos.x;
          const int dy = pos.y - m_touchStartPos.y;
          if (dx * dx + dy * dy >= 100) { // >= 10 logical px
            m_touchPanning = true;
            // Ensure Aseprite's mouse_widget targets the canvas under the finger.
            Event mv;
            fillEvent(mv);
            mv.setType(Event::MouseMove);
            mv.setPressure(0.0f);
            queueEvent(mv);
          }
        }
        if (m_touchPanning) {
          m_touchPanAccumX += (ne.x - m_touchPanLastX);
          m_touchPanAccumY += (ne.y - m_touchPanLastY);
          const int stepX = int(m_touchPanAccumX / float(m_scale));
          const int stepY = int(m_touchPanAccumY / float(m_scale));
          if (stepX != 0 || stepY != 0) {
            Event ev;
            fillEvent(ev);
            ev.setType(Event::MouseWheel);
            ev.setPreciseWheel(true);
            ev.setWheelDelta(gfx::Point(-stepX, -stepY));
            queueEvent(ev);
            m_touchPanAccumX -= float(stepX * m_scale);
            m_touchPanAccumY -= float(stepY * m_scale);
          }
        }
        m_touchPanLastX = ne.x;
        m_touchPanLastY = ne.y;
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

      // Multi-finger quick tap: 2-finger Undo (Ctrl+Z), 3-finger Redo (Ctrl+Y).
      if (android_bridge::multiFingerUndo() && m_multiTapMaxPointers >= 2 && !m_multiTapMoved &&
          (base::current_tick() - m_multiTapStartTick) < 260) {
        if (m_multiTapMaxPointers == 2)
          emitCtrlKey(kKeyZ);
        else if (m_multiTapMaxPointers >= 3)
          emitCtrlKey(kKeyY);
        m_multiTapMaxPointers = 0;
        m_touchDeferred = false;
        m_touchPanning = false;
        m_activeButton = Event::NoneButton;
        break;
      }
      m_multiTapMaxPointers = 0;

      // Stylus-only mode: if finger lifted without panning, emit a clean UI tap!
      if (m_touchDeferred) {
        const bool wasPan = m_touchPanning;
        m_touchDeferred = false;
        m_touchPanning = false;
        if (!wasPan) {
          Event mv;
          fillEvent(mv);
          mv.setPosition(m_touchStartPos);
          mv.setType(Event::MouseMove);
          mv.setPressure(0.0f);
          queueEvent(mv);

          Event dn;
          fillEvent(dn);
          dn.setPosition(m_touchStartPos);
          dn.setType(Event::MouseDown);
          dn.setButton(Event::LeftButton);
          dn.setPressure(1.0f);
          handleDoubleClick(dn);
          queueEvent(dn);

          Event up;
          fillEvent(up);
          up.setPosition(m_touchStartPos);
          up.setType(Event::MouseUp);
          up.setButton(Event::LeftButton);
          up.setPressure(0.0f);
          queueEvent(up);
        }
        Event leave;
        fillEvent(leave);
        leave.setType(Event::MouseLeave);
        leave.setPressure(0.0f);
        queueEvent(leave);
        m_hasLastMousePos = false;
        break;
      }

      Event ev;
      fillEvent(ev);
      ev.setType(Event::MouseUp);
      ev.setButton(m_activeButton != Event::NoneButton ? m_activeButton
                                                       : buttonFromBits(ne.buttonState));
      m_activeButton = Event::NoneButton;
      queueEvent(ev);
      if (!isPen) {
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
      m_touchDeferred = false;
      m_touchPanning = false;
      m_multiTapMaxPointers = 0;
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
      // Android sends HOVER_EXIT both 1-5ms before ACTION_DOWN (touchdown) AND
      // when pulling the stylus out of hover range. Defer MouseLeave by 40ms:
      // if ACTION_DOWN arrives immediately, it cancels this (keeping ColorSelector
      // rock-solid); if the user pulled the stylus away, MouseLeave fires cleanly
      // and clears the brush preview from the canvas!
      m_pendingHoverLeave = true;
      m_hoverExitTick = base::current_tick();
      break;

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
      const bool isSecondary = (ne.actionButton & AMOTION_EVENT_BUTTON_STYLUS_SECONDARY) != 0;
      const int mapped = isSecondary ? android_bridge::stylusSecondaryAction()
                                     : android_bridge::stylusPrimaryAction();
      android_bridge::notifyStylusInputDetected(isSecondary ? "BARREL BTN 2 (BACK)" : "BARREL BTN 1 (FRONT)");
      m_activeStylusMappedAction = mapped;
      m_lastMousePos = pos;
      m_hasLastMousePos = true;
      triggerStylusMappedAction(mapped, true, pos, modifiers, pointerType);
      break;
    }

    case AMOTION_EVENT_ACTION_BUTTON_RELEASE: {
      const int mapped = m_activeStylusMappedAction >= 0
                           ? m_activeStylusMappedAction
                           : ((ne.actionButton & AMOTION_EVENT_BUTTON_STYLUS_SECONDARY)
                                ? android_bridge::stylusSecondaryAction()
                                : android_bridge::stylusPrimaryAction());
      m_activeStylusMappedAction = -1;
      triggerStylusMappedAction(mapped, false, pos, modifiers, pointerType);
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

void WindowAndroid::tickPendingHoverLeave()
{
  if (!m_pendingHoverLeave)
    return;
  if (m_stylusTouching || m_stylusHovering) {
    m_pendingHoverLeave = false;
    return;
  }
  if (base::current_tick() - m_hoverExitTick < 40)
    return;
  m_pendingHoverLeave = false;
  Event leave;
  leave.setType(Event::MouseLeave);
  leave.setPosition(m_lastMousePos);
  leave.setPointerType(PointerType::Pen);
  leave.setPressure(0.0f);
  queueEvent(leave);
  m_hasLastMousePos = false;
}

void WindowAndroid::triggerStylusMappedAction(int actionId,
                                              bool pressed,
                                              const gfx::Point& pos,
                                              KeyModifiers modifiers,
                                              PointerType pointerType)
{
  auto emitTapKey = [&](KeyScancode sc, KeyModifiers mods = kKeyNoneModifier) {
    Event d;
    d.setType(Event::KeyDown);
    d.setScancode(sc);
    d.setModifiers(mods);
    queueEvent(d);
    Event u;
    u.setType(Event::KeyUp);
    u.setScancode(sc);
    u.setModifiers(kKeyNoneModifier);
    queueEvent(u);
  };

  switch (actionId) {
    case 0: // BRUSH / ERASER toggle
      if (pressed) {
        m_stylusEraserToggle = !m_stylusEraserToggle;
        emitTapKey(m_stylusEraserToggle ? kKeyE : kKeyB);
      }
      break;

    case 1: { // EYEDROPPER (hold Alt)
      Event ev;
      ev.setType(pressed ? Event::KeyDown : Event::KeyUp);
      ev.setScancode(kKeyAlt);
      ev.setModifiers(pressed ? kKeyAltModifier : kKeyNoneModifier);
      queueEvent(ev);
      break;
    }

    case 2: // UNDO (Ctrl+Z)
      if (pressed)
        emitTapKey(kKeyZ, kKeyCtrlModifier);
      break;

    case 3: { // RIGHT CLICK
      Event ev;
      ev.setType(pressed ? Event::MouseDown : Event::MouseUp);
      ev.setPosition(pos);
      ev.setModifiers(modifiers);
      ev.setPointerType(pointerType);
      ev.setPressure(0.0f);
      ev.setButton(Event::RightButton);
      m_activeButton = pressed ? Event::RightButton : Event::NoneButton;
      queueEvent(ev);
      break;
    }

    case 4: { // PAN (hold Space)
      Event ev;
      ev.setType(pressed ? Event::KeyDown : Event::KeyUp);
      ev.setScancode(kKeySpace);
      ev.setModifiers(kKeyNoneModifier);
      queueEvent(ev);
      break;
    }

    default: // 5 = OFF
      break;
  }
}

void WindowAndroid::processKeyEvent(const android_bridge::NativeEvent& ne)
{
  // Android 14+ Stylus button & haptic double-tap keycodes:
  // 311 = KEYCODE_STYLUS_BUTTON_PRIMARY, 312 = SECONDARY, 313 = TERTIARY, 314 = TAIL (OnePlus haptic!)
  if (ne.keycode >= 311 && ne.keycode <= 314) {
    const bool down = (ne.action == AKEY_EVENT_ACTION_DOWN);
    const bool isSecondary = (ne.keycode == 312 || ne.keycode == 313);
    if (down) {
      const char* tag = (ne.keycode == 314) ? "HAPTIC / TAIL (314)"
                        : (ne.keycode == 311) ? "STYLUS BTN 1 (311)"
                        : (ne.keycode == 312) ? "STYLUS BTN 2 (312)"
                                              : "STYLUS BTN 3 (313)";
      android_bridge::notifyStylusInputDetected(tag);
    }
    const int mapped = isSecondary ? android_bridge::stylusSecondaryAction()
                                   : android_bridge::stylusPrimaryAction();
    triggerStylusMappedAction(mapped, down, m_lastMousePos, kKeyNoneModifier, PointerType::Pen);
    return;
  }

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
