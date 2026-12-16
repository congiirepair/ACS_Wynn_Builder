# Stations AirWave reports

The optional Windows build runs Stations AMP 8.2.15.2 in a hidden, private WebView2 session separate from controller deployments. Only the downloaded PDF is shown in the embedded viewer. Each **Sign in** click sends one HTTPS POST to the Stations [AirWave authentication gateway](https://arubanetworking.hpe.com/techdocs/AirWave/82152/webhelp/Content/API%20Guide/API%20Guide.htm). The app clears its password field and keeps credentials out of the report script. **Retry** reopens the home page without resending credentials. Closing Reports closes the session and removes the temporary report directory.

## Technician workflow

1. Connect to the company VPN and choose **Aruba → Stations Casinos → AirWave Reports**. Use your AirWave credentials in the app's sign-in form.
2. The app selects **Report Restrictions → SSID → Use selected SSIDs**. Search for and check the SSID. The selected name becomes the report title. Choose several SSIDs for one combined report titled with their names separated by commas.
3. Use the calendars to select the start and end dates. Both boundaries are midnight Pacific. December 15 to December 16 covers December 15. The shortcuts select the previous 1, 7 or 30 complete days.
4. Click **Generate Report** once. The app rechecks **Client Count**, **Usage by SSID**, the SSID filter, selected networks and dates. It checks that scheduling, email and automatic export are off before using AirWave's **Add and Run**, which saves a report definition on the server.
5. The app waits up to five minutes for a matching run and requests its official PDF. Use **Save PDF** to keep a copy or **New report** to start again. Closing the window does not cancel an already submitted report.

## Open a finished report

If AirWave already has a completed report, select the same SSIDs and midnight dates and click **Open existing**. This searches the Generated list for the newest matching Custom report under your signed-in account. It skips Add and Run entirely. It needs the same report title, subject and dates, and stops if two latest matches have the same generation time. Only results on the loaded page are considered.

For a new run, the app remembers a unique report ID from a matching Pending row when available. The same row can become clickable even when the laptop and AirWave clocks disagree. Without a reliable ID the app still checks freshness. The detail page must match the title, date range and generation minute of the selected row before PDF export.

The [AirWave 8.2.15.2 report API](https://arubanetworking.hpe.com/techdocs/AirWave/82152/webhelp/Content/API%20Guide/API%20Guide.htm) retrieves XML for the most recent run of a saved definition. The app uses the hidden web session for a new definition and the official PDF export. It refreshes [Generated reports](https://arubanetworking.hpe.com/techdocs/AirWave/82152/webhelp/Content/AWUserGuide/Chapter8_Reports/Viewing_Generated_Report.htm) with GET requests while the report is pending. It never retries Add and Run. The list must show the generation time, title, type, subject, user, report start and report end. These columns can be reordered.

## Widget selection

The app opens Network Usage and checks Selected Options after each [AirWave widget selection](https://arubanetworking.hpe.com/techdocs/AirWave/82152/webhelp/Content/AWUserGuide/Chapter8_Reports/Defining_Reports.htm). It tries a double-click first and falls back to dragging the missing item within the hidden report view. It checks both widgets again before submission. Unexpected, missing or duplicate widgets stop the run.

## SSID checklist

The picker shows individual networks. AirWave's leading **Select All** or **All SSIDs** checkbox stays out of the list. The app only clicks individual networks and checks the final selection before **Add and Run**. If AirWave still has all networks selected for a partial request, the app stops.

Hidden report columns keep their existing settings. The app checks hidden selections against the network list, field names and labels before submission. S5 means a hidden selection could affect network coverage. No report was submitted.

After widget selection the app checks the checklist, title, dates, scheduling, email and export controls together. It repeats these checks immediately before submission. The initial check never runs a report.

If setup stops, share only the short code and any additional field names in the status line. W1–W12 cover widget selection, F1–F5 identify the SSID filter, and S1–S9 identify checklist problems. Leave out network names, credentials and page contents.

## Certificate warnings

On the company VPN, open **Stations Casinos → AirWave Reports**. If **Continue** appears, the self-signed certificate matches the copy provided for Stations. Hover over **Continue** to see its SHA-256 fingerprint. Compare it with a known, trusted copy before signing in. If you are unsure, close the window.

**Continue** reopens the Stations home page for this window. It does not resubmit a report or install a Windows certificate. The exception is limited to the exact certificate at `https://airwave.coxhn.net:443` during its validity period. A replacement self-signed certificate requires a new review. Close and reopen Reports to start a fresh session.

If the window shows a certificate error without **Continue**, check the laptop clock and VPN. WebView2 codes 1 through 5 indicate a name mismatch, expired certificate, client certificate issue, revoked certificate or other validation failure, respectively. Code 5 alone does not identify the underlying cause. Share only the site name and error code with support. **Retry** opens the Stations home page.

## Build and verification

Run `./setup_airwave.ps1` once in PowerShell. Add `CONFIG+=airwave` to the existing x64 qmake command. The WebView2 loader is statically linked. Include the SDK's LICENSE.txt and NOTICE.txt with any distributed build. Technicians need the WebView2 Runtime.

For regression checks, use `CONFIG+=room_testing CONFIG+=airwave CONFIG+=release_checks` and run TowersChecks with the Qt offscreen platform. For a native Windows browser check, run the same executable with the Windows platform and `--airwave-smoke`. The checks build loads an in-memory page. It never opens the Stations sign-in page.

Run all five browser checks. Each uses synthetic credentials and WebView2 responses served from memory.

| Arguments to TowersChecks | Coverage |
| --- | --- |
| `--airwave-smoke` | Combined SSIDs, collapsed tree, delayed widget updates, mouse drag and PDF preview |
| `--airwave-smoke --single-report` | Independent columns, preselected widget, radio filter and PDF preview |
| `--airwave-smoke --paged-report` | Separate pages, combined SSIDs, form POST, redirect, stale Pending page, two-hour clock lead, competing report and PDF attachment |
| `--airwave-smoke --paged-report --single-report` | Same separate pages with a single SSID, reformatted midnight, two-hour clock lag and alternate generation heading |
| `--airwave-smoke --paged-report --single-report --existing-report` | An older matching report opens as a PDF with zero Add and Run submissions |

The paged checks use the reserved `stations.invalid` host in the checks build only. They reject a duplicate submission, a second export, a stale result and another user's result. Verify the live workflow on the company VPN. Avoid sharing login details, cookies, network captures or customer data.
