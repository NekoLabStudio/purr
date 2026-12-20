extends VBoxContainer

# Use a test non-consumable or auto-renewable subscription.
@export var product_id := "unlock"

var store := Engine.get_singleton("AppStore")
var busy := false

func _ready() -> void:
	if not store:
		$Ownership.text = "App Store unavailable"
		$Price.hide()
		$Reload.hide()
		$Buy.hide()
		$Restore.hide()
		$Subscription.hide()
		return
	store.entitlements_updated.connect(_ownership)
	store.prices_updated.connect(_price)
	$Reload.pressed.connect(_refresh)
	$Buy.pressed.connect(_transact.bind(false))
	$Restore.pressed.connect(_transact.bind(true))
	$Subscription.pressed.connect(_subscription)
	$Reload.grab_focus()
	_refresh()

func _refresh() -> void:
	$Ownership.text = "Checking ownership…"
	$Price.text = "Requesting price…"
	$Status.text = ""
	store.load_products([product_id])
	_buttons()

func _buttons() -> void:
	var kind: String = store.get_product(product_id).get("type", "")
	$Buy.disabled = kind not in ["non_consumable", "auto_renewable"] or busy or not store.are_entitlements_ready() or store.owns(product_id) or not store.is_available() or store.get_price(product_id) == ""
	$Restore.disabled = busy
	$Reload.disabled = busy
	$Subscription.disabled = busy
	$Subscription.visible = store.get_product(product_id).get("type", "") == "auto_renewable"

func _ownership(result: Dictionary) -> void:
	if result.ok:
		var entitlement: Dictionary = store.get_entitlement(product_id)
		$Ownership.text = "Not owned" if entitlement.is_empty() else "Owned (%s)" % entitlement.ownership
	else:
		$Ownership.text = result.message
	_buttons()

func _price(result: Dictionary) -> void:
	if result.ok:
		var product: Dictionary = store.get_product(product_id)
		$Price.text = "%s — %s" % [product.display_name, product.display_price]
	else:
		$Price.text = result.message
	_buttons()

func _subscription() -> void:
	busy = true
	_buttons()
	var result: Dictionary = await store.get_subscription_status(product_id)
	$Status.text = "No subscription" if result.ok else result.message
	for status in result.statuses:
		if status.product_id == product_id:
			$Status.text = "%s (auto-renewal %s)" % [status.state, status.will_auto_renew]
			break
	busy = false
	_buttons()

func _transact(restore: bool) -> void:
	busy = true
	_buttons()
	var result: Dictionary
	if restore:
		result = await store.restore()
	else:
		result = await store.purchase(product_id)
	$Status.text = "Request complete" if result.ok else result.message
	busy = false
	_buttons()
