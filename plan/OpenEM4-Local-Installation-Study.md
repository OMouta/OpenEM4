# OpenEM4 local installation study

30 November 2026 · Steam Deluxe, English · Supplemental evidence for [the feasibility report](OpenEM4-Technical-Research.md)

## Findings that change the implementation plan

1. **Read the ground-texture reference stored in each map.** In the installed LA Mod, freeplay.e4m names lamod_freeplay.eft and three separate missions name campaign.eft. A same-basename importer would pick the wrong terrain or report a missing file.
2. **The installed ambulance is a usable first importer fixture.** Its prototype points to the model, the model decodes with a bounded zlib operation, and its single surface names a DDS that exists. This chain was followed on disk. Rendering, transforms and material fidelity remain untested.
3. **Keep prototype structure and gameplay meaning as separate gates.** A reader implementing the published E4P tree consumed all bytes of 100 base and 100 LA prototypes. It did not need an edition-specific exception in that sample. Correctly parsing an attribute does not establish what the simulation does with its value.
4. **Keep packed scripts out of the mesh-decoder success count.** All 24 base .pscript files have the same first four bytes as the 3,866 base V3Os. None passed the strict, single-stream zlib test that succeeded on the ambulance. Treat the shared prefix as a container clue. Do not reject these mission files as corrupt on this evidence.

## Reference installation and run evidence

Inspected the existing Steam manifest, PE metadata, file trees and logs under the user-supplied EMERGENCY 4 Deluxe installation. The manifest reports app 757210, build 2745187 and English. Data/Lang contains en. The root also contains a tweak launcher, hook and log directories, and two different executables. The manifest identifies the Steam build associated with the directory; it cannot certify the current bytes as pristine.

| File | Size, bytes | PE evidence | SHA-256 |
|---|---:|---|---|
| Em4.exe | 6,930,432 | x86, PE32, large-address-aware | 58be708110c4ff07f59833a040726e4a9f6cb2b804f8e14040b06cde1893b536 |
| Em4_backup.exe | 7,080,080 | x86, PE32, large-address-aware flag clear | dc33176d003e6d88106504eb28c82ec2f3928295399ae8f55b6eee9d81b9a879 |
| vision71.dll | 1,380,352 | x86, PE32 | 9fa6d6735228a672fd3633bf3de495adaded72709fb16ebc53f274af968bfd43 |

The two executables differ in length. Flipping the address-aware flag alone cannot explain that difference. Neither the backup filename nor the log establishes which hash Valve originally supplied. A copy that `tools/fetch_game.py` fetched from Steam on the M5 Air does: manifests 1900766426383779672, 863805378663140930 and 4864045482597000955 of depots 757211, 757212 and 757214 hold an `Em4.exe` of 7,080,080 bytes with SHA-256 `dc33176d003e6d88106504eb28c82ec2f3928295399ae8f55b6eee9d81b9a879`, the hash of `Em4_backup.exe`, and a `vision71.dll` with the hash above. The 6,930,432-byte `Em4.exe` is not what those manifests hold. A performance baseline should record the executable hash and enabled tweaks.

An existing game log reports Vision PC-4, 7, 28, 0 and initialization of OpenGL on an NVIDIA GeForce RTX 4060, with driver string 4.6.0 NVIDIA 616.92. A separate EngineProbe log dated 27 September 2026 records WGL context creation. This resolves the renderer question for recorded local operation. Neither log binds the session to an executable hash. The data does not establish GPU utilization, performance, or a successful run of the current executable today.

## Installed content

Recursive regular-file counts, grouped by case-insensitive extension. “Scripts” counts .script only. Counts describe directories as found and include nested copies.

| Root | All files | E4P | V3O | E4M | EFT | Scripts |
|---|---:|---:|---:|---:|---:|---:|
| Data | 16,209 | 4,295 | 3,866 | 29 | 29 | 134 |
| Beaverhead County Modification V1.5 | 14,129 | 2,659 | 2,878 | 3 | 2 | 154 |
| LA - South Central | 11,358 | 2,619 | 2,492 | 3 | 2 | 110 |
| LA - South Central - Copy | 11,358 | 2,619 | 2,492 | 3 | 2 | 110 |
| Los Angeles Mod v2.1 | 4,066 | 818 | 800 | 18 | 6 | 117 |
| Montana Mod 2.5 Public | 6,013 | 1,413 | 1,312 | 2 | 1 | 116 |

No .dll or .asi file occurred under those six content roots. The installation has external tweak components elsewhere. Equal counts do not establish that the two South Central directories are identical. For benchmark selection, LA is the scripting and terrain-resolution case; Beaverhead is a better local candidate for testing high asset count. Neither has been timed.

Other base content includes 4,809 DDS, 1,083 WAV, 635 SMU, 484 XML, 361 MPG, 203 TGA, 178 VMO, 31 OGG and 24 PSCRIPT files. All 178 VMO files begin with VMOT. Of 635 SMU files, 454 returned zero bytes on the header read. File existence alone is a poor validity check. Data/Save contains campaign progress and freeplay high-score XML plus a 12-byte score.sav. That file is insufficient evidence for a full mission save schema.

## Prototype and vehicle experiments

**E4P.** Sort each root's E4P paths. For a population of size N choose zero-based indices floor(j × N / 100), j = 0 through 99. Read the length-prefixed UTF-16LE path, validate the root marker, and descend through named elements, their children and typed attributes. Check every string length, limit recursion and require exact end-of-file. All 200 inputs passed. This is a deterministic spread across the path list, not a random sample or proof of support for every attribute type. [EmergencyX structural specification](https://gitlab.com/emergencyx/em4/e4p/-/raw/master/emergency4_prototype.ksy)

**Vehicle dependency chain.** Data/Prototypes/Vehicles/Ambulance/itw.e4p contains the logical reference mod:Models/Vehicles/Ambulance/itw.V3O. That file exists under Data. For this model a zlib stream beginning at byte offset 20 inflated under a 16 MiB cap. The 21,145-byte file yielded 131,982 bytes, matching the little-endian 32-bit value at offset 8. The resulting text contains one SRF, 1,183 D and 876 P records, with one each of BOX, N and CBOX. The texture name resolves in the same directory to itw_normal.dds, whose DDS header describes a 256×256 DXT1 surface. Do not infer a normal-map shader from the filename. The same directory contains separate door and wheel meshes. Attachment and rotation conventions still need a visual reference.

**Coverage boundary.** The four-byte packed signature was checked across every base V3O. Only the ITW mesh was inflated in the successful mesh test. Strict inflation at offset 20, capped at 4 MiB of output, failed on all 24 PSCRIPT inputs. The test did not distinguish alternate framing, incomplete streams, additional fields or a decoder-specific end condition. Data/Scripts/Game/Mission contains 25 .script files alongside those 24 .pscript files. Their runtime preference and semantic relationship remain open.

## Map references and the virtual filesystem

All 29 base maps begin with EM3M; the base Maps directory has an EFT of matching basename for each. **That naming pattern breaks in mods.** For the 14 E4M files directly in LA's Maps directory, scanning for readable logical EFT paths found one per file. The LA tree has 18 E4Ms recursively; this experiment concerned the 14 top-level ones.

| Map(s) | Embedded mod:Maps/ target | Physical location observed |
|---|---|---|
| dfreeplay | dfreeplay.eft | Both mod and base |
| freeplay | lamod_freeplay.eft | Mod only |
| lamod01, lamod02, lamod08 | campaign.eft | Base only |
| lamod03, lamod07, lamod09, lamod10 | m03.eft, m13.eft, m06.eft, m11.eft respectively | Base only |
| lamod04, lamod05, lamod06 | Their respective same-name EFT | Mod only |
| m13, multiplayer | Their respective same-name EFT | Base only |

Nine of the fourteen references resolve to files present only under Data, four only under the mod and one under both. A literal “mod directory only” policy cannot load all referenced terrain. For the ambiguous dfreeplay case, a controlled original-engine observation is still needed to prove precedence. A text scan identifies the references but does not locate a version-stable serialized field. Implement the actual map record before relying on the relationship for arbitrary maps.

## Script compatibility and precedence

Counted case-sensitive substrings in .script files after removing apparent C/C++ comments with a text filter. This measures files containing a token; it is neither a parser nor a count of executed calls.

| Files containing token | Data (134) | LA Mod (117) |
|---|---:|---:|
| CommandScript / MissionScript | 103 / 25 | 84 / 10 |
| CheckTarget / PushActions | 103 / 103 | 102 / 102 |
| ACTION_NEWLIST / ACTION_APPEND / ACTION_INSERT | 118 / 78 / 10 | 99 / 85 / 4 |
| GameObjectList / ActionList | 34 / 0 | 43 / 0 |
| ScriptSerializer | 23 | 11 |
| mod: / base: | 19 / 5 | 67 / 0 |

Under Scripts/Game the LA and base trees share 48 case-normalized relative filenames; only one shared file was byte-identical. An importer that flattens both trees in unspecified order risks silently substituting a different command. Move, heal and extinguish scripts exist in both. Run one of those commands with the mod active and record callback and queue outcomes before implementing script lookup precedence.

## What the recorded IO can establish

The existing EngineProbe.fileio.csv is 156,064,674 bytes. A streaming pass recognized 304,077 open records under the installation and successful opens inside all five mod directories. The trace can include discovery and multiple API layers reporting the same open. These are neither unique assets loaded nor physical disk reads. A narrow test for a failed mod open with Windows error 2 or 3 followed by a successful base open of the same relative path within 100 recorded tick units found zero candidates. That rule provides no confirmation of search order. Pre-indexed file lookup, other API/error paths and gaps in capture remain possible.

## Acceptance tests supported by this installation

- **Importer:** load the ITW prototype through its logical path, independently verify the model record counts and DXT1 dimensions, then compare the rendered chassis, doors and wheel pivots to an ordinary game/editor view.
- **Map loader:** resolve LA freeplay's distinct texture name and the shared campaign terrain used by LA missions 01, 02 and 08. Verify which texture the original selects when both mounts supply dfreeplay.eft.
- **Scripting:** observe a command replaced by LA and a mission with both script representations. Separate loader selection, successful parsing and correct action execution in the results.
- **Performance:** establish which executable and tweak profile ran, name the map and mod, then collect frame intervals. Historical file opens and static asset counts supply no frame-time baseline.

All experiments here read existing files. The original game and editor were not launched, and no game data, decoded assets, scripts, saves or raw traces are included in this report.
