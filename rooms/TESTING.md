# Wynn Towers Room WiFi • 2.5.9-towers.7

## Read inventory

Open **Aruba → Wynn Towers → Room WiFi**. Enter your controller username and password and select **Sign in**. Signing in loads inventory only. Closing Room WiFi clears the view and returns you to the Towers tab. All displayed inventory comes from the controller. Use **Refresh inventory** to reload it. Deployment requires a separate review, confirmation and sign-in.

## Create a group and WLAN

1. Type 3–5 digits to match any part of a room number or AP name. For example, `601` finds both Wynn `601` and Encore `60601`. Lists (`601,602`) and ranges (`601-603`) match exact room numbers. When results span groups, choose one AP group before continuing. **ACS Office** opens the office group directly.
2. Choose **Create group + customer WLAN**. Enter **Customer Name**, SSID, VLAN, security and role. Verify the proposed group name and the WLAN list.
3. Review the combined change. One deployment creates the new customer profiles and group and links the original WLANs and supported named profiles to that group. Original WLANs remain linked to the source group. These links share the original profiles. The customer WLAN goes only to the new group. No APs move during this operation.
4. To use an existing unassigned WLAN in a hotel order, choose **Create group only**, then **Link unassigned WLAN**. Confirm ACS ownership before linking.

## Add a WLAN directly

**Add WLAN to all of ACS_Office** affects every AP in that group. Review the affected APs and deploy one office WLAN at a time. Repeat to add more WLANs. DigiValet also uses direct group-wide WLAN links. AP moves are disabled for DigiValet.

## Move and restore

Choose **Move selected APs** for hotel rooms or **Move one AP to a customer group** for the office. Check the APs and verify the destination. **Select all** includes eligible online APs from the selected group in the current results. Office moves are limited to one AP into an empty office-derived group.

To return individual APs, open **Manage orders**, choose the customer group, then **Restore selected APs**. **Detach customer WLAN** keeps all five profiles for reuse.

## Close an order

On any laptop with this update, refresh inventory, open **Manage orders**, select the customer group and choose **Restore APs and delete ACS group**. Clear any room search by opening the full order. Check the complete AP list, the return group from the group code and every customer WLAN against the order. A group code is an inference. Only proceed if you can independently confirm the original assignment and ACS ownership.

The app checks Towers device coverage and configuration references before starting. After confirmation, it restores all assigned APs one at a time, verifies their return online, then detaches each exclusive customer WLAN and deletes its virtual AP, SSID, HT SSID, AAA and 802.1X profiles. The empty customer group is last. Already detached WLANs are outside the order. Original group settings and shared profiles are preserved. DigiValet and original groups are ineligible.

A missing or unrecognized device, an offline member, shared references, mismatched settings or incomplete verification block cleanup. Changes are sequential. A stop can leave partial changes. Refresh and verify before deciding what remains.

## Operational limits

The app reads the AP database under `/mm` and effective configuration under `/md/WYNN-ENCORE`. It keeps inventory in memory. All room changes target `/md/WYNN-ENCORE`.

The reader shows each stage, elapsed seconds and bytes received. Large reads allow up to five minutes while data arrives, with a 45-second idle limit. A timeout or incomplete prompt leaves the inventory unavailable. Report only the stage and error message. Never paste the configuration, credentials or AP database.

Use a unique customer name of 1–16 letters, digits or hyphens. Work with one source group at a time. WC and WR identify Wynn Catwalk and Roof, EC and ER identify Encore Catwalk and Roof, FV identifies Fairway Villa and OF identifies ACS_Office. The app distinguishes a source observed during a move from one inferred from an ACS group name on another PC. Confirm the original group independently before restoring. The WLAN list reflects the source at the most recent read. There is no historical archive.

Review each live operation, check the confirmation box and sign in to deploy. Each move or restore reboots the AP and temporarily interrupts service. The app checks the assignment twice while online, then checks the group and WLAN inventory before continuing. It cannot confirm guest connectivity, radio behavior or application access. Verify those separately.

If a check fails, stop and read the controller again. Earlier changes may have applied. There is no automatic retry or rollback. Resolve any pending changes with the controller owner. Keep source and customer groups intact until the original assignments and hotel services have been verified.

## Build and test

Build the root qmake project with `CONFIG+=room_testing` for the standalone Room WiFi application. Add `CONFIG+=release_checks CONFIG+=room_checks` for SuiteChecks, or only `CONFIG+=release_checks` for TowersChecks. Run checks with the Qt offscreen platform using synthetic data. The default project build omits the room suite.
