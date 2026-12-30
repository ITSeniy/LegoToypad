#pragma once

#ifndef _WIN32

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <string>
#include <thread>

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

// Basic Win32 scalar types used across main.cpp
using BYTE = uint8_t;
using WORD = uint16_t;
using DWORD = uint32_t;
using UINT = unsigned int;
using INT = int;
using LONG = int32_t;
using ULONG = unsigned long;
using ULONG_PTR = uintptr_t;
using SHORT = int16_t;
using BOOL = int;
using WCHAR = wchar_t;
using LPCWSTR = const wchar_t*;
using LPWSTR = wchar_t*;
using WPARAM = uintptr_t;
using LPARAM = intptr_t;
using LRESULT = intptr_t;
using COLORREF = uint32_t;
using HANDLE = void*;

struct LinuxWindow;
using HWND = LinuxWindow*;

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

#ifndef LF_FACESIZE
#define LF_FACESIZE 32
#endif

#ifndef MAX_PATH
#define MAX_PATH 4096
#endif

struct POINT
{
	LONG x = 0;
	LONG y = 0;
};

struct RECT
{
	LONG left = 0;
	LONG top = 0;
	LONG right = 0;
	LONG bottom = 0;
};

struct SIZE
{
	LONG cx = 0;
	LONG cy = 0;
};

#ifndef RGB
#define RGB(r, g, b) ((COLORREF)(((BYTE)(r)) | ((DWORD)((BYTE)(g)) << 8) | ((DWORD)((BYTE)(b)) << 16)))
#endif
#ifndef GetRValue
#define GetRValue(rgb) ((BYTE)((rgb) & 0xFF))
#endif
#ifndef GetGValue
#define GetGValue(rgb) ((BYTE)(((rgb) >> 8) & 0xFF))
#endif
#ifndef GetBValue
#define GetBValue(rgb) ((BYTE)(((rgb) >> 16) & 0xFF))
#endif
#ifndef LOWORD
#define LOWORD(l) ((WORD)(((uintptr_t)(l)) & 0xFFFF))
#endif
#ifndef HIWORD
#define HIWORD(l) ((WORD)((((uintptr_t)(l)) >> 16) & 0xFFFF))
#endif

inline BOOL PtInRect(const RECT* r, POINT pt)
{
	if (!r)
		return FALSE;
	return (pt.x >= r->left && pt.x < r->right && pt.y >= r->top && pt.y < r->bottom) ? TRUE : FALSE;
}

// Socket compatibility
using SOCKET = int;
constexpr SOCKET INVALID_SOCKET = -1;
constexpr int SOCKET_ERROR = -1;

inline int closesocket(SOCKET s)
{
	return ::close(s);
}

// Window message base
constexpr UINT WM_APP = 0x8000;

// Hotkey modifiers (exact Windows values for LegoToypad.ini compatibility)
constexpr UINT MOD_ALT = 0x0001;
constexpr UINT MOD_CONTROL = 0x0002;
constexpr UINT MOD_SHIFT = 0x0004;
constexpr UINT MOD_WIN = 0x0008;
constexpr UINT MOD_NOREPEAT = 0x4000;

// XInput gamepad button bitmasks (exact Windows values for LegoToypad.ini compatibility)
constexpr uint16_t XINPUT_GAMEPAD_DPAD_UP = 0x0001;
constexpr uint16_t XINPUT_GAMEPAD_DPAD_DOWN = 0x0002;
constexpr uint16_t XINPUT_GAMEPAD_DPAD_LEFT = 0x0004;
constexpr uint16_t XINPUT_GAMEPAD_DPAD_RIGHT = 0x0008;
constexpr uint16_t XINPUT_GAMEPAD_START = 0x0010;
constexpr uint16_t XINPUT_GAMEPAD_BACK = 0x0020;
constexpr uint16_t XINPUT_GAMEPAD_LEFT_THUMB = 0x0040;
constexpr uint16_t XINPUT_GAMEPAD_RIGHT_THUMB = 0x0080;
constexpr uint16_t XINPUT_GAMEPAD_LEFT_SHOULDER = 0x0100;
constexpr uint16_t XINPUT_GAMEPAD_RIGHT_SHOULDER = 0x0200;
constexpr uint16_t XINPUT_GAMEPAD_GUIDE = 0x0400;
constexpr uint16_t XINPUT_GAMEPAD_A = 0x1000;
constexpr uint16_t XINPUT_GAMEPAD_B = 0x2000;
constexpr uint16_t XINPUT_GAMEPAD_X = 0x4000;
constexpr uint16_t XINPUT_GAMEPAD_Y = 0x8000;
constexpr int16_t XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE = 7849;

// Windows Virtual-Key codes (exact values for LegoToypad.ini & keyboard layout diagram parity)
constexpr UINT VK_BACK = 0x08;
constexpr UINT VK_TAB = 0x09;
constexpr UINT VK_RETURN = 0x0D;
constexpr UINT VK_SHIFT = 0x10;
constexpr UINT VK_CONTROL = 0x11;
constexpr UINT VK_MENU = 0x12;
constexpr UINT VK_PAUSE = 0x13;
constexpr UINT VK_CAPITAL = 0x14;
constexpr UINT VK_ESCAPE = 0x1B;
constexpr UINT VK_SPACE = 0x20;
constexpr UINT VK_PRIOR = 0x21;
constexpr UINT VK_NEXT = 0x22;
constexpr UINT VK_END = 0x23;
constexpr UINT VK_HOME = 0x24;
constexpr UINT VK_LEFT = 0x25;
constexpr UINT VK_UP = 0x26;
constexpr UINT VK_RIGHT = 0x27;
constexpr UINT VK_DOWN = 0x28;
constexpr UINT VK_SNAPSHOT = 0x2C;
constexpr UINT VK_INSERT = 0x2D;
constexpr UINT VK_DELETE = 0x2E;
constexpr UINT VK_LWIN = 0x5B;
constexpr UINT VK_RWIN = 0x5C;
constexpr UINT VK_APPS = 0x5D;
constexpr UINT VK_NUMPAD0 = 0x60;
constexpr UINT VK_NUMPAD1 = 0x61;
constexpr UINT VK_NUMPAD2 = 0x62;
constexpr UINT VK_NUMPAD3 = 0x63;
constexpr UINT VK_NUMPAD4 = 0x64;
constexpr UINT VK_NUMPAD5 = 0x65;
constexpr UINT VK_NUMPAD6 = 0x66;
constexpr UINT VK_NUMPAD7 = 0x67;
constexpr UINT VK_NUMPAD8 = 0x68;
constexpr UINT VK_NUMPAD9 = 0x69;
constexpr UINT VK_MULTIPLY = 0x6A;
constexpr UINT VK_ADD = 0x6B;
constexpr UINT VK_SUBTRACT = 0x6D;
constexpr UINT VK_DECIMAL = 0x6E;
constexpr UINT VK_DIVIDE = 0x6F;
constexpr UINT VK_F1 = 0x70;
constexpr UINT VK_F2 = 0x71;
constexpr UINT VK_F3 = 0x72;
constexpr UINT VK_F4 = 0x73;
constexpr UINT VK_F5 = 0x74;
constexpr UINT VK_F6 = 0x75;
constexpr UINT VK_F7 = 0x76;
constexpr UINT VK_F8 = 0x77;
constexpr UINT VK_F9 = 0x78;
constexpr UINT VK_F10 = 0x79;
constexpr UINT VK_F11 = 0x7A;
constexpr UINT VK_F12 = 0x7B;
constexpr UINT VK_NUMLOCK = 0x90;
constexpr UINT VK_SCROLL = 0x91;
constexpr UINT VK_LSHIFT = 0xA0;
constexpr UINT VK_RSHIFT = 0xA1;
constexpr UINT VK_LCONTROL = 0xA2;
constexpr UINT VK_RCONTROL = 0xA3;
constexpr UINT VK_LMENU = 0xA4;
constexpr UINT VK_RMENU = 0xA5;
constexpr UINT VK_OEM_1 = 0xBA;      // ';:'
constexpr UINT VK_OEM_PLUS = 0xBB;   // '=+'
constexpr UINT VK_OEM_COMMA = 0xBC;  // ',<'
constexpr UINT VK_OEM_MINUS = 0xBD;  // '-_'
constexpr UINT VK_OEM_PERIOD = 0xBE; // '.>'
constexpr UINT VK_OEM_2 = 0xBF;      // '/?'
constexpr UINT VK_OEM_3 = 0xC0;      // '`~'
constexpr UINT VK_OEM_4 = 0xDB;      // '[{'
constexpr UINT VK_OEM_5 = 0xDC;      // '\|'
constexpr UINT VK_OEM_6 = 0xDD;      // ']}'
constexpr UINT VK_OEM_7 = 0xDE;      // ''"'

// Monotonic tick count in ms & sleep
DWORD GetTickCount();
void Sleep(DWORD ms);

// UTF-8 <-> std::wstring conversion
std::string LinuxUtf8FromWide(const std::wstring& wide);
std::wstring LinuxWideFromUtf8(const std::string& utf8);

// Case-insensitive string comparisons (overloaded for both wchar_t and char
// because std::filesystem::path::c_str() is const char* on Linux)
int _wcsicmp(const wchar_t* a, const wchar_t* b);
int _wcsicmp(const char* a, const char* b);
int _wcsicmp(const char* a, const wchar_t* b);
int _wcsicmp(const wchar_t* a, const char* b);
int _wtoi(const wchar_t* s);

// Key label helper for DescribeKeyboardKey()
std::wstring LinuxVirtualKeyName(UINT vk);

// Windows-compatible INI persistence (overloaded for const char* and const wchar_t* file paths)
UINT GetPrivateProfileIntW(const wchar_t* section, const wchar_t* key, INT defaultValue, const char* filePath);
UINT GetPrivateProfileIntW(const wchar_t* section, const wchar_t* key, INT defaultValue, const wchar_t* filePath);

DWORD GetPrivateProfileStringW(const wchar_t* section, const wchar_t* key, const wchar_t* defaultValue,
	wchar_t* returnedString, DWORD size, const char* filePath);
DWORD GetPrivateProfileStringW(const wchar_t* section, const wchar_t* key, const wchar_t* defaultValue,
	wchar_t* returnedString, DWORD size, const wchar_t* filePath);

BOOL WritePrivateProfileStringW(const wchar_t* section, const wchar_t* key, const wchar_t* value, const char* filePath);
BOOL WritePrivateProfileStringW(const wchar_t* section, const wchar_t* key, const wchar_t* value, const wchar_t* filePath);

// Embedded ELF resource lookup (generated by generate_assets.py --linux-resources)
const uint8_t* LinuxGetEmbeddedResource(int resId, size_t& sizeOut);

#endif  // !_WIN32
