---
name: vw-tp20-kwp2000
description: Complete reference for VW TP2.0 (VAG Transport Protocol 2.0 over CAN) and VW KWP2000 (ISO 14230-3 + VAG extensions) diagnostic commands, responses, framing, timing, DTCs, measuring blocks, ECU identification, gateway installation list, adaptation, basic settings, output tests, coding/WSC, security access, and flashing. Use when implementing, debugging, or analyzing VAG diagnostics over CAN.
---

# VW TP2.0 & VW KWP2000 Protocol Reference

Technical reference for **VW Transport Protocol 2.0 (TP2.0)** over classic CAN (500 kbps powertrain / diagnostic CAN, 11-bit IDs) and **VW KWP2000 (ISO 14230-3 + VAG extensions)** carried over TP2.0.

Synthesized from:
- Local repos: `kw1281test`, `PQ35-Flasher`, `VAG-Looker`
- Public references: `jazdw/vag-blocks` (`jazdw.net/tp20`), `I-CAN-hack/pq-flasher` (`icanhack.nl`), `NoelscherConsulting/CANBadger-v2-Firmware`, `EliasTuning/KWP2000-CAN`

> **Note:** VW TP2.0 and many VAG KWP2000 extensions are reverse-engineered from production ECUs and tools rather than an official VW specification. ECU-specific quirks and variations are called out explicitly below.

---

## 1. VW TP2.0 Transport Layer (Classic CAN, 11-bit IDs)

### 1.1 Dynamic Channel Setup (`0x200` / `0x200 + dest`)

Before sending KWP2000 frames, the tester negotiates a dynamic pair of 11-bit CAN IDs with the target ECU.

- **Request:** CAN ID `0x200` (7 bytes)
  `[dest, 0xC0, rxLo, rxVP, txLo, txVP, appType]`
  - `dest`: Target ECU **TP2.0 logical address** (`0x00..0x7F`; note this can differ from the VCDS workshop address — see §2.4).
  - `0xC0`: Channel Setup Request opcode.
  - `rxLo, rxVP`: 16-bit little-endian CAN ID the **ECU should transmit on** (tester RX). Typically `0x00, 0x10` (invalid bit set → ECU chooses its own TX ID).
  - `txLo, txVP`: 16-bit little-endian CAN ID the **tester will receive on** (tester RX, commonly `0x0300` → `0x00, 0x03`).
  - Validity bit (`VP` byte high nibble): `0x0_` = valid CAN ID, `0x1_` = invalid / let peer assign.
  - `appType`: `0x01` = Diagnostics (KWP2000).
  - **Standard request example** (module `0x09`, tester RX `0x300`):
    `0x200 -> 09 C0 00 10 00 03 01`

- **Response:** CAN ID `0x200 + dest` (7 bytes)
  `[testerAddr, status, rxLo, rxVP, txLo, txVP, appType]`
  - `status`:
    - `0xD0`: Positive channel setup response
    - `0xD6`: Application type not supported
    - `0xD7`: Application type temporarily not supported
    - `0xD8`: No free resources / channel busy
  - `rxLo, rxVP` (LE 16-bit): CAN ID the **tester receives on** (ECU TX, e.g. `0x0300`).
  - `txLo, txVP` (LE 16-bit): CAN ID the **tester transmits on** (ECU RX, e.g. `0x07A8`, `0x0740`, `0x0764`). **Never hardcode `0x740`** — always parse `tx_addr` and `rx_addr` from the `0xD0` response (`struct.unpack("<xBHHB", response)`).
  - Verify `0 < rx_addr <= 0x7FF`, `0 < tx_addr <= 0x7FF`, and `rx_addr != tx_addr`.
  - **Note on bootloader channel change:** When an ECU resets into its programming bootloader, its assigned `tx_addr` often changes (e.g., Haldex Gen4 application uses `0x764`, bootloader assigns a different ID).

- **Short 3-byte variant** (seen on some clusters / `kw1281test`):
  - TX on `0x200 + testerLogicalAddress`: `[dest, 0xC0, lowByte(txId)]`
  - RX on `0x200 + dest`: `[testerLogicalAddress, 0xD0, lowByte(rxId)]`

### 1.2 Channel Control & Timing Parameters

Sent on the negotiated `tx_addr` / received on `rx_addr`:

| Opcode | Name | Length | Payload | Notes |
|---|---|---|---|---|
| `0xA0` | Channel Parameters Request | 6 | `A0 BS T1 T2 T3 T4` | Sent by tester immediately after `0xD0`. Standard: `A0 0F 8A FF 32 FF` |
| `0xA1` | Channel Parameters Response | 6 | `A1 BS T1 T2 T3 T4` | ECU reply to `0xA0` and `0xA3`. Reset `tx_seq = rx_seq = 0` on receipt. |
| `0xA3` | Channel Test (Keepalive) | 1 | `A3` | Peer replies with `A1 ...` (some ECUs reply `0x93`). If ECU sends `A3`, tester must reply `A1 0F 8A FF 32 FF`. |
| `0xA4` | Break | 1 | `A4` | Abort / reset current transfer. |
| `0xA8` | Disconnect | 1 | `A8` | Close channel. **Reciprocal:** upon receiving `0xA8`, reply with `0xA8` and mark channel closed. |

**Timing Byte Encoding (`T1`, `T2`, `T3`, `T4`):**
- Bits `7:6` (scale): `00` = `0.1 ms`, `01` = `1 ms`, `10` = `10 ms`, `11` = `100 ms`
- Bits `5:0` (value): `0..63`
- Formula: `ms = [0.1, 1.0, 10.0, 100.0][byte >> 6] * (byte & 0x3F)`
- Common values:
  - `0x8A` → `10 ms * 10 = 100 ms` (`T1`, ACK timeout)
  - `0x4A` → `1 ms * 10 = 10 ms`
  - `0x32` → `0.1 ms * 50 = 5 ms` (`T3`, inter-frame spacing; clamp to `>= 1.0 ms` in host code)
  - `0xFF` → unused / N/A (`T2`, `T4`)
- `BS` (Block Size): Number of data frames before requiring an ACK (`0x0F` = 15 frames max for an unambiguous 4-bit sequence window).

### 1.3 Data Transfer, Segmentation & Flow Control

Every data or ACK frame starts with a 1-byte PCI header: `(opcode << 4) | seq`, where `seq` is a 4-bit modulo-16 sequence counter (`0..15`), maintained **independently** for TX and RX and **persisting across messages** (reset to `0` only on channel parameter setup `0xA0`/`0xA1`).

| High Nibble | Meaning | Payload Bytes | Notes |
|---|---|---|---|
| `0x0_` | Data, **more packets follow**, **ACK required** | 1..7 | Used at block-size (`BS`) boundary when not final |
| `0x1_` | Data, **last packet**, **ACK required** | 1..7 | Standard final frame of a KWP2000 message |
| `0x2_` | Data, **more packets follow**, no ACK yet | 1..7 | Intermediate frames inside a block |
| `0x3_` | Data, **last packet**, no ACK required | 1..7 | Unacknowledged final frame |
| `0xB_` | **ACK (Ready)** | 0 (1-byte frame) | `0xB0 | ((lastRxSeq + 1) & 0x0F)` — carries **next expected** sequence number |
| `0x9_` | **ACK (Not Ready)** | 0 (1-byte frame) | Carries next expected sequence number; wait `T_WAIT` (**100 ms**, SAE J2819) before next frame. If `seq` points inside the outstanding block, replay from that `seq` (bounded, e.g. max 5 retries). |

**KWP2000 Payload Framing inside TP2.0:**
1. Prepend a **2-byte big-endian length** of the KWP2000 PDU (`uint16_be(len(kwp_pdu)) + kwp_pdu`).
2. Split into chunks of up to **7 bytes** per CAN frame (so the first frame holds the 2-byte length + up to 5 KWP bytes; subsequent frames hold up to 7 KWP bytes).
3. **Bit-15 length flag (RX):** Some ECUs (airbags, steering wheel modules, engine pending replies) set **bit 15** (`0x8000`) in the 2-byte length header. Always mask with `& 0x7FFF` when decoding `expected_length`, but preserve the flag for application-layer interpretation: the BCM `1A 9B` sequence below uses it to indicate that more identification records follow. Do not treat it as universally ignorable or apply this continuation meaning to unrelated services.
4. **Duplicate final/block frame handling (RX):** If a received `0x0_`/`0x1_` frame has `seq == (rx_seq - 1) & 0x0F` and matches the last ACKed frame, re-send its ACK (`0xB_`) without re-delivering the message.
5. **Legacy ACK quirk:** Some bootloaders (e.g. PQ EPS during flash erase) treat `0x9n` simply as "extend ACK wait" and close the channel if frames are replayed; avoid unsolicited replays on silence.

### 1.4 TP2.0 Broadcast (Reference Only)

Reverse-engineered 7-byte broadcast frames on CAN ID `0x200` (sent 5 times):
- Request opcode `0x23`, Response opcode `0x24`
- Response flag: `0x00` expects response, `0x55` / `0xAA` suppresses response.

---

## 2. VW KWP2000 Application Layer (ISO 14230-3 + VAG Extensions)

### 2.1 Framing & Positive / Negative Responses

Inside TP2.0, KWP2000 PDUs have **no K-line format/address/checksum bytes** — the payload starts directly with the **Service ID (SID)**:
- **Request:** `[SID, subfunction/params...]`
- **Positive Response:** `[SID + 0x40, ...]`
- **Negative Response:** `[0x7F, requestSID, NRC]` (always 3 bytes)

#### ResponsePending (`0x78`) & Busy (`0x21`) Handling
- **`7F <SID> 78` (`RequestCorrectlyReceived - ResponsePending`):** The ECU accepted the request and needs more time (common during flash erase, checksum, DTC clear, or slow reads). **Do not resend the request**; keep calling `tp2.recv()` (responding to any `0xA3` keepalives) up to a bounded deadline (e.g., 30 s / 30 pending responses).
- **`7F <SID> 21` (`Busy - RepeatRequest`):** Transiently busy; optionally sleep ~200 ms and retry (bounded, e.g., 3 retries) for idempotent read/status services (`0x1A`, `0x33`).

### 2.2 Complete KWP2000 Service ID (SID) Table

| Req SID | Pos SID | Service Name | Notes / VAG Usage |
|---|---|---|---|
| `0x10` | `0x50` | `StartDiagnosticSession` | `[0x10, sessionType]` (optional baud byte on K-line) |
| `0x11` | `0x51` | `ECUReset` | `[0x11, 0x01]` PowerOn / Hard Reset |
| `0x12` | `0x52` | `ReadFreezeFrameData` | VAG: `12 00 04 <DTC_H> <DTC_L>` |
| `0x13` | `0x53` | `ReadDiagnosticTroubleCodes` | Legacy DTC read (2-byte codes, no status) |
| `0x14` | `0x54` | `ClearDiagnosticInformation` | VAG: `14 FF 00` (all groups) |
| `0x17` | `0x57` | `ReadStatusOfDTCs` | Status of DTCs |
| `0x18` | `0x58` | `ReadDTCsByStatus` | VAG standard: `18 02 FF 00` or `18 00 FF 00` |
| `0x1A` | `0x5A` | `ReadECUIdentification` | VAG: `9B` ident, `9C` flash status, `9F` gateway list, `91` short, `90` VIN |
| `0x20` | `0x60` | `StopDiagnosticSession` | Return to default session / commit flash |
| `0x21` | `0x61` | `ReadDataByLocalIdentifier` | Measuring blocks (`21 <group>`), local records |
| `0x22` | `0x62` | `ReadDataByCommonIdentifier` | 2-byte DID (e.g. PQ-BCM `22 F1 87`, `22 F1 89`) |
| `0x23` | `0x63` | `ReadMemoryByAddress` | `23 <addr24_be> <len8>` (1..255 bytes) |
| `0x26` | `0x66` | `SetDataRates` | ISO 14230-3 data rate control |
| `0x27` | `0x67` | `SecurityAccess` | Odd = RequestSeed (`01`, `03`), Even = SendKey (`02`, `04`) |
| `0x2C` | `0x6C` | `DynamicallyDefineLocalIdentifier` | Dynamic measuring block definition |
| `0x2E` | `0x6E` | `WriteDataByCommonIdentifier` | 2-byte DID write (e.g. PQ-BCM `2E 06 10 ...`) |
| `0x2F` | `0x6F` | `InputOutputControlByCommonID` | Actuator control by 2-byte DID |
| `0x30` | `0x70` | `InputOutputControlByLocalID` | Actuator control by 1-byte LID |
| `0x31` | `0x71` | `StartRoutineByLocalIdentifier` | VAG Adaptation/BasicSetting/OutputTest (`B8..BB`), Flash Erase/CRC (`C4`/`C5`) |
| `0x32` | `0x72` | `StopRoutineByLocalIdentifier` | Exit `B8` routine (`32 B8 ...`) |
| `0x33` | `0x73` | `RequestRoutineResultsByLocalID` | Poll async routine result (e.g. `33 C4`, `33 C5`) |
| `0x34` | `0x74` | `RequestDownload` | `34 <addr24_be> <fmt8> <size24_be>` → `74 <maxBlockLen (1 or 2 bytes)>` |
| `0x35` | `0x75` | `RequestUpload` | `35 <addr24_be> <fmt8> <size24_be>` → `75 <maxBlockLen (1 or 2 bytes)>` |
| `0x36` | `0x76` | `TransferData` | Download: `36 <data...>` → `76`; Upload: `36` → `76 <data...>` |
| `0x37` | `0x77` | `RequestTransferExit` | `37` → `77` |
| `0x38`–`0x3A` | `0x78`–`0x7A` | `Start/Stop/ResultsRoutineByAddress` | Routine control by 24-bit address |
| `0x3B` | `0x7B` | `WriteDataByLocalIdentifier` | Variant coding (`3B 9A ...`), local parameter writes |
| `0x3D` | `0x7D` | `WriteMemoryByAddress` | `3D <addr24_be> <len8> <data...>` |
| `0x3E` | `0x7E` | `TesterPresent` | `3E` (no subfunction) or `3E 00` / `3E 01`; send if idle > 2 s |
| `0x80` | `0xC0` | `EscapeCode` | Manufacturer-specific escape |
| `0x81` | `0xC1` | `StartCommunication` | K-line fast init (not used on TP2.0) |
| `0x82` | `0xC2` | `StopCommunication` | Close KWP session / flash commit on some loaders |
| `0x83` | `0xC3` | `AccessTimingParameters` | Timing parameter read/set |

### 2.3 Negative Response Codes (NRC — `7F <SID> <NRC>`)

| NRC | Name | Meaning |
|---|---|---|
| `0x10` | `GeneralReject` | Generic rejection |
| `0x11` | `ServiceNotSupported` | SID not implemented (or moving-vehicle lockout on some ECUs) |
| `0x12` | `SubFunctionNotSupported / InvalidFormat` | Unsupported subfunction or invalid parameter format |
| `0x13` | `IncorrectMessageLengthOrInvalidFormat` | Wrong PDU length |
| `0x21` | `BusyRepeatRequest` | Temporarily busy; retry after short delay |
| `0x22` | `ConditionsNotCorrectOrRequestSequenceError` | Preconditions not met (engine running, voltage, wrong order) |
| `0x23` | `RoutineNotComplete` | Async routine still running |
| `0x31` | `RequestOutOfRange` | Parameter/group/address out of valid range |
| `0x33` | `SecurityAccessDenied` | Requires `0x27` unlock first |
| `0x35` | `InvalidKey` | Wrong security key sent |
| `0x36` | `ExceedNumberOfAttempts` | Too many wrong security keys; lockout active |
| `0x37` | `RequiredTimeDelayNotExpired` | Lockout timer still running (often ~10 min with ignition on) |
| `0x40` | `DownloadNotAccepted` | `0x34` rejected |
| `0x41` | `ImproperDownloadType` | Unsupported compression/encryption byte |
| `0x42` | `CantDownloadToSpecifiedAddress` | Invalid download address |
| `0x43` | `CantDownloadNumberOfBytesRequested` | Invalid download size |
| `0x50`–`0x53` | `UploadNotAccepted` / `ImproperType` / `Address` / `Size` | `0x35` upload equivalents of `0x40`–`0x43` |
| `0x71` | `TransferSuspended` | Transfer suspended |
| `0x72` | `TransferAborted` | Transfer aborted |
| `0x74` | `IllegalAddressInBlockTransfer` | Bad address during transfer |
| `0x75` | `IllegalByteCountInBlockTransfer` | Bad byte count during transfer |
| `0x76` | `IllegalBlockTransferType` | Bad transfer type |
| `0x77` | `BlockTransferDataChecksumError` | Transfer checksum mismatch |
| `0x78` | `ReqCorrectlyRcvdRspPending` | **Not an error** — keep waiting for final response |
| `0x79` | `IncorrectByteCountDuringBlockTransfer` | Byte count mismatch |
| `0x80` | `ServiceNotSupportedInActiveDiagnosticSession` | Switch session (`0x10`) first |

---

## 3. Detailed Command & Response Layouts

### 3.1 Diagnostic Sessions (`0x10`) & Keepalive (`0x3E`)

- **Standard VW Session Types:**
  - `0x81`: Standard / OBD-II default session
  - `0x84`: Special / memory-read session (e.g. Haldex Gen4 readout, EDC15/Cluster dump)
  - `0x85`: Programming session (bootloader / flashing)
  - `0x86`: Development / engineering / extended session (e.g. PQ-BCM memory read)
  - `0x89`: **VAG Standard Diagnostic Session** (default for measuring blocks, DTCs, adaptation, coding)
- **Request:** `10 89` → **Response:** `50 89` (some bootloaders return `50 85 01`).
- **Fallback:** Some ECUs reject `10 89` if already in default session — tolerate NRC and continue, or try `0x89 → 0x81 → 0x85`.
- **Keepalive strategy:**
  - Send KWP `3E` (→ `7E`) whenever no KWP request has been sent for `> 2.0 s`.
  - Send TP2.0 `A3` (→ `A1 ...` or `93`) every `~1.0 s` while idle.

### 3.2 ECU Identification (`0x1A`) & Gateway Installation List (`0x1A 0x9F`)

`0x1A` works even in the default session before `0x10 0x89`.

- **Common Option Bytes:**
  - `0x9B`: **VAG Long ECU Identification** (primary ident record)
  - `0x9C`: **VAG Flash Status & Programming History**
  - `0x9F`: **CAN Gateway Installation List** (only on Gateway TP2.0 ID `0x1F`)
  - `0x91`: Short ECU Identification
  - `0x90`: VIN (ISO 14230-3; ECU-dependent)

#### `1A 9B` Response Layout (`5A 9B <payload>`)
Offsets below are relative to the start of the response body **starting at `0x9B`** (i.e. `response[1:]`, after stripping `0x5A`):

| Offset | Length | Field | Format |
|---|---|---|---|
| `0` | 1 | Option echo | `0x9B` |
| `1..12` | 12 | VAG Part Number | ASCII, space-padded (e.g. `"03G906016CB "`) |
| `13..16` | 4 | Software Version | ASCII (e.g. `"6243"`, `"0314"`) |
| `17` | 1 | Coding length marker | Typically `0x03` |
| `18..20` | 3 | Software Coding | 24-bit big-endian integer (displayed 7-digit decimal on EDC16) |
| `21..26` | 6 | Workshop Code (WSC) | 48-bit packed big-endian (WSC / Importer / Equipment — see §3.6) |
| `27..end` | var | System Description | ASCII (e.g. `"R4 2,0L EDC G000SG"`) |

**Flagged revision digits:** Older 8P clusters and the BCM/submodules in the capture below set the high bit on the first revision digit (`B0..B9`). Normalize just that digit with `& 0x7F` before validating the four ASCII digits. For example, `B2 32 30 32` is revision `2202`, and `B0 35 30 31` is `0501`. Preserve the original bytes in raw output.

#### BCM parent and submodule identification (`1A 9B`, TP2 address `20`)

Evidence: [BCM.asc](../../../App/fixtures/BCM.asc), especially timestamps `7.399564..8.943959`, contains one request followed by **three separate identification PDUs on the same TP2 channel**. The negotiated tester TX is `339`, ECU TX is `300`. Each PDU completes its own TP2 segmentation/ACK exchange; that completion is not necessarily the end of the KWP request.

Reassembled messages, including the two-byte TP2 length header:

```text
80 30 5A 9B <parent identification: 46 bytes>
80 01 5A
80 30 5A 9B <wiper identification: 46 bytes>
80 01 5A
00 30 5A 9B <rain/light sensor identification: 46 bytes>
```

- In this sequence, length bit 15 means **another identification record follows**; the final sensor record clears it. The masked KWP length is `0x0030` (48 bytes, including `5A 9B`).
- `80 01 5A` is a separator, **not a complete ECU ID and not an error**. ACK it, keep waiting, and refresh the inter-record timeout. Continue handling TP2 `A3` keepalives and modulo-16 sequence wrap between records.
- Consume the whole sequence before sending another diagnostic request. Keep a bounded overall deadline; a missing final record must not become a success-shaped partial list.
- Keep the first record as the parent identity/LBL lookup key. Display subsequent records separately rather than overwriting the parent. Their record numbers are not independently addressable TP2 ECU IDs.

Observed fields (offsets use the same `0x9B`-relative convention as the table above):

| Record | Marker at offset `17` | Part number | Revision | Coding bytes at `18..20` | Component at `27..end` |
|---|---|---|---|---|---|
| Parent | `10` | `3C0937049AJ` | `2202` | `00 00 00` (do not infer short coding for marker `10`) | `Bordnetz-SG     H54` |
| Submodule 1 | `21` | `2K1955119C` | `0501` | `00 97 95` = `0038805` decimal | `Wischer 060308 021` |
| Submodule 2 | `22` | `1K0955559AF` | `0204` | `02 30 80` = `0143488` decimal | `RLS     190308 046` |

For these two submodule records, the marker low nibble agrees with the record position; it is **not a universal submodule index encoding** (see LWR below). Coding is a three-byte big-endian value displayed as seven decimal digits. The six packed WSC bytes at offsets `21..26` are `00 06 46 22 05 2C`, decoding to WSC `01324`, importer `785`, equipment `00200` using §3.6. Accept the observed BCM `21..2F` marker family, the ordinary short-coding marker `03`, and the uncoded marker `00` (with zeroed coding bytes; see Steering wheel below), but do not generalize their layout to other markers without evidence.

#### LWR/AFS parent and submodule identification (`1A 9B`, TP2 address `06`)

Evidence: [LWR.asc](../../../App/fixtures/LWR.asc), timestamps `16.023503..16.512510`.
The negotiated tester TX is `784`, ECU TX is `300`. A single `1A 9B` produces
three 48-byte `5A 9B` PDUs with TP2 length headers `80 30`, `80 30`, `00 30`.
**There are no one-byte separators** between these records; separators must
not be required for streaming.

| Record | Marker at offset `17` | Part number | Revision | Coding bytes at `18..20` | Component at `27..end` |
|---|---|---|---|---|---|
| Parent | `03` | `5M0907357A` | `0001` | `32 40 04` = `3293188` decimal | `AFS-Steuergeraet` |
| Submodule 1 | `03` | `1K0941329` | `0002` | `00 00 32` = `0000050` decimal | `AFS-Lst.-Modul l` |
| Submodule 2 | `03` | `1K0941329` | `0002` | `00 00 32` = `0000050` decimal | `AFS-Lst.-Modul r` |

All three records use the ordinary short-coding layout and flag the first
revision digit (`B0`). Their packed WSC is the same `00 06 46 22 05 2C` as
the BCM records. Number submodules by sequence position after the parent;
neither marker `03` nor the repeated part/revision uniquely identifies the
left/right modules. Preserve both records and their component descriptions.

#### Steering wheel parent and uncoded submodule identification (`1A 9B`, TP2 address `2A`)

Evidence: [Steering.asc](../../../App/fixtures/Steering.asc), timestamps `94.525379..94.854906`.
The negotiated tester TX is `2FC`, ECU TX is `300` (workshop address `16` — Steering wheel).
A single `1A 9B` produces two 48-byte `5A 9B` PDUs with TP2 length headers `80 30` and `00 30`,
with no one-byte separators between them.

| Record | Marker at offset `17` | Part number | Revision | Coding bytes at `18..20` | WSC bytes at `21..26` | Component at `27..end` |
|---|---|---|---|---|---|---|
| Parent | `03` | `1K0953549BG` | `0100` | `00 2E F6` = `0012022` decimal | `00 06 46 22 05 2C` (`01324 785 00200`) | `J0527           752` |
| Submodule 1 | `00` | `XXXXXXXXXXX` | `0010` | `00 00 00` (no coding) | `00 00 00 00 00 00` (no WSC) | `E0221           002` |

Both records flag the first revision digit (`B0`). Submodule 1 (multifunction
steering wheel buttons `E0221`) uses placeholder part number `XXXXXXXXXXX` and
coding marker `00` (uncoded). For marker `00` (both parent ECUs such as
Steering Assist `09`, Immobilizer `14`, and Auto HVAC `2C`, and submodules),
require all three coding bytes at offsets `18..20` to be `00 00 00` and treat
coding as absent rather than `0000000`; treat all-zero WSC bytes at offsets
`21..26` as absent (if non-zero, decode using §3.6). Parent ECUs with marker
`10` (long-coding modules such as BCM `20` and CAN Gateway `1F`) likewise have
zeroed short-coding bytes at `18..20` and may carry a valid WSC at `21..26`.
Reject marker `00` or `10` records with non-zero bytes at `18..20` as
unrecognized instead of guessing their meaning.

#### ABS/ESP MK60 split parent identification (`1A 9B`, TP2 address `03`)

Evidence: [ESP.asc](../../../App/fixtures/ESP.asc), timestamps `10.116283..10.531359`.
The negotiated tester TX is `790`, ECU TX is `300`. A single `1A 9B` produces
three `ResponsePending` PDUs followed by a **single 48-byte `5A 9B` record
split across two TP2 PDUs**:

```text
80 03 7F 1A 78                                        (x3 ResponsePending)
80 24 5A 9B <34 bytes: 1K0907379AC 0101 ... ESP FRON> (36 bytes, bit 15 set)
00 0D 5A <12 bytes: T MK60      >                     (13 bytes, final)
```

- The second PDU repeats the `0x5A` positive SID **without** repeating `0x9B`
  and carries the remaining 12 bytes of the component string (`"ESP FRON"` +
  `"T MK60      "` = `"ESP FRONT MK60      "`, total 36 + 12 = 48 bytes). It is
  a continuation of the preceding `5A 9B` record, **not a submodule**.
- Do not accept a `5A <non-9B>` continuation before an `80`-flagged `5A 9B`
  record has started a sequence, and do not accept a terminal 1-byte `00 01 5A`
  as a valid continuation.

**DoBLE implementation invariants:**
- KW36 and ESP32 initialization performs TP2 connection and `10 89` only. Identification is requested by the PC; do not introduce a hidden setup-time `1A 9B` or firmware identification cache.
- Forward each intermediate record using the existing response buffer, consuming it before receiving another complete PDU. Keep the diagnostic request pending until the final record or an explicit error/timeout. Once an `80`-flagged `5A 9B` record has started a sequence, firmware also forwards `5A <continuation>` PDUs (`len >= 2`, without `9B`) instead of dropping them.
- The private DoBLE BLE response status `7` carries an intermediate `5A 9B` (or continuation) PDU; status `0` carries the final PDU. This status is **not a KWP NRC or TP2 opcode**. The PC helpers emit `IDS <JSON array of hex PDUs>` with parent first; ordinary single replies remain `OK <hex PDU>`. The PC parser merges any `5A <non-9B>` continuation PDU (stripping its leading `5A`) onto the preceding `5A 9B` record before decoding parent/submodule fields.
- Parent-only older firmware cannot supply submodules or split MK60 continuations; updated firmware and a matching PC helper are both required.
- Unknown submodule layouts must not erase a valid parent or sibling record.
  Keep the raw record inspectable and flag it as unrecognized instead of
  guessing coding/WSC offsets. The PC app saves unrecognized live
  identification layouts and reply-parser failures to
  `~/.doble/unknown-replies.jsonl`, preserving the exact helper response
  (including the full received sequence), request, ECU, UTC time and reason.
  Normal negative replies and demo data are excluded; save failures are
  visible in the footer.

Regression evidence: [firmware replay tests](../../../Firmware/KW36/tests/kwp_response_pending_test.c) run against both KWP implementations (covering `BCM.asc` and `ESP.asc`), and [PC parser/bridge/UI tests](../../../App/test_bcm.py) and [replay tests](../../../App/test_replay.py) cover the supplied BCM, LWR, Steering (`2A` and full capture), Door, and ESP (`03`) captures through the BLE helper, replay CLI, and GUI, unknown-record retention, and local raw-reply persistence. Capture replay and builds were verified; live ECU behavior after these changes has not yet been verified.

#### `1A 9C` Flash Status Response Layout (`5A 9C <payload>`)
Offsets relative to full response (`response[0] == 0x5A`, `response[1] == 0x9C`):
- `response[2]`: `flash_status` (`0` or `1` = valid application)
- `response[3]`: `flash_attempts` (programming attempt counter)
- `response[4]`: `flash_counter` (successful flash counter)
- `response[6..9]`: `flash_date` — **4-byte packed BCD `YYYYMMDD`** (e.g. `20 26 12 17` = `2026-12-17`; `00000000` or `FFFFFFFF` = unset)
- `response[10..11]`: `flash_tool_id` — 16-bit big-endian

#### `1A 9F` Gateway Installation List (`5A 9F <hdr> <records...>`)
Query **CAN Gateway** at TP2.0 logical ID **`0x1F`** (workshop address `0x19`):
- Request: `1A 9F`
- Response: `5A 9F <1-byte header> [workshopAddr, tp2Id, bus, status] ...` until `workshopAddr == 0xFF`.
- `status & 0x01`: module is coded in gateway installation list.
- **Crucial:** Always distinguish **VCDS Workshop Addresses** from **TP2.0 Logical IDs**! Examples where they differ:

| Module | Workshop (VCDS) Addr | TP2.0 Logical ID |
|---|---|---|
| Engine | `0x01` | `0x01` |
| Auto Trans | `0x02` | `0x02` |
| ABS Brakes (MK60EC1) | `0x03` | `0x03` |
| Central Elect. (PQ-BCM) | `0x09` | `0x20` |
| CAN Gateway | `0x19` | `0x1F` |
| AWD (Haldex Gen4) | `0x22` | `0x0A` |
| Steering Assist (PQ-EPS) | `0x44` | `0x09` |

*(For other modules like Airbag `0x15`, Instruments `0x17`, Immobilizer `0x25`, Navigation `0x37`, Radio `0x56`, query `1A 9F` on the gateway `0x1F` to get the exact TP2.0 ID for the vehicle.)*

### 3.3 Fault Codes (DTCs) & Freeze Frames (`0x18`, `0x13`, `0x14`, `0x12`)

#### Reading DTCs (Recommended Fallback Order)
Try in order, advancing only on a `0x7F` negative response:
1. `18 02 FF 00` → `58 <count> [DTC_H, DTC_L, status] * count` (VCDS standard: all groups `0xFF00`, status mask `0x02`)
2. `18 00 FF 00` → `58 <count> [DTC_H, DTC_L, status] * count`
3. `13` → `53 <count> [DTC_H, DTC_L] * count` (no status byte)
4. `03` → `43 [optional count if odd len] [DTC_H, DTC_L] ...` (OBD-II mode 03 fallback)

- **No-fault sentinel:** `0xFFFF` with status `0x88` (ignore if present).
- **Count byte check:** If `len(body) == 1 + body[0] * 3`, `body[0]` is the count; otherwise older ISO 14230-3 ECUs omit the count byte and return raw 3-byte records.
- **VAG 5-digit code:** `f"{dtc:05d}"` (e.g., `0x023D` → `00573`).
- **VAG-to-SAE P-code conversion** (for engine codes in `16384..20479`):
  `offset = dtc - 16384`; `block, num = divmod(offset, 1024)`; if `0 <= block < 4` and `num <= 999`: `f"P{block}{num:03d}"`.
- **Status byte:**
  - **VAG KWP style** (`kw1281test`): `faultType = status & 0x7F` (symptom code), `intermittent = (status >> 7)` (displayed as `{faultType:02d}-{intermittent*10:02d}`, e.g. `10` = Intermittent).
  - **ISO 14229 / UDS bitmask** (used on newer modules): `0x01` TestFailed, `0x02` FailedThisCycle, `0x04` Pending, `0x08` Confirmed, `0x10` NotCompletedSinceClear, `0x20` FailedSinceClear, `0x40` NotCompletedThisCycle, `0x80` WarningIndicatorRequested.

#### Clearing DTCs
- **Request:** `14 FF 00` → **Positive Response:** `54` (or `54 FF 00`).

#### Reading Freeze Frames / Environment Data (`0x12`)
- **Request:** `12 00 04 <DTC_H> <DTC_L>`
- **Response:** `52 <DTC_H> <DTC_L> [PID, value...] ...`
- Known VAG Environment Data PIDs (`PQ35-Flasher/vag_protocols/dtc.py`):

| PID | Length | Label | Decoding |
|---|---|---|---|
| `0x02` | 1 B | Reset Counter | `u8` |
| `0x03` | 3 B | Mileage | `u24_be` km |
| `0x24` | 3 B | Distance | `u24_be` km |
| `0x2B` | 1 B | Frequency | `u8` |
| `0x2E` | 1 B | Voltage | `u8 * 0.1` V |
| `0x4E` | 2 B | Engine Speed | `u16_be` rpm |
| `0x58` | 1 B | Speed | `u8` km/h |
| `0x5B` | 1 B | Engine Load | `u8` % |
| `0x6C` | 1 B | Priority | `u8` |

### 3.4 Measuring Blocks (`0x21`)

- **Request:** `21 <group>` (`group` = `0x00..0xFF`, typically `1..255`)
- **Response:** `61 <group> [formula, A, B] * N`
  - Each cell is a **3-byte triple `(formula, A, B)`** — identical to KW1281 group reads.
  - Typically 4 cells (12 bytes), though some ECUs return up to 8 slots and pad unused trailing slots with **`0x25 0x00 0x00`** (formula `0x25` = 37 is unused padding; strip trailing `0x25` cells).
  - Negative response `0x11`, `0x12`, or `0x31` means the group is permanently unsupported (do not spam-retry; cool down group).
- **Full Formula Table (types 1–181):** See [references/measuring-formulas.md](./references/measuring-formulas.md).

### 3.5 Hybrid UDS-over-TP2.0 (`0x22` / `0x2E`)

Some late PQ35 modules (e.g., PQ-BCM `8P0907063E` on TP2.0 `0x20`) expose 2-byte DID services over TP2.0 alongside KWP2000:
- `22 F1 87` → `62 F1 87 <11-byte ASCII part number>`
- `22 F1 89` → `62 F1 89 <4-byte ASCII SW version>`
- `2E <DID_H> <DID_L> <data...>` → `6E <DID_H> <DID_L>` (e.g., LIN sub-bus coding `0x0610` / `0x0611`).

### 3.6 Short Coding (`0x3B 0x9A`) & Workshop Code (WSC) Codec

On KWP2000 ECUs (e.g. EDC16), variant coding is a read-modify-write using `1A 9B` and `3B 9A`:
1. Read `1A 9B` → extract `sw` (`4 bytes` at offset `13..16`) and `wsc6` (`6 bytes` at offset `21..26`).
2. Build 14-byte record: `wsc6 (6) + sw (4) + 0x03 (1) + coding24_be (3)`.
3. Send `3B 9A <record>` → `7B 9A`.
4. Wait ~3 s for ECU re-initialization.

**6-Byte Workshop Code (WSC) Bit-Packing** (48-bit big-endian integer `v`):
- Bits `0..16` (17 bits): `WSC` (`0..131071`, 5-digit dealer number)
- Bits `17..26` (10 bits): `Importer` (`0..1023`)
- Bits `27..46` (20 bits): `Equipment` (`0..1048575`, 6-digit tool number)
- Bit `47`: unused (`0`)
- Verified test vector: `WSC=45678, Importer=345, Equipment=987654` ↔ `78 90 32 B2 B2 6E`.

### 3.7 VAG `0x31 B8/B9/BA/BB` Routine Family (Adaptation, Basic Settings, Output Tests)

VAG KWP2000 ECUs implement **Adaptation**, **Basic Settings**, and **Output Tests** via `StartRoutineByLocalIdentifier` (`0x31`) with routine IDs `0xB8`–`0xBB` and `StopRoutineByLocalIdentifier` (`0x32 0xB8`), distinguished by a 2-byte sub-selector:

| Mode | Sub-selector | Enter | Step / Select / Test | Read / Poll | Save | Exit |
|---|---|---|---|---|---|---|
| **Adaptation** | `01 03` | `31 B8 00 00` then `31 B8 01 03` | Select ch: `31 B9 01 03 <ch>`<br>Test val: `31 B9 01 03 <val16_be>` | `31 BA 01 03` | `31 BB 01 03 <val16_be> <wsc6>` | `32 B8 01 03` |
| **Output Test** | `01 02` | `31 B8 00 00` then `31 B8 01 02` | Activate / Advance: `31 B9 01 02` (2-press cycle) | `31 BA 01 02` | — | `32 B8 01 02` |
| **Basic Setting** | `00 <grp>` | `31 B8 00 00` then `31 B8 00 <grp>` | — | `31 BA 00 <grp>` | — | `32 B8 00 <grp>` |

- **Adaptation Read (`71 BA 01 03 ...`) response body** (after `0x71`):
  `BA 01 03 <status> 03 <val_hi> <val_lo> [0x04 <formula> <A> <B> ...]`
  - `value = (val_hi << 8) | val_lo`
  - If byte 7 is `0x04`, bytes `8..10` are a standard 3-byte measuring-block `(formula, A, B)` triple.
  - Many ECUs require `0x27 0x03/0x04` Security Access before `31 B9 01 03 <ch>`.
- **Basic Setting Read (`71 BA 00 <grp> <status> ...`) response body**:
  - Bytes `4..end` (after `BA 00 <grp> <status>`) are standard 3-byte `(formula, A, B)` measuring-block triples (strip trailing `0x25` pad cells).
- **Output Test Read (`71 BA 01 02 ...`) response body**:
  - State record when `body[3] == 0x03 && body[4] == 0x03`: 16-bit VAG component code at `(body[5] << 8) | body[6]`.
  - End-of-list sentinel on EDC16: `0x04AB`. Each actuator uses two `31 B9 01 02` calls: first activates it, second advances to the next.

### 3.8 Security Access (`0x27`)

- **Request Seed:** `27 <level>` (odd: `0x01` programming, `0x03` adaptation/readout) → **Response:** `67 <level> <seed...>` (typically 4 bytes).
  - An **all-zero seed** (`00 00 00 00`) means the level is **already unlocked** — do not send a key.
- **Send Key:** `27 <level + 1> <key...>` (even: `0x02`, `0x04`) → **Response:** `67 <level + 1>` (many VAG ECUs append status byte `0x34`, i.e. `67 04 34`).
- **Common VAG Seed→Key Patterns:**
  - Adaptation / Readout (`27 03/04`): often 32-bit big-endian addition `(seed + loginCode) & 0xFFFFFFFF` (e.g. EDC16 `12233`, Haldex read `0x762B`, PQ-BCM `0xA41D`, MK60EC1 app `0x1609`).
  - Programming (`27 01/02`): ECU-specific (addition, fixed challenge, or LFSR/SA2 rotation+XOR).

### 3.9 Memory Read (`0x23`, `0x35`) & Flashing (`0x34`, `0x36`, `0x37`, `0x31 C4/C5`)

- **ReadMemoryByAddress (`0x23`):**
  - Request: `23 <addr24_be> <len8>` (`len8` = `1..255`) → Response: `63 <data...>`
- **RequestUpload (`0x35`):**
  - Request: `35 <addr24_be> 00 <size24_be>` → Response: `75 <maxBlockLen (1 or 2 bytes BE)>`
  - Loop `36` → `76 <chunk>` until `size` bytes received, then `37` → `77`.
- **Standard PQ35 Flash Download Flow:**
  1. `10 89` → `1A 9B` / `1A 9C` (identify & validate)
  2. Pre-programming `27` (if required) → `10 85` (enter programming session; reconnect TP2.0 if ECU resets into bootloader)
  3. Bootloader `27 01/02` (SA2)
  4. **Erase:** `31 C4 <start24_be> <end24_be> <flashDate_BCD_4B> <toolId_2B>` (or 6-byte `YYYYMMDDHHMM` BCD on MK60EC1) → `71 C4 01` (poll `33 C4` if async; expect `7F 31 78` pending)
  5. **RequestDownload:** `34 <addr24_be> <dataFormatId> <size24_be>` → `74 <maxBlockLen (1 or 2 bytes BE)>`
     - `dataFormatId = (compression << 4) | encryption` (`0x00` = uncompressed, unencrypted)
  6. **TransferData:** loop `36 <chunk>` → `76` (chunk ≤ `maxBlockLen - 1`, typically 240–248 bytes)
  7. **RequestTransferExit:** `37` → `77`
  8. **Checksum Verify:** `31 C5 <start24_be> <end24_be> <checksum16_be>` → `71 C5` (poll `33 C5` if needed)
  9. **Commit / Reboot:** `20` and/or `82` (or `11 01`), then reconnect and re-verify `1A 9B` / `1A 9C`.

---

## 4. VCDS Label Files (`.lbl` / `.clb`) Mapping (`VAG-Looker`)

Label files map raw KWP2000 group/channel/coding numbers to human-readable descriptions:
- **Lookup order:**
  1. Redirect file `{partNumber[0:2]}-{workshopAddr}.lbl` → match `REDIRECT,<target.lbl>,<partPattern>` (supports `?` wildcards).
  2. Direct file `{partNumber[0:11]}.lbl`.
- **Record prefixes:**
  - `<grp>,<field>,<text>` — Measuring blocks (`0x21 <grp>`, field `0` = group title, `1..4` = cell labels)
  - `B<grp>,<field>,<text>` — Basic settings (`0x31 B8/BA 00 <grp>`)
  - `A<ch>,<field>,<text>` — Adaptation channels (`0x31 B9/BA/BB 01 03`)
  - `C<idx>,<text>` — Short coding descriptions (`0x3B 0x9A`)
  - `LC,<byte>,<bit>,<text>` — Long coding bit descriptions
  - `T<vagCode>,<text>` — Selective output test component names (`0x31 B8/B9/BA 01 02`)
  - `S<idx>,<text>` / `L<idx>,<text>` — Security access (`0x27`) / Login codes
