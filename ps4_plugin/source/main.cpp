#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <orbis/libkernel.h>

#include <Common.h>

#include "dimensions_toypad.h"
#include "overlay_hooks.h"
#include "overlay_ui.h"
#include "plugin_log.h"
#include "safe_hook.h"
#include "tcp_listener.h"
#include "usbd_hooks.h"

#define attr_module_hidden __attribute__((weak)) __attribute__((visibility("hidden")))
#define attr_public        __attribute__((visibility("default")))

extern "C" {

attr_public const char* g_pluginName = "legotoypad_ps4";
attr_public const char* g_pluginDesc = "LEGO Dimensions virtual Toypad + native DS4 overlay";
attr_public const char* g_pluginAuth = "LegoToypad";
attr_public uint32_t    g_pluginVersion = 0x00000310; // 3.10

} // extern "C"

namespace {

uint16_t ReadConfiguredPort() {
    const int32_t fd = sceKernelOpen(LEGOTOYPAD_DATA_DIR "/config.ini", O_RDONLY, 0);
    if (fd < 0) {
        return LegoToypadPS4::kDefaultListenerPort;
    }
    char buf[256]{};
    const size_t n = sceKernelRead(fd, buf, sizeof(buf) - 1);
    sceKernelClose(fd);
    buf[n] = '\0';

    const char* p = strstr(buf, "Port=");
    if (!p) {
        return LegoToypadPS4::kDefaultListenerPort;
    }
    const long val = strtol(p + 5, nullptr, 10);
    if (val >= 1 && val <= 65535) {
        return static_cast<uint16_t>(val);
    }
    return LegoToypadPS4::kDefaultListenerPort;
}

} // namespace

extern "C" {

int32_t attr_public plugin_load(int32_t argc, const char* argv[]) {
    (void)argc;
    (void)argv;

    LogInit();
    LogPrintf("========================================\n");
    LogPrintf("%s v0x%08x (Stage 3 Full Parity, build 11) loading...\n", g_pluginName, g_pluginVersion);

    LogPrintf("Step 1: Initializing Toypad + Overlay UI...\n");
    LegoToypadPS4::GetToypad().Init();
    LegoToypadPS4::GetOverlayUI().Init();

    LogPrintf("Step 2: Installing USB hooks...\n");
    if (!LegoToypadPS4::InstallUsbdHooks()) {
        LogPrintf("ERROR: failed to install libSceUsbd hooks\n");
        LegoToypadPS4::GetOverlayUI().Shutdown();
        LegoToypadPS4::GetToypad().Shutdown();
        return -1;
    }

    LogPrintf("Step 3: Installing Native Overlay hooks (Pad + VideoOut + GNM)...\n");
    if (!LegoToypadPS4::InstallOverlayHooks()) {
        LogPrintf("WARNING: overlay hooks failed — continuing with TCP-only mode\n");
    }

    const uint16_t port = ReadConfiguredPort();
    LogPrintf("Step 4: Starting TCP listener on port %u...\n", port);
    if (!LegoToypadPS4::StartTcpListener(port)) {
        LogPrintf("WARNING: TCP listener failed on port %u — overlay mode still active\n", port);
    }

    LogPrintf("Step 5: plugin_load completed successfully\n");
    return 0;
}

int32_t attr_public plugin_unload(int32_t argc, const char* argv[]) {
    (void)argc;
    (void)argv;

    LogPrintf("%s unloading...\n", g_pluginName);
    LegoToypadPS4::RemoveOverlayHooks();
    LegoToypadPS4::GetOverlayUI().Shutdown();
    LegoToypadPS4::StopTcpListener();
    LegoToypadPS4::RemoveUsbdHooks();
    LegoToypadPS4::DestroySafeHookPool();
    LegoToypadPS4::GetToypad().Shutdown();
    LogShutdown();
    return 0;
}

int32_t attr_module_hidden module_start(int64_t argc, const void* args) {
    (void)argc;
    (void)args;
    return 0;
}

int32_t attr_module_hidden module_stop(int64_t argc, const void* args) {
    (void)argc;
    (void)args;
    return 0;
}

} // extern "C"
