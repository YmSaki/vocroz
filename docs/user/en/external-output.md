# Audio external output (SRTP)

[Back to contents](README.md)

Sends the Master or a bus to an external receiver (broadcast equipment, a server, and so on), encrypted with SRTP.
Unencrypted sending is not possible.

Press "External output" in the mixer toolbar to open the "External output (SRTP)" panel on the right.
The external output is stopped when VOCROZ starts.

To send audio together with video to streaming software, use "Video output (SRT)" in [Video](video.md).

## Setting it up

Settings can be changed only while sending is stopped.

1. Fill in the following and press "Save settings".

   | Item | Description |
   | --- | --- |
   | Destination (host name or IP address) | The receiver's address |
   | Port | The UDP port the receiver listens on |
   | Bus to send | "Master" or a bus |
   | Codec | "Opus stereo" or "Opus mono" |
   | Payload type (96–127) | Match the receiver's settings |
   | Crypto suite | `AES_CM_128_HMAC_SHA1_80` or `AES_CM_128_HMAC_SHA1_32`. Match the receiver's settings |

2. Enter the key in "SRTP key (inline: format)" and press "Set key".
   - To make a new key, press "Generate key". Copy it with "Copy" ("Key copied. Paste it into the receiver's settings."), paste it into the receiver, then press "Set key".
   - "Show" and "Hide" switch the display of the key you entered.
   - Once a key is set, "A key is set. Enter a new key only to change it." is shown. Nothing can be sent without a key.

## Sending

- "Connection test": only while stopped, sends a 1 kHz test tone for a few seconds over the same encrypted path. Check that the receiver hears it.
- "Start sending" starts, and "Stop sending" stops.
- "State" is "Stopped", "Sending", or "Testing".
- "Last result" shows "Sent", "Could not resolve the destination name", or "Could not send to the destination". Check on the receiver whether it could decrypt the stream.

## When something goes wrong

| Notification | Hint | Notes |
| --- | --- | --- |
| Could not start the external output. | Check the destination and the key, then start again. | Check the destination, port, and key |
| The bus used by the external output was removed, so the external output was stopped. | Choose the bus to send again, then restart the external output. | Removing the bus in routing stops it |
