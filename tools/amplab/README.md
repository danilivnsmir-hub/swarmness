# Amp lab scripts

Development tools around `SwarmnessAmpLab` (Tests/AmpLab.cpp). Captures of real amps are measured, never shipped.
Python 3 with numpy, scipy, soundfile and cma (`pip install numpy scipy soundfile cma`).

- `fit.py <channel> <ref.json> <gain> <name> [iters] [full|nonlinear] [--only nl] [--init fit.json] [--fix R1=1e5] [--also gain:ref.json] [--pop N] [--seed N]`
  CMA-ES fit of one reference circuit to a capture's `SwarmnessAmpLab fitfeat` JSON: harmonics / THD / fizz share / compression
  vs level at 110 and 440 Hz, multitone response and IMD at three levels, burst recovery, riff crest factor.
  `nonlinear` holds the small-signal tone (the circuit's own `m60`) and fits the behaviour only. Writes `fit/<name>.json`.
- `apply_fit.py fit/<name>.json` prints the values as C++ lines for `Source/DSP/AmpCircuit.h`.
- `fit_bounded.py <ref.json> <out.json> [iters] [--stages 3|4] [--fix k.gain=7] [--init fit.json] [--di excerpt.wav excerpt_through_capture.wav]`
  BRIT's fit held to real parts: the topology is fixed, every part within the range real amps and their mods use (the cathode shelves
  come from Rk and Ck), no voicing EQ, no input gain; the knob positions the capture was taken at are fitted too. Measure the capture
  with its calibration: `fitfeat "nam:<file>@<7.17 - input_level_dbu>"`. `apply_bounded.py <out.json>` prints the C++ for BRIT.
- `analyze.py <di.wav> <ref.wav> <cand.wav>...` compares renders of the same DI (`SwarmnessAmpLab render <target> in out`):
  crest, envelope range, compression slope, onset shape, spectral centroid vs level, fizz, 1/3-octave LTAS difference.
  Targets chain with `|`, e.g. `amp:1:5|cab:2:0.3:0.2` (amp:<channel>[:gain:bass:mid:treble:presence:depth:master]) or `nam:capture.nam`, `ir:cab.wav`.
- `trims.py <render dir>` after `SwarmnessTests --render <dir>`: the VOLUME trim each factory preset needs to land at -16 dBFS RMS on the synthetic test guitar (superseded: the test guitar is hot and hides how quiet the cleans are).
- `trims_lufs.py <di.wav> <target LUFS> [apply]`: renders every factory preset on a real DI recording and sets the trims in `presetLevelTrims()` by integrated loudness (`lufs.py`, ITU-R BS.1770 with gating). Sound presets go to the target (-15), the effects-only ones to unity against the DI, Init stays untouched. Run it twice: the limiter makes the first pass slightly short.

Typical round: `fitfeat` the capture, fit, `apply_fit`, paste into AmpCircuit.h, rebuild, `SwarmnessTests --only amp`
(level-match `outDb` so the three amps sit within 3 dB at noon), `trims_lufs.py <your DI> -15 apply`, rebuild, run again until nothing moves, then `SwarmnessTests --golden-update`.
- `revfeat.py ref <dir|wav>...` / `revfeat.py ours <type> <decay> [param=value ...]`: CRYPT against real reverb IRs (measurement only). `ring` is how strongly the tail's fine spectral structure stays put over time - fixed resonances ringing like a pot; small rooms and chambers need enough tail modulation to stay near the real IRs (median 0.13-0.17, p90 ~0.5).
- `scene_trims.py <di.wav> [apply]`: levels the factory presets' named scenes (`PresetManager::sceneLevelTrims()`): LEAD / SOLO / SHRED scenes 2 LU over the others, the rest level with scene A, FROZEN / DRONE left alone. Run after `trims_lufs.py`, rebuild, repeat until nothing moves. `SwarmnessTests --list-scenes` / `--list-categories` print what the factory library holds; `--process ... preset=Name scene=2` renders a scene.
- Both scripts use `build/`'s SwarmnessTests, or the one named by the environment variable `SWARMNESS_TESTS`.
