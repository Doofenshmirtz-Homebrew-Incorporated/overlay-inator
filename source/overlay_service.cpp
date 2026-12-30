// SPDX-License-Identifier: ISC
#include "overlay_service.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace kaihen_overlay {
namespace {

constexpr size_t kConfigMaxSize     = 512;
constexpr u32    kDefaultDurationMs = 3500;
constexpr u32    kMinDurationMs     = 500;
constexpr u32    kMaxDurationMs     = 30000;
constexpr char   kNotifDir[]        = "/config/ultrahand/notifications";

void sanitizeTag(const char* src, char* out, size_t cap) {
    size_t j = 0;
    if (src) {
        for (size_t i = 0; src[i] != '\0' && j + 1 < cap; ++i) {
            const unsigned char c = static_cast<unsigned char>(src[i]);
            const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                            (c >= '0' && c <= '9') || c == '_';
            out[j++] = ok ? static_cast<char>(c) : '_';
        }
    }
    if (j == 0) {
        std::snprintf(out, cap, "%s", "kaihen");
        return;
    }
    out[j] = '\0';
}

size_t appendJsonEscaped(char* dst, size_t pos, size_t cap, const char* s) {
    if (!s || pos + 1 >= cap)
        return pos;
    for (; *s && pos + 2 < cap; ++s) {
        const unsigned char c = static_cast<unsigned char>(*s);
        if (c == '"' || c == '\\') {
            if (pos + 3 >= cap) break;
            dst[pos++] = '\\';
            dst[pos++] = static_cast<char>(c);
        } else if (c == '\n') {
            if (pos + 3 >= cap) break;
            dst[pos++] = '\\';
            dst[pos++] = 'n';
        } else if (c == '\r') {
            continue;
        } else if (c == '\t') {
            if (pos + 3 >= cap) break;
            dst[pos++] = '\\';
            dst[pos++] = 't';
        } else if (c >= 0x20) {
            dst[pos++] = static_cast<char>(c);
        }
    }
    dst[pos] = '\0';
    return pos;
}

int priorityForStyle(u32 style) {
    switch (style) {
    case KaihenOverlayToastStyle_Error:       return 30;
    case KaihenOverlayToastStyle_Warning:     return 25;
    case KaihenOverlayToastStyle_Achievement: return 25;
    default:                                  return 20;
    }
}

const char* styleNameForToast(u32 style) {
    switch (style) {
    case KaihenOverlayToastStyle_Success:     return "success";
    case KaihenOverlayToastStyle_Warning:     return "warning";
    case KaihenOverlayToastStyle_Error:       return "error";
    case KaihenOverlayToastStyle_Achievement: return "achievement";
    case KaihenOverlayToastStyle_Info:
    case KaihenOverlayToastStyle_AppLaunch:
    default:                                  return "info";
    }
}

} // namespace

void OverlayService::lock() {
    while (lock_.test_and_set(std::memory_order_acquire)) {}
}

void OverlayService::unlock() {
    lock_.clear(std::memory_order_release);
}

void OverlayService::init(const StorageOps& ops, const char* config_path) {
    lock_.clear(std::memory_order_relaxed);
    ops_ = ops;
    notif_dir_ready_ = false;
    std::memset(apps_, 0, sizeof(apps_));
    next_app_handle_ = 1;
    std::memset(notif_ring_, 0, sizeof(notif_ring_));
    notif_ring_head_ = 0;
    next_toast_id_ = 1;

    config_path_[0] = '\0';
    if (config_path)
        std::snprintf(config_path_, sizeof(config_path_), "%s", config_path);

    settings_[0] = { "notifications", "Notifications", KaihenPluginSetting_Bool,
                     1, 0, 1, 1, {0, 0, 0} };
    settings_table_.name     = "kaiHEN Overlay";
    settings_table_.settings = settings_;
    settings_table_.count    = 1;
    settings_table_.apply    = onSettingChanged;
    settings_table_.context  = this;

    lock();
    loadSettingsLocked();
    unlock();
}

void OverlayService::ensureNotifDirLocked() {
    if (!ops_.create_dir || notif_dir_ready_)
        return;
    (void)ops_.create_dir(ops_.ctx, "/config");
    (void)ops_.create_dir(ops_.ctx, "/config/ultrahand");
    (void)ops_.create_dir(ops_.ctx, kNotifDir);
    notif_dir_ready_ = true;
}

u32 OverlayService::emitNotifyFileLocked(const char* title, const char* body,
                                         const char* source, u32 style,
                                         u32 duration_ms) {
    const u32 id = next_toast_id_++;
    if (!next_toast_id_) next_toast_id_ = 1;

    if (!ops_.write_file || settings_[0].value == 0)
        return id;

    const bool has_title = title && title[0] != '\0';
    const bool has_body  = body && body[0] != '\0';
    if (!has_title && !has_body)
        return id;

    ensureNotifDirLocked();

    u32 dur = duration_ms ? duration_ms : kDefaultDurationMs;
    if (dur < kMinDurationMs) dur = kMinDurationMs;
    if (dur > kMaxDurationMs) dur = kMaxDurationMs;

    // Ultrahand requires non-empty "text"; when body is empty promote title to text.
    const char* json_title = (has_title && has_body) ? title : "";
    const char* json_text  = has_body ? body : title;

    char json[640];
    size_t n = 0;
    n += static_cast<size_t>(std::snprintf(json + n, sizeof(json) - n, "{\"text\":\""));
    n = appendJsonEscaped(json, n, sizeof(json) - 224, json_text);
    if (json_title[0] != '\0') {
        n += static_cast<size_t>(std::snprintf(json + n, sizeof(json) - n, "\",\"title\":\""));
        n = appendJsonEscaped(json, n, sizeof(json) - 144, json_title);
    }
    const int tail = std::snprintf(
        json + n, sizeof(json) - n,
        "\",\"style\":\"%s\",\"font_size\":20,\"alignment\":\"left\","
        "\"priority\":%d,\"duration\":%u,\"show_time\":false,\"live\":true}\n",
        styleNameForToast(style), priorityForStyle(style), static_cast<unsigned>(dur));
    if (tail <= 0 || n + static_cast<size_t>(tail) >= sizeof(json))
        return id;
    n += static_cast<size_t>(tail);

    char tag[24];
    sanitizeTag(source, tag, sizeof(tag));

    char path[160] = {};
    const u64 tick = ops_.get_tick ? ops_.get_tick(ops_.ctx) : 0;
    std::snprintf(path, sizeof(path), "%s/%s-%llu_%u.notify",
                  kNotifDir, tag,
                  static_cast<unsigned long long>(tick),
                  static_cast<unsigned>(id));

    if (ops_.delete_file)
        (void)ops_.delete_file(ops_.ctx, path);
    if (R_SUCCEEDED(ops_.write_file(ops_.ctx, path, json, n))) {
        NotifRecord& rec = notif_ring_[notif_ring_head_ % kNotifyHistoryCap];
        notif_ring_head_++;
        rec.id = id;
        std::snprintf(rec.path, sizeof(rec.path), "%s", path);
    }
    return id;
}

void OverlayService::dismissNotifyFileLocked(u32 toast_id) {
    if (!ops_.delete_file)
        return;
    for (NotifRecord& rec : notif_ring_) {
        if (!rec.path[0])
            continue;
        if (toast_id == 0 || rec.id == toast_id) {
            (void)ops_.delete_file(ops_.ctx, rec.path);
            rec.id = 0;
            rec.path[0] = '\0';
        }
    }
}

void OverlayService::loadSettingsLocked() {
    if (!ops_.read_file || !config_path_[0])
        return;
    char text[kConfigMaxSize + 1] = {};
    size_t count = 0;
    if (R_FAILED(ops_.read_file(ops_.ctx, config_path_, text, kConfigMaxSize, &count)))
        return;
    if (count > kConfigMaxSize)
        count = kConfigMaxSize;
    text[count] = '\0';

    for (char* line = text; line && *line;) {
        char* next = std::strchr(line, '\n');
        if (next)
            *next++ = '\0';
        char* eq = std::strchr(line, '=');
        if (eq) {
            *eq = '\0';
            char* end = nullptr;
            const unsigned long value = std::strtoul(eq + 1, &end, 10);
            const bool parsed = end != eq + 1 && (*end == '\0' || *end == '\r');
            for (KaihenPluginSetting& setting : settings_) {
                if (!parsed || std::strcmp(setting.key, line) != 0)
                    continue;
                if (value >= setting.min && value <= setting.max)
                    setting.value = static_cast<u8>(value);
                break;
            }
        }
        line = next;
    }
}

Result OverlayService::saveSettingsLocked() {
    if (!ops_.write_file || !config_path_[0])
        return 0;
    char text[kConfigMaxSize] = {};
    size_t length = 0;
    for (const KaihenPluginSetting& setting : settings_) {
        const int n = std::snprintf(text + length, sizeof(text) - length, "%s=%u\n",
                                    setting.key, static_cast<unsigned>(setting.value));
        if (n < 0 || static_cast<size_t>(n) >= sizeof(text) - length)
            return MAKERESULT(Module_Libnx, LibnxError_BadInput);
        length += static_cast<size_t>(n);
    }
    if (ops_.create_dir) {
        (void)ops_.create_dir(ops_.ctx, "/kaihen");
        (void)ops_.create_dir(ops_.ctx, "/kaihen/config");
    }
    return ops_.write_file(ops_.ctx, config_path_, text, length);
}

Result OverlayService::onSettingChanged(void* ctx, const KaihenPluginSetting* setting) {
    auto* self = static_cast<OverlayService*>(ctx);
    if (!self || !setting)
        return 0;
    self->lock();
    const Result rc = self->saveSettingsLocked();
    self->unlock();
    return rc;
}

u32 OverlayService::registeredAppCountLocked() const {
    u32 count = 0;
    for (const AppSlot& slot : apps_)
        if (slot.active) count++;
    return count;
}

Result OverlayService::handle(u32 command_id, const void* input, size_t input_size,
                              void* output, size_t* output_size,
                              PluginServiceBuffers* buffers) {
    if (!output || !output_size)
        return MAKERESULT(Module_Libnx, LibnxError_BadInput);
    *output_size = 0;

    if (command_id == KaihenPluginSettingsCommand_GetInfo ||
        command_id == KaihenPluginSettingsCommand_GetSetting ||
        command_id == KaihenPluginSettingsCommand_SetSetting) {
        return kaihenPluginSettingsHandle(&settings_table_, command_id,
                                          input, input_size, output, output_size);
    }

    switch (command_id) {
    case KaihenOverlayCmd_GetStatus: {
        KaihenOverlayStatus st{};
        st.api_version = KAIHEN_OVERLAY_API_VERSION;
        lock();
        st.vi2_ready             = 1;
        st.route_active          = 0;
        st.notifications_enabled = settings_[0].value ? 1 : 0;
        st.active_toast_count    = 0;
        st.registered_app_count  = registeredAppCountLocked();
        unlock();
        st.ovl_active = 0;
        std::snprintf(st.current_ovl, sizeof(st.current_ovl), "%s", "ovlmenu");
        std::memcpy(output, &st, sizeof(st));
        *output_size = sizeof(st);
        return 0;
    }
    case KaihenOverlayCmd_PushNotification: {
        if (!buffers || !buffers->send_buf || buffers->send_buf_size < sizeof(KaihenOverlayToast))
            return MAKERESULT(Module_Libnx, LibnxError_BadInput);
        KaihenOverlayToast wire{};
        std::memcpy(&wire, buffers->send_buf, sizeof(wire));
        wire.title[sizeof(wire.title) - 1]           = '\0';
        wire.body[sizeof(wire.body) - 1]             = '\0';
        wire.source_app[sizeof(wire.source_app) - 1] = '\0';

        lock();
        const u32 id = emitNotifyFileLocked(wire.title, wire.body, wire.source_app,
                                            wire.style, wire.duration_ms);
        unlock();

        std::memcpy(output, &id, sizeof(id));
        *output_size = sizeof(id);
        return 0;
    }
    case KaihenOverlayCmd_DismissNotification: {
        u32 toast_id = 0;
        if (input && input_size >= sizeof(toast_id))
            std::memcpy(&toast_id, input, sizeof(toast_id));
        lock();
        dismissNotifyFileLocked(toast_id);
        unlock();
        return 0;
    }
    case KaihenOverlayCmd_SetNotificationsEnabled: {
        if (!input || input_size < sizeof(u8))
            return MAKERESULT(Module_Libnx, LibnxError_BadInput);
        const bool enabled = static_cast<const u8*>(input)[0] != 0;
        lock();
        settings_[0].value = enabled ? 1 : 0;
        const Result rc = saveSettingsLocked();
        unlock();
        return rc;
    }
    case KaihenOverlayCmd_RegisterApp: {
        if (!buffers || !buffers->send_buf || buffers->send_buf_size < sizeof(KaihenOverlayAppDesc))
            return MAKERESULT(Module_Libnx, LibnxError_BadInput);
        KaihenOverlayAppDesc desc{};
        std::memcpy(&desc, buffers->send_buf, sizeof(desc));
        desc.id[sizeof(desc.id) - 1]                     = '\0';
        desc.display_name[sizeof(desc.display_name) - 1] = '\0';
        desc.badge_text[sizeof(desc.badge_text) - 1]     = '\0';
        desc.ovl_path[sizeof(desc.ovl_path) - 1]         = '\0';

        u32 handle = 0;
        lock();
        AppSlot* target = nullptr;
        for (AppSlot& slot : apps_) {
            if (slot.active && desc.id[0] && std::strcmp(slot.id, desc.id) == 0) {
                target = &slot;
                break;
            }
        }
        if (!target) {
            for (AppSlot& slot : apps_) {
                if (!slot.active) {
                    target = &slot;
                    break;
                }
            }
        }
        if (target) {
            if (!target->active) {
                target->handle = next_app_handle_++;
                if (!next_app_handle_) next_app_handle_ = 1;
                target->active = true;
            }
            target->accent_rgba   = desc.accent_rgba;
            target->flags         = desc.flags;
            target->badge_visible = (desc.flags & KaihenOverlayAppFlag_ShowBadge) != 0;
            std::memcpy(target->id, desc.id, sizeof(target->id));
            std::memcpy(target->display_name, desc.display_name, sizeof(target->display_name));
            std::memcpy(target->badge_text, desc.badge_text, sizeof(target->badge_text));
            std::memcpy(target->ovl_path, desc.ovl_path, sizeof(target->ovl_path));
            handle = target->handle;
            if (desc.flags & KaihenOverlayAppFlag_NotifyOnRegister) {
                const char* label = target->display_name[0] ? target->display_name : target->id;
                emitNotifyFileLocked(label, "Loaded", target->id,
                                     KaihenOverlayToastStyle_AppLaunch, kDefaultDurationMs);
            }
        }
        unlock();

        std::memcpy(output, &handle, sizeof(handle));
        *output_size = sizeof(handle);
        return handle ? 0 : MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
    }
    case KaihenOverlayCmd_UnregisterApp: {
        if (!input || input_size < sizeof(u32))
            return MAKERESULT(Module_Libnx, LibnxError_BadInput);
        u32 handle = 0;
        std::memcpy(&handle, input, sizeof(handle));
        bool ok = false;
        lock();
        for (AppSlot& slot : apps_) {
            if (slot.active && slot.handle == handle) {
                std::memset(&slot, 0, sizeof(slot));
                ok = true;
                break;
            }
        }
        unlock();
        return ok ? 0 : MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }
    case KaihenOverlayCmd_UpdateAppStatus: {
        if (!buffers || !buffers->send_buf ||
            buffers->send_buf_size < sizeof(KaihenOverlayAppStatusUpdate))
            return MAKERESULT(Module_Libnx, LibnxError_BadInput);
        KaihenOverlayAppStatusUpdate upd{};
        std::memcpy(&upd, buffers->send_buf, sizeof(upd));
        upd.badge_text[sizeof(upd.badge_text) - 1] = '\0';

        bool ok = false;
        lock();
        for (AppSlot& slot : apps_) {
            if (slot.active && slot.handle == upd.app_handle) {
                std::memcpy(slot.badge_text, upd.badge_text, sizeof(slot.badge_text));
                if (upd.accent_rgba)
                    slot.accent_rgba = upd.accent_rgba;
                slot.badge_visible = upd.visible != 0;
                ok = true;
                break;
            }
        }
        unlock();
        return ok ? 0 : MAKERESULT(Module_Libnx, LibnxError_NotFound);
    }
    case KaihenOverlayCmd_ListApps: {
        u32 start_index = 0;
        if (input && input_size >= sizeof(start_index))
            std::memcpy(&start_index, input, sizeof(start_index));
        u32 count = 0;
        if (buffers && buffers->recv_buf && buffers->recv_buf_size >= sizeof(KaihenOverlayAppInfo)) {
            const size_t max_apps = buffers->recv_buf_size / sizeof(KaihenOverlayAppInfo);
            auto* out_arr = static_cast<KaihenOverlayAppInfo*>(buffers->recv_buf);
            lock();
            u32 seen = 0;
            for (const AppSlot& slot : apps_) {
                if (!slot.active)
                    continue;
                if (seen++ < start_index)
                    continue;
                if (count >= max_apps)
                    break;
                KaihenOverlayAppInfo info{};
                info.app_handle    = slot.handle;
                info.accent_rgba   = slot.accent_rgba;
                info.flags         = slot.flags;
                info.badge_visible = slot.badge_visible ? 1 : 0;
                std::memcpy(info.id, slot.id, sizeof(info.id));
                std::memcpy(info.display_name, slot.display_name, sizeof(info.display_name));
                std::memcpy(info.badge_text, slot.badge_text, sizeof(info.badge_text));
                std::memcpy(info.ovl_path, slot.ovl_path, sizeof(info.ovl_path));
                out_arr[count++] = info;
            }
            unlock();
        }
        std::memcpy(output, &count, sizeof(count));
        *output_size = sizeof(count);
        return 0;
    }
    case KaihenOverlayCmd_SetHookActive:
        return 0;
    case KaihenOverlayCmd_OvlGetState: {
        KaihenOvlDisplayState st{};
        st.fb_width   = KAIHEN_OVL_FB_MAX_W;
        st.fb_height  = KAIHEN_OVL_FB_MAX_H;
        st.fb_format  = KaihenOvlFbFormat_RGBA4444;
        st.ovl_loaded = 1;
        st.active     = 0;
        std::snprintf(st.current_ovl, sizeof(st.current_ovl), "%s", "ovlmenu.ovl");
        std::memcpy(output, &st, sizeof(st));
        *output_size = sizeof(st);
        return 0;
    }
    case KaihenOverlayCmd_OvlSetVisible: {
        u32 active = 0;
        std::memcpy(output, &active, sizeof(active));
        *output_size = sizeof(active);
        return 0;
    }
    default:
        return KAIHEN_RESULT_UNKNOWN_COMMAND;
    }
}

} // namespace kaihen_overlay
