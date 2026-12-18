// LAF Android backend
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifndef OS_ANDROID_EVENT_QUEUE_INCLUDED
#define OS_ANDROID_EVENT_QUEUE_INCLUDED
#pragma once

#include "os/android/native_bridge.h"
#include "os/event.h"
#include "os/event_queue.h"

#include <condition_variable>
#include <deque>
#include <mutex>

namespace os {

// Android event queue. Native events arrive on the Android UI thread
// (see app_glue.cpp) and are converted to os::Event objects here, on
// the application worker thread, mirroring EventQueueX11.
class EventQueueAndroid : public EventQueue {
public:
  EventQueueAndroid();
  ~EventQueueAndroid() override;

  void queueEvent(const Event& ev) override;
  void getEvent(Event& ev, double timeout) override;
  void clearEvents() override;

  // Producer side (Android UI thread, via android_bridge).
  void pushNativeEvent(const android_bridge::NativeEvent& ev);

  bool isEmpty();

private:
  bool tryPopNative(android_bridge::NativeEvent& out);
  bool tryPopEvent(Event& out);
  void processNativeEvent(const android_bridge::NativeEvent& ne);

  std::mutex m_mutex;
  std::condition_variable m_cv;
  std::deque<android_bridge::NativeEvent> m_nativeEvents;
  std::deque<Event> m_events;
  bool m_appFocused = false;
};

using EventQueueImpl = EventQueueAndroid;

} // namespace os

#endif
