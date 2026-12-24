# CHIM

CHIM is an AI companion mod for Skyrim. This repository holds both halves:

| Folder | Holds |
| --- | --- |
| [`client/`](client/) | The SKSE game plugin (`chim.dll`), its Papyrus scripts, `CHIM.esp`, `chim.ini` and build files. Start with [client/README.md](client/README.md). |
| [`server/`](server/) | The PHP server the plugin talks to, served at `http://<host>:8100/chim/`. Start with [server/README.md](server/README.md). |

The [CHIM port map](server/install.txt) reserves TCP 8100 through 8109. The game and browser use 8100, including `/chim/ws`. The WebSocket backend (8101) and notification API (8102) stay internal. Ports 8103 through 8109 are reserved for future CHIM services.

Each folder has its own `AGENTS.md` (or `AGENT.md`), coding standards and `.gitignore`. DwemerDistro installs only `server/` into the WSL server.

Client and server change together: a plugin change that needs a new server route lands in the same pull request.

Beta notes are in [BETA.md](BETA.md).

## Licence

CHIM, both `client/` and `server/`, is licensed under the GNU General Public License, version 3. See [LICENSE](LICENSE).
Authors are listed in [CREDITS.md](CREDITS.md). Third-party work is listed in
[client/THIRD_PARTY_NOTICES.md](client/THIRD_PARTY_NOTICES.md) and [server/THIRD_PARTY_NOTICES.md](server/THIRD_PARTY_NOTICES.md).
