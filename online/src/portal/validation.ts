import { HttpError } from "../http";

export function check(ok: unknown, message = "Check the values and try again."): asserts ok {
	if (!ok) throw new HttpError(400, "invalid", message);
}
export function parse(text: string) {
	try {
		return JSON.parse(text);
	} catch {
		throw new HttpError(400, "invalid", "Enter valid JSON.");
	}
}
