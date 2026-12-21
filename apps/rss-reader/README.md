# RSS Reader (`rss-reader`)

Standalone SD-installable dual-screen RSS Reader for **ADV Console** on the **M5Stack Cardputer ADV**.

- **App ID:** `rss-reader`
- **Version:** `0.5.5`
- **SD package location (final):** `SD:/apps/rss-reader/`
- **Configuration:** `SD:/data/rss-reader/config.json`
- **Article index:** `SD:/data/rss-reader/articles.json`
- **Per-feed article cache:** `SD:/data/rss-reader/feed-<feed-id>.json`
- **Build environment:** `app-rss-reader`

## Implemented Through Part 5

### Feed and category management

- Add, edit and confirmed-delete subscriptions with stable numeric feed IDs
- HTTP/HTTPS URL validation and normalised duplicate rejection
- Up to five user categories plus implicit non-counting `UNCATEGORISED`
- Category create/rename/delete, with feeds reassigned to `UNCATEGORISED` on category deletion
- Explicit user-provided names preserved; host-derived automatic names replaced by retrieved feed titles

### RSS/Atom retrieval

- RSS 2.0 and Atom 1.0 parsing
- Feed title and description
- Article title, link, publication date, GUID/Atom ID and plain-text body
- CDATA, XML entities, common HTML entities and embedded HTML conversion
- Stable 64-bit article identity derived from feed ID plus GUID/link/fallback fields
- Duplicate suppression within each feed and across cache merges
- Manual refresh of one selected feed or all subscriptions
- Non-blocking FreeRTOS worker with bounded job/result queues
- 12-second connection timeout, 20-second read timeout and 30-second request budget
- Maximum three redirects; HTTPS-to-HTTP redirect downgrades are rejected
- Incremental feed parsing with a 1 MiB decoded response limit, 2 MiB HTTP wire
  limit and fixed parser state below 10 KiB; no complete response buffer
- Content-Length, connection-close and chunked HTTP bodies (including extensions
  and trailers); incomplete downloads cannot replace an existing cache
- Specific HTTP status, TLS, clock, parser and SD failures remain visible after
  refresh; single-feed errors are not replaced by a generic failure count
- TLS certificate verification using an embedded ESP-IDF x509 CA bundle
- `NetworkManager` connection state is shown on both displays and refresh is refused while Wi-Fi is offline. Configure saved Wi-Fi credentials in ADV Console first.

No general webpage scraping or browser engine is included. Only feed-supplied article content is cached.

### Article reader

- External 320 x 240 reading surface with feed, category, article title, date,
  article index, read state, wrapped text, scroll position and compact hints
- Internal 240 x 135 screen provides compact reading context while the external
  panel is present and becomes a complete reading surface when it is unavailable.
  Internal content uses ADV Console-scale bitmap typography: 3.0x body text and
  2.5x header/footer text, with paged layouts sized around that larger grid.
- Allocation-free word wrapping with explicit paragraph boundaries and hard
  wrapping for overlong words
- Up/Down scroll by one wrapped line; Left/Right move to the previous or next
  article; Esc/Back returns to the filtered article list, then to the category
  or feed-selection context from which browsing began
- `Ctrl + -` / `Ctrl + _` decreases text size and `Ctrl + =` / `Ctrl + +`
  increases it. The reader supports 1x, 2x and 3x integer bitmap scales.
- One source-text anchor is shared by both displays, so each surface reflows to
  its own width without a stretched framebuffer and retains the reading position
  while zooming or opening and closing the main menu
- Scrolling and zoom redraw only the body/status viewport; menus, article
  changes and other application state transitions use a full direct redraw.
  No full-screen sprite or double framebuffer is allocated.
- Network refresh results and on-demand article bodies use reusable global
  storage rather than multi-kilobyte Arduino loop-stack locals. This prevents
  loop-task stack exhaustion immediately after launch.
- Background refresh preserves the open article by stable ID even when newer
  articles are inserted ahead of it
- An article is marked read only after its cached body has been loaded
  successfully into the reader. Read state is written to the per-feed cache and
  the article index; missing bodies remain unread.

### OPML import

- `Fn+M` -> `IMPORT OPML` opens a bounded SD directory browser for `.opml`
  files. Directories remain selectable so files can be reached anywhere on the
  card, including `SD:/apps/rss-reader/`.
- The bundled `curated_feeds.opml` is copied into the SD application
  package and can be imported from `SD:/apps/rss-reader/`. It contains 34 feed
  outlines; because the final feed limit is 32, the preview reports two as
  capacity-skipped unless existing duplicate slots reduce that number.
- OPML 1.0 and 2.0 documents are parsed without an XML DOM. The file is capped
  at 64 KiB and all resulting subscription/group state is fixed-capacity.
- `xmlUrl` is the only feed-location attribute used. `htmlUrl` is ignored.
- Feed labels come from `title`, then `text`; a missing label uses the host name
  and remains eligible for replacement by a retrieved feed title.
- Nested outline groups are supported. The deepest non-empty enclosing group is
  proposed as the category name.
- Existing subscriptions and duplicate URLs inside the document are skipped
  and counted. Invalid or non-HTTP(S) URLs are rejected and counted.
- Preview shows the parsed subscriptions and skip/rejection counts. A category
  mapping screen lets every imported group map to an existing category, a newly
  created category, or `UNCATEGORISED`.
- The import is refused if the selected mappings would exceed the five-category
  limit. No existing feed or category is removed or overwritten.
- A separate confirmation screen is required before configuration is written.
  Configuration is saved through the existing temporary-file/readback/replace
  path, and a persistence failure rolls the in-memory catalogue back.
- The result screen reports imported, duplicate-skipped, invalid-rejected,
  capacity-skipped and newly created category counts.

### Offline cache

- Up to 20 recent articles per feed on SD
- Full per-feed cache contains article text, title, link, date, GUID, stable ID and read/unread state
- A bounded 48-entry `articles.json` index makes recent cached article metadata available at startup
- The current article body is loaded from its per-feed cache on demand and marked read
- Cached article bodies remain available without Wi-Fi
- Refresh and cache failures never replace or delete the previously successful cache
- Cache merge retains existing articles and preserves read state for duplicate IDs

Memory limits are explicit:

| Limit | Value |
|---|---:|
| Decoded HTTP/feed response | 1 MiB, processed incrementally |
| HTTP wire bytes | 2 MiB |
| XML parser state | Less than 10 KiB, independent of document length |
| XML nesting / tag / retained raw field | 24 levels / 2 KiB / 4 KiB |
| Articles parsed per feed/refresh | 20 |
| Plain text retained per article | 768 characters |
| Per-feed cache file | 32 KiB |
| Recent article summaries in RAM | 48 |
| Feed title | 63 characters |
| Feed description | 159 characters |
| Feed URL | 191 characters |
| OPML file | 64 KiB |
| OPML groups in mapping UI | 32 |
| OPML directory entries in browser | 32 |

## Stored Configuration

Configuration schema version 2 adds `auto_name`. Version 1 files are migrated: a name matching the old host-derived default becomes automatic; all other names remain explicit.

```json
{
  "schema_version": 2,
  "next_feed_id": 3,
  "categories": ["TECHNOLOGY", "NEWS"],
  "feeds": [
    {
      "id": 1,
      "url": "https://example.com/feed.xml",
      "name": "Example Feed",
      "category": 0,
      "auto_name": false
    }
  ]
}
```

`category: -1` means `UNCATEGORISED`.

## SD Safety

All configuration and cache I/O is serialised through `StorageManager`'s recursive SPI mutex using `SpiBusLock`. Network requests never hold the SD/display mutex. `SdRssFileSystem` refuses filesystem access while USB mass-storage owns the card.

Configuration and cache writes use temporary-file readback verification and controlled replacement with rollback. If the target is missing at startup, an existing `.bak` or `.tmp` candidate is promoted and strictly validated before use. FAT32 rename remains failure-aware rather than power-loss atomic.

Cache reads, output and readback buffers use their actual JSON lengths. Merges
reuse the existing cache in place. Parsed feed state is freed before writing,
and JSON state is released before readback, reducing peak heap use. JSON
allocation failures abort the write rather than saving incomplete metadata;
an old-cache read failure also leaves the existing cache untouched.

### Refresh repair in 0.5.4

ABC, Guardian and Hackaday responses retrieved on the host exceeded the old
32 KiB buffer limit. ABC and Hackaday also used HTTP chunk framing, previously
passed unprocessed to the XML parser. Those downloaded responses, plus SMH,
now pass the actual download/parse/cache pipeline in host transport tests, in
both length-delimited and chunked forms. This is host evidence; device Wi-Fi,
TLS and SD results still require observation. TLS verification stays enabled;
the worker waits up to 15 seconds for ClockManager to establish certificate time.

### TLS trust-chain repair in 0.5.5

The older Arduino CA-bundle callback rejected cross-signed Google roots by
following their issuer to an obsolete root, even though the correct Google
root was already in the embedded trust store. The error was reproduced with
the unmodified callback and Mbed TLS 2.28.7 for 16 of the 34 bundled feed hosts.

RSS Reader now recognises a trusted CA by **both its exact subject and exact
public key**. Short chains still require a valid signature by a trusted issuer.
Hostname, expiry, key-usage and other certificate checks remain enforced.
The CA bundle is unchanged; no removed legacy root was added back. An
RSS-only linker wrapper installs this verifier without modifying the SDK or
other apps. A fixed root index costs less than 1 KiB. Article/XML allocations
now occur after HTTPS headers are received, leaving more heap for TLS setup.

All 34 bundled feed hosts pass live host TLS handshakes using the repaired
callback and Mbed TLS 2.28.7. Negative tests reject expired, wrong-hostname,
tampered, incomplete and untrusted chains, including a same-name/different-key
CA. These are host results; physical Cardputer refresh remains unverified.
See `docs/RSS_READER_TLS_HANDOFF.md` for exact checks and limitations.

## Keyboard

- `Up` / `Down`: move through lists and menus; scroll the article reader
- `Left` / `Right`: previous/next article, category cycling in the feed form, or text cursor movement
- `Enter`: select, advance fields, save from the Category field, browse a feed, or open an article
- `Esc`: return/cancel; `Back` is Backspace while editing text
- `Tab`: global internal/external keyboard-focus toggle
- `Fn+M`: open or close the main menu from anywhere
- `Ctrl + -` / `Ctrl + _`: decrease reader text size
- `Ctrl + =` / `Ctrl + +`: increase reader text size
- `N`: add a feed/category
- `E`: edit/rename
- `D`: request deletion with explicit confirmation
- `R`: refresh the selected feed, or all feeds when on All Feeds
- Menu `REFRESH`: refresh all subscriptions
- Menu `IMPORT OPML`: browse, preview, map categories and confirm an OPML import

Text fields preserve ordinary `; . , /` punctuation. The Cardputer reports `:` as a printable `Char(':')` when `Ctrl+;` is held. Fn+M is the native matrix chord, not `Ctrl+M`.

## Build and Verify

```bash
pio run -e app-rss-reader
# Optional native TLS dependency preparation (CMake + Python cryptography):
python3 tools/test_rss_tls_native.py
python3 -m unittest discover -s tests -p "test_*.py" -v
python3 tools/package_app.py \
  --manifest apps/rss-reader/manifest.json \
  --binary .pio/build/app-rss-reader/firmware.bin \
  --out dist/sd/apps/rss-reader
```

The packaged application is written to `dist/sd/apps/rss-reader/`, together
with the bundled OPML sample. Direct upload remains blocked by
`tools/pio_guard.py`.

## Installation

1. Copy `dist/sd/apps/rss-reader/` to `SD:/apps/rss-reader/`.
2. Insert the SD card and open `APPS` in ADV Console.
3. Select **RSS Reader**, install/launch it, and configure Wi-Fi in ADV Console
   if it is not already connected.
4. Add feeds manually or use `Fn+M` -> `IMPORT OPML` and navigate to
   `SD:/apps/rss-reader/curated_feeds.opml`.
5. Use `REFRESH` from the menu to retrieve feeds. Previously cached articles
   remain readable without Wi-Fi.

## Verification Status

Part 5 is verified by source review, OPML parser/mapping/navigation host tests,
the full Python test suite, manifest validation, firmware build and package
integrity checks. Physical SD browsing/import, display rendering, keyboard
chords, sustained SD/display concurrency, TLS/network retrieval, APPS
installation/boot and power-loss durability remain unverified on the Cardputer
ADV.
