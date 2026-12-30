// SPDX-License-Identifier: ISC
// Host unit tests for kaihen-overlay's IPC service, JSON .notify emission,
// settings persistence, and app registry.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>

#include "../source/overlay_service.hpp"

namespace {

struct MockFs {
    std::set<std::string> dirs;
    std::map<std::string, std::string> files;
    u64 tick = 1000;
};

Result mockCreateDir(void* ctx, const char* path) {
    static_cast<MockFs*>(ctx)->dirs.insert(path);
    return 0;
}

Result mockReadFile(void* ctx, const char* path, void* buf, size_t cap, size_t* out_read) {
    auto* fs = static_cast<MockFs*>(ctx);
    auto it = fs->files.find(path);
    if (it == fs->files.end())
        return MAKERESULT(2, 1);
    const size_t n = it->second.size() < cap ? it->second.size() : cap;
    std::memcpy(buf, it->second.data(), n);
    if (out_read) *out_read = n;
    return 0;
}

Result mockWriteFile(void* ctx, const char* path, const void* data, size_t size) {
    static_cast<MockFs*>(ctx)->files[path].assign(static_cast<const char*>(data), size);
    return 0;
}

Result mockDeleteFile(void* ctx, const char* path) {
    auto* fs = static_cast<MockFs*>(ctx);
    return fs->files.erase(path) ? 0 : MAKERESULT(2, 1);
}

u64 mockGetTick(void* ctx) {
    return ++static_cast<MockFs*>(ctx)->tick;
}

kaihen_overlay::StorageOps makeOps(MockFs* fs) {
    return {mockCreateDir, mockReadFile, mockWriteFile, mockDeleteFile, mockGetTick, fs};
}

void testNotificationsAndEscaping() {
    MockFs fs;
    kaihen_overlay::OverlayService svc;
    svc.init(makeOps(&fs));

    KaihenOverlayToast toast = {};
    toast.style = KaihenOverlayToastStyle_Error;
    toast.duration_ms = 100; // clamped to 500
    std::snprintf(toast.title, sizeof(toast.title), "Crash \"foo\"");
    std::snprintf(toast.body, sizeof(toast.body), "Line 1\nPath\\bar\tOK");
    std::snprintf(toast.source_app, sizeof(toast.source_app), "my-app/1");

    PluginServiceBuffers bufs = {&toast, sizeof(toast), nullptr, 0, INVALID_HANDLE};
    u32 id = 0;
    size_t out_sz = 0;
    assert(R_SUCCEEDED(svc.handle(KaihenOverlayCmd_PushNotification, nullptr, 0,
                                  &id, &out_sz, &bufs)));
    assert(out_sz == sizeof(u32) && id == 1);
    assert(fs.dirs.count("/config/ultrahand/notifications") == 1);

    const std::string expected_path = "/config/ultrahand/notifications/my_app_1-1001_1.notify";
    assert(fs.files.count(expected_path) == 1);
    const std::string& json = fs.files[expected_path];
    assert(json.find("\"text\":\"Line 1\\nPath\\\\bar\\tOK\"") != std::string::npos);
    assert(json.find("\"title\":\"Crash \\\"foo\\\"\"") != std::string::npos);
    assert(json.find("\"style\":\"error\"") != std::string::npos);
    assert(json.find("\"priority\":30") != std::string::npos);
    assert(json.find("\"duration\":500") != std::string::npos);

    // Title-only toast promotes title into text and omits title field.
    KaihenOverlayToast title_only = {};
    title_only.style = KaihenOverlayToastStyle_Success;
    title_only.duration_ms = 99999; // clamped to 30000
    std::snprintf(title_only.title, sizeof(title_only.title), "Loaded OK");
    PluginServiceBuffers bufs2 = {&title_only, sizeof(title_only), nullptr, 0, INVALID_HANDLE};
    u32 id2 = 0;
    assert(R_SUCCEEDED(svc.handle(KaihenOverlayCmd_PushNotification, nullptr, 0,
                                  &id2, &out_sz, &bufs2)));
    assert(id2 == 2);
    const std::string path2 = "/config/ultrahand/notifications/kaihen-1002_2.notify";
    assert(fs.files.count(path2) == 1);
    assert(fs.files[path2].find("\"text\":\"Loaded OK\"") != std::string::npos);
    assert(fs.files[path2].find("\"title\":") == std::string::npos);
    assert(fs.files[path2].find("\"duration\":30000") != std::string::npos);

    // Dismiss single notification by ID, then dismiss all (0).
    u8 dummy[KAIHEN_PLUGIN_MESSAGE_SIZE] = {};
    assert(R_SUCCEEDED(svc.handle(KaihenOverlayCmd_DismissNotification, &id, sizeof(id),
                                  dummy, &out_sz, nullptr)));
    assert(fs.files.count(expected_path) == 0);
    assert(fs.files.count(path2) == 1);

    u32 all = 0;
    assert(R_SUCCEEDED(svc.handle(KaihenOverlayCmd_DismissNotification, &all, sizeof(all),
                                  dummy, &out_sz, nullptr)));
    assert(fs.files.count(path2) == 0);
}

void testSettingsAndToggle() {
    MockFs fs;
    kaihen_overlay::OverlayService svc;
    svc.init(makeOps(&fs));

    // Disable notifications via IPC and verify persistence + suppression.
    u8 off = 0;
    u8 dummy[KAIHEN_PLUGIN_MESSAGE_SIZE] = {};
    size_t out_sz = 0;
    assert(R_SUCCEEDED(svc.handle(KaihenOverlayCmd_SetNotificationsEnabled, &off, sizeof(off),
                                  dummy, &out_sz, nullptr)));
    assert(fs.files["/kaihen/config/kaihen-overlay.cfg"] == "notifications=0\n");

    KaihenOverlayToast toast = {};
    std::snprintf(toast.title, sizeof(toast.title), "Suppressed");
    PluginServiceBuffers bufs = {&toast, sizeof(toast), nullptr, 0, INVALID_HANDLE};
    u32 id = 0;
    assert(R_SUCCEEDED(svc.handle(KaihenOverlayCmd_PushNotification, nullptr, 0,
                                  &id, &out_sz, &bufs)));
    // Only the config file should exist, no .notify file written.
    assert(fs.files.size() == 1);

    // New service instance reloads notifications=0 from config.
    kaihen_overlay::OverlayService svc2;
    svc2.init(makeOps(&fs));
    KaihenOverlayStatus st = {};
    assert(R_SUCCEEDED(svc2.handle(KaihenOverlayCmd_GetStatus, nullptr, 0,
                                   &st, &out_sz, nullptr)));
    assert(out_sz == sizeof(st));
    assert(st.api_version == KAIHEN_OVERLAY_API_VERSION);
    assert(st.notifications_enabled == 0);

    // Re-enable via kaiHEN plugin settings API.
    KaihenPluginSettingRequest req = {};
    std::snprintf(req.key, sizeof(req.key), "notifications");
    req.value = 1;
    assert(R_SUCCEEDED(svc2.handle(KaihenPluginSettingsCommand_SetSetting, &req, sizeof(req),
                                   dummy, &out_sz, nullptr)));
    assert(fs.files["/kaihen/config/kaihen-overlay.cfg"] == "notifications=1\n");
}

void testAppRegistry() {
    MockFs fs;
    kaihen_overlay::OverlayService svc;
    svc.init(makeOps(&fs));

    KaihenOverlayAppDesc desc = {};
    std::snprintf(desc.id, sizeof(desc.id), "libinject");
    std::snprintf(desc.display_name, sizeof(desc.display_name), "MangoHud");
    std::snprintf(desc.badge_text, sizeof(desc.badge_text), "60 FPS");
    desc.flags = KaihenOverlayAppFlag_ShowBadge | KaihenOverlayAppFlag_NotifyOnRegister;

    PluginServiceBuffers reg_bufs = {&desc, sizeof(desc), nullptr, 0, INVALID_HANDLE};
    u32 h1 = 0;
    size_t out_sz = 0;
    assert(R_SUCCEEDED(svc.handle(KaihenOverlayCmd_RegisterApp, nullptr, 0,
                                  &h1, &out_sz, &reg_bufs)));
    assert(h1 == 1);
    assert(fs.files.size() == 1); // NotifyOnRegister wrote a .notify file

    // Re-registering same id updates in place and keeps same handle.
    u32 h2 = 0;
    desc.flags = KaihenOverlayAppFlag_ShowBadge;
    assert(R_SUCCEEDED(svc.handle(KaihenOverlayCmd_RegisterApp, nullptr, 0,
                                  &h2, &out_sz, &reg_bufs)));
    assert(h2 == h1);

    // Update status.
    KaihenOverlayAppStatusUpdate upd = {};
    upd.app_handle = h1;
    upd.visible = 1;
    std::snprintf(upd.badge_text, sizeof(upd.badge_text), "120 FPS");
    PluginServiceBuffers upd_bufs = {&upd, sizeof(upd), nullptr, 0, INVALID_HANDLE};
    u8 dummy[KAIHEN_PLUGIN_MESSAGE_SIZE] = {};
    assert(R_SUCCEEDED(svc.handle(KaihenOverlayCmd_UpdateAppStatus, nullptr, 0,
                                  dummy, &out_sz, &upd_bufs)));

    // List apps.
    KaihenOverlayAppInfo list[4] = {};
    PluginServiceBuffers list_bufs = {nullptr, 0, list, sizeof(list), INVALID_HANDLE};
    u32 start = 0, count = 0;
    assert(R_SUCCEEDED(svc.handle(KaihenOverlayCmd_ListApps, &start, sizeof(start),
                                  &count, &out_sz, &list_bufs)));
    assert(count == 1);
    assert(list[0].app_handle == h1);
    assert(std::strcmp(list[0].badge_text, "120 FPS") == 0);

    // Unregister.
    assert(R_SUCCEEDED(svc.handle(KaihenOverlayCmd_UnregisterApp, &h1, sizeof(h1),
                                  dummy, &out_sz, nullptr)));
    assert(R_SUCCEEDED(svc.handle(KaihenOverlayCmd_ListApps, &start, sizeof(start),
                                  &count, &out_sz, &list_bufs)));
    assert(count == 0);
}

} // namespace

int main() {
    testNotificationsAndEscaping();
    testSettingsAndToggle();
    testAppRegistry();
    std::puts("kaihen-overlay service test: PASS");
    return 0;
}
