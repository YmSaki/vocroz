# Installing and updating

[Back to contents](README.md)

## Requirements

- Windows 11 / Windows 10 (64-bit)
- An internet connection (a fixed line such as fiber is recommended)

The host and the client are the same app.
Use the same installer on the host PC and on each performer's PC.

## Installing

The installer shows its screens and Start menu names in Japanese when the Windows display language is Japanese, and in English otherwise. The labels below are the English ones.

1. Get the installer `VOCROZ-Setup-<version>.exe` (it will be distributed from GitHub Releases once it is ready).
2. Open the installer and press "Install".
   - To change the install folder, first press "Options" and choose "Install location:".
3. When "Installation Successfully Completed" appears, you are done. "Launch" starts the host.

VOCROZ installs for the current user only and does not need administrator rights.
If the WebView2 Runtime is missing, the installer installs it automatically.

The installer adds two entries to the Start menu.

| Start menu | Starts |
| --- | --- |
| VOCROZ (host) | The host screen (mixer) for the operator |
| VOCROZ (performer) | The client screen for performers |

Performers can also start the client by opening the invite URL from the host ([Joining as a performer](performer.md)).

## Updating

VOCROZ checks for a new version when it starts and every 24 hours after that.
To check yourself, press "Check for updates" in the status bar at the top of the host screen, or in the header at the top of the client screen.

When a new version is found, the notification "Version {version} is available." appears with the hint "Apply it after the session ends. It is never applied during a session." and the button changes to "Update and restart".

- VOCROZ never updates by itself during a show. On the host, end the session first; on the client, leave first. Then press "Update and restart".
- If you press it during a session, you only get the notification "Version {version} can be installed after the session ends." The sound does not stop.
- After you press "Update and restart", "Updating…" is shown. When the update is done, VOCROZ starts again in the same mode.
- If the update fails, or the new version does not start correctly, VOCROZ goes back to the previous version and settings automatically.

| Notification | Hint | Meaning |
| --- | --- | --- |
| VOCROZ is up to date. | No action is needed. | There is no update |
| Could not check for updates. | Check your network connection, then check again. | The check failed. Check your internet connection and press "Check for updates" again |

## Uninstalling

In Windows Settings, open Apps > Installed apps, choose VOCROZ, and uninstall it.

1. On the "Modify Setup" screen, press "Uninstall".
2. Choose what to keep and press "Next".
   - By default, settings and logs are kept. If you install again, the same settings are used.
   - To remove everything, check "Also delete all app data (settings, logs and cache)". Deleted data cannot be restored.
3. On the "Confirm Uninstall" screen, check what will be removed and press "Uninstall". To change your choice, press "Back".

In both cases, a recording folder you chose yourself and the WebView2 Runtime shared with other apps are not deleted.

If a host session is active when you uninstall, you are asked to confirm with "A VOCROZ session is active."

- "OK" closes VOCROZ and then removes it. Audio input, output and connections with participants stop.
- "Cancel" stops without removing anything (pressing Enter chooses Cancel). The installer shows "Uninstall Failed", but VOCROZ keeps running.
- An uninstall without screens (`/quiet`, `/passive`) cannot ask, so it does not remove VOCROZ while a session is active. End the session first.

## Where data is stored

| Location | Contents |
| --- | --- |
| `%LOCALAPPDATA%\Programs\VOCROZ\` | The app |
| `%LOCALAPPDATA%\VOCROZ\` | Settings, logs (`logs`), crash records (`crash`), diagnostic reports (`diagnostics`) |
| `VOCROZ` in your Music folder (default) | Recordings. You can change the location in the recording window ([Recording and playback](recording-and-playback.md)) |
