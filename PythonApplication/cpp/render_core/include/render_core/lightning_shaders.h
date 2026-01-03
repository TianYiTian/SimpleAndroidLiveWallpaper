#pragma once

#include <cstddef>

namespace render_core {

// Lightning Compute Shader
extern const unsigned char kLightningCompSpv[];
extern const size_t kLightningCompSpvSize;

// Lightning Color Vertex Shader
extern const unsigned char kLightningColorVertSpv[];
extern const size_t kLightningColorVertSpvSize;

// Lightning Color Fragment Shader
extern const unsigned char kLightningColorFragSpv[];
extern const size_t kLightningColorFragSpvSize;

// Lightning Brightness Vertex Shader
extern const unsigned char kLightningBrightnessVertSpv[];
extern const size_t kLightningBrightnessVertSpvSize;

// Lightning Brightness Fragment Shader
extern const unsigned char kLightningBrightnessFragSpv[];
extern const size_t kLightningBrightnessFragSpvSize;

}  // namespace render_core
