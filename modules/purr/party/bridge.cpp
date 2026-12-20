// Built separately against Microsoft's Party Windows SDK. No Godot headers or
// C++ library objects cross the DLL boundary.
#include "bridge.h"

#include <windows.h>

#include <Party_c.h>

#include <cstring>
#include <new>

namespace {
struct Network {
	PARTY_HANDLE party = nullptr;
	PARTY_LOCAL_USER_HANDLE user = nullptr;
	PARTY_NETWORK_HANDLE network = nullptr;
	PARTY_ENDPOINT_HANDLE local = nullptr;
	PARTY_CHAT_CONTROL_HANDLE chat = nullptr;
	bool voice = false;
	char invitation[PARTY_MAX_INVITATION_IDENTIFIER_STRING_LENGTH + 1] = {};

	~Network() {
		if (party) {
			PartyCleanup(party);
		}
	}

	bool start(const char *title, const char *id, const char *token, uint32_t capacity, const char *descriptor, const char *invite, bool audio) {
		voice = audio;
		if (PartyInitialize(title, &party) || PartyCreateLocalUser(party, id, token, &user)) {
			return false;
		}
		PARTY_NETWORK_DESCRIPTOR desc = {};
		if (capacity) {
			PARTY_NETWORK_CONFIGURATION config = { capacity, capacity, 1, 1, 1, PARTY_DIRECT_PEER_CONNECTIVITY_OPTIONS_NONE };
			if (PartyCreateNewNetwork(party, user, &config, 0, nullptr, nullptr, nullptr, &desc, invitation)) {
				return false;
			}
			invite = invitation;
		} else if (PartyDeserializeNetworkDescriptor(descriptor, &desc)) {
			return false;
		}

		PARTY_DEVICE_HANDLE device = nullptr;
		if (PartyConnectToNetwork(party, &desc, nullptr, &network) ||
				PartyNetworkAuthenticateLocalUser(network, user, invite, nullptr) ||
				PartyNetworkCreateEndpoint(network, user, 0, nullptr, nullptr, nullptr, &local) ||
				PartyGetLocalDevice(party, &device) ||
				PartyDeviceCreateChatControl(device, user, nullptr, nullptr, &chat) ||
				PartyNetworkConnectChatControl(network, chat, nullptr)) {
			return false;
		}
		if (voice && (PartyChatControlSetAudioInputMuted(chat, true) || PartyChatControlSetAudioInput(chat, PARTY_AUDIO_DEVICE_SELECTION_TYPE_SYSTEM_DEFAULT, nullptr, nullptr) || PartyChatControlSetAudioOutput(chat, PARTY_AUDIO_DEVICE_SELECTION_TYPE_SYSTEM_DEFAULT, nullptr, nullptr))) {
			return false;
		}
		return true;
	}

	bool change(const PARTY_STATE_CHANGE *state, PartyBridge::Callback callback, void *context) {
		switch (state->stateChangeType) {
			case PARTY_STATE_CHANGE_TYPE_CREATE_NEW_NETWORK_COMPLETED: {
				const auto *created = reinterpret_cast<const PARTY_CREATE_NEW_NETWORK_COMPLETED_STATE_CHANGE *>(state);
				char address[PARTY_MAX_SERIALIZED_NETWORK_DESCRIPTOR_STRING_LENGTH + 1] = {};
				if (created->result || PartySerializeNetworkDescriptor(&created->networkDescriptor, address)) {
					return false;
				}
				callback(context, PartyBridge::INVITATION, address, invitation, uint32_t(std::strlen(invitation)));
				break;
			}
			case PARTY_STATE_CHANGE_TYPE_CONNECT_TO_NETWORK_COMPLETED:
				return !reinterpret_cast<const PARTY_CONNECT_TO_NETWORK_COMPLETED_STATE_CHANGE *>(state)->result;
			case PARTY_STATE_CHANGE_TYPE_AUTHENTICATE_LOCAL_USER_COMPLETED:
				return !reinterpret_cast<const PARTY_AUTHENTICATE_LOCAL_USER_COMPLETED_STATE_CHANGE *>(state)->result;
			case PARTY_STATE_CHANGE_TYPE_CREATE_ENDPOINT_COMPLETED:
				if (reinterpret_cast<const PARTY_CREATE_ENDPOINT_COMPLETED_STATE_CHANGE *>(state)->result) {
					return false;
				}
				callback(context, PartyBridge::READY, nullptr, nullptr, 0);
				break;
			case PARTY_STATE_CHANGE_TYPE_CREATE_CHAT_CONTROL_COMPLETED:
				return !reinterpret_cast<const PARTY_CREATE_CHAT_CONTROL_COMPLETED_STATE_CHANGE *>(state)->result;
			case PARTY_STATE_CHANGE_TYPE_CONNECT_CHAT_CONTROL_COMPLETED:
				return !reinterpret_cast<const PARTY_CONNECT_CHAT_CONTROL_COMPLETED_STATE_CHANGE *>(state)->result;
			case PARTY_STATE_CHANGE_TYPE_SET_CHAT_AUDIO_INPUT_COMPLETED:
				if (reinterpret_cast<const PARTY_SET_CHAT_AUDIO_INPUT_COMPLETED_STATE_CHANGE *>(state)->result) {
					callback(context, PartyBridge::AUDIO_ERROR, nullptr, nullptr, 0);
				}
				break;
			case PARTY_STATE_CHANGE_TYPE_SET_CHAT_AUDIO_OUTPUT_COMPLETED:
				if (reinterpret_cast<const PARTY_SET_CHAT_AUDIO_OUTPUT_COMPLETED_STATE_CHANGE *>(state)->result) {
					callback(context, PartyBridge::AUDIO_ERROR, nullptr, nullptr, 0);
				}
				break;
			case PARTY_STATE_CHANGE_TYPE_NETWORK_DESTROYED:
			case PARTY_STATE_CHANGE_TYPE_LOCAL_USER_REMOVED:
			case PARTY_STATE_CHANGE_TYPE_LOCAL_USER_KICKED:
				return false;
			case PARTY_STATE_CHANGE_TYPE_ENDPOINT_CREATED:
			case PARTY_STATE_CHANGE_TYPE_ENDPOINT_DESTROYED: {
				bool joined = state->stateChangeType == PARTY_STATE_CHANGE_TYPE_ENDPOINT_CREATED;
				auto endpoint = joined ? reinterpret_cast<const PARTY_ENDPOINT_CREATED_STATE_CHANGE *>(state)->endpoint : reinterpret_cast<const PARTY_ENDPOINT_DESTROYED_STATE_CHANGE *>(state)->endpoint;
				if (endpoint == local) {
					return joined;
				}
				PartyString id = nullptr;
				if (!PartyEndpointGetEntityId(endpoint, &id) && id) {
					callback(context, joined ? PartyBridge::JOIN : PartyBridge::LEAVE, id, nullptr, 0);
				}
				break;
			}
			case PARTY_STATE_CHANGE_TYPE_ENDPOINT_MESSAGE_RECEIVED: {
				const auto *message = reinterpret_cast<const PARTY_ENDPOINT_MESSAGE_RECEIVED_STATE_CHANGE *>(state);
				PartyString id = nullptr;
				if (!PartyEndpointGetEntityId(message->senderEndpoint, &id) && id) {
					callback(context, PartyBridge::MESSAGE, id, message->messageBuffer, message->messageSize);
				}
				break;
			}
			case PARTY_STATE_CHANGE_TYPE_CHAT_CONTROL_JOINED_NETWORK: {
				auto other = reinterpret_cast<const PARTY_CHAT_CONTROL_JOINED_NETWORK_STATE_CHANGE *>(state)->chatControl;
				PartyString id = nullptr;
				if (other != chat && !PartyChatControlGetEntityId(other, &id) && id) {
					callback(context, PartyBridge::CHAT_JOIN, id, nullptr, 0);
				}
				break;
			}
			case PARTY_STATE_CHANGE_TYPE_CHAT_TEXT_RECEIVED: {
				const auto *message = reinterpret_cast<const PARTY_CHAT_TEXT_RECEIVED_STATE_CHANGE *>(state);
				PartyString id = nullptr;
				if (message->chatText && !PartyChatControlGetEntityId(message->senderChatControl, &id) && id) {
					callback(context, PartyBridge::TEXT, id, message->chatText, uint32_t(std::strlen(message->chatText)));
				}
				break;
			}
		}
		return true;
	}
};

void *open_party(const char *title, const char *id, const char *token, uint32_t capacity, const char *descriptor, const char *invite, bool voice) {
	auto *net = new (std::nothrow) Network;
	if (net && net->start(title, id, token, capacity, descriptor, invite, voice)) {
		return net;
	}
	delete net;
	return nullptr;
}

bool poll_party(void *handle, PartyBridge::Callback callback, void *context) {
	auto *net = static_cast<Network *>(handle);
	const PARTY_STATE_CHANGE *const *changes = nullptr;
	uint32_t count = 0;
	if (PartyStartProcessingStateChanges(net->party, &count, &changes)) {
		return false;
	}
	bool ok = true;
	for (uint32_t i = 0; ok && i < count; i++) {
		ok = net->change(changes[i], callback, context);
	}
	return !PartyFinishProcessingStateChanges(net->party, count, changes) && ok;
}

bool send_packet(void *handle, const char *target, const void *bytes, uint32_t size, uint32_t flags) {
	auto *net = static_cast<Network *>(handle);
	const PARTY_ENDPOINT_HANDLE *endpoints = nullptr;
	uint32_t count = 0;
	if (PartyNetworkGetEndpoints(net->network, &count, &endpoints)) {
		return false;
	}
	for (uint32_t i = 0; i < count; i++) {
		PartyString id = nullptr;
		if (!PartyEndpointGetEntityId(endpoints[i], &id) && id && std::strcmp(id, target) == 0) {
			PARTY_DATA_BUFFER buffer = { bytes, size };
			return !PartyEndpointSendMessage(net->local, 1, endpoints + i, static_cast<PARTY_SEND_MESSAGE_OPTIONS>(flags), nullptr, 1, &buffer, nullptr);
		}
	}
	return false;
}

// Party defaults to no communication. Grant permissions only after the game
// accepts the endpoint, regardless of whether chat or the endpoint joined first.
bool allow_chat(void *handle, const char *target, bool allowed) {
	auto *net = static_cast<Network *>(handle);
	uint32_t count = 0;
	const PARTY_CHAT_CONTROL_HANDLE *controls = nullptr;
	if (PartyNetworkGetChatControls(net->network, &count, &controls)) {
		return false;
	}
	uint32_t permissions = allowed ? PARTY_CHAT_PERMISSION_OPTIONS_RECEIVE_TEXT : PARTY_CHAT_PERMISSION_OPTIONS_NONE;
	if (allowed && net->voice) {
		permissions |= PARTY_CHAT_PERMISSION_OPTIONS_SEND_MICROPHONE_AUDIO | PARTY_CHAT_PERMISSION_OPTIONS_RECEIVE_AUDIO;
	}
	for (uint32_t i = 0; i < count; i++) {
		if (controls[i] == net->chat) {
			continue;
		}
		PartyString id = nullptr;
		if (PartyChatControlGetEntityId(controls[i], &id) || !id) {
			return false;
		}
		if (!std::strcmp(id, target) && PartyChatControlSetPermissions(net->chat, controls[i], static_cast<PARTY_CHAT_PERMISSION_OPTIONS>(permissions))) {
			return false;
		}
	}
	return true;
}

bool send_text(void *handle, const char *text) {
	auto *net = static_cast<Network *>(handle);
	uint32_t count = 0;
	const PARTY_CHAT_CONTROL_HANDLE *controls = nullptr;
	if (PartyNetworkGetChatControls(net->network, &count, &controls)) {
		return false;
	}
	bool sent = false;
	for (uint32_t i = 0; i < count; i++) {
		if (controls[i] == net->chat) {
			continue;
		}
		// Party requires the sender to filter text recipients explicitly.
		PARTY_CHAT_PERMISSION_OPTIONS permissions = PARTY_CHAT_PERMISSION_OPTIONS_NONE;
		if (PartyChatControlGetPermissions(net->chat, controls[i], &permissions) || !(permissions & PARTY_CHAT_PERMISSION_OPTIONS_RECEIVE_TEXT)) {
			continue;
		}
		if (PartyChatControlSendText(net->chat, 1, controls + i, text, 0, nullptr)) {
			return false;
		}
		sent = true;
	}
	return sent;
}

bool mute(void *handle, bool muted) {
	auto *net = static_cast<Network *>(handle);
	return net->voice && !PartyChatControlSetAudioInputMuted(net->chat, muted);
}

void close_party(void *handle) {
	delete static_cast<Network *>(handle);
}
} //namespace

extern "C" __declspec(dllexport) const PartyBridge *purr_party_v2() {
	static const PartyBridge bridge = { open_party, close_party, poll_party, send_packet, send_text, mute, allow_chat };
	return &bridge;
}
