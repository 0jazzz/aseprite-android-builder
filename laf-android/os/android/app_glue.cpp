// LAF Android backend
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "os/android/app_glue.h"

#include "os/android/keys.h"
#include "os/android/native_bridge.h"

#include <android/api-level.h>
#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#include <android/input.h>
#include <android/looper.h>
#include <android/log.h>
#include <android/native_window.h>
#include <jni.h>
#include <pthread.h>
#include <unistd.h>

#include <atomic>
#include <cstdarg>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <cstring>
#include <exception>
#include <mutex>
#include <string>
#include <vector>
#include <sys/stat.h>

extern int app_main(int argc, char* argv[]);

using namespace os::android_bridge;

namespace {

const char* kLogTag = "aseprite-android";
const char* kDataVersionMarker = ".aseprite-android-builder-version";
const char* kDataVersion = "5\n";

struct AppGlue {
  std::mutex mutex;
  std::condition_variable cv;

  ANativeActivity* activity = nullptr;
  std::string filesDir;
  float density = 2.0f;

  ANativeWindow* window = nullptr;
  int windowWidth = 0;
  int windowHeight = 0;

  AInputQueue* inputQueue = nullptr;
  ALooper* inputLooper = nullptr;
  bool inputThreadStarted = false;
  bool inputThreadStop = false;

  bool workerStarted = false;

  std::atomic<int> leftInsetPx{0};
  std::atomic<bool> stylusOnlyDraw{false};
  std::atomic<bool> palmRejectOnHover{true};
  std::atomic<bool> multiFingerUndo{true};
  std::atomic<int> stylusPrimaryAction{0};   // 0=Brush/Eraser, 1=Eyedropper, 2=Undo, 3=RightClick, 4=Pan, 5=Off
  std::atomic<int> stylusSecondaryAction{1}; // default Eyedropper for secondary barrel button
  std::atomic<bool> stylusInProximity{false};
  std::atomic<bool> lastInputWasFinger{false};
  std::atomic<int32_t> stickyMetaState{0};
};

AppGlue& glue()
{
  static AppGlue* g = new AppGlue();
  return *g;
}

bool makeDirs(const std::string& path)
{
  if (path.empty())
    return false;
  std::string current;
  size_t pos = 0;
  if (!path.empty() && path[0] == '/') {
    current = "/";
    pos = 1;
  }
  while (pos < path.size()) {
    const size_t slash = path.find('/', pos);
    const std::string part = path.substr(pos, slash == std::string::npos ? slash : slash - pos);
    if (!part.empty() && part != ".") {
      if (!current.empty() && current.back() != '/')
        current += '/';
      current += part;
      mkdir(current.c_str(), 0755);
    }
    if (slash == std::string::npos)
      break;
    pos = slash + 1;
  }
  return true;
}

bool pathExists(const std::string& path)
{
  struct stat st;
  return ::stat(path.c_str(), &st) == 0;
}

bool writeAssetToFile(AAsset* asset, const std::string& destPath)
{
  FILE* out = fopen(destPath.c_str(), "wb");
  if (!out)
    return false;
  char buffer[16384];
  int read = 0;
  bool ok = true;
  while ((read = AAsset_read(asset, buffer, sizeof(buffer))) > 0)
    fwrite(buffer, 1, size_t(read), out);
  if (read < 0)
    ok = false;
  fclose(out);
  return ok;
}

int g_extractCount = 0;

// Lists one level of APK assets via Java's AssetManager.list(), which
// (unlike the NDK AAssetDir iterator, which only yields files) also
// returns subdirectory names. Returns false when `path` is a file.
bool jniListAssets(JNIEnv* env, jobject assetManager, const std::string& path,
                   std::vector<std::string>& names)
{
  names.clear();
  if (!env || !assetManager)
    return false;
  if (env->PushLocalFrame(64) < 0)
    return false;

  bool ok = false;
  jclass clazz = env->GetObjectClass(assetManager);
  jmethodID listMid = clazz ? env->GetMethodID(clazz, "list", "(Ljava/lang/String;)[Ljava/lang/String;")
                            : nullptr;
  if (listMid) {
    jstring jpath = env->NewStringUTF(path.c_str());
    jobjectArray arr = (jobjectArray)env->CallObjectMethod(assetManager, listMid, jpath);
    if (env->ExceptionCheck())
      env->ExceptionClear();
    if (arr) {
      const jsize len = env->GetArrayLength(arr);
      for (jsize i = 0; i < len; ++i) {
        jstring entry = (jstring)env->GetObjectArrayElement(arr, i);
        if (!entry)
          continue;
        const char* chars = env->GetStringUTFChars(entry, nullptr);
        if (chars) {
          names.emplace_back(chars);
          env->ReleaseStringUTFChars(entry, chars);
        }
        env->DeleteLocalRef(entry);
      }
      ok = true;
    }
  }
  else if (env->ExceptionCheck()) {
    env->ExceptionClear();
  }

  env->PopLocalFrame(nullptr);
  return ok;
}

void extractAssetEntry(AAssetManager* manager,
                       JNIEnv* env,
                       jobject javaAssetManager,
                       const std::string& assetPath,
                       const std::string& destPath)
{
  std::vector<std::string> names;
  // Only a non-empty listing means "directory" (AssetManager.list()
  // may return an empty array rather than null for plain files).
  if (jniListAssets(env, javaAssetManager, assetPath, names) && !names.empty()) {
    makeDirs(destPath);
    for (const std::string& name : names)
      extractAssetEntry(manager, env, javaAssetManager, assetPath + "/" + name, destPath + "/" + name);
    return;
  }

  if (AAsset* asset = AAssetManager_open(manager, assetPath.c_str(), AASSET_MODE_STREAMING)) {
    // Remove a leftover empty directory from a previous broken
    // extraction that used this path as a directory.
    struct stat st;
    if (::stat(destPath.c_str(), &st) == 0 && S_ISDIR(st.st_mode))
      rmdir(destPath.c_str());
    if (writeAssetToFile(asset, destPath))
      ++g_extractCount;
    else
      os::android_bridge::logError("extract: failed writing %s", assetPath.c_str());
    AAsset_close(asset);
  }
  else {
    os::android_bridge::logError("extract: cannot open asset %s", assetPath.c_str());
    makeDirs(destPath);
  }
}

bool extractAssetDir(AAssetManager* manager,
                     const std::string& assetDir,
                     const std::string& destDir)
{
  AAssetDir* dir = AAssetManager_openDir(manager, assetDir.c_str());
  if (!dir)
    return false;
  makeDirs(destDir);
  const char* name = nullptr;
  while ((name = AAssetDir_getNextFileName(dir)) != nullptr) {
    const std::string assetPath = assetDir + "/" + name;
    const std::string destPath = destDir + "/" + name;
    if (AAsset* asset = AAssetManager_open(manager, assetPath.c_str(), AASSET_MODE_STREAMING)) {
      struct stat st;
      if (::stat(destPath.c_str(), &st) == 0 && S_ISDIR(st.st_mode))
        rmdir(destPath.c_str());
      if (writeAssetToFile(asset, destPath))
        ++g_extractCount;
      AAsset_close(asset);
    }
  }
  AAssetDir_close(dir);
  return true;
}

std::string jniCallStringMethod(JNIEnv* env, jobject obj, const char* methodName)
{
  std::string result;
  if (!env || !obj)
    return result;
  if (env->PushLocalFrame(16) < 0)
    return result;
  jclass clazz = env->GetObjectClass(obj);
  jmethodID mid = clazz ? env->GetMethodID(clazz, methodName, "()Ljava/lang/String;") : nullptr;
  if (mid) {
    jstring jstr = (jstring)env->CallObjectMethod(obj, mid);
    if (env->ExceptionCheck())
      env->ExceptionClear();
    if (jstr) {
      const char* chars = env->GetStringUTFChars(jstr, nullptr);
      if (chars) {
        result = chars;
        env->ReleaseStringUTFChars(jstr, chars);
      }
    }
  }
  else if (env->ExceptionCheck()) {
    env->ExceptionClear();
  }
  env->PopLocalFrame(nullptr);
  return result;
}

void extractAssetsIfNeeded(AppGlue& g, JNIEnv* env)
{
  AAssetManager* manager = g.activity ? g.activity->assetManager : nullptr;
  if (!manager)
    return;

  const std::string configDir = g.filesDir + "/.config/aseprite";
  const std::string dataDir = configDir + "/data";
  makeDirs(dataDir);

  // Use the installed APK's lastUpdateTime stamp so rebuilding/updating
  // Aseprite automatically refreshes extracted data/ assets on first launch.
  std::string expectedStamp = kDataVersion;
  if (env && g.activity) {
    std::string apkStamp = jniCallStringMethod(env, g.activity->clazz, "getApkBuildStamp");
    if (!apkStamp.empty())
      expectedStamp = apkStamp + "\n";
  }

  const std::string marker = dataDir + "/" + kDataVersionMarker;
  std::string markerContent;
  if (FILE* in = fopen(marker.c_str(), "rb")) {
    char buf[128];
    const size_t read = fread(buf, 1, sizeof(buf) - 1, in);
    markerContent.assign(buf, read);
    fclose(in);
  }
  if (markerContent != expectedStamp) {
    os::android_bridge::logInfo("extracting APK assets/data to %s (stamp=%s)",
                                dataDir.c_str(), expectedStamp.c_str());
    g_extractCount = 0;

    jobject javaAssetManager = nullptr;
    if (env && g.activity && env->PushLocalFrame(16) == 0) {
      jclass clazz = env->GetObjectClass(g.activity->clazz);
      jmethodID getAssetsMid =
        clazz ? env->GetMethodID(clazz, "getAssets", "()Landroid/content/res/AssetManager;") : nullptr;
      if (getAssetsMid)
        javaAssetManager = env->CallObjectMethod(g.activity->clazz, getAssetsMid);
      if (env->ExceptionCheck())
        env->ExceptionClear();

      if (javaAssetManager) {
        extractAssetEntry(manager, env, javaAssetManager, "data", dataDir);
      }
      else {
        extractAssetDir(manager, "data", dataDir);
      }
      env->PopLocalFrame(nullptr);
    }
    else {
      extractAssetDir(manager, "data", dataDir);
    }
    os::android_bridge::logInfo("extracted %d asset files", g_extractCount);

    FILE* out = fopen(marker.c_str(), "wb");
    if (out) {
      fwrite(expectedStamp.data(), 1, expectedStamp.size(), out);
      fclose(out);
    }
  }

  // Skia's ICU unicode module looks for icudtl.dat relative to the
  // current working directory (which we set to filesDir).
  const std::string icuDest = g.filesDir + "/icudtl.dat";
  if (!pathExists(icuDest)) {
    if (AAsset* asset = AAssetManager_open(manager, "icudtl.dat", AASSET_MODE_STREAMING)) {
      writeAssetToFile(asset, icuDest);
      AAsset_close(asset);
    }
  }
}

JNIEnv* getEnv(AppGlue& g)
{
  if (!g.activity || !g.activity->vm)
    return nullptr;
  JNIEnv* env = nullptr;
  if (g.activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) == JNI_EDETACHED)
    g.activity->vm->AttachCurrentThread(&env, nullptr);
  return env;
}

std::string jniFilePath(JNIEnv* env, jobject activity, const char* method, bool withNullArg)
{
  jclass clazz = env->GetObjectClass(activity);
  if (!clazz)
    return std::string();
  jmethodID mid = nullptr;
  jobject file = nullptr;
  if (withNullArg) {
    mid = env->GetMethodID(clazz, method, "(Ljava/lang/String;)Ljava/io/File;");
    if (mid)
      file = env->CallObjectMethod(activity, mid, nullptr);
  }
  else {
    mid = env->GetMethodID(clazz, method, "()Ljava/io/File;");
    if (mid)
      file = env->CallObjectMethod(activity, mid);
  }
  if (env->ExceptionCheck())
    env->ExceptionClear();
  if (!file)
    return std::string();

  jclass fileClass = env->GetObjectClass(file);
  jmethodID pathMid = fileClass ? env->GetMethodID(fileClass, "getAbsolutePath", "()Ljava/lang/String;")
                                : nullptr;
  std::string result;
  if (pathMid) {
    jstring path = (jstring)env->CallObjectMethod(file, pathMid);
    if (env->ExceptionCheck())
      env->ExceptionClear();
    if (path) {
      const char* chars = env->GetStringUTFChars(path, nullptr);
      if (chars) {
        result = chars;
        env->ReleaseStringUTFChars(path, chars);
      }
    }
  }
  return result;
}

float jniDensity(JNIEnv* env, jobject activity)
{
  jclass clazz = env->GetObjectClass(activity);
  if (!clazz)
    return 2.0f;
  jmethodID resMid = env->GetMethodID(clazz, "getResources", "()Landroid/content/res/Resources;");
  jobject resources = resMid ? env->CallObjectMethod(activity, resMid) : nullptr;
  if (env->ExceptionCheck())
    env->ExceptionClear();
  if (!resources)
    return 2.0f;
  jclass resClass = env->GetObjectClass(resources);
  jmethodID metricsMid =
    resClass ? env->GetMethodID(resClass, "getDisplayMetrics", "()Landroid/content/res/DisplayMetrics;")
             : nullptr;
  jobject metrics = metricsMid ? env->CallObjectMethod(resources, metricsMid) : nullptr;
  if (env->ExceptionCheck())
    env->ExceptionClear();
  if (!metrics)
    return 2.0f;
  jclass metricsClass = env->GetObjectClass(metrics);
  jfieldID densityField = metricsClass ? env->GetFieldID(metricsClass, "density", "F") : nullptr;
  if (!densityField)
    return 2.0f;
  return env->GetFloatField(metrics, densityField);
}

void setupEnvironment(AppGlue& g)
{
  makeDirs(g.filesDir);
  makeDirs(g.filesDir + "/.config/aseprite");
  makeDirs(g.filesDir + "/.tmp");

  setenv("HOME", g.filesDir.c_str(), 1);
  setenv("XDG_CONFIG_HOME", (g.filesDir + "/.config").c_str(), 1);
  setenv("ASEPRITE_USER_FOLDER", (g.filesDir + "/.config/aseprite").c_str(), 1);
  setenv("TMPDIR", (g.filesDir + "/.tmp").c_str(), 1);

  // Aseprite's ResourceFinder (Linux branch) looks for data under
  // $XDG_CONFIG_HOME/aseprite/data first, which is exactly where the
  // APK assets were extracted.
  ::chdir(g.filesDir.c_str());
}

NativeEvent snapshotMotion(const AInputEvent* event, int historyIndex = -1)
{
  NativeEvent ne;
  ne.kind = NativeKind::Input;
  ne.inputType = AINPUT_EVENT_TYPE_MOTION;
  ne.action = AMotionEvent_getAction(event);
  const int32_t rawCount = int32_t(AMotionEvent_getPointerCount(event));
  ne.pointerCount = rawCount;
  ne.actionPointerIndex = int((ne.action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >>
                              AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);

  // Hardware-level palm rejection: if ANY active pointer is a stylus or
  // eraser, prioritize that stylus pointer as the sole pointer and ignore
  // simultaneous palm/finger touches (prevents palm+stylus pinch glitches
  // and wrong-coordinate color-picker taps).
  int primaryIdx = 0;
  bool foundStylus = false;
  for (int i = 0; i < rawCount; ++i) {
    const int32_t tt = AMotionEvent_getToolType(event, size_t(i));
    if (tt == AMOTION_EVENT_TOOL_TYPE_STYLUS || tt == AMOTION_EVENT_TOOL_TYPE_ERASER) {
      primaryIdx = i;
      foundStylus = true;
      break;
    }
  }

  if (foundStylus && rawCount > 1) {
    const int32_t actMask = ne.action & AMOTION_EVENT_ACTION_MASK;
    if (actMask == AMOTION_EVENT_ACTION_POINTER_DOWN && ne.actionPointerIndex == primaryIdx) {
      ne.action = AMOTION_EVENT_ACTION_DOWN;
    }
    else if (actMask == AMOTION_EVENT_ACTION_POINTER_UP && ne.actionPointerIndex == primaryIdx) {
      ne.action = AMOTION_EVENT_ACTION_UP;
    }
    else if (actMask == AMOTION_EVENT_ACTION_POINTER_DOWN || actMask == AMOTION_EVENT_ACTION_POINTER_UP) {
      // A palm/finger went down or up while stylus is active: treat as stylus move.
      ne.action = AMOTION_EVENT_ACTION_MOVE;
    }
    ne.pointerCount = 1;
    ne.actionPointerIndex = 0;
  }

  if (historyIndex >= 0) {
    ne.x = AMotionEvent_getHistoricalX(event, size_t(primaryIdx), size_t(historyIndex));
    ne.y = AMotionEvent_getHistoricalY(event, size_t(primaryIdx), size_t(historyIndex));
    ne.pressure = AMotionEvent_getHistoricalAxisValue(event, AMOTION_EVENT_AXIS_PRESSURE, size_t(primaryIdx), size_t(historyIndex));
  }
  else {
    ne.x = AMotionEvent_getX(event, size_t(primaryIdx));
    ne.y = AMotionEvent_getY(event, size_t(primaryIdx));
    ne.pressure = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_PRESSURE, size_t(primaryIdx));
  }

  if (ne.pointerCount > 1 && !foundStylus) {
    ne.x2 = AMotionEvent_getX(event, 1);
    ne.y2 = AMotionEvent_getY(event, 1);
  }
  else {
    ne.x2 = ne.x;
    ne.y2 = ne.y;
  }
  ne.toolType = AMotionEvent_getToolType(event, size_t(primaryIdx));
  ne.buttonState = AMotionEvent_getButtonState(event);
  // AMotionEvent_getActionButton() needs API 33 (we target API 28):
  // resolve it lazily at runtime and fall back to the button state.
  {
    using GetActionButtonFn = int32_t (*)(const AInputEvent*);
    static GetActionButtonFn getActionButton = [] {
      if (android_get_device_api_level() < 33)
        return GetActionButtonFn(nullptr);
      return reinterpret_cast<GetActionButtonFn>(
        dlsym(RTLD_DEFAULT, "AMotionEvent_getActionButton"));
    }();
    ne.actionButton = getActionButton ? getActionButton(event) : ne.buttonState;
  }
  ne.metaState = AMotionEvent_getMetaState(event);
  ne.vscroll = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_VSCROLL, size_t(primaryIdx));
  ne.hscroll = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_HSCROLL, size_t(primaryIdx));
  return ne;
}

NativeEvent snapshotKey(const AInputEvent* event)
{
  NativeEvent ne;
  ne.kind = NativeKind::Input;
  ne.inputType = AINPUT_EVENT_TYPE_KEY;
  ne.action = AKeyEvent_getAction(event);
  ne.keycode = AKeyEvent_getKeyCode(event);
  ne.scancode = AKeyEvent_getScanCode(event);
  ne.metaState = AKeyEvent_getMetaState(event);
  ne.repeatCount = AKeyEvent_getRepeatCount(event);
  if (ne.action == AKEY_EVENT_ACTION_DOWN)
    ne.unicodeChar = os::android_keycode_to_unicode(ne.keycode, ne.metaState);
  return ne;
}

int inputQueueCallback(int /*fd*/, int /*events*/, void* data)
{
  AppGlue& g = *static_cast<AppGlue*>(data);
  AInputQueue* queue = nullptr;
  {
    const std::lock_guard lock(g.mutex);
    queue = g.inputQueue;
  }
  if (!queue)
    return 1;

  AInputEvent* event = nullptr;
  while (AInputQueue_getEvent(queue, &event) >= 0) {
    int32_t type = AInputEvent_getType(event);
    if (type == AINPUT_EVENT_TYPE_MOTION) {
      const int32_t actMask = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
      if (actMask == AMOTION_EVENT_ACTION_MOVE) {
        // Replay batched high-Hz stylus/touch historical points for smooth curves.
        const size_t histCount = AMotionEvent_getHistorySize(event);
        for (size_t h = 0; h < histCount; ++h)
          os::android_bridge::pushNativeEvent(snapshotMotion(event, int(h)));
      }
      os::android_bridge::pushNativeEvent(snapshotMotion(event, -1));
    }
    else if (type == AINPUT_EVENT_TYPE_KEY)
      os::android_bridge::pushNativeEvent(snapshotKey(event));
    AInputQueue_finishEvent(queue, event, 1);
    event = nullptr;
  }
  return 1;
}

void* inputThreadFunc(void* arg)
{
  AppGlue& g = *static_cast<AppGlue*>(arg);
  ALooper* looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
  {
    const std::lock_guard lock(g.mutex);
    g.inputLooper = looper;
  }
  g.cv.notify_all();

  while (true) {
    {
      const std::lock_guard lock(g.mutex);
      if (g.inputThreadStop)
        break;
    }
    ALooper_pollOnce(100, nullptr, nullptr, nullptr);
  }
  return nullptr;
}

void* workerThreadFunc(void* arg)
{
  AppGlue& g = *static_cast<AppGlue*>(arg);
  char arg0[] = "aseprite";
  char* argv[] = { arg0, nullptr };

  int result = 1;
  try {
    result = app_main(1, argv);
  }
  catch (const std::exception& e) {
    os::android_bridge::logError("app_main threw: %s", e.what());
    result = 1;
  }
  catch (...) {
    os::android_bridge::logError("app_main threw an unknown exception");
    result = 1;
  }

  os::android_bridge::logInfo("app_main returned %d, exiting process", result);
  if (JNIEnv* env = getEnv(g)) {
    // finish() must run on the Android main thread; the Java side posts it.
    jclass clazz = env->GetObjectClass(g.activity->clazz);
    jmethodID finishMid = clazz ? env->GetMethodID(clazz, "finishFromNative", "()V") : nullptr;
    if (finishMid)
      env->CallVoidMethod(g.activity->clazz, finishMid);
    if (env->ExceptionCheck())
      env->ExceptionClear();
  }
  _exit(result);
  return nullptr;
}

bool startWorkerThread()
{
  AppGlue& g = glue();
  {
    const std::lock_guard lock(g.mutex);
    if (g.workerStarted)
      return false;
    g.workerStarted = true;
  }

  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, size_t(8) * 1024 * 1024);

  pthread_t thread;
  const int rc = pthread_create(&thread, &attr, &workerThreadFunc, &g);
  pthread_attr_destroy(&attr);
  if (rc != 0) {
    os::android_bridge::logError("pthread_create failed: %d", rc);
    return false;
  }
  pthread_detach(thread);
  return true;
}

void onStart(ANativeActivity*)
{
  NativeEvent ne;
  ne.kind = NativeKind::ActivityResumed;
  os::android_bridge::pushNativeEvent(ne);
}

void onResume(ANativeActivity*)
{
  NativeEvent ne;
  ne.kind = NativeKind::ActivityResumed;
  os::android_bridge::pushNativeEvent(ne);
}

void onPause(ANativeActivity*)
{
  NativeEvent ne;
  ne.kind = NativeKind::ActivityPaused;
  os::android_bridge::pushNativeEvent(ne);
}

void onStop(ANativeActivity*)
{
  NativeEvent ne;
  ne.kind = NativeKind::ActivityPaused;
  os::android_bridge::pushNativeEvent(ne);
}

void onDestroy(ANativeActivity*)
{
  NativeEvent ne;
  ne.kind = NativeKind::ActivityDestroyed;
  os::android_bridge::pushNativeEvent(ne);
}

void* onSaveInstanceState(ANativeActivity*, size_t* outSize)
{
  if (outSize)
    *outSize = 0;
  return nullptr;
}

void onWindowFocusChanged(ANativeActivity*, int hasFocus)
{
  NativeEvent ne;
  ne.kind = NativeKind::FocusChanged;
  ne.focus = hasFocus != 0;
  os::android_bridge::pushNativeEvent(ne);
}

void updateWindowGlobals(ANativeWindow* window)
{
  AppGlue& g = glue();
  const std::lock_guard lock(g.mutex);
  g.window = window;
  if (window) {
    g.windowWidth = ANativeWindow_getWidth(window);
    g.windowHeight = ANativeWindow_getHeight(window);
  }
  else {
    g.windowWidth = 0;
    g.windowHeight = 0;
  }
}

// Queues a window-lifecycle snapshot, transferring an acquired
// ANativeWindow reference to the worker thread (released there after
// processing). The framework may destroy its own reference as soon as
// the callback returns; ours keeps the object valid in between.
void pushWindowEvent(NativeEvent& ne)
{
  if (ne.window) {
    ANativeWindow_acquire(ne.window);
    ne.ownsWindowReference = true;
  }
  os::android_bridge::pushNativeEvent(ne);
}

void checkBuffersGeometry(ANativeWindow* window, const char* what)
{
  const int32_t width = ANativeWindow_getWidth(window);
  const int32_t height = ANativeWindow_getHeight(window);
  if (width <= 0 || height <= 0)
    return;
  const int32_t result = ANativeWindow_setBuffersGeometry(window,
                                                          width,
                                                          height,
                                                          WINDOW_FORMAT_RGBA_8888);
  if (result < 0) {
    static int errorCount = 0;
    if (++errorCount <= 5)
      os::android_bridge::logError("ANativeWindow_setBuffersGeometry(%s) failed: %d",
                                   what, result);
  }
}

void onNativeWindowCreated(ANativeActivity*, ANativeWindow* window)
{
  if (!window)
    return;
  const int32_t width = ANativeWindow_getWidth(window);
  const int32_t height = ANativeWindow_getHeight(window);
  checkBuffersGeometry(window, "created");
  updateWindowGlobals(window);
  glue().cv.notify_all();

  NativeEvent ne;
  ne.kind = NativeKind::WindowCreated;
  ne.window = window;
  ne.width = width;
  ne.height = height;
  pushWindowEvent(ne);
}

void onNativeWindowResized(ANativeActivity*, ANativeWindow* window)
{
  if (!window)
    return;
  checkBuffersGeometry(window, "resized");
  updateWindowGlobals(window);
  NativeEvent ne;
  ne.kind = NativeKind::WindowResized;
  ne.window = window;
  ne.width = ANativeWindow_getWidth(window);
  ne.height = ANativeWindow_getHeight(window);
  pushWindowEvent(ne);
}

void onNativeWindowRedrawNeeded(ANativeActivity*, ANativeWindow* window)
{
  NativeEvent ne;
  ne.kind = NativeKind::WindowRedrawNeeded;
  ne.window = window;
  ne.width = window ? ANativeWindow_getWidth(window) : 0;
  ne.height = window ? ANativeWindow_getHeight(window) : 0;
  pushWindowEvent(ne);
}

void onNativeWindowDestroyed(ANativeActivity*, ANativeWindow* window)
{
  {
    AppGlue& g = glue();
    const std::lock_guard lock(g.mutex);
    if (g.window == window) {
      g.window = nullptr;
      g.windowWidth = 0;
      g.windowHeight = 0;
    }
  }
  NativeEvent ne;
  ne.kind = NativeKind::WindowDestroyed;
  ne.window = window;
  pushWindowEvent(ne);
}

void onInputQueueCreated(ANativeActivity*, AInputQueue* queue)
{
  AppGlue& g = glue();
  {
    const std::lock_guard lock(g.mutex);
    g.inputQueue = queue;
    if (!g.inputThreadStarted) {
      pthread_t thread;
      const int rc = pthread_create(&thread, nullptr, &inputThreadFunc, &g);
      if (rc == 0) {
        g.inputThreadStarted = true;
        pthread_detach(thread);
      }
      else {
        os::android_bridge::logError("input thread creation failed: %d", rc);
      }
    }
  }

  // Wait until the input thread's looper exists, then attach.
  std::unique_lock lock(g.mutex);
  g.cv.wait_for(lock, std::chrono::seconds(2), [&g] { return g.inputLooper != nullptr; });
  ALooper* looper = g.inputLooper;
  if (looper && queue)
    AInputQueue_attachLooper(queue, looper, 2, &inputQueueCallback, &g);
}

void onInputQueueDestroyed(ANativeActivity*, AInputQueue* queue)
{
  AppGlue& g = glue();
  if (queue)
    AInputQueue_detachLooper(queue);
  const std::lock_guard lock(g.mutex);
  if (g.inputQueue == queue)
    g.inputQueue = nullptr;
}

void onContentRectChanged(ANativeActivity*, const ARect*)
{
}

void onConfigurationChanged(ANativeActivity*)
{
  AppGlue& g = glue();
  ANativeWindow* window = nullptr;
  int width = 0, height = 0;
  {
    const std::lock_guard lock(g.mutex);
    window = g.window;
    width = g.windowWidth;
    height = g.windowHeight;
  }
  if (window) {
    NativeEvent ne;
    ne.kind = NativeKind::WindowResized;
    ne.window = window;
    ne.width = width;
    ne.height = height;
    pushWindowEvent(ne);
  }
}

void onLowMemory(ANativeActivity*)
{
}

} // anonymous namespace

namespace os::android_bridge {

ANativeActivity* activity()
{
  const std::lock_guard lock(glue().mutex);
  return glue().activity;
}

std::string filesDir()
{
  const std::lock_guard lock(glue().mutex);
  return glue().filesDir;
}

float density()
{
  const std::lock_guard lock(glue().mutex);
  return glue().density;
}

bool waitForNativeWindow(int timeoutMs, ANativeWindow** outWindow, int& outWidth, int& outHeight)
{
  AppGlue& g = glue();
  std::unique_lock lock(g.mutex);
  const bool ready = g.cv.wait_for(lock,
                                   std::chrono::milliseconds(timeoutMs),
                                   [&g] { return g.window != nullptr; });
  if (!ready)
    return false;
  if (outWindow) {
    *outWindow = g.window;
    // Transfer an owned reference to the caller.
    if (*outWindow)
      ANativeWindow_acquire(*outWindow);
  }
  outWidth = g.windowWidth;
  outHeight = g.windowHeight;
  return true;
}

void windowSize(int& width, int& height)
{
  AppGlue& g = glue();
  const std::lock_guard lock(g.mutex);
  width = g.windowWidth;
  height = g.windowHeight;
}

int leftInsetPx()
{
  return glue().leftInsetPx.load(std::memory_order_relaxed);
}

bool stylusOnlyDraw()
{
  return glue().stylusOnlyDraw.load(std::memory_order_relaxed);
}

bool palmRejectOnHover()
{
  return glue().palmRejectOnHover.load(std::memory_order_relaxed);
}

bool multiFingerUndo()
{
  return glue().multiFingerUndo.load(std::memory_order_relaxed);
}

int stylusPrimaryAction()
{
  return glue().stylusPrimaryAction.load(std::memory_order_relaxed);
}

int stylusSecondaryAction()
{
  return glue().stylusSecondaryAction.load(std::memory_order_relaxed);
}

int32_t stickyMetaState()
{
  return glue().stickyMetaState.load(std::memory_order_relaxed);
}

void setStylusProximityActive(bool active)
{
  glue().stylusInProximity.store(active, std::memory_order_relaxed);
}

bool lastInputWasFinger()
{
  return glue().lastInputWasFinger.load(std::memory_order_relaxed);
}

void setLastInputWasFinger(bool isFinger)
{
  glue().lastInputWasFinger.store(isFinger, std::memory_order_relaxed);
}

void notifyStylusInputDetected(const std::string& label)
{
  AppGlue& g = glue();
  JNIEnv* env = getEnv(g);
  if (!env || !g.activity)
    return;
  jclass clazz = env->GetObjectClass(g.activity->clazz);
  if (!clazz)
    return;
  jmethodID mid = env->GetMethodID(clazz, "postStylusInputDetected", "(Ljava/lang/String;)V");
  if (!mid) {
    if (env->ExceptionCheck())
      env->ExceptionClear();
    return;
  }
  jstring jlabel = env->NewStringUTF(label.c_str());
  env->CallVoidMethod(g.activity->clazz, mid, jlabel);
  if (jlabel)
    env->DeleteLocalRef(jlabel);
  if (env->ExceptionCheck())
    env->ExceptionClear();
}

void setSoftKeyboardVisible(bool visible)
{
  AppGlue& g = glue();
  JNIEnv* env = getEnv(g);
  if (!env || !g.activity)
    return;
  jclass clazz = env->GetObjectClass(g.activity->clazz);
  if (!clazz)
    return;
  // The Java method posts to the Android main thread; calling View/IME
  // APIs directly from this worker thread is unsafe.
  jmethodID mid = env->GetMethodID(clazz, "postSoftKeyboardVisible", "(Z)V");
  if (!mid) {
    if (env->ExceptionCheck())
      env->ExceptionClear();
    return;
  }
  env->CallVoidMethod(g.activity->clazz, mid, visible ? JNI_TRUE : JNI_FALSE);
  if (env->ExceptionCheck())
    env->ExceptionClear();
}

std::string getClipboardText()
{
  AppGlue& g = glue();
  JNIEnv* env = getEnv(g);
  if (!env || !g.activity)
    return std::string();
  return jniCallStringMethod(env, g.activity->clazz, "getClipboardTextFromNative");
}

void setClipboardText(const std::string& utf8)
{
  AppGlue& g = glue();
  JNIEnv* env = getEnv(g);
  if (!env || !g.activity)
    return;
  if (env->PushLocalFrame(16) < 0)
    return;
  jclass clazz = env->GetObjectClass(g.activity->clazz);
  jmethodID mid = clazz ? env->GetMethodID(clazz, "setClipboardTextFromNative", "(Ljava/lang/String;)V")
                        : nullptr;
  if (mid) {
    jstring jtext = env->NewStringUTF(utf8.c_str());
    env->CallVoidMethod(g.activity->clazz, mid, jtext);
    if (env->ExceptionCheck())
      env->ExceptionClear();
  }
  else if (env->ExceptionCheck()) {
    env->ExceptionClear();
  }
  env->PopLocalFrame(nullptr);
}

void logInfo(const char* fmt, ...)
{
  va_list args;
  va_start(args, fmt);
  __android_log_vprint(ANDROID_LOG_INFO, kLogTag, fmt, args);
  va_end(args);
}

void logError(const char* fmt, ...)
{
  va_list args;
  va_start(args, fmt);
  __android_log_vprint(ANDROID_LOG_ERROR, kLogTag, fmt, args);
  va_end(args);
}

} // namespace os::android_bridge

extern "C" size_t aseprite_android_get_clipboard_text(char* outBuf, size_t maxLen)
{
  const std::string text = os::android_bridge::getClipboardText();
  if (!outBuf || maxLen == 0)
    return text.size();
  const size_t n = text.size() < maxLen ? text.size() : maxLen;
  if (n > 0)
    std::memcpy(outBuf, text.data(), n);
  return n;
}

extern "C" void aseprite_android_set_clipboard_text(const char* utf8, size_t len)
{
  if (!utf8 || len == 0) {
    os::android_bridge::setClipboardText(std::string());
    return;
  }
  os::android_bridge::setClipboardText(std::string(utf8, len));
}

namespace {

void JNICALL jniOnTextCommit(JNIEnv* env, jclass /*clazz*/, jstring jtext)
{
  if (!env || !jtext)
    return;
  const char* chars = env->GetStringUTFChars(jtext, nullptr);
  if (!chars)
    return;
  NativeEvent ne;
  ne.kind = NativeKind::TextCommit;
  ne.text = chars;
  env->ReleaseStringUTFChars(jtext, chars);
  if (!ne.text.empty())
    pushNativeEvent(ne);
}

void JNICALL jniOnDeleteBackward(JNIEnv* /*env*/, jclass /*clazz*/, jint count)
{
  const int n = (count > 0 && count < 256) ? int(count) : 1;
  for (int i = 0; i < n; ++i) {
    NativeEvent down;
    down.kind = NativeKind::Input;
    down.inputType = AINPUT_EVENT_TYPE_KEY;
    down.action = AKEY_EVENT_ACTION_DOWN;
    down.keycode = AKEYCODE_DEL;
    pushNativeEvent(down);

    NativeEvent up = down;
    up.action = AKEY_EVENT_ACTION_UP;
    pushNativeEvent(up);
  }
}

void JNICALL jniOnImeKey(JNIEnv* /*env*/,
                         jclass /*clazz*/,
                         jint action,
                         jint keyCode,
                         jint unicodeChar,
                         jint metaState)
{
  NativeEvent ne;
  ne.kind = NativeKind::Input;
  ne.inputType = AINPUT_EVENT_TYPE_KEY;
  ne.action = action;
  ne.keycode = keyCode;
  ne.unicodeChar = unicodeChar;
  ne.metaState = metaState;
  pushNativeEvent(ne);
}

void JNICALL jniSetLeftInset(JNIEnv* /*env*/, jclass /*clazz*/, jint insetPx)
{
  const int clamped = insetPx > 0 ? int(insetPx) : 0;
  glue().leftInsetPx.store(clamped, std::memory_order_relaxed);
  NativeEvent ne;
  ne.kind = NativeKind::LeftInsetChanged;
  ne.width = clamped;
  pushNativeEvent(ne);
}

void JNICALL jniSetStylusOnlyDraw(JNIEnv* /*env*/, jclass /*clazz*/, jboolean enabled)
{
  glue().stylusOnlyDraw.store(enabled != JNI_FALSE, std::memory_order_relaxed);
}

void JNICALL jniSetPalmRejectOnHover(JNIEnv* /*env*/, jclass /*clazz*/, jboolean enabled)
{
  glue().palmRejectOnHover.store(enabled != JNI_FALSE, std::memory_order_relaxed);
}

void JNICALL jniSetMultiFingerUndo(JNIEnv* /*env*/, jclass /*clazz*/, jboolean enabled)
{
  glue().multiFingerUndo.store(enabled != JNI_FALSE, std::memory_order_relaxed);
}

void JNICALL jniSetStylusButtonActions(JNIEnv* /*env*/, jclass /*clazz*/, jint primaryAction, jint secondaryAction)
{
  glue().stylusPrimaryAction.store(int(primaryAction), std::memory_order_relaxed);
  glue().stylusSecondaryAction.store(int(secondaryAction), std::memory_order_relaxed);
}

jboolean JNICALL jniIsStylusInProximity(JNIEnv* /*env*/, jclass /*clazz*/)
{
  return glue().stylusInProximity.load(std::memory_order_relaxed) ? JNI_TRUE : JNI_FALSE;
}

void JNICALL jniSetStickyModifiers(JNIEnv* /*env*/, jclass /*clazz*/, jint metaState)
{
  glue().stickyMetaState.store(int32_t(metaState), std::memory_order_relaxed);
}

void JNICALL jniSendShortcut(JNIEnv* /*env*/, jclass /*clazz*/, jint keyCode, jint metaState)
{
  auto sendKey = [&](int32_t act, int32_t kc, int32_t meta) {
    NativeEvent ne;
    ne.kind = NativeKind::Input;
    ne.inputType = AINPUT_EVENT_TYPE_KEY;
    ne.action = act;
    ne.keycode = kc;
    ne.metaState = meta;
    if (act == AKEY_EVENT_ACTION_DOWN)
      ne.unicodeChar = os::android_keycode_to_unicode(kc, meta);
    pushNativeEvent(ne);
  };

  if (metaState & AMETA_CTRL_ON) sendKey(AKEY_EVENT_ACTION_DOWN, AKEYCODE_CTRL_LEFT, metaState);
  if (metaState & AMETA_SHIFT_ON) sendKey(AKEY_EVENT_ACTION_DOWN, AKEYCODE_SHIFT_LEFT, metaState);
  if (metaState & AMETA_ALT_ON) sendKey(AKEY_EVENT_ACTION_DOWN, AKEYCODE_ALT_LEFT, metaState);

  sendKey(AKEY_EVENT_ACTION_DOWN, keyCode, metaState);
  sendKey(AKEY_EVENT_ACTION_UP, keyCode, metaState);

  if (metaState & AMETA_ALT_ON) sendKey(AKEY_EVENT_ACTION_UP, AKEYCODE_ALT_LEFT, 0);
  if (metaState & AMETA_SHIFT_ON) sendKey(AKEY_EVENT_ACTION_UP, AKEYCODE_SHIFT_LEFT, 0);
  if (metaState & AMETA_CTRL_ON) sendKey(AKEY_EVENT_ACTION_UP, AKEYCODE_CTRL_LEFT, 0);
}

void JNICALL jniOnDropFiles(JNIEnv* env, jclass /*clazz*/, jobjectArray jpaths)
{
  if (!env || !jpaths)
    return;
  const jsize len = env->GetArrayLength(jpaths);
  if (len <= 0)
    return;
  NativeEvent ne;
  ne.kind = NativeKind::DropFiles;
  for (jsize i = 0; i < len; ++i) {
    jstring jpath = (jstring)env->GetObjectArrayElement(jpaths, i);
    if (!jpath)
      continue;
    const char* chars = env->GetStringUTFChars(jpath, nullptr);
    if (chars) {
      if (chars[0] != '\0')
        ne.files.emplace_back(chars);
      env->ReleaseStringUTFChars(jpath, chars);
    }
    env->DeleteLocalRef(jpath);
  }
  if (!ne.files.empty()) {
    os::android_bridge::logInfo("DropFiles: queuing %zu file(s), first=%s",
                                ne.files.size(), ne.files[0].c_str());
    pushNativeEvent(ne);
  }
}

void registerImeNatives(JNIEnv* env, jobject activityObj)
{
  if (!env || !activityObj)
    return;
  jclass clazz = env->GetObjectClass(activityObj);
  if (!clazz)
    return;
  static const JNINativeMethod kMethods[] = {
    {"nativeOnTextCommit", "(Ljava/lang/String;)V", reinterpret_cast<void*>(&jniOnTextCommit)},
    {"nativeOnDeleteBackward", "(I)V", reinterpret_cast<void*>(&jniOnDeleteBackward)},
    {"nativeOnImeKey", "(IIII)V", reinterpret_cast<void*>(&jniOnImeKey)},
    {"nativeSetLeftInset", "(I)V", reinterpret_cast<void*>(&jniSetLeftInset)},
    {"nativeSetStylusOnlyDraw", "(Z)V", reinterpret_cast<void*>(&jniSetStylusOnlyDraw)},
    {"nativeSetPalmRejectOnHover", "(Z)V", reinterpret_cast<void*>(&jniSetPalmRejectOnHover)},
    {"nativeSetMultiFingerUndo", "(Z)V", reinterpret_cast<void*>(&jniSetMultiFingerUndo)},
    {"nativeSetStylusButtonActions", "(II)V", reinterpret_cast<void*>(&jniSetStylusButtonActions)},
    {"nativeIsStylusInProximity", "()Z", reinterpret_cast<void*>(&jniIsStylusInProximity)},
    {"nativeSetStickyModifiers", "(I)V", reinterpret_cast<void*>(&jniSetStickyModifiers)},
    {"nativeSendShortcut", "(II)V", reinterpret_cast<void*>(&jniSendShortcut)},
    {"nativeOnDropFiles", "([Ljava/lang/String;)V", reinterpret_cast<void*>(&jniOnDropFiles)},
  };
  const jint rc = env->RegisterNatives(clazz, kMethods, sizeof(kMethods) / sizeof(kMethods[0]));
  if (rc != JNI_OK || env->ExceptionCheck()) {
    if (env->ExceptionCheck())
      env->ExceptionClear();
    os::android_bridge::logError("RegisterNatives for IME failed: %d", int(rc));
  }
  else {
    os::android_bridge::logInfo("RegisterNatives for IME succeeded");
  }
}

} // anonymous namespace

extern "C" void ANativeActivity_onCreate(ANativeActivity* activity,
                                         void* /*savedState*/,
                                         size_t /*savedStateSize*/)
{
  AppGlue& g = glue();

  // The callbacks struct is allocated by the framework: fill in its
  // fields in place instead of replacing the pointer (replacing it
  // would lose the framework's own handlers and the window/input
  // queue would never be delivered).
  if (!activity->callbacks)
    activity->callbacks = new ANativeActivityCallbacks();
  ANativeActivityCallbacks& callbacks = *activity->callbacks;
  callbacks.onStart = &onStart;
  callbacks.onResume = &onResume;
  callbacks.onSaveInstanceState = &onSaveInstanceState;
  callbacks.onPause = &onPause;
  callbacks.onStop = &onStop;
  callbacks.onDestroy = &onDestroy;
  callbacks.onWindowFocusChanged = &onWindowFocusChanged;
  callbacks.onNativeWindowCreated = &onNativeWindowCreated;
  callbacks.onNativeWindowResized = &onNativeWindowResized;
  callbacks.onNativeWindowRedrawNeeded = &onNativeWindowRedrawNeeded;
  callbacks.onNativeWindowDestroyed = &onNativeWindowDestroyed;
  callbacks.onInputQueueCreated = &onInputQueueCreated;
  callbacks.onInputQueueDestroyed = &onInputQueueDestroyed;
  callbacks.onContentRectChanged = &onContentRectChanged;
  callbacks.onConfigurationChanged = &onConfigurationChanged;
  callbacks.onLowMemory = &onLowMemory;
  activity->instance = &g;

  {
    const std::lock_guard lock(g.mutex);
    g.activity = activity;
    if (g.filesDir.empty()) {
      if (activity->externalDataPath && activity->externalDataPath[0])
        g.filesDir = activity->externalDataPath;
      else if (activity->internalDataPath && activity->internalDataPath[0])
        g.filesDir = activity->internalDataPath;
    }
  }

  if (JNIEnv* env = getEnv(g)) {
    registerImeNatives(env, activity->clazz);
    if (g.filesDir.empty())
      g.filesDir = jniFilePath(env, activity->clazz, "getExternalFilesDir", true);
    if (g.filesDir.empty())
      g.filesDir = jniFilePath(env, activity->clazz, "getFilesDir", false);
    const float d = jniDensity(env, activity->clazz);
    if (d > 0.0f)
      g.density = d;
  }

  os::android_bridge::logInfo("onCreate: filesDir=%s density=%.2f sdk=%d",
                              g.filesDir.c_str(),
                              double(g.density),
                              int(activity->sdkVersion));

  if (g.filesDir.empty()) {
    os::android_bridge::logError("could not determine files directory");
    return;
  }

  setupEnvironment(g);
  extractAssetsIfNeeded(g, getEnv(g));
  startWorkerThread();
}
