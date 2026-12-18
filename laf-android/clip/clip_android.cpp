// LAF Android clipboard bridge (Clip Library)
// Copyright (C) 2026  Aseprite Android Builder contributors
//
// This file is released under the terms of the MIT license.
// Read LICENSE.txt for more information.

#include "clip.h"
#include "clip_lock_impl.h"

#include <cassert>
#include <cstring>
#include <map>
#include <string>
#include <vector>

extern "C" {
size_t aseprite_android_get_clipboard_text(char* outBuf, size_t maxLen);
void aseprite_android_set_clipboard_text(const char* utf8, size_t len);
}

namespace clip {

typedef std::vector<char> Buffer;
typedef std::map<format, Buffer> Map;

static format g_last_format = 100;
static Map g_data;

namespace {

void syncTextFromAndroid() {
  const size_t needed = aseprite_android_get_clipboard_text(nullptr, 0);
  if (needed == 0)
    return;
  Buffer buf(needed + 1, 0);
  const size_t written = aseprite_android_get_clipboard_text(buf.data(), needed);
  buf.resize(written + 1);
  buf[written] = 0;
  g_data[text_format()] = std::move(buf);
}

} // anonymous namespace

lock::impl::impl(void* native_handle) : m_locked(true) {
  (void)native_handle;
}

lock::impl::~impl() {
}

bool lock::impl::clear() {
  g_data.clear();
  aseprite_android_set_clipboard_text("", 0);
  return true;
}

bool lock::impl::is_convertible(format f) const {
  if (f == text_format()) {
    syncTextFromAndroid();
  }
  return (g_data.find(f) != g_data.end());
}

bool lock::impl::set_data(format f, const char* buf, size_t len) {
  Buffer& dst = g_data[f];

  dst.resize(len);
  if (buf && len > 0)
    std::copy(buf, buf + len, dst.begin());

  if (f == text_format()) {
    if (len > 0 && dst.back() != 0)
      dst.push_back(0);
    const size_t strLen = dst.empty() ? 0 : std::strlen(dst.data());
    aseprite_android_set_clipboard_text(dst.empty() ? "" : dst.data(), strLen);
  }

  return true;
}

bool lock::impl::get_data(format f, char* buf, size_t len) const {
  assert(buf);

  if (f == text_format()) {
    syncTextFromAndroid();
  }

  if (!buf || g_data.find(f) == g_data.end())
    return false;

  const Buffer& src = g_data[f];
  const size_t copyLen = len < src.size() ? len : src.size();
  std::copy(src.begin(), src.begin() + copyLen, buf);
  return true;
}

size_t lock::impl::get_data_length(format f) const {
  if (f == text_format()) {
    syncTextFromAndroid();
  }
  auto it = g_data.find(f);
  return (it != g_data.end()) ? it->second.size() : 0;
}

#if CLIP_ENABLE_IMAGE

bool lock::impl::set_image(const image& image) {
  (void)image;
  return false;
}

bool lock::impl::get_image(image& image) const {
  (void)image;
  return false;
}

bool lock::impl::get_image_spec(image_spec& spec) const {
  (void)spec;
  return false;
}

#endif // CLIP_ENABLE_IMAGE

format register_format(const std::string& name) {
  (void)name;
  return g_last_format++;
}

} // namespace clip
