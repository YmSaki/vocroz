# Video (Production Editor)

[Back to contents](README.md)

On the host you can layer displays, windows, and still images into a video and send it with the audio over SRT to streaming software and similar receivers.
Press "Video" in the mixer toolbar to open the "Video (Production Editor)" window.

Video runs separately from audio. If video stops or becomes slow, the audio keeps going.
Closing the window does not stop video or audio.

## Top of the window

| Item | Description |
| --- | --- |
| Video state | "Video: stopped", "Video: starting", "Video: running", "Video: stopped (failed repeatedly)" |
| "Restart video" | Starts video again after it has stopped |
| Output | Resolution and frame rate (1920×1080 or 1280×720, 30 fps or 60 fps). Cannot be changed while recording or while video output is connecting or sending |
| "Video output" | Opens the video output (SRT) section |

Press "Start video recording" to capture the program video and audio. Press "Stop video recording" and wait for "Saved". The recording is `01-Program.mp4` in the take folder shown in the window, under the same media folder used for audio recording. Closing the window does not stop recording.

## 1. Add sources

Sources are the materials used in the video: displays, windows, and still images.

1. In "Sources", press "Add source".
2. Choose the "Type" and "Name", fill in the target for that type, and press "Add".

| Type | What to enter |
| --- | --- |
| Display | "Display device name" (example: `\\.\DISPLAY1`) |
| Window | "Executable name" (example: `obs64.exe`) and "Window title" |
| Still image | "Image file (path in the media folder)": a PNG, JPEG, BMP, or GIF file in the media folder (the recording folder), for example `images/logo.png` |

For displays and windows you can choose "Show the mouse cursor".
"Choose from list" is a feature under development. Enter the target by name.

Source states:

| Shown | Meaning |
| --- | --- |
| Searching | Looking for the target |
| Active | Capturing |
| Lost | The display was disconnected or the window closed. VOCROZ does not switch to another display or window |
| Not supported on this PC | This target cannot be captured on this PC |

When a source is lost, "Lost the video source "{name}". It has not been switched to anything else." appears with the hint "Choose the target again."
Use "Change target" to enter the target again and press "Apply".

Deleting a source also removes its layers from every scene. VOCROZ asks you to confirm first.

## 2. Create scenes and arrange layers

A scene is a combination of sources and how they are layered.

1. In "Scenes", press "Add scene".
2. Select the scene to edit by pressing its name in the list, then press "Add to scene" on a source to add it as a layer.
3. In "Layer layout", drag a layer's frame to move it and drag its bottom-right corner to resize it. The selected frame can also be moved with the arrow keys (hold Shift for larger steps).
4. In "Layers (front first)", use "Forward" and "Backward" to change the stacking order.
5. You can also type values for the selected layer, such as "Left (%)", "Top (%)", "Width (%)", "Height (%)", "Crop left (%)", and "Opacity".

"Scene name" renames the scene. Deleting a scene also deletes its layer layout. VOCROZ asks you to confirm first.

## 3. Put a scene on program

The scene marked "Program" is the video being output.

- Editing a scene that is not on program does not change the program ("Editing scene "{name}". It does not go to program until you take it."). When it is ready, press "Take" to switch all at once.
- Editing the scene that is on program changes the program immediately ("Editing "{name}", which is on program. Changes go to program immediately.").
- "Show black" puts a black screen on program.

"Program preview" shows a reduced image of the program. It is for checking only and does not show the actual quality.

## 4. Video output (SRT)

Sends the program video and the Master audio over encrypted SRT to a receiver such as OBS.
Set the receiver up as an SRT listener.
Video output is stopped when VOCROZ starts.

1. Press "Video output" at the top of the window to open the "Video output (SRT)" section.
2. Fill in the following and press "Save settings".

   | Item | Description |
   | --- | --- |
   | Destination (host name or IP address) | The address of the receiving PC |
   | Port | The port the receiver listens on |
   | SRT latency (ms, 20–8000) | Match the receiver |
   | Key length | "AES-128" or "AES-256". Match the receiver |
   | Stream ID (optional) | Enter only if the receiver needs it |

3. Enter the same passphrase as the receiver in "Passphrase (10–79 characters)" and press "Set passphrase". Nothing can be sent without a passphrase.
4. Use "Test connection" to check that the receiver accepts the connection (no video is sent).
5. "Start sending" starts, and "Stop sending" stops.

"State" is "Stopped", "Connecting", "Sending", or "Testing connection".
Check on the receiver whether the video is shown.

### "Last result" and what to do

| Shown | What to do |
| --- | --- |
| The destination name could not be resolved | Check the destination host name |
| Could not connect to the destination | Check that the receiver is listening as an SRT listener, and check the port and the receiving PC's firewall |
| Rejected by the receiver (passphrase or key length mismatch) | Match the passphrase, key length, and stream ID with the receiver |
| The connection was lost | Check the network and the receiver, then start sending again |
| The encoder is not available | The video or audio encoder cannot be used on this PC |
| Video processing stopped | Press "Restart video" |

## Video notifications

| Notification | Hint | Notes |
| --- | --- | --- |
| Video processing stopped repeatedly, so video has been turned off. Audio continues. | Restart video from the video screen. | Press "Restart video" |
| The layer position was not applied by the engine, so the display has been restored. | (none) | Move it again |
