# Diagnostic report

[Back to contents](README.md)

When something does not work, you can create a diagnostic report to send to support.
The report is a single text file with the settings, logs, and a summary of the state.

## How to create one

1. Press "Create diagnostic report".
   - Host: in the mixer toolbar
   - Client: in the header at the top of the screen
2. While it is being created, "Creating diagnostic report…" is shown. The sound does not drop out while it is created.
3. When it is ready, "The diagnostic report was created." appears with the hint "Send the file in the opened folder to support.", and File Explorer opens the folder with the file selected.
4. Send the selected file (`vocroz-diagnostic-<date and time>.txt`) to support.

If it could not be created, "Could not create the diagnostic report." appears with the hint "Check the free disk space and try again.". As the hint says, check the free disk space, then press "Create diagnostic report" again.

## What is included and what is masked

- Invites, keys, and names are masked.
- Because it is a text file, you can open it in Notepad or similar and check it before sending.
- For records of abnormal exits (crash dumps), only the list is included, not the contents. Send a crash dump from the `crash` folder in the data folder only when support asks for it.

## Location

Reports are created in the `diagnostics` folder of the data folder (by default `%LOCALAPPDATA%\VOCROZ`).
Only the newest 5 are kept.
