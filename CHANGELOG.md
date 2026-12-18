# Changelog

## Unreleased
- **Step sequencer retriggers**: F and A under each step on STEP SEQ restart the Filter EG and the Amp EG as the step
  begins (Surge's trigger row, kept in patches before but not editable); for LFO 1-6, per LFO, MPC's UNDO takes a tap
  back.
- **Voice settings**: SETTINGS on PATCH opens the settings Surge has in its menus: the edited scene's mono note
  priority (Latest, Highest, Lowest, Legacy), mono envelopes (From Zero, Continue), poly repeated key (New Voice,
  Same Voice) and hard clip (+18 dBFS, 0 dBFS,
  Off), the output's hard clip, and MPE with its bend range (2 to 96 semitones; the instrument's, as in Surge).
- **MUTE** on the MOD page: a routing silenced without removing it (in the patch, as Surge's mute), undoable.
- **Copy / paste**: COPY / PASTE on OSC (the oscillator, with its modulation), ENV / LFO (the LFO), PATCH (the edited
  scene, all of it with its insert FX: A onto B for a layer) and FX (the slot, plus SWAP with the slot copied), as
  Surge's menus. PASTE is lit only for what was copied; the clipboard stays through a patch load. MPC's UNDO / REDO
  take a paste and SWAP back and forth (only what the paste changed; an effect's routings too).
- Fixed in Surge's engine: copying a wavetable (a scene or oscillator paste) read past a smaller table's end.
- **SAVE AS** on PATCH: the on-screen keyboard names the patch (the loaded one's name to start from), then its
  category (none: SurgeXXL), author (the one typed last time, kept in `author.conf`; the loaded patch's author is
  shown, not kept) and a one-line comment; the last DONE saves it to `Patches/<category>/<name>.fxp`, loads and
  browses to it. A name used there before replaces that patch (the keyboard's line says so first); no name saves
  nothing. SAVE still writes `SurgeXXL 001`, `002`...
- **Macro names**: a tap on a macro's name (PATCH, the pop-over's BROWSE and VOICE) renames it on the keyboard.
- **Tuning**: TUNING on PATCH opens Surge's tuning library (182 Scala scales, 14 keyboard mappings, and your own in
  `Tuning Library/`) in the pop-over, as the other browsers: SOURCE, TYPE (Scales, Linear Temperaments, Mappings),
  the files, the search. A scale selected retunes, a mapping remaps, once the selection rests; STANDARD is 12-TET on
  Concert C; REVERT puts the tuning back. As in Surge, the tuning is the instrument's: a patch load keeps it and the
  project's state has it.
- **SCENE row and CHARACTER on PATCH**: Surge's scene Octave and Pitch, VCA Gain, Velocity > VCA Gain and Keytrack
  Root Key, and the patch's Character (Warm / Neutral / Bright), which no page had (patches set them, as Harmonic
  Sweep's Octave -1 and Gain +2.11 dB). On PATCH's second Q-Link page; Pitch and Gain are modulation and LEARN
  targets in pick mode (Velocity > VCA Gain can't be modulated in Surge).
- **FX presets**: PRESETS on the FX page opens Surge's effect presets (the 291 factory ones in `data/fx_presets`
  and the user's `FX Presets` folder) in the pop-over, as the wavetable and LFO preset browsers: SOURCE, TYPE (the
  effects), PRESETS, the search, OPTIONS. It opens on the selected slot's effect (all presets for an empty slot); a
  preset selected loads into the slot once the selection rests, its effect type with it, as Surge's own FX menu loads
  one; REVERT takes the sound back. The slot's first eight parameters are under the lists, named for the effect. SAVE
  names the slot's effect on the keyboard and saves it to `FX Presets/<effect>/` as a user preset (Surge's `.srgfx`).
- **LEARN for the scene (A / B)**: in pick mode on the PATCH page, SCENE has a plate, which takes LEARN only (like the
  macro knobs: nothing routes to it; with a source picked it is hatched over, "The scene can't be modulated"). The
  learned CC switches the scene, 64 and up B, below A, as in Surge XT; the pages follow and MPC's SCENE (and the
  corner A / B) shows it. The CC goes in the state with the other learned CCs, CLEAR and CHANNEL work as for any
  control.
- **A / B on every page**: the scene the pages edit, one tap from any page, in the top left corner right of the
  pop-over's triangle (as PATCH's SCENE and the pop-over's VOICE; the same parameter, so it follows them). It sits on
  the page frame's top line like a panel's title; pick mode's bar covers it while pick mode is on. Not a Q-Link
  control (panel_art leaves it out of the Q-Link outlines: PATCH's SCENE / PLAY keeps its own).
- **Wavetables load off the audio thread**: a TABLE turn (Q-Link 8 on OSC, the wheel, < >, the browser) crackled, with
  peaks to 900 % on an MPC Live III, whatever the oscillator type: Surge reads and builds a queued table inside its audio
  processing, and a Q-Link turn queues one per event. The engine now has a loader thread: the table's name shows at
  once, the loader reads and builds it into a table of its own, and the audio thread swaps the built buffers in as a
  block starts (pointers, no copying). Only the last table chosen is loaded; one that arrives after another was chosen,
  or after a patch load, is dropped. `test/cpu_bench.cpp --wt-every 20` (a table every 20 blocks, with Altenberg's
  "Snare 2" playing 8 notes a second, on a Raspberry Pi 5): the worst block 450 % of its real time before, 27 % now.
- **Less audio-thread work after a change the engine reports** (a TABLE or TYPE step, a patch load, the waveform's
  sweep), in SurgeXXL's copy of the wrapper (`tools/wrap_chunk.py`, points 5 and 6) and the engine:
  - a changed `display_rev` made the wrapper read every parameter (~2170) in one audio block to report the values the
    engine moved: about 90 % of a block's time on a Raspberry Pi 5, several blocks' on a Force (?), once per 100 ms while
    TABLE turned. The re-read is now spread over the next blocks, 128 parameters a block (all reported within 50 ms);
  - each key the engine reports changed was found by comparing it with every parameter's key; now by a hash;
  - the engine's `changed()` scanned all ~2170 "back at rest" flags on each call (several calls a block); now only
    when one is set.
  `test/host_bench.c` (the whole plugin's processReplacing, a set every 40 blocks, Pi 5): TABLE's worst block about
  90 % before, 10 % now; a MIXER fader's 6 %, 4 % now; the mean of every block down by about a quarter. OSC TYPE's
  first block after a change is still about 90 % there: Surge's own switch of oscillator (a String's init, for one).
- **The Airwindows effects about ten times lighter on the 64-bit MPCs** (Live III, XL, One G2, Key G2): their code
  computes in `long double`, a 128-bit type with no hardware on aarch64, so every operation was a software routine.
  Altenberg's "Snare 2" (ToTape6 in G1) took 78 % of real time with 4-6 voices on a Raspberry Pi 5, 8 % now; with all
  FX off, 6 %. The Force's build is unchanged (`long double` is `double` on armv7). Surge change 6 in `src/VENDORED.md`.
- **`test/cpu_bench.cpp`**: one patch's CPU time per block (mean, 99th percentile, worst, each second), with a run of
  notes, a poly limit, the FX chain off (`--fx-off`) or a TABLE turn (`--wt-every N`). Built with the offline tests
  (`build/x86/cpu_bench build/stage "Snare 2" Altenberg`), not run by `run_tests.sh`. The display ticks (waveform, LFO
  view, MSEG, formula) cost about 0.5 of those 8 points. `test/host_bench.c`: the whole plugin (the wrapper too) around
  a parameter set, the worst block by blocks since the set (`cd build/stage/Synths/plugin; ./host_bench wt 40`).
- **Q-Links on option lists slowed down and made steady** (the button lists, the list fields, the switches): three
  Q-Link events per option (two on a list of more than 16: the filter, waveshaper and FX types, the mod sources), in
  one direction; a turn back starts the count over. Before, every event stepped an option, so a list ran on too fast,
  and in a quick turn, where MPC sends from its own running value rather than the value it read back, a move of half
  an option or more was taken as a direct set and could skip an option or land one back (reported on a Force). The
  framework can't count Q-Link events without making the data wheel take as many clicks, since MPC sends both as small
  moves; SurgeXXL's wrapper copy (`tools/wrap_chunk.py`, point 4) tells them apart by size: a Q-Link event is a whole
  number of 1/128 of the range from the value MPC read back (or, in a quick turn, from the value it sent last), and a
  data wheel click (or - / +) the read-back value put on a 0.01 grid, moved 0.01. The wheel now also steps one option
  per click on the long lists, where a turn back used to go on one the wrong way (the framework's `settle()` takes a
  click of under half an option for a continuing move: FILTER type, LP Legacy Ladder, wheel down, stayed). Taps,
  drags and automation work as before. Test: `test/qlink_test.c` (the LFO buttons, OSC type, waveshaper and filter
  types, a switch: slow turns, accelerated events, turns back, a quick turn from MPC's running value, the ends, the
  wheel before and after Q-Links, taps, a drag; 29 of its checks fail on the framework's stepping). The framework's
  own host test is built with one event per option (`SXXL_QL_TICKS=1`), which it expects. Checked on the virtual
  Live III: the wheel and - / + on the LFO buttons and the FILTER type, both ways (the host event log showed the grid:
  0.0909 read, 0.08 sent). Q-Link turns could not be checked there (its Q-Links don't reach a plugin): a Force test
  build is for that.
- **The data wheel and - / + step the button lists too**: OSC / TYPE, MIXER's ROUTEs, FM ROUTING, FILTER CONFIG, the
  EG modes, the LFO buttons and shapes (ENV / LFO and STEP SEQ), MSEG's loop and mode, the FX slots, SCENE, SCENE MODE,
  PLAY MODE. A tap on any button of the list gives the list MPC's focus (the buttons' `acceptsHWFocus`, with a Focus
  under each, `panel_art.seg_wheel`); the wheel or - / + then steps the option, one a click. The focused button has
  MPC's orange focus ring, drawn under the button (one over it would take its taps) and showing in a 3 px transparent
  rim round the button's picture (`seg_rim`: the button's component 3 px bigger all round, its picture as before in the
  middle; neighbours' touch areas overlap a few px at their edges). The ring stays on the button tapped while the
  wheel moves the selection, and goes when another control takes the focus. Not the pop-over's lists, nor pick mode's.
  Checked on the virtual Live III (LFO 3, then two wheel clicks to 5, - to 4, + + to 6; the ring round 3, gone after
  a tap on Rate, on 4 after a tap on 4).
- **LFO Rate SYNC** (ENV / LFO, right of Rate's name): the selected LFO's rate in note lengths at the host's tempo
  (Surge's Tempo Sync on the rate, which the desktop has in Rate's menu): whole, triplet and dotted lengths, shown as
  Surge shows them (1/4, 1/8 triplet...); the LFO view follows. Turning it on snaps the rate to the nearest length.
  Surge snaps a synced value to those lengths, up to 0.42 octave apart, while a Q-Link event or a data wheel click
  moves the rate 0.125 or 0.16 octave, which snapped straight back: a move that would now goes to the next length
  that way (`syncStep`, for every tempo-synced parameter: a patch's synced FX times too). Saved with the patch.
  Touch only (the LFO's Q-Link groups are full). Checked offline (`engine_test`: on, the display, Q-Link and wheel
  steps up and down, S-LFO 1 its own, off) and on the virtual Live III (1 Hz became 1/2 note at 120 BPM; the wheel
  went 1/4 dotted, 1/2 triplet, 1/4 note, a length a click).
- **Q-Link pages named for what they turn**, in MPC's page strip: the first by the page's own name (the strip shows
  it while another page is open), the others by their part of the screen: MIXER, MUTE / SOLO, SCENE; FILTER, BLOCK /
  CONFIG; ENV / LFO, LFO; FX, FX SLOTS; PATCH, SCENE / PLAY (were MIXER 1-3 ...). STEP SEQ's first is now STEP SEQ
  (was STEPS). 1 parameter more (2172). Checked on the virtual Live III: every name fits its tab, and a page's tab
  shows its own name while another page is open.
- **Q-Links regrouped, every page**: each four (1-4, 5-8, 9-12, 13-16, the boxes below) are now controls that sit
  together and belong together, in reading order, padded with empty knobs; before, many groups were spread over the
  page. The page's main controls stay first, and where a page has several Q-Link pages each is one part of the
  screen. OSC: Shape..Sub Mix; Sync..Unison Voices and TABLE; OSC, TYPE, Keytrack, Retrigger; Pitch, Octave (Pitch
  was 8, now 13). MIXER: the strips are now OSC 1-3, NOISE, RING 1x2, RING 2x3, PRE-FILTER (NOISE moved left of the
  rings), so MIXER 1 has the four sources' faders, then the rings' and PRE-FILTER, and the routes; MIXER 2 the mute
  and solo buttons, two strips a group; MIXER 3 the SCENE panel. FILTER: the two filters' sliders, each filter's type
  and sub-type; then BLOCK, CONFIG with the waveshaper, and FILTER 2's two switches (on Q-Links now). ENV / LFO: the
  envelopes on the first Q-Link page (faders, then mode and shapes), the LFO on the second (LFO, TRIGGER, UNIPOLAR,
  shape; Rate..Deform; the EG's two rows). STEP SEQ: LOOP, MSEG and FORMULA have the LFO buttons as a group of their
  own. FX: the EFFECT panel is now TYPE and ON over three rows of 4 knobs (were two rows of 6), FX 1's four groups;
  FX CHAIN moved to FX SLOTS as a list field under the slots (it is the chain's setting, not the effect's), so FX 2 is
  that panel: the slot and FX CHAIN, the sends, the returns. PATCH: the macros, then the VOICE knobs, whose rows are
  now Volume / Poly Limit / Portamento and Bend Up / Bend Down / Split Point (Volume and Bend Up swapped places), then
  the scene and play mode. MOD unchanged. Projects and patches are unaffected (MPC keeps parameters by number).
- **The data wheel steps the list fields** (FILTER 1 / 2 type, the waveshaper, LFO TRIGGER, the AMP and
  FILTER EG shapes, the MSEG's CURVE, the FX type, FX CHAIN: 13 fields). A tap on one gives it MPC's focus (its orange ring)
  and the wheel then steps its option, one a click; a tap or a push of the wheel opens the list, as before. This is
  the framework's popup `wheel=1` (the field's Data handle is the option itself, its list toggled through a second
  handle, "Open"), not tried on a device before. The MOD triangle, NEW and the MOD list's source fields stay as they
  were (their lists are grids with cells left out). Checked on the virtual Live III: a tap on TRIGGER rings it and
  opens its list, the wheel steps it with the list open or closed; FILTER 1's type went Off to LP Legacy Ladder in
  three clicks.
- **The Q-Link outline**: MPC draws a box with a "Q" in its top left corner round the controls the Q-Links turn,
  one box per column of four Q-Links, as Profit-5 and Mono-101 do (layout `qlink_bounds=column`). The framework
  sizes the boxes from layout.conf, which put ENV / LFO's TRIGGER and shapes in a box half the page high, so
  `panel_art.qlink_outlines` makes them again from each control's own box with its name and value (the page's
  control's: the pop-over's copy of it doesn't count). Checked on the virtual
  Live III: the box and its "Q" show, and QLINK_BANK moves it column by column (FILTER: FILTER 1's sliders, FILTER
  2's, then the types and BLOCK). MPC draws it over the patch browser pop-over too (the page's box, under it).
- **ENV / LFO: all 12 LFOs, and a picture of the selected one.** LFO 1-6 and S-LFO 1-6 (Surge's voice and scene
  LFOs; before, LFO 1-3 and S-LFO 1-3), as two groups of numbered buttons under "LFO" and "S-LFO", apart, the S-LFOs on
  a tinted plate; STEP SEQ's sub-pages have the 12 too (1-6, S1-S6). Under them, across the frame, the LFO view
  (`src/lfo_view.h`): the LFO as it plays from a note on, a private copy of it (Surge's display mode) run through its
  EG's delay, attack, hold and decay, a pattern (2 cycles, the step loop, the MSEG), then the release unless it is
  Forever, each of 242 columns (3 px) its lowest and highest output (a fast LFO under a slow EG: a band the EG's
  shape), drawn as the OSC page's waveform (two strips a column, 96 levels). Over it the EG (its level times the
  amplitude) as a pale, slightly see-through line, each column's piece joined to the one before (an alpha
  filmstrip, `panel_art.egline_strips`), mirrored below zero while the LFO goes there (bipolar, not the Envelope
  shape: `lv_mirror`). It is run again when the LFO changes, spread over host blocks (a formula slower: a Lua call
  each), its columns reported 16 a block. Then, left to right as an LFO is made:
  TRIGGER (now a list) and UNIPOLAR over the shapes (a 5 x 2 grid), the shape's Rate / Phase / Amplitude / Deform (a
  column of knobs, each name and value beside it), the EG it goes through last (its faders as before, 2 x 3). The
  layout came from brute-force searches (`tools/lfo_layouts.py`: random guillotine layouts of the controls' real
  footprints, scored). A state keeps the LFO as Surge's index (100 + it: a state from before, with 0-5, still means
  LFO 1-3 / S-LFO 1-3). Checked offline (`engine_test`: the view draws a sine in every column and follows the shape,
  the EG line through an attack, its reports per block, the 12 LFOs, the state's LFO and an old state's) and on the
  virtual Live III (the view follows a shape tap, an Attack drag and S-LFO 4; the TRIGGER list; STEP SEQ shows the
  same LFO). 727 parameters more (2171).
- **The FORMULA view** (STEP SEQ's FORMULA sub-page): the selected LFO's Lua formula, read only. 10 lines at a time,
  each with its number; a long line wraps at 62 bytes (the most a readout hands MPC: the wrapper's `PARAM_TEXT_MAX`),
  the rest indented and unnumbered. MPC strips a readout's leading spaces, so the code's indent is sent as no-break
  spaces (2 bytes each: an indented line wraps that much sooner). A drag on the text scrolls it with the finger, the
  data wheel a line a click, UP / DOWN a page; "Lines a-b of n" says where it is. SCROLL (Q-Link 1; 0..999 with
  `nudge_pct`, so a click is a line) is reported back whenever the view moves, so a turn past the end comes straight
  back. The info line says whether the LFO plays it (Surge gives every LFO the default formula, so one that plays
  something else still shows that). Q-Links: Scroll, LFO. Checked offline (`engine_test`: the tutorials, the
  wrapping, the indent, DOWN / UP, SCROLL and its report, a drag) and on the virtual Live III (the code and its
  indent, DOWN, a drag, the wheel). SCROLL's Q-Link there is not checked: the lab's Q-Link turns stopped reaching MPC
  on every page after its restarts (touches, buttons and taps still did). 27 parameters more (1444).
- **The MSEG editor** (STEP SEQ's MSEG sub-page, `src/mseg_edit.h`): the selected LFO's MSEG, drawn as Surge plays it
  (100 columns of two 120 px bands, above and below zero: MPC's 16384 px image limit), with a mark under each point
  (orange: the selected one). A tap on the curve selects the nearest point (again: the next one under the finger), a
  vertical drag moves it, the data wheel steps through the points; POINT (and < >), VALUE, TIME (LFO mode: the
  segment's share of the cycle, its neighbour taking the rest; Envelope mode: its length, up to 8 cycles), BEND (Surge's
  control point), CURVE (Surge's 12 segment types), ADD (splits the selected segment at its middle, on the curve), DELETE
  (the selected point; not the first), LOOP (once, loop, gated) and MODE (LFO, Envelope). The info line says whether the
  LFO plays it. Q-Links on the sub-page: Point, Value, Time, Bend, Curve, Loop, Mode, LFO. Surge's patch keeps an MSEG
  only while its LFO's shape is MSEG, so the state keeps every LFO's MSEG too (`MSEGS`, as the steps). The curve's
  columns are reported 16 a block (the wrapper looks each report up by name). Checked offline (`engine_test`: ADD,
  DELETE, TIME, a strip's tap, the reports per block, the state) and on the virtual Live III (a tap, a drag, the
  wheel, ADD, DELETE, CURVE, a Q-Link). 533 parameters more (1417).
- **STEP SEQ has sub-pages: STEPS, LOOP, MSEG, FORMULA** (as MPC's Keygroup editor: a tap on the page's tab steps
  through them, each its own screen and its own Q-Links). STEPS and LOOP show the step sequencer (STEPS: the 16 steps
  on the Q-Links; LOOP: Loop Start, Loop End and the LFO); MSEG and FORMULA are placeholders for their editors, with
  the LFO on Q-Link 1. The LFO buttons are on all four. Built with the framework's `banks=` (layout.conf), now drawn per
  sub-page by `tools/panel_art.py` (`panel.SUBPAGES`, `panel.on()`); checked on the virtual Live III (2026-12-11):
  the tab cycles the four, the LFO picked on one shows on the others, each sub-page's Q-Link 1 turns its own control.
- **ENV / LFO: a narrower ENVELOPES panel**, the LFO frame 148 px wider (772): the A / D / S / R sliders 72 px apart,
  DIGITAL / ANALOG smaller, and each curve shape a list (A / D / R popups: Convex / Linear / Concave, Linear /
  Quadratic / Cubic) in place of a knob with its value beside it. The LFO's controls are spread over the wider frame.
- **PRESET with no control; MORE always in pick mode.** MORE shows all through pick mode. Its buttons are always
  there, dimmed while they would do nothing (`mod_can_ctl`, `mod_can_page`, `mod_can_src`, `mod_can_cc`,
  `mod_can_learn`), the texts beside them saying why. PRESET (on the bar in its slot, or in MORE) works with no control selected: into the
  picked source if it is an LFO, else the first free LFO ("into LFO 1 (new) > a control you tap"); at the first load
  that LFO becomes the picked source ("LFO 1: tap a control"), which a tap on a control routes; REVERT puts the source
  back. "Tap a control first" is gone.
- **The MOD list's pending row.** While pick mode has a source and no control (NEW, or SOURCE with nothing
  selected), the MOD list's first row is the routing a tap will make: "+", its source (a list: another source), "tap
  a control", no depth (`ml_pending`); selected as it appears, and the routing made is selected after the tap. CLEAR
  on it ends pick mode. The MOD page's bar has its own prompt (`mod_bar_ml`: "LFO 2: tap a control on another
  page"); the list's info line no longer repeats pick mode's prompt.
- **CLEAR with a source picked** (the bar's, MORE's, the MOD list's) leaves no control selected once its routing is
  gone: "LFO 1: tap a control" again, with the pending row (before, the control stayed selected, unseen from another
  page, under that same prompt).
- **Pick mode and the pop-overs exclude each other.** Either corner triangle in pick mode is DONE (the modulator
  preset browser, pick mode's own pop-over, closes with it); the MOD triangle over the VOICE / PATCH pop-over or the
  wavetable browser closes it and starts pick mode; opening the wavetable browser ends pick mode. Pick mode no longer
  goes on unseen under a pop-over. The MOD page shows pick mode's bar too (without SOURCE: NEW is its source list), so
  NEW's pick mode is visible there. `tools/ui_explore.py` checks it (docs/ui/as-is.md: hidden, invisible).
- **Modulator presets: PRESET.** Pick mode loads Surge's modulator presets (`data/modulator_presets`: Envelope,
  Formula, LFO, MSEG, Step Seq, 100 in all, and the user's `Modulator Presets`) into an LFO for the selected control
  (`mod_preset`): into the selected routing's LFO, or, when the selected entry is not an LFO's routing, into the first
  LFO with no routings (LFO 1-3, S-LFO 1-3, LFO 4-6, S-LFO 4-6), routed to the control at 25 % at the first load. The
  browser is the pop-over's new view **Mods** (`vp_view`): the patch browser's lists, pads, wheel, drag, search and
  REVERT on a third catalog (Surge's `ModulatorPreset`: SOURCE Factory / User, TYPE the top folder, the folder under it
  in each row's info), TYPE opening on the LFO's kind. A preset loads once the selection rests; REVERT takes back the
  sound and the routing PRESET made. The header says where it loads (`mp_target`: "into LFO 1 (new) > Filter 1
  Cutoff"); a box under SOURCE (`mp_info`, `mp_info_2..4`) what it changes ("LFO 2 also modulates Osc 1 Pitch: they
  change too"); under the lists the LFO's eight knobs (`mp_knobs`: for an LFO the ENV / LFO page shows, which it
  selects). Presets for an MSEG or a formula load and play without an editor for them yet. The bar's slot is LEARN or
  PRESET (`mod_bar_slot`, `browser.conf` `bar_button`): MORE's last row has the other (`mod_learn_more`,
  `mod_preset_more`) and the **ON BAR** switch; MORE is 60 px wider. `docs/img/mod-preset.gif` shows it.
- **LEARN: a MIDI controller's knob for any control or macro.** Pick mode's bar has **LEARN** (`mod_learn_cc`, shown
  while a control is selected: `mod_tgt`): tap it and move a knob or fader on a MIDI controller, and its CC sets the
  selected control from then on (Surge's own MIDI learn, `learn_param_from_cc`, with the channel it came on; LEARN
  again, or any other tap, cancels). A CC Surge keeps for itself (0, 6, 32, 38, 64, 74, 98-101, 120, 123) is refused
  and the bar says so. The PATCH page's macro knobs have plates too (`mod_pick`'s options and the marks
  `mm_macro_<k>` extended): selected, LEARN gives a macro a CC (`learn_macro_from_cc`), so a CC can modulate through a
  routed macro; with a source active they are hatched over (a macro can't be modulated). A learned CC shows as an
  amber **CC** tag at the control's top left (`mcc_<key>`, in and out of pick mode; the macros have Surge's CCs
  41-48 from the start), and is the last of the entries a tap on the control's plate steps through ("CC 21 sets
  Filter 1 Cutoff 2/2", "sets" where a routing has ">": a CC sets the value itself, and MPC sees it): with it
  selected, **CLEAR** (now shown by `mod_clr`) forgets it and DEPTH is dimmed. MORE's panel has a **MIDI CC** part,
  the selected control's CC and channel beside it (`mod_n_cc`): **CLEAR** (`mod_forget_cc`) forgets it, **CHANNEL**
  (`mod_cc_chan`, `mod_n_chan`) steps the channel it answers, Omni, 1 ... 16. LEARN, CLEAR and CHANNEL are UNDO steps
  (each step keeps the CC mapping before and after it; a learn's step ends when the CC arrives). A CC that moves a
  learned control or a macro is reported to MPC, so its knob on the screen follows. The mapping is saved with the
  MPC project (Surge's DAW extra state, filled before each save and read back after a restore) and survives a patch
  load. The triangle selects the control last moved on its page (MPC tells a plugin nothing when a tap only focuses
  a control, checked on the virtual Live III, but a drag, the data wheel or a Q-Link reaches it). The bar now starts
  at x 62 (it covers FILTER's config buttons while pick mode is on) to make room. MORE is also shown when no routing
  exists but a control is selected. The framework's fixed CC 20-35 -> OSC page Q-Links mapping is off (vst.json
  `"cc": false`): it took those CCs before Surge could learn them. `docs/img/mod-learn.gif` shows it
  (`tools/screenshots.py mod`; shot_host has a `cc N V` command).
- **A host event log, off by default.** `log.conf` in the user folder (made on first run) switches it on:
  `host_events = on`. Then `host_events.log` there records what MPC sets, what the plugin reports back, the values MPC
  reads that differ, the engine's verdict on each pick mode tap (tap, UNDO, REDO, echo), and each pad hit as a
  numbered MARK. With it, a written procedure (docs/HOST_EVENTS.md, `tools/hostlog_procedure.py`; `--vm` runs it on
  the virtual Live III) can be compared across a Force, a Live III and the VM (`tools/hostlog_compare.py`). Its header
  names the device model, MPC and OS versions, and whether it ran in the QEMU lab. It holds no serial numbers,
  network addresses, host names, file paths, or patch and file names. The engine's `undo:` lines left surgexxl.log for it.
  First result (docs/HOST_EVENTS.md, logs in docs/host_events/): a Force, a Live III and the virtual Live III treat
  UNDO and REDO the same way, so the VM can answer such questions.
- **REDO of pick mode's taps works.** MPC's REDO sets the value the plugin reported after the tap (its rest), not the
  tap's value (seen on the virtual Live III), so REDO of a source pick, a plate or a button did nothing. The taps now
  rest at three values in turn (a trigger's 0, 0.25, 0.4; a list's and `mod_pick`'s option 0 and two `Rest` options at
  the end), and each step keeps the rest before and after it: the one before is its UNDO, the one after its REDO. (With
  two, after two taps of the same parameter the UNDO of the first and the REDO of the second were the same value.)
- **Pick mode starts from the control.** The MOD triangle (now `mod_start`, `mod_start_<t>`) starts pick mode with no
  source instead of opening the source list. A tap on a plate selects the control (green frame): a modulated one shows
  its routing on the bar ("LFO 1 > Filter 1 Cutoff 1/2"), and each further tap on it steps to its next routing; one
  with none says so and nothing is made. The source list is now the bar's **SOURCE**: a pick routes the source to the
  selected control and stays picked, so taps on other controls route it as before; the triangle again starts over.
  **CL.ALL** is **MORE** (`mod_clear_all`): a panel drops down from the bar with **CONTROL** (`mod_clear_ctl`: the
  selected control's routings), **PAGE** (the page's; the picked source's only, if one is picked), **SOURCE** (the
  source's on every page) and **CANCEL**, each with what it would remove (`mod_n_ctl`, `mod_n_page`, `mod_n_src`).
  Every tap is still a step of MPC's UNDO. The bar is 64 px wider. NEW on the MOD page starts pick mode with its
  source picked, as before. (step 1 of in-page modulation rework; LEARN and modulator presets follow.)
- **A wavetable browser on the OSC page.** BROWSE WAVETABLES (in place of `<` `>`, `< FOLDER`, `FOLDER >` and
  RESCAN, which stay parameters) opens the pop-over's new view Tables over the OSC page, for the selected oscillator:
  SOURCE (All, Factory, User, the third-party authors), FOLDER (All and the source's folders) and the TABLES, seven
  rows each, with everything the patch browser has (touch, data wheel and its frame, drag and glide, scroll bars,
  UP / DOWN, the search with the keyboard, grouping by source, the source and folder on each row, OPTIONS, REVERT). A
  table selected loads into the oscillator once the selection rests (an oscillator of a type that plays no table
  becomes a Wavetable one); otherwise the list lights the oscillator's own table, so it follows OSC 1 / 2 / 3 (in the
  header) and a patch load. Right of the lists, the table's name, folder and live waveform; along the bottom, the
  oscillator's seven parameters (named for its type, `osc_pname_<n>`) and Pitch as knobs: the OSC page's first eight
  Q-Links, so a Q-Link turned while browsing changes the waveform shown. RESCAN is in its header. The triangle in the
  corner shows the VOICE / PATCH pop-over (also on another page, where the wavetable browser isn't drawn); CLOSE
  closes it.
  - *The data wheel on the OSC page.* The wavetable's name and folder are touch pads (`wt_tap`, `wt_cat_tap` on
    `wt_nav`, with MPC's focus ring): after a touch the wheel (and +/-) steps one table or one folder, a drag steps one
    every 40 px (`WT_DRAG_STEPS`, `WT_DRAG_PX`), and a push of the wheel (`wt_push`) opens the browser. Only while the
    oscillator plays a table (its name and folder are shown).
  - *One browser, two catalogs.* The engine's browser state is now per catalog (`Cat`: patches, wavetables), and the
    Tables view places the patch browser's own parameters (rows, pads, scroll bars, `pb_nav`, the search) again on the
    OSC page, so a list, a drag or a search works the same in both. `tools/panel.py` `wb_view()` lays it out,
    `tools/panel_art.py` `list_parts()` makes either view's pads, frames and boxes; a control placed twice now gets
    its own definition per view (`sx_wb_...`), and a key that is a slider on the page and a knob in the pop-over is
    matched by kind (the strip's knobs had taken the page's sliders' places).
  - REVERT keeps the oscillator, LFO and FX slot shown (it had put back the ones selected when the sound was kept).
  - New parameters (appended): `wt_browse`, `wt_nav`, `wt_tap`, `wt_cat_tap`, `wt_push`, `osc_pname_1`..`7`.
    Changed (not released yet): `vp_view` has Tables, `vp_shown` is the patch pop-over's (Off over the wavetable
    browser). `tools/screenshots.py tables` renders `docs/img/wavetables.png`.
  - To check on a device: that the name and folder pads show MPC's focus ring and that the wheel and +/- step them; a
    push of the wheel on them; a drag on the name; the Q-Links turning the strip's knobs while the browser is open; the
    browser's lists as BROWSE's (a drag, the wheel's frame).
- **Less RAM on Gen2 MPCs (MPC OS 3.x: Live III, XL, One / Key G2), and the leftovers of earlier MPC sessions
  cleaned up.** Gen2 MPC decodes every image of a plugin's skin into a RAM disk (`/var/volatile/tmp/filmstrips`, one
  raw file per PNG, 3 or 4 bytes a pixel) at each load and never deletes those files; those of an MPC app that has since
  been restarted stay until a reboot (measured on a virtual MPC Live III, MPC OS 3.10.1, 2026-12-06; Gen1, the Force,
  keeps no such files). Two changes:
  - *The skin's images are shared.* Three quarters of what MPC decoded for SurgeXXL were pixel-identical copies under
    different file names (each control's filmstrip cut from its own page's background, the pop-over's controls on every
    page, the same switch on several pages). `panel_art` now writes each distinct image once and points every use at
    it: 1047 images instead of 3446, 111 MB decoded instead of 422 MB, the skin folder 26 MB.
  - *The plugin deletes what earlier MPC sessions left.* On loading in MPC on a 64-bit device, a background thread
    deletes the `temp_*.img` files in that folder that are older than the running MPC process and that no process has
    open or mapped (the files of the app that is running are kept; `src/filmstrip_purge.h`, the same rule as
    lichthaus/mpc-vst-mem-purge). `surgexxl.log` says how much it freed. Unlike mem-purge, it doesn't raise MPC's
    memory limit (which MPC sets from the free RAM at its start); it only frees the RAM disk for the next start.
- **The patch browser reworked after its first uses on devices (Force and MPC Live III)**.
  - *The data wheel's column is framed.* The rows and the column titles are touch pads that all give the wheel the same
    parameter (`pb_nav`), and the engine steps the column touched last: SOURCE, TYPE or PATCHES has an orange frame
    (`pb_focus`; none until a pad is touched after opening). A tap on a column's title (SOURCE, TYPE, PATCHES) gives it
    the wheel without changing anything; a tap on a row still selects it. A push of the wheel hands it from SOURCE to
    TYPE to PATCHES, and on PATCHES loads the selected patch at once. The macros on BROWSE no longer take the wheel
    (VOICE's still do), so tapping one leaves the wheel on the browser.
  - *Drag to scroll.* A finger dragging over a column's rows scrolls them; the row its touch selected is taken back. The
    engine tells a drag from the wheel by time: `pb_nav` moving within 0.5 s of a pad's touch is the finger. Measured on
    a virtual MPC Live III (MPC OS 3.10.1, `../virtual-mpc-gen2`, 2026-12-06): MPC turns a knob over its whole 0..1 in
    the knob's own height of finger travel (a 51 px row pad: 51 px, so a drag from the middle stopped after ~25 px: the
    "one row per drag" seen on the Force), and takes no value from the plugin while the finger is down (a reset to
    the middle mid-drag is ignored; it is taken once the finger is up). So each pad's knob is now 20 rows (1100 px)
    tall, centred on its row (`PB_DRAG_ROWS`; a touch still lands on the row's own pad): a drag has ~550 px of room
    either way, and the rows follow the finger 1:1. Once it has had no move for 80 ms, `pb_nav` goes back to the
    middle and a fast drag glides on (slowing down, time constant 0.5 s) until a touch, the wheel or the scroll bar
    stops it. `drag_speed`, `drag_speed_up` and `glide` in `browser.conf` tune it; `log_moves = on` logs every move
    MPC sends. Each drag is logged to `surgexxl.log` (its moves, `pb_nav`'s range, rows, glide speed).
  - *Scroll bars.* Each column has a narrow scroll bar right of its rows, its thumb as long as the share of the list
    shown and where those rows are (two filmstrips: the thumb's end, `pb<x>_bar_end`, and over it the thumb's top,
    `pb<x>_bar`, which is dragged: the bar's height is its range, so the thumb follows the finger). The end film was
    first drawn over the top one, which took every touch (also with `ignoreMousePresses`), so the bar could not be
    dragged (found on the virtual Live III). UP / DOWN stay.
  - *Group by source.* With SOURCE All and a TYPE (or a search), the patches are grouped by source: each source's under
    a title row ("A.Liv   12") in a box (`pbp_kind_<r>`, `pbp_head_<r>`); the wheel steps over the titles. Not with
    SOURCE All, TYPE All and no search (the groups would be the SOURCE list again).
  - *Which Clarinet.* Each patch row shows, right of its name, what the lists don't say: its source (when SOURCE is All
    and the list isn't grouped) and its type (when TYPE is All) (`pbp_info_<r>`).
  - *Search, with an on-screen keyboard.* The SEARCH field over the patch list opens a keyboard over BROWSE (`vp_view`
    Keys: digits, letters, `- ' & , . _`, SHIFT for one capital or CAPS, DEL, CLEAR, SPACE, DONE; `kb_key`, `kb_text`,
    `kb_info`, `kb_shift`). The list follows the typing ("13 patches found"): every word typed must be in the patch's
    name, upper or lower case alike, within the selected source and type. X clears it. The keyboard is written to be
    used again for SAVE AS and the patch's name and notes.
  - *OPTIONS* in the header opens a panel with *Group the patches by source*, *Source and type on each patch* and
    *Macro knobs under the lists* (all on at first), kept for every instance in the user folder's `browser.conf`.
    Without the macro knobs each list shows 9 rows instead of 7 (`pb_macros`; rows 8 and 9 are new parameters at the
    end of the list, `pb<x>_8/9`, `pb<x>_tap_8/9`, `pbp_kind/head/info_8/9`; `pb<x>_sel` has options up to 9).
  - The chosen TYPE stays chosen while SOURCE changes, wherever the source has it (stepping SOURCE with the wheel
    through a source without Leads lost Leads). The patch count beside the search is the number of patches ("131").
  - New parameters (appended): `pb_nav`, `pb_push`, `pb_focus`, per column `pb<x>_tap_1`..`7`, `pb<x>_head`,
    `pb<x>_bar`, per patch row `pbp_kind_<r>`, `pbp_head_<r>`, `pbp_info_<r>`, `pb_find`, `pb_find_state`,
    `pb_find_open`, `pb_find_clear`, `pb_opts_tap`, `pb_opts`, `pb_group`, `pb_info`, `kb_key`, `kb_text`, `kb_info`,
    `kb_shift`, `pb<x>_bar_end`. Changed (not released yet): `vp_view` has Keys, `pb<x>_sel` is the lit row only (the
    engine's; the rows are no longer its radio buttons). `tools/panel_art.py` `vp_pads()` makes the pads, the scroll
    bars and the pictures the engine shows, once for every page. `tools/screenshots.py popover` and `browse` show the
    grouping, the frame, the keyboard and a search.
  - To check on a device: that a pad's touch (a film knob whose Mouse Down is a Toggle Switch on its `Tap` handle)
    sends its trigger and still lets MPC turn it by dragging and by the wheel; that a drag scrolls with the finger on the
    Force too (the knob-height rule was measured on the virtual Live III; the `drag:` lines in `surgexxl.log` show what
    MPC sent); that a drag on the scroll bar's thumb scrolls (it doesn't take
    the focus); a push of the wheel on a pad (Enter Pressed, `Push` handle); that a touch on a BROWSE macro leaves the
    wheel on the browser.
- **The VOICE / PATCH pop-over, from every page.** An orange triangle in the top left corner of every page opens a
  pop-over over the whole page (the triangle or CLOSE closes it). Its header has two tabs, the loaded patch's name,
  REVERT and CLOSE; the 8 macros (the patch's names for them, knob, value) are along the bottom of both sub-pages.
  **BROWSE** is a patch browser in three lists, seven rows each: SOURCE (All, Factory, User, and each of the 32
  third-party authors), TYPE (All, then the types that source has, from Surge's patch folders: Basses, Leads, Pads...)
  and the patches of that source and type, with "22-28 / 65" and UP / DOWN per list. It opens on the loaded patch's
  source and type. A tap on a patch selects it and loads it once the selection has rested 0.3 s; the data wheel steps
  through a list after a tap on one of its rows, past the rows shown too (they scroll), and loads only where it stops.
  REVERT puts back the sound from before the first patch loaded since the pop-over opened. **VOICE** has the edited
  scene (A / B), Scene Mode, Split Point, Play Mode, Poly Limit, Portamento, Bend Up / Down, Volume and PANIC. The
  PATCH page stays as it was. The pop-over stays open over the next page (the plugin can't tell a page change), and the
  page's Q-Links stay the page's: MPC binds them when the instance is inserted (TODO: a MACROS Q-Link page). New
  parameters (appended): `vp_open`, `vp_close`, `vp_page`, `vp_view`, `vp_shown`, `vp_back`, `vp_revert`, per list
  `pbs_`/`pbt_`/`pbp_<row>`, `_sel`, `_up`, `_dn`, and `pb_pos`. `tools/panel.py` `vp_corner()` puts it on every page;
  `tools/panel_art.py` draws its two pictures once and shares its controls' images and definitions between the pages,
  and tells a key on the page from the same key in the pop-over (PATCH's macros, scene, play mode) by layout order.
  `tools/screenshots.py popover` renders `docs/img/popover.png`, and `browse` `docs/img/popover.gif`: the browser used
  step by step as `mod`'s storyboards (a type and a patch tapped, the data wheel stepping past the rows, REVERT, VOICE,
  CLOSE; a ring for the wheel, an orange caption bar). REVERT also puts back the browser's selection from before the
  browsing (it kept the first patch tried lit, beside the reverted sound); SOURCE and TYPE stay where you browsed. Not yet tried on a device: whether a tap on a browser
  row gives it the data wheel (the rows are radio buttons that take MPC's focus).
- **Formula LFO patches no longer crash an aarch64 build.** Surge's LuaJIT CMake didn't pass DynASM the byte order, so
  LuaJIT's aarch64 interpreter decoded every bytecode's operands as big-endian and crashed in the first Formula LFO:
  the offline tests on an aarch64 machine every time, and the 64-bit MPCs' build (`build/arm64`) as well. The Force's
  32-bit ARM interpreter doesn't depend on it. Fixed as LuaJIT's own Makefile does it (src/VENDORED.md, change 5).
  The generated interpreter (`lj_vm.S`) now also depends on that flag: in a cross build it didn't, so `build/arm64`
  kept the old interpreter and a Live III still crashed on loading a Formula LFO patch. `test/run_tests.sh arm64` runs
  the 64-bit device binary's tests (natively on an aarch64 machine, else under qemu-aarch64); `--patches all` loads
  every patch without a crash.
- **The offline tests after the patch loads start from Init.** They ran on whatever patch the load tests' stride left
  loaded, and failed after `--patches 10` (that patch's own routings and sound).
- **The README shows pick mode step by step.** `tools/screenshots.py mod` renders two animations from the plugin, with
  a caption per step and a white circle where the finger taps: `docs/img/mod-pick.gif` (routing LFO 1 to Pitch and
  Shape from the OSC page, DEPTH, DONE) and `docs/img/mod-edit.gif` (on FILTER: LFO 1 picked again, a routing selected
  and turned negative, CLEAR, CL.ALL's question, THIS PAGE). `pages.png` now has a dozen routings besides the patch's
  (`MOCK_MODS`, made through pick mode as a hand would), so the pages show their blue dots and MOD a full list.
- **The MOD list is in page order.** Surge numbers its global and FX parameters first, so a list sorted by parameter
  number started with FX and Portamento; it is now sorted by Surge's control group (oscillators, mixer, filters,
  envelopes, LFOs, FX, then PATCH's), then parameter.
- **The MOD page is a modulation list.** Routings are now made from the pages themselves, so MOD lists the edited
  scene's routings, like the desktop Surge XT's list, seven rows at a time, sorted by target (page order), then source.
  Each row: its number, SOURCE (an option field that opens the source list; a pick re-routes the row at the same depth
  and target, and is refused with a message if that source can't modulate the target or already does), TARGET (a tap
  selects the row: an orange frame), and DEPTH as a horizontal slider (-100..+100 %, blue from the centre, value beside
  it; a double tap: 0). Touching a row's source or depth selects it too. Under the rows: NEW (the source list; a pick
  starts pick mode, and the target is tapped on its page), CLEAR (the selected row), CLEAR ALL (asks: YES / CANCEL),
  a line saying what was done (or pick mode's prompt), and UP / DOWN with "1-7 / 16". The Q-Links are the seven rows'
  depths. A source change, CLEAR, CLEAR ALL and its answers are steps of MPC's UNDO, as pick mode's taps. The SCENE
  buttons, ROUTING, LEARN and the old single-routing view are gone from MOD (SCENE is still on PATCH). New parameters
  (appended): `mod_pick_src_5` (NEW's list), per row `ml_row_<r>`, `ml_num_<r>`, `ml_src_<r>`, `ml_tgt_<r>`,
  `ml_depth_<r>`, and `ml_sel`, `ml_up`, `ml_down`, `ml_pos`, `ml_info`, `ml_clear`, `ml_clear_all`, `ml_ask`, `ml_yes`,
  `ml_no`; the old MOD parameters stay (append-only) but aren't on a page. `tools/panel_art.py` draws the new
  horizontal slider (`hslider`), the row selection (a `seg` with `look="select"`), a popup drawn as a button
  (`face=`) and option fields that hide with their row (`field="row"`).
- **Modulation from every page, without going to MOD.** An orange triangle in the top right corner of every page with
  something to modulate (OSC, MIXER, FILTER, ENV / LFO, FX, PATCH) opens every modulation source, in large cells
  grouped as MIDI, macros, envelopes, voice LFOs, scene LFOs, random/MPE and CC/keys. A blue dot on a source's cell says
  it modulates something on this page, a blue ring that it modulates something on other pages only. Picking one puts
  the page in pick mode: a bar across the top says "LFO 2: tap a control", and every control the source could modulate
  gets a blue tap plate; one it can't modulate (an FX parameter from a voice LFO, a slot the oscillator type doesn't
  use) is hatched over instead, and a tap there does nothing. A tap on a plate makes the routing at 25 % (or selects it,
  if it is there already) and lights the plate for a moment; the selected routing's control keeps a green frame. On the
  bar, DEPTH sets its depth and polarity and CLEAR removes it; both are dimmed until a routing is selected. CL.ALL asks
  whether to remove the source's routings on this page or on all pages (the bar counts both, "2 on FILTER, 3 in all"),
  or CANCEL. DONE, apart at the right, ends pick mode. Pick mode can route several targets in a row, on several pages,
  and the source being edited has a green outline in the list; picking it, or any source in use, again starts over with
  nothing selected. The plates take the tap, so the control's own value never moves, and the Q-Links still turn the
  controls. Every modulated control has a blue dot, also outside pick mode, and the picked source's targets a green one.
  The bar is 70 px tall with a 60 px DEPTH knob, and starts at x 176, left of FILTER's Drive. In pick mode it covers
  some controls that aren't targets (ENV / LFO's LFO buttons, FX's slot buttons, MIXER's fader names) and takes the
  taps there. One description (`tools/panel.py` `mod_corner()`) builds the triangle and the bar on every page, and the
  build fails if they would cover a modulation target. The engine reports the marks with the rest of the page (`mm_<key>`, one per control
  showing a continuous Surge parameter; `msrc_<n>`, one per source); each page's list is a parameter of its own
  (`mod_pick_src`, `mod_pick_src_<page>`), and the engine learns which list is open from mpc-vst-plugins' new
  `mpc_engine_popup()`. Tried on a Force (2026-12-01/02, the OSC page): a marked source couldn't be picked (the mark, a
  picture over the cell, took the tap), now each marked cell is a button of its own.
- **DEPTH can go through 0.** Surge deletes a routing whose depth is set to exactly 0, so DEPTH turned to 0 (the data
  wheel, MPC's value overlay) lost the routing and its selection, and the overlay could never reach a negative depth
  (seen on a Force, 2026-12-02). 0 now keeps the routing at a silent +0.0 %; only CLEAR removes one. On MOD too.
- **The data wheel shows what it turns, and only turns knobs, sliders, faders and option fields.** A tap gives MPC's
  focus to a control, which the data wheel then turns, but the skin's focus ring was transparent (the framework's spans
  the whole slot, NOTES), and every button took the focus too: on a Force (2026-12-02) a push of the wheel after a tap
  on the MOD triangle opened the list again, which the wheel can't step through. Now an orange ring around the
  control's own art shows the focus (under the control, just outside its art: on top, it took the touches, and a
  focused knob could not be dragged again, a Force, 2026-12-03), and buttons, the MOD triangle and the pick mode bar's buttons never take it, so a
  tap on CLEAR or DONE leaves the wheel on DEPTH and a wheel turn never fires a button (`tools/panel_art.py`
  `FOCUS_RING`).
- **The Force's UNDO takes back pick mode's taps and a double-tap reset.** MPC's UNDO puts back what a tap or a Q-Link
  changed, but not what the plugin changes itself (seen on a Force, 2026-12-02: UNDO of a double-tap reset left the
  value at its default). Every tap in pick mode (a source, a plate, CLEAR, CL.ALL and its answers, DONE) is now a step
  the plugin can take back: one UNDO brings an accidental CL.ALL's routings back, with the question and the selection as
  they were, and REDO does it again. DEPTH was MPC's own already. The wrapper does the same for a double-tap reset:
  UNDO brings the value from before it back. On a Force (2026-12-02) UNDO did not remove a routing at first: the
  log of every set of a pick mode parameter (`surgexxl.log`, "undo:" lines, kept) showed that MPC sent nothing, as the
  plugin had reported each tap back at 0, the value UNDO would set. Now each tap leaves its button, list or plate at the
  other of two rests (0 and 0.25; a list or plate 0 and a last option with no cell), so UNDO always has a change to
  send; the wrapper's double-tap reset does the same. The pick mode buttons send one 1 per tap (the framework's Toggle
  Switch action sent a second one, a second UNDO step). UNDO of routings works on a Force (2026-12-02). The extra
  option first made every other tap on a plate pick the next control (the plates' button group was still one short,
  so MPC sent a value between two options); the build now checks every radio button group against its parameter.
- **Double tap a knob or slider to reset it**, to Surge's own default for that parameter (the one Surge's double click
  and a DAW's reset use): a cutoff, a level, an envelope stage, an FX parameter. MPC's value overlay, which a double
  tap opened until now, still opens with Enter; the wavetable, patch and mod routing numbers keep it on
  a double tap too, since a default means nothing there. Built on mpc-vst-plugins' new `"double_tap": "reset"`; the
  plugin's own controls (step values, loop points, macros, mod depth) go back to theirs (0, 1-16, 0, 0). Works on a
  Force (2026-12-01). A preference for what a double tap does will come with a preferences page.
- **Q-Links use the Force's KNOBS button.** A Q-Link page now holds 16 Q-Links, as MPC's own: knobs 1-8 on the first
  knob bank and 9-16 on the second, which the KNOBS button (or a tap on a control) switches to. Until now every page held
  only 8, so KNOBS had nothing to switch to and every extra 8 needed a tap on the page strip. The order of your Q-Link
  Map is kept: OSC fits on one page, and the others need about half as many pages (MIXER 3, FILTER 2, ENV / LFO 2,
  STEP SEQ 2, FX 2, PATCH 2). The Q-Link Map shows the banks.
- **Audio input, with the new SurgeXXL Audio Send.** MPC gives an instrument plugin no audio input, so the package now
  has a second plugin, an insert effect: put it on a track and SurgeXXL hears that track, for the Audio In oscillator,
  the Vocoder, the Ring Modulator and the Audio Input effect (all in Surge, silent until now). Its page has the send
  level, whether the track's own audio goes on (INPUT) or is muted (SILENT), the link's state and the input level.
  The two plugins share a ring of audio in RAM (`src/audio_link.h`, after OsTirusMPC's Audio Send): every SurgeXXL
  instance can listen, one Send sends at a time, and the reader keeps a small lag that grows by a block on an underrun,
  since MPC runs plugins in no fixed order (one block, 2.9 ms, normally; at most four). `test/link_test.c` checks the
  link; engine_test plays a tone sent through it.
- **The waveform display shows the audio input**, live, while a Send is sending and the selected oscillator plays it
  (Audio In; String with the Audio In exciter; Alias with the audio buffer wave): the display oscillator runs on the input
  SurgeXXL got (kept for ~190 ms), redrawn every `interval_ms` from a rising zero crossing, so a steady tone stands
  still. Audio In shows 23 ms of the input through its gain and filters; Surge's own display has a flat line there.
- **Value pop-overs.** MPC cuts a value text too wide for its box ("Inharmo...", "Constant..."), so when a control is
  set to a value MPC would cut, the whole text pops up over it for a second, at the same size. It works on every MPC,
  with or without Q-Link OLED displays. It covers the OSC sliders (Twist's engines, String's exciters and balance, Sine's
  shapes), the filters' subtypes ("Moderate Saturation", "4 Stages Soft Clip") and the FX parameters ("BBD 1024
  Stages", "Arp Combs Only"); the other pages' values all fit. A list of which at least half the values are cut
  (Twist's engines, most filter subtypes) pops up for every value, so turning through it doesn't flicker between a
  pop-over and none. The engine knows what MPC cuts from Titillium's character widths and the boxes' room
  (`src/value_fit.inc`, written by `tools/panel_art.py`). `tools/skin_preview.py` now draws live text as MPC does:
  narrowed to 70 % if need be, then cut with "...", so the pictures show what a Force shows.
- **The README's pictures are rendered from the plugin** (`tools/screenshots.py`): the eight pages with a factory patch
  loaded, an animation of the live waveform, and the OSC page in a Force's frame. `test/shot_host.c` drives the whole
  plugin as MPC does and reports what MPC would show; `tools/skin_preview.py` draws it as MPC does (pictures at their
  own size, values rounded half up, left/right-justified text 5 px in), 99 % of pixels identical to a capture from a
  Force. `tools/gen_params.py` no longer rewrites unchanged sources, so a build doesn't recompile the engine each time.
- **Bigger lettering, sized for the Force's ~215 ppi screen** (measured with the new `tools/text_audit.py`: every
  piece of text's letter height in mm on the screen, and the room it has). The lettering drawn into the skin is now
  Barlow Condensed SemiBold (as tall as Titillium's letters in ~23 % less width; MPC's own live text stays Titillium).
  Headers are 24 px on every page, popup lists 28 px (fitted to their buttons), and each popup field's selected
  option as big as that popup's longest option allows (MPC height 37-46; was 22; "Polyphonic Aftertouch" and "Channel
  Aftertouch" show as "Poly Aftertouch" and "Ch. Aftertouch"). Value texts are shorter, so they can
  be drawn bigger: no trailing zeros, at most 4 significant digits, kHz from 1000 Hz, "st" / "ct" for semitones /
  cents. Every page is laid out anew, with about twice the letter height (values 1.3-1.5 mm, names and option buttons
  1.5-1.9 mm, the wavetable and patch names 2.2 mm): the OSC sliders 100 px apart with two-line names; the mixer's
  keys, labels and route buttons bigger; the two envelopes one above the other; the FX parameter names in two lines.
- **The OSC page draws the selected oscillator's waveform live**, for every type (Classic, FM, String...), not only a
  still of the wavetable: one cycle as its parameters and table are set, the morph position included, rendered as
  Surge's own display renders it, a slice per audio block. MPC can only switch pictures drawn in advance, so the display
  is 128 columns of two stacked filmstrips each (a column's highest and lowest level: the curve stays continuous, steep
  edges included); a beam hands MPC the columns that changed, a few at a time from left to right, so a new waveform
  sweeps across it. At rest it costs nothing. **Tap the display** to step its speed (1, 2, 4, 8 columns a block, OFF);
  the line under it shows the speed and the plugin's own timing since the tap (its peak share of an audio block, late
  blocks), to tell a display glitch from a sound one. The speed is kept in `/sdcard/SurgeXXL/display.conf`.
  The 761 wavetable stills are gone from the skin (78 MB less for MPC to decode). 256 new hidden parameters (Wave Top
  and Wave Bottom 1-128) at the end of the list.
- **Fixed: the OSC page's Pitch knob crept upwards as it turned** (seen on a Force). Its filmstrip is 94 frames (the
  130 px knob would pass MPC's 16384 px limit at 128), but it was tagged as 93, and MPC cuts a strip into height /
  numFrames, so each step drew 1.4 px lower in the strip. Strips other than the stock 128-frame ones now carry their
  real frame count. Pitch was the only knob affected.

## 0.2.0
- **Fixed: SurgeXXL loaded nothing (or took MPC down when a track switched to it) on every Force.** MPC's service runs
  with no `HOME` variable, and Surge's start-up asked for the home folder before anything else, so no instance could
  ever be made: the crash log said `create: exception The environment variable HOME is unset or empty`. Surge now never
  looks there (the plugin has its own user folder, `/sdcard/SurgeXXL`). Every offline test (x86, and the Force binary
  under an ARM emulator) now runs with no HOME as MPC does; the old code fails it with the Force's exact log line.
- Built with mpc-vst-plugins at sunskiefer 3845bea: the Q-Link / automation UpdateDisplay fix (#486-#489) and the
  installer's escaped L'Cronx name.
- The whole library stays in (every factory and third-party patch and wavetable). The package is big (about 450 MB
  unpacked): install it on its own, not in a batch with other plugins (see the release notes).

## 0.1.3
- Packed under **L'Cronx**: the plugin folder is now `L'Cronx - VST - SurgeXXL` and MPC lists the maker as L'Cronx. Nothing else
  changed from 0.1.2. If you installed 0.1.2, run its `uninstall.sh` first (copy out anything you saved inside the plugin
  folder), then install 0.1.3. The installer handles the ' in the folder name.

## 0.1.2
- Q-Links in the order of your SurgeXXL Q-Link Map (qlinks.json): MIXER's mute, solo and route rows on their own
  Q-Link pages with Ring 1x2 / 2x3 included, FILTER's types and subtypes beside their filter, the envelope shapes on
  ENV / LFO 4, FX On and Type first on FX, the patch browser off PATCH's Q-Links (touch only).
- Still crashing on LOAD on a Force after 0.1.1, so this version brings its own crash log: `/sdcard/SurgeXXL/surgexxl.log`
  gets a line per instance, LOAD (and how long it took) and state restore, and, if MPC is about to go down, the
  signal, where in the plugin it happened and the plugin's return addresses on the stack. The library keeps its symbol
  table (no debug info) so those addresses name functions.
- Hardening around LOAD: the load thread has an 8 MB stack and its own signal stack; no exception can leave the
  plugin (each entry point and the load catch, log and carry on).

## 0.1.1
- Fixed: LOAD crashed the Force ("Your Force recovered from an internal error"). Surge loads a patch on its own
  thread, and while it ran MPC read every value and value text again (the LOAD press refreshes the pages), played
  notes and moved Q-Links into the half-loaded patch. The plugin now loads on its own thread and nothing else touches
  the synth until it is done: the sound is silent for the moment of the load, the pages keep their last values and
  show "Loading...", and notes and Q-Link moves in that moment are dropped. A new offline test does what MPC does
  during a load (reads every page, plays notes, moves Q-Links) and runs clean under ThreadSanitizer (the old code:
  322 races).

## 0.1.0
- Surge XT 1.3.4's engine (the Surge Synth Team) as an MPC OS VST2 instrument for the Force, built headless for its
  32-bit ARM (Cortex-A17, NEON) with zig; Spring Reverb left out (a patch using it loads with that slot off), MTS-ESP off, Lua formula modulators interpreted (no JIT).
- Eight pages in InterzoneXXL's look (Valley sliders and Rogan knobs, VCV switches) with LXRXXL BAZZLINE's mixer
  faders and lit keys: OSC, MIXER, FILTER, ENV / LFO, STEP SEQ, MOD, FX, PATCH. Pages follow the edited scene and the
  selected oscillator, LFO and FX slot; oscillator and FX parameter names change with the type (Surge's own names).
- Every factory and third-party patch (3008) and wavetable (761); a picture of each shipped wavetable; your own
  patches (SAVE as SurgeXXL NNN) and wavetables (RESCAN) in /sdcard/SurgeXXL, first in the lists.
- Modulation: browse the scene's routings, pick a source, LEARN a target by touching any control, depth, clear.
- The 8 macros with the patch's names; polyphony limit 2-32; RMXXXL's brickwall limiter on the output (-0.3 dBFS).
- The whole sound in the MPC project (Surge's patch, every LFO's steps, the page selections), through mpc-vst-plugins'
  wrapper with a 4 MB state chunk (tools/wrap_chunk.py, offered upstream: docs/UPSTREAM.md).
- Q-Links: 8 knobs per Q-Link page, from qlinks.json (the SurgeXXL Q-Link Map's format, as BAZZLINE's).
- Offline tests: the engine (patches, FX types, wavetables, save, state, learn) and mpc-vst-plugins' host test, on x86
  and as the Force build under qemu-arm. Found and fixed offline: a 32-bit build without 64-bit file offsets lists no
  folders on filesystems with large inode numbers.
