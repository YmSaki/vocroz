# Notifications and what to do

[Back to contents](README.md)

## How notifications appear

Errors, join requests, and similar events appear as notifications (toasts) at the bottom right. They do not block the screen, so you can keep working.
Most notifications show what happened on the first line and what to do next (the hint) on the second line.
Notifications never cover the Master fader or mute button.

- Information disappears after 4 seconds; warnings and errors after 8 seconds. You can close one earlier with "Dismiss".
- Up to 3 are shown at once.
- "Notifications" shows the notifications displayed in that window, newest first, up to 100. The list is cleared when the window closes.
- The warning for a lost output device also stays in the status bar until it is resolved.

## Host notifications

| Notification | Hint | Notes |
| --- | --- | --- |
| {name} asked to join. | Accept or reject in the approval panel. No audio arrives until you accept. | Press "Join requests" in the status bar to open the approval panel |
| {name} lost connection. Waiting to reconnect. | If the connection comes back, they return to the same channel automatically. Please wait. | |
| {name} was disconnected. | To let them continue, ask them to request to join again from the invite URL. | If they do not rejoin, you can "Remove" the strip |
| The output device is gone. Master was muted for safety. | Choose a new output, then unmute Master. | Reconnect the device or choose another under "Output" in the status bar, check, then clear "SAFETY MUTE" |
| The engine did not shut down normally last time. All channels and Master start muted. | Check the output and participants before unmuting. | |
| The operation was not applied: {reason} | The hint for the reason (examples below) | {reason} is replaced by the reason |
| The level change did not reach the engine, so the display was reverted. | (none) | Move the fader again |
| Could not open the editor of {name}. | Wait a moment, then open the editor again. | If it keeps failing, reload the plugin and open the editor again |

Examples of reasons and hints for "The operation was not applied: {reason}":

| Reason | Hint |
| --- | --- |
| Another change happened at the same time | Check what the screen shows now, then try again. |
| The target was not found | It may have been removed, or the participant may have left. Check the screen and try again. |
| This operation is not available now | Wait for the state to change, or finish the required step first (such as starting the session), then try again. |
| No response from the engine | Wait a moment and try again. If there is still no response, restart the app. |

For plugins, recording and playback, external output, and video, see the respective guides.

## Client notifications and messages

If you could not join or were disconnected, the "Connection" section of the client screen shows the reason and a hint.

| Shown | Hint | Notes |
| --- | --- | --- |
| The host did not accept the request | Check with the host operator, then request to join again. | |
| The invite has expired | Ask the host for a new invite URL. | |
| The invite was revoked | Ask the host for a new invite URL. | |
| The invite code or URL is not valid | Paste the whole invite URL as received, or retype the invite code. | |
| This invite has no information to verify the host | Paste the invite URL exactly as you received it from the host. An invite code alone cannot be used. | The second half of the invite URL is missing |
| Could not verify the host. VOCROZ did not connect because someone may be impersonating it | Contact the host by another means and ask them to send the invite URL again. | |
| Cannot reach the host | Check the network and firewall settings. If it still fails, open a UDP port on the host's router, or try over IPv6 or a different network. | [Troubleshooting](troubleshooting.md) |
| Reconnection timed out | Check your connection, then request to join again with the invite URL. | |
| The host ended the session | To join again, get a new invite URL from the host. | The session is over |

While connected, the following notifications may appear.

| Notification | Hint | Notes |
| --- | --- | --- |
| The microphone is missing. | Check the microphone connection or choose another input. | You can choose another one under "Input device" |
| The return monitor output device is missing. | Reconnect the device or choose another one. | You can choose another one under "Output device" in "Return monitor" |

## When the engine stops (host)

If the host's audio engine stops, the screen shows "The engine has stopped" and "Restarting and reconnecting. Controls are unavailable until the engine is back.", and VOCROZ starts the engine again by itself.
The restarted engine starts with every channel and the Master muted.

If it cannot be restarted, a dialog says "The audio engine could not be started or reached."
Choose Retry to try again, or Cancel to close.
If this keeps happening, create a [diagnostic report](diagnostic-report.md) and send it to support.
