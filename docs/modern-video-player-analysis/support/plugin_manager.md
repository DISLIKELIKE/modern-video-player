# PluginManager 插件管理

源码: `include/plugin/plugin_api.h`（纯 C）, `include/plugin/plugin_manager.h`, `src/plugin/plugin_manager.cpp`, `src/plugin/sample_logger_plugin.c`

## 角色

动态插件加载和插件 host。插件通过 C 函数表 `vp_host_api` 向 `FilterRegistry` 注册音视频滤镜并输出日志；宿主把插件滤镜函数表包装为 `IVideoFilter` / `IAudioFilter` 代理。

## 接口

| 接口 | 用途 |
|---|---|
| `registerPlugin` / `unregisterPlugin` | 管理静态插件记录 |
| `setEnabled(id, enabled)` | 启用或禁用插件 |
| `loadPlugin(path)` | 加载单个动态库插件 |
| `loadPluginsFromDirectory(directory)` | 批量加载目录插件 |
| `unloadAll()` | 停用全部插件并归还库租约；仍有存活实例时动态库延迟释放 |
| `listPlugins()` | 查询插件描述 |
| `vp_host_api::register_video_filter` / `register_audio_filter` | 插件在 initialize 期间注册滤镜函数表 |
| `vp_host_api::log` | 插件日志 |

## 数据

| 数据 | 说明 |
|---|---|
| `PluginDescriptor` | id、name、version、description、library_path、api_version、enabled |
| `PluginRecord` | descriptor、动态库租约（`shared_ptr`）、initialize/shutdown、注册的滤镜名称 |
| `vp_host_api` | 宿主提供给插件的 C 函数表 |
| `vp_video_filter_vtable` / `vp_audio_filter_vtable` | 插件滤镜的 C 函数表 |

## 数据流

```mermaid
flowchart LR
    DLL[plugin dynamic library] --> PM[PluginManager]
    PM --> INIT[vp_plugin_initialize]
    INIT --> HOST[vp_host_api]
    HOST --> PROXY[宿主滤镜代理]
    PROXY --> REG[FilterRegistry]
    PM --> DESC[PluginDescriptor]
```

## 关键约束

- 插件 API 版本由 `VP_PLUGIN_API_VERSION`（当前为 2）约束，版本不符拒绝加载。
- 动态插件卸载时调用 shutdown 并注销已注册的滤镜工厂；已创建的实例持有库租约，插件须允许 shutdown 后继续 process/destroy。
- `calling_plugin_` 记录当前正在回调的插件，注册只允许在 initialize 期间进行。

## 注意点

- 修改 plugin ABI 时要同步示例插件和回归检查。
- 插件注册的滤镜名称不能与已有滤镜冲突；`FilterRegistry` 拒绝同名注册并记录 Warning。
