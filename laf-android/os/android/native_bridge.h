// LAF Android backend
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifndef OS_ANDROID_NATIVE_BRIDGE_INCLUDED
#define OS_ANDROID_NATIVE_BRIDGE_INCLUDED
#pragma once

#include <android/input.h>
#include <android/native_activity.h>
#include <android/native_window.h>

#include <string>
#include <vector>

namespace os::android_bridge {

// One snapshot of a native (NDK) event. Instances are produced on the
// Android UI thread (ANativeActivity callbacks / AInputEvent delivery)
// and consumed on the application worker thread by
// EventQueueAndroid::getEvent(), exactly like X11 events are pumped
// from EventQueueX11::getEvent() on Linux.
enum class NativeKind {
  WindowCreated,
  WindowResized,
  WindowDestroyed,
  WindowRedrawNeeded,
  FocusChanged,
  ActivityResumed,
  ActivityPaused,
  ActivityDestroyed,
  Input,
  TextCommit,
  LeftInsetChanged,
  DropFiles,
};

struct NativeEvent {
  NativeKind kind = NativeKind::Input;

  // Window lifecycle. When ownsWindowReference is true, the producer
  // acquired the ANativeWindow for this snapshot (on the UI thread) and
  // the consumer must release it after processing. This bridges the
  // gap between the framework callback returning (and potentially
  // destroying the surface) and the worker thread handling the event.
  ANativeWindow* window = nullptr;
  bool ownsWindowReference = false;
  int width = 0;
  int height = 0;
  bool focus = false;

  // Input snapshot (AInputEvent is only valid during its callback, so
  // everything needed later is copied here).
  int32_t inputType = AINPUT_EVENT_TYPE_MOTION;
  int32_t action = 0;
  int32_t pointerCount = 0;
  int32_t actionPointerIndex = 0;
  float x = 0.0f;
  float y = 0.0f;
  float x2 = 0.0f; // second pointer (multi-touch)
  float y2 = 0.0f;
  float pressure = 0.0f;
  int32_t toolType = AMOTION_EVENT_TOOL_TYPE_UNKNOWN;
  int32_t buttonState = 0;
  int32_t actionButton = 0; // AMotionEvent_getActionButton() (BUTTON_PRESS/RELEASE)
  int32_t metaState = 0;
  float vscroll = 0.0f;
  float hscroll = 0.0f;

  // Key events
  int32_t keycode = 0;
  int32_t scancode = 0;
  int32_t unicodeChar = 0;
  int32_t repeatCount = 0;

  // Committed UTF-8 text from Android IME (InputConnection.commitText)
  std::string text;

  // Dropped or shared local file paths (Android DragEvent / ACTION_SEND)
  std::vector<std::string> files;
};

// Thread-safe push used by app_glue callbacks (UI thread).
void pushNativeEvent(const NativeEvent& ev);

// Shared application-glue state (reader side, worker thread).
ANativeActivity* activity();
std::string filesDir();
float density();

// Waits (up to timeoutMs) for the ANativeWindow created by
// NativeActivity. Returns false on timeout. On success, *outWindow is
// an owned reference the caller must release with ANativeWindow_release().
bool waitForNativeWindow(int timeoutMs, ANativeWindow** outWindow, int& outWidth, int& outHeight);

// Current native window size snapshot (0x0 when unknown).
void windowSize(int& width, int& height);

// Left physical-pixel inset reserved for the Tablet Mode vertical icon rail (0 in PC Mode).
int leftInsetPx();

// Tablet Mode input controls (thread-safe atomics read by WindowAndroid).
bool stylusOnlyDraw();
bool palmRejectOnHover();
bool multiFingerUndo();
int stylusPrimaryAction();
int stylusSecondaryAction();
int32_t stickyMetaState();
void setStylusProximityActive(bool active);
bool lastInputWasFinger();
void setLastInputWasFinger(bool isFinger);

// Reports a detected stylus button / haptic event to Java Mod Menu tester.
void notifyStylusInputDetected(const std::string& label);

// Shows/hides the soft keyboard via JNI (AsepriteActivity).
void setSoftKeyboardVisible(bool visible);

// System clipboard text bridge via JNI (AsepriteActivity -> ClipboardManager).
std::string getClipboardText();
void setClipboardText(const std::string& utf8);

void logInfo(const char* fmt, ...);
void logError(const char* fmt, ...);

} // namespace os::android_bridge

#endif
