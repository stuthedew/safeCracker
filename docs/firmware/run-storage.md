# Run storage: checkpoints, run files and resume

This note belongs to the Run storage work package (`firmware/README.md`, "Working in parallel"). It records the checkpoint record, the decisions behind it with their sources, what the state machine must call, and the checks to run on the first board. The design is `../firmware-architecture.md`, "Checkpoints and resume", "No flash access while the motor turns" and "Data logging"; this note adds detail to it.

**None of this code has run on a board.** It is tested on the host against stores that can lose power after any byte.

Status, step by step:

| Step | What | State |
| --- | --- | --- |
| 1 | Checkpoint record, two copies, CRC-32 in the Core | This pull request |
| 2 | Run file in flash and the save sequence (ring, file, checkpoint, ring mark) | Not written |
| 3 | Resume decision with a named reason for every failure | Not written |
| 4 | Save rule at 75% of the ring; update refused while records are unsaved | Not written |
| 5 | Full flash: at Start, delete only runs the laptop has copied until a whole run fits, else refuse Start (Stuart, 28 Nov: "Delete copied runs"). The dashboard copies every uncopied run before it sends Start. If a run outgrows the room, the robot deletes copied runs at the next stop between positions, and holds only when none is left. "Copied" means the laptop has confirmed the whole run with a matching check value | Decided, not written |

## Summary

- After each position, while the motor is stopped, the robot saves a checkpoint: how far the run has got, the run settings, the dial position offset, the dial angle and the last sample saved to flash.
- Two copies are kept and written in turn. Each carries a generation count and ends with a CRC-32. A power cut can damage only the copy being written; the other one still holds the previous checkpoint.
- At start-up the robot reads both copies and takes the newest one that passes its check.
- The procedure's own progress (phase, positions done, contact points, the deferred list) is a block that the dialing thread defines. Storage keeps it unchanged.

## Files

- `firmware/libraries/SafecrackerCore/src/safecracker/checkpoint.h` and `.cpp`: the record (`Checkpoint`), its encoding, the store interface `CheckpointStore` and the two-copy logic (`Checkpoints`).
- `firmware/libraries/SafecrackerCore/src/safecracker/crc32.h` and `.cpp`: the one CRC-32 of the firmware. The sample ring moves to it in a pull request of the Sample log package.
- `firmware/host/tests/run_store_test.cpp`: the tests.
- Later: `run_store.h/.cpp` (run files and the save sequence) and `firmware/safecracker/target_run_store.h/.cpp` (the stores over LittleFS).

## The checkpoint record

All numbers are little-endian. One copy is 1,757 bytes.

| Bytes | Content |
| --- | --- |
| 0 to 15 | Header: `SCCP`, format version (2), zero (2), length of the copy (4), generation count (4) |
| 16 to 52 | Run status (1: in progress, 2: ended), run id, ring id, last ring record saved, a flag and the sequence number of the last sample saved, a flag and the dial position offset, the dial angle at the save (0.001°), the robot's time at the save (µs) |
| 53 to 724 | Run settings: a count, then 32 entries of name (16), value (4) and set flag (1) |
| 725 to 1752 | Procedure block: its version (2), its length (2), 1,024 bytes |
| 1753 to 1756 | CRC-32 of bytes 0 to 1752 |

### Procedure block

The thread "Write remaining dialing phases" defines and fills it. Its estimate for a 100-graduation dial is about 545 bytes: phase state 16, contact region 8, wheel count 4, found numbers for up to 5 wheels 25, Mapping 40 positions × 2 contact points × 4 bytes = 320, Narrowing 11 × 2 × 4 = 88, Wheel identification 40, and the deferred list, one byte per position, 40. The design's phase table gives the 40 and 11 positions. A dial of more than 100 graduations has more positions (one every 2.5 graduations, Blaze 2004, p. 28), and the dialing thread refuses Start for a dial whose positions do not fit.

## Decisions

| Decision | Reason and source |
| --- | --- |
| Two copies written in turn, a generation count, a check value on each | Three sources do the same job this way and agree. ESP-IDF keeps the ESP32's own boot record so: "The OTA data partition is two flash sectors (0x2000 bytes) in size, to prevent problems if there is a power failure while it is being written. Sectors are independently erased and written with matching data, and if they disagree a counter field is used to determine which sector was written more recently" ([ESP-IDF, Over The Air Updates](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/ota.html)). littlefs keeps its metadata in pairs of blocks for the same reason ([DESIGN.md](https://github.com/littlefs-project/littlefs/blob/master/DESIGN.md), "Metadata pairs"), and the sample ring keeps its saved mark that way (`sample-log.md`, Decisions). Marlin's power-loss recovery, the 3D printer firmware's version of this feature, keeps one copy with a sequence byte at each end, `valid_head` and `valid_foot`, and trusts it only when they match ([powerloss.h](https://github.com/MarlinFirmware/Marlin/blob/bugfix-2.1.x/Marlin/src/feature/powerloss.h)): that finds a torn write, but a cut then loses the previous checkpoint as well |
| Two copies even though littlefs commits a file atomically | littlefs: "All POSIX operations, such as remove and rename, are atomic, even in event of power-loss. Additionally, file updates are not actually committed to the filesystem until sync or close is called on the file" ([README](https://github.com/littlefs-project/littlefs/blob/master/README.md)). One file would therefore survive a cut on its own. The second copy also covers a copy that becomes unreadable later, and lets the host tests check the worst case: a copy torn byte by byte, as on raw flash. The cost is 1,757 bytes of flash and one more file read at start-up |
| CRC-32/ISO-HDLC, the ring's CRC | The same CRC as the sample ring and littlefs (`sample-log.md`, Decisions, with Koopman's figures). A copy is 14,024 bits, past the 268 bits up to which this polynomial has Hamming distance 6, so the guarantee is the general one: every burst of up to 32 wrong bits, and all but about one in 4 × 10^9 other errors (Koopman, [CRC notes](https://users.ece.cmu.edu/~koopman/crc/notes.html)). The test `AnyChangedBitIsCaught` flips one bit in every byte |
| Generation counts compared with serial number arithmetic | A wrap at 2^32 then does no harm. The same rule as the ring's saved mark ([RFC 1982](https://www.rfc-editor.org/rfc/rfc1982)) |
| A copy of another format version is reported, not read | `CheckpointFound::OtherVersion` with the version seen. The sample ring refuses another layout in the same way, as SQLite and LevelDB do (`sample-log.md`, Decisions). The run cannot resume from it; the run file in flash still holds the run's data |
| A copy that passes its CRC but holds an impossible value counts as damaged | A run status other than 1 or 2, a flag other than 0 or 1, a setting name without its end, a procedure length above 1,024. It does not happen without a firmware fault, and it is stored data, so it is checked and never asserted (design, "Assertions") |
| Run settings stored by name | A firmware update between the cut and the resume may add or reorder settings. The design allows an update in Stopped, and a run that stopped is resumed from Stopped. A name this firmware does not know, a robot setting, or a value out of range refuses the restore and changes nothing |
| Run status "ended" instead of deleting the copies | Deleting two files is two operations, and a cut between them leaves one. Saving a record that says the run ended is one save, with the same protection as every other |
| Refused while the motor turns, flash mutex held for each store access | The flash rule (design, "No flash access while the motor turns"). Enabled at standstill is allowed: Holding saves a checkpoint with the driver enabled (design, "States") |

## What the state machine must call

These go to the Integration thread, and to the dialing thread for the procedure block.

1. At start-up, after the settings are loaded and before the driver can be enabled: `Checkpoints::load()`. Report `checkpointFoundName(report.found)` and `report.otherDamaged` in the boot record.
2. At each save point (end of a position, Holding, Stopping, Completing): fill a `Checkpoint` (run settings with `captureRunSettings()`, dial position offset, dial angle, ring id and last record from the run store, procedure block from the procedure), then `Checkpoints::save()`. While the driver is enabled, set the Sampler's flash flag around the call (design, item 4 of the flash rule). `Status::Refused` means the motor still turns: a firmware error, since the save points are at standstill.
3. When the run ends (Complete, or End run): save the record with `RunStatus::Ended`.

## Host tests

| Test group | What it shows |
| --- | --- |
| `Crc32.*` | The check value 0xCBF43926 for "123456789"; the table agrees with the bit-by-bit definition and gives the same CRC in pieces |
| `Checkpoint.*` | Every field survives a round trip, at the edges of its range; a changed bit in any byte is caught; a short or long copy is damaged; another version is reported with its number; impossible values are damaged; run settings go back by name; an unknown name, a robot setting or a value out of range changes nothing |
| `Checkpoints.*` | Nothing stored; saves alternate and the newest wins; the newest wins across the wrap of the generation count; one damaged copy falls back to the other, and the next save replaces the damaged one; both damaged or unreadable; another version, then replaced; refused while the motor turns and allowed at standstill with the driver enabled; every store access holds the flash mutex; a failed write keeps the newest copy |
| `CheckpointPower.*` | Four saves with the power cut after every byte, for a copy written in place, a file truncated and rewritten, and a random byte at the cut. After each restart the robot finds the last record whose save returned Ok, unchanged, or none before the first; then it saves again and finds that one after another restart |

Two deliberate faults were each caught by the power-cut tests: writing always to the same copy, and no CRC check.

## On-target checks

Each needs a bare Nano ESP32; none needs the motor. They follow the Target code of step 2.

1. **Save time.** Time 100 saves with `esp_timer_get_time()`. Record the median and the longest: they add to the stop at the end of each position.
2. **Power cut during saves.** Save once a second and cut all power (USB) 20 times. After each restart the newest copy is valid and its generation is at most one below the last one printed before the cut.
3. **Unreadable copy.** Delete one copy's file by hand: the robot reports `otherDamaged` false and loads the other. Overwrite it with zeros: `otherDamaged` true.
4. **Copy before Start.** Time the copy of one whole run (about 1.6 MB in phase 1) to the laptop over Wi-Fi and over USB, and time the delete of one run file. Both hold up Start. Espressif's best lab figure for ESP32-S3 TCP is 20 Mbit/s ([ESP-IDF, Wi-Fi throughput](https://docs.espressif.com/projects/esp-idf/en/v6.0/esp32s3/api-guides/wifi-driver/wifi-performance-and-power-save.html)).
