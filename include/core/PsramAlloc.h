#pragma once

#include <cstddef>
#include <cstdlib>
#include <limits>
#include <new>

#if defined(ESP32) && !defined(OFFIMONITOR_NATIVE)
#include <Arduino.h>
#endif

namespace core {

inline void* psramAlloc(size_t bytes) {
  if (bytes == 0) return nullptr;
#if defined(ESP32) && !defined(OFFIMONITOR_NATIVE)
  if (psramFound()) {
    void* p = ps_malloc(bytes);
    if (p) return p;
  }
#endif
  return std::malloc(bytes);
}

inline void psramFree(void* p) {
  if (p) std::free(p);
}

// C++17 STL-compatible allocator backed by PSRAM on ESP32-S3
template <typename T>
struct PsramAllocator {
  using value_type = T;

  PsramAllocator() noexcept = default;
  template <typename U>
  PsramAllocator(const PsramAllocator<U>&) noexcept {}

  T* allocate(size_t n) {
    if (n > std::numeric_limits<size_t>::max() / sizeof(T)) {
      return nullptr;
    }
    void* p = psramAlloc(n * sizeof(T));
    if (!p) {
#if defined(__cpp_exceptions)
      throw std::bad_alloc();
#else
      return nullptr;
#endif
    }
    return static_cast<T*>(p);
  }

  void deallocate(T* p, size_t) noexcept { psramFree(p); }

  template <typename U>
  bool operator==(const PsramAllocator<U>&) const noexcept {
    return true;
  }
  template <typename U>
  bool operator!=(const PsramAllocator<U>&) const noexcept {
    return false;
  }
};

}  // namespace core
