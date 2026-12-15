# BoardConfig is defined above (concatenated by CMake)

# ============================================================================
# Global MIDI Devices Module
# Provides pre-initialized MIDI devices based on board configuration
# SD card scripts should use these devices instead of creating their own
# ============================================================================

# Use global variables instead of class instance variables for PicoRuby compatibility
$midi_sam2695 = nil
$midi_usb_midi_host = nil
$midi_usb_midi_device = nil
$midi_sam2695_init_attempted = false
$midi_usb_midi_host_init_attempted = false
$midi_usb_midi_device_init_attempted = false

module MIDIDevices
  def self.sam2695
    # Lazy initialization
    if $midi_sam2695.nil? && !$midi_sam2695_init_attempted
      $midi_sam2695_init_attempted = true
      init_sam2695
    end
    $midi_sam2695
  end

  # The first device on the USB host port; with a product name, the one
  # plugged in by that name (several can be, through a hub), or nil:
  #   MIDI::Device.new(MIDIDevices.usb_midi_host("J-6"))
  def self.usb_midi_host(product = nil)
    # Lazy initialization
    if $midi_usb_midi_host.nil? && !$midi_usb_midi_host_init_attempted
      $midi_usb_midi_host_init_attempted = true
      init_usb_midi_host
    end
    return $midi_usb_midi_host unless product
    $midi_usb_midi_host ? USB_MIDI_HOST.find(product) : nil
  end

  # Every device plugged in on the USB host port now
  def self.usb_midi_hosts
    usb_midi_host ? USB_MIDI_HOST.devices : []
  end

  def self.usb_midi_device
    # Lazy initialization
    if $midi_usb_midi_device.nil? && !$midi_usb_midi_device_init_attempted
      $midi_usb_midi_device_init_attempted = true
      init_usb_midi_device
    end
    $midi_usb_midi_device
  end

  # The board as a BLE-MIDI instrument: a Mac / iPad / PC connects to it
  # (docs/BLE_MIDI.md). nil on a board without BLE.
  def self.ble_midi_device
    return nil unless BoardConfig::HAS_BLE_MIDI
    require 'ble_midi_device'
    BLE_MIDI_DEVICE.instance
  end

  # A BLE-MIDI peripheral the board is connected to (keyboard, adapter): the
  # first slot, or the one connected by that name (or nil):
  #   MIDI::Device.new(MIDIDevices.ble_midi_host("WIDI"))
  # To connect one: BLE_MIDI_HOST.connect("WIDI") (or the Bluetooth screen)
  def self.ble_midi_host(name = nil)
    return nil unless BoardConfig::HAS_BLE_MIDI
    require 'ble_midi_host'
    name ? BLE_MIDI_HOST.find(name) : BLE_MIDI_HOST.instance(0)
  end

  # Every BLE-MIDI peripheral connected now
  def self.ble_midi_hosts
    BoardConfig::HAS_BLE_MIDI ? BLE_MIDI_HOST.devices : []
  end

  # AMY software synthesizer on the board's speaker (Tab5 / CrowPanel).
  # A MIDI transport like the others: MIDI::Device.new(MIDIDevices.amy).
  def self.amy
    # Lazy initialization
    if $midi_amy.nil? && !$midi_amy_init_attempted
      $midi_amy_init_attempted = true
      init_amy
    end
    $midi_amy
  end

  def self.init_sam2695
    if BoardConfig::HAS_SAM2695
      require 'sam2695'
      $midi_sam2695 = SAM2695.new(BoardConfig::SAM2695_TX_PIN, BoardConfig::SAM2695_RX_PIN)
      puts "SAM2695 initialized (TX=#{BoardConfig::SAM2695_TX_PIN}, RX=#{BoardConfig::SAM2695_RX_PIN})"
    else
      puts "SAM2695 not available on this board"
    end
  end

  def self.init_usb_midi_host
    if BoardConfig::HAS_USB_MIDI_HOST
      require 'usb_midi_host'
      $midi_usb_midi_host = USB_MIDI_HOST.instance
      puts "USB-MIDI Host initialized"
    else
      puts "USB-MIDI Host not available on this board"
    end
  end

  def self.init_usb_midi_device
    if BoardConfig::HAS_USB_MIDI_DEVICE
      require 'usb_midi_device'
      $midi_usb_midi_device = USB_MIDI_DEVICE.instance
      puts "USB-MIDI Device initialized"
    else
      puts "USB-MIDI Device not available on this board"
    end
  end

  def self.init_amy
    if BoardConfig::HAS_AMY
      require 'amy'
      $midi_amy = AMY::Transport.instance
      puts "AMY synthesizer initialized"
      # The MIDI Devices list had it on standby: patches saved to it route now
      UI._mididev_activate("amy", $midi_amy.transport_id)
    else
      puts "AMY not available on this board"
    end
  end

  def self.cleanup
    $midi_amy = nil
    $midi_amy_init_attempted = false
    $midi_sam2695 = nil
    $midi_usb_midi_host = nil
    $midi_usb_midi_device = nil
    $midi_sam2695_init_attempted = false
    $midi_usb_midi_host_init_attempted = false
    $midi_usb_midi_device_init_attempted = false
  end
end

# ============================================================================
# Wrap MIDI.start! to inject midori-side concerns
# ============================================================================
#
# picoruby-midi's MIDI.start! is intentionally free of application-layer
# concerns: no UI.process tick, no ScriptManager stop check. We add both
# here so SD-card scripts can write a plain MIDI.start! call and still
# get UI redraw and graceful script-switch behavior. Pattern:
#
#   MIDI.start! bpm: 120, output: dev do |c|
#     player.tick(c)
#   end
#
# Internally:
#   - Wrapper-injected block runs before the user block on every yield.
#   - When ScriptManager#stop_requested? becomes true, the block `break`s
#     out of MIDI.start!'s loop, letting its `ensure` send MIDI Stop and
#     then control returns to the script-switch driver.
#
# Note: require 'midi' here is essential. picoruby's C bindings define
# the MIDI module shell at VM init, but the Ruby-side methods (including
# start!) are defined by the gem's mrblib only when the gem is required.
# Without this require, alias_method below sees an undefined start!.
require 'midi'
require 'ui'
module MIDI
  class << self
    alias_method :_original_start!, :start!
    alias_method :_original_bpm_loop, :bpm_loop

    def start!(bpm: nil, output: nil, sync: nil, sync_from: nil, subdivisions: 24, &user_block)
      # The tempo needs no seeding: a BPM given here becomes MIDI::Clock's,
      # which the Tempo screen shows, and an omitted one follows it.
      sm = begin
             ScriptManager.new
           rescue
             nil
           end
      _original_start!(bpm: bpm, output: output, sync: sync, sync_from: sync_from,
                       subdivisions: subdivisions) do |c|
        if sm && sm.stop_requested?
          break
        end
        UI.process
        user_block.call(c) if user_block
      end
    end

    # bpm_loop is the legacy entry point. The upstream gem has been
    # stripped of ScriptManager references; we re-inject the stop check
    # here so existing SD-card scripts that rely on bpm_loop's old
    # midori-flavoured behavior keep working unchanged.
    #
    # The stop check rides on the user block (`break` exits _original_
    # bpm_loop). For scripts with sparse subdivisions this may delay
    # script-switch by up to one subdivision interval - acceptable for
    # the legacy path; new code should use MIDI.start! instead.
    def bpm_loop(bpm = nil, output: nil, subdivisions: 1, send_start: true,
                 sync: false, input: nil, sync_from: nil, on_loop: nil, on_error: nil,
                 bpm_source: nil, &user_block)
      sm = begin
             ScriptManager.new
           rescue
             nil
           end
      _original_bpm_loop(bpm, output: output, subdivisions: subdivisions,
                         send_start: send_start, sync: sync, input: input, sync_from: sync_from,
                         on_loop: on_loop, on_error: on_error,
                         bpm_source: bpm_source) do |c|
        if sm && sm.stop_requested?
          output.send_stop if output && send_start
          break
        end
        user_block.call(c) if user_block
      end
    end
  end
end

# Scripts that drive themselves with UI.process run the MIDI filters
# (MIDI.filter / MIDI.on) there too, so a UI loop with a plain sleep_ms does
# not leave them queued.
module UI
  class << self
    alias_method :_process_ui_only, :process

    def process
      MIDI.run_filters
      UI::MIDIDevices._poll
      result = _process_ui_only
      # After the events: the AMY panel redefines its layout here
      UI::AMYPanel._poll
      result
    end
  end
end

# ============================================================================
# Function definitions (used in both modes)
# ============================================================================

# The board's MIDI devices on the MIDI Devices screen (docs/UI_MIDI_DEVICES.md),
# then the patches saved there. Every mode does this at start: the supervisor
# clears the routes between scripts (picoruby_esp32_midi_cleanup). No registry
# bit is reserved: each transport takes whichever is free when it starts and
# tells it (transport_id), so the UART and the USB device are started here to
# learn theirs. AMY gets one when it starts, so it is listed on standby (bit 0)
# and started only when a saved patch or the screen needs it. The devices on
# the USB host port list themselves as they are plugged in, each under its
# VID / PID (ui_midi_devices.cpp). Saved patches go by these names, not bits.
def setup_midi_devices
  md = UI::MIDIDevices
  if BoardConfig::HAS_SAM2695
    sam = MIDIDevices.sam2695
    bit = sam ? sam.transport_id : 0
    md.register_builtin(:uart, "SAM2695", bit, color: :orange) { MIDIDevices.sam2695 } if bit != 0
  end
  if BoardConfig::HAS_USB_MIDI_DEVICE
    usb_dev = MIDIDevices.usb_midi_device
    bit = usb_dev ? usb_dev.transport_id : 0
    md.register_builtin(:usb_dev, "PC", bit, color: :cyan) { MIDIDevices.usb_midi_device } if bit != 0
  end
  if BoardConfig::HAS_AMY
    md.register_builtin(:amy, "AMY", 0, color: :magenta) { MIDIDevices.amy }
  end
  # BLE-MIDI device: its bit comes from the registry at start-up (app_main).
  # The peripherals the BLE-MIDI host connects to list themselves, like the
  # USB host's (ui_midi_devices.cpp).
  if BoardConfig::HAS_BLE_MIDI
    ble = MIDIDevices.ble_midi_device
    bit = ble ? ble.transport_id : 0
    md.register_builtin(:ble_dev, "BLE", bit, color: :blue) { MIDIDevices.ble_midi_device } if bit != 0
  end
  # The firmware's on-screen keyboard (UI::Keys.default, the first of them):
  # the built-in "Keys", whose patches are saved. A script's UI::Keys.new are
  # keyboards of their own, listed as the script's devices.
  keys = UI::Keys.default
  if keys.transport_id != 0
    md.register_builtin(:keys, "Keys", keys.transport_id, color: :yellow) { keys }
  end
  # Likewise the firmware's XYPad (UI::XYPad.default): the built-in "XYPad",
  # MIDI IN only. A script's UI::XYPad.new are pads of their own.
  xypad = UI::XYPad.default
  if xypad.transport_id != 0
    md.register_builtin(:xypad, "XYPad", xypad.transport_id, color: :red, output: false) { xypad }
  end
  # /sd/plugins: after the built-ins, before the saved patches are routed
  load_plugins
  md.boot
rescue => e
  puts "MIDI devices setup failed: #{e.message}"
end

# The Sequencer's song (docs/SEQUENCER.md): the autosave is read the first
# time after power-up and after a script's own song (UI::Sequencer.new), and
# from then on the File sheet and the autosave are served from every run of
# the MIDI filters (UI.process / MIDI.sleep_ms). Every mode, after the SD card.
def setup_sequencer
  UI::Sequencer._setup
rescue => e
  puts "Sequencer setup failed: #{e.message}"
end

# The AMY panel (docs/AMY_PANEL.md): a Home tile for building AMY parts by
# touch. UI mode only, after setup_midi_devices; AMY itself starts when the
# first part is added, through MIDIDevices.amy so the MIDI Devices screen
# lists it.
def setup_amy_panel
  return unless BoardConfig::HAS_AMY
  UI::AMYPanel.new(engine: Proc.new { MIDIDevices.amy })
rescue => e
  puts "AMY panel setup failed: #{e.message}"
end

# Where the start-up looks, on the device and in the simulator alike
# (docs/WEB_SIMULATOR.md §13): plugins from the internal flash first, then
# the SD card's; the startup script runs once after power-up, in place of UI
# mode (Stop, or the script ending, leaves the device in UI mode).
PLUGIN_DIRS = ["/plugins", "/sd/plugins"]
APP_SCRIPT = "/app.rb"

# Plugins: Ruby kept in /plugins (the internal flash) and /sd/plugins, in
# that order (PLUGIN_DIRS), loaded at every start, in every mode.
# A plugin may define anything -- named MIDI filters (MIDI.register_filter,
# docs/MIDI_FILTER_REGISTRY.md), MIDI devices (UI::MIDIDevices.register /
# register_builtin), layouts (UI.layout, each a Home tile) -- and checks
# $midori_mode (:ui / :script / :irb) if it is for one mode only.
#
# The *.rb and *.mrb (bytecode from this firmware's mrbc; load tells them
# apart by the RITE header) are read by name. Where foo.rb and foo.mrb are
# both there only foo.mrb is, as require would pick it. Subdirectories and
# files starting with "_" are left for the plugins to load themselves. A
# broken file is reported and skipped. They load inside setup_midi_devices,
# between the built-ins and the saved patches (md.boot), so the saved
# patches and filter chains find what the plugins define, and the plugins
# find the built-ins.
#
# Meanwhile the screen shows a loading box and takes no touches
# (UI._loading): on from power-up, and from the start of every other mode,
# until SDLoader.finish.
module SDLoader
  @files = {}
  @done = 0
  @total = 0

  # Lock the screen (before the SD card is up: nothing to count yet)
  def self.start(label = "Starting")
    @files = {}
    @done = 0
    @total = 0
    UI._loading(label, 0, 0)
  end

  # List what the directories hold, so the loading bar knows the total
  def self.scan(dirs)
    dirs.each do |dir|
      @files[dir] = ruby_files(dir)
      @total += @files[dir].size
    end
    UI._loading("SD card", @done, @total)
  end

  # Load what scan found in dir
  def self.load_dir(dir, tag)
    (@files[dir] || []).each do |path|
      UI._loading(path, @done, @total)
      begin
        Kernel.load(path)
        puts "[#{tag}] #{path}"
      rescue => e
        puts "[#{tag}] #{path}: #{e.message} (#{e.class})"
      end
      @done += 1
    end
  end

  # Unlock the screen
  def self.finish
    UI._loading(nil, 0, 0)
  end

  # *.rb and *.mrb in dir, by name, as paths; foo.mrb hides foo.rb
  # ([] without the volume or the directory)
  def self.ruby_files(dir)
    return [] unless volume_ready?(dir)
    exts = {}   # base name => ".rb" / ".mrb"
    begin
      Dir.open(dir) do |d|
        while entry = d.read
          next if entry == "." || entry == ".." || entry.start_with?("_")
          # FAT may hand back an 8.3 name in capitals (PERFORM.MRB)
          ext = entry.downcase
          if ext.end_with?(".mrb")
            exts[entry[0, entry.size - 4]] = entry[entry.size - 4, 4]
          elsif ext.end_with?(".rb")
            base = entry[0, entry.size - 3]
            exts[base] = entry[entry.size - 3, 3] unless exts[base]
          end
        end
      end
    rescue => e
      return []   # No such directory
    end
    exts.keys.sort.map { |base| "#{dir}/#{base}#{exts[base]}" }
  end

  # Whether the volume holding path is mounted (/sd: the card; anything
  # else: the internal flash)
  def self.volume_ready?(path)
    path == "/sd" || path.start_with?("/sd/") ? $sd_available : $flash_available
  end
end

def load_plugins
  PLUGIN_DIRS.each { |dir| SDLoader.load_dir(dir, "Plugin") }
  puts "Filters: #{MIDI.filters.keys.join(', ')}" if MIDI.filters.size > 0
end

# ============================================================================
# attach: Ruby from outside run inside this VM (docs/ATTACH.md)
# ============================================================================
# Code someone sends - the console's "attach" session and "eval" / "eval64"
# on the device, the simulator page's Attach panel - runs from
# MIDI.run_filters, which UI.process, MIDI.sleep_ms and the clock loops all
# call: between the script's own steps, on its task, so nothing runs in
# parallel with it. It runs in a Sandbox of this VM (as irb's lines do):
# it sees the script's globals, constants and classes, and keeps its own
# locals from one evaluation to the next, but not the script file's
# locals. While it runs the script waits.
#
# The source (MIDoRIAttach.install) hands out items and takes the answers:
#   attach_pop      -> "L<line>" (the console's attach session),
#                      "E<id> <code>", "B<id> <base64 code>", or nil
#   attach_reply(more)  an "L" line is done (more: the expression is open)
#   attach_cancel?  Ctrl-C / a session began or ended (true once)
#   stop_requested? the script is asked to stop
# ScriptManager on the device; the page on the simulator (sim_boot.rb).
# "E" / "B" answer in frames: "#<eval <id>", what the code prints, then
# "#>eval <id> ok <inspect>" or "#>eval <id> err <message>".
module MIDoRIAttach
  @source = nil
  @sandbox = nil
  @buffer = nil   # the lines of an expression that is not complete yet
  @busy = false   # code that calls MIDI.sleep_ms must not start another

  def self.install(source)
    first = @source.nil?
    @source = source
    $__midi_filter_hooks__ << lambda { MIDoRIAttach.poll } if first
  end

  def self.poll
    return if @busy || @source.nil?
    @buffer = nil if @source.attach_cancel?
    item = @source.attach_pop
    return unless item
    @busy = true
    begin
      body = item[1, item.size - 1] || ""
      case item[0]
      when "L" then run_line(body)
      when "E" then run_framed(*body.split(" ", 2))
      when "B"
        id, b64 = body.split(" ", 2)
        run_framed(id, Base64.decode64(b64 || ""))
      end
    ensure
      @busy = false
    end
  end

  def self.wrap(code)
    # The newline before "end": a comment on the code's last line would
    # otherwise take the rest with it
    "begin; _ = (#{code}\n); rescue Exception => _; end; _"
  end

  def self.one_line(s)
    s.to_s.tr("\r\n", "  ")
  end

  # The same warm-up irb does (Shell#run_irb): the first run of a new
  # sandbox's task, then suspended between evaluations
  def self.sandbox
    return @sandbox if @sandbox
    sb = Sandbox.new("attach")
    sb.compile("_ = nil")
    sb.execute
    raise "the script is stopping" unless wait(sb, false)
    sb.suspend
    @sandbox = sb
  end

  # Until the code finishes: true, or false when it was stopped - by Ctrl-C
  # (cancellable) or because the script is asked to stop
  def self.wait(sb, cancellable)
    while sb.state != :DORMANT
      if @source.stop_requested? || (cancellable && @source.attach_cancel?)
        begin
          sb.stop
          sb.close
        rescue => e
          puts "attach: #{e.message}"
        end
        @sandbox = nil
        return false
      end
      sleep_ms 5
    end
    true
  end

  # Compiled already: run it and answer [result], or nil when stopped
  def self.run(sb, cancellable)
    sb.execute
    return nil unless wait(sb, cancellable)
    sb.suspend
    [sb.result]
  end

  def self.run_line(line)
    src = @buffer ? "#{@buffer}\n#{line}" : line
    sb = sandbox
    # Like irb: code that does not compile is taken for an unfinished
    # expression (Ctrl-C forgets it)
    if src.end_with?("\\") || !sb.compile(wrap(src), filename: "(attach)")
      @buffer = src
      @source.attach_reply(true)
      return
    end
    @buffer = nil
    answer = run(sb, true)
    if answer.nil?
      puts "(stopped)"
    elsif answer[0].is_a?(Exception)
      puts "#{answer[0].message} (#{answer[0].class})"
    else
      puts "=> #{answer[0].inspect}"
    end
    @source.attach_reply(false)
  rescue => e
    @buffer = nil
    puts "attach: #{e.message} (#{e.class})"
    @source.attach_reply(false)
  end

  def self.run_framed(id, code)
    sb = sandbox
    unless sb.compile(wrap(code || ""), filename: "(eval)")
      puts "#>eval #{id} err SyntaxError: incomplete or invalid code"
      return
    end
    puts "#<eval #{id}"
    answer = run(sb, true)
    if answer.nil?
      puts "#>eval #{id} err stopped"
    elsif answer[0].is_a?(Exception)
      puts "#>eval #{id} err #{answer[0].class}: #{one_line(answer[0].message)}"
    else
      puts "#>eval #{id} ok #{one_line(answer[0].inspect)}"
    end
  rescue => e
    puts "#>eval #{id} err #{e.class}: #{one_line(e.message)}"
  end
end

# ---- The MIDoRI simulator (sim/build.sh) takes this file up to here: the
# ---- part above must not depend on ScriptManager or the modes (the simulator's
# ---- files are in Emscripten's FS: SDLoader and the plugins work the same).

# Scan SD card for Ruby scripts and notify C side
def notify_scripts_to_c
  sm = ScriptManager.new
  sm.clear

  # Only scan if SD card is mounted
  if $sd_available
    begin
      names = []
      Dir.open("/sd") do |dir|
        while entry = dir.read
          next if entry == "." || entry == ".."
          next unless entry.end_with?(".rb")
          names << entry
        end
      end
      # Sort first so that, if the list overflows, the entries kept do not
      # depend on the FAT directory order.
      names = names.sort { |a, b| a.downcase <=> b.downcase }
      skipped = names.count { |name| !sm.add(name) }
      puts "Scripts notified to C side (#{names.size - skipped} of #{names.size})"
      if skipped > 0
        puts "Warning: #{skipped} script(s) not listed (too many, or name too long)"
      end
    rescue => e
      puts "Failed to scan scripts: #{e.message}"
    end
  else
    puts "SD card not available, skipping script scan"
  end

  # Always mark as ready regardless of SD card status
  sm.set_ready
end

# Unmount SD card if currently mounted. Used before remounting on refresh
# so that a physically removed/reinserted card is re-read from scratch
# (FatFs caches directory entries otherwise).
def unmount_sd_card
  idx = VFS.volume_index("/sd")
  return unless idx
  begin
    driver = VFS::VOLUMES[idx][:driver]
    VFS.unmount(driver, true)
    puts "SD card unmounted"
  rescue => e
    puts "SD unmount error: #{e.message}"
  end
end

# The internal flash, "/" (littlefs; formatted the first time). Every mode
# mounts it: each VM starts with an empty VFS, and /app.rb and /plugins live
# there.
def mount_flash
  Shell.setup_root_volume(:flash, label: 'storage')
  $flash_available = true
rescue => e
  puts "FLASH disk not available: #{e.message} (#{e.class})"
  $flash_available = false
end

# The console's ls / rm (console_input.c queues them for UI mode; the PicoRuby
# VFS is only reachable from here). The answers are framed for the web
# simulator and name what they answer, so a late answer is never taken for
# the next command's: "#<ls <dir>", a line per entry "f|d <TAB> size <TAB>
# name", then "#>ls <dir> ok <count>" or "#>ls <dir> err <message>";
# "#>rm <path> ok" or "#>rm <path> err <message>"; "#>mv <from> <to> ok" or
# "... err <message>".
def console_command(line)
  name, arg = line.split(" ", 2)
  arg = (arg || "").strip
  case name
  when "ls"
    arg = "/" if arg.empty?
    arg = arg[0, arg.size - 1] while arg.size > 1 && arg.end_with?("/")
    raise "no such volume" unless SDLoader.volume_ready?(arg)
    entries = []
    Dir.open(arg) do |d|
      while entry = d.read
        next if entry == "." || entry == ".."
        path = arg == "/" ? "/#{entry}" : "#{arg}/#{entry}"
        st = File::Stat.new(path) rescue nil
        entries << [st && st.directory? ? "d" : "f", st && !st.directory? ? st.size : 0, entry]
      end
    end
    puts "#<ls #{arg}"
    entries.each { |e| puts "#{e[0]}\t#{e[1]}\t#{e[2]}" }
    puts "#>ls #{arg} ok #{entries.size}"
  when "rm"
    raise "no such file" unless SDLoader.volume_ready?(arg) && File.file?(arg)
    File.unlink(arg)
    puts "#>rm #{arg} ok"
  when "mv"
    console_move(*arg.split(" ", 2))
    puts "#>mv #{arg} ok"
  else
    puts "#>#{name} #{arg} err unknown command"
  end
rescue => e
  puts "#>#{name} #{arg} err #{e.message}"
end

# mv: move a file, across volumes too (a plugin from /sd/plugins to the
# flash's /plugins): copy, check the size, then delete the original. The
# directory it goes to is made if it is missing; a file there is replaced.
def console_move(from, to)
  raise "usage: mv <from> <to>" if from.nil? || to.nil? || to.empty?
  raise "no such file" unless SDLoader.volume_ready?(from) && File.file?(from)
  raise "no such volume" unless SDLoader.volume_ready?(to)
  raise "the same file" if from == to
  dir = to[0, to.rindex("/") || 0]
  Dir.mkdir(dir) if !dir.empty? && !Dir.exist?(dir)
  File.unlink(to) if File.exist?(to)
  File.open(from, "r") do |src|
    File.open(to, "w") do |dst|
      while (chunk = src.read(1024)) && chunk.bytesize > 0
        dst.write(chunk)
      end
    end
  end
  if File::Stat.new(to).size != File::Stat.new(from).size
    File.unlink(to)
    raise "copy failed (sizes differ)"
  end
  File.unlink(from)
end

# The SD card is FAT (picoruby-filesystem-fat, a midori gem), mounted as
# "/sd". Shell.setup_sdcard would put littlefs on it instead. (The internal
# flash, "/", is littlefs: Shell.setup_root_volume.)
def mount_sd_card(driver, sdmmc_slot: -1, sdmmc_freq_khz: -1)
  print "Initializing SD card(#{driver.class})... "
  sd = FAT.new(:sd, label: "SD", driver: driver,
               sdmmc_slot: sdmmc_slot, sdmmc_freq_khz: sdmmc_freq_khz)
  VFS.mount(sd, "/sd")
  puts "Available at /sd"
rescue => e
  puts "Not available"
  puts "#{e.message} (#{e.class})"
end

# SD card initialization function (can be called at startup and on refresh)
def try_init_sd_card
  return false if BoardConfig::SD_MODE == "none"

  # Skip if already mounted
  if VFS.volume_index("/sd")
    puts "SD card already mounted"
    return true
  end

  begin
    puts "Initializing SD card (#{BoardConfig::SD_MODE} mode)..."
    if BoardConfig::SD_MODE == "sdmmc"
      # SDMMC mode
      require "sdmmc"
      puts "  CLK=#{BoardConfig::SD_CLK_PIN}, CMD=#{BoardConfig::SD_CMD_PIN}, D0=#{BoardConfig::SD_D0_PIN}, slot=#{BoardConfig::SD_SLOT}"
      sdmmc = SDMMC.new(
        clk_pin:  BoardConfig::SD_CLK_PIN,
        cmd_pin:  BoardConfig::SD_CMD_PIN,
        d0_pin:   BoardConfig::SD_D0_PIN
      )
      mount_sd_card(sdmmc, sdmmc_slot: BoardConfig::SD_SLOT,
                           sdmmc_freq_khz: BoardConfig::SD_FREQ_KHZ)
    else
      # SPI mode (M5Stack)
      require "spi"
      puts "  SCK=#{BoardConfig::SD_SCK_PIN}, MISO=#{BoardConfig::SD_MISO_PIN}, MOSI=#{BoardConfig::SD_MOSI_PIN}, CS=#{BoardConfig::SD_CS_PIN}"
      spi = SPI.new(
        frequency: 5_000_000,
        unit: BoardConfig::SD_SPI_UNIT,
        sck_pin:  BoardConfig::SD_SCK_PIN,
        cipo_pin: BoardConfig::SD_MISO_PIN,
        copi_pin: BoardConfig::SD_MOSI_PIN,
        cs_pin:   BoardConfig::SD_CS_PIN
      )
      mount_sd_card(spi)
    end
  rescue => e
    puts "SD card driver error: #{e.message}"
  end

  # Check if SD card was actually mounted using VFS
  puts "Checking SD card mount status..."
  if VFS.volume_index("/sd")
    puts "SD card mounted successfully"
    return true
  else
    puts "SD card not mounted"
    return false
  end
end

# Execute a script
def run_script(script_path)
  puts "Running: #{script_path}"
  sm = ScriptManager.new
  begin
    unless SDLoader.volume_ready?(script_path)
      puts "#{script_path.start_with?('/sd') ? 'SD card' : 'FLASH disk'} not available, skipping script"
      return true
    end

    unless File.exist?(script_path)
      puts "Script not found: #{script_path}"
      return true
    end

    # Clear UI pad settings before loading new script
    require 'ui'
    UI.pad_clear_all

    # Execute the script
    Kernel.load(script_path)
    puts "Script finished: #{script_path}"
    return true
  rescue => e
    error_msg = "Error: #{e.message}"
    puts error_msg
    sm.add_log(error_msg)
    return true
  ensure
    # MIDI cleanup is handled by Supervisor C code
    GC.start
  end
end

# Handlers registered from irb (UI.pad, UI::Sequencer#on_pattern, MIDI.on ...)
# run while irb waits for input: Editor::Line calls its idle_handler about
# every millisecond when nothing has been typed, on this task, between lines,
# so the blocks see the VM just as they would under a script's UI.process
# loop. UI.process (which runs the MIDI filters too) every 10 idle calls
# keeps it near the 10 ms of UI mode. While an expression is being evaluated
# the editor is not idle, and its events wait until it returns.
IRB_IDLE_EVERY = 10

def irb_run_events_while_idle(shell)
  editor = shell.instance_variable_get(:@editor)
  return unless editor && editor.respond_to?(:idle_handler=)
  idle = 0
  editor.idle_handler = lambda do
    idle += 1
    next if idle < IRB_IDLE_EVERY
    idle = 0
    begin
      UI.process
    rescue => e
      puts "\nirb: event handler error: #{e.message}"
    end
  end
end

# Interactive Ruby session on the serial console (USB CDC in midi_device
# mode). See docs/IRB.md.
#
# The supervisor starts this like any script - own PicoRuby task, fresh
# VM, back to UI mode when it returns - and Shell#start(:irb) evaluates
# every line in a PicoRuby Sandbox, the same mechanism Kernel.load uses
# for scripts. A syntax error or an exception therefore lands in the
# sandbox, not in this task.
#
# (Named _session to stay clear of Shell#run_irb, which is the method this
# one ends up calling through Shell#start.)
def run_irb_session
  sm = ScriptManager.new
  # Hand the console over: from here the console task stops echoing and
  # line editing and pushes raw bytes into PicoRuby's stdin. Editor::Line
  # does its own echo, so leaving the C side in line mode would show
  # every keystroke twice and swallow the arrow keys.
  sm.irb_begin
  begin
    STDIN.echo = false
    # Popped by the first Sandbox#wait (the warm-up run inside
    # Shell#run_irb), so that one cannot be interrupted. Every later wait
    # checks signals again, which is what makes Ctrl-C abort a long
    # running expression.
    Machine.signal_self_manage
    # clean: true probes the terminal (ENV['TERM']) before the editor asks
    # for the screen size; without it every redraw waits out a 500 ms
    # cursor-position timeout on terminals that do not answer, such as
    # idf.py monitor.
    shell = Shell.new(clean: true)
    irb_run_events_while_idle(shell)
    puts "PicoRuby irb - #{BoardConfig::BOARD_NAME}"
    puts "quit / exit / Ctrl-D to leave, Ctrl-C to abort an expression"
    puts ""
    shell.start(:irb)
    puts "Leaving irb"
  rescue => e
    error_msg = "irb error: #{e.message}"
    puts error_msg
    sm.add_log(error_msg)
  ensure
    sm.irb_end
    GC.start
  end
end

# ============================================================================
# Main execution: irb Mode vs UI Mode vs Script Mode
# ============================================================================
# The supervisor tells us which mode this task was started in:
# - irb_requested?: irb Mode - interactive console session, then exit
# - get_autorun_script: Script Mode - run the script then exit
# - neither: UI Mode - enter the script selection loop
# ============================================================================

# From power-up the screen is locked (UI._loading) until the boot sequence has
# loaded /sd; every later mode locks it again while it does the same.
SDLoader.start

sm = ScriptManager.new
script_to_run = sm.get_autorun_script

if sm.irb_requested?
  # ========== irb Mode ==========
  # Same minimal bring-up as Script Mode: irb is expected to poke at the
  # same things a script does, /sd included.
  require 'machine'  # This loads picoruby-machine/mrblib/kernel.rb which defines STDIN/STDOUT
  require "watchdog"
  Watchdog.disable
  require "shell"

  puts "irb Mode"
  $midori_mode = :irb
  mount_flash

  # Each script gets a fresh VM, so VFS starts empty: check and re-init if needed
  $sd_available = VFS.volume_index("/sd") ? true : false
  if !$sd_available && BoardConfig::SD_MODE != "none"
    puts "SD card not mounted, re-initializing..."
    $sd_available = try_init_sd_card
  end

  SDLoader.scan(PLUGIN_DIRS)
  setup_midi_devices   # loads the plugins
  setup_sequencer
  SDLoader.finish
  run_irb_session
  puts "irb finished, exiting to supervisor"

elsif script_to_run
  # ========== Script Mode ==========
  # Load minimal required gems
  require 'machine'  # This loads picoruby-machine/mrblib/kernel.rb which defines STDIN/STDOUT
  require "watchdog"
  Watchdog.disable
  require "shell"

  # STDIN/STDOUT are already defined in kernel.rb, no need to redefine

  puts "Script Mode: #{script_to_run}"
  $midori_mode = :script
  mount_flash

  # Each script gets a fresh VM, so VFS starts empty: check and re-init if needed
  $sd_available = VFS.volume_index("/sd") ? true : false
  if !$sd_available && BoardConfig::SD_MODE != "none"
    puts "SD card not mounted, re-initializing..."
    $sd_available = try_init_sd_card
  else
    puts "SD card ready"
  end

  # The built-in MIDI devices start here (setup_midi_devices); AMY and the
  # rest of MIDIDevices stay lazy

  SDLoader.scan(PLUGIN_DIRS)
  setup_midi_devices   # loads the plugins
  setup_sequencer
  SDLoader.finish
  MIDoRIAttach.install(ScriptManager.new)
  run_script(script_to_run)
  puts "Script completed, exiting to supervisor"
  # main_task.rb ends here, supervisor will detect and restart in UI mode

else
  # ========== UI Mode ==========
  # Perform full initialization only in UI mode
  require 'machine'  # This loads picoruby-machine/mrblib/kernel.rb which defines STDIN/STDOUT
  require "watchdog"
  Watchdog.disable
  require "shell"

  # STDIN/STDOUT are already defined in kernel.rb, no need to redefine

  # File transfer with the PicoRuby web terminal (see docs/PICOMODEM.md).
  # Required here, after "shell" has pulled in vfs, so that the File patch
  # below reopens the real File class instead of creating an empty one.
  require "picomodem"

  # PicoModem asks the file it is writing to preallocate a contiguous
  # block. FatFs' f_expand() fails with FR_DENIED when the card has no
  # contiguous free area that big, and picoruby-filesystem-fat turns that
  # into a RuntimeError that aborts the upload. Contiguous allocation is
  # only an optimisation, so fall back to a plain write.
  class File
    def expand(size)
      begin
        @file.expand(size) if @file.respond_to?(:expand)
      rescue => e
        # fragmented card: f_write still works
      end
      size
    end
  end

  puts "Board: #{BoardConfig::BOARD_NAME}"
  $midori_mode = :ui

  # Setup flash disk
  STDIN.echo = false
  puts "Initializing FLASH disk as the root volume... "
  mount_flash
  if $flash_available
    begin
      Shell.setup_system_files
      puts "Available"
    rescue => e
      puts "#{e.message} (#{e.class})"
    end
  end

  # The startup script: once after power-up (not after a crash), before the
  # rest of UI mode. The supervisor starts it as any script, with its own VM,
  # and comes back to UI mode when it ends or is stopped.
  if $flash_available && sm.boot_autorun? && File.file?(APP_SCRIPT)
    puts "Startup script: #{APP_SCRIPT}"
    SDLoader.finish
    sm.request_script(APP_SCRIPT)
    $midori_autorun = true
  end

  # The startup script follows: no SD card, devices or UI loop here
  unless $midori_autorun
    # Setup SD card
    $sd_available = false
    if BoardConfig::SD_MODE == "none"
      puts "SD card disabled (GPIO conflict with PSRAM)"
    else
      $sd_available = try_init_sd_card
    end

    # Always notify C side about scripts (even if SD card failed)
    notify_scripts_to_c

    # The built-in MIDI devices start here (setup_midi_devices), so the MIDI
    # Devices screen can patch between them; AMY stays lazy. The plugins load
    # in there too.
    SDLoader.scan(PLUGIN_DIRS)
    setup_midi_devices
    setup_sequencer
    setup_amy_panel

    GC.start
    SDLoader.finish
    MIDoRIAttach.install(ScriptManager.new)

    puts "Initialization complete."
    puts "UI Mode: Waiting for script selection"
    puts ""
    puts "Available commands:"
    puts "  load /sd/app.rb  - Load and run a script"
    puts "  ls [dir] / rm    - List a directory / delete a file"
    puts "  irb              - Start an interactive Ruby session"
    puts "  attach           - Run Ruby inside the running script / UI mode"
    puts "  heap             - Show free heap memory"
    puts "  restart          - Restart ESP32"
    print "> "

    loop do
      # Check for a file transfer requested by the PicoRuby web terminal.
      # The console task has already answered the STX handshake and is
      # feeding raw bytes to STDIN; run one PicoModem command and return.
      if sm.modem_requested?
        begin
          PicoModem.session($stdin, ConsoleIO.new)
        rescue => e
          puts "[PicoModem] error: #{e.message}"
        end
        sm.modem_end
        GC.start
        next
      end

      # Check for console input (load command)
      console_script = sm.check_console
      # ls / rm (console_input.c marks them with a 0x01 byte)
      if console_script && console_script.getbyte(0) == 1
        console_command(console_script[1, console_script.size - 1])
        print "> "
        next
      end
      if console_script
        puts "[Console] Load: #{console_script}"
        # MIDI cleanup is handled by Supervisor C code
        # Request supervisor to load this script
        sm.request_script(console_script)
        # Exit UI loop - supervisor will restart with the new script
        break
      end

      # Check for script request from UI (M5Stack touch)
      script_path = sm.get_requested
      if script_path
        puts "[UI] Load: #{script_path}"
        sm.clear_request
        # MIDI cleanup is handled by Supervisor C code
        # Request supervisor to load this script
        sm.request_script(script_path)
        # Exit UI loop - supervisor will restart with the new script
        break
      end

      # Check for SD card refresh request from UI
      if sm.sd_refresh_requested?
        puts "[UI] SD refresh requested"
        sm.clear_sd_refresh
        # Always unmount/remount so a physically swapped card is re-read.
        # FatFs otherwise serves a cached directory listing.
        unmount_sd_card
        $sd_available = try_init_sd_card
        if $sd_available
          notify_scripts_to_c
          # The plugins are read again at the next start (UI mode starts
          # again after every script): loading one twice could make its
          # transports again
          UI::Sequencer._send_list rescue nil
          puts "SD card re-initialized successfully"
        else
          puts "SD card not available"
          notify_scripts_to_c  # still notify so UI can clear its list
        end
      end

      # Filters, their panels (layouts) and what the MIDI Devices screen
      # changed (UI.process runs MIDI.run_filters and UI::MIDIDevices._poll);
      # MIDI.sleep_ms wakes as soon as a filter has something to do
      UI.process
      # A layout's pads and knobs (the AMY panel, /sd/plugins) run their
      # blocks here: they would lag by the 100 ms otherwise
      MIDI.sleep_ms(UI._requested_screen[0] == UI::SCREEN_LAYOUT ? 10 : 100)
    end

    puts "Exiting UI loop"
  end
end

# main_task.rb ends - supervisor will handle next step
puts "main_task.rb completed"
