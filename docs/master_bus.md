# Finish — the automatic master bus processor

> Status: **spec, built 2026-11-09.** Owner rulings of that day are
> marked **(ruled)**.
>
> Finish is the fifth built-in rack slot (`"finish"`, `src/dsp/finish.h`).
> It delivers a consistent, mastering-ish result with one dial: it
> levels the mix, balances its tone, glues it, brings it to a loudness
> target and holds a ceiling — and on a group it catches peaks on the
> TRACK that causes them before the group sums.

## 1. The idea

Consistency comes from levelling the mix BEFORE the compressor. A mix
is one loop or twelve; a fixed threshold does nothing to the first and
crushes the last. Finish brings the signal to one internal working
level (−18 LUFS), so every later stage sees the same signal whatever
was played and runs on fixed, tuned settings.

## 2. The signal path

```
children ─→ [Source trim, per child] ─→ sum ─→ gate ─→ rack …
   … Finish: [HPF] → [Level] → [Tone] → [Glue] → [Makeup] → [Limiter] → out
```

| Stage | What it does | Numbers |
|---|---|---|
| **Source trim** (§3) | on a group, trims the child that causes a peak | 1 ms lookahead, ≤ 4 dB × Amount per child |
| **HPF** | subsonic hygiene | 28 Hz, 12 dB/oct |
| **Level** | slow gain toward the working level, from a K-weighted (BS.1770) loudness reading | −18 LUFS, ±12 dB, ~3 s reading, falls in ~1.5 s, rises in ~4 s; gated (below) |
| **Tone** | the mix's five broad bands, read as the report reads a file; a band OUTSIDE the range the reference's songs span is brought back toward its edge, and nothing else is touched (below) | sub / low / mid / presence / air; ±3 dB × Amount; ~10 s |
| **Glue** | stereo-linked RMS compressor, sidechain high-passed at 90 Hz so the kick does not pump the mix | ratio 1 + 1.5 × Amount, 6 dB knee, 30 ms attack, dual release (100 ms / 1.5 s) |
| **Makeup** | static gain from the working level to the target | target + 18 dB |
| **Limiter** | lookahead brickwall, the guarantee | 1 ms, ceiling −1 dBFS (sample peak) |

**The gate.** Level and Tone measure only what counts as the mix: a
momentary reading (100 ms) over −60 LUFS AND within 10 LU of the mix's
own loudness (BS.1770's relative gate, against a reading that is gated
by the floor alone, so a passage that stays quiet reopens it). The gaps
between a kick's hits are not the mix. While nothing counts, the
followers hold: in silence no gain moves.

**The bands.** Tone's five bands, the reading of a balance and the
reference it is read against are `ToneBands` (`src/dsp/loudness.h`),
shared with the offline report (mastering.md §2): a tree of
24 dB/octave crossovers at 80, 300, 2 k and 7 k Hz. (Until 2026-11-18
the split was a subtractive 12 dB/octave one, which leaked a pushed low
end into the mids and read it at about half its size.) The K-weighting
is shared the same way.

**What Tone corrects (ruled 2026-11-20, mastering.md Q-M24).** The
reference is Random Access Memories — *"the gold standard for all
Celestrian music"* (Q-M22) — and Tone reads the mix exactly as the
report reads a file: its shape against the reference's median song, no
band the yardstick (`ToneBands::balanceOf`, mastering.md §2a). Then:

- **Inside the range the reference's own songs span, nothing is
  touched.** A mix balanced like any song of the reference passes as it
  is — the reference's 13 songs included.
- **Outside it, Tone takes off what lies outside** — the figure the
  report's warning states (`ToneBands::outsideDb`) — up to its range,
  ±3 dB × Amount. *"Bass is 2.0 dB over the reference's heaviest song"*
  is a 2 dB cut in the bass at Amount 1, and 1.5 dB at the default.
- **It stops at the edge of the range, not at the median.** The gain is
  then continuous as a band crosses the edge (a live follower must not
  jump there), and where it stops is still something the reference
  does.
- **A band that is not there is left alone** (more than 18 dB under the
  strongest, each against the reference): there is nothing to lift but
  noise. **Fewer than three bands is no mix** — a kick or a hat on its
  own, a tone, a noise — and gets no Tone at all.

So what the report warns about is what Tone corrects, and a bounce
through Finish comes out with that warning smaller by what Tone took.

*Before 2026-11-20* Tone read each band's share of the TOTAL power and
corrected half of any deviation from the reference's median. Most of a
mix's power is bass, so that reading saw too much bass as too little of
everything else; and "any deviation" meant it re-equalized the
reference itself. Computed from the report's readings (nothing was
rendered): at the default Amount the old Tone moved all 13 of the
reference's songs, by up to its 1.5 dB limit — *Doin' it Right* was
given 1.5 dB more bass — and the new one moves none. On the owner's
second album the old Tone lifted the mids, presence and top end on
nearly every song and barely cut the bass (*Underberg*: −0.5 and
−0.4 dB in the two bass bands, +1.5 in each of the other three); the
new one cuts the bass on 8 of the 10 and the deep bass on 5, lifts the
top end on 7, and leaves the presence alone on all ten. **Not yet heard
by the owner.**

**Controls** (the parameter table in `fx_chain.cc`):

- `amount` 0…1 (default 0.5): scales the glue ratio, the tone range and
  the source trim's depth together. At 0 Finish only levels and limits.
- `target` −18…−9 LUFS (default −14).

**Readouts** (`meter` on the slot's published entry, never saved): the
output's short-term `lufs`, `level` (dB applied), `tone` (five dB
gains), `gr` (glue) and `limit` (limiter reduction). The panel shows
what is being done, not what was asked.

**The no-boost law (ruled):** Finish is the one sanctioned exception.
Level and Makeup raise the signal; the limiter's ceiling bounds them.
Faders still stop at unity.

**Adaptation (ruled):** Level follows the performance. When a new loop
lands the mix comes down over a few seconds, the way a mastering
engineer's hand would.

## 3. The source trim

A plain limiter squashes the whole mix for one track's transient. On a
STACK, Finish sees the children one by one — the stack renders each
into its own buffer before it sums — and acts on the cause.

- **Blame.** Per sample and channel, each child is scored by how far it
  pushes the sum toward the overshoot (its sample times the sum's
  sign). A child that opposes the peak scores nothing.
- **Trim from the top.** The biggest contributor comes down first,
  until it equals the second; then those two together, and so on until
  the sum fits (water-filling). A lone kick attack takes the whole
  trim; a kick and a bass note landing together share it.
- **Short and bounded.** Each child has its own gain envelope: 1 ms of
  lookahead, a 60 ms release, at most 4 dB × Amount.
- **The limiter stays the guarantee.** The trim works to a PREDICTED
  ceiling — the limiter's, divided by the gain Level, Glue and Makeup
  are applying — and ignores Tone, so it is not exact. The limiter
  catches the rest and should barely move.

*Example.* Kick, bass and pad. On beat 1 the kick's attack lands on a
bass note and the sum is 2.3 dB over. A limiter dips the whole mix
2.3 dB and the pad ducks. The source trim takes the kick's attack down
2.3 dB for a few milliseconds; the bass and the pad are untouched.

**What it never does.**

- It never rebalances the mix: it catches peaks, nothing else.
- It treats a child GROUP as one source, so an aligned kit's mics never
  move against each other. A group with its own Finish looks inside
  itself.
- A clip has no children: there Finish is the plain chain.

**Mechanics** (`StackNode::renderChildren`, `src/dsp/source_trim.h`):
with an enabled Finish on its rack, a stack renders child *k* into trim
slot *k* (a slab of the block ceiling plus that child's delay line and
envelope), solves the trims, and sums the delayed, trimmed children
into the accumulator. Slots are allocated on the message thread as
children are added (`kMaxTrimChildren`); a stack past the bound, or a
device with more than two outputs, sums untrimmed and undelayed. Each
child publishes its own reduction (`trimDb`), drawn as a tick on its
rail.

## 4. Latency

The limiter looks ahead 1 ms and the source trim another: 2 ms on a
stack, 1 ms on a clip (`FinishSlot::latencySamples`).

**(ruled)** The ROOT rack's latency — its Finish, and any latent plugin
beside it (`FxChain::totalLatencySamples`) — delays everything heard, so
it joins the output side of the recording compensation
(`ProcessContext::input_latency`, `midi_latency`): a take still lands
where the performer heard it. Latency deeper in the tree, a Finish's or
a plugin's, delays its node within the cycle (vst3.md Q-V2: reported,
not compensated).

## 5. Bounce: two passes

A cycle's integrated loudness is a fact, so a bounce does not ride.
When the rendered subtree holds an enabled Finish, `AudioEngine::bounce`

1. renders the span once, unheard, with every Finish MEASURING (gated
   integrated loudness and band energies of its input);
2. lets the racks ring out, unheard;
3. FREEZES each Finish's Level and Tone at the measured values and
   renders the file as before;
4. restores each Finish's live state.

Measuring starts from rest: the filters, the followers, the gate and the
lookahead lines forget the live input, so a file does not depend on what
played before it, and a span with nothing over the gate renders at
neutral gains.

The live follower converges on the same values, so the file matches
what was heard. The bounced node's own rack latency is trimmed from
the file's head, so a bounced loop still starts on its top. Bouncing a
child alone leaves its parent's trim out, as it leaves the parent's
rack out.

## 6. Persistence and old sessions

The slot saves as `{type: "finish", enabled, amount, target}`; its
`meter` is never saved. A rack saved before Finish existed gains a
disabled Finish slot at its tail on load (`session_io` applyEffects).
Track templates carry no racks, so none carries a Finish.

**Finish stays last.** A plugin appended to a rack whose last slot is
Finish lands ahead of it (`applyAddSlot`), so the limiter remains the
last thing on the bus. The slot can still be moved by hand, like any.

**Off by default.** A new node's Finish is disabled: nothing sounds
different until it is switched on.

## 7. Limits (v1)

- The ceiling is sample-peak; the −1 dB margin covers most inter-sample
  overs. An oversampled detector is the follow-up.
- The trim predicts the ceiling without Tone and without any slot that
  sits between the sum and Finish.
- Tone's correcting filters are broad bells and shelves, not the
  measuring bands: on real music a 2 dB correction moves the band's
  reading by somewhat less than 2 dB and leans on its neighbours. A
  bounce can still carry a small warning for a band Tone corrected.
- Tone reads a sparse part that has three bands as a mix. A part with
  fewer (a solo kick loop) gets no Tone.
- Tone brings a band to the EDGE of the reference's range — its most
  extreme song — not to its median. A mix can pass through Finish and
  still sit at the heavy end of what the reference does.
- Later: the per-track view could find which track causes low-end mud
  instead of EQing the mix.
