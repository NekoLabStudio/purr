#include "eos_runtime.h"
#include "eos_multiplayer_peer.h"
#include "platform_sdk.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/io/file_access.h"
#include "core/os/os.h"
#include "core/object/callable_mp.h"
#if defined(ANDROID_ENABLED) || defined(IOS_ENABLED)
#include <dlfcn.h>
#endif

EpicOnlineServices *EpicOnlineServices::singleton = nullptr;

namespace {
Dictionary failure(const String &p_error, const String &p_message) {
	Dictionary result;
	result["ok"] = false;
	result["error"] = p_error;
	result["message"] = p_message;
	return result;
}

Signal failed(const String &p_code, const String &p_message) {
	Ref<StoreCall> call;
	call.instantiate();
	callable_mp_static(&StoreCall::finish).call_deferred(failure(p_code, p_message), call);
	return Signal(call.ptr(), "completed");
}
} // namespace

#ifdef PURR_EOS_ENABLED
using Result = EOS_EResult;
using Token = EOS_EExternalCredentialType;

bool EOSRuntime::open(EpicOnlineServices *p_api) {
	api = p_api;
	[[maybe_unused]] OS *os = OS::get_singleton();
	const CharString product = String(GLOBAL_GET("epic_online_services/product_id")).utf8();
	const CharString sandbox = String(GLOBAL_GET("epic_online_services/sandbox_id")).utf8();
	const CharString deployment = String(GLOBAL_GET("epic_online_services/deployment_id")).utf8();
	const CharString client = String(GLOBAL_GET("epic_online_services/client_id")).utf8();
	const CharString secret = String(GLOBAL_GET("epic_online_services/client_secret")).utf8();
	if (!product.length() || !sandbox.length() || !deployment.length() || !client.length() || !secret.length()) {
		return false;
	}
#if defined(ANDROID_ENABLED) || defined(IOS_ENABLED)
#ifdef ANDROID_ENABLED
	library = dlopen("libEOSSDK.so", RTLD_NOW | RTLD_LOCAL);
#else
	library = dlopen("@executable_path/Frameworks/EOSSDK.framework/EOSSDK", RTLD_NOW | RTLD_LOCAL);
#endif
	if (!library) {
		return false;
	}
#define RESOLVE(name) name = reinterpret_cast<decltype(name)>(dlsym(library, "EOS_" #name)); if (!name) return false;
#else
#ifdef TOOLS_ENABLED
	const String sdk = PlatformSDK::root(os->get_environment("EOS_SDK_PATH"), PlatformSDK::host(), false);
	if (!sdk.is_absolute_path()) {
		return false;
	}
	const String root = sdk.path_join("Bin");
#else
	const String root = os->get_executable_path().get_base_dir();
#endif
	const String path = root.path_join(PlatformSDK::eos_library(PlatformSDK::host()));
	if (!FileAccess::exists(path) || os->open_dynamic_library(path, library) != OK) {
		return false;
	}
	void *address = nullptr;
#define RESOLVE(name) if (os->get_dynamic_library_symbol_handle(library, "EOS_" #name, address) != OK) return false; name = reinterpret_cast<decltype(name)>(address);
#endif
	PURR_EOS_FUNCTIONS(RESOLVE)
#undef RESOLVE
	const String version_number = String::utf8(GetVersion());
	ERR_FAIL_COND_V_MSG(!PlatformSDK::compatible(version_number, EOS_VERSION_STRING_BASE), false, vformat("Found EOS %s. This build requires EOS %s or newer.", version_number, EOS_VERSION_STRING_BASE));
	const CharString title = String(GLOBAL_GET("application/config/name")).utf8();
	const CharString version = String(GLOBAL_GET("application/config/version")).utf8();
	EOS_InitializeOptions init = {};
	init.ApiVersion = EOS_INITIALIZE_API_LATEST;
	init.ProductName = title.length() ? title.get_data() : "Game";
	init.ProductVersion = version.length() ? version.get_data() : "1";
#ifdef ANDROID_ENABLED
	const CharString dir = os->get_user_data_dir().utf8();
	EOS_Android_InitializeOptions android = {};
	android.ApiVersion = EOS_ANDROID_INITIALIZEOPTIONS_API_LATEST;
	android.OptionalInternalDirectory = dir.get_data();
	init.SystemInitializeOptions = &android;
#endif
	const Result result = Initialize(&init);
	ERR_FAIL_COND_V_MSG(result != Result::EOS_Success, false, EResult_ToString(result));
	initialised = true;
	EOS_Platform_Options options = {};
	options.ApiVersion = EOS_PLATFORM_OPTIONS_API_LATEST;
	options.ProductId = product.get_data();
	options.SandboxId = sandbox.get_data();
	options.DeploymentId = deployment.get_data();
	options.ClientCredentials.ClientId = client.get_data();
	options.ClientCredentials.ClientSecret = secret.get_data();
	options.Flags = EOS_PF_DISABLE_OVERLAY;
	options.TickBudgetInMilliseconds = 2;
	platform = Platform_Create(&options);
	ERR_FAIL_NULL_V_MSG(platform, false, "Check the Epic Online Services product and client settings.");
	connect = Platform_GetConnectInterface(platform);
	lobbies = Platform_GetLobbyInterface(platform);
	p2p = Platform_GetP2PInterface(platform);
	if (!connect || !lobbies || !p2p) {
		return false;
	}
	EOS_Lobby_AddNotifyLobbyInviteReceivedOptions receive = {};
	receive.ApiVersion = EOS_LOBBY_ADDNOTIFYLOBBYINVITERECEIVED_API_LATEST;
	invites = Lobby_AddNotifyLobbyInviteReceived(lobbies, &receive, this, [](const EOS_Lobby_LobbyInviteReceivedCallbackInfo *info) {
		auto *self = static_cast<EOSRuntime *>(info->ClientData);
		if (self->local && self->local == info->LocalUserId) {
			self->api->call_deferred("emit_signal", "invite_received", String::utf8(info->InviteId), self->id(info->TargetUserId));
		}
	});
	EOS_Lobby_AddNotifyLobbyMemberStatusReceivedOptions members = {};
	members.ApiVersion = EOS_LOBBY_ADDNOTIFYLOBBYMEMBERSTATUSRECEIVED_API_LATEST;
	changes = Lobby_AddNotifyLobbyMemberStatusReceived(lobbies, &members, this, [](const EOS_Lobby_LobbyMemberStatusReceivedCallbackInfo *info) {
		auto *self = static_cast<EOSRuntime *>(info->ClientData);
		if (self->api->lobby == info->LobbyId) {
			self->refresh();
		}
	});
	EOS_Connect_AddNotifyAuthExpirationOptions expiry = {};
	expiry.ApiVersion = EOS_CONNECT_ADDNOTIFYAUTHEXPIRATION_API_LATEST;
	expiration = Connect_AddNotifyAuthExpiration(connect, &expiry, this, [](const EOS_Connect_AuthExpirationCallbackInfo *info) {
		auto *self = static_cast<EOSRuntime *>(info->ClientData);
		if (self->local && self->local == info->LocalUserId) {
			self->api->call_deferred("emit_signal", "authentication_expiring");
		}
	});
	return changes && invites && expiration;
}

EOSRuntime::~EOSRuntime() {
	if (expiration) {
		Connect_RemoveNotifyAuthExpiration(connect, expiration);
	}
	if (invites) {
		Lobby_RemoveNotifyLobbyInviteReceived(lobbies, invites);
	}
	if (changes) {
		Lobby_RemoveNotifyLobbyMemberStatusReceived(lobbies, changes);
	}
	if (search) {
		LobbySearch_Release(search);
	}
	if (platform) {
		Platform_Release(platform);
	}
	if (initialised) {
		Shutdown();
	}
	if (library) {
#if defined(ANDROID_ENABLED) || defined(IOS_ENABLED)
		dlclose(library);
#else
		OS::get_singleton()->close_dynamic_library(library);
#endif
	}
}

String EOSRuntime::id(EOS_ProductUserId p_id) const {
	char buffer[EOS_PRODUCTUSERID_MAX_LENGTH + 1];
	int32_t length = sizeof(buffer);
	return p_id && ProductUserId_ToString(p_id, buffer, &length) == Result::EOS_Success ? String::utf8(buffer) : String();
}

void EOSRuntime::complete(const Dictionary &p_result) {
	callable_mp_static(&StoreCall::finish).call_deferred(p_result, pending);
	pending.unref();
}

void EOSRuntime::finish(Result p_result) {
	if (p_result != Result::EOS_Success) {
		const String code = String::utf8(EResult_ToString(p_result));
		complete(failure(code.trim_prefix("EOS_").to_snake_case(), code));
		return;
	}
	Dictionary result;
	result["ok"] = true;
	result["product_user_id"] = api->user;
	result["lobby_id"] = api->lobby;
	complete(result);
}

void EOSRuntime::signed_in(Result p_result, EOS_ProductUserId p_id) {
	if (p_result == Result::EOS_Success) {
		if (local && local != p_id) {
			complete(failure("different_user", "Refresh credentials for the current user."));
			return;
		}
		local = p_id;
		api->user = id(local);
	}
	finish(p_result);
}

void EOSRuntime::login(Token p_type, const String &p_token) {
	const CharString token = p_token.utf8();
	const CharString name = display_name.utf8();
	EOS_Connect_Credentials credentials = {};
	credentials.ApiVersion = EOS_CONNECT_CREDENTIALS_API_LATEST;
	credentials.Token = token.length() ? token.get_data() : nullptr;
	credentials.Type = p_type;
	EOS_Connect_UserLoginInfo profile = {};
	profile.ApiVersion = EOS_CONNECT_USERLOGININFO_API_LATEST;
	profile.DisplayName = name.get_data();
	EOS_Connect_LoginOptions options = {};
	options.ApiVersion = EOS_CONNECT_LOGIN_API_LATEST;
	options.Credentials = &credentials;
	options.UserLoginInfo = name.length() ? &profile : nullptr;
	Connect_Login(connect, &options, this, [](const EOS_Connect_LoginCallbackInfo *info) {
		auto *self = static_cast<EOSRuntime *>(info->ClientData);
		if (info->ResultCode == Result::EOS_InvalidUser && self->create_user && info->ContinuanceToken) {
			EOS_Connect_CreateUserOptions create = {};
			create.ApiVersion = EOS_CONNECT_CREATEUSER_API_LATEST;
			create.ContinuanceToken = info->ContinuanceToken;
			self->Connect_CreateUser(self->connect, &create, self, [](const EOS_Connect_CreateUserCallbackInfo *created) {
				static_cast<EOSRuntime *>(created->ClientData)->signed_in(created->ResultCode, created->LocalUserId);
			});
		} else {
			self->signed_in(info->ResultCode, info->LocalUserId);
		}
	});
}

void EOSRuntime::clear_lobby() {
	if (api->peer) {
		api->peer->close();
	}
	api->lobby = String();
	api->members.clear();
	api->owner = String();
	api->call_deferred("emit_signal", "lobby_changed");
}

void EOSRuntime::refresh() {
	const CharString lobby = api->lobby.utf8();
	EOS_Lobby_CopyLobbyDetailsHandleOptions copy = {};
	copy.ApiVersion = EOS_LOBBY_COPYLOBBYDETAILSHANDLE_API_LATEST;
	copy.LocalUserId = local;
	copy.LobbyId = lobby.get_data();
	EOS_HLobbyDetails details = nullptr;
	if (Lobby_CopyLobbyDetailsHandle(lobbies, &copy, &details) != Result::EOS_Success) {
		clear_lobby();
		return;
	}
	EOS_LobbyDetails_GetLobbyOwnerOptions owner = {};
	owner.ApiVersion = EOS_LOBBYDETAILS_GETLOBBYOWNER_API_LATEST;
	api->owner = id(LobbyDetails_GetLobbyOwner(details, &owner));
	EOS_LobbyDetails_GetMemberCountOptions count = {};
	count.ApiVersion = EOS_LOBBYDETAILS_GETMEMBERCOUNT_API_LATEST;
	const uint32_t total = LobbyDetails_GetMemberCount(details, &count);
	api->members.clear();
	for (uint32_t i = 0; i < total; i++) {
		EOS_LobbyDetails_GetMemberByIndexOptions member = {};
		member.ApiVersion = EOS_LOBBYDETAILS_GETMEMBERBYINDEX_API_LATEST;
		member.MemberIndex = i;
		String player = id(LobbyDetails_GetMemberByIndex(details, &member));
		if (!player.is_empty()) {
			api->members.push_back(player);
		}
	}
	LobbyDetails_Release(details);
	if (!api->members.has(api->user)) {
		clear_lobby();
		return;
	}
	api->call_deferred("emit_signal", "lobby_changed");
}

void EOSRuntime::entered(Result p_result, const char *p_id) {
	if (!local) {
		complete(failure("signed_out", "The user signed out while joining."));
		return;
	}
	if (p_result == Result::EOS_Success && p_id) {
		api->lobby = String::utf8(p_id);
		socket.ApiVersion = EOS_P2P_SOCKETID_API_LATEST;
		const CharString hash = api->lobby.sha256_text().left(32).utf8();
		memcpy(socket.SocketName, hash.get_data(), 33);
		refresh();
		if (api->lobby.is_empty()) {
			complete(failure("missing_lobby", "Could not read the joined lobby."));
			return;
		}
	}
	finish(p_result);
}

void EOSRuntime::join(EOS_HLobbyDetails p_details) {
	EOS_Lobby_JoinLobbyOptions options = {};
	options.ApiVersion = EOS_LOBBY_JOINLOBBY_API_LATEST;
	options.LocalUserId = local;
	options.LobbyDetailsHandle = p_details;
	Lobby_JoinLobby(lobbies, &options, this, [](const EOS_Lobby_JoinLobbyCallbackInfo *info) {
		static_cast<EOSRuntime *>(info->ClientData)->entered(info->ResultCode, info->LobbyId);
	});
	LobbyDetails_Release(p_details);
}
#endif

EpicOnlineServices::EpicOnlineServices() {
	singleton = this;
	for (const char *key : { "product_id", "sandbox_id", "deployment_id", "client_id", "client_secret" }) {
		GLOBAL_DEF_BASIC("epic_online_services/" + String(key), "");
	}
#ifdef PURR_EOS_ENABLED
	if (!Engine::get_singleton()->is_editor_hint()) {
		runtime = memnew(EOSRuntime);
		if (!runtime->open(this)) {
			memdelete(runtime);
			runtime = nullptr;
		}
	}
#endif
}

EpicOnlineServices::~EpicOnlineServices() {
	if (peer) {
		peer->close();
	}
#ifdef PURR_EOS_ENABLED
	if (runtime) {
		memdelete(runtime);
	}
#endif
	singleton = nullptr;
}

void EpicOnlineServices::tick() {
#ifdef PURR_EOS_ENABLED
	if (runtime) {
		runtime->Platform_Tick(runtime->platform);
		if (runtime->local && runtime->Connect_GetLoginStatus(runtime->connect, runtime->local) != EOS_ELoginStatus::EOS_LS_LoggedIn) {
			runtime->clear_lobby();
			runtime->local = nullptr;
			user = String();
			emit_signal("signed_out");
		}
	}
#endif
}

#ifdef PURR_EOS_ENABLED
// Serialise changes to the single active user and lobby. Every completion is
// deferred, including failures reported synchronously by the SDK.
#define BEGIN_REQUEST(m_login) \
	if (!runtime) return failed("unavailable", "Configure the EOS SDK and product settings first."); \
	if (runtime->pending.is_valid()) return failed("busy", "An EOS request is already in progress."); \
	if (!m_login && !runtime->local) return failed("not_signed_in", "Call EpicOnlineServices.authenticate() first."); \
	runtime->pending.instantiate(); \
	const Signal done(runtime->pending.ptr(), "completed")
#else
#define BEGIN_REQUEST(m_login) return failed("unavailable", "This build has no EOS support.")
#endif

Signal EpicOnlineServices::authenticate(Credential p_type, const String &p_token, const String &p_display_name, bool p_create) {
	if (p_type < STEAM_SESSION_TICKET || p_type > DEVICE_ID || (p_type == DEVICE_ID ? p_display_name.strip_edges().is_empty() : p_token.is_empty())) {
		return failed("invalid_credentials", "Provide a token, or a display name for device login.");
	}
	if (!user.is_empty() && p_create) {
		return failed("already_signed_in", "Refresh the current identity with create_user disabled.");
	}
	BEGIN_REQUEST(true);
#ifdef PURR_EOS_ENABLED
	runtime->display_name = p_display_name;
	runtime->create_user = p_create;
	if (p_type == DEVICE_ID && runtime->local) {
		runtime->login(Token::EOS_ECT_DEVICEID_ACCESS_TOKEN, "");
	} else if (p_type == DEVICE_ID) {
		const CharString model = OS::get_singleton()->get_name().utf8();
		EOS_Connect_CreateDeviceIdOptions options = {};
		options.ApiVersion = EOS_CONNECT_CREATEDEVICEID_API_LATEST;
		options.DeviceModel = model.get_data();
		runtime->Connect_CreateDeviceId(runtime->connect, &options, runtime, [](const EOS_Connect_CreateDeviceIdCallbackInfo *info) {
			auto *self = static_cast<EOSRuntime *>(info->ClientData);
			if (info->ResultCode == Result::EOS_Success || info->ResultCode == Result::EOS_DuplicateNotAllowed) {
				self->login(Token::EOS_ECT_DEVICEID_ACCESS_TOKEN, "");
			} else {
				self->finish(info->ResultCode);
			}
		});
	} else {
		static const Token types[] = { Token::EOS_ECT_STEAM_SESSION_TICKET, Token::EOS_ECT_EPIC_ID_TOKEN, Token::EOS_ECT_APPLE_ID_TOKEN, Token::EOS_ECT_GOOGLE_ID_TOKEN };
		runtime->login(types[p_type], p_token);
	}
	return done;
#endif
}

Signal EpicOnlineServices::create_lobby(int p_max_players, bool p_public) {
	if (p_max_players < 2 || p_max_players > 32) {
		return failed("invalid_capacity", "Use 2 to 32 players.");
	}
	if (!lobby.is_empty()) {
		return failed("in_lobby", "Leave the current lobby first.");
	}
	BEGIN_REQUEST(false);
#ifdef PURR_EOS_ENABLED
	EOS_Lobby_CreateLobbyOptions options = {};
	options.ApiVersion = EOS_LOBBY_CREATELOBBY_API_LATEST;
	options.LocalUserId = runtime->local;
	options.MaxLobbyMembers = p_max_players;
	options.PermissionLevel = p_public ? EOS_ELobbyPermissionLevel::EOS_LPL_PUBLICADVERTISED : EOS_ELobbyPermissionLevel::EOS_LPL_INVITEONLY;
	options.bAllowInvites = EOS_TRUE;
	options.BucketId = "default";
	runtime->Lobby_CreateLobby(runtime->lobbies, &options, runtime, [](const EOS_Lobby_CreateLobbyCallbackInfo *info) {
		static_cast<EOSRuntime *>(info->ClientData)->entered(info->ResultCode, info->LobbyId);
	});
	return done;
#endif
}

Signal EpicOnlineServices::join_lobby(const String &p_id) {
	if (!lobby.is_empty() || p_id.is_empty()) {
		return failed("invalid_lobby", "Leave the current lobby and provide a public lobby ID.");
	}
	return search_lobbies(p_id);
}

Signal EpicOnlineServices::find_lobbies() {
	return search_lobbies(String());
}

Signal EpicOnlineServices::search_lobbies(const String &p_id) {
	BEGIN_REQUEST(false);
#ifdef PURR_EOS_ENABLED
	EOS_Lobby_CreateLobbySearchOptions create = {};
	create.ApiVersion = EOS_LOBBY_CREATELOBBYSEARCH_API_LATEST;
	runtime->browsing = p_id.is_empty();
	create.MaxResults = runtime->browsing ? 32 : 1;
	Result result = runtime->Lobby_CreateLobbySearch(runtime->lobbies, &create, &runtime->search);
	if (result == Result::EOS_Success && runtime->browsing) {
		EOS_Lobby_AttributeData bucket = {};
		bucket.ApiVersion = EOS_LOBBY_ATTRIBUTEDATA_API_LATEST;
		bucket.Key = EOS_LOBBY_SEARCH_BUCKET_ID;
		bucket.ValueType = EOS_EAttributeType::EOS_AT_STRING;
		bucket.Value.AsUtf8 = "default";
		EOS_LobbySearch_SetParameterOptions filter = {};
		filter.ApiVersion = EOS_LOBBYSEARCH_SETPARAMETER_API_LATEST;
		filter.Parameter = &bucket;
		filter.ComparisonOp = EOS_EComparisonOp::EOS_CO_EQUAL;
		result = runtime->LobbySearch_SetParameter(runtime->search, &filter);
	} else if (result == Result::EOS_Success) {
		const CharString id = p_id.utf8();
		EOS_LobbySearch_SetLobbyIdOptions filter = {};
		filter.ApiVersion = EOS_LOBBYSEARCH_SETLOBBYID_API_LATEST;
		filter.LobbyId = id.get_data();
		result = runtime->LobbySearch_SetLobbyId(runtime->search, &filter);
	}
	if (result != Result::EOS_Success) {
		if (runtime->search) {
			runtime->LobbySearch_Release(runtime->search);
			runtime->search = nullptr;
		}
		runtime->finish(result);
		return done;
	}
	EOS_LobbySearch_FindOptions find = {};
	find.ApiVersion = EOS_LOBBYSEARCH_FIND_API_LATEST;
	find.LocalUserId = runtime->local;
	runtime->LobbySearch_Find(runtime->search, &find, runtime, [](const EOS_LobbySearch_FindCallbackInfo *info) {
		auto *self = static_cast<EOSRuntime *>(info->ClientData);
		EOS_HLobbyDetails details = nullptr;
		EOS_LobbySearch_CopySearchResultByIndexOptions copy = {};
		copy.ApiVersion = EOS_LOBBYSEARCH_COPYSEARCHRESULTBYINDEX_API_LATEST;
		if (!self->local || info->ResultCode != Result::EOS_Success) {
			self->LobbySearch_Release(self->search);
			self->search = nullptr;
			self->finish(self->local ? info->ResultCode : Result::EOS_InvalidUser);
			return;
		}
		if (self->browsing) {
			EOS_LobbySearch_GetSearchResultCountOptions count = {};
			count.ApiVersion = EOS_LOBBYSEARCH_GETSEARCHRESULTCOUNT_API_LATEST;
			const uint32_t size = self->LobbySearch_GetSearchResultCount(self->search, &count);
			PackedStringArray ids;
			for (copy.LobbyIndex = 0; copy.LobbyIndex < size; copy.LobbyIndex++) {
				if (self->LobbySearch_CopySearchResultByIndex(self->search, &copy, &details) != Result::EOS_Success) {
					continue;
				}
				EOS_LobbyDetails_CopyInfoOptions options = {};
				options.ApiVersion = EOS_LOBBYDETAILS_COPYINFO_API_LATEST;
				EOS_LobbyDetails_Info *entry = nullptr;
				if (self->LobbyDetails_CopyInfo(details, &options, &entry) == Result::EOS_Success) {
					if (entry->AvailableSlots > 0) {
						ids.push_back(String::utf8(entry->LobbyId));
					}
					self->LobbyDetails_Info_Release(entry);
				}
				self->LobbyDetails_Release(details);
			}
			self->LobbySearch_Release(self->search);
			self->search = nullptr;
			Dictionary result;
			result["ok"] = true;
			result["lobby_ids"] = ids;
			self->complete(result);
			return;
		}
		const Result found = self->LobbySearch_CopySearchResultByIndex(self->search, &copy, &details);
		self->LobbySearch_Release(self->search);
		self->search = nullptr;
		if (found == Result::EOS_Success) {
			self->join(details);
		} else {
			self->finish(found);
		}
	});
	return done;
#endif
}

Signal EpicOnlineServices::accept_invite(const String &p_invite) {
	if (!lobby.is_empty() || p_invite.is_empty()) {
		return failed("invalid_invite", "Leave the current lobby and provide an invitation ID.");
	}
	BEGIN_REQUEST(false);
#ifdef PURR_EOS_ENABLED
	const CharString id = p_invite.utf8();
	EOS_Lobby_CopyLobbyDetailsHandleByInviteIdOptions copy = {};
	copy.ApiVersion = EOS_LOBBY_COPYLOBBYDETAILSHANDLEBYINVITEID_API_LATEST;
	copy.InviteId = id.get_data();
	EOS_HLobbyDetails details = nullptr;
	const Result result = runtime->Lobby_CopyLobbyDetailsHandleByInviteId(runtime->lobbies, &copy, &details);
	if (result == Result::EOS_Success) {
		runtime->join(details);
	} else {
		runtime->finish(result);
	}
	return done;
#endif
}

Signal EpicOnlineServices::invite_player(const String &p_user) {
	if (lobby.is_empty() || p_user.is_empty()) {
		return failed("invalid_invite", "Join a lobby and provide a Product User ID.");
	}
	BEGIN_REQUEST(false);
#ifdef PURR_EOS_ENABLED
	const CharString id = lobby.utf8();
	EOS_Lobby_SendInviteOptions options = {};
	options.ApiVersion = EOS_LOBBY_SENDINVITE_API_LATEST;
	options.LocalUserId = runtime->local;
	options.LobbyId = id.get_data();
	options.TargetUserId = runtime->ProductUserId_FromString(p_user.utf8().get_data());
	if (!options.TargetUserId || !runtime->ProductUserId_IsValid(options.TargetUserId)) {
		runtime->complete(failure("invalid_user", "Invalid Product User ID."));
		return done;
	}
	runtime->Lobby_SendInvite(runtime->lobbies, &options, runtime, [](const EOS_Lobby_SendInviteCallbackInfo *info) {
		static_cast<EOSRuntime *>(info->ClientData)->finish(info->ResultCode);
	});
	return done;
#endif
}

Signal EpicOnlineServices::leave_lobby() {
	if (lobby.is_empty()) {
		return failed("not_in_lobby", "There is no active lobby.");
	}
	BEGIN_REQUEST(false);
#ifdef PURR_EOS_ENABLED
	const CharString id = lobby.utf8();
	EOS_Lobby_LeaveLobbyOptions options = {};
	options.ApiVersion = EOS_LOBBY_LEAVELOBBY_API_LATEST;
	options.LocalUserId = runtime->local;
	options.LobbyId = id.get_data();
	runtime->Lobby_LeaveLobby(runtime->lobbies, &options, runtime, [](const EOS_Lobby_LeaveLobbyCallbackInfo *info) {
		auto *self = static_cast<EOSRuntime *>(info->ClientData);
		if (info->ResultCode == Result::EOS_Success) {
			self->clear_lobby();
		}
		self->finish(info->ResultCode);
	});
	return done;
#endif
}
#undef BEGIN_REQUEST

void EpicOnlineServices::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_available"), &EpicOnlineServices::is_available);
	ClassDB::bind_method(D_METHOD("get_product_user_id"), &EpicOnlineServices::get_product_user_id);
	ClassDB::bind_method(D_METHOD("get_lobby_id"), &EpicOnlineServices::get_lobby_id);
	ClassDB::bind_method(D_METHOD("get_lobby_owner"), &EpicOnlineServices::get_lobby_owner);
	ClassDB::bind_method(D_METHOD("get_lobby_members"), &EpicOnlineServices::get_lobby_members);
	ClassDB::bind_method(D_METHOD("authenticate", "credential", "token", "display_name", "create_user"), &EpicOnlineServices::authenticate, DEFVAL(""), DEFVAL(""), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("create_lobby", "max_players", "publicly_listed"), &EpicOnlineServices::create_lobby, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("find_lobbies"), &EpicOnlineServices::find_lobbies);
	ClassDB::bind_method(D_METHOD("join_lobby", "lobby_id"), &EpicOnlineServices::join_lobby);
	ClassDB::bind_method(D_METHOD("accept_invite", "invite_id"), &EpicOnlineServices::accept_invite);
	ClassDB::bind_method(D_METHOD("invite_player", "product_user_id"), &EpicOnlineServices::invite_player);
	ClassDB::bind_method(D_METHOD("leave_lobby"), &EpicOnlineServices::leave_lobby);
	ADD_SIGNAL(MethodInfo("invite_received", PropertyInfo(Variant::STRING, "invite_id"), PropertyInfo(Variant::STRING, "sender_id")));
	ADD_SIGNAL(MethodInfo("authentication_expiring"));
	ADD_SIGNAL(MethodInfo("lobby_changed"));
	ADD_SIGNAL(MethodInfo("signed_out"));
	BIND_ENUM_CONSTANT(STEAM_SESSION_TICKET);
	BIND_ENUM_CONSTANT(EPIC_ID_TOKEN);
	BIND_ENUM_CONSTANT(APPLE_ID_TOKEN);
	BIND_ENUM_CONSTANT(GOOGLE_ID_TOKEN);
	BIND_ENUM_CONSTANT(DEVICE_ID);
}
