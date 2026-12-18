
![SurgeXXL's OSC page on a Force](docs/img/osc-force.png)
![The waveform view updates](docs/img/waveform.gif)

# SurgeXXL

**Surge XT, the Surge Synth Team's open-source hybrid synthesizer, as a native instrument for the Akai Force (MPC OS
3.x, VST2 through [mpc-vst-plugins](https://github.com/sd88me/mpc-vst-plugins)).**

SurgeXXL is Surge XT 1.3.4's own sound engine, built headless (the way Surge's VCV Rack modules build it) for the
Force's 32-bit ARM, with eight pages drawn in the look of [InterzoneXXL](https://github.com/sunskiefer/InterzoneXXL)
(Valley's sliders and Rogan knobs, VCV's switches) and the mixer faders and lit keys of
[LXRXXL BAZZLINE](https://github.com/sunskiefer/LXRXXL-BAZZLINE). It plays every Surge factory and third-party patch
(3008) and wavetable (761), loads your own patches and wavetables, saves your sounds, and keeps everything with the
MPC project.

> [!NOTE]
> **Status: 0.2.0, the first version that can start on a Force.** 0.1.0-0.1.3 could not make an instance (MPC runs it
> with no `HOME`; the crash log said so), so the plugin loaded nothing. Install it **on its own**, not in a batch: the
> package is about 450 MB unpacked (see the release notes). Every build is tested offline: the engine and mpc-vst-plugins' host
> test on x86, and the Force binary itself under an ARM emulator, both with no HOME as MPC runs them (see [Testing](#testing)). The first device test
> decides the voice count a Force can carry (see [CPU](#cpu)). Report anything odd under Issues.

## What's in it

- **Surge XT's engine, unchanged**: 2 scenes, 3 oscillators each (Classic, Sine, Wavetable, S&H Noise, Audio In, FM3,
  FM2, Window, Modern, String, Twist, Alias), 2 filters per voice in 8 configurations with all of Surge's filter types,
  the waveshaper, Amp and Filter EG, 6 voice and 6 scene LFOs (Step Seq, MSEG, Formula and the rest), the modulation
  matrix, 16 FX slots (every Surge effect but Spring Reverb), the 8 macros; MIDI notes and velocity, pitch bend, channel and poly pressure, mod wheel and the other CCs, sustain.
- **All the patches and wavetables**: Surge's factory and third-party collections, each with a browser by source and
  type (folder), with a search.
- **Your own**: SAVE writes the sound as `SurgeXXL 001`, `002`... into `/sdcard/SurgeXXL/Patches/SurgeXXL`;
  SAVE AS names it on the on-screen keyboard in four steps, each ended with DONE: its name (the loaded patch's to
  start from), its category (the folder under `Patches`; none: SurgeXXL), its author (the one you typed last time;
  the loaded patch's author is shown beside it, not kept) and a one-line comment (the patch's; left as it is, a longer
  one stays whole). The last DONE saves it there (one of that name there is replaced: the line over the keys says so
  first; DONE with no name, or CLOSE, saves nothing). A tap on a macro's name (PATCH, the pop-over) renames it on the
  keyboard (up to 19 characters; DONE with none gives back MACRO 1...), saved with the patch;
  wavetables (`.wt` or `.wav`) you copy into `/sdcard/SurgeXXL/Wavetables` appear in the list (RESCAN while the
  plugin is open: RESCAN in the wavetable browser). Your files come first in both lists.
- **A live waveform**: the OSC page draws one cycle of the selected oscillator (any type, as its parameters and table
  are set, the morph position too) and redraws it, left to right, when you change them. Its pace is in
  `/sdcard/SurgeXXL/display.conf` (see [The waveform display](#the-waveform-display)).
- **Audio input** through the **SurgeXXL Audio Send**, a small insert effect in the package: put it on a track and
  SurgeXXL hears that track (see [Audio input](#audio-input)).
- **Double tap to reset**: a double tap on a knob or slider sets it back to Surge's default for it; Enter still opens
  MPC's value overlay.
- **Every page on Q-Links**, 16 per Q-Link page (two knob banks, switched with the Force's KNOBS button), in an order you can change with the SurgeXXL Q-Link Map. MPC outlines the
  controls its Q-Links turn now (a box with a "Q" in its corner, one per column of four Q-Links). On an option list (a
  row of buttons, a list field, a switch) a Q-Link takes three steps of its turn per option (two on the long type
  lists), so a list steps steadily and a small wobble doesn't change it; the data wheel and - / + still step one
  option a click.
- **A / B in every page's top left corner**, right of the triangle: one tap switches the scene the pages edit.
- **The data wheel on the lists**: a tap on a list field (FILTER's types, the waveshaper, TRIGGER, the EG shapes,
  CURVE, the FX type, FX CHAIN) gives it the data wheel, which then steps through its options; a push of the wheel opens the list.
  A tap on a button of a button list (OSC TYPE, CONFIG, ROUTE, the LFO buttons, the FX slots, the modes...) gives that
  list the wheel and - / + in the same way, an option a click.
- **Left out**: Spring Reverb (Surge's own build flags it as not working on 32-bit Linux). The 16 patches that use it
  load with that slot off. Airwindows (Surge's effect with 56 Airwindows algorithms inside) is in: 538 patches use it.
  MTS-ESP microtuning is off (it needs a host-wide library); Scala tunings are in (see [Tuning](#tuning)).

## The pages

![SurgeXXL, its eight pages](docs/img/pages.png)

*The eight pages with the factory patch Harmonic Sweep loaded and a dozen routings added (the blue dots, the MOD
list), rendered from the plugin by `tools/screenshots.py` (see [Screenshots](#screenshots)).*

MPC shows eight tabs. Most pages show **the edited scene** (A or B: the SCENE buttons on PATCH, Surge's own
"Active Scene") and, where there are several, **the selected** oscillator, LFO or FX slot: pick one and every control
shows that one.

| Page | Controls |
|---|---|
| OSC | OSC 1/2/3, TYPE (12), the type's seven parameters (sliders, named for the type), Keytrack, Retrigger, COPY / PASTE (see [Copy and paste](#copy-and-paste)), Pitch, Octave; the waveform (live); the wavetable: its name and folder (touch one, then the data wheel or +/- steps the table or the folder; a push of the wheel opens the browser), BROWSE WAVETABLES, TABLE (a Q-Link through the list) |
| MIXER | Osc 1-3, Noise, Ring 1x2, Ring 2x3: level (fader, value in the window), MUTE, SOLO, ROUTE (F1 / BOTH / F2); Pre-Filter gain; FM routing and depth, Noise Color, Osc Drift; the scene's Volume, Pan, Width |
| FILTER | Filter configuration (8), waveshaper type and drive; Filter 1 and 2: type, subtype, cutoff, resonance, FEG amount, keytrack; Feedback, Balance, Highpass; Link Resonance, Filter 2 Offset Mode |
| ENV / LFO | Amp EG and Filter EG: A, D, S, R, Digital / Analog, the three curve shapes (lists); all 12 LFOs, LFO 1-6 and S-LFO 1-6 (Surge's voice and scene LFOs); a picture of the selected LFO as it plays from a note on (its wave through its envelope, then the release); left to right: trigger (a list), unipolar and the shape; rate (SYNC: in note lengths, at the host's tempo), phase, amplitude, deform; its envelope (delay, attack, hold, decay, sustain, release); COPY / PASTE (the LFO) |
| STEP SEQ | Four sub-pages (a tap on the page's tab steps through them, each with its own Q-Links). STEP SEQ: the selected LFO's 16 steps (bipolar), which it plays when its shape is Step Seq, and under each step its envelope retriggers: F (the Filter EG) and A (the Amp EG) restart that envelope as the step begins, as Surge's trigger row does (LFO 1-6 only; scene LFOs can't retrigger a voice's envelopes); LOOP: the same screen, with loop start, loop end and the LFO on the Q-Links; MSEG: the selected LFO's MSEG, its curve and points (a tap selects a point, a drag moves it, the data wheel steps through them), Point, Value, Time, Bend, Curve, ADD, DELETE, Loop and Mode; FORMULA: the selected LFO's formula, read only (a drag or the data wheel scrolls it, UP / DOWN a page). The LFO buttons are on all four |
| MOD | The scene's modulation routings as a list, seven rows at a time: number, SOURCE (change it in place), TARGET (a tap selects the row), MUTE (a routing kept but silent), DEPTH (a slider, value beside it); NEW, CLEAR, CLEAR ALL, UP / DOWN (see [The MOD page](#the-mod-page)) |
| FX | FX SLOTS: the 16 slots (A and B inserts, sends, globals 1-4), COPY / PASTE / SWAP (the slot), FX CHAIN (bypass), the scene's four send levels and the four returns. EFFECT: the selected slot's type and On, PRESETS (Surge's effect presets, see [FX presets](#fx-presets)), its twelve parameters (named for the type, three rows of 4) |
| PATCH | The patch browser (`<` `>`, `CAT`, PATCH on a Q-Link; the pop-over's BROWSE is the bigger one), LOAD, SAVE, SAVE AS, the loaded patch's name; the 8 macros with the patch's own names; SCENE: the edited scene's Octave and Pitch (it transposes the whole scene), Gain and Vel > Gain (the Amp EG's output level and how much softer a soft note plays), Root Key (where keytrack is 0: the filters' keytrack and the Keytrack source); CHARACTER (the patch's: Warm, Neutral, Bright: the oscillators' tone); Scene A/B and its COPY / PASTE, Scene Mode, Play Mode, Poly Limit, Portamento, Bend Up / Down, Split Point, Volume, TUNING (see [Tuning](#tuning)), SETTINGS (see [Voice settings](#voice-settings)), PANIC |

The other six voice LFOs and scene LFOs (Surge's 4-6) still run as the patches use them; the pages show 1-3 of each
because the Force's own automation covers the rest. MSEGs are edited on STEP SEQ's MSEG sub-page; Formula LFOs play as the patch made them: FORMULA shows their code, but doesn't edit it.

## The VOICE / PATCH pop-over

![The pop-over over the OSC page: BROWSE grouped by source, the keyboard with a search, VOICE](docs/img/popover.png)

![Browsing with the pop-over, step by step: a type, a patch, the data wheel, SOURCE All, a search, REVERT, VOICE](docs/img/popover.gif)

*Rendered by `tools/screenshots.py` (`popover`, `browse`) from the plugin, with the factory patch Harmonic Sweep
loaded, not filmed: the white circle is where the finger taps, the ring bottom right the data wheel turning.*

The orange triangle in the top left corner of every page opens the VOICE / PATCH pop-over over the whole page; the
triangle again, or **CLOSE**, closes it. It stays open when you go to another page. Its tabs show:
- **BROWSE**, the patch browser: **SOURCE** (All, Factory, User, each third-party author), **TYPE** (All, then the
  types that source has: Basses, Leads, Pads...) and the **PATCHES** of both, seven rows each. It opens on the loaded
  patch's source and type.
  - A tap on a row selects it; a patch loads a moment later. **REVERT** puts back the sound you had before the first
    patch you loaded since opening the pop-over.
  - **The data wheel** steps the selection in the column with the orange frame: the one you touched last. A tap on a
    column's title (SOURCE, TYPE, PATCHES) gives it the wheel without changing anything. A patch loads only where the
    wheel stops; a push of the wheel loads it at once (on SOURCE and TYPE a push moves the wheel to the next column).
    The macros on BROWSE don't take the wheel.
  - **Scrolling**: drag the rows with a finger (they follow it; a quick flick glides on, a touch stops the glide),
    drag a column's scroll bar (its thumb shows how much of the list the rows are, and where), or UP / DOWN for a page.
    The feel of a drag can be tuned in `browser.conf` in the SurgeXXL user folder (`drag_speed`, `drag_speed_up`,
    `glide`).
  - **SEARCH** opens a keyboard: the patch list follows what you type (every word must be in the name, capitals or
    not), within the source and type selected. **DONE** goes back to the lists, **X** clears the search.
  - Each patch row shows its source and type where the lists don't (with SOURCE All and TYPE All: "A.Liv, Winds"), so
    four patches called "Clarinet" can be told apart. With SOURCE All and a TYPE, or with a search, the patches are
    grouped by source, each source in a box under its name and number of patches.
  - **OPTIONS**: *Group the patches by source*, *Source and type on each patch*, *Macro knobs under the lists* (off:
    9 rows in each list instead of 7). They are kept for every instance in `/sdcard/SurgeXXL/browser.conf`.
- **VOICE**: the edited scene (A / B), Scene Mode, Split Point, Play Mode, Poly Limit, Portamento, Bend Up / Down,
  Volume and PANIC.

Both have the patch's 8 macros along the bottom (BROWSE's can be turned off in OPTIONS). The page's Q-Links stay the page's while the pop-over is open (MPC
fixes them per page); the PATCH page has the same controls on its Q-Links.

## The wavetable browser

![The wavetable browser over the OSC page: opened on the oscillator's table, a search grouped by source, a table picked and Morph turned](docs/img/wavetables.png)

*Rendered by `tools/screenshots.py tables` from the plugin, not filmed.*

**BROWSE WAVETABLES** on the OSC page (or a push of the data wheel on the wavetable's name or folder) opens the
wavetable browser over the page, for the selected oscillator. It works as the patch browser does (the same touch,
data wheel, drag, scroll bars, UP / DOWN, SEARCH, OPTIONS and REVERT), with:
- **SOURCE** (All, Factory, User, each third-party author), **FOLDER** (All, then that source's folders: Basic,
  Generated, Vocal...) and the **TABLES**, seven rows each. It opens on the oscillator's own table. A tap selects a
  table, which loads into the oscillator a moment later (an oscillator of a type that plays no table becomes a
  Wavetable one). **REVERT** puts back the sound from before the first table (or patch) loaded since it opened.
- **OSC 1 2 3** in its header: the oscillator it loads into; the list lights that oscillator's table.
- Right of the lists, the table's name and folder and the **live waveform**, as on the OSC page.
- Along the bottom, the oscillator's seven parameters (named for its type: Morph, Skew Vertical...) and Pitch. The
  seven are the OSC page's first seven Q-Links, so turning a Q-Link while browsing changes the waveform you see; the
  eighth is TABLE, which steps through the tables.
- **RESCAN** reads the wavetables folder again (after copying your own into `/sdcard/SurgeXXL/Wavetables`).

**CLOSE** closes it. The triangle in the top left corner shows the VOICE / PATCH pop-over instead. On the OSC page
itself, a touch on the wavetable's name or folder gives it the data wheel (MPC's orange ring): the wheel (or the +/-
buttons) then steps one table or one folder; a drag on it steps a table every 40 px.

## Modulation from a page

![Routing LFO 1 from the OSC page, step by step](docs/img/mod-pick.gif)

![Editing and clearing the FILTER page's routings, step by step](docs/img/mod-edit.gif)

![Learning a MIDI controller's knob for Cutoff, step by step](docs/img/mod-learn.gif)

![Loading a modulator preset into a new LFO for Cutoff, step by step](docs/img/mod-preset.gif)

*Rendered by `tools/screenshots.py` from the plugin, not filmed: the white circle is where the finger goes.*

On every page with something to modulate (all but STEP SEQ and MOD), the orange triangle in the top right corner starts
pick mode: a bar across the top says *Tap a control*, every control that can be modulated has a blue plate over it,
and a blue dot marks those already modulated. An amber **CC** tag marks a control a MIDI CC moves (see LEARN below).
If you moved a control on the page before (a drag, the data wheel, a Q-Link), the triangle selects it at once. (A tap
that only focuses a control doesn't reach the plugin, so give the data wheel a click.) Tap a control to select it
(green frame):
- **A modulated control** shows its routing on the bar ("LFO 1 > Filter 1 Cutoff 1/2"). When several sources modulate
  it, each further tap on it selects the next one, so you can edit a ready-made patch without knowing its sources.
  A learned CC is its last entry ("CC 21 sets Filter 1 Cutoff 2/2").
- **A control with no modulation** is only selected ("Filter 1 Cutoff: no modulation"); nothing is made.
- **A macro knob** (on the PATCH page) has a plate too, for LEARN: a macro is a modulation source, so nothing routes to
  it. Surge gives the eight macros CCs 41-48 to start with, so they have the CC tag from the start.
- **SCENE** (A / B on the PATCH page) has a plate too, for LEARN only: a CC from 64 up selects scene B, below 64
  scene A, and the pages follow, so a button or a knob on a MIDI controller switches the scene you edit and play.

On the bar:
- **SOURCE** opens the modulation sources. A blue dot on a source means it already modulates something on this page;
  a blue ring, something on other pages only. Picking one routes it to the selected control (at 25 %, or selects that
  routing if it's there already). The source stays picked: from then on a tap on another control routes it there too,
  and the controls it can't modulate are hatched over.
- **LEARN** (shown while a control or macro is selected) makes a knob or fader on a MIDI controller move it: tap it,
  and the bar says *Move a MIDI control*; the first CC that arrives is learned, with the MIDI channel it came on ("CC
  21 sets Filter 1 Cutoff"), and from then on it sets the control's value. LEARN again cancels, and so does any other
  tap. Surge keeps a few CCs for itself (0, 6, 32, 38, 64 sustain, 74 MPE timbre, 98-101, 120, 123): the bar says so,
  and waits for another. A CC is not a modulation: it sets the control itself, absolutely, and MPC sees the change
  (and records it as automation while recording); a routing adds to the control's value, and MPC never sees it. To
  modulate with a CC, learn it for a macro and route the macro (SOURCE: Macro 1-8).
- **PRESET** (in LEARN's place if you choose so, see MORE; otherwise in MORE) loads one of Surge's modulator presets
  into an LFO: 100 factory ones, Envelope, Formula, LFO, MSEG and Step Seq, and your own from
  the `Modulator Presets` folder. With an LFO's routing selected, they load into that LFO; otherwise into the first
  LFO with no routings at all (LFO 1-6 first, then S-LFO 1-6), routed to the control at 25 % with the first preset.
  With no control selected, PRESET loads into the picked source if it is an LFO, otherwise into the first free LFO.
  That LFO then becomes the picked source ("LFO 1: tap a control"), and a tap on a control routes it there.
  The browser is the patch browser's (the lists, the touch, the wheel, the search), its TYPE opening on the LFO's own
  kind. A preset selected loads a moment later; **REVERT** puts the sound back as it was, a routing PRESET made too.
  The box under SOURCE says what the preset will change: when the LFO also modulates other controls, they change
  too. Under the lists, the LFO's Rate, Phase, Amplitude, Deform and envelope (when the LFO is in the scene
  shown; the ENV / LFO page selects that LFO). Some presets use an MSEG (edit it on STEP SEQ's MSEG sub-page) or a
  formula (STEP SEQ's FORMULA sub-page shows it; SurgeXXL can't edit it): they load and play all the same.
- **DEPTH** sets the selected routing's depth and polarity (a double tap: 0; at 0 the routing stays, silent), and
  **CLEAR** removes it. With a learned CC selected, CLEAR forgets the CC and DEPTH is dimmed; with nothing selected,
  both are.
- **MORE** (always there in pick mode) drops down a panel to clear several routings at once, each with how many it
  would remove; a button is dimmed while there is nothing for it to do, and the text beside it says why. **CONTROL** (all
  of the selected control's), **PAGE** (all on this page; only the picked source's, if one is picked), **SOURCE** (the
  picked source's, or the selected routing's, on every page), or **CANCEL**. Under **MIDI CC**, the selected
  control's CC and channel ("CC 21, Ch 1 > Filter 1 Cutoff"): **CLEAR** forgets it, and **CHANNEL** steps the
  channel it answers: Omni (any), 1, 2 ... 16, Omni again. CONTROL, PAGE and SOURCE leave learned CCs alone. The
  last row has the one of LEARN and PRESET the bar doesn't, and **ON BAR** chooses which the bar has (kept in
  `browser.conf`, the same for every instance).
- **DONE** ends pick mode, and so does either corner triangle. Until then pick mode stays on when you change the
  oscillator or go to another page, the MOD page included: its bar says "tap a control on another page". Pick mode
  and the pop-overs don't overlap: the VOICE / PATCH triangle and the wavetable browser end pick mode, and the MOD
  triangle closes an open pop-over. PRESET's browser is pick mode's own: closing it goes back to the bar.

LEARN, CLEAR and CHANNEL are UNDO steps, like every tap in pick mode. Learned CCs are saved with the MPC project (not
in a patch saved with SAVE AS) and stay when you load another patch.
They reach SurgeXXL from the track's MIDI input, so set the track's MIDI IN to your controller (or All). The CCs 20-35
no longer move the OSC page's first Q-Links (the plugin framework's fixed mapping): learn them instead.

The plates take the tap, so the control's value doesn't move, and the Q-Links still turn the controls. A blue dot
marks every modulated control, in and out of pick mode, a green one the picked source's targets. The MOD page lists
all routings.

## The MOD page

The MOD page lists the edited scene's routings (and the global ones it plays), like the desktop Surge XT's modulation
list. They are sorted by target, in page order (OSC, MIXER, FILTER...), and then by source. Each row has its number,
its **SOURCE**, its **TARGET** and its **DEPTH**:
- **SOURCE** opens the source list. A pick re-routes the row from that source, with the same target and depth. If the
  new source can't modulate the target, or already does, nothing changes, and the line at the bottom says why.
- A tap on a **TARGET** selects the row (orange frame). Touching a row's source or depth selects it too.
- **DEPTH** is a slider from -100 % to +100 %. A double tap sets it to 0 (the routing stays, silent). The rows'
  depths are the page's Q-Links 1-7.

Under the rows:
- **NEW** opens the source list. Picking a source starts pick mode with that source picked, and the list gets a pending
  row at the top ("+ LFO 2 tap a control", selected; its SOURCE changes the picked source). Go to the page of the
  control you want to modulate and tap it: the row becomes that routing. Pick mode from another page shows the pending
  row too, whenever a source is picked and no control is selected yet.
- **CLEAR** removes the selected row's routing (the pending row: pick mode ends).
- **MUTE** (the light in each row) silences a routing without removing it: its depth and target stay, and a second tap
  brings it back. The line beside the buttons says which one. Muting is saved with the patch, as in Surge.
- **CLEAR ALL** asks first: **YES** removes every routing in the list, **CANCEL** keeps them.
- **UP** / **DOWN** show the previous / next seven rows. The count beside them says which ones are shown ("8-14 / 16").

UNDO takes back a source change, MUTE, CLEAR, CLEAR ALL's YES and the question itself; depth changes are undone as any knob's.

The bar covers a few controls that can't be modulation targets (ENV / LFO's LFO buttons, FX's slot buttons) while
pick mode is on; DONE uncovers them.

**The data wheel** turns the knob, slider, fader or option field you tapped last, which has an orange ring; pushing the
wheel opens MPC's value overlay for it. Buttons and the MOD triangle don't take the wheel, so after tapping DEPTH you
can tap CLEAR or a plate and the wheel still turns DEPTH.

The Force's **UNDO** takes back each tap in pick mode, MORE's included (its routings come back), and **REDO** does it
again; DEPTH turns are undone as any knob's. UNDO also takes back a double-tap reset.

## The waveform display

![The OSC page's waveform redrawing as its controls turn](docs/img/waveform.gif)

*Rendered by `tools/screenshots.py`, not filmed: the plugin drawn block by block as MPC would show it. On a Force the
sweep may arrive in fewer, larger steps, as MPC repaints.*

The OSC page's waveform is 128 columns. A VST's screen can only switch pictures drawn in advance (it can't draw), so
each column is two stacked filmstrips (as the JV-880 port draws its envelopes): one follows the highest level the cycle
reaches inside the column, the other its lowest, so what stays bright is the curve itself, steep edges included, with a
dim fill between it and zero. When the selected oscillator's type, parameters or wavetable change, the plugin renders
one new cycle of it (as Surge's own display does: one voice, without modulation), a slice per audio block, so a cycle
takes about 8 blocks (23 ms). A beam goes round the columns, a few at a time from left to right, and tells MPC about each
column it passes that no longer matches, so a new waveform sweeps across the display. At rest nothing is redrawn.

**The audio input is drawn live** while a [SurgeXXL Audio Send](#audio-input) is sending and the selected oscillator
plays it: Audio In shows the input itself (23 ms of it, through the oscillator's gain and filters), String with its
Audio In exciter and Alias with its audio buffer wave show the oscillator driven by the input. These are redrawn every
`interval_ms`, from a rising zero crossing like a scope, so a steady tone stands still. (Surge's own display shows a flat
line for Audio In.) Redrawing all the time costs some CPU; OFF stops it.

**Tap the display** to step its speed: 1, 2, 4, 8 columns per block, then OFF (nothing drawn or sent to MPC at all), and
round again. The line under it shows the speed and, counted from the last tap, the plugin's own timing: `peak` is the
most of an audio block's time the plugin has taken (its sound, the waveform and its reports to MPC), `late` how many
audio blocks came more than two block times after the one before (a likely dropout, whatever caused it). Playing the
same thing with the display OFF and on tells whether a glitch comes from the display or from the sound itself. The speed
is kept in `/sdcard/SurgeXXL/display.conf` (made the first time the plugin runs, read when an instance starts):

| Setting | Default | What it does |
|---|---|---|
| `sweep` | 2 | columns the beam passes per 128 audio frames (2.9 ms): 2 takes about 190 ms across. `0`: all at once, `off`: no display |
| `interval_ms` | 50 | at most one new cycle drawn per this many ms while a control turns, or while the input is drawn |

## Audio input

MPC gives an instrument plugin no audio input, and its mixer can't route a track into one. So SurgeXXL comes with a
second plugin, **SurgeXXL Audio Send** (an insert effect, in its own folder `L'Cronx - VST - SurgeXXL Audio Send`),
as Akai's own Mother Ducker comes with a send for its sidechain:

1. Put **SurgeXXL Audio Send** as an insert on the track SurgeXXL should hear: an audio track with its input
   monitored, a drum track, another plugin's track.
2. In SurgeXXL, use what Surge plays its audio input with: the **Audio In** oscillator (it sounds while a note is
   held, through the filters and envelopes), or the **Vocoder** (the input is the modulator, the voices the carrier),
   **Ring Modulator** or **Audio Input** effect.

On the Send's page: **SEND LEVEL** (-24 to +12 dB) into SurgeXXL; **TRACK OUTPUT**: INPUT passes the track's audio on
unchanged, SILENT mutes it so only what SurgeXXL makes of it is heard; **LINK** says whether it is sending and whether
a SurgeXXL is loaded; **INPUT LEVEL** shows the track's peak level.

Every SurgeXXL instance hears the one Send (one Send works at a time: a second shows BUSY, and takes over when the
first is removed or stops). The input reaches SurgeXXL one host block (2.9 ms) or so later, at most four blocks if MPC
runs the two plugins in a changing order. With no Send, or the Send removed, the input is silence.

## FX presets

**PRESETS** on the FX page opens Surge's effect presets over the page, for the slot selected in FX SLOTS: 291
factory ones (Airwindows 75, Reverb 2 40, Delay 29, EQ, Distortion, Chorus...) and your own. It works as the patch
browser does (the same touch, data wheel, drag, scroll bars, UP / DOWN, SEARCH, OPTIONS and REVERT), with:
- **SOURCE** (All, Factory, User), **TYPE** (All, then the effects) and the **PRESETS**, seven rows each. It opens
  on the slot's own effect's presets, or on all of them for an empty slot. Airwindows' presets show their folder
  (Filter, Tape, Lo-Fi...) at the right of each row.
- A tap selects a preset, which loads into the slot a moment later: its effect too, so a Chorus preset on a Delay
  slot makes it a Chorus. **REVERT** puts back the sound from before the first preset (or patch) loaded since it
  opened.
- The header says where they load ("into A1:  Delay"); along the bottom, the slot's first eight parameters, named
  for its effect, as the FX page's knobs.
- **SAVE** keeps the slot's effect as one of your presets: the keyboard opens with the name of the preset last
  loaded, DONE saves it (and selects it under User), DONE with no name saves nothing. A name you used before for
  that effect replaces that preset (the keyboard's line says so). A `/` in a name becomes `-`.

Your own presets are in `FX Presets/` in the SurgeXXL folder (see [Folders](#folders)), a folder per effect, in
Surge's `.srgfx` format: Surge XT on a computer saves the same files, so presets go both ways. SurgeXXL reads the
folder when it starts and after each SAVE.

## Copy and paste

COPY takes what the page shows; PASTE, lit once something that fits was copied, puts it over what the page shows now.
As Surge's own menus:

- **OSC**: the oscillator shown, with the modulation routed to its controls (Surge's Copy With Modulation), so the copy
  sounds the same. Oscillator 1 to 2, or into the other scene (A / B in the corner, then PASTE).
- **ENV / LFO**: the LFO shown (its shape, rate, envelope, step sequence, MSEG or formula), not the routings from it:
  a second LFO on the same targets would change the sound.
- **PATCH** (VOICE, under Scene A / B): the edited scene, all of it: oscillators, mixer, filters, envelopes, LFOs, its
  modulation and its four insert FX. Scene A copied, B shown, PASTE: B is the same, a start for a layer.
- **FX**: the selected slot's effect and its settings; **SWAP** trades the selected slot with the slot copied (their
  modulation goes with them, as a drag between slots in Surge).

The clipboard holds one oscillator, LFO or scene (a new COPY replaces it) and, apart from it, one effect. Both stay
through a patch load, so a part of one patch pastes into another.

MPC's UNDO takes a paste (or SWAP) back and REDO does it again, in turn with the other steps in MPC's history: a
knob turned after the paste is undone first, then the paste. UNDO puts back only what the paste changed, so anything
else changed since stays. If something the paste changed was changed again in a way MPC's history doesn't have (a
MIDI controller's knob), that paste's UNDO does nothing. The last 8 pastes can be undone.

## Tuning

**TUNING** on the PATCH page (beside PANIC) opens Surge's tuning library over the page: the 182 Scala files that
come with Surge (Wendy Carlos' Alpha, Beta and Gamma, Bohlen-Pierce, equal divisions of the octave, the 33 linear
temperaments) and 14 keyboard mappings, plus your own. It works as the patch browser does, with:
- **SOURCE** (All, Factory, User), **TYPE** (Scales, Linear Temperaments, Mappings) and the **FILES**.
- A tap on a scale retunes the synth a moment later; a tap on a mapping (`.kbm`) sets where the scale sits on the
  keys and the reference pitch (the Concert ones: A at 440 Hz on key 69, and so on), keeping the scale.
- **STANDARD** goes back to 12-tone equal temperament with middle C at 261.63 Hz. **REVERT** puts back the tuning
  (and the sound) from before TUNING opened.
- The header shows the scale and mapping now; the two lines under the lists say what the scale is (its description,
  its number of tones) and where the mapping puts it.

As in Surge XT, the tuning belongs to the instrument, not to a patch: loading another patch keeps it, and the MPC
project saves it with the plugin's state. Your own `.scl` and `.kbm` files go in a `Tuning Library/` folder you make in
the SurgeXXL folder (subfolders are fine); SurgeXXL reads them when it starts.

## Voice settings

**SETTINGS** on the PATCH page (beside TUNING) opens the settings of Surge's menus that no page has:
- **SCENE** (A or B, the edited scene; saved with the patch):
  - **MONO NOTE PRIORITY**: which held note a Mono play mode (and Latch) plays: the **Latest**, the **Highest** or the
    **Lowest**. **Legacy** is Surge's old behaviour (the latest, but a released note goes back to the highest held).
  - **MONO ENVELOPES**: **From Zero** restarts the envelopes from zero on a new note; **Continue** carries on from
    where they are (smoother legato).
  - **POLY REPEATED KEY**: in Poly, a key played again while its note still sounds gets a **New Voice** (Surge's
    default: the notes overlap) or the **Same Voice** (Surge's piano mode: the note restarts in its own voice).
  - **HARD CLIP**: the scene's output clipped at **+18 dBFS** (Surge's default), at **0 dBFS**, or **Off**.
- **OUTPUT HARD CLIP**: the synth's output, at **+18 dBFS** or **0 dBFS** (saved with the patch).
- **MPE** **ON** reads each note on its own MIDI channel, from an MPE controller (per-note bend, pressure and slide);
  **MPE BEND RANGE** is the per-note bend's range. As in Surge, MPE belongs to the instrument: a patch load keeps it,
  and the MPC project saves it with the plugin's state. Whether the MPC passes an MPE controller's channels on to a
  plugin track is untested.

MPC's UNDO takes each one back as a knob's change.

## Folders

The plugin finds its data next to its library (`<plugin folder>/data`: Surge's patches, wavetables, presets,
tunings) and keeps your files in a `SurgeXXL` folder beside the `Synths` folder it is installed in:
`/sdcard/SurgeXXL` for `/sdcard/Synths`, `/media/<card>/SurgeXXL` on a card. It makes `Patches/` and
`Wavetables/` there the first time it runs. Reinstalling or updating the plugin never touches it.

## Crash log

`/sdcard/SurgeXXL/surgexxl.log` (next to your Patches and Wavetables) records each instance, each LOAD and project
restore, and, if the plugin brings MPC down, where it happened. Attach it to an Issue.

## Host event log

For comparing how MPCs treat the plugin (UNDO and REDO, Q-Links, ...), `host_events.log` in the same folder can
record what MPC and the plugin say to each other, with each pad hit as a numbered mark. It is off. `log.conf` there
switches it on (`host_events = on`; read when an instance is made). It holds no serial numbers, network addresses,
host names, file paths, or patch and file names. The procedure and the comparison tool: docs/HOST_EVENTS.md.

## The project, presets and state

The whole sound is saved with the MPC project: every parameter, the modulation, the wavetables, the step sequences
and MSEGs (Surge's own patch format), plus what the pages are showing. It is larger than most plugins' state
(50-210 KB of text); see docs/UPSTREAM.md.

## CPU

SurgeXXL runs at MPC's 44.1 kHz with Surge's own 2x oversampled oscillators, on the Force's Cortex-A17 with NEON (the
build targets it). The polyphony limit is 2-32 (Surge's default 16; half of Surge's 64). A patch with many unison
voices costs more per note. The first device test measures it (mpc-vst-plugins `tools/bench.sh`).

## Q-Links

Each page's controls are on its Q-Link pages, 16 each, in the order of `qlinks.json`: 1-8 on the Force's eight knobs,
9-16 on the same knobs after the **KNOBS** button (the second knob bank; tapping a control also moves the knobs to its
bank). A page with more than 16 has further Q-Link pages, picked in MPC's page strip under the plugin.
Every four (1-4, 5-8, 9-12, 13-16) are a group of controls that sit together on the page, which MPC outlines with a
"Q" box while the Q-Links turn them (the Live III's four Q-Links take one group at a time, QLINK_BANK the next). The
page's main controls come first: the OSC type's parameters (and TABLE), the filters' sliders, the effect's knobs (a
row of 4 a group), the macros. Where a page has more than one Q-Link page, each is one part of the screen, named in
MPC's page strip (the first by the page's own name, which the strip shows while another page is open): MIXER (the
faders, OSC 1-3 and NOISE first, and the routes), MUTE / SOLO, SCENE; FILTER (the filters), BLOCK / CONFIG (BLOCK,
CONFIG, the waveshaper, FILTER 2's switches); ENV / LFO (the envelopes), LFO; FX (the EFFECT panel), FX SLOTS; PATCH
(the macros and VOICE's knobs), SCENE / PLAY. STEP SEQ's are STEP SEQ, LOOP, MSEG and FORMULA.
Change the order with the **SurgeXXL Q-Link Map** (number the controls on a picture of each page, save
`surgexxl-qlinks.json`), then build with it as `qlinks.json`. Triggers (LOAD, SAVE, PANIC, LEARN...) are touch only.

## Building

```
git clone --recursive https://github.com/sunskiefer/SurgeXXL && cd SurgeXXL
pip install ziglang Pillow cairosvg       # plus cmake, ninja and a host gcc
./build.sh                                # -> build/package/L'Cronx - VST - SurgeXXL/
                                          #    and build/package/L'Cronx - VST - SurgeXXL Audio Send/
```
No Docker.
Releases: mpc-vst-plugins' `tools/release.py` (docs/RELEASING.md there), license `GPL-3.0-or-later`.

## Testing

`test/run_tests.sh [x86|arm|all] [--patches all|N]`:
- `test/engine_test.cpp`: every parameter answers; continuous and option round trips; every Nth patch (or all) loads
  and plays a chord with bounded output, counting the patches that had a removed FX; every FX type plays; the
  wavetables (picture numbers, a user wavetable added and rescanned); SAVE; the state restored on a second instance;
  LEARN; pick mode; the MOD list (NEW, rows by target, depth and source in place, CLEAR, CLEAR ALL, UNDO, paging); the
  pop-over's patch browser; the wavetable browser (the OSC page's wheel and drag on the name and folder, the lists,
  loading into OSC 1 and a Classic OSC 2, the search, REVERT); the modulator presets (PRESET into a new LFO routed at
  the first load, the lists, a step sequence, REVERT, a shared LFO's warning, the bar's slot). On
  x86 and as the Force build under `qemu-arm`.
- mpc-vst-plugins' `tools/host_test.c` on the whole plugin (wrapper and engine): names, set/get, option stepping by
  wheel and Q-Link, the long lists' stepping, popups, note to audio, MPC's STOP quirk, the chunk, CC Q-Links, two threads.
- `test/link_test.c`: the audio link (`src/audio_link.h`) between the Audio Send and SurgeXXL: every frame in order
  whatever order MPC runs the two in, several readers, one sender at a time, takeover of a stopped sender, cleanup.
  engine_test plays a tone sent over the link with the Audio In oscillator.
- The skin: `./build.sh --skin-only`, then `tools/skin_preview.py` (sample values) or mpc-vst-plugins'
  `tools/studio.py preview`.

## Screenshots

`python3 tools/screenshots.py [all|osc|pages|popover|browse|tables|anim|mod|check]` (after `./build.sh --skin-only`) renders the pictures above
from the plugin itself, so they follow every change to the pages without a Force. `test/shot_host.c` (built with the
offline tests for this machine) drives the whole plugin as MPC does, from a script (load a patch, turn controls, play a
note) and reports what MPC would show: every parameter's value and display text, each waveform column as the beam
passed it. `tools/skin_preview.py` draws that with the skin's own pictures and fonts. It writes `docs/img/pages.png` (with routings
made through pick mode, `MOCK_MODS`), `docs/img/popover.png` (the pop-over's
BROWSE and VOICE), `docs/img/wavetables.png` (the wavetable browser), `docs/img/waveform.gif`, `docs/img/mod-pick.gif`, `docs/img/mod-edit.gif` and `docs/img/popover.gif`
(pick mode and the pop-over step by step, from storyboards: captions, a marker where the finger taps or the wheel turns), `docs/img/osc.png` (the catalog's 1280x628) and `docs/img/osc-force.png`: the OSC page pasted
into a real capture of a Force (MPC's track bar and tabs around it), a mockup of the capture at the top of this page.

`check` renders the capture's state and compares it with the capture: 99 % of the plugin's pixels are identical (the
rest: MPC antialiases text slightly differently, and the TABLE knob follows the device's own wavetable list). Two things
a rendering can't know are the device's timing line under the waveform (the capture's figures are shown) and how often
MPC repaints. When the pages change, the top image can be `docs/img/osc-force.png` until a new capture is taken.

## Credits and licences

- **SurgeXXL** (the plugin layer, the pages, the tools): L'Cronx, GPL-3.0-or-later.
- **Surge XT**: the Surge Synth Team and contributors, originally by Claes Johanson (Vember Audio), GPL-3.0-or-later
  (`third_party/surge`, see `src/VENDORED.md`), with its libraries under their own licences: the sst libraries
  (GPL-3.0, MIT), LuaJIT (MIT), SIMDe (MIT), fmt (MIT), PEGTL (MIT), Mutable Instruments' eurorack code (MIT),
  libsamplerate (BSD-2), pffft (BSD-like), tuning-library (MIT), sqlite (public domain) and JUCE 7's core, audio
  basics, audio formats and DSP modules (GPL-3.0). The factory and third-party patches and wavetables are Surge's,
  by their authors, distributed with Surge under its licence.
- **Artwork**: Valley Audio's sliders and Rogan knobs (ValleyRackFree, GPL-3.0-or-later; the Rogan knobs are Valley's
  recolouring of VCV's Component Library, CC BY-NC 4.0), VCV's CKSS switch (CC BY-NC 4.0), as in InterzoneXXL;
  LXRXXL BAZZLINE's fader box, cap and lit key by Suns Kiefer; Titillium Web and Barlow Condensed (The Barlow
  Project Authors), both SIL OFL 1.1 (`art/fonts`).
  Because of the CC BY-NC 4.0 graphics, SurgeXXL is free and must not be sold.
- **mpc-vst-plugins** (the VST2 wrapper, the skin builder): sd88me and contributors.

SurgeXXL is not affiliated with or endorsed by the Surge Synth Team or Akai Professional.
