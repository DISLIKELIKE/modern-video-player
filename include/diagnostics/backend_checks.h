#pragma once

#include <string>

#include "core/player_core.h"

namespace vp::diagnostics {

// Prints the D3D11 runtime HDR/present fields of a snapshot; no-op when D3D11 is not compiled in.
void printD3D11RuntimeHdrState(const std::string& prefix, const core::DiagnosticsSnapshot& diag);

bool runD3D11Diagnostics();
bool runD3D11HdrOutputCheck(const std::string& media_file, int sample_ms = 1200);
bool runVulkanDiagnostics();
bool runOpenGLDiagnostics();
bool runOpenGLOutputColorCheck(const std::string& media_file, const std::string& lut_file, int sample_ms = 1200);
bool runOpenGLOutputColorIccCheck(const std::string& media_file, int sample_ms = 1200);
// Forces a non-D3D11 driver hint and expects playback to fall back to SoftwareSDL.
bool runRendererFallbackCheck(const std::string& media_file);

}  // namespace vp::diagnostics
