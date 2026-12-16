# Stations AirWave reports

The optional Windows build opens Stations AMP 8.2.15.2 in a private WebView2 window, separate from the deployment session. The window only accepts top-level navigation to the configured Stations HTTPS host. The report assistant runs in the top-level document and leaves sign-in to AirWave. Closing the window closes the browser controller.

## Technician workflow

1. Connect to the company VPN. Choose **Aruba → Stations Casinos → AirWave Reports** and sign in directly to AirWave. **Retry** reopens the Stations home page without resubmitting a report.
2. Choose **Prepare report**. The assistant looks for **Reports → Definitions → Add**, a blank **Custom** definition, the **Client Count** and **Usage by SSID** widgets under **Network Usage**, and the **Selected** SSID filter. If a step needs manual input, use the visible AirWave controls. When both widgets are in Selected Options and the filter is set to Selected, try **Prepare report** again.
3. Give the report a distinctive title, choose Pacific start and end times and check one or more SSIDs. The default covers the previous calendar day. Searching preserves checked entries. **Fill for review** fills one report, then checks the dates, title and exact SSID selection against the form. If a field cannot be verified, review it in AirWave.
4. Review the selected networks and both widgets. Verify any restrictions and the visibility setting. Leave scheduling, email and automatic export off for a one-time report. Click **Add and Run** once in AirWave to save and run the definition. The assistant never submits it. If the connection drops after submission, check **Generated** before trying again.
5. Under **Reports → Generated**, wait for the pending entry to finish. Open the appropriate report by title. Verify the title, subject, interval and results. **PDF export** and **Print report** activate the matching AirWave links on the detail page. If the shortcuts are unavailable, use AirWave's own controls. The assistant never picks the newest row automatically or emails a report.

## Certificate warnings

On the company VPN, open **Stations Casinos → AirWave Reports**. If **Continue** appears, the self-signed certificate matches the copy provided for Stations. Hover over **Continue** to see its SHA-256 fingerprint. Compare it with a known, trusted copy before signing in. If you are unsure, close the window.

**Continue** reopens the Stations home page for this window. It does not resubmit a report or install a Windows certificate. The exception is limited to the exact certificate at `https://airwave.coxhn.net:443` during its validity period. A replacement self-signed certificate requires a new review. Close and reopen Reports to start a fresh session.

If the window shows a certificate error without **Continue**, check the laptop clock and VPN. WebView2 codes 1 through 5 indicate a name mismatch, expired certificate, client certificate issue, revoked certificate or other validation failure, respectively. Code 5 alone does not identify the underlying cause. Share only the site name and error code with support. **Retry** opens the Stations home page.

## Build and verification

Run `./setup_airwave.ps1` once in PowerShell. Add `CONFIG+=airwave` to the existing x64 qmake command. The WebView2 loader is statically linked. Include the SDK's LICENSE.txt and NOTICE.txt with any distributed build. Technicians need the WebView2 Runtime.

For regression checks, use `CONFIG+=room_testing CONFIG+=airwave CONFIG+=release_checks` and run TowersChecks with the Qt offscreen platform. For a native Windows browser check, run the same executable with the Windows platform and `--airwave-smoke`. The checks build loads an in-memory page. It never opens the Stations sign-in page.

The offline fixture exercises both SSID filter styles, multi-selection, widget selection, dates, a pending report and both output links. It uses synthetic data. The screenshots establish labels and workflow only. Test the actual markup, drag handling, Pacific times, generated result, PDF download and printer behavior on the company VPN. Avoid sharing login details, cookies, network captures or customer data.
