// Copyright (c) 2026 The Khoj Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// Minimal DevTools protocol client shared by the smoke tests
// (smoke_test.mjs on computers, android_smoke_test.mjs on Android). No
// dependencies: needs Node 22+ (built-in WebSocket).

const ANSWER_SECONDS = 90;

export const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// One page (tab), driven over its webSocketDebuggerUrl.
export class Page {
  constructor(ws) {
    this.ws = ws;
    this.nextId = 1;
    this.pending = new Map();
    ws.addEventListener('message', (event) => {
      const msg = JSON.parse(event.data);
      const waiter = this.pending.get(msg.id);
      if (waiter) {
        this.pending.delete(msg.id);
        msg.error ? waiter.reject(new Error(msg.error.message)) : waiter.resolve(msg.result);
      }
    });
  }
  static async open(url) {
    const ws = new WebSocket(url);
    await new Promise((resolve, reject) => {
      ws.addEventListener('open', resolve, {once: true});
      ws.addEventListener('error', reject, {once: true});
    });
    return new Page(ws);
  }
  send(method, params = {}) {
    const id = this.nextId++;
    this.ws.send(JSON.stringify({id, method, params}));
    // A page whose process crashed or hangs never answers.
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new Error(`no answer to ${method} in ${ANSWER_SECONDS} s`));
      }, ANSWER_SECONDS * 1000);
      const done = (settle) => (value) => { clearTimeout(timer); settle(value); };
      this.pending.set(id, {resolve: done(resolve), reject: done(reject)});
    });
  }
  async eval(expression) {
    const result = await this.send('Runtime.evaluate',
                                   {expression, returnByValue: true, awaitPromise: true});
    return result.result.value;
  }
  // Navigates and waits until the document has loaded (also error pages).
  // `tries` polls of 250 ms; slow devices (an emulator) need more.
  async go(url, tries = 60) {
    await this.send('Page.navigate', {url});
    await sleep(500);
    for (let i = 0; i < tries; i++) {
      try {
        if (await this.eval('document.readyState') === 'complete') {
          await sleep(500);
          return;
        }
      } catch { /* The page is being replaced. */ }
      await sleep(250);
    }
    throw new Error(`Timed out loading ${url}`);
  }
  close() { this.ws.close(); }
}
