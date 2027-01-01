# Cellular Voice Call, Speakerphone, and Mic Fixes (E16M7–E16M19)

Summary of cellular voice call audio bring-up and fixes on Redmi K60 Pro (`socrates`, SM8550, iOS 27.0.1 `24A446`, `D94AP`), up to `E16M19`.

## 1. Full-Duplex Voice Call Bring-Up (Verified on E16M16 / E16M18)
- **Bidirectional `QMI_SERVREG_NOTIF` (`0x42`)**:
  - `package/SocratesMpssOwner.inc`: announces and serves `0x42:4a01` (`msm/adsp/audio_pd` UP = `0x1FFFFFFF`) on MPSS QRTR via zero-slot `NEW_SERVER` + existing `mpssTftpRx` port `0x400c` (avoiding `QCOM_QRTR_MAX_LOCAL = 16` overflow).
  - `package/ShengQrtr.c`: registers and serves `0x42:b401` (`msm/modem/root_pd` UP = `0x1FFFFFFF`) on ADSP QRTR.
- **VCPM VSID binding & TX Smart Sync**:
  - Sends `VCPM_PARAM_ID_VSID` (`0x080011BC`, `vrc=0`) after graph open; keeps stereo TX3 DMA (`48 kHz 2ch`) feeding mono 16 kHz MFC + Smart Sync (`0x419A`) + VCPM TX.
  - Verified live on both outgoing (`dir=1`) and incoming (`dir=2`) calls (`AMR-WB 16 kHz`, full-duplex RX earpiece + TX mic).

## 2. Speakerphone Toggle Fix (Verified on E16M18)
- **Root cause**: Without Apple native baseband `VirtualAudioDevice_Telephony`, `audiomxd` / `callservicesd` do not expose a complete built-in `Receiver` + `Speaker` route pair during cellular calls. `InCallService` also did not load `SocratesUI.dylib` because it neither loads `NativeAdrenoMetal.bundle` nor was in the XNU `DYLD_INSERT_LIBRARIES` + AMFI dyld policy allowlists.
- **Fix**:
  - `development/socrates-ui/CallRoute.inc` + `SocratesUI.m`: hooks `TURouteController` in `InCallService` when no external audio route is connected and built-in routes are incomplete, reading `SocCallProximity` / `SocVoiceRoute` from `AppleARMBacklight` and writing `SocVoiceRoute` (`1` = handset, `2` = speaker).
  - `AppleARMBacklight`: grants `InCallService` (`/Applications/InCallService.app/InCallService`) `NativeSandboxGrantProcess` access to `SocVoiceRoute` with call-generation CAS validation.
  - XNU `bsd/kern/kern_exec.c`: injects `DYLD_INSERT_LIBRARIES=/usr/lib/SocratesUI.dylib` for `InCallService`.
  - XNU `security/mac_base.c`: adds `"com.apple.InCallService"` to `kIosAuthCsids[]` so AMFI grants dyld policy bits (`0xbfULL`) and `dyld` honors `DYLD_INSERT_LIBRARIES`.
  - Verified live on `E16M18`: `rt=1`, `routeFlips=1`, `amp=33` (both CS35L41 amps active), `pin=0` (GPIO 68 switched from earpiece to speaker).

## 3. E16M19 Fixes (Built & Flashed, Pending User On-Device Verification)
Build artifact: `work-16k/upstream-sync/E16M19/E16M19.img` (`sha256: 47f5cf37d888c722944533db31840ba5a119652a910e55463bfa41499cc643f6`).
- **Call microphone stutter**: Disabled the two optional single-buffered (`inFlight=1`) debug `RD_SHMEM_EP` taps (`tx4560` on `SPLITTER 0x4560:3` and `early` on `0x4167:11`) during voice calls so ADSP Voice TX runs 100% inside ADSP with zero host backpressure.
- **Low speakerphone volume**: Raised CS35L41 `0x6000` (`AMP_DIG_VOL_CTRL`) during voice speakerphone calls from `-24 dB` (`socamp::low`) to `-6 dB` (`+18 dB` boost, keeping 6 dB digital headroom); earpiece (`-24 dB`) and normal media playback are unchanged.
- **Post-call mic session release (`VoiceMemos`)**: Added a `20 ms` WCD9385 reset settle delay in `voiceStop()` after pulling reset GPIO low, and added 2-attempt `micCodec()` retry with `50 ms` settle in `capture.inc` `micStart()` (matching `voiceStart()`) so a transient first-attempt SoundWire enumeration failure right after hangup does not lock out the recording session.

## 4. E16M24/E16M25: Call Microphone Level (Verified on Device)
Build artifacts: `work-16k/upstream-sync/E16M25/E16M25.img` (`sha256: c2eca6fee906d491ab6cd11efb8e272776b33ba74929f4279a95184c4289980c`).
- **Symptom**: during cellular calls the microphone was only audible at very close range, and stutter appeared randomly.
- **Root cause**: `WCD938X_ANA_TX_CH1/CH4` (`0x300E` / `0x3011`) was programmed to `4`, assuming 3 dB/step (+12 dB). On WCD9385 the step is 1.5 dB, so the analog PGA was only about +6 dB and the captured peak was around -30 dBFS. The vocoder's VAD/DTX threshold then flipped between speech and silence frames, which sounded like distance sensitivity and random stutter.
- **Fix (applied in the E16M24+ build script after `micCodec()` in `voiceStart()`)**: set the analog PGA via `qcom_mic_swr_update(..., 0x1F, 13)` (+19.5 dB) and leave the TX Macro digital gain at 0 dB. `E16M24` used PGA 16 (+24 dB) plus +4 dB digital and was audibly noisy; `E16M25` is the chosen balance.
- Verified: distance pickup and stutter fixed, background noise acceptable on `E16M25`.

## 5. E16M29/E16M30: VoLTE & Volatile 5G/4G Switching (Verified on Device)
- **Root cause of stuck 5G**: `MarbleNasState.inc` rejected `QMI_NAS_SET_SYSTEM_SELECTION_PREFERENCE` (`0x0033`) with `CBQ_ERR_NOT_SUPPORTED (94)`. In iOS 27 `CommCenter`, the 5G/4G toggle sends vendor TLVs (`0xA4`, `0xA5`, `0xA6`) instead of standard `TLV 0x11` (`mode_preference`), and the client slot does not set `host.explicit_bind`.
- **Decoded TLV values** (`soc-nas33-diag` on `E16M28`/`E16M29`):
  - `4G` (`Set 5G disabled mode`): `a5=0, a4=1`
  - `5G Auto` (`Set 5G enabled mode`): `a5=1, a4=0`
  - `5G On` (`Set 5G enabled mode`): `a5=1, a4=1`
- **Fix (in `work-16k/upstream-sync/E16M30/build.py`)**: Translate `TLV 0xA5` (`0` -> `0x0010` LTE-only, `1` -> `0x0054` NR5G+LTE+UMTS) into a minimal 16-byte volatile `0x0033` packet with `TLV 0x17 = 0x00` (`POWER_CYCLE`, never writes modem NV/EFS). Drop the overly strict `!host.explicit_bind` check while still requiring `available && txn`.
- **Live results**:
  - `E16M29` verified pure **VoLTE** on SIM 1 (`460-01`): `kRatLTE`, `CS attach - false`, `IMS supported = 3`, `SMS over IMS is supported and set by baseband`, simultaneous call & data worked.
  - `E16M30` verified `4G ↔ 5G Auto ↔ 5G On` switching cleanly.
  - Remaining: 4G signal bars render empty even though `0x0051` reports valid LTE signal (`TLV 0x14`, e.g. `RSRP -88 dBm`).

## 6. 4G LTE Signal Bars & DTMF (Verified on Device)
- **Root cause of empty 4G signal bars**: On pure VoLTE (`kRatLTE`), the modem legitimately reports `CS attach = false` and `PS attach = true`. `CommCenter` computed 3–4 bars from `Mav5LTE` (`0x0051` `TLV 0x14`, e.g. `RSRP -88 dBm`) and then suppressed them with `"Data-only attached, reporting zero bars"` because iOS lacks the proprietary `IMSConfig` plist.
- **Fix**: When the modem genuinely reports `lte_service && lte_vops` (VoLTE ready), patch `srv_domain` (`b1`) and `srv_capability` (`b3`) in `0x004e`/`0x004d` `TLV 0x19` (`2 -> 3`, `CS_PS`) and `serving[1]` in `0x0024` (`2 -> 1`) on all paths including `bb_nas_forward_state()` (without holding locks across IORegistry calls).
- **Verified**: 4G signal bars display normally on device; in-call DTMF keypad tones also verified working.
