# MAGDA desktop on Windows

The Windows x64 development build renders startup information in a private Rust surface before audio initialization, then opens the Rust workspace by default. [frontend](../frontend) links Ruin directly at revision `e3c03f38138c67e973fa854232170b6e6b4a4186`. [RuinHost](../magda/daw/ui/windows/RuinHost.hpp) provides the native window surface and forwards input, model snapshots, transport position, meter levels and decoded audio peaks. The Rust library owns the documents, window layout, view state, drawing, hit testing, gestures, keyboard bindings and command search. [RuinSurface](../magda/daw/ui/windows/RuinSurface.hpp) owns a serial worker per workspace window. That worker serializes snapshots, applies input to the Rust document, and copies the borrowed BGRA pixels before calling Rust again. The message thread handles the engine and presents complete images. The [frame clock](../magda/daw/ui/windows/RuinFrameClock.hpp) follows the display at up to 60 Hz with a fallback timer. Slow polling, tooltips and history keep their 24 Hz cadence. A backed-up window defers sampling and combines adjacent motion or size events. Adjacent wheel events retain their order, modifiers and zoom anchors while skipping intermediate paints. The [CPU rasterizer](../frontend/src/raster.rs) shares up to four workers between windows and repaints changed spans when the draw commands retain their indices. The final window joins the workers before the library unloads. Ordered edits and replies stay in the queue. Unchanged MIDI arrays are retained per window across snapshots. No listener, token or second MAGDA process is required.

[Input](../frontend/src/input.rs) sends operations through MAGDA's in-process service with the displayed project revision. A stale gesture is cancelled unless the intervening commits came from a live agent and the target and relevant layout still match. File and application commands reuse the installed command handlers. The [stylesheet](../frontend/src/workspace.css) is compiled into the Rust library. [View code](../frontend/src/view.rs) generates a document on structural changes and updates the counter, playhead and meters in place during playback.

## Working alongside an agent

Use the in-app agent or MCP connection to edit the open project. A live activity strip shows the operation, client and affected track when available. Use Pause to refuse queued and new edits, Resume to accept new work or Stop to block the stream until Allow edits is selected. Completed edits remain in Undo history. A rejected request must be refreshed before retrying.

Mint YOU marks the selected track. Violet AGENT identifies the tracks and clips addressed by the current or most recent live operation. Both badges can appear on the same track. Compact headers use Y and A. A track or clip mark describes the scope of a request, not the remote pointer position. A rejected request shows Protected and clears the visible target. Locate scrolls to the target, including a Session scene outside the current viewport. It preserves your selection. The Arrange inspector shows the client, operation and destination when there is room.

A held pointer in Ruin no longer pauses the whole queue. Active clip and track edits protect their tracks. Unrelated requests can still proceed after a collision. The workspace preserves the local selection, compatible clip and note drags, mixer changes, naming fields, project settings drafts and keyboard focus across agent revisions. Unknown revisions and incompatible changes still cancel stale gestures. The service rechecks the expected revision when applying an edit.

Agent and interactive saves capture the model on the message thread and compress and replace an existing project in the background. Repeated interactive saves coalesce while a write is underway. Live save replies wait for completion and retain the existing response shape and request ID semantics. Project switches, media migration, plug-in initialization and the model changes themselves can still take time on the message thread. A synchronous HTTP client can still wait for its own response.

A separate process writing the project file bypasses the live engine. A nonmodal disk notice offers Reload only for a clean session. Save As preserves both versions. The save path checks the last observed file size and modification time again before replacing an existing project. This is an optimistic check, with no automatic merge or exclusive file lock. Direct writes that preserve both metadata values may go undetected.

### Timeline responsiveness

Dense clips use a transparent in-memory Ruin image for the visible MIDI notes or waveform. Sparse clips keep individual rectangles. Hit testing, trimming, selection and undo still target the original clip.

While stopped, automatic recovery reads hosted plug-ins one at a time. The desktop leaves 32 ms between reads to dispatch input and painting. Keyboard, drag and wheel input request a 2.5-second quiet period before the next read. These pauses use the existing one-minute autosave deferral budget. If it runs out mid-gesture, the remaining reads are spaced 500 ms apart. A running transport still uses the previously captured plug-in states. A plug-in read already underway cannot be interrupted. Manual saves still capture all plug-ins.

## Using the workspace

When opening a project, a card at the bottom right shows the project name, then the current plug-in, elapsed time and completed device count. Click the card to minimize or expand it. The progress bar counts device requests, so a large sample instrument can take longer than several effects. You can navigate and edit between loads. Wait until the queue finishes before judging the mix because pending devices pass audio through. VST3 setup runs on the window thread one device at a time, so an individual plug-in can still pause interaction. Offline workers use their own loading path.

- Every view is a window in one dockable viewport. Drag a title over another window to share its space, or toward an edge to split it. Drag the line between windows to resize them. The title menu closes a window or opens it in its own desktop window. **Windows** in the transport lists every window and six layouts: Overview, Arrange, Compose, Beats, Mix and Sound. The current arrangement is saved to Workspaces/Ruin-current.json in the application data directory and returns on the next start. [board.rs](../frontend/src/board.rs) holds the layout tree and [shell.rs](../frontend/src/shell.rs) composes the windows and routes input.
- Click MAGDA or press Ctrl+K to search commands. Use arrows and Enter to choose. Escape cancels a gesture or closes an editor field.
- F1 opens Session, F2 Arrange, F3 Mixer, F6 Steps, F7 Piano roll, F8 the device catalogue and F10 the device chain. V opens Sound. Each raises that window or adds it to the layout. Space toggles playback. Click the tempo to enter BPM.
- Choose **+ Track** in Arrange or Mixer. Use **Create + instrument** to open the instrument gallery on the new track. On an existing track, choose **Swap instrument** to compare the old and new names before confirming, or **+ Effect** to append an effect.
- Press **F8** to browse all devices. Type a name, maker or tag, filter by category or format, and use arrows and Enter to choose. Page Up and Page Down move between pages. Check the destination above the results. The gallery loads saved editor images in the background and shows a graphic for missing or blank captures.
- The button beside each Arrange track name opens what the track plays: a plug-in's own window, MAGDA's instrument controls, the drum kit or the sample under the playhead in the waveform editor. A track with several effects and no source shows its chain, and an empty track offers instruments. The icon shows which. Widen the headers to 300 pixels to see the name too.
- Choose **Cut** to split a clip or **Slip** to drag its contents while keeping its edges in place. Ctrl+Alt+drag also slips. Hold Shift to bypass snapping. Slip works with MIDI and single-source audio within the available source or loop. Composite audio and envelope windows are excluded. Escape returns to Move.
- Press **F3** to mix the selected track. Drag gain or pan, hold Shift for fine adjustment, double-click to reset or click the dB value to type a level. Press **F2** to return to the same part of the timeline.
- The Master strip stays pinned at the right of the Mixer. Its level, pan and mute are undo steps, and **Sound** opens the analyzer. It hides when the window is too narrow for it.
- The transport display reads bar.beat.sixteenth, elapsed time from the tempo map, tempo and metre. Undo and redo dim when there is nothing to step to. Amber means muted, blue soloed and red armed or recording in every window.
- In Arrange, scroll tracks, Shift+scroll through time and Ctrl+scroll to zoom around the pointer. Drag the playhead, or anywhere in the upper half of the ruler, to move it. Drag in the lower half, or Ctrl+drag anywhere on the ruler, to define the loop, then enable Loop. Shift+drag the ruler to select a time range for export. Shift+click the ruler to clear it. Double-click a lane for a MIDI clip. Drop an audio file to import it. Move clips across lanes, Alt+drag to copy, or drag an edge to trim. Right-click for clip and track actions. Drag gain and fade values vertically in the audio inspector.
- Scrolling through time or tracks moves the painted frame and repaints only the newly exposed strips. Time content keeps absolute pixel positions inside scroll containers, so new timeline elements belong in the content passed to `timeViewport` or `rulerViewport`. Anything pinned over the tracks must repair itself in `render()`, as the loading card does. Time a real project with `MAGDA_SCROLL_MODEL=<snapshot.json> cargo test --release measure_timeline_navigation -- --ignored --nocapture`.
- Ctrl+click or Shift+click track headers to pick several. Mute, solo and arm then act on all of them. Right-click to group them into a bus, which carries their whole output, or to send them to a new or existing effect bus, which adds a shared effect beside the dry sound. A track can send to several. A new bus opens in the Device chain window, which is where a selected track's devices are added and edited.
- The transport shows how many tracks are soloed. Click it to clear them all, and again to bring them back. Ctrl+click a solo switch to solo only that track.
- Kit parts and extra plug-in outputs start folded into their source track. Click the count beside its name to show them. The count lights up when a hidden part is soloed or muted.
- Press ~ to fill the workspace with the focused window and again to go back.
- `RuinSurface` sends the host only the 256 by 128 tiles that changed. The log notes any 10 seconds with frames over 33 ms, split into host, render and paint time.
- Marker, tempo, time signature and new automation lane edits are undo steps. Run marker changes through `editMarkers()` instead of dispatching their events directly. Ctrl+Z closes an open context menu and undoes.
- Drag across empty lanes or Ctrl+click clips to select a group. Ctrl+A selects the arrangement. Move, trim, Alt+drag to copy, duplicate, split or delete the group in one undo step. Ctrl+J joins adjacent clips on one track. The inspector and right-click menu show group actions.
- Double-click a MIDI clip for the piano roll. Click or drag along its keys to play the track's instrument. Hear also sounds notes as you add or move them. The tools are Select, Draw, Paint, Slice and Erase, on the number keys 1 to 5. With Select, double-click adds or deletes a note, drag moves it, an edge trims it and Shift+drag sets velocity. Draw sets the length as you drag. Paint fills the grid along the stroke, and Shift keeps one pitch. Right-drag erases with any tool, and a right-click on a note opens its menu. Steps toggles notes at the selected division. Choose Velocity, CC, Bend or Pressure below the piano roll. Click CC again to choose a controller number. Double-click for a new controller event, drag to edit or Alt+click to remove it.
- In the piano roll, drag a rectangle or Ctrl+click to select notes. Use the arrow keys to nudge or transpose, Shift+Up or Down for octaves, Shift+Left or Right to change length, Q to quantize, Ctrl+E to split, Ctrl+J to join, Ctrl+D to duplicate and Alt+drag to copy. The bar above the notes has the same edits plus Legato, Half time and Double time. Apart from Duplicate, they act on every note when none is selected. Drag either end of the brace in the ruler, or Alt+drag a note's edge, to stretch the selected notes. Hold Ctrl while dragging to ignore the grid. Each stroke or edit is one undo step, and undoing a delete selects the notes again. Pieces from Split carry no per-note expression curves. Ctrl+C, X and V use a workspace note clipboard. Click an empty lane to place the paste marker. With no marker, paste starts at the playhead. Edits that exceed the clip length or pitch range are rejected as a group. The roll opens with the whole clip in view, and Fit returns to that. Alt+wheel scales the keys. Other parts shows what the other tracks play behind these notes. The key button beside them sets the song key, from a list of scales or by reading the notes of the pitched tracks. While Keep notes in the scale is on, notes you draw, drag or nudge stay in it, and groups move by scale degree. Notes already outside are outlined, never changed until you choose Move into the scale. Pasting and Steps are not held to it, nor are Drum Grid tracks. The key, scale and lock are saved with the project.
- Double-click an absolute automation lane to add a point or a clip-based lane to create a region. Drag a region or its edges to move or resize it. Double-click inside the region to add a local point. Lanes draw the curve the engine plays, against a scale in the target's own unit, and show the value under the playhead. Drag a point to move it, holding Shift to ignore the grid. Alt+drag a line to bend it, Alt+click a point to remove it, or double-click a point to type its value. A box beside the pointer reads out every drag.
- Mixer I/O lists available audio and MIDI destinations and sends. Drag a send level vertically, toggle the send, or switch it between pre-fader and post-fader. A route change closes the picker when MAGDA publishes its new revision.
- The Project page and command search open Ruin panels for project format, metadata, audio and MIDI export, and autosave browsing. Use Tab between metadata fields and Shift+Enter for a comment line break. Apply commits the draft and Cancel discards it. Audio export includes WAV, FLAC, Opus, MP3, presets, dither, stems and selected tracks. The destination chooser, overwrite checks, rendering, recovery confirmation and older autosave chooser use the existing host services.
- Drag the separators in Arrange to resize the headers, inspector or lower dock. Use the footer to hide and restore them. The lower dock switches between the device chain, tracks, clip inspector, Flow and Mixer. Drag a mixer level vertically or pan horizontally. Double-click to reset. A window moved to its own desktop window shares the project, selection, undo and engine. Close view returns to the main window. Signal flow stays in the main window because its probe follows one processor at a time.
- Right-click the ruler to place a marker, click a marker to seek, drag to move, double-click to rename or right-click to delete. Shift+A folds automation lanes. Click a folded lane to expand.
- Select **Flow** or the **Signal flow** window. Pick a track, play a passage, then click a processor or use the arrows to move along its chain. **Settings** opens that processor in Devices. **Dock in Arrange** puts the comparison below the timeline. In the dock, use **Expand** to return to the full graph.
- Blue shows the selected processor's main input and mint shows its main output. The waveforms use the same amplitude scale. The log spectrum separates mid from side (violet). The stereo plot shows side horizontally and mid vertically. RMS change compares the same time window at both ports. Latency and effect tails can move audio between windows. The band readout compares spectral peaks below 160 Hz, from 160 Hz to 1.28 kHz, and above 1.28 kHz. Hold freezes the current comparison.
- **Outputs** lists the destination and active sends. Click a bus to follow it, or toggle to **Inputs** to trace its sources and the selected device's sidechain. Use the page button for additional connections. These links navigate the existing mix. Use **Routing** to edit connections.
- For R29 A and BFG23, use the editable project to inspect individual layers, inserts and shared buses. The Play instrument exposes its main output and incoming MIDI. The note display identifies the last note-on received at the selected processor. It does not isolate an individual voice in a chord or expose a plug-in's internal stages. The scope follows one processor in the desktop session and ignores offline renders.
- Effect chains work the same way in the Arrange dock, the inspector, Mixer and Devices. Click a device to select it and adjust its main controls in place. Double-click it, press Enter or choose **Open** for its own window. The dot bypasses it and **×** removes it. Drag it to reorder. The **+** between two devices inserts there. Right-click for insert, replace, move, presets and modulators. Delete removes the selected device while the chain has focus. Undo restores it. On a wide window, Mixer also shows the selected channel's full chain beside the strips.
- Click a Drum Grid, in a chain or beside its track name, to open the drum kit. Click a pad to hear and select it, then click a file on the right to load it. The pad keeps its level, pan, envelope, tuning and effects, and the change is one undo step. The arrow at the left of a file plays it without loading it. The arrow buttons or the Up and Down keys load the previous or next file. Drag a file, from the list or from Explorer, onto any pad. Drag a pad onto another to swap them. Drag the orange flags on the display to set where the sample starts and ends. The list follows the selected pad's folder until you open another folder, and the target button returns to it. All folders searches the sample index. More shows every control of the pad's sound, and All devices or Escape goes back to the chain.
- Both sample lists show the note each file holds, worked out from the sound, with C3 at 60. Green notes fit the song's key. A grey note comes from the file's name because the sound itself has none that is clear, as with noise, chords, melodies and most hats. In key hides files that do not fit. The key is set in the piano roll. In the drum kit, the display shows the pitch the pad sounds at with its tuning, and Tune to moves it to the nearest note in the key, or the nearest note when no key is set, in one undo step.
- Samples lists each file's waveform, note, length and size. Click a column title to sort and again to reverse. The arrow beside a file plays it, a double-click uses it, and each part of the path is a way back up.
- On Devices, select a device for real-unit controls, presets or sidechains. Drag a parameter, hold Shift for fine control, double-click to reset, or click the value to type. The sound follows the drag, the release is one undo step and Escape puts the value back. Auto targets that parameter on a new automation lane. Vendor editor windows stay native. The device chain shows a plug-in's own window where the gallery has captured one.
- F12 opens Samples. Use the location list, Up, Refresh and type-to-filter. Right previews and Left stops. Enter opens the selected folder or inserts a file at the playhead. Preview audio uses the configured stereo pair and the existing device manager. Folders are read on a worker and obsolete requests are ignored.
- Open Project for Workspaces, Edit history, Shortcuts, Studio guide, Preferences and Audio settings. The three saved layout slots use separate Workspaces/Ruin-1.json through Ruin-3.json files in the application data directory. History checks the displayed state before jumping or naming a checkpoint. Ctrl+Tab starts control navigation in the active window and then moves between windows. Tab or Shift+Tab moves the focus ring, Enter activates and Escape exits. A focused control updates the native surface title.
- Preferences uses a draft with validation and stale-value checks. Hardware and shortcut actions take effect individually. Audio changes are rejected during playback and recording. Ruin displays recovery choices, overwrite confirmation for stems, progress and cancellation for render, hardware capture, media collection and missing-file searches. Native file choosers, project services and render workers retain their existing duties. The workspace ABI is 2. The host and Rust library must be staged together.

- Double-click an audio clip for the waveform editor. The display uses source seconds. Type levels, fades or tempo, select the stretch algorithm and fade shapes, or toggle loop, reverse and crossfade. Double-click to add gain or warp points. Drag edits a point and Alt+click removes it. Shift+click a gain point toggles step interpolation. Warp boundaries stay fixed.
- Racks on Devices lists nested chains. Select a branch for level, pan, output, bypass, mute, solo, zones, round robin and nested device insertion. Sampler opens the same file browser targeted at the track or selected chain. F11 opens grouped Ruin controls for an internal instrument and the vendor editor for an external one. Expand controls works on the selected device. Parameter names determine groups, while edits use the original device path, parameter index and expected name. Drag previews the change and releasing commits it. Double-click resets, Shift-drag adjusts finely and Auto creates a lane.
- In Automation choose + Lane for volume, pan or tempo, either as absolute points or regions. Right-click points for value and interpolation, regions for duplicate, rename, loop settings and deletion. Lane options include folding, clearing and deletion.
- Right-click Session scenes for duplication, ordering, naming and deletion. Right-click occupied slots to edit launch quantization and follow actions. Empty slots can be armed for recording on supported engines. Capture to Arrange and Finish use the existing Session jobs scoped to this desktop. Never start recording as part of a layout check.

- Capture in the toolbar or on Project opens a frozen view of recent audio and MIDI. Drag to select, preview at reduced gain or keep the selection on a new track. Refresh takes a new snapshot. Expired audio and stale project revisions are rejected.
- AI Chat on the toolbar or Project uses the existing agent backend. Enter adds a line, Send submits, and Escape closes without sending. A pending Classic draft blocks submission. The transcript shows the latest 32,768 characters. Stop waiting does not cancel a remote Ascend turn. Built-in edit approvals use a paged Ruin review. Escape declines and request-wide approval requires a second click.

- On Devices, Mods opens modulators and macros. Create LFO, envelope, random and follower sources, set their values, and link or unlink the listed parameters. Choose + Curve and Edit curve to draw a custom LFO. Double-click to add, drag to move and Alt-click to delete. Use grid snap, step or corner shapes, bend, inversion or seven presets. Release requests an engine preview. Apply commits one undo step. Only controls allowed by the existing service can be linked. Changing the project revision elsewhere closes the editor.
- T and the lower-left tool button select pointer, pencil, eraser or arrangement split. Preferences includes pencil note editing, mixer effect slots and timeline scrollbar placement and auto-hide. Pencil mode draws to the end of a drag. Ctrl+drag still selects a region.
- Startup recovery, missing-media relinking, engine conversion, update notifications and dirty project decisions use the same Ruin notice queue as export. Discard requires a second choice. A missing response cancels the operation. The OST Maker reload prompt checks the project, modification time and unsaved state again before accepting.

- The toolbar shows roughly three seconds of stereo peaks with short peak holds. Mixer meters use a fixed level gradient. Thin meters below arrangement controls follow the same live track levels.
- Press **V** for **Sound**, which shows the whole mix at once: master spectrum with held peaks, waterfall, every track's spectrum, loudness, stereo field, mono safety, waveform and a song map. Point at a frequency to mark it in every panel and list the loudest tracks there. Click a track to select it. Double-click a panel to enlarge it and Escape to return. Spectrum, Track spectra, Loudness and Stereo field can also be docked as separate windows.
- Track spectra come from [post-fader taps](../magda/engine/exec/TrackTaps.hpp) that run only while a window shows them, for up to 64 tracks. Mono safety compares each band of the stereo mix with its mono sum and marks bands that cancel. Hold freezes the display and Reset clears the history. CPU shows callback load and per-track load where available. Closing the window releases the readers. [sound.rs](../frontend/src/sound.rs) draws the panels and [RuinExplore.hpp](../magda/daw/ui/windows/RuinExplore.hpp) measures them.
- Preferences > Remote clients shows named grants and current connections without exposing tokens. Changing scopes, disconnecting and forgetting require confirmation. Requests from clients stay denied until a future request after approval. AI Chat's provider button selects MAGDA agents or an Ascend provider and model without sending a message.

- Music in Arrange and Piano roll opens chord, groove and track preset editors. Detect fills a draft. Confirming Apply rebuilds the chord track in root position. Sending an existing chord clip preserves the destination instrument and rejects overlaps. Drag groove slots vertically and double-click to reset. Confirm overwrites before saving templates or applying presets to existing tracks.
- In Samples choose Media index, type a full-text query or tag and press Enter. Filter by shape, page through results or find similar samples if embeddings are available. Search uses the existing index. Pin adds a folder to browser favorites.

- Preferences > API keys shows configured providers. Add or replace reads the clipboard only after confirming Paste and save. Keys stay in the host and MAGDA's existing configuration. Removing a key also requires confirmation. No connection test runs automatically.

- Find Monolith Recorder in command search. Record master requires confirmation. Hide leaves capture running and the toolbar shows its state. Stop and build runs the existing slice processor. Click a waveform region to preview it. Change the mapping, octave and slice before adding an undoable sampler track. The native recorder supplies capture, map parsing and preview. The Rust surface owns the visible controls.

- Advanced in Preferences adds models, library paths, MIDI clock and Link, WebSocket and MCP listeners, OSC and playback defaults. These are saved startup settings. Restart to pick up changes. Enabling background features needs confirmation. Use | between plug-in folders or MIDI clock output names. Link and external MIDI clock input are mutually exclusive.

### Song, media and device editors

When OST Maker selects a section, Arrange fits its beat range once. Repeated engine snapshots preserve later manual scrolling. Other editors stay open. Click the scope badge to return to the section and review which edits affect the song.

Preferences > Downloads manages local assistant, speech, command, sample tagging, beat tracking and separation models. It uses the saved paths. Transfers continue when the panel closes. Downloads, removal and load changes require a second click.

Audio and MIDI > Controllers manages registered controller profiles, device inputs and outputs, global bindings and Lua script assignments. Profile and script changes require confirmation. MIDI input conflicts are rejected, and a controller with project bindings cannot be removed from this panel.

In Samples, open Media index and choose Metadata to edit family, shape, tempo, key, scale and tags. Save applies only the changed fields. Replacing tags requires a second click. A row changed by another writer is rejected inside the database transaction.

Internal step sequencers have a Pattern view. Drag up or down for mono pitch or poly velocity. Double-click a step to toggle the gate. Select a note to set its pitch or velocity. Randomize requires confirmation. Copy MIDI uses the clip clipboard. Convolution devices use Load IR to select a file through Samples.

In the sampler instrument view, Map opens a key and velocity editor. Drag a zone to move its root and ranges, drag its edges to trim, or click a field for precise values. Drop a file onto a key to add a zone. Click the source name to preview a replacement in Samples. Changing a range keeps the source and markers.

### Appearance

In Preferences > Advanced, choose Appearance (Look at compact widths). The arrows cycle through built-in, factory and installed user themes. Studio dark uses the shared OST Maker palette. Other themes use MAGDA's resolved surface, text and control colours. The mint local and violet agent badges retain their labels and colours. Adjust text size, device spacing, full track tint and the colour policy for new clips. Apply saves the draft. Cancel discards the draft.

Palette / files opens the track colour editor. Select a swatch or press +, then enter six hexadecimal digits and a name. Up to 16 colours are supported. Remove all entries to use the defaults. New projects use the saved palette. To include the open project, toggle the scope before returning to settings and applying. A changed project or saved palette invalidates that update.

Import theme validates a local JSON file and adds it to the Themes folder. Save template writes an editable light or dark JSON file. Both file actions run independently of Apply and refuse to overwrite an existing file. Cancelling preferences leaves those files on disk and keeps the current theme selected.

### Gain staging, plug-ins and media

- In Mixer, select a channel and open Gain staging. Set the target peak and choose Match target or Agent proposal. Measure peaks while playing a representative passage. Hide leaves capture running. The meter shows the loudest level seen, with an amber target and red clipping indication. Silent devices keep their gain.
- Review trims freezes the capture. Send to agent explicitly sends measured levels, device names and internal settings to the configured agent. Review the current and proposed gains before applying. Apply trims makes one undo step. Discard ignores late replies. Playback, selection and independent clip edits can continue. Changes to the project, tracks, devices or automation invalidate the capture.
- In Devices, choose Configure for a loaded device. Assign parameters to Visible, Mini FX or Agent. Column buttons act on the filtered set. Internal devices expose Mini FX assignments. Expanded controls can cycle between the assignments and all controls. Their dial arcs follow the parameter value and live drag preview. Text and slider styles are also available.
- For hosted devices, edit units, limits, center, scale and labels. Separate choice labels with a vertical bar. Detect uses the loaded parameter descriptions. AI detect requires confirmation before sending ambiguous parameter details to the configured provider. Detection updates the draft. Revert restores the opened values. Confirming Save settings updates instances across projects. A changed file or concurrent writer rejects the save.
- From Devices or Preferences > Advanced > Library, open Plug-ins. Save custom folder changes first. Scan new checks the saved paths and skips exclusions. Rescan all retries previously failed plug-ins and clears the exclusions after discovery. Both actions require confirmation. Allow retry removes a single exclusion. Last report reads up to 512 KiB. Discovery runs on a worker before MAGDA starts its existing out-of-process scanner. Stop during discovery discards pending results after traversal.
- In Samples, navigate to a folder below a drive root and choose Index folder. Choose new and changed, only new, or re-index all. Optional tags, folder names, tempo measurement and local similarity analysis apply to the index. Confirm before scanning. Hide to keep editing. Stop leaves completed entries in place.

### Development fallback and release checks

F4 restores Classic in the main window. Native file pickers, audio driver panels and vendor editors still use the host or operating system. The original Samurai panel remains in Classic. OST Maker launches its Ruin workbench from the desktop. Ruin presents device parameters through shared controls and dedicated editors for supported instruments. A loaded instrument can have additional vendor-specific controls in its own editor.

Windows UI Automation exposes visible, labelled Ruin controls, including modal actions. Keyboard activation follows the same gesture path as pointer input. Drag-only track controls have read-only descriptions. Timeline graphics and custom editors still need screen-reader review. The Windows release checks below exercise a real output device, installed scanner, vendor editor and external process boundary. The optional live provider test creates a real conversation and needs its own authorization.

If the Rust library is missing, rejects the host ABI, or fails to return a frame, the host retains or restores Classic. `MAGDA_RUIN=0` disables both integrations at launch. The native desktop and the Classic rendering adapter have separate dependencies.

## Classic rendering adapter

MAGDA uses [Ruin 0.185.1](https://github.com/Azazel-Labs/Ruin/tree/5423bc18f19992c1ce69d5bcfdc6d842a300a064) for its shared Windows desktop UI. The host loads the pinned C ABI dynamically. All MAGDA control styles derive from [ruin::Controls](../magda/daw/ui/themes/RuinControls.hpp). Edit the [shared stylesheet](../magda/daw/ui/themes/magda-ruin.css) for the workspace, surface, typography and menu rules. Palette values come from the active MAGDA theme.

### Classic boundaries

- The workspace uses flex rows and columns for the Studio Bar, transport, capture strip, footer, docks, splitters, master desk and track controls. The native component bounds follow the CSS rectangles. Detached windows and hidden panels stay under the existing workspace controller.
- The arrangement and editor rulers use the same retained geometry for painting and hit testing. Loop, range, playhead and zoom actions still use the existing gesture and undo code. Clips, MIDI notes and automation clips share trim targets and preserve a move target for short events. The piano roll and keyboard use the same folded-row mapping. The channel rack excludes separators between beats.
- [RuinPaint](../magda/daw/ui/themes/RuinPaint.hpp) applies CSS text and shape masks using the current brush. This keeps gradients and track colours intact in editors, mixer strips, devices, analyzers, browsers, settings, dialogs and the Samurai panel. It preserves native rendering for unsupported scripts, symbol fonts and multiline editing.
- JUCE remains the native window, focus, accessibility, keyboard and pointer event host. MAGDA still draws custom geometry such as waveforms, paths, meters and playheads with native graphics. The audio engine, MIDI processing, VST scanner, plug-in hosting and vendor editor windows are outside the renderer.
- All Ruin calls run on the message thread. A retained document handles raster cache misses and recycles after 1,024 renders. The pixel cache holds up to 32 MiB across 1,024 entries. A separate cache holds up to 32 layout documents without component pointers. A new theme colour, display scale or geometry selects a different cache entry. Large editor surfaces use small scalable tiles.

## Build and stage

Build the Windows x64 Release targets `magda_daw_app` and `magda_juce_tests`. The C++ build alone produces a Classic-capable executable. The staging script also builds `magda_frontend.dll` using the locked Cargo manifest, Rust 1.93.0 and MSVC. For the Classic adapter, build the pinned source with Rust 1.93.0 and the MSVC toolchain in a separate Ruin checkout.

```powershell
git checkout --detach 5423bc18f19992c1ce69d5bcfdc6d842a300a064
cargo +1.93.0 build --locked --release -p ruin-capi --target-dir target
```

From the MAGDA repository, run `.\scripts\stage-ruin.ps1 -Runtime C:\path\to\Ruin\target\release\ruin_capi.dll`. In the MCPMusic workspace the script defaults to the same versioned DLL built by OST Maker's `build_ruin.py`. Pass `-Build` to override the default `build-release` directory.

The script copies `magda_frontend.dll`, `ruin_capi_0_185_1.dll` and [magda-ruin.css](../magda/daw/ui/themes/magda-ruin.css) beside the Release application and test executable. Restage after editing the stylesheet. MAGDA loads it once per process. Missing files, incompatible ABI versions (expected 19) or missing functions leave JUCE rendering active. Set `MAGDA_RUIN=0` before starting MAGDA to disable Ruin explicitly.

## Test

From `frontend`, run `cargo +1.93.0 test --release --locked --lib` and `cargo +1.93.0 clippy --release --locked --all-targets -- -D warnings`. Set `MAGDA_RUST_SNAPSHOTS` to an existing absolute folder for example renders of every page. The Windows `Rust desktop` test loads the actual staged DLL and dispatches edits into a disposable model in the test process. It requires the DLL when `MAGDA_RUIN=1`.

Run each mode in a fresh process. Setting `MAGDA_RUIN=1` makes the gallery test require a working renderer. Set `MAGDA_STUDIO_SNAPSHOTS` to an existing absolute directory for gallery and toolbar PNGs.

```powershell
$test = '.\build-release\tests\magda_juce_tests_artefacts\Release\magda_juce_tests.exe'
foreach ($mode in '1', '0') {
    $env:MAGDA_RUIN = $mode
    foreach ($suite in 'Rust desktop', 'Ruin workspace', 'Remote Service Live', 'Time ruler clicks', 'Timeline Extreme Zoom Paint Tests',
                       'Arrangement Row Alignment Tests', 'Arrangement Vertical Scroll Tests',
                       'Plugin Gallery Tests', 'Studio Bar Tests', 'Runtime Theme Tests',
                       'Transport Layout Fonts', 'Repaint invariance') {
        & $test $suite
        if ($LASTEXITCODE) { throw "$suite failed with MAGDA_RUIN=$mode" }
    }
}
Remove-Item Env:MAGDA_RUIN
```

For a repeatable 1920 x 1080 synthetic rendering exercise, run `cargo +1.93.0 test --release --locked --lib measure_streamed_frames -- --ignored --nocapture` from `frontend`. This measures Rust event processing and drawing, excluding native projection, monitor presentation, hardware and audio latency.

### Windows release checks

Run the following with the DAW closed. These opt-in suites exercise the staged front end in the test executable. The audio test opens the default shared WASAPI output twice with silence and no input. Set MAGDA_VERIFY_LOW_LATENCY to 1 to exercise the low-latency shared driver between those opens. Set the VST3 path to a trusted installed effect that has an editor and supports state restoration. The device test uses the installed MAGDA scanner without rescanning the library. The bridge test uses a temporary local launcher with a known reply, without contacting a model or passing project data. Remote WebSocket Live exercises the remote API through a loopback client.

```powershell
$test = '.\build-release\tests\magda_juce_tests_artefacts\Release\magda_juce_tests.exe'
$env:MAGDA_VERIFY_AUDIO = '1'
$env:MAGDA_VERIFY_PLAYBACK = '30'
$env:MAGDA_VERIFY_VST3 = 'C:\Program Files\Common Files\VST3\OTT.vst3'
$env:MAGDA_VERIFY_BRIDGE = '1'
$env:MAGDA_VERIFY_WINDOW = '60'
try {
    foreach ($suite in 'Remote WebSocket Live', 'Engine Offline Render Tests', 'Ruin release agent', 'Ruin release devices', 'Ruin playback stress', 'Ruin release window') {
        & $test $suite
        if ($LASTEXITCODE) { throw "$suite failed" }
    }
} finally {
    Remove-Item Env:MAGDA_VERIFY_AUDIO, Env:MAGDA_VERIFY_PLAYBACK, Env:MAGDA_VERIFY_VST3, Env:MAGDA_VERIFY_BRIDGE, Env:MAGDA_VERIFY_WINDOW
}
```

The playback stress test runs for 8 to 120 seconds. It plays six sustained notes on each of six native Poly Synths into private buffers while the display clock drives a disposable arrangement, scrolling and mixer updates. WASAPI receives silence. The test checks signal, callback timing and frame delivery. An xrun count of -1 means that the device does not expose that counter. Callback timing cannot establish whether a physical output glitched.

The review window displays a disposable piano and cello arrangement for up to the requested seconds (maximum 180). It checks Ctrl+Tab, Return and Escape through the native key handler. Inspect the command results and mixer in Windows UI Automation. Confirm that the two faders report their values, the correct edit owners and the agent's location. Press Close after dismissing the palette. Controls in this window cannot edit an installed session.

## Release review

Keep development builds separate from the installed studio until the interactive release checks above pass. F4 is a fallback during development. A passing build alone does not establish release readiness.

Before packaging, compare Arrange, Session, Mixer, piano roll, Automation, Devices, Steps and Project with OST Maker's Graph, Song, production and review surfaces. Check the shared studio palette, type scale, control sizing, selected and disabled states, readable meters and timeline contrast. Exercise pointer capture, keyboard focus, shortcuts, menus, scroll position and feedback during playback at compact and wide sizes and fractional Windows scaling. Verify export, recovery and plug-in editor round trips on disposable projects before updating the installation.

## Update an existing installation

After testing, use `.\scripts\stage-ruin.ps1 -Package` with the same runtime and build options. This creates a local update under `build-release\ruin-update` and verifies its SHA-256 hashes against the staged files. The package records the current installed executable hash to prevent replacing a later build.

Save and close MAGDA and let any renders finish. From a PowerShell session with write access to Program Files, run `.\build-release\ruin-update\install-ruin.ps1`. Add `-CheckOnly` to verify the files without installing. The installer refuses to run while MAGDA or its CLI is running. It backs up the previous files in the installation directory and swaps the executable last. It leaves projects, settings and profiles alone. Launch the installed MAGDA as usual.
