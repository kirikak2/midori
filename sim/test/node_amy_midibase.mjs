// Node test for AMY as a picoruby-midibase sink (picoruby-amy's
// mrblib_midibase/): a MIDIBASE::Router sends it a note; there is sound only
// after the note. The sink refuses a command MIDIBASE does not encode, and
// a SysEx that is no AMY message (putevent says false); an AMY wire message
// as SysEx (F0 00 03 45 <text> F7) and a channel message go.
//   node sim/test/node_amy_midibase.mjs
import createMidoriSim from '../web/wasm/midori-sim-tab5.js';
import fs from 'fs';

const wasm = new URL('../web/wasm/', import.meta.url);
const boot = fs.readFileSync(new URL('sim_boot-tab5.rb', wasm), 'utf8');
const tail = fs.readFileSync(new URL('sim_tail.rb', wasm), 'utf8');
const user = `
amy = MIDIDevices.amy
amy.add_fm(channel: 0, voices: 6, patch: 128)
router = MIDIBASE::Router.new
router.connect(:test, amy, only: MIDIBASE::CHANNEL_EVENTS)
puts "foreign: #{amy.handle_midi([:voice_program, :lead, 100], :test, 0, nil)}"
puts "sysex: #{amy.putevent(:system_exclusive, "\\x7E\\x7F\\x09\\x01")}"
puts "amy sysex: #{amy.putevent(:system_exclusive, "\\x00\\x03\\x45v99Z")}"
puts "cc: #{amy.putevent(:control_change, 0, 7, 100)}"
MIDI.sleep_ms 400
puts "note"
router.emit(:test, [:note_on, 0, 60, 110])
MIDI.sleep_ms 300
router.emit(:test, [:note_off, 0, 60, 0])
loop do
  UI.process
  MIDI.sleep_ms 10
end
`;
const script = fs.readFileSync(new URL('sim_script.rb', wasm), 'utf8');
globalThis.__midoriSim = { scriptEnded() {} };
const src = `${boot}\n${script}\nbegin\n${user}\nrescue Exception => e\n  puts "Script error: #{e.class}: #{e.message}"\nend\n${tail}`;
const out = [];
const M = await createMidoriSim({ print: s => { if (!/^[ID] \(/.test(s)) { out.push(s); console.log('[out]', s); } }, printErr: s => console.log('[err]', s) });
M.simPresent = () => {};
let noted = false, peakBefore = 0, peakAfter = 0;
M.amyOut = (ptr, n) => {
  const a = M.HEAP16.subarray(ptr >> 1, (ptr >> 1) + n * 2);
  let p = 0;
  for (let i = 0; i < a.length; i++) p = Math.max(p, Math.abs(a[i]));
  if (noted) peakAfter = Math.max(peakAfter, p); else peakBefore = Math.max(peakBefore, p);
};
M._sim_boot();
M.ccall('picorb_init', 'number', [], []);
M.ccall('picorb_create_task_with_filename', 'number', ['string', 'string'], [src, 'script.rb']);
const rate = M._sim_amy_sample_rate(), block = M._sim_amy_block_size();
const sleep = ms => new Promise(r => setTimeout(r, ms));
let last = performance.now(), rendered = 0, t0 = performance.now();
const end = performance.now() + 1500;
while (performance.now() < end) {
  const now = performance.now();
  while (now - last >= 4) { M._mrb_tick_wasm(); last += 4; }
  for (let i = 0; i < 200; i++) if (M._mrb_run_step_status() <= 0) break;
  M._sim_rtos_poll(); M._sim_frame();
  // Ruby ran this pass before the render below: from the pass that printed
  // "note" on, what is rendered may carry the note
  if (out.includes('note')) noted = true;
  if (M._sim_amy_running()) {
    const want = Math.floor((performance.now() - t0) / 1000 * rate / block) - rendered;
    if (want > 0) rendered += M._sim_amy_render(Math.min(want, 16));
  } else t0 = performance.now();
  await sleep(4);
}
console.log(`peak before the note ${peakBefore}, after ${peakAfter}`);
const fail = [];
if (out.some(l => /Script error/.test(l))) fail.push('script error');
if (!out.includes('foreign: false')) fail.push('a foreign command was taken');
if (!out.includes('sysex: false')) fail.push('AMY took a foreign SysEx');
if (!out.some(l => /^amy sysex: \d+$/.test(l))) fail.push('AMY refused its own SysEx');
if (!out.includes('cc: 3')) fail.push('the control change did not go as 3 bytes');
if (!noted) fail.push('the note was never sent');
if (peakBefore !== 0) fail.push('sound before the note');
if (peakAfter === 0) fail.push('no sound after the note');
if (fail.length) { console.log('FAIL:', fail.join(', ')); process.exit(1); }
console.log('ok');
process.exit(0);
