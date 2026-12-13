// JSON responses and errors. Every error is {"error": "<code>", "message": "<for developers>"}.

export class HttpError extends Error {
	constructor(
		readonly status: number,
		readonly code: string,
		message: string,
		readonly extra: Record<string, unknown> = {},
	) {
		super(message);
	}
}

export function json(body: unknown, status = 200): Response {
	return new Response(JSON.stringify(body), { status, headers: { "content-type": "application/json" } });
}

export function errorResponse(error: HttpError): Response {
	return json({ error: error.code, message: error.message, ...error.extra }, error.status);
}

// Limit the actual stream too, including requests without a Content-Length.
export async function boundedBody(request: Request, limit: number) {
	const tooLarge = new HttpError(413, "too_large", "Request body too large.");
	if (Number(request.headers.get("content-length")) > limit) throw tooLarge;
	const reader = request.body?.getReader();
	const chunks: Uint8Array<ArrayBuffer>[] = [];
	let size = 0;
	while (reader) {
		const { done, value } = await reader.read();
		if (done) break;
		size += value.byteLength;
		if (size > limit) {
			void reader.cancel().catch(() => {});
			throw tooLarge;
		}
		chunks.push(new Uint8Array(value));
	}
	return new Response(new Blob(chunks), { headers: { "content-type": request.headers.get("content-type") ?? "" } });
}

export async function readJson(request: Request): Promise<Record<string, unknown>> {
	// Allow a full 64 KiB crash report even when JSON escapes every character.
	const data = await boundedBody(request, 512 * 1024);
	try {
		const body = await data.json();
		if (body && typeof body === "object" && !Array.isArray(body)) {
			return body as Record<string, unknown>;
		}
	} catch {
		// Falls through to the error below.
	}
	throw new HttpError(400, "bad_request", "The body must be a JSON object.");
}

export function requireString(body: Record<string, unknown>, key: string, maxLength = 4096): string {
	const value = body[key];
	if (typeof value !== "string" || value.length === 0 || value.length > maxLength) {
		throw new HttpError(400, "bad_request", `"${key}" must be a string of 1 to ${maxLength} characters.`);
	}
	return value;
}

export function optionalString(body: Record<string, unknown>, key: string, maxLength: number): string {
	const value = body[key];
	if (value === undefined || value === null) {
		return "";
	}
	if (typeof value !== "string" || value.length > maxLength) {
		throw new HttpError(400, "bad_request", `"${key}" must be a string of at most ${maxLength} characters.`);
	}
	return value;
}
