#include <algorithm>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

extern "C" {
#include <libavutil/frame.h>
}

#include "core/frame.h"
#include "filters/builtin_filters.h"
#include "filters/filter_registry.h"
#include "plugin/plugin_manager.h"

namespace {

using vp::filters::FilterRegistry;

std::filesystem::path g_sample_plugin;
std::filesystem::path g_v1_plugin;

void expect(bool condition, const std::string& what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

bool hasName(const std::vector<std::string>& names, const std::string& name) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

void fillYuv420(vp::core::VideoFrame& frame) {
    frame.frame->format = AV_PIX_FMT_YUV420P;
    frame.frame->width = 16;
    frame.frame->height = 8;
    expect(av_frame_get_buffer(frame.frame, 0) >= 0, "测试帧分配失败");
}

void testLoadRegisterProcessUnload() {
    vp::plugin::PluginManager manager;
    std::string error;
    expect(manager.loadPlugin(g_sample_plugin, &error), "示例插件应加载成功：" + error);
    const auto plugins = manager.listPlugins();
    expect(plugins.size() == 1 && plugins[0].id == "sample_logger_plugin" && plugins[0].api_version == 2,
           "应列出 sample_logger_plugin 且 API 版本为 2");
    expect(hasName(FilterRegistry::instance().getVideoFilterNames(), "sample_identity"), "sample_identity 应已注册");

    auto filter = FilterRegistry::instance().createVideoFilter("sample_identity");
    expect(filter != nullptr, "应能创建 sample_identity 实例");
    expect(filter->getName() == "sample_identity", "实例名称应为 sample_identity");
    filter->setParameter("strength", 0.5);
    expect(filter->getParameter("strength") == 0.5, "参数应可写入并读回");
    const auto params = filter->getParameterNames();
    expect(params.size() == 1 && params[0] == "strength", "参数名列表应为 strength");

    vp::core::VideoFrame frame;
    fillYuv420(frame);
    filter->process(frame);

    manager.unloadAll();
    expect(!hasName(FilterRegistry::instance().getVideoFilterNames(), "sample_identity"), "卸载后工厂应被注销");
    expect(FilterRegistry::instance().createVideoFilter("sample_identity") == nullptr, "卸载后不应再能创建实例");

    // The instance outlives unloadAll; the library lease must keep its code mapped.
    filter->process(frame);
    expect(filter->getParameter("strength") == 0.5, "卸载后存活实例仍应可调用");
    filter.reset();
}

void testDuplicateNameRejected() {
    vp::filters::builtin::registerBuiltinFilters();
    auto& registry = FilterRegistry::instance();
    expect(hasName(registry.getVideoFilterNames(), "brightness"), "内建 brightness 应存在");
    const bool replaced = registry.registerVideoFilter("brightness", [] {
        return std::unique_ptr<vp::filters::IVideoFilter>();
    });
    expect(!replaced, "同名注册应被拒绝");
    auto builtin = registry.createVideoFilter("brightness");
    expect(builtin != nullptr && builtin->getName() == "brightness", "内建 brightness 应保持原工厂");
}

void testOldApiVersionRejected() {
    vp::plugin::PluginManager manager;
    std::string error;
    expect(!manager.loadPlugin(g_v1_plugin, &error), "API 版本 1 的插件应被拒绝");
    expect(error.find("API version mismatch") != std::string::npos, "错误信息应说明版本不匹配：" + error);
    expect(manager.listPlugins().empty(), "被拒绝的插件不应出现在列表中");
}

void testReloadAfterUnload() {
    vp::plugin::PluginManager manager;
    std::string error;
    expect(manager.loadPlugin(g_sample_plugin, &error), "首次加载应成功：" + error);
    manager.unloadAll();
    expect(manager.loadPlugin(g_sample_plugin, &error), "卸载后再次加载应成功：" + error);
    expect(hasName(FilterRegistry::instance().getVideoFilterNames(), "sample_identity"), "再次加载后应重新注册");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "用法: mvp_plugin_lifecycle_tests <sample_plugin> <v1_stub_plugin>" << std::endl;
        return 2;
    }
    g_sample_plugin = argv[1];
    g_v1_plugin = argv[2];

    int cases = 0;
    try {
        std::cout << "[插件生命周期测试][开始]" << std::endl;
        testLoadRegisterProcessUnload();
        ++cases;
        testDuplicateNameRejected();
        ++cases;
        testOldApiVersionRejected();
        ++cases;
        testReloadAfterUnload();
        ++cases;
    } catch (const std::exception& ex) {
        std::cerr << "[插件生命周期测试][失败] 已通过用例=" << cases << "；原因=" << ex.what() << std::endl;
        return 1;
    }
    std::cout << "[插件生命周期测试][完成] 结果=通过；用例数=" << cases << std::endl;
    return 0;
}
