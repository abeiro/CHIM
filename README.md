# CHIM

CHIM is an AI companion mod for Skyrim. This repository holds both halves:

| Folder | Holds |
| --- | --- |
| [`client/`](client/) | The SKSE game plugin (`chim.dll`), its Papyrus scripts, `CHIM.esp`, `chim.ini` and build files. Start with [client/README.md](client/README.md). |
| [`server/`](server/) | The PHP server the plugin talks to, served at `http://<host>:8081/chim/`. Start with [server/README.md](server/README.md). |

Each folder has its own `AGENTS.md` (or `AGENT.md`), coding standards and `.gitignore`. DwemerDistro installs only `server/` into the WSL server.

Client and server change together: a plugin change that needs a new server route lands in the same pull request.
