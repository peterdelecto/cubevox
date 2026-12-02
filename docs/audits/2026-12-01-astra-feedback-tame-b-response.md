# Astra response B — Feedback Tame: the fast squeal, the transform, slot 6's lift, played tones (2026-12-01)

Model `gpt-6.2-astra`, codex-cli 0.172.0, 16,750 tokens. Packet: `2026-12-01-astra-feedback-tame-b-packet.md`.
The CLI saved only the last answer; all four are copied here from the run log.

**1. The fast squeal**

If the dominant mode gains 10 dB per round trip, its unclipped growth is about **4,000–6,700 dB/s**. It crosses the entire −50 to −25 dBFS decision band in **3.8–6.3 ms**, or roughly three to five blocks. The 1,500 dB/s ceiling rejects the true slope. A 32 ms fit could report a lower slope by including the preceding noise floor, but that bend also raises the residual. The slopes in the six misses weren’t logged, so the exact rejection reason is unknown.

I’d try a short-rise test. Keep the 0.6 s quiet requirement, then look for two consecutive rises in 64-sample block energy totaling roughly 10 dB in 2.67 ms. That threshold is a guess. It could catch the squeal sooner and preserves the guard against the earlier tail failures. **It cannot guarantee zero vocal or tail triggers.** A vocal onset can produce the same readings. If zero such triggers is required, this test alone cannot authorize a dip.

**2. The transform**

I’d pack the even and odd samples of the windowed frame into the real and imaginary parts of 1,024 complex values. A radix-4 FFT then takes five passes of 256 butterflies each. A final pass combines conjugate pairs to recover the real spectrum and writes power directly, with DC and Nyquist handled separately.

Use fixed scratch storage and precomputed Hann and twiddle tables. Keep a pass index and a butterfly index between blocks so a slice can end partway through a pass. Budget each of the eight slices by estimated cycles, including packing, digit reversal and the final power calculation. Equal butterfly counts alone won’t balance those costs.

**55,000 cycles per frame is plausible but optimistic.** My unmeasured estimate is 30–45 cycles per radix-4 butterfly on average, or 38,000–58,000 cycles for the complex FFT, plus 12,000–22,000 for the surrounding work. I’d budget **about 65,000 cycles per frame**, roughly **8,100 per active block**, assuming optimized float code and fast access to scratch and tables. Only timing each slice on the M7 establishes the worst block.

**3. Slot 6’s lift**

Yes. With the grain card, the ratio compares the current input with output from roughly 17–27 blocks earlier. At a phrase ending, the key can enter the quiet bucket while slot 6 is still playing loud audio. That looks like quiet gain. The 30 ms release smooths the mismatch but doesn’t align the signals.

With the lo-fi card, the peak difference is a valid measurement of what happened to that block, but it can misidentify the cause. For example, if the quiet sound falls inside the passband and the loud phrase has most of its energy outside it, the quiet-minus-loud estimate can be positive from filtering alone. Drive and quantization can also produce genuine level-dependent changes.

The cheapest fix is to **enable lift estimation only when slot 6 is Distortion**. For other cards, set the lift-derived expander range to zero. Clear the bucket averages when the card changes so stale lift can’t carry over. This preserves the Distortion measurement without a delay buffer or a lo-fi compensation model.

**4. Played tones**

No reliable mic-only feature distinguishes the two. A synth can produce a sinusoid with the same frequency, level and growth envelope as a feedback tone. Given the same samples, the detector sees the same peak, track age and isolation. The difference is whether sound returning through the PA sustains the tone.

Exponential growth is a cheap clue during onset, but a played note can imitate it, and a feedback tone that has reached a steady level may show no growth during the observation window. Requiring growth would reject some real rings and still admit some played tones. I’d treat the 0.5 s call as evidence of an isolated sustained tone. Identifying its cause requires independent information.
