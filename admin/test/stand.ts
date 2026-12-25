//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// Two origins on this machine: a node's, which serves the built plugin, its manifest and a stand-in
// for the admin API kept in memory, shaped as the routes of mimir/admin answer; and a console's,
// whose page loads the plugin by its manifest and mounts it in a shadow root as Tir Admin's console
// does. The node's own answers are tested in the C++ suite; this is what the screens ask.

import { existsSync, readFileSync } from "node:fs";
import { createServer, type IncomingMessage, type Server, type ServerResponse } from "node:http";
import type { AddressInfo } from "node:net";
import { extname } from "node:path";
import { fileURLToPath } from "node:url";

const built = (path: string) => fileURLToPath(new URL(`../build/${path}`, import.meta.url));
const TYPES: Record<string, string> = { ".js": "text/javascript", ".json": "application/json" };

export const TOKEN = "the-console-token";
export const BASE_PATH = "/c/local/mimir";
export const READ = "mimir:read";
export const CLIENTS = "mimir:clients.write";
export const CONFIG = "mimir:config.write";
export const ACL = "mimir:acl.write";
export const DIAGNOSTICS = "mimir:diagnostics.write";
export const DATA = "mimir:data.read";

const MEMBER = { failure_domain: "site-a", capabilities: ["inbound"], incarnation: "a1", path_class: "public", vote: "voting", reachable: true, state: "present", absent_for_ms: null };
const DANNAN: Record<string, unknown> = {
	"/api/v1/cluster": { id: "mimir", items: [{ id: "node-1", address: "192.0.2.1:7500", state: "up", version: "0.3.0" }], next: null },
	"/api/v1/node": { id: "node-1", version: "0.3.0", uptime_s: 3600, checks: [{ name: "acceptors", ok: true, detail: null }] },
	"/api/v1/dannan/members": { items: [{ ...MEMBER, id: "node-1" }], next: null },
};

type User = { name: string; enabled: boolean; nopass: boolean; passwords: number; skip_sanitize: boolean; rules: string };

// What the node holds and how it treats the next requests; a test sets and reads it.
export type Service = {
	scopes: string[];
	// The WWW-Authenticate of a 401 to every change, or to every request, when set.
	stepUp: string | undefined;
	refusal: string | undefined;
	// Each request to the API, as method, path with its query, and If-Match.
	seen: { method: string; path: string; ifMatch?: string; authorization?: string }[];
	// The bodies of the writes, in order.
	bodies: unknown[];
	serial: number;
	settings: Record<string, { value: string; reach: "cluster" | "node"; secret: boolean }>;
	users: User[];
	clients: number[];
	// How many pages of keys have nothing on them before the one that has, for any pattern but "app:*".
	emptyPages: number;
	slow: boolean;
	refused: boolean;
};

export function fresh(): Omit<Service, "seen" | "bodies"> {
	return {
		scopes: [READ],
		stepUp: undefined,
		refusal: undefined,
		serial: 7,
		settings: {
			"maxmemory-policy": { value: "noeviction", reach: "cluster", secret: false },
			requirepass: { value: "", reach: "node", secret: true },
			timeout: { value: "0", reach: "node", secret: false },
		},
		users: [
			{ name: "default", enabled: true, nopass: true, passwords: 0, skip_sanitize: false, rules: "~* &* +@all" },
			{ name: "app", enabled: true, nopass: false, passwords: 1, skip_sanitize: false, rules: "~app:* resetchannels -@all +@read" },
		],
		clients: [11, 12],
		emptyPages: 1,
		slow: true,
		refused: true,
	};
}

const INFO = {
	server: { valkey_version: "8.1.1", uptime_in_seconds: 3600 },
	clients: { connected_clients: 2, mimir_tls_groups: { X25519MLKEM768: 2 } },
	commandstats: { cmdstat_get: { calls: 5, usec: 40, usec_per_call: 8 } },
};

export const READING = { operations_per_second: 1234, connected_clients: 2, blocked_clients: 0, catching_up: false };

const KEY = { id: "YXBwOjE", key: "app:1", key_bytes: 5, type: "hash", expires_unix_ms: null, length: 300 };

const consolePage = (service: string) => `<!doctype html><html lang="en"><head><title>Console</title><link rel="icon" href="data:,"></head><body><div id="place"></div>
<script type="module">
	const service = ${JSON.stringify(service)};
	const manifest = await (await fetch(service + "/.well-known/tir-admin.json")).json();
	const { default: plugin } = await import(service + manifest.entry);
	const root = document.getElementById("place").attachShadow({ mode: "open" });
	const asked = [];
	const undo = plugin.mount(root, {
		basePath: ${JSON.stringify(BASE_PATH)},
		apiBase: service,
		cluster: { id: "local", title: "Local" },
		account: { name: "Ada" },
		accessToken: async () => ${JSON.stringify(TOKEN)},
		reauthenticate: (acr, maxAge) => asked.push({ acr, maxAge }),
		log: { info() {}, error() {} },
	});
	window.stand = { manifest, contract: plugin.contract, root, asked, undo };
</script></body></html>`;

async function listen(handler: (request: IncomingMessage, response: ServerResponse) => void): Promise<{ origin: string; server: Server }> {
	const server = createServer(handler);
	await new Promise<void>((resolve, reject) => server.once("error", reject).listen(0, "127.0.0.1", resolve));
	return { origin: `http://127.0.0.1:${(server.address() as AddressInfo).port}`, server };
}

// A console whose page mounts the plugin of the node at `service`, asked for with each page.
export const startConsole = (service: () => string) =>
	listen((_, response) => void response.writeHead(200, { "Content-Type": "text/html; charset=utf-8" }).end(consolePage(service())));

function json(response: ServerResponse, status: number, body: unknown, etag?: string) {
	response.writeHead(status, { "Content-Type": "application/json", "Cache-Control": "no-store", ...(etag ? { ETag: etag } : {}) }).end(JSON.stringify(body));
}

function file(response: ServerResponse, path: string) {
	if (!existsSync(path)) return void response.writeHead(404).end();
	response.writeHead(200, { "Content-Type": TYPES[extname(path)] ?? "application/octet-stream" }).end(readFileSync(path));
}

async function bodyOf(request: IncomingMessage): Promise<unknown> {
	let text = "";
	for await (const chunk of request) text += chunk;
	return text ? JSON.parse(text) : undefined;
}

const page = <T>(items: T[]) => ({ items, next: null });
const nothing = (response: ServerResponse) => void response.writeHead(204).end();

export async function startStand() {
	const service: Service = { ...fresh(), seen: [], bodies: [] };
	const usersTag = () => `"${service.serial}"`;
	const setting = (name: string) => ({ name, reach: service.settings[name]!.reach, secret: service.settings[name]!.secret, value: service.settings[name]!.secret ? null : service.settings[name]!.value });
	const settingTag = (name: string) => `"${Buffer.from(service.settings[name]!.value).toString("hex")}"`;
	const administrators = () => (service.users.some(user => user.enabled && user.rules.includes("+@all")) ? {} : { administrators: 0 });
	const changed = (response: ServerResponse) => json(response, 412, { error: { code: "changed", message: "it has changed since it was read" } });
	const client = (id: number) => ({
		id,
		address: `192.0.2.${id}:5000`,
		name: "",
		user: "app",
		db: 0,
		age_s: 60,
		idle_s: 1,
		commands: 9,
		last_command: "get",
		subscriptions: 0,
		shard_subscriptions: 0,
		queued: null,
		watched: 0,
		protocol: 3,
		lib_name: "redis-py",
		lib_version: "5.0.0",
		strict: false,
	});

	const node = await listen(async (request, response) => {
		const url = new URL(request.url ?? "/", "http://127.0.0.1");
		const path = url.pathname;
		response.setHeader("Access-Control-Allow-Origin", request.headers.origin === front.origin ? front.origin : "null");
		response.setHeader("Vary", "Origin");
		response.setHeader("Access-Control-Expose-Headers", "ETag, WWW-Authenticate");
		if (request.method === "OPTIONS") {
			return void response.writeHead(204, { "Access-Control-Allow-Headers": "Authorization, Content-Type, If-Match", "Access-Control-Allow-Methods": "GET, POST, PUT, PATCH, DELETE" }).end();
		}
		if (path === "/.well-known/tir-admin.json") return file(response, built("plugin/tir-admin.json"));
		if (path.startsWith("/admin/plugin-")) return file(response, built(`plugin/${path.slice("/admin/".length)}`));

		const method = request.method ?? "GET";
		const ifMatch = request.headers["if-match"] as string | undefined;
		service.seen.push({ method, path: path + url.search, ifMatch, authorization: request.headers.authorization });
		const refusal = service.refusal ?? (method === "GET" ? undefined : service.stepUp);
		if (refusal !== undefined || request.headers.authorization !== `Bearer ${TOKEN}`) {
			response.setHeader("WWW-Authenticate", refusal ?? 'Bearer realm="mimir"');
			return json(response, 401, { error: { code: refusal?.includes("insufficient") ? "step_up_required" : "unauthorized", message: "Sign on again" } });
		}
		const body = method === "GET" ? undefined : await bodyOf(request);
		if (body !== undefined) service.bodies.push(body);
		const route = `${method} ${path}`;
		const data = service.scopes.includes(DATA);

		if (route === "GET /api/v1/whoami") return json(response, 200, { subject: "person-1", name: "Ada", scopes: service.scopes });
		if (method === "GET" && path in DANNAN) return json(response, 200, DANNAN[path]);
		if (route === "GET /api/v1/info") return json(response, 200, INFO);
		if (route === "GET /api/v1/keyspace") return json(response, 200, page([{ db: 0, keys: 42, expires: 3 }]));
		if (route === "GET /api/v1/events") {
			response.writeHead(200, { "Content-Type": "text/event-stream" });
			return void response.write(`event: reading\ndata: ${JSON.stringify(READING)}\n\n`);
		}

		if (path.startsWith("/api/v1/keys") && !data) return json(response, 403, { error: { code: "forbidden", message: "needs mimir:data.read" } });
		if (route === "GET /api/v1/keys") {
			const looked = Number(url.searchParams.get("cursor") ?? 0);
			if (url.searchParams.get("match") !== "app:*" && looked < service.emptyPages) return json(response, 200, { items: [], next: String(looked + 1) });
			return json(response, 200, page([KEY, { ...KEY, id: null, key: "k".repeat(100), key_bytes: 40000 }]));
		}
		if (route === `GET /api/v1/keys/${KEY.id}`) return json(response, 200, { ...KEY, encoding: "listpack", truncated: true, value: [{ field: "colour", value: "green" }] });

		if (route === "GET /api/v1/clients") return json(response, 200, page(service.clients.map(client)));
		const kill = /^\/api\/v1\/clients\/(\d+)\/kill$/.exec(path);
		if (method === "POST" && kill) {
			service.clients = service.clients.filter(id => id !== Number(kill[1]));
			return nothing(response);
		}

		if (route === "GET /api/v1/slowlog") {
			const entry = { id: 3, at_unix_ms: 1797148800000, duration_us: 20500, command: "set", argument_count: 3, address: "192.0.2.11:5000", name: "" };
			return json(response, 200, page(service.slow ? [data ? { ...entry, arguments: ["set", "app:secret-key", "v"] } : entry] : []));
		}
		if (route === "POST /api/v1/slowlog/reset") {
			service.slow = false;
			return nothing(response);
		}

		if (route === "GET /api/v1/config") return json(response, 200, page(Object.keys(service.settings).map(setting)));
		const named = path.startsWith("/api/v1/config/") ? decodeURIComponent(path.slice("/api/v1/config/".length)) : "";
		if (named in service.settings) {
			if (method === "PATCH") {
				if (ifMatch !== settingTag(named)) return changed(response);
				service.settings[named]!.value = (body as { value: string }).value;
			}
			return json(response, 200, setting(named), settingTag(named));
		}

		if (route === "GET /api/v1/acl/users") return json(response, 200, page(service.users));
		if (path.startsWith("/api/v1/acl/users/")) {
			const name = decodeURIComponent(path.slice("/api/v1/acl/users/".length));
			const user = service.users.find(each => each.name === name);
			if (method !== "PUT" && !user) return json(response, 404, { error: { code: "not_found", message: "there is no user of that name" } });
			if (method === "GET") return json(response, 200, user, usersTag());
			if (ifMatch !== usersTag()) return changed(response);
			service.serial += 1;
			service.users = service.users.filter(each => each !== user);
			if (method === "DELETE") return administrators().administrators === 0 ? json(response, 200, administrators()) : nothing(response);
			const asked = body as { enabled: boolean; rules: string; password?: string };
			const made = { name, enabled: asked.enabled, nopass: asked.password ? false : (user?.nopass ?? false), passwords: asked.password ? 1 : (user?.passwords ?? 0), skip_sanitize: false, rules: asked.rules };
			service.users.push(made);
			return json(response, user ? 200 : 201, { ...made, ...administrators() }, usersTag());
		}

		if (route === "GET /api/v1/acl/log") {
			const entry = { id: 1, reason: "key", context: "toplevel", user: "app", count: 4, address: "192.0.2.11:5000", created_unix_ms: 1797148800000, updated_unix_ms: 1797148860000 };
			return json(response, 200, page(service.refused ? [data ? { ...entry, object: "other:key" } : entry] : []));
		}
		if (route === "POST /api/v1/acl/log/reset") {
			service.refused = false;
			return nothing(response);
		}
		json(response, 404, { error: { code: "not_found", message: `no ${route}` } });
	});
	const front: Awaited<ReturnType<typeof listen>> = await startConsole(() => node.origin);

	return {
		node: node.origin,
		console: front.origin,
		service,
		reset() {
			Object.assign(service, fresh(), { seen: [], bodies: [] });
		},
		async stop() {
			for (const { server } of [front, node]) {
				server.closeAllConnections();
				await new Promise(resolve => server.close(resolve));
			}
		},
	};
}
