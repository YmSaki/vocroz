# Notifications and what to do

[Back to contents](README.md)

## How notifications appear

Errors, join requests, and similar events appear as notifications (toasts) at the bottom right. They do not block the screen, so you can keep working.
Notifications never cover the Master fader or mute button.

- Information disappears after 4 seconds; warnings and errors after 8 seconds. You can close one earlier with "Dismiss".
- Up to 3 are shown at once.
- "Notifications" shows the notifications displayed in that window, newest first, up to 100. The list is cleared when the window closes.
- The warning for a lost output device also stays in the status bar until it is resolved.

## Host notifications

| Notification | What to do |
| --- | --- |
| {name} asked to join. | Open "Join requests" and press "Accept" or "Reject" |
| {name} lost connection. Waiting to reconnect. | Wait. If they reconnect, they return to the same channel |
| {name} was disconnected. | Ask the performer to join again from the invite, or "Remove" the strip |
| The output device is gone. Master was muted for safety. Choose a new output. | Reconnect the device or choose another under "Output" in the status bar, check, then clear "SAFETY MUTE" |
| The engine did not shut down normally last time. All channels and Master start muted. Check the output and participants before unmuting. | Check the output device and participants before unmuting |
| The operation was not applied: {reason} | Read the reason and try again if needed. For "Another change happened at the same time. Please try again", just do it again |
| The level change did not reach the engine, so the display was reverted. | Move the fader again |
| Could not open the editor of {name}. | Reload the plugin and open the editor again |

For plugins, recording and playback, external output, and video, see the respective guides.

## Client notifications and messages

| Shown | What to do |
| --- | --- |
| The host did not accept the request | Check with the host operator |
| The invite has expired | Ask the host for a new invite |
| The invite was revoked | Ask the host for a new invite |
| The invite code or URL is not valid | Paste the whole invite URL you received again |
| This invite has no information to verify the host. Paste the invite URL exactly as you received it from the host | The second half of the invite URL is missing. Paste all of it |
| Could not verify the host. VOCROZ did not connect because someone may be impersonating it. Ask the host to send the invite URL again | Ask the host to send the invite again |
| Cannot reach the host. Check the network and firewall settings | [Troubleshooting](troubleshooting.md) |
| Reconnection timed out | Ask to join again |
| The host ended the session | The session is over |
| The microphone is missing. Check the connection or choose another input. | Reconnect the microphone or choose another "Input device" |
| The return monitor output device is missing. Reconnect it or choose another device. | Reconnect the headphones or choose another "Output device" under "Return monitor" |

## When the engine stops (host)

If the host's audio engine stops, the screen shows "The engine has stopped" and "Restarting and reconnecting. Controls are unavailable until the engine is back.", and VOCROZ starts the engine again by itself.
The restarted engine starts with every channel and the Master muted.

If it cannot be restarted, a dialog says "The audio engine could not be started or reached."
Choose Retry to try again, or Cancel to close.
If this keeps happening, create a [diagnostic report](diagnostic-report.md) and send it to support.
