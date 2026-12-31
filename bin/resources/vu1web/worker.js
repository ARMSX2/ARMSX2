// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Runs VU1 for the app: messages with the VU thread's ring items come in, packets and VU1's state go back
// (pcsx2/VuWebLink.h).
let x, env;
const places = []; // of the table that are free again
let first; // its first place that isn't the translator's own
const host = {
  // The translator wrote a module with one function: gives it a place in the table.
  compile(at, size) {
    const code = new Uint8Array(x.memory.buffer, at, size).slice();
    const f = new WebAssembly.Instance(new WebAssembly.Module(code), { e: env }).exports.f;
    const table = x.__indirect_function_table;
    const place = places.pop() ?? table.grow(1);
    table.set(place, f);
    return place;
  },
  // It is done with all of them.
  forget() {
    const table = x.__indirect_function_table;
    places.length = 0;
    for (let i = first; i < table.length; i++) {
      table.set(i, null);
      places.push(i);
    }
  },
};

const messages = new Map(); // that came before their turn
let number = 1;

// Requests come straight from the worker. Through the page, the answers would be copied and stay in its memory.
const answer = (body) => fetch('done', { method: 'POST', body });

function run(message) {
  try {
    const at = x.input(message.byteLength); // the memory can grow here
    new Uint8Array(x.memory.buffer, at, message.byteLength).set(new Uint8Array(message));
    const size = x.serve();
    answer(new Uint8Array(x.memory.buffer, x.output(), size));
  } catch {
    answer(new Uint8Array(new Uint32Array([number, 0, 0, 1]).buffer)); // a program that never ends, or no memory left: the app does it itself
  }
}

function take(data) {
  messages.set(new Uint32Array(data, 0, 1)[0], data);
  for (let next; (next = messages.get(number)); number++) {
    messages.delete(number);
    run(next);
  }
}

async function serve() {
  for (;;) take(await (await fetch('next')).arrayBuffer());
}

(async () => {
  const module = new WebAssembly.Module(await (await fetch('engine.wasm')).arrayBuffer());
  const wasi = Object.fromEntries(WebAssembly.Module.imports(module).filter((i) => i.module !== 'host').map((i) => [i.name, () => 0]));
  x = new WebAssembly.Instance(module, { host, wasi_snapshot_preview1: wasi }).exports;
  env = { slow: x.slow, kick: x.kick, div: x.div, sqrt: x.sqrt, rsqrt: x.rsqrt, efu: x.efu, memory: x.memory };
  first = x.__indirect_function_table.length;
  x._initialize();
  for (let i = 0; i < 3; i++) serve();
})();
