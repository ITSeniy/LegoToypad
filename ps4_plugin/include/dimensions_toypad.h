#pragma once

#include <stddef.h>
#include <stdint.h>
#include <orbis/libkernel.h>

namespace LegoToypadPS4 {

constexpr uint16_t kToypadVid = 0x0E6F;
constexpr uint16_t kToypadPid = 0x0241;
constexpr size_t   kPacketSize = 32;
constexpr size_t   kTagSize = 180; // 45 pages * 4 bytes (NTAG213)
constexpr size_t   kMaxSlots = 7;
constexpr size_t   kQueueCapacity = 64;
constexpr size_t   kMaxPathLen = 256;

struct LedPadState {
    uint8_t pad = 0;
    uint8_t mode = 0; // 0 off, 1 solid, 2 flash, 3 fade
    uint8_t r = 0, g = 0, b = 0;
    uint8_t fromR = 0, fromG = 0, fromB = 0;
    uint8_t onTicks = 0, offTicks = 0, count = 0, speedTicks = 0;
};

struct SlotSnapshot {
    bool     occupied = false;
    uint8_t  pad = 255;
    uint32_t figureId = 0;
};

struct DimensionsFigure {
    uint8_t  data[kTagSize]{};
    char     savePath[kMaxPathLen]{};
    uint8_t  index = 255; // 1-based slot index when occupied, 255 = empty
    uint8_t  pad = 255;   // 1 = center, 2 = left, 3 = right
    uint32_t id = 0;

    void Save() const;
};

struct PacketQueue {
    uint8_t items[kQueueCapacity][kPacketSize]{};
    size_t  head = 0;
    size_t  tail = 0;
    size_t  count = 0;

    bool Empty() const { return count == 0; }
    void Clear() { head = tail = count = 0; }
    bool Push(const uint8_t pkt[kPacketSize]);
    bool Pop(uint8_t out[kPacketSize]);
};

class DimensionsToypad {
public:
    DimensionsToypad() = default;
    ~DimensionsToypad() = default;

    void Init();
    void Shutdown();

    // Game -> Toypad (endpoint 0x01 OUT, 32 bytes). Queues response & wakes readers.
    void ProcessCommand(const uint8_t* buf, size_t len);

    // Toypad -> Game (endpoint 0x81 IN, 32 bytes).
    // Returns true if a 32-byte packet was written into outBuf, false on timeout/shutdown.
    bool PopResponseWait(uint8_t outBuf[kPacketSize], uint32_t timeoutUs);
    bool TryPopResponse(uint8_t outBuf[kPacketSize]);

    // Wake any waiting reader immediately (e.g., on transfer submit/cancel or unload).
    void WakeReaders();
    uint32_t GetWakeSeq();
    void WaitForActivity(uint32_t seenSeq, uint32_t timeoutUs);

    // External figure control (called by TCP listener, or future Web/Overlay UI).
    // pad: 1 = center, 2 = left, 3 = right; slot: 0..6.
    // savePath may be nullptr/empty for session-only in-memory tags.
    uint32_t LoadFigure(const uint8_t tagData[kTagSize], const char* savePath, uint8_t pad, uint8_t slot);
    void RemoveFigure(uint8_t pad, uint8_t slot, bool fullRemove);
    void MoveFigure(uint8_t newPad, uint8_t newSlot, uint8_t oldPad, uint8_t oldSlot);
    void TempRemoveFigure(uint8_t slot);
    void CancelRemoveFigure(uint8_t slot);

    // LED mirror snapshot for GET_LED protocol v2 and native PS4 overlay.
    void GetLedSnapshot(LedPadState outStates[3], uint8_t* outSerial);
    void GetSlotSnapshot(SlotSnapshot outSlots[kMaxSlots]);
    bool CopySlotData(uint8_t slot, uint8_t outData[kTagSize], char outSavePath[kMaxPathLen], uint32_t* outId);

private:
    static uint8_t GenerateChecksum(const uint8_t* data, size_t numBytes);
    static void GetBlankResponse(uint8_t type, uint8_t sequence, uint8_t reply[kPacketSize]);
    static void TeaDecrypt(const uint8_t in[8], const uint8_t* key16, uint8_t out[8]);
    static void TeaEncrypt(const uint8_t in[8], const uint8_t* key16, uint8_t out[8]);
    static void DimensionsRandomize(const uint8_t* key, uint8_t count, uint8_t out[4]);
    static uint32_t Scramble(const uint8_t uid[7], uint8_t count);
    static void GenerateFigureKey(const uint8_t tag[kTagSize], uint8_t outKey[16]);
    static void PWDGenerate(const uint8_t uid[7], uint8_t outPwd[4]);
    static uint32_t GetFigureId(const uint8_t tag[kTagSize]);
    void RandomUID(uint8_t tag[kTagSize]);

    void InitializeRNG(uint32_t seed);
    uint32_t GetNextRNG();

    void HandleSeed(const uint8_t* payload, uint8_t sequence, uint8_t reply[kPacketSize]);
    void HandleChallenge(const uint8_t* payload, uint8_t sequence, uint8_t reply[kPacketSize]);
    void HandleQueryBlock(uint8_t index1Based, uint8_t page, uint8_t sequence, uint8_t reply[kPacketSize]);
    void HandleWriteBlock(uint8_t index1Based, uint8_t page, const uint8_t data4[4], uint8_t sequence, uint8_t reply[kPacketSize]);
    void HandleGetModel(const uint8_t* payload, uint8_t sequence, uint8_t reply[kPacketSize]);
    void HandleLedCommand(const uint8_t* buf, size_t len);
    void SetLedState(uint8_t pad, uint8_t mode, uint8_t r, uint8_t g, uint8_t b,
                     uint8_t onTicks, uint8_t offTicks, uint8_t count, uint8_t speedTicks);
    uint8_t NextLedRandomByte();

    OrbisPthreadMutex m_mutex;
    OrbisPthreadCond  m_cond;
    bool              m_initialized = false;
    bool              m_shutdown = false;
    bool              m_isAwake = false;
    uint32_t          m_wakeSeq = 0;

    DimensionsFigure m_figures[kMaxSlots]{};
    PacketQueue      m_queryQueue;
    PacketQueue      m_eventQueue;

    // Jenkins small fast PRNG for NFC challenge/response (0xB1 / 0xB3).
    uint32_t m_rngA = 0;
    uint32_t m_rngB = 0;
    uint32_t m_rngC = 0;
    uint32_t m_rngD = 0;

    // Separate PRNG for FadeRandom (0xC4) and duplicate-UID minting so it never perturbs m_rngA..D.
    uint32_t m_auxRng = 0x13579BDFu;

    // Per-region LED state (0=center/pad 1, 1=left/pad 2, 2=right/pad 3).
    LedPadState m_ledState[3]{};
    uint8_t     m_ledSerial = 0;
};

DimensionsToypad& GetToypad();

} // namespace LegoToypadPS4
