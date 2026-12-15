# Wynn Towers Room WiFi • 2.5.9-testing.2

This Windows testing build can change the live controller. Keep it in a separate directory. The usual manual Aruba and Cisco tools remain active. Only the Room WiFi window starts with simulated data.

## Rehearse an order

1. Choose **Aruba → Wynn Towers → Room WiFi**. Check that the top bar says **Sample inventory**. Search for `601-603` and enter `Summit` as the order code.
2. Review the source WLANs. Create `ACS_Summit_WC`. The new group references the original hotel WLANs and supported named profiles. It leaves the source group in place.
3. Add a customer WLAN with test data, or link an unassigned WLAN with matching profile names after confirming ACS ownership. New WLAN profile names follow the SSID. Choose the VLAN for the order and verify the role.
4. Choose **Move selected APs** and check the two APs for room 601. Leave 602 unchecked. Room 603 is offline. Review the AP names, destination, original WLANs and customer WLANs. Cancel once, then repeat and confirm. Only the two checked assignments should change.
5. Open **Manage orders**. Choose Summit, select **Restore selected APs**, check the APs and review their original group. After restoring, reopen the order to detach the customer WLAN and delete the empty group. Detaching preserves the WLAN profiles on the controller.
6. Try 2901 and 3001 for Wynn, 60602 and 63002 for Encore, and 205 for a mixed villa. Enter the complete room number, including the Encore prefix. Sample 60601 is a DigiValet group. A direct link affects the entire group and leaves its APs in place.

## Live validation

Start with an isolated spare AP and an approved test window. Live operation has only been exercised against simulated replies. Check the SSH host key through your normal verified process. **Read controller** requests a separate sign-in. The app reads the AP database under `/mm` and effective configuration under `/md/WYNN-ENCORE`. It keeps inventory in memory. All room changes target `/md/WYNN-ENCORE`.

The reader shows each stage, elapsed seconds and bytes received. Large reads allow up to five minutes while data arrives, with a 45-second idle limit. A timeout or incomplete prompt leaves the inventory unavailable. Report only the stage and error message. Never paste the configuration, credentials or AP database.

Use a unique order code of 1–16 letters, digits or hyphens. Work with one source group at a time. WC and WR identify Wynn Catwalk and Roof, EC and ER identify Encore Catwalk and Roof, and FV identifies Fairway Villa. The app distinguishes a source observed during a move from one inferred from an ACS group name on another PC. Confirm the original group independently before restoring. The WLAN list reflects the source at the most recent read. There is no historical archive.

Review each live operation, check the confirmation box and sign in to deploy. Each move or restore reboots the AP and temporarily interrupts service. The app checks the assignment twice while online, then checks the group and WLAN inventory before continuing. It cannot confirm guest connectivity, radio behavior or application access. Verify those separately.

If a check fails, stop and read the controller again. Earlier changes may have applied. There is no automatic retry or rollback. Resolve any pending changes with the controller owner. Keep source and customer groups intact until the original assignments and hotel services have been verified.

## Build and test

Build the root qmake project with `CONFIG+=room_testing` for the standalone testing application. Add `CONFIG+=release_checks CONFIG+=room_checks` for SuiteChecks, or only `CONFIG+=release_checks` for TowersChecks. Run checks with the Qt offscreen platform using synthetic data. The default project build omits the room suite.
