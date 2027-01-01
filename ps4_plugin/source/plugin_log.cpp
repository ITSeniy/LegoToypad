#include "plugin_log.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <orbis/libkernel.h>

#include <Common.h>

namespace {

OrbisPthreadMutex g_logMutex;
bool g_logMutexReady = false;
int32_t g_logFd = -1;

} // namespace

void LogInit() {
    sceKernelMkdir(LEGOTOYPAD_DATA_DIR, 0777);
    sceKernelMkdir(LEGOTOYPAD_TAGS_DIR, 0777);

    if (!g_logMutexReady) {
        scePthreadMutexInit(&g_logMutex, nullptr, "ltp_log");
        g_logMutexReady = true;
    }

    g_logFd = sceKernelOpen(LEGOTOYPAD_LOG_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0777);
}

void LogShutdown() {
    if (g_logMutexReady) {
        scePthreadMutexLock(&g_logMutex);
        if (g_logFd >= 0) {
            sceKernelClose(g_logFd);
            g_logFd = -1;
        }
        scePthreadMutexUnlock(&g_logMutex);
        scePthreadMutexDestroy(&g_logMutex);
        g_logMutexReady = false;
    }
}

void LogPrintf(const char* fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    int len = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    if (len <= 0) {
        return;
    }
    if (len >= static_cast<int>(sizeof(buf))) {
        len = static_cast<int>(sizeof(buf) - 1);
    }

    klog("[LegoToypad] %s", buf);

    if (g_logMutexReady) {
        scePthreadMutexLock(&g_logMutex);
        if (g_logFd >= 0) {
            sceKernelWrite(g_logFd, buf, static_cast<size_t>(len));
            sceKernelFsync(g_logFd);
        }
        scePthreadMutexUnlock(&g_logMutex);
    }
}

void NotifyUser(const char* fmt, ...) {
    OrbisNotificationRequest req;
    memset(&req, 0, sizeof(req));
    req.type = NotificationRequest;
    req.unk3 = 0;
    req.useIconImageUri = 1;
    req.targetId = -1;

    va_list args;
    va_start(args, fmt);
    vsnprintf(req.message, sizeof(req.message), fmt, args);
    va_end(args);

    strncpy(req.iconUri, "cxml://psnotification/tex_icon_system", sizeof(req.iconUri) - 1);
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
    LogPrintf("Notify: %s\n", req.message);
}
