# Troubleshooting

[Back to contents](README.md)

## Cannot connect

If the client shows "Cannot reach the host" (with the hint "Check the network and firewall settings. If it still fails, open a UDP port on the host's router, or try over IPv6 or a different network."), or a strip on the host shows "Failed", check the following in order.

VOCROZ connects by having both the host and the client send to each other (UDP hole punching). If the router on the host side supports automatic port opening, VOCROZ uses that too.
Audio does not pass through a server; it goes directly between the host and the client.

### 1. Windows Firewall prompt

The first time you use VOCROZ, Windows Defender Firewall may ask about it.
Allow access on the network you use VOCROZ on.
VOCROZ does not add firewall rules by itself. If you closed the prompt, open Windows Security > Firewall & network protection > Allow an app through firewall, and allow VOCROZ (`pa-engine.exe`, `remote-pa.exe`).

If you use the firewall of security software, check its settings as well.

### 2. Automatic port opening on the router (host)

Turning on UPnP, NAT-PMP, or PCP on the router of the host's line makes connections easier.
See the router's manual for how. After changing the setting, create the session again on the host (port opening is tried when the session is created).

### 3. Combination of lines

If both the host's and the client's lines are of a type that hardly accepts incoming traffic (symmetric NAT, or the CGNAT used by mobile and some other lines), they cannot connect. VOCROZ does not use a relay server.

- Connect the host to a fixed line such as fiber.
- If your line supports IPv6, turning IPv6 on makes connections easier.
- Try switching to a different internet line.

### 4. Cannot create a session or check an invite

If VOCROZ cannot reach its server, you cannot create or join a session. The mixer and device settings still work.
Check your internet connection and whether your company or school network restricts traffic.

## No sound (host)

Check in this order:

1. Is the right output device chosen under "Output" in the status bar?
2. Is the Master on "MUTE" or "SAFETY MUTE"?
3. Is the channel on "MUTE"?
4. Is "Client MUTE" lit on the channel? If so, ask the performer to start sending.
5. Is the channel meter moving? If it is not and "NO SIGNAL" is shown, check the performer's microphone and connection.
6. Is the fader all the way down?

## Sound drops out

Look at "Late" and "Loss" on the channel strip ([Mixer](mixer.md)).

- High "Late": a longer "Target latency" in the status bar reduces it.
- High "Loss": a network problem. Ask the performer to try wired LAN and to stop other traffic (video streaming, large downloads).

## Howling or echo (client)

If the return monitor plays through speakers, it leaks into the microphone. Use headphones ([Return monitor](return-monitor.md)).

## Still not solved

Create a [diagnostic report](diagnostic-report.md) and send it to support.
