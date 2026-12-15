// Node test: every transport takes a registry bit of its own when it
// registers -- none is reserved -- and routing goes by those bits. Routes from
// the USB-MIDI host's first device to the USB-MIDI device and the UART, and
// MIDI::Input (a layer over MIDI.on) on the host.
//   node sim/test/node_transport_bits.mjs
import createMidoriSim from '../web/wasm/midori-sim-tab5.js';
import fs from 'fs';

const wasm = new URL('../web/wasm/', import.meta.url);
const boot = fs.readFileSync(new URL('sim_boot-tab5.rb', wasm), 'utf8');
const tail = fs.readFileSync(new URL('sim_tail.rb', wasm), 'utf8');
const user = `
host = MIDIDevices.usb_midi_host
dev  = MIDIDevices.usb_midi_device
uart = MIDIDevices.sam2695
bits = [host.transport_id, dev.transport_id, uart.transport_id, MIDI::Clock.transport_id]
puts "bits #{bits.inspect}"
puts "distinct #{bits.uniq.size == bits.size && !bits.include?(0)}"
puts "single #{bits.all? { |b| b & (b - 1) == 0 }}"
MIDI.route(host, dev)
MIDI.route(host, uart, channel: 1)
inp = MIDI::Input.new(MIDI::Device.new(host))
inp.on(:note_on) { |e| puts "input #{e[:note]} #{e[:velocity]} ch#{e[:channel]}" }
puts "ready"
loop { MIDI.sleep_ms 10 }
`;
const script = fs.readFileSync(new URL('sim_script.rb', wasm), 'utf8');
globalThis.__midoriSim = { scriptEnded() {} };
const src = `${boot}\n${script}\nbegin\n${user}\nrescue Exception => e\n  puts "Script error: #{e.class}: #{e.message}"\nend\n${tail}`;
const out = [], sent = [];
const M = await createMidoriSim({ print: s => { if (!/^[ID] \(/.test(s)) { out.push(s); console.log('[out]', s); } }, printErr: s => console.log('[err]', s) });
M.simPresent = () => {};
M.simMidiOut = (role, cin, b1, b2, b3) => sent.push([role, b1.toString(16), b2, b3].join(' '));
M._sim_boot();
M._sim_midi_connect(0, 1);   // the host's device
M._sim_midi_connect(1, 1);   // the PC on the USB device
M.ccall('picorb_init', 'number', [], []);
M.ccall('picorb_create_task_with_filename', 'number', ['string', 'string'], [src, 'script.rb']);
const sleep = ms => new Promise(r => setTimeout(r, ms));
let last = performance.now(), injected = false, t0 = 0;
const end = performance.now() + 3000;
while (performance.now() < end) {
  const now = performance.now();
  while (now - last >= 4) { M._mrb_tick_wasm(); last += 4; }
  for (let i = 0; i < 200; i++) if (M._mrb_run_step_status() <= 0) break;
  M._sim_rtos_poll(); M._sim_frame();
  if (out.includes('ready') && !injected) {
    injected = true; t0 = performance.now();
    M._sim_midi_in(0, 0x09, 0x90, 60, 100);   // ch 0: to the device only
    M._sim_midi_in(0, 0x09, 0x91, 62, 90);    // ch 1: to the device and the UART
  }
  if (injected && performance.now() - t0 > 600) break;
  await sleep(4);
}
console.log('sent:', sent);
const fail = [];
if (out.some(l => /Script error/.test(l))) fail.push('script error');
if (!out.includes('distinct true')) fail.push('bits not distinct / missing');
if (!out.includes('single true')) fail.push('a bit is not a single bit');
const want = ['1 90 60 100', '1 91 62 90', '2 91 62 90'];
for (const w of want) if (!sent.includes(w)) fail.push(`not sent: ${w}`);
if (sent.includes('2 90 60 100')) fail.push('channel 0 reached the UART');
if (!out.includes('input 60 100 ch0') || !out.includes('input 62 90 ch1')) fail.push('MIDI::Input did not hear the host');
if (fail.length) { console.log('FAIL:', fail.join(', ')); process.exit(1); }
console.log('ok');
process.exit(0);
