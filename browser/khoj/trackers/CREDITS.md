# Tracker list: sources and licences

`trackers.txt` is the list of tracker and advertising domains Khoj blocks
when another site loads them ([ADR 0030](../../../docs/adr/0030-tracker-blocking.md)).
`scripts/update_tracker_list.py` builds it from two sources:

| Source | What it gives | Licence |
|---|---|---|
| [AdAway default hosts file](https://github.com/AdAway/adaway.github.io/blob/master/hosts.txt), by the AdAway contributors | Advertising and analytics hosts, mostly those mobile apps and sites use | [Creative Commons Attribution 3.0](https://creativecommons.org/licenses/by/3.0/) (CC BY 3.0) |
| `additions.txt`, written by the Khoj Authors | Common tracker and ad network domains the AdAway file misses | BSD-3-Clause, as the rest of Khoj |

## Changes Khoj makes to the AdAway list

CC BY 3.0 asks that changes are marked. Khoj:

- reads only the host names (not the addresses or comments);
- removes hosts that would block a site in `keep.txt` or a learning or
  mixed site in `../ncert_taxonomy.json`;
- removes hosts that a parent domain on the list already covers;
- uses each entry for the domain and its subdomains, and only for requests
  that another site makes (third-party requests).

The AdAway project does not endorse Khoj or this use of its list.

## Lists that were not used

These were considered and left out because of their licences (details in
the decision record):

- EasyPrivacy and EasyList: GPLv3 or CC BY-SA 3.0 (share-alike), and written
  in filter syntax with page rules Khoj does not use.
- Disconnect tracking protection list: CC BY-NC-SA 4.0 (non-commercial).
- DuckDuckGo Tracker Radar: CC BY-NC-SA 4.0 (non-commercial).
- Ghostery TrackerDB: CC BY-NC-SA 4.0 (non-commercial).
- AdGuard DNS filter, HaGeZi and OISD lists: GPLv3 (copyleft).
- Peter Lowe's ad and tracking server list: a custom licence ("McRae GPL") that forbids commercial use.
