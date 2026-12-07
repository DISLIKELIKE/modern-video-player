#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "plugin/plugin_api.h"

namespace vp::plugin {

struct PluginDescriptor {
    std::string id;
    std::string name;
    std::string version;
    std::string description;
    std::string library_path;
    uint32_t api_version{VP_PLUGIN_API_VERSION};
    bool enabled{true};
};

// A plugin library is freed only after its last registered factory and filter instance are destroyed.
class PluginManager {
public:
    PluginManager();
    ~PluginManager();
    PluginManager(const PluginManager&) = delete;
    PluginManager& operator=(const PluginManager&) = delete;

    void registerPlugin(PluginDescriptor descriptor);
    bool unregisterPlugin(const std::string& id);
    bool setEnabled(const std::string& id, bool enabled);

    bool loadPlugin(const std::filesystem::path& path, std::string* error_message = nullptr);
    size_t loadPluginsFromDirectory(const std::filesystem::path& directory, std::vector<std::string>* errors = nullptr);
    void unloadAll(std::vector<std::string>* errors = nullptr);

    std::vector<PluginDescriptor> listPlugins() const;

private:
    using LibraryLease = std::shared_ptr<void>;

    struct PluginRecord {
        PluginDescriptor descriptor;
        std::filesystem::path library_path;
        LibraryLease library;
        vp_plugin_initialize_fn initialize{nullptr};
        vp_plugin_shutdown_fn shutdown{nullptr};
        bool dynamic{false};
        bool active{false};
        std::vector<std::string> registered_video_filters;
        std::vector<std::string> registered_audio_filters;
    };

    static int32_t VP_PLUGIN_CALL hostRegisterVideoFilter(void* host_context,
                                                          const char* name,
                                                          const vp_video_filter_vtable* vtable);
    static int32_t VP_PLUGIN_CALL hostRegisterAudioFilter(void* host_context,
                                                          const char* name,
                                                          const vp_audio_filter_vtable* vtable);
    static void VP_PLUGIN_CALL hostLog(void* host_context, int32_t level, const char* message);

    int32_t registerVideoFilterFromPlugin(const char* name, const vp_video_filter_vtable* vtable);
    int32_t registerAudioFilterFromPlugin(const char* name, const vp_audio_filter_vtable* vtable);
    std::string callingPluginId() const;

    bool activatePlugin(PluginRecord& plugin, std::string* error_message = nullptr);
    void deactivatePlugin(PluginRecord& plugin);
    static void unregisterRecordedFilters(PluginRecord& plugin);
    static void releaseLibrary(PluginRecord& plugin);
    std::vector<PluginRecord>::iterator findPlugin(const std::string& id);
    std::vector<PluginRecord>::const_iterator findPlugin(const std::string& id) const;

    std::vector<PluginRecord> plugins_;
    PluginRecord* calling_plugin_{nullptr};
    bool registration_open_{false};
    vp_host_api host_api_{};
};

}  // namespace vp::plugin
