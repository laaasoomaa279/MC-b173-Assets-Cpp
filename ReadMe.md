# MC-b173-Assets-Cpp

We create an independent and zero-dependency resource extraction and decoding module written in **C++20**, exposed via a pure **C ABI**

This repository serves as the isolated asset pipeline for a modular reconstruction of **MC b173**

Its purpose is to read the official client archive (`b1.7.3.jar`) and audio resources directly from the disk, decompress textures, audio streams, and bitmap glyph metrics into raw memory buffers, and prevent any parsing logic, file I/O, or C++ STL containers from leaking into rendering or gameplay modules

## 1. To understant

This Module is an isolated and closed module, and had **zero third-party libraries** (no `zlib`, `libpng`, `stb_image`, `stb_vorbis`, or `miniz`...)

### What is Inside (`src/`)
* **ZIP / JAR Archive Reader:** parses central directory headers within `b1.7.3.jar` to locate the raw entries and extract them based on their paths
* **DEFLATE Decompressor:** custom decompression engine based on the RFC 1951 standard, utilizing the Huffman and LZ77 algorithms, which supports both ZIP archives and PNG image data streams
* **PNG Image Decoder:** decodes 8-bit RGB/RGBA/Grayscale/Indexed PNG textures, such as `terrain.png`, `gui/items.png`, and `font/default.png` into raw top-down RGBA8 pixel buffers, including b173 dynamic liquid/portal texture patching and `foliagecolor.png` / `grasscolor.png` biome colormap sampling
* **OGG Vorbis Audio Decoder:** decodes `.ogg` sound effects and C418 music tracks into interleaved stereo 16-bit/float PCM buffers ready for playback
* **Bitmap Font Metrics:** computes exact per-character glyph widths from `font/default.png` and parses `font.txt` / `splashes.txt` character mappings

### What is Excluded
* **ANYTHING RELATED TO PLATFORM/GAME/PHYSICS/.. AND DOESN'T HELP IN ASSETS-ONLY FEATURES**

## 2. Screenshots

![Real Archive & Audio Verification](Screenshots/pic1.png)

![Core & Audio Unit Tests](Screenshots/pic2.png)

![Procedural Animated Textures Preview](Screenshots/pic3.png)

> **NOTE:** This project is an independent "clean-room" reconstruction and does not include any copyrighted assets belonging to Mojang Studios or Microsoft

## 3. Module Structure

```text
MC-b173-Assets-Cpp/
├── include/
│   └── assets.h
├── Screenshots/
├── src/
│   ├── api_archive_img.cpp
│   ├── api_audio.cpp
│   ├── api_text_fx.cpp
│   ├── common.cpp
│   ├── font.cpp
│   ├── fx_items.cpp
│   ├── fx_liquids.cpp
│   ├── inflate.cpp
│   ├── internal.hpp
│   ├── lang.cpp
│   ├── ogg.cpp
│   ├── png.cpp
│   ├── sound_bank.cpp
│   ├── zip.cpp
│   └── ogg/
│       ├── ogg_demux.cpp
│       ├── ogg_internal.hpp
│       ├── vorbis_codebook.cpp
│       ├── vorbis_decode.cpp
│       ├── vorbis_dsp.cpp
│       ├── vorbis_floor_res.cpp
│       └── vorbis_setup.cpp
├── tests/
│   ├── test_audio.cpp
│   ├── test_c_abi.c
│   ├── test_core.cpp
│   ├── test_inspect.cpp
│   └── test_vorbis_fixture.hpp
├── .gitignore
├── CMakeLists.txt
├── LICENSE
└── README.md
```

## 4. Build & Run Tests
```text
Bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```
NOTE: This project is an independent "clean-room" reconstruction and does not include any copyrighted assets belonging to Mojang Studios or Microsoft