#pragma once

#include <stddef.h>
#include <stdint.h>
#include <orbis/libkernel.h>

#include "dimensions_toypad.h"

namespace LegoToypadPS4 {

constexpr int32_t kOverlayWidth  = 1280;
constexpr int32_t kOverlayHeight = 720;

// DualShock 4 button masks (matching <orbis/_types/pad.h>).
constexpr uint32_t kPadL3       = 0x0002u;
constexpr uint32_t kPadR3       = 0x0004u;
constexpr uint32_t kPadOptions  = 0x0008u;
constexpr uint32_t kPadUp       = 0x0010u;
constexpr uint32_t kPadRight    = 0x0020u;
constexpr uint32_t kPadDown     = 0x0040u;
constexpr uint32_t kPadLeft     = 0x0080u;
constexpr uint32_t kPadL2       = 0x0100u;
constexpr uint32_t kPadR2       = 0x0200u;
constexpr uint32_t kPadL1       = 0x0400u;
constexpr uint32_t kPadR1       = 0x0800u;
constexpr uint32_t kPadTriangle = 0x1000u;
constexpr uint32_t kPadCircle   = 0x2000u;
constexpr uint32_t kPadCross    = 0x4000u;
constexpr uint32_t kPadSquare   = 0x8000u;
constexpr uint32_t kPadTouchPad = 0x100000u;

class OverlayUI {
public:
    OverlayUI() = default;
    ~OverlayUI() = default;

    void Init();
    void Shutdown();

    bool IsOpen() const { return m_open; }
    void SetOpen(bool open);
    void ToggleOpen();

    // Called from scePadRead / scePadReadState hooks with raw DualShock 4 input.
    // Returns true if the overlay consumed input (caller should zero pad data for the game).
    bool ProcessPadInput(uint32_t buttons, uint8_t lx, uint8_t ly);

    // Renders the current UI screen into a 1280x720 0xAARRGGBB linear buffer.
    void Render(uint32_t* framebuffer);

private:
    enum class Screen : uint8_t {
        ToyPad = 0,
        PadAction = 1,
        Franchises = 2,
        Roster = 3,
        AllCharacters = 4,
    };

    enum class OpType : uint8_t {
        None = 0,
        Load = 1,
        Remove = 2,
        Move = 3,
    };

    struct PendingOp {
        OpType   type = OpType::None;
        uint16_t entryIndex = 0;
        uint8_t  pad = 1;
        uint8_t  slot = 0;
        uint8_t  srcPad = 1;
        uint8_t  srcSlot = 0;
    };

    struct LedAnimRegion {
        LedPadState wire{};
        bool        valid = false;
        uint64_t    startUs = 0;
    };

    static void* OpWorkerMain(void* arg);
    void QueueOp(const PendingOp& op);
    void HandleDirection(int dx, int dy);
    void HandleButtonPress(uint32_t pressed);
    void UpdateLedAnimations(uint64_t nowUs);
    uint32_t ComputeRegionLedColor(int regionIdx, uint64_t nowUs, bool* outLit) const;
    void SetStatus(const char* fmt, ...) __attribute__((format(printf, 2, 3)));

    // Roster visual row helpers (separate Characters and Vehicles sections)
    uint16_t GetRosterCharRows() const;
    uint16_t GetRosterTotalRows() const;
    uint16_t GetRosterRowItemCount(uint16_t row) const;
    uint16_t GetRosterEntryLocalIndex(uint16_t row, uint16_t col) const;
    void GetRosterVisualPos(uint16_t localIdx, uint16_t* outRow, uint16_t* outCol) const;
    void ClampRosterScroll();

    void RenderBackground(uint32_t* fb);
    void RenderHeader(uint32_t* fb);
    void RenderFooter(uint32_t* fb, uint64_t nowUs);
    void RenderStatusToast(uint32_t* fb, uint64_t nowUs);
    void RenderToyPadScreen(uint32_t* fb, uint64_t nowUs);
    void RenderActionButtons(uint32_t* fb);
    void RenderFranchiseScreen(uint32_t* fb, uint64_t nowUs);
    void RenderRosterScreen(uint32_t* fb, uint64_t nowUs);
    void RenderAllCharsScreen(uint32_t* fb, uint64_t nowUs);

    OrbisPthreadMutex m_mutex;
    OrbisPthreadMutex m_opMutex;
    OrbisPthreadCond  m_opCond;
    OrbisPthread      m_opThread{};
    bool              m_initialized = false;
    bool              m_opThreadStarted = false;
    volatile bool     m_opRunning = false;

    static constexpr size_t kOpQueueCap = 16;
    PendingOp m_opQueue[kOpQueueCap]{};
    size_t    m_opHead = 0;
    size_t    m_opTail = 0;
    size_t    m_opCount = 0;

    volatile bool m_open = false;
    bool          m_autoCloseOnLoad = false;
    Screen        m_screen = Screen::ToyPad;

    // Visual theme indices (persisted via settings.ini in Step 2)
    uint8_t  m_wallpaperIdx = 0;
    uint8_t  m_padSkinIdx = 0;

    // Navigation indices
    uint8_t  m_selectedSlot = 1; // default Center pad
    uint8_t  m_padActionCursor = 0; // 0=Load, 1=Move, 2=Clear
    uint16_t m_franchiseCursor = 0;
    uint16_t m_franchiseScrollRow = 0;
    uint16_t m_activeFranchise = 0;
    uint16_t m_rosterCursor = 0;
    uint16_t m_rosterScrollRow = 0;
    uint16_t m_allCharCursor = 0;
    uint16_t m_allCharScrollRow = 0;

    // Sorted index list of all character entries (for quick All Characters tab)
    uint16_t m_allCharIndices[128]{};
    uint16_t m_allCharCount = 0;

    // Move mode state
    bool    m_movingActive = false;
    uint8_t m_moveSrcSlot = 0;
    uint8_t m_moveSrcPad = 1;

    // Input edge detection & repeat
    bool     m_prevToggleChord = false;
    uint32_t m_prevButtons = 0;
    uint32_t m_prevDirMask = 0;
    uint64_t m_dirRepeatNextUs = 0;

    // LED animation state
    uint8_t       m_lastLedSerial = 0xFF;
    LedAnimRegion m_ledAnim[3]{};

    char     m_statusText[128]{};
    uint64_t m_statusStartUs = 0;
};

OverlayUI& GetOverlayUI();

} // namespace LegoToypadPS4
