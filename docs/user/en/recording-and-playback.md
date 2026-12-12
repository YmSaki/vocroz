# Recording and playback

[Back to contents](README.md)

Press "Recording & playback" in the mixer toolbar to open the "Recording & Playback" window.
It has two sections, "Recording" and "Player". Closing the window with "Close" does not stop recording or playback.

## Recording

You can record channels, buses, and the Master at the same time, each to its own file (multitrack recording).

1. Under "Format", choose "WAV (48 kHz / 24-bit)" or "FLAC (48 kHz / 24-bit)".
2. Check the "Folder". To change it, type the folder path and press "Change". Leave it empty and press "Change" to return to the default location (`VOCROZ` in your Music folder).
3. Under "Sources", check the channels, buses, and Master to record.
4. Press "Start recording". "Recording ({take})" and the "Elapsed time" are shown.
5. When done, press "Stop recording". "Last take: {take}" is shown.

- Each recording is saved in a new folder (a take) named after the date and time it started, inside the folder. Files are named with a number and the source name, such as `01-Master.wav`.
- Channels are recorded before the fader; the Master and buses after the fader. Channel recordings are not affected by fader or mute moves during the show, so you can remix them later.
- While recording, you cannot change the format, folder, or sources.

### Recording problems

Problems with recording never stop the live audio.

| Shown | Hint | Meaning and what to do |
| --- | --- | --- |
| {file}: the disk could not keep up, so {ms} ms were filled with silence. | (none) | The disk fell behind and part of the recording is silent. Reduce the load from other apps or record to a faster disk |
| There is not enough free space in the folder to record. | (none) | Free up space in the folder |
| Could not write the recording files. | (none) | Check that the folder is writable |
| Could not create the folder. Check the folder location. | (none) | Check the folder path |
| Recording stopped because the files could no longer be written. Live audio keeps playing. | Check the free space and write permission of the destination, then start recording again. | Writing failed during recording. The files up to that point remain |

## Player

You can play audio files such as background music or sound effects to the Master or a bus. One file plays at a time.

1. Put the files in the recording folder (up to two levels of subfolders). Supported formats are WAV, FLAC, AIFF, and Ogg (`.wav`, `.flac`, `.aif`, `.aiff`, `.ogg`).
2. Press "Refresh" and choose a file from the list to load it.
3. Under "Output to", choose the Master or a bus. The default is the Master.
4. Press "Play". Use "Pause" and "Stop" to stop, and the "Position" bar to move within the file.

- Loading a file does not play it. Sound starts only when you press "Play".
- The player has no fader of its own. Its level is set by the fader of the destination. To control the player separately, create a bus and play to it ([Routing](routing.md)).
- "Remove file" unloads the file.
- When the list is empty, "There are no playable audio files in the folder." is shown.

| Shown | Hint | Meaning and what to do |
| --- | --- | --- |
| The file was not found. Refresh the list. | (none) | The file was moved or deleted. Press "Refresh" |
| The file format is not supported or the file is damaged. | (none) | Use another file |
| Could not read the file. | (none) | Check that the file can be opened |
| Playback was paused because the file could no longer be read. | Check that the file has not been moved or deleted, then load it again. | The file could not be read during playback |
| Playback was paused because the bus it was playing to was removed. | Choose the bus to play to again, then resume playback. | The bus it was playing to was removed |
