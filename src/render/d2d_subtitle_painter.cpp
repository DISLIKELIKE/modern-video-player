#include "d2d_subtitle_painter.h"

#if defined(_WIN32)

#include <algorithm>
#include <cmath>
#include <string>

#include "subtitle/subtitle_font_registry.h"

namespace vp::render::detail {

namespace {

std::wstring utf8ToWide(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    auto convert = [&](UINT code_page, DWORD flags) -> std::wstring {
        const int wide_length = MultiByteToWideChar(code_page, flags, text.data(), static_cast<int>(text.size()), nullptr, 0);
        if (wide_length <= 0) {
            return {};
        }
        std::wstring wide(static_cast<size_t>(wide_length), L'\0');
        const int converted = MultiByteToWideChar(code_page, flags, text.data(), static_cast<int>(text.size()), wide.data(), wide_length);
        if (converted != wide_length) {
            return {};
        }
        return wide;
    };
    std::wstring wide = convert(CP_UTF8, MB_ERR_INVALID_CHARS);
    return !wide.empty() ? wide : convert(CP_ACP, 0);
}

// Script-to-screen scaling, margins and base font size for one item.
struct ItemScale {
    float script_scale_x{1.0f};
    float script_scale_y{1.0f};
    float glyph_scale_x{1.0f};
    float glyph_scale_y{1.0f};
    float margin_left{0.0f};
    float margin_right{0.0f};
    float font_size{0.0f};
};

// Rectangular (\clip) and vector (\clip with drawing) clipping state for one item.
struct ItemClip {
    std::vector<D2D1_RECT_F> rect_regions;
    ComPtr<ID2D1PathGeometry> vector_clip_path;
    ComPtr<ID2D1PathGeometry> inverse_clip_path;
    ID2D1Geometry* vector_geometry{nullptr};
    ComPtr<ID2D1Layer> layer;
};

struct RunBrushPass {
    DWRITE_TEXT_RANGE range{};
    ComPtr<ID2D1SolidColorBrush> fill_brush;
    ComPtr<ID2D1SolidColorBrush> outline_brush;
    ComPtr<ID2D1SolidColorBrush> shadow_brush;
    ComPtr<ID2D1SolidColorBrush> highlight_brush;
    std::vector<KaraokeHighlightClip> highlight_clips;
};

enum class TextPassKind { Fill, Outline, Shadow, Highlight };

// Everything needed to draw one laid-out text item.
struct TextPaint {
    IDWriteTextLayout* layout{nullptr};
    ID2D1SolidColorBrush* transparent_brush{nullptr};
    const ItemClip* clip{nullptr};
    const std::vector<RunBrushPass>* run_passes{nullptr};
    D2D1_MATRIX_3X2_F transform{};
    D2D1_POINT_2F origin{};
};

class SubtitlePainter {
public:
    SubtitlePainter(const D2DSubtitleResources& resources, const D2DSubtitleArea& area);

    void paint(const std::vector<subtitle::SubtitleItem>& items);

private:
    ItemScale computeItemScale(const subtitle::SubtitleItem& item, const subtitle::SubtitleStyle& item_style) const;
    D2D1_POINT_2F placeItem(int alignment,
                            const SubtitleAnimationState& animation_state,
                            const ItemScale& scale,
                            float content_width,
                            const SubtitleLocalBounds& local_bounds,
                            float anchor_local_x,
                            float anchor_local_y,
                            float gap);
    bool buildItemClip(const subtitle::SubtitleStyle& item_style, const ItemScale& scale, ItemClip& clip) const;
    template <typename Body>
    void drawWithClip(const ItemClip& clip, const D2D1_RECT_F* region, const Body& body);
    template <typename Body>
    void drawInAllClipRegions(const ItemClip& clip, const Body& body);
    bool createBrush(const subtitle::SubtitleColor& color, float opacity, ComPtr<ID2D1SolidColorBrush>& out_brush) const;

    void paintVectorDrawing(const subtitle::SubtitleItem& item, const subtitle::SubtitleStyle& item_style);
    void paintBitmap(const subtitle::SubtitleItem& item);
    void paintText(const subtitle::SubtitleItem& item,
                   const subtitle::SubtitleStyle& item_style,
                   double item_elapsed_seconds,
                   double item_duration_seconds);
    ComPtr<IDWriteTextLayout> createTextLayout(const subtitle::SubtitleItem& item,
                                               const subtitle::SubtitleStyle& item_style,
                                               const std::wstring& text,
                                               const ItemScale& scale,
                                               int alignment,
                                               float layout_width,
                                               float layout_height,
                                               double item_elapsed_seconds,
                                               double item_duration_seconds) const;
    bool buildRunPasses(const subtitle::SubtitleItem& item,
                        const subtitle::SubtitleStyle& item_style,
                        size_t text_length,
                        IDWriteTextLayout* text_layout,
                        float opacity,
                        D2D1_POINT_2F origin,
                        const SubtitleAffineTransform& transform_state,
                        double item_elapsed_seconds,
                        double item_duration_seconds,
                        std::vector<RunBrushPass>& run_passes) const;
    void applyPassEffects(const TextPaint& paint, TextPassKind kind) const;
    void drawTextPass(const TextPaint& paint,
                      float pass_offset_x,
                      float pass_offset_y,
                      const std::vector<KaraokeHighlightClip>* clips);

    const D2DSubtitleResources& res_;
    const D2DSubtitleArea& area_;
    float fallback_margin_x_{0.0f};
    float fallback_font_size_{0.0f};
    float available_height_{1.0f};
    float next_bottom_y_{0.0f};
    float next_top_y_{0.0f};
    float next_middle_y_{0.0f};
};

SubtitlePainter::SubtitlePainter(const D2DSubtitleResources& resources, const D2DSubtitleArea& area)
    : res_(resources), area_(area) {
    const SDL_Rect& video_rect = area_.video_rect;
    fallback_margin_x_ = std::max(24.0f, static_cast<float>(video_rect.w) * 0.06f);
    next_bottom_y_ = area_.bottom_limit;
    next_top_y_ = area_.top_limit;
    next_middle_y_ = area_.top_limit + (area_.bottom_limit - area_.top_limit) * 0.5f;
    available_height_ = std::max(1.0f, area_.bottom_limit - area_.top_limit);
    fallback_font_size_ = std::clamp(static_cast<float>(video_rect.h) * kSubtitleFontScale,
                                     kMinSubtitleFontSize,
                                     kMaxSubtitleFontSize);
}

void SubtitlePainter::paint(const std::vector<subtitle::SubtitleItem>& items) {
    for (const subtitle::SubtitleItem& item : items) {
        const double item_elapsed_seconds = area_.clock_seconds - item.start_seconds;
        const double item_duration_seconds = std::max(0.0, item.end_seconds - item.start_seconds);
        const subtitle::SubtitleStyle item_style = resolveAnimatedSubtitleStyle(item.style,
                                                                                item.animation,
                                                                                item_elapsed_seconds,
                                                                                item_duration_seconds);
        if (item.is_vector_drawing && !item.drawing_commands.empty()) {
            paintVectorDrawing(item, item_style);
        } else if (item.is_bitmap) {
            paintBitmap(item);
        } else {
            paintText(item, item_style, item_elapsed_seconds, item_duration_seconds);
        }
    }
}

ItemScale SubtitlePainter::computeItemScale(const subtitle::SubtitleItem& item,
                                            const subtitle::SubtitleStyle& item_style) const {
    const SDL_Rect& video_rect = area_.video_rect;
    ItemScale scale;
    scale.script_scale_x = item.play_res_x > 0 ? static_cast<float>(video_rect.w) / static_cast<float>(item.play_res_x) : 1.0f;
    scale.script_scale_y = item.play_res_y > 0 ? static_cast<float>(video_rect.h) / static_cast<float>(item.play_res_y) : 1.0f;
    scale.glyph_scale_x = subtitlePercentScale(item_style.scale_x_percent);
    scale.glyph_scale_y = subtitlePercentScale(item_style.scale_y_percent);
    scale.margin_left = item.play_res_x > 0
        ? std::max(4.0f, static_cast<float>(item_style.margin_l) * scale.script_scale_x)
        : std::max(fallback_margin_x_, static_cast<float>(item_style.margin_l));
    scale.margin_right = item.play_res_x > 0
        ? std::max(4.0f, static_cast<float>(item_style.margin_r) * scale.script_scale_x)
        : std::max(fallback_margin_x_, static_cast<float>(item_style.margin_r));

    float font_size = fallback_font_size_;
    if (item.play_res_y > 0 && item_style.font_size > 0.0) {
        font_size = static_cast<float>(item_style.font_size) * scale.script_scale_y;
    } else if (item_style.font_size > 0.0) {
        font_size = std::max(fallback_font_size_, static_cast<float>(item_style.font_size));
    }
    scale.font_size = std::clamp(font_size, 10.0f, std::max(36.0f, static_cast<float>(video_rect.h) * 0.35f));
    return scale;
}

// Positions an item by \pos or alignment stacking; unpositioned items advance the per-row stacks.
D2D1_POINT_2F SubtitlePainter::placeItem(int alignment,
                                         const SubtitleAnimationState& animation_state,
                                         const ItemScale& scale,
                                         float content_width,
                                         const SubtitleLocalBounds& local_bounds,
                                         float anchor_local_x,
                                         float anchor_local_y,
                                         float gap) {
    const SDL_Rect& video_rect = area_.video_rect;
    const float transformed_height = std::max(1.0f, local_bounds.height());

    float draw_x = static_cast<float>(video_rect.x) + scale.margin_left;
    if (animation_state.has_position) {
        const float anchor_x = static_cast<float>(video_rect.x) + static_cast<float>(animation_state.position_x) * scale.script_scale_x;
        draw_x = anchor_x - anchor_local_x;
    } else {
        switch (subtitleHorizontalGroup(alignment)) {
        case 2:
            draw_x = static_cast<float>(video_rect.x + video_rect.w) - scale.margin_right - content_width;
            break;
        case 1:
            draw_x = static_cast<float>(video_rect.x) + (static_cast<float>(video_rect.w) - content_width) * 0.5f;
            break;
        default:
            draw_x = static_cast<float>(video_rect.x) + scale.margin_left;
            break;
        }
    }
    draw_x = clampSubtitleCoordinate(draw_x,
                                     static_cast<float>(video_rect.x) - local_bounds.left,
                                     static_cast<float>(video_rect.x + video_rect.w) - local_bounds.right);

    float draw_y = area_.top_limit;
    if (animation_state.has_position) {
        const float anchor_y = static_cast<float>(video_rect.y) + static_cast<float>(animation_state.position_y) * scale.script_scale_y;
        draw_y = anchor_y - anchor_local_y;
    } else {
        switch (subtitleVerticalGroup(alignment)) {
        case 2:
            draw_y = next_top_y_ - local_bounds.top;
            next_top_y_ += transformed_height + gap;
            break;
        case 1:
            draw_y = next_middle_y_ - local_bounds.centerY();
            next_middle_y_ += transformed_height + gap;
            break;
        default:
            draw_y = next_bottom_y_ - local_bounds.bottom;
            next_bottom_y_ = draw_y + local_bounds.top - gap;
            break;
        }
    }
    draw_y = clampSubtitleCoordinate(draw_y, area_.top_limit - local_bounds.top, area_.bottom_limit - local_bounds.bottom);
    return D2D1::Point2F(draw_x, draw_y);
}

// Returns false when the item must be skipped (empty clip or clip resources unavailable).
bool SubtitlePainter::buildItemClip(const subtitle::SubtitleStyle& item_style, const ItemScale& scale, ItemClip& clip) const {
    const SDL_Rect& video_rect = area_.video_rect;
    const D2D1_RECT_F item_clip_rect = D2D1::RectF(
        static_cast<float>(video_rect.x) + static_cast<float>(item_style.clip_x1) * scale.script_scale_x,
        static_cast<float>(video_rect.y) + static_cast<float>(item_style.clip_y1) * scale.script_scale_y,
        static_cast<float>(video_rect.x) + static_cast<float>(item_style.clip_x2) * scale.script_scale_x,
        static_cast<float>(video_rect.y) + static_cast<float>(item_style.clip_y2) * scale.script_scale_y);
    clip.rect_regions = item_style.has_clip
        ? buildSubtitleClipRegions(video_rect, item_clip_rect, item_style.inverse_clip)
        : std::vector<D2D1_RECT_F>{};
    if (item_style.has_clip && clip.rect_regions.empty()) {
        return false;
    }

    const bool wants_vector_clip = item_style.has_vector_clip && !item_style.vector_clip_commands.empty();
    if (wants_vector_clip) {
        if (!buildAssClipGeometry(res_.d2d_factory,
                                  item_style.vector_clip_commands,
                                  item_style.vector_clip_scale,
                                  video_rect,
                                  scale.script_scale_x,
                                  scale.script_scale_y,
                                  clip.vector_clip_path.GetAddressOf()) ||
            !clip.vector_clip_path) {
            return false;
        }
        if (item_style.inverse_clip) {
            if (!buildInverseClipGeometry(res_.d2d_factory,
                                          clip.vector_clip_path.Get(),
                                          video_rect,
                                          clip.inverse_clip_path.GetAddressOf()) ||
                !clip.inverse_clip_path) {
                return false;
            }
            clip.vector_geometry = clip.inverse_clip_path.Get();
        } else {
            clip.vector_geometry = clip.vector_clip_path.Get();
        }
    }
    if (clip.vector_geometry) {
        const HRESULT clip_hr = res_.target->CreateLayer(clip.layer.GetAddressOf());
        if (FAILED(clip_hr) || !clip.layer) {
            return false;
        }
    }
    return true;
}

// Pushes the rectangular region and vector layer around body; body sets and resets its own transform.
template <typename Body>
void SubtitlePainter::drawWithClip(const ItemClip& clip, const D2D1_RECT_F* region, const Body& body) {
    ID2D1RenderTarget* target = res_.target;
    target->SetTransform(D2D1::Matrix3x2F::Identity());
    if (region) {
        target->PushAxisAlignedClip(*region, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    }
    if (clip.vector_geometry) {
        target->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), clip.vector_geometry), clip.layer.Get());
    }
    body();
    if (clip.vector_geometry) {
        target->PopLayer();
    }
    if (region) {
        target->PopAxisAlignedClip();
    }
}

template <typename Body>
void SubtitlePainter::drawInAllClipRegions(const ItemClip& clip, const Body& body) {
    if (!clip.rect_regions.empty()) {
        for (const D2D1_RECT_F& region : clip.rect_regions) {
            drawWithClip(clip, &region, body);
        }
        return;
    }
    drawWithClip(clip, nullptr, body);
}

bool SubtitlePainter::createBrush(const subtitle::SubtitleColor& color,
                                  float opacity,
                                  ComPtr<ID2D1SolidColorBrush>& out_brush) const {
    return SUCCEEDED(res_.target->CreateSolidColorBrush(toD2DColor(applySubtitleOpacity(color, opacity)),
                                                        out_brush.GetAddressOf())) &&
           out_brush;
}

void SubtitlePainter::paintVectorDrawing(const subtitle::SubtitleItem& item, const subtitle::SubtitleStyle& item_style) {
    const SDL_Rect& video_rect = area_.video_rect;
    const int alignment = clampSubtitleAlignment(item_style.alignment);
    const SubtitleAnimationState animation_state = resolveSubtitleAnimationState(item, area_.clock_seconds);
    if (animation_state.opacity <= 0.001f) {
        return;
    }
    const ItemScale scale = computeItemScale(item, item_style);

    ParsedAssVectorShape drawing_shape{};
    const float unit_scale = subtitleDrawingUnitScale(item.drawing_scale);
    if (!parseAssVectorShape(item.drawing_commands,
                             scale.script_scale_x * unit_scale,
                             scale.script_scale_y * unit_scale,
                             true,
                             drawing_shape) ||
        !drawing_shape.valid) {
        return;
    }

    const float content_width = std::max(1.0f, drawing_shape.bounds.width());
    const float content_height = std::max(1.0f, drawing_shape.bounds.height());
    const float anchor_local_x = subtitleAnchorLocalX(content_width, alignment);
    const float anchor_local_y = subtitleAnchorLocalY(content_height, alignment);
    subtitle::SubtitleStyle preview_style = item_style;
    preview_style.has_rotation_origin = false;
    const SubtitleAffineTransform preview_transform = buildSubtitleAffineTransform(
        preview_style,
        scale.glyph_scale_x,
        scale.glyph_scale_y,
        scale.script_scale_x,
        scale.script_scale_y,
        video_rect,
        D2D1::Point2F(anchor_local_x, anchor_local_y));
    const SubtitleLocalBounds local_bounds = computeTransformedSubtitleBounds(
        drawing_shape.bounds.left,
        drawing_shape.bounds.top,
        drawing_shape.bounds.right,
        drawing_shape.bounds.bottom,
        preview_transform);
    const float gap = std::max(6.0f, std::max(scale.font_size, content_height) * 0.22f * scale.glyph_scale_y);
    const D2D1_POINT_2F origin = placeItem(alignment, animation_state, scale, content_width, local_bounds,
                                           anchor_local_x, anchor_local_y, gap);

    const float outline_radius_x = std::max(0.0f, static_cast<float>(item_style.outline_x) * scale.script_scale_x);
    const float outline_radius_y = std::max(0.0f, static_cast<float>(item_style.outline_y) * scale.script_scale_y);
    const float shadow_offset_x = static_cast<float>(item_style.shadow_x) * scale.script_scale_x;
    const float shadow_offset_y = static_cast<float>(item_style.shadow_y) * scale.script_scale_y;
    const SubtitleAffineTransform item_transform_state = buildSubtitleAffineTransform(
        item_style,
        scale.glyph_scale_x,
        scale.glyph_scale_y,
        scale.script_scale_x,
        scale.script_scale_y,
        video_rect,
        D2D1::Point2F(origin.x + anchor_local_x, origin.y + anchor_local_y));
    const D2D1_MATRIX_3X2_F item_transform = subtitleTransformMatrix(item_transform_state);

    ItemClip clip;
    if (!buildItemClip(item_style, scale, clip)) {
        return;
    }

    ComPtr<ID2D1PathGeometry> drawing_geometry;
    if (!buildAssVectorGeometry(res_.d2d_factory, drawing_shape, origin.x, origin.y, drawing_geometry.GetAddressOf()) ||
        !drawing_geometry) {
        return;
    }
    ComPtr<ID2D1PathGeometry> shadow_geometry;
    const bool has_shadow = std::abs(shadow_offset_x) > 0.001f || std::abs(shadow_offset_y) > 0.001f;
    if (has_shadow &&
        (!buildAssVectorGeometry(res_.d2d_factory,
                                 drawing_shape,
                                 origin.x + shadow_offset_x,
                                 origin.y + shadow_offset_y,
                                 shadow_geometry.GetAddressOf()) ||
         !shadow_geometry)) {
        return;
    }

    const subtitle::SubtitleColor shadow_color = item_style.background_color.a > 0
        ? item_style.background_color
        : subtitle::SubtitleColor(0, 0, 0, 184);
    ComPtr<ID2D1SolidColorBrush> fill_brush;
    ComPtr<ID2D1SolidColorBrush> outline_brush;
    ComPtr<ID2D1SolidColorBrush> shadow_brush;
    if (!createBrush(item_style.primary_color, animation_state.opacity, fill_brush) ||
        !createBrush(item_style.outline_color, animation_state.opacity, outline_brush) ||
        !createBrush(shadow_color, animation_state.opacity, shadow_brush)) {
        return;
    }

    const float outline_stroke_width = std::max(1.0f, std::max(outline_radius_x, outline_radius_y));
    const auto draw_geometry = [&](ID2D1Geometry* geometry, ID2D1Brush* brush, bool fill_geometry) {
        drawInAllClipRegions(clip, [&]() {
            res_.target->SetTransform(item_transform);
            if (fill_geometry) {
                res_.target->FillGeometry(geometry, brush);
            } else {
                res_.target->DrawGeometry(geometry, brush, outline_stroke_width);
            }
            res_.target->SetTransform(D2D1::Matrix3x2F::Identity());
        });
    };

    if (has_shadow && shadow_geometry) {
        draw_geometry(shadow_geometry.Get(), shadow_brush.Get(), true);
        if (outline_stroke_width > 0.0f) {
            draw_geometry(shadow_geometry.Get(), shadow_brush.Get(), false);
        }
    }
    if (outline_stroke_width > 0.0f) {
        draw_geometry(drawing_geometry.Get(), outline_brush.Get(), false);
    }
    draw_geometry(drawing_geometry.Get(), fill_brush.Get(), true);
}

void SubtitlePainter::paintBitmap(const subtitle::SubtitleItem& item) {
    if (item.bitmap_rects.empty()) {
        return;
    }
    const SDL_Rect& video_rect = area_.video_rect;
    const float scale_x = item.play_res_x > 0
        ? static_cast<float>(video_rect.w) / static_cast<float>(item.play_res_x)
        : 1.0f;
    const float scale_y = item.play_res_y > 0
        ? static_cast<float>(video_rect.h) / static_cast<float>(item.play_res_y)
        : 1.0f;
    res_.target->SetTransform(D2D1::Matrix3x2F::Identity());
    for (const subtitle::SubtitleBitmap& bitmap : item.bitmap_rects) {
        if (bitmap.width <= 0 || bitmap.height <= 0) {
            continue;
        }
        ID2D1Bitmap* d2d_bitmap = res_.bitmap_lookup ? res_.bitmap_lookup(bitmap) : nullptr;
        if (!d2d_bitmap) {
            continue;
        }

        const float dst_left = static_cast<float>(video_rect.x) + static_cast<float>(bitmap.x) * scale_x;
        const float dst_top = static_cast<float>(video_rect.y) + static_cast<float>(bitmap.y) * scale_y;
        const float dst_right = dst_left + static_cast<float>(bitmap.width) * scale_x;
        const float dst_bottom = dst_top + static_cast<float>(bitmap.height) * scale_y;
        if (dst_right <= dst_left + 0.5f || dst_bottom <= dst_top + 0.5f) {
            continue;
        }

        const D2D1_RECT_F src_rect = D2D1::RectF(0.0f,
                                                 0.0f,
                                                 static_cast<float>(bitmap.width),
                                                 static_cast<float>(bitmap.height));
        const D2D1_RECT_F dst_rect = D2D1::RectF(dst_left, dst_top, dst_right, dst_bottom);
        res_.target->DrawBitmap(d2d_bitmap, &dst_rect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &src_rect);
    }
}

// Creates the DirectWrite layout with font fallback and applies item-wide and per-run styling.
ComPtr<IDWriteTextLayout> SubtitlePainter::createTextLayout(const subtitle::SubtitleItem& item,
                                                           const subtitle::SubtitleStyle& item_style,
                                                           const std::wstring& text,
                                                           const ItemScale& scale,
                                                           int alignment,
                                                           float layout_width,
                                                           float layout_height,
                                                           double item_elapsed_seconds,
                                                           double item_duration_seconds) const {
    subtitle::ensureSubtitleFontsRegistered(item.source_path);

    ComPtr<IDWriteTextFormat> text_format;
    const auto create_text_format = [&](const wchar_t* font_family, IDWriteFontCollection* collection) -> HRESULT {
        text_format.Reset();
        return res_.dwrite_factory->CreateTextFormat(font_family,
                                                     collection,
                                                     item_style.bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                                                     item_style.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                                                     DWRITE_FONT_STRETCH_NORMAL,
                                                     scale.font_size,
                                                     L"zh-CN",
                                                     text_format.GetAddressOf());
    };

    HRESULT format_hr = E_FAIL;
    for (const std::wstring& candidate_family : subtitle::buildSubtitleFontFallbackFamilies(item_style.font_family)) {
        if (candidate_family.empty()) {
            continue;
        }
        format_hr = E_FAIL;
        if (res_.font_collection) {
            format_hr = create_text_format(candidate_family.c_str(), res_.font_collection);
        }
        if (FAILED(format_hr) || !text_format) {
            format_hr = create_text_format(candidate_family.c_str(), nullptr);
        }
        if (SUCCEEDED(format_hr) && text_format) {
            break;
        }
    }
    if (FAILED(format_hr) || !text_format) {
        return nullptr;
    }

    text_format->SetTextAlignment(toTextAlignment(alignment));
    text_format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    text_format->SetWordWrapping(toWordWrapping(item_style.wrap_style));

    ComPtr<IDWriteTextLayout> text_layout;
    const HRESULT layout_hr = res_.dwrite_factory->CreateTextLayout(text.c_str(),
                                                                    static_cast<UINT32>(text.size()),
                                                                    text_format.Get(),
                                                                    layout_width,
                                                                    layout_height,
                                                                    text_layout.GetAddressOf());
    if (FAILED(layout_hr) || !text_layout) {
        return nullptr;
    }

    const SDL_Rect& video_rect = area_.video_rect;
    const DWRITE_TEXT_RANGE full_range{0, static_cast<UINT32>(text.size())};
    text_layout->SetUnderline(item_style.underline, full_range);
    text_layout->SetStrikethrough(item_style.strikeout, full_range);
    ComPtr<IDWriteTextLayout1> text_layout1;
    const bool has_text_layout1 = SUCCEEDED(text_layout.As(&text_layout1)) && text_layout1;
    if (has_text_layout1) {
        const float display_spacing = item.play_res_x > 0
            ? static_cast<float>(item_style.spacing) * scale.script_scale_x
            : static_cast<float>(item_style.spacing);
        const float layout_spacing = display_spacing / scale.glyph_scale_x;
        text_layout1->SetCharacterSpacing(layout_spacing * 0.5f, layout_spacing * 0.5f, 0.0f, full_range);
    }

    for (const subtitle::SubtitleTextRun& run : item.runs) {
        const subtitle::SubtitleStyle run_style = resolveAnimatedSubtitleStyle(run.style,
                                                                               item.animation,
                                                                               item_elapsed_seconds,
                                                                               item_duration_seconds);
        if (run.length == 0) {
            continue;
        }
        const UINT32 start_index = static_cast<UINT32>(std::min(run.start, static_cast<size_t>(text.size())));
        const UINT32 length = static_cast<UINT32>(std::min(run.length, static_cast<size_t>(text.size()) - start_index));
        if (length == 0) {
            continue;
        }
        const DWRITE_TEXT_RANGE range{start_index, length};
        for (const std::wstring& candidate_family : subtitle::buildSubtitleFontFallbackFamilies(run_style.font_family)) {
            if (!candidate_family.empty() && SUCCEEDED(text_layout->SetFontFamilyName(candidate_family.c_str(), range))) {
                break;
            }
        }
        float run_font_size = scale.font_size;
        if (run_style.font_size > 0.0) {
            run_font_size = item.play_res_y > 0 ? static_cast<float>(run_style.font_size) * scale.script_scale_y
                                                : static_cast<float>(run_style.font_size);
            run_font_size = std::clamp(run_font_size, 10.0f, std::max(36.0f, static_cast<float>(video_rect.h) * 0.35f));
        }
        text_layout->SetFontSize(run_font_size, range);
        text_layout->SetFontWeight(run_style.bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL, range);
        text_layout->SetFontStyle(run_style.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, range);
        text_layout->SetUnderline(run_style.underline, range);
        text_layout->SetStrikethrough(run_style.strikeout, range);
        if (has_text_layout1 && std::abs(run_style.spacing - item_style.spacing) > 0.001) {
            const float run_display_spacing = item.play_res_x > 0
                ? static_cast<float>(run_style.spacing) * scale.script_scale_x
                : static_cast<float>(run_style.spacing);
            const float run_layout_spacing = run_display_spacing / scale.glyph_scale_x;
            text_layout1->SetCharacterSpacing(run_layout_spacing * 0.5f, run_layout_spacing * 0.5f, 0.0f, range);
        }
    }
    return text_layout;
}

// One brush set per run (falls back to a single whole-text run); karaoke runs also get highlight clips.
bool SubtitlePainter::buildRunPasses(const subtitle::SubtitleItem& item,
                                     const subtitle::SubtitleStyle& item_style,
                                     size_t text_length,
                                     IDWriteTextLayout* text_layout,
                                     float opacity,
                                     D2D1_POINT_2F origin,
                                     const SubtitleAffineTransform& transform_state,
                                     double item_elapsed_seconds,
                                     double item_duration_seconds,
                                     std::vector<RunBrushPass>& run_passes) const {
    run_passes.reserve(std::max<size_t>(1, item.runs.size()));
    const auto append_run_pass = [&](const subtitle::SubtitleTextRun& run, UINT32 start_index, UINT32 length) -> bool {
        RunBrushPass pass{};
        pass.range = DWRITE_TEXT_RANGE{start_index, length};
        const subtitle::SubtitleStyle run_style = resolveAnimatedSubtitleStyle(run.style,
                                                                               item.animation,
                                                                               item_elapsed_seconds,
                                                                               item_duration_seconds);
        const KaraokeRunVisualState karaoke_state = resolveKaraokeRunVisualState(run_style, run, item_elapsed_seconds);
        const subtitle::SubtitleColor shadow_color = run_style.background_color.a > 0
            ? run_style.background_color
            : subtitle::SubtitleColor(0, 0, 0, 184);
        if (!createBrush(karaoke_state.base_fill_color, opacity, pass.fill_brush) ||
            !createBrush(run_style.outline_color, opacity, pass.outline_brush) ||
            !createBrush(shadow_color, opacity, pass.shadow_brush)) {
            return false;
        }

        if (karaoke_state.has_highlight_overlay &&
            createBrush(karaoke_state.overlay_fill_color, opacity, pass.highlight_brush)) {
            std::vector<DWRITE_HIT_TEST_METRICS> hit_metrics;
            if (collectTextRangeMetrics(text_layout, start_index, length, hit_metrics)) {
                pass.highlight_clips = buildKaraokeHighlightClips(hit_metrics,
                                                                  karaoke_state.overlay_progress,
                                                                  origin.x,
                                                                  origin.y,
                                                                  transform_state);
            }
        }

        run_passes.push_back(std::move(pass));
        return true;
    };

    for (const subtitle::SubtitleTextRun& run : item.runs) {
        if (run.length == 0) {
            continue;
        }
        const UINT32 start_index = static_cast<UINT32>(std::min(run.start, text_length));
        const UINT32 length = static_cast<UINT32>(std::min(run.length, text_length - start_index));
        if (length == 0 || !append_run_pass(run, start_index, length)) {
            run_passes.clear();
            break;
        }
    }
    if (!run_passes.empty()) {
        return true;
    }

    subtitle::SubtitleTextRun fallback_run{};
    fallback_run.start = 0;
    fallback_run.length = text_length;
    fallback_run.style = item_style;
    return append_run_pass(fallback_run, 0, static_cast<UINT32>(text_length));
}

void SubtitlePainter::applyPassEffects(const TextPaint& paint, TextPassKind kind) const {
    for (const RunBrushPass& pass : *paint.run_passes) {
        IUnknown* effect = nullptr;
        switch (kind) {
        case TextPassKind::Fill:
            effect = pass.fill_brush.Get();
            break;
        case TextPassKind::Outline:
            effect = pass.outline_brush.Get();
            break;
        case TextPassKind::Shadow:
            effect = pass.shadow_brush.Get();
            break;
        case TextPassKind::Highlight:
            effect = pass.highlight_brush ? pass.highlight_brush.Get() : paint.transparent_brush;
            break;
        }
        paint.layout->SetDrawingEffect(effect, pass.range);
    }
}

void SubtitlePainter::drawTextPass(const TextPaint& paint,
                                   float pass_offset_x,
                                   float pass_offset_y,
                                   const std::vector<KaraokeHighlightClip>* clips) {
    ID2D1RenderTarget* target = res_.target;
    const D2D1_POINT_2F text_origin = D2D1::Point2F(paint.origin.x + pass_offset_x, paint.origin.y + pass_offset_y);
    drawInAllClipRegions(*paint.clip, [&]() {
        if (clips && !clips->empty()) {
            for (const KaraokeHighlightClip& clip : *clips) {
                target->PushAxisAlignedClip(clip.world_rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                target->SetTransform(paint.transform);
                target->DrawTextLayout(text_origin, paint.layout, paint.transparent_brush);
                target->SetTransform(D2D1::Matrix3x2F::Identity());
                target->PopAxisAlignedClip();
            }
            return;
        }
        target->SetTransform(paint.transform);
        target->DrawTextLayout(text_origin, paint.layout, paint.transparent_brush);
        target->SetTransform(D2D1::Matrix3x2F::Identity());
    });
}

void SubtitlePainter::paintText(const subtitle::SubtitleItem& item,
                                const subtitle::SubtitleStyle& item_style,
                                double item_elapsed_seconds,
                                double item_duration_seconds) {
    if (item.text.empty()) {
        return;
    }
    const std::wstring text = utf8ToWide(item.text);
    if (text.empty()) {
        return;
    }

    const SDL_Rect& video_rect = area_.video_rect;
    const int alignment = clampSubtitleAlignment(item_style.alignment);
    const SubtitleAnimationState animation_state = resolveSubtitleAnimationState(item, area_.clock_seconds);
    if (animation_state.opacity <= 0.001f) {
        return;
    }
    const ItemScale scale = computeItemScale(item, item_style);
    const bool has_anchor_position = animation_state.has_position || item_style.has_position;
    const float available_width = std::max(48.0f, static_cast<float>(video_rect.w) - scale.margin_left - scale.margin_right);
    const float layout_height = std::max(24.0f, available_height_ / scale.glyph_scale_y);
    float layout_width = std::max(24.0f, available_width / scale.glyph_scale_x);
    if (has_anchor_position) {
        layout_width = std::min(layout_width, std::max(scale.font_size * 8.0f, (available_width * 0.45f) / scale.glyph_scale_x));
    }

    const ComPtr<IDWriteTextLayout> text_layout = createTextLayout(item, item_style, text, scale, alignment,
                                                                   layout_width, layout_height,
                                                                   item_elapsed_seconds, item_duration_seconds);
    if (!text_layout) {
        return;
    }
    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(text_layout->GetMetrics(&metrics))) {
        return;
    }

    const float text_height = std::max(1.0f, metrics.height);
    const float anchor_local_x = subtitleAnchorLocalX(layout_width, alignment);
    const float anchor_local_y = subtitleAnchorLocalY(text_height, alignment);
    subtitle::SubtitleStyle preview_style = item_style;
    preview_style.has_rotation_origin = false;
    const SubtitleAffineTransform preview_transform = buildSubtitleAffineTransform(
        preview_style,
        scale.glyph_scale_x,
        scale.glyph_scale_y,
        scale.script_scale_x,
        scale.script_scale_y,
        video_rect,
        D2D1::Point2F(anchor_local_x, anchor_local_y));
    const SubtitleLocalBounds local_bounds = computeTransformedSubtitleBounds(
        metrics.left,
        metrics.top,
        metrics.left + std::max(1.0f, metrics.widthIncludingTrailingWhitespace),
        metrics.top + text_height,
        preview_transform);
    const float gap = std::max(6.0f, scale.font_size * 0.22f * scale.glyph_scale_y);
    const D2D1_POINT_2F origin = placeItem(alignment, animation_state, scale, layout_width, local_bounds,
                                           anchor_local_x, anchor_local_y, gap);

    const float actual_left = origin.x + metrics.left;
    const float actual_top = origin.y + metrics.top;
    const bool draw_box = item_style.border_style == 3;
    const float outline_radius_x = draw_box ? 0.0f : std::max(0.0f, static_cast<float>(item_style.outline_x) * scale.script_scale_x);
    const float outline_radius_y = draw_box ? 0.0f : std::max(0.0f, static_cast<float>(item_style.outline_y) * scale.script_scale_y);
    const float shadow_offset_x = static_cast<float>(item_style.shadow_x) * scale.script_scale_x;
    const float shadow_offset_y = static_cast<float>(item_style.shadow_y) * scale.script_scale_y;
    const subtitle::SubtitleColor box_color_source = item_style.background_color.a > 0
        ? item_style.background_color
        : subtitle::SubtitleColor(5, 5, 5, 148);
    const D2D1_COLOR_F box_color = toD2DColor(applySubtitleOpacity(box_color_source, animation_state.opacity));
    const SubtitleAffineTransform item_transform_state = buildSubtitleAffineTransform(
        item_style,
        scale.glyph_scale_x,
        scale.glyph_scale_y,
        scale.script_scale_x,
        scale.script_scale_y,
        video_rect,
        D2D1::Point2F(origin.x + anchor_local_x, origin.y + anchor_local_y));

    ItemClip clip;
    if (!buildItemClip(item_style, scale, clip)) {
        return;
    }
    ComPtr<ID2D1SolidColorBrush> transparent_brush;
    const HRESULT brush_hr = res_.target->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f),
                                                                transparent_brush.GetAddressOf());
    if (FAILED(brush_hr) || !transparent_brush) {
        return;
    }
    std::vector<RunBrushPass> run_passes;
    if (!buildRunPasses(item, item_style, text.size(), text_layout.Get(), animation_state.opacity, origin,
                        item_transform_state, item_elapsed_seconds, item_duration_seconds, run_passes)) {
        return;
    }

    TextPaint paint;
    paint.layout = text_layout.Get();
    paint.transparent_brush = transparent_brush.Get();
    paint.clip = &clip;
    paint.run_passes = &run_passes;
    paint.transform = subtitleTransformMatrix(item_transform_state);
    paint.origin = origin;

    if (draw_box) {
        drawInAllClipRegions(clip, [&]() {
            res_.target->SetTransform(paint.transform);
            const D2D1_ROUNDED_RECT background = D2D1::RoundedRect(
                D2D1::RectF(std::max(static_cast<float>(video_rect.x), actual_left - kSubtitleHorizontalPadding),
                            std::max(area_.top_limit, actual_top - kSubtitleVerticalPadding),
                            std::min(static_cast<float>(video_rect.x + video_rect.w),
                                     actual_left + std::max(1.0f, metrics.widthIncludingTrailingWhitespace) + kSubtitleHorizontalPadding),
                            std::min(area_.bottom_limit, actual_top + text_height + kSubtitleVerticalPadding)),
                8.0f,
                8.0f);
            res_.background_brush->SetColor(box_color);
            res_.target->FillRoundedRectangle(&background, res_.background_brush);
            res_.target->SetTransform(D2D1::Matrix3x2F::Identity());
        });
    }

    if (outline_radius_x > 0.0f || outline_radius_y > 0.0f) {
        static const float kOutlineOffsets[8][2] = {
            {-1.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, -1.0f}, {0.0f, 1.0f},
            {-1.0f, -1.0f}, {1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, 1.0f},
        };
        applyPassEffects(paint, TextPassKind::Outline);
        for (const auto& offset : kOutlineOffsets) {
            drawTextPass(paint, offset[0] * outline_radius_x, offset[1] * outline_radius_y, nullptr);
        }
    }

    if (std::abs(shadow_offset_x) > 0.001f || std::abs(shadow_offset_y) > 0.001f) {
        applyPassEffects(paint, TextPassKind::Shadow);
        drawTextPass(paint, shadow_offset_x, shadow_offset_y, nullptr);
    }

    applyPassEffects(paint, TextPassKind::Fill);
    drawTextPass(paint, 0.0f, 0.0f, nullptr);

    applyPassEffects(paint, TextPassKind::Highlight);
    for (const RunBrushPass& pass : run_passes) {
        if (!pass.highlight_brush || pass.highlight_clips.empty()) {
            continue;
        }
        drawTextPass(paint, 0.0f, 0.0f, &pass.highlight_clips);
    }
}

}  // namespace

void paintD2DSubtitleItems(const D2DSubtitleResources& resources,
                           const std::vector<subtitle::SubtitleItem>& items,
                           const D2DSubtitleArea& area) {
    if (!resources.target || !resources.d2d_factory || !resources.dwrite_factory) {
        return;
    }
    SubtitlePainter painter(resources, area);
    painter.paint(items);
}

}  // namespace vp::render::detail

#endif  // defined(_WIN32)
