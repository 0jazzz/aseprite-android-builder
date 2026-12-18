// LAF Android backend
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#ifdef HAVE_CONFIG_H
  #include "config.h"
#endif

#include "os/skia/skia_window_android.h"

#include "gfx/size.h"
#include "os/event.h"
#include "os/event_queue.h"
#include "os/skia/skia_surface.h"
#include "os/skia/skia_window.h"
#include "os/system.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkRect.h"
#include "include/core/SkSamplingOptions.h"

#include <android/native_window.h>
#include <algorithm>
#include <cstdint>

namespace os {

SkiaWindowAndroid::SkiaWindowAndroid(const WindowSpec& spec) : Base(spec)
{
  initColorSpace();
}

void SkiaWindowAndroid::onPaint(const gfx::Rect& rc)
{
  static int paintCount = 0;
  if (++paintCount <= 5 || paintCount % 100 == 0) {
    android_bridge::logInfo("onPaint #%d rc=%d,%d %dx%d scale=%d surf=%dx%d",
                            paintCount, rc.x, rc.y, rc.w, rc.h, this->scale(),
                            this->surface() ? this->surface()->width() : -1,
                            this->surface() ? this->surface()->height() : -1);
  }
  ANativeWindow* nativeWindow = this->nativeWindow();
  if (!nativeWindow)
    return;

  auto* surface = static_cast<SkiaSurface*>(this->surface());
  if (!surface)
    return;
  const SkBitmap& bitmap = surface->bitmap();
  if (bitmap.empty() || bitmap.getPixels() == nullptr || rc.w <= 0 || rc.h <= 0)
    return;

  const int scale = std::max(1, this->scale());
  const int32_t rawWindowWidth = ANativeWindow_getWidth(nativeWindow);
  const int32_t windowHeight = ANativeWindow_getHeight(nativeWindow);
  const int32_t leftInset = std::max(0, android_bridge::leftInsetPx());
  const int32_t windowWidth = std::max<int32_t>(64, rawWindowWidth - leftInset);
  if (windowWidth <= 0 || windowHeight <= 0)
    return;

  // Give Android the exact region we intend to update (shifted right by leftInset).
  ARect dirty;
  dirty.left = std::max<int32_t>(leftInset, leftInset + rc.x);
  dirty.top = std::max<int32_t>(0, rc.y);
  dirty.right = std::min<int32_t>(rawWindowWidth, int64_t(leftInset) + rc.x + rc.w);
  dirty.bottom = std::min<int32_t>(windowHeight, int64_t(rc.y) + rc.h);
  if (dirty.left >= dirty.right || dirty.top >= dirty.bottom)
    return;

  ANativeWindow_Buffer buffer;
  const int32_t lockResult = ANativeWindow_lock(nativeWindow, &buffer, &dirty);
  if (lockResult != 0) {
    static int lockErrorCount = 0;
    if (++lockErrorCount <= 5 || lockErrorCount % 100 == 0)
      android_bridge::logError("ANativeWindow_lock failed: %d", lockResult);
    return;
  }

  auto post = [&]() {
    const int32_t postResult = ANativeWindow_unlockAndPost(nativeWindow);
    if (postResult != 0) {
      static int postErrorCount = 0;
      if (++postErrorCount <= 5 || postErrorCount % 100 == 0)
        android_bridge::logError("ANativeWindow_unlockAndPost failed: %d", postResult);
    }
  };

  if (!buffer.bits || buffer.width <= 0 || buffer.height <= 0 ||
      buffer.stride < buffer.width || buffer.format != WINDOW_FORMAT_RGBA_8888) {
    static int formatErrorCount = 0;
    if (++formatErrorCount <= 5) {
      android_bridge::logError("Unsupported native buffer: bits=%p %dx%d stride=%d format=%d",
                               buffer.bits, buffer.width, buffer.height,
                               buffer.stride, buffer.format);
    }
    post();
    return;
  }

  // Clamp Android's expanded dirty region to the actual buffer. An empty
  // result is unusual; redraw the complete buffer rather than posting
  // uninitialised pixels.
  dirty.left = std::max<int32_t>(0, std::min(dirty.left, buffer.width));
  dirty.top = std::max<int32_t>(0, std::min(dirty.top, buffer.height));
  dirty.right = std::max<int32_t>(0, std::min(dirty.right, buffer.width));
  dirty.bottom = std::max<int32_t>(0, std::min(dirty.bottom, buffer.height));
  if (dirty.left >= dirty.right || dirty.top >= dirty.bottom) {
    dirty.left = 0;
    dirty.top = 0;
    dirty.right = buffer.width;
    dirty.bottom = buffer.height;
  }

  SkBitmap destination;
  const SkImageInfo destinationInfo = SkImageInfo::Make(buffer.width,
                                                        buffer.height,
                                                        kRGBA_8888_SkColorType,
                                                        kOpaque_SkAlphaType);
  if (!destination.installPixels(destinationInfo,
                                 buffer.bits,
                                 size_t(buffer.stride) * sizeof(uint32_t))) {
    android_bridge::logError("Could not wrap native RGBA buffer as an SkBitmap");
    post();
    return;
  }

  SkCanvas canvas(destination);
  canvas.clipRect(SkRect::MakeLTRB(SkScalar(dirty.left),
                                   SkScalar(dirty.top),
                                   SkScalar(dirty.right),
                                   SkScalar(dirty.bottom)));
  // Clear any physical edge pixels not covered by the integer-scaled
  // logical surface, then draw through the dirty-region clip. Skia still
  // rasterises only the clipped pixels, but all returned dirty pixels are
  // guaranteed to come from the current logical frame.
  canvas.drawColor(SK_ColorBLACK, SkBlendMode::kSrc);

  auto image = SkImages::RasterFromPixmap(bitmap.pixmap(), nullptr, nullptr);
  if (image) {
    SkPaint paint;
    paint.setBlendMode(SkBlendMode::kSrc);
    const SkRect srcRect = SkRect::MakeWH(SkScalar(bitmap.width()), SkScalar(bitmap.height()));
    const SkRect dstRect = SkRect::MakeXYWH(SkScalar(leftInset),
                                            0.0f,
                                            SkScalar(bitmap.width() * scale),
                                            SkScalar(bitmap.height() * scale));
    canvas.drawImageRect(image,
                         srcRect,
                         dstRect,
                         SkSamplingOptions(SkFilterMode::kNearest),
                         &paint,
                         SkCanvas::kStrict_SrcRectConstraint);
  }
  else {
    android_bridge::logError("Could not create SkImage for Android repaint");
  }

  post();
}

} // namespace os
