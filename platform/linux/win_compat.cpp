#ifndef _WIN32

#include "win_compat.h"

#include <cctype>
#include <fstream>
#include <mutex>
#include <sstream>
#include <vector>

namespace
{
	std::mutex g_iniMutex;

	std::string AsciiLower(const std::string& s)
	{
		std::string out;
		out.reserve(s.size());
		for (unsigned char c : s)
			out.push_back(static_cast<char>(std::tolower(c)));
		return out;
	}

	std::string Trim(const std::string& s)
	{
		size_t start = 0;
		while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n'))
			++start;
		size_t end = s.size();
		while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n'))
			--end;
		return s.substr(start, end - start);
	}

	std::vector<std::string> ReadIniLines(const std::string& path)
	{
		std::vector<std::string> lines;
		std::ifstream in(path, std::ios::binary);
		if (!in)
			return lines;
		std::string line;
		while (std::getline(in, line))
		{
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			lines.push_back(std::move(line));
		}
		return lines;
	}

	bool WriteIniLines(const std::string& path, const std::vector<std::string>& lines)
	{
		std::error_code ec;
		const std::filesystem::path p(path);
		if (p.has_parent_path())
			std::filesystem::create_directories(p.parent_path(), ec);

		const std::string tmpPath = path + ".tmp";
		{
			std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
			if (!out)
				return false;
			for (const auto& line : lines)
				out << line << '\n';
			if (!out.good())
				return false;
		}
		std::filesystem::rename(tmpPath, path, ec);
		if (ec)
		{
			// Fallback if rename across mounts fails
			std::ofstream out(path, std::ios::binary | std::ios::trunc);
			if (!out)
				return false;
			for (const auto& line : lines)
				out << line << '\n';
			std::filesystem::remove(tmpPath, ec);
			return out.good();
		}
		return true;
	}

	bool ParseSectionHeader(const std::string& trimmed, std::string& sectionOut)
	{
		if (trimmed.size() >= 2 && trimmed.front() == '[' && trimmed.back() == ']')
		{
			sectionOut = Trim(trimmed.substr(1, trimmed.size() - 2));
			return true;
		}
		return false;
	}

	bool ReadIniValueLocked(const std::string& path, const std::string& targetSection,
		const std::string& targetKey, std::string& valueOut)
	{
		const std::vector<std::string> lines = ReadIniLines(path);
		const std::string wantSection = AsciiLower(targetSection);
		const std::string wantKey = AsciiLower(targetKey);
		std::string currentSection;

		for (const auto& rawLine : lines)
		{
			const std::string trimmed = Trim(rawLine);
			if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#')
				continue;

			std::string parsedSection;
			if (ParseSectionHeader(trimmed, parsedSection))
			{
				currentSection = AsciiLower(parsedSection);
				continue;
			}

			if (currentSection != wantSection)
				continue;

			const size_t eq = rawLine.find('=');
			if (eq == std::string::npos)
				continue;
			const std::string k = AsciiLower(Trim(rawLine.substr(0, eq)));
			if (k != wantKey)
				continue;

			std::string v = Trim(rawLine.substr(eq + 1));
			if (v.size() >= 2 &&
				((v.front() == '"' && v.back() == '"') || (v.front() == '\'' && v.back() == '\'')))
			{
				v = v.substr(1, v.size() - 2);
			}
			valueOut = std::move(v);
			return true;
		}
		return false;
	}
}  // namespace

DWORD GetTickCount()
{
	using namespace std::chrono;
	static const auto start = steady_clock::now();
	const auto ms = duration_cast<milliseconds>(steady_clock::now() - start).count();
	// Offset by 1000ms so GetTickCount() never starts at 0 (main.cpp treats 0 as "unset").
	return static_cast<DWORD>(ms + 1000);
}

void Sleep(DWORD ms)
{
	std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

std::string LinuxUtf8FromWide(const std::wstring& wide)
{
	std::string out;
	out.reserve(wide.size());
	for (wchar_t wc : wide)
	{
		uint32_t cp = static_cast<uint32_t>(wc);
		if (cp < 0x80)
		{
			out.push_back(static_cast<char>(cp));
		}
		else if (cp < 0x800)
		{
			out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
			out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
		}
		else if (cp < 0x10000)
		{
			out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
			out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
		}
		else if (cp <= 0x10FFFF)
		{
			out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
			out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
		}
		else
		{
			out.push_back('?');
		}
	}
	return out;
}

std::wstring LinuxWideFromUtf8(const std::string& utf8)
{
	std::wstring out;
	out.reserve(utf8.size());
	size_t i = 0;
	while (i < utf8.size())
	{
		const unsigned char c = static_cast<unsigned char>(utf8[i]);
		uint32_t cp = 0;
		size_t extra = 0;
		if (c < 0x80)
		{
			cp = c;
			extra = 0;
		}
		else if ((c & 0xE0) == 0xC0)
		{
			cp = c & 0x1F;
			extra = 1;
		}
		else if ((c & 0xF0) == 0xE0)
		{
			cp = c & 0x0F;
			extra = 2;
		}
		else if ((c & 0xF8) == 0xF0)
		{
			cp = c & 0x07;
			extra = 3;
		}
		else
		{
			out.push_back(L'\uFFFD');
			++i;
			continue;
		}
		if (i + extra >= utf8.size())
		{
			out.push_back(L'\uFFFD');
			break;
		}
		bool valid = true;
		for (size_t k = 1; k <= extra; ++k)
		{
			const unsigned char cc = static_cast<unsigned char>(utf8[i + k]);
			if ((cc & 0xC0) != 0x80)
			{
				valid = false;
				break;
			}
			cp = (cp << 6) | (cc & 0x3F);
		}
		if (valid)
		{
			out.push_back(static_cast<wchar_t>(cp));
			i += extra + 1;
		}
		else
		{
			out.push_back(L'\uFFFD');
			++i;
		}
	}
	return out;
}

int _wcsicmp(const wchar_t* a, const wchar_t* b)
{
	if (!a) a = L"";
	if (!b) b = L"";
	while (*a && *b)
	{
		const wint_t ca = std::towlower(*a);
		const wint_t cb = std::towlower(*b);
		if (ca != cb)
			return ca < cb ? -1 : 1;
		++a;
		++b;
	}
	const wint_t ca = std::towlower(*a);
	const wint_t cb = std::towlower(*b);
	if (ca == cb) return 0;
	return ca < cb ? -1 : 1;
}

int _wcsicmp(const char* a, const char* b)
{
	const std::wstring wa = LinuxWideFromUtf8(a ? a : "");
	const std::wstring wb = LinuxWideFromUtf8(b ? b : "");
	return _wcsicmp(wa.c_str(), wb.c_str());
}

int _wcsicmp(const char* a, const wchar_t* b)
{
	const std::wstring wa = LinuxWideFromUtf8(a ? a : "");
	return _wcsicmp(wa.c_str(), b);
}

int _wcsicmp(const wchar_t* a, const char* b)
{
	const std::wstring wb = LinuxWideFromUtf8(b ? b : "");
	return _wcsicmp(a, wb.c_str());
}

int _wtoi(const wchar_t* s)
{
	if (!s)
		return 0;
	return static_cast<int>(std::wcstol(s, nullptr, 10));
}

std::wstring LinuxVirtualKeyName(UINT vk)
{
	if (vk >= 'A' && vk <= 'Z')
		return std::wstring(1, static_cast<wchar_t>(vk));
	if (vk >= '0' && vk <= '9')
		return std::wstring(1, static_cast<wchar_t>(vk));
	if (vk >= VK_F1 && vk <= VK_F12)
		return L"F" + std::to_wstring(vk - VK_F1 + 1);
	if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
		return L"Num " + std::to_wstring(vk - VK_NUMPAD0);

	switch (vk)
	{
	case VK_BACK: return L"Backspace";
	case VK_TAB: return L"Tab";
	case VK_RETURN: return L"Enter";
	case VK_SHIFT: return L"Shift";
	case VK_LSHIFT: return L"Left Shift";
	case VK_RSHIFT: return L"Right Shift";
	case VK_CONTROL: return L"Ctrl";
	case VK_LCONTROL: return L"Left Ctrl";
	case VK_RCONTROL: return L"Right Ctrl";
	case VK_MENU: return L"Alt";
	case VK_LMENU: return L"Left Alt";
	case VK_RMENU: return L"Right Alt";
	case VK_LWIN: return L"Left Super";
	case VK_RWIN: return L"Right Super";
	case VK_PAUSE: return L"Pause";
	case VK_CAPITAL: return L"Caps Lock";
	case VK_ESCAPE: return L"Esc";
	case VK_SPACE: return L"Space";
	case VK_PRIOR: return L"Page Up";
	case VK_NEXT: return L"Page Down";
	case VK_END: return L"End";
	case VK_HOME: return L"Home";
	case VK_LEFT: return L"Left";
	case VK_UP: return L"Up";
	case VK_RIGHT: return L"Right";
	case VK_DOWN: return L"Down";
	case VK_SNAPSHOT: return L"Print Screen";
	case VK_INSERT: return L"Insert";
	case VK_DELETE: return L"Delete";
	case VK_MULTIPLY: return L"Num *";
	case VK_ADD: return L"Num +";
	case VK_SUBTRACT: return L"Num -";
	case VK_DECIMAL: return L"Num .";
	case VK_DIVIDE: return L"Num /";
	case VK_NUMLOCK: return L"Num Lock";
	case VK_SCROLL: return L"Scroll Lock";
	case VK_OEM_1: return L";";
	case VK_OEM_PLUS: return L"=";
	case VK_OEM_COMMA: return L",";
	case VK_OEM_MINUS: return L"-";
	case VK_OEM_PERIOD: return L".";
	case VK_OEM_2: return L"/";
	case VK_OEM_3: return L"`";
	case VK_OEM_4: return L"[";
	case VK_OEM_5: return L"\\";
	case VK_OEM_6: return L"]";
	case VK_OEM_7: return L"'";
	default: break;
	}
	return L"(none)";
}

UINT GetPrivateProfileIntW(const wchar_t* section, const wchar_t* key, INT defaultValue, const char* filePath)
{
	if (!section || !key || !filePath)
		return static_cast<UINT>(defaultValue);

	std::lock_guard lock(g_iniMutex);
	std::string raw;
	if (!ReadIniValueLocked(filePath, LinuxUtf8FromWide(section), LinuxUtf8FromWide(key), raw))
		return static_cast<UINT>(defaultValue);
	if (raw.empty())
		return static_cast<UINT>(defaultValue);
	char* endPtr = nullptr;
	const long parsed = std::strtol(raw.c_str(), &endPtr, 0);
	if (endPtr == raw.c_str())
		return static_cast<UINT>(defaultValue);
	return static_cast<UINT>(parsed);
}

UINT GetPrivateProfileIntW(const wchar_t* section, const wchar_t* key, INT defaultValue, const wchar_t* filePath)
{
	const std::string utf8Path = filePath ? LinuxUtf8FromWide(filePath) : std::string();
	return GetPrivateProfileIntW(section, key, defaultValue, utf8Path.c_str());
}

DWORD GetPrivateProfileStringW(const wchar_t* section, const wchar_t* key, const wchar_t* defaultValue,
	wchar_t* returnedString, DWORD size, const char* filePath)
{
	if (!returnedString || size == 0)
		return 0;

	std::wstring result = defaultValue ? std::wstring(defaultValue) : std::wstring();
	if (section && key && filePath)
	{
		std::lock_guard lock(g_iniMutex);
		std::string raw;
		if (ReadIniValueLocked(filePath, LinuxUtf8FromWide(section), LinuxUtf8FromWide(key), raw))
			result = LinuxWideFromUtf8(raw);
	}

	const size_t copyLen = std::min(result.size(), static_cast<size_t>(size - 1));
	std::wmemcpy(returnedString, result.data(), copyLen);
	returnedString[copyLen] = L'\0';
	return static_cast<DWORD>(copyLen);
}

DWORD GetPrivateProfileStringW(const wchar_t* section, const wchar_t* key, const wchar_t* defaultValue,
	wchar_t* returnedString, DWORD size, const wchar_t* filePath)
{
	const std::string utf8Path = filePath ? LinuxUtf8FromWide(filePath) : std::string();
	return GetPrivateProfileStringW(section, key, defaultValue, returnedString, size, utf8Path.c_str());
}

BOOL WritePrivateProfileStringW(const wchar_t* section, const wchar_t* key, const wchar_t* value, const char* filePath)
{
	if (!section || !filePath)
		return FALSE;

	std::lock_guard lock(g_iniMutex);
	std::vector<std::string> lines = ReadIniLines(filePath);
	const std::string sectionUtf8 = LinuxUtf8FromWide(section);
	const std::string wantSection = AsciiLower(sectionUtf8);

	// Find section range [sectionStart, sectionEnd)
	size_t sectionStart = std::string::npos;
	size_t sectionEnd = lines.size();
	for (size_t i = 0; i < lines.size(); ++i)
	{
		std::string parsedSection;
		if (ParseSectionHeader(Trim(lines[i]), parsedSection))
		{
			if (sectionStart == std::string::npos)
			{
				if (AsciiLower(parsedSection) == wantSection)
					sectionStart = i;
			}
			else
			{
				sectionEnd = i;
				break;
			}
		}
	}

	// key == nullptr clears the entire section (matches Win32 WritePrivateProfileStringW)
	if (!key)
	{
		if (sectionStart != std::string::npos)
		{
			lines.erase(lines.begin() + static_cast<ptrdiff_t>(sectionStart),
				lines.begin() + static_cast<ptrdiff_t>(sectionEnd));
			return WriteIniLines(filePath, lines) ? TRUE : FALSE;
		}
		return TRUE;
	}

	const std::string keyUtf8 = LinuxUtf8FromWide(key);
	const std::string wantKey = AsciiLower(keyUtf8);

	if (sectionStart == std::string::npos)
	{
		if (!value)
			return TRUE; // nothing to delete
		if (!lines.empty() && !lines.back().empty())
			lines.emplace_back();
		lines.push_back("[" + sectionUtf8 + "]");
		lines.push_back(keyUtf8 + "=" + LinuxUtf8FromWide(value));
		return WriteIniLines(filePath, lines) ? TRUE : FALSE;
	}

	// Search for existing key inside the section
	size_t keyLine = std::string::npos;
	size_t insertPos = sectionEnd;
	// Walk backwards over trailing blank lines inside the section so newly inserted
	// keys stay tucked neatly inside the section above the blank separator line.
	while (insertPos > sectionStart + 1 && Trim(lines[insertPos - 1]).empty())
		--insertPos;

	for (size_t i = sectionStart + 1; i < sectionEnd; ++i)
	{
		const std::string trimmed = Trim(lines[i]);
		if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#')
			continue;
		const size_t eq = lines[i].find('=');
		if (eq == std::string::npos)
			continue;
		if (AsciiLower(Trim(lines[i].substr(0, eq))) == wantKey)
		{
			keyLine = i;
			break;
		}
	}

	if (!value)
	{
		if (keyLine != std::string::npos)
			lines.erase(lines.begin() + static_cast<ptrdiff_t>(keyLine));
		return WriteIniLines(filePath, lines) ? TRUE : FALSE;
	}

	const std::string newLine = keyUtf8 + "=" + LinuxUtf8FromWide(value);
	if (keyLine != std::string::npos)
		lines[keyLine] = newLine;
	else
		lines.insert(lines.begin() + static_cast<ptrdiff_t>(insertPos), newLine);

	return WriteIniLines(filePath, lines) ? TRUE : FALSE;
}

BOOL WritePrivateProfileStringW(const wchar_t* section, const wchar_t* key, const wchar_t* value, const wchar_t* filePath)
{
	const std::string utf8Path = filePath ? LinuxUtf8FromWide(filePath) : std::string();
	return WritePrivateProfileStringW(section, key, value, utf8Path.c_str());
}

#endif  // !_WIN32
