# 3. GS to Vulkan and Metal

## Overlap detection

The GS has no texture objects. A draw names an address, a width and a format, and the
same bytes can be read in another format. Overlap must use **pages and bits**.

| Format | Page (pixels) | Bits used per 32-bit word |
|---|---|---|
| CT32, Z32 | 64 x 32 | all |
| CT24, Z24 | 64 x 32 | low 24 |
| CT16, CT16S, Z16, Z16S | 64 x 64 | all |
| T8 | 128 x 64 | all |
| T4 | 128 x 128 | all |
| T8H | 64 x 32 | top 8 |
| T4HL / T4HH | 64 x 32 | 24-27 / 28-31 |

Frame and depth bases count pages. Texture and palette bases count 256-byte blocks, so
a texture can start inside a page and touch one page more. Addresses wrap at 4 MB.

## Hazard resolver

Implemented and tested in [`gs_hazard.h`](../include/ps2bp/gs_hazard.h).

```text
tex  = pages and bits that the draw samples
hits = targets with newer data than guest memory there, oldest first
drop every hit older than a complete source

draw also writes those pages and bits?
    same surface, each pixel samples itself -> FramebufferFetch  (no pass break)
    otherwise                               -> CopyThenSample    (texel bounds only)
no feedback:
    no hits                                 -> FromMemory
    one complete hit                        -> SampleTarget      (convert if needed)
    otherwise                               -> Compose           (memory, then each hit)
```

The tests cover three easy mistakes:

- A page can be partly valid, so touching it does not prove that it is complete.
- `FBMSK` uses 8888 layout. It matches memory bits only for 32/24-bit frames.
- A T8H texture in the unused byte of a CT24 frame is **not** a conflict.

| Action | Vulkan | Metal |
|---|---|---|
| FramebufferFetch | `VK_EXT_rasterization_order_attachment_access`, else input attachment + by-region self-dependency, else copy | Programmable blending, `[[color(0)]]` |
| CopyThenSample | End pass, `vkCmdCopyImage`, resume with `LOAD` | End encoder, blit, new pass with `load` |
| SampleTarget | One layout transition, batched with the pass break | `MTLFence` between encoders (untracked heaps) |

Phone GPUs are tile based: breaking a pass writes and reloads the tile memory. **Count
render passes per frame before optimising anything else.** Reorder draws only when
their page sets do not overlap.

## Frame resources

- Triple-buffer everything the CPU writes: uniforms, vertices and uploads.
- **Vulkan:** one timeline semaphore. Frame `n` signals `n`, and slot `n % 3` is free
  when frame `n - 3` has completed. **Metal:** one `MTLSharedEvent`, used the same way.
- Render targets: `DEVICE_LOCAL` / `MTLStorageModePrivate`, which keeps compression.
  Depth that is never read: lazily allocated / memoryless.
- Bindings: descriptor indexing and buffer device address, or Metal argument buffers.
  Check device limits and keep a classic path.
- Async transfer queue: only if the device exposes one. Many phones do not.
- `VK_EXT_host_query_reset` only makes timestamp queries easier. It adds no speed.

## Readbacks

When a game reads GS memory, a naive emulator waits for the GPU and can lose a whole
frame. [`readback_ring.h`](../include/ps2bp/readback_ring.h) avoids that:

1. **Learn** which regions the game downloads, and after which draw.
2. **Copy early.** When that draw is recorded, record a copy to a staging slot too.
3. **Answer** when the game reads:

| State | Action |
|---|---|
| Ready | `memcpy`, no wait |
| Stale, and the profile allows that age | Use it |
| In flight | Wait for that timeline value only, never for the whole device |
| Missing | Copy only that rectangle, submit, wait, and learn it |

Use host-cached staging memory: reading write-combined memory is very slow. On Apple
GPUs memory is shared, so the cost is the wait, not the copy. Never allow stale data
for a read that decides game logic.

## Palettes (CLUT)

The GS has its own 1 KB palette buffer. It loads only when `TEX0`/`TEX2` is written:

| CLD | Load? |
|---|---|
| 0 | No |
| 1 | Yes |
| 2 / 3 | Yes, and store CBP in CBP0 / CBP1 |
| 4 / 5 | Only if CBP differs from CBP0 / CBP1, then store it |

- Hash the internal buffer, not guest memory. Writing palette memory does not change the
  loaded palette.
- Cache indices and palettes separately and join them in the shader. An animated palette
  then costs a 1 KB upload instead of a texture decode.
- If a target covers the palette pages, copy that part back first.

## Texture invalidation

| Event | Action |
|---|---|
| Upload or local copy | Invalidate textures with overlapping pages and bits. Raise the page serial |
| Draw to a target | The same, and mark the target newest |
| `TEXFLUSH` | Invalidate nothing. It only lets later reads see earlier draws |
| Hash still matches | Keep the host texture and skip the upload |

Do not pack PS2 textures into an atlas: wrap modes, region clamps and mipmaps bleed at
the edges. Use texture arrays grouped by size and format.
