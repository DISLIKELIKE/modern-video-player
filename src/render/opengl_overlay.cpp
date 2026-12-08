// OpenGLVideoRenderer: subtitle texture, OSD and control overlay drawing.
#include "opengl_video_renderer_impl.h"

namespace vp::render {

void OpenGLVideoRenderer::Impl::drawFilledRect(int drawable_width, int drawable_height, int x, int y, int w, int h, float r, float g, float b, float a) {
    if (w <= 0 || h <= 0) return;
    const float left = (static_cast<float>(x) / static_cast<float>(drawable_width)) * 2.0f - 1.0f;
    const float right = (static_cast<float>(x + w) / static_cast<float>(drawable_width)) * 2.0f - 1.0f;
    const float top = 1.0f - (static_cast<float>(y) / static_cast<float>(drawable_height)) * 2.0f;
    const float bottom = 1.0f - (static_cast<float>(y + h) / static_cast<float>(drawable_height)) * 2.0f;
    glColor4f(r, g, b, a);
    glBegin(GL_TRIANGLE_STRIP);
    glVertex2f(left, top); glVertex2f(left, bottom); glVertex2f(right, top); glVertex2f(right, bottom);
    glEnd();
}

void OpenGLVideoRenderer::Impl::drawFilledTriangle(int drawable_width,
                                                   int drawable_height,
                                                   float x1,
                                                   float y1,
                                                   float x2,
                                                   float y2,
                                                   float x3,
                                                   float y3,
                                                   float r,
                                                   float g,
                                                   float b,
                                                   float a) {
    const auto to_gl_x = [drawable_width](float value) {
        return (value / static_cast<float>(drawable_width)) * 2.0f - 1.0f;
    };
    const auto to_gl_y = [drawable_height](float value) {
        return 1.0f - (value / static_cast<float>(drawable_height)) * 2.0f;
    };
    glColor4f(r, g, b, a);
    glBegin(GL_TRIANGLES);
    glVertex2f(to_gl_x(x1), to_gl_y(y1));
    glVertex2f(to_gl_x(x2), to_gl_y(y2));
    glVertex2f(to_gl_x(x3), to_gl_y(y3));
    glEnd();
}

void OpenGLVideoRenderer::Impl::drawFilledCircle(int drawable_width,
                                                 int drawable_height,
                                                 float center_x,
                                                 float center_y,
                                                 float radius,
                                                 float r,
                                                 float g,
                                                 float b,
                                                 float a) {
    if (radius <= 0.5f) {
        return;
    }
    const auto to_gl_x = [drawable_width](float value) {
        return (value / static_cast<float>(drawable_width)) * 2.0f - 1.0f;
    };
    const auto to_gl_y = [drawable_height](float value) {
        return 1.0f - (value / static_cast<float>(drawable_height)) * 2.0f;
    };
    constexpr int kSegments = 24;
    glColor4f(r, g, b, a);
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(to_gl_x(center_x), to_gl_y(center_y));
    for (int index = 0; index <= kSegments; ++index) {
        const float angle = (static_cast<float>(index) / static_cast<float>(kSegments)) * 6.28318530718f;
        const float px = center_x + std::cos(angle) * radius;
        const float py = center_y + std::sin(angle) * radius;
        glVertex2f(to_gl_x(px), to_gl_y(py));
    }
    glEnd();
}

void OpenGLVideoRenderer::Impl::drawOverlayText(int drawable_width,
                                                int drawable_height,
                                                int x,
                                                int y,
                                                int glyph_height,
                                                const std::string& text,
                                                float r,
                                                float g,
                                                float b,
                                                float a) {
    if (glyph_height <= 0 || text.empty()) {
        return;
    }
    const int stroke = std::max(2, glyph_height / 7);
    const int half_height = glyph_height / 2;
    const int spacing = std::max(2, glyph_height / 8);
    int cursor_x = x;

    for (char ch : text) {
        const int glyph_width = overlayGlyphWidth(ch, glyph_height, stroke);
        if (ch == ' ') {
            cursor_x += glyph_width + spacing;
            continue;
        }
        if (ch == ':') {
            const int dot_size = std::max(2, stroke);
            const int dot_x = cursor_x + std::max(0, (glyph_width - dot_size) / 2);
            drawFilledRect(drawable_width, drawable_height,
                           dot_x,
                           y + glyph_height / 4 - dot_size / 2,
                           dot_size,
                           dot_size,
                           r,
                           g,
                           b,
                           a);
            drawFilledRect(drawable_width, drawable_height,
                           dot_x,
                           y + (glyph_height * 3) / 4 - dot_size / 2,
                           dot_size,
                           dot_size,
                           r,
                           g,
                           b,
                           a);
            cursor_x += glyph_width + spacing;
            continue;
        }
        if (ch == '/') {
            const int step_count = std::max(4, glyph_height / 4);
            for (int step = 0; step < step_count; ++step) {
                const float t = static_cast<float>(step) / static_cast<float>(std::max(1, step_count - 1));
                const int px = cursor_x + static_cast<int>(std::lround((1.0f - t) * static_cast<float>(glyph_width - stroke)));
                const int py = y + static_cast<int>(std::lround(t * static_cast<float>(glyph_height - stroke)));
                drawFilledRect(drawable_width, drawable_height, px, py, stroke, stroke + 1, r, g, b, a);
            }
            cursor_x += glyph_width + spacing;
            continue;
        }

        const uint8_t mask = sevenSegmentMask(ch);
        const int horizontal_width = std::max(1, glyph_width - stroke * 2);
        const int vertical_height = std::max(1, half_height - stroke);
        if ((mask & kSegmentTop) != 0) {
            drawFilledRect(drawable_width, drawable_height, cursor_x + stroke, y, horizontal_width, stroke, r, g, b, a);
        }
        if ((mask & kSegmentUpperLeft) != 0) {
            drawFilledRect(drawable_width, drawable_height, cursor_x, y + stroke, stroke, vertical_height, r, g, b, a);
        }
        if ((mask & kSegmentUpperRight) != 0) {
            drawFilledRect(drawable_width, drawable_height,
                           cursor_x + glyph_width - stroke,
                           y + stroke,
                           stroke,
                           vertical_height,
                           r,
                           g,
                           b,
                           a);
        }
        if ((mask & kSegmentMiddle) != 0) {
            drawFilledRect(drawable_width, drawable_height,
                           cursor_x + stroke,
                           y + half_height - stroke / 2,
                           horizontal_width,
                           stroke,
                           r,
                           g,
                           b,
                           a);
        }
        if ((mask & kSegmentLowerLeft) != 0) {
            drawFilledRect(drawable_width, drawable_height,
                           cursor_x,
                           y + half_height,
                           stroke,
                           vertical_height,
                           r,
                           g,
                           b,
                           a);
        }
        if ((mask & kSegmentLowerRight) != 0) {
            drawFilledRect(drawable_width, drawable_height,
                           cursor_x + glyph_width - stroke,
                           y + half_height,
                           stroke,
                           vertical_height,
                           r,
                           g,
                           b,
                           a);
        }
        if ((mask & kSegmentBottom) != 0) {
            drawFilledRect(drawable_width, drawable_height,
                           cursor_x + stroke,
                           y + glyph_height - stroke,
                           horizontal_width,
                           stroke,
                           r,
                           g,
                           b,
                           a);
        }
        cursor_x += glyph_width + spacing;
    }
}

OpenGLVideoRenderer::Impl::SubtitleSnapshot OpenGLVideoRenderer::Impl::snapshotSubtitleState() const {
    std::lock_guard<std::mutex> lock(subtitle_mutex_);
    SubtitleSnapshot snapshot;
    snapshot.items = subtitle_items_;
    return snapshot;
}

#if defined(_WIN32)
bool OpenGLVideoRenderer::Impl::ensureSubtitleTextResources() {
    if (subtitle_d2d_factory_ && subtitle_dwrite_factory_ && subtitle_d2d_target_ &&
        subtitle_fill_brush_ && subtitle_shadow_brush_ && subtitle_background_brush_) {
        return true;
    }

    resetSubtitleTextResources();
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, subtitle_d2d_factory_.GetAddressOf())) || !subtitle_d2d_factory_) {
        LOG_WARNING("OpenGL subtitle D2D factory creation failed");
        resetSubtitleTextResources();
        return false;
    }
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                                   __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(subtitle_dwrite_factory_.GetAddressOf()))) || !subtitle_dwrite_factory_) {
        LOG_WARNING("OpenGL subtitle DirectWrite factory creation failed");
        resetSubtitleTextResources();
        return false;
    }

    subtitle::SubtitleDirectWriteCollectionSummary font_collection_summary =
        subtitle::buildDirectWriteSubtitleFontCollection(subtitle_dwrite_factory_.Get(),
                                                         subtitle_dwrite_font_collection_.ReleaseAndGetAddressOf());
    if (font_collection_summary.collection_created) {
        LOG_INFO("OpenGL subtitle DirectWrite custom font collection enabled: registered="
                 << font_collection_summary.registered_font_file_count
                 << ", added=" << font_collection_summary.added_font_file_count);
    } else if (font_collection_summary.registered_font_file_count > 0) {
        LOG_WARNING("OpenGL subtitle DirectWrite custom font collection unavailable: "
                    << font_collection_summary.error
                    << " (registered=" << font_collection_summary.registered_font_file_count
                    << ", added=" << font_collection_summary.added_font_file_count << ")");
    }

    const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f,
        96.0f,
        D2D1_RENDER_TARGET_USAGE_NONE,
        D2D1_FEATURE_LEVEL_DEFAULT);
    if (FAILED(subtitle_d2d_factory_->CreateDCRenderTarget(&props, subtitle_d2d_target_.GetAddressOf())) || !subtitle_d2d_target_) {
        LOG_WARNING("OpenGL subtitle D2D DC render target creation failed");
        resetSubtitleTextResources();
        return false;
    }
    subtitle_d2d_target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    subtitle_d2d_target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    if (FAILED(subtitle_d2d_target_->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), subtitle_fill_brush_.GetAddressOf())) ||
        FAILED(subtitle_d2d_target_->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f), subtitle_shadow_brush_.GetAddressOf())) ||
        FAILED(subtitle_d2d_target_->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.58f), subtitle_background_brush_.GetAddressOf()))) {
        LOG_WARNING("OpenGL subtitle brush creation failed");
        resetSubtitleTextResources();
        return false;
    }
    return true;
}

void OpenGLVideoRenderer::Impl::resetSubtitleTextResources() {
    clearSubtitleBitmapCache();
    subtitle_background_brush_.Reset();
    subtitle_shadow_brush_.Reset();
    subtitle_fill_brush_.Reset();
    subtitle_d2d_target_.Reset();
    subtitle_dwrite_font_collection_.Reset();
    subtitle_dwrite_factory_.Reset();
    subtitle_d2d_factory_.Reset();
    rendered_subtitle_clock_seconds_ = -1.0;
}

void OpenGLVideoRenderer::Impl::clearSubtitleBitmapCache() {
    subtitle_bitmap_cache_.clear();
    subtitle_bitmap_cache_use_token_ = 0;
}

ID2D1Bitmap* OpenGLVideoRenderer::Impl::getCachedSubtitleBitmap(const subtitle::SubtitleBitmap& bitmap) {
    if (!subtitle_d2d_target_ || bitmap.width <= 0 || bitmap.height <= 0) {
        return nullptr;
    }

    const size_t pixel_count = static_cast<size_t>(bitmap.width) * static_cast<size_t>(bitmap.height);
    if (bitmap.rgba.size() < pixel_count * 4u) {
        return nullptr;
    }

    const uint64_t key = hashSubtitleBitmap(bitmap);
    auto create_bitmap = [&](SubtitleBitmapCacheEntry& entry) -> bool {
        if (entry.premul_bgra.empty()) {
            entry.premul_bgra = premultiplySubtitleBitmapBgra(bitmap);
        }
        entry.d2d_bitmap.Reset();
        const D2D1_BITMAP_PROPERTIES bitmap_props = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f,
            96.0f);
        const UINT32 pitch = static_cast<UINT32>(static_cast<size_t>(entry.width) * 4u);
        return SUCCEEDED(subtitle_d2d_target_->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(entry.width),
                                                                        static_cast<UINT32>(entry.height)),
                                                            entry.premul_bgra.data(),
                                                            pitch,
                                                            &bitmap_props,
                                                            entry.d2d_bitmap.GetAddressOf())) &&
               entry.d2d_bitmap != nullptr;
    };

    for (SubtitleBitmapCacheEntry& entry : subtitle_bitmap_cache_) {
        if (entry.key != key || entry.width != bitmap.width || entry.height != bitmap.height) {
            continue;
        }
        entry.last_use_token = ++subtitle_bitmap_cache_use_token_;
        if (!entry.d2d_bitmap && !create_bitmap(entry)) {
            return nullptr;
        }
        return entry.d2d_bitmap.Get();
    }

    if (subtitle_bitmap_cache_.size() >= kSubtitleBitmapCacheLimit) {
        auto lru_it = std::min_element(subtitle_bitmap_cache_.begin(),
                                       subtitle_bitmap_cache_.end(),
                                       [](const SubtitleBitmapCacheEntry& lhs, const SubtitleBitmapCacheEntry& rhs) {
                                           return lhs.last_use_token < rhs.last_use_token;
                                       });
        if (lru_it != subtitle_bitmap_cache_.end()) {
            subtitle_bitmap_cache_.erase(lru_it);
        }
    }

    SubtitleBitmapCacheEntry entry;
    entry.key = key;
    entry.width = bitmap.width;
    entry.height = bitmap.height;
    entry.last_use_token = ++subtitle_bitmap_cache_use_token_;
    if (!create_bitmap(entry)) {
        return nullptr;
    }
    subtitle_bitmap_cache_.push_back(std::move(entry));
    return subtitle_bitmap_cache_.back().d2d_bitmap.Get();
}

bool OpenGLVideoRenderer::Impl::renderSubtitleItemsWithD2D(const std::vector<subtitle::SubtitleItem>& items,
                                                           const PendingVideoFrame* frame,
                                                           int drawable_width,
                                                           int drawable_height,
                                                           const SDL_Rect& video_rect) {
    (void)frame;
    if (!ensureSubtitleTextResources()) {
        return false;
    }

    GdiSurface surface;
    if (!createGdiSurface(drawable_width, drawable_height, surface)) {
        return false;
    }

    const RECT bind_rect{0, 0, drawable_width, drawable_height};
    HRESULT hr = subtitle_d2d_target_->BindDC(surface.dc, &bind_rect);
    if (FAILED(hr)) {
        LOG_WARNING("OpenGL subtitle D2D BindDC failed: hr=" << static_cast<long>(hr));
        destroyGdiSurface(surface);
        return false;
    }

    std::vector<subtitle::SubtitleItem> sorted_items = items;
    std::stable_sort(sorted_items.begin(), sorted_items.end(), [](const subtitle::SubtitleItem& lhs, const subtitle::SubtitleItem& rhs) {
        if (lhs.layer != rhs.layer) {
            return lhs.layer < rhs.layer;
        }
        return lhs.index < rhs.index;
    });

    const float fallback_margin_y = std::max(18.0f, static_cast<float>(video_rect.h) * 0.05f);
    const int reserved_bottom = kControlPanelHeight + kControlPanelInset + 8;
    const float top_limit = static_cast<float>(video_rect.y) + fallback_margin_y;
    const float bottom_limit = static_cast<float>(video_rect.y + video_rect.h) - fallback_margin_y - static_cast<float>(reserved_bottom);
    if (bottom_limit <= top_limit) {
        destroyGdiSurface(surface);
        return true;
    }

    subtitle_d2d_target_->BeginDraw();
    subtitle_d2d_target_->SetTransform(D2D1::Matrix3x2F::Identity());
    subtitle_d2d_target_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    D2DSubtitleResources resources;
    resources.target = subtitle_d2d_target_.Get();
    resources.d2d_factory = subtitle_d2d_factory_.Get();
    resources.dwrite_factory = subtitle_dwrite_factory_.Get();
    resources.font_collection = subtitle_dwrite_font_collection_.Get();
    resources.background_brush = subtitle_background_brush_.Get();
    resources.bitmap_lookup = [this](const subtitle::SubtitleBitmap& bitmap) { return getCachedSubtitleBitmap(bitmap); };
    D2DSubtitleArea area;
    area.video_rect = video_rect;
    area.top_limit = top_limit;
    area.bottom_limit = bottom_limit;
    area.clock_seconds = subtitle_clock_seconds_.load();
    paintD2DSubtitleItems(resources, sorted_items, area);
    hr = subtitle_d2d_target_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        resetSubtitleTextResources();
        destroyGdiSurface(surface);
        return false;
    }
    if (FAILED(hr)) {
        LOG_WARNING("OpenGL subtitle D2D draw failed: hr=" << static_cast<long>(hr));
        destroyGdiSurface(surface);
        return false;
    }

    const size_t pixel_bytes = static_cast<size_t>(drawable_width) * static_cast<size_t>(drawable_height) * 4u;
    subtitle_pixels_.resize(pixel_bytes);
    std::memcpy(subtitle_pixels_.data(), surface.bits, pixel_bytes);
    destroyGdiSurface(surface);
    return true;
}
#endif

bool OpenGLVideoRenderer::Impl::updateSubtitleTextureIfNeeded(const PendingVideoFrame* frame, int drawable_width, int drawable_height) {
    const SDL_Rect video_rect = frame && frame->valid
        ? computeRenderRect(drawable_width, drawable_height, frame->width, frame->height)
        : SDL_Rect{0, 0, drawable_width, drawable_height};
    const uint64_t generation = subtitle_generation_.load();
    const double subtitle_clock_seconds = subtitle_clock_seconds_.load();
    const bool animated_subtitles = subtitle_has_animated_content_.load();
    if (generation == rendered_subtitle_generation_ &&
        drawable_width == subtitle_cached_drawable_width_ &&
        drawable_height == subtitle_cached_drawable_height_ &&
        subtitle_cached_video_rect_.x == video_rect.x && subtitle_cached_video_rect_.y == video_rect.y &&
        subtitle_cached_video_rect_.w == video_rect.w && subtitle_cached_video_rect_.h == video_rect.h &&
        (!animated_subtitles || std::abs(subtitle_clock_seconds - rendered_subtitle_clock_seconds_) <= 0.0005)) {
        return true;
    }

    subtitle_texture_valid_ = false;
    const SubtitleSnapshot subtitle_state = snapshotSubtitleState();
    if (subtitle_state.items.empty()) {
        subtitle_cached_drawable_width_ = drawable_width;
        subtitle_cached_drawable_height_ = drawable_height;
        subtitle_cached_video_rect_ = video_rect;
        rendered_subtitle_generation_ = generation;
        rendered_subtitle_clock_seconds_ = subtitle_clock_seconds;
        return true;
    }

#if defined(_WIN32)
    if (!renderSubtitleItemsWithD2D(subtitle_state.items, frame, drawable_width, drawable_height, video_rect)) {
        return false;
    }

    if (subtitle_texture_ == 0 || subtitle_texture_width_ != drawable_width || subtitle_texture_height_ != drawable_height) {
        if (subtitle_texture_ != 0) glDeleteTextures(1, &subtitle_texture_);
        glGenTextures(1, &subtitle_texture_);
        if (subtitle_texture_ == 0) return false;
        subtitle_texture_width_ = drawable_width;
        subtitle_texture_height_ = drawable_height;
        glBindTexture(GL_TEXTURE_2D, subtitle_texture_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, drawable_width, drawable_height, 0, GL_BGRA, GL_UNSIGNED_BYTE, subtitle_pixels_.data());
    } else {
        glBindTexture(GL_TEXTURE_2D, subtitle_texture_);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, drawable_width, drawable_height, GL_BGRA, GL_UNSIGNED_BYTE, subtitle_pixels_.data());
    }
    subtitle_texture_valid_ = glGetError() == GL_NO_ERROR;
    glBindTexture(GL_TEXTURE_2D, 0);
    if (!subtitle_texture_valid_) {
        return false;
    }

    subtitle_cached_drawable_width_ = drawable_width;
    subtitle_cached_drawable_height_ = drawable_height;
    subtitle_cached_video_rect_ = video_rect;
    rendered_subtitle_generation_ = generation;
    rendered_subtitle_clock_seconds_ = subtitle_clock_seconds;
    return true;
#else
    (void)subtitle_state;
    subtitle_cached_drawable_width_ = drawable_width;
    subtitle_cached_drawable_height_ = drawable_height;
    subtitle_cached_video_rect_ = video_rect;
    rendered_subtitle_generation_ = generation;
    rendered_subtitle_clock_seconds_ = subtitle_clock_seconds;
    subtitle_texture_valid_ = false;
    return true;
#endif
}

void OpenGLVideoRenderer::Impl::drawSubtitleOverlay(const PendingVideoFrame* frame, int drawable_width, int drawable_height) {
    if (!updateSubtitleTextureIfNeeded(frame, drawable_width, drawable_height) || !subtitle_texture_valid_ || subtitle_texture_ == 0) return;
    g_gl.UseProgram(0);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, subtitle_texture_);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glBegin(GL_TRIANGLE_STRIP);
    glTexCoord2f(0.0f, 1.0f); glVertex2f(-1.0f, -1.0f);
    glTexCoord2f(0.0f, 0.0f); glVertex2f(-1.0f, 1.0f);
    glTexCoord2f(1.0f, 1.0f); glVertex2f(1.0f, -1.0f);
    glTexCoord2f(1.0f, 0.0f); glVertex2f(1.0f, 1.0f);
    glEnd();
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
}

OpenGLVideoRenderer::Impl::ControlLayout OpenGLVideoRenderer::Impl::computeControlLayout(int drawable_width, int drawable_height) const {
    const int safe_width = std::max(1, drawable_width);
    const int safe_height = std::max(1, drawable_height);
    ControlLayout layout{};
    layout.panel = {kControlPanelInset, std::max(0, safe_height - kControlPanelHeight - kControlPanelInset),
                    std::max(1, safe_width - (kControlPanelInset * 2)), kControlPanelHeight};
    const int progress_y = layout.panel.y + kControlPadding;
    layout.progress_track = {layout.panel.x + kControlPadding,
                             progress_y,
                             std::max(kMinProgressBarWidth, layout.panel.w - (kControlPadding * 2)),
                             kBarHeight};
    layout.progress_hit_box = {layout.progress_track.x,
                               std::max(layout.panel.y, layout.progress_track.y - 8),
                               layout.progress_track.w,
                               std::min(layout.panel.h, layout.progress_track.h + 16)};

    const int row_top = layout.progress_track.y + layout.progress_track.h + 12;
    const int row_height = std::max(28, layout.panel.y + layout.panel.h - kControlPadding - row_top);
    const int button_size = std::max(28, std::min(36, row_height));
    const int row_y = row_top + std::max(0, (row_height - button_size) / 2);
    layout.previous_item_button = {layout.panel.x + kControlPadding, row_y, button_size, button_size};
    layout.play_button = {layout.previous_item_button.x + layout.previous_item_button.w + kControlGap,
                          row_y,
                          button_size,
                          button_size};
    layout.next_item_button = {layout.play_button.x + layout.play_button.w + kControlGap,
                               row_y,
                               button_size,
                               button_size};

    const int volume_width = std::min(kVolumeBarWidth, std::max(72, layout.panel.w / 6));
    layout.fullscreen_button = {layout.panel.x + layout.panel.w - kControlPadding - button_size,
                                row_y,
                                button_size,
                                button_size};
    layout.volume_track = {layout.fullscreen_button.x - kControlGap - volume_width,
                           layout.play_button.y + (layout.play_button.h - kBarHeight) / 2,
                           std::max(1, volume_width),
                           kBarHeight};
    layout.mute_button = {layout.volume_track.x - kControlGap - button_size, row_y, button_size, button_size};
    layout.volume_hit_box = {layout.volume_track.x,
                             layout.play_button.y,
                             layout.volume_track.w,
                             layout.play_button.h};

    const int subtitle_text_width = std::max(48, std::min(96, layout.panel.w / 7));
    layout.subtitle_next_button = {layout.mute_button.x - kControlGap - button_size, row_y, button_size, button_size};
    layout.subtitle_text = {layout.subtitle_next_button.x - kControlGap - subtitle_text_width,
                            row_y,
                            subtitle_text_width,
                            button_size};
    layout.subtitle_previous_button = {layout.subtitle_text.x - kControlGap - button_size,
                                       row_y,
                                       button_size,
                                       button_size};

    const int time_x = layout.next_item_button.x + layout.next_item_button.w + kControlGap;
    const int min_time_width = 48;
    if (layout.subtitle_previous_button.x - kControlGap - time_x < min_time_width) {
        const int subtitle_group_width =
            button_size + kControlGap + subtitle_text_width + kControlGap + button_size;
        const int min_subtitle_start = time_x + min_time_width + kControlGap;
        const int max_subtitle_start = layout.mute_button.x - kControlGap - subtitle_group_width;
        const int subtitle_group_start = std::max(min_subtitle_start, max_subtitle_start);
        layout.subtitle_previous_button.x = subtitle_group_start;
        layout.subtitle_text.x = layout.subtitle_previous_button.x + button_size + kControlGap;
        layout.subtitle_next_button.x = layout.subtitle_text.x + subtitle_text_width + kControlGap;
    }

    layout.time_text = {time_x,
                        layout.play_button.y,
                        std::max(48, layout.subtitle_previous_button.x - kControlGap - time_x),
                        layout.play_button.h};
    return layout;
}

void OpenGLVideoRenderer::Impl::drawOsdOverlay(const PendingVideoFrame* frame, int drawable_width, int drawable_height) {
    const bool paused = overlay_paused_.load();
    double preview_progress = 0.0;
    float preview_volume = overlay_volume_.load();
    bool dragging_seek = false;
    bool dragging_volume = false;
    bool seek_preview_active = false;
    bool hover_panel = false;
    bool hover_previous_item_button = false;
    bool hover_play_button = false;
    bool hover_next_item_button = false;
    bool hover_subtitle_previous_button = false;
    bool hover_subtitle_next_button = false;
    bool hover_progress = false;
    bool hover_mute_button = false;
    bool hover_volume = false;
    bool hover_fullscreen_button = false;
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        preview_progress = seek_preview_ratio_;
        preview_volume = requests_.requested_volume;
        dragging_seek = dragging_seek_;
        dragging_volume = dragging_volume_;
        seek_preview_active = seek_preview_active_;
        hover_panel = hover_panel_;
        hover_previous_item_button = hover_previous_item_button_;
        hover_play_button = hover_play_button_;
        hover_next_item_button = hover_next_item_button_;
        hover_subtitle_previous_button = hover_subtitle_previous_button_;
        hover_subtitle_next_button = hover_subtitle_next_button_;
        hover_progress = hover_progress_;
        hover_mute_button = hover_mute_button_;
        hover_volume = hover_volume_;
        hover_fullscreen_button = hover_fullscreen_button_;
    }

    const uint64_t now_ms = monotonicMsNow();
    const uint64_t visible_until_ms = osd_visible_until_ms_.load();
    const bool show_osd = paused || hover_panel || now_ms <= visible_until_ms || dragging_seek || dragging_volume;
    if (!show_osd) {
        return;
    }

    float overlay_alpha = 1.0f;
    if (!paused && !hover_panel && !dragging_seek && !dragging_volume && now_ms <= visible_until_ms &&
        visible_until_ms - now_ms < kOsdFadeOutMs) {
        overlay_alpha = std::clamp(static_cast<float>(visible_until_ms - now_ms) / static_cast<float>(kOsdFadeOutMs),
                                   0.0f,
                                   1.0f);
    }

    double progress = 0.0;
    const double duration = overlay_duration_.load();
    double display_position = overlay_position_.load();
    if (duration > 0.001) {
        progress = clampRatio(display_position / duration);
    }
    if (seek_preview_active && duration > 0.001) {
        progress = clampRatio(preview_progress);
        display_position = preview_progress * duration;
    }
    const float volume = dragging_volume ? clampVolume(preview_volume) : clampVolume(overlay_volume_.load());
    const ControlLayout layout = computeControlLayout(drawable_width, drawable_height);
    const std::string time_text = formatOverlayTimeText(display_position, duration);
    std::vector<std::string> subtitle_track_labels;
    std::string subtitle_track_feedback_text;
    {
        std::lock_guard<std::mutex> subtitle_lock(subtitle_mutex_);
        subtitle_track_labels = subtitle_track_labels_;
        subtitle_track_feedback_text = subtitle_track_feedback_text_;
    }
    const int subtitle_track_count = std::max(0, subtitle_track_count_.load());
    const int subtitle_track_current_ordinal = subtitle_track_count > 0
                                                   ? std::clamp(subtitle_track_current_ordinal_.load(), 1, subtitle_track_count)
                                                   : 0;
    std::string subtitle_track_text =
        std::to_string(subtitle_track_current_ordinal) + " / " + std::to_string(subtitle_track_count);
    if (subtitle_track_current_ordinal > 0 &&
        subtitle_track_current_ordinal <= static_cast<int>(subtitle_track_labels.size())) {
        const std::string& current_label =
            subtitle_track_labels[static_cast<size_t>(subtitle_track_current_ordinal - 1)];
        if (!current_label.empty()) {
            subtitle_track_text += "  " + current_label;
        }
    }
    std::string subtitle_track_list_text;
    if (!subtitle_track_labels.empty()) {
        const size_t kMaxLabelCount = 4;
        for (size_t i = 0; i < subtitle_track_labels.size() && i < kMaxLabelCount; ++i) {
            if (!subtitle_track_list_text.empty()) {
                subtitle_track_list_text += " | ";
            }
            const bool is_current = static_cast<int>(i + 1) == subtitle_track_current_ordinal;
            subtitle_track_list_text += (is_current ? "*" : "") + std::to_string(i + 1) + ":" + subtitle_track_labels[i];
        }
        if (subtitle_track_labels.size() > kMaxLabelCount) {
            subtitle_track_list_text += " | ...";
        }
    }
    int glyph_height = std::max(12, layout.time_text.h - 10);
    while (glyph_height > 10 && measureOverlayTextWidth(time_text, glyph_height) > layout.time_text.w) {
        --glyph_height;
    }
    int subtitle_glyph_height = std::max(10, layout.subtitle_text.h - 12);
    while (subtitle_glyph_height > 8 &&
           measureOverlayTextWidth(subtitle_track_text, subtitle_glyph_height) > layout.subtitle_text.w) {
        --subtitle_glyph_height;
    }
    const int text_y = layout.time_text.y + std::max(0, (layout.time_text.h - glyph_height) / 2);
    const int subtitle_text_width = measureOverlayTextWidth(subtitle_track_text, subtitle_glyph_height);
    const int subtitle_text_x = layout.subtitle_text.x +
                                std::max(0, (layout.subtitle_text.w - subtitle_text_width) / 2);
    const int subtitle_text_y = layout.subtitle_text.y +
                                std::max(0, (layout.subtitle_text.h - subtitle_glyph_height) / 2);
    const bool show_track_feedback =
        !subtitle_track_feedback_text.empty() && now_ms <= subtitle_track_feedback_until_ms_.load();
    const int progress_fill_width =
        std::max(0, static_cast<int>(std::lround(progress * static_cast<double>(layout.progress_track.w))));
    const int volume_fill_width =
        std::max(0, static_cast<int>(std::lround(volume * static_cast<double>(layout.volume_track.w))));
    const float progress_knob_x = static_cast<float>(layout.progress_track.x + std::clamp(progress_fill_width, 0, layout.progress_track.w));
    const float progress_knob_y = static_cast<float>(layout.progress_track.y + layout.progress_track.h / 2);
    const float volume_knob_x = static_cast<float>(layout.volume_track.x + std::clamp(volume_fill_width, 0, layout.volume_track.w));
    const float volume_knob_y = static_cast<float>(layout.volume_track.y + layout.volume_track.h / 2);

    g_gl.UseProgram(0);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    drawFilledRect(drawable_width, drawable_height, layout.panel.x, layout.panel.y, layout.panel.w, layout.panel.h, 0.02f, 0.02f, 0.03f, 0.82f * overlay_alpha);
    drawFilledRect(drawable_width, drawable_height, layout.panel.x, layout.panel.y, layout.panel.w, 1, 0.96f, 0.68f, 0.18f, 0.42f * overlay_alpha);

    const float button_base_r = 0.16f;
    const float button_base_g = 0.17f;
    const float button_base_b = 0.18f;
    const auto drawButtonBackground = [&](const SDL_Rect& rect, bool hovered) {
        drawFilledCircle(drawable_width,
                         drawable_height,
                         static_cast<float>(rect.x + rect.w / 2),
                         static_cast<float>(rect.y + rect.h / 2),
                         static_cast<float>(rect.w) * 0.5f,
                         button_base_r,
                         button_base_g,
                         hovered ? 0.22f : button_base_b,
                         (hovered ? 0.42f : 0.30f) * overlay_alpha);
    };

    drawButtonBackground(layout.previous_item_button, hover_previous_item_button);
    drawButtonBackground(layout.play_button, hover_play_button);
    drawButtonBackground(layout.next_item_button, hover_next_item_button);
    drawButtonBackground(layout.subtitle_previous_button, hover_subtitle_previous_button);
    drawButtonBackground(layout.subtitle_next_button, hover_subtitle_next_button);
    drawButtonBackground(layout.mute_button, hover_mute_button);
    drawButtonBackground(layout.fullscreen_button, hover_fullscreen_button);

    // Previous item icon: |<
    {
        const float cx = static_cast<float>(layout.previous_item_button.x + layout.previous_item_button.w / 2);
        const float cy = static_cast<float>(layout.previous_item_button.y + layout.previous_item_button.h / 2);
        const float w = static_cast<float>(layout.previous_item_button.w);
        const float h = static_cast<float>(layout.previous_item_button.h);
        const float icon_left = cx - w * 0.18f;
        const float icon_right = cx + w * 0.20f;
        drawFilledRect(drawable_width,
                       drawable_height,
                       static_cast<int>(std::lround(icon_right - w * 0.08f)),
                       static_cast<int>(std::lround(cy - h * 0.20f)),
                       std::max(2, static_cast<int>(std::lround(w * 0.08f))),
                       std::max(8, static_cast<int>(std::lround(h * 0.40f))),
                       1.0f,
                       1.0f,
                       1.0f,
                       0.92f * overlay_alpha);
        drawFilledTriangle(drawable_width,
                           drawable_height,
                           icon_left,
                           cy,
                           icon_right,
                           cy - h * 0.26f,
                           icon_right,
                           cy + h * 0.26f,
                           1.0f,
                           1.0f,
                           1.0f,
                           0.92f * overlay_alpha);
    }

    drawFilledRect(drawable_width,
                   drawable_height,
                   layout.progress_track.x,
                   layout.progress_track.y,
                   layout.progress_track.w,
                   layout.progress_track.h,
                   hover_progress ? 0.24f : 0.18f,
                   hover_progress ? 0.24f : 0.18f,
                   hover_progress ? 0.26f : 0.18f,
                   0.82f * overlay_alpha);
    drawFilledRect(drawable_width,
                   drawable_height,
                   layout.progress_track.x,
                   layout.progress_track.y,
                   progress_fill_width,
                   layout.progress_track.h,
                   0.96f,
                   0.68f,
                   0.18f,
                   0.96f * overlay_alpha);
    drawFilledCircle(drawable_width,
                     drawable_height,
                     progress_knob_x,
                     progress_knob_y,
                     hover_progress || dragging_seek ? 6.0f : 5.0f,
                     1.0f,
                     0.95f,
                     0.82f,
                     0.98f * overlay_alpha);

    if (paused) {
        const float left = static_cast<float>(layout.play_button.x) + static_cast<float>(layout.play_button.w) * 0.36f;
        const float right = static_cast<float>(layout.play_button.x) + static_cast<float>(layout.play_button.w) * 0.72f;
        const float top = static_cast<float>(layout.play_button.y) + static_cast<float>(layout.play_button.h) * 0.24f;
        const float bottom = static_cast<float>(layout.play_button.y) + static_cast<float>(layout.play_button.h) * 0.76f;
        const float middle_y = static_cast<float>(layout.play_button.y) + static_cast<float>(layout.play_button.h) * 0.5f;
        drawFilledTriangle(drawable_width, drawable_height, left, top, right, middle_y, left, bottom, 1.0f, 1.0f, 1.0f, 0.94f * overlay_alpha);
    } else {
        const int bar_width = std::max(4, layout.play_button.w / 6);
        const int bar_height = std::max(12, layout.play_button.h - layout.play_button.h / 3);
        const int top = layout.play_button.y + (layout.play_button.h - bar_height) / 2;
        const int left_bar = layout.play_button.x + layout.play_button.w / 2 - bar_width - 2;
        const int right_bar = layout.play_button.x + layout.play_button.w / 2 + 2;
        drawFilledRect(drawable_width, drawable_height, left_bar, top, bar_width, bar_height, 1.0f, 1.0f, 1.0f, 0.94f * overlay_alpha);
        drawFilledRect(drawable_width, drawable_height, right_bar, top, bar_width, bar_height, 1.0f, 1.0f, 1.0f, 0.94f * overlay_alpha);
    }

    // Next item icon: >|
    {
        const float cx = static_cast<float>(layout.next_item_button.x + layout.next_item_button.w / 2);
        const float cy = static_cast<float>(layout.next_item_button.y + layout.next_item_button.h / 2);
        const float w = static_cast<float>(layout.next_item_button.w);
        const float h = static_cast<float>(layout.next_item_button.h);
        const float icon_left = cx - w * 0.20f;
        const float icon_right = cx + w * 0.18f;
        drawFilledRect(drawable_width,
                       drawable_height,
                       static_cast<int>(std::lround(icon_left)),
                       static_cast<int>(std::lround(cy - h * 0.20f)),
                       std::max(2, static_cast<int>(std::lround(w * 0.08f))),
                       std::max(8, static_cast<int>(std::lround(h * 0.40f))),
                       1.0f,
                       1.0f,
                       1.0f,
                       0.92f * overlay_alpha);
        drawFilledTriangle(drawable_width,
                           drawable_height,
                           icon_right,
                           cy,
                           icon_left,
                           cy - h * 0.26f,
                           icon_left,
                           cy + h * 0.26f,
                           1.0f,
                           1.0f,
                           1.0f,
                           0.92f * overlay_alpha);
    }

    // Subtitle track previous/next icons and current track text.
    {
        const auto drawArrow = [&](const SDL_Rect& rect, bool to_left) {
            const float cx = static_cast<float>(rect.x + rect.w / 2);
            const float cy = static_cast<float>(rect.y + rect.h / 2);
            const float w = static_cast<float>(rect.w);
            const float h = static_cast<float>(rect.h);
            if (to_left) {
                drawFilledTriangle(drawable_width,
                                   drawable_height,
                                   cx - w * 0.18f,
                                   cy,
                                   cx + w * 0.14f,
                                   cy - h * 0.23f,
                                   cx + w * 0.14f,
                                   cy + h * 0.23f,
                                   0.95f,
                                   0.95f,
                                   0.95f,
                                   0.90f * overlay_alpha);
            } else {
                drawFilledTriangle(drawable_width,
                                   drawable_height,
                                   cx + w * 0.18f,
                                   cy,
                                   cx - w * 0.14f,
                                   cy - h * 0.23f,
                                   cx - w * 0.14f,
                                   cy + h * 0.23f,
                                   0.95f,
                                   0.95f,
                                   0.95f,
                                   0.90f * overlay_alpha);
            }
        };
        drawArrow(layout.subtitle_previous_button, true);
        drawArrow(layout.subtitle_next_button, false);
        drawOverlayText(drawable_width,
                        drawable_height,
                        subtitle_text_x,
                        subtitle_text_y,
                        subtitle_glyph_height,
                        subtitle_track_text,
                        subtitle_track_count > 0 ? 0.92f : 0.62f,
                        subtitle_track_count > 0 ? 0.92f : 0.62f,
                        subtitle_track_count > 0 ? 0.92f : 0.62f,
                        0.90f * overlay_alpha);

        if (!subtitle_track_list_text.empty()) {
            const int subtitle_list_glyph_height = std::max(8, subtitle_glyph_height - 2);
            const int subtitle_list_text_width = measureOverlayTextWidth(subtitle_track_list_text, subtitle_list_glyph_height);
            const int subtitle_list_text_x = std::max(8,
                                                      std::min(layout.panel.x + layout.panel.w - subtitle_list_text_width - 8,
                                                               layout.subtitle_text.x));
            const int subtitle_list_text_y = std::max(8, layout.panel.y - subtitle_list_glyph_height - 8);
            drawOverlayText(drawable_width,
                            drawable_height,
                            subtitle_list_text_x,
                            subtitle_list_text_y,
                            subtitle_list_glyph_height,
                            subtitle_track_list_text,
                            0.82f,
                            0.84f,
                            0.88f,
                            0.86f * overlay_alpha);
        }
    }

    if (show_track_feedback) {
        const int feedback_glyph_height = std::max(11, subtitle_glyph_height);
        const int feedback_text_width = measureOverlayTextWidth(subtitle_track_feedback_text, feedback_glyph_height);
        const int feedback_text_x = std::max(10, (drawable_width - feedback_text_width) / 2);
        const int feedback_text_y = std::max(10, layout.panel.y - feedback_glyph_height - 30);
        drawOverlayText(drawable_width,
                        drawable_height,
                        feedback_text_x,
                        feedback_text_y,
                        feedback_glyph_height,
                        subtitle_track_feedback_text,
                        0.98f,
                        0.78f,
                        0.35f,
                        0.96f * overlay_alpha);
    }

    drawOverlayText(drawable_width,
                    drawable_height,
                    layout.time_text.x,
                    text_y,
                    glyph_height,
                    time_text,
                    seek_preview_active ? 0.96f : 0.94f,
                    seek_preview_active ? 0.76f : 0.94f,
                    seek_preview_active ? 0.34f : 0.94f,
                    0.92f * overlay_alpha);

    drawFilledRect(drawable_width,
                   drawable_height,
                   layout.volume_track.x,
                   layout.volume_track.y,
                   layout.volume_track.w,
                   layout.volume_track.h,
                   hover_volume ? 0.24f : 0.18f,
                   hover_volume ? 0.24f : 0.18f,
                   hover_volume ? 0.26f : 0.18f,
                   0.82f * overlay_alpha);
    drawFilledRect(drawable_width,
                   drawable_height,
                   layout.volume_track.x,
                   layout.volume_track.y,
                   volume_fill_width,
                   layout.volume_track.h,
                   0.42f,
                   0.82f,
                   0.58f,
                   0.96f * overlay_alpha);
    drawFilledCircle(drawable_width,
                     drawable_height,
                     volume_knob_x,
                     volume_knob_y,
                     hover_volume || dragging_volume ? 5.5f : 4.5f,
                    0.90f,
                    0.96f,
                    0.92f,
                    0.98f * overlay_alpha);

    // Mute/unmute icon.
    {
        const bool muted = volume <= 0.0001f;
        const float cx = static_cast<float>(layout.mute_button.x + layout.mute_button.w / 2);
        const float cy = static_cast<float>(layout.mute_button.y + layout.mute_button.h / 2);
        const float w = static_cast<float>(layout.mute_button.w);
        const float h = static_cast<float>(layout.mute_button.h);
        drawFilledRect(drawable_width,
                       drawable_height,
                       static_cast<int>(std::lround(cx - w * 0.23f)),
                       static_cast<int>(std::lround(cy - h * 0.12f)),
                       std::max(2, static_cast<int>(std::lround(w * 0.12f))),
                       std::max(6, static_cast<int>(std::lround(h * 0.24f))),
                       0.95f,
                       0.95f,
                       0.95f,
                       0.90f * overlay_alpha);
        drawFilledTriangle(drawable_width,
                           drawable_height,
                           cx - w * 0.08f,
                           cy,
                           cx + w * 0.18f,
                           cy - h * 0.22f,
                           cx + w * 0.18f,
                           cy + h * 0.22f,
                           0.95f,
                           0.95f,
                           0.95f,
                           0.90f * overlay_alpha);
        if (!muted) {
            drawFilledRect(drawable_width,
                           drawable_height,
                           static_cast<int>(std::lround(cx + w * 0.23f)),
                           static_cast<int>(std::lround(cy - h * 0.14f)),
                           std::max(2, static_cast<int>(std::lround(w * 0.04f))),
                           std::max(6, static_cast<int>(std::lround(h * 0.28f))),
                           0.95f,
                           0.95f,
                           0.95f,
                           0.86f * overlay_alpha);
            drawFilledRect(drawable_width,
                           drawable_height,
                           static_cast<int>(std::lround(cx + w * 0.29f)),
                           static_cast<int>(std::lround(cy - h * 0.20f)),
                           std::max(2, static_cast<int>(std::lround(w * 0.04f))),
                           std::max(8, static_cast<int>(std::lround(h * 0.40f))),
                           0.95f,
                           0.95f,
                           0.95f,
                           0.74f * overlay_alpha);
        } else {
            const int line_w = std::max(2, layout.mute_button.w / 10);
            const int step_count = std::max(6, layout.mute_button.w / 3);
            for (int step = 0; step < step_count; ++step) {
                const float t = static_cast<float>(step) / static_cast<float>(std::max(1, step_count - 1));
                const int px = static_cast<int>(std::lround(layout.mute_button.x + layout.mute_button.w * (0.30f + t * 0.40f)));
                const int py = static_cast<int>(std::lround(layout.mute_button.y + layout.mute_button.h * (0.70f - t * 0.40f)));
                drawFilledRect(drawable_width, drawable_height, px, py, line_w, line_w + 1, 0.96f, 0.32f, 0.32f, 0.90f * overlay_alpha);
            }
        }
    }

    // Fullscreen icon (four corner L strokes).
    {
        const int stroke = std::max(2, layout.fullscreen_button.w / 12);
        const int corner = std::max(6, layout.fullscreen_button.w / 4);
        const SDL_Rect& r = layout.fullscreen_button;
        const float cr = 0.95f;
        const float cg = 0.95f;
        const float cb = 0.95f;
        const float ca = 0.90f * overlay_alpha;
        drawFilledRect(drawable_width, drawable_height, r.x + stroke, r.y + stroke, corner, stroke, cr, cg, cb, ca);
        drawFilledRect(drawable_width, drawable_height, r.x + stroke, r.y + stroke, stroke, corner, cr, cg, cb, ca);
        drawFilledRect(drawable_width, drawable_height, r.x + r.w - stroke - corner, r.y + stroke, corner, stroke, cr, cg, cb, ca);
        drawFilledRect(drawable_width, drawable_height, r.x + r.w - stroke * 2, r.y + stroke, stroke, corner, cr, cg, cb, ca);
        drawFilledRect(drawable_width, drawable_height, r.x + stroke, r.y + r.h - stroke * 2, corner, stroke, cr, cg, cb, ca);
        drawFilledRect(drawable_width, drawable_height, r.x + stroke, r.y + r.h - stroke - corner, stroke, corner, cr, cg, cb, ca);
        drawFilledRect(drawable_width, drawable_height, r.x + r.w - stroke - corner, r.y + r.h - stroke * 2, corner, stroke, cr, cg, cb, ca);
        drawFilledRect(drawable_width, drawable_height, r.x + r.w - stroke * 2, r.y + r.h - stroke - corner, stroke, corner, cr, cg, cb, ca);
    }

    if (paused) {
        const SDL_Rect video_rect = frame && frame->valid
            ? computeRenderRect(drawable_width, drawable_height, frame->width, frame->height)
            : SDL_Rect{0, 0, drawable_width, drawable_height};
        const float center_x = static_cast<float>(video_rect.x + video_rect.w / 2);
        const float center_y = static_cast<float>(video_rect.y + video_rect.h / 2);
        const float badge_radius = std::max(24.0f, std::min(static_cast<float>(video_rect.w), static_cast<float>(video_rect.h)) * 0.06f);
        drawFilledCircle(drawable_width, drawable_height, center_x, center_y, badge_radius, 0.02f, 0.02f, 0.03f, 0.32f * overlay_alpha);
        drawFilledTriangle(drawable_width,
                           drawable_height,
                           center_x - badge_radius * 0.22f,
                           center_y - badge_radius * 0.34f,
                           center_x + badge_radius * 0.34f,
                           center_y,
                           center_x - badge_radius * 0.22f,
                           center_y + badge_radius * 0.34f,
                           1.0f,
                           1.0f,
                           1.0f,
                           0.72f * overlay_alpha);
    }
    glDisable(GL_BLEND);
}

}  // namespace vp::render
