#pragma once
#include <stdint.h>

// Private boundary between the engine and the separately built Party adapter.
// All buffers belong to the caller and are valid only for the duration of a call.
struct PartyBridge {
	enum Event {
		READY,
		INVITATION,
		JOIN,
		LEAVE,
		MESSAGE,
		TEXT,
		AUDIO_ERROR,
		CHAT_JOIN,
	};
	using Callback = void (*)(void *, Event, const char *, const void *, uint32_t);
	void *(*open)(const char *title, const char *user, const char *token, uint32_t capacity, const char *descriptor, const char *invitation, bool voice);
	void (*close)(void *);
	bool (*poll)(void *, Callback, void *);
	bool (*send)(void *, const char *, const void *, uint32_t, uint32_t);
	bool (*chat)(void *, const char *);
	bool (*mute)(void *, bool);
	bool (*allow_chat)(void *, const char *, bool);
};
