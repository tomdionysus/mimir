//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

import { defineConfig } from "vitest/config";

// The tests run in Node and drive a browser over the built plugin, so the app's Vite plugins are not
// wanted here: this file is read in place of vite.config.ts. A case outlasts the page's own five
// seconds, so a failure names what was not there.
export default defineConfig({ test: { include: ["test/**/*.test.ts"], testTimeout: 20_000 } });
