//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// The built plugin in a real browser, mounted by a console on another origin as Tir Admin's
// plugins.md has it, against the stand-in node: what each screen asks the admin API, and what it
// offers a caller by their scopes.

import { readFileSync } from "node:fs";
import { type Browser, type BrowserContext, chromium, type Page } from "playwright";
import { afterAll, afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { ACL, BASE_PATH, CLIENTS, CONFIG, DATA, DIAGNOSTICS, READ, startStand, TOKEN } from "./stand.ts";

type Stand = { manifest: { contract: number; version: string; entry: string }; contract: number; root: ShadowRoot; asked: { acr?: string; maxAge?: number }[]; undo: () => void };
declare global {
	interface Window {
		stand: Stand;
	}
}

let stand: Awaited<ReturnType<typeof startStand>>;
let browser: Browser;
let context: BrowserContext;
let page: Page;
let faults: string[];

beforeAll(async () => {
	stand = await startStand();
	browser = await chromium.launch();
}, 60_000);

afterAll(async () => {
	await browser?.close();
	await stand?.stop();
});

beforeEach(async () => {
	stand.reset();
	context = await browser.newContext();
	page = await context.newPage();
	page.setDefaultTimeout(5_000);
	faults = [];
	page.on("pageerror", error => faults.push(String(error)));
});

afterEach(async () => {
	await context.close();
	expect(faults).toEqual([]);
});

const open = async (path = "") => {
	await page.goto(`${stand.console}${BASE_PATH}${path}`);
	await page.waitForFunction(() => window.stand !== undefined);
};
const table = (name: string) => page.getByRole("table", { name, exact: true });
const writes = () => stand.service.seen.filter(each => each.method !== "GET");
const changes = () => writes().map(each => `${each.method} ${each.path}`);
const keyPages = () => stand.service.seen.map(each => each.path).filter(each => each.startsWith("/api/v1/keys?"));
const confirm = (action: string) => page.getByRole("dialog").getByRole("button", { name: action }).click();

describe("the plugin", () => {
	it("is named by its manifest, with this release and a file name of its content", async () => {
		await open();
		const { manifest, contract } = await page.evaluate(() => ({ manifest: window.stand.manifest, contract: window.stand.contract }));
		const release = /^project\(mimir VERSION (\d+\.\d+\.\d+)/m.exec(readFileSync(new URL("../../CMakeLists.txt", import.meta.url), "utf8"))?.[1];
		expect(contract).toBe(1);
		expect(manifest).toEqual({ contract: 1, version: release, entry: expect.stringMatching(/^\/admin\/plugin-[\w-]{8,}\.js$/) });
	});

	it("draws the overview and the node's readings, asking with the console's token alone", async () => {
		await open();
		await page.getByRole("region", { name: "This node", exact: true }).getByText("0.3.0", { exact: true }).waitFor();
		await page.getByRole("region", { name: "Now", exact: true }).getByText("1234", { exact: true }).waitFor();
		expect(new Set(stand.service.seen.map(each => each.authorization))).toEqual(new Set([`Bearer ${TOKEN}`]));
	});

	it("shows no section, and opens no stream, for a caller without the scope", async () => {
		stand.service.scopes = [];
		await open();
		await page.getByRole("region", { name: "This node", exact: true }).getByText("0.3.0", { exact: true }).waitFor();
		expect(await page.getByRole("link", { name: "Clients", exact: true }).count()).toBe(0);
		expect(stand.service.seen.some(each => each.path === "/api/v1/events")).toBe(false);
	});

	it("keeps every address under the console's base path", async () => {
		await open();
		await page.getByRole("link", { name: "Config", exact: true }).click();
		await table("Settings").getByRole("row", { name: /timeout/ }).waitFor();
		expect(new URL(page.url()).pathname).toBe(`${BASE_PATH}/config`);
	});

	it("asks the node for a list in the order a column is sorted by", async () => {
		await open("/clients");
		await table("Clients").getByRole("row", { name: /192\.0\.2\.11/ }).waitFor();
		await table("Clients").getByRole("button", { name: "Idle, s", exact: true }).click();
		await expect.poll(() => stand.service.seen.some(each => each.path === "/api/v1/clients?sort=idle_s")).toBe(true);
	});

	it("offers a reader no change", async () => {
		for (const [path, name, row] of [["/clients", "Clients", /192\.0\.2\.11/], ["/slowlog", "Slow log", /set/], ["/config", "Settings", /timeout/], ["/acl", "Users", /app/]] as const) {
			await open(path);
			await table(name).getByRole("row", { name: row }).first().waitFor();
			expect(await page.getByRole("button", { name: /^(Close|Empty|Change|New user|Edit|Delete)$/ }).count()).toBe(0);
		}
	});

	it("leaves nothing drawn once taken away", async () => {
		await open();
		await page.getByRole("link", { name: "Overview", exact: true }).waitFor();
		await page.evaluate(() => window.stand.undo());
		expect(await page.evaluate(() => window.stand.root.childElementCount)).toBe(0);
	});

	it("says so where there is no such page", async () => {
		await open("/nothing/here");
		await page.getByRole("heading", { name: "Not here" }).waitFor();
	});
});

describe("a step-up", () => {
	it("is asked of the console at the level and age the node names, and nothing is changed", async () => {
		stand.service.scopes = [READ, CLIENTS];
		stand.service.stepUp = 'Bearer error="insufficient_user_authentication", acr_values="urn:lugh:acr:phr", max_age="300"';
		await open("/clients");
		await table("Clients").getByRole("row", { name: /192\.0\.2\.11/ }).getByRole("button", { name: "Close" }).click();
		await confirm("Close it");
		await page.waitForFunction(() => window.stand.asked.length > 0);
		expect(await page.evaluate(() => window.stand.asked)).toEqual([{ acr: "urn:lugh:acr:phr", maxAge: 300 }]);
		expect(stand.service.clients).toEqual([11, 12]);
	});
});

describe("the readings", () => {
	it("shows each section of INFO, a figure within a figure included, and the databases", async () => {
		await open("/info");
		await page.getByRole("region", { name: "commandstats" }).getByText("calls 5, usec 40, usec_per_call 8").waitFor();
		await page.getByRole("region", { name: "clients" }).getByText("X25519MLKEM768 2").waitFor();
		await table("Databases").getByRole("row", { name: /42/ }).waitFor();
	});

	it("shows a slow command by name alone, and whole to a caller who may read data", async () => {
		await open("/slowlog");
		await table("Slow log").getByRole("cell", { name: "set", exact: true }).waitFor();
		stand.service.scopes = [READ, DATA];
		await open("/slowlog");
		await table("Slow log").getByText("set app:secret-key v", { exact: true }).waitFor();
	});

	it("says which scope shows a refused key, and shows it to a caller who has it", async () => {
		await open("/acl");
		await table("Refusals").getByText("needs mimir:data.read").waitFor();
		stand.service.scopes = [READ, DATA];
		await open("/acl");
		await table("Refusals").getByText("other:key", { exact: true }).waitFor();
	});
});

describe("the keys", () => {
	it("are offered only to a caller who may read data", async () => {
		await open();
		await page.getByRole("link", { name: "Clients", exact: true }).waitFor();
		expect(await page.getByRole("link", { name: "Keys", exact: true }).count()).toBe(0);
		stand.service.scopes = [DATA];
		await open();
		await page.getByRole("link", { name: "Keys", exact: true }).click();
		await table("Keys").waitFor();
	});

	it("are looked for past empty pages without a click", async () => {
		stand.service.scopes = [READ, DATA];
		stand.service.emptyPages = 3;
		await open("/keys");
		await table("Keys").getByRole("row", { name: /app:1/ }).waitFor();
		expect(keyPages()).toEqual(["/api/v1/keys?db=0", "/api/v1/keys?db=0&cursor=1", "/api/v1/keys?db=0&cursor=2", "/api/v1/keys?db=0&cursor=3"]);
	});

	it("are looked for in 50 pages at a time, and an empty answer is not the end while there is a next", async () => {
		stand.service.scopes = [READ, DATA];
		stand.service.emptyPages = 60;
		await open("/keys");
		await table("Keys").getByText("None among the keys looked at so far: Next looks further.").waitFor();
		expect(keyPages().length).toBe(50);
		await page.getByRole("button", { name: "Next", exact: true }).click();
		await table("Keys").getByRole("row", { name: /app:1/ }).waitFor();
		expect(keyPages().length).toBe(61);
		expect(keyPages()).toContain("/api/v1/keys?db=0&cursor=50");
	});

	it("are found by pattern, type and database, and one is opened by its id", async () => {
		stand.service.scopes = [READ, DATA];
		await open("/keys");
		const form = page.getByRole("form", { name: "Find keys" });
		await form.getByLabel("Pattern").fill("app:*");
		await form.getByLabel("Type").selectOption("hash");
		await form.getByLabel("Database").fill("3");
		await form.getByRole("button", { name: "Find" }).click();
		await table("Keys").getByRole("row", { name: /app:1/ }).getByRole("button", { name: "Show" }).click();
		const value = page.getByRole("region", { name: "Value", exact: true });
		await value.getByText("colour: green").waitFor();
		await value.getByText(/first part only/).waitFor();
		const asked = stand.service.seen.map(each => each.path);
		expect(asked).toContain("/api/v1/keys?db=3&match=app%3A*&type=hash");
		expect(asked).toContain("/api/v1/keys/YXBwOjE?db=3");
		// A key too long for a URL is listed, and not offered.
		expect(await table("Keys").getByRole("row", { name: /kkkk/ }).getByRole("button").count()).toBe(0);
	});
});

describe("this node", () => {
	it("closes a connection only once confirmed", async () => {
		stand.service.scopes = [READ, CLIENTS];
		await open("/clients");
		const row = table("Clients").getByRole("row", { name: /192\.0\.2\.11/ });
		await row.getByRole("button", { name: "Close" }).click();
		await confirm("Cancel");
		expect(writes()).toEqual([]);
		await row.getByRole("button", { name: "Close" }).click();
		await confirm("Close it");
		await page.getByText("Connection 11 closed.").waitFor();
		await row.waitFor({ state: "detached" });
		expect(changes()).toEqual(["POST /api/v1/clients/11/kill"]);
	});

	it("empties its two logs", async () => {
		stand.service.scopes = [READ, DIAGNOSTICS];
		await open("/slowlog");
		await page.getByRole("button", { name: "Empty", exact: true }).click();
		await confirm("Empty it");
		await page.getByText("Nothing slow.").waitFor();
		await open("/acl");
		await page.getByRole("button", { name: "Empty", exact: true }).click();
		await confirm("Empty it");
		await page.getByText("Nothing refused.").waitFor();
		expect(changes()).toEqual(["POST /api/v1/slowlog/reset", "POST /api/v1/acl/log/reset"]);
	});
});

describe("the settings", () => {
	beforeEach(() => {
		stand.service.scopes = [READ, CONFIG];
	});

	it("changes one against its value as read, and says how far the change reaches", async () => {
		await open("/config");
		await table("Settings").getByRole("row", { name: /maxmemory-policy/ }).getByRole("button", { name: "Change" }).click();
		const form = page.getByRole("form", { name: "Change maxmemory-policy" });
		await form.getByText("This changes the setting on every node.").waitFor();
		await form.getByLabel("Value").fill("allkeys-lru");
		await form.getByRole("button", { name: "Save" }).click();
		await page.getByText("maxmemory-policy changed.").waitFor();
		expect(writes()).toEqual([expect.objectContaining({ method: "PATCH", path: "/api/v1/config/maxmemory-policy", ifMatch: `"${Buffer.from("noeviction").toString("hex")}"` })]);
		expect(stand.service.bodies).toEqual([{ value: "allkeys-lru" }]);
	});

	it("shows no secret's value and offers no change of one", async () => {
		await open("/config");
		const row = table("Settings").getByRole("row", { name: /requirepass/ });
		await row.getByText("hidden").waitFor();
		expect(await row.getByRole("button").count()).toBe(0);
	});

	it("says so when the setting has changed since it was read", async () => {
		await open("/config");
		await table("Settings").getByRole("row", { name: /timeout/ }).getByRole("button", { name: "Change" }).click();
		const form = page.getByRole("form", { name: "Change timeout" });
		await expect.poll(() => form.getByLabel("Value").inputValue()).toBe("0");
		stand.service.settings["timeout"]!.value = "30";
		await form.getByLabel("Value").fill("60");
		await form.getByRole("button", { name: "Save" }).click();
		await form.getByText("it has changed since it was read").waitFor();
		expect(stand.service.settings["timeout"]!.value).toBe("30");
	});
});

describe("the users", () => {
	beforeEach(() => {
		stand.service.scopes = [READ, ACL];
	});

	it("makes one against the users as read, and keeps its password nowhere", async () => {
		await open("/acl");
		await page.getByRole("button", { name: "New user" }).click();
		const form = page.getByRole("form", { name: "New user" });
		await form.getByLabel("Name").fill("reports");
		await form.getByLabel("New password").fill("a-long-one");
		await form.getByLabel(/^Rules/).fill("~reports:* +@read");
		await form.getByRole("button", { name: "Save user" }).click();
		await table("Users").getByRole("row", { name: /reports/ }).waitFor();
		expect(writes()).toEqual([expect.objectContaining({ method: "PUT", path: "/api/v1/acl/users/reports", ifMatch: '"7"' })]);
		expect(stand.service.bodies).toEqual([{ enabled: true, rules: "~reports:* +@read", password: "a-long-one" }]);
		await expect.poll(() => form.getByLabel("New password").inputValue()).toBe("");
	});

	it("sends no password when none is typed", async () => {
		await open("/acl");
		await table("Users").getByRole("row", { name: /app/ }).getByRole("button", { name: "Edit" }).click();
		const form = page.getByRole("form", { name: "Edit app" });
		await form.getByLabel("May sign on").uncheck();
		await form.getByRole("button", { name: "Save user" }).click();
		await page.getByText("User app saved.").waitFor();
		expect(stand.service.bodies).toEqual([{ enabled: false, rules: "~app:* resetchannels -@all +@read" }]);
	});

	it("warns when a change leaves no user who can administer the cluster", async () => {
		await open("/acl");
		await table("Users").getByRole("row", { name: /default/ }).getByRole("button", { name: "Edit" }).click();
		const form = page.getByRole("form", { name: "Edit default" });
		await form.getByLabel("May sign on").uncheck();
		await form.getByRole("button", { name: "Save user" }).click();
		await page.getByText(/No user is left who can administer the cluster/).waitFor();
	});

	it("deletes one only once confirmed, and never offers to delete default", async () => {
		await open("/acl");
		const app = table("Users").getByRole("row", { name: /app/ });
		await app.getByRole("button", { name: "Delete" }).click();
		await confirm("Delete");
		await page.getByText("User app deleted.").waitFor();
		expect(writes()).toEqual([expect.objectContaining({ method: "DELETE", path: "/api/v1/acl/users/app", ifMatch: '"7"' })]);
		expect(await table("Users").getByRole("row", { name: /default/ }).getByRole("button", { name: "Delete" }).count()).toBe(0);
	});
});
