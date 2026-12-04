#include "decoder/decoder_factory.h"

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <unordered_set>

namespace vp::decoder {

namespace {

struct DecoderBackendDescriptor {
    DecoderBackend backend;
    const char* name;
    std::initializer_list<const char*> codecs;
};

const DecoderBackendDescriptor kDecoderDescriptors[] = {
    {DecoderBackend::Software, "Software", {"h264", "hevc", "vp9", "av1", "aac", "mp3", "opus"}},
    {DecoderBackend::CUDA, "CUDA", {}},
    {DecoderBackend::D3D11VA, "D3D11VA", {"h264", "hevc", "vp9", "av1"}},
    {DecoderBackend::DXVA2, "DXVA2", {"h264", "hevc", "vp9"}},
    {DecoderBackend::VAAPI, "VAAPI", {"h264", "hevc", "vp9", "av1"}},
    {DecoderBackend::VideoToolbox, "VideoToolbox", {"h264", "hevc", "vp9"}},
};

const DecoderBackendDescriptor* findDescriptor(DecoderBackend backend) {
    for (const DecoderBackendDescriptor& descriptor : kDecoderDescriptors) {
        if (descriptor.backend == backend) {
            return &descriptor;
        }
    }
    return nullptr;
}

std::string toLowerAscii(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return text;
}

bool supportsCodec(const DecoderCapability& capability, const std::string& codec_name) {
    return std::any_of(capability.supported_codecs.begin(),
                       capability.supported_codecs.end(),
                       [&codec_name](const std::string& candidate) {
                           return candidate == codec_name;
                       });
}

bool isBackendRuntimeAvailable(const platform::PlatformCapabilities& capabilities, DecoderBackend backend) {
    return std::any_of(capabilities.decoder_support.begin(),
                       capabilities.decoder_support.end(),
                       [backend](const platform::DecoderBackendSupport& support) {
                           return support.backend == backend && support.compiled_in && support.runtime_available;
                       });
}

}  // namespace

std::vector<DecoderCapability> DecoderFactory::probeCapabilities(const platform::PlatformCapabilities& capabilities) {
    std::vector<DecoderCapability> result;
    result.reserve(capabilities.decoder_support.size());

    for (const platform::DecoderBackendSupport& support : capabilities.decoder_support) {
        if (!support.compiled_in || !support.runtime_available) {
            continue;
        }

        DecoderCapability capability{};
        capability.backend = support.backend;
        capability.hardware_accelerated = support.hardware_accelerated;
        capability.priority = support.default_priority;

        if (const DecoderBackendDescriptor* descriptor = findDescriptor(support.backend)) {
            capability.supported_codecs.assign(descriptor->codecs.begin(), descriptor->codecs.end());
        }

        result.push_back(std::move(capability));
    }

    std::sort(result.begin(), result.end(), [](const DecoderCapability& lhs, const DecoderCapability& rhs) {
        return lhs.priority > rhs.priority;
    });
    return result;
}

std::vector<DecoderBackend> DecoderFactory::selectBackendOrder(const DecoderSelectionContext& context) {
    const std::string normalized_codec_name = toLowerAscii(context.codec_name);
    const std::vector<DecoderCapability> capabilities = probeCapabilities(context.platform_capabilities);

    std::vector<DecoderCapability> candidates;
    candidates.reserve(capabilities.size());
    for (const DecoderCapability& capability : capabilities) {
        if (!supportsCodec(capability, normalized_codec_name)) {
            continue;
        }
        if (!context.prefer_hardware && capability.hardware_accelerated) {
            continue;
        }
        candidates.push_back(capability);
    }
    std::sort(candidates.begin(), candidates.end(), [](const DecoderCapability& lhs, const DecoderCapability& rhs) {
        return lhs.priority > rhs.priority;
    });

    std::vector<DecoderBackend> order;
    order.reserve(candidates.size() + 1);
    std::unordered_set<int> seen;

    for (const DecoderCapability& capability : candidates) {
        const int key = static_cast<int>(capability.backend);
        if (seen.insert(key).second) {
            order.push_back(capability.backend);
        }
    }

    // Keep software decode as mandatory fallback in all contexts.
    const int software_key = static_cast<int>(DecoderBackend::Software);
    if (seen.find(software_key) == seen.end() &&
        isBackendRuntimeAvailable(context.platform_capabilities, DecoderBackend::Software)) {
        order.push_back(DecoderBackend::Software);
    }

    return order;
}

DecoderBackend DecoderFactory::selectBestBackend(const DecoderSelectionContext& context) {
    const std::vector<DecoderBackend> order = selectBackendOrder(context);
    if (order.empty()) {
        return DecoderBackend::Software;
    }
    return order.front();
}

const char* DecoderFactory::backendName(DecoderBackend backend) {
    const DecoderBackendDescriptor* descriptor = findDescriptor(backend);
    return descriptor ? descriptor->name : "Unknown";
}

}  // namespace vp::decoder
