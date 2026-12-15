# Import a WiFi order

Open Wynn & Encore, Stations Casinos, Cisco or Wynn Towers → Create WLAN. Towers always requires manual group selection for new coverage.

## Import one order

1. Copy a screenshot, click the app and press **Ctrl+V**. The review window opens and reads the screenshot automatically. For other options, choose **Import order**. Select **Paste order** for a screenshot or text on the clipboard. **Open screenshot** accepts PNG, JPG and BMP images. Include the header, dates, device count and Notes section.
2. Review the editable fields against the original. WiFi passwords are visible by default. Check every character, particularly 0/O and 1/I. Use the eye button to hide or reveal a password. Recognition can be wrong even if two passes agree. Cancel leaves the form unchanged.
3. Review **AP coverage**. A suggestion replaces all prior group selections and buyouts on the active form. **Choose manually on the form** clears them when you apply. **Keep current coverage** preserves them when you already have a selection.
4. Choose **Apply to form**. This sets WPA2-PSK and replaces the SSID and WiFi password. Cisco also takes the company, end date and number of wireless devices as the maximum client count. The order number is for review only. Use the normal form for open or splash-page orders.
5. Check the AP group preview and existing settings before generating a script. Controller credentials, the selected controller, VLAN, WLAN ID and role stay as they were.

## Venue matching

Start on the controller you intend to use. For example, Avignon is available on Aruba → Wynn & Encore and Cisco. If a room belongs to another controller, the review window can point you to the right tab. Cancel the import, switch tabs and press Ctrl+V again. The app never switches controllers or copies a group between sites automatically.

The order title or a Venue, Location or Coverage field can specify a buyout. The confirmed Wynn Convention and Meeting Space + Expansion description selects Legacy and Expansion only. Use explicit wording such as Encore buyout for other buyouts. A hotel name alone is insufficient.

A specific room or AP group from Sales takes priority over a general heading. The app checks the active controller's group names and display names. Exact matches take priority. For example, Latour 3 selects Latour_3, and Latour 4 selects Latour_1|4. If a Wynn or Encore meeting room has one group and no separate numbered groups, Avignon 2 selects Avignon. This covers every AP in that group. The two scans are compared using the groups they resolve to. If only one scan finds a single group, check that suggestion against the original order. If the scans conflict or miss the room, enter the name in **Room or AP group** and check **AP coverage** before applying. You can also choose groups on the main form. Always compare the preview to the order, especially if Sales used free-form instructions.

The image is read locally in memory. English OCR availability depends on the Windows installation. If recognition fails or important fields are missing, paste the order text or use the existing manual workflow. Use approved data handling practices for the original file, clipboard and generated scripts, which may contain WiFi credentials.

## Synthetic example

    Install Info #100001
    Sample Events - Wynn Convention and Meeting Space + Expansion: Staff Wi-Fi
    12/16/26 12:00 AM - 01/03/27 11:00 PM : (30) Wireless Devices (25-49)
    Notes
    SSID: Sample Staff Password: ExampleOnly7

The bundled list gives 59 AP groups, with Legacy and Expansion selected and Encore cleared. Try adding `AP Group: Latour_3` on its own line under Notes. Only Latour_3 should be selected, with every buyout cleared. Try `Room: Unknown Ballroom` to check the manual option.

Expected Cisco removal date is 01/03/2027 and maximum clients is 30. The bracketed pricing range must not fill the client count. No order data is bundled beyond this synthetic example.
