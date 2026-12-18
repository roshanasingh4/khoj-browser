// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Turns a WebUI TypeScript file into JavaScript.
// Usage: node webui_transpile.cjs <in.ts> <out.js> [path/to/typescript]
// With a TypeScript package (Chromium's //third_party/node/node_modules/
// typescript) it uses ts.transpileModule; otherwise it falls back to Node's
// built-in type stripping (Node 23.2+), which is enough for our files.
'use strict';
const fs = require('fs');
const [input, output, tsPath] = process.argv.slice(2);
const source = fs.readFileSync(input, 'utf8');
let js;
if (tsPath) {
  const ts = require(tsPath);
  const result = ts.transpileModule(source, {
    fileName: input,
    reportDiagnostics: true,
    compilerOptions: {
      target: ts.ScriptTarget.ES2022,
      module: ts.ModuleKind.ESNext,
      removeComments: false,
    },
  });
  if (result.diagnostics && result.diagnostics.length) {
    for (const d of result.diagnostics) {
      console.error(ts.flattenDiagnosticMessageText(d.messageText, '\n'));
    }
    process.exit(1);
  }
  js = result.outputText;
} else {
  js = require('module').stripTypeScriptTypes(source, {mode: 'strip'});
}
fs.writeFileSync(output, js);
