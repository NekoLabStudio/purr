// A local two-member lobby. Replies synchronously to exercise deferred completion.
// The second member echoes packets backwards, including duplicates and a missing fragment.
#include <eos_sdk.h>
#include <eos_lobby.h>
#include <eos_p2p.h>
#include <eos_version.h>
#include <cstdlib>
#include <cstring>
#include <vector>

static auto success = EOS_EResult::EOS_Success;
static auto local_user = reinterpret_cast<EOS_ProductUserId>(1);
static auto remote_user = reinterpret_cast<EOS_ProductUserId>(2);

const char *EOS_GetVersion() {
	const char *version = std::getenv("TEST_EOS_VERSION");
	return version ? version : EOS_VERSION_STRING_BASE;
}
EOS_EResult EOS_Initialize(const EOS_InitializeOptions *) { return success; }
EOS_EResult EOS_Shutdown() { return success; }
EOS_HPlatform EOS_Platform_Create(const EOS_Platform_Options *) { return reinterpret_cast<EOS_HPlatform>(1); }
void EOS_Platform_Release(EOS_HPlatform) {}
void EOS_Platform_Tick(EOS_HPlatform) {}
EOS_HConnect EOS_Platform_GetConnectInterface(EOS_HPlatform) { return reinterpret_cast<EOS_HConnect>(1); }
EOS_HLobby EOS_Platform_GetLobbyInterface(EOS_HPlatform) { return reinterpret_cast<EOS_HLobby>(1); }
EOS_HP2P EOS_Platform_GetP2PInterface(EOS_HPlatform) { return reinterpret_cast<EOS_HP2P>(1); }
EOS_NotificationId EOS_Lobby_AddNotifyLobbyInviteReceived(EOS_HLobby, const EOS_Lobby_AddNotifyLobbyInviteReceivedOptions *, void *, EOS_Lobby_OnLobbyInviteReceivedCallback) { return 1; }
EOS_NotificationId EOS_Lobby_AddNotifyLobbyMemberStatusReceived(EOS_HLobby, const EOS_Lobby_AddNotifyLobbyMemberStatusReceivedOptions *, void *, EOS_Lobby_OnLobbyMemberStatusReceivedCallback) { return 2; }
void EOS_Lobby_RemoveNotifyLobbyInviteReceived(EOS_HLobby, EOS_NotificationId) {}
void EOS_Lobby_RemoveNotifyLobbyMemberStatusReceived(EOS_HLobby, EOS_NotificationId) {}
EOS_EResult EOS_ProductUserId_ToString(EOS_ProductUserId id, char *out, int32_t *) {
	strcpy(out, id == local_user ? "local" : "remote");
	return success;
}
EOS_ProductUserId EOS_ProductUserId_FromString(const char *) { return remote_user; }
EOS_ELoginStatus EOS_Connect_GetLoginStatus(EOS_HConnect, EOS_ProductUserId) { return EOS_ELoginStatus::EOS_LS_LoggedIn; }
void EOS_Connect_Login(EOS_HConnect, const EOS_Connect_LoginOptions *, void *data, EOS_Connect_OnLoginCallback done) {
	EOS_Connect_LoginCallbackInfo result = {};
	result.ClientData = data;
	result.LocalUserId = local_user;
	done(&result);
}
void EOS_Lobby_CreateLobby(EOS_HLobby, const EOS_Lobby_CreateLobbyOptions *, void *data, EOS_Lobby_OnCreateLobbyCallback done) {
	EOS_Lobby_CreateLobbyCallbackInfo result = {};
	result.ClientData = data;
	result.LobbyId = "test";
	done(&result);
}
EOS_EResult EOS_Lobby_CopyLobbyDetailsHandle(EOS_HLobby, const EOS_Lobby_CopyLobbyDetailsHandleOptions *, EOS_HLobbyDetails *out) {
	*out = reinterpret_cast<EOS_HLobbyDetails>(1);
	return success;
}
EOS_ProductUserId EOS_LobbyDetails_GetLobbyOwner(EOS_HLobbyDetails, const EOS_LobbyDetails_GetLobbyOwnerOptions *) { return local_user; }
uint32_t EOS_LobbyDetails_GetMemberCount(EOS_HLobbyDetails, const EOS_LobbyDetails_GetMemberCountOptions *) { return 2; }
EOS_ProductUserId EOS_LobbyDetails_GetMemberByIndex(EOS_HLobbyDetails, const EOS_LobbyDetails_GetMemberByIndexOptions *options) {
	return options->MemberIndex ? remote_user : local_user;
}
void EOS_LobbyDetails_Release(EOS_HLobbyDetails) {}
EOS_EResult EOS_P2P_AcceptConnection(EOS_HP2P, const EOS_P2P_AcceptConnectionOptions *) { return success; }
EOS_EResult EOS_P2P_CloseConnection(EOS_HP2P, const EOS_P2P_CloseConnectionOptions *) { return success; }
EOS_EResult EOS_P2P_CloseConnections(EOS_HP2P, const EOS_P2P_CloseConnectionsOptions *) { return success; }

struct Frame {
	EOS_P2P_SocketId socket;
	uint8_t channel;
	std::vector<uint8_t> bytes;
};
static std::vector<Frame> frames;

EOS_EResult EOS_P2P_SendPacket(EOS_HP2P, const EOS_P2P_SendPacketOptions *options) {
	if (options->DataLengthBytes > EOS_P2P_MAX_PACKET_SIZE || options->RemoteUserId != remote_user) {
		return EOS_EResult::EOS_InvalidParameters;
	}
	const uint8_t *bytes = static_cast<const uint8_t *>(options->Data);
	Frame frame = { *options->SocketId, options->Channel, { bytes, bytes + options->DataLengthBytes } };
	if (frame.channel != 3 || bytes[9] != 1) {
		frames.push_back(frame);
		if (bytes[9] == 1) {
			frames.push_back(frame);
		}
	}
	return success;
}

EOS_EResult EOS_P2P_ReceivePacket(EOS_HP2P, const EOS_P2P_ReceivePacketOptions *, EOS_ProductUserId *from, EOS_P2P_SocketId *socket, uint8_t *channel, void *out, uint32_t *length) {
	if (frames.empty()) {
		return EOS_EResult::EOS_NotFound;
	}
	const Frame &frame = frames.back();
	*from = remote_user;
	*channel = frame.channel;
	*socket = frame.socket;
	*length = frame.bytes.size();
	memcpy(out, frame.bytes.data(), *length);
	frames.pop_back();
	return success;
}

EOS_NotificationId EOS_Connect_AddNotifyAuthExpiration(EOS_HConnect, const EOS_Connect_AddNotifyAuthExpirationOptions *, void *, EOS_Connect_OnAuthExpirationCallback) { return 3; }
void EOS_Connect_RemoveNotifyAuthExpiration(EOS_HConnect, EOS_NotificationId) {}
EOS_EResult EOS_Lobby_CreateLobbySearch(EOS_HLobby, const EOS_Lobby_CreateLobbySearchOptions *, EOS_HLobbySearch *out) {
	*out = reinterpret_cast<EOS_HLobbySearch>(1);
	return success;
}
EOS_EResult EOS_LobbySearch_SetParameter(EOS_HLobbySearch, const EOS_LobbySearch_SetParameterOptions *) { return success; }
void EOS_LobbySearch_Find(EOS_HLobbySearch, const EOS_LobbySearch_FindOptions *, void *data, EOS_LobbySearch_OnFindCallback done) {
	EOS_LobbySearch_FindCallbackInfo info = {};
	info.ClientData = data;
	done(&info);
}
uint32_t EOS_LobbySearch_GetSearchResultCount(EOS_HLobbySearch, const EOS_LobbySearch_GetSearchResultCountOptions *) { return 2; }
EOS_EResult EOS_LobbySearch_CopySearchResultByIndex(EOS_HLobbySearch, const EOS_LobbySearch_CopySearchResultByIndexOptions *options, EOS_HLobbyDetails *out) {
	*out = reinterpret_cast<EOS_HLobbyDetails>(uintptr_t(options->LobbyIndex + 1));
	return success;
}
EOS_EResult EOS_LobbyDetails_CopyInfo(EOS_HLobbyDetails handle, const EOS_LobbyDetails_CopyInfoOptions *, EOS_LobbyDetails_Info **out) {
	static EOS_LobbyDetails_Info info = {};
	info.AvailableSlots = handle == reinterpret_cast<EOS_HLobbyDetails>(1) ? 1 : 0;
	info.LobbyId = info.AvailableSlots ? "open" : "full";
	*out = &info;
	return success;
}
void EOS_LobbyDetails_Info_Release(EOS_LobbyDetails_Info *) {}
void EOS_LobbySearch_Release(EOS_HLobbySearch) {}
