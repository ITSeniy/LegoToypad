#include "tcp_listener.h"
#include "dimensions_toypad.h"
#include "plugin_log.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <orbis/libkernel.h>

namespace LegoToypadPS4 {

namespace {

constexpr uint8_t kLoadCommand = 0x01;
constexpr uint8_t kRemoveCommand = 0x02;
constexpr uint8_t kMoveCommand = 0x03;
constexpr uint8_t kGetLedCommand = 0x04;

constexpr size_t  kHeaderSize = 5;
constexpr uint8_t kLedProtocolVersion = 2;
constexpr size_t  kLedResponseSize = 4 + 3 * 12;

constexpr uint32_t kRemoveThenLoadDelayUs = 100000u; // 100 ms
constexpr uint32_t kMovePickupDelayUs = 500000u;     // 500 ms

volatile bool g_running = false;
int           g_listenFd = -1;
uint16_t      g_listenPort = kDefaultListenerPort;
OrbisPthread  g_listenerThread{};
bool          g_threadStarted = false;

bool RecvAll(int fd, uint8_t* dst, size_t len) {
    while (len > 0) {
        const ssize_t got = recv(fd, dst, len, 0);
        if (got <= 0) {
            return false;
        }
        dst += got;
        len -= static_cast<size_t>(got);
    }
    return true;
}

bool SendAll(int fd, const uint8_t* src, size_t len) {
    while (len > 0) {
        const ssize_t sent = send(fd, src, len, 0);
        if (sent <= 0) {
            return false;
        }
        src += sent;
        len -= static_cast<size_t>(sent);
    }
    return true;
}

// Extracts the filename component of a Windows/POSIX path and maps it under
// /data/LegoToypad/tags/<sanitized_name> so vehicle upgrades persist on PS4 HDD.
void MapRemoteTagPath(const char* rawPath, size_t rawLen, char outPath[kMaxPathLen]) {
    outPath[0] = '\0';
    if (!rawPath || rawLen == 0) {
        return;
    }

    size_t start = 0;
    for (size_t i = 0; i < rawLen; ++i) {
        if (rawPath[i] == '\\' || rawPath[i] == '/') {
            start = i + 1;
        }
    }

    char cleanName[160];
    size_t outIdx = 0;
    for (size_t i = start; i < rawLen && outIdx + 1 < sizeof(cleanName); ++i) {
        const unsigned char ch = static_cast<unsigned char>(rawPath[i]);
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
            (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-' || ch == ' ') {
            cleanName[outIdx++] = static_cast<char>(ch);
        } else {
            cleanName[outIdx++] = '_';
        }
    }
    cleanName[outIdx] = '\0';

    if (outIdx == 0 || strcmp(cleanName, ".") == 0 || strcmp(cleanName, "..") == 0) {
        return;
    }

    snprintf(outPath, kMaxPathLen, "%s/%s", LEGOTOYPAD_TAGS_DIR, cleanName);
}

bool TryLoadExistingTag(const char* path, uint8_t outTag[kTagSize]) {
    if (!path || path[0] == '\0') {
        return false;
    }
    const int32_t fd = sceKernelOpen(path, O_RDONLY, 0);
    if (fd < 0) {
        return false;
    }
    const size_t got = sceKernelRead(fd, outTag, kTagSize);
    sceKernelClose(fd);
    return got == kTagSize;
}

void HandleClient(int clientFd) {
    timeval tv{};
    tv.tv_sec = 2;
    tv.tv_usec = 0;
    setsockopt(clientFd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(clientFd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    while (g_running) {
        uint8_t header[kHeaderSize];
        if (!RecvAll(clientFd, header, sizeof(header))) {
            return;
        }

        const uint8_t command = header[0];
        const uint8_t pad = header[1];
        const uint8_t slot = header[2];

        if (command != kGetLedCommand && (pad < 1 || pad > 3 || slot >= kMaxSlots)) {
            LogPrintf("TCP rejected cmd=0x%02X pad=%u slot=%u\n", command, pad, slot);
            return;
        }

        switch (command) {
        case kLoadCommand: {
            uint8_t tag[kTagSize];
            if (!RecvAll(clientFd, tag, sizeof(tag))) {
                return;
            }
            uint8_t lenBytes[2];
            if (!RecvAll(clientFd, lenBytes, sizeof(lenBytes))) {
                return;
            }
            const uint16_t pathLen = static_cast<uint16_t>(lenBytes[0] | (lenBytes[1] << 8));

            char rawPath[512]{};
            size_t savedRawLen = 0;
            if (pathLen > 0) {
                uint16_t remaining = pathLen;
                while (remaining > 0) {
                    uint8_t chunk[128];
                    const size_t toRead = remaining < sizeof(chunk) ? remaining : sizeof(chunk);
                    if (!RecvAll(clientFd, chunk, toRead)) {
                        return;
                    }
                    const size_t room = (sizeof(rawPath) - 1) - savedRawLen;
                    const size_t copyNow = toRead < room ? toRead : room;
                    if (copyNow > 0) {
                        memcpy(rawPath + savedRawLen, chunk, copyNow);
                        savedRawLen += copyNow;
                    }
                    remaining -= static_cast<uint16_t>(toRead);
                }
                rawPath[savedRawLen] = '\0';
            }

            char ps4SavePath[kMaxPathLen]{};
            MapRemoteTagPath(rawPath, savedRawLen, ps4SavePath);

            // If this writable tag already has saved upgrades on PS4 HDD, prefer the PS4 copy.
            if (ps4SavePath[0] != '\0') {
                uint8_t persisted[kTagSize];
                if (TryLoadExistingTag(ps4SavePath, persisted)) {
                    memcpy(tag, persisted, kTagSize);
                }
            }

            GetToypad().RemoveFigure(pad, slot, true);
            sceKernelUsleep(kRemoveThenLoadDelayUs);
            const uint32_t figId = GetToypad().LoadFigure(tag, ps4SavePath, pad, slot);
            LogPrintf("TCP LOAD pad=%u slot=%u id=%u path=%s\n",
                      pad, slot, figId, ps4SavePath[0] ? ps4SavePath : "<memory>");
            break;
        }
        case kRemoveCommand: {
            GetToypad().RemoveFigure(pad, slot, true);
            LogPrintf("TCP REMOVE pad=%u slot=%u\n", pad, slot);
            break;
        }
        case kMoveCommand: {
            const uint8_t srcPad = header[3];
            const uint8_t srcSlot = header[4];
            if (srcPad < 1 || srcPad > 3 || srcSlot >= kMaxSlots) {
                LogPrintf("TCP rejected MOVE srcPad=%u srcSlot=%u\n", srcPad, srcSlot);
                return;
            }
            GetToypad().TempRemoveFigure(srcSlot);
            sceKernelUsleep(kMovePickupDelayUs);
            GetToypad().MoveFigure(pad, slot, srcPad, srcSlot);
            LogPrintf("TCP MOVE %u/%u -> %u/%u\n", srcPad, srcSlot, pad, slot);
            break;
        }
        case kGetLedCommand: {
            LedPadState states[3];
            uint8_t serial = 0;
            GetToypad().GetLedSnapshot(states, &serial);

            uint8_t resp[kLedResponseSize]{};
            resp[0] = 0x4C; // 'L'
            resp[1] = serial;
            resp[2] = kLedProtocolVersion;
            resp[3] = 0x03;
            for (int i = 0; i < 3; ++i) {
                const size_t off = 4 + static_cast<size_t>(i) * 12u;
                resp[off + 0] = states[i].pad;
                resp[off + 1] = states[i].mode;
                resp[off + 2] = states[i].r;
                resp[off + 3] = states[i].g;
                resp[off + 4] = states[i].b;
                resp[off + 5] = states[i].fromR;
                resp[off + 6] = states[i].fromG;
                resp[off + 7] = states[i].fromB;
                resp[off + 8] = states[i].onTicks;
                resp[off + 9] = states[i].offTicks;
                resp[off + 10] = states[i].count;
                resp[off + 11] = states[i].speedTicks;
            }
            if (!SendAll(clientFd, resp, sizeof(resp))) {
                return;
            }
            break;
        }
        default:
            LogPrintf("TCP unknown command 0x%02X\n", command);
            return;
        }
    }
}

void* ListenerThreadMain(void* /*arg*/) {
    // Let the game finish early libc _init_env boot before opening sockets or toasts.
    sceKernelUsleep(1000000u);
    if (!g_running) {
        return nullptr;
    }

    const int serverFd = socket(AF_INET, SOCK_STREAM, 0);
    if (serverFd < 0) {
        LogPrintf("TCP listener: socket() failed (ret=%d)\n", serverFd);
        g_running = false;
        return nullptr;
    }

    int reuse = 1;
    setsockopt(serverFd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(g_listenPort);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    const int bindRet = bind(serverFd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    if (bindRet != 0) {
        LogPrintf("TCP listener: bind(0.0.0.0:%u) failed (ret=%d)\n", g_listenPort, bindRet);
        close(serverFd);
        g_running = false;
        return nullptr;
    }

    const int listenRet = listen(serverFd, 4);
    if (listenRet != 0) {
        LogPrintf("TCP listener: listen() failed (ret=%d)\n", listenRet);
        close(serverFd);
        g_running = false;
        return nullptr;
    }

    g_listenFd = serverFd;
    LogPrintf("TCP listener active on 0.0.0.0:%u\n", g_listenPort);
    NotifyUser("LegoToypad PS4 ready (TCP :%u)", g_listenPort);

    while (g_running) {
        const int clientFd = accept(serverFd, nullptr, nullptr);
        if (clientFd < 0) {
            if (!g_running) {
                break;
            }
            sceKernelUsleep(50000);
            continue;
        }
        HandleClient(clientFd);
        close(clientFd);
    }

    if (g_listenFd >= 0) {
        close(g_listenFd);
        g_listenFd = -1;
    }
    LogPrintf("TCP listener stopped\n");
    return nullptr;
}

} // namespace

bool StartTcpListener(uint16_t port) {
    if (g_running) {
        return true;
    }
    g_listenPort = port ? port : kDefaultListenerPort;
    g_running = true;

    const int32_t res = scePthreadCreate(&g_listenerThread, nullptr, ListenerThreadMain, nullptr, "ltp_tcp");
    if (res != 0) {
        LogPrintf("Failed to spawn TCP listener thread (0x%08x)\n", res);
        g_running = false;
        return false;
    }
    g_threadStarted = true;
    return true;
}

void StopTcpListener() {
    if (!g_running && !g_threadStarted) {
        return;
    }
    g_running = false;
    if (g_listenFd >= 0) {
        shutdown(g_listenFd, SHUT_RDWR);
        close(g_listenFd);
        g_listenFd = -1;
    }
    if (g_threadStarted) {
        scePthreadJoin(g_listenerThread, nullptr);
        g_threadStarted = false;
    }
}

} // namespace LegoToypadPS4
