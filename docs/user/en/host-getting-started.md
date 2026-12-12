# Getting started as the host (session, invite, approval)

[Back to contents](README.md)

This guide is for the operator who runs the host.
It walks through creating a session, sending invites to performers, accepting them, and making sound.

## 1. Start the host

Start "VOCROZ（親機）" from the Start menu.
After "Connecting to the engine…", the mixer screen opens.

On the host, the engine that processes audio and the screen you operate run separately.
Closing the screen does not stop the audio or the connections to participants. Start VOCROZ again to return to the same screen.
If you try to close the screen while participants are connected, VOCROZ asks you to confirm.

## 2. Choose the output device

In the status bar at the top, choose the output device that feeds the venue speakers under "Output".
It starts as "No output".

VOCROZ uses only the device you chose.
If that device disappears, VOCROZ does not switch to another device; it mutes the Master instead ([Notifications and what to do](notifications.md)).

## 3. Create a session

Press "Create session" in the status bar.
The state changes from "Creating" to "Ready", and after "Issuing invite…" the "Copy invite" button appears.

The status bar shows the session state as follows.

| Shown | Meaning |
| --- | --- |
| Idle | No session |
| Creating | The session is being created |
| Ready | The session exists. No participants yet |
| Live | Participants are connected |
| Ending | The session is ending |
| Error | Something went wrong, such as the session could not be created. Hover over it to see the reason |

## 4. Send the invite

Press "Copy invite". The invite URL is copied to the clipboard and "Invite copied." appears.
Paste it into an email or chat message and send it to the performers.

- Send the whole invite URL exactly as copied. The second half contains characters that let the performer's PC check that it is connecting to the real host.
- The invite only lets a performer ask to join. Receiving it does not send any sound. Sound flows only after you accept the performer.
- If the invite may have leaked, press "Replace invite". The current invite stops working and a new one is issued. Participants who have joined stay connected. Copy the new invite with "Copy invite".

## 5. Accept participants

When a performer asks to join, "{name} asked to join." appears and the number of waiting people is shown on "Join requests" in the status bar.

1. Press "Join requests" to open the join requests panel on the right.
2. Check the name and short ID, then press "Accept" or "Reject".
3. When you accept, a channel for that performer is added to the mixer.

You can keep mixing with the panel open.
"Close" closes the panel. When nobody is waiting, it shows "No one is waiting for approval."

## 6. Unmute to make sound

A channel you have just accepted starts muted (MUTE). The Master is also muted when VOCROZ starts.
Check the following in order before unmuting.

1. Is the channel meter moving? (It moves once the performer starts sending.)
2. Has the performer unmuted their send? While the performer's send is muted, the channel shows "Client MUTE". It cannot be cleared from the host.
3. Where is the fader?
4. Press the channel's "MUTE" to unmute it, and unmute the Master's "MUTE" last.

The mixer is explained in [Mixer](mixer.md).

## 7. End the session

When the show is over, press "End session" in the status bar.
"End the session?" appears; press "End session" to confirm.

- All participants are disconnected and the invite stops working. This cannot be undone.
- Press "Cancel" to keep the session.

## Target latency

"Target latency" in the status bar sets the upper limit of the jitter buffer for every channel (10–250 ms).
Shorter means less delay, but the audio drops out more easily when the connection fluctuates.
If a channel shows a lot of "Late", a longer target latency helps. See "Connection stats" in [Mixer](mixer.md).
