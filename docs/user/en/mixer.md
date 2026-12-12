# Mixer

[Back to contents](README.md)

This is the main host screen.
From top to bottom: the status bar, the toolbar, the input channels, and the Master on the right edge.

## Status bar

| Item | Description |
| --- | --- |
| Session | Session name and state ([Getting started as the host](host-getting-started.md)) |
| Connected | Number of connected participants |
| Output | The output device. If the device disappears, "Output device lost" is shown until it is resolved |
| Warnings | Number of warnings (channels whose connection dropped, channels with NO SIGNAL, a lost output device) |
| Target latency | The upper limit of the jitter buffer for every channel |
| "Check for updates" / "Update and restart" | [Installing and updating](install-and-update.md) |
| "Join requests" | Opens the join requests panel. Shows how many people are waiting |
| "Notifications" | Shows past notifications ([Notifications and what to do](notifications.md)) |
| "Copy invite", "Replace invite" | Invite actions ([Getting started as the host](host-getting-started.md)) |
| "Create session" / "End session" | Start and end the session |

## Toolbar

| Button | Description |
| --- | --- |
| "Routing" | Opens the routing window ([Routing](routing.md)) |
| "Recording & playback" | Opens the recording and media player window ([Recording and playback](recording-and-playback.md)) |
| "Video" | Opens the video window (Production Editor) ([Video](video.md)) |
| "MIDI & VST instruments" | Opens the routing window, where instruments and MIDI routes are set up ([Plugins, VSTi, and MIDI](plugins-and-midi.md)) |
| "MIDI Panic" | Stops stuck notes immediately |
| "External output" | Opens the audio external output (SRTP) panel ([Audio external output](external-output.md)) |
| "Create diagnostic report" | Creates a report for support ([Diagnostic report](diagnostic-report.md)) |

"Virtual audio device" and "VST effects" are features under development. Pressing them only shows a notification that the feature is under development.
To insert a plugin on a channel, use the routing window ([Plugins, VSTi, and MIDI](plugins-and-midi.md)).

## Channel strips

Participants' channels are added from left to right in the order you accept them. The order never changes by itself during a show.
When there are no participants, "No participants yet. Copy the invite and send it to the performers." is shown.

Each strip shows, from top to bottom:

| Item | Description |
| --- | --- |
| Name and short ID | The participant's name and a short ID to tell people apart |
| Input type | When one person sends several inputs, shows "Mic 2", "App audio", "Stereo", and so on |
| Status | Shown only when there is a connection or signal problem (table below) |
| Connection stats | Jitter, Buffer, Late, Loss ("Connection stats" below) |
| Client MUTE | Lit when the performer has muted their own send. It cannot be cleared from the host |
| "FX" | Opens the routing window to set up plugin inserts |
| Meter and fader | Input level and volume |
| "MUTE" | The host-side channel mute |
| "SEL" | Highlights the strip (display only; the sound does not change) |
| "Return" | Turns the return monitor to this performer on and off ([Return monitor](return-monitor.md)) |
| "Remove" | Shown only on strips that are "Lost" or "Failed". Removes the strip |

### Status

| Shown | Meaning | What to do |
| --- | --- | --- |
| (nothing) | Receiving normally, or the performer has muted their send | Nothing |
| Connecting | Accepted and connecting | Wait |
| NO SIGNAL | Connected, but no sound is arriving. The channel is silenced | Check the performer's connection and microphone |
| Reconnecting | The connection dropped and VOCROZ is waiting for it to come back | Wait. If it reconnects within 120 seconds, it returns to the same strip |
| Lost | The time to wait for reconnection has passed. The strip stays in place | Ask the performer to join again from the invite, or remove it with "Remove" |
| Failed | A connection path could not be established. Hover over it to see the reason | [Troubleshooting](troubleshooting.md) |

### Telling mutes apart

- "MUTE": a mute set by the host operator. The performer's sound still arrives while muted, so you can check the input on the meter.
- "Client MUTE": the performer has stopped their own send. The host cannot clear it, so tell the performer.
- Pulling a fader all the way down (-inf) is not the same as muting.

### Connection stats

"Jitter", "Buffer", "Late", and "Loss" on each strip describe how audio from that performer is arriving.
Hover over them to see an explanation.

| Item | Meaning |
| --- | --- |
| Jitter | Measured variation in packet arrival |
| Buffer | How much audio is held to absorb it |
| Late | Share of audio in the last second that arrived too late to play. A longer target latency reduces it |
| Loss | Share that never arrived. A longer target latency does not help; check the network |

When the sound drops out, first see whether "Late" or "Loss" is high.

## Using faders

| Action | Result |
| --- | --- |
| Drag | Changes the level. Snaps to 0 dB near 0 dB |
| Ctrl + drag | Fine adjustment (no snapping) |
| Double-click the value | Type a dB value. Enter confirms, Esc cancels |
| Focus, then up/down arrow keys | Moves 0.5 dB per press; with Shift, 0.1 dB |
| Mouse wheel | Does not change the level (to prevent accidents) |

Channel faders range from -inf to +10 dB.
If a change does not reach the engine, "The level change did not reach the engine, so the display was reverted." appears and the fader returns to its previous position.

## Master

The Master is fixed at the right edge.
Its meter, fader, and "MUTE" work like a channel's.

When VOCROZ mutes the Master for safety, for example because the output device disappeared, the button shows "SAFETY MUTE" and "Stopped for safety" is displayed.
Choose the output device again, check the situation, and then press "SAFETY MUTE" to unmute. It never unmutes by itself.
