/* 测试用桩插件：报告旧版 API 版本 1，宿主应拒绝加载。 */
#include "plugin/plugin_api.h"

VP_PLUGIN_EXPORT uint32_t VP_PLUGIN_CALL vp_plugin_api_version(void) {
    return 1u;
}

VP_PLUGIN_EXPORT int32_t VP_PLUGIN_CALL vp_plugin_query_descriptor(vp_plugin_descriptor* descriptor) {
    (void)descriptor;
    return VP_PLUGIN_ERR_FAILED;
}

VP_PLUGIN_EXPORT int32_t VP_PLUGIN_CALL vp_plugin_initialize(const vp_host_api* host) {
    (void)host;
    return VP_PLUGIN_ERR_FAILED;
}

VP_PLUGIN_EXPORT void VP_PLUGIN_CALL vp_plugin_shutdown(const vp_host_api* host) {
    (void)host;
}
