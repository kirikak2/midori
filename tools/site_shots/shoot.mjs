// Runs a Ruby script in the Web simulator under Node, as the page does, and
// takes screenshots at the given moments (the site's screen shots, run.sh).
//   node tools/site_shots/shoot.mjs <tab5|cores3|corep4x> script.rb actions.json
// actions: ["wait",ms]  ["touch",[[id,x,y],...]] (the fingers down now; [] = none)
//          ["midi",slot,status,d1,d2] (into fake Web MIDI port `slot`)
//          ["role",role,status,d1,d2] (into a page MIDI role, see CONNECT)  ["shot","out.png"]
// PORTS="Name:i,Other:io" names the fake Web MIDI ports (default "Keystation 49:i,Synth:io")
const [BOARD, scriptPath, actionsPath] = process.argv.slice(2);
const SIM = new URL('../../sim/web/wasm/', import.meta.url).pathname;
const { default: createMidoriSim } = await import(SIM + `midori-sim-${BOARD}.js`);
import fs from 'fs';
import { execFileSync } from 'child_process';
const rd = f => fs.readFileSync(SIM + f, 'utf8');
const user = fs.readFileSync(scriptPath, 'utf8');
const actions = JSON.parse(fs.readFileSync(actionsPath, 'utf8'));
globalThis.__midoriSim = { scriptEnded() {} };
const src = `${rd(`sim_boot-${BOARD}.rb`)}\n${rd('sim_script.rb')}\nbegin\n${user}\nrescue Exception => e\n  puts "Script error: #{e.class}: #{e.message}"\nend\n${rd('sim_tail.rb')}`;
const M = await createMidoriSim({ print: s => { if (!/^[ID] \(/.test(s) && s.trim()) console.log('[out]', s); }, printErr: s => console.log('[err]', s) });
const W = M._sim_screen_width(), H = M._sim_screen_height();
const fb = new Uint16Array(W * H);
M.simPresent = (ptr, stride, x, y, w, h) => { const b = ptr >> 1; for (let j = y; j < y + h; j++) fb.set(M.HEAPU16.subarray(b + j * stride + x, b + j * stride + x + w), j * W + x); };
M.simMidiOut = () => {}; M.webMidiOut = () => {}; M.amyOut = () => {};
M._sim_boot();
(process.env.PORTS ?? 'Keystation 49:i,Synth:io').split(',').filter(Boolean).map(e => { const [n, io = 'io'] = e.split(':'); return [n, io.includes('i') ? 1 : 0, io.includes('o') ? 1 : 0]; }).forEach(([n, i, o], s) => { M.ccall('web_midi_port', null, ['number','string','number','number'], [s, n, i, o]); M._web_midi_connected(s, 1); });
// CONNECT="1" connects the page's MIDI roles (0 USB host, 1 USB device = a computer, 2 SAM2695)
(process.env.CONNECT || '').split(',').filter(Boolean).forEach(r => M._sim_midi_connect(Number(r), 1));
M.ccall('picorb_init', 'number', [], []);
M.ccall('picorb_create_task_with_filename', 'number', ['string', 'string'], [src, 'script.rb']);
const sleep = ms => new Promise(r => setTimeout(r, ms));
const tp = M._malloc(12 * 8);
let touches = [];
let last = performance.now();
async function run(ms) {
  const end = performance.now() + ms;
  while (performance.now() < end) {
    const now = performance.now();
    while (now - last >= 4) { M._mrb_tick_wasm(); last += 4; }
    for (let i = 0; i < 200; i++) if (M._mrb_run_step_status() <= 0) break;
    M._sim_rtos_poll();
    if (M._sim_amy_running()) M._sim_amy_render(2);
    touches.forEach(([id, x, y], k) => { M.HEAP32[(tp >> 2) + k * 3] = id; M.HEAP32[(tp >> 2) + k * 3 + 1] = x; M.HEAP32[(tp >> 2) + k * 3 + 2] = y; });
    M._sim_touch(tp, touches.length);
    M._sim_frame();
    await sleep(4);
  }
}
for (const a of actions) {
  const [op, ...args] = a;
  if (op === 'wait') await run(args[0]);
  else if (op === 'touch') { touches = args[0]; await run(40); }
  else if (op === 'midi') { M._web_midi_in(args[0], args[1] >> 4, args[1], args[2], args[3]); await run(20); }
  else if (op === 'role') { M._sim_midi_in(args[0], args[1] >> 4, args[1], args[2], args[3]); await run(20); }
  else if (op === 'shot') {
    const rgb = Buffer.alloc(W * H * 3);
    for (let i = 0; i < W * H; i++) { let v = fb[i]; v = ((v & 0xff) << 8) | (v >> 8); rgb[i*3] = ((v >> 11) & 31) * 255 / 31; rgb[i*3+1] = ((v >> 5) & 63) * 255 / 63; rgb[i*3+2] = (v & 31) * 255 / 31; }
    fs.writeFileSync(args[0] + '.ppm', Buffer.concat([Buffer.from(`P6 ${W} ${H} 255\n`), rgb]));
    execFileSync('python3', ['-c', `from PIL import Image; Image.open('${args[0]}.ppm').save('${args[0]}', optimize=True)`]);
    fs.unlinkSync(args[0] + '.ppm');
    console.log('shot', args[0]);
  }
}
process.exit(0);
