# Stations AirWave reports

The Windows app runs Stations AMP 8.2.15.2 in a hidden, private WebView2 session separate from controller deployments. A second viewer displays only the downloaded PDF in a child window. Each **Sign in** click sends one HTTPS POST to the Stations [AirWave authentication gateway](https://arubanetworking.hpe.com/techdocs/AirWave/82152/webhelp/Content/API%20Guide/API%20Guide.htm). The app clears its password field and keeps credentials out of the report script. **Retry** reopens the home page without resending credentials. Closing Reports closes the session and removes the temporary report directory.

## Technician workflow

1. Connect to the company VPN. In the Aruba sidebar, choose **AirWave Reports** below **Statistics**, then **Stations Casinos**. Use your AirWave credentials in the app's sign-in form. The report controller selection leaves the active deployment site unchanged. Wynn & Encore is unavailable until its separate AirWave service is configured.
2. **Generated reports** opens first. Search across the pages available to your account. For an existing run, select its row and choose **Open PDF**, then **Save PDF**. Use **Refresh** to check pending runs. To create a report, choose **New report**.
3. The app selects **Report Restrictions → SSID → Use selected SSIDs**. Search for and check the SSID. The selected name becomes the report title. Choose several SSIDs for one combined report titled with their names separated by commas.
4. Use the calendars to select the start and end dates. Both boundaries are midnight Pacific. December 15 to December 16 covers December 15. The shortcuts select the previous 1, 7 or 30 complete days.
5. Click **Generate Report** once. The app rechecks **Client Count**, **Usage by SSID**, the SSID filter, selected networks and dates. It checks that scheduling, email and automatic export are off before using AirWave's **Add and Run**, which saves a report definition on the server.
6. If AirWave shows a matching pending run, the app waits up to five minutes and requests its official PDF when it finishes. Choose **Generated reports** during lookup to check the list yourself. Closing the window does not cancel an already submitted report.
7. If the app cannot identify the run after three checks, it opens **Generated reports** with the title in the search box. Ambiguous matches also open the list. Check the user, time, dates and ID before choosing **Open PDF**. If the run has not appeared yet, use **Refresh**. Neither action creates another report. Use **Save PDF** to keep a copy.

## Open a finished report

**Generated reports** shows separate runs with the same name. Compare generation time, user, subject, date range and report ID when available. Combine search terms to narrow the list. The app follows the selected row’s link and checks the detail page against its title, generation time and available date range before export. The preview and suggested filename include the generation time and available ID.

The PDF opens in a separate window. Use **Close PDF** or the window’s **X** to return to the refreshed list with the search preserved. The AirWave session stays open until you close the Reports window or AirWave ends the session.

Pending rows and rows without a usable Stations link or generation time cannot be opened. A partial list warning means the app could not read all pages. Use **Refresh** to reload them. If the lookup or export fails, **Check again** retries without submitting a new definition. Codes beginning with R identify lookup problems and P identifies PDF export or download problems.

The **New report** form also offers **Open existing**. Select the same SSIDs and midnight dates to search the loaded page for the newest matching Custom report under your signed-in account. This skips Add and Run. It needs the same report title, subject and dates, and stops if two latest matches have the same generation time. Use **Generated reports** to choose between them.

For a new run, the app remembers a unique report ID from a matching Pending row when available. The same row can become clickable even when the laptop and AirWave clocks disagree. Without a reliable ID the app still checks freshness. The detail page must match the title, date range and generation minute of the selected row before PDF export.

The [AirWave 8.2.15.2 report API](https://arubanetworking.hpe.com/techdocs/AirWave/82152/webhelp/Content/API%20Guide/API%20Guide.htm) retrieves XML for the most recent run of a saved definition. The app uses the hidden web session for a new definition and the official PDF export. It refreshes [Generated reports](https://arubanetworking.hpe.com/techdocs/AirWave/82152/webhelp/Content/AWUserGuide/Chapter8_Reports/Viewing_Generated_Report.htm) with GET requests while the report is pending. It never retries Add and Run. The list must show the generation time, title, type, subject, user, report start and report end. These columns can be reordered.

## Delete generated reports

Check the boxes beside the finished runs you want to remove. **Delete selected** shows the count. Changing the search clears checks on rows that disappear. Refresh clears the selection. Pending reports and rows without a verified link, unique ID or enabled checkbox cannot be checked.

Check the title, user, dates, generation time and ID before clicking **Delete selected**. This click permanently removes the checked outputs for everyone with access. There is no second confirmation. Saved definitions and downloaded copies stay in place. AirWave applies the signed-in account’s permissions, including for reports created by other users.

The app reloads Generated, verifies each checked run by ID and details, and checks exactly those boxes before clicking **Delete**. If AirWave opens a report deletion page or panel, the app automatically clicks **Apply Changes** or **Apply Changes Now** once for that batch. Repeated names and summary text are fine. A conflicting report ID, a contradictory ID and title pair, an unrelated action or multiple Apply buttons stop the operation.

The app checks the list again between batches. A multi-page deletion can partially complete. If a control, permission or result cannot be verified, refresh and check the list manually before trying again. The app does not automatically repeat a deletion.

## Widget selection

The app opens Network Usage and checks Selected Options after each [AirWave widget selection](https://arubanetworking.hpe.com/techdocs/AirWave/82152/webhelp/Content/AWUserGuide/Chapter8_Reports/Defining_Reports.htm). It tries a double-click first and falls back to dragging the missing item within the hidden report view. It checks both widgets again before submission. Unexpected, missing or duplicate widgets stop the run.

## SSID checklist

The picker shows individual networks. AirWave's leading **Select All** or **All SSIDs** checkbox stays out of the list. The app only clicks individual networks and checks the final selection before **Add and Run**. If AirWave still has all networks selected for a partial request, the app stops.

Hidden report columns keep their existing settings. The app checks hidden selections against the network list, field names and labels before submission. S5 means a hidden selection could affect network coverage. No report was submitted.

After widget selection the app checks the checklist, title, dates, scheduling, email and export controls together. It repeats these checks immediately before submission. The initial check never runs a report.

If setup stops, share only the short code and any additional field names in the status line. W1–W12 cover widget selection, F1–F5 identify the SSID filter, and S1–S9 identify checklist problems. Leave out network names, credentials and page contents.

## Certificate warnings

On the company VPN, open **AirWave Reports → Stations Casinos** to sign in directly. The app automatically recognizes the existing self-signed Stations certificate by its SHA-256 fingerprint. The exception is limited to the exact certificate at `https://airwave.coxhn.net:443` during its validity period in this private session. A replacement self-signed certificate requires a new review. The app does not install a Windows certificate.

If the window shows a certificate error, check the laptop clock and VPN. WebView2 codes 1 through 5 indicate a name mismatch, expired certificate, client certificate issue, revoked certificate or other validation failure, respectively. Code 5 alone does not identify the underlying cause. Share only the site name and error code with support. **Retry** opens the Stations home page.

## Build and verification

Run `./scripts/setup_airwave.ps1` once in PowerShell. Add `CONFIG+=airwave` to the existing x64 qmake command. The WebView2 loader is statically linked. Include the SDK's LICENSE.txt and NOTICE.txt with any distributed build. Technicians need the WebView2 Runtime.

For regression checks, use `CONFIG+=room_provisioning CONFIG+=airwave CONFIG+=release_checks` and run TowersChecks with the Qt offscreen platform. For a native Windows browser check, run the same executable with the Windows platform and `--airwave-smoke`. The checks build loads an in-memory page. It never opens the Stations sign-in page.

Run the browser checks below. Each uses synthetic credentials and WebView2 responses served from memory.

| Arguments to TowersChecks | Coverage |
| --- | --- |
| `--airwave-smoke` | Combined SSIDs, collapsed tree, delayed widget updates, mouse drag and PDF preview |
| `--airwave-smoke --single-report` | Independent columns, preselected widget, radio filter and PDF preview |
| `--airwave-smoke --paged-report` | Separate pages, combined SSIDs, form POST, redirect, stale Pending page, two-hour clock lead, competing report and PDF attachment |
| `--airwave-smoke --paged-report --single-report` | Same separate pages with a single SSID, reformatted midnight, two-hour clock lag and alternate generation heading |
| `--airwave-smoke --paged-report --single-report --existing-report` | An older matching report opens as a PDF with zero Add and Run submissions |
| `--airwave-smoke --paged-report --single-report --recover-report` | Reject HTML, then retrieve a complete inline PDF with Check again and a single submission |
| `--airwave-smoke --paged-report --single-report --catalog-report` | Refresh two pages, skip pending and off-site links, distinguish duplicate runs by ID, open a teammate’s PDF twice and close it by button and X in one session with zero submissions |
| `--airwave-smoke --paged-report --single-report --missing-report` | Follow an unfamiliar confirmation page with a fresh list request, then fall back to the filtered list and open the chosen run with one submission |
| `--airwave-smoke --paged-report --single-report --leave-pending` | Leave an active pending lookup and open the selected result without replaying the submission |
| `--airwave-smoke --paged-report --single-report --delete-reports` | Clear filtered selections and use one Delete selected click to apply the checked runs across two pages. Preserve pending and unchecked duplicate runs. |
| Add `--apply-changes` to the deletion check | Exercise the shorter Apply Changes label and its browser confirmation without a native review dialog. |
| `--airwave-smoke --paged-report --single-report --delete-reports --deny-deletion` | Stop when the server keeps a selected run without retrying or proceeding to the next page |

Repeat the deletion check separately with `--inline-delete`, `--direct-delete`, `--duplicate-review` and `--formatted-review`. These cover a delayed panel, immediate deletion, duplicate names without IDs and a summary outside the form. Both `--wrong-review` and `--wrong-id-list` should stop before Apply when AirWave lists an unexpected ID. Check `--conflict-review`, `--mixed-review` and `--multiple-apply` for a contradictory title paired with an ID, unrelated device changes and ambiguous controls.

The paged checks use the reserved `stations.invalid` host in the checks build only. Automatic matching excludes stale results and other users’ reports. Manual selection can open any verified report visible to the signed-in account. Verify the live workflow on the company VPN. Avoid sharing login details, cookies, network captures or customer data.
