/* 示例插件（纯 C）：验证插件加载、C ABI 版本校验、生命周期与滤镜注册链路。 */
#include <stdlib.h>
#include <string.h>

#include "plugin/plugin_api.h"

typedef struct sample_identity_filter {
    double strength;
} sample_identity_filter;

static void* VP_PLUGIN_CALL sample_identity_create(void) {
    sample_identity_filter* filter = (sample_identity_filter*)calloc(1, sizeof(sample_identity_filter));
    return filter;
}

static void VP_PLUGIN_CALL sample_identity_destroy(void* instance) {
    free(instance);
}

/* 恒等滤镜：校验帧视图后不修改像素。 */
static int32_t VP_PLUGIN_CALL sample_identity_process(void* instance, vp_video_frame_view* frame) {
    if (!instance || !frame || frame->struct_size < sizeof(vp_video_frame_view) || !frame->planes[0]) {
        return VP_PLUGIN_ERR_INVALID_ARGUMENT;
    }
    return VP_PLUGIN_OK;
}

static int32_t VP_PLUGIN_CALL sample_identity_set_param(void* instance, const char* name, double value) {
    sample_identity_filter* filter = (sample_identity_filter*)instance;
    if (!filter || !name || strcmp(name, "strength") != 0) {
        return VP_PLUGIN_ERR_INVALID_ARGUMENT;
    }
    filter->strength = value;
    return VP_PLUGIN_OK;
}

static int32_t VP_PLUGIN_CALL sample_identity_get_param(void* instance, const char* name, double* out_value) {
    const sample_identity_filter* filter = (const sample_identity_filter*)instance;
    if (!filter || !name || !out_value || strcmp(name, "strength") != 0) {
        return VP_PLUGIN_ERR_INVALID_ARGUMENT;
    }
    *out_value = filter->strength;
    return VP_PLUGIN_OK;
}

static uint32_t VP_PLUGIN_CALL sample_identity_param_count(void* instance) {
    (void)instance;
    return 1u;
}

static const char* VP_PLUGIN_CALL sample_identity_param_name(void* instance, uint32_t index) {
    (void)instance;
    return index == 0u ? "strength" : NULL;
}

static const vp_video_filter_vtable kSampleIdentityVTable = {
    sizeof(vp_video_filter_vtable),
    sample_identity_create,
    sample_identity_destroy,
    sample_identity_process,
    sample_identity_set_param,
    sample_identity_get_param,
    sample_identity_param_count,
    sample_identity_param_name,
};

static void host_log(const vp_host_api* host, int32_t level, const char* message) {
    if (host && host->log) {
        host->log(host->host_context, level, message);
    }
}

VP_PLUGIN_EXPORT uint32_t VP_PLUGIN_CALL vp_plugin_api_version(void) {
    return VP_PLUGIN_API_VERSION;
}

VP_PLUGIN_EXPORT int32_t VP_PLUGIN_CALL vp_plugin_query_descriptor(vp_plugin_descriptor* descriptor) {
    if (!descriptor || descriptor->struct_size < sizeof(vp_plugin_descriptor)) {
        return VP_PLUGIN_ERR_INVALID_ARGUMENT;
    }
    descriptor->id = "sample_logger_plugin";
    descriptor->name = "Sample Logger Plugin";
    descriptor->version = "0.1.0";
    descriptor->description = "Validates dynamic plugin loading, C ABI compatibility, lifecycle, and filter registration.";
    return VP_PLUGIN_OK;
}

VP_PLUGIN_EXPORT int32_t VP_PLUGIN_CALL vp_plugin_initialize(const vp_host_api* host) {
    int32_t result;
    if (!host || host->struct_size < sizeof(vp_host_api) || !host->register_video_filter) {
        return VP_PLUGIN_ERR_INVALID_ARGUMENT;
    }
    result = host->register_video_filter(host->host_context, "sample_identity", &kSampleIdentityVTable);
    if (result != VP_PLUGIN_OK) {
        host_log(host, VP_PLUGIN_LOG_ERROR, "sample_logger_plugin failed to register sample_identity filter");
        return result;
    }
    host_log(host, VP_PLUGIN_LOG_INFO, "sample_logger_plugin initialized");
    return VP_PLUGIN_OK;
}

VP_PLUGIN_EXPORT void VP_PLUGIN_CALL vp_plugin_shutdown(const vp_host_api* host) {
    host_log(host, VP_PLUGIN_LOG_INFO, "sample_logger_plugin shutdown");
}
