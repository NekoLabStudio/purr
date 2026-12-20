#import <Foundation/Foundation.h>
#import <Network/Network.h>
#include <dns_sd.h>

#include "invitation.h"
#include "register_types.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/object/class_db.h"

namespace {
using namespace NearbyInvitation;

constexpr const char *SERVICE = "_purr-game._tcp";

nw_parameters_t parameters() {
	nw_parameters_t options = nw_parameters_create_secure_tcp(NW_PARAMETERS_DISABLE_PROTOCOL, NW_PARAMETERS_DEFAULT_CONFIGURATION);
	nw_parameters_set_local_only(options, true);
	return options;
}

template <typename Frame>
dispatch_data_t packet(const Frame &p_bytes) {
	return dispatch_data_create(p_bytes.data(), p_bytes.size(), dispatch_get_main_queue(), DISPATCH_DATA_DESTRUCTOR_DEFAULT);
}

template <typename Frame>
bool read_packet(dispatch_data_t p_data, Frame &r_bytes) {
	if (!p_data || dispatch_data_get_size(p_data) != r_bytes.size()) {
		return false;
	}
	const void *bytes = nullptr;
	size_t size = 0;
	dispatch_data_t contiguous = dispatch_data_create_map(p_data, &bytes, &size);
	if (!contiguous || size != r_bytes.size()) {
		return false;
	}
	memcpy(r_bytes.data(), bytes, size);
	return true;
}

bool valid_name(const String &p_name) {
	return !p_name.is_empty() && p_name == p_name.strip_edges() && p_name == p_name.strip_escapes() && p_name.utf8().length() <= (int)PLAYER_LIMIT;
}

String label(nw_browse_result_t p_result) {
	if (p_result) {
		nw_endpoint_t endpoint = nw_browse_result_copy_endpoint(p_result);
		const char *name = nw_endpoint_get_bonjour_service_name(endpoint);
		if (name) {
			return String::utf8(name);
		}
	}
	return String();
}

} // namespace

class Nearby;
static Nearby *nearby = nullptr;

// Network.framework delivers all callbacks on the main queue. Each activity
// carries a unique cookie so restarting it cannot revive a cancelled callback.
class Nearby : public Object {
	GDCLASS(Nearby, Object);

	nw_listener_t listener = nil;
	nw_browser_t browser = nil;
	nw_connection_t connection = nil;
	NSObject *session = nil;
	NSObject *attempt = nil;
	NSMutableDictionary<NSString *, nw_endpoint_t> *hosts = nil;
	String game;
	String prefix;
	int port_number = 0;
	bool awaiting_answer = false;
	bool ready = false;

	void close_connection() {
		attempt = nil;
		awaiting_answer = false;
		if (connection) {
			nw_connection_cancel(connection);
			connection = nil;
		}
	}

	void fail(const String &p_error, const String &p_message, nw_error_t p_native = nil) {
		Dictionary reply;
		reply["ok"] = false;
		reply["error"] = p_error;
		reply["message"] = p_message;
		if (p_native) {
			const int code = nw_error_get_error_code(p_native);
			const nw_error_domain_t domain = nw_error_get_error_domain(p_native);
			reply["native_code"] = code;
			reply["native_domain"] = (int)domain;
			if ((domain == nw_error_domain_dns && code == kDNSServiceErr_PolicyDenied) || (domain == nw_error_domain_posix && (code == EPERM || code == EACCES))) {
				reply["error"] = "denied";
				reply["message"] = "Allow Local Network access in system settings.";
			}
		}
		emit_signal(SNAME("failed"), reply);
	}

	void connection_error(nw_error_t p_error) {
		close_connection();
		fail("connection_failed", "The nearby invitation could not be exchanged.", p_error);
	}

	void accepted(const Reply &p_frame, const String &p_address) {
		Dictionary reply;
		reply["port"] = (int)NearbyInvitation::port(p_frame);
		reply["address"] = p_address;
		PackedByteArray ticket;
		ticket.resize(TICKET_SIZE);
		memcpy(ticket.ptrw(), p_frame.data() + 4, TICKET_SIZE);
		reply["ticket"] = ticket;
		close_connection();
		emit_signal(SNAME("invitation_accepted"), reply);
	}

	void receive_request(NSObject *p_cookie) {
		nw_connection_receive(connection, sizeof(Request), sizeof(Request), ^(dispatch_data_t content, nw_content_context_t context, bool complete, nw_error_t error) {
			if (!nearby || nearby->attempt != p_cookie) {
				return;
			}
			Request frame;
			String name;
			if (error || !read_packet(content, frame) || !accepts(frame, nearby->game.utf8().get_data()) ||
					name.append_utf8((const char *)frame.data() + 3 + GAME_MAX, frame[2]) != OK || !valid_name(name)) {
				nearby->connection_error(error);
				return;
			}
			nearby->awaiting_answer = true;
			nearby->emit_signal(SNAME("invitation_received"), name);
		});
	}

	void receive_reply(NSObject *p_cookie) {
		nw_connection_receive(connection, sizeof(Reply), sizeof(Reply), ^(dispatch_data_t content, nw_content_context_t context, bool complete, nw_error_t error) {
			if (!nearby || nearby->attempt != p_cookie) {
				return;
			}
			Reply frame;
			if (error || !read_packet(content, frame) || frame[0] != VERSION) {
				nearby->connection_error(error);
				return;
			}
			if (frame[1] == 0) {
				nearby->close_connection();
				nearby->fail("declined", "The host declined the invitation.");
				return;
			}
			nw_path_t path = nw_connection_copy_current_path(nearby->connection);
			nw_endpoint_t endpoint = path ? nw_path_copy_effective_remote_endpoint(path) : nil;
			char *address = endpoint ? nw_endpoint_copy_address_string(endpoint) : nullptr;
			const String host = address ? String::utf8(address) : String();
			free(address);
			if (!NearbyInvitation::port(frame) || host.contains("%") || !host.is_valid_ip_address()) {
				nearby->close_connection();
				nearby->fail("unavailable", "The host has no address usable by ENet on this interface.");
				return;
			}
			nearby->accepted(frame, host);
		});
	}

	void connect_to(nw_connection_t p_connection) {
		NSObject *cookie = [NSObject new];
		attempt = cookie;
		connection = p_connection;
		nw_connection_set_queue(connection, dispatch_get_main_queue());
		nw_connection_set_state_changed_handler(connection, ^(nw_connection_state_t state, nw_error_t error) {
			if (nearby && nearby->attempt == cookie && state == nw_connection_state_failed) {
				nearby->connection_error(error);
			}
		});
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 30 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
			if (nearby && nearby->attempt == cookie) {
				nearby->close_connection();
				nearby->fail("timeout", "The nearby invitation expired.");
			}
		});
		nw_connection_start(connection);
	}

	Error start(const String &p_game) {
		if (!NSThread.isMainThread) {
			return ERR_UNAVAILABLE;
		}
		if (session) {
			return ERR_BUSY;
		}
		if (!p_game.is_valid_ascii_identifier() || p_game.length() > (int)GAME_MAX) {
			return ERR_INVALID_PARAMETER;
		}
		if (!is_configured()) {
			return ERR_UNCONFIGURED;
		}
		session = [NSObject new];
		game = p_game;
		prefix = "1." + p_game + ".";
		return OK;
	}

	void started() {
		if (!ready) {
			ready = true;
			emit_signal(SNAME("started"));
		}
	}

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("is_configured"), &Nearby::is_configured);
		ClassDB::bind_method(D_METHOD("is_ready"), &Nearby::is_ready);
		ClassDB::bind_method(D_METHOD("start_browsing", "game_id"), &Nearby::start_browsing);
		ClassDB::bind_method(D_METHOD("start_advertising", "game_id", "name", "port"), &Nearby::start_advertising);
		ClassDB::bind_method(D_METHOD("get_hosts"), &Nearby::get_hosts);
		ClassDB::bind_method(D_METHOD("invite", "host", "player_name"), &Nearby::invite);
		ClassDB::bind_method(D_METHOD("respond", "accept"), &Nearby::respond);
		ClassDB::bind_method(D_METHOD("stop"), &Nearby::stop);
		ADD_SIGNAL(MethodInfo("started"));
		ADD_SIGNAL(MethodInfo("hosts_changed"));
		ADD_SIGNAL(MethodInfo("invitation_received", PropertyInfo(Variant::STRING, "player_name")));
		ADD_SIGNAL(MethodInfo("invitation_accepted", PropertyInfo(Variant::DICTIONARY, "session")));
		ADD_SIGNAL(MethodInfo("failed", PropertyInfo(Variant::DICTIONARY, "result")));
	}

public:
	bool is_ready() const { return ready; }

	bool is_configured() const {
		NSDictionary *info = NSBundle.mainBundle.infoDictionary;
		NSArray *services = info[@"NSBonjourServices"];
		NSString *reason = info[@"NSLocalNetworkUsageDescription"];
		return [services isKindOfClass:NSArray.class] && [services containsObject:@(SERVICE)] &&
				[reason isKindOfClass:NSString.class] && reason.length != 0;
	}

	Error start_browsing(const String &p_game) {
		const Error err = start(p_game);
		if (err != OK) {
			return err;
		}
		hosts = [NSMutableDictionary dictionary];
		NSObject *cookie = session;
		browser = nw_browser_create(nw_browse_descriptor_create_bonjour_service(SERVICE, "local."), parameters());
		if (!browser) {
			stop();
			return ERR_CANT_CREATE;
		}
		nw_browser_set_queue(browser, dispatch_get_main_queue());
		nw_browser_set_state_changed_handler(browser, ^(nw_browser_state_t state, nw_error_t error) {
			if (!nearby || nearby->session != cookie) {
				return;
			}
			if (state == nw_browser_state_ready) {
				nearby->started();
			} else if (state == nw_browser_state_failed || state == nw_browser_state_waiting) {
				nearby->stop();
				nearby->fail("unavailable", "Bonjour discovery is unavailable. Check the local network and retry.", error);
			}
		});
		nw_browser_set_browse_results_changed_handler(browser, ^(nw_browse_result_t old_result, nw_browse_result_t new_result, bool complete) {
			if (!nearby || nearby->session != cookie) {
				return;
			}
			const String previous = label(old_result);
			const String current = label(new_result);
			if (previous.begins_with(nearby->prefix)) {
				[nearby->hosts removeObjectForKey:@(previous.utf8().get_data())];
			}
			if (current.begins_with(nearby->prefix) && valid_name(current.trim_prefix(nearby->prefix))) {
				nearby->hosts[@(current.utf8().get_data())] = nw_browse_result_copy_endpoint(new_result);
			}
			if (complete) {
				nearby->emit_signal(SNAME("hosts_changed"));
			}
		});
		nw_browser_start(browser);
		return OK;
	}

	Error start_advertising(const String &p_game, const String &p_name, int p_port) {
		if (!valid_name(p_name) || p_port <= 0 || p_port > 65535) {
			return ERR_INVALID_PARAMETER;
		}
		const Error err = start(p_game);
		if (err != OK) {
			return err;
		}
		port_number = p_port;
		NSObject *cookie = session;
		listener = nw_listener_create(parameters());
		if (!listener) {
			stop();
			return ERR_CANT_CREATE;
		}
		nw_listener_set_queue(listener, dispatch_get_main_queue());
		nw_listener_set_state_changed_handler(listener, ^(nw_listener_state_t state, nw_error_t error) {
			if (!nearby || nearby->session != cookie) {
				return;
			}
			if (state == nw_listener_state_failed || state == nw_listener_state_waiting) {
				nearby->stop();
				nearby->fail("unavailable", "Cannot advertise the game on this network.", error);
			}
		});
		nw_listener_set_advertised_endpoint_changed_handler(listener, ^(nw_endpoint_t endpoint, bool added) {
			if (nearby && nearby->session == cookie) {
				if (added) {
					nearby->started();
				} else {
					nearby->ready = false;
				}
			}
		});
		nw_listener_set_new_connection_handler(listener, ^(nw_connection_t incoming) {
			if (!nearby || nearby->session != cookie || nearby->connection) {
				nw_connection_cancel(incoming);
				return;
			}
			nearby->connect_to(incoming);
			nearby->receive_request(nearby->attempt);
		});
		nw_listener_set_advertise_descriptor(listener, nw_advertise_descriptor_create_bonjour_service((prefix + p_name).utf8().get_data(), SERVICE, "local."));
		nw_listener_start(listener);
		return OK;
	}

	PackedStringArray get_hosts() const {
		PackedStringArray names;
		for (NSString *key in hosts) {
			names.push_back(String::utf8(key.UTF8String).trim_prefix(prefix));
		}
		names.sort();
		return names;
	}

	Error invite(const String &p_host, const String &p_player) {
		if (!browser || !ready) {
			return ERR_UNCONFIGURED;
		}
		if (connection) {
			return ERR_BUSY;
		}
		nw_endpoint_t endpoint = hosts[@((prefix + p_host).utf8().get_data())];
		if (!endpoint) {
			return ERR_DOES_NOT_EXIST;
		}
		Request frame;
		if (!valid_name(p_player) || !encode(frame, game.utf8().get_data(), p_player.utf8().get_data())) {
			return ERR_INVALID_PARAMETER;
		}
		nw_connection_t outgoing = nw_connection_create(endpoint, parameters());
		if (!outgoing) {
			return ERR_CANT_CREATE;
		}
		connect_to(outgoing);
		NSObject *cookie = attempt;
		nw_connection_send(connection, packet(frame), NW_CONNECTION_DEFAULT_MESSAGE_CONTEXT, true, ^(nw_error_t error) {
			if (!nearby || nearby->attempt != cookie) {
				return;
			}
			if (error) {
				nearby->connection_error(error);
			} else {
				nearby->receive_reply(cookie);
			}
		});
		return OK;
	}

	Error respond(bool p_accept) {
		if (!awaiting_answer || !connection) {
			return ERR_DOES_NOT_EXIST;
		}
		awaiting_answer = false;
		Reply frame = {};
		frame[0] = VERSION;
		if (p_accept) {
			frame[1] = 1;
			frame[2] = port_number >> 8;
			frame[3] = port_number & 255;
			arc4random_buf(frame.data() + 4, TICKET_SIZE);
		}
		NSObject *cookie = attempt;
		nw_connection_send(connection, packet(frame), NW_CONNECTION_DEFAULT_MESSAGE_CONTEXT, true, ^(nw_error_t error) {
			if (!nearby || nearby->attempt != cookie) {
				return;
			}
			if (error) {
				nearby->connection_error(error);
			} else if (p_accept) {
				nearby->accepted(frame, String());
			} else {
				nearby->close_connection();
			}
		});
		return OK;
	}

	void stop() {
		close_connection();
		ready = false;
		session = nil;
		hosts = nil;
		if (listener) {
			nw_listener_cancel(listener);
			listener = nil;
		}
		if (browser) {
			nw_browser_cancel(browser);
			browser = nil;
		}
	}
};

void initialize_nearby_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GLOBAL_DEF_BASIC("nearby/usage_description", "");
		GDREGISTER_ABSTRACT_CLASS(Nearby);
		nearby = memnew(Nearby);
		Engine::get_singleton()->add_singleton(Engine::Singleton("Nearby", nearby));
	}
}

void uninitialize_nearby_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		nearby->stop();
		memdelete(nearby);
		nearby = nullptr;
	}
}
