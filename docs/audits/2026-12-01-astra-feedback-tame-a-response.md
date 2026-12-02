# Astra response A — Feedback Tame: the two pots and the let-go test (2026-12-01)

Model `gpt-6.2-astra`, codex-cli 0.172.0, 15,428 tokens. Packet: `2026-12-01-astra-feedback-tame-a-packet.md`.
The CLI saved only the last answer; all three are copied here from the run log.

**1. THRESHOLD** — Moving the lines together makes sense as an input-gain trim if the whole mic signal changes level and slot 6’s input follows it. A softer singer changes the voice level without necessarily changing the stage noise. With the screen already providing a gain target, I’d give this pot one job: set the level that counts as the voice returning.

At −50, the faster call needs 0.6 s below −55 dBFS, which a noisy pause may never supply. Meanwhile, spill above the lowered let-go line can release an existing dip while the ring persists. At −20, a returning voice near the −22 dBFS target can stay below the let-go line after filtering, and the raised expander threshold can attenuate more of the phrase behind hard Distortion.

I’d keep −35 dBFS at noon and try ±6 dB on let-go alone. That span is a guess. It gives the singer a way to recover a soft entrance without also changing what starts a dip.

**2. DEPTH** — I’d use one pot for the maximum cut each part can make. Both cuts are audible in a gap, and the expander already scales back when Distortion adds little lift. The markings should be clear, though. At noon, two 12 dB cuts can add to 24 dB when both are fully active.

The first steps are reasonable if the floor clamps the **whole** ring dip, including the extra cut. From 0 to 4 dB, the first call uses the full setting, leaving no room for later steps. At noon, a fresh first call gives the simulated −4 dB ceiling and −8 dB dip. Above noon, that fresh call stays the same size.

The risk above 12 dB is the **next** pause. If the ceiling reached −24 dB, ten seconds of forgetting restores only 1 dB. The next first call can immediately reapply a −23 dB ceiling. I’d expect an occasional nearly missing first syllable, especially if the expander is also cutting. That’s a prediction. The 10–13 dB worst runs were already present at noon.

**3. Let-go test** — My two likeliest stage failures are guesses.

- **A drum hit releases the dip while the singer is silent.** One 64-sample block is only 1.33 ms. A snare hit can clear −35 dBFS outside the rejected bands and still pass the peak check. I’d require two of the last three blocks to pass. That adds no audio latency and delays release on a sustained voice by about 1.33 ms. It rejects an isolated block, though a longer hit can still pass.
- **A soft, pitched entrance leaves the dip engaged.** If the singer comes back near the called pitch, the three broad detector notches can remove much of the vowel. The remaining energy may rise clearly above the pause yet stay below −35 dBFS. I’d let a rise over the recent *filtered pause level* qualify as well, with an absolute minimum to keep tiny fluctuations from releasing the dip. The pause estimate is already in the past, so this needs no lookahead. The rise margin and minimum would need tuning.
