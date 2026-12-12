# Return monitor

[Back to contents](README.md)

The return monitor sends the host's mix back to a performer's PC.
Performers hear the other performers and the backing without their own voice (Minus-Me).
Because they do not hear their own voice delayed, playing together is easier.

## What the operator does (host)

1. On the channel strip of the performer, press "Return". While the button is lit, the return is being sent to that performer.
2. Press "Return" again to stop.

- The return is off at first. It is sent only after the operator turns it on.
- There is one return per performer. Pressing "Return" on any channel of the same performer (microphone, stereo, app audio, and so on) switches the same return.
- The return contains the balance going into the Master (the position of each channel fader), minus all of that performer's own inputs. It does not pass through the Master fader or mute, so turning down the venue does not change the performers' return.
- Channels set to "MUTE" are not in the return either. Buses that do not feed the Master (cue or monitor buses) are not included.
- The return is sent in mono.

## What the performer does (client)

Set it up in the "Return monitor" section of the client screen.

1. Under "Output device", choose the headphones (or other device) to play the return. It starts as "Do not play".
2. When the operator sends the return, "The host is sending the return." is shown. When not, "The host is not sending the return." is shown.

- The host operator turns the return on and off. It cannot be switched from the client screen.
- If you play it through speakers, the return leaks into your microphone. Use headphones.
- If the selected output device disappears, "The selected output device is not available. Reconnect it or choose another device." is shown. VOCROZ does not switch to another device.
