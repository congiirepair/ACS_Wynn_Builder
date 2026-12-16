# Wynn Towers Room WiFi • 2.5.9-towers.12

The optional Windows build uses hardware acceleration for the background when available. Older graphics drivers use a lower-resolution CPU animation. Turning off animation effects in Windows gives a still background on launch. For troubleshooting, set `ACS_DISABLE_GPU=1` before starting the app to force the CPU path.

## Read inventory

Open **Aruba → Wynn Towers → Room WiFi**. Enter your controller username and password and select **Sign in**. Signing in loads inventory only. Closing Room WiFi clears the view and returns you to the Towers tab. All displayed inventory comes from the controller. Use **Refresh inventory** to reload it. Deployment requires a separate review, confirmation and sign-in.

## Choose an action

After selecting an AP group, use the left menu or press **Ctrl+K**. Search for **Provision**, **Add WLAN to Group** or **Remove**. Up and Down change the highlight. Enter or a displayed number selects an action. Esc cancels. Only actions available to the selected group appear. Selecting an action never runs a change.

## Provision

1. Search for rooms or select **ACS_Office** in the **AP group** dropdown. Selecting ACS_Office clears the room filter and shows all office APs. A single number matches any part of a room number or AP name. Lists and ranges match exact rooms. Choose one source group.
2. Choose **Provision**. Enter the customer name, SSID, VLAN, security and role. Check each AP to move. Office moves are limited to one eligible AP. **Select all** in room search selects eligible online APs from the chosen group in the results.
3. Review the new group, source WLANs, customer WLAN, selected AP names and reboot impact. Confirm and sign in once. The app creates the group and WLAN, links the original WLANs and supported named profiles, verifies the inventory, then moves the checked APs one at a time. Each move interrupts service. The original group retains its WLANs.
4. If a group already exists, independently verify the customer, source, destination and WLANs. Choose **Use existing group and WLANs** to move checked APs without creating a group or WLAN. This can also finish a partially applied order after a fresh inventory read.

## Add or remove a WLAN

**Add WLAN to Group** applies to every AP in the selected group. Verify the destination in the form and review. For a managed customer group or DigiValet, **Use an unassigned WLAN** links an existing complete profile. DigiValet never offers AP moves. Original hotel groups never offer direct changes.

In ACS_Office or DigiValet, choose **Remove**, enter the exact ACS WLAN name and confirm ACS ownership and the group-wide impact. All five profiles must match and the app checks for other uses across Towers. The group and profiles remain intact.

In a managed customer group, choose **Remove** and select the scope. **Restore selected APs only** returns checked APs. **Detach one WLAN only** leaves its five profiles available for reuse. Removing the last customer WLAN requires restoring members first.

## Close an order

On any laptop with this update, refresh inventory, open **Manage orders**, select the customer group and choose **Remove** followed by **Restore APs and delete ACS group**. Clear any room search by opening the full order. Check the complete AP list, the return group from the group code and every customer WLAN against the order. A group code is an inference. Only proceed if you can independently confirm the original assignment and ACS ownership.

The app checks Towers device coverage and configuration references before starting. After confirmation, it restores all assigned APs one at a time, verifies their return online, then detaches each exclusive customer WLAN and deletes its virtual AP, SSID, HT SSID, AAA and 802.1X profiles. The empty customer group is last. Already detached WLANs are outside the order. Original group settings and shared profiles are preserved. DigiValet and original groups cannot be deleted.

A missing or unrecognized device, an offline member, shared references, mismatched settings or incomplete verification block cleanup. Changes are sequential. A stop can leave partial changes. Refresh and verify before deciding what remains.

## Operational limits

The app reads the AP database under `/mm` and effective configuration under `/md/WYNN-ENCORE`. It keeps inventory in memory. All room changes target `/md/WYNN-ENCORE`.

The reader shows each stage, elapsed seconds and bytes received. Large reads allow up to five minutes while data arrives, with a 45-second idle limit. A timeout or incomplete prompt leaves the inventory unavailable. Report only the stage and error message. Never paste the configuration, credentials or AP database.

Use a unique customer name of 1–16 letters, digits or hyphens. Work with one source group at a time. WC and WR identify Wynn Catwalk and Roof, EC and ER identify Encore Catwalk and Roof, FV identifies Fairway Villa and OF identifies ACS_Office. The app distinguishes a source observed during a move from one inferred from an ACS group name on another PC. Confirm the original group independently before restoring. The WLAN list reflects the source at the most recent read. There is no historical archive.

Review each live operation, check the confirmation box and sign in to deploy. Each move or restore reboots the AP and temporarily interrupts service. The app checks the assignment twice while online, then checks the group and WLAN inventory before continuing. It cannot confirm guest connectivity, radio behavior or application access. Verify those separately.

If a check fails, stop and read the controller again. Earlier changes may have applied. There is no automatic retry or rollback. Resolve any pending changes with the controller owner. Keep source and customer groups intact until the original assignments and hotel services have been verified.

## Build and test

Build the root qmake project with `CONFIG+=room_testing` for the standalone Room WiFi application. Add `CONFIG+=release_checks CONFIG+=room_checks` for SuiteChecks, or only `CONFIG+=release_checks` for TowersChecks. Run checks with the Qt offscreen platform using synthetic data. The default project build omits the room suite.
