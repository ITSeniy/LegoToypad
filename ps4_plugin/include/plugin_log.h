#pragma once

#include <stdint.h>

#define LEGOTOYPAD_DATA_DIR "/data/LegoToypad"
#define LEGOTOYPAD_TAGS_DIR "/data/LegoToypad/tags"
#define LEGOTOYPAD_LOG_PATH "/data/LegoToypad/debug.log"

void LogInit();
void LogShutdown();
void LogPrintf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void NotifyUser(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
