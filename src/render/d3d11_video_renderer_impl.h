#pragma once

// D3D11VideoRenderer::Impl definition shared by the d3d11_*.cpp files.
#include "d3d11_renderer_internal.h"

namespace vp::render {

using namespace d3d11_detail;

class D3D11VideoRenderer::Impl {
public:
    Impl() = default;
    ~Impl() { close(); }

    bool init(const VideoRendererConfig& config);
    void close();
    void renderFrame(const core::VideoFrame& frame);
    void present();
    void clear();
    void handleEvents();
    bool shouldQuit() const { return should_quit_.load(); }
    bool consumeTogglePauseRequest();
    bool consumeSeekRequest(double& normalized_position);
    bool consumeSeekDeltaRequest(double& delta_seconds);
    bool consumeVolumeChangeRequest(float& volume);
    bool consumeSpeedChangeRequest(double& speed_delta);
    bool consumeResetSpeedRequest();
    bool consumeToggleSubtitleRequest();
    bool consumeSetABRepeatStartRequest();
    bool consumeSetABRepeatEndRequest();
    bool consumeClearABRepeatRequest();
    bool consumeScreenshotRequest();
    bool consumeStepFrameBackwardRequest();
    bool consumeStepFrameForwardRequest();
    bool consumePreviousSubtitleTrackRequest();
    bool consumeNextSubtitleTrackRequest();
    bool consumeSubtitleDelayChangeRequest(double& delta_seconds);
    bool consumeAudioDelayChangeRequest(double& delta_seconds);
    bool consumeNextChapterRequest();
    bool consumePreviousChapterRequest();
    bool consumeNextItemRequest();
    bool consumePreviousItemRequest();
    bool consumeOpenFileRequest(std::string& path);
    void setOverlayState(double position, double duration, float volume, bool paused);
    void setSubtitleClock(double subtitle_time_seconds);
    void setSubtitleText(const std::string& text);
    void setSubtitleItems(const std::vector<subtitle::SubtitleItem>& items);
    void setHotkeyManager(const input::HotkeyManager& hotkey_manager);
    RendererDiagnostics getDiagnostics() const;
    void resetDiagnostics();
    bool supportsNativeFrameFormat(AVPixelFormat format) const;
    NativeDeviceView nativeDeviceView() const;
    bool deviceLost(std::string* detail) const;

private:
    struct SubtitleBitmapCacheEntry {
        uint64_t key{0};
        int width{0};
        int height{0};
        std::vector<uint8_t> premul_bgra;
        ComPtr<ID2D1Bitmap1> d2d_bitmap;
        uint64_t last_use_token{0};
    };

    struct ControlLayout {
        SDL_Rect panel;
        SDL_Rect progress_track;
        SDL_Rect volume_track;
    };

    struct OutputDisplayBindingState {
        bool binding_succeeded{false};
        int sdl_display_index{-1};
        std::string sdl_display_name{"unknown"};
        std::string output_device_name{"unknown"};
        std::string binding_error{};
        D3D11HdrOutputSnapshot hdr_output{};
    };

    bool createDeviceResources();
    bool createSwapChainForWindow();
    bool createBackBuffer();
    bool createShaders();
    bool createBlendState();
    bool createTextResources();
    bool createTextTarget();
    bool ensureSubtitleTextFormat(float font_size);
    void clearSubtitleBitmapCache();
    ID2D1Bitmap1* getCachedSubtitleBitmap(const subtitle::SubtitleBitmap& bitmap);
    bool ensureSoftwareTextures(int width, int height);
    bool ensureOverlayBuffer(size_t vertex_count);
    bool resizeSwapChainLocked(int width, int height, DXGI_FORMAT format);
    void disableNativeDirectRendering(const char* reason,
                                      const D3D11_TEXTURE2D_DESC* texture_desc,
                                      intptr_t texture_index,
                                      HRESULT y_plane_hr = S_OK,
                                      HRESULT uv_plane_hr = S_OK);
    bool ensureNativeShaderResourcesLocked(ID3D11Texture2D* texture, intptr_t index, DXGI_FORMAT format);
    bool bindSoftwareFrameLocked(const AVFrame* frame, bool hdr_output_active);
    bool bindNativeFrameLocked(const AVFrame* frame, bool hdr_output_active);
    void appendRect(std::vector<ColorVertex>& vertices, int x, int y, int w, int h, Color color) const;
    ControlLayout computeControlLayout(int window_width, int window_height) const;
    void drawSubtitleLocked(const ControlLayout& layout);
    bool refreshOutputBindingLocked();
    bool updateHdrPresentationLocked(const AVFrame* frame);
    void updatePresentTiming(uint64_t value_us);
    void markHdrOutputDirty();
    bool renderLocked();
    void redrawIfPaused();
    void resetRequests();
    void resetHdrDiagnosticsLocked();
    void toggleFullscreen();

    platform::SdlSubsystemGuard sdl_guard_;
    SDL_Window* window_{nullptr};
    std::atomic<int> width_{0};
    std::atomic<int> height_{0};
    std::atomic<bool> should_quit_{false};
    std::atomic<bool> fullscreen_{false};
    std::atomic<int64_t> last_fullscreen_toggle_ms_{0};
    std::atomic<bool> minimized_{false};
    std::thread::id event_thread_id_{};
    std::atomic<bool> event_thread_guard_reported_{false};
    bool initialized_{false};

    mutable std::mutex render_mutex_;
    mutable std::mutex request_mutex_;
    mutable std::mutex subtitle_mutex_;

    std::atomic<double> overlay_position_{0.0};
    std::atomic<double> overlay_duration_{0.0};
    std::atomic<double> subtitle_clock_seconds_{0.0};
    std::atomic<float> overlay_volume_{1.0f};
    std::atomic<bool> overlay_paused_{false};
    std::vector<subtitle::SubtitleItem> subtitle_items_;
    std::atomic<bool> subtitle_has_animated_content_{false};
    input::HotkeyManager hotkey_manager_{};

    bool toggle_pause_requested_{false};
    bool seek_requested_{false};
    double seek_ratio_{0.0};
    bool seek_delta_requested_{false};
    double seek_delta_seconds_{0.0};
    bool volume_change_requested_{false};
    float requested_volume_{1.0f};
    bool speed_change_requested_{false};
    double speed_delta_{0.0};
    bool speed_reset_requested_{false};
    bool subtitle_toggle_requested_{false};
    bool ab_repeat_start_requested_{false};
    bool ab_repeat_end_requested_{false};
    bool ab_repeat_clear_requested_{false};
    bool screenshot_requested_{false};
    bool step_frame_backward_requested_{false};
    bool step_frame_forward_requested_{false};
    bool subtitle_delay_change_requested_{false};
    double subtitle_delay_delta_seconds_{0.0};
    bool audio_delay_change_requested_{false};
    double audio_delay_delta_seconds_{0.0};
    bool next_chapter_requested_{false};
    bool previous_chapter_requested_{false};
    bool next_item_requested_{false};
    bool previous_item_requested_{false};
    bool open_file_requested_{false};
    std::string open_file_path_;
    float last_nonzero_volume_{1.0f};
    bool dragging_seek_{false};
    bool dragging_volume_{false};
    bool seek_preview_active_{false};
    double seek_preview_ratio_{0.0};

    AVFrame* current_frame_{nullptr};
    bool frame_available_{false};

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<ID3D11Device3> device3_;
    ComPtr<IDXGISwapChain1> swap_chain_;
    ComPtr<IDXGISwapChain3> swap_chain3_;
    ComPtr<IDXGISwapChain4> swap_chain4_;
    ComPtr<ID3D11RenderTargetView> render_target_view_;
    ComPtr<ID3D11VertexShader> video_vertex_shader_;
    ComPtr<ID3D11PixelShader> yuv420_pixel_shader_;
    ComPtr<ID3D11PixelShader> nv12_pixel_shader_;
    ComPtr<ID3D11InputLayout> video_input_layout_;
    ComPtr<ID3D11Buffer> video_vertex_buffer_;
    ComPtr<ID3D11Buffer> color_matrix_buffer_;
    ComPtr<ID3D11SamplerState> sampler_state_;
    ComPtr<ID3D11VertexShader> color_vertex_shader_;
    ComPtr<ID3D11PixelShader> color_pixel_shader_;
    ComPtr<ID3D11InputLayout> color_input_layout_;
    ComPtr<ID3D11Buffer> overlay_vertex_buffer_;
    size_t overlay_vertex_capacity_{0};
    ComPtr<ID3D11BlendState> alpha_blend_state_;
    ComPtr<ID2D1Factory1> d2d_factory_;
    ComPtr<ID2D1Device> d2d_device_;
    ComPtr<ID2D1DeviceContext> d2d_context_;
    ComPtr<ID2D1Bitmap1> d2d_target_bitmap_;
    ComPtr<IDWriteFactory> dwrite_factory_;
    ComPtr<IDWriteFontCollection> subtitle_dwrite_font_collection_;
    ComPtr<IDWriteTextFormat> subtitle_text_format_;
    ComPtr<ID2D1SolidColorBrush> subtitle_fill_brush_;
    ComPtr<ID2D1SolidColorBrush> subtitle_shadow_brush_;
    ComPtr<ID2D1SolidColorBrush> subtitle_background_brush_;
    float subtitle_font_size_{0.0f};
    std::vector<SubtitleBitmapCacheEntry> subtitle_bitmap_cache_;
    uint64_t subtitle_bitmap_cache_use_token_{0};

    int software_width_{0};
    int software_height_{0};
    ComPtr<ID3D11Texture2D> tex_y_;
    ComPtr<ID3D11Texture2D> tex_u_;
    ComPtr<ID3D11Texture2D> tex_v_;
    ComPtr<ID3D11ShaderResourceView> srv_y_;
    ComPtr<ID3D11ShaderResourceView> srv_u_;
    ComPtr<ID3D11ShaderResourceView> srv_v_;

    ID3D11Texture2D* native_texture_ptr_{nullptr};
    intptr_t native_texture_index_{0};
    DXGI_FORMAT native_texture_format_{DXGI_FORMAT_UNKNOWN};
    ComPtr<ID3D11ShaderResourceView1> native_srv_y_;
    ComPtr<ID3D11ShaderResourceView1> native_srv_uv_;
    std::atomic<bool> native_direct_rendering_disabled_{false};
    D3D11DiagnosticsSnapshot d3d11_diagnostics_{};
    D3D11HdrPresentMode hdr_present_mode_{D3D11HdrPresentMode::Auto};
    DXGI_FORMAT current_swapchain_format_{DXGI_FORMAT_B8G8R8A8_UNORM};
    DXGI_COLOR_SPACE_TYPE current_output_color_space_{DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709};
    OutputDisplayBindingState output_binding_{};
    bool hdr_output_dirty_{true};
    bool hdr_present_requested_{false};
    bool hdr_present_active_{false};
    bool hdr_content_detected_{false};
    bool hdr_output_advanced_color_active_{false};
    bool hdr_output_hdr_active_{false};
    bool hdr_metadata_available_{false};
    bool hdr_metadata_applied_{false};
    std::string hdr_metadata_source_{"none"};
    std::string hdr_present_decision_{"not-evaluated"};
    std::string hdr_error_{};
    std::atomic<uint64_t> hdr_state_reload_count_{0};
    std::atomic<uint64_t> present_count_{0};
    std::atomic<uint64_t> present_failures_{0};
    std::atomic<uint64_t> present_time_us_total_{0};
    std::atomic<uint64_t> present_time_us_max_{0};
    std::atomic<bool> device_lost_{false};
    std::string device_lost_detail_;  // 仅在 render_mutex_ 内读写
    uint64_t forced_device_lost_after_presents_{0};
};

}  // namespace vp::render
