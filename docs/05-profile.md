# 5. Game profile: Jak X

CI checks [`profiles/jak-x.json`](../profiles/jak-x.json) against
[`profiles/schema.json`](../profiles/schema.json).

- **`safe`**: on by default. Copied from the PCSX2/ARMSX2 game database (GPL-3.0).
- **`regions`**: extra database settings for one region.
- **`experiments`**: off by default, each with a reason and a rollback condition.

| Disc | Serial | CRC |
|---|---|---|
| USA v1.00 | SCUS-97429 | `3091E6FB` |
| USA v2.00 (Greatest Hits) | SCUS-97429 on the disc, SCUS-97574 in some lists | **unknown**: read it from the emulator log |
| Europe | SCES-53286 | `DF659E77` |

With an unknown CRC, apply the safe settings by serial, but never a memory patch: its
addresses differ between disc versions.

**Try the experiments in this order,** one at a time, on the same deathmatch:

1. `dynamic_pacing`: when the phone is behind, the GS reports "finished" later, so the
   game draws fewer frames instead of running in slow motion. ARMSX2 has this and turns
   it on for Jak 3, but **not** for Jak X.
2. `ee_rate_down`: lighter for the phone, but the game itself may drop frames.
3. `ee_rate_up`: only with power to spare. It removes dips that a real PS2 has too.
4. `async_readback`: only if the readback counter shows waits.

**Rollback:** turn off the newest experiment and restart from a memory card save.
