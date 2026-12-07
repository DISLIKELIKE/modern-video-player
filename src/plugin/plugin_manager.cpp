#include "plugin/plugin_manager.h"

#include <algorithm>
#include <exception>
#include <system_error>
#include <utility>

#include "filters/filter_registry.h"
#include "logger.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace vp::plugin {

namespace {

/// 读取动态库装载器错误文本，供插件加载失败时输出诊断信息。
std::string dynamicLibraryErrorString() {
#if defined(_WIN32)
    const DWORD error = GetLastError();
    if (error == 0) {
        return "unknown Windows loader error";
    }

    LPSTR buffer = nullptr;
    const DWORD size = FormatMessageA(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        error,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPSTR>(&buffer),
        0,
        nullptr);
    std::string message = (size > 0 && buffer) ? std::string(buffer, size) : std::string("unknown Windows loader error");
    if (buffer) {
        LocalFree(buffer);
    }
    while (!message.empty() && (message.back() == '\r' || message.back() == '\n')) {
        message.pop_back();
    }
    return message;
#else
    const char* error = dlerror();
    return error ? std::string(error) : std::string("unknown dlopen error");
#endif
}

/// 打开动态库文件；失败时把平台相关错误写入输出参数。
void* openDynamicLibrary(const std::filesystem::path& path, std::string* error_message) {
#if defined(_WIN32)
    HMODULE handle = LoadLibraryW(path.wstring().c_str());
    if (!handle && error_message) {
        *error_message = dynamicLibraryErrorString();
    }
    return reinterpret_cast<void*>(handle);
#else
    void* handle = dlopen(path.string().c_str(), RTLD_NOW);
    if (!handle && error_message) {
        *error_message = dynamicLibraryErrorString();
    }
    return handle;
#endif
}

/// 关闭动态库句柄；只由库租约的删除器调用。
void closeDynamicLibrary(void* handle) {
    if (!handle) {
        return;
    }
#if defined(_WIN32)
    FreeLibrary(reinterpret_cast<HMODULE>(handle));
#else
    dlclose(handle);
#endif
}

/// 解析动态库导出符号地址；缺失时返回空指针。
void* resolveDynamicSymbol(void* handle, const char* symbol_name) {
    if (!handle || !symbol_name) {
        return nullptr;
    }
#if defined(_WIN32)
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(handle), symbol_name));
#else
    return dlsym(handle, symbol_name);
#endif
}

/// 返回当前平台默认的插件动态库扩展名。
std::string pluginExtension() {
#if defined(_WIN32)
    return ".dll";
#elif defined(__APPLE__)
    return ".dylib";
#else
    return ".so";
#endif
}

/// 将路径标准化为便于日志输出和插件描述记录的字符串形式。
std::string describePath(const std::filesystem::path& path) {
    return path.generic_string();
}

std::string copyCString(const char* text) {
    return text ? std::string(text) : std::string();
}

int32_t toVpPixelFormat(AVPixelFormat format) {
    switch (format) {
    case AV_PIX_FMT_YUV420P:
        return VP_PIXEL_FORMAT_YUV420P;
    case AV_PIX_FMT_NV12:
        return VP_PIXEL_FORMAT_NV12;
    default:
        return 0;
    }
}

template <typename VTable>
std::vector<std::string> collectParameterNames(const VTable& vtable, void* instance) {
    std::vector<std::string> names;
    if (!vtable.param_count || !vtable.param_name) {
        return names;
    }
    const uint32_t count = vtable.param_count(instance);
    for (uint32_t i = 0; i < count; ++i) {
        const char* name = vtable.param_name(instance, i);
        if (name && *name) {
            names.emplace_back(name);
        }
    }
    return names;
}

template <typename VTable>
double queryParameter(const VTable& vtable, void* instance, const std::string& name) {
    double value = 0.0;
    if (!vtable.get_param || vtable.get_param(instance, name.c_str(), &value) != VP_PLUGIN_OK) {
        return 0.0;
    }
    return value;
}

/// 插件滤镜注册信息；工厂与每个实例共同持有，最后一个持有者释放时归还库租约。
template <typename VTable>
struct FilterBinding {
    std::string plugin_id;
    std::string name;
    VTable vtable{};
    std::shared_ptr<void> library;
};

using VideoBinding = FilterBinding<vp_video_filter_vtable>;
using AudioBinding = FilterBinding<vp_audio_filter_vtable>;

/// 宿主侧视频滤镜代理：把 IVideoFilter 调用转为插件 C 函数表调用。
class PluginVideoFilter final : public filters::IVideoFilter {
public:
    PluginVideoFilter(std::shared_ptr<const VideoBinding> binding, void* instance)
        : binding_(std::move(binding)), instance_(instance) {}

    // destroy runs in the body, before binding_ (and its library lease) is released.
    ~PluginVideoFilter() override {
        binding_->vtable.destroy(instance_);
    }

    PluginVideoFilter(const PluginVideoFilter&) = delete;
    PluginVideoFilter& operator=(const PluginVideoFilter&) = delete;

    std::string getName() const override { return binding_->name; }
    filters::FilterType getType() const override { return filters::FilterType::Video; }
    void enable(bool enabled) override { enabled_ = enabled; }
    bool isEnabled() const override { return enabled_; }
    std::vector<filters::FilterPin> getInputPins() const override { return {{"video_in", "yuv420p|nv12"}}; }
    std::vector<filters::FilterPin> getOutputPins() const override { return {{"video_out", "yuv420p|nv12"}}; }

    void process(core::VideoFrame& frame) override {
        if (!enabled_ || !frame.frame) {
            return;
        }
        const int32_t pixel_format = toVpPixelFormat(frame.getFormat());
        if (pixel_format == 0) {
            if (!unsupported_format_logged_) {
                unsupported_format_logged_ = true;
                LOG_DEBUG("[插件滤镜][视频处理] 像素格式不支持，跳过插件处理；插件=" << binding_->plugin_id
                          << "；滤镜=" << binding_->name << "；AVPixelFormat=" << static_cast<int>(frame.getFormat())
                          << "；说明=同一实例仅记录一次");
            }
            return;
        }
        vp_video_frame_view view{};
        view.struct_size = static_cast<uint32_t>(sizeof(view));
        view.width = frame.getWidth();
        view.height = frame.getHeight();
        view.pixel_format = pixel_format;
        for (int i = 0; i < 4; ++i) {
            view.planes[i] = frame.frame->data[i];
            view.strides[i] = frame.frame->linesize[i];
        }
        view.pts_seconds = frame.pts;
        const int32_t result = binding_->vtable.process(instance_, &view);
        if (result != VP_PLUGIN_OK && !process_failure_logged_) {
            process_failure_logged_ = true;
            LOG_WARNING("[插件滤镜][视频处理] 插件处理失败；插件=" << binding_->plugin_id << "；滤镜=" << binding_->name
                        << "；返回码=" << result << "；说明=同一实例仅记录首次失败");
        }
    }

    void setParameter(const std::string& name, double value) override {
        if (binding_->vtable.set_param) {
            binding_->vtable.set_param(instance_, name.c_str(), value);
        }
    }

    double getParameter(const std::string& name) const override {
        return queryParameter(binding_->vtable, instance_, name);
    }

    std::vector<std::string> getParameterNames() const override {
        return collectParameterNames(binding_->vtable, instance_);
    }

private:
    std::shared_ptr<const VideoBinding> binding_;
    void* instance_;
    bool enabled_{true};
    bool unsupported_format_logged_{false};
    bool process_failure_logged_{false};
};

/// 宿主侧音频滤镜代理：把 IAudioFilter 调用转为插件 C 函数表调用。
class PluginAudioFilter final : public filters::IAudioFilter {
public:
    PluginAudioFilter(std::shared_ptr<const AudioBinding> binding, void* instance)
        : binding_(std::move(binding)), instance_(instance) {}

    ~PluginAudioFilter() override {
        binding_->vtable.destroy(instance_);
    }

    PluginAudioFilter(const PluginAudioFilter&) = delete;
    PluginAudioFilter& operator=(const PluginAudioFilter&) = delete;

    std::string getName() const override { return binding_->name; }
    filters::FilterType getType() const override { return filters::FilterType::Audio; }
    void enable(bool enabled) override { enabled_ = enabled; }
    bool isEnabled() const override { return enabled_; }
    std::vector<filters::FilterPin> getInputPins() const override { return {{"audio_in", "s16"}}; }
    std::vector<filters::FilterPin> getOutputPins() const override { return {{"audio_out", "s16"}}; }

    void process(uint8_t* samples, size_t sample_count, int channels) override {
        if (!enabled_ || !samples || sample_count == 0 || channels <= 0) {
            return;
        }
        const int32_t result =
            binding_->vtable.process(instance_, reinterpret_cast<int16_t*>(samples), sample_count, channels);
        if (result != VP_PLUGIN_OK && !process_failure_logged_) {
            process_failure_logged_ = true;
            LOG_WARNING("[插件滤镜][音频处理] 插件处理失败；插件=" << binding_->plugin_id << "；滤镜=" << binding_->name
                        << "；返回码=" << result << "；说明=同一实例仅记录首次失败");
        }
    }

    void setParameter(const std::string& name, double value) override {
        if (binding_->vtable.set_param) {
            binding_->vtable.set_param(instance_, name.c_str(), value);
        }
    }

    double getParameter(const std::string& name) const override {
        return queryParameter(binding_->vtable, instance_, name);
    }

    std::vector<std::string> getParameterNames() const override {
        return collectParameterNames(binding_->vtable, instance_);
    }

private:
    std::shared_ptr<const AudioBinding> binding_;
    void* instance_;
    bool enabled_{true};
    bool process_failure_logged_{false};
};

/// 创建插件实例；插件返回空时记录并返回空，交由调用方处理。
template <typename Proxy, typename Interface, typename Binding>
std::unique_ptr<Interface> createProxy(const std::shared_ptr<const Binding>& binding) {
    void* instance = binding->vtable.create();
    if (!instance) {
        LOG_WARNING("[插件滤镜][创建] 插件 create 返回空；插件=" << binding->plugin_id << "；滤镜=" << binding->name
                    << "；结果=失败");
        return nullptr;
    }
    try {
        return std::make_unique<Proxy>(binding, instance);
    } catch (...) {
        binding->vtable.destroy(instance);
        throw;
    }
}

template <typename VTable>
bool validateFilterVTable(const VTable* vtable) {
    return vtable && vtable->struct_size >= sizeof(VTable) && vtable->create && vtable->destroy && vtable->process;
}

}  // namespace

PluginManager::PluginManager() {
    host_api_.struct_size = static_cast<uint32_t>(sizeof(host_api_));
    host_api_.host_context = this;
    host_api_.register_video_filter = &PluginManager::hostRegisterVideoFilter;
    host_api_.register_audio_filter = &PluginManager::hostRegisterAudioFilter;
    host_api_.log = &PluginManager::hostLog;
}

PluginManager::~PluginManager() {
    unloadAll();
}

/// 在内存插件列表中注册一个描述对象；同 ID 时覆盖已有描述。
void PluginManager::registerPlugin(PluginDescriptor descriptor) {
    auto it = findPlugin(descriptor.id);
    if (it != plugins_.end()) {
        it->descriptor = std::move(descriptor);
        return;
    }

    PluginRecord record;
    record.descriptor = std::move(descriptor);
    record.active = record.descriptor.enabled;
    plugins_.push_back(std::move(record));
}

/// 注销指定插件：停用、注销其滤镜并归还库租约。
bool PluginManager::unregisterPlugin(const std::string& id) {
    auto it = findPlugin(id);
    if (it == plugins_.end()) {
        return false;
    }

    deactivatePlugin(*it);
    releaseLibrary(*it);
    plugins_.erase(it);
    return true;
}

/// 切换插件启用状态；启用时会执行激活，禁用时会执行停用。
bool PluginManager::setEnabled(const std::string& id, bool enabled) {
    auto it = findPlugin(id);
    if (it == plugins_.end()) {
        return false;
    }
    if (it->descriptor.enabled == enabled) {
        return true;
    }

    if (enabled) {
        std::string error_message;
        if (!activatePlugin(*it, &error_message)) {
            LOG_ERROR("[插件][启用] 失败；插件=" << id << "；原因=" << error_message);
            return false;
        }
        it->descriptor.enabled = true;
        return true;
    }

    deactivatePlugin(*it);
    it->descriptor.enabled = false;
    return true;
}

/// 从动态库加载插件、校验 C ABI 版本与导出符号，并执行初始化。
bool PluginManager::loadPlugin(const std::filesystem::path& path, std::string* error_message) {
    std::error_code ec;
    const std::filesystem::path normalized_path = std::filesystem::weakly_canonical(path, ec);
    const std::filesystem::path plugin_path = ec ? path : normalized_path;
    const std::string path_text = describePath(plugin_path);
    LOG_INFO("[插件][加载] 开始；路径=" << path_text);

    const auto fail = [&](const std::string& message) {
        LOG_WARNING("[插件][加载] 失败；路径=" << path_text << "；原因=" << message);
        if (error_message) {
            *error_message = message;
        }
        return false;
    };

    if (!std::filesystem::exists(plugin_path)) {
        return fail("plugin path does not exist: " + path_text);
    }
    if (!std::filesystem::is_regular_file(plugin_path)) {
        return fail("plugin path is not a file: " + path_text);
    }

    PluginRecord record;
    record.dynamic = true;
    record.library_path = plugin_path;

    std::string loader_error;
    void* handle = openDynamicLibrary(plugin_path, &loader_error);
    if (!handle) {
        return fail("failed to load plugin " + path_text + ": " + loader_error);
    }
    record.library = LibraryLease(handle, [path_text](void* library_handle) {
        closeDynamicLibrary(library_handle);
        LOG_INFO("[插件][卸载] 动态库已释放；路径=" << path_text);
    });

    record.initialize =
        reinterpret_cast<vp_plugin_initialize_fn>(resolveDynamicSymbol(handle, VP_PLUGIN_SYMBOL_INITIALIZE));
    record.shutdown = reinterpret_cast<vp_plugin_shutdown_fn>(resolveDynamicSymbol(handle, VP_PLUGIN_SYMBOL_SHUTDOWN));
    auto query_descriptor =
        reinterpret_cast<vp_plugin_query_descriptor_fn>(resolveDynamicSymbol(handle, VP_PLUGIN_SYMBOL_QUERY_DESCRIPTOR));
    auto query_api_version =
        reinterpret_cast<vp_plugin_api_version_fn>(resolveDynamicSymbol(handle, VP_PLUGIN_SYMBOL_API_VERSION));

    if (!record.initialize || !record.shutdown || !query_descriptor || !query_api_version) {
        return fail("plugin is missing required exported symbols: " + path_text);
    }

    const uint32_t api_version = query_api_version();
    if (api_version != VP_PLUGIN_API_VERSION) {
        return fail("plugin API version mismatch: expected " + std::to_string(VP_PLUGIN_API_VERSION) + ", got " +
                    std::to_string(api_version) + " (" + path_text + ")");
    }

    vp_plugin_descriptor raw_descriptor{};
    raw_descriptor.struct_size = static_cast<uint32_t>(sizeof(raw_descriptor));
    if (query_descriptor(&raw_descriptor) != VP_PLUGIN_OK) {
        return fail("plugin descriptor query failed: " + path_text);
    }
    record.descriptor.id = copyCString(raw_descriptor.id);
    record.descriptor.name = copyCString(raw_descriptor.name);
    record.descriptor.version = copyCString(raw_descriptor.version);
    record.descriptor.description = copyCString(raw_descriptor.description);

    if (record.descriptor.id.empty()) {
        return fail("plugin descriptor id is empty: " + path_text);
    }
    if (record.descriptor.name.empty()) {
        record.descriptor.name = record.descriptor.id;
    }
    record.descriptor.api_version = api_version;
    record.descriptor.library_path = path_text;

    if (findPlugin(record.descriptor.id) != plugins_.end()) {
        return fail("plugin already loaded: " + record.descriptor.id);
    }

    std::string activation_error;
    if (!activatePlugin(record, &activation_error)) {
        return fail(activation_error);
    }

    record.descriptor.enabled = true;
    LOG_INFO("[插件][加载] 完成；插件=" << record.descriptor.id << "@" << record.descriptor.version
             << "；API版本=" << api_version << "；视频滤镜数=" << record.registered_video_filters.size()
             << "；音频滤镜数=" << record.registered_audio_filters.size() << "；结果=成功");
    plugins_.push_back(std::move(record));
    return true;
}

/// 扫描目录中的插件动态库并按文件名顺序加载。
size_t PluginManager::loadPluginsFromDirectory(const std::filesystem::path& directory,
                                               std::vector<std::string>* errors) {
    std::error_code ec;
    if (!std::filesystem::exists(directory, ec)) {
        if (errors) {
            errors->push_back("plugin directory does not exist: " + describePath(directory));
        }
        return 0;
    }
    if (!std::filesystem::is_directory(directory, ec)) {
        if (errors) {
            errors->push_back("plugin path is not a directory: " + describePath(directory));
        }
        return 0;
    }

    std::vector<std::filesystem::path> candidates;
    for (const auto& entry : std::filesystem::directory_iterator(directory, ec)) {
        if (ec) {
            if (errors) {
                errors->push_back("failed to enumerate plugin directory: " + describePath(directory));
            }
            return 0;
        }
        if (!entry.is_regular_file()) {
            continue;
        }
        if (entry.path().extension() == pluginExtension()) {
            candidates.push_back(entry.path());
        }
    }

    std::sort(candidates.begin(), candidates.end());

    size_t loaded_count = 0;
    for (const auto& candidate : candidates) {
        std::string error_message;
        if (loadPlugin(candidate, &error_message)) {
            ++loaded_count;
        } else if (errors) {
            errors->push_back(error_message);
        }
    }
    return loaded_count;
}

/// 逆序卸载全部插件；仍有存活滤镜实例的动态库延迟到实例销毁后释放。
void PluginManager::unloadAll(std::vector<std::string>* errors) {
    for (auto it = plugins_.rbegin(); it != plugins_.rend(); ++it) {
        try {
            deactivatePlugin(*it);
        } catch (const std::exception& ex) {
            if (errors) {
                errors->push_back("plugin shutdown exception for " + it->descriptor.id + ": " + ex.what());
            }
        }
        releaseLibrary(*it);
    }
    plugins_.clear();
}

/// 返回当前插件描述快照，供 UI 或 CLI 展示插件状态。
std::vector<PluginDescriptor> PluginManager::listPlugins() const {
    std::vector<PluginDescriptor> descriptors;
    descriptors.reserve(plugins_.size());
    for (const auto& plugin : plugins_) {
        descriptors.push_back(plugin.descriptor);
    }
    return descriptors;
}

int32_t VP_PLUGIN_CALL PluginManager::hostRegisterVideoFilter(void* host_context,
                                                              const char* name,
                                                              const vp_video_filter_vtable* vtable) {
    auto* self = static_cast<PluginManager*>(host_context);
    return self ? self->registerVideoFilterFromPlugin(name, vtable) : VP_PLUGIN_ERR_INVALID_ARGUMENT;
}

int32_t VP_PLUGIN_CALL PluginManager::hostRegisterAudioFilter(void* host_context,
                                                              const char* name,
                                                              const vp_audio_filter_vtable* vtable) {
    auto* self = static_cast<PluginManager*>(host_context);
    return self ? self->registerAudioFilterFromPlugin(name, vtable) : VP_PLUGIN_ERR_INVALID_ARGUMENT;
}

void VP_PLUGIN_CALL PluginManager::hostLog(void* host_context, int32_t level, const char* message) {
    const auto* self = static_cast<const PluginManager*>(host_context);
    const std::string plugin_id = self ? self->callingPluginId() : std::string("unknown");
    const std::string text = "[plugin][" + plugin_id + "] " + copyCString(message);
    switch (level) {
    case VP_PLUGIN_LOG_WARNING:
        Logger::warning(text);
        break;
    case VP_PLUGIN_LOG_ERROR:
        Logger::error(text);
        break;
    default:
        Logger::info(text);
        break;
    }
}

std::string PluginManager::callingPluginId() const {
    return calling_plugin_ ? calling_plugin_->descriptor.id : std::string("unknown");
}

/// 校验并登记插件视频滤镜；同名一律拒绝，避免覆盖内建或其他插件的滤镜。
int32_t PluginManager::registerVideoFilterFromPlugin(const char* name, const vp_video_filter_vtable* vtable) {
    const std::string plugin_id = callingPluginId();
    if (!registration_open_ || !calling_plugin_) {
        LOG_WARNING("[插件][注册] 视频滤镜注册被拒绝；插件=" << plugin_id << "；原因=只允许在 initialize 期间注册");
        return VP_PLUGIN_ERR_NOT_ALLOWED;
    }
    if (!name || !*name || !validateFilterVTable(vtable)) {
        LOG_WARNING("[插件][注册] 视频滤镜注册被拒绝；插件=" << plugin_id << "；原因=名称为空或函数表不完整");
        return VP_PLUGIN_ERR_INVALID_ARGUMENT;
    }

    auto binding = std::make_shared<VideoBinding>();
    binding->plugin_id = plugin_id;
    binding->name = name;
    binding->vtable = *vtable;
    binding->library = calling_plugin_->library;
    std::shared_ptr<const VideoBinding> shared_binding = std::move(binding);

    const bool registered = filters::FilterRegistry::instance().registerVideoFilter(
        name, [shared_binding] { return createProxy<PluginVideoFilter, filters::IVideoFilter>(shared_binding); });
    if (!registered) {
        LOG_WARNING("[插件][注册] 视频滤镜同名，拒绝注册；插件=" << plugin_id << "；滤镜=" << name << "；结果=跳过");
        return VP_PLUGIN_ERR_DUPLICATE_NAME;
    }
    calling_plugin_->registered_video_filters.emplace_back(name);
    LOG_INFO("[插件][注册] 视频滤镜已注册；插件=" << plugin_id << "；滤镜=" << name);
    return VP_PLUGIN_OK;
}

/// 校验并登记插件音频滤镜；同名一律拒绝。
int32_t PluginManager::registerAudioFilterFromPlugin(const char* name, const vp_audio_filter_vtable* vtable) {
    const std::string plugin_id = callingPluginId();
    if (!registration_open_ || !calling_plugin_) {
        LOG_WARNING("[插件][注册] 音频滤镜注册被拒绝；插件=" << plugin_id << "；原因=只允许在 initialize 期间注册");
        return VP_PLUGIN_ERR_NOT_ALLOWED;
    }
    if (!name || !*name || !validateFilterVTable(vtable)) {
        LOG_WARNING("[插件][注册] 音频滤镜注册被拒绝；插件=" << plugin_id << "；原因=名称为空或函数表不完整");
        return VP_PLUGIN_ERR_INVALID_ARGUMENT;
    }

    auto binding = std::make_shared<AudioBinding>();
    binding->plugin_id = plugin_id;
    binding->name = name;
    binding->vtable = *vtable;
    binding->library = calling_plugin_->library;
    std::shared_ptr<const AudioBinding> shared_binding = std::move(binding);

    const bool registered = filters::FilterRegistry::instance().registerAudioFilter(
        name, [shared_binding] { return createProxy<PluginAudioFilter, filters::IAudioFilter>(shared_binding); });
    if (!registered) {
        LOG_WARNING("[插件][注册] 音频滤镜同名，拒绝注册；插件=" << plugin_id << "；滤镜=" << name << "；结果=跳过");
        return VP_PLUGIN_ERR_DUPLICATE_NAME;
    }
    calling_plugin_->registered_audio_filters.emplace_back(name);
    LOG_INFO("[插件][注册] 音频滤镜已注册；插件=" << plugin_id << "；滤镜=" << name);
    return VP_PLUGIN_OK;
}

/// 执行插件初始化，并跟踪其运行期注册的滤镜资源；失败时回滚已注册的滤镜。
bool PluginManager::activatePlugin(PluginRecord& plugin, std::string* error_message) {
    if (plugin.active) {
        return true;
    }
    if (!plugin.initialize) {
        plugin.active = true;
        plugin.descriptor.enabled = true;
        return true;
    }

    unregisterRecordedFilters(plugin);
    calling_plugin_ = &plugin;
    registration_open_ = true;
    int32_t result = VP_PLUGIN_ERR_FAILED;
    std::string failure;
    try {
        result = plugin.initialize(&host_api_);
        if (result != VP_PLUGIN_OK) {
            failure = "plugin initialize returned " + std::to_string(result) + ": " + plugin.descriptor.id;
        }
    } catch (const std::exception& ex) {
        failure = "plugin initialize exception for " + plugin.descriptor.id + ": " + ex.what();
    }
    registration_open_ = false;
    calling_plugin_ = nullptr;

    if (!failure.empty()) {
        unregisterRecordedFilters(plugin);
        if (error_message) {
            *error_message = failure;
        }
        return false;
    }
    plugin.active = true;
    plugin.descriptor.enabled = true;
    return true;
}

/// 执行插件 shutdown，并注销该插件注册的全部滤镜工厂；不释放动态库。
void PluginManager::deactivatePlugin(PluginRecord& plugin) {
    if (!plugin.active) {
        return;
    }

    if (plugin.shutdown) {
        calling_plugin_ = &plugin;
        try {
            plugin.shutdown(&host_api_);
        } catch (const std::exception& ex) {
            LOG_WARNING("[插件][停用] shutdown 抛出异常；插件=" << plugin.descriptor.id << "；原因=" << ex.what());
        }
        calling_plugin_ = nullptr;
    }

    unregisterRecordedFilters(plugin);
    plugin.active = false;
    plugin.descriptor.enabled = false;
    LOG_INFO("[插件][停用] 完成；插件=" << plugin.descriptor.id);
}

void PluginManager::unregisterRecordedFilters(PluginRecord& plugin) {
    for (const auto& name : plugin.registered_video_filters) {
        filters::FilterRegistry::instance().unregisterVideoFilter(name);
    }
    for (const auto& name : plugin.registered_audio_filters) {
        filters::FilterRegistry::instance().unregisterAudioFilter(name);
    }
    plugin.registered_video_filters.clear();
    plugin.registered_audio_filters.clear();
}

/// 归还管理器持有的库租约；若仍有滤镜实例持有租约，动态库延迟到其销毁后释放。
void PluginManager::releaseLibrary(PluginRecord& plugin) {
    if (!plugin.library) {
        return;
    }
    const long other_holders = plugin.library.use_count() - 1;
    if (other_holders > 0) {
        LOG_INFO("[插件][卸载] 仍有滤镜实例持有动态库，延迟释放；插件=" << plugin.descriptor.id
                 << "；其他持有者=" << other_holders);
    }
    plugin.library.reset();
}

/// 按插件 ID 在内部记录表中查找可修改记录。
std::vector<PluginManager::PluginRecord>::iterator PluginManager::findPlugin(const std::string& id) {
    return std::find_if(plugins_.begin(), plugins_.end(), [&id](const PluginRecord& plugin) {
        return plugin.descriptor.id == id;
    });
}

/// 按插件 ID 在内部记录表中查找只读记录。
std::vector<PluginManager::PluginRecord>::const_iterator PluginManager::findPlugin(const std::string& id) const {
    return std::find_if(plugins_.begin(), plugins_.end(), [&id](const PluginRecord& plugin) {
        return plugin.descriptor.id == id;
    });
}

}  // namespace vp::plugin
