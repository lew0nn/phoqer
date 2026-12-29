# Third-party notices

PHOQER's root `LICENSE` applies to original PHOQER material owned by lewonn / LWNX DSP.
It does not replace or remove third-party licenses.

## JUCE 8.0.17-security

PHOQER uses JUCE at commit `dabd5ad13cd869cba41046947fffc8e5ce5cd662` (tag 8.0.17-security).
JUCE modules are dual-licensed under AGPLv3 and the commercial JUCE licence; this project
uses them under AGPLv3. The complete upstream source and notices are retained in
`vendor/JUCE`. See `vendor/JUCE/LICENSE.md`.

JUCE contains third-party components under their own licenses. The authoritative list
and notice paths are in `vendor/JUCE/LICENSE.md`. The Windows targets used here include
JUCE's VST3 SDK, graphics, font-shaping, image, ZIP, and audio support dependencies as
applicable to the selected modules.

## Steinberg VST3 SDK

The VST3 SDK bundled by JUCE is available under the Steinberg VST3 License or GPLv3.
PHOQER uses the GPLv3-compatible option alongside AGPLv3. Its license texts are retained
under `vendor/JUCE/modules/juce_audio_processors_headless/format_types/VST3_SDK/`.

VST is a trademark of Steinberg Media Technologies GmbH, registered in Europe and other
countries. Compatibility wording does not imply endorsement.

## Monocypher

Monocypher 4.0.2 (https://monocypher.org) checks the signature of KYRAX's unlock. It is available
under a BSD 2-Clause license or CC0; its license is in `Source/ThirdParty/monocypher/LICENCE.md`.

## Freedoom

A few small pictures on the TV in the POOL room are made from the artwork of the
Freedoom project (https://freedoom.github.io), provided under a BSD 3-Clause license.
Its notice is retained in `LICENSES/Freedoom.txt`.

## Roboto

The embedded Roboto Regular font is provided under Apache License 2.0. Its upstream
license and notice are retained in `LICENSES/Apache-2.0.txt` and
`LICENSES/Roboto-NOTICE.txt`.

## Silkscreen and Press Start 2P

PHOQER's editor embeds the Silkscreen Regular/Bold and Press Start 2P fonts, provided
under the SIL Open Font License 1.1. Their copyright lines and full license texts are
retained in `resources/ui/Fonts/OFL-Silkscreen.txt` and
`resources/ui/Fonts/OFL-PressStart2P.txt`, and copied next to the built plugin.

## Distribution

Binary distributions must include the PHOQER AGPL license, this notice, and all notices
required by the corresponding JUCE and embedded third-party source. Source distributions
must keep the pinned JUCE source and its notices intact. No third-party component is
relicensed as PHOQER-owned material.
