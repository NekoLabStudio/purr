# Run in an unsigned macOS editor with purr --headless --path samples/app_store -s test.gd
extends SceneTree

var results := {}

func _initialize() -> void:
	var store := Engine.get_singleton("AppStore")
	if not store or store.is_available():
		push_error("This test needs an unsigned macOS editor.")
		quit(1)
		return
	store.entitlements_updated.connect(_received.bind("entitlements"))
	store.prices_updated.connect(_received.bind("prices"))
	store.load_products(["previous"])
	store.load_products(["unlock"])
	if store.are_entitlements_ready() or store.owns("unlock"):
		quit(1)
		return
	await process_frame
	await process_frame
	if results != {"entitlements": ["unavailable"], "prices": ["unavailable"]} or store.are_entitlements_ready():
		push_error("Unexpected catalogue results %s" % [results])
		quit(1)
		return
	if not store.get_product("unlock").is_empty() or not store.get_entitlement("unlock").is_empty():
		quit(1)
		return
	var history: Dictionary = await store.get_transaction_history()
	if history.ok or history.error != "unavailable" or not history.transactions.is_empty():
		quit(1)
		return
	for request in [
		["request_review", []],
		["get_unfinished_transactions", []], ["get_subscription_offers", ["monthly"]],
		["get_subscription_status", ["monthly"]], ["get_storefront", []],
		["get_app_transaction", []], ["finish_transaction", ["invalid"]],
	]:
		var reply: Dictionary = await store.callv(request[0], request[1])
		if reply.ok or reply.error != "unavailable" or reply.message.is_empty():
			push_error("Expected unavailable for %s" % request[0])
			quit(1)
			return
	quit(0)

func _received(result: Dictionary, kind: String) -> void:
	if not results.has(kind):
		results[kind] = []
	results[kind].append(result.get("error", "") if not result.ok and result.has("message") else "")
