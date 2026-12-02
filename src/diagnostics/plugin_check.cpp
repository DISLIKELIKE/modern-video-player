#include "diagnostics/plugin_check.h"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <system_error>
#include <vector>

#include "diagnostics/diagnostic_support.h"
#include "filters/filter_registry.h"
#include "plugin/plugin_manager.h"

namespace vp::diagnostics {

bool runPluginCheck(const char* program_name, const std::string& plugin_input) {
    const std::filesystem::path default_plugin_dir = [&]() {
        if (program_name && *program_name) {
            const std::filesystem::path executable_path(program_name);
            if (executable_path.has_parent_path()) {
                return executable_path.parent_path() / "plugins";
            }
        }
        return std::filesystem::current_path() / "plugins";
    }();

    const std::filesystem::path plugin_path =
        plugin_input.empty() ? default_plugin_dir : std::filesystem::path(plugin_input);
    auto& registry = filters::FilterRegistry::instance();
    const auto video_filters_before = registry.getVideoFilterNames();
    const auto audio_filters_before = registry.getAudioFilterNames();

    plugin::PluginManager manager;
    std::vector<std::string> errors;
    size_t loaded_count = 0;
    std::error_code ec;
    if (std::filesystem::is_regular_file(plugin_path, ec)) {
        std::string error_message;
        if (manager.loadPlugin(plugin_path, &error_message)) {
            loaded_count = 1;
        } else if (!error_message.empty()) {
            errors.push_back(error_message);
        }
    } else {
        loaded_count = manager.loadPluginsFromDirectory(plugin_path, &errors);
    }

    const auto loaded_plugins = manager.listPlugins();
    const auto video_filters_loaded = registry.getVideoFilterNames();
    const auto audio_filters_loaded = registry.getAudioFilterNames();

    const bool sample_plugin_loaded =
        std::any_of(loaded_plugins.begin(), loaded_plugins.end(), [](const plugin::PluginDescriptor& descriptor) {
            return descriptor.id == "sample_logger_plugin";
        });
    const bool sample_video_filter_registered =
        !containsString(video_filters_before, "sample_identity") &&
        containsString(video_filters_loaded, "sample_identity");

    manager.unloadAll(&errors);

    const auto video_filters_unloaded = registry.getVideoFilterNames();
    const auto audio_filters_unloaded = registry.getAudioFilterNames();
    const bool sample_video_filter_unloaded = !containsString(video_filters_unloaded, "sample_identity");

    const bool result = loaded_count > 0 && sample_plugin_loaded && sample_video_filter_registered &&
                        sample_video_filter_unloaded;

    std::vector<std::string> plugin_ids;
    plugin_ids.reserve(loaded_plugins.size());
    for (const auto& descriptor : loaded_plugins) {
        plugin_ids.push_back(descriptor.id + "@" + descriptor.version);
    }

    const std::string p = "plugin-check";
    std::cout << p << ".path=" << plugin_path.generic_string() << std::endl;
    std::cout << p << ".loaded_count=" << loaded_count << std::endl;
    std::cout << p << ".plugin_ids=" << (plugin_ids.empty() ? std::string("none") : joinTopN(plugin_ids, 16))
              << std::endl;
    std::cout << p << ".video_filters_before=" << video_filters_before.size() << std::endl;
    std::cout << p << ".video_filters_loaded=" << video_filters_loaded.size() << std::endl;
    std::cout << p << ".video_filters_unloaded=" << video_filters_unloaded.size() << std::endl;
    std::cout << p << ".audio_filters_before=" << audio_filters_before.size() << std::endl;
    std::cout << p << ".audio_filters_loaded=" << audio_filters_loaded.size() << std::endl;
    std::cout << p << ".audio_filters_unloaded=" << audio_filters_unloaded.size() << std::endl;
    std::cout << p << ".sample_plugin_loaded=" << (sample_plugin_loaded ? "true" : "false") << std::endl;
    std::cout << p << ".sample_video_filter_registered=" << (sample_video_filter_registered ? "true" : "false")
              << std::endl;
    std::cout << p << ".sample_video_filter_unloaded=" << (sample_video_filter_unloaded ? "true" : "false")
              << std::endl;
    std::cout << p << ".errors=" << (errors.empty() ? std::string("none") : joinTopN(errors, 8)) << std::endl;
    std::cout << p << ".result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

}  // namespace vp::diagnostics
