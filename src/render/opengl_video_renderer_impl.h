#pragma once

// OpenGLVideoRenderer::Impl definition shared by the opengl_*.cpp files.
#include "opengl_platform_support.h"

namespace vp::render {

using namespace gl_detail;

class OpenGLVideoRenderer::Impl {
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
    void setSubtitleTrackState(int current_ordinal, int track_count);
    void setSubtitleTrackCatalog(const std::vector<std::string>& track_labels, int current_ordinal);
    void setHotkeyManager(const input::HotkeyManager& hotkey_manager);
    RendererDiagnostics getDiagnostics() const;
    void resetDiagnostics();
    bool supportsNativeFrameFormat(AVPixelFormat format) const;
    bool supportsDirectFrameFormat(AVPixelFormat format) const;
    NativeDeviceView nativeDeviceView() const;

private:
    struct PendingVideoFrame {
        int width{0};
        int height{0};
        AVPixelFormat format{AV_PIX_FMT_NONE};
        uint64_t submission_id{0};
        AVColorRange color_range{AVCOL_RANGE_UNSPECIFIED};
        AVColorSpace color_space{AVCOL_SPC_UNSPECIFIED};
        AVColorTransferCharacteristic color_transfer{AVCOL_TRC_UNSPECIFIED};
        AVColorPrimaries color_primaries{AVCOL_PRI_UNSPECIFIED};
        int y_pitch{0};
        int u_pitch{0};
        int v_pitch{0};
        std::vector<uint8_t> y_plane;
        std::vector<uint8_t> u_plane;
        std::vector<uint8_t> v_plane;
        AVFrame* native_frame{nullptr};
        bool valid{false};

        PendingVideoFrame() = default;
        ~PendingVideoFrame() { reset(); }
        PendingVideoFrame(const PendingVideoFrame&) = delete;
        PendingVideoFrame& operator=(const PendingVideoFrame&) = delete;
        PendingVideoFrame(PendingVideoFrame&& other) noexcept { moveFrom(std::move(other)); }
        PendingVideoFrame& operator=(PendingVideoFrame&& other) noexcept {
            if (this != &other) {
                reset();
                moveFrom(std::move(other));
            }
            return *this;
        }
        void reset() {
            if (native_frame) av_frame_free(&native_frame);
            width = height = 0;
            format = AV_PIX_FMT_NONE;
            submission_id = 0;
            color_range = AVCOL_RANGE_UNSPECIFIED;
            color_space = AVCOL_SPC_UNSPECIFIED;
            color_transfer = AVCOL_TRC_UNSPECIFIED;
            color_primaries = AVCOL_PRI_UNSPECIFIED;
            y_pitch = u_pitch = v_pitch = 0;
            y_plane.clear();
            u_plane.clear();
            v_plane.clear();
            valid = false;
        }
        bool isNative() const { return native_frame != nullptr && format == AV_PIX_FMT_D3D11; }
    private:
        void moveFrom(PendingVideoFrame&& other) {
            width = other.width;
            height = other.height;
            format = other.format;
            submission_id = other.submission_id;
            color_range = other.color_range;
            color_space = other.color_space;
            color_transfer = other.color_transfer;
            color_primaries = other.color_primaries;
            y_pitch = other.y_pitch;
            u_pitch = other.u_pitch;
            v_pitch = other.v_pitch;
            y_plane = std::move(other.y_plane);
            u_plane = std::move(other.u_plane);
            v_plane = std::move(other.v_plane);
            native_frame = other.native_frame;
            valid = other.valid;
            other.native_frame = nullptr;
            other.width = other.height = 0;
            other.format = AV_PIX_FMT_NONE;
            other.submission_id = 0;
            other.color_range = AVCOL_RANGE_UNSPECIFIED;
            other.color_space = AVCOL_SPC_UNSPECIFIED;
            other.color_transfer = AVCOL_TRC_UNSPECIFIED;
            other.color_primaries = AVCOL_PRI_UNSPECIFIED;
            other.y_pitch = other.u_pitch = other.v_pitch = 0;
            other.valid = false;
        }
    };

    struct ControlRequests {
        bool toggle_pause_requested{false};
        bool seek_requested{false};
        double seek_ratio{0.0};
        bool seek_delta_requested{false};
        double seek_delta_seconds{0.0};
        bool volume_change_requested{false};
        float requested_volume{1.0f};
        bool speed_change_requested{false};
        double speed_delta{0.0};
        bool speed_reset_requested{false};
        bool subtitle_toggle_requested{false};
        bool ab_repeat_start_requested{false};
        bool ab_repeat_end_requested{false};
        bool ab_repeat_clear_requested{false};
        bool screenshot_requested{false};
        bool step_frame_backward_requested{false};
        bool step_frame_forward_requested{false};
        bool previous_subtitle_track_requested{false};
        bool next_subtitle_track_requested{false};
        bool subtitle_delay_change_requested{false};
        double subtitle_delay_delta_seconds{0.0};
        bool audio_delay_change_requested{false};
        double audio_delay_delta_seconds{0.0};
        bool next_chapter_requested{false};
        bool previous_chapter_requested{false};
        bool next_item_requested{false};
        bool previous_item_requested{false};
    };
    struct SubtitleSnapshot {
        std::vector<subtitle::SubtitleItem> items;
    };

    struct OutputColorState {
        bool hdr_bridge_requested{false};
        bool hdr_bridge_active{false};
        OpenGLHdrBridgeDecision hdr_bridge_decision{OpenGLHdrBridgeDecision::NotEvaluated};
        bool lut_active{false};
    };

    struct ControlLayout {
        SDL_Rect panel{0, 0, 0, 0};
        SDL_Rect previous_item_button{0, 0, 0, 0};
        SDL_Rect play_button{0, 0, 0, 0};
        SDL_Rect next_item_button{0, 0, 0, 0};
        SDL_Rect subtitle_previous_button{0, 0, 0, 0};
        SDL_Rect subtitle_text{0, 0, 0, 0};
        SDL_Rect subtitle_next_button{0, 0, 0, 0};
        SDL_Rect time_text{0, 0, 0, 0};
        SDL_Rect mute_button{0, 0, 0, 0};
        SDL_Rect fullscreen_button{0, 0, 0, 0};
        SDL_Rect progress_track{0, 0, 0, 0};
        SDL_Rect progress_hit_box{0, 0, 0, 0};
        SDL_Rect volume_track{0, 0, 0, 0};
        SDL_Rect volume_hit_box{0, 0, 0, 0};
    };

    bool copyFrameData(const AVFrame& frame, PendingVideoFrame& out);
    bool refNativeFrame(const AVFrame& frame, PendingVideoFrame& out);
    void renderLoop();
    void pumpEvents();
    void handleKeyDown(int key_code, SDL_Scancode scancode, unsigned short modifiers, bool is_repeat);
    void handleMouseButtonDown(int mouse_x, int mouse_y, uint8_t button);
    void handleMouseMotion(int mouse_x, int mouse_y);
    void handleMouseButtonUp(uint8_t button);
    void applyAction(input::PlayerAction action, unsigned short modifiers);
    void requestFullscreenToggle();
    void requestRedraw();
    void requestRedrawIfPaused();
    void showOsdFor(uint64_t duration_ms = kOsdHoldMs);
    bool createGlContext();
    void destroyGlResources();
    bool ensureGlTextures(const PendingVideoFrame& frame);
    bool uploadFrameTextures(const PendingVideoFrame& frame);
    void renderCurrentFrame(const PendingVideoFrame* frame);
    void renderSoftwareFrame(const PendingVideoFrame& frame, int drawable_width, int drawable_height);
    void renderNativeFrame(const PendingVideoFrame& frame, int drawable_width, int drawable_height);
    OutputColorState evaluateOutputColorState(const PendingVideoFrame& frame);
    bool initializeOutputLutTexture(const std::string& lut_source,
                                    const std::string& lut_path,
                                    std::string& profile_description,
                                    std::string& lut_error);
    void resetOutputLutTexture();
    void markOutputColorBindingDirty();
    void refreshOutputColorBinding(bool force_reload = false);
    void logColorPipelineIfChanged(const PendingVideoFrame& frame, bool native_path);
    void drawAspectQuad(int drawable_width, int drawable_height, int frame_width, int frame_height);
    void drawFilledRect(int drawable_width, int drawable_height, int x, int y, int w, int h, float r, float g, float b, float a);
    void drawFilledTriangle(int drawable_width,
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
                            float a);
    void drawFilledCircle(int drawable_width,
                          int drawable_height,
                          float center_x,
                          float center_y,
                          float radius,
                          float r,
                          float g,
                          float b,
                          float a);
    void drawOverlayText(int drawable_width,
                         int drawable_height,
                         int x,
                         int y,
                         int glyph_height,
                         const std::string& text,
                         float r,
                         float g,
                         float b,
                         float a);
    ControlLayout computeControlLayout(int drawable_width, int drawable_height) const;
    void drawSubtitleOverlay(const PendingVideoFrame* frame, int drawable_width, int drawable_height);
    void drawOsdOverlay(const PendingVideoFrame* frame, int drawable_width, int drawable_height);
    bool updateSubtitleTextureIfNeeded(const PendingVideoFrame* frame, int drawable_width, int drawable_height);
    SubtitleSnapshot snapshotSubtitleState() const;
    bool consumeFlagRequest(bool& flag);
    bool consumeDoubleRequest(bool& requested, double& value, double& out);
    bool consumeFloatRequest(bool& requested, float& value, float& out);

#if defined(_WIN32)
    struct NativeVideoVertex { float x; float y; float u; float v; };
    struct SubtitleBitmapCacheEntry {
        uint64_t key{0};
        int width{0};
        int height{0};
        std::vector<uint8_t> premul_bgra;
        ComPtr<ID2D1Bitmap> d2d_bitmap;
        uint64_t last_use_token{0};
    };
    bool initializeNativeInterop();
    void destroyNativeInterop();
    bool loadWglInteropFunctions();
    bool createNativeD3DDevice();
    bool createNativeD3DShaders();
    bool ensureNativeSourceViewsLocked(ID3D11Texture2D* texture, intptr_t index, DXGI_FORMAT format);
    bool ensureNativeInteropTarget(int width, int height);
    void resetNativeInteropTarget();
    bool updateNativeGlTexture(const AVFrame* frame, bool hdr_bridge_active);
    bool ensureSubtitleTextResources();
    void resetSubtitleTextResources();
    void clearSubtitleBitmapCache();
    ID2D1Bitmap* getCachedSubtitleBitmap(const subtitle::SubtitleBitmap& bitmap);
    bool renderSubtitleItemsWithD2D(const std::vector<subtitle::SubtitleItem>& items, const PendingVideoFrame* frame, int drawable_width, int drawable_height, const SDL_Rect& video_rect);
    void disableNativeInterop(const char* reason,
                              const D3D11_TEXTURE2D_DESC* texture_desc = nullptr,
                              intptr_t texture_index = 0,
                              HRESULT y_plane_hr = S_OK,
                              HRESULT uv_plane_hr = S_OK);
#endif

    std::string title_;
    platform::SdlSubsystemGuard sdl_guard_;
    SDL_Window* window_{nullptr};
    void* gl_context_{nullptr};
    std::atomic<int> width_{0};
    std::atomic<int> height_{0};
    std::thread::id event_thread_id_{};
    std::atomic<bool> event_thread_guard_reported_{false};
    std::atomic<bool> should_quit_{false};
    std::atomic<bool> fullscreen_{false};
    std::atomic<int64_t> last_fullscreen_toggle_request_ms_{0};
    std::atomic<bool> minimized_{false};
    std::atomic<bool> render_running_{false};
    std::atomic<bool> render_initialized_{false};
    std::atomic<bool> render_init_success_{false};
    std::atomic<bool> fullscreen_toggle_requested_{false};
    std::atomic<bool> clear_requested_{false};
    std::atomic<bool> redraw_requested_{false};
    std::thread render_thread_;
    std::mutex frame_mutex_;
    std::condition_variable frame_cv_;
    PendingVideoFrame pending_frame_;
    bool pending_frame_ready_{false};
    uint64_t last_submitted_frame_id_{0};
    uint64_t last_presented_frame_id_{0};
    bool present_wait_warning_logged_{false};

    std::mutex request_mutex_;
    ControlRequests requests_{};
    bool open_file_requested_{false};
    std::string open_file_path_;
    float last_nonzero_volume_{1.0f};
    bool dragging_seek_{false};
    bool dragging_volume_{false};
    bool seek_preview_active_{false};
    double seek_preview_ratio_{0.0};
    bool hover_panel_{false};
    bool hover_previous_item_button_{false};
    bool hover_play_button_{false};
    bool hover_next_item_button_{false};
    bool hover_subtitle_previous_button_{false};
    bool hover_subtitle_next_button_{false};
    bool hover_progress_{false};
    bool hover_mute_button_{false};
    bool hover_volume_{false};
    bool hover_fullscreen_button_{false};

    std::atomic<double> overlay_position_{0.0};
    std::atomic<double> overlay_duration_{0.0};
    std::atomic<double> subtitle_clock_seconds_{0.0};
    std::atomic<float> overlay_volume_{1.0f};
    std::atomic<bool> overlay_paused_{false};
    std::atomic<uint64_t> osd_visible_until_ms_{0};

    mutable std::mutex subtitle_mutex_;
    std::vector<subtitle::SubtitleItem> subtitle_items_;
    std::atomic<uint64_t> subtitle_generation_{1};
    std::atomic<bool> subtitle_has_animated_content_{false};
    std::atomic<int> subtitle_track_current_ordinal_{0};
    std::atomic<int> subtitle_track_count_{0};
    std::vector<std::string> subtitle_track_labels_;
    std::string subtitle_track_feedback_text_;
    std::atomic<uint64_t> subtitle_track_feedback_until_ms_{0};
    input::HotkeyManager hotkey_manager_{};

    GLuint yuv420_program_{0};
    GLint yuv420_tex_y_location_{-1};
    GLint yuv420_tex_u_location_{-1};
    GLint yuv420_tex_v_location_{-1};
    GLint yuv420_coeff_r_location_{-1};
    GLint yuv420_coeff_g_location_{-1};
    GLint yuv420_coeff_b_location_{-1};
    GLint yuv420_color_config0_location_{-1};
    GLint yuv420_lut_location_{-1};
    GLuint nv12_program_{0};
    GLint nv12_tex_y_location_{-1};
    GLint nv12_tex_uv_location_{-1};
    GLint nv12_coeff_r_location_{-1};
    GLint nv12_coeff_g_location_{-1};
    GLint nv12_coeff_b_location_{-1};
    GLint nv12_color_config0_location_{-1};
    GLint nv12_lut_location_{-1};
    GLuint rgb_program_{0};
    GLint rgb_tex_location_{-1};
    GLint rgb_color_config0_location_{-1};
    GLint rgb_lut_location_{-1};

    GLuint tex_y_{0};
    GLuint tex_u_{0};
    GLuint tex_v_{0};
    GLuint tex_uv_{0};
    GLuint output_lut_texture_{0};
    int texture_width_{0};
    int texture_height_{0};
    AVPixelFormat texture_format_{AV_PIX_FMT_NONE};

    GLuint subtitle_texture_{0};
    int subtitle_texture_width_{0};
    int subtitle_texture_height_{0};
    bool subtitle_texture_valid_{false};
    uint64_t rendered_subtitle_generation_{0};
    double rendered_subtitle_clock_seconds_{-1.0};
    SDL_Rect subtitle_cached_video_rect_{0, 0, 0, 0};
    int subtitle_cached_drawable_width_{0};
    int subtitle_cached_drawable_height_{0};
    std::vector<uint8_t> subtitle_pixels_;
    std::string last_color_pipeline_signature_;
    std::string gl_vendor_;
    std::string gl_renderer_;
    std::string gl_version_;

    std::atomic<uint64_t> frame_copy_frames_{0};
    std::atomic<uint64_t> frame_copy_bytes_{0};
    std::atomic<uint64_t> frame_copy_time_us_total_{0};
    std::atomic<uint64_t> frame_copy_time_us_max_{0};
    std::atomic<uint64_t> native_interop_frames_{0};
    std::atomic<uint64_t> native_interop_disable_events_{0};
    std::atomic<uint64_t> present_wait_timeouts_{0};
    OpenGLPresentMode present_mode_requested_{OpenGLPresentMode::Auto};
    std::string present_mode_active_{"unknown"};
    OpenGLHdrBridgeMode hdr_bridge_mode_{OpenGLHdrBridgeMode::Auto};
    std::atomic<bool> hdr_bridge_requested_{false};
    std::atomic<bool> hdr_bridge_active_{false};
    std::atomic<int> hdr_bridge_decision_{static_cast<int>(OpenGLHdrBridgeDecision::NotEvaluated)};
    mutable std::mutex output_color_mutex_;
    std::string configured_cube_lut_path_;
    std::string configured_manual_icc_profile_path_;
    bool output_auto_icc_enabled_{false};
    std::string output_lut_path_;
    std::string output_lut_error_;
    std::string output_lut_source_{"none"};
    std::string output_display_name_{"unknown"};
    std::string output_display_device_name_{"unknown"};
    std::string output_icc_profile_source_{"none"};
    std::string output_icc_profile_path_;
    std::string output_icc_profile_description_{"unknown"};
    std::string output_binding_error_;
    std::atomic<bool> output_lut_configured_{false};
    std::atomic<bool> output_lut_active_{false};
    std::atomic<int> output_lut_size_{0};
    std::atomic<uint64_t> output_lut_reload_count_{0};
    std::atomic<int> output_display_index_{-1};
    std::atomic<bool> output_icc_profile_available_{false};
    std::atomic<bool> output_color_binding_dirty_{true};

#if defined(_WIN32)
    ComPtr<ID3D11Device> native_d3d_device_;
    ComPtr<ID3D11DeviceContext> native_d3d_context_;
    ComPtr<ID3D11Device3> native_d3d_device3_;
    ComPtr<ID3D11VertexShader> native_video_vertex_shader_;
    ComPtr<ID3D11PixelShader> native_nv12_pixel_shader_;
    ComPtr<ID3D11InputLayout> native_video_input_layout_;
    ComPtr<ID3D11Buffer> native_video_vertex_buffer_;
    ComPtr<ID3D11Buffer> native_color_matrix_buffer_;
    ComPtr<ID3D11SamplerState> native_sampler_state_;
    ComPtr<ID3D11Texture2D> native_output_texture_;
    ComPtr<ID3D11RenderTargetView> native_output_rtv_;
    ID3D11Texture2D* native_source_texture_ptr_{nullptr};
    intptr_t native_source_index_{0};
    DXGI_FORMAT native_source_format_{DXGI_FORMAT_UNKNOWN};
    ComPtr<ID3D11ShaderResourceView1> native_srv_y_;
    ComPtr<ID3D11ShaderResourceView1> native_srv_uv_;
    PFNWGLDXOPENDEVICENVPROC wgl_dx_open_device_nv_{nullptr};
    PFNWGLDXCLOSEDEVICENVPROC wgl_dx_close_device_nv_{nullptr};
    PFNWGLDXREGISTEROBJECTNVPROC wgl_dx_register_object_nv_{nullptr};
    PFNWGLDXUNREGISTEROBJECTNVPROC wgl_dx_unregister_object_nv_{nullptr};
    PFNWGLDXLOCKOBJECTSNVPROC wgl_dx_lock_objects_nv_{nullptr};
    PFNWGLDXUNLOCKOBJECTSNVPROC wgl_dx_unlock_objects_nv_{nullptr};
    HANDLE interop_device_handle_{nullptr};
    HANDLE interop_object_handle_{nullptr};
    bool interop_object_locked_{false};
    GLuint native_gl_texture_{0};
    int native_output_width_{0};
    int native_output_height_{0};
    std::atomic<bool> native_startup_allowed_{false};
    std::atomic<bool> native_session_disabled_{false};
    OpenGLDiagnosticsSnapshot native_diagnostics_{};
    OpenGLNativeInteropOverride native_override_mode_{OpenGLNativeInteropOverride::Auto};
    ComPtr<ID2D1Factory> subtitle_d2d_factory_;
    ComPtr<IDWriteFactory> subtitle_dwrite_factory_;
    ComPtr<IDWriteFontCollection> subtitle_dwrite_font_collection_;
    ComPtr<ID2D1DCRenderTarget> subtitle_d2d_target_;
    ComPtr<ID2D1SolidColorBrush> subtitle_fill_brush_;
    ComPtr<ID2D1SolidColorBrush> subtitle_shadow_brush_;
    ComPtr<ID2D1SolidColorBrush> subtitle_background_brush_;
    std::vector<SubtitleBitmapCacheEntry> subtitle_bitmap_cache_;
    uint64_t subtitle_bitmap_cache_use_token_{0};
#endif
};

}  // namespace vp::render
