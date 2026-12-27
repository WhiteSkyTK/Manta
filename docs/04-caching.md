# 4. Shader, pipeline and code caches

Each new combination of GS state needs a new pipeline. Compiling one can take many
milliseconds on a phone, so in the middle of a race it costs several frames.

## File format

Implemented in [`cache_file.h`](../include/ps2bp/cache_file.h). Little-endian.

| Header field (64 B) | Offset | Record field (32 B) | Offset |
|---|---|---|---|
| Magic `PS2PCCH1` | 0 | Magic `RECD` | 0 |
| Format version | 8 | Key length | 4 |
| Kind: shader, pipeline, VU code | 12 | Payload length | 8 |
| Fingerprint | 16 | Reserved | 12 |
| CRC-32 of bytes 0-23 | 24 | Last-used counter | 16 |
| Reserved | 28 | CRC-32 of bytes 0-23, key and payload | 24 |
| | | Reserved | 28 |

The key and payload follow the record header, padded to 8 bytes.

- **Fingerprint:** emulator git hash, codegen version, CPU features, GPU name, driver
  version, game serial and CRC, and the settings that change output. If it differs, the
  file is ignored and rebuilt.
- **Atomic save:** write `file.tmp.<pid>`, sync (`F_FULLFSYNC` on Apple), rename, sync
  the folder.
- **Recovery:** skip a bad record and search for the next. The tests damage every byte
  and cut the file at every length.
- **Eviction:** least recently used first, once the file exceeds its limit.
- **When:** save after a race and when the app goes to the background, never in play.

## Key hashing

Append each field as `(tag, length, value)`. Never hash a struct: its padding bytes are
undefined, so equal states can get different hashes.

```cpp
const u64 id = KeyBuilder{}
    .add(1, shader_version).add(2, blend_state).add(3, target_format)
    .hash();                       // XXH64, checked against reference vectors
```

A hit compares the **whole key**. A hash collision costs time but never returns the
wrong shader.

## Backends

| Cache | Object | Extra rule |
|---|---|---|
| Vulkan | `VkPipelineCache` | Check vendor, device and cache UUID in its header before use |
| Metal | `MTLBinaryArchive` | Apple owns the format. One per fingerprint, delete it if loading fails |
| VU code | Machine code + fixups | Never store a host address. Patch at load, or drop the block |

Keep executable caches in app-private storage. Whoever can edit that file can run code
inside the app.

## No hitches on the first lap

1. **Warm up.** Store every pipeline key seen in a race. Build them during the track load.
2. **Pipeline libraries.** With `VK_EXT_graphics_pipeline_library` and fast linking, link
   the parts at once and build the optimised version in the background.
3. **Uber-shader.** If a pipeline is still missing, draw with one large shader that reads
   GS state from uniforms, and swap later.
4. **Swap safely.** Workers publish with release, and the GS thread loads with acquire.
   Destroy the old object after its last frame completes.

**Never skip a draw because its pipeline is missing.** A later draw may read the result,
so the damage can stay on screen.

Treat VU1 programs the same way: compile them on a worker during the load.
