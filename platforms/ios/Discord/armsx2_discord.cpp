// SPDX-FileCopyrightText: 2026 ARMSX2 contributors
// SPDX-License-Identifier: MIT
//
// Discord rich presence and the friends who have ARMSX2 open, for iOS. MIT like Android's discord_bridge.cpp, for the
// same reason: this side links the proprietary SDK, so it includes no PCSX2 code and the GPL app never links it.
// What it publishes matches Android, so friends on either platform read each other back.
//
// Copyright (c) 2026 ARMSX2 contributors
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
// documentation files (the "Software"), to deal in the Software without restriction, including without limitation
// the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and
// to permit persons to whom the Software is furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all copies or substantial portions
// of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
// WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
// COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
// OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

#include "armsx2_discord.h"

#include <os/log.h>

#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <optional>
#include <string>

#define DISCORDPP_IMPLEMENTATION
#include <discordpp.h>

namespace
{
	constexpr uint64_t application_id = 1531447040435814411ULL;

	constexpr char field_sep = '\x1F';
	constexpr char record_sep = '\x1E';

	// Friends' statuses are theirs to write, so a separator in one must not start a row of its own.
	std::string field(std::string text)
	{
		std::erase_if(text, [](char c) { return c == field_sep || c == record_sep || c == '\0'; });
		return text;
	}

	// The logo uploaded as an art asset in the developer portal, as on Android.
	constexpr const char* logo_key = "armsx2";

	// A sign-in is refreshed when it has less than this left, so a session never runs into the expiry.
	constexpr int64_t refresh_margin_seconds = 24 * 60 * 60;

	struct activity_request
	{
		std::string serial;
		std::string title;
		std::string cover;
		std::string ra;
		bool show_game = true;
		int64_t started = 0;
	};

	struct bridge_state
	{
		std::shared_ptr<discordpp::Client> client;
		// Bumped for every client, so a callback from a stopped one changes nothing.
		uint64_t generation = 0;
		int status = ARMSX2_DISCORD_DISCONNECTED;
		bool ready = false;
		std::string refresh_token;
		// One refresh per client after a rejected connect; a second rejection means signing in again.
		bool refreshed = false;
		bool refreshing = false;
		std::string fresh_tokens;
		std::string error;
		// Replayed on every Ready, since a reconnect starts with no activity; nullopt with requested set means clear.
		bool requested = false;
		std::optional<activity_request> wanted;
	};

	bridge_state& state()
	{
		static bridge_state s;
		return s;
	}

	os_log_t log_handle()
	{
		static os_log_t handle = os_log_create("com.armsx2.ios", "Discord");
		return handle;
	}

	char* copy_out(const std::string& text)
	{
		char* out = static_cast<char*>(std::malloc(text.size() + 1));
		if (out)
			std::memcpy(out, text.c_str(), text.size() + 1);
		return out;
	}

	std::string from_c(const char* text)
	{
		return text ? std::string(text) : std::string();
	}

	// Presence and relationships only work once Ready, so Connected still reads as connecting.
	int bridge_status(discordpp::Client::Status status)
	{
		switch (status)
		{
			case discordpp::Client::Status::Disconnected:
			case discordpp::Client::Status::Disconnecting:
				return ARMSX2_DISCORD_DISCONNECTED;
			case discordpp::Client::Status::Connecting:
			case discordpp::Client::Status::Connected:
			case discordpp::Client::Status::Reconnecting:
			case discordpp::Client::Status::HttpWait:
				return ARMSX2_DISCORD_CONNECTING;
			case discordpp::Client::Status::Ready:
				return ARMSX2_DISCORD_CONNECTED;
			default:
				return ARMSX2_DISCORD_FAILED;
		}
	}

	std::string avatar_url(const discordpp::UserHandle& user)
	{
		return user.AvatarUrl(discordpp::UserHandle::AvatarType::Png, discordpp::UserHandle::AvatarType::Png);
	}

	void apply_activity(const activity_request& want)
	{
		discordpp::Activity activity;
		activity.SetType(discordpp::ActivityTypes::Playing);
		if (!want.title.empty())
		{
			activity.SetDetails(want.title);
			if (want.show_game)
				activity.SetStatusDisplayType(discordpp::StatusDisplayTypes::Details);
			// A set State is what tells a friend's client this is a game and not the library.
			activity.SetState(!want.ra.empty() ? want.ra : (want.serial.empty() ? std::string("-") : want.serial));
			if (want.started > 0)
			{
				discordpp::ActivityTimestamps timestamps;
				timestamps.SetStart(static_cast<uint64_t>(want.started) * 1000);
				activity.SetTimestamps(timestamps);
			}
		}
		else
		{
			activity.SetDetails(std::string("In the library"));
		}

		discordpp::ActivityAssets assets;
		assets.SetLargeImage(want.cover.empty() ? std::string(logo_key) : want.cover);
		// Friends parse the serial out of this, so nothing may be appended to it.
		assets.SetLargeText(want.serial.empty() ? (want.title.empty() ? std::string("ARMSX2") : want.title) : want.serial);
		if (!want.cover.empty())
		{
			assets.SetSmallImage(std::string(logo_key));
			assets.SetSmallText(std::string("ARMSX2"));
		}
		activity.SetAssets(assets);

		state().client->UpdateRichPresence(activity, [](discordpp::ClientResult result) {
			if (!result.Successful())
				os_log_error(log_handle(), "presence update failed: %{public}s", result.Error().c_str());
		});
	}

	void apply_wanted()
	{
		bridge_state& s = state();
		if (!s.requested)
			return;
		if (s.wanted)
			apply_activity(*s.wanted);
		else
			s.client->ClearRichPresence();
	}

	bool current(uint64_t generation)
	{
		return state().client && state().generation == generation;
	}

	void keep_tokens(const std::string& access, const std::string& refresh, int32_t expires_in)
	{
		bridge_state& s = state();
		s.refresh_token = refresh;
		const int64_t expires_at = static_cast<int64_t>(std::time(nullptr)) + expires_in;
		s.fresh_tokens = access + field_sep + refresh + field_sep + std::to_string(expires_at);
	}

	void connect_with(const std::string& access)
	{
		const uint64_t generation = state().generation;
		state().client->UpdateToken(discordpp::AuthorizationTokenType::Bearer, access, [generation](discordpp::ClientResult result) {
			if (!current(generation))
				return;
			if (result.Successful())
				state().client->Connect();
			else
				state().error = "token expired";
		});
	}

	void refresh_and_connect()
	{
		bridge_state& s = state();
		if (s.refresh_token.empty())
		{
			s.error = "token expired";
			return;
		}
		s.refreshed = true;
		s.refreshing = true;
		const uint64_t generation = s.generation;
		s.client->RefreshToken(application_id, s.refresh_token,
			[generation](discordpp::ClientResult result, std::string access, std::string refresh,
				discordpp::AuthorizationTokenType, int32_t expires_in, std::string) {
				if (!current(generation))
					return;
				state().refreshing = false;
				if (!result.Successful())
				{
					os_log_error(log_handle(), "refresh failed: %{public}s", result.Error().c_str());
					// Only Discord refusing the refresh token ends the sign-in; offline, the app tries again later.
					const bool refused = result.Type() == discordpp::ErrorType::HTTPError && !result.Retryable();
					state().error = refused ? "token expired" : "refresh failed";
					return;
				}
				keep_tokens(access, refresh, expires_in);
				connect_with(access);
			});
	}
} // namespace

extern "C" {

// Every call comes from the main thread, which also pumps. Returned strings are malloc'd; free them with
// armsx2_discord_free. A saved sign-in connects at once, refreshing first when it expires within a day; an empty
// access token only creates the client and waits for armsx2_discord_authorize. expires_at is Unix seconds.
void armsx2_discord_start(const char* access_token, const char* refresh_token, int64_t expires_at)
{
	bridge_state& s = state();
	if (s.client)
		return;

	s.client = std::make_shared<discordpp::Client>();
	s.generation++;
	s.client->SetApplicationId(application_id);
	s.error.clear();
	s.refresh_token = from_c(refresh_token);
	s.refreshed = false;
	const uint64_t generation = s.generation;

	s.client->SetStatusChangedCallback([generation](discordpp::Client::Status status, discordpp::Client::Error, int32_t code) {
		if (!current(generation))
			return;
		bridge_state& st = state();
		st.status = bridge_status(status);
		st.ready = status == discordpp::Client::Status::Ready;
		if (st.ready)
		{
			apply_wanted();
		}
		else if (status == discordpp::Client::Status::Disconnected && code != 0)
		{
			os_log_error(log_handle(), "disconnected (%d)", code);
			// An expired or revoked token surfaces here, not in UpdateToken.
			if (!st.refreshed)
				refresh_and_connect();
			else
				st.error = "disconnected (" + std::to_string(code) + ")";
		}
	});

	s.client->SetTokenExpirationCallback([generation]() {
		if (!current(generation))
			return;
		state().refreshed = false;
		refresh_and_connect();
	});

	const std::string access = from_c(access_token);
	if (access.empty())
		return;
	if (!s.refresh_token.empty() && expires_at - static_cast<int64_t>(std::time(nullptr)) < refresh_margin_seconds)
		refresh_and_connect();
	else
		connect_with(access);
}

void armsx2_discord_authorize(void)
{
	bridge_state& s = state();
	if (!s.client)
		return;
	s.error.clear();
	// An authorize whose callback never came makes the SDK ignore every later one.
	s.client->AbortAuthorize();
	const uint64_t generation = s.generation;

	// PKCE: a second app claiming the scheme cannot redeem the code, and there is no client secret.
	auto verifier = s.client->CreateAuthorizationCodeVerifier();

	discordpp::AuthorizationArgs args;
	args.SetClientId(application_id);
	args.SetScopes(discordpp::Client::GetDefaultPresenceScopes());
	args.SetCodeChallenge(verifier.Challenge());

	s.client->Authorize(args, [generation, verifier](discordpp::ClientResult result, std::string code, std::string redirect_uri) {
		if (!current(generation))
			return;
		if (!result.Successful() || code.empty())
		{
			state().error = result.Successful() ? std::string("no authorization code") : result.Error();
			return;
		}
		state().client->GetToken(application_id, code, verifier.Verifier(), redirect_uri,
			[generation](discordpp::ClientResult token_result, std::string access, std::string refresh,
				discordpp::AuthorizationTokenType, int32_t expires_in, std::string) {
				if (!current(generation))
					return;
				if (!token_result.Successful() || access.empty())
				{
					state().error = token_result.Successful() ? std::string("no token") : token_result.Error();
					return;
				}
				state().refreshed = false;
				keep_tokens(access, refresh, expires_in);
				connect_with(access);
			});
	});
}

// Tokens a sign-in or a refresh just produced, once: access \x1F refresh \x1F expiry in Unix seconds; "" otherwise.
char* armsx2_discord_take_token(void)
{
	std::string out;
	out.swap(state().fresh_tokens);
	return copy_out(out);
}

int armsx2_discord_status(void)
{
	const bridge_state& s = state();
	return s.refreshing && !s.ready ? ARMSX2_DISCORD_REFRESHING : s.status;
}

// The last error, or "". A sign-in Discord no longer accepts, even after a refresh, reads "token expired".
char* armsx2_discord_error(void)
{
	return copy_out(state().error);
}

// An empty title is the library. ra is the RetroAchievements line, "" for none. started is Unix seconds, 0 for none.
void armsx2_discord_set_activity(const char* serial, const char* title, const char* cover, const char* ra,
	int show_game, int64_t started)
{
	bridge_state& s = state();
	s.wanted = activity_request{from_c(serial), from_c(title), from_c(cover), from_c(ra), show_game != 0, started};
	s.requested = true;
	// Before Ready the status callback replays it.
	if (s.client && s.ready)
		apply_wanted();
}

void armsx2_discord_clear_activity(void)
{
	bridge_state& s = state();
	s.wanted.reset();
	s.requested = true;
	if (s.client && s.ready)
		apply_wanted();
}

// Friends in ARMSX2: records split by \x1E, fields by \x1F (name, game, serial, avatar URL), as on Android.
char* armsx2_discord_friends(void)
{
	bridge_state& s = state();
	if (!s.client || !s.ready)
		return copy_out("");

	std::string out;
	// The SDK's own group for online friends in this application, so the rest of the friends list is never read.
	for (const auto& relationship : s.client->GetRelationshipsByGroup(discordpp::RelationshipGroupType::OnlinePlayingGame))
	{
		const auto user = relationship.User();
		if (!user)
			continue;
		const std::string name = user->DisplayName();
		if (name.empty())
			continue;

		std::string game, serial;
		if (const auto activity = user->GameActivity())
		{
			const auto activity_state = activity->State();
			if (activity_state && !activity_state->empty())
			{
				game = activity->Details().value_or("");
				std::string large;
				if (const auto assets = activity->Assets())
					large = assets->LargeText().value_or("");
				// Builds before the serial moved to LargeText still have it in State.
				const std::string candidate = !large.empty() ? large : *activity_state;
				if (candidate != "-" && candidate != game && candidate != "ARMSX2")
					serial = candidate;
			}
		}

		if (!out.empty())
			out += record_sep;
		out += field(name);
		out += field_sep;
		out += field(game);
		out += field_sep;
		out += field(serial);
		out += field_sep;
		out += field(avatar_url(*user));
	}
	return copy_out(out);
}

// The signed-in user: name \x1F avatar URL, or "" before Ready.
char* armsx2_discord_self(void)
{
	bridge_state& s = state();
	if (!s.client || !s.ready)
		return copy_out("");
	const auto me = s.client->GetCurrentUserV2();
	if (!me)
		return copy_out("");
	return copy_out(field(me->DisplayName()) + field_sep + field(avatar_url(*me)));
}

void armsx2_discord_free(char* text)
{
	std::free(text);
}

void armsx2_discord_pump(void)
{
	discordpp::RunCallbacks();
}

void armsx2_discord_stop(void)
{
	bridge_state& s = state();
	if (!s.client)
		return;
	s.client->Disconnect();
	s.client.reset();
	s.ready = false;
	s.refreshing = false;
	s.status = ARMSX2_DISCORD_DISCONNECTED;
	s.refresh_token.clear();
	s.fresh_tokens.clear();
	s.error.clear();
	s.requested = false;
	s.wanted.reset();
}

} // extern "C"
