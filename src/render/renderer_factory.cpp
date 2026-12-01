#include "render/renderer_factory.h"

#include <algorithm>

#if defined(MVP_HAVE_D3D11_RENDERER) && MVP_HAVE_D3D11_RENDERER
#include "render/d3d11_video_renderer.h"
#endif
#if defined(MVP_HAVE_OPENGL_RENDERER) && MVP_HAVE_OPENGL_RENDERER
#include "render/opengl_video_renderer.h"
#endif
#if defined(MVP_HAVE_SOFTWARE_SDL_RENDERER) && MVP_HAVE_SOFTWARE_SDL_RENDERER
#include "render/sdl_video_renderer.h"
#endif
#if defined(MVP_HAVE_VULKAN_RENDERER) && MVP_HAVE_VULKAN_RENDERER
#include "render/vulkan_video_renderer.h"
#endif

namespace vp::render {

namespace {

template <typename Renderer>
VideoRendererPtr createRenderer() {
    return std::make_unique<Renderer>();
}

struct RendererDescriptor {
    VideoRendererType type;
    const char* name;
    VideoRendererPtr (*create)();
};

const RendererDescriptor renderer_descriptors[]{
    {VideoRendererType::Auto, "Auto", nullptr},
#if defined(MVP_HAVE_SOFTWARE_SDL_RENDERER) && MVP_HAVE_SOFTWARE_SDL_RENDERER
    {VideoRendererType::SoftwareSDL, "SoftwareSDL", &createRenderer<SdlVideoRenderer>},
#else
    {VideoRendererType::SoftwareSDL, "SoftwareSDL", nullptr},
#endif
#if defined(MVP_HAVE_D3D11_RENDERER) && MVP_HAVE_D3D11_RENDERER
    {VideoRendererType::D3D11, "D3D11", &createRenderer<D3D11VideoRenderer>},
#else
    {VideoRendererType::D3D11, "D3D11", nullptr},
#endif
#if defined(MVP_HAVE_OPENGL_RENDERER) && MVP_HAVE_OPENGL_RENDERER
    {VideoRendererType::OpenGL, "OpenGL", &createRenderer<OpenGLVideoRenderer>},
#else
    {VideoRendererType::OpenGL, "OpenGL", nullptr},
#endif
#if defined(MVP_HAVE_VULKAN_RENDERER) && MVP_HAVE_VULKAN_RENDERER
    {VideoRendererType::Vulkan, "Vulkan", &createRenderer<VulkanVideoRenderer>},
#else
    {VideoRendererType::Vulkan, "Vulkan", nullptr},
#endif
};

const RendererDescriptor* findDescriptor(VideoRendererType type) {
    for (const auto& descriptor : renderer_descriptors) {
        if (descriptor.type == type) {
            return &descriptor;
        }
    }
    return nullptr;
}

}

bool RendererFactory::isSupported(VideoRendererType type, const platform::PlatformCapabilities& capabilities) {
    return std::any_of(capabilities.renderer_support.begin(),
                       capabilities.renderer_support.end(),
                       [type](const platform::RendererSupport& support) {
                           return support.type == type && support.compiled_in && support.runtime_available;
                       });
}

const char* RendererFactory::rendererName(VideoRendererType type) {
    const auto* descriptor = findDescriptor(type);
    return descriptor ? descriptor->name : "Unknown";
}

VideoRendererPtr RendererFactory::create(VideoRendererType type) {
    VideoRendererType final_type = type;
    if (final_type == VideoRendererType::Auto) {
        final_type = VideoRendererType::SoftwareSDL;
    }

        const auto* descriptor = findDescriptor(final_type);
        return descriptor && descriptor->create ? descriptor->create() : nullptr;
}

}  // namespace vp::render
