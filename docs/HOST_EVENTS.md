# The host event log: comparing MPCs on one written procedure

SurgeXXL can log what MPC and the plugin say to each other. Each line is one event: MPC sets a parameter, MPC
reads one, or the plugin reports one. The engine also logs its own verdict on what each set was. A pad hit marks
the start of each step.

You do the same steps, in the same order, on several devices: a Force, an MPC Live III and the virtual Live III
(the QEMU lab, `virtual-mpc-gen2/`). The logs then line up step by step and can be diffed. The first question
is how UNDO and REDO treat a plugin's controls:

- what MPC records as a step;
- what UNDO sends back;
- whether REDO sends the value it recorded or the value it read afterwards.

If the virtual Live III turns out to behave exactly like the real one, later questions like this can be answered
in the VM.

## Privacy

The log records the plugin's version, the device model and its device-tree compatible string (for example
`inmusic,acvg ...`), the MPC software version, the OS ID and version, and the kernel release. After that come the
events: parameter names, values, and times counted from the session's start.

The log does **not** record:

- serial numbers, or any other per-unit ID: the plugin never reads the device tree's `serial-number`;
- network addresses (IP or MAC), or the host name;
- file paths or user folder names;
- patch, wavetable or project names. A patch load is logged as "patch load", without its name.

Nothing in it ties the log to a person or to one unit. Read it before you share it if you want to check: it is plain
text.

## Switching it on and off

On first run, the plugin makes a `log.conf` in its user folder, beside `Patches/` and `Wavetables/`
(`/sdcard/SurgeXXL/log.conf` on a Force with the plugin in `/sdcard/Synths`). The file has this line:

    host_events = off

Change it to `host_events = on`. The plugin reads the setting when an instance is made, so reload the project or
add a new plugin track after the change. The log is written to `host_events.log` in the same folder. Each run
appends a new session, which starts with a `========` header. When the file grows over 4 MB, the next session
starts it over.

Switch it off again afterwards. While the log is off, nothing is recorded and nothing is slowed down.

## Reading the log

    ======== SurgeXXL host event log, started 2026-12-08 13:26:08 (local time) ========
    plugin   SurgeXXL 0.2.0, 32-bit armv7 build, 907 parameters (VST), built Dec  8 2026
    device   ...
    000412    12.304  -------- MARK 4 -------- (pad note 37, velocity 100)
    000413    13.871  MPC>set    fb_config            ( 22)  0.14286  [1 Serial 2]   was 0.00000
    000414    13.872  plug>MPC   fb_config            ( 22)  0.14286  [1 Serial 2]   was 0.14286

Each line has these columns:

- a sequence number and the seconds since the session started;
- who:
  - `MPC>set`: MPC set the parameter (a tap, a drag, a Q-Link, UNDO, REDO, an echo);
  - `MPC read`: MPC read a value that differs from the last one set, reported or read;
  - `plug>MPC`: the plugin reported a value (audioMasterAutomate);
  - `engine`: the engine's verdict on a pick mode set (tap, UNDO, REDO, echo, ...);
  - `note`: an instance was made or closed, a state was restored, a patch was loaded;
- the parameter's key and its VST index;
- the value as MPC sends it (0..1), followed by its meaning (`[n label]` for an option, `(= x unit)` otherwise);
- `was`: the value the parameter last had in the log.

The waveform's columns (`wf_`, `wb_`) and the text readouts' values are left out.

Use one SurgeXXL instance for the procedure. The log doesn't say which instance a line comes from.

## The procedure

Set up as follows:

1. Switch the log on.
2. Make a new project (or a new plugin track) with SurgeXXL, so that the instance is fresh.
3. Open the plugin's FILTER page.
4. Set the Q-Links to Screen mode, so that Q-Link 1 is Filter 1's Cutoff. It is the default on the Live III. The
   Force starts in Volume mode: switch it to Screen.
5. Make sure pad 1 plays the plugin's track.

Before each step, hit **pad 1**. Each pad hit starts a new MARK in the log. Wait about a second after each pad hit
and after each action. If you make a mistake, finish the procedure and note the step: the comparison shows it.

<!-- the table: python3 tools/hostlog_procedure.py (its STEPS) -->
| Step | Do (after hitting pad 1) |
|-----:|--------------------------|
| 1 | Drag Filter 1's Cutoff up by about a third |
| 2 | UNDO |
| 3 | REDO (SHIFT + UNDO) |
| 4 | Tap Serial 2 (the filter configuration, top left) |
| 5 | UNDO |
| 6 | REDO |
| 7 | Turn Q-Link 1 a little clockwise, an eighth of a turn or less (in Screen mode: Filter 1's Cutoff) |
| 8 | UNDO |
| 9 | REDO |
| 10 | Tap the triangle in the page's top right corner (pick mode opens) |
| 11 | Tap Filter 1's Keytrack (the bar: "Keytrack: no modulation") |
| 12 | Tap SOURCE and choose LFO 2 |
| 13 | Tap Balance (in BLOCK): routes LFO 2 to it |
| 14 | Tap Filter 1's Resonance: routes LFO 2 to it |
| 15 | UNDO (Resonance's routing goes) |
| 16 | UNDO (Balance's routing goes) |
| 17 | REDO |
| 18 | REDO |
| 19 | Tap CLEAR (the selected control's routing goes) |
| 20 | UNDO |
| 21 | REDO |
| 22 | Tap MORE (a panel opens under it) |
| 23 | Tap PAGE in that panel (the page's routings go) |
| 24 | UNDO |
| 25 | REDO |
| 26 | Tap DONE (pick mode closes) |
| 27 | UNDO |
| 28 | REDO |

When you're done, copy `host_events.log` from the device. Name it after the device and the date, for example
`force-2026-12-10.log`.

## Comparing

    python3 tools/hostlog_compare.py force.log live3.log
    python3 tools/hostlog_compare.py vm.log                  # one log, step by step

The tool prints the two headers, then one block per MARK: "the same", or a diff. Times and sequence numbers are
left out. A run of events for one parameter is folded into one line: `MPC>set f1_cutoff  23 times, first -> last
(was ...)`. A drag's values always differ between devices, so compare the shape: who sends what, in which order,
and what UNDO and REDO set. Use `--raw` to see every event, and `--session N` to pick a session other than the last.

When a run left out steps or had a stray pad hit, line it up with the procedure: `--skip-b 16,17` (B left out steps
16 and 17) or `--extra-b 5` (B's MARK 5 was a stray pad hit); `--skip-a` and `--extra-a` do the same for A.

## The virtual Live III

    python3 tools/hostlog_procedure.py --vm      # SurgeXXL open on its FILTER page, a fresh instance, log on

This runs the same steps through `../lab-tools/mpc.py`, using the panel server's pads and buttons and the
touchscreen. It saves a screenshot after each step (`hostlog_NN.png` in the lab's `out/run-acvg/`). Before step 1 it
selects the Q-Links' Screen mode (PROGRAM, then SCREEN: SCREEN pressed in Screen mode leaves it) and gives Q-Link 1
one click, because in the VM the first turn after the mode is chosen does nothing. It turns a Q-Link one count at a
time, as a real Q-Link sends them.

## Results, 2026-12-08: Force, Live III and the virtual Live III (MPC 3.10.1.12)

The logs are in `docs/host_events/`:

- `force-3.10.1-2026-12-08.log`: a Force, 32-bit armv7, kernel 6.18.44;
- `live3-3.10.1-2026-12-08.log`: a Live III, kernel 6.18.44. This run left out steps 16 and 17: compare it with
  `--skip-a 16,17` or `--skip-b 16,17`;
- `virtual-live3-3.10.1-2026-12-08.log`: the VM (`--vm`). The VM boots the lab's own kernel (6.12.60-mpclab) with
  the stock MPC software.

The three behave the same. Steps 11-28 (pick mode) are identical on all three: the same sets, the same engine
verdicts and the same reported values. Steps 1-10 differ only in the values of the drag and the Q-Link, which depend
on the finger. Before step 1, the logs differ in what each unit keeps of its own: the browser's options (MACROS) and
the wavetable library's numbering (each unit has its own third-party tables). In detail:

- **Drag (1-3).** MPC sent a set for each move (26 sets on the Force, 33 on the Live III, 30 in the VM). UNDO sent
  one set, with the value from before the drag. REDO sent one set, with the drag's last value. A drag is one UNDO
  step. The plugin reported nothing.
- **Option tap (4-6).** One set; the plugin reported the new value back. UNDO and REDO sent one set each, and the
  plugin reported each one back.
- **Q-Link (7-9).** A real Q-Link is continuous. Turned a little, it sent a stream of sets one count (1/128) apart:
  five on both devices. UNDO and REDO behaved as for the drag: the whole turn is one step.
- **Pick mode (10-28).** MPC recorded each tap as one UNDO step. The plugin's reports (the tap's rest, the marks,
  the bar) were never recorded as steps of their own. UNDO set the value the parameter had before the tap, and that
  value was the rest the plugin had *reported*. REDO set the value read *after* the tap (the reported rest), not the
  tapped value. Steps 15 and 16 show it: UNDO sent `Rest 2`, then `Rest`. Steps 17 and 18 show REDO sending
  `Rest 2`, then `None`. Because consecutive taps leave three different rests, each UNDO and REDO is told apart (the
  engine lines: `UNDO (steps n, redo m)`).
- **Opening and closing.** On a project's start and close, MPC set `scene` to B and back to A on all three.

So for this kind of question the virtual Live III can stand in for the devices. The Force's Gen1 hardware and 32-bit
build gave the same log as the Gen2 machines. The data wheel, which steps in counts, isn't in this procedure yet.
