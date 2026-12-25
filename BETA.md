# CHIM 4 Public Beta

## What This Is

- CHIM 4 is a new mod. It is not an update of CHIM (Legacy).
- It has two parts: the game plugin (Skyrim) and the CHIM server.
- This is a beta. Expect bugs, and back up your saves and database.

## Requirements

### Server

- Debian 13 (trixie) with PHP 8.4. Debian 12 (PHP 8.2) is too old.
- PostgreSQL with the pgvector extension.
- Apache 2.4.
- Full steps: [server/install.txt](server/install.txt).

### Game

- Skyrim SE/AE 1.6.1170 (flat screen) is the tested runtime.
- Skyrim VR 1.4.15 loads, but is untested in this beta.
- SKSE (SKSEVR on VR).
- Address Library for SKSE Plugins (the VR Address Library on VR).
- Magelight UI 1.9.2 or newer, or PrismaUI. CHIM prefers Magelight UI.
- SkyUI, for the CHIM MCM.
- VR only, optional: HIGGS, for held objects.

## Before You Install

- Disable or remove CHIM (Legacy) / AIAgent. Both MCMs are named CHIM and some files clash.
- Install CHIM 4 as a new mod. Never merge it into a legacy mod folder.

## Server Install

- Manual for now. Follow [server/install.txt](server/install.txt).
- DwemerDistro support comes later.

## Settings File

- The game ZIP has no `chim.ini`. CHIM writes it the first time the game starts.
- After an update, CHIM adds new settings to it. It never changes your values.
- MO2: the file appears in the **Overwrite** folder. You can move it into its own mod, such as
  **CHIM 4 Settings** (keep the path `SKSE/Plugins/chim.ini`).
- Vortex or manual install: `Data/SKSE/Plugins/chim.ini` in the game folder.
- The CHIM MCM and CHIM Settings in game save their changes to this file.

## Game PC and Server on Different Machines

Set the server address (`ApiUrl`) in CHIM Settings in game, or in `chim.ini` on the game PC:

```ini
[Connection]
ApiUrl=http://<server LAN IP>:8100/chim
```

Open the server UI from any browser at `http://<server LAN IP>:8100/chim/ui/`.

Anyone who can reach port 8100 has full control of CHIM. They can change any setting, use the API
keys saved in it and install server plugins, which run code on the server. Expose the port only on
a trusted network, bound and firewalled in the web server (see section 9 of
[server/install.txt](server/install.txt)).

## Updates

- There are no in-app updates during the beta.
- Back up the database first.
- Install the new game ZIP and the new server files by hand.
- Coming from an earlier beta that installed `chim.ini` inside the CHIM 4 mod folder? Move that
  file into its own mod (or MO2's Overwrite folder) first, so the update cannot replace it.
- Run `php bin/migrate.php` from the server folder.

## Known Issues

- The old relationship pairs were removed. Sentiment relationships replace them. See [server/managers/SentimentManager/README.md](server/managers/SentimentManager/README.md).
- Skyrim VR is untested.
- CHIM 4 does not detect a CHIM (Legacy) install yet. Remove it yourself.

## Support

Ask in the Dwemer Dynamics Discord: https://discord.gg/NDn9qud2ug

## Uninstall or Roll Back

1. Disable the CHIM 4 mod in MO2 or Vortex.
2. Stop the CHIM 4 server services.
3. Restore your database backup if needed.
4. Re-enable CHIM (Legacy) if you want it back.

Saves made with CHIM 4 may report missing `CHIM.esp` records.

## Licence

GPL-3.0. See [LICENSE](LICENSE).
