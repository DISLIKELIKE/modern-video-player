#include "opengl_video_renderer_impl.h"

namespace vp::render {

bool OpenGLVideoRenderer::Impl::init(const VideoRendererConfig& config) {
    close();
    if (readOpenGLForceInitFail()) {
        LOG_WARNING("OpenGL renderer init force-failed by MVP_OPENGL_FORCE_INIT_FAIL");
        return false;
    }
    sdl_guard_ = platform::SdlSubsystemGuard(SDL_INIT_VIDEO | SDL_INIT_AUDIO);
    if (!sdl_guard_.ok()) {
        LOG_ERROR("SDL init failed for OpenGL renderer: " << sdl_guard_.lastError());
        return false;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#if defined(SDL_GL_CONTEXT_PROFILE_MASK) && defined(SDL_GL_CONTEXT_PROFILE_COMPATIBILITY)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);

    title_ = config.title;
    const WindowSize window_size = computeInitialWindowSize(config.width, config.height);
    width_.store(window_size.width);
    height_.store(window_size.height);
    window_ = SDL_CreateWindow(config.title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               width_.load(), height_.load(),
                               SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!window_) {
        LOG_ERROR("SDL window creation failed for OpenGL renderer: " << SDL_GetError());
        sdl_guard_ = {};
        return false;
    }
    SDL_EventState(SDL_SYSWMEVENT, SDL_ENABLE);
    SDL_SetWindowMinimumSize(window_, kMinWindowWidth, kMinWindowHeight);
    // Hotkeys use SDL_KEYDOWN; an active IME would swallow them.
    SDL_StopTextInput();
    LOG_INFO("[OpenGL渲染][窗口创建] 已关闭文本输入，避免输入法拦截快捷键；TextInputActive=" << (SDL_IsTextInputActive() ? 1 : 0));

    should_quit_.store(false);
    event_thread_id_ = std::this_thread::get_id();
    event_thread_guard_reported_.store(false);
    fullscreen_.store(false);
    last_fullscreen_toggle_request_ms_.store(0);
    minimized_.store(false);
    render_running_.store(true);
    render_initialized_.store(false);
    render_init_success_.store(false);
    fullscreen_toggle_requested_.store(false);
    clear_requested_.store(false);
    redraw_requested_.store(false);
    osd_visible_until_ms_.store(0);
    subtitle_track_current_ordinal_.store(0);
    subtitle_track_count_.store(0);
    subtitle_track_feedback_until_ms_.store(0);
    {
        std::lock_guard<std::mutex> subtitle_lock(subtitle_mutex_);
        subtitle_track_labels_.clear();
        subtitle_track_feedback_text_.clear();
    }
    pending_frame_.reset();
    pending_frame_ready_ = false;
    last_submitted_frame_id_ = 0;
    last_presented_frame_id_ = 0;
    present_wait_warning_logged_ = false;
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        requests_ = ControlRequests{};
        open_file_requested_ = false;
        open_file_path_.clear();
        last_nonzero_volume_ = 1.0f;
        dragging_seek_ = false;
        dragging_volume_ = false;
        seek_preview_active_ = false;
        seek_preview_ratio_ = 0.0;
        hover_panel_ = false;
        hover_previous_item_button_ = false;
        hover_play_button_ = false;
        hover_next_item_button_ = false;
        hover_subtitle_previous_button_ = false;
        hover_subtitle_next_button_ = false;
        hover_progress_ = false;
        hover_mute_button_ = false;
        hover_volume_ = false;
        hover_fullscreen_button_ = false;
    }
    resetDiagnostics();
    hdr_bridge_mode_ = readOpenGLHdrBridgeMode();
    hdr_bridge_requested_.store(false);
    hdr_bridge_active_.store(false);
    hdr_bridge_decision_.store(static_cast<int>(OpenGLHdrBridgeDecision::NotEvaluated));
    configured_cube_lut_path_ = trimAscii(readOpenGLOutputLutPath());
    configured_manual_icc_profile_path_ = trimAscii(readOpenGLIccProfilePath());
    output_auto_icc_enabled_ = readOpenGLAutoIccProfileEnabled();
    output_lut_path_.clear();
    output_lut_error_.clear();
    output_lut_source_ = "none";
    output_display_index_.store(-1);
    output_display_name_ = "unknown";
    output_display_device_name_ = "unknown";
    output_icc_profile_available_.store(false);
    output_icc_profile_source_ = "none";
    output_icc_profile_path_.clear();
    output_icc_profile_description_ = "unknown";
    output_binding_error_.clear();
    output_lut_configured_.store(false);
    output_lut_active_.store(false);
    output_lut_size_.store(0);
    output_lut_reload_count_.store(0);
    output_color_binding_dirty_.store(true);

    render_thread_ = std::thread(&Impl::renderLoop, this);
    for (int i = 0; i < 200 && !render_initialized_.load(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!render_initialized_.load() || !render_init_success_.load()) {
        LOG_ERROR("OpenGL renderer thread initialization failed");
        close();
        return false;
    }

    showOsdFor();
    LOG_INFO("OpenGL renderer initialized: window=" << width_.load() << "x" << height_.load());
    return true;
}

void OpenGLVideoRenderer::Impl::close() {
    render_running_.store(false);
    frame_cv_.notify_all();
    if (render_thread_.joinable()) {
        render_thread_.join();
    }
    {
        std::lock_guard<std::mutex> lock(frame_mutex_);
        pending_frame_.reset();
        pending_frame_ready_ = false;
        last_submitted_frame_id_ = 0;
        last_presented_frame_id_ = 0;
        present_wait_warning_logged_ = false;
    }
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    title_.clear();
    width_.store(0);
    height_.store(0);
    should_quit_.store(false);
    event_thread_id_ = std::thread::id{};
    event_thread_guard_reported_.store(false);
    fullscreen_.store(false);
    last_fullscreen_toggle_request_ms_.store(0);
    minimized_.store(false);
    render_initialized_.store(false);
    render_init_success_.store(false);
    fullscreen_toggle_requested_.store(false);
    clear_requested_.store(false);
    redraw_requested_.store(false);
    texture_width_ = 0;
    texture_height_ = 0;
    texture_format_ = AV_PIX_FMT_NONE;
    subtitle_texture_width_ = 0;
    subtitle_texture_height_ = 0;
    subtitle_texture_valid_ = false;
    rendered_subtitle_generation_ = 0;
    rendered_subtitle_clock_seconds_ = -1.0;
    subtitle_cached_video_rect_ = SDL_Rect{0, 0, 0, 0};
    subtitle_cached_drawable_width_ = 0;
    subtitle_cached_drawable_height_ = 0;
    subtitle_pixels_.clear();
    last_color_pipeline_signature_.clear();
    gl_vendor_.clear();
    gl_renderer_.clear();
    gl_version_.clear();
    hdr_bridge_mode_ = OpenGLHdrBridgeMode::Auto;
    configured_cube_lut_path_.clear();
    configured_manual_icc_profile_path_.clear();
    output_auto_icc_enabled_ = false;
    hdr_bridge_requested_.store(false);
    hdr_bridge_active_.store(false);
    hdr_bridge_decision_.store(static_cast<int>(OpenGLHdrBridgeDecision::NotEvaluated));
    output_lut_path_.clear();
    output_lut_error_.clear();
    output_lut_source_ = "none";
    output_lut_configured_.store(false);
    output_lut_active_.store(false);
    output_lut_size_.store(0);
    output_lut_reload_count_.store(0);
    output_display_index_.store(-1);
    output_display_name_ = "unknown";
    output_display_device_name_ = "unknown";
    output_icc_profile_available_.store(false);
    output_icc_profile_source_ = "none";
    output_icc_profile_path_.clear();
    output_icc_profile_description_ = "unknown";
    output_binding_error_.clear();
    output_color_binding_dirty_.store(true);
#if defined(_WIN32)
    native_startup_allowed_.store(false);
    native_session_disabled_.store(false);
    native_diagnostics_ = {};
    native_override_mode_ = OpenGLNativeInteropOverride::Auto;
    resetSubtitleTextResources();
#endif
    sdl_guard_ = {};
}

void OpenGLVideoRenderer::Impl::renderFrame(const core::VideoFrame& frame) {
    if (!frame.valid || !frame.frame || !render_running_.load()) {
        return;
    }

    PendingVideoFrame copy;
    const AVPixelFormat format = static_cast<AVPixelFormat>(frame.frame->format);
    const bool accepted = (format == AV_PIX_FMT_D3D11 && supportsNativeFrameFormat(format))
        ? refNativeFrame(*frame.frame, copy)
        : copyFrameData(*frame.frame, copy);
    if (!accepted) {
        const char* format_name = av_get_pix_fmt_name(format);
        LOG_WARNING("OpenGL renderer rejected frame format: " << (format_name ? format_name : "unknown"));
        return;
    }

    {
        std::lock_guard<std::mutex> lock(frame_mutex_);
        copy.submission_id = ++last_submitted_frame_id_;
        pending_frame_ = std::move(copy);
        pending_frame_ready_ = true;
    }
    redraw_requested_.store(true);
    frame_cv_.notify_one();
}

bool OpenGLVideoRenderer::Impl::copyFrameData(const AVFrame& frame, PendingVideoFrame& out) {
    const AVPixelFormat format = static_cast<AVPixelFormat>(frame.format);
    if ((format != AV_PIX_FMT_YUV420P && !isSoftwareTwoPlaneFormat(format)) ||
        frame.width <= 0 || frame.height <= 0 || !frame.data[0] || frame.linesize[0] <= 0) {
        return false;
    }

    const auto copy_start = std::chrono::steady_clock::now();
    out.reset();
    out.width = frame.width;
    out.height = frame.height;
    out.format = format;
    out.color_range = frame.color_range;
    out.color_space = frame.colorspace;
    out.color_transfer = frame.color_trc;
    out.color_primaries = frame.color_primaries;
    const int bytes_per_component = isHighBitDepthSemiPlanarFormat(format) ? 2 : 1;
    out.y_pitch = frame.width * bytes_per_component;
    out.y_plane.resize(static_cast<size_t>(out.y_pitch) * static_cast<size_t>(out.height));
    for (int row = 0; row < frame.height; ++row) {
        std::memcpy(out.y_plane.data() + static_cast<size_t>(row) * static_cast<size_t>(out.y_pitch),
                    frame.data[0] + static_cast<ptrdiff_t>(row) * frame.linesize[0],
                    static_cast<size_t>(out.y_pitch));
    }

    uint64_t copied_bytes = static_cast<uint64_t>(out.y_plane.size());
    const int chroma_width = chromaExtent(frame.width);
    const int chroma_height = chromaExtent(frame.height);
    if (format == AV_PIX_FMT_YUV420P) {
        if (!frame.data[1] || !frame.data[2] || frame.linesize[1] <= 0 || frame.linesize[2] <= 0) {
            out.reset();
            return false;
        }
        out.u_pitch = chroma_width;
        out.v_pitch = chroma_width;
        out.u_plane.resize(static_cast<size_t>(out.u_pitch) * static_cast<size_t>(chroma_height));
        out.v_plane.resize(static_cast<size_t>(out.v_pitch) * static_cast<size_t>(chroma_height));
        for (int row = 0; row < chroma_height; ++row) {
            std::memcpy(out.u_plane.data() + static_cast<size_t>(row) * static_cast<size_t>(out.u_pitch),
                        frame.data[1] + static_cast<ptrdiff_t>(row) * frame.linesize[1],
                        static_cast<size_t>(out.u_pitch));
            std::memcpy(out.v_plane.data() + static_cast<size_t>(row) * static_cast<size_t>(out.v_pitch),
                        frame.data[2] + static_cast<ptrdiff_t>(row) * frame.linesize[2],
                        static_cast<size_t>(out.v_pitch));
        }
        copied_bytes += static_cast<uint64_t>(out.u_plane.size() + out.v_plane.size());
    } else {
        if (!frame.data[1] || frame.linesize[1] <= 0) {
            out.reset();
            return false;
        }
        out.u_pitch = frame.width * bytes_per_component;
        out.u_plane.resize(static_cast<size_t>(out.u_pitch) * static_cast<size_t>(chroma_height));
        for (int row = 0; row < chroma_height; ++row) {
            std::memcpy(out.u_plane.data() + static_cast<size_t>(row) * static_cast<size_t>(out.u_pitch),
                        frame.data[1] + static_cast<ptrdiff_t>(row) * frame.linesize[1],
                        static_cast<size_t>(out.u_pitch));
        }
        copied_bytes += static_cast<uint64_t>(out.u_plane.size());
    }
    out.valid = true;

    const uint64_t elapsed_us = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - copy_start).count());
    frame_copy_frames_.fetch_add(1);
    frame_copy_bytes_.fetch_add(copied_bytes);
    frame_copy_time_us_total_.fetch_add(elapsed_us);
    updateMaxAtomic(frame_copy_time_us_max_, elapsed_us);
    return true;
}

bool OpenGLVideoRenderer::Impl::refNativeFrame(const AVFrame& frame, PendingVideoFrame& out) {
    if (frame.format != AV_PIX_FMT_D3D11 || frame.width <= 0 || frame.height <= 0 || !frame.data[0]) {
        return false;
    }
    out.reset();
    out.native_frame = av_frame_alloc();
    if (!out.native_frame) {
        return false;
    }
    if (av_frame_ref(out.native_frame, const_cast<AVFrame*>(&frame)) < 0) {
        av_frame_free(&out.native_frame);
        return false;
    }
    out.width = frame.width;
    out.height = frame.height;
    out.format = static_cast<AVPixelFormat>(frame.format);
    out.color_range = frame.color_range;
    out.color_space = frame.colorspace;
    out.color_transfer = frame.color_trc;
    out.color_primaries = frame.color_primaries;
    out.valid = true;
    return true;
}

void OpenGLVideoRenderer::Impl::present() {
    std::unique_lock<std::mutex> lock(frame_mutex_);
    const uint64_t target_submission_id = last_submitted_frame_id_;
    redraw_requested_.store(true);
    frame_cv_.notify_one();
    if (target_submission_id == 0 ||
        last_presented_frame_id_ >= target_submission_id ||
        !render_running_.load() ||
        !render_initialized_.load() ||
        !render_init_success_.load()) {
        return;
    }

    const bool presented = frame_cv_.wait_for(lock, kOpenGLPresentWaitTimeout, [this, target_submission_id] {
        return !render_running_.load() || last_presented_frame_id_ >= target_submission_id;
    });
    if (presented) {
        present_wait_warning_logged_ = false;
        return;
    }
    present_wait_timeouts_.fetch_add(1);
    if (!present_wait_warning_logged_) {
        present_wait_warning_logged_ = true;
        LOG_WARNING("OpenGL present wait timed out: target_submission_id=" << target_submission_id
                    << " presented_submission_id=" << last_presented_frame_id_
                    << " pending_frame_ready=" << boolName(pending_frame_ready_));
    }
}

void OpenGLVideoRenderer::Impl::clear() {
    clear_requested_.store(true);
    frame_cv_.notify_one();
}

void OpenGLVideoRenderer::Impl::renderLoop() {
    PendingVideoFrame last_frame;
    bool has_last_frame = false;

    const bool init_ok = createGlContext();
    render_init_success_.store(init_ok);
    render_initialized_.store(true);
    if (!init_ok) {
        destroyGlResources();
        return;
    }

    while (render_running_.load()) {
        PendingVideoFrame incoming_frame;
        bool have_new_frame = false;
        bool clear_now = clear_requested_.exchange(false);
        bool redraw_now = redraw_requested_.exchange(false);

        {
            std::unique_lock<std::mutex> lock(frame_mutex_);
            if (!pending_frame_ready_ && !clear_now && !redraw_now) {
                frame_cv_.wait_for(lock, std::chrono::milliseconds(8), [this] {
                    return !render_running_.load() || pending_frame_ready_ || clear_requested_.load() ||
                           redraw_requested_.load();
                });
            }
            if (pending_frame_ready_) {
                incoming_frame = std::move(pending_frame_);
                pending_frame_.reset();
                pending_frame_ready_ = false;
                have_new_frame = incoming_frame.valid;
            }
        }

        clear_now = clear_now || clear_requested_.exchange(false);
        redraw_now = redraw_now || redraw_requested_.exchange(false);
        if (!render_running_.load()) {
            break;
        }

        if (minimized_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
            continue;
        }

        if (clear_now) {
            last_frame.reset();
            has_last_frame = false;
            renderCurrentFrame(nullptr);
            continue;
        }

        const PendingVideoFrame* frame_to_render = nullptr;
        if (have_new_frame) {
            frame_to_render = &incoming_frame;
        } else if (redraw_now && has_last_frame) {
            frame_to_render = &last_frame;
        }

        if (frame_to_render) {
            const uint64_t rendered_submission_id = frame_to_render->submission_id;
            renderCurrentFrame(frame_to_render);
            if (rendered_submission_id != 0) {
                {
                    std::lock_guard<std::mutex> lock(frame_mutex_);
                    last_presented_frame_id_ = std::max(last_presented_frame_id_, rendered_submission_id);
                }
                frame_cv_.notify_all();
            }
            if (have_new_frame) {
                last_frame = std::move(incoming_frame);
                has_last_frame = last_frame.valid;
            }
        } else if (redraw_now) {
            renderCurrentFrame(nullptr);
        }
    }

    destroyGlResources();
}

void OpenGLVideoRenderer::Impl::requestRedraw() {
    redraw_requested_.store(true);
    frame_cv_.notify_one();
}

void OpenGLVideoRenderer::Impl::requestRedrawIfPaused() {
    if (overlay_paused_.load()) {
        requestRedraw();
    }
}

void OpenGLVideoRenderer::Impl::showOsdFor(uint64_t duration_ms) {
    const uint64_t deadline = monotonicMsNow() + duration_ms;
    uint64_t current = osd_visible_until_ms_.load();
    while (deadline > current && !osd_visible_until_ms_.compare_exchange_weak(current, deadline)) {
    }
}

bool OpenGLVideoRenderer::Impl::createGlContext() {
    if (!window_) {
        LOG_ERROR("OpenGL renderer missing SDL window before context creation");
        return false;
    }
    gl_context_ = SDL_GL_CreateContext(window_);
    if (!gl_context_) {
        LOG_ERROR("SDL_GL_CreateContext failed: " << SDL_GetError());
        return false;
    }
    if (SDL_GL_MakeCurrent(window_, gl_context_) != 0) {
        LOG_ERROR("SDL_GL_MakeCurrent failed: " << SDL_GetError());
        destroyGlResources();
        return false;
    }
    if (!loadGlFunctions()) {
        destroyGlResources();
        return false;
    }
    present_mode_requested_ = readOpenGLPresentMode();
    const char* requested_present_mode = openGLPresentModeName(present_mode_requested_);
    if (present_mode_requested_ == OpenGLPresentMode::Immediate) {
        if (SDL_GL_SetSwapInterval(0) != 0) {
            LOG_WARNING("OpenGL renderer could not force immediate presents, falling back to paced: " << SDL_GetError());
            if (SDL_GL_SetSwapInterval(1) != 0) {
                LOG_WARNING("OpenGL renderer could not enable swap interval=1 after immediate fallback: " << SDL_GetError());
            }
        }
    } else if (SDL_GL_SetSwapInterval(1) != 0) {
        LOG_WARNING("OpenGL renderer could not enable swap interval=1, falling back to immediate presents: " << SDL_GetError());
        if (SDL_GL_SetSwapInterval(0) != 0) {
            LOG_WARNING("OpenGL renderer could not disable swap interval after fallback: " << SDL_GetError());
        }
    }
    present_mode_active_ = describeOpenGLSwapInterval(SDL_GL_GetSwapInterval());
    LOG_INFO("[diag:opengl-present] requested=" << requested_present_mode
             << " active=" << present_mode_active_);

    const GLubyte* vendor = glGetString(GL_VENDOR);
    const GLubyte* renderer = glGetString(GL_RENDERER);
    const GLubyte* version = glGetString(GL_VERSION);
    gl_vendor_ = vendor ? reinterpret_cast<const char*>(vendor) : "unknown";
    gl_renderer_ = renderer ? reinterpret_cast<const char*>(renderer) : "unknown";
    gl_version_ = version ? reinterpret_cast<const char*>(version) : "unknown";
    LOG_INFO("OpenGL context: vendor=" << gl_vendor_
             << " renderer=" << gl_renderer_
             << " version=" << gl_version_);

    const GLuint vertex_shader = compileShader(GL_VERTEX_SHADER, kVertexShaderSource, "opengl-video-vertex");
    const GLuint yuv420_fragment_shader = compileShader(GL_FRAGMENT_SHADER, kYuv420FragmentShaderSource, "opengl-yuv420-fragment");
    const GLuint nv12_fragment_shader = compileShader(GL_FRAGMENT_SHADER, kNv12FragmentShaderSource, "opengl-nv12-fragment");
    const GLuint rgb_fragment_shader = compileShader(GL_FRAGMENT_SHADER, kRgbFragmentShaderSource, "opengl-rgb-fragment");
    if (vertex_shader == 0 || yuv420_fragment_shader == 0 || nv12_fragment_shader == 0 || rgb_fragment_shader == 0) {
        if (vertex_shader != 0) g_gl.DeleteShader(vertex_shader);
        if (yuv420_fragment_shader != 0) g_gl.DeleteShader(yuv420_fragment_shader);
        if (nv12_fragment_shader != 0) g_gl.DeleteShader(nv12_fragment_shader);
        if (rgb_fragment_shader != 0) g_gl.DeleteShader(rgb_fragment_shader);
        destroyGlResources();
        return false;
    }

    yuv420_program_ = linkProgram(vertex_shader, yuv420_fragment_shader, "opengl-yuv420-program");
    nv12_program_ = linkProgram(vertex_shader, nv12_fragment_shader, "opengl-nv12-program");
    rgb_program_ = linkProgram(vertex_shader, rgb_fragment_shader, "opengl-rgb-program");
    g_gl.DeleteShader(vertex_shader);
    g_gl.DeleteShader(yuv420_fragment_shader);
    g_gl.DeleteShader(nv12_fragment_shader);
    g_gl.DeleteShader(rgb_fragment_shader);
    if (yuv420_program_ == 0 || nv12_program_ == 0 || rgb_program_ == 0) {
        destroyGlResources();
        return false;
    }

    yuv420_tex_y_location_ = g_gl.GetUniformLocation(yuv420_program_, "texY");
    yuv420_tex_u_location_ = g_gl.GetUniformLocation(yuv420_program_, "texU");
    yuv420_tex_v_location_ = g_gl.GetUniformLocation(yuv420_program_, "texV");
    yuv420_coeff_r_location_ = g_gl.GetUniformLocation(yuv420_program_, "coeffR");
    yuv420_coeff_g_location_ = g_gl.GetUniformLocation(yuv420_program_, "coeffG");
    yuv420_coeff_b_location_ = g_gl.GetUniformLocation(yuv420_program_, "coeffB");
    yuv420_color_config0_location_ = g_gl.GetUniformLocation(yuv420_program_, "colorConfig0");
    yuv420_lut_location_ = g_gl.GetUniformLocation(yuv420_program_, "texLut3D");
    nv12_tex_y_location_ = g_gl.GetUniformLocation(nv12_program_, "texY");
    nv12_tex_uv_location_ = g_gl.GetUniformLocation(nv12_program_, "texUV");
    nv12_coeff_r_location_ = g_gl.GetUniformLocation(nv12_program_, "coeffR");
    nv12_coeff_g_location_ = g_gl.GetUniformLocation(nv12_program_, "coeffG");
    nv12_coeff_b_location_ = g_gl.GetUniformLocation(nv12_program_, "coeffB");
    nv12_color_config0_location_ = g_gl.GetUniformLocation(nv12_program_, "colorConfig0");
    nv12_lut_location_ = g_gl.GetUniformLocation(nv12_program_, "texLut3D");
    rgb_tex_location_ = g_gl.GetUniformLocation(rgb_program_, "texRgb");
    rgb_color_config0_location_ = g_gl.GetUniformLocation(rgb_program_, "colorConfig0");
    rgb_lut_location_ = g_gl.GetUniformLocation(rgb_program_, "texLut3D");

    g_gl.UseProgram(yuv420_program_);
    g_gl.Uniform1i(yuv420_tex_y_location_, 0);
    g_gl.Uniform1i(yuv420_tex_u_location_, 1);
    g_gl.Uniform1i(yuv420_tex_v_location_, 2);
    g_gl.Uniform1i(yuv420_lut_location_, 3);
    g_gl.UseProgram(nv12_program_);
    g_gl.Uniform1i(nv12_tex_y_location_, 0);
    g_gl.Uniform1i(nv12_tex_uv_location_, 1);
    g_gl.Uniform1i(nv12_lut_location_, 3);
    g_gl.UseProgram(rgb_program_);
    g_gl.Uniform1i(rgb_tex_location_, 0);
    g_gl.Uniform1i(rgb_lut_location_, 3);
    g_gl.UseProgram(0);

    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    refreshOutputColorBinding(true);
    LOG_INFO("[diag:opengl-output] hdr_mode=" << openGLHdrBridgeModeName(hdr_bridge_mode_)
             << " lut_configured=" << boolName(output_lut_configured_.load())
             << " lut_size=" << output_lut_size_.load()
             << " lut_source=" << output_lut_source_
             << " lut_path=" << (output_lut_path_.empty() ? std::string("none") : output_lut_path_)
             << " display=" << output_display_name_
             << " icc_source=" << output_icc_profile_source_);

#if defined(_WIN32)
    if (!initializeNativeInterop()) {
        LOG_INFO("OpenGL native D3D11 interop is not enabled for this session; software/direct upload remains active");
    }
#endif
    return true;
}

void OpenGLVideoRenderer::Impl::destroyGlResources() {
    auto reset_state_only = [this] {
        yuv420_program_ = 0;
        nv12_program_ = 0;
        rgb_program_ = 0;
        yuv420_tex_y_location_ = yuv420_tex_u_location_ = yuv420_tex_v_location_ = -1;
        yuv420_coeff_r_location_ = yuv420_coeff_g_location_ = yuv420_coeff_b_location_ = -1;
        yuv420_color_config0_location_ = -1;
        yuv420_lut_location_ = -1;
        nv12_tex_y_location_ = nv12_tex_uv_location_ = -1;
        nv12_coeff_r_location_ = nv12_coeff_g_location_ = nv12_coeff_b_location_ = -1;
        nv12_color_config0_location_ = -1;
        nv12_lut_location_ = -1;
        rgb_tex_location_ = -1;
        rgb_color_config0_location_ = -1;
        rgb_lut_location_ = -1;
        tex_y_ = tex_u_ = tex_v_ = tex_uv_ = 0;
        output_lut_texture_ = 0;
        texture_width_ = texture_height_ = 0;
        texture_format_ = AV_PIX_FMT_NONE;
        subtitle_texture_ = 0;
        subtitle_texture_width_ = subtitle_texture_height_ = 0;
        subtitle_texture_valid_ = false;
        rendered_subtitle_clock_seconds_ = -1.0;
        last_color_pipeline_signature_.clear();
        gl_vendor_.clear();
        gl_renderer_.clear();
        gl_version_.clear();
        present_mode_requested_ = OpenGLPresentMode::Auto;
        present_mode_active_ = "unknown";
    };

    if (!gl_context_) {
        reset_state_only();
        return;
    }
    if (window_) SDL_GL_MakeCurrent(window_, gl_context_);
    if (g_gl.UseProgram) g_gl.UseProgram(0);
#if defined(_WIN32)
    destroyNativeInterop();
    resetSubtitleTextResources();
#endif
    resetOutputLutTexture();
    if (subtitle_texture_ != 0) glDeleteTextures(1, &subtitle_texture_);
    if (tex_y_ != 0) glDeleteTextures(1, &tex_y_);
    if (tex_u_ != 0) glDeleteTextures(1, &tex_u_);
    if (tex_v_ != 0) glDeleteTextures(1, &tex_v_);
    if (tex_uv_ != 0) glDeleteTextures(1, &tex_uv_);
    if (yuv420_program_ != 0 && g_gl.DeleteProgram) g_gl.DeleteProgram(yuv420_program_);
    if (nv12_program_ != 0 && g_gl.DeleteProgram) g_gl.DeleteProgram(nv12_program_);
    if (rgb_program_ != 0 && g_gl.DeleteProgram) g_gl.DeleteProgram(rgb_program_);
    SDL_GL_DeleteContext(gl_context_);
    gl_context_ = nullptr;
    reset_state_only();
}

bool OpenGLVideoRenderer::Impl::ensureGlTextures(const PendingVideoFrame& frame) {
    if (frame.width <= 0 || frame.height <= 0) return false;
    if (texture_width_ == frame.width && texture_height_ == frame.height && texture_format_ == frame.format) return true;

    if (tex_y_ != 0) glDeleteTextures(1, &tex_y_);
    if (tex_u_ != 0) glDeleteTextures(1, &tex_u_);
    if (tex_v_ != 0) glDeleteTextures(1, &tex_v_);
    if (tex_uv_ != 0) glDeleteTextures(1, &tex_uv_);
    tex_y_ = tex_u_ = tex_v_ = tex_uv_ = 0;

    const bool high_bit_depth = isHighBitDepthSemiPlanarFormat(frame.format);
    const GLenum y_internal_format = high_bit_depth ? GL_LUMINANCE16 : GL_LUMINANCE;
    const GLenum uv_internal_format = high_bit_depth ? GL_LUMINANCE16_ALPHA16 : GL_LUMINANCE_ALPHA;
    const GLenum upload_type = high_bit_depth ? GL_UNSIGNED_SHORT : GL_UNSIGNED_BYTE;

    const auto create_texture = [upload_type](GLuint& texture_id,
                                              GLenum internal_format,
                                              GLenum upload_format,
                                              int width,
                                              int height) -> bool {
        glGenTextures(1, &texture_id);
        if (texture_id == 0) return false;
        glBindTexture(GL_TEXTURE_2D, texture_id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internal_format), width, height, 0, upload_format, upload_type, nullptr);
        return glGetError() == GL_NO_ERROR;
    };

    if (!create_texture(tex_y_, y_internal_format, GL_LUMINANCE, frame.width, frame.height)) {
        LOG_ERROR("OpenGL texture allocation failed for Y plane");
        return false;
    }
    const int chroma_width = chromaExtent(frame.width);
    const int chroma_height = chromaExtent(frame.height);
    bool ok = false;
    if (frame.format == AV_PIX_FMT_YUV420P) {
        ok = create_texture(tex_u_, GL_LUMINANCE, GL_LUMINANCE, chroma_width, chroma_height) &&
             create_texture(tex_v_, GL_LUMINANCE, GL_LUMINANCE, chroma_width, chroma_height);
    } else if (isSoftwareTwoPlaneFormat(frame.format)) {
        ok = create_texture(tex_uv_, uv_internal_format, GL_LUMINANCE_ALPHA, chroma_width, chroma_height);
    }
    if (!ok) {
        LOG_ERROR("OpenGL texture allocation failed for chroma planes");
        return false;
    }
    texture_width_ = frame.width;
    texture_height_ = frame.height;
    texture_format_ = frame.format;
    return true;
}

bool OpenGLVideoRenderer::Impl::uploadFrameTextures(const PendingVideoFrame& frame) {
    if (!ensureGlTextures(frame)) return false;
    const bool high_bit_depth = isHighBitDepthSemiPlanarFormat(frame.format);
    const GLenum upload_type = high_bit_depth ? GL_UNSIGNED_SHORT : GL_UNSIGNED_BYTE;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    g_gl.ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_y_);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, frame.width, frame.height, GL_LUMINANCE, upload_type, frame.y_plane.data());
    if (glGetError() != GL_NO_ERROR) return false;

    const int chroma_width = chromaExtent(frame.width);
    const int chroma_height = chromaExtent(frame.height);
    if (frame.format == AV_PIX_FMT_YUV420P) {
        g_gl.ActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, tex_u_);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, chroma_width, chroma_height, GL_LUMINANCE, GL_UNSIGNED_BYTE, frame.u_plane.data());
        if (glGetError() != GL_NO_ERROR) return false;
        g_gl.ActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, tex_v_);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, chroma_width, chroma_height, GL_LUMINANCE, GL_UNSIGNED_BYTE, frame.v_plane.data());
        if (glGetError() != GL_NO_ERROR) return false;
    } else if (isSoftwareTwoPlaneFormat(frame.format)) {
        g_gl.ActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, tex_uv_);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, chroma_width, chroma_height, GL_LUMINANCE_ALPHA, upload_type, frame.u_plane.data());
        if (glGetError() != GL_NO_ERROR) return false;
    } else {
        return false;
    }
    return true;
}

void OpenGLVideoRenderer::Impl::resetOutputLutTexture() {
    if (output_lut_texture_ != 0) {
        glDeleteTextures(1, &output_lut_texture_);
        output_lut_texture_ = 0;
    }
    output_lut_configured_.store(false);
    output_lut_size_.store(0);
    output_lut_active_.store(false);
}

bool OpenGLVideoRenderer::Impl::initializeOutputLutTexture(const std::string& lut_source,
                                                           const std::string& lut_path,
                                                           std::string& profile_description,
                                                           std::string& lut_error) {
    resetOutputLutTexture();
    output_lut_configured_.store(false);
    output_lut_active_.store(false);
    output_lut_size_.store(0);
    profile_description = "unknown";
    lut_error.clear();
    if (lut_source == "none" || lut_path.empty()) {
        return true;
    }

    OutputLut3DData lut_data;
    if (lut_source == "cube") {
        if (!loadCubeLut3D(lut_path, lut_data, lut_error)) {
            return false;
        }
    } else {
        IccProfileSummary summary;
        if (!generateIccProfileLut(lut_path, 17, lut_data, summary, lut_error)) {
            return false;
        }
        profile_description = summary.description;
    }

    if (!g_gl.TexImage3D) {
        lut_error = "glTexImage3D unavailable";
        return false;
    }

    glGenTextures(1, &output_lut_texture_);
    if (output_lut_texture_ == 0) {
        lut_error = "glGenTextures failed";
        return false;
    }

    g_gl.ActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_3D, output_lut_texture_);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    g_gl.TexImage3D(GL_TEXTURE_3D,
                    0,
                    GL_RGB,
                    lut_data.size,
                    lut_data.size,
                    lut_data.size,
                    0,
                    GL_RGB,
                    GL_UNSIGNED_BYTE,
                    lut_data.rgb8.data());
    const GLenum lut_upload_error = glGetError();
    glBindTexture(GL_TEXTURE_3D, 0);
    g_gl.ActiveTexture(GL_TEXTURE0);

    if (lut_upload_error != GL_NO_ERROR) {
        lut_error = "glTexImage3D upload failed";
        resetOutputLutTexture();
        return false;
    }

    output_lut_configured_.store(true);
    output_lut_size_.store(lut_data.size);
    return true;
}

void OpenGLVideoRenderer::Impl::markOutputColorBindingDirty() {
    output_color_binding_dirty_.store(true);
}

void OpenGLVideoRenderer::Impl::refreshOutputColorBinding(bool force_reload) {
    if (force_reload) {
        output_color_binding_dirty_.store(false);
    } else if (!output_color_binding_dirty_.exchange(false)) {
        return;
    }

    const OutputDisplayBindingState binding = resolveOutputDisplayBinding(window_);

    const std::string selected_lut_source =
        !configured_cube_lut_path_.empty() ? std::string("cube")
        : !configured_manual_icc_profile_path_.empty() ? std::string("icc-manual")
        : (output_auto_icc_enabled_ && binding.icc_profile_available && !binding.icc_profile_path.empty())
              ? std::string("icc-display")
              : std::string("none");

    const std::string selected_lut_path =
        selected_lut_source == "cube" ? configured_cube_lut_path_
        : selected_lut_source == "icc-manual" ? configured_manual_icc_profile_path_
        : selected_lut_source == "icc-display" ? binding.icc_profile_path
        : std::string{};

    const bool selected_icc_available =
        selected_lut_source == "icc-manual" ||
        selected_lut_source == "icc-display";
    const std::string selected_icc_source =
        selected_lut_source == "icc-manual" ? std::string("manual")
        : selected_lut_source == "icc-display" ? std::string("display-auto")
        : std::string("none");

    std::string current_lut_path;
    std::string current_lut_source;
    std::string current_display_name;
    std::string current_display_device_name;
    std::string current_icc_profile_source;
    std::string current_binding_error;
    {
        std::lock_guard<std::mutex> lock(output_color_mutex_);
        current_lut_path = output_lut_path_;
        current_lut_source = output_lut_source_;
        current_display_name = output_display_name_;
        current_display_device_name = output_display_device_name_;
        current_icc_profile_source = output_icc_profile_source_;
        current_binding_error = output_binding_error_;
    }

    const bool changed = force_reload ||
                         selected_lut_path != current_lut_path ||
                         selected_lut_source != current_lut_source ||
                         binding.sdl_display_index != output_display_index_.load() ||
                         binding.sdl_display_name != current_display_name ||
                         binding.output_device_name != current_display_device_name ||
                         selected_icc_source != current_icc_profile_source ||
                         binding.binding_error != current_binding_error;

    if (!changed) {
        return;
    }

    std::string profile_description = "unknown";
    std::string lut_error;
    const bool lut_ready = initializeOutputLutTexture(selected_lut_source, selected_lut_path, profile_description, lut_error);

    {
        std::lock_guard<std::mutex> lock(output_color_mutex_);
        output_lut_path_ = selected_lut_path;
        output_lut_error_ = lut_error;
        output_lut_source_ = selected_lut_source;
        output_display_name_ = binding.sdl_display_name;
        output_display_device_name_ = binding.output_device_name.empty() ? std::string("unknown") : binding.output_device_name;
        output_icc_profile_source_ = selected_icc_source;
        output_icc_profile_path_ = selected_icc_available ? selected_lut_path : std::string{};
        output_icc_profile_description_ = selected_icc_available ? profile_description : std::string("unknown");
        output_binding_error_ = binding.binding_error;
    }
    output_display_index_.store(binding.sdl_display_index);
    output_icc_profile_available_.store(selected_icc_available);
    output_lut_reload_count_.fetch_add(1);

    if (!lut_ready) {
        LOG_WARNING("OpenGL output LUT refresh failed: source=" << selected_lut_source
                    << " path=" << (selected_lut_path.empty() ? std::string("none") : selected_lut_path)
                    << " error=" << lut_error);
    }
}

OpenGLVideoRenderer::Impl::OutputColorState OpenGLVideoRenderer::Impl::evaluateOutputColorState(const PendingVideoFrame& frame) {
    OutputColorState state;
    const bool frame_hdr = isHdrTransfer(frame.color_transfer);
    state.hdr_bridge_requested = frame_hdr && hdr_bridge_mode_ != OpenGLHdrBridgeMode::Off;

    if (!frame_hdr) {
        state.hdr_bridge_decision = OpenGLHdrBridgeDecision::FrameSdr;
    } else if (hdr_bridge_mode_ == OpenGLHdrBridgeMode::Off) {
        state.hdr_bridge_decision = OpenGLHdrBridgeDecision::DisabledByMode;
    } else {
#if defined(_WIN32)
        if (hdr_bridge_mode_ == OpenGLHdrBridgeMode::Force) {
            state.hdr_bridge_active = true;
            state.hdr_bridge_decision = OpenGLHdrBridgeDecision::ForceEnabled;
        } else if (!native_diagnostics_.hdr_output.probe_succeeded ||
                   !native_diagnostics_.hdr_output.output_found ||
                   !native_diagnostics_.hdr_output.has_output6) {
            state.hdr_bridge_decision = OpenGLHdrBridgeDecision::ProbeUnavailable;
        } else if (!(native_diagnostics_.hdr_output.hdr_active || native_diagnostics_.hdr_output.advanced_color_active)) {
            state.hdr_bridge_decision = OpenGLHdrBridgeDecision::DisplayHdrInactive;
        } else {
            state.hdr_bridge_active = true;
            state.hdr_bridge_decision = OpenGLHdrBridgeDecision::AutoEnabled;
        }
#else
        state.hdr_bridge_decision = OpenGLHdrBridgeDecision::UnsupportedPlatform;
#endif
    }

    state.lut_active = output_lut_configured_.load() && output_lut_texture_ != 0 && !state.hdr_bridge_active;

    hdr_bridge_requested_.store(state.hdr_bridge_requested);
    hdr_bridge_active_.store(state.hdr_bridge_active);
    hdr_bridge_decision_.store(static_cast<int>(state.hdr_bridge_decision));
    output_lut_active_.store(state.lut_active);
    return state;
}

void OpenGLVideoRenderer::Impl::drawAspectQuad(int drawable_width, int drawable_height, int frame_width, int frame_height) {
    float x_scale = 1.0f;
    float y_scale = 1.0f;
    const double frame_aspect = static_cast<double>(std::max(1, frame_width)) / static_cast<double>(std::max(1, frame_height));
    const double window_aspect = static_cast<double>(std::max(1, drawable_width)) / static_cast<double>(std::max(1, drawable_height));
    if (window_aspect > frame_aspect) x_scale = static_cast<float>(frame_aspect / window_aspect);
    else y_scale = static_cast<float>(window_aspect / frame_aspect);

    glBegin(GL_TRIANGLE_STRIP);
    glTexCoord2f(0.0f, 1.0f); glVertex2f(-x_scale, -y_scale);
    glTexCoord2f(0.0f, 0.0f); glVertex2f(-x_scale, y_scale);
    glTexCoord2f(1.0f, 1.0f); glVertex2f(x_scale, -y_scale);
    glTexCoord2f(1.0f, 0.0f); glVertex2f(x_scale, y_scale);
    glEnd();
}

void OpenGLVideoRenderer::Impl::renderSoftwareFrame(const PendingVideoFrame& frame, int drawable_width, int drawable_height) {
    if (!uploadFrameTextures(frame)) return;
    const OutputColorState output_state = evaluateOutputColorState(frame);
    logColorPipelineIfChanged(frame, false);
    const ColorPipelineConfig pipeline = buildColorPipelineConfig(frame.color_range,
                                                                  frame.color_space,
                                                                  frame.color_transfer,
                                                                  frame.color_primaries,
                                                                  colorSamplePrecisionForFormat(frame.format));
    const GLuint program = isSoftwareTwoPlaneFormat(frame.format) ? nv12_program_ : yuv420_program_;
    g_gl.UseProgram(program);
    if (isSoftwareTwoPlaneFormat(frame.format)) {
        g_gl.Uniform4f(nv12_coeff_r_location_, pipeline.coeffs.r[0], pipeline.coeffs.r[1], pipeline.coeffs.r[2], pipeline.coeffs.r[3]);
        g_gl.Uniform4f(nv12_coeff_g_location_, pipeline.coeffs.g[0], pipeline.coeffs.g[1], pipeline.coeffs.g[2], pipeline.coeffs.g[3]);
        g_gl.Uniform4f(nv12_coeff_b_location_, pipeline.coeffs.b[0], pipeline.coeffs.b[1], pipeline.coeffs.b[2], pipeline.coeffs.b[3]);
        g_gl.Uniform4f(nv12_color_config0_location_,
                       pipeline.transfer_mode,
                       pipeline.gamut_mode,
                       output_state.hdr_bridge_active ? 1.0f : 0.0f,
                       output_state.lut_active ? 1.0f : 0.0f);
    } else {
        g_gl.Uniform4f(yuv420_coeff_r_location_, pipeline.coeffs.r[0], pipeline.coeffs.r[1], pipeline.coeffs.r[2], pipeline.coeffs.r[3]);
        g_gl.Uniform4f(yuv420_coeff_g_location_, pipeline.coeffs.g[0], pipeline.coeffs.g[1], pipeline.coeffs.g[2], pipeline.coeffs.g[3]);
        g_gl.Uniform4f(yuv420_coeff_b_location_, pipeline.coeffs.b[0], pipeline.coeffs.b[1], pipeline.coeffs.b[2], pipeline.coeffs.b[3]);
        g_gl.Uniform4f(yuv420_color_config0_location_,
                       pipeline.transfer_mode,
                       pipeline.gamut_mode,
                       output_state.hdr_bridge_active ? 1.0f : 0.0f,
                       output_state.lut_active ? 1.0f : 0.0f);
    }
    g_gl.ActiveTexture(GL_TEXTURE3);
    if (output_state.lut_active && output_lut_texture_ != 0) {
        glBindTexture(GL_TEXTURE_3D, output_lut_texture_);
    } else {
        glBindTexture(GL_TEXTURE_3D, 0);
    }
    drawAspectQuad(drawable_width, drawable_height, frame.width, frame.height);
    g_gl.ActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_3D, 0);
    g_gl.ActiveTexture(GL_TEXTURE0);
    g_gl.UseProgram(0);
}

void OpenGLVideoRenderer::Impl::logColorPipelineIfChanged(const PendingVideoFrame& frame, bool native_path) {
    const ColorPipelineConfig pipeline = buildColorPipelineConfig(frame.color_range,
                                                                  frame.color_space,
                                                                  frame.color_transfer,
                                                                  frame.color_primaries,
                                                                  colorSamplePrecisionForFormat(frame.format));
    const char* format_name = av_get_pix_fmt_name(frame.format);
    std::ostringstream signature;
    signature << (native_path ? "native" : "software")
              << '|' << (format_name ? format_name : "unknown")
              << '|' << colorMatrixName(pipeline.matrix_kind)
              << '|' << colorRangeName(frame.color_range)
              << '|' << colorSpaceName(frame.color_space)
              << '|' << transferName(frame.color_transfer)
              << '|' << primariesName(frame.color_primaries)
              << '|' << (pipeline.hdr_tone_mapping ? '1' : '0')
              << '|' << (pipeline.gamut_mapping ? '1' : '0');
    const std::string value = signature.str();
    if (value == last_color_pipeline_signature_) {
        return;
    }
    last_color_pipeline_signature_ = value;

    std::ostringstream log_line;
    log_line << "[diag:opengl-color] path=" << (native_path ? "native" : "software")
             << " format=" << (format_name ? format_name : "unknown")
             << " matrix=" << colorMatrixName(pipeline.matrix_kind)
             << " range=" << colorRangeName(frame.color_range)
             << " colorspace=" << colorSpaceName(frame.color_space)
             << " transfer=" << transferName(frame.color_transfer)
             << " primaries=" << primariesName(frame.color_primaries)
             << " hdr=" << boolName(isHdrTransfer(frame.color_transfer))
             << " tone_map=" << (pipeline.hdr_tone_mapping ? "reinhard-sdr" : "off")
             << " gamut_map=" << (pipeline.gamut_mapping ? "bt2020-to-bt709" : "off");
    LOG_INFO(log_line.str());
}

void OpenGLVideoRenderer::Impl::renderNativeFrame(const PendingVideoFrame& frame, int drawable_width, int drawable_height) {
#if defined(_WIN32)
    const OutputColorState output_state = evaluateOutputColorState(frame);
    logColorPipelineIfChanged(frame, true);
    if (!updateNativeGlTexture(frame.native_frame, output_state.hdr_bridge_active) || native_gl_texture_ == 0) return;
    native_interop_frames_.fetch_add(1);
    g_gl.UseProgram(rgb_program_);
    g_gl.Uniform4f(rgb_color_config0_location_,
                   0.0f,
                   0.0f,
                   output_state.hdr_bridge_active ? 1.0f : 0.0f,
                   output_state.lut_active ? 1.0f : 0.0f);
    glEnable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    g_gl.ActiveTexture(GL_TEXTURE3);
    if (output_state.lut_active && output_lut_texture_ != 0) {
        glBindTexture(GL_TEXTURE_3D, output_lut_texture_);
    } else {
        glBindTexture(GL_TEXTURE_3D, 0);
    }
    g_gl.ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, native_gl_texture_);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    drawAspectQuad(drawable_width, drawable_height, frame.width, frame.height);
    glBindTexture(GL_TEXTURE_2D, 0);
    g_gl.ActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_3D, 0);
    g_gl.ActiveTexture(GL_TEXTURE0);
    glDisable(GL_TEXTURE_2D);
    g_gl.UseProgram(0);
#else
    (void)frame; (void)drawable_width; (void)drawable_height;
#endif
}

void OpenGLVideoRenderer::Impl::renderCurrentFrame(const PendingVideoFrame* frame) {
    if (!window_ || !gl_context_) return;
    SDL_GL_MakeCurrent(window_, gl_context_);
    refreshOutputColorBinding(false);

    int drawable_width = 0;
    int drawable_height = 0;
    SDL_GL_GetDrawableSize(window_, &drawable_width, &drawable_height);
    drawable_width = std::max(1, drawable_width);
    drawable_height = std::max(1, drawable_height);
    glViewport(0, 0, drawable_width, drawable_height);
    glClear(GL_COLOR_BUFFER_BIT);

    if (frame && frame->valid) {
        if (frame->isNative()) renderNativeFrame(*frame, drawable_width, drawable_height);
        else renderSoftwareFrame(*frame, drawable_width, drawable_height);
    }
    drawSubtitleOverlay(frame, drawable_width, drawable_height);
    drawOsdOverlay(frame, drawable_width, drawable_height);
    SDL_GL_SwapWindow(window_);
}

OpenGLDiagnosticsSnapshot OpenGLVideoRenderer::probeSystemDiagnostics() {
#if defined(_WIN32)
    return probeOpenGLDiagnosticsWithTemporaryContext(readOpenGLNativeInteropOverride());
#else
    return {};
#endif
}

OpenGLVideoRenderer::OpenGLVideoRenderer() : impl_(std::make_unique<Impl>()) {}
OpenGLVideoRenderer::~OpenGLVideoRenderer() = default;

bool OpenGLVideoRenderer::init(const VideoRendererConfig& config) { return impl_->init(config); }
void OpenGLVideoRenderer::close() { impl_->close(); }
void OpenGLVideoRenderer::renderFrame(const core::VideoFrame& frame) { impl_->renderFrame(frame); }
void OpenGLVideoRenderer::present() { impl_->present(); }
void OpenGLVideoRenderer::clear() { impl_->clear(); }
void OpenGLVideoRenderer::handleEvents() { impl_->handleEvents(); }
bool OpenGLVideoRenderer::shouldQuit() const { return impl_->shouldQuit(); }
bool OpenGLVideoRenderer::consumeTogglePauseRequest() { return impl_->consumeTogglePauseRequest(); }
bool OpenGLVideoRenderer::consumeSeekRequest(double& normalized_position) { return impl_->consumeSeekRequest(normalized_position); }
bool OpenGLVideoRenderer::consumeSeekDeltaRequest(double& delta_seconds) { return impl_->consumeSeekDeltaRequest(delta_seconds); }
bool OpenGLVideoRenderer::consumeVolumeChangeRequest(float& volume) { return impl_->consumeVolumeChangeRequest(volume); }
bool OpenGLVideoRenderer::consumeSpeedChangeRequest(double& speed_delta) { return impl_->consumeSpeedChangeRequest(speed_delta); }
bool OpenGLVideoRenderer::consumeResetSpeedRequest() { return impl_->consumeResetSpeedRequest(); }
bool OpenGLVideoRenderer::consumeToggleSubtitleRequest() { return impl_->consumeToggleSubtitleRequest(); }
bool OpenGLVideoRenderer::consumeSetABRepeatStartRequest() { return impl_->consumeSetABRepeatStartRequest(); }
bool OpenGLVideoRenderer::consumeSetABRepeatEndRequest() { return impl_->consumeSetABRepeatEndRequest(); }
bool OpenGLVideoRenderer::consumeClearABRepeatRequest() { return impl_->consumeClearABRepeatRequest(); }
bool OpenGLVideoRenderer::consumeScreenshotRequest() { return impl_->consumeScreenshotRequest(); }
bool OpenGLVideoRenderer::consumeStepFrameBackwardRequest() { return impl_->consumeStepFrameBackwardRequest(); }
bool OpenGLVideoRenderer::consumeStepFrameForwardRequest() { return impl_->consumeStepFrameForwardRequest(); }
bool OpenGLVideoRenderer::consumePreviousSubtitleTrackRequest() { return impl_->consumePreviousSubtitleTrackRequest(); }
bool OpenGLVideoRenderer::consumeNextSubtitleTrackRequest() { return impl_->consumeNextSubtitleTrackRequest(); }
bool OpenGLVideoRenderer::consumeSubtitleDelayChangeRequest(double& delta_seconds) { return impl_->consumeSubtitleDelayChangeRequest(delta_seconds); }
bool OpenGLVideoRenderer::consumeAudioDelayChangeRequest(double& delta_seconds) { return impl_->consumeAudioDelayChangeRequest(delta_seconds); }
bool OpenGLVideoRenderer::consumeNextChapterRequest() { return impl_->consumeNextChapterRequest(); }
bool OpenGLVideoRenderer::consumePreviousChapterRequest() { return impl_->consumePreviousChapterRequest(); }
bool OpenGLVideoRenderer::consumeNextItemRequest() { return impl_->consumeNextItemRequest(); }
bool OpenGLVideoRenderer::consumePreviousItemRequest() { return impl_->consumePreviousItemRequest(); }
bool OpenGLVideoRenderer::consumeOpenFileRequest(std::string& path) { return impl_->consumeOpenFileRequest(path); }
void OpenGLVideoRenderer::setOverlayState(double position, double duration, float volume, bool paused) { impl_->setOverlayState(position, duration, volume, paused); }
void OpenGLVideoRenderer::setSubtitleClock(double subtitle_time_seconds) { impl_->setSubtitleClock(subtitle_time_seconds); }
void OpenGLVideoRenderer::setSubtitleText(const std::string& text) { impl_->setSubtitleText(text); }
void OpenGLVideoRenderer::setSubtitleItems(const std::vector<subtitle::SubtitleItem>& items) { impl_->setSubtitleItems(items); }
void OpenGLVideoRenderer::setSubtitleTrackState(int current_ordinal, int track_count) { impl_->setSubtitleTrackState(current_ordinal, track_count); }
void OpenGLVideoRenderer::setSubtitleTrackCatalog(const std::vector<std::string>& track_labels, int current_ordinal) {
    impl_->setSubtitleTrackCatalog(track_labels, current_ordinal);
}
void OpenGLVideoRenderer::setHotkeyManager(const input::HotkeyManager& hotkey_manager) { impl_->setHotkeyManager(hotkey_manager); }
RendererDiagnostics OpenGLVideoRenderer::getDiagnostics() const { return impl_->getDiagnostics(); }
void OpenGLVideoRenderer::resetDiagnostics() { impl_->resetDiagnostics(); }
bool OpenGLVideoRenderer::supportsNativeFrameFormat(AVPixelFormat format) const { return impl_->supportsNativeFrameFormat(format); }
bool OpenGLVideoRenderer::supportsDirectFrameFormat(AVPixelFormat format) const { return impl_->supportsDirectFrameFormat(format); }
NativeDeviceView OpenGLVideoRenderer::nativeDeviceView() const { return impl_->nativeDeviceView(); }
const char* OpenGLVideoRenderer::rendererBackendName() const { return "OpenGL"; }

}  // namespace vp::render
