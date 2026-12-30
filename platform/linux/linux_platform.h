#pragma once

#ifndef _WIN32

#include "win_compat.h"

#include <QDBusObjectPath>
#include <QObject>
#include <QString>
#include <QVariantMap>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

struct LinuxPlatformCallbacks
{
	// Draws the main overlay frame into a premultiplied BGRA32 buffer (width x height)
	// and writes the constant window alpha [0..255] into alphaOut.
	std::function<void(uint8_t* bgraBits, int width, int height, uint8_t& alphaOut)> onPaintMain;
	// Draws the sneak peek HUD into a premultiplied BGRA32 buffer (width x height)
	// and writes the constant window alpha [0..255] into alphaOut.
	std::function<void(uint8_t* bgraBits, int width, int height, uint8_t& alphaOut)> onPaintPeek;
	std::function<void()> onTick;
	std::function<void(UINT vk, UINT modifiers, bool isRepeat)> onKeyDown;
	std::function<void(UINT vk)> onKeyUp;
	std::function<void(int clientX, int clientY, int globalX, int globalY)> onMouseMove;
	std::function<void(int clientX, int clientY, int globalX, int globalY)> onMousePress;
	std::function<void(int clientX, int clientY, int globalX, int globalY)> onMouseRelease;
	std::function<void()> onMouseLeave;
	std::function<void()> onFocusLost;
	std::function<void()> onGlobalToggle;
	std::function<void(bool quickSwap)> onPortOpenRequest;
	std::function<void()> onSyncSnapshot;
	std::function<void()> onTraySettings;
	std::function<void()> onTrayCopyWebAddress;
	std::function<void()> onTrayExit;
	std::function<void(void* jobPtr)> onWebJob;
	std::function<void(void* framePtr)> onLedFrame;
	std::function<bool()> isOverlayVisible;
	std::function<bool()> isDraggable;
	std::function<bool()> isWebEnabled;
	std::function<int(int clientX, int clientY)> actionIndexAt;
	std::function<void(int x, int y)> onWindowDraggedTo;
};

// XDG Desktop Portal GlobalShortcuts helper (Wayland global toggle hotkey)
class PortalGlobalShortcuts : public QObject
{
	Q_OBJECT
public:
	explicit PortalGlobalShortcuts(std::function<void()> onToggle, QObject* parent = nullptr);
	~PortalGlobalShortcuts() override;

	void registerShortcut(UINT modifiers, UINT vk);
	bool isAvailable() const { return available_; }

private Q_SLOTS:
	void onCreateSessionResponse(uint response, const QVariantMap& results);
	void onBindShortcutsResponse(uint response, const QVariantMap& results);
	void onActivated(const QDBusObjectPath& sessionHandle, const QString& shortcutId,
		qulonglong timestamp, const QVariantMap& options);

private:
	void createSession();
	void bindCurrentShortcut();
	static QString formatTrigger(UINT modifiers, UINT vk);

	std::function<void()> onToggle_;
	QString sessionHandle_;
	QString pendingTrigger_;
	bool available_ = false;
	bool sessionRequested_ = false;
	bool sessionReady_ = false;
};

struct LinuxCliOptions
{
	bool startVisible = false;
	bool startQuickSwap = false;
	uint16_t portOverride = 0;
	int parentPid = 0;
};

// Lifecycle & CLI / Single-instance
bool LinuxInitApplication(int& argc, char** argv);
// Returns false if another instance is already running (after forwarding any --toggle/--show/--quick/--hide/--quit command).
bool LinuxAcquireSingleInstance(int argc, char** argv, LinuxCliOptions& optionsOut);
void LinuxReleaseSingleInstance();
void LinuxShutdownApplication();
void LinuxSetCallbacks(LinuxPlatformCallbacks callbacks);
int LinuxRunEventLoop();
void LinuxQuitEventLoop();

// Windows creation & control
HWND LinuxCreateMainWindow(int width, int height, int cornerRadius);
HWND LinuxCreatePeekWindow();
void LinuxDestroyWindows();

void LinuxInvalidateMainWindow();
void LinuxRepaintMainWindowNow();
void LinuxShowMainWindow(int width, int height, bool draggable, bool hasSavedPos, int savedX, int savedY, int cornerRadius);
void LinuxHideMainWindow(bool returnFocus);
void LinuxPositionMainWindow(int width, int height, bool draggable, bool hasSavedPos, int savedX, int savedY, int cornerRadius);
void LinuxResizeMainWindow(int width, int height, int cornerRadius);
bool LinuxIsMainWindowFocused();
void LinuxFocusMainWindow();

void LinuxShowPeekWindow(int& outWidth, int& outHeight);
void LinuxHidePeekWindow();
void LinuxRepaintPeekWindowNow();

// Thread-safe message posting back to the Qt UI thread
bool LinuxPostTick();
bool LinuxPostWebJob(void* jobPtr);
bool LinuxPostLedFrame(void* framePtr);
bool LinuxPostSyncSnapshot();

// Input ownership state signal for native Linux game / emulator integration
void LinuxSetInputOwnership(bool ownsInput);
bool LinuxIsParentProcessAlive(int parentPid);

// System tray & clipboard
void LinuxAddTrayIcon(const uint8_t* pngData, size_t pngSize);
void LinuxRemoveTrayIcon();
void LinuxCopyTextToClipboard(const std::wstring& text);

// Global hotkey (X11 XGrabKey + Wayland XDG GlobalShortcuts Portal)
bool LinuxRegisterGlobalHotkey(UINT modifiers, UINT vk);
void LinuxUnregisterGlobalHotkey();

// Global key state polling (for keyboard Sneak Peek hold while hidden)
bool LinuxIsKeyHeldGlobally(UINT vk);

// Audio playback via SDL2 (WAV bytes already volume-scaled by ApplyWavGain)
void LinuxPlayWavBytes(const uint8_t* wavData, size_t wavSize);
void LinuxStopAudio();

// Paths, networking, process inspection
std::filesystem::path LinuxGetDataDirectory();
std::filesystem::path LinuxGetExecutablePath();
std::wstring LinuxGetLanAddress(uint16_t webPort);
bool LinuxIsPcPortRunning();
bool LinuxIsPcPortForeground();
bool LinuxIsRecompiledRunning();
bool LinuxIsRecompiledForeground();

// Socket helpers (POSIX equivalents for Windows differences)
void LinuxSetSocketRecvTimeoutMs(SOCKET sock, int timeoutMs);
void LinuxSetSocketNonBlocking(SOCKET sock, bool nonBlocking);
int LinuxSelectSocketWrite(SOCKET sock, int timeoutMs);
int LinuxSelectSocketRead(SOCKET sock, int timeoutMs);

// Thin Win32-compatible inline shims so shared main.cpp logic stays untouched
inline BOOL InvalidateRect(HWND, const RECT*, BOOL)
{
	LinuxInvalidateMainWindow();
	return TRUE;
}
inline BOOL IsIconic(HWND) { return FALSE; }
inline HWND GetCapture() { return nullptr; }
inline BOOL ReleaseCapture() { return TRUE; }

#endif  // !_WIN32
