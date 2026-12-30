// SPDX-License-Identifier: ISC
// Standalone kaihen-overlay IPC service core.
// Translates <kaihen/overlay.h> notification commands into Ultrahand's native
// Switch 2 notification files (/config/ultrahand/notifications/*.notify) and
// hosts the app registry and kaiHEN plugin settings table.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include <switch.h>
#include <kaihen/overlay.h>
#include <kaihen/plugin.h>
#include <kaihen/plugin_settings.h>

namespace kaihen_overlay {

/// Minimal storage & clock backend implemented by main_nso.cpp (FsFileSystem),
/// main_nro.cpp (KaihenHostApi), and overlay_service_test.cpp (in-memory mock).
struct StorageOps {
    Result (*create_dir)(void* ctx, const char* path);
    Result (*read_file)(void* ctx, const char* path, void* buf, size_t cap, size_t* out_read);
    Result (*write_file)(void* ctx, const char* path, const void* data, size_t size);
    Result (*delete_file)(void* ctx, const char* path);
    u64    (*get_tick)(void* ctx);
    void*  ctx;
};

class OverlayService {
  public:
    static constexpr size_t kMaxApps          = KAIHEN_OVERLAY_MAX_APPS;
    static constexpr size_t kNotifyHistoryCap = 16;
    static constexpr char   kDefaultConfig[]  = "/kaihen/config/kaihen-overlay.cfg";

    void init(const StorageOps& ops, const char* config_path = kDefaultConfig);

    Result handle(u32 command_id, const void* input, size_t input_size,
                  void* output, size_t* output_size,
                  PluginServiceBuffers* buffers);

  private:
    struct AppSlot {
        bool active;
        u32  handle;
        u32  accent_rgba;
        u32  flags;
        bool badge_visible;
        char id[32];
        char display_name[48];
        char badge_text[64];
        char ovl_path[128];
    };

    struct NotifRecord {
        u32  id;
        char path[160];
    };

    void lock();
    void unlock();
    void ensureNotifDirLocked();
    u32  emitNotifyFileLocked(const char* title, const char* body, const char* source,
                              u32 style, u32 duration_ms);
    void dismissNotifyFileLocked(u32 toast_id);
    void loadSettingsLocked();
    Result saveSettingsLocked();
    u32  registeredAppCountLocked() const;

    static Result onSettingChanged(void* ctx, const KaihenPluginSetting* setting);

    std::atomic_flag lock_ = ATOMIC_FLAG_INIT;
    StorageOps ops_ = {};
    char config_path_[256] = {};
    bool notif_dir_ready_ = false;

    AppSlot apps_[kMaxApps] = {};
    u32 next_app_handle_ = 1;

    NotifRecord notif_ring_[kNotifyHistoryCap] = {};
    size_t notif_ring_head_ = 0;
    u32 next_toast_id_ = 1;

    KaihenPluginSetting settings_[1] = {};
    KaihenPluginSettingsTable settings_table_ = {};
};

} // namespace kaihen_overlay
