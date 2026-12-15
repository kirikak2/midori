// Node test for the USB-MIDI host as a picoruby-midibase transport
// (picoruby-usb_midi_host's mrblib_midibase/): what the device sends comes
// out of getevent as MIDIBASE events (a SysEx across packets too), and
// putevent sends whole messages as USB-MIDI packets. The simulator's slot 0
// is the page's "USB-MIDI Host" role.
//   node sim/test/node_usb_host_midibase.mjs
import createMidoriSim from '../web/wasm/midori-sim-tab5.js';
import fs from 'fs';

const wasm = new URL('../web/wasm/', import.meta.url);
const boot = fs.readFileSync(new URL('sim_boot-tab5.rb', wasm), 'utf8');
const tail = fs.readFileSync(new URL('sim_tail.rb', wasm), 'utf8');
const user = `
kb = USB_MIDI_HOST.instance
puts "ready"
3.times do
  e = kb.getevent
  puts "ev #{e.inspect}"
end
puts "put #{kb.putevent(:control_change, 1, 74, 64)}"
puts "putsx #{kb.putevent(:system_exclusive, "\\x7E\\x01")}"
puts "done"
loop { MIDI.sleep_ms 10 }
`;
const script = fs.readFileSync(new URL('sim_script.rb', wasm), 'utf8');
globalThis.__midoriSim = { scriptEnded() {} };
const src = `${boot}\n${script}\nbegin\n${user}\nrescue Exception => e\n  puts "Script error: #{e.class}: #{e.message}"\nend\n${tail}`;
const out = [], sent = [];
const M = await createMidoriSim({ print: s => { if (!/^[ID] \(/.test(s)) { out.push(s); console.log('[out]', s); } }, printErr: s => console.log('[err]', s) });
M.simPresent = () => {};
M.simMidiOut = (role, cin, b1, b2, b3) => { if (role === 0) sent.push([cin, b1, b2, b3].map(v => v.toString(16)).join(' ')); };
M._sim_boot();
M._sim_midi_connect(0, 1);
M.ccall('picorb_init', 'number', [], []);
M.ccall('picorb_create_task_with_filename', 'number', ['string', 'string'], [src, 'script.rb']);
const sleep = ms => new Promise(r => setTimeout(r, ms));
let last = performance.now(), injected = false;
const end = performance.now() + 3000;
while (performance.now() < end && !out.includes('done')) {
  const now = performance.now();
  while (now - last >= 4) { M._mrb_tick_wasm(); last += 4; }
  for (let i = 0; i < 200; i++) if (M._mrb_run_step_status() <= 0) break;
  M._sim_rtos_poll(); M._sim_frame();
  if (out.includes('ready') && !injected) {
    injected = true;
    M._sim_midi_in(0, 0x09, 0x90, 60, 100);   // note on
    M._sim_midi_in(0, 0x04, 0xF0, 0x7E, 0x01); // SysEx across two packets
    M._sim_midi_in(0, 0x05, 0xF7, 0, 0);
    M._sim_midi_in(0, 0x08, 0x80, 60, 0);      // note off
  }
  await sleep(4);
}
console.log('sent:', sent);
const want = ['ev [:note_on, 0, 60, 100]', 'ev [:system_exclusive, "~\\x01"]', 'ev [:note_off, 0, 60, 0]', 'put 3', 'putsx 4'];
const fail = want.filter(w => !out.includes(w)).map(w => `missing "${w}"`);
if (out.some(l => /Script error/.test(l))) fail.push('script error');
const wantSent = ['b b1 4a 40', '4 f0 7e 1', '5 f7 0 0'];
if (JSON.stringify(sent) !== JSON.stringify(wantSent)) fail.push(`sent ${JSON.stringify(sent)}`);
if (fail.length) { console.log('FAIL:', fail.join(', ')); process.exit(1); }
console.log('ok');
process.exit(0);
