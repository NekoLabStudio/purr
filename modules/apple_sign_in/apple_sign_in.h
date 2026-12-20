#pragma once

#include "core/object/class_db.h"
#include "core/object/ref_counted.h"

class AppleSignInCall : public RefCounted {
	GDCLASS(AppleSignInCall, RefCounted);

protected:
	static void _bind_methods();

public:
	void complete(const Dictionary &p_result);
};

class AppleSignIn : public Object {
	GDCLASS(AppleSignIn, Object);

protected:
	static void _bind_methods();

public:
	enum Scope {
		SCOPE_EMAIL = 1,
		SCOPE_FULL_NAME = 2,
	};

	enum CredentialState {
		CREDENTIAL_AUTHORIZED,
		CREDENTIAL_REVOKED,
		CREDENTIAL_NOT_FOUND,
		CREDENTIAL_TRANSFERRED,
	};

	AppleSignIn();
	~AppleSignIn() override;
	bool is_available() const;
	Signal authorize(int p_scopes = 0, const String &p_nonce = String(), const String &p_state = String());
	Signal get_credential_state(const String &p_user_id);
	bool cancel();
};

VARIANT_ENUM_CAST(AppleSignIn::Scope);
VARIANT_ENUM_CAST(AppleSignIn::CredentialState);
