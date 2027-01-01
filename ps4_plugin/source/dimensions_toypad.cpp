#include "dimensions_toypad.h"
#include "plugin_log.h"

#include <fcntl.h>
#include <string.h>

namespace LegoToypadPS4 {

namespace {

constexpr uint8_t kCommandKey[16] = {
    0x55, 0xFE, 0xF6, 0xB0, 0x62, 0xBF, 0x0B, 0x41,
    0xC9, 0xB3, 0x7C, 0xB4, 0x97, 0x3E, 0x29, 0x7B
};

constexpr uint8_t kCharConstant[17] = {
    0xB7, 0xD5, 0xD7, 0xE6, 0xE7, 0xBA, 0x3C, 0xA8,
    0xD8, 0x75, 0x47, 0x68, 0xCF, 0x23, 0xE9, 0xFE, 0xAA
};

constexpr uint8_t kPwdConstant[25] = {
    0x28, 0x63, 0x29, 0x20, 0x43, 0x6F, 0x70, 0x79,
    0x72, 0x69, 0x67, 0x68, 0x74, 0x20, 0x4C, 0x45,
    0x47, 0x4F, 0x20, 0x32, 0x30, 0x31, 0x34, 0xAA, 0xAA
};

inline uint32_t Rotl32(uint32_t x, unsigned int r) {
    return (x << r) | (x >> (32u - r));
}

inline uint32_t Rotr32(uint32_t x, unsigned int r) {
    return (x >> r) | (x << (32u - r));
}

inline uint32_t ReadU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline void WriteU32LE(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline uint8_t LedPadIndex(uint8_t pad) {
    switch (pad) {
    case 1: return 0; // center
    case 2: return 1; // left
    case 3: return 2; // right
    default: return 0;
    }
}

inline uint8_t LedRegionPad(uint8_t region) {
    static constexpr uint8_t kPads[3] = {1, 2, 3};
    return kPads[region < 3 ? region : 0];
}

DimensionsToypad g_toypad;

} // namespace

DimensionsToypad& GetToypad() {
    return g_toypad;
}

void DimensionsFigure::Save() const {
    if (savePath[0] == '\0') {
        return;
    }
    int32_t fd = sceKernelOpen(savePath, O_WRONLY | O_CREAT | O_TRUNC, 0777);
    if (fd < 0) {
        LogPrintf("Failed to save tag to %s (0x%08x)\n", savePath, fd);
        return;
    }
    sceKernelWrite(fd, data, kTagSize);
    sceKernelClose(fd);
}

bool PacketQueue::Push(const uint8_t pkt[kPacketSize]) {
    if (count >= kQueueCapacity) {
        // Drop oldest packet so the queue never stalls forever.
        head = (head + 1) % kQueueCapacity;
        --count;
    }
    memcpy(items[tail], pkt, kPacketSize);
    tail = (tail + 1) % kQueueCapacity;
    ++count;
    return true;
}

bool PacketQueue::Pop(uint8_t out[kPacketSize]) {
    if (count == 0) {
        return false;
    }
    memcpy(out, items[head], kPacketSize);
    head = (head + 1) % kQueueCapacity;
    --count;
    return true;
}

void DimensionsToypad::Init() {
    if (m_initialized) {
        return;
    }
    scePthreadMutexInit(&m_mutex, nullptr, "ltp_pad");
    scePthreadCondInit(&m_cond, nullptr, "ltp_cond");
    m_shutdown = false;
    m_isAwake = false;
    m_queryQueue.Clear();
    m_eventQueue.Clear();
    m_auxRng = static_cast<uint32_t>(sceKernelGetProcessTime() ^ 0xA5A55A5Au);
    if (m_auxRng == 0) {
        m_auxRng = 0x13579BDFu;
    }

    for (size_t i = 0; i < kMaxSlots; ++i) {
        memset(&m_figures[i], 0, sizeof(m_figures[i]));
        m_figures[i].index = 255;
        m_figures[i].pad = 255;
    }
    for (uint8_t region = 0; region < 3; ++region) {
        m_ledState[region] = LedPadState{};
        m_ledState[region].pad = LedRegionPad(region);
    }
    m_ledSerial = 0;
    m_initialized = true;
}

void DimensionsToypad::Shutdown() {
    if (!m_initialized) {
        return;
    }
    scePthreadMutexLock(&m_mutex);
    m_shutdown = true;
    scePthreadCondBroadcast(&m_cond);
    scePthreadMutexUnlock(&m_mutex);

    scePthreadCondDestroy(&m_cond);
    scePthreadMutexDestroy(&m_mutex);
    m_initialized = false;
}

void DimensionsToypad::WakeReaders() {
    if (!m_initialized) {
        return;
    }
    scePthreadMutexLock(&m_mutex);
    ++m_wakeSeq;
    scePthreadCondBroadcast(&m_cond);
    scePthreadMutexUnlock(&m_mutex);
}

uint32_t DimensionsToypad::GetWakeSeq() {
    if (!m_initialized) {
        return 0;
    }
    scePthreadMutexLock(&m_mutex);
    const uint32_t seq = m_wakeSeq;
    scePthreadMutexUnlock(&m_mutex);
    return seq;
}

void DimensionsToypad::WaitForActivity(uint32_t seenSeq, uint32_t timeoutUs) {
    if (!m_initialized || timeoutUs == 0) {
        return;
    }
    scePthreadMutexLock(&m_mutex);
    if (!m_shutdown && m_wakeSeq == seenSeq && m_queryQueue.Empty() && !(m_isAwake && !m_eventQueue.Empty())) {
        scePthreadCondTimedwait(&m_cond, &m_mutex, timeoutUs);
    }
    scePthreadMutexUnlock(&m_mutex);
}

uint8_t DimensionsToypad::GenerateChecksum(const uint8_t* data, size_t numBytes) {
    uint32_t sum = 0;
    for (size_t i = 0; i < numBytes; ++i) {
        sum += data[i];
    }
    return static_cast<uint8_t>(sum & 0xFFu);
}

void DimensionsToypad::GetBlankResponse(uint8_t type, uint8_t sequence, uint8_t reply[kPacketSize]) {
    memset(reply, 0, kPacketSize);
    reply[0] = 0x55;
    reply[1] = type;
    reply[2] = sequence;
    reply[3] = GenerateChecksum(reply, 3);
}

void DimensionsToypad::TeaDecrypt(const uint8_t in[8], const uint8_t* key16, uint8_t out[8]) {
    const uint8_t* k = key16 ? key16 : kCommandKey;
    uint32_t v0 = ReadU32LE(in);
    uint32_t v1 = ReadU32LE(in + 4);
    const uint32_t k0 = ReadU32LE(k);
    const uint32_t k1 = ReadU32LE(k + 4);
    const uint32_t k2 = ReadU32LE(k + 8);
    const uint32_t k3 = ReadU32LE(k + 12);

    uint32_t sum = 0xC6EF3720u;
    constexpr uint32_t delta = 0x9E3779B9u;

    for (int i = 0; i < 32; ++i) {
        v1 -= (((v0 << 4) + k2) ^ (v0 + sum) ^ ((v0 >> 5) + k3));
        v0 -= (((v1 << 4) + k0) ^ (v1 + sum) ^ ((v1 >> 5) + k1));
        sum -= delta;
    }

    WriteU32LE(out, v0);
    WriteU32LE(out + 4, v1);
}

void DimensionsToypad::TeaEncrypt(const uint8_t in[8], const uint8_t* key16, uint8_t out[8]) {
    const uint8_t* k = key16 ? key16 : kCommandKey;
    uint32_t v0 = ReadU32LE(in);
    uint32_t v1 = ReadU32LE(in + 4);
    const uint32_t k0 = ReadU32LE(k);
    const uint32_t k1 = ReadU32LE(k + 4);
    const uint32_t k2 = ReadU32LE(k + 8);
    const uint32_t k3 = ReadU32LE(k + 12);

    uint32_t sum = 0;
    constexpr uint32_t delta = 0x9E3779B9u;

    for (int i = 0; i < 32; ++i) {
        sum += delta;
        v0 += (((v1 << 4) + k0) ^ (v1 + sum) ^ ((v1 >> 5) + k1));
        v1 += (((v0 << 4) + k2) ^ (v0 + sum) ^ ((v0 >> 5) + k3));
    }

    WriteU32LE(out, v0);
    WriteU32LE(out + 4, v1);
}

void DimensionsToypad::DimensionsRandomize(const uint8_t* key, uint8_t count, uint8_t out[4]) {
    uint32_t scrambled = 0;
    for (uint8_t i = 0; i < count; ++i) {
        const uint32_t v4 = Rotr32(scrambled, 25);
        const uint32_t v5 = Rotr32(scrambled, 10);
        const uint32_t b = ReadU32LE(key + (i * 4));
        scrambled = b + v4 + v5 - scrambled;
    }
    WriteU32LE(out, scrambled);
}

uint32_t DimensionsToypad::Scramble(const uint8_t uid[7], uint8_t count) {
    uint8_t buf[7 + sizeof(kCharConstant)];
    memcpy(buf, uid, 7);
    memcpy(buf + 7, kCharConstant, sizeof(kCharConstant));
    buf[(count * 4) - 1] = 0xAA;

    uint8_t randomized[4];
    DimensionsRandomize(buf, count, randomized);

    return (static_cast<uint32_t>(randomized[0]) << 24) |
           (static_cast<uint32_t>(randomized[1]) << 16) |
           (static_cast<uint32_t>(randomized[2]) << 8) |
           static_cast<uint32_t>(randomized[3]);
}

void DimensionsToypad::GenerateFigureKey(const uint8_t tag[kTagSize], uint8_t outKey[16]) {
    const uint8_t uid[7] = {tag[0], tag[1], tag[2], tag[4], tag[5], tag[6], tag[7]};
    const uint32_t parts[4] = {
        Scramble(uid, 3),
        Scramble(uid, 4),
        Scramble(uid, 5),
        Scramble(uid, 6)
    };
    for (int i = 0; i < 4; ++i) {
        outKey[i * 4 + 0] = static_cast<uint8_t>((parts[i] >> 24) & 0xFFu);
        outKey[i * 4 + 1] = static_cast<uint8_t>((parts[i] >> 16) & 0xFFu);
        outKey[i * 4 + 2] = static_cast<uint8_t>((parts[i] >> 8) & 0xFFu);
        outKey[i * 4 + 3] = static_cast<uint8_t>(parts[i] & 0xFFu);
    }
}

void DimensionsToypad::PWDGenerate(const uint8_t uid[7], uint8_t outPwd[4]) {
    // 7 UID bytes + first 24 bytes of kPwdConstant = 31 bytes (plus 1 byte padding -> 32 bytes for count=8).
    uint8_t buf[32]{};
    memcpy(buf, uid, 7);
    memcpy(buf + 7, kPwdConstant, 24);
    DimensionsRandomize(buf, 8, outPwd);
}

uint32_t DimensionsToypad::GetFigureId(const uint8_t tag[kTagSize]) {
    uint8_t key[16];
    GenerateFigureKey(tag, key);

    uint8_t decrypted[8];
    TeaDecrypt(&tag[36 * 4], key, decrypted);

    const uint32_t figNum = ReadU32LE(decrypted);
    if (figNum < 1000u) {
        return figNum;
    }
    return ReadU32LE(&tag[36 * 4]);
}

uint8_t DimensionsToypad::NextLedRandomByte() {
    // xorshift32 (independent of the NFC challenge PRNG).
    uint32_t x = m_auxRng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    m_auxRng = x ? x : 0x13579BDFu;
    return static_cast<uint8_t>(m_auxRng & 0xFFu);
}

void DimensionsToypad::RandomUID(uint8_t tag[kTagSize]) {
    tag[0] = 0x04;
    tag[7] = 0x80;
    for (int i = 1; i < 7; ++i) {
        tag[i] = NextLedRandomByte();
    }
}

void DimensionsToypad::InitializeRNG(uint32_t seed) {
    m_rngA = 0xF1EA5EEDu;
    m_rngB = seed;
    m_rngC = seed;
    m_rngD = seed;
    for (int i = 0; i < 42; ++i) {
        GetNextRNG();
    }
}

uint32_t DimensionsToypad::GetNextRNG() {
    const uint32_t e = m_rngA - Rotl32(m_rngB, 21);
    m_rngA = m_rngB ^ Rotl32(m_rngC, 19);
    m_rngB = m_rngC + Rotl32(m_rngD, 6);
    m_rngC = m_rngD + e;
    m_rngD = e + m_rngA;
    return m_rngD;
}

void DimensionsToypad::HandleSeed(const uint8_t* payload, uint8_t sequence, uint8_t reply[kPacketSize]) {
    uint8_t value[8];
    TeaDecrypt(payload, nullptr, value);

    const uint32_t seed = ReadU32LE(value);
    InitializeRNG(seed);

    uint8_t plain[8] = {value[4], value[5], value[6], value[7], 0, 0, 0, 0};
    uint8_t encrypted[8];
    TeaEncrypt(plain, nullptr, encrypted);

    memset(reply, 0, kPacketSize);
    reply[0] = 0x55;
    reply[1] = 0x09;
    reply[2] = sequence;
    memcpy(&reply[3], encrypted, 8);
    reply[11] = GenerateChecksum(reply, 11);
}

void DimensionsToypad::HandleChallenge(const uint8_t* payload, uint8_t sequence, uint8_t reply[kPacketSize]) {
    uint8_t value[8];
    TeaDecrypt(payload, nullptr, value);

    const uint32_t nextRandom = GetNextRNG();
    uint8_t plain[8];
    WriteU32LE(plain, nextRandom);
    plain[4] = value[0];
    plain[5] = value[1];
    plain[6] = value[2];
    plain[7] = value[3];

    uint8_t encrypted[8];
    TeaEncrypt(plain, nullptr, encrypted);

    memset(reply, 0, kPacketSize);
    reply[0] = 0x55;
    reply[1] = 0x09;
    reply[2] = sequence;
    memcpy(&reply[3], encrypted, 8);
    reply[11] = GenerateChecksum(reply, 11);

    m_isAwake = true;
}

void DimensionsToypad::HandleQueryBlock(uint8_t index1Based, uint8_t page, uint8_t sequence, uint8_t reply[kPacketSize]) {
    memset(reply, 0, kPacketSize);
    reply[0] = 0x55;
    reply[1] = 0x12;
    reply[2] = sequence;
    reply[3] = 0x00;

    if (index1Based >= 1 && index1Based <= kMaxSlots) {
        const DimensionsFigure& fig = m_figures[index1Based - 1];
        const size_t offset = static_cast<size_t>(page) * 4u;
        if (fig.index != 255 && offset < kTagSize) {
            const size_t remaining = kTagSize - offset;
            const size_t toCopy = remaining < 16u ? remaining : 16u;
            memcpy(&reply[4], fig.data + offset, toCopy);
        }
    }
    reply[20] = GenerateChecksum(reply, 20);
}

void DimensionsToypad::HandleWriteBlock(uint8_t index1Based, uint8_t page, const uint8_t data4[4],
                                        uint8_t sequence, uint8_t reply[kPacketSize]) {
    memset(reply, 0, kPacketSize);
    reply[0] = 0x55;
    reply[1] = 0x02;
    reply[2] = sequence;
    reply[3] = 0x00;

    if (index1Based >= 1 && index1Based <= kMaxSlots) {
        DimensionsFigure& fig = m_figures[index1Based - 1];
        if (fig.index != 255 && page < 0x2D) {
            if (page == 36) {
                fig.id = ReadU32LE(data4);
            }
            memcpy(fig.data + (static_cast<size_t>(page) * 4u), data4, 4);
            fig.Save();
        }
    }
    reply[4] = GenerateChecksum(reply, 4);
}

void DimensionsToypad::HandleGetModel(const uint8_t* payload, uint8_t sequence, uint8_t reply[kPacketSize]) {
    uint8_t value[8];
    TeaDecrypt(payload, nullptr, value);

    const uint8_t index1Based = value[0];
    uint8_t plain[8]{};
    if (index1Based >= 1 && index1Based <= kMaxSlots) {
        const DimensionsFigure& fig = m_figures[index1Based - 1];
        WriteU32LE(plain, fig.id);
        plain[4] = value[4];
        plain[5] = value[5];
        plain[6] = value[6];
        plain[7] = value[7];
    }

    uint8_t encrypted[8];
    TeaEncrypt(plain, nullptr, encrypted);

    memset(reply, 0, kPacketSize);
    reply[0] = 0x55;
    reply[1] = 0x0A;
    reply[2] = sequence;
    reply[3] = 0x00;
    memcpy(&reply[4], encrypted, 8);
    reply[12] = GenerateChecksum(reply, 12);
}

void DimensionsToypad::SetLedState(uint8_t pad, uint8_t mode, uint8_t r, uint8_t g, uint8_t b,
                                   uint8_t onTicks, uint8_t offTicks, uint8_t count, uint8_t speedTicks) {
    auto apply = [&](uint8_t targetPad) {
        LedPadState& state = m_ledState[LedPadIndex(targetPad)];
        const uint8_t fromR = state.r;
        const uint8_t fromG = state.g;
        const uint8_t fromB = state.b;
        if (state.mode == mode && state.r == r && state.g == g && state.b == b &&
            state.onTicks == onTicks && state.offTicks == offTicks &&
            state.count == count && state.speedTicks == speedTicks) {
            return;
        }
        state.pad = targetPad;
        state.mode = mode;
        state.r = r;
        state.g = g;
        state.b = b;
        if (mode == 3) {
            state.fromR = fromR;
            state.fromG = fromG;
            state.fromB = fromB;
        }
        state.onTicks = onTicks;
        state.offTicks = offTicks;
        state.count = count;
        state.speedTicks = speedTicks;
        ++m_ledSerial;
    };

    if (pad == 0) {
        apply(1);
        apply(2);
        apply(3);
    } else if (pad >= 1 && pad <= 3) {
        apply(pad);
    }
}

void DimensionsToypad::HandleLedCommand(const uint8_t* buf, size_t len) {
    if (len < 25) {
        return;
    }
    const uint8_t cmd = buf[2];
    switch (cmd) {
    case 0xC0: // Color: pad, r, g, b
        SetLedState(buf[4], 1, buf[5], buf[6], buf[7], 0, 0, 0, 0);
        break;
    case 0xC1: // Get Pad Color (query only)
        break;
    case 0xC2: // Fade: pad, tickTime, tickCount, r, g, b
        SetLedState(buf[4], 3, buf[7], buf[8], buf[9], 0, 0, buf[6], buf[5]);
        break;
    case 0xC3: { // Flash: pad, on, off, count(0xFF=forever), r, g, b
        const uint8_t count = (buf[7] == 0xFF) ? 0 : buf[7];
        SetLedState(buf[4], 2, buf[8], buf[9], buf[10], buf[5], buf[6], count, 0);
        break;
    }
    case 0xC4: // Fade Random: pad, tickTime, tickCount
        if (buf[4] == 0) {
            for (uint8_t targetPad = 1; targetPad <= 3; ++targetPad) {
                SetLedState(targetPad, 3, NextLedRandomByte(), NextLedRandomByte(),
                            NextLedRandomByte(), 0, 0, buf[6], buf[5]);
            }
        } else {
            SetLedState(buf[4], 3, NextLedRandomByte(), NextLedRandomByte(),
                        NextLedRandomByte(), 0, 0, buf[6], buf[5]);
        }
        break;
    case 0xC6: // Fade All
        for (uint8_t region = 0; region < 3; ++region) {
            const size_t off = 4 + static_cast<size_t>(region) * 6u;
            if (buf[off] == 0) {
                SetLedState(LedRegionPad(region), 0, 0, 0, 0, 0, 0, 0, 0);
            } else {
                SetLedState(LedRegionPad(region), 3, buf[off + 3], buf[off + 4], buf[off + 5],
                            0, 0, buf[off + 2], buf[off + 1]);
            }
        }
        break;
    case 0xC7: // Flash All
        for (uint8_t region = 0; region < 3; ++region) {
            const size_t off = 4 + static_cast<size_t>(region) * 7u;
            if (buf[off] == 0) {
                SetLedState(LedRegionPad(region), 0, 0, 0, 0, 0, 0, 0, 0);
            } else {
                const uint8_t count = (buf[off + 3] == 0xFF) ? 0 : buf[off + 3];
                SetLedState(LedRegionPad(region), 2, buf[off + 4], buf[off + 5], buf[off + 6],
                            buf[off + 1], buf[off + 2], count, 0);
            }
        }
        break;
    case 0xC8: // Color All
        for (uint8_t region = 0; region < 3; ++region) {
            const size_t off = 4 + static_cast<size_t>(region) * 4u;
            if (buf[off] == 0) {
                SetLedState(LedRegionPad(region), 0, 0, 0, 0, 0, 0, 0, 0);
            } else {
                SetLedState(LedRegionPad(region), 1, buf[off + 1], buf[off + 2], buf[off + 3],
                            0, 0, 0, 0);
            }
        }
        break;
    default:
        break;
    }
}

void DimensionsToypad::ProcessCommand(const uint8_t* buf, size_t len) {
    if (!buf || len < 4) {
        return;
    }

    scePthreadMutexLock(&m_mutex);

    const uint8_t command = buf[2];
    const uint8_t sequence = buf[3];
    uint8_t reply[kPacketSize]{};

    switch (command) {
    case 0xB0: { // Wake
        static constexpr uint8_t kWakeReply[17] = {
            0x55, 0x0E, 0x01, 0x28, 0x63, 0x29, 0x20, 0x4C, 0x45,
            0x47, 0x4F, 0x20, 0x32, 0x30, 0x31, 0x34, 0x46
        };
        memcpy(reply, kWakeReply, sizeof(kWakeReply));
        reply[2] = sequence;
        reply[16] = GenerateChecksum(reply, 16);
        m_isAwake = false;
        LogPrintf("Toypad cmd 0xB0 (Wake) seq=%u\n", sequence);
        break;
    }
    case 0xB1: // Seed
        HandleSeed(&buf[4], sequence, reply);
        LogPrintf("Toypad cmd 0xB1 (Seed) seq=%u\n", sequence);
        break;
    case 0xB3: // Challenge
        HandleChallenge(&buf[4], sequence, reply);
        LogPrintf("Toypad cmd 0xB3 (Challenge) seq=%u -> awake\n", sequence);
        break;
    case 0xC0:
    case 0xC1:
    case 0xC2:
    case 0xC3:
    case 0xC4:
    case 0xC6:
    case 0xC7:
    case 0xC8:
        HandleLedCommand(buf, len);
        GetBlankResponse(0x01, sequence, reply);
        break;
    case 0xD2: // Read
        HandleQueryBlock(buf[4], buf[5], sequence, reply);
        break;
    case 0xD3: // Write
        HandleWriteBlock(buf[4], buf[5], &buf[6], sequence, reply);
        break;
    case 0xD4: // Model
        HandleGetModel(&buf[4], sequence, reply);
        break;
    case 0xD0:
    case 0xE1:
    case 0xE5:
    case 0xFF:
        LogPrintf("Toypad unimplemented cmd 0x%02X seq=%u\n", command, sequence);
        GetBlankResponse(0x01, sequence, reply);
        break;
    default:
        LogPrintf("Toypad unknown cmd 0x%02X seq=%u\n", command, sequence);
        GetBlankResponse(0x01, sequence, reply);
        break;
    }

    m_queryQueue.Push(reply);
    ++m_wakeSeq;
    scePthreadCondBroadcast(&m_cond);
    scePthreadMutexUnlock(&m_mutex);
}

bool DimensionsToypad::TryPopResponse(uint8_t outBuf[kPacketSize]) {
    scePthreadMutexLock(&m_mutex);
    bool got = false;
    if (!m_queryQueue.Empty()) {
        got = m_queryQueue.Pop(outBuf);
    } else if (m_isAwake && !m_eventQueue.Empty()) {
        got = m_eventQueue.Pop(outBuf);
    }
    scePthreadMutexUnlock(&m_mutex);
    return got;
}

bool DimensionsToypad::PopResponseWait(uint8_t outBuf[kPacketSize], uint32_t timeoutUs) {
    scePthreadMutexLock(&m_mutex);
    bool got = false;
    if (!m_queryQueue.Empty()) {
        got = m_queryQueue.Pop(outBuf);
    } else if (m_isAwake && !m_eventQueue.Empty()) {
        got = m_eventQueue.Pop(outBuf);
    } else if (!m_shutdown && timeoutUs > 0) {
        scePthreadCondTimedwait(&m_cond, &m_mutex, timeoutUs);
        if (!m_queryQueue.Empty()) {
            got = m_queryQueue.Pop(outBuf);
        } else if (m_isAwake && !m_eventQueue.Empty()) {
            got = m_eventQueue.Pop(outBuf);
        }
    }
    scePthreadMutexUnlock(&m_mutex);
    return got;
}

uint32_t DimensionsToypad::LoadFigure(const uint8_t tagData[kTagSize], const char* savePath,
                                      uint8_t pad, uint8_t slot) {
    if (slot >= kMaxSlots || pad < 1 || pad > 3) {
        return 0;
    }

    scePthreadMutexLock(&m_mutex);

    uint8_t data[kTagSize];
    memcpy(data, tagData, kTagSize);

    auto uidEqual = [](const uint8_t a[kTagSize], const uint8_t b[kTagSize]) -> bool {
        return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] &&
               a[4] == b[4] && a[5] == b[5] && a[6] == b[6] && a[7] == b[7];
    };

    // Mint a unique UID if an identical UID is already occupying another slot.
    bool collides = false;
    for (size_t i = 0; i < kMaxSlots; ++i) {
        if (i == slot || m_figures[i].pad == 255) {
            continue;
        }
        if (uidEqual(m_figures[i].data, data)) {
            collides = true;
            break;
        }
    }

    if (collides) {
        const uint32_t figNum = GetFigureId(data);
        RandomUID(data);
        if (figNum < 1000u) {
            uint8_t figKey[16];
            GenerateFigureKey(data, figKey);
            uint8_t plain[8];
            WriteU32LE(plain, figNum);
            WriteU32LE(plain + 4, figNum);
            uint8_t enc[8];
            TeaEncrypt(plain, figKey, enc);
            memcpy(&data[36 * 4], enc, 8);
        }
        const uint8_t uid[7] = {data[0], data[1], data[2], data[4], data[5], data[6], data[7]};
        uint8_t pwd[4];
        PWDGenerate(uid, pwd);
        memcpy(&data[43 * 4], pwd, 4);
    }

    const uint32_t id = GetFigureId(data);

    DimensionsFigure& fig = m_figures[slot];
    memcpy(fig.data, data, kTagSize);
    if (savePath && savePath[0] != '\0') {
        strncpy(fig.savePath, savePath, kMaxPathLen - 1);
        fig.savePath[kMaxPathLen - 1] = '\0';
    } else {
        fig.savePath[0] = '\0';
    }
    fig.id = id;
    fig.pad = pad;
    fig.index = static_cast<uint8_t>(slot + 1);

    if (collides) {
        fig.Save();
    }

    uint8_t evt[kPacketSize]{};
    evt[0] = 0x56;
    evt[1] = 0x0B;
    evt[2] = fig.pad;
    evt[3] = 0x00;
    evt[4] = fig.index;
    evt[5] = 0x00; // added
    evt[6] = data[0];
    evt[7] = data[1];
    evt[8] = data[2];
    evt[9] = data[4];
    evt[10] = data[5];
    evt[11] = data[6];
    evt[12] = data[7];
    evt[13] = GenerateChecksum(evt, 13);

    m_eventQueue.Push(evt);
    ++m_wakeSeq;
    scePthreadCondBroadcast(&m_cond);
    scePthreadMutexUnlock(&m_mutex);
    return id;
}

void DimensionsToypad::RemoveFigure(uint8_t pad, uint8_t slot, bool fullRemove) {
    (void)pad;
    if (slot >= kMaxSlots) {
        return;
    }

    scePthreadMutexLock(&m_mutex);
    DimensionsFigure& fig = m_figures[slot];
    if (fig.index == 255) {
        scePthreadMutexUnlock(&m_mutex);
        return;
    }

    if (fullRemove) {
        uint8_t evt[kPacketSize]{};
        evt[0] = 0x56;
        evt[1] = 0x0B;
        evt[2] = fig.pad;
        evt[3] = 0x00;
        evt[4] = fig.index;
        evt[5] = 0x01; // removed
        evt[6] = fig.data[0];
        evt[7] = fig.data[1];
        evt[8] = fig.data[2];
        evt[9] = fig.data[4];
        evt[10] = fig.data[5];
        evt[11] = fig.data[6];
        evt[12] = fig.data[7];
        evt[13] = GenerateChecksum(evt, 13);
        m_eventQueue.Push(evt);
        fig.Save();
        fig.savePath[0] = '\0';
        ++m_wakeSeq;
        scePthreadCondBroadcast(&m_cond);
    }

    fig.index = 255;
    fig.pad = 255;
    fig.id = 0;
    scePthreadMutexUnlock(&m_mutex);
}

void DimensionsToypad::MoveFigure(uint8_t newPad, uint8_t newSlot, uint8_t oldPad, uint8_t oldSlot) {
    if (newSlot >= kMaxSlots || oldSlot >= kMaxSlots || newPad < 1 || newPad > 3) {
        return;
    }
    if (oldSlot == newSlot) {
        CancelRemoveFigure(newSlot);
        return;
    }

    uint8_t oldData[kTagSize];
    char oldPath[kMaxPathLen]{};
    bool dstOccupied = false;
    uint8_t dstData[kTagSize];
    char dstPath[kMaxPathLen]{};
    {
        scePthreadMutexLock(&m_mutex);
        const DimensionsFigure& oldFig = m_figures[oldSlot];
        if (oldFig.index == 255) {
            scePthreadMutexUnlock(&m_mutex);
            return;
        }
        memcpy(oldData, oldFig.data, kTagSize);
        strncpy(oldPath, oldFig.savePath, kMaxPathLen - 1);

        const DimensionsFigure& dstFig = m_figures[newSlot];
        if (dstFig.index != 255) {
            dstOccupied = true;
            memcpy(dstData, dstFig.data, kTagSize);
            strncpy(dstPath, dstFig.savePath, kMaxPathLen - 1);
        }
        scePthreadMutexUnlock(&m_mutex);
    }

    if (dstOccupied) {
        // True Swap-on-Move: swap both figures cleanly (preserving vehicle save paths).
        RemoveFigure(newPad, newSlot, false);
        RemoveFigure(oldPad, oldSlot, false);
        LoadFigure(oldData, oldPath, newPad, newSlot);
        LoadFigure(dstData, dstPath, oldPad, oldSlot);
    } else {
        RemoveFigure(newPad, newSlot, true);
        RemoveFigure(oldPad, oldSlot, false);
        LoadFigure(oldData, oldPath, newPad, newSlot);
    }
}

void DimensionsToypad::TempRemoveFigure(uint8_t slot) {
    if (slot >= kMaxSlots) {
        return;
    }
    scePthreadMutexLock(&m_mutex);
    const DimensionsFigure& fig = m_figures[slot];
    if (fig.index != 255) {
        uint8_t evt[kPacketSize]{};
        evt[0] = 0x56;
        evt[1] = 0x0B;
        evt[2] = fig.pad;
        evt[3] = 0x00;
        evt[4] = fig.index;
        evt[5] = 0x01; // picked up
        evt[6] = fig.data[0];
        evt[7] = fig.data[1];
        evt[8] = fig.data[2];
        evt[9] = fig.data[4];
        evt[10] = fig.data[5];
        evt[11] = fig.data[6];
        evt[12] = fig.data[7];
        evt[13] = GenerateChecksum(evt, 13);
        m_eventQueue.Push(evt);
        ++m_wakeSeq;
        scePthreadCondBroadcast(&m_cond);
    }
    scePthreadMutexUnlock(&m_mutex);
}

void DimensionsToypad::CancelRemoveFigure(uint8_t slot) {
    if (slot >= kMaxSlots) {
        return;
    }
    scePthreadMutexLock(&m_mutex);
    const DimensionsFigure& fig = m_figures[slot];
    if (fig.index != 255) {
        uint8_t evt[kPacketSize]{};
        evt[0] = 0x56;
        evt[1] = 0x0B;
        evt[2] = fig.pad;
        evt[3] = 0x00;
        evt[4] = fig.index;
        evt[5] = 0x00; // placed back
        evt[6] = fig.data[0];
        evt[7] = fig.data[1];
        evt[8] = fig.data[2];
        evt[9] = fig.data[4];
        evt[10] = fig.data[5];
        evt[11] = fig.data[6];
        evt[12] = fig.data[7];
        evt[13] = GenerateChecksum(evt, 13);
        m_eventQueue.Push(evt);
        ++m_wakeSeq;
        scePthreadCondBroadcast(&m_cond);
    }
    scePthreadMutexUnlock(&m_mutex);
}

void DimensionsToypad::GetLedSnapshot(LedPadState outStates[3], uint8_t* outSerial) {
    scePthreadMutexLock(&m_mutex);
    for (int i = 0; i < 3; ++i) {
        outStates[i] = m_ledState[i];
    }
    if (outSerial) {
        *outSerial = m_ledSerial;
    }
    scePthreadMutexUnlock(&m_mutex);
}

void DimensionsToypad::GetSlotSnapshot(SlotSnapshot outSlots[kMaxSlots]) {
    scePthreadMutexLock(&m_mutex);
    for (size_t i = 0; i < kMaxSlots; ++i) {
        outSlots[i].occupied = (m_figures[i].index != 255);
        outSlots[i].pad = m_figures[i].pad;
        outSlots[i].figureId = m_figures[i].id;
    }
    scePthreadMutexUnlock(&m_mutex);
}

bool DimensionsToypad::CopySlotData(uint8_t slot, uint8_t outData[kTagSize], char outSavePath[kMaxPathLen], uint32_t* outId) {
    if (slot >= kMaxSlots) {
        return false;
    }
    scePthreadMutexLock(&m_mutex);
    const DimensionsFigure& fig = m_figures[slot];
    if (fig.index == 255) {
        scePthreadMutexUnlock(&m_mutex);
        return false;
    }
    memcpy(outData, fig.data, kTagSize);
    if (outSavePath) {
        strncpy(outSavePath, fig.savePath, kMaxPathLen - 1);
        outSavePath[kMaxPathLen - 1] = '\0';
    }
    if (outId) {
        *outId = fig.id;
    }
    scePthreadMutexUnlock(&m_mutex);
    return true;
}

} // namespace LegoToypadPS4
