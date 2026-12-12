# Sample log: FRAM chip driver and the power-safe sample ring

This note belongs to the Sample log work package (`firmware/README.md`, "Working in parallel"). It records the record format, what the package decided and the source of each decision, what the FreeRTOS tasks must do with the ring, the changes it asks of `hal.h`, and the checks to run on the first board. The design is `../firmware-architecture.md`, "Data logging"; this note adds detail to it.

**None of this code has run on a board.** The driver and the ring are tested on the host against a simulated FRAM chip that can lose power after any byte, and the Arduino code compiles with `firmware/tools/build.sh`.

## Summary

- Every record lives in a 32-byte slot that ends with a CRC-32. A sample takes one slot. A protocol line (an event the robot sent, or a command it received) takes 1 to 12 slots.
- Each slot carries a record number that counts up from 1 and never repeats. At start-up the firmware reads every slot and takes the highest number whose CRC matches as the newest record. It clears an incomplete record above the newest complete one, so a torn record is never returned.
- The saved mark (the last record copied to flash) is stored twice, written in turn, so a cut during its write leaves the other copy.
- The ring never overwrites an unsaved record. It refuses with `Status::Full`.
- **One consequence for the design numbers:** 32-byte slots hold the whole `Sample` of `hal.h`, so the 256 KB chip held about 102 s of samples, not the 6.8 minutes that the controller document worked out for 8-byte records. Since 29 Nov the chip also holds the fault window, and the ring 63 s. See "Ring length" below.

## Sources

| Short name | Document |
| --- | --- |
| FRAM datasheet | RAMXEED (formerly Fujitsu), MB85RS2MTA datasheet DS501-00032-6v1-E, 2025.07 ([PDF](https://www.ramxeed.com/assets/images/products/datasheet/FeRAM/s3/MB85RS2MTA-DS6v1-E.pdf), the copy the controller and circuit board documents link) |
| Controller document | [Controller, host link and dashboard](https://claude.ai/artifact/XL92GzR8sSubD2mMXdHnvf), black box section (decided 24 Nov 2026) |
| Circuit board document | [Controller PCB: preliminary design](https://claude.ai/artifact/TYr7gVWuGocac9M3DFAktv), section 2 (FRAM) and the pin table. Parked: on circuit v2 the FRAM board is optional and wired as in [breadboard-wiring.md](../breadboard-wiring.md), "FRAM (optional)" |
| Adafruit FRAM SPI | Adafruit's Arduino library for the same chip family, which the Adafruit 4718 breakout uses ([Adafruit\_FRAM\_SPI.cpp](https://github.com/adafruit/Adafruit_FRAM_SPI/blob/master/Adafruit_FRAM_SPI.cpp)) |
| littlefs design | littlefs, the file system the robot saves to, [DESIGN.md](https://github.com/littlefs-project/littlefs/blob/master/DESIGN.md) and its CRC in [lfs\_util.c](https://github.com/littlefs-project/littlefs/blob/master/lfs_util.c) |
| Koopman CRC zoo | Philip Koopman, Carnegie Mellon University, [32-bit CRC zoo](https://users.ece.cmu.edu/~koopman/crc/crc32.html) and its [notes page](https://users.ece.cmu.edu/~koopman/crc/notes.html) |
| ESP-IDF SPI master | Espressif, [SPI Master Driver, ESP32-S3](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/peripherals/spi_master.html) |
| esp32-hal-spi.c | Espressif Arduino core 3.3.13, the version `sketch.yaml` pins: `cores/esp32/esp32-hal-spi.c` and `libraries/SPI/src/SPI.cpp` |
| FreeRTOS mutexes | [FreeRTOS kernel book, chapter 8](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch08.md), 8.3.3 Priority Inheritance |

## Files

- `firmware/libraries/SafecrackerDevices/src/safecracker/devices/fram.h` and `.cpp`: the chip driver (`FramChip`) behind the SPI transport `FramBus`, and `FramLog`, the ring on the chip.
- `firmware/libraries/SafecrackerDevices/src/safecracker/devices/sample_ring.h` and `.cpp`: the ring (`SampleRing`), independent of where the bytes live, and `MemoryStore` for a ring in RAM.
- `firmware/safecracker/target_fram.h` and `.cpp`: `SpiFramBus`, the transport with the Arduino SPI library. Pins and clock in `board_nano_carrier.h`.
- Tests in `firmware/host/tests/devices/`: `fram_test.cpp`, `sample_ring_test.cpp`, `sample_ring_power_test.cpp`, with the simulated chip in `fram_sim.h`.

## Record format

The store is cut into 32-byte slots. All numbers are little-endian.

| Bytes | Content |
| --- | --- |
| 0 to 31 | Layout header: `SCRG`, format version 2, slot size, slot count, store size, ring id (bytes 16 to 19), CRC |
| 32 to 63 | Saved mark, two copies of 16 bytes: generation count, last saved record number, CRC |
| 64 onward | The ring. Record number n sits in slot (n − 1) mod N, where N is the slot count |

Every ring slot starts with the record number (bytes 0 to 3) and the kind (byte 4), and ends with a CRC-32 of bytes 0 to 27 (bytes 28 to 31).

| Kind | Bytes 5 to 27 |
| --- | --- |
| 1, sample | Sequence number (4), time in µs (6, 48 bits), step count (4), dial angle in 0.001° (4), load cell counts (3, 24-bit two's complement), flags (2) |
| 2, first slot of a line | Source (1: 0 = sent by the robot, link number + 1 = received from the host), length in bytes (2), time in µs (6), the first 14 bytes of text |
| 3, following slot of a line | The next 23 bytes of text |

A line holds one protocol line of at most 256 bytes (`firmware/README.md`, "Host protocol"), so it takes at most 12 slots (14 + 11 × 23 = 267 bytes).

## Decisions

| Decision | Reason and source |
| --- | --- |
| A slot of 32 bytes, holding the whole `Sample` | `SampleLog::read()` returns the sample that was appended, as `RamLog` does. `Sample` in `hal.h` has 26 bytes of fields. Time fits 48 bits (2^48 µs is 8.9 years, my arithmetic), and load cell counts fit 24 bits because "the output 24 bits of data is in 2's complement format" (HX711 datasheet p. 4, quoted in `sensors.md`). With the record number, the kind and the CRC that is exactly 32 bytes. The controller document's 8-byte record ("7 bytes of data plus a sequence and check byte") was written before `Sample` held time, step count and flags, and cannot hold them |
| A record number in every slot, and a full scan at start-up for the highest valid one | The controller document fixes this: "At power-up the firmware scans the ring for the newest valid record, so a cut mid-write costs at most one sample". The number is separate from the sample sequence number because lines share the ring, and because the sequence numbers of samples must stay gapless for the host's resend (design, "Firmware parts") |
| A CRC-32 in every slot | littlefs, the file system the robot already saves to, uses "a 32-bit CRC" for the same job: "Atomicity ... requires two parts: redundancy and error detection" (littlefs design, "Metadata pairs"). The CRC is the same as littlefs's: polynomial 0x04C11DB7 reflected, the table in `lfs_util.c` (CRC-32/ISO-HDLC, check value 0xCBF43926 for "123456789", which Python's `zlib.crc32` also gives). Koopman lists this polynomial (0x82608EDB in his notation, "IEEE 802.3; CRC-32") with Hamming distance 6 up to 268 data bits (Koopman CRC zoo). A slot's CRC covers 224 bits, so any 5 wrong bits are caught |
| What a cut write leaves: each byte either old or new | "When 8 bits of writing data is input, data is written to FeRAM memory cell array" (FRAM datasheet p. 8). The simulated chip cuts power between two bytes. A second test also gives the byte at the cut a random value, for a power-off that breaks the datasheet's sequence (p. 17, on-target check 6) |
| Recovery clears an incomplete record | Records are written in order, so only the record being written at the cut can be incomplete. The ring overwrites its slots with zeros at start-up. Without that, its intact slots would carry valid numbers above the next records written to the same place (my reasoning; the test `CutDuringRecovery` covers a second cut during this clearing) |
| Two copies of the saved mark, written in turn, the newer generation wins | littlefs's metadata pairs: two blocks, so that a write cut short leaves the other one (littlefs design, "Metadata pairs"). The generation count is compared with serial number arithmetic, so its wrap at 2^32 does no harm |
| The stored mark is written before the mark in RAM moves | A power cut between the two then costs a second copy of records already in flash, which is harmless. The other order could let a slot be overwritten whose saved mark never reached the chip (my reasoning). The controller document's write-ahead log pattern: "write to the safe place first, then copy to the main store, then mark it done" (SQLite WAL, quoted there) |
| Without a valid mark, every record held counts as unsaved | Copying a record twice is harmless; losing one is not. The Storage task should skip sequence numbers that flash already holds |
| Stop when full: `Status::Full` instead of overwriting an unsaved record | "The ring never overwrites unsaved samples, the stop-when-full default of data loggers" (controller document, quoting Onset). Saved records are overwritten oldest first, so the ring always holds the newest records: the black box |
| Every write is read back and compared | The Core's `Fault::SampleLog` is "FRAM write failed its check" (`faults.h`). The read-back catches a chip that ignores writes (block protect set, write enable latch lost) and a chip that does not answer. Cost at 8 MHz: 36 more bytes, about 36 µs a sample (my arithmetic) |
| WREN before every WRITE | The write enable latch is reset "after power ON" (FRAM datasheet p. 5). The latch would otherwise stay set: "after WRITE command" the device "can be programmed continually" (p. 5). Sending WREN each time covers a chip that restarted on its own. It costs 1 byte per write |
| Clear block protect at start-up | BP1 and BP0 are non-volatile and make WRITE skip part of the array (p. 11). A chip set by an earlier owner would ignore writes there. WRSR is allowed with WEL set and WP high (p. 11, Writing Protect table); WP is tied to 3.3 V (circuit board document, parked; circuit v2 does the same: [breadboard-wiring.md](../breadboard-wiring.md), "FRAM (optional)") |
| A valid header of another format version or size is refused, not wiped | Its records may not be saved yet. SQLite rejects a file of an unknown format rather than rewriting it, and a LevelDB reader may "skip record types they do not understand" ([LevelDB log format](https://github.com/google/leveldb/blob/main/doc/log_format.md)). `open()` returns `Status::Refused` with `otherLayout`, the robot uses the ring in RAM, and `erase()` wipes on request. The Integration thread is asked to refuse a firmware update while the ring holds unsaved records, so a format change normally meets an empty ring |
| A ring id in the layout header, new at every format and erase | Record numbers start again at 1 after a format, so a record number alone does not tell Run storage whether it has copied a record. SQLite's write-ahead log carries two salts for the same job: salt-1 is a "random integer incremented with each checkpoint" and salt-2 is "a different random number for each checkpoint" ([SQLite file format](https://www.sqlite.org/fileformat2.html), WAL header). The ring id is the old header's id plus one when the old header can be read (any version; version 1 counts as 0), otherwise a new random value from `esp_random()` (`target::ringId`). The checkpoint keeps the ring id with the last record number copied; another id means a new ring. Version 1 chips are refused and need `erase()`; none is in use |
| Batch read for the copy to flash | `readRecords()` reads up to 16 slots per SPI transfer, as the start-up scan does, instead of one transfer per slot. It stops before any record `readRecord()` would not return Ok for, so the caller handles that one record as before |
| The saved mark is written under the write lock | A FRAM write is two SPI transactions, WREN then WRITE. The lock keeps another task's WREN and WRITE from falling between them, on every part the driver takes, without relying on how each part keeps its write enable latch |
| Chip size from the density code; codes 7 to 9 taken | RDID returns manufacturer 04h, continuation code 7Fh, and a density code in the low 5 bits of the first product ID byte, 01000b for 2 Mbit (p. 9). Size = 1 KB × 2^code matches every RAMXEED entry in Adafruit FRAM SPI's device table (MB85RS16 to MB85RS4MTY). Codes 7 to 9 (1 to 4 Mbit) take 24-bit addresses; Adafruit sets 3 address bytes only above 64 KB, so smaller parts are refused and the robot falls back to the ring in RAM |
| A device ID of all ones or all zeros means no chip | With no chip, nothing drives the data line. The design falls back to the ring in RAM "if nothing answers or the code is unknown" (controller document) |
| SPI mode 0, 8 MHz | The chip takes modes 0 and 3 and up to 40 MHz at 2.7 to 3.6 V (p. 1, p. 14). D10 to D13 reach the SPI peripheral through the GPIO matrix, and "when an SPI Host is set to 40 MHz or lower frequencies, routing SPI pins via the GPIO matrix will behave the same compared to routing them via IOMUX" (ESP-IDF SPI master). The same page asks for the input delay to be set "for better timing performance at high frequency (over 8MHz)", and the Arduino SPI library has no such setting, so 8 MHz is the fastest clock that needs none. Adafruit FRAM SPI defaults to 1 MHz. At 8 MHz an append (WREN, WRITE and the read-back, 73 bytes) takes about 73 µs, under 1% of the 12.5 ms between samples (my arithmetic) |
| Bulk reads of 512 bytes in the start-up scan | 16 slots per SPI transaction keeps the pass that finds the newest record near 0.26 s for 256 KB at 8 MHz (my arithmetic), without the chip-select overhead of one transaction per slot. The buffer is a member array, allocated once (Power of Ten, rule 3) |

## Ring length

| Chip | Slots | Samples only, at 80 samples/s |
| --- | --- | --- |
| MB85RS2MTA, 256 KB (on the board) | 5,038 | 63 s |
| MB85RS4MT, 512 KB, if the firmware gave the ring the rest of the chip | 13,230 | 165 s |

My arithmetic: (size − 100,848 bytes of fault window − 64 bytes) ÷ 32 bytes, rounded down, then ÷ 80 samples/s. The firmware gives the ring 161,296 bytes on any chip, so a 512 KB chip changes nothing until that is changed (`kFramRingBytes` in `sample_window.h`). Before the fault window (29 Nov, firmware architecture, "The fault window as built") the ring had the whole chip: 8,190 slots, 102 s. Lines take a little: the design's estimate of about 20 events of about 100 bytes per position is about 100 slots, about 1.3 s of samples.

What this changes against the controller document (which assumed 8-byte records):

- The black box (newest 60 s): samples that are stored are in the ring, the others in the fault window.
- A dial position of about 1 minute (controller document) takes about 4,900 slots, 97% of the ring, so it pauses once to save at 75% (60% of the ring before the fault window).
- The 75% backstop (hold, save, carry on) now comes after about 47 s of unsaved data instead of about 5.1 minutes. The controller document's slowest case, 8 minutes at one position, would pause about 10 times instead of once.
- The 4 Mbit chip would more than double the length, once `kFramRingBytes` follows the chip's size. The parked circuit board document priced it at $14 more per board.

The Integration thread owns the design document's numbers and has this table.

## How the format compares with established logs

Checked 28 Nov 2026, standards first, then analogs that agree with each other.

| Feature | Standard or analogs | This ring |
| --- | --- | --- |
| Check value per record | CRC-32 is standardized (IEEE 802.3, ISO 3309 HDLC). Per-record checks: LevelDB ("crc32c of type and data"), SQLite WAL (a checksum in every frame header, "used to guard against incomplete writes"), littlefs (CRC per commit). PX4 ULog has none | CRC-32 per slot. Agrees |
| Records split across fixed blocks | LevelDB: 32 KB blocks, records split into FIRST, MIDDLE and LAST fragments, each with its own check value | Lines split into a first slot and following slots, each with its own CRC. Agrees |
| Stale data from an earlier lap | SQLite WAL: salt values that change at each checkpoint, so old frames fail; littlefs: revision counts compared "using sequence arithmetic" | Record numbers that never repeat, checked against the slot index. Agrees |
| Recovery | SQLite WAL: frames up to the last valid commit count, later ones are ignored. LevelDB: skip a corrupt block | Newest complete record kept, an incomplete one cleared. Agrees |
| Byte order and time | PX4 ULog: little-endian, `uint64_t` timestamps in µs since start | Little-endian; time in µs since start, 48 bits. Agrees; 48 bits covers 8.9 years |
| Record size | PX4 ULog and ArduPilot write whole records with full timestamps. CCSDS 121.0-B-3 and Cleanflight Blackbox store changes, with a whole record at intervals, when room is short (researched by the Integration thread, firmware architecture, "Ring length") | Whole 32-byte records. Agrees with the first group; the 512 KB chip, then change-based records, if the ring proves short on the bench |
| Self-describing format | PX4 ULog ("the format is self-describing"), ArduPilot FMT messages | Not self-describing: one version number. Acceptable for a buffer that only this firmware reads; the run files in flash, which the laptop reads, should be self-describing (sent to the Integration thread) |
| Unknown format version | SQLite and LevelDB keep or skip what they do not understand | Refused, not wiped (fixed 28 Nov, see Decisions) |

Manufacturer guidance beyond the datasheet: Infineon (Cypress) AN302, "F-RAM SPI Read and Write Internal Operation and Data Protection", Rev. *E, 2017 ([PDF](https://www.infineon.com/assets/row/public/documents/10/42/infineon-f-ram-tm-spi-read-and-write-internal-operation-and-data-protection-applicationnotes-en.pdf)). It is written for Cypress parts and marked obsolete; the chip here is RAMXEED's. Checked against the design 28 Nov:

| AN302 says | Design | Result |
| --- | --- | --- |
| "Writes to the memory occur after each data byte is clocked-in"; with chip select raised "before the eighth clock of the data byte, the write operation is aborted" (pp. 2, 4) | The simulated chip cuts between bytes, each byte old or new | Agrees; same as the RAMXEED datasheet (p. 8) |
| The write enable latch "is internally reset after the write cycle terminates" (p. 3) | WREN before every WRITE | Agrees. Cypress parts clear the latch after a write and RAMXEED parts keep it (p. 5); sending WREN each time works on both |
| Hold chip select high "as VDD powers up and powers down", with a pull-up of "5 kΩ to 10 kΩ" (p. 1) | 10 kΩ pull-up on chip select | Agrees; on-target check 6 measures it |
| "Not all microcontrollers will be HI-Z at voltages below their normal operating range"; then a reset chip and a tri-stateable buffer (a 1G126) keep chip select high (p. 2) | Not fitted | The remedy if on-target check 6 fails |

No conflict between AN302 and the RAMXEED datasheet.

## What the tasks must do

- **Initialization, before the tasks start:** `SpiFramBus::begin()`, then `FramChip::begin()`. If it returns Ok, `FramLog::open(report)`. Otherwise use the ring in RAM: a `SampleRing` over a `MemoryStore` in PSRAM, named "ram", or `RamLog`. Put the `RecoveryReport` flags in the boot record: `formatted`, `markLost`, `tornRecord`, `markAhead`, `clearedSlots`, `records`, `unsaved`. As built: they are the stored event `ring`, the line after `boot` (`SampleLog::recovery()`, `Reporter::ring`); `unsaved` stays in `boot`.
- **Sequence numbers:** the Sampler must start counting at `nextSeq()`, not at 0. The ring refuses a sample whose sequence number is below `nextSeq()` (`Status::Invalid`), because sequence numbers link the ring, the flash files and the host's resend (design, "Firmware parts"). Today `Sampler` starts at 0, so after a restart with a ring that holds samples, every append would be refused and the Core would raise the SampleLog fault once the driver is enabled.
- **Write lock:** `append()` and `appendLine()` take the lock given to the constructor. Two tasks write: the Load cell task (samples) and the task that sends events. Use a FreeRTOS mutex, not a spinlock: an append holds it for about 73 µs of SPI transfer, and a line up to 12 times that. A mutex has priority inheritance, so the Load cell task (priority 20) waits at most one line write for a lower-priority task (FreeRTOS mutexes, 8.3.3).
- **Load cell task:** appends each sample (already done by `Sampler::service()`).
- **Lines:** append each `evt` line the robot sends with source 0, and each line received from the host with its link number + 1. Leave out `d` lines: the samples are already in the ring. I suggest leaving out `ping` and `pong` too. The dashboard sends a line at least every 125 ms (`firmware/README.md`), so 8 pings and 8 pongs a second at 2 slots each would add 32 slots a second to the 80 of the samples, 40% more (my arithmetic); the design's health record already counts link drops. Repeated `jog` commands (every 125 ms while a jog is held) are the same case. The Wi-Fi passphrase never reaches the ring because Improv packets are not lines (design, "What is saved besides samples").
- **Storage task, at standstill:** from `savedThrough() + 1` up to `headNumber() − 1`, `readRecord(n, rec)`, copy it, and step on by `rec.slots`. `Status::Invalid` with `rec.slots` = 1 is the middle of a line whose start was overwritten: step on by one. Then `markSavedThrough(last slot copied)`.
- **Procedure task:** the 75% backstop compares `unsavedCount()` with `capacity()`. Both count slots.
- **Stored mark failures:** `markSaved()` has no return value; `lastMarkStatus()` holds the result of the last mark write.

## Proposed changes to `hal.h`

Sent to the Integration thread, which owns `hal.h`. `SampleLog` gains the record-level calls that the Storage task and the event log need:

```cpp
// Moved from sample_ring.h: RecordKind, Line, Record, kMaxLineBytes,
// kLineSent.
class SampleLog {
 public:
  ...                                          // as today
  virtual Status appendLine(uint8_t source, int64_t tUs, const char* text,
                            size_t len) = 0;
  virtual uint32_t nextSeq() const = 0;
  virtual uint32_t oldestNumber() const = 0;
  virtual uint32_t headNumber() const = 0;
  virtual uint32_t savedThrough() const = 0;
  virtual Status readRecord(uint32_t number, Record& out) const = 0;
  virtual Status markSavedThrough(uint32_t lastSlot) = 0;
  // Changed: returns the result of the stored mark's write.
  virtual Status markSaved(uint32_t lastSavedSeq) = 0;
};
```

With these in `hal.h`, `SampleRing` over a `MemoryStore` can replace `RamLog`, so the robot has one ring with or without the FRAM chip. It differs from `RamLog` in three ways: it stops when full instead of overwriting, it counts slots, and it refuses sequence numbers that go back.

## Host tests

| Test group | What it shows |
| --- | --- |
| `Fram.*` | Device ID and size of the 1, 2 and 4 Mbit parts; unknown parts and a missing chip refused; WREN before every write, also after the chip alone restarts; transfers past the end refused; block protect cleared |
| `SampleRing.*` | CRC check value; format once; every field of a sample kept, at the edges of its range; out-of-range values and backward sequence numbers refused; stop when full; lines of 1 to 256 bytes; a clean restart keeps records, mark and sequence; a spoilt header formats; a lost mark counts everything as unsaved; one spoilt mark copy falls back to the other; a write the chip ignores is reported; the ring id changes at every format and erase and survives a restart; `readRecords()` returns what `readRecord()` returns, across the wrap and for every batch size, and stops before a spoilt slot |
| `SampleRingPower.CutAfterEveryByte` | A workload of 150 operations (samples, short and long lines, mark moves; about three laps of a 40-slot ring), cut after every byte written, one run per byte. After each restart: every record whose append returned Ok and that was not yet overwritten is there and unchanged, no other record is there, the mark is the last one stored, and the ring takes new records and keeps them over another restart |
| `SampleRingPower.CutWithARandomByteAtTheCut` | The same, with the byte at the cut set to a random value. The cut record is accepted only when every byte is right, which happens by chance when the random byte equals the right one |
| `SampleRingPower.CutOnTheFramChip` | The same checks through the driver on the simulated 1 Mbit chip, cut after every byte that reaches the memory array |
| `SampleRingPower.CutDuringRecovery` | A cut while recovery clears an incomplete line, then a second recovery |
| `SampleRingPower.CutDuringFormat` | A cut while a blank store is formatted: the next start formats again |

Three deliberate faults were each caught by the power-cut tests: no clearing of the incomplete record, no CRC check, and one mark copy instead of two.

## On-target checks

Each needs a Nano ESP32 with an SPI FRAM board, such as the Adafruit 4718 breakout, on D10 to D13 ([breadboard-wiring.md](../breadboard-wiring.md), "FRAM (optional)").

1. **Device ID.** `FramChip::begin()` returns Ok, `id()` is 04 7F 48 03, `sizeBytes()` is 262,144.
2. **Start-up time.** Time the first `open()` and the next one. The first formats the chip, writing and reading back 256 KB (about 0.5 s at 8 MHz), then scans it. A later one reads the chip about twice: once in 512-byte blocks to find the newest record, once slot by slot to find the oldest. Expect under 1 s and under 2 s for the first (my arithmetic, without the time between transactions). Record both: they add to the boot time.
3. **Append time.** Time 1,000 appends with `esp_timer_get_time()`. Expect about 80 to 100 µs each.
4. **Clock line.** D13 is also the Nano's built-in LED (`LED_BUILTIN = D13`, `variants/arduino_nano_nora/pins_arduino.h`), so the LED loads the SPI clock. Look at SCK at the chip with a scope at 8 MHz: clean edges, and no read-back failures over a 10-minute run of appends.
5. **Power cut during appends.** Append samples at 80 per second (motor off) and cut all power (12 V and USB) 20 times. After each restart: `open()` returns Ok, `nextSeq()` is one above the last sequence number the host saw or one more, and no sequence number below it is missing from the ring.
6. **Power-off sequence.** On a scope during a power cut: chip select stays above 0.7 × VDD while VDD falls, and VDD falls no faster than 0.1 ms/V (FRAM datasheet p. 17, tpd and tf). The 10 kΩ pull-up on chip select holds it high once the ESP32 stops driving it. If either fails, memory data "can not be guaranteed" (p. 17); the CRC still catches a damaged record, but record it here. If chip select sags while VDD falls, AN302's fix is a reset chip driving the enable of a tri-stateable buffer (a 1G126) on the chip select line, so the pull-up holds it high (AN302 p. 2).
7. **Reset during appends.** Press the Nano's reset button 20 times during appends. Expect the same as check 5.
8. **No chip.** With the FRAM removed (bare Nano), `begin()` returns IoError and the robot uses the ring in RAM; `hello` shows `"log":"ram"`.
