// LAF Android backend
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifndef OS_ANDROID_WINDOW_INCLUDED
#define OS_ANDROID_WINDOW_INCLUDED
#pragma once

#include "base/time.h"
#include "gfx/point.h"
#include "gfx/size.h"
#include "os/android/native_bridge.h"
#include "os/color_space.h"
#include "os/event.h"
#include "os/native_cursor.h"
#include "os/screen.h"
#include "os/surface_list.h"
#include "os/window.h"

#include <string>

namespace os {

class WindowSpec;

// The single fullscreen Android window, backed by the ANativeWindow
// delivered by NativeActivity. Mirrors WindowX11's role: it owns the
// scale/mouse state and converts native events (pumped on the worker
// thread by EventQueueAndroid) into os::Event objects.
class WindowAndroid : public Window {
public:
  WindowAndroid(const WindowSpec& spec);
  ~WindowAndroid() override;

  // Only one OS window exists on Android; makeWindow() returns this
  // same window for every request after the first.
  static WindowAndroid* activeWindow();
  static WindowAndroid* createOrGetWindow(const WindowSpec& spec);

  os::ScreenRef screen() const override;
  os::ColorSpaceRef colorSpace() const override;

  int scale() const override { return m_scale; }
  void setScale(int scale) override;

  bool isVisible() const override { return m_visible; }
  void setVisible(bool visible) override { m_visible = visible; }

  void activate() override {}
  void maximize() override {}
  void minimize() override {}
  bool isMaximized() const override { return true; }
  bool isMinimized() const override { return false; }
  bool isTransparent() const override { return m_transparent; }

  bool isFullscreen() const override { return true; }
  void setFullscreen(bool state) override {}

  void setTitle(const std::string& title) override { m_title = title; }
  void setIcons(const SurfaceList& icons) override {}

  gfx::Rect frame() const override { return gfx::Rect(0, 0, m_size.w, m_size.h); }
  void setFrame(const gfx::Rect& bounds) override {}
  gfx::Rect contentRect() const override { return frame(); }
  gfx::Rect restoredFrame() const override { return frame(); }
  std::string title() const override { return m_title; }

  gfx::Size clientSize() const { return m_size; }
  void captureMouse() override {}
  void releaseMouse() override {}
  void setMousePosition(const gfx::Point& position) override {}
  void invalidateRegion(const gfx::Region& rgn) override;
  bool setCursor(NativeCursor cursor) override;
  bool setCursor(const CursorRef& cursor) override;

  void performWindowAction(WindowAction action, const Event* event) override {}

  NativeHandle nativeHandle() const override { return (NativeHandle)m_nativeWindow; }

  void setTextInput(bool state, const gfx::Point& screenCaretPos = {});

  // Native event application, all called on the worker thread from
  // EventQueueAndroid::processNativeEvent().
  void applyNativeWindow(ANativeWindow* window, int width, int height);
  void applyResize(int width, int height);
  void applyLeftInset(int insetPx);
  void applyNativeWindowDestroyed(ANativeWindow* window);
  void processMotionEvent(const android_bridge::NativeEvent& ne);
  void processKeyEvent(const android_bridge::NativeEvent& ne);
  void processTextCommit(const std::string& utf8);
  void tickPendingHoverLeave();
  bool hasPendingHoverLeave() const { return m_pendingHoverLeave; }

  ANativeWindow* nativeWindow() const { return m_nativeWindow; }

protected:
  virtual void onPaint(const gfx::Rect& rc) = 0;
  virtual void onResize(const gfx::Size& sz) = 0;

private:
  bool isDoubleClickEvent(const Event& event) const;
  void handleDoubleClick(Event& ev);

  static WindowAndroid* s_activeWindow;

  int m_scale;
  gfx::Size m_physicalSize;
  gfx::Size m_size;
  int m_leftInsetPx = 0;
  ANativeWindow* m_nativeWindow = nullptr;
  std::string m_title;
  bool m_visible = true;
  bool m_transparent = false;
  gfx::Point m_lastMousePos;
  bool m_hasLastMousePos = false;

  // Double-click detection (same heuristics as WindowX11)
  Event::MouseButton m_doubleClickButton = Event::NoneButton;
  base::tick_t m_doubleClickTick = 0;
  gfx::Point m_doubleClickStartPos;
  static const int kDoubleClickThreshold = 6;

  // Button that started the current contact/barrel-button gesture.
  // Android does not keep stylus side-button bits set on release, so
  // MouseUp must reuse the button captured at MouseDown.
  Event::MouseButton m_activeButton = Event::NoneButton;

  // Stylus-only drawing mode: single-finger tap clicks UI, drag pans canvas
  bool m_touchDeferred = false;
  bool m_touchPanning = false;
  gfx::Point m_touchStartPos;
  float m_touchPanLastX = 0.0f;
  float m_touchPanLastY = 0.0f;
  float m_touchPanAccumX = 0.0f;
  float m_touchPanAccumY = 0.0f;

  // Multi-finger quick tap (2-finger Undo, 3-finger Redo)
  int m_multiTapMaxPointers = 0;
  base::tick_t m_multiTapStartTick = 0;
  float m_multiTapStartX = 0.0f;
  float m_multiTapStartY = 0.0f;
  bool m_multiTapMoved = false;

  // Multi-touch pinch/pan tracking
  bool m_pinchActive = false;
  float m_pinchStartDist = 0.0f;
  float m_pinchRefDist = 0.0f;
  float m_panLastX = 0.0f;
  float m_panLastY = 0.0f;
  float m_panAccumX = 0.0f;
  float m_panAccumY = 0.0f;

  // Stylus hover/touch proximity palm rejection & button mapping
  bool m_stylusTouching = false;
  bool m_stylusHovering = false;
  bool m_pendingHoverLeave = false;
  base::tick_t m_hoverExitTick = 0;
  base::tick_t m_lastStylusActiveTick = 0;
  bool m_stylusEraserToggle = false;
  int m_activeStylusMappedAction = -1;

  void triggerStylusMappedAction(int actionId,
                                 bool pressed,
                                 const gfx::Point& pos,
                                 KeyModifiers modifiers,
                                 PointerType pointerType);
};

} // namespace os

#endif
