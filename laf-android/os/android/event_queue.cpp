// LAF Android backend
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "os/android/event_queue.h"

#include "os/android/window.h"
#include "os/event_queue.h"

#include <chrono>

namespace os {

// Defined in os/common/event_queue.cpp (as g_queue for every platform).
extern EventQueueImpl g_queue;

namespace {

EventQueueAndroid& queueInstance()
{
  return g_queue;
}

} // anonymous namespace

namespace android_bridge {

void pushNativeEvent(const NativeEvent& ev)
{
  queueInstance().pushNativeEvent(ev);
}

} // namespace android_bridge

EventQueueAndroid::EventQueueAndroid() {}

EventQueueAndroid::~EventQueueAndroid() {}

void EventQueueAndroid::queueEvent(const Event& ev)
{
  {
    const std::lock_guard lock(m_mutex);
    m_events.push_back(ev);
  }
  m_cv.notify_all();
}

void EventQueueAndroid::pushNativeEvent(const android_bridge::NativeEvent& ev)
{
  {
    const std::lock_guard lock(m_mutex);
    // Coalesce exact duplicate hover samples: stylus hover can fire at
    // the full stylus poll rate, and identical positions only cause
    // redundant brush-preview repaints.
    if (ev.kind == android_bridge::NativeKind::Input &&
        ev.inputType == AINPUT_EVENT_TYPE_MOTION &&
        (ev.action & AMOTION_EVENT_ACTION_MASK) == AMOTION_EVENT_ACTION_HOVER_MOVE &&
        !m_nativeEvents.empty()) {
      const android_bridge::NativeEvent& last = m_nativeEvents.back();
      if (last.kind == ev.kind && last.inputType == ev.inputType &&
          last.action == ev.action && last.x == ev.x && last.y == ev.y &&
          last.toolType == ev.toolType)
        return;
    }
    m_nativeEvents.push_back(ev);
  }
  m_cv.notify_all();
}

namespace {

void releaseWindowReference(const android_bridge::NativeEvent& ne)
{
  if (ne.ownsWindowReference && ne.window)
    ANativeWindow_release(ne.window);
}

} // namespace

bool EventQueueAndroid::tryPopNative(android_bridge::NativeEvent& out)
{
  const std::lock_guard lock(m_mutex);
  if (m_nativeEvents.empty())
    return false;
  out = m_nativeEvents.front();
  m_nativeEvents.pop_front();
  return true;
}

bool EventQueueAndroid::tryPopEvent(Event& out)
{
  const std::lock_guard lock(m_mutex);
  if (m_events.empty())
    return false;
  out = m_events.front();
  m_events.pop_front();
  return true;
}

bool EventQueueAndroid::isEmpty()
{
  const std::lock_guard lock(m_mutex);
  return m_events.empty() && m_nativeEvents.empty();
}

void EventQueueAndroid::clearEvents()
{
  std::deque<android_bridge::NativeEvent> dropped;
  {
    const std::lock_guard lock(m_mutex);
    m_events.clear();
    dropped.swap(m_nativeEvents);
  }
  for (const auto& ne : dropped)
    releaseWindowReference(ne);
}

void EventQueueAndroid::getEvent(Event& ev, double timeout)
{
  ev.setWindow(nullptr);

  const bool infinite = (timeout == kWithoutTimeout);
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                          std::chrono::duration<double>(timeout < 0.0 ? 0.0 : timeout));

  while (true) {
    // Convert pending native events first (worker thread), so surface
    // resizes/paints never race the UI thread. Bound the batch so a
    // continuous hover/touch stream cannot indefinitely postpone
    // delivery of already-converted events to the UI loop.
    android_bridge::NativeEvent ne;
    int converted = 0;
    while (converted < 64 && tryPopNative(ne)) {
      processNativeEvent(ne);
      releaseWindowReference(ne);
      ++converted;
    }

    if (WindowAndroid* w = WindowAndroid::activeWindow())
      w->tickPendingHoverLeave();

    if (tryPopEvent(ev))
      return;

    const auto now = std::chrono::steady_clock::now();
    if (!infinite && now >= deadline) {
      ev.setType(Event::None);
      return;
    }

    std::unique_lock lock(m_mutex);
    if (!m_nativeEvents.empty() || !m_events.empty())
      continue;
    if (infinite) {
      if (WindowAndroid* w = WindowAndroid::activeWindow(); w && w->hasPendingHoverLeave())
        m_cv.wait_for(lock, std::chrono::milliseconds(45));
      else
        m_cv.wait(lock);
    }
    else {
      m_cv.wait_for(lock, deadline - now);
    }
  }
}

void EventQueueAndroid::processNativeEvent(const android_bridge::NativeEvent& ne)
{
  WindowAndroid* window = WindowAndroid::activeWindow();

  switch (ne.kind) {
    case android_bridge::NativeKind::WindowCreated:
      if (window)
        window->applyNativeWindow(ne.window, ne.width, ne.height);
      break;

    case android_bridge::NativeKind::WindowResized:
      if (window)
        window->applyResize(ne.width, ne.height);
      break;

    case android_bridge::NativeKind::WindowDestroyed:
      if (window)
        window->applyNativeWindowDestroyed(ne.window);
      break;

    case android_bridge::NativeKind::WindowRedrawNeeded:
      if (window)
        window->invalidate();
      break;

    case android_bridge::NativeKind::FocusChanged:
      if (window) {
        if (ne.focus && !m_appFocused) {
          m_appFocused = true;
          Event ev;
          ev.setType(Event::AppEnter);
          queueEvent(ev);
        }
        Event ev;
        ev.setType(ne.focus ? Event::WindowEnter : Event::WindowLeave);
        ev.setWindow(AddRef(window));
        queueEvent(ev);
        if (!ne.focus)
          m_appFocused = false;
      }
      break;

    case android_bridge::NativeKind::ActivityResumed:
      if (window && !m_appFocused) {
        m_appFocused = true;
        Event ev;
        ev.setType(Event::AppEnter);
        queueEvent(ev);
        Event winEv;
        winEv.setType(Event::WindowEnter);
        winEv.setWindow(AddRef(window));
        queueEvent(winEv);
      }
      break;

    case android_bridge::NativeKind::ActivityPaused:
      if (window && m_appFocused) {
        Event ev;
        ev.setType(Event::WindowLeave);
        ev.setWindow(AddRef(window));
        queueEvent(ev);
        Event appEv;
        appEv.setType(Event::AppLeave);
        queueEvent(appEv);
        m_appFocused = false;
      }
      break;

    case android_bridge::NativeKind::ActivityDestroyed: {
      Event ev;
      ev.setType(Event::CloseWindow);
      if (window)
        ev.setWindow(AddRef(window));
      queueEvent(ev);
      break;
    }

    case android_bridge::NativeKind::Input:
      if (!window)
        break;
      if (ne.inputType == AINPUT_EVENT_TYPE_MOTION)
        window->processMotionEvent(ne);
      else if (ne.inputType == AINPUT_EVENT_TYPE_KEY)
        window->processKeyEvent(ne);
      break;

    case android_bridge::NativeKind::TextCommit:
      if (window && !ne.text.empty())
        window->processTextCommit(ne.text);
      break;

    case android_bridge::NativeKind::LeftInsetChanged:
      if (window)
        window->applyLeftInset(ne.width);
      break;

    case android_bridge::NativeKind::DropFiles:
      if (window && !ne.files.empty()) {
        Event ev;
        ev.setType(Event::DropFiles);
        ev.setWindow(AddRef(window));
        ev.setFiles(ne.files);
        queueEvent(ev);
      }
      break;
  }
}

} // namespace os
