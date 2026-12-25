//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// The screens as one route table: they ask the library's contexts for the node and do not know how
// it is reached; `copy` is the root's way to the clipboard. A change is offered only to a caller whose
// scopes allow it, and the node checks again: scopes imply nothing, so each change names its own. Each
// screen says whether what it shows is this node's or the cluster's.

import { useState, type FormEvent, type ReactNode } from "react";
import { Link, Outlet, type RouteObject } from "react-router";
import {
	AdminShell,
	type Column,
	type Copy,
	DataTable,
	dannanRoutes,
	dannanSections,
	DetailPanel,
	Messages,
	Overview,
	StatusPill,
	useAct,
	useApi,
	useConfirm,
	useCursorPages,
	useEvents,
	useLoad,
	type Versioned,
	visible,
	when,
} from "tir-admin-ui";
import type { Administrators, Caller, Client, Database, Figure, Key, KeySearch, KeyType, KeyView, MimirApi, Reading, Refusal, Setting, SlowCommand, User } from "./api.ts";

const SERVICE = "mimir";
const READ = "mimir:read";
const DATA = "mimir:data.read";
const CLIENTS = "mimir:clients.write";
const CONFIG = "mimir:config.write";
const ACL = "mimir:acl.write";
const DIAGNOSTICS = "mimir:diagnostics.write";

const SECTIONS = [
	{ to: "/", label: "Overview" },
	{ to: "/info", label: "Info", scope: READ },
	{ to: "/keys", label: "Keys", scope: DATA },
	{ to: "/clients", label: "Clients", scope: READ },
	{ to: "/slowlog", label: "Slow log", scope: READ },
	{ to: "/config", label: "Config", scope: READ },
	{ to: "/acl", label: "ACL", scope: READ },
	...dannanSections(SERVICE).map(section => ({ ...section, to: `/${section.to}` })),
];

// The caller as the node said, read once by each screen.
function useCaller(): Caller | undefined {
	const api = useApi<MimirApi>();
	return useLoad(() => api.whoami(), [api]).value;
}

const may = (caller: Caller | undefined, scope: string) => caller?.scopes.includes(scope) ?? false;
const at = (ms: number) => when(new Date(ms).toISOString());

function Layout() {
	const caller = useCaller();
	const scopes = caller?.scopes ?? [];
	return (
		<AdminShell embedded brand="Mimir" sections={visible(SECTIONS, scopes)} scopes={scopes} account={{ name: caller?.name ?? caller?.subject ?? "" }}>
			<Outlet />
		</AdminShell>
	);
}

function Header({ title, children }: { title: string; children?: ReactNode }) {
	return (
		<div className="page-header">
			<h2>{title}</h2>
			{children && <div className="actions">{children}</div>}
		</div>
	);
}

// The node's readings as they come, and nothing while there is none to show.
function Live() {
	const api = useApi<MimirApi>();
	const [reading, setReading] = useState<Reading | undefined>(undefined);
	const { connected, error } = useEvents<Reading>(api.events, setReading, { events: ["reading"] });
	return (
		<section className="panel" aria-label="Now">
			<h3>Now, on this node</h3>
			{reading ? (
				<dl className="details">
					<div className="detail">
						<dt>Commands a second</dt>
						<dd className="reading-large">{reading.operations_per_second ?? "measuring"}</dd>
					</div>
					<div className="detail">
						<dt>Connected clients</dt>
						<dd className="reading-large">{reading.connected_clients}</dd>
					</div>
					<div className="detail">
						<dt>Blocked clients</dt>
						<dd className="reading-large">{reading.blocked_clients}</dd>
					</div>
					{reading.catching_up && (
						<div className="detail">
							<dt>State</dt>
							<dd>
								<StatusPill state="catching up" tones={{ "catching up": "warn" }} />
							</dd>
						</div>
					)}
				</dl>
			) : (
				<p className="muted">Reading.</p>
			)}
			{reading && !connected && <p className="notice warn">These are the last readings: the node's stream is down.</p>}
			{error && <p className="form-error">{error}</p>}
		</section>
	);
}

function Home({ copy }: { copy: Copy }) {
	const caller = useCaller();
	return (
		<>
			<Overview service={SERVICE} copy={copy} dannan />
			{may(caller, READ) && <Live />}
		</>
	);
}

function written(figure: Figure): string {
	if (figure === null) return "none";
	if (Array.isArray(figure)) return figure.map(written).join(", ");
	if (typeof figure === "object")
		return Object.entries(figure)
			.map(([name, value]) => `${name} ${written(value)}`)
			.join(", ");
	return String(figure);
}

function InfoScreen() {
	const api = useApi<MimirApi>();
	const { value, error, reload } = useLoad(() => api.info(), [api]);
	const databases = useCursorPages((cursor, query, signal) => api.databases(cursor, query, signal), [api]);
	const columns: Column<Database>[] = [
		{ key: "db", label: "Database", sortable: true },
		{ key: "keys", label: "Keys", sortable: true },
		{ key: "expires", label: "With an expiry", sortable: true },
	];
	const again = async () => {
		await reload();
		await databases.reload();
	};
	return (
		<div className="page">
			<Header title="Info">
				<button type="button" className="btn" onClick={again}>
					Read again
				</button>
			</Header>
			<p className="muted">This node's figures, as INFO gives them.</p>
			<Messages loadError={error ?? databases.error} />
			<DataTable label="Databases" columns={columns} rows={databases.items} rowKey={each => String(each.db)} paging={databases} ordering={databases.ordering} busy={databases.busy} empty="No database holds a key." />
			{Object.entries(value ?? {}).map(([section, figures]) => (
				<div role="region" aria-label={section} key={section}>
					<DetailPanel title={section} details={Object.entries(figures).map(([name, figure]) => ({ label: name, value: written(figure), mono: true }))} />
				</div>
			))}
		</div>
	);
}

const KEY_TYPES: KeyType[] = ["string", "list", "hash", "set", "zset", "stream"];

// The keys found by a pattern, in the keyspace's own order. The node looks at so many keys for a page
// and no more, so an answer with nothing on it is not the end while there is a next.
function Keys() {
	const api = useApi<MimirApi>();
	const [typed, setTyped] = useState({ db: "0", match: "", type: "" as KeyType | "" });
	const [search, setSearch] = useState<KeySearch>({ db: 0, match: "", type: "" });
	const [open, setOpen] = useState<string | undefined>(undefined);
	const pages = useCursorPages((cursor, _query, signal) => api.findKeys(search, cursor, signal), [api, search]);
	const find = (event: FormEvent) => {
		event.preventDefault();
		setOpen(undefined);
		setSearch({ ...typed, db: Number(typed.db) });
	};
	const columns: Column<Key>[] = [
		{ key: "key", label: "Key", render: each => <span className="mono">{each.key === "" ? "(the empty key)" : each.key}</span> },
		{ key: "type", label: "Type" },
		{ key: "length", label: "Length", render: each => (each.type === "string" ? `${each.length} bytes` : each.length) },
		{ key: "expires_unix_ms", label: "Expires", render: each => (each.expires_unix_ms === null ? "never" : at(each.expires_unix_ms)) },
		{
			key: "actions",
			label: "",
			render: ({ id }) =>
				id === null ? (
					<span className="muted">too long to open here</span>
				) : (
					<button type="button" className="btn" onClick={() => setOpen(open === id ? undefined : id)}>
						{open === id ? "Hide" : "Show"}
					</button>
				),
		},
	];
	return (
		<div className="page">
			<Header title="Keys">
				<button type="button" className="btn" onClick={pages.reload}>
					Read again
				</button>
			</Header>
			<p className="muted">The keys this node holds, in no order. Looking changes nothing and counts as no use of a key.</p>
			<form className="form-grid" onSubmit={find} aria-label="Find keys">
				<label className="field">
					Pattern
					<input className="mono" value={typed.match} onChange={e => setTyped({ ...typed, match: e.target.value })} placeholder="app:*" autoComplete="off" />
				</label>
				<label className="field">
					Type
					<select value={typed.type} onChange={e => setTyped({ ...typed, type: e.target.value as KeyType | "" })}>
						<option value="">any</option>
						{KEY_TYPES.map(type => (
							<option key={type}>{type}</option>
						))}
					</select>
				</label>
				<label className="field">
					Database
					<input type="number" min={0} step={1} value={typed.db} onChange={e => setTyped({ ...typed, db: e.target.value })} required />
				</label>
				<div className="form-actions">
					<button type="submit" className="btn primary">
						Find
					</button>
				</div>
			</form>
			<Messages loadError={pages.error} />
			<DataTable
				label="Keys"
				columns={columns}
				rows={pages.items}
				rowKey={each => each.id ?? `${each.key_bytes} ${each.key}`}
				paging={pages}
				busy={pages.busy}
				expanded={each => (each.id !== null && open === each.id ? <KeyValue db={search.db} id={each.id} /> : undefined)}
				empty={pages.hasNext ? "None among the keys looked at so far: Next looks further." : pages.hasPrevious ? "No more keys." : "No such key."}
			/>
		</div>
	);
}

function KeyValue({ db, id }: { db: number; id: string }) {
	const api = useApi<MimirApi>();
	const { value: view, error } = useLoad(() => api.key(db, id), [api, db, id]);
	return (
		<section aria-label="Value">
			<Messages loadError={error} />
			{view && (
				<>
					<p className="muted">
						{view.type}, held as {view.encoding}
						{view.truncated && ". This is the first part only"}
					</p>
					<pre className="mono">{lines(view).join("\n")}</pre>
				</>
			)}
		</section>
	);
}

// A value a line to an element, as the node gave them.
function lines({ value }: KeyView): string[] {
	if (typeof value === "string") return [value];
	return value.map(each => {
		if (typeof each === "string") return each;
		if ("member" in each) return `${each.score}  ${each.member}`;
		if ("fields" in each) return `${each.id}  ${each.fields.map(({ field, value }) => `${field}: ${value}`).join(", ")}`;
		return `${each.field}: ${each.value}`;
	});
}

function Clients() {
	const api = useApi<MimirApi>();
	const caller = useCaller();
	const pages = useCursorPages((cursor, query, signal) => api.clients(cursor, query, signal), [api]);
	const { act, error, message, busy } = useAct(pages.reload);
	const { ask, dialog } = useConfirm();
	const kill = (client: Client) => ask(`Close connection ${client.id}?`, `The client at ${client.address} is cut off; it may connect again.`, "Close it", () => act(() => api.kill(client.id), `Connection ${client.id} closed.`));
	const columns: Column<Client>[] = [
		{ key: "id", label: "Id", sortable: true },
		{ key: "address", label: "Address", sortable: true },
		{ key: "name", label: "Name", sortable: true },
		{ key: "user", label: "User", sortable: true },
		{ key: "db", label: "Database", sortable: true },
		{ key: "age_s", label: "Age, s", sortable: true },
		{ key: "idle_s", label: "Idle, s", sortable: true },
		{ key: "commands", label: "Commands", sortable: true },
		{ key: "last_command", label: "Last command", sortable: true },
		{ key: "library", label: "Library", render: client => `${client.lib_name} ${client.lib_version}`.trim() },
		{
			key: "actions",
			label: "",
			render: client =>
				may(caller, CLIENTS) ? (
					<button type="button" className="btn danger" onClick={() => kill(client)} disabled={busy}>
						Close
					</button>
				) : null,
		},
	];
	return (
		<div className="page">
			<Header title="Clients">
				<button type="button" className="btn" onClick={pages.reload}>
					Read again
				</button>
			</Header>
			<p className="muted">This node's connections; another node's are on its own screen.</p>
			<Messages loadError={pages.error} error={error} message={message} />
			{dialog}
			<DataTable label="Clients" columns={columns} rows={pages.items} rowKey={client => String(client.id)} paging={pages} ordering={pages.ordering} searching={pages.searching} busy={pages.busy} empty="No connections." />
		</div>
	);
}

function SlowLog() {
	const api = useApi<MimirApi>();
	const caller = useCaller();
	const pages = useCursorPages((cursor, query, signal) => api.slowlog(cursor, query, signal), [api]);
	const { act, error, message, busy } = useAct(pages.reload);
	const { ask, dialog } = useConfirm();
	const reset = () => ask("Empty the slow log?", "This node's entries go. Other nodes keep theirs.", "Empty it", () => act(() => api.resetSlowlog(), "Slow log emptied."));
	const columns: Column<SlowCommand>[] = [
		{ key: "id", label: "Id", sortable: true },
		{ key: "at_unix_ms", label: "When", sortable: true, render: entry => at(entry.at_unix_ms) },
		{ key: "duration_us", label: "Took, us", sortable: true },
		// Without mimir:data.read the node gives the name and how many arguments there were.
		{ key: "command", label: "Command", sortable: true, render: entry => (entry.arguments ? <span className="mono">{entry.arguments.join(" ")}</span> : entry.command) },
		{ key: "argument_count", label: "Arguments", sortable: true },
		{ key: "address", label: "Address", sortable: true },
		{ key: "name", label: "Client", sortable: true },
	];
	return (
		<div className="page">
			<Header title="Slow log">
				<button type="button" className="btn" onClick={pages.reload}>
					Read again
				</button>
				{may(caller, DIAGNOSTICS) && (
					<button type="button" className="btn danger" onClick={reset} disabled={busy}>
						Empty
					</button>
				)}
			</Header>
			<p className="muted">This node's commands that took longer than commandlog-execution-slower-than, the newest first.</p>
			<Messages loadError={pages.error} error={error} message={message} />
			{dialog}
			<DataTable label="Slow log" columns={columns} rows={pages.items} rowKey={entry => String(entry.id)} paging={pages} ordering={pages.ordering} searching={pages.searching} busy={pages.busy} empty="Nothing slow." />
		</div>
	);
}

function Config() {
	const api = useApi<MimirApi>();
	const caller = useCaller();
	const pages = useCursorPages((cursor, query, signal) => api.settings(cursor, query, signal), [api]);
	const [open, setOpen] = useState<string | undefined>(undefined);
	const columns: Column<Setting>[] = [
		{ key: "name", label: "Setting", sortable: true },
		{ key: "value", label: "Value", render: setting => (setting.secret ? <span className="muted">hidden</span> : <span className="mono">{setting.value}</span>) },
		{ key: "reach", label: "Holds on", sortable: true, render: setting => (setting.reach === "cluster" ? "every node" : "this node") },
		{
			key: "actions",
			label: "",
			render: setting =>
				may(caller, CONFIG) && !setting.secret ? (
					<button type="button" className="btn" onClick={() => setOpen(open === setting.name ? undefined : setting.name)}>
						Change
					</button>
				) : null,
		},
	];
	return (
		<div className="page">
			<Header title="Config" />
			<p className="muted">The settings as this node has them. A change lasts until the node restarts; the node's file is not written.</p>
			<Messages loadError={pages.error} />
			<DataTable
				label="Settings"
				columns={columns}
				rows={pages.items}
				rowKey={setting => setting.name}
				paging={pages}
				ordering={pages.ordering}
				searching={pages.searching}
				busy={pages.busy}
				expanded={setting => (open === setting.name ? <ChangeSetting name={setting.name} after={pages.reload} /> : undefined)}
				empty="No such setting."
			/>
		</div>
	);
}

// One setting read again as its form opens, so the change is made against what the form shows.
function ChangeSetting({ name, after }: { name: string; after: () => Promise<void> }) {
	const api = useApi<MimirApi>();
	const { value: read, error: loadError, reload } = useLoad(() => api.setting(name), [api, name]);
	const [typed, setTyped] = useState<string | undefined>(undefined);
	const { act, error, message, busy } = useAct(async () => {
		await reload();
		await after();
	});
	const save = (event: FormEvent) => {
		event.preventDefault();
		if (!read) return;
		act(() => api.set(name, typed ?? read.value.value ?? "", read.etag), `${name} changed.`).then(done => done && setTyped(undefined));
	};
	return (
		<form className="form-grid" onSubmit={save} aria-label={`Change ${name}`}>
			<Messages loadError={loadError} error={error} message={message} />
			<label className="field wide">
				Value
				<input className="mono" value={typed ?? read?.value.value ?? ""} onChange={e => setTyped(e.target.value)} disabled={!read} />
			</label>
			{read && <p className="muted">{read.value.reach === "cluster" ? "This changes the setting on every node." : "This changes the setting on this node alone."}</p>}
			<div className="form-actions">
				<button type="submit" className="btn primary" disabled={busy || !read}>
					Save
				</button>
			</div>
		</form>
	);
}

const LOCKED_OUT = "No user is left who can administer the cluster by a client. This page still can: give one its commands back before you leave.";

function Acl() {
	const api = useApi<MimirApi>();
	const caller = useCaller();
	const pages = useCursorPages((cursor, query, signal) => api.users(cursor, query, signal), [api]);
	const { act, error, message, busy } = useAct(pages.reload);
	const { ask, dialog } = useConfirm();
	const [open, setOpen] = useState<string | undefined>(undefined);
	const [making, setMaking] = useState(false);
	const [locked, setLocked] = useState(false);
	const writer = may(caller, ACL);
	const told = (answer: Administrators | undefined) => setLocked(answer?.administrators === 0);

	const remove = (user: User) =>
		ask(`Delete the user ${user.name}?`, "Its connections are closed, on every node.", "Delete", () => act(async () => told(await api.removeUser(user.name, (await api.user(user.name)).etag)), `User ${user.name} deleted.`));
	const columns: Column<User>[] = [
		{ key: "name", label: "User", sortable: true },
		{ key: "enabled", label: "State", sortable: true, render: user => <StatusPill state={user.enabled ? "on" : "off"} tones={{ on: "good", off: "unknown" }} /> },
		{ key: "passwords", label: "Passwords", sortable: true, render: user => (user.nopass ? <span className="tone warn">none needed</span> : user.passwords) },
		{ key: "rules", label: "Rules", render: user => <span className="mono">{user.rules}</span> },
		{
			key: "actions",
			label: "",
			render: user =>
				writer ? (
					<span className="actions">
						<button type="button" className="btn" onClick={() => setOpen(open === user.name ? undefined : user.name)}>
							Edit
						</button>
						{user.name !== "default" && (
							<button type="button" className="btn danger" onClick={() => remove(user)} disabled={busy}>
								Delete
							</button>
						)}
					</span>
				) : null,
		},
	];
	return (
		<div className="page">
			<Header title="ACL">
				{writer && (
					<button type="button" className="btn" onClick={() => setMaking(!making)}>
						New user
					</button>
				)}
			</Header>
			<p className="muted">The cluster's users: a change holds on every node.</p>
			<Messages loadError={pages.error} error={error} message={message} />
			{dialog}
			{locked && <p className="notice warn">{LOCKED_OUT}</p>}
			{making && <UserForm told={told} after={pages.reload} />}
			<DataTable
				label="Users"
				columns={columns}
				rows={pages.items}
				rowKey={user => user.name}
				paging={pages}
				ordering={pages.ordering}
				searching={pages.searching}
				busy={pages.busy}
				expanded={user => (open === user.name ? <UserForm name={user.name} told={told} after={pages.reload} /> : undefined)}
				empty="No users."
			/>
			{may(caller, READ) && <Refusals caller={caller} />}
		</div>
	);
}

// A user made or changed, against the users as they were when the form opened.
function UserForm({ name, told, after }: { name?: string; told: (answer: Administrators | undefined) => void; after: () => Promise<void> }) {
	const api = useApi<MimirApi>();
	const fresh = { name: "", enabled: true, rules: "", password: "" };
	const read = useLoad(async (): Promise<Versioned<User | undefined>> => (name === undefined ? { value: undefined, etag: await api.usersTag() } : api.user(name)), [api, name]);
	const [typed, setTyped] = useState<Partial<typeof fresh>>({});
	const { act, error, message, busy } = useAct(async () => {
		await read.reload();
		await after();
	});
	const user = read.value?.value;
	const form = { ...fresh, ...(user ? { name: user.name, enabled: user.enabled, rules: user.rules } : {}), ...typed };
	const save = (event: FormEvent) => {
		event.preventDefault();
		if (!read.value) return;
		const { etag } = read.value;
		act(async () => told(await api.putUser(form.name, { enabled: form.enabled, rules: form.rules, ...(form.password ? { password: form.password } : {}) }, etag)), `User ${form.name} saved.`).then(
			done => done && setTyped({}),
		);
	};
	return (
		<form className="form-grid panel" onSubmit={save} aria-label={name === undefined ? "New user" : `Edit ${name}`}>
			<Messages loadError={read.error} error={error} message={message} />
			{name === undefined && (
				<label className="field">
					Name
					<input value={form.name} onChange={e => setTyped({ ...typed, name: e.target.value })} required autoComplete="off" />
				</label>
			)}
			<label className="field">
				New password
				<input type="password" value={form.password} onChange={e => setTyped({ ...typed, password: e.target.value })} autoComplete="new-password" />
			</label>
			<label className="field wide">
				Rules: keys, channels and commands
				<input className="mono" value={form.rules} onChange={e => setTyped({ ...typed, rules: e.target.value })} placeholder="~app:* &app:* +@read +@write" />
			</label>
			<label className="checkbox">
				<input type="checkbox" checked={form.enabled} onChange={e => setTyped({ ...typed, enabled: e.target.checked })} />
				May sign on
			</label>
			<p className="muted">{name === undefined ? "Without a password the user cannot sign on." : "Left empty, the passwords stay as they are; a new one replaces them all."}</p>
			<div className="form-actions">
				<button type="submit" className="btn primary" disabled={busy || !read.value}>
					Save user
				</button>
			</div>
		</form>
	);
}

function Refusals({ caller }: { caller: Caller | undefined }) {
	const api = useApi<MimirApi>();
	const pages = useCursorPages((cursor, query, signal) => api.refusals(cursor, query, signal), [api]);
	const { act, error, message, busy } = useAct(pages.reload);
	const { ask, dialog } = useConfirm();
	const reset = () => ask("Empty the log of refusals?", "This node's entries go. Other nodes keep theirs.", "Empty it", () => act(() => api.resetRefusals(), "Refusals emptied."));
	const columns: Column<Refusal>[] = [
		{ key: "updated_unix_ms", label: "Last", sortable: true, render: entry => at(entry.updated_unix_ms) },
		{ key: "reason", label: "Refused", sortable: true },
		{ key: "object", label: "What", render: entry => (entry.object === undefined ? <span className="muted">needs mimir:data.read</span> : <span className="mono">{entry.object}</span>) },
		{ key: "user", label: "User", sortable: true },
		{ key: "context", label: "From", sortable: true },
		{ key: "address", label: "Address", sortable: true },
		{ key: "count", label: "Times", sortable: true },
	];
	return (
		<section className="panel" aria-label="Refusals">
			<div className="page-header">
				<h3>Refusals on this node</h3>
				{may(caller, DIAGNOSTICS) && (
					<div className="actions">
						<button type="button" className="btn danger" onClick={reset} disabled={busy}>
							Empty
						</button>
					</div>
				)}
			</div>
			<Messages loadError={pages.error} error={error} message={message} />
			{dialog}
			<DataTable label="Refusals" columns={columns} rows={pages.items} rowKey={entry => String(entry.id)} paging={pages} ordering={pages.ordering} searching={pages.searching} busy={pages.busy} empty="Nothing refused." />
		</section>
	);
}

function NotFound() {
	return (
		<div className="page">
			<Header title="Not here" />
			<p className="muted">
				There is no such page. <Link to="/">Overview</Link>
			</p>
		</div>
	);
}

export function screens(copy: Copy): RouteObject[] {
	return [
		{
			element: <Layout />,
			children: [
				{ index: true, element: <Home copy={copy} /> },
				{ path: "info", element: <InfoScreen /> },
				{ path: "keys", element: <Keys /> },
				{ path: "clients", element: <Clients /> },
				{ path: "slowlog", element: <SlowLog /> },
				{ path: "config", element: <Config /> },
				{ path: "acl", element: <Acl /> },
				...dannanRoutes(SERVICE, { copy }),
				{ path: "*", element: <NotFound /> },
			],
		},
	];
}
