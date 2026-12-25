//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// Mimir's admin API as the screens ask it, over the library's client. The shapes are the routes' own
// (mimir/admin); /api/v1/openapi.json lists them.

import { ApiClient, listParams, type ListQuery, type Page } from "tir-admin-ui";

export type Caller = { subject: string; name: string | null; scopes: string[] };
export type Figure = string | number | boolean | null | Figure[] | { [name: string]: Figure };
export type Info = Record<string, Record<string, Figure>>;
export type Database = { db: number; keys: number; expires: number };
export type Client = {
	id: number;
	address: string;
	name: string;
	user: string;
	db: number;
	age_s: number;
	idle_s: number;
	commands: number;
	last_command: string;
	subscriptions: number;
	shard_subscriptions: number;
	queued: number | null;
	watched: number;
	protocol: number;
	lib_name: string;
	lib_version: string;
	strict: boolean;
};
// `arguments` only for a caller with mimir:data.read.
export type SlowCommand = { id: number; at_unix_ms: number; duration_us: number; command: string; argument_count: number; address: string; name: string; arguments?: string[] };
// A secret's value is null, and it is not changed here.
export type Setting = { name: string; value: string | null; reach: "cluster" | "node"; secret: boolean };
export type User = { name: string; enabled: boolean; nopass: boolean; passwords: number; skip_sanitize: boolean; rules: string };
export type UserChange = { enabled: boolean; rules: string; password?: string };
// `object` is missing when it is a key or a channel and the caller lacks mimir:data.read.
export type Refusal = { id: number; reason: "command" | "key" | "channel" | "auth"; context: string; user: string; count: number; address: string; created_unix_ms: number; updated_unix_ms: number; object?: string };
// The rate is null until two readings can be compared.
export type Reading = { operations_per_second: number | null; connected_clients: number; blocked_clients: number; catching_up: boolean };
// `key` is its text to show, cut when it is long; `id` names it, and is null for a key too long for a URL.
export type KeyType = "string" | "list" | "hash" | "set" | "zset" | "stream";
export type Key = { id: string | null; key: string; key_bytes: number; type: KeyType; expires_unix_ms: number | null; length: number };
export type Field = { field: string; value: string };
// The first part of a key's value, `truncated` when there is more.
export type KeyView = Key & { encoding: string; truncated: boolean; value: string | string[] | Field[] | { member: string; score: string }[] | { id: string; fields: Field[] }[] };
export type KeySearch = { db: number; match: string; type: KeyType | "" };
// Given with a change that leaves no user who can administer the cluster by a client.
export type Administrators = { administrators?: number };

// A page looks at so many keys and no more, and every command waits while it looks. So a search that finds
// nothing goes on by itself, but only for so many pages, and rests between them.
const LOOKS = 50;
const REST_MS = 20;

const part = (text: string) => encodeURIComponent(text);

function listed(path: string, cursor: string | undefined, query: ListQuery): string {
	const params = new URLSearchParams(listParams(query));
	if (cursor !== undefined) params.set("cursor", cursor);
	const text = params.toString();
	return text ? `${path}?${text}` : path;
}

export class MimirApi extends ApiClient {
	private page = async <T>(path: string, cursor: string | undefined, query: ListQuery, signal?: AbortSignal) =>
		(await this.send<Page<T>>("GET", listed(path, cursor, query), undefined, undefined, signal)).value;

	get events(): string {
		return `${this.base}/api/v1/events`;
	}

	// The caller, and what they may do here, as the node itself says.
	whoami = () => this.read<Caller>("/api/v1/whoami");
	info = () => this.read<Info>("/api/v1/info");
	databases = (cursor: string | undefined, query: ListQuery, signal?: AbortSignal) => this.page<Database>("/api/v1/keyspace", cursor, query, signal);

	// A walk in the keyspace's own order: a page may be short, or empty, and still have a next.
	keys = (search: KeySearch, cursor: string | undefined, signal?: AbortSignal) => {
		const params = new URLSearchParams({ db: String(search.db) });
		if (search.match) params.set("match", search.match);
		if (search.type) params.set("type", search.type);
		if (cursor !== undefined) params.set("cursor", cursor);
		return this.send<Page<Key>>("GET", `/api/v1/keys?${params}`, undefined, undefined, signal).then(read => read.value);
	};
	// The next page with a key on it, or the last one looked at.
	findKeys = async (search: KeySearch, cursor: string | undefined, signal?: AbortSignal) => {
		let found = await this.keys(search, cursor, signal);
		for (let looks = 1; looks < LOOKS && found.items.length === 0 && found.next !== null; ++looks) {
			await new Promise(rested => setTimeout(rested, REST_MS));
			found = await this.keys(search, found.next, signal);
		}
		return found;
	};
	key = (db: number, id: string) => this.read<KeyView>(`/api/v1/keys/${part(id)}?db=${db}`);

	clients = (cursor: string | undefined, query: ListQuery, signal?: AbortSignal) => this.page<Client>("/api/v1/clients", cursor, query, signal);
	kill = (id: number) => this.change("POST", `/api/v1/clients/${id}/kill`);

	slowlog = (cursor: string | undefined, query: ListQuery, signal?: AbortSignal) => this.page<SlowCommand>("/api/v1/slowlog", cursor, query, signal);
	resetSlowlog = () => this.change("POST", "/api/v1/slowlog/reset");

	settings = (cursor: string | undefined, query: ListQuery, signal?: AbortSignal) => this.page<Setting>("/api/v1/config", cursor, query, signal);
	setting = (name: string) => this.send<Setting>("GET", `/api/v1/config/${part(name)}`);
	set = (name: string, value: string, etag: string) => this.change<Setting>("PATCH", `/api/v1/config/${part(name)}`, { value }, etag);

	users = (cursor: string | undefined, query: ListQuery, signal?: AbortSignal) => this.page<User>("/api/v1/acl/users", cursor, query, signal);
	user = (name: string) => this.send<User>("GET", `/api/v1/acl/users/${part(name)}`);
	// Any user's tag is every user's: a new one is made against the tag of `default`, which cannot go.
	usersTag = async () => (await this.user("default")).etag;
	putUser = (name: string, user: UserChange, etag: string) => this.change<(User & Administrators) | undefined>("PUT", `/api/v1/acl/users/${part(name)}`, user, etag);
	removeUser = (name: string, etag: string) => this.change<Administrators | undefined>("DELETE", `/api/v1/acl/users/${part(name)}`, undefined, etag);

	refusals = (cursor: string | undefined, query: ListQuery, signal?: AbortSignal) => this.page<Refusal>("/api/v1/acl/log", cursor, query, signal);
	resetRefusals = () => this.change("POST", "/api/v1/acl/log/reset");
}
