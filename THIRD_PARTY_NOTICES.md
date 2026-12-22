# Third-party notices

Swarmness includes or links the following third-party components.

| Component | Use | License |
|---|---|---|
| [JUCE](https://juce.com) 8 | Plug-in framework (VST3 / AU / Standalone, GUI, DSP) | GNU AGPLv3 (JUCE's open-source licence) |
| [ASIO SDK](https://www.steinberg.net/developers/asiosdk-open/) (Windows builds, fetched at build time, unmodified) | ASIO audio drivers in the Windows app | GNU GPLv3 |
| [VST3 SDK](https://github.com/steinbergmedia/vst3sdk) (via JUCE) | VST3 wrapper | MIT |
| Swarmness Sting font (Insect Software) | headings | SIL Open Font License 1.1 — `Source/Assets/Fonts/LICENSE-SwarmnessSting.txt` |
| Barlow Condensed font (The Barlow Project Authors) | GUI labels and values | SIL Open Font License 1.1 — `Source/Assets/Fonts/OFL-Barlow.txt` |
| [NeuralAmpModelerCore](https://github.com/sdatkinson/NeuralAmpModelerCore) (fetched at build time, unmodified) | AMP and WASP blocks: playing `.nam` captures | MIT — Copyright (c) 2023 Steven Atkinson |
| [nlohmann/json](https://github.com/nlohmann/json) (bundled with NeuralAmpModelerCore) | reading `.nam` files | MIT — Copyright (c) 2013-2022 Niels Lohmann |
| [Eigen](https://eigen.tuxfamily.org) (fetched at build time, unmodified, built with `EIGEN_MPL2_ONLY`) | linear algebra for NAM | Mozilla Public License 2.0 — source: https://gitlab.com/libeigen/eigen |

All DSP (pitch shifting, fuzz, amp and cabinet models, chorus, gate, EQs, reverb) is original code written for Swarmness;
only `.nam` captures run on NeuralAmpModelerCore.
Swarmness itself is free software under the GNU General Public License v3 or later (see `LICENSE`).

ASIO is a trademark of Steinberg Media Technologies GmbH, registered in Europe and other countries.

## MIT License

The components marked MIT above are used under this licence:

- NeuralAmpModelerCore: Copyright (c) 2023 Steven Atkinson
- nlohmann/json: Copyright (c) 2013-2022 Niels Lohmann
- VST3 SDK: Copyright (c) 2025, Steinberg Media Technologies GmbH

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
