// OpenGLVideoRenderer: diagnostics and native D3D11/WGL interop.
#include "opengl_video_renderer_impl.h"

namespace vp::render {

RendererDiagnostics OpenGLVideoRenderer::Impl::getDiagnostics() const {
    RendererDiagnostics diagnostics;
    diagnostics.display_copy.frames = frame_copy_frames_.load();
    diagnostics.display_copy.bytes = frame_copy_bytes_.load();
    diagnostics.display_copy.time_us_total = frame_copy_time_us_total_.load();
    diagnostics.display_copy.time_us_max = frame_copy_time_us_max_.load();
#if defined(_WIN32)
    diagnostics.opengl.native_interop_active = native_startup_allowed_.load() && !native_session_disabled_.load();
    diagnostics.opengl.native_interop_startup_disabled = native_diagnostics_.native_direct_startup_disabled;
    diagnostics.opengl.native_interop_disable_rule = native_diagnostics_.native_direct_disable_rule;
#endif
    diagnostics.opengl.native_interop_frames = native_interop_frames_.load();
    diagnostics.opengl.native_interop_disable_events = native_interop_disable_events_.load();
    diagnostics.opengl.present_wait_timeouts = present_wait_timeouts_.load();
    diagnostics.opengl.present_mode_requested = openGLPresentModeName(present_mode_requested_);
    diagnostics.opengl.present_mode_active = present_mode_active_;
    diagnostics.opengl.hdr_bridge_requested = hdr_bridge_requested_.load();
    diagnostics.opengl.hdr_bridge_active = hdr_bridge_active_.load();
    diagnostics.opengl.hdr_bridge_mode = openGLHdrBridgeModeName(hdr_bridge_mode_);
    diagnostics.opengl.hdr_bridge_decision =
        openGLHdrBridgeDecisionName(static_cast<OpenGLHdrBridgeDecision>(hdr_bridge_decision_.load()));
    diagnostics.opengl.output_lut_configured = output_lut_configured_.load();
    diagnostics.opengl.output_lut_active = output_lut_active_.load();
    diagnostics.opengl.output_lut_size = output_lut_size_.load();
    diagnostics.opengl.output_lut_reload_count = output_lut_reload_count_.load();
    diagnostics.opengl.output_display_index = output_display_index_.load();
    diagnostics.opengl.output_icc_profile_available = output_icc_profile_available_.load();
    {
        std::lock_guard<std::mutex> lock(output_color_mutex_);
        diagnostics.opengl.output_lut_path = output_lut_path_.empty() ? std::string("none") : output_lut_path_;
        diagnostics.opengl.output_lut_error = output_lut_error_.empty() ? std::string("none") : output_lut_error_;
        diagnostics.opengl.output_lut_source = output_lut_source_;
        diagnostics.opengl.output_display_name = output_display_name_;
        diagnostics.opengl.output_display_device_name = output_display_device_name_;
        diagnostics.opengl.output_icc_profile_source = output_icc_profile_source_;
        diagnostics.opengl.output_icc_profile_path = output_icc_profile_path_.empty() ? std::string("none") : output_icc_profile_path_;
        diagnostics.opengl.output_icc_profile_description = output_icc_profile_description_;
        diagnostics.opengl.output_binding_error = output_binding_error_.empty() ? std::string("none") : output_binding_error_;
    }
    return diagnostics;
}

void OpenGLVideoRenderer::Impl::resetDiagnostics() {
    frame_copy_frames_.store(0);
    frame_copy_bytes_.store(0);
    frame_copy_time_us_total_.store(0);
    frame_copy_time_us_max_.store(0);
    native_interop_frames_.store(0);
    native_interop_disable_events_.store(0);
    present_wait_timeouts_.store(0);
    hdr_bridge_requested_.store(false);
    hdr_bridge_active_.store(false);
    hdr_bridge_decision_.store(static_cast<int>(OpenGLHdrBridgeDecision::NotEvaluated));
    output_lut_active_.store(false);
    output_lut_reload_count_.store(0);
}

bool OpenGLVideoRenderer::Impl::supportsNativeFrameFormat(AVPixelFormat format) const {
#if defined(_WIN32)
    return format == AV_PIX_FMT_D3D11 && native_d3d_device_ != nullptr && native_startup_allowed_.load() && !native_session_disabled_.load();
#else
    (void)format;
    return false;
#endif
}

bool OpenGLVideoRenderer::Impl::supportsDirectFrameFormat(AVPixelFormat format) const {
    return format == AV_PIX_FMT_YUV420P || format == AV_PIX_FMT_NV12 ||
           format == AV_PIX_FMT_P010LE || format == AV_PIX_FMT_P016LE;
}

NativeDeviceView OpenGLVideoRenderer::Impl::nativeDeviceView() const {
#if defined(_WIN32)
    if (native_d3d_device_) {
        return {NativeDeviceKind::D3D11, native_d3d_device_.Get()};
    }
#endif
    return {};
}

#if defined(_WIN32)
bool OpenGLVideoRenderer::Impl::loadWglInteropFunctions() {
    wgl_dx_open_device_nv_ = reinterpret_cast<PFNWGLDXOPENDEVICENVPROC>(SDL_GL_GetProcAddress("wglDXOpenDeviceNV"));
    wgl_dx_close_device_nv_ = reinterpret_cast<PFNWGLDXCLOSEDEVICENVPROC>(SDL_GL_GetProcAddress("wglDXCloseDeviceNV"));
    wgl_dx_register_object_nv_ = reinterpret_cast<PFNWGLDXREGISTEROBJECTNVPROC>(SDL_GL_GetProcAddress("wglDXRegisterObjectNV"));
    wgl_dx_unregister_object_nv_ = reinterpret_cast<PFNWGLDXUNREGISTEROBJECTNVPROC>(SDL_GL_GetProcAddress("wglDXUnregisterObjectNV"));
    wgl_dx_lock_objects_nv_ = reinterpret_cast<PFNWGLDXLOCKOBJECTSNVPROC>(SDL_GL_GetProcAddress("wglDXLockObjectsNV"));
    wgl_dx_unlock_objects_nv_ = reinterpret_cast<PFNWGLDXUNLOCKOBJECTSNVPROC>(SDL_GL_GetProcAddress("wglDXUnlockObjectsNV"));
    return wgl_dx_open_device_nv_ && wgl_dx_close_device_nv_ && wgl_dx_register_object_nv_ &&
           wgl_dx_unregister_object_nv_ && wgl_dx_lock_objects_nv_ && wgl_dx_unlock_objects_nv_;
}

bool OpenGLVideoRenderer::Impl::createNativeD3DDevice() {
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#if defined(DEBUG_MODE)
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    const D3D_FEATURE_LEVEL requested_levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL feature_level = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                                   requested_levels, 2u, D3D11_SDK_VERSION,
                                   native_d3d_device_.GetAddressOf(), &feature_level,
                                   native_d3d_context_.GetAddressOf());
#if defined(DEBUG_MODE)
    if (FAILED(hr)) {
        flags &= ~D3D11_CREATE_DEVICE_DEBUG;
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                               requested_levels, 2u, D3D11_SDK_VERSION,
                               native_d3d_device_.ReleaseAndGetAddressOf(), &feature_level,
                               native_d3d_context_.ReleaseAndGetAddressOf());
    }
#endif
    if (FAILED(hr) || !native_d3d_device_ || !native_d3d_context_) {
        LOG_WARNING("OpenGL native D3D11 device creation failed: hr=" << static_cast<long>(hr));
        return false;
    }
    if (FAILED(native_d3d_device_.As(&native_d3d_device3_)) || !native_d3d_device3_) {
        LOG_WARNING("OpenGL native D3D11 interop requires ID3D11Device3 support");
        return false;
    }
    ComPtr<ID3D11Multithread> multithread;
    if (FAILED(native_d3d_context_.As(&multithread)) || !multithread) {
        LOG_WARNING("OpenGL native D3D11 interop requires ID3D11Multithread support");
        return false;
    }
    multithread->SetMultithreadProtected(TRUE);
    D3D11_SAMPLER_DESC sampler_desc{};
    sampler_desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler_desc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler_desc.MaxLOD = D3D11_FLOAT32_MAX;
    return SUCCEEDED(native_d3d_device_->CreateSamplerState(&sampler_desc, native_sampler_state_.GetAddressOf()));
}

bool OpenGLVideoRenderer::Impl::createNativeD3DShaders() {
    static const char* kVideoVs = R"(
struct VSIn { float2 pos : POSITION; float2 uv : TEXCOORD0; };
struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
VSOut main(VSIn input) { VSOut output; output.pos = float4(input.pos, 0.0, 1.0); output.uv = input.uv; return output; }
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

float decodeHlgComponent(float value) {
    return value <= 0.5 ? (value * value) / 3.0 : (exp((value - 0.55991073) / 0.17883277) + 0.28466892) / 12.0;
}

float3 decodeHlg(float3 value) {
    return float3(decodeHlgComponent(value.x), decodeHlgComponent(value.y), decodeHlgComponent(value.z));
}

float3 bt2020ToBt709(float3 value) {
    return float3(
        dot(value, float3(1.6605, -0.5876, -0.0728)),
        dot(value, float3(-0.1246, 1.1329, -0.0083)),
        dot(value, float3(-0.0182, -0.1006, 1.1187)));
}

float3 postProcessRgb(float3 encodedRgb) {
    int transferMode = (int)(colorConfig0.x + 0.5);
    int gamutMode = (int)(colorConfig0.y + 0.5);
    int hdrOutputMode = (int)(colorConfig0.z + 0.5);
    float3 working = max(encodedRgb, float3(0.0, 0.0, 0.0));
    bool linearized = false;
    if (transferMode == 1) {
        working = decodePq(working) * (10000.0 / 203.0);
        linearized = true;
    } else if (transferMode == 2) {
        working = decodeHlg(working) * (1000.0 / 203.0);
        linearized = true;
    }
    if (transferMode != 0 && hdrOutputMode == 1) {
        return saturate(max(encodedRgb, float3(0.0, 0.0, 0.0)));
    }
    if (gamutMode == 1) {
        if (!linearized) {
            working = decodeGamma22(working);
            linearized = true;
        }
        working = max(bt2020ToBt709(working), float3(0.0, 0.0, 0.0));
    }
    if (transferMode != 0) {
        if (!linearized) {
            working = decodeGamma22(working);
            linearized = true;
        }
        working = working / (float3(1.0, 1.0, 1.0) + working);
    }
    return linearized ? saturate(encodeGamma22(working)) : saturate(working);
}

float4 main(PSIn input) : SV_Target {
    float y = texY.Sample(samp, input.uv).r;
    float2 uv = texUV.Sample(samp, input.uv).rg;
    float3 rgb = float3(dot(float4(y, uv.x, uv.y, 1.0), coeffR), dot(float4(y, uv.x, uv.y, 1.0), coeffG), dot(float4(y, uv.x, uv.y, 1.0), coeffB));
    return float4(postProcessRgb(rgb), 1.0);
}
)";
    ComPtr<ID3DBlob> blob;
    if (FAILED(compileD3DShader(kVideoVs, "main", "vs_4_0", blob)) ||
        FAILED(native_d3d_device_->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr,
                                                      native_video_vertex_shader_.GetAddressOf()))) return false;
    const D3D11_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    if (FAILED(native_d3d_device_->CreateInputLayout(layout, 2, blob->GetBufferPointer(), blob->GetBufferSize(), native_video_input_layout_.GetAddressOf()))) return false;
    if (FAILED(compileD3DShader(kNv12Ps, "main", "ps_4_0", blob)) ||
        FAILED(native_d3d_device_->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, native_nv12_pixel_shader_.GetAddressOf()))) return false;

    const NativeVideoVertex vertices[] = {
        {-1.0f, -1.0f, 0.0f, 1.0f}, {-1.0f,  1.0f, 0.0f, 0.0f}, { 1.0f, -1.0f, 1.0f, 1.0f},
        { 1.0f, -1.0f, 1.0f, 1.0f}, {-1.0f,  1.0f, 0.0f, 0.0f}, { 1.0f,  1.0f, 1.0f, 0.0f},
    };
    D3D11_BUFFER_DESC vertex_desc{};
    vertex_desc.ByteWidth = sizeof(vertices);
    vertex_desc.Usage = D3D11_USAGE_IMMUTABLE;
    vertex_desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vertex_data{}; vertex_data.pSysMem = vertices;
    if (FAILED(native_d3d_device_->CreateBuffer(&vertex_desc, &vertex_data, native_video_vertex_buffer_.GetAddressOf()))) return false;
    D3D11_BUFFER_DESC constant_desc{};
    constant_desc.ByteWidth = sizeof(ColorMatrixConstants);
    constant_desc.Usage = D3D11_USAGE_DEFAULT;
    constant_desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    return SUCCEEDED(native_d3d_device_->CreateBuffer(&constant_desc, nullptr, native_color_matrix_buffer_.GetAddressOf()));
}

bool OpenGLVideoRenderer::Impl::ensureNativeSourceViewsLocked(ID3D11Texture2D* texture, intptr_t index, DXGI_FORMAT format) {
    if (!native_d3d_device3_ || !texture) return false;
    if (texture == native_source_texture_ptr_ && index == native_source_index_ && format == native_source_format_ && native_srv_y_ && native_srv_uv_) return true;
    native_srv_y_.Reset(); native_srv_uv_.Reset();
    native_source_texture_ptr_ = texture; native_source_index_ = index; native_source_format_ = format;

    D3D11_TEXTURE2D_DESC texture_desc{}; texture->GetDesc(&texture_desc);
    const UINT first_slice = texture_desc.ArraySize > 1 ? static_cast<UINT>(std::max<intptr_t>(0, index)) : 0;
    const bool high_bit_depth = format == DXGI_FORMAT_P010 || format == DXGI_FORMAT_P016;
    const DXGI_FORMAT y_format = high_bit_depth ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
    const DXGI_FORMAT uv_format = high_bit_depth ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM;

    D3D11_SHADER_RESOURCE_VIEW_DESC1 y_desc{}; y_desc.Format = y_format;
    if (texture_desc.ArraySize > 1) {
        y_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        y_desc.Texture2DArray.MostDetailedMip = 0; y_desc.Texture2DArray.MipLevels = 1;
        y_desc.Texture2DArray.FirstArraySlice = first_slice; y_desc.Texture2DArray.ArraySize = 1; y_desc.Texture2DArray.PlaneSlice = 0;
    } else {
        y_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        y_desc.Texture2D.MostDetailedMip = 0; y_desc.Texture2D.MipLevels = 1; y_desc.Texture2D.PlaneSlice = 0;
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC1 uv_desc = y_desc; uv_desc.Format = uv_format;
    if (texture_desc.ArraySize > 1) uv_desc.Texture2DArray.PlaneSlice = 1;
    else uv_desc.Texture2D.PlaneSlice = 1;

    const HRESULT y_plane_hr = native_d3d_device3_->CreateShaderResourceView1(texture, &y_desc, native_srv_y_.GetAddressOf());
    if (FAILED(y_plane_hr)) { disableNativeInterop("CreateShaderResourceView1 for Y plane failed", &texture_desc, index, y_plane_hr, S_OK); return false; }
    const HRESULT uv_plane_hr = native_d3d_device3_->CreateShaderResourceView1(texture, &uv_desc, native_srv_uv_.GetAddressOf());
    if (FAILED(uv_plane_hr)) { disableNativeInterop("CreateShaderResourceView1 for UV plane failed", &texture_desc, index, y_plane_hr, uv_plane_hr); return false; }
    return true;
}

void OpenGLVideoRenderer::Impl::resetNativeInteropTarget() {
    if (interop_object_handle_ && interop_device_handle_ && wgl_dx_unregister_object_nv_) {
        if (interop_object_locked_ && wgl_dx_unlock_objects_nv_) {
            HANDLE object_handle = interop_object_handle_;
            wgl_dx_unlock_objects_nv_(interop_device_handle_, 1, &object_handle);
            interop_object_locked_ = false;
        }
        wgl_dx_unregister_object_nv_(interop_device_handle_, interop_object_handle_);
        interop_object_handle_ = nullptr;
    }
    if (native_gl_texture_ != 0) { glDeleteTextures(1, &native_gl_texture_); native_gl_texture_ = 0; }
    native_output_rtv_.Reset();
    native_output_texture_.Reset();
    native_output_width_ = native_output_height_ = 0;
}

bool OpenGLVideoRenderer::Impl::ensureNativeInteropTarget(int width, int height) {
    const int safe_width = std::max(1, width);
    const int safe_height = std::max(1, height);
    if (native_output_texture_ && native_output_rtv_ && interop_object_handle_ &&
        native_output_width_ == safe_width && native_output_height_ == safe_height && native_gl_texture_ != 0) return true;

    resetNativeInteropTarget();
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(safe_width); desc.Height = static_cast<UINT>(safe_height);
    desc.MipLevels = 1; desc.ArraySize = 1; desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT; desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(native_d3d_device_->CreateTexture2D(&desc, nullptr, native_output_texture_.GetAddressOf())) ||
        FAILED(native_d3d_device_->CreateRenderTargetView(native_output_texture_.Get(), nullptr, native_output_rtv_.GetAddressOf()))) return false;

    glGenTextures(1, &native_gl_texture_);
    if (native_gl_texture_ == 0) return false;
    glBindTexture(GL_TEXTURE_2D, native_gl_texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, safe_width, safe_height, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);

    interop_object_handle_ = wgl_dx_register_object_nv_(interop_device_handle_, native_output_texture_.Get(), native_gl_texture_, GL_TEXTURE_2D, WGL_ACCESS_READ_ONLY_NV);
    if (!interop_object_handle_) { resetNativeInteropTarget(); return false; }
    native_output_width_ = safe_width; native_output_height_ = safe_height;
    return true;
}

void OpenGLVideoRenderer::Impl::disableNativeInterop(const char* reason, const D3D11_TEXTURE2D_DESC* texture_desc, intptr_t texture_index, HRESULT y_plane_hr, HRESULT uv_plane_hr) {
    resetNativeInteropTarget(); native_srv_y_.Reset(); native_srv_uv_.Reset(); native_source_texture_ptr_ = nullptr;
    native_source_index_ = 0; native_source_format_ = DXGI_FORMAT_UNKNOWN;
    if (native_session_disabled_.exchange(true)) return;
    native_interop_disable_events_.fetch_add(1);
    LOG_WARNING("OpenGL native D3D11 interop disabled for current session: " << reason
                << " texture_format=" << (texture_desc ? static_cast<int>(texture_desc->Format) : -1)
                << " array_size=" << (texture_desc ? texture_desc->ArraySize : 0)
                << " bind_flags=" << (texture_desc ? texture_desc->BindFlags : 0)
                << " misc_flags=" << (texture_desc ? texture_desc->MiscFlags : 0)
                << " texture_index=" << texture_index
                << " y_plane_hr=" << static_cast<long>(y_plane_hr)
                << " uv_plane_hr=" << static_cast<long>(uv_plane_hr)
                << " fallback=copyback-to-software");
}

bool OpenGLVideoRenderer::Impl::updateNativeGlTexture(const AVFrame* frame, bool hdr_bridge_active) {
    if (!frame || !native_d3d_device_ || !native_d3d_context_ || !interop_device_handle_ || native_session_disabled_.load()) return false;
    if (frame->format != AV_PIX_FMT_D3D11 || !frame->data[0]) return false;
    auto* texture = reinterpret_cast<ID3D11Texture2D*>(frame->data[0]);
    const intptr_t index = reinterpret_cast<intptr_t>(frame->data[1]);
    D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
    const bool supported = desc.Format == DXGI_FORMAT_NV12 || desc.Format == DXGI_FORMAT_P010 || desc.Format == DXGI_FORMAT_P016;
    if (!supported) { disableNativeInterop("decoder surface format is not supported for OpenGL interop", &desc, index, S_OK, S_OK); return false; }
    if (!ensureNativeSourceViewsLocked(texture, index, desc.Format)) return false;
    if (!ensureNativeInteropTarget(frame->width, frame->height)) { disableNativeInterop("failed to allocate/register OpenGL interop target", &desc, index, S_OK, S_OK); return false; }

    if (interop_object_locked_) {
        HANDLE object_handle = interop_object_handle_;
        if (!wgl_dx_unlock_objects_nv_(interop_device_handle_, 1, &object_handle)) {
            disableNativeInterop("wglDXUnlockObjectsNV failed before D3D11 render", &desc, index, S_OK, S_OK); return false;
        }
        interop_object_locked_ = false;
    }

    D3D11_VIEWPORT viewport{}; viewport.Width = static_cast<float>(std::max(1, frame->width)); viewport.Height = static_cast<float>(std::max(1, frame->height)); viewport.MinDepth = 0.0f; viewport.MaxDepth = 1.0f;
    native_d3d_context_->RSSetViewports(1, &viewport);
    const UINT stride = sizeof(NativeVideoVertex); const UINT offset = 0;
    native_d3d_context_->IASetInputLayout(native_video_input_layout_.Get());
    native_d3d_context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    native_d3d_context_->IASetVertexBuffers(0, 1, native_video_vertex_buffer_.GetAddressOf(), &stride, &offset);
    native_d3d_context_->VSSetShader(native_video_vertex_shader_.Get(), nullptr, 0);
    native_d3d_context_->PSSetShader(native_nv12_pixel_shader_.Get(), nullptr, 0);
    native_d3d_context_->PSSetSamplers(0, 1, native_sampler_state_.GetAddressOf());
    const ColorMatrixConstants matrix = buildNativeColorMatrix(frame,
                                                               desc.Format == DXGI_FORMAT_P010 || desc.Format == DXGI_FORMAT_P016,
                                                               hdr_bridge_active);
    native_d3d_context_->UpdateSubresource(native_color_matrix_buffer_.Get(), 0, nullptr, &matrix, 0, 0);
    native_d3d_context_->PSSetConstantBuffers(0, 1, native_color_matrix_buffer_.GetAddressOf());
    ID3D11RenderTargetView* rtvs[] = {native_output_rtv_.Get()};
    native_d3d_context_->OMSetRenderTargets(1, rtvs, nullptr);
    const float clear_color[4] = {0.0f, 0.0f, 0.0f, 1.0f}; native_d3d_context_->ClearRenderTargetView(native_output_rtv_.Get(), clear_color);
    ID3D11ShaderResourceView* srvs[] = {native_srv_y_.Get(), native_srv_uv_.Get()};
    native_d3d_context_->PSSetShaderResources(0, 2, srvs);
    native_d3d_context_->Draw(6, 0);
    ID3D11ShaderResourceView* null_srvs[] = {nullptr, nullptr}; native_d3d_context_->PSSetShaderResources(0, 2, null_srvs);
    native_d3d_context_->OMSetRenderTargets(0, nullptr, nullptr);

    HANDLE object_handle = interop_object_handle_;
    if (!wgl_dx_lock_objects_nv_(interop_device_handle_, 1, &object_handle)) { disableNativeInterop("wglDXLockObjectsNV failed after D3D11 render", &desc, index, S_OK, S_OK); return false; }
    interop_object_locked_ = true;
    return true;
}

bool OpenGLVideoRenderer::Impl::initializeNativeInterop() {
    native_override_mode_ = readOpenGLNativeInteropOverride();
    native_diagnostics_ = probeOpenGLDiagnosticsWithCurrentContext(native_override_mode_);
    logOpenGLStartupDiagnostics(native_diagnostics_);

    if (!native_diagnostics_.native_direct_allowed) {
        native_startup_allowed_.store(false);
        LOG_WARNING("OpenGL native D3D11 interop startup disabled: rule=" << native_diagnostics_.native_direct_disable_rule
                    << " reason=\"" << native_diagnostics_.native_direct_disable_reason << "\" fallback=copyback-to-software");
        return false;
    }
    if (!loadWglInteropFunctions()) {
        native_startup_allowed_.store(false);
        LOG_WARNING("OpenGL native D3D11 interop unavailable after diagnostics probe: missing WGL_NV_DX_interop entry points, gl_renderer=\"" << gl_renderer_
                    << "\" fallback=copyback-to-software");
        return false;
    }
    if (!createNativeD3DDevice() || !createNativeD3DShaders()) { destroyNativeInterop(); return false; }
    interop_device_handle_ = wgl_dx_open_device_nv_(native_d3d_device_.Get());
    if (!interop_device_handle_) {
        LOG_WARNING("OpenGL native D3D11 interop device open failed; d3d_adapter=\"" << native_diagnostics_.d3d11.adapter_name
                    << "\" gl_renderer=\"" << gl_renderer_ << "\" likely adapter/driver interop mismatch, fallback=copyback-to-software");
        destroyNativeInterop();
        return false;
    }
    native_startup_allowed_.store(true); native_session_disabled_.store(false);
    LOG_INFO("OpenGL native D3D11 interop enabled for AV_PIX_FMT_D3D11 surfaces");
    return true;
}

void OpenGLVideoRenderer::Impl::destroyNativeInterop() {
    resetNativeInteropTarget();
    native_srv_y_.Reset(); native_srv_uv_.Reset(); native_source_texture_ptr_ = nullptr; native_source_index_ = 0; native_source_format_ = DXGI_FORMAT_UNKNOWN;
    native_sampler_state_.Reset(); native_color_matrix_buffer_.Reset(); native_video_vertex_buffer_.Reset(); native_video_input_layout_.Reset(); native_nv12_pixel_shader_.Reset(); native_video_vertex_shader_.Reset();
    if (interop_device_handle_ && wgl_dx_close_device_nv_) wgl_dx_close_device_nv_(interop_device_handle_);
    interop_device_handle_ = nullptr;
    wgl_dx_open_device_nv_ = nullptr; wgl_dx_close_device_nv_ = nullptr; wgl_dx_register_object_nv_ = nullptr; wgl_dx_unregister_object_nv_ = nullptr; wgl_dx_lock_objects_nv_ = nullptr; wgl_dx_unlock_objects_nv_ = nullptr;
    native_d3d_context_.Reset(); native_d3d_device3_.Reset(); native_d3d_device_.Reset();
    native_startup_allowed_.store(false); native_session_disabled_.store(false);
}
#endif

}  // namespace vp::render
