# MAGDA production workflows

## Set up the room

Use **Layout** on the studio bar or **View > Workspaces**. Compose opens AI Studio and the piano roll. Beat making pairs the sample browser with the channel rack. Arrange and Mix reclaim the editor area. Master selects the master bus and opens its devices and meters.

Detach the inspector, browser or editor from Layout. Closing a floating panel docks it. Double-click the editor divider to maximize or restore it. Use **Go to window** to bring an open window forward. **Save layout** and **Recall layout** keep three arrangements on this machine. **Previous layout** switches back after a preset or recall.

## Program a kit

In **Beat making > All channels**, each loaded Drum Grid pad has its own row. Click the lamp to mute or unmute a pad. Double-click a pad name with a pattern to open the drum grid. Click an empty step and drag to add hits, hold Shift for accents at velocity 127, or right-drag to erase. Release to commit a whole stroke as one undo step. Open **Velocity** to draw dynamics beneath the buttons.

For a four-on-the-floor groove, select the kick and choose **Fill steps > Every four steps**. Select the hat and choose **Offbeat eighths**. Fills preserve existing hits in occupied cells. In the drum grid, right-click a pad label for **Fill steps** or **Edit hits**.

## Paint notes

With the pencil active, hover over an empty cell to preview pitch and length. Shift-drag to paint a run, or right-click the grid and enable **Paint with pencil** for repeated strokes. The first note anchors the spacing. Drag across rows for a rising or falling line. Release to commit or press Escape to cancel.

Under **Theory > Performance**, use **Quick chop** for eighths, sixteenths or thirty-seconds. The last slice keeps the original ending. Use **Velocity** to build or fade a roll, or accent each beat. **Quantize halfway to 1/16** moves starts halfway toward the nearest sixteenth while preserving duration.

## Write and audition

Select notes and use **Theory > Performance** in the piano roll. Without a selection the tools work on eligible notes in the clip. Strum and arpeggiate group simultaneous notes. Swing moves straight offbeat sixteenths to 60%. The tools skip keyswitches, notes with per-note expression and notes crossing the visible clip boundary.

In the channel rack, select a row and open **Fill steps**. The performance entries affect existing hits at the row pitch throughout its current clip. Right-click a pattern to duplicate it independently or as a linked ghost. Look for **Recently loaded** in the grouped plugin browser after loading a sound through the browser.

Use **A** and **B** to audition the target notes and proposal through the track instrument. This preview uses MIDI note events at project tempo. It does not reproduce arrangement automation or per-note expression. **Replace** changes the targeted notes, **Layer** keeps both, and **Discard** leaves the clip untouched. Accepted changes are one undo step.

Direct AI note requests use the same preview. **Review recent takes** keeps up to five proposals for the same source clip and target notes in memory. Editing the clip invalidates that comparison. Trying another take leaves the current clip intact. The built-in chat tool runtime asks before a mutation. A grant for the entire request expires at the end of that run. The review lists the actions in a batch in order. It resolves existing tracks, clips and top-level devices, and shows original and proposed values for supported fields. References to objects created earlier in a batch remain symbolic. The review describes requested edits and does not execute the batch or render predicted audio. Decline changes to block writes for the rest of this request. External agents and remote clients have separate execution paths.

## Arrange and mix

Right-click an empty marker lane to place a named section at the playhead. Right-click a marker to loop to the next one. The last marker gets four bars. Make a time selection and right-click an absolute automation lane to replace its selected range with a rise, fall, triangle, sine or four pulses. Undo restores the previous points.

Search **Commands** for routing, pre send, post send, device, a preset name or missing. Choose a result to reveal the source track. Missing results describe failed and unavailable devices in track chains.

### Audio routing graph

Choose **Layout > Audio routing graph**. Drag from a source on the left to Master, a group, a return, or Disconnect. You can also select a source and click the destination. Orange lines show active sends. Shift-click a group or return after choosing a source to toggle a send. New sends start post-fader at approximately -12 dB. Use the mixer to set the exact send level. The graph rejects feedback and leaves frozen tracks unchanged. Close the graph to undo a change.

### Windows VST3 isolation (experimental)

Right-click a VST3 in Plugins and check **Isolate in separate process on next load**. This preference applies to that plugin on this machine, including new live and offline engine instances. Reload the project to change existing instances. Each isolated instance uses a separate helper process. The native editor opens in a separate window. The scanner helper must be installed beside MAGDA, from the same build. A plugin's parameter slots keep the same numbers whether it is isolated or hosted directly. A project saved by an earlier build while a plugin with non-automatable parameters was isolated stores shifted slot numbers. Check that plugin's automation, macro and modulation targets after opening such a project.

A stopped worker leaves instrument outputs silent and passes effect inputs through. Reload the plugin to recover. Save regularly. Only the last captured state can be recovered if an instance stops. Verify a bounce by listening before delivery. Process isolation adds scheduling overhead. A stalled process can cause a dropout before bypass engages. The bridge flattens buses into up to 32 channels per direction, supports up to 16,384 parameters and 32 MiB state, and exposes one host program. Multi-bus routing, host preset lists, parameter display units and some transport information can differ from direct hosting. Use direct hosting for plugins that need those features. This isolates crashes and provides no security boundary for untrusted plugins.

### Master monitoring

The master analyzer reports sampled L/R peaks, stereo RMS, crest factor and the maximum observed sample peak. Double-click the meter area to reset the maximum. These are short-window monitoring values. They cannot certify integrated loudness or true peak.

## Keep versions and deliver

Use **Layout > Edit history and checkpoints** to label and revisit undo states. Branching discards the old redo path. Checkpoints expire with undo history. To keep a separate project, save first and choose **Save and switch to new version with media**. This makes a timestamped sibling project using Save As with media copying. The new version becomes active.

**Export > Presets** configures a listening MP3, 24-bit mix, floating-point WAV or dry/processed stems. Check the range and selected-track options before exporting. Presets preserve those options and disable normalization and dither.
