//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// The plugin root: the screens in the shadow root Tir Admin's console gives them, under its address,
// with its tokens. What it makes, its undo takes away.

import { createRoot } from "react-dom/client";
import { createBrowserRouter, RouterProvider } from "react-router";
import { ApiContext, BearerEvents, browserFetch, browserTimer, copyText, EventsContext, TimerContext } from "tir-admin-ui";
import type { Plugin } from "tir-admin-ui/contract";
import styles from "tir-admin-ui/styles/all.css?inline";
import { MimirApi } from "./api.ts";
import { screens } from "./screens.tsx";

const plugin: Plugin = {
	contract: 1,
	mount(root, host) {
		const sheet = new CSSStyleSheet();
		sheet.replaceSync(styles);
		root.adoptedStyleSheets = [sheet];

		const token = () => host.accessToken();
		const reauthenticate = (acr?: string, maxAge?: number) => host.reauthenticate(acr, maxAge);
		const api = new MimirApi(browserFetch, browserTimer, host.apiBase, token);
		api.onUnauthorised = reauthenticate;
		const events = new BearerEvents(token, reauthenticate);

		const router = createBrowserRouter(screens(copyText), { basename: host.basePath });
		const react = createRoot(root);
		react.render(
			<ApiContext value={api}>
				<EventsContext value={events}>
					<TimerContext value={browserTimer}>
						<RouterProvider router={router} />
					</TimerContext>
				</EventsContext>
			</ApiContext>,
		);
		return () => {
			react.unmount();
			router.dispose();
		};
	},
};

export default plugin;
