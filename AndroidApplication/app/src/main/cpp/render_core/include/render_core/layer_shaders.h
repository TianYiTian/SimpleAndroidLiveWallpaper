#pragma once

#include <cstddef>
#include <cstdint>

namespace render_core {

// BitmapLayer vertex shader
extern const uint32_t kBitmapVertSpv[];
extern const size_t kBitmapVertSpvSize;

// BitmapLayer fragment shader (color pass)
extern const uint32_t kBitmapFragSpv[];
extern const size_t kBitmapFragSpvSize;

// BitmapLayer edge detection (simple mode)
extern const uint32_t kBitmapEdgeSimpleFragSpv[];
extern const size_t kBitmapEdgeSimpleFragSpvSize;

// BitmapLayer edge detection (detailed mode, Sobel)
extern const uint32_t kBitmapEdgeDetailedFragSpv[];
extern const size_t kBitmapEdgeDetailedFragSpvSize;

// BitmapLayer frame glow
extern const uint32_t kBitmapFrameFragSpv[];
extern const size_t kBitmapFrameFragSpvSize;

}  // namespace render_core
