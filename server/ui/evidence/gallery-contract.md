# Soulgaze gallery and visual-context ownership

Donor: HerikaServer `748f62d48dfcc9519320bcfd9a585cb1cc23a4ab`,
`ui/soulgaze_gallery.php`, `lib/visual_context.php` and gallery command handlers.
This is a targeted contract audit, not complete acceptance of the page's 31
original source candidates or its external image providers.

## Distinct donor operations

| Operation | Donor behavior | Missing native contract |
| --- | --- | --- |
| Gallery browse / lightbox | Recursively enumerates JPG/JPEG/PNG/MP4 files under data/pictures/gallery, newest file time first; exposes file URLs, names, sizes and visual-context associations. | Bounded asset catalog, owned file identities, authorized serving, supported MIME/size limits and lifecycle. An observation description is not an image/video asset. Do not transplant unrestricted recursive/symlink enumeration. |
| Upload | Accepts JPG/JPEG/PNG extension and up to 20 MiB, creates a local uploads filename and redirects. | Byte-validated storage, collision/replacement policy, limits and stable asset URLs. Native vision's 512-KiB JPEG input limit is a different contract. |
| Select for NPC portrait | Picker posts gallery_selected with the chosen URL; npc_master copies/assigns a portrait. | Exact owned asset reference and NPC assignment with current-value guards. A page-supplied URL or current actor name is not an owned stable image identity. |
| Visual-context Save / Lock | Edits associated description and locked flag; donor helper marks edited description user_edited and updates audit time. | Persistent authored visual records, versioned edits, lock semantics and actual prompt consumer. Native NPC appearance text is not this record. |
| Remove Record | Deletes the authored visual-context record while leaving the gallery image. | Guarded record removal/recovery and consumer invalidation, separate from deleting the file. |
| Delete image/video | gallery_delete removes selected files and associated image-path visual records. | Reference-aware deletion, atomic metadata/file handling, dependent portrait/record policy and recovery. No generic filesystem-delete endpoint is acceptable. |
| Style conversion / animation | Separate command URLs create provider-derived assets; animation can produce video. | Supported provider/action metadata, explicit remote cost/effects, source/derived identity, bounded processing, failure/unknown-outcome handling and publication ownership. Native image-to-text is not image generation. |

The donor visual_context schema carries subject/plugin/base/reference/cell and
location identity, image path/hash, description, perspective, provider/model,
metadata, lock/active/user-edited state and capture/update times. The gallery
associates up to 1000 visual records by relative image path. This is not a
native schema migration plan, field mapping or evidence that all records have
valid portable actor/base identity.

Three UI-referenced handlers are absent from the pinned donor tree:

- ui/cmd/gallery_tool_convert_style_or_flux2.php
- ui/cmd/gallery_tool_convert_style_replicate_gemini.php
- ui/cmd/gallery_tool_convert_style_replicate_nsfw.php

These are broken source references, not verified working donor operations to
copy. Other referenced handlers were located, not executed or provider-tested.

## Native boundary and decision

`api/v1/vision/describe.php` validates a JPEG with SceneDescription, requires
listener/playthrough identity, resolves the active listener's ITT connector,
uses a nonblocking vision lock and returns text. It does not create the gallery
asset or authored visual-context record above. SceneDescription bounds input
to 512 KiB and a 1280-pixel maximum side; gallery upload is not an interchangeable
way to call that endpoint. No observation or image-generation request is sent.

Current NPC cards use a fixed placeholder; no native asset catalog/portrait
assignment/visual-record administration contract was found in the inspected
source. Private gameplay observations and actor reference resolution remain
with their owners. The user was asked whether gallery storage should stay
blocked or receive a separate owner plan; no answer is assumed. Paid image
transformations remain separate and no owner message has been sent.

A plan must settle asset ownership and serving, identity/provenance, storage
limits, exact portrait references, authored visual consumers and locks,
reference-aware deletion/recovery and derived-asset jobs. Do not infer a durable
gallery from a successful vision description or expose arbitrary local paths.

## Evidence and limits

Controller artifacts: `artifacts/chevo-web-gallery-contract` in CHIM.
Source URL/tree checks identify the three missing handlers. Six GET-only
root/nested checks confirm absent gallery/visual-context/portrait edit entities
and the gallery route. No image bytes or private records are retained. Native
vision and donor handlers were source-inspected, not integration-tested or
data-replayed. No product code, tests/dependencies, upload, deletion, provider,
worker, production deployment, merge, browser or native-game acceptance changes.
