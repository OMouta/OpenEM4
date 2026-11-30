# Reference editions and source inventory

T01, 30 November 2026. Use **English Steam Deluxe** for local asset and script comparisons. It is the only EM4 installation identified in the supplied Steam library. Prior session logs establish that Deluxe has run on this machine. A fresh launch of the exact current executable remains unverified.

## Editions

| Candidate | Reference available | Scope |
|---|---|---|
| Steam Deluxe, English | Installed. App 757210, build 2745187, English manifest and language directory. Current executable SHA-256 begins `58be708110c4ff07`. | Use for local reads now. Record executable hash and tweak profile for a gameplay baseline because the installation contains a different backup executable. [Full fingerprint and prior-session evidence](OpenEM4-Local-Installation-Study.md) |
| Steam Deluxe, German and Spanish | Listed by Sixteen Tons on Steam. Neither locale was present in the inspected language directory. | Speech, translated commands, bonus missions and locale fallback remain untested. [Publisher listing](https://store.steampowered.com/app/757210/) |
| European standard retail | German retail manual available. No corresponding installation identified. | Retail patch level, files and execution remain unverified. French and other regional builds need their own reference records. |
| Deluxe retail | No retail installation identified. | Keep separate from Steam Deluxe until files, bonus content and behaviour can be compared. |
| North American 911: First Responders, retail and Steam | No reference installation identified for either. Public Steam EULA exists for app 323610. | Track the two distributions separately. The Steam EULA names Atari and contains inconsistent product wording. [Steam EULA](https://store.steampowered.com/eula/323610_eula_0) |

## Game and mod sources

| Source and publisher | Reference use | Public test material |
|---|---|---|
| Steam Deluxe game and editor, Sixteen Tons Entertainment | The supplied tree contains the executable, Editor Manual.pdf and English credits. The publisher lists an included level editor. No standalone base-game EULA was located by filename in the inspected installation, and a Deluxe-specific Steam EULA could not be verified. Purchase-time terms remain unknown. | Independently authored assertions and synthetic inputs. Keep original binaries, scripts, manuals and assets local. |
| German player manual and editor guide, EM4 publications available through a third-party mirror | Consult the player manual for historical retail terms and credits, and the editor guide for observable authoring behaviour. Those historical terms have not been verified for Steam Deluxe. [Player manual](https://www.mogelpower.de/manuals/Emergency_4_Handbuch.pdf) · [Editor guide](https://www.mogelpower.de/manuals/Emergency_4_Editor_Anleitung.pdf) | Cite sections and write original examples. No PDF or copied examples in fixtures. |
| LA Mod team and community mod authors | Installed LA 2.1 manual and public guide document dispatch, stations and medical gameplay. Both South Central trees and Beaverhead include inherited LA documentation and component readmes. Montana includes separate model and siren credits. [LA guide](https://losangelesmod.com/Los_Angeles_Mod_v2-1_manual.pdf) · [CSP-IRG guide, documentation only](https://csp-irg.fr/telechargement/Manuel_CSP-IRG.pdf) | Use independently authored scenarios. No general redistribution grant for these mod trees was established. |
| Individual contributors to South Central | The license.txt under Readme & Credits identifies **TRYFIELD's runway lights** as CC BY 4.0 and requires attribution. The LASD vehicle directory carries separate EM4Resource model terms restricting redistribution. Scope each notice to the named work. | Use synthetic models for public tests. The runway-light notice cannot clear a vehicle, texture dependency or entire mod. |
| EmergencyX and EM4Resource | EmergencyX documents E4P and publishes its reader under GPL-3.0-or-later. EM4Resource provides a community SDK index. Use these as references for independently written format and scripting tests. [Parser manifest](https://gitlab.com/emergencyx/em4/e4p/-/raw/master/package.json) · [SDK reference](https://github.com/em4resource/EM4-Modding-Encyclopedia/blob/main/docs/sdk-reference.md) | Generate minimal trees and scripts locally from original test definitions. Treat third-party example files separately from the parser's licence. |

## Dependency sources

The [technical report, section 8](OpenEM4-Technical-Research.md#8-technology-decision-matrix) links the upstream maintainers and sampled releases; [the spec, section 14](spec.md#14-technology-stack) identifies the selected stack. These are main-project licence identifications. Exact bundled components and notices belong to the revision actually integrated.

| Upstream projects | Terms identified | Use in public tests |
|---|---|---|
| SDL, SDL_shadercross, Recast & Detour | zlib | Build or link the libraries with their notices; use authored shaders, geometry and routing cases. Account separately for shader compiler dependencies. |
| Flecs, EnTT, Jolt Physics, Dear ImGui | MIT | Use library APIs with authored scenes; retain applicable notices in distributed copies. |
| miniaudio | Public domain or MIT No Attribution | Use authored or generated audio; track any optional decoder separately. |
| zlib | zlib | Inflate packed models. Compile only the inflate sources and ship the licence text; test with authored streams. |
| Catch2 | Boost Software License 1.0 | Run and distribute independently authored tests under the applicable dependency terms. |
| Tracy, CMake; Ninja | BSD-3-Clause for Tracy and CMake; Apache-2.0 for Ninja | Instrument or build public tests. Record the tools used; preserve applicable terms when bundling them. |
| Apple Xcode/Metal tools, Microsoft PIX, GitHub Actions | Vendor tools and hosted service under their respective terms | Use native tooling and CI for authored workloads. The project does not need to redistribute profiler binaries, SDKs or hosted runner images for these tests. |

C++23 and HLSL identify languages. The custom scheduler, EM4 script runtime and game-specific routing are project code. Public fixtures can cover the same behaviours as local game files using invented names, dimensions, geometry and action sequences.
