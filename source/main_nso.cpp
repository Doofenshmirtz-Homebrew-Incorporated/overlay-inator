// SPDX-License-Identifier: ISC
// Standalone .nso entrypoint for kaihen-overlay.
// Install at /kaihen/plugins/kaihen-overlay/kaihen-overlay.nso (compatible with
// both upstream kaiHEN 1.0.0+ and okaihen; works alongside stock Ultrahand
// v2.7.0 + ppkantorski/nx-ovlloader v2.1.0).
#include <cstdio>
#include <cstring>
#include <switch.h>
#include <switch/arm/counter.h>
#include <kaihen/plugin.h>

#include "overlay_service.hpp"

extern "C" {
u32 __nx_applet_type = AppletType_None;
size_t __nx_heap_size = 0x200000;
u32 __nx_fs_num_sessions = 1;
void __appInit(void) {}
void __appExit(void) {}
}

namespace {

FsFileSystem g_sd = {};
bool g_sd_open = false;
kaihen_overlay::OverlayService g_service;

Result sdCreateDir(void*, const char* path) {
    if (!g_sd_open || !path)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    char buf[FS_MAX_PATH] = {};
    std::snprintf(buf, sizeof(buf), "%s", path);
    return fsFsCreateDirectory(&g_sd, buf);
}

Result sdReadFile(void*, const char* path, void* buf, size_t cap, size_t* out_read) {
    if (out_read) *out_read = 0;
    if (!g_sd_open || !path || !buf)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    char p[FS_MAX_PATH] = {};
    std::snprintf(p, sizeof(p), "%s", path);
    FsFile f = {};
    Result rc = fsFsOpenFile(&g_sd, p, FsOpenMode_Read, &f);
    if (R_FAILED(rc))
        return rc;
    u64 count = 0;
    rc = fsFileRead(&f, 0, buf, cap, FsReadOption_None, &count);
    fsFileClose(&f);
    if (R_SUCCEEDED(rc) && out_read)
        *out_read = static_cast<size_t>(count);
    return rc;
}

Result sdWriteFile(void*, const char* path, const void* data, size_t size) {
    if (!g_sd_open || !path || (!data && size))
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    char p[FS_MAX_PATH] = {};
    std::snprintf(p, sizeof(p), "%s", path);
    FsFile f = {};
    Result rc = fsFsOpenFile(&g_sd, p, FsOpenMode_Write, &f);
    if (R_FAILED(rc)) {
        (void)fsFsCreateFile(&g_sd, p, static_cast<s64>(size), 0);
        rc = fsFsOpenFile(&g_sd, p, FsOpenMode_Write, &f);
    }
    if (R_FAILED(rc))
        return rc;
    rc = fsFileSetSize(&f, static_cast<s64>(size));
    if (R_SUCCEEDED(rc) && size > 0)
        rc = fsFileWrite(&f, 0, data, size, FsWriteOption_Flush);
    fsFileClose(&f);
    return rc;
}

Result sdDeleteFile(void*, const char* path) {
    if (!g_sd_open || !path)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    char p[FS_MAX_PATH] = {};
    std::snprintf(p, sizeof(p), "%s", path);
    return fsFsDeleteFile(&g_sd, p);
}

u64 getTick(void*) {
    return armGetSystemTick();
}

Result handleCommand(u32 command_id, const void* input, size_t input_size,
                     void* output, size_t* output_size,
                     PluginServiceBuffers* buffers, void* context) {
    auto* svc = static_cast<kaihen_overlay::OverlayService*>(context);
    return svc->handle(command_id, input, input_size, output, output_size, buffers);
}

int pluginMain(void*) {
    Handle ready = INVALID_HANDLE;
    Handle control = INVALID_HANDLE;
    if (R_FAILED(pluginRuntimeInitializeWithService(&ready, &control)))
        return 1;

    if (R_SUCCEEDED(fsInitialize())) {
        if (R_SUCCEEDED(fsOpenSdCardFileSystem(&g_sd))) {
            serviceConvertToDomain(&g_sd.s);
            g_sd_open = true;
        }
    }

    const kaihen_overlay::StorageOps ops = {
        sdCreateDir,
        sdReadFile,
        sdWriteFile,
        sdDeleteFile,
        getTick,
        nullptr,
    };
    g_service.init(ops);

    PluginService service = {};
    Handle exit_event = INVALID_HANDLE;
    const bool serving =
        control != INVALID_HANDLE &&
        R_SUCCEEDED(pluginServiceStartEx(&service, control, handleCommand, &g_service));
    if (serving)
        (void)pluginServiceAcceptExit(&service, &exit_event);

    if (ready != INVALID_HANDLE) {
        svcSignalEvent(ready);
        svcCloseHandle(ready);
    }

    if (serving) {
        if (exit_event != INVALID_HANDLE) {
            s32 idx = -1;
            (void)svcWaitSynchronization(&idx, &exit_event, 1, UINT64_MAX);
        } else {
            for (;;)
                svcSleepThread(1000000000ULL);
        }
        (void)pluginServiceStop(&service);
    }

    if (control != INVALID_HANDLE)
        svcCloseHandle(control);
    if (g_sd_open) {
        fsFsClose(&g_sd);
        g_sd_open = false;
    }
    fsExit();
    pluginRuntimeExit();
    return 0;
}

} // namespace

int main() {
    return pluginRunWithStack(pluginMain, nullptr, KAIHEN_PLUGIN_DEFAULT_STACK_SIZE);
}
