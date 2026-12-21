# PHOSPHOR/83 MP3 Player

An SD-installable MP3 player app for the M5Stack Cardputer ADV. It adapts the
Cardputer ADV audio pipeline from [AndyAiCardputer's Winamp player](https://github.com/AndyAiCardputer/mp3-player-winamp-cardputer-adv),
originally based on M5Mp3 by VolosR. The upstream MIT attribution is retained
in [LICENSE](LICENSE).

The main PHOSPHOR/83 playlist and player interface appears on the external
320 × 240 display. The built-in screen shows the transport shortcuts and
pixel-drawn play/pause, stop, next and back symbols. Audio decoding and UI
updates share the application loop, and coordinate external TFT drawing and
SD reads through the shared SPI mutex. The app uses the built-in speaker and
reads MP3 files from the SD card root and subfolders.

## Controls

| Key | Action |
|---|---|
| `p` | Play / pause |
| `s` | Stop and reset elapsed time |
| `n` | Next track |
| `b` | Previous track |
| `f` | Open the music-folder chooser; press again to return to the playlist |
| Up / Down | Select a track in the external playlist |
| Enter | Play selected track |
| `v` | Cycle volume from 0 to 20 |
| `l` | Cycle internal display brightness |
| `r` | Restart selected track |
| Esc | Close the folder chooser; otherwise return to ADV Console |
| Delete | Return to ADV Console |

`.mp3` files in the SD card root and subfolders are indexed (up to 100 tracks,
128 directories and eight folder levels). Track labels include their relative
folder path. Press `f` to open the external folder chooser. It lists the SD
root and every folder containing indexed MP3s, including parent folders of
nested music. Use Up/Down and Enter to select a folder; the playlist then shows
tracks in that folder and its subfolders. Press `f` or Esc to return to the
playlist view. Next and previous stay within the selected folder. If a scan
limit is reached, the external display shows `SCAN LIMIT`. The elapsed timer
updates only its minute digits when they change and its seconds digits each
second; other interface regions are not redrawn for the timer. Track duration
and ID3 metadata are not currently displayed. If the external panel is
unavailable, the internal display retains the transport controls and reports
the display fault.

## Build and package

```bash
pio run -e app-mp3-player
python3 tools/package_app.py \
  --manifest apps/mp3-player/manifest.json \
  --binary dist/app-mp3-player/app-mp3-player-firmware.bin \
  --out dist/sd/apps/mp3-player
```

Copy `dist/sd/apps/mp3-player/` to `SD:/apps/mp3-player/`, then choose **APPS**
in ADV Console and install **MP3 Player**. Playback depends on the pinned
ESP8266Audio 1.9.7 library and compatible MP3 files; physical audio and SD
concurrency acceptance is still required.
