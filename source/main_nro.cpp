// SPDX-License-Identifier: ISC
// Dynamically loaded .nro entrypoint for kaihen-overlay inside plugin-host.nso.
// Install at /kaihen/plugins/kaihen-overlay/kaihen-overlay.nro (do not install
// both .nso and .nro at the same time).
#include <switch/arm/counter.h>
#include <kaihen/plugin_nro.h>

#include "overlay_service.hpp"

namespace {

struct NroContext {
    const KaihenHostApi* host;
    kaihen_overlay::OverlayService service;
};

NroContext g_ctx = {};

Result hostCreateDir(void* ctx, const char* path) {
    auto* c = static_cast<NroContext*>(ctx);
    return (c && c->host && c->host->fs_create_dir)
        ? c->host->fs_create_dir(path)
        : MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
}

Result hostReadFile(void* ctx, const char* path, void* buf, size_t cap, size_t* out_read) {
    if (out_read) *out_read = 0;
    auto* c = static_cast<NroContext*>(ctx);
    if (!c || !c->host || !c->host->fs_open_file || !c->host->fs_read_file ||
        !c->host->fs_close_file)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    void* file = nullptr;
    Result rc = c->host->fs_open_file(path, KAIHEN_FS_OPEN_READ, &file);
    if (R_FAILED(rc))
        return rc;
    size_t rd = 0;
    rc = c->host->fs_read_file(file, 0, buf, cap, &rd);
    c->host->fs_close_file(file);
    if (R_SUCCEEDED(rc) && out_read)
        *out_read = rd;
    return rc;
}

Result hostWriteFile(void* ctx, const char* path, const void* data, size_t size) {
    auto* c = static_cast<NroContext*>(ctx);
    if (!c || !c->host || !c->host->fs_open_file || !c->host->fs_write_file ||
        !c->host->fs_close_file)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    if (c->host->fs_delete_file)
        (void)c->host->fs_delete_file(path);
    if (c->host->fs_create_file)
        (void)c->host->fs_create_file(path, size);
    void* file = nullptr;
    Result rc = c->host->fs_open_file(path, KAIHEN_FS_OPEN_WRITE, &file);
    if (R_FAILED(rc))
        return rc;
    if (size > 0)
        rc = c->host->fs_write_file(file, 0, data, size);
    if (R_SUCCEEDED(rc) && c->host->fs_flush_file)
        (void)c->host->fs_flush_file(file);
    c->host->fs_close_file(file);
    return rc;
}

Result hostDeleteFile(void* ctx, const char* path) {
    auto* c = static_cast<NroContext*>(ctx);
    return (c && c->host && c->host->fs_delete_file)
        ? c->host->fs_delete_file(path)
        : MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
}

u64 hostGetTick(void*) {
    return armGetSystemTick();
}

Result nroInit(const KaihenHostApi* host, void** out_ctx) {
    g_ctx.host = host;
    const kaihen_overlay::StorageOps ops = {
        hostCreateDir,
        hostReadFile,
        hostWriteFile,
        hostDeleteFile,
        hostGetTick,
        &g_ctx,
    };
    g_ctx.service.init(ops);
    if (host->log)
        host->log(KAIHEN_OVERLAY_PLUGIN_NAME, "initialized (.nro)");
    *out_ctx = &g_ctx;
    return 0;
}

void nroShutdown(void* ctx) {
    auto* c = static_cast<NroContext*>(ctx);
    if (c && c->host && c->host->log)
        c->host->log(KAIHEN_OVERLAY_PLUGIN_NAME, "shutdown");
}

Result nroHandleCmd(u32 cmd_id, const void* input, size_t input_size,
                    void* output, size_t* output_size,
                    PluginServiceBuffers* buffers, void* ctx) {
    auto* c = static_cast<NroContext*>(ctx);
    return c->service.handle(cmd_id, input, input_size, output, output_size, buffers);
}

} // namespace

KAIHEN_DEFINE_NRO_PLUGIN(KAIHEN_OVERLAY_PLUGIN_NAME, nroInit, nroShutdown, nroHandleCmd, nullptr)
