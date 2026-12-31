# Spool

A Windows desktop app in C++ that turns YouTube and SoundCloud links, or your own files, into the format you want.

## Run it

1. Get `Spool.exe` from the **Releases** page and open it. It isn't code-signed, so Windows may show "Windows protected your PC". Choose **More info**, then **Run anyway**.
2. Press **Set up now** once. It downloads yt-dlp, FFmpeg and Deno from their official GitHub pages (about 460 MB on disk) and checks each file against its published checksum.
3. Copy a link, press **Paste** (or Ctrl+V), pick a quality, press **Get**.

Files go to `Music\Spool` and `Videos\Spool`. Settings and the helper programs live in `%LOCALAPPDATA%\Spool`. Delete that folder and the exe to uninstall.

## Updates

Spool looks for a new version when it opens and every few hours. It downloads it in the background, checks it against its published checksum, and shows **Restart to update**. If you don't press it, the new version starts next time. yt-dlp is kept up to date the same way. Both can be turned off in Settings.

**To release a new version:** push a change to the main branch. GitHub builds `Spool.exe`, tests it and publishes it as the newest release (see `.github/workflows/release.yml`). If a build or test fails, nothing is released. Changing only `.md` files doesn't make a release.

If YouTube downloads start failing, press **Settings > Update downloader**. YouTube changes often and yt-dlp catches up quickly.

## What you can change

- **Video:** MP4, MKV, WebM, MOV, AVI. Any quality the video has, up to 8K. Frame rate, HDR, codec, re-encoding on CPU, NVIDIA, AMD or Intel.
- **Sound:** MP3, M4A, Opus, OGG, FLAC, WAV, or the untouched original. Bitrate, sample rate, bit depth, channels, volume, loudness, fades, speed, pitch.
- **Tags and cover:** press **Edit** on a track to fix its title, artist, album or cover first. "Artist - Song (Official Video)" is cleaned up by itself, and Settings can leave the artist out of song names.
- **Automatic tags:** music is looked up on [MusicBrainz](https://musicbrainz.org) by artist, title and length to fill in the album, track number, date, genre and cover. This sends the artist and song name to them. It can be turned off in Settings.
- **Trim:** press **Trim** to listen and drag the start and end on the waveform.
- **History:** Spool remembers what you downloaded, warns you about repeats and picks up unfinished downloads.
- **Following:** follow a playlist and new tracks download by themselves while Spool is open.
- **Both:** cutting, cover art, tags, chapters, subtitles, file names, and raw yt-dlp or ffmpeg options.
- **Look:** Modern or Legacy style, every colour (the logo and taskbar icon follow the accent), font, size, density, corners for panels, buttons, bars and pictures, outlines, 3D edges, opacity, background picture, progress bar, menu position, app name. Themes can be saved and shared.

**Plays in any app** is on by default for MP4 and MOV. It picks H.264 where the site has it and converts 1440p and 4K, on your graphics card when it can. Turn it off for faster downloads if your player handles VP9 and AV1 (VLC does).

## Build it yourself

Visual Studio 2022 or newer with "Desktop development with C++". (The included exe was built with MinGW, using the Linux command below.)

    cmake -B build
    cmake --build build --config Release

From Linux with mingw-w64: `cmake -B build -DCMAKE_TOOLCHAIN_FILE=mingw.cmake`. Tests: add `-DSPOOL_TESTS=ON`.

| File | What's in it |
|---|---|
| `src/ui.cpp` | every screen |
| `src/settings.cpp` | built-in themes and presets |
| `src/engine.cpp` | the queue and all yt-dlp / ffmpeg commands |
| `src/library.cpp` | history, followed playlists, title clean-up |
| `src/songinfo.cpp` | MusicBrainz lookup |
| `src/player.cpp` | playback in the trimmer |
| `src/util.cpp` | Windows plumbing |
| `src/main.cpp` | window and render loop |

## Libraries

Dear ImGui (MIT), GLFW (zlib), nlohmann/json (MIT), miniz (MIT), miniaudio (public domain), stb_image (public domain). Their licences are in `third_party`.

Only save things you made, have permission for, or that are free to share. YouTube's terms don't allow downloads without permission.
