# cubevox hardware design

Owner interview 2026-10-02. This spec is the design brief for the KiCad
schematic. Parts are LCSC codes from the 2026-10-02 search; stock and pin
maps are re-verified live before the schematic is drawn (ClaudeRouter rule:
a part without a code is not a part).

## Purpose line (owner confirmed 2026-10-02)

cubevox: a tabletop vocal effects board for Adam Keith. One SM58 or pedal in
on a combo jack, through an analog preamp into an STM32H743 at 48 kHz, out a
buffered 1/4" jack, with a mute relay (K102) on the output. 9 V Boss supply, USB-C for firmware and the slot layout, 17 pots (16 on the mux, one analog Input Gain), one
encoder, toggles and an OLED on one JLC-assembled board inside a printed box.

## Plan

1. Clone the Teensy-H7-Port fxbox / h7core design into `cubevox/hardware/`
   (read-only source; copying out alters nothing in it). Keep its MCU,
   crystal, USB-C DFU, SWD, ADC, DAC, 3V3 power and 9 V front end.
2. Replace the fxbox audio front end with a mic/line preamp fed by one
   XLR + 1/4" combo jack.
3. Replace the fxbox panel with cubevox's controls (16 pots on a mux, the MENU
   encoder, toggles, OLED header).
4. Follow the ClaudeRouter board recipe in order: purpose line → brief →
   PARTS.md with codes → `foreman schematic` from a JSON spec → ERC 0 +
   visual render → layout.

## Open questions resolved

| # | Question | Answer |
|---|----------|--------|
| 1 | Digital core | Clone fxbox/h7core |
| 2 | Input connector | Neutrik NCJ6FA-H combo (C368458, THT) because LCSC stocks it; separate XLR + 1/4" only if it drops out of stock |
| 3 | Output | Buffered 1/4" TS, mic/line level set in a firmware menu |
| 4 | Mute (was Bypass, Adam 2026-10-07) | Global vocal MUTE: output relay K102 grounds the jack, DAC soft-muted, chain keeps running. No dry path, no bypass relay. See `2026-10-07-slots-design.md` |
| 5 | Preamp | Discrete instrumentation amp from a dual low-noise op-amp (NE5532 / OPA1678 class) |
| 6 | Input gain | Analog pot in the preamp gain leg; firmware never sees it |
| 7 | Analog supply | Single 5 V rail with mid-rail bias, shared with the ADC |
| 8 | Display | 1.3" SH1106 OLED, I2C, 4-pin header |
| 9 | Per-slot on/off | One toggle per slot, 8 slots (Adam 2026-10-07). Each slot is two identical pots and a toggle; the effect in it is firmware |
| 10 | Mute actuator | Top-left panel toggle, same switch part as 9, read by the MCU on MUTE_SW. No footswitch (tabletop, printed box) |
| 11 | Board arrangement | One board; controls up through the top, jacks right-angle out the rear |
| 12 | 1/4" half of the combo | Mic or pedal, never both inputs at once. No pad; shared 20–50 dB preamp on the XLR leg, 1/4" through a 25.7 dB pad |
| 13 | Which H7 | Bare STM32H743VIT6 soldered on the product board, as fxbox. Not a dev-board module |
| 14 | Top face | Signal-flow row like the pedal view. Board 185 × 145 mm (owner 2026-10-07, was 200 × 150). Orientation as the box sits: REAR edge at y = 0 (top of the KiCad view), knobs along the bottom toward the player, equally spaced for ergonomics; the owner lays out the knobs. Rear wall left→right as seen from the front: 1/4" out, USB-C middle, XLR combo, power switch, 9 V barrel far right. Every jack mouth faces the rear edge (−y) and sits proud of it (USB-C 1.5, barrel 1, combo flange 1, 1/4" nose 6 mm; the switch body face 0.35 inside the edge, lever 4.65 past it). Still provisional until Adam confirms |
| 15 | Gain structure | Two stages, 20.05 dB fixed + 0–30.2 dB on the pot (owner 2026-10-10, divider wiring, item 4). 1/4" contacts carry a 25.7 dB pad that relay K103 switches (owner 2026-10-10): menu item 1/4" INPUT: MIC / LINE drives PAD_EN (PE11), LINE = pad in, MIC (default, coil off) = pad shorted by the relay's NC contacts |
| 16 | Power ground | Centre pin straight to GND, +9 V sleeve through a series Schottky and TVS. fxbox's either-polarity FET bridge is dropped because the Boss daisy chain and the audio cable share ground with the BD-2 |
| 17 | Toggle switch | Yuen Fung ST-0-102-A01-T000-LF (C1788487), the only ON-ON bat toggle on JLC whose bushing spans the 11.8 mm panel plane; lever tip 3.6 mm above the knobs |

## Decisions

### Signal chain

Revision 2 (2026-10-02 pm, after `docs/audits/2026-10-02-schematic-audit.md`): op-amp,
bias, DC gain, reference, coupling, DAC filter and clock items below replace
revision 1. Disposition per finding is in `docs/audits/2026-10-02-schematic-audit-response.md`.

1. Combo jack NCJ6FA-H. XLR pin 2 → MIC_P, pin 3 → MIC_N, pin 1 and G to
   GND at the jack. TRS T → LINE_P, R → LINE_N through the 25.7 dB pad into the
   same preamp nodes, S to GND. BOTH T holes are the tip (Neutrik electrical
   diagram: one tip circuit, no switch; audit A01); both go to TRS_T. There is
   no plug detection; the INPUT MIC / LINE menu item is a manual setting.
   It drives PAD_EN (PE11; was PB8 in earlier drafts) and relay K103 (owner 2026-10-10): the
   same G6K-2F-Y DC5 (C47190) on its NC contacts, IN_P on pin 2 and LINE_P on pin 3 (COM), IN_N
   on pin 6 (COM) and LINE_N on pin 7, pins 4/5 (NO) open. Coil off = pad resistors R102/R105
   shorted = MIC. PAD_EN high = LINE (coil on, 28 mA). Driver Q102 MMBT3904, R160 1 kΩ base,
   R161 100 kΩ base-emitter, D110 1N4148W across the coil. The firmware MIC trim (+25.7 dB)
   no longer applies; the relay removes the pad instead.
   JACK_TRS_N and R107 are deleted, PB11 is free. A TS plug shorts ring to
   sleeve, which grounds the cold input.
2. Input network, per leg (P and N identical). XLR leg: 47 Ω series, BAT54S
   clamps to 5VA/GND after it, 100 pF to GND, 100 kΩ to GND (defines 0 V on
   the jack side of the coupling cap), 47 µF 25 V electrolytic DC block (C120,
   C124; + on the IN_x side, which sits at VREF; corner 2.8 Hz against the
   1.2 kΩ bias leg) into node IN_x. TRS leg: 10 µF
   electrolytic (+ on the resistor side), 22 kΩ series into node IN_x. TRS_T
   and TRS_R each carry 100 kΩ to GND (R148, R149) so the coupling caps sit at
   a defined bias with no plug. Node
   IN_x: 1.2 kΩ to VREF. The 1.2 kΩ is both the mic bias path and the pad
   shunt: pad = 1.2/(22+1.2) = −25.7 dB (relay K103 shorts the pad in MIC, no firmware trim), mic
   input impedance 2.4 kΩ differential, pedal input impedance about 23 kΩ per leg.
   Electrolytics, not X7R, in every audio coupling position (audit A07).
3. Stage 1, fixed 20.05 dB. Instrumentation amp on OPA2197IDR (C139363,
   rail-to-rail input and output, 5.5 nV/√Hz, 25 µV offset; replaces OPA1678
   whose input range stops 2 V below V+, audit A02): A1 and A2 non-inverting
   with Rf 4.53 kΩ each and RG 1 kΩ + 22 µF 25 V bipolar electrolytic (C158,
   Panasonic EEEHP1E220P C413679, both polarities) in series
   between the inverting inputs, so DC gain is 1 and AC gain
   G = 1 + 2·4.53k/1k = 10.06 (20.05 dB), corner 7 Hz (audit A04). 47 pF across
   each Rf. Difference amp A3 with four 10 kΩ 0.1 % (audit A08), gain 1,
   reference VREF. Output PRE1, DC within a few mV of VREF.
4. Stage 2, 0–30.2 dB on the Input Gain pot (RK09D1130C2P 10 kΩ linear, wired
   as a divider, owner 2026-10-10; replaces the log RK09D117000C). Non-inverting
   on A4 (OPA2197): pot end 1 is PRE_OUT, the wiper is the inverting input, and
   end 3 reaches the RG node through R116 = 470 Ω, with R159 = 1 kΩ from the
   wiper to the RG node in parallel; the RG node goes to GND through 100 µF 10 V (DC gain 1, corner 4.8 Hz; the
   feedback current returns to ground, never into VREF, audit A03/A05).
   47 pF across the pot. With x the wiper position from PRE_OUT (0) to end 3 (1),
   G = 1 + (1−x)·10 kΩ / (1 kΩ ‖ (x·10 kΩ + 470 Ω)) = 1 .. 32.3 (computed), so the stage runs 0 to
   30.2 dB and the chain 20.05 to 50.2 dB on XLR, −5.6 to +24.5 dB on the 1/4" (pad in).
   The 330 Ω load figure (4.2 mA rms at 1.4 Vrms) predates the divider and is not recomputed;
   the OPA2197 limit is 65 mA. Output PRE_OUT, DC at VREF.
5. VREF. 5VA through 10 kΩ / 10 kΩ, 10 µF at the divider, follower on U108
   (OPA197IDBVR, drives VREF_BUF), then 22 Ω into the VREF node with one 10 µF (the follower
   never sees the capacitance directly, audit A03). No per-load 100 nF caps.
   VREF carries bias only: the 1.2 kΩ input bias legs, the difference amp's
   reference resistor. The DAC attenuator's bottom resistor returns to BIAS_W (R154/R155
   10 kΩ / 10 kΩ off 5VA_W, followed by U106A), not VREF.
   As built (pre-fab review 2026-10-08): R123 returns to the raw BIAS_W divider node
   (C169 holds it), and U106A_OUT drives nothing. U106A is a closed follower with no
   load. Left as built.
   Three OPA2197 duals (A1–A4, BIAS_W follower and output buffer on U106) plus U108.
6. ADC feed. PRE_OUT → 100 Ω → 2.2 nF to GND → 10 µF X7R (C14860; both
   sides sit near 2.5 V so it carries no DC bias, and the AC across it is
   under 1 % of the signal against the ADC's 60 kΩ) → PCM1808 VINL, which is internally biased at VCC/2
   through 60 kΩ (datasheet). ADC is always fed, so firmware can meter in
   bypass. VINR: 10 µF to GND (datasheet figure 26 AC-couples both inputs).
7. Mute toggle (Adam 2026-10-07; replaces the bypass relay K101, its D104
   flyback and the PRE_OUT → BUF_IN dry path, all removed). DAC_ATT feeds
   BUF_IN directly. The top-left toggle's common goes to MUTE_SW (PC6, the
   former FX_ON_SENSE pin, keeping R120 10 kΩ pull-up to 3V3 and C162 100 nF
   to GND at the MCU), one throw to GND, the other no-connect. MUTE_SW low =
   muted. Firmware soft-mutes the DAC (XSMT), then drops MUTE_N so K102 (item
   9) grounds the tip; reverse order on release. The chain keeps running while
   muted and the OLED shows MUTED. The relay fails to muted at reset, so no
   MCU-free path is needed.
8. DAC. PCM5102APWR (C107671) as fxbox, output ground-centred ±3 V. OUTL →
   470 Ω → 2.2 nF to GND (TI figure 33 reconstruction filter, ~154 kHz, audit
   A09) → 10 µF 25 V electrolytic (+ on the divider side) → 10 kΩ / 15 kΩ
   divider to BIAS_W (×0.6, 1.27 Vrms max) = DAC_ATT. The firmware OUTPUT
   menu (LINE or MIC) scales digitally below that.
9. Output buffer. A5 (OPA2197) unity, input BUF_IN, output → 100 Ω → 10 µF
   25 V electrolytic (+ on the buffer side) → 100 kΩ to GND → OUT_TIP. Jack:
   HOOYA PJ-611E (C309282; owner 2026-10-02, replaces NMJ6HCD2) tip pin 6 to
   OUT_TIP, sleeve pin 2 to GND, pins 3/4/5/7 no-connect.
   Output mute: the node after the 10 µF and the 100 kΩ is OUT_AC. A second
   G6K-2F-Y DC5 (K102) pole A (COM 3 = OUT_AC, NO 4 = OUT_TIP) connects it
   to the jack. Pole B grounds the tip while muted: COM 6 = OUT_TIP, NC 7 =
   GND, NO 5 no-connect. Coil + (1) on 5V, coil − (8) on the collector of
   Q101 (MMBT3904, C20526) with a 1N4148W flyback (D109), a 1 kΩ base
   resistor from MUTE_N (PB5) and R153 100 kΩ from the base to GND. MUTE_N
   high closes pole A and releases the ground; the relay stays off while PB5
   floats at reset (PB4 and PA15 are avoided: their JTAG pull-ups are on at reset).
10. ADC/DAC clocks: SAI1 BCLK PE5 (33 Ω), LRCLK PE4, DAC SD PE6, ADC SD PE3.
    ADC SCKI comes from an SAI master clock coherent with BCLK/LRCLK, not a
    timer (audit I01): SAI1_MCLK_A on PE2 at 12.288 MHz for 48 kHz, pins per `hardware/PINMAP.md` "ADC master clock
    (I01)". PD14 is freed. Firmware: SAI1 master, PLL3 feeds the SAI1 kernel
    clock; mux settling ≥ 0.5 ms before reading a pot channel (audit I02);
    mute on MUTE_SW with XSMT then MUTE_N (audit I03, item 7). Firmware
    update (superseded by the field-update spec): the menu item resets into
    the bootloader's CUBEVOX drive over USB-C; the ROM DFU through the BOOT0
    button (item 17) is the shop's fallback. Settings in flash bank 2 survive
    because the image excludes them.

### Power

11. Input. PJ-002A (C3096082). Pin 1 (centre, −) straight to GND. Pins 2 and
    3 both to 9V_PLUG (one is the sleeve, the datasheet does not say which;
    tying both is harmless, as DrumSynthV3 did). 9V_PLUG → SWPWR1 power
    switch (owner 2026-10-09: G-Switch SS-12D11-G050 C17179528, SPDT slide,
    right-angle, on B.Cu between J101 and J106, owner-soldered, out of the
    JLC BOM and CPL; centre pin 2 = 9V_PLUG, pin 1 = 9V_JACK, pin 3 and the
    frame legs open; slide toward the barrel = ON) → 9V_JACK → SS34 Schottky
    (C8678) → 9V_IN; SMBJ15CA (C19077570) from 9V_IN to GND; 22 µF 25 V.
    fxbox's AO4606 bridge, SMBJ70CA and PE_SW/PE_BST nodes are dropped.
12. 9 V only (owner 2026-10-02). USB never powers the box: the TPS2116 mux
    is removed. 9V_IN → AP63205 5 V buck (C2071056, L ANR5040T4R7M C7427135)
    → 5V directly. USB-C is data only; VBUS goes to the USBLC6 ESD part and
    the VBUS_SENSE divider on PA9 (R6 33 kΩ / R7 82 kΩ, 3.6 V at 5 V VBUS), nothing else. PA9 is a GPIO input
    with native VBUS sensing disabled (AN4879). No VBUS-only mode. 5V → AP63203 3V3
    buck (C780769, L ANR5040T3R9M C7427132) and TLV75533 3V3A LDO (C404027).
    VDDA/VREF+ through BLM18PG121SN1D ferrite, as fxbox.
13. Analog on 5VA (5V through the ferrite): OPA2197s (U106 from 5VA_W through FB102), PCM1808 VCC through
    10 Ω, relay coils on 5V. VA_SENSE: 5VA through 10 kΩ / 10 kΩ with 100 nF
    to PB1 (ADC12_INP5); R151/R152 sit at U106's 5VA pin, C163 at the MCU end.
    Pin map: `hardware/PINMAP.md` section 2. Test pads TP1 to TP11 (owner 2026-10-10): 9V_JACK, VIN_9V, GND, 3V3, VBUS, 3V3A, 5V, 5VA, 5VA_W, VREF_BUF, VDDA (D1.5 mm, not in the BOM).
    R162 100 kΩ 0402 (C25741) pulls MUX_S0 (PE12) to GND (owner 2026-10-10): in ROM DFU the bootloader listens on SPI4 (NSS PE11, SCK PE12), and a floating SCK could feed a false sync byte and lock it to SPI. The other three mux selects are not on bootloader pins.
    3V3A: codec digital-analog, pots. USB
    carries the slot layout over CDC serial (owner 2026-10-08). Updates use the
    bootloader's CUBEVOX drive, which the menu or the app request enters (field-update
    spec supersedes the DFU wording); the BOOT0 button is the shop's fallback (the box
    must be on 9 V to update).

### Digital core (from fxbox)

14. STM32H743VIT6 LQFP-100 (C114409 tray / C5271084 reel), 25 MHz crystal
    X322525MOB4SI (C9006), VCAP 2×2.2 µF, BOOT0 pull-down + button for DFU.
15. USB-C C393939 16-pin, CC 5.1 kΩ (C23186), USBLC6-2SC6 ESD (C2687116).
16. SWD on Tag-Connect TC2030-NL pads (J3), no header part. NRST + SWO pads.
17. No external flash (owner 2026-10-02). One layout record (slot cards and menu settings, schema version + CRC, ping-pong across two sectors; owner 2026-10-08, see `2026-10-08-update-and-slots-design.md`) lives in internal flash bank 2 (dual bank: write bank 2 while running from bank 1, no stall). Saved presets live on the Mac, not the box. Code and constants never live in bank 2.
18. SAI1 pins as fxbox: BCLK PE5 (33 Ω series), LRCLK PE4, DAC SD PE6,
    ADC SD PE3. ADC SCKI is SAI1_MCLK_A on PE2 (item 10, audit I01); PD14 is free.

### Firmware notes

F1. BOR level 3 (about 2.61 V falling).
F2. MUTE_N goes high no earlier than 6 s after the app starts, with XSMT already
    high and the chain's output held at zero until the relay has settled, so the
    10 µF / 100 kΩ output coupling (item 9) has discharged and nothing is on the
    tip when the contacts meet (`2026-10-30-output-safety-design.md` item 6). MUTE_N
    goes low when VA_SENSE reads below 4.75 V, and the H7's PVD at level 6 (2.85 V on
    VDD) drops it by register in its own interrupt before the main loop sees the
    rail go (same spec, item 5). The mute releases through the normal sequence once
    5VA has held at or above 4.85 V for 500 ms (`core/power_fail`).
F3. Assert XSMT (PC5, U1 pin 33) at least 3.4 ms before shutdown (PCM5102A, 48 kHz).
F4. PLL3 M/N/P 25/196/4 (HAL values PLL3M = 25, PLL3N = 196, PLL3FRACN = 4981, PLL3P = 4; raw RCC fields DIVN3 = 195 and DIVP3 = 3 encode N-1 and P-1, PLL3RGE = 0,
    PLL3VCOSEL = 1); SAI1 MCKDIV = 4, OSR = 0, NOMCK = 0.
F5. MUTE_SW is active low (low = muted); on change, XSMT first, then MUTE_N.
F6. Removed 2026-10-07 with the bypass path; the output is always the digital
    path, so the OUTPUT LINE / MIC menu scaling applies to everything the jack sends.

### Panel

19. 16 pots (8 slots × 2, Adam 2026-10-07) to one CD74HC4067 16:1 mux into
    one ADC pin; the mux is full. KEY and SEMITONES are two of them, stepped
    in firmware with hysteresis (no detented parts). Pot part (owner
    2026-10-03): Alps RK09D1130C2P, LCSC C361173, 10 kΩ linear, THT, Extended,
    $0.63 at 10+, stock 174. Alps drawing No. 4 (vertical, with collar) is
    shared with RK09D1130C1B; the only difference is shaft length LM1 25
    (C1B 20), D-flat ℓ1 12 (C1B 7). Shaft tip 25.0 mm, collar top 11.8 mm above
    the mounting surface, ø6 D-shaft with 4.5 mm flat. The owner's 13.5 mm on a
    sample was measured from the collar top (25.0 − 11.8 = 13.2). EasyEDA's
    models for C2P and C3C are swapped (the one titled C2P is the 20 mm shaft).
    Same part for the analog Input Gain pot (owner 2026-10-10), 17 in total; a build of N units
    needs 17 N. Over the 11.8 mm panel plane the shaft stands 13.2 mm.
20. One encoder on direct GPIO (Adam 2026-10-07; KEY and SEMITONES became
    pots, freeing PB7, PB8, PB9, PE0, left unconnected): MENU with push
    switch. Matched to the pot (owner 2026-10-03): Alps
    EC11E vertical, operating length 20: EC11E15244B2 (C470754, push switch,
    1.5 mm travel), 30 detents, 15
    pulses. Tip 24.5 mm, bushing top 11.5 mm, ø6 D-shaft 4.5 mm flat, flat
    length 12. PCB layout identical to EC11N (Alps drawings 4/5 vs 6/7: 5 × ø1
    at 2.5 pitch, legs 12.5 apart in 1.5 × 2.6), so the footprint is the Alps
    one; EasyEDA's EC11 footprint uses 2.54 pitch and is not used. Encoder tip
    sits 0.5 mm below the pot tip, bushing 0.3 mm below its collar.
21. Toggles (owner 2026-10-02): Yuen Fung ST-0-102-A01-T000-LF, LCSC
    C1788487, mini bat lever, SPDT ON-ON, vertical THT, 2.54 mm pitch, body
    8.6 mm, M5 bushing 8.6–14.2 mm above the board (spans the 11.8 mm panel
    plane; the printed panel hole captures it, no nut), lever tip 23.6 mm.
    Nine per board: eight slot toggles TOGGLE1..8 (TOGGLE n = slot n, left to
    right; low = effect on) each with
    the common pin to GPIO, 10 kΩ pull-up to 3V3, 100 nF to GND, one throw to
    GND and the other no-connect; plus the MUTE toggle on MUTE_SW, wired the
    same way (item 7). No
    LEDs on toggles; the lever shows the state. Datasheet gives AC ratings
    only; 5 V DC at 21 mA is far inside them.
22. OLED. 1.3" SH1106, I2C 400 kHz on an MCU I2C peripheral with free pins,
    4.7 kΩ pull-ups. J117 is a hanxia HX PM2.54-1x4P TP-YQ 5 mm SMD socket
    (C42379197), JLC-assembled, that takes the module's own 4-pin header (GND,
    3V3, SCL, SDA). SMD because JLC's hand-inserted through-hole headers came
    out crooked on a previous board (owner 2026-10-06). The module is
    hand-plugged. With 9 mm standoffs the socket takes 6.5 mm of pin, so the
    module's pins must not reach more than 8.5 mm below its PCB.
23. Input Gain pot is analog, in the preamp gain leg (item 4), not read by
    the MCU. MUTE_SW (item 7, the former FX_ON_SENSE) is the only sense GPIO;
    JACK_TRS_N was deleted in revision 2 (item 1).

### Mechanical

24. One board. Pots, encoders, toggles and OLED header stand up through the
    top panel, which sits about 11.8 mm above the board. The combo jack
    (25 mm flange, 29 mm tall with its latch), the 1/4" out and the barrel
    jack hang from the UNDERSIDE (B.Cu) and face the rear wall, because on
    top they would come up through the panel (owner 2026-10-02). These three
    are through-hole and the owner hand-solders them; JLC's job stays
    single-sided Economic. USB-C (1.6 mm, SMD) stays on top and is
    JLC-assembled, so the rear wall has holes at two heights. All panel jacks
    are THT so they cannot be pulled off the board.
25. Enclosure is 3D printed around the board: about 12 mm above the board
    for the controls, 1.6 mm board, about 29 mm below for the combo jack,
    plus walls. No footswitch.
26. Mounting (owner 2026-10-02, option A; moved 2026-10-07 with the 185 x 145
    outline): four M3 holes, H101 (61, 35), H102 (236, 35), H103
    (76.5, 170) and H104 (220.5, 170), each with a 9 mm "m3seat" copper
    keep-out (boss and lid post for a 4.5-5 mm M3 heat-set insert). Closure change (owner 2026-10-08): no screws; H101 to H104 stay as plain rest bosses, see `2026-10-08-enclosure-closure-design.md`. The rear pair sits 5 mm from the rear and side edges; the front pair sits
    on the front edge between the first and second pots because a corner
    seat would land in the corner pot's courtyard. No centre screw and no board keep-outs for the
    enclosure (owner 2026-10-02: the enclosure is designed around the
    board; any rest boss lands on whatever bare board is left). The panel toggles' nuts tie the panel
    to the board. Panel grid: eight stage columns at 24 mm pitch centred on
    the board (x 64.5 .. 232.5), rows y 115 (toggles), 142, 164/168.
27. Enclosure (owner 2026-10-02, option 1 = Hammond-1456-style console):
    three printed parts, modelled in Fusion from `hardware/exports/
    cubevox-board.step`. The board tilts 10 deg, rear up; the floor is
    horizontal and the front face vertical, so the box is 25 mm tall at the
    front and 53 mm at the rear, 213 x 157 in plan. The rear plate stays
    square to the board (leans back 10 deg) so every jack is square to it;
    it slides on over the proud jacks after the board is in and screws into
    corner blocks. The lid is 2 mm, underside 11.9 mm above the board (pot
    collar 11.85), with a 3.1 mm trough along the toggle row so the nuts
    get 3.4 mm of thread, an OLED window with a glass pocket, and four
    corner posts; one M3 x 20 per corner through lid, board and a heat-set
    insert in the tray boss. The lid's front posts move with the front holes
    (x 76.5 and 220.5, y 170) and the rear posts with H101/H102 (x 61 and 236, y 35). Board changes it asks for: J101 0.8 mm
    rearward (flange face 1 mm past the plate inner face), J108 2 mm
    rearward or keep the 1 mm nut pocket, OLED standoffs 9 mm. Pot shafts
    show 6.1 mm above the lid; a 1.5 mm lid or 25 mm pots would add more. Superseded 2026-10-08: the corner posts, M3 x 20 screws and heat-set inserts are replaced by the fastener-free closure in `2026-10-08-enclosure-closure-design.md`; the tilt, heights and rear-plate geometry stand.

## 3D model rule (owner 2026-10-02)

Every part that reaches the panel or a wall (pots, encoders, toggles, jacks,
USB-C, barrel) needs a 3D model whose height matches its datasheet before the
enclosure is designed. EasyEDA/JLC models are often the family's generic body:
the EasyEDA EC11 model is the generic 24.5 mm body with a 2.54 mm-pitch footprint,
and EasyEDA's RK09D models for C2P and C3C are swapped. Procedure: fetch the manufacturer STEP for the exact
MPN; if none, build a simplified model from the drawing; in both cases measure
the STEP's z extent against the datasheet and record it in PARTS.md. The
toggle's EasyEDA STEP measured 23.6 mm and matches.

## Revision 2 parts (2026-10-02 pm)

OPA2197IDR C139363 ×3 (Extended, $1.26, 19.8 k stock live). 10 kΩ 0.1 % 25 ppm
Viking ARG03BTC1002 C309083 ×4. Electrolytics ROQANG 105 °C: 10 µF 25 V
RVT1E100M0405 C72484 (4×5.4) ×7, 100 µF 10 V VT1A101M0505 C191859 (5×5.4)
×1, 22 µF 16 V RVT1C220M0405 C72502 (4×5.4) ×1. Resistors 0603: 470 Ω C23179,
200 Ω C8218, 22 Ω C23345 (Basic), 36 kΩ C23147 (Preferred), 9.53 kΩ C23127
(Extended). OPA1678 C192421 and the X7R coupling caps in the audio path are
superseded. TLV9062 C398356 stays the fallback op-amp.

## Revision 3 parts (2026-10-02 pm)

47 µF 25 V ROQANG RVT1E470M0605 C72521 (6.3×5.4, Extended) ×2. 22 µF 25 V
bipolar Panasonic EEEHP1E220P C413679 (6.3×5.8, Extended) ×1. MMBT3904 C20526
(Basic). Resistors 0603: 4.53 kΩ C25971 (Extended), 22 kΩ C31850, 33 kΩ C4216,
82 kΩ C23254, 330 Ω C23138 (all Basic). 9.53 kΩ C23127 and 200 Ω C8218 are no
longer used. RVT1C220M0405 C72502 is no longer used, and RVT1E100M0405 C72484 drops to ×5.

## Datasheet findings (2026-10-02)

- PJ-002A: centre pin Ø2.0 mm (datasheet), pin 1 = centre; pins 2/3 are a
  switch pair, sleeve not labelled. Resolved by design (item 11).
- NCJ6FA-H: holes 1, 2, 3, S, R, T, T, G plus 3 unlabelled (11 total, 6×Ø1.6,
  5×Ø1.2). Panel cutout Ø22 plus two Ø3.2 holes 19.8 mm apart; body 24.5 mm
  deep. NOT VERIFIED: which T is the normalling contact; which holes are
  anchors. Both resolved from the Neutrik drawing when the part card is written.
- PJ-611E: pins 2..7 on a 6.4 x 11.2 mm grid, body 15.8 wide, front face 4.3 mm
  beyond the front pin row, thread 8.7 mm (replaces the NMJ6HCD2 note).
  N contacts are the normalling pair, left no-connect.
- G6K-2F-Y: coil 1 (+) / 8 (−), 237 Ω, 21 mA. Pole A COM 3, NC 2, NO 4.
  Pole B COM 6, NC 7, NO 5. NC/NO read from the drawn blade position.
- All jacks right-angle, mouth axis parallel to the board.
- NCJ6FA-H stock 385 (2026-10-02 pm); re-check at order time. NCJ6FA-V
  (C368485) is NOT a fallback: it is the vertical version, wrong mounting
  angle for a rear-wall jack (owner 2026-10-02).
- Every jack, pot and encoder is Extended tier (~$3 each per unique part).

## Recommended next steps

1. Owner reports: Adam's list of toggled stages (which of TOGGLE2..8 are populated).
2. Library: drop NE5532DR and the probe headers, import OPA1678IDR and SS34,
   NCJ6FA-H part card + import, passives with Basic codes; PARTS.md.
3. JSON block spec from the Decisions above; `foreman schematic`; ERC 0;
   `foreman netlist check`; PDF render; read every sheet.
4. `foreman brief confirm` on the final hash.

## References

- Teensy-H7-Port (read-only): `hardware/fxbox/*.kicad_sch`, `PARTS.md`,
  `HANDOFF.md`; `hardware/h7core/`; `hardware/frontend/02-topology.md`,
  `04-parts.md`, `A4-audioin-parts.md`.
- ClaudeRouter: `canon.md` §XIV (schematic rules), `docs/board-recipe.md`,
  `docs/jlcpcb-parts.md`, `tests/fixtures/h7core-73036ce/`.
- CMYMini: `hardware/power.kicad_sch` (same AP63203 / USB-C / ESD parts).
- DrumSynthV3 (read-only): `CLAUDE.md` power section, FAB_AUDIT PJ-002A note.
