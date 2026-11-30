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

## 2. Module Structure

```text
MC-b173-Assets-Cpp/
├── include/
│   └── assets.h
├── src/
│   ├── internal.hpp
│   ├── inflate.cpp
│   ├── zip.cpp
│   ├── png.cpp
│   ├── ogg.cpp
│   ├── font.cpp
│   ├── api.cpp
│   └── ogg/
│       ├── ogg_internal.hpp
│       ├── ogg_demux.cpp       
│       ├── vorbis_setup.cpp Huffman
│       ├── vorbis_dsp.cpp    
│       └── vorbis_decode.cpp
├── tests/
│   ├── test_c_abi.c
│   └── test_assets.cpp
├── CMakeLists.txt
├── LICENSE
└── README.md