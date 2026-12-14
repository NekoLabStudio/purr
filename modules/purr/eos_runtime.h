#pragma once

#include "epic_online_services.h"
#include "store_call.h"

#ifdef PURR_EOS_ENABLED
#include <eos_sdk.h>
#include <eos_version.h>
#include <eos_lobby.h>
#include <eos_p2p.h>
#ifdef ANDROID_ENABLED
#include <Android/eos_Android.h>
#endif

// Use the SDK's own function types, including its platform calling conventions.
// Resolve the entire set before initialisation so a mismatched runtime fails closed.
#define PURR_EOS_FUNCTIONS(X) \
	X(Initialize) X(Shutdown) X(GetVersion) X(EResult_ToString) \
	X(Platform_Create) X(Platform_Release) X(Platform_Tick) \
	X(Platform_GetConnectInterface) X(Platform_GetLobbyInterface) X(Platform_GetP2PInterface) \
	X(ProductUserId_FromString) X(ProductUserId_ToString) X(ProductUserId_IsValid) \
	X(Connect_CreateDeviceId) X(Connect_AddNotifyAuthExpiration) X(Connect_RemoveNotifyAuthExpiration) X(Connect_Login) X(Connect_CreateUser) X(Connect_GetLoginStatus) \
	X(Lobby_CreateLobby) X(Lobby_LeaveLobby) X(Lobby_JoinLobby) X(Lobby_SendInvite) \
	X(Lobby_AddNotifyLobbyInviteReceived) X(Lobby_RemoveNotifyLobbyInviteReceived) \
	X(Lobby_AddNotifyLobbyMemberStatusReceived) X(Lobby_RemoveNotifyLobbyMemberStatusReceived) \
	X(Lobby_CopyLobbyDetailsHandleByInviteId) X(Lobby_CopyLobbyDetailsHandle) \
	X(LobbyDetails_GetLobbyOwner) X(LobbyDetails_GetMemberCount) X(LobbyDetails_GetMemberByIndex) X(LobbyDetails_Release) \
	X(LobbySearch_SetParameter) X(LobbySearch_GetSearchResultCount) X(LobbyDetails_CopyInfo) X(LobbyDetails_Info_Release) \
	X(Lobby_CreateLobbySearch) X(LobbySearch_SetLobbyId) X(LobbySearch_Find) X(LobbySearch_Release) X(LobbySearch_CopySearchResultByIndex) \
	X(P2P_AcceptConnection) X(P2P_CloseConnection) X(P2P_CloseConnections) X(P2P_SendPacket) X(P2P_ReceivePacket)

struct EOSRuntime {
#define DECLARE_EOS(name) decltype(&EOS_##name) name = nullptr;
	PURR_EOS_FUNCTIONS(DECLARE_EOS)
#undef DECLARE_EOS

	void *library = nullptr;
	bool initialised = false;
	EOS_HPlatform platform = nullptr;
	EOS_HConnect connect = nullptr;
	EOS_HLobby lobbies = nullptr;
	EOS_HP2P p2p = nullptr;
	EOS_ProductUserId local = nullptr;
	EOS_HLobbySearch search = nullptr;
	EOS_NotificationId expiration = 0;
	bool browsing = false;
	EOS_NotificationId invites = 0;
	EOS_NotificationId changes = 0;
	EOS_P2P_SocketId socket = {};
	Ref<StoreCall> pending;
	EpicOnlineServices *api = nullptr;
	String display_name;
	bool create_user = false;

	bool open(EpicOnlineServices *p_api);
	~EOSRuntime();
	String id(EOS_ProductUserId p_id) const;
	void login(EOS_EExternalCredentialType p_type, const String &p_token);
	void signed_in(EOS_EResult p_result, EOS_ProductUserId p_id);
	void join(EOS_HLobbyDetails p_details);
	void entered(EOS_EResult p_result, const char *p_id);
	void refresh();
	void clear_lobby();
	void finish(EOS_EResult p_result);
	void complete(const Dictionary &p_result);
};
#endif
