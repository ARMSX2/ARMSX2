// SPDX-FileCopyrightText: 2026 ARMSX2 contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <stdint.h>

// The app finds these with dlsym, and the build hides symbols by default.
#define ARMSX2_DISCORD_API __attribute__((visibility("default")))

#ifdef __cplusplus
extern "C" {
#endif

enum {
	ARMSX2_DISCORD_DISCONNECTED = 1,
	ARMSX2_DISCORD_REFRESHING = 2,
	ARMSX2_DISCORD_CONNECTING = 3,
	ARMSX2_DISCORD_CONNECTED = 4,
	ARMSX2_DISCORD_FAILED = 5,
};

ARMSX2_DISCORD_API void armsx2_discord_start(const char* access_token, const char* refresh_token, int64_t expires_at);
ARMSX2_DISCORD_API void armsx2_discord_authorize(void);
ARMSX2_DISCORD_API char* armsx2_discord_take_token(void);
ARMSX2_DISCORD_API int armsx2_discord_status(void);
ARMSX2_DISCORD_API char* armsx2_discord_error(void);
ARMSX2_DISCORD_API void armsx2_discord_set_activity(const char* serial, const char* title, const char* cover, const char* ra,
	int show_game, int64_t started);
ARMSX2_DISCORD_API void armsx2_discord_clear_activity(void);
ARMSX2_DISCORD_API char* armsx2_discord_friends(void);
ARMSX2_DISCORD_API char* armsx2_discord_self(void);
ARMSX2_DISCORD_API void armsx2_discord_free(char* text);
ARMSX2_DISCORD_API void armsx2_discord_pump(void);
ARMSX2_DISCORD_API void armsx2_discord_stop(void);

#ifdef __cplusplus
}
#endif
