/* 插件 C ABI（版本 2）：只使用 C 类型，插件与宿主可由不同编译器、运行库构建。
 * 约定：
 * - 所有字符串为 UTF-8；插件回调不得抛出异常、不得跨回调保存 vp_host_api 指针。
 * - 宿主复制描述信息与滤镜函数表；函数表中的函数在插件动态库卸载前必须保持可调用。
 * - vp_plugin_shutdown 之后，已创建的滤镜实例仍可能被 process/destroy，直到宿主释放最后一个实例。
 */
#ifndef VP_PLUGIN_API_H
#define VP_PLUGIN_API_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#  if defined(VP_PLUGIN_BUILD)
#    define VP_PLUGIN_EXPORT __declspec(dllexport)
#  else
#    define VP_PLUGIN_EXPORT __declspec(dllimport)
#  endif
#  define VP_PLUGIN_CALL __cdecl
#else
#  define VP_PLUGIN_EXPORT __attribute__((visibility("default")))
#  define VP_PLUGIN_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define VP_PLUGIN_API_VERSION 2u

#define VP_PLUGIN_OK 0
#define VP_PLUGIN_ERR_INVALID_ARGUMENT (-1)
#define VP_PLUGIN_ERR_DUPLICATE_NAME (-2)
#define VP_PLUGIN_ERR_NOT_ALLOWED (-3)
#define VP_PLUGIN_ERR_FAILED (-4)

#define VP_PLUGIN_LOG_INFO 0
#define VP_PLUGIN_LOG_WARNING 1
#define VP_PLUGIN_LOG_ERROR 2

#define VP_PIXEL_FORMAT_YUV420P 1
#define VP_PIXEL_FORMAT_NV12 2

/* 借用的视频帧视图，仅在 process 调用期间有效；YUV420P 使用 3 个平面，NV12 使用 2 个平面。 */
typedef struct vp_video_frame_view {
    uint32_t struct_size;
    int32_t width;
    int32_t height;
    int32_t pixel_format;
    uint8_t* planes[4];
    int32_t strides[4];
    double pts_seconds;
} vp_video_frame_view;

typedef struct vp_video_filter_vtable {
    uint32_t struct_size;
    void* (VP_PLUGIN_CALL* create)(void);
    void (VP_PLUGIN_CALL* destroy)(void* instance);
    int32_t (VP_PLUGIN_CALL* process)(void* instance, vp_video_frame_view* frame);
    int32_t (VP_PLUGIN_CALL* set_param)(void* instance, const char* name, double value);
    int32_t (VP_PLUGIN_CALL* get_param)(void* instance, const char* name, double* out_value);
    uint32_t (VP_PLUGIN_CALL* param_count)(void* instance);
    const char* (VP_PLUGIN_CALL* param_name)(void* instance, uint32_t index);
} vp_video_filter_vtable;

/* 音频 process 借用交错 S16 缓冲；sample_count 为所有声道的样本总数。 */
typedef struct vp_audio_filter_vtable {
    uint32_t struct_size;
    void* (VP_PLUGIN_CALL* create)(void);
    void (VP_PLUGIN_CALL* destroy)(void* instance);
    int32_t (VP_PLUGIN_CALL* process)(void* instance, int16_t* samples, size_t sample_count, int32_t channels);
    int32_t (VP_PLUGIN_CALL* set_param)(void* instance, const char* name, double value);
    int32_t (VP_PLUGIN_CALL* get_param)(void* instance, const char* name, double* out_value);
    uint32_t (VP_PLUGIN_CALL* param_count)(void* instance);
    const char* (VP_PLUGIN_CALL* param_name)(void* instance, uint32_t index);
} vp_audio_filter_vtable;

/* 宿主能力表，只在 initialize/shutdown 调用期间借给插件；注册仅允许在 initialize 期间进行。 */
typedef struct vp_host_api {
    uint32_t struct_size;
    void* host_context;
    int32_t (VP_PLUGIN_CALL* register_video_filter)(void* host_context,
                                                    const char* name,
                                                    const vp_video_filter_vtable* vtable);
    int32_t (VP_PLUGIN_CALL* register_audio_filter)(void* host_context,
                                                    const char* name,
                                                    const vp_audio_filter_vtable* vtable);
    void (VP_PLUGIN_CALL* log)(void* host_context, int32_t level, const char* message);
} vp_host_api;

/* 宿主预先填写 struct_size 并清零其余字段；字符串只需在 query 调用期间有效。 */
typedef struct vp_plugin_descriptor {
    uint32_t struct_size;
    const char* id;
    const char* name;
    const char* version;
    const char* description;
} vp_plugin_descriptor;

typedef uint32_t (VP_PLUGIN_CALL* vp_plugin_api_version_fn)(void);
typedef int32_t (VP_PLUGIN_CALL* vp_plugin_query_descriptor_fn)(vp_plugin_descriptor* descriptor);
typedef int32_t (VP_PLUGIN_CALL* vp_plugin_initialize_fn)(const vp_host_api* host);
typedef void (VP_PLUGIN_CALL* vp_plugin_shutdown_fn)(const vp_host_api* host);

#define VP_PLUGIN_SYMBOL_API_VERSION "vp_plugin_api_version"
#define VP_PLUGIN_SYMBOL_QUERY_DESCRIPTOR "vp_plugin_query_descriptor"
#define VP_PLUGIN_SYMBOL_INITIALIZE "vp_plugin_initialize"
#define VP_PLUGIN_SYMBOL_SHUTDOWN "vp_plugin_shutdown"

#if defined(VP_PLUGIN_BUILD)
VP_PLUGIN_EXPORT uint32_t VP_PLUGIN_CALL vp_plugin_api_version(void);
VP_PLUGIN_EXPORT int32_t VP_PLUGIN_CALL vp_plugin_query_descriptor(vp_plugin_descriptor* descriptor);
VP_PLUGIN_EXPORT int32_t VP_PLUGIN_CALL vp_plugin_initialize(const vp_host_api* host);
VP_PLUGIN_EXPORT void VP_PLUGIN_CALL vp_plugin_shutdown(const vp_host_api* host);
#endif

#ifdef __cplusplus
}
#endif

#endif /* VP_PLUGIN_API_H */
