# Using VOCROZ

VOCROZ is a Windows app that gathers the sound of performers in different places over the internet and mixes it on one PC (the host) for output.
This guide is for the PA or streaming operator who runs the host and for the performers who join as clients.

日本語: [../ja/README.md](../ja/README.md)

## Host and client

| Term | Who uses it | What it does |
| --- | --- | --- |
| Host | PA or streaming operator | Creates the session, accepts participants, mixes, and sends the result to the venue speakers or a stream |
| Client | Performer | Joins with an invite URL, chooses a microphone, and sends sound to the host |

One installer installs both the host and the client.
Use the Start menu entries "VOCROZ（親機）" (host) and "VOCROZ（子機）" (client).
The app screens follow the Windows display language: Japanese, or English otherwise.

## Contents

Read "Installing and updating" first, then the guides for your role.

| Guide | Main readers |
| --- | --- |
| [Installing and updating](install-and-update.md) | Everyone |
| [Getting started as the host (session, invite, approval)](host-getting-started.md) | Operator |
| [Joining as a performer](performer.md) | Performers |
| [Mixer](mixer.md) | Operator |
| [Routing](routing.md) | Operator |
| [Return monitor](return-monitor.md) | Operator, performers |
| [Plugins, VSTi, and MIDI](plugins-and-midi.md) | Operator (and performers who send MIDI) |
| [Recording and playback](recording-and-playback.md) | Operator |
| [Audio external output (SRTP)](external-output.md) | Operator |
| [Video (Production Editor)](video.md) | Operator |
| [Notifications and what to do](notifications.md) | Everyone |
| [Diagnostic report](diagnostic-report.md) | Everyone |
| [Troubleshooting](troubleshooting.md) | Everyone |

## Safety rules

VOCROZ is built so that no loud sound comes out by surprise during a show.
Each guide explains the steps, but keep these in mind from the start.

- When VOCROZ starts, restarts, or a new participant connects, every host channel, the Master, and the performer's send all start muted. The operator and the performer each unmute to make sound.
- No sound from a performer reaches the host until the operator accepts them.
- If the output device in use disappears, VOCROZ does not switch to the PC's built-in speakers or any other device. It mutes the Master and tells you.
- Errors and join requests appear as notifications that do not block the screen, so you can keep mixing while you deal with them.
- A confirmation dialog appears only for actions that cannot be undone, such as ending the session or deleting something.

## Features under development

The screens also show buttons for features that will arrive in future updates.
Pressing one only shows the notification ""{feature}" is under development. It will be available in a future update." ({feature} is replaced by the feature name). Nothing else changes.
This guide covers only the features you can use now.
