//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// The built plugin served by a real mimir-node, the one MIMIR_NODE names, to a browser on the
// console's origin: over TLS, across origins, with a token of the node's own settings. Without
// MIMIR_NODE there is no node to ask, and these are skipped.

import { type ChildProcess, execFileSync, spawn } from "node:child_process";
import { createHash } from "node:crypto";
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { connect, type Socket } from "node:net";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { createInterface } from "node:readline";
import { fileURLToPath } from "node:url";
import { type Browser, type BrowserContext, chromium, type Page } from "playwright";
import { afterAll, afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { BASE_PATH, CONFIG, DATA, READ, startConsole, TOKEN } from "./stand.ts";

const binary = process.env.MIMIR_NODE;
const PLUGIN = fileURLToPath(new URL("../build/plugin", import.meta.url));

type Node = { process: ChildProcess; port: number; origin: string; log: () => string };

// A node whose files are in `dir`, with `more` among its admin settings.
async function startNode(dir: string, consoleOrigin: string, more: object = {}): Promise<Node> {
	mkdirSync(dir, { recursive: true });
	const own = (name: string) => join(dir, name);
	// A browser takes no ML-DSA certificate, so this one is classical, and allowed by its setting.
	execFileSync("openssl", ["req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes", "-keyout", own("key"), "-out", own("crt"), "-subj", "/CN=localhost", "-days", "2"], { stdio: "ignore" });
	const settings = {
		log: { level: "WARN" },
		tls: { relaxations: { mimir: { admin: { classical_certificate: { refuse: false } } } } },
		admin: {
			listen: { port: 0 },
			tls: { certificate: own("crt"), key: own("key") },
			plugin: PLUGIN,
			cors_origins: [consoleOrigin],
			tokens: [{ subject: "operator", sha3_256: createHash("sha3-256").update(TOKEN).digest("hex"), scopes: [READ, DATA, CONFIG] }],
			...more,
		},
	};
	// JSON is YAML.
	writeFileSync(own("config.yaml"), JSON.stringify(settings));
	const child = spawn(binary!, ["--config", own("config.yaml"), "--listen", "127.0.0.1", "--port", "0"], { stdio: ["ignore", "pipe", "pipe"] });
	let log = "";
	child.stderr.on("data", chunk => (log += chunk));
	let listening: { port: number; admin_port: number } | undefined;
	let founded = false;
	for await (const line of createInterface({ input: child.stdout })) {
		log += `${line}\n`;
		if (line.includes('"event":"founded","committed":true')) founded = true;
		if (line.includes('"event":"listening"')) listening = JSON.parse(line);
		if (founded && listening) break;
	}
	if (!listening || !founded) throw new Error(`the node ended: ${log}`);
	child.stdout.resume();
	return { process: child, port: listening.port, origin: `https://127.0.0.1:${listening.admin_port}`, log: () => log };
}

async function stop(node: Node) {
	const ended = new Promise(resolve => node.process.once("exit", resolve));
	node.process.kill("SIGTERM");
	expect(await ended, node.log()).toBe(0);
}

const connected = (port: number) =>
	new Promise<Socket>((resolve, reject) => {
		const socket: Socket = connect(port, "127.0.0.1", () => resolve(socket)).once("error", reject);
	});

// One command, and its reply as it came: for replies short enough to come whole.
function command(socket: Socket, ...words: string[]): Promise<string> {
	const reply = new Promise<string>(resolve => socket.once("data", data => resolve(data.toString())));
	socket.write(`*${words.length}\r\n${words.map(word => `$${Buffer.byteLength(word)}\r\n${word}\r\n`).join("")}`);
	return reply;
}

describe.skipIf(!binary)("a real node", () => {
	const KEYS = 3000;
	let dir: string;
	let front: Awaited<ReturnType<typeof startConsole>>;
	let node: Node;
	// The node whose plugin the console mounts.
	let served: Node;
	let client: Socket;
	let browser: Browser;
	let context: BrowserContext;
	let page: Page;
	let faults: string[];

	beforeAll(async () => {
		dir = mkdtempSync(join(tmpdir(), "mimir-admin-"));
		front = await startConsole(() => served.origin);
		node = await startNode(dir, front.origin);
		client = await connected(node.port);
		for (let i = 0; i < KEYS; ++i) expect(await command(client, "SET", `filler:${i}`, "v")).toBe("+OK\r\n");
		expect(await command(client, "HSET", "wanted:1", "colour", "green")).toBe(":1\r\n");
		browser = await chromium.launch();
	}, 60_000);

	afterAll(async () => {
		await browser?.close();
		client?.destroy();
		front?.server.closeAllConnections();
		front?.server.close();
		if (node) await stop(node);
		if (dir) rmSync(dir, { recursive: true });
	}, 30_000);

	beforeEach(async () => {
		served = node;
		// The certificate is the test's own, made above.
		context = await browser.newContext({ ignoreHTTPSErrors: true });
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
		await page.goto(`${front.origin}${BASE_PATH}${path}`);
		await page.waitForFunction(() => window.stand !== undefined);
	};
	const table = (name: string) => page.getByRole("table", { name, exact: true });

	it("serves the plugin, and its readings follow what the node does", async () => {
		await open();
		const release = /^project\(mimir VERSION (\d+\.\d+\.\d+)/m.exec(readFileSync(new URL("../../CMakeLists.txt", import.meta.url), "utf8"))![1]!;
		await page.getByRole("region", { name: "This node", exact: true }).getByText(release, { exact: true }).waitFor();
		const clients = page.getByRole("region", { name: "Now", exact: true }).locator(".detail", { hasText: "Connected clients" }).locator("dd");
		await expect.poll(() => clients.innerText(), { timeout: 5_000 }).toBe("1");
		const another = await connected(node.port);
		await expect.poll(() => clients.innerText(), { timeout: 5_000 }).toBe("2");
		another.destroy();
		await expect.poll(() => clients.innerText(), { timeout: 5_000 }).toBe("1");
	});

	it("finds one key among many, and opens it", async () => {
		await open("/keys");
		const form = page.getByRole("form", { name: "Find keys" });
		await form.getByLabel("Pattern").fill("wanted:*");
		await form.getByRole("button", { name: "Find" }).click();
		const row = table("Keys").getByRole("row", { name: /wanted:1/ });
		await row.getByRole("button", { name: "Show" }).click();
		await page.getByRole("region", { name: "Value", exact: true }).getByText("colour: green").waitFor();
	});

	const saveTimeout = async (value: string) => {
		await open("/config");
		// By its exact name, and from the row, which is where `has` looks from.
		const cell = page.getByRole("cell", { name: "timeout", exact: true });
		await table("Settings").getByRole("row").filter({ has: cell }).getByRole("button", { name: "Change" }).click();
		const form = page.getByRole("form", { name: "Change timeout" });
		await expect.poll(() => form.getByLabel("Value").inputValue()).toBe("0");
		await form.getByLabel("Value").fill(value);
		await form.getByRole("button", { name: "Save" }).click();
	};

	it("asks the console for a stronger sign-on before a setting is changed, by default", async () => {
		await saveTimeout("600");
		await page.waitForFunction(() => window.stand.asked.length > 0);
		expect(await page.evaluate(() => window.stand.asked)).toEqual([{ acr: "urn:lugh:acr:phr urn:dannan:acr:password", maxAge: 300 }]);
		expect(await command(client, "CONFIG", "GET", "timeout")).toBe("*2\r\n$7\r\ntimeout\r\n$1\r\n0\r\n");
	});

	it("changes a setting, which a client then sees, where the operator asks for no step-up", async () => {
		const lax = await startNode(join(dir, "lax"), front.origin, { step_up: { acr: [] } });
		const its = await connected(lax.port);
		try {
			served = lax;
			await saveTimeout("600");
			await page.getByText("timeout changed.").waitFor();
			expect(await command(its, "CONFIG", "GET", "timeout")).toBe("*2\r\n$7\r\ntimeout\r\n$3\r\n600\r\n");
		} finally {
			its.destroy();
			await stop(lax);
		}
	});

	it("offers no change a token's scopes do not allow", async () => {
		await open("/acl");
		await table("Users").getByRole("row", { name: /default/ }).waitFor();
		expect(await page.getByRole("button", { name: /^(New user|Edit|Delete|Empty)$/ }).count()).toBe(0);
	});
});
