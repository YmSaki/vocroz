# Joining as a performer

[Back to contents](README.md)

This guide is for performers who join as clients.
It explains how to join with the invite URL from the host operator and send your microphone to the host.

## What you need

- A Windows PC with VOCROZ installed ([Installing and updating](install-and-update.md))
- A microphone or audio interface
- The invite URL from the host operator
- Headphones, if you want to hear the return monitor (with speakers, the sound leaks into your microphone)

## 1. Start the client

Use one of the following.

- Open the invite URL in a browser and press "VOCROZ で開く" (Open in VOCROZ). The client screen opens with the invite already filled in.
- Start "VOCROZ（子機）" from the Start menu and paste the invite URL into the "Invite code or URL" field.

If "VOCROZ で開く" does not work on the invite page, copy the invite with the page's "コピー" (Copy) button and paste it into the client.
Paste the whole invite as it is. The second half is used to verify the host.

Opening the client from a browser does not join automatically. Check your microphone, then ask to join yourself.

## 2. Choose and check your microphone

In the "Send" section, you can set up your input before joining.

| Item | Description |
| --- | --- |
| Input device | The microphone or audio interface to use. "No input" is also available |
| Channels | "Mono" or "Stereo". Keyboards and audio interface line inputs can be sent in stereo |
| Also send app audio | When checked, sends the sound playing on this PC (such as a backing track) on a channel separate from the microphone. Off by default |
| MIDI device | Choose a keyboard or other device to send MIDI to the host ([Plugins, VSTi, and MIDI](plugins-and-midi.md)) |
| Input level | Meter for your microphone level |
| Send level | How loud your sound is sent to the host (-60 dB to +12 dB, 0 dB at first) |

Speak into the microphone and check that the "Input level" meter moves.

Choosing a microphone does not send anything.
At first the button shows "Send muted", and your audio and MIDI are not sent to the host.

## 3. Request to join

Press "Request to join". The state at the top changes as follows.

| Shown | Meaning |
| --- | --- |
| Checking invite | The invite is being checked |
| Authenticating | Asking the host to join |
| Waiting for approval | Waiting for the host operator to accept ("Waiting for the host of "{session}" to accept.") |
| Connecting | Accepted. Connecting to the host |
| Connected | Connected to the host ("Connected to "{session}".") |
| Reconnecting | The connection dropped and is being restored |
| Cannot connect | The connection failed. The reason is shown on the screen ([Troubleshooting](troubleshooting.md)) |

To stop while waiting for approval, press "Cancel".

## 4. Start sending

When the state is "Connected", agree on a cue with the operator and press the "Send muted" button.
It changes to "Sending", and your audio and MIDI are sent to the host.
Press it again to stop sending; it returns to "Send muted".

Only you can operate your send mute. The host cannot unmute it.
The host operator may also have muted your channel on the host side. In that case nothing reaches the venue even while you are sending.

## 5. Leave

When you are done, press "Leave".
If you close the client screen while in a session, VOCROZ asks you to confirm, because closing disconnects you from the host and stops sending audio.

## If the connection drops

If the connection drops for a moment, the client reconnects by itself ("Reconnecting").
When it reconnects, you return to the same channel on the host.
If the connection stays down for a long time, the state becomes "Cannot connect". Ask to join again with the invite URL.

## Changing channels or app audio

- If you switch "Channels" between mono and stereo, or turn on "Also send app audio", while connected, a new channel is added on the host. New channels start muted on the host, so let the operator know.
- If your microphone disappears, "The selected microphone is missing." is shown. Reconnect it or choose another input.

## Return monitor

You can hear the other performers and the backing without your own voice.
See [Return monitor](return-monitor.md).

## Notifications and updates

"Notifications" at the top shows past notifications.
"Check for updates" checks for a new version. Update only after you leave ([Installing and updating](install-and-update.md)).
