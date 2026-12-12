# Risks and assumptions

## High risks

### Sentinel pose can be consumed as valid

A live but untracked controller can publish a stable sentinel-shaped fused
pose. The PN2 Monado driver marks it valid but not tracked, and pinned Monado
maps those bits independently. Applications can therefore consume the
position.

Mitigation: complete T05 before changing pose flags. Do not hardcode the
current sentinel coordinates without capture evidence.

### Controller protocol evidence is incomplete

The BLE frame shape is only partially documented. The exact IMU/EM payload,
opcode table, and SPI tunnel are unknown.

Mitigation: keep T04b blocked until binary, BLE, or SPI evidence exists. Do
not implement a guessed protocol.

### CVService patch offset disagreement

The comment for the `shouldread_rx` byte names `0x92a69`, but the active
patch argument is `0x92aa9`, a `+0x40` difference.

Mitigation: leave the active offset unchanged until a pristine stock library
resolves the correct byte. Treat this as a hardware validation gate.

## Medium risks

### Write activity is not controller connection

The shared-memory writer can keep publishing after disconnect. Write-flag
activity proves the writer is alive, not that a controller is still connected.

Mitigation: document the distinction and evaluate capture evidence before
adding another heuristic.

### Host fixtures cannot reproduce service timing

The fixtures are deterministic byte images. They cannot reproduce writer
races, restart behavior, or timing-dependent flag flaps.

Mitigation: use them only for decoder and CLI contracts. Use live captures
for timing claims.

### Binding success can hide per-action gaps

The Pico Neo 3 profile can bind while touch inputs and haptics are missing.
Those missing pieces fail action by action.

Mitigation: runtime validation must enumerate action-level results, not just
the current interaction profile.

## Assumptions that must remain explicit

1. Big-endian field decoding matches the stock Java `MappedByteBuffer`
   writer behavior described in existing notes.
2. A 1024 byte file represents two 512 byte controller blocks.
3. Flag value `1` means writing and `2` means done.
4. The fused pose status word is related to the MCU tracking state, but the
   exact meaning of every value is not yet known.
5. Static capstone decoding is valid for the patched Thumb-2 instruction
   bytes at their file offsets.
6. The lack of proprietary libraries in the repository prevents full patch
   application verification in public CI.

## Open questions

- Is `0x92a69` or `0x92aa9` the intended `shouldread_rx` byte?
- Does skipping `emSLPIThreadMain` remove any needed behavior when all stock
  services are present?
- Which status values can appear in the fused pose block?
- Are disconnect transitions visible anywhere in the shared file under any
  stock service state?
- Does the NDI EM data path require hardware missing from the current kernel
  device tree, or is it software-gated?
- Which parts of the Nordic, STM32, and NDI chain participate in final pose
  fusion?

## Evidence discipline

A risk is closed only by a linked artifact: source diff, disassembly output,
host-test output, capture directory, or hardware result record. A statement
without an artifact remains an assumption.
