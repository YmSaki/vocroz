# Routing

[Back to contents](README.md)

In routing you create buses and build paths that send sound from channels to buses and extra outputs.
Press "Routing" in the mixer toolbar to open it in a separate window.
Closing the window with "Close" does not stop the audio.

## Changes do not affect the sound until you press Apply

Changes in the routing window are not applied to the sound right away.
Each time you change something, the engine checks it and shows the result at the top of the window.

| Shown at the top | Meaning |
| --- | --- |
| This is the applied routing. Changes do not affect the sound until you press Apply. | Nothing has been changed yet |
| You have unapplied changes. No problems found; ready to apply. | Press "Apply" to hear the changes |
| There is a feedback loop through a delay node. Approve the loop to apply. | Check "Approve the loop" to enable "Apply" |
| Another reason (for example: Cannot apply: a loop does not pass through a delay node) | The name of the problem item is shown in parentheses. You cannot apply until it is fixed |

- "Apply": applies the changes to the sound.
- "Discard changes": throws away unapplied changes and returns to the applied routing.

## What you can edit

| Section | Description |
| --- | --- |
| Buses | "Add bus" creates a bus. The type can be "User" or "Cue (monitor)" |
| Extra outputs | "Add output" writes to other channels of the output device (for example Channels 3–4). The Master plays from the main output (channels 1–2) |
| Delay nodes | "Add delay node". Feedback loops are only possible through a delay node (3–2000 ms), and only after approval |
| Sends | "Add send", then choose the source, destination, and tap point ("Post-fader" or "Pre-fader"). Channels always feed the Master. New sends start muted |
| Manual input delays | "Add manual delay". Adds delay per channel (0–1000 ms) to line up arrival times |
| Plugin inserts, instruments (VSTi), MIDI routes | [Plugins, VSTi, and MIDI](plugins-and-midi.md) |

Each item can be removed with "Remove". You can rename items in their name field.
Pre-fader sends are only possible from channels and buses.

## Adjusting levels (buses, instruments, sends)

Use "Bus, instrument, and send levels" at the bottom of the window to operate the faders and mutes of the applied buses, instruments, and sends.
Faders work as in the mixer ([Mixer](mixer.md)).

Changes here take effect immediately, without pressing "Apply".
New sends and instruments start muted, so unmute them here.
When nothing is applied, "No buses, instruments, or sends are applied." is shown.

## Example: a monitor mix for the venue

1. "Add bus" and set its type to "Cue (monitor)".
2. "Add output" and choose the output channels for that monitor.
3. "Add send" from each channel to the bus, and from the bus to the output.
4. Press "Apply".
5. In "Bus, instrument, and send levels", unmute the sends and set the bus and send levels.

To send remote performers a mix without their own voice, use the [Return monitor](return-monitor.md) instead of routing.
