#include "d3d11_video_renderer_impl.h"

namespace vp::render {

bool D3D11VideoRenderer::Impl::init(const VideoRendererConfig& config) {
    close();
    sdl_guard_ = platform::SdlSubsystemGuard(SDL_INIT_VIDEO | SDL_INIT_AUDIO);
    if (!sdl_guard_.ok()) {
        LOG_ERROR("SDL init failed: " << sdl_guard_.lastError());
        return false;
    }

    const WindowSize window_size = computeInitialWindowSize(config.width, config.height);
    width_.store(window_size.width);
    height_.store(window_size.height);
    window_ = SDL_CreateWindow(config.title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               width_.load(), height_.load(), SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
    if (!window_) {
        LOG_ERROR("SDL window creation failed: " << SDL_GetError());
        sdl_guard_ = {};
        return false;
    }
    SDL_EventState(SDL_SYSWMEVENT, SDL_ENABLE);
    SDL_SetWindowMinimumSize(window_, kMinWindowWidth, kMinWindowHeight);
    // Hotkeys use SDL_KEYDOWN; an active IME would swallow them.
    SDL_StopTextInput();
    LOG_INFO("[D3D11渲染][窗口创建] 已关闭文本输入，避免输入法拦截快捷键；TextInputActive=" << (SDL_IsTextInputActive() ? 1 : 0));

    current_frame_ = av_frame_alloc();
    if (!current_frame_) {
        LOG_ERROR("Failed to allocate render frame cache");
        close();
        return false;
    }

    resetRequests();
    hdr_present_mode_ = readD3D11HdrPresentMode();
    resetHdrDiagnosticsLocked();
    event_thread_id_ = std::this_thread::get_id();
    event_thread_guard_reported_.store(false);
    native_direct_rendering_disabled_.store(false);
    if (!createDeviceResources() || !createTextResources() || !createSwapChainForWindow() || !createBackBuffer() || !createShaders() ||
        !createBlendState()) {
        close();
        return false;
    }
    forced_device_lost_after_presents_ = platform::envFlagEnabled("MVP_FORCE_RENDER_DEVICE_LOST") ? 30 : 0;
    if (forced_device_lost_after_presents_ > 0) {
        LOG_WARNING("[D3D11渲染][测试注入] MVP_FORCE_RENDER_DEVICE_LOST 已启用；第 " << forced_device_lost_after_presents_
                    << " 次 Present 后模拟设备丢失");
    }
    initialized_ = true;
    LOG_INFO("Native D3D11 renderer initialized: window=" << width_.load() << "x" << height_.load());
    return true;
}

void D3D11VideoRenderer::Impl::close() {
    std::lock_guard<std::mutex> render_lock(render_mutex_);
    initialized_ = false;
    device_lost_.store(false);
    device_lost_detail_.clear();
    forced_device_lost_after_presents_ = 0;
    event_thread_id_ = std::thread::id{};
    event_thread_guard_reported_.store(false);
    frame_available_ = false;
    subtitle_has_animated_content_.store(false);
    native_texture_ptr_ = nullptr;
    native_texture_index_ = 0;
    native_texture_format_ = DXGI_FORMAT_UNKNOWN;
    native_srv_y_.Reset();
    native_srv_uv_.Reset();
    native_direct_rendering_disabled_.store(false);
    d3d11_diagnostics_ = {};
    hdr_present_mode_ = D3D11HdrPresentMode::Auto;
    resetHdrDiagnosticsLocked();
    tex_y_.Reset();
    tex_u_.Reset();
    tex_v_.Reset();
    srv_y_.Reset();
    srv_u_.Reset();
    srv_v_.Reset();
    subtitle_font_size_ = 0.0f;
    if (d2d_context_) {
        d2d_context_->SetTarget(nullptr);
    }
    clearSubtitleBitmapCache();
    subtitle_background_brush_.Reset();
    subtitle_shadow_brush_.Reset();
    subtitle_fill_brush_.Reset();
    subtitle_text_format_.Reset();
    subtitle_dwrite_font_collection_.Reset();
    d2d_target_bitmap_.Reset();
    dwrite_factory_.Reset();
    d2d_context_.Reset();
    d2d_device_.Reset();
    d2d_factory_.Reset();
    alpha_blend_state_.Reset();
    overlay_vertex_buffer_.Reset();
    color_input_layout_.Reset();
    color_pixel_shader_.Reset();
    color_vertex_shader_.Reset();
    sampler_state_.Reset();
    color_matrix_buffer_.Reset();
    video_vertex_buffer_.Reset();
    video_input_layout_.Reset();
    yuv420_pixel_shader_.Reset();
    nv12_pixel_shader_.Reset();
    video_vertex_shader_.Reset();
    render_target_view_.Reset();
    swap_chain4_.Reset();
    swap_chain3_.Reset();
    swap_chain_.Reset();
    context_.Reset();
    device3_.Reset();
    device_.Reset();
    if (current_frame_) {
        av_frame_free(&current_frame_);
    }
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    sdl_guard_ = {};
}

void D3D11VideoRenderer::Impl::clearSubtitleBitmapCache() {
    subtitle_bitmap_cache_.clear();
    subtitle_bitmap_cache_use_token_ = 0;
}

void D3D11VideoRenderer::Impl::resetHdrDiagnosticsLocked() {
    current_swapchain_format_ = DXGI_FORMAT_B8G8R8A8_UNORM;
    current_output_color_space_ = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    output_binding_ = {};
    hdr_output_dirty_ = true;
    hdr_present_requested_ = false;
    hdr_present_active_ = false;
    hdr_content_detected_ = false;
    hdr_output_advanced_color_active_ = false;
    hdr_output_hdr_active_ = false;
    hdr_metadata_available_ = false;
    hdr_metadata_applied_ = false;
    hdr_metadata_source_ = "none";
    hdr_present_decision_ = "not-evaluated";
    hdr_error_.clear();
    hdr_state_reload_count_.store(0);
    present_count_.store(0);
    present_failures_.store(0);
    present_time_us_total_.store(0);
    present_time_us_max_.store(0);
}

void D3D11VideoRenderer::Impl::updatePresentTiming(uint64_t value_us) {
    present_time_us_total_.fetch_add(value_us);
    uint64_t current = present_time_us_max_.load();
    while (value_us > current && !present_time_us_max_.compare_exchange_weak(current, value_us)) {
    }
}

void D3D11VideoRenderer::Impl::markHdrOutputDirty() {
    hdr_output_dirty_ = true;
}

bool D3D11VideoRenderer::Impl::refreshOutputBindingLocked() {
    output_binding_ = {};
    output_binding_.hdr_output = d3d11_diagnostics_.hdr_output;
    if (!window_) {
        output_binding_.binding_error = "window unavailable";
        hdr_output_dirty_ = false;
        return false;
    }

    const int display_index = SDL_GetWindowDisplayIndex(window_);
    output_binding_.sdl_display_index = display_index;
    if (display_index >= 0) {
        output_binding_.binding_succeeded = true;
        if (const char* display_name = SDL_GetDisplayName(display_index)) {
            output_binding_.sdl_display_name = display_name;
        }
    } else {
        output_binding_.binding_error = "SDL_GetWindowDisplayIndex failed";
    }

    HWND hwnd = nullptr;
    if (!tryGetWindowHandle(window_, hwnd)) {
        if (output_binding_.binding_error.empty()) {
            output_binding_.binding_error = "failed to resolve HWND";
        }
        hdr_output_dirty_ = false;
        return output_binding_.binding_succeeded;
    }

    const HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (!monitor) {
        if (output_binding_.binding_error.empty()) {
            output_binding_.binding_error = "MonitorFromWindow failed";
        }
        hdr_output_dirty_ = false;
        return output_binding_.binding_succeeded;
    }

    MONITORINFOEXW monitor_info{};
    monitor_info.cbSize = sizeof(monitor_info);
    if (!GetMonitorInfoW(monitor, &monitor_info)) {
        if (output_binding_.binding_error.empty()) {
            output_binding_.binding_error = "GetMonitorInfoW failed";
        }
        hdr_output_dirty_ = false;
        return output_binding_.binding_succeeded;
    }

    output_binding_.output_device_name = utf8FromWide(monitor_info.szDevice);
    output_binding_.hdr_output = probeD3D11HdrOutput(d3d11_diagnostics_, monitor_info.szDevice);
    if (!output_binding_.hdr_output.probe_error.empty() && output_binding_.binding_error.empty()) {
        output_binding_.binding_error = output_binding_.hdr_output.probe_error;
    }

    hdr_output_dirty_ = false;
    return output_binding_.binding_succeeded;
}

bool D3D11VideoRenderer::Impl::createDeviceResources() {
    D3D11DeviceProbeContext probe = createD3D11DeviceProbeContext();
    if (FAILED(probe.create_device_hr) || !probe.device || !probe.context) {
        LOG_ERROR("D3D11CreateDevice failed: hr=" << static_cast<long>(probe.create_device_hr));
        return false;
    }

    device_ = probe.device;
    context_ = probe.context;
    device3_ = probe.device3;
    d3d11_diagnostics_ = buildD3D11DiagnosticsSnapshot(probe);
    logD3D11StartupDiagnostics(d3d11_diagnostics_);
    native_direct_rendering_disabled_.store(d3d11_diagnostics_.native_direct_startup_disabled);
    output_binding_.hdr_output = d3d11_diagnostics_.hdr_output;

    D3D11_SAMPLER_DESC sampler_desc{};
    sampler_desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler_desc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(device_->CreateSamplerState(&sampler_desc, sampler_state_.GetAddressOf()))) {
        LOG_ERROR("CreateSamplerState failed");
        return false;
    }
    return true;
}
bool D3D11VideoRenderer::Impl::createSwapChainForWindow() {
    SDL_SysWMinfo wm_info{};
    SDL_VERSION(&wm_info.version);
    if (!SDL_GetWindowWMInfo(window_, &wm_info)) {
        LOG_ERROR("SDL_GetWindowWMInfo failed: " << SDL_GetError());
        return false;
    }
    HWND hwnd = wm_info.info.win.window;
    if (!hwnd) {
        LOG_ERROR("Failed to resolve HWND for SDL window");
        return false;
    }

    ComPtr<IDXGIDevice> dxgi_device;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    if (FAILED(device_.As(&dxgi_device)) || FAILED(dxgi_device->GetAdapter(adapter.GetAddressOf())) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(factory.GetAddressOf())))) {
        LOG_ERROR("Failed to resolve DXGI factory for D3D11 renderer");
        return false;
    }

    DXGI_SWAP_CHAIN_DESC1 swap_desc{};
    swap_desc.Width = static_cast<UINT>(std::max(1, width_.load()));
    swap_desc.Height = static_cast<UINT>(std::max(1, height_.load()));
    swap_desc.Format = current_swapchain_format_;
    swap_desc.SampleDesc.Count = 1;
    swap_desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swap_desc.BufferCount = 2;
    swap_desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    swap_desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    if (FAILED(factory->CreateSwapChainForHwnd(device_.Get(), hwnd, &swap_desc, nullptr, nullptr,
                                               swap_chain_.GetAddressOf()))) {
        LOG_ERROR("CreateSwapChainForHwnd failed");
        return false;
    }
    swap_chain3_.Reset();
    swap_chain4_.Reset();
    swap_chain_.As(&swap_chain3_);
    swap_chain_.As(&swap_chain4_);
    logD3D11SwapChainDiagnostics(swap_desc);
    const HRESULT window_assoc_hr = factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    if (FAILED(window_assoc_hr)) {
        LOG_WARNING("MakeWindowAssociation failed: hr=" << static_cast<long>(window_assoc_hr));
    }
    return true;
}

bool D3D11VideoRenderer::Impl::createBackBuffer() {
    render_target_view_.Reset();
    ComPtr<ID3D11Texture2D> back_buffer;
    if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(back_buffer.GetAddressOf())))) {
        LOG_ERROR("Failed to acquire D3D11 swap chain backbuffer");
        return false;
    }
    D3D11_TEXTURE2D_DESC back_buffer_desc{};
    back_buffer->GetDesc(&back_buffer_desc);
    current_swapchain_format_ = back_buffer_desc.Format;
    if (FAILED(device_->CreateRenderTargetView(back_buffer.Get(), nullptr, render_target_view_.GetAddressOf()))) {
        LOG_ERROR("Failed to create D3D11 render target view");
        return false;
    }
    return createTextTarget();
}


bool D3D11VideoRenderer::Impl::resizeSwapChainLocked(int width, int height, DXGI_FORMAT format) {
    if (!swap_chain_) {
        return false;
    }
    context_->OMSetRenderTargets(0, nullptr, nullptr);
    if (d2d_context_) {
        d2d_context_->SetTarget(nullptr);
    }
    d2d_target_bitmap_.Reset();
    render_target_view_.Reset();
    const HRESULT hr = swap_chain_->ResizeBuffers(0, static_cast<UINT>(std::max(1, width)),
                                                  static_cast<UINT>(std::max(1, height)), format, 0);
    if (FAILED(hr)) {
        LOG_ERROR("ResizeBuffers failed");
        return false;
    }
    return createBackBuffer();
}


bool D3D11VideoRenderer::Impl::createShaders() {
    static const char* kVideoVs = R"(
struct VSIn { float2 pos : POSITION; float2 uv : TEXCOORD0; };
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VSOut main(VSIn input) { VSOut output; output.pos = float4(input.pos, 0.0, 1.0); output.uv = input.uv; return output; }
)";
    static const char* kYuv420Ps = R"(
cbuffer ColorMatrix : register(b0) { float4 coeffR; float4 coeffG; float4 coeffB; float4 colorConfig0; };
Texture2D texY : register(t0); Texture2D texU : register(t1); Texture2D texV : register(t2); SamplerState samp : register(s0);
struct PSIn { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };

float3 decodeGamma22(float3 value) {
    return pow(max(value, float3(0.0, 0.0, 0.0)), float3(2.2, 2.2, 2.2));
}

float3 encodeGamma22(float3 value) {
    return pow(max(value, float3(0.0, 0.0, 0.0)), float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
}

float3 decodePq(float3 value) {
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    float3 vp = pow(max(value, float3(0.0, 0.0, 0.0)), float3(1.0 / m2, 1.0 / m2, 1.0 / m2));
    float3 num = max(vp - float3(c1, c1, c1), float3(0.0, 0.0, 0.0));
    float3 den = max(float3(c2, c2, c2) - float3(c3, c3, c3) * vp, float3(1e-6, 1e-6, 1e-6));
    return pow(num / den, float3(1.0 / m1, 1.0 / m1, 1.0 / m1));
}

float3 decodeHlg(float3 value) {
    float3 lower = (value * value) / 3.0;
    float3 upper = (exp((value - float3(0.55991073, 0.55991073, 0.55991073)) /
                        float3(0.17883277, 0.17883277, 0.17883277)) +
                    float3(0.28466892, 0.28466892, 0.28466892)) / 12.0;
    return float3(value.x <= 0.5 ? lower.x : upper.x,
                  value.y <= 0.5 ? lower.y : upper.y,
                  value.z <= 0.5 ? lower.z : upper.z);
}

float3 bt2020ToBt709(float3 value) {
    return float3(
        1.6605 * value.r + (-0.1246) * value.g + (-0.0182) * value.b,
        (-0.5876) * value.r + 1.1329 * value.g + (-0.1006) * value.b,
        (-0.0728) * value.r + (-0.0083) * value.g + 1.1187 * value.b
    );
}

float3 postProcessRgb(float3 encodedRgb) {
    const int transferMode = (int)(colorConfig0.x + 0.5);
    const int gamutMode = (int)(colorConfig0.y + 0.5);
    const bool hdrOutputActive = colorConfig0.z >= 0.5;
    float3 working = max(encodedRgb, float3(0.0, 0.0, 0.0));
    bool linearized = false;

    if (transferMode == 1) {
        working = decodePq(working) * float3(10000.0 / 80.0, 10000.0 / 80.0, 10000.0 / 80.0);
        linearized = true;
    } else if (transferMode == 2) {
        working = decodeHlg(working) * float3(1000.0 / 80.0, 1000.0 / 80.0, 1000.0 / 80.0);
        linearized = true;
    }

    if ((gamutMode == 1 || hdrOutputActive) && !linearized) {
        working = decodeGamma22(working);
        linearized = true;
    }
    if (gamutMode == 1) {
        working = max(bt2020ToBt709(working), float3(0.0, 0.0, 0.0));
    }
    if (hdrOutputActive) {
        return max(working, float3(0.0, 0.0, 0.0));
    }
    if (transferMode != 0) {
        working = working / (float3(1.0, 1.0, 1.0) + working);
    }
    return saturate(linearized ? encodeGamma22(working) : working);
}

float4 main(PSIn input) : SV_Target {
    float y = texY.Sample(samp, input.uv).r;
    float u = texU.Sample(samp, input.uv).r;
    float v = texV.Sample(samp, input.uv).r;
    float3 rgb = float3(dot(float4(y, u, v, 1.0), coeffR), dot(float4(y, u, v, 1.0), coeffG), dot(float4(y, u, v, 1.0), coeffB));
    return float4(postProcessRgb(rgb), 1.0);
}
)";
    static const char* kNv12Ps = R"(
cbuffer ColorMatrix : register(b0) { float4 coeffR; float4 coeffG; float4 coeffB; float4 colorConfig0; };
Texture2D texY : register(t0); Texture2D texUV : register(t1); SamplerState samp : register(s0);
struct PSIn { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };

float3 decodeGamma22(float3 value) {
    return pow(max(value, float3(0.0, 0.0, 0.0)), float3(2.2, 2.2, 2.2));
}

float3 encodeGamma22(float3 value) {
    return pow(max(value, float3(0.0, 0.0, 0.0)), float3(1.0 / 2.2, 1.0 / 2.2, 1.0 / 2.2));
}

float3 decodePq(float3 value) {
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    float3 vp = pow(max(value, float3(0.0, 0.0, 0.0)), float3(1.0 / m2, 1.0 / m2, 1.0 / m2));
    float3 num = max(vp - float3(c1, c1, c1), float3(0.0, 0.0, 0.0));
    float3 den = max(float3(c2, c2, c2) - float3(c3, c3, c3) * vp, float3(1e-6, 1e-6, 1e-6));
    return pow(num / den, float3(1.0 / m1, 1.0 / m1, 1.0 / m1));
}

float3 decodeHlg(float3 value) {
    float3 lower = (value * value) / 3.0;
    float3 upper = (exp((value - float3(0.55991073, 0.55991073, 0.55991073)) /
                        float3(0.17883277, 0.17883277, 0.17883277)) +
                    float3(0.28466892, 0.28466892, 0.28466892)) / 12.0;
    return float3(value.x <= 0.5 ? lower.x : upper.x,
                  value.y <= 0.5 ? lower.y : upper.y,
                  value.z <= 0.5 ? lower.z : upper.z);
}

float3 bt2020ToBt709(float3 value) {
    return float3(
        1.6605 * value.r + (-0.1246) * value.g + (-0.0182) * value.b,
        (-0.5876) * value.r + 1.1329 * value.g + (-0.1006) * value.b,
        (-0.0728) * value.r + (-0.0083) * value.g + 1.1187 * value.b
    );
}

float3 postProcessRgb(float3 encodedRgb) {
    const int transferMode = (int)(colorConfig0.x + 0.5);
    const int gamutMode = (int)(colorConfig0.y + 0.5);
    const bool hdrOutputActive = colorConfig0.z >= 0.5;
    float3 working = max(encodedRgb, float3(0.0, 0.0, 0.0));
    bool linearized = false;

    if (transferMode == 1) {
        working = decodePq(working) * float3(10000.0 / 80.0, 10000.0 / 80.0, 10000.0 / 80.0);
        linearized = true;
    } else if (transferMode == 2) {
        working = decodeHlg(working) * float3(1000.0 / 80.0, 1000.0 / 80.0, 1000.0 / 80.0);
        linearized = true;
    }

    if ((gamutMode == 1 || hdrOutputActive) && !linearized) {
        working = decodeGamma22(working);
        linearized = true;
    }
    if (gamutMode == 1) {
        working = max(bt2020ToBt709(working), float3(0.0, 0.0, 0.0));
    }
    if (hdrOutputActive) {
        return max(working, float3(0.0, 0.0, 0.0));
    }
    if (transferMode != 0) {
        working = working / (float3(1.0, 1.0, 1.0) + working);
    }
    return saturate(linearized ? encodeGamma22(working) : working);
}

float4 main(PSIn input) : SV_Target {
    float y = texY.Sample(samp, input.uv).r;
    float2 uv = texUV.Sample(samp, input.uv).rg;
    float3 rgb = float3(dot(float4(y, uv.x, uv.y, 1.0), coeffR), dot(float4(y, uv.x, uv.y, 1.0), coeffG), dot(float4(y, uv.x, uv.y, 1.0), coeffB));
    return float4(postProcessRgb(rgb), 1.0);
}
)";
    static const char* kColorVs = R"(
struct VSIn { float2 pos : POSITION; float4 color : COLOR0; };
struct VSOut { float4 pos : SV_POSITION; float4 color : COLOR0; };
VSOut main(VSIn input) { VSOut output; output.pos = float4(input.pos, 0.0, 1.0); output.color = input.color; return output; }
)";
    static const char* kColorPs = R"(
struct PSIn { float4 pos : SV_POSITION; float4 color : COLOR0; };
float4 main(PSIn input) : SV_Target { return input.color; }
)";

    ComPtr<ID3DBlob> blob;
    if (FAILED(compileShader(kVideoVs, "main", "vs_4_0", blob)) ||
        FAILED(device_->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr,
                                           video_vertex_shader_.GetAddressOf()))) {
        return false;
    }
    const D3D11_INPUT_ELEMENT_DESC video_layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    if (FAILED(device_->CreateInputLayout(video_layout, 2, blob->GetBufferPointer(), blob->GetBufferSize(),
                                          video_input_layout_.GetAddressOf()))) {
        return false;
    }
    if (FAILED(compileShader(kYuv420Ps, "main", "ps_4_0", blob)) ||
        FAILED(device_->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr,
                                          yuv420_pixel_shader_.GetAddressOf()))) {
        return false;
    }
    if (FAILED(compileShader(kNv12Ps, "main", "ps_4_0", blob)) ||
        FAILED(device_->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr,
                                          nv12_pixel_shader_.GetAddressOf()))) {
        return false;
    }
    if (FAILED(compileShader(kColorVs, "main", "vs_4_0", blob)) ||
        FAILED(device_->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr,
                                           color_vertex_shader_.GetAddressOf()))) {
        return false;
    }
    const D3D11_INPUT_ELEMENT_DESC color_layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    if (FAILED(device_->CreateInputLayout(color_layout, 2, blob->GetBufferPointer(), blob->GetBufferSize(),
                                          color_input_layout_.GetAddressOf()))) {
        return false;
    }
    if (FAILED(compileShader(kColorPs, "main", "ps_4_0", blob)) ||
        FAILED(device_->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr,
                                          color_pixel_shader_.GetAddressOf()))) {
        return false;
    }

    D3D11_BUFFER_DESC video_vb_desc{};
    video_vb_desc.ByteWidth = sizeof(VideoVertex) * 6;
    video_vb_desc.Usage = D3D11_USAGE_DYNAMIC;
    video_vb_desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    video_vb_desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device_->CreateBuffer(&video_vb_desc, nullptr, video_vertex_buffer_.GetAddressOf()))) {
        return false;
    }

    D3D11_BUFFER_DESC constant_desc{};
    constant_desc.ByteWidth = sizeof(ColorMatrixConstants);
    constant_desc.Usage = D3D11_USAGE_DEFAULT;
    constant_desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(device_->CreateBuffer(&constant_desc, nullptr, color_matrix_buffer_.GetAddressOf()))) {
        return false;
    }
    return true;
}

bool D3D11VideoRenderer::Impl::createBlendState() {
    D3D11_BLEND_DESC desc{};
    desc.RenderTarget[0].BlendEnable = TRUE;
    desc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    desc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    desc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    desc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    desc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    desc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    desc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    return SUCCEEDED(device_->CreateBlendState(&desc, alpha_blend_state_.GetAddressOf()));
}

bool D3D11VideoRenderer::Impl::createTextResources() {
    D2D1_FACTORY_OPTIONS factory_options{};
#if defined(DEBUG_MODE)
    factory_options.debugLevel = D2D1_DEBUG_LEVEL_INFORMATION;
#endif
    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                   __uuidof(ID2D1Factory1),
                                   &factory_options,
                                   reinterpret_cast<void**>(d2d_factory_.GetAddressOf()));
    if (FAILED(hr) || !d2d_factory_) {
        LOG_ERROR("Failed to create D2D factory for subtitle rendering");
        return false;
    }

    ComPtr<IDXGIDevice> dxgi_device;
    if (FAILED(device_.As(&dxgi_device)) ||
        FAILED(d2d_factory_->CreateDevice(dxgi_device.Get(), d2d_device_.GetAddressOf())) ||
        FAILED(d2d_device_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, d2d_context_.GetAddressOf()))) {
        LOG_ERROR("Failed to create D2D device context for subtitle rendering");
        return false;
    }

    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                             __uuidof(IDWriteFactory),
                             reinterpret_cast<IUnknown**>(dwrite_factory_.GetAddressOf()));
    if (FAILED(hr) || !dwrite_factory_) {
        LOG_ERROR("Failed to create DirectWrite factory for subtitle rendering");
        return false;
    }

    if (FAILED(d2d_context_->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.98f), subtitle_fill_brush_.GetAddressOf())) ||
        FAILED(d2d_context_->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.82f), subtitle_shadow_brush_.GetAddressOf())) ||
        FAILED(d2d_context_->CreateSolidColorBrush(D2D1::ColorF(0.02f, 0.02f, 0.02f, 0.58f), subtitle_background_brush_.GetAddressOf()))) {
        LOG_ERROR("Failed to create subtitle brushes for D3D11 renderer");
        return false;
    }

    subtitle::SubtitleDirectWriteCollectionSummary font_collection_summary =
        subtitle::buildDirectWriteSubtitleFontCollection(dwrite_factory_.Get(),
                                                         subtitle_dwrite_font_collection_.ReleaseAndGetAddressOf());
    if (font_collection_summary.collection_created) {
        LOG_INFO("D3D11 subtitle DirectWrite custom font collection enabled: registered="
                 << font_collection_summary.registered_font_file_count
                 << ", added=" << font_collection_summary.added_font_file_count);
    } else if (font_collection_summary.registered_font_file_count > 0) {
        LOG_WARNING("D3D11 subtitle DirectWrite custom font collection unavailable: "
                    << font_collection_summary.error
                    << " (registered=" << font_collection_summary.registered_font_file_count
                    << ", added=" << font_collection_summary.added_font_file_count << ")");
    }

    subtitle_font_size_ = 0.0f;
    return true;
}

bool D3D11VideoRenderer::Impl::createTextTarget() {
    if (!swap_chain_ || !d2d_context_) {
        return false;
    }
    d2d_context_->SetTarget(nullptr);
    d2d_target_bitmap_.Reset();

    ComPtr<IDXGISurface> dxgi_surface;
    if (FAILED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(dxgi_surface.GetAddressOf())))) {
        LOG_ERROR("Failed to acquire DXGI surface for subtitle rendering");
        return false;
    }

    const D2D1_BITMAP_PROPERTIES1 bitmap_props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(current_swapchain_format_, D2D1_ALPHA_MODE_IGNORE));
    if (FAILED(d2d_context_->CreateBitmapFromDxgiSurface(dxgi_surface.Get(),
                                                         &bitmap_props,
                                                         d2d_target_bitmap_.GetAddressOf())) ||
        !d2d_target_bitmap_) {
        LOG_ERROR("Failed to create D2D target bitmap for subtitle rendering");
        return false;
    }

    d2d_context_->SetTarget(d2d_target_bitmap_.Get());
    d2d_context_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    return true;
}

bool D3D11VideoRenderer::Impl::updateHdrPresentationLocked(const AVFrame* frame) {
    if (hdr_output_dirty_) {
        refreshOutputBindingLocked();
    }

    const bool content_hdr = frame && isHdrTransfer(frame->color_trc);
    const bool request_hdr = hdr_present_mode_ != D3D11HdrPresentMode::Off &&
                             (content_hdr || hdr_present_mode_ == D3D11HdrPresentMode::Force);
    bool enable_hdr = false;
    std::string decision = "not-evaluated";
    hdr_error_.clear();

    if (hdr_present_mode_ == D3D11HdrPresentMode::Off) {
        decision = "disabled-by-mode";
    } else if (!output_binding_.binding_succeeded) {
        decision = "display-binding-unavailable";
    } else if (!output_binding_.hdr_output.probe_succeeded ||
               !output_binding_.hdr_output.output_found ||
               !output_binding_.hdr_output.has_output6) {
        decision = "probe-unavailable";
    } else if (!(output_binding_.hdr_output.advanced_color_active || output_binding_.hdr_output.hdr_active)) {
        decision = "display-hdr-inactive";
    } else if (!content_hdr && hdr_present_mode_ != D3D11HdrPresentMode::Force) {
        decision = "sdr-content";
    } else {
        enable_hdr = true;
        decision = hdr_present_mode_ == D3D11HdrPresentMode::Force ? "force-enabled" : "auto-enabled";
    }

    DXGI_FORMAT desired_format = enable_hdr ? DXGI_FORMAT_R16G16B16A16_FLOAT
                                            : DXGI_FORMAT_B8G8R8A8_UNORM;
    DXGI_COLOR_SPACE_TYPE desired_color_space = enable_hdr
        ? DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709
        : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;

    auto ensure_swapchain_format = [&](DXGI_FORMAT format) -> bool {
        if (current_swapchain_format_ == format) {
            return true;
        }
        if (!resizeSwapChainLocked(width_.load(), height_.load(), format)) {
            return false;
        }
        hdr_state_reload_count_.fetch_add(1);
        return true;
    };

    if (!ensure_swapchain_format(desired_format)) {
        hdr_error_ = "ResizeBuffers failed";
        enable_hdr = false;
        decision = "swapchain-resize-failed";
        desired_format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desired_color_space = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
        ensure_swapchain_format(desired_format);
    }

    if (!swap_chain3_) {
        if (enable_hdr) {
            hdr_error_ = "IDXGISwapChain3 unavailable";
            enable_hdr = false;
            decision = "swapchain3-unavailable";
            desired_format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desired_color_space = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
            ensure_swapchain_format(desired_format);
        }
    } else {
        UINT color_space_support = 0;
        const HRESULT support_hr = swap_chain3_->CheckColorSpaceSupport(desired_color_space, &color_space_support);
        const bool present_supported = SUCCEEDED(support_hr) &&
            (color_space_support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) != 0;
        if (!present_supported && enable_hdr) {
            hdr_error_ = "CheckColorSpaceSupport failed";
            enable_hdr = false;
            decision = "swapchain-color-space-unsupported";
            desired_format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desired_color_space = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
            ensure_swapchain_format(desired_format);
        }

        if (SUCCEEDED(swap_chain3_->SetColorSpace1(desired_color_space))) {
            current_output_color_space_ = desired_color_space;
        } else if (enable_hdr) {
            hdr_error_ = "SetColorSpace1 failed";
            enable_hdr = false;
            decision = "set-colorspace-failed";
            desired_format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desired_color_space = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
            ensure_swapchain_format(desired_format);
            if (swap_chain3_) {
                swap_chain3_->SetColorSpace1(desired_color_space);
            }
            current_output_color_space_ = desired_color_space;
        }
    }

    hdr_metadata_available_ = false;
    hdr_metadata_applied_ = false;
    hdr_metadata_source_ = "none";
    if (swap_chain4_) {
        DXGI_HDR_METADATA_HDR10 hdr10_metadata{};
        std::string metadata_source;
        const bool metadata_available = enable_hdr &&
            extractHdr10Metadata(frame, hdr10_metadata, metadata_source);
        hdr_metadata_available_ = metadata_available;
        hdr_metadata_source_ = metadata_available ? metadata_source : "none";
        const HRESULT metadata_hr = metadata_available
            ? swap_chain4_->SetHDRMetaData(DXGI_HDR_METADATA_TYPE_HDR10,
                                           sizeof(hdr10_metadata),
                                           &hdr10_metadata)
            : swap_chain4_->SetHDRMetaData(DXGI_HDR_METADATA_TYPE_NONE, 0, nullptr);
        hdr_metadata_applied_ = metadata_available && SUCCEEDED(metadata_hr);
        if (FAILED(metadata_hr) && enable_hdr && hdr_error_.empty()) {
            hdr_error_ = "SetHDRMetaData failed";
        }
    } else if (enable_hdr) {
        hdr_metadata_source_ = "swapchain4-unavailable";
    }

    hdr_present_requested_ = request_hdr;
    hdr_present_active_ = enable_hdr;
    hdr_content_detected_ = content_hdr;
    hdr_output_advanced_color_active_ = output_binding_.hdr_output.advanced_color_active;
    hdr_output_hdr_active_ = output_binding_.hdr_output.hdr_active;
    hdr_present_decision_ = decision;

    return true;
}

ID2D1Bitmap1* D3D11VideoRenderer::Impl::getCachedSubtitleBitmap(const subtitle::SubtitleBitmap& bitmap) {
    if (!d2d_context_ || bitmap.width <= 0 || bitmap.height <= 0) {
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
        const D2D1_BITMAP_PROPERTIES1 bitmap_props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f,
            96.0f);
        const UINT32 pitch = static_cast<UINT32>(static_cast<size_t>(entry.width) * 4u);
        return SUCCEEDED(d2d_context_->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(entry.width),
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

bool D3D11VideoRenderer::Impl::ensureSubtitleTextFormat(float font_size) {
    if (!dwrite_factory_) {
        return false;
    }
    if (subtitle_text_format_ && std::abs(subtitle_font_size_ - font_size) < 0.5f) {
        return true;
    }

    subtitle_text_format_.Reset();
    const auto create_format = [&](const wchar_t* font_family) -> HRESULT {
        HRESULT hr = E_FAIL;
        if (subtitle_dwrite_font_collection_) {
            subtitle_text_format_.Reset();
            hr = dwrite_factory_->CreateTextFormat(font_family,
                                                   subtitle_dwrite_font_collection_.Get(),
                                                   DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                                   DWRITE_FONT_STYLE_NORMAL,
                                                   DWRITE_FONT_STRETCH_NORMAL,
                                                   font_size,
                                                   L"zh-CN",
                                                   subtitle_text_format_.GetAddressOf());
            if (SUCCEEDED(hr) && subtitle_text_format_) {
                return hr;
            }
        }
        subtitle_text_format_.Reset();
        return dwrite_factory_->CreateTextFormat(font_family,
                                                 nullptr,
                                                 DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                                 DWRITE_FONT_STYLE_NORMAL,
                                                 DWRITE_FONT_STRETCH_NORMAL,
                                                 font_size,
                                                 L"zh-CN",
                                                 subtitle_text_format_.GetAddressOf());
    };

    HRESULT hr = create_format(L"Microsoft YaHei UI");
    if (FAILED(hr)) {
        subtitle_text_format_.Reset();
        hr = create_format(L"Segoe UI");
    }
    if (FAILED(hr) || !subtitle_text_format_) {
        LOG_ERROR("Failed to create DirectWrite subtitle text format");
        return false;
    }

    subtitle_font_size_ = font_size;
    subtitle_text_format_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    subtitle_text_format_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_FAR);
    subtitle_text_format_->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    return true;
}


bool D3D11VideoRenderer::Impl::ensureSoftwareTextures(int width, int height) {
    if (width == software_width_ && height == software_height_ && tex_y_ && tex_u_ && tex_v_) {
        return true;
    }
    software_width_ = width;
    software_height_ = height;
    tex_y_.Reset(); tex_u_.Reset(); tex_v_.Reset();
    srv_y_.Reset(); srv_u_.Reset(); srv_v_.Reset();

    auto create_plane = [this](int plane_width, int plane_height, ComPtr<ID3D11Texture2D>& texture,
                               ComPtr<ID3D11ShaderResourceView>& srv) -> bool {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(plane_width);
        desc.Height = static_cast<UINT>(plane_height);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device_->CreateTexture2D(&desc, nullptr, texture.GetAddressOf())) ||
            FAILED(device_->CreateShaderResourceView(texture.Get(), nullptr, srv.GetAddressOf()))) {
            return false;
        }
        return true;
    };

    return create_plane(width, height, tex_y_, srv_y_) &&
           create_plane(std::max(1, (width + 1) / 2), std::max(1, (height + 1) / 2), tex_u_, srv_u_) &&
           create_plane(std::max(1, (width + 1) / 2), std::max(1, (height + 1) / 2), tex_v_, srv_v_);
}

bool D3D11VideoRenderer::Impl::ensureOverlayBuffer(size_t vertex_count) {
    if (vertex_count == 0) {
        return true;
    }
    if (overlay_vertex_buffer_ && vertex_count <= overlay_vertex_capacity_) {
        return true;
    }
    overlay_vertex_capacity_ = std::max<size_t>(vertex_count, overlay_vertex_capacity_ * 2 + 64);
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = static_cast<UINT>(overlay_vertex_capacity_ * sizeof(ColorVertex));
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    overlay_vertex_buffer_.Reset();
    return SUCCEEDED(device_->CreateBuffer(&desc, nullptr, overlay_vertex_buffer_.GetAddressOf()));
}

void D3D11VideoRenderer::Impl::disableNativeDirectRendering(const char* reason,
                                                            const D3D11_TEXTURE2D_DESC* texture_desc,
                                                            intptr_t texture_index,
                                                            HRESULT y_plane_hr,
                                                            HRESULT uv_plane_hr) {
    native_srv_y_.Reset();
    native_srv_uv_.Reset();
    native_texture_ptr_ = nullptr;
    native_texture_index_ = 0;
    native_texture_format_ = DXGI_FORMAT_UNKNOWN;

    if (native_direct_rendering_disabled_.exchange(true)) {
        return;
    }

    LOG_WARNING("D3D11 native direct rendering disabled for current session: " << reason
                << " texture_format="
                << (texture_desc ? dxgiFormatName(texture_desc->Format) : "UNKNOWN")
                << " texture_format_id="
                << (texture_desc ? static_cast<int>(texture_desc->Format) : static_cast<int>(DXGI_FORMAT_UNKNOWN))
                << " array_size=" << (texture_desc ? texture_desc->ArraySize : 0)
                << " bind_flags=" << (texture_desc ? texture_desc->BindFlags : 0)
                << " misc_flags=" << (texture_desc ? texture_desc->MiscFlags : 0)
                << " texture_index=" << texture_index
                << " y_plane_hr=" << static_cast<long>(y_plane_hr)
                << " uv_plane_hr=" << static_cast<long>(uv_plane_hr)
                << " fallback=copyback-to-software");
}

bool D3D11VideoRenderer::Impl::ensureNativeShaderResourcesLocked(ID3D11Texture2D* texture, intptr_t index, DXGI_FORMAT format) {
    if (!device3_ || !texture) {
        return false;
    }
    if (texture == native_texture_ptr_ && index == native_texture_index_ && format == native_texture_format_ &&
        native_srv_y_ && native_srv_uv_) {
        return true;
    }
    native_srv_y_.Reset();
    native_srv_uv_.Reset();
    native_texture_ptr_ = texture;
    native_texture_index_ = index;
    native_texture_format_ = format;

    D3D11_TEXTURE2D_DESC texture_desc{};
    texture->GetDesc(&texture_desc);
    const UINT first_slice = texture_desc.ArraySize > 1 ? static_cast<UINT>(std::max<intptr_t>(0, index)) : 0;
    const bool high_bit_depth = format == DXGI_FORMAT_P010 || format == DXGI_FORMAT_P016;
    const DXGI_FORMAT y_format = high_bit_depth ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
    const DXGI_FORMAT uv_format = high_bit_depth ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM;

    D3D11_SHADER_RESOURCE_VIEW_DESC1 y_desc{};
    y_desc.Format = y_format;
    if (texture_desc.ArraySize > 1) {
        y_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        y_desc.Texture2DArray.MostDetailedMip = 0;
        y_desc.Texture2DArray.MipLevels = 1;
        y_desc.Texture2DArray.FirstArraySlice = first_slice;
        y_desc.Texture2DArray.ArraySize = 1;
        y_desc.Texture2DArray.PlaneSlice = 0;
    } else {
        y_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        y_desc.Texture2D.MostDetailedMip = 0;
        y_desc.Texture2D.MipLevels = 1;
        y_desc.Texture2D.PlaneSlice = 0;
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC1 uv_desc = y_desc;
    uv_desc.Format = uv_format;
    if (texture_desc.ArraySize > 1) {
        uv_desc.Texture2DArray.PlaneSlice = 1;
    } else {
        uv_desc.Texture2D.PlaneSlice = 1;
    }

    const HRESULT y_plane_hr = device3_->CreateShaderResourceView1(texture, &y_desc, native_srv_y_.GetAddressOf());
    if (FAILED(y_plane_hr)) {
        disableNativeDirectRendering("CreateShaderResourceView1 for Y plane failed", &texture_desc, index, y_plane_hr, S_OK);
        return false;
    }

    const HRESULT uv_plane_hr = device3_->CreateShaderResourceView1(texture, &uv_desc, native_srv_uv_.GetAddressOf());
    if (FAILED(uv_plane_hr)) {
        disableNativeDirectRendering("CreateShaderResourceView1 for UV plane failed", &texture_desc, index, y_plane_hr, uv_plane_hr);
        return false;
    }

    return true;
}

bool D3D11VideoRenderer::Impl::bindSoftwareFrameLocked(const AVFrame* frame, bool hdr_output_active) {
    if (!frame || !frame->data[0] || !frame->data[1] || !frame->data[2] || frame->width <= 0 || frame->height <= 0) {
        return false;
    }
    if (!ensureSoftwareTextures(frame->width, frame->height)) {
        return false;
    }
    context_->UpdateSubresource(tex_y_.Get(), 0, nullptr, frame->data[0], frame->linesize[0], 0);
    context_->UpdateSubresource(tex_u_.Get(), 0, nullptr, frame->data[1], frame->linesize[1], 0);
    context_->UpdateSubresource(tex_v_.Get(), 0, nullptr, frame->data[2], frame->linesize[2], 0);
    const ColorMatrixConstants matrix = buildColorMatrix(frame, false, hdr_output_active);
    context_->UpdateSubresource(color_matrix_buffer_.Get(), 0, nullptr, &matrix, 0, 0);

    ID3D11ShaderResourceView* srvs[] = {srv_y_.Get(), srv_u_.Get(), srv_v_.Get()};
    context_->PSSetShader(yuv420_pixel_shader_.Get(), nullptr, 0);
    context_->PSSetShaderResources(0, 3, srvs);
    context_->PSSetConstantBuffers(0, 1, color_matrix_buffer_.GetAddressOf());
    return true;
}

bool D3D11VideoRenderer::Impl::bindNativeFrameLocked(const AVFrame* frame, bool hdr_output_active) {
    if (!frame || !device3_ || frame->format != AV_PIX_FMT_D3D11 || !frame->data[0]) {
        return false;
    }
    auto* texture = reinterpret_cast<ID3D11Texture2D*>(frame->data[0]);
    const intptr_t index = reinterpret_cast<intptr_t>(frame->data[1]);
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    const bool supported = desc.Format == DXGI_FORMAT_NV12 || desc.Format == DXGI_FORMAT_P010 || desc.Format == DXGI_FORMAT_P016;
    if (!supported) {
        disableNativeDirectRendering("decoder surface format is not supported for direct shader sampling",
                                     &desc,
                                     index,
                                     S_OK,
                                     S_OK);
        return false;
    }
    if (!ensureNativeShaderResourcesLocked(texture, index, desc.Format)) {
        return false;
    }
    const ColorMatrixConstants matrix = buildColorMatrix(frame,
                                                         desc.Format == DXGI_FORMAT_P010 || desc.Format == DXGI_FORMAT_P016,
                                                         hdr_output_active);
    context_->UpdateSubresource(color_matrix_buffer_.Get(), 0, nullptr, &matrix, 0, 0);
    ID3D11ShaderResourceView* srvs[] = {native_srv_y_.Get(), native_srv_uv_.Get()};
    context_->PSSetShader(nv12_pixel_shader_.Get(), nullptr, 0);
    context_->PSSetShaderResources(0, 2, srvs);
    context_->PSSetConstantBuffers(0, 1, color_matrix_buffer_.GetAddressOf());
    return true;
}

void D3D11VideoRenderer::Impl::appendRect(std::vector<ColorVertex>& vertices, int x, int y, int w, int h, Color color) const {
    const int window_width = std::max(1, width_.load());
    const int window_height = std::max(1, height_.load());
    if (w <= 0 || h <= 0) {
        return;
    }
    const float left = (static_cast<float>(x) / static_cast<float>(window_width)) * 2.0f - 1.0f;
    const float right = (static_cast<float>(x + w) / static_cast<float>(window_width)) * 2.0f - 1.0f;
    const float top = 1.0f - (static_cast<float>(y) / static_cast<float>(window_height)) * 2.0f;
    const float bottom = 1.0f - (static_cast<float>(y + h) / static_cast<float>(window_height)) * 2.0f;
    vertices.push_back({left, top, color.r, color.g, color.b, color.a});
    vertices.push_back({right, top, color.r, color.g, color.b, color.a});
    vertices.push_back({left, bottom, color.r, color.g, color.b, color.a});
    vertices.push_back({left, bottom, color.r, color.g, color.b, color.a});
    vertices.push_back({right, top, color.r, color.g, color.b, color.a});
    vertices.push_back({right, bottom, color.r, color.g, color.b, color.a});
}

D3D11VideoRenderer::Impl::ControlLayout D3D11VideoRenderer::Impl::computeControlLayout(int window_width, int window_height) const {
    const int safe_width = std::max(1, window_width);
    const int safe_height = std::max(1, window_height);
    ControlLayout layout{};
    layout.panel = {kControlPanelInset, std::max(0, safe_height - kControlPanelHeight - kControlPanelInset),
                    std::max(1, safe_width - (kControlPanelInset * 2)), kControlPanelHeight};
    const int track_y = layout.panel.y + (layout.panel.h - kBarHeight) / 2;
    const int volume_width = std::min(kVolumeBarWidth, std::max(56, layout.panel.w / 5));
    int progress_width = layout.panel.w - (kControlPadding * 2) - volume_width - kControlGap;
    progress_width = std::max(kMinProgressBarWidth, progress_width);
    layout.progress_track = {layout.panel.x + kControlPadding, track_y,
                             std::min(progress_width, std::max(1, layout.panel.w - (kControlPadding * 2))), kBarHeight};
    layout.volume_track = {layout.panel.x + layout.panel.w - kControlPadding - volume_width, track_y,
                           std::max(1, volume_width), kBarHeight};
    return layout;
}

void D3D11VideoRenderer::Impl::drawSubtitleLocked(const ControlLayout& layout) {
    if (!d2d_context_ || !dwrite_factory_ || !d2d_target_bitmap_) {
        return;
    }

    std::vector<subtitle::SubtitleItem> subtitle_items;
    {
        std::lock_guard<std::mutex> subtitle_lock(subtitle_mutex_);
        subtitle_items = subtitle_items_;
    }
    if (subtitle_items.empty()) {
        return;
    }

    std::stable_sort(subtitle_items.begin(), subtitle_items.end(), [](const subtitle::SubtitleItem& lhs, const subtitle::SubtitleItem& rhs) {
        if (lhs.layer != rhs.layer) {
            return lhs.layer < rhs.layer;
        }
        return lhs.index < rhs.index;
    });

    const int window_width = std::max(1, width_.load());
    const int window_height = std::max(1, height_.load());
    SDL_Rect video_rect{0, 0, window_width, window_height};
    if (current_frame_ && current_frame_->width > 0 && current_frame_->height > 0) {
        video_rect = computeRenderRect(window_width, window_height, current_frame_->width, current_frame_->height);
    }

    const float fallback_margin_y = std::max(18.0f, static_cast<float>(video_rect.h) * 0.05f);
    float bottom_limit = static_cast<float>(video_rect.y + video_rect.h) - fallback_margin_y;
    if (layout.panel.y > video_rect.y) {
        bottom_limit = std::min(bottom_limit, static_cast<float>(layout.panel.y) - fallback_margin_y);
    }
    const float top_limit = static_cast<float>(video_rect.y) + fallback_margin_y;
    if (bottom_limit <= top_limit) {
        return;
    }

    d2d_context_->SetTarget(d2d_target_bitmap_.Get());
    d2d_context_->SetTransform(D2D1::Matrix3x2F::Identity());
    d2d_context_->BeginDraw();
    D2DSubtitleResources resources;
    resources.target = d2d_context_.Get();
    resources.d2d_factory = d2d_factory_.Get();
    resources.dwrite_factory = dwrite_factory_.Get();
    resources.font_collection = subtitle_dwrite_font_collection_.Get();
    resources.background_brush = subtitle_background_brush_.Get();
    resources.bitmap_lookup = [this](const subtitle::SubtitleBitmap& bitmap) -> ID2D1Bitmap* { return getCachedSubtitleBitmap(bitmap); };
    D2DSubtitleArea area;
    area.video_rect = video_rect;
    area.top_limit = top_limit;
    area.bottom_limit = bottom_limit;
    area.clock_seconds = subtitle_clock_seconds_.load();
    paintD2DSubtitleItems(resources, subtitle_items, area);

    bool recreate_target = false;
    const HRESULT hr = d2d_context_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        recreate_target = true;
    } else if (FAILED(hr)) {
        LOG_WARNING("D2D subtitle draw failed: " << static_cast<long>(hr));
    }
    if (recreate_target) {
        createTextTarget();
    }
}
bool D3D11VideoRenderer::Impl::renderLocked() {
    if (device_lost_.load() || !initialized_ || !swap_chain_ || !render_target_view_ || minimized_.load()) {
        return false;
    }
    updateHdrPresentationLocked(frame_available_ ? current_frame_ : nullptr);
    if (!render_target_view_) {
        return false;
    }
    D3D11_VIEWPORT viewport{};
    viewport.Width = static_cast<float>(std::max(1, width_.load()));
    viewport.Height = static_cast<float>(std::max(1, height_.load()));
    viewport.MaxDepth = 1.0f;
    context_->RSSetViewports(1, &viewport);
    context_->OMSetRenderTargets(1, render_target_view_.GetAddressOf(), nullptr);
    const float clear_color[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    context_->ClearRenderTargetView(render_target_view_.Get(), clear_color);

    if (frame_available_ && current_frame_) {
        const SDL_Rect dst = computeRenderRect(width_.load(), height_.load(), current_frame_->width, current_frame_->height);
        const float left = (static_cast<float>(dst.x) / static_cast<float>(std::max(1, width_.load()))) * 2.0f - 1.0f;
        const float right = (static_cast<float>(dst.x + dst.w) / static_cast<float>(std::max(1, width_.load()))) * 2.0f - 1.0f;
        const float top = 1.0f - (static_cast<float>(dst.y) / static_cast<float>(std::max(1, height_.load()))) * 2.0f;
        const float bottom = 1.0f - (static_cast<float>(dst.y + dst.h) / static_cast<float>(std::max(1, height_.load()))) * 2.0f;
        const VideoVertex vertices[] = {{left, top, 0.0f, 0.0f}, {right, top, 1.0f, 0.0f}, {left, bottom, 0.0f, 1.0f},
                                        {left, bottom, 0.0f, 1.0f}, {right, top, 1.0f, 0.0f}, {right, bottom, 1.0f, 1.0f}};
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context_->Map(video_vertex_buffer_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, vertices, sizeof(vertices));
            context_->Unmap(video_vertex_buffer_.Get(), 0);
            const UINT stride = sizeof(VideoVertex);
            const UINT offset = 0;
            context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            context_->IASetInputLayout(video_input_layout_.Get());
            context_->IASetVertexBuffers(0, 1, video_vertex_buffer_.GetAddressOf(), &stride, &offset);
            context_->VSSetShader(video_vertex_shader_.Get(), nullptr, 0);
            context_->PSSetSamplers(0, 1, sampler_state_.GetAddressOf());
            const bool bound = current_frame_->format == AV_PIX_FMT_D3D11
                ? bindNativeFrameLocked(current_frame_, hdr_present_active_)
                : bindSoftwareFrameLocked(current_frame_, hdr_present_active_);
            if (bound) {
                context_->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
                context_->Draw(6, 0);
                ID3D11ShaderResourceView* null_srvs[] = {nullptr, nullptr, nullptr};
                context_->PSSetShaderResources(0, 3, null_srvs);
            }
        }
    }
    std::vector<ColorVertex> overlay_vertices;
    const ControlLayout layout = computeControlLayout(width_.load(), height_.load());
    double progress = 0.0;
    const double duration = overlay_duration_.load();
    if (duration > 0.0) {
        progress = overlay_position_.load() / duration;
    }
    float volume = overlay_volume_.load();
    const bool paused = overlay_paused_.load();
    {
        std::lock_guard<std::mutex> request_lock(request_mutex_);
        if (seek_preview_active_) {
            progress = seek_preview_ratio_;
        }
        if (dragging_volume_) {
            volume = requested_volume_;
        }
    }
    progress = clampRatio(progress);
    volume = clampVolume(volume);
    appendRect(overlay_vertices, layout.panel.x, layout.panel.y, layout.panel.w, layout.panel.h, {0.0f, 0.0f, 0.0f, 0.55f});
    appendRect(overlay_vertices, layout.progress_track.x, layout.progress_track.y, layout.progress_track.w, layout.progress_track.h,
               {0.33f, 0.33f, 0.33f, 0.9f});
    appendRect(overlay_vertices, layout.progress_track.x, layout.progress_track.y,
               std::max(1, static_cast<int>(std::lround(progress * static_cast<double>(layout.progress_track.w)))), layout.progress_track.h,
               {0.96f, 0.96f, 0.96f, 0.92f});
    appendRect(overlay_vertices, layout.volume_track.x, layout.volume_track.y, layout.volume_track.w, layout.volume_track.h,
               {0.33f, 0.33f, 0.33f, 0.9f});
    appendRect(overlay_vertices, layout.volume_track.x, layout.volume_track.y,
               std::max(1, static_cast<int>(std::lround(volume * static_cast<double>(layout.volume_track.w)))), layout.volume_track.h,
               {0.51f, 0.86f, 0.62f, 0.92f});
    if (paused) {
        appendRect(overlay_vertices, layout.panel.x + layout.panel.w / 2 - 6, layout.panel.y + 8, 12, 6,
                   {1.0f, 0.8f, 0.4f, 0.92f});
    }
    if (!overlay_vertices.empty() && ensureOverlayBuffer(overlay_vertices.size())) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context_->Map(overlay_vertex_buffer_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, overlay_vertices.data(), overlay_vertices.size() * sizeof(ColorVertex));
            context_->Unmap(overlay_vertex_buffer_.Get(), 0);
            const UINT stride = sizeof(ColorVertex);
            const UINT offset = 0;
            context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            context_->IASetInputLayout(color_input_layout_.Get());
            context_->IASetVertexBuffers(0, 1, overlay_vertex_buffer_.GetAddressOf(), &stride, &offset);
            context_->VSSetShader(color_vertex_shader_.Get(), nullptr, 0);
            context_->PSSetShader(color_pixel_shader_.Get(), nullptr, 0);
            context_->OMSetBlendState(alpha_blend_state_.Get(), nullptr, 0xFFFFFFFFu);
            context_->Draw(static_cast<UINT>(overlay_vertices.size()), 0);
            context_->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
        }
    }

    context_->OMSetRenderTargets(0, nullptr, nullptr);
    context_->Flush();
    drawSubtitleLocked(layout);

    const auto present_start = std::chrono::steady_clock::now();
    HRESULT hr = swap_chain_->Present(1, 0);
    const uint64_t presents = present_count_.fetch_add(1) + 1;
    updatePresentTiming(static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - present_start).count()));
    const bool forced = forced_device_lost_after_presents_ > 0 && presents >= forced_device_lost_after_presents_;
    if (forced) {
        hr = DXGI_ERROR_DEVICE_REMOVED;
    }
    if (FAILED(hr)) {
        present_failures_.fetch_add(1);
    }
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        const HRESULT removed_reason = forced ? DXGI_ERROR_DEVICE_REMOVED : device_->GetDeviceRemovedReason();
        std::ostringstream detail;
        detail << "Present hr=0x" << std::hex << std::uppercase << static_cast<unsigned long>(hr)
               << " removed_reason=0x" << static_cast<unsigned long>(removed_reason)
               << (forced ? " (forced by MVP_FORCE_RENDER_DEVICE_LOST)" : "");
        device_lost_detail_ = detail.str();
        device_lost_.store(true);
        LOG_ERROR("[D3D11渲染][设备丢失] 显卡设备已失效，停止绘制；" << device_lost_detail_
                  << "；已提交帧数=" << presents << "；结果=失败");
    }
    return SUCCEEDED(hr);
}

D3D11DiagnosticsSnapshot D3D11VideoRenderer::probeSystemDiagnostics() {
    return buildD3D11DiagnosticsSnapshot(createD3D11DeviceProbeContext());
}
bool D3D11VideoRenderer::init(const VideoRendererConfig& config) { return impl_->init(config); }
void D3D11VideoRenderer::close() { impl_->close(); }
void D3D11VideoRenderer::renderFrame(const core::VideoFrame& frame) { impl_->renderFrame(frame); }
void D3D11VideoRenderer::present() { impl_->present(); }
void D3D11VideoRenderer::clear() { impl_->clear(); }
void D3D11VideoRenderer::handleEvents() { impl_->handleEvents(); }
bool D3D11VideoRenderer::shouldQuit() const { return impl_->shouldQuit(); }
bool D3D11VideoRenderer::consumeTogglePauseRequest() { return impl_->consumeTogglePauseRequest(); }
bool D3D11VideoRenderer::consumeSeekRequest(double& normalized_position) { return impl_->consumeSeekRequest(normalized_position); }
bool D3D11VideoRenderer::consumeSeekDeltaRequest(double& delta_seconds) { return impl_->consumeSeekDeltaRequest(delta_seconds); }
bool D3D11VideoRenderer::consumeVolumeChangeRequest(float& volume) { return impl_->consumeVolumeChangeRequest(volume); }
bool D3D11VideoRenderer::consumeSpeedChangeRequest(double& speed_delta) { return impl_->consumeSpeedChangeRequest(speed_delta); }
bool D3D11VideoRenderer::consumeResetSpeedRequest() { return impl_->consumeResetSpeedRequest(); }
bool D3D11VideoRenderer::consumeToggleSubtitleRequest() { return impl_->consumeToggleSubtitleRequest(); }
bool D3D11VideoRenderer::consumeSetABRepeatStartRequest() { return impl_->consumeSetABRepeatStartRequest(); }
bool D3D11VideoRenderer::consumeSetABRepeatEndRequest() { return impl_->consumeSetABRepeatEndRequest(); }
bool D3D11VideoRenderer::consumeClearABRepeatRequest() { return impl_->consumeClearABRepeatRequest(); }
bool D3D11VideoRenderer::consumeScreenshotRequest() { return impl_->consumeScreenshotRequest(); }
bool D3D11VideoRenderer::consumeStepFrameBackwardRequest() { return impl_->consumeStepFrameBackwardRequest(); }
bool D3D11VideoRenderer::consumeStepFrameForwardRequest() { return impl_->consumeStepFrameForwardRequest(); }
bool D3D11VideoRenderer::consumePreviousSubtitleTrackRequest() { return impl_->consumePreviousSubtitleTrackRequest(); }
bool D3D11VideoRenderer::consumeNextSubtitleTrackRequest() { return impl_->consumeNextSubtitleTrackRequest(); }
bool D3D11VideoRenderer::consumeSubtitleDelayChangeRequest(double& delta_seconds) { return impl_->consumeSubtitleDelayChangeRequest(delta_seconds); }
bool D3D11VideoRenderer::consumeAudioDelayChangeRequest(double& delta_seconds) { return impl_->consumeAudioDelayChangeRequest(delta_seconds); }
bool D3D11VideoRenderer::consumeNextChapterRequest() { return impl_->consumeNextChapterRequest(); }
bool D3D11VideoRenderer::consumePreviousChapterRequest() { return impl_->consumePreviousChapterRequest(); }
bool D3D11VideoRenderer::consumeNextItemRequest() { return impl_->consumeNextItemRequest(); }
bool D3D11VideoRenderer::consumePreviousItemRequest() { return impl_->consumePreviousItemRequest(); }
bool D3D11VideoRenderer::consumeOpenFileRequest(std::string& path) { return impl_->consumeOpenFileRequest(path); }
void D3D11VideoRenderer::setOverlayState(double position, double duration, float volume, bool paused) { impl_->setOverlayState(position, duration, volume, paused); }
void D3D11VideoRenderer::setSubtitleClock(double subtitle_time_seconds) { impl_->setSubtitleClock(subtitle_time_seconds); }
void D3D11VideoRenderer::setSubtitleText(const std::string& text) { impl_->setSubtitleText(text); }
void D3D11VideoRenderer::setSubtitleItems(const std::vector<subtitle::SubtitleItem>& items) { impl_->setSubtitleItems(items); }
void D3D11VideoRenderer::setHotkeyManager(const input::HotkeyManager& hotkey_manager) { impl_->setHotkeyManager(hotkey_manager); }
RendererDiagnostics D3D11VideoRenderer::getDiagnostics() const { return impl_->getDiagnostics(); }
void D3D11VideoRenderer::resetDiagnostics() { impl_->resetDiagnostics(); }
bool D3D11VideoRenderer::supportsNativeFrameFormat(AVPixelFormat format) const { return impl_->supportsNativeFrameFormat(format); }
NativeDeviceView D3D11VideoRenderer::nativeDeviceView() const { return impl_->nativeDeviceView(); }
bool D3D11VideoRenderer::deviceLost(std::string* detail) const { return impl_->deviceLost(detail); }
const char* D3D11VideoRenderer::rendererBackendName() const { return "D3D11"; }

}  // namespace vp::render
