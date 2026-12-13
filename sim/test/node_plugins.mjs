// Node test of the repository's plugins in the simulator: sim/build.sh copies
// examples/plugins to web/wasm/plugins/ (plugins.json lists them) and the page
// (web/device.js) puts them at /sd/plugins when it starts without a connected
// MIDoRI's files. Here they go in the same way; UI mode must load every one
// without an error, register the filters and define the layouts.
//   node sim/test/node_plugins.mjs
import fs from 'fs';

const BOARD = process.env.BOARD || 'tab5';
const { default: createMidoriSim } = await import(`../web/wasm/midori-sim-${BOARD}.js`);
const wasm = new URL('../web/wasm/', import.meta.url);
const r = n => fs.readFileSync(new URL(n, wasm), 'utf8');
const list = JSON.parse(r('plugins.json'));

const out = [];
globalThis.__midoriSim = { scriptEnded() {}, requestScript() {} };
const M = await createMidoriSim({ print: s => { if (!/^[IDW] \(|initialized/.test(s)) out.push(s); }, printErr: s => out.push(`[err] ${s}`) });
M.simPresent = () => {};
M._sim_boot();
for (const rel of list) {
  const path = `/sd/plugins/${rel}`;
  M.FS.mkdirTree(path.slice(0, path.lastIndexOf('/')));
  M.FS.writeFile(path, fs.readFileSync(new URL(`plugins/${rel}`, wasm)));
}
M.ccall('picorb_init', 'number', [], []);
const probe = `
puts "#filters #{MIDI.filters.keys.sort.join(',')}"
puts "#layouts #{$ui_layouts.keys.sort.join(',')}"
`;
const vm = `${r(`sim_boot-${BOARD}.rb`)}\n${r('sim_ui.rb').replace('puts "UI Mode', `${probe}\nputs "UI Mode`)}`;
M.ccall('picorb_create_task_with_filename', 'number', ['string', 'string'], [vm, 'boot.rb']);
let last = performance.now();
const end = performance.now() + 2000;
while (performance.now() < end) {
  const now = performance.now();
  while (now - last >= 4) { M._mrb_tick_wasm(); last += 4; }
  for (let i = 0; i < 200; i++) if (M._mrb_run_step_status() <= 0) break;
  M._sim_rtos_poll(); M._sim_frame();
  await new Promise(res => setTimeout(res, 4));
}

const ok = (c, w) => { console.log(`${c ? 'ok  ' : 'FAIL'} ${w}`); if (!c) process.exitCode = 1; };
const line = tag => (out.find(l => l.startsWith(`#${tag} `)) || '').slice(tag.length + 2);
const top = list.filter(rel => !rel.includes('/'));
ok(list.length > 0 && top.length > 0, `plugins.json lists ${list.length} files`);
const errors = out.filter(l => /error|Error|\[err\]/.test(l) && !/^\[err\] .*(warning|ESP_)/.test(l));
ok(errors.length === 0, `no errors${errors.length ? ': ' + errors.join(' | ') : ''}`);
const filters = line('filters').split(',').filter(Boolean);
for (const name of ['arp', 'chmap', 'chord', 'lumi', 'seaboard']) ok(filters.includes(name), `filter ${name} registered`);
const layouts = line('layouts').split(',').filter(Boolean);
ok(layouts.length >= 3, `layouts defined: ${layouts.join(', ')}`);
if (process.exitCode) console.log(out.join('\n'));
process.exit(process.exitCode || 0);
