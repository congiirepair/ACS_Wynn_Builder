# Controller statistics

Choose **Statistics** in the sidebar, select the controller and sign in with its controller account. **View statistics** reads a snapshot. **Refresh** reads again. The time at the bottom is the last successful read in the laptop’s local time.

Type part of an SSID to filter the table. **Client share** is the number of clients on that SSID divided by the connected client count across the entire controller. Filtering keeps the same denominator. For example, 15 of 100 clients stays at 15% when only one SSID is visible. An empty controller shows 0% for each network.

## Reading the totals

- Wynn & Encore, Stations Casinos and Wynn Towers use the [Aruba AP database summary](https://arubanetworking.hpe.com/techdocs/CLI-Bank/Content/aos8/sh-ap-db-summary.htm) for access points up and down. The [ESSID summary](https://arubanetworking.hpe.com/techdocs/CLI-Bank/Content/aos8/sh-ap-essid.htm) supplies the reported SSIDs, AP coverage and client counts. An AP serving multiple SSIDs contributes to each of those rows. The top AP total counts it once.
- Wynn Cisco shows joined and unjoined APs from [AireOS join statistics](https://www.cisco.com/c/en/us/td/docs/wireless/controller/8-10/cmd-ref/b-cr810/show_commands_a_to_i.html). An AP that tried to join can appear in this list. “Not joined” alone doesn't establish an outage. The WLAN total counts IDs. The SSID table combines clients from all WLAN IDs with the same SSID.

## Session and data handling

The picker starts on the current controller. Changing it clears the form and results without switching the deployment target. Search runs locally.

When opening Statistics from Stations Casinos, check the username from the Stations form. If there is a matching deployment sign-in, **Use active Stations session** opens a separate read-only shell on that connection. Uncheck it to sign in separately. If the controller refuses another shell, sign in separately or close the existing session first.

A separate Stations sign-in uses SSH Password once. Refresh uses that connection while the panel is open. Switching controllers or closing Statistics closes the separate connection and leaves Deploy alone. If the session expires, sign in again. The app never retries a rejected password automatically. Other controllers use a separate SSH session per read.

On Aruba, Statistics uses the same controller address, node path and node selection command as deployment. It checks the prompt after selecting the node and after each summary. A missing or unexpected node stops the read. The verified path appears beside the update time. The default commands are shown below.

| Platform | Session setup | Data |
| --- | --- | --- |
| Wynn & Encore | `no paging`, `cd /md/WYNN-ENCORE-CONV` | `show ap database-summary`, `show ap essid` |
| Stations Casinos | `no paging`, `change-config-node /mm` | `show ap database-summary`, `show ap essid` |
| Wynn Towers | `no paging`, `cd /md/WYNN-ENCORE` | `show ap database-summary`, `show ap essid` |
| Cisco | `config paging disable` | `show ap join stats summary all`, `show wlan summary`, `show client summary` |

If the Aruba AP summary cannot be verified, the app checks the [AP database](https://arubanetworking.hpe.com/techdocs/CLI-Bank/Content/aos8/sh-ap-database.htm) on the same node. It requests only the total lines with `show ap database status up | include Total`, `show ap database status down | include Total` and `show ap database | include Total`. It uses the counts only if the up and down counts add up to the overall total.

Aruba verifies AP totals and the SSID list independently. A dash means the count is unavailable. If only AP totals are missing, you can still search the SSIDs and see their client counts and shares. If the SSID list is incomplete, the table clears and verified AP totals remain visible. If the node changes, the app discards the entire result.

Only aggregate counts, SSIDs and Cisco WLAN IDs reach the results table. The app discards individual client records after counting them. If the reported totals and rows disagree, refresh for a new snapshot. The commands run sequentially, so a busy network can change during a read.
