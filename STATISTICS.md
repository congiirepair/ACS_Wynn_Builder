# Controller statistics

Choose **Statistics** in the sidebar, select the controller and sign in with its controller account. **View statistics** reads a snapshot. **Refresh** reads again. The time at the bottom is the last successful read in the laptop’s local time.

Type part of an SSID to filter the table. **Client share** is the number of clients on that SSID divided by the connected client count across the entire controller. Filtering keeps the same denominator. For example, 15 of 100 clients stays at 15% when only one SSID is visible. An empty controller shows 0% for each network.

## Reading the totals

- Wynn & Encore, Stations Casinos and Wynn Towers use the [Aruba AP database summary](https://arubanetworking.hpe.com/techdocs/CLI-Bank/Content/aos8/sh-ap-db-summary.htm) for access points up and down. The [ESSID summary](https://arubanetworking.hpe.com/techdocs/CLI-Bank/Content/aos8/sh-ap-essid.htm) supplies the reported SSIDs, AP coverage and client counts. An AP serving multiple SSIDs contributes to each of those rows. The top AP total counts it once.
- Wynn Cisco shows joined and unjoined APs from [AireOS join statistics](https://www.cisco.com/c/en/us/td/docs/wireless/controller/8-10/cmd-ref/b-cr810/show_commands_a_to_i.html). An AP that tried to join can appear in this list. “Not joined” alone doesn't establish an outage. The WLAN total counts IDs. The SSID table combines clients from all WLAN IDs with the same SSID.

## Session and data handling

Statistics uses a separate SSH session for each read. The picker starts on the current controller. Changing it clears the form and results without switching the deployment target. Search runs locally.

On Aruba, Statistics uses the same controller address, node path and node selection command as deployment. It checks the prompt after selecting the node and after each summary. A missing or unexpected node stops the read. The verified path appears beside the update time. The default commands are shown below.

| Platform | Session setup | Data |
| --- | --- | --- |
| Wynn & Encore | `no paging`, `cd /md/WYNN-ENCORE-CONV` | `show ap database-summary`, `show ap essid` |
| Stations Casinos | `no paging`, `change-config-node /mm` | `show ap database-summary`, `show ap essid` |
| Wynn Towers | `no paging`, `cd /md/WYNN-ENCORE` | `show ap database-summary`, `show ap essid` |
| Cisco | `config paging disable` | `show ap join stats summary all`, `show wlan summary`, `show client summary` |

Only aggregate counts, SSIDs and Cisco WLAN IDs reach the results table. The app discards individual client records after counting them. If the reported totals and rows disagree, refresh for a new snapshot. The commands run sequentially, so a busy network can change during a read.
