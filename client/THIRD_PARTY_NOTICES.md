# Third-party notices

chim.dll links the libraries below into itself. Each keeps its own license; the source of each is fetched at
configure time from the pinned commit named in `CMakeLists.txt`.

## GPL-3.0 libraries

These are linked to read the navmesh edge links of the player's plugin files for Background Life travel routes
(`src/features/bgl/NavmeshLinks.cpp`). They are licensed under the GNU General Public License, version 3. Linking them
into chim.dll makes the distributed chim.dll a combined work under the terms of that license.

| Library | Author | Source | Commit |
| --- | --- | --- | --- |
| skqe (Skyrim Query Engine) 0.98 | Cecell | https://github.com/cecell/skyrim-query-engine | `a4a20bfdf953d51cf34364ab53f69d1e72e176d1` |
| bsa-reader 0.1.1 (built with skqe) | Cecell | https://github.com/cecell/bsa-reader | `88e40b4022050d0ea7d850a7804c56dcca58b77f` |
| beth-asset-metadata 0.4.0 (built with skqe) | Cecell | https://github.com/cecell/beth-asset-metadata | `1a9a77786d94aa5188ec28bdbd6da011053d348f` |

The license text is in each repository's `LICENSE` file and at https://www.gnu.org/licenses/gpl-3.0.html.

## Public domain

| Library | Source |
| --- | --- |
| SQLite 3.54.1 amalgamation (built with skqe, `third_party/sqlite`) | https://sqlite.org |
