#pragma once

// Direct2D/DirectWrite subtitle painter shared by the OpenGL and D3D11 renderers (Windows only).
#include "d2d_subtitle_geometry.h"

#if defined(_WIN32)

#include <functional>
#include <vector>

namespace vp::render::detail {

// Borrowed for one paint call; the painter keeps none of these pointers.
struct D2DSubtitleResources {
    ID2D1RenderTarget* target{nullptr};
    ID2D1Factory* d2d_factory{nullptr};
    IDWriteFactory* dwrite_factory{nullptr};
    IDWriteFontCollection* font_collection{nullptr};
    ID2D1SolidColorBrush* background_brush{nullptr};
    std::function<ID2D1Bitmap*(const subtitle::SubtitleBitmap&)> bitmap_lookup;
};

struct D2DSubtitleArea {
    SDL_Rect video_rect{0, 0, 0, 0};
    float top_limit{0.0f};
    float bottom_limit{0.0f};
    double clock_seconds{0.0};
};

// Items must already be sorted by layer then index; call between the caller's BeginDraw and EndDraw.
void paintD2DSubtitleItems(const D2DSubtitleResources& resources,
                           const std::vector<subtitle::SubtitleItem>& items,
                           const D2DSubtitleArea& area);

}  // namespace vp::render::detail

#endif  // defined(_WIN32)
