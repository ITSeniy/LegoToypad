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
        PlusPicker = 4,
        Settings = 5,
    };

    enum class SortMode : uint8_t {
        Default = 0,
        Favorites = 1,
        Starter = 2,
        Year1 = 3,
        Year2 = 4,
        Abilities = 5,
        AllChars = 6,
        Count = 7,
    };

    enum class RosterSource : uint8_t {
        Franchise = 0,
        Favorites = 1,
        Starter = 2,
        Ability = 3,
        AllChars = 4,
    };

    enum class RosterSlotKind : uint8_t {
        Character = 0,
        Vehicle = 1,
        Plus = 2,
    };

    struct RosterSlot {
        RosterSlotKind kind = RosterSlotKind::Character;
        uint16_t       entryIndex = 0; // Character or Build-1 entry index
        uint16_t       groupIndex = 0; // VehicleGroup index (for Vehicle / Plus)
    };

    enum class ToastTone : uint8_t {
        Neutral = 0,
        Added = 1,
        Removed = 2,
        Move = 3,
    };

    enum class OpType : uint8_t {
        None = 0,
        Load = 1,
        Remove = 2,
        Move = 3,
        ClearAll = 4,
        QuickMoveZone = 5,
        QuickRotateZones = 6,
    };

    struct PendingOp {
        OpType   type = OpType::None;
        uint16_t entryIndex = 0;
        uint8_t  pad = 1;
        uint8_t  slot = 0;
        uint8_t  srcPad = 1;
        uint8_t  srcSlot = 0;
        bool     writable = true;
        bool     notify = false;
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
    void SetStatus(ToastTone tone, const char* fmt, ...) __attribute__((format(printf, 3, 4)));

    // Sort / Browse builders
    void RebuildFranchiseList();
    void RebuildAbilityFilter();
    void CycleSortMode(int delta);
    void OpenBrowseScreen();
    void OpenFranchiseRoster(uint16_t franchiseIdx);
    void OpenStarterRoster();
    void OpenFavoritesRoster();
    void OpenAbilityRoster(uint16_t abilityIdx);
    void OpenAllCharsRoster();
    void OpenPlusPicker(uint16_t groupIdx);
    void PlaceEntryOnSelectedSlot(uint16_t entryIdx);
    void QuickSwapFavoriteOnSlot(uint8_t slotIdx, bool fromInGame);
    void HandleInGameQuickSwap(uint32_t buttons, uint32_t pressed);

    // Roster visual row helpers (separate Characters and Vehicles sections)
    uint16_t GetRosterCharCount() const;
    uint16_t GetRosterCharRows() const;
    uint16_t GetRosterTotalRows() const;
    uint16_t GetRosterRowItemCount(uint16_t row) const;
    uint16_t GetRosterSlotIndex(uint16_t row, uint16_t col) const;
    void GetRosterVisualPos(uint16_t slotIdx, uint16_t* outRow, uint16_t* outCol) const;
    void ClampRosterScroll();

    // Settings helpers
    void MoveSettingsCursor(int delta);
    void AdjustSettingsRow(int delta, bool allowAction);
    void ClampSettingsScroll();

    // Abilities peek resolution (for holding R2)
    int32_t ResolveAbilitiesPeekEntryIndex() const;

    // Renderers
    void RenderBackground(uint32_t* fb);
    void RenderHeader(uint32_t* fb);
    void RenderFooter(uint32_t* fb, uint64_t nowUs);
    void RenderStatusToast(uint32_t* fb, uint64_t nowUs);
    void RenderToyPadScreen(uint32_t* fb, uint64_t nowUs);
    void RenderActionButtons(uint32_t* fb);
    void RenderFranchiseScreen(uint32_t* fb, uint64_t nowUs);
    void RenderAbilityGrid(uint32_t* fb, uint64_t nowUs);
    void RenderRosterScreen(uint32_t* fb, uint64_t nowUs);
    void RenderPlusPickerScreen(uint32_t* fb, uint64_t nowUs);
    void RenderSettingsScreen(uint32_t* fb);
    void RenderAbilitiesPeekPanel(uint32_t* fb, int32_t entryIdx);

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
    Screen        m_screen = Screen::ToyPad;
    SortMode      m_sortMode = SortMode::Default;
    RosterSource  m_rosterSource = RosterSource::Franchise;

    // Franchise browse list (filtered by SortMode)
    uint16_t m_franchiseList[40]{};
    uint16_t m_franchiseListCount = 0;
    bool     m_showFavoritesTile = false;
    uint16_t m_franchiseCursor = 0;
    uint16_t m_franchiseScrollRow = 0;

    // Ability grid browse list (filtered by section)
    uint8_t  m_abilitySectionFilter = 0; // 0=All, 1=Common, 2=Uncommon, 3=Exclusive, 4=Vehicular, 5=One-Timed
    uint16_t m_abilityList[128]{};
    uint16_t m_abilityListCount = 0;
    uint16_t m_abilityCursor = 0;
    uint16_t m_abilityScrollRow = 0;

    // Active Roster slots (built dynamically without heap allocations)
    static constexpr size_t kMaxRosterSlots = 320;
    RosterSlot m_rosterSlots[kMaxRosterSlots]{};
    uint16_t   m_rosterCount = 0;
    uint16_t   m_activeFranchise = 0;
    uint16_t   m_activeAbility = 0;
    uint16_t   m_rosterCursor = 0;
    uint16_t   m_rosterScrollRow = 0;

    // Multi-build Plus Picker state
    uint16_t m_plusGroupIndex = 0;
    uint8_t  m_plusBuildCursor = 0;
    uint16_t m_rosterCursorBeforePlus = 0;

    // ToyPad / PadAction / Settings navigation
    uint8_t  m_selectedSlot = 1; // Center pad
    uint8_t  m_padActionCursor = 0; // 0=Load, 1=Move, 2=Clear
    uint8_t  m_settingsCursor = 1; // first real row (skipping heading 0)
    uint8_t  m_settingsScrollRow = 0;

    // Sorted index list of all character entries
    uint16_t m_allCharIndices[128]{};
    uint16_t m_allCharCount = 0;

    // Move mode state
    bool    m_movingActive = false;
    uint8_t m_moveSrcSlot = 0;
    uint8_t m_moveSrcPad = 1;

    // Input edge detection, hold states & repeat
    bool     m_prevToggleChord = false;
    bool     m_abilitiesPeekHeld = false;
    uint32_t m_prevButtons = 0;
    uint32_t m_prevDirMask = 0;
    uint64_t m_dirRepeatNextUs = 0;

    // LED animation & demo state
    uint8_t       m_lastLedSerial = 0xFF;
    LedAnimRegion m_ledAnim[3]{};
    uint64_t      m_ledDemoEndUs = 0;

    char      m_statusText[128]{};
    ToastTone m_statusTone = ToastTone::Neutral;
    uint64_t  m_statusStartUs = 0;
};

OverlayUI& GetOverlayUI();

} // namespace LegoToypadPS4
