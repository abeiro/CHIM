# Audio and image cache viewer contract

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/cache_browser.php`, SHA-256
`3912842b56100dbd1d4c7befda04113f37580735a3f8dc7fbe4d637648328b0e`.
Native source: chevo UI stack `0034b38afbcc14560a70e35743753197a5d60ed5`.
The Control Panel now implements the bounded audio inventory described below.

## Donor operations

| Operation | Pinned behavior |
| --- | --- |
| Audio listing | Recursively reads `soundcache`, accepts WAV/MP3/OGG case-insensitively, sorts all discovered matches by descending file modification time, then keeps the newest 300. No stable tie-break is specified. |
| Audio metadata | Shows basename, extension, formatted byte size and server-local modification time. The helper carries the full filesystem path internally; this need not be exposed by a native API. |
| Playback | Native audio controls with `preload="none"`; URL is the installation root plus `/soundcache/` and the encoded relative path. No provider call or synthesis action. |
| Open Audio Folder URL | Opens the installation's `/soundcache/` directory URL in another tab. Whether that server provides an index is installation-dependent. |
| Image count | Separately scans `data/pictures/gallery` for JPG/JPEG/PNG/WebP/MP4 and displays the count of the newest-at-most-300 results. This is not an unrestricted total. |
| Image browsing / Open Gallery | Embeds `soulgaze_gallery.php?embed=1` and links to the full gallery. The cache page does not implement gallery storage or its actions. |

There is no cache Delete, cleanup, synthesis, upload or Refresh handler here.
The helper returns empty for a missing root and catches enumeration exceptions,
returning partial results. Empty output is therefore not reliable proof that a
live cache contains no assets. A native reader should distinguish unavailable
storage from a verified empty listing.

## Native storage boundaries

- `AudioCache::getDefaultDirectory()` identifies published dialogue audio under
  `cache/audio`. Its public operations are path, existence and publication,
  not an administration listing or HTTP-serving contract.
- `VoiceSampleCache` uses `cache/voices`; TTS Studio administers those reusable
  voice samples. They are not dialogue playback history.
- `VoicePreview` uses `cache/tts-preview`, explicitly outside the dialogue cache.
- `NarratorAudio` uses a private, permission-checked temporary directory and a
  ten-minute availability window. A general cache viewer must not enumerate it.
- `vision/describe` validates an input JPEG and returns description text. It
  does not publish a gallery asset. See [gallery-contract.md](gallery-contract.md)
  for its separate authoring, serving and lifecycle blockers.

The native audio cache accepts plain keys of at most 200 bytes and rejects path
separators, dot prefixes, `..` and control characters. Donor nested paths cannot
be assumed valid native keys. Both donor scanning and native `exists()` follow
file symlinks; neither is an authorization or containment check for HTTP serving.
Do not transplant recursive scanning or return `getPath()` as an asset URL.

## Native inventory

The cache tab reads metadata only, on demand, for local browsers. It scans the
top level of the published audio directory and inspects up to 2,000 entries.
It shows up to 300 regular WAV files, sorted by modification time with a
filename tie-break. An incomplete scan may omit newer files. Image browsing
requires a gallery producer and owned asset storage. A missing or unreadable
cache folder is unavailable. The cache directory and its parent must be real
directories because the inventory skips filesystem links.

## Cleanup assessment

Published WAVs can still be needed by pending or replayable messages. Cache
keys and modification times do not establish whether playback has finished.
A cleanup feature would need a retention policy coordinated with active
publication and message references. Keep reusable voice samples, previews,
private narrator audio and durable image or portrait assets outside any
published-audio cleanup.

## Original contract probe

On 2026-11-14, 28 checks passed using the two exact donor functions and native
AudioCache methods with synthetic owned files. They exercised extension filters,
recursion, newest-300 selection from 302 files, formatting, hidden files,
out-of-root file symlinks, native key refusals and markup/URL contracts.
The synthetic directory was removed in `finally`. Local evidence is
`chevo-web-cache-contract/results.json`; probe code is outside Git.
No live cache, private narrator data, database, provider, browser, playback
device, production runtime or game was accessed. The probe preceded the native inventory.

## Native verification

Disposable files exercised the scan and display limits, ordering, escaped names,
link exclusion, protected stores and local-only access. The running cache tab
was inspected at desktop and narrow widths. No deployment or game test ran.
