# Plugins, VSTi, and MIDI

[Back to contents](README.md)

On the host you can insert VST3 effects on channels, buses, and the Master, and play VST3 instruments (VSTi) with MIDI.
Everything is set up in the routing window ([Routing](routing.md)).
Pressing "FX" on a mixer strip or "MIDI & VST instruments" in the toolbar also opens the routing window.

## Plugin scan

VOCROZ looks for VST3 plugins installed in these locations:

- `C:\Program Files\Common Files\VST3` (for all users)
- `%LOCALAPPDATA%\Programs\Common\VST3` (per user)

The "Plugin scan" section of the routing window shows the status.

| Shown | Meaning |
| --- | --- |
| Scanning… | Plugins are being examined |
| Available plugins: {count} | Number of plugins you can use |
| Files left out of the scan | Files that crashed ("Crashed during the scan"), did not respond ("Did not respond"), or returned an unreadable result ("Returned an unreadable result") |

After installing a new plugin, press "Rescan".
Files that caused problems are left out of the scan until the file is updated. When this happens, "{count} plugin files were left out because the scan ran into problems." appears.
A faulty plugin does not stop VOCROZ's audio.

## Inserting effects (plugin inserts)

1. In "Plugin inserts", choose where to insert under "Insert on" (a channel, a bus, or the Master) and press "Add insert".
2. Choose the plugin.
3. Press "Apply" at the top of the window.

- That path is silent until the plugin has loaded. The state changes from "Loads when applied" to "Loading (silent)" to "Active".
- "Editor" opens the plugin's own screen in a separate window. Closing the editor window does not stop the audio.
- If there are no plugins to insert, "No plugins are available. Install a plugin and rescan." is shown.

### When a plugin stops

If a plugin crashes or stops responding while processing, only that path is silenced and the rest of the sound keeps playing.
"{name} stopped. Its path is silent until you reload it." appears and the state changes to "Plugin crashed (silent)" or similar.
Check the cause, then press "Reload". The plugin is reloaded in place; you do not need to press "Apply".
When reloading, the plugin's settings from before it stopped are restored if they can still be read; otherwise the last saved settings are restored.

| State | Meaning |
| --- | --- |
| Plugin not found (silent) | The plugin file was not found |
| Could not load (silent) | The plugin could not be loaded |
| Channel layout not supported (silent) | The plugin does not support the number of channels where it is inserted |
| Stopped while processing (silent) | The plugin stopped while processing |
| Plugin crashed (silent) | The plugin crashed (other sound is not affected) |
| Plugin not responding (silent) | The plugin stopped and does not respond |

### Trusted plugins

Plugins normally run separately from the engine. If a plugin crashes, only the sound that goes through it stops. In exchange, sound through that plugin is delayed by about 2.7 ms.
A plugin marked "Trusted" runs inside the engine. The delay is shorter, but if that plugin crashes, everyone's audio stops. Mark only plugins you use often and that have never crashed.

- "Trusted" is set per plugin and applies to every insert and instrument that uses it. It is kept the next time you start.
- Switching it reloads the plugin. That path is silent until the plugin has loaded. The plugin's settings are carried over.

## Using instruments (VSTi)

1. In "Instruments (VSTi)", press "Add instrument".
2. Choose the VSTi and where its sound goes (the Master or a bus).
3. Press "Apply".
4. In "Bus, instrument, and send levels", unmute the instrument. Instruments start muted.

If no VSTi is available, "No VSTi are available. Install a VSTi and rescan." is shown.
A VSTi can also open its screen with "Editor".

## MIDI routes

Choose which MIDI source plays an instrument. The source can be a MIDI device connected to the host PC, or MIDI sent from a client ("Client {name}").

1. Add an instrument first (otherwise "Add an instrument first." is shown).
2. In "MIDI routes", press "Add MIDI route" and choose the source and the instrument.
3. Press "Apply".

- Applying a route opens its MIDI device. MIDI devices without a route stay closed.
- If no MIDI device is connected to the host, "No MIDI devices are connected. Connected devices appear in the list." is shown.
- If a MIDI device used by a route disappears, "The MIDI device is missing. Notes it was playing on the host were stopped." appears with the hint "Reconnect the MIDI device. It reopens automatically when you reconnect it."

## MIDI Panic

If notes keep sounding, press "MIDI Panic". It immediately stops all sounding notes from every MIDI input.
It is in both the mixer toolbar and the routing window. The routing is not changed.

## Sending MIDI as a performer (client)

Performers choose a keyboard or other device under "MIDI device" on the client screen.

- The send mute is shared with the microphone. MIDI is sent only while the state is "Sending".
- It sounds once the host operator routes "Client {name}" to an instrument in the MIDI routes.
- If the selected device disappears, "The selected MIDI device is not available. It reopens when you reconnect it." is shown.
