# OpenEM4 development tasks

Work from [the product specification](spec.md). The [research brief](OpenEM4-Research-Brief.md) defines the questions, the [technical report](OpenEM4-Technical-Research.md) covers public evidence, and the [local installation study](OpenEM4-Local-Installation-Study.md) records what was actually inspected. The order below follows dependencies. Section numbers refer to the spec.

**Start here:** use the existing Steam Deluxe evidence in T00. Use the T01 reference inventory for T02 native builds and T03 Windows baseline work. The first playable-content work is T04–T05. Start the script investigation in T06 alongside it. A working model viewer alone tells us little about whether a mission will run.

Check off an item when its stated outcome has evidence. For an original-game observation, record edition, executable hash, mod/profile, setup, action, expected and observed result, and repeatability. For an engine result, also record revision, platform and test command or replay. Keep proprietary inputs local. If a result varies, record the range and what remains unexplained.

## T00. Carry forward established evidence · Spec sections 1, 5, 6

- [x] Identify the local reference installation. English Steam Deluxe, app 757210, manifest build 2745187. The current x86 executable and backup differ. Historical local logs identify OpenGL and Vision PC-4, 7, 28, 0. See the local study for hashes and attribution limits.
- [x] Establish a real asset chain. The ITW prototype references a packed V3O with 1,183 D and 876 P records and a 256 × 256 DXT1 surface. A structural E4P reader consumed 200 sampled prototypes across base and LA Mod.
- [x] Establish a mod lookup case. Nine of fourteen top-level LA maps reference ground textures found only under Data. One references a texture present under both roots. The winning root in that case remains open.
- [x] Establish the first scripting questions. Local scripts use five queue insertion modes, not the three first recorded here. All 24 base PSCRIPT inputs failed the strict inflation test that decoded the ITW mesh. They failed only because each stream ends without its final block, as in 130 base models; all 36 PSCRIPT files inflate to their declared size and hold the engine's rewrite of the mission script beside them ([script inventory](OpenEM4-Script-Inventory.md)). Runtime selection between paired script representations remains open.

These checks establish historical observations. Native rendering, command execution, mission parity and performance are still unverified.

## T01. Identify reference editions and sources · Spec sections 1–5, 17

Evidence: [reference editions and source inventory](OpenEM4-Reference-Inventory.md).

- [x] Inventory the terms supplied with each available edition, public manuals, editor, mod documentation and candidate dependencies. For each source, record who published it, the permitted use and what may enter public tests. Track missing retail, 911 and localized references separately.
- [x] List candidate editions and identify which have a working reference installation.

## T02. Bring up both native builds · Spec sections 3, 7, 14–16

**Partial, Windows verified.** Local x64 Release build used MSVC 19.50.35727, Windows SDK 10.0.26100.0, CMake 4.3.0 and Ninja 1.13.2. SDL 3.4.20 (zlib) and Catch2 3.16.1 (Boost Software License 1.0) are pinned in CMake. The local offline compiler was SDL_shadercross (zlib) revision `1ff05bec573988a98ef9e0260b4da44f512b8367`. Catch2 passed. D3D12 readback confirmed the clear background and all four authored texture colors at 128×128 and 256×128. The hidden window resized to a 640×360 drawable. A dummy video driver produced a presentation diagnostic and exit code 1.

The [native workflow](../.github/workflows/native.yml) builds and tests on hosted Windows x64 and macOS ARM64 runners using authored content. [Run 46352425635](https://github.com/OMouta/OpenEM4/actions/runs/46352425635) at `f153902` passed on both: MSVC 19.52.37029 with Windows SDK 10.0.26100.0 on image windows-2025-vs2026 20261123.321.1, and AppleClang 17.0.0.17000013 on macos-15-arm64 20261123.0558.1 (Darwin 24.6.0) with deployment target 15.0. The log does not print the macOS SDK version. The Windows job generates the MSL that the macOS job builds with. The workflow has read-only repository permission and uses no secrets or game paths. Physical Metal readback and non-unit display-scale testing remain outstanding.

- [ ] Configure C++23 with CMake and Ninja on Windows x86-64/MSVC and macOS ARM64/Apple Clang. Record actual compiler, SDK and deployment target. Build a player executable and a Catch2 test executable from a clean checkout.
- [ ] Initialize SDL3 window/input and SDL3 GPU. Compile an authored HLSL shader offline with SDL ShaderCross. Draw the same synthetic textured triangle through D3D12 and Metal. Exercise resize, high DPI and startup on an unsupported device.
- [x] Run native builds and synthetic tests in GitHub Actions without a game installation. Record dependency revisions and notices as each library enters a build. Keep game paths, signing credentials and downloaded proprietary assets outside PR jobs.

## T03. Record original behaviour and baseline costs · Spec sections 3, 5, 9, 11–12

Requires a lawful working reference. Begin before optimizing the replacement.

Partial evidence: [Windows reference machine, scenario definitions and first mission capture](OpenEM4-Windows-Baseline.md). Mission 01 loaded and memory sampling succeeded. Three further runs recorded foreground frame intervals and two warm-cache mission loads. One run timed the same dispatch at game speeds 1 and 2. Run-to-run spread, a cold launch, exact two-speed outcomes and long-session stability remain open.

- [ ] Record actual Windows CPU, GPU, memory, OS, driver, executable hash, enabled tweaks, profile, game speed, display mode and physical resolution. Identify the M5 Air configuration and access to an older Apple Silicon machine and a Windows integrated GPU.
- [x] Define repeatable reference scenarios: dispatch and return, patient treatment and transport, interrupted movement, a spreading fire, a freeplay incident and a mod reload. Record start conditions, player actions, visible outcomes and timing precision. Use ordinary play or editor-authored cases.
- [ ] Measure original Windows frame intervals, time to playable state, process memory and long-session stability. Separate cold import, warm application cache and OS cache state. Repeat runs to estimate variance. Mark unavailable internal counters as missing.
- [ ] Capture a mission run at two game speeds or display rates. Establish which observations can be compared exactly, which require timing windows and which vary across original runs. Preserve a reference record another tester can repeat.

## T04. Resolve and read original content · Spec sections 4–6, 15

Requires T00 and T02 for implementation.

**Partial, Windows verified.** `src/content` reads binary E4P trees and V3O models, packed or plain text, with their vertex animation and skeletal bones. From a logical prototype path it loads the model named by `ModelName` and the header of each texture its surfaces name, searching the content roots in the order given. Inflate comes from zlib 1.4 (zlib licence), revision `99623ef7097352da7993ba614161fd6a311e046e`. `ctest --preset native` passes on authored fixtures with MSVC 19.50. With `OPENEM4_GAME_DATA` set to the Steam Deluxe Data directory, the same test binary loads `mod:Prototypes/Vehicles/Ambulance/itw.e4p` and reproduces 1 surface, 1,183 vertices, 876 triangles and a 256×256 DXT1 texture. The macOS build has not run.

A one-off local run of both readers over the installed content:

| Root | E4P read | V3O decoded |
|---|---:|---:|
| Data | 4,293 of 4,295 | 3,862 of 3,866 |
| Los Angeles Mod v2.1 | 818 of 818 | 799 of 800 |
| Beaverhead County Modification V1.5 | 2,659 of 2,659 | 2,870 of 2,878 |
| Montana Mod 2.5 Public | 1,413 of 1,413 | 1,311 of 1,312 |
| LA - South Central | 2,619 of 2,619 | 2,486 of 2,492 |

Signatures and sizes of every file kind, the model variants, the skeletal records and their `.vmo` animation files, and the prototype vocabulary are in [the format inventory](OpenEM4-Format-Inventory.md).

- The 22 files still rejected, by cause: 2 XML prototypes; 6 packed models whose stream stops short of its declared size and 1 plain-text copy of one of them cut off mid-record; 7 DDS images under `.v3o`; 2 copies of a text model with 8 non-text bytes where `[VNUM=1.` belongs; 2 copies with stray bytes before the first header; 1 model with a damaged `CBOX` line; 1 that declares 21 surfaces and holds 2.
- Later: four of those packed models, three in Data and one in LA - South Central, hold a whole number of 65,536-byte pieces of compressed data and end inside their animation frames, which come last. They now load without the frame the end falls in. What the original does with that frame is not known. A model that ends early anywhere else is still rejected. The count of 22 is from before this.
- The two unread base prototypes, PersonPhysics and PersonChildPhysics, are UTF-16 XML text under the `.e4p` extension.
- Vertex animation is read and kept as stored: each `M` record names a frame and the `A` records under it list changed vertices. The positions are offsets from the base vertex: in 223 of the 225 base models with frames, adding them keeps the distances between vertices closer to the base model's than using them in its place, and 99% of base frame positions at vertices more than 10 units from the origin lie closer to zero than to their vertex. Mods often declare a frame count their frames do not match, so the count is not checked.
- 173 base models are skeletal. Their bones and blended vertices are kept as stored, with vertices in bone space; T05 poses them. Three more base models are cut short inside their animation data. One has stray bytes before its first header.
- 130 base packed models, and most of LA Mod's, end without the final deflate block and checksum. The decoder accepts a stream that inflates to exactly the declared size. All 3,866 base models share one 20-byte packed header layout.
- Most mod models are plain text, some without count headers. The decoder reads the mod variants with vertex records of 11 values, surface records of 17, polygon records of 19, animation records of 8 and 12, and empty integer fields. The file starting `c4 20 94 02` is not a second container but a text model whose first 8 bytes were overwritten.
- 755 mod `.dds` files (LA 417, BH 45, MT 2, SC 291) are DDS images in the packed container the models use, and each stops without the final deflate block and checksum. `load_prototype` and the viewer read them through it. With the mod then Data as roots, 6,955 of the mods' 7,509 prototypes load, up from 5,730; LA Mod's go from 104 to 805 of 818. Of the 554 that still fail, 455 name a model in neither root, 76 name a particle effect without a prefix, 15 name no model and 8 name a damaged model.
- 13 mod models name a texture with bytes above 127, 0xFC or 0xE4. Read as Windows-1252, each names a file beside the model. Model text has no established encoding, so such a name is not looked for and the surface has no texture. Before, building a path from such a name threw an exception other than `content::Error` on Windows, which stopped SC's School Building 4 prototype and any map viewer that placed it.
- In the ITW model the BOX record equals the vertex bounds divided by 100 and rounded outward, so its positions are hundredths of a unit. Normals have length 256. Other field units are open.
- Still needed for the inventory checkbox: editor output compared after changing one property at a time, for the fields the inventory lists. That needs the running editor.

Maps and terrain, same build. The readers take content roots in a caller-chosen order and use the first root that holds a file, except that `base:` names use only the last root. With `OPENEM4_LA_MOD` also set and the order mod then Data, LA freeplay resolves `lamod_freeplay.eft` in the mod, and lamod01, lamod02 and lamod08 resolve `campaign.eft` in Data.

- EFT: a 16-byte header with the tile columns and rows, a 16×16 lookup table, then the tiles in row order. Each tile is 512×512 DXT1 without mipmaps. In all 40 installed files the size matches exactly and the table centres the grid and repeats it. A low-resolution local render of m01 shows roads continuous across tiles.
- E4M: `EM3M`, version 259, then revision 291 in 23 installed maps and 292 in 31, which adds one byte. A 513×513 grid of 16-bit heights follows in every map, then the terrain's logical path in ASCII, two outlines, the object count and a table of prototype paths. Both outlines are closed in every map, and in 50 of the 54 the second lies inside the first, usually about 354 units in. The manual's map and camera bounds would fit; nothing shows which is which.
- `default.e4m` is version 258 revision 261: the same header, a 513×513 grid filled with 20000 and the terrain name `base:/maps/default/default.eft`, then 52 bytes, all zero but a 12 and a 1. It has none of the outlines, light texture, byte grid or closing data of revisions 291 and 292, and one file is not enough to place its fields, so it is still not read.
- Placed objects follow the table, one record each with no length prefix. Every record starts the same way: type, ID, name, bounds, category, prototype path, position, a nine-value rotation, attached object IDs, an animation name and a list of command names. Data specific to the type follows, with its own version number: none for plain objects (type 2), houses (4) and open-house parts (8192), route names for vehicles (8), and two names and one of five behaviour blocks for persons (16). The reader returns the fields with a known meaning and skips the rest by its measured shape. It reads all 219,193 objects in the 54 supported maps. In mission 01 every object's prototype appears in the map's prototype table.
- The first name in vehicle and person data is the path the object follows: a path on the same map in 3,630 of the 3,662 cases where it is set, and the other 32 name paths their map does not hold. A vehicle's third name is another object on the map in all 669 cases where it is set. The text in person behaviours 1, 2 and 5 is a message group name in 430 of the 446 cases where it is set.
- Text in a map is length-prefixed and followed by a zero terminator that the length does not count, two bytes for UTF-16 and one for ASCII.
- When a mod and Data both hold a file, the original loaded the mod's. The existing EngineProbe file trace of 27 September 2026 covers a LA - South Central freeplay session, where both roots hold `freeplay.e4m` and `freeplay.eft`. For each, the game opened the mod's copy and read 20 bytes, did the same with Data's copy, then reopened the mod's copy and read it. It read nothing more from Data's. That trace is not tied to an executable hash, and LA Mod's own `dfreeplay.eft` case has not been observed. The two `dfreeplay.eft` files differ visibly, so one look at LA Mod's Deluxe freeplay would confirm it.
- The same trace shows the terrain being streamed: 5,740 reads of exactly one 131,072-byte tile each, from a file left open until exit.
- Map coordinates against the terrain: one texel covers 4 map units, +Y points up the image, and the origin is the centre of the 16×16 tile square that the EFT's lookup table describes. A search over scale, offset and all eight orientations, scored by plants landing on vegetation-coloured texels and vehicles and street furniture on grey ones, picked this mapping on m01, m15 and m03. It predicted the origin texel exactly on m15 (8×6 tiles) and within the 16-texel search step on m03 (11×8). An overlay of m01's objects shows plants tracing the grass plots, fences on plot borders, cars in parking bays and the church on the plaza. `EftLayout::tile_bounds` holds the rule.
- Height grid: sample (column, row) sits at x = -16384 + 64·column and y = 16384 - 64·row, so the grid covers the whole 16×16 tile square, and the ground there is at z = height / 16 - 2032. That formula gives exactly -782 for the value 20000 that fills mission 01's flat ground, which is the z of its ground-level objects. Fitting object z against the height under each object on d02, m14 and m07 gave correlations of 0.992, 0.963 and 0.999 for this layout, with slopes of 0.0625, 0.0572 and 0.0624. Other layouts scored 0.77 or less on d02 and m14. `E4mMap::ground_point` holds the rule.
- After the placed objects come the parts below, in this order, and the reader consumes all 54 supported maps to their last byte. Revisions 291 and 292 do not differ here. Most parts are lists: a count, then records that start like an object record (version 0x103, a type, an ID, a name and bounds) followed by their own version number. An outline is a point list, a closed byte followed by three filler bytes (0xFF or 0xA0), and bounds. Type numbers rise from part to part, except that paths (256) come before fire objects (128). Names were checked against the scripts of missions m01 to m20 (`Scripts/Game/Mission/<n>.script`) and against Data's files; base means the 28 maps in Data.

| Part | Records | Evidence for the meaning | Returned |
|---|---:|---|---|
| Water bodies (32) | 274 | Effect names such as `Liquid4` and `River2` are shaders in Data's shader.vsf. Mission 20 activates `s2_liquid`. | name, outline, effect |
| Virtual objects (64) | 5,262 | Every terrain name is in Specs/terrain.xml. Mission 11 collects obstacles on `area roof`. | name, outline, terrain, height |
| Paths (256) | 1,516 | 79 of the 322 names in m01 to m20 appear in their scripts, for example `PathList("run_worker01")`. Speed has a median of 7 (quartiles 6 and 8) on paths vehicles follow and 2.0 (1.9 and 2.0) on those persons follow; the manual gives 6 to 9 and 1.7 to 2.0. | name, points, mode, lane offsets, speed, delete at end |
| Fire objects (128) | 66 | All 64 base materials are in Specs/materials.xml and all 69 effect names are files in Emitters. | name, position, material; since T08 item 4 the inner and outer radius |
| Two lists | 0 | Empty in every map. | rejected unless empty |
| Triggers (2048) | 414 | 60 of the 70 names in m01 to m20 appear in their scripts, for example `target_church` in mission 1's `OnTrigger`. Before the outline each holds a height, the kinds of object that enter it and a name of objects that do, which the reader skips (T08). | name, outline |
| Streets (4096) | 1,287 | Montana names its 38 after roads; paths that civilian vehicles follow run along them. See T08. | name, points, lane offsets, water |
| Spawn points (16384) | 802 | The first name is empty or a path on the same map in all 802. All 2,062 base prototype paths exist. | name, vehicles or persons, path, prototypes, speed |
| Map properties | 54 | Hours below 24, minutes and seconds below 60. The texture is a time gradient, the manual's light texture; all 28 base ones exist. | time of day, entry and exit points, light texture |
| Detail polygons (32768) | 683 | 399 of 402 base textures are in Textures/Detailpoly. | name, outline, texture |
| Waiting points (65536) | 839 | Mission 20 calls `Game::ActivateWaitingPoint("boatpoint")`, and m20 holds one named so. Every position lies in its record's bounds. | name, position, type, probability, catchment radius |
| Ambient sounds (131072) | 602 | Mission 1 calls `Game::SetAmbientSoundVolumeByName("rain")`, and m01's `rain` plays `Rain02.wav`. | name, outline, sound |
| Camera locations | 93 | 46 of the 55 names in m01 to m20 appear in their scripts, for example `Camera::StartTransition("cs0")`. | name, position |
| Message groups | 105 | 205 of 206 base message IDs are in Lang/en/talk.xml. Mission 1 calls `SetDefaultMessageGroup("2")`. | name, messages, default group |
| Bridge points (262144) | 5 | Only m08, m13, m14 and two LA Mod maps built on m13 hold one. The m08 and m13 scripts mention a pontoon bridge, the manual's use for these points. | position |
| Stopping points (524288) | 31 | Names such as `Busstop 5_2` and `Bus Airport 2`, the manual's stops for buses and taxis. | name, outline, kind, path |
| Point lists | 54 | None. | skipped |
| Decals (1048576) | 15,346 | All 7,645 base texture paths exist under Textures/Decals. | texture, position |
| Closing data | 54 | None. | skipped |

- Path modes are 0 to 3, and 2 exactly when the outline is closed. A path has one value per segment, with a closing segment only when closed. Lines have one value per pair of consecutive points even in the one closed line. Only 2 of their 2,564 ends meet another line's end. Later, T08: the modes are the manual's Forward, Backward, Loop and PingPong, the values are lane offsets, and the lines are its streets, whose ends meet other streets along their segments.
- Still open: the number that ends each entry and exit point (T08); the point lists, two points and three routes in coordinates other than map units, which start near (366, 128) in most missions and would fit the manual's travel map; 24 values that are zero in every freeplay and multiplayer map, of which the 20th equals the mission's budget in Specs/campaign.xml for 14 of 18 missions, so the manual's scoring table and budget would fit; 21 bytes of settings; a 256×256 byte grid of 0xFF, 0xFE and 0xFD, with 1 and 2 also in the bridge maps; and the closing records and named places, where `base` is number 2 in all eight maps that list places. Bridge points start with their version and no map has two, so whether that version belongs to the record or the list is open.
- An authored 3×2 tile grid over a 17×17 height grid with a different height at every sample ties `tile_bounds`, `ground_point` and the tile mesh together. The earlier mesh fixture had one tile row and passed with the tile rows reversed; the new one fails on that and on a reversed height row order.
- Still needed for the item's checkbox: the original's winner for LA Mod's `dfreeplay.eft`, which needs the running game.

Path resolution, same build. `trace_logical` returns each root's candidate for a logical name in search order, whether it exists, and the first that does. A miss names every candidate tried, and `openem4 --resolve <logical> --root <dir>...` prints the same list. The resolver accepts `mod:` and `base:`, either slash, and skips empty parts. It looks for a `base:` name in the last root only. It rejects other prefixes, unprefixed names, and `.`, `..` or `:` parts.

A one-off local inventory read the references stored in Data and the four mods. It covered E4P string attributes that name files, E4M terrain and prototype tables, V3O surface textures, and quoted strings and element text in XML, script and other text files. That gave 305,471 references plus 19,393 texture names.

- Prefixes: `mod:` 131,411, `base:` 1,804, `lang:` 31, none 172,225. All `lang:` names are in Data's Specs/metastrings.xml. Almost every unprefixed name is an E4P light or decal texture (`texture`, `coronatex`, `lightmap`, `polylightmap`, `smuttex`, `DirtSpotTexture`), which are always bare names. E4P attributes that name other files (`ModelName`, `Filename`, `Emitter`, `FileRef`, `Driver`, `Wreck`, `FullBurnedModelName`, `HalfBurnedModelName`) and E4M prototype tables always use `mod:`. Data's default.e4m and Montana's freeplay.e4m name their terrain `base:/maps/default/default.eft`. Montana's freeplay map now loads.
- No reference contains a backslash. 1,894 start with a slash after the prefix, including every E4P `Emitter` value. One doubled slash occurs, in an E4P's stored own path. 89 references, all in scripts and Data's Specs/protoprecache.xml, are relative paths with a directory and no prefix.
- 2,210 references differ in case from the file they name: 248 E4P, 3 E4M, 809 V3O textures, 655 script and 495 XML. Each mod holds 43 to 59 files and 18 to 20 directories that Data holds under different case, such as `Ui` and `UI`. The default filesystems of Windows and macOS ignore case, so these resolve and the resolver does no case folding of its own. They would fail on a case-sensitive volume.
- The table resolves each mod's `mod:` references mod first, then Data, leaving out E4P stored own paths. Of Data's own 37,241, 422 resolve nowhere.

| Mod | Mod only | Data only | Both | Neither |
|---|---:|---:|---:|---:|
| Los Angeles Mod v2.1 | 4,819 | 27,476 | 2,292 | 211 |
| Beaverhead County Modification V1.5 | 9,119 | 6,593 | 2,620 | 1,204 |
| Montana Mod 2.5 Public | 5,069 | 3,710 | 461 | 414 |
| LA - South Central | 7,584 | 7,135 | 2,452 | 1,209 |

- Language files: Data's metastrings.xml names 31 as `lang:<file>.xml`. Each mod's names 28 as `mod:Lang/en/<file>.xml`. Every root holds only `Lang/en`.
- 68 texture names in mod models, 12 to 31 per mod, are found only beside the model's path under Data. `load_prototype` now looks there, in the order the trace below records: the model's directory in each root, then the top of each root, then the last root's basedata.

The EngineProbe trace of 27 September 2026 covers one LA - South Central session of about 60 minutes. It records failed opens as NTSTATUS codes: 36,880 opens failed with 0xC0000034 (name not found), 10,263 with 0xC000003A (path not found) and 3 with 0xC0000033 (invalid name). The earlier search looked for Win32 errors 2 and 3, which is why it found no failed mod open. Apart from each mod's e4mod.info, nothing under Mods was opened until LA - South Central was mounted 190 seconds in. After that, grouping consecutive opens of one relative path shows:

- The mod's candidate came first in every lookup that tried both roots. 23,440 lookups failed in the mod and opened Data's copy, 2,661 failed in both, and 171,150 opened the mod's copy and never tried Data.
- 7,285 lookups opened the mod's copy, then Data's, then the mod's again. Data held the file in 1,085 of them. Each read 20 bytes from the mod's copy and, where Data held the file, 20 from Data's, then reopened the mod's copy to read it. Data's copy was never read further.
- `base:` names skipped the mod. Data's default.e4m terrain was opened only as `Data\maps\default\default.eft`. Three emitter textures named `base:Emitters/...` were read from Data although the mod holds them.
- A model texture was looked for beside the model in the mod, then in Data, then by bare name at the top of the mod and of Data, then in Data's basedata. 249 lookups went that far. Nothing under a mod's basedata was opened.
- Opens keep the case the game asked for. Every mod open names `mods\` for the `Mods` directory. Below the roots, 177,129 of 193,419 successful mod opens (910 distinct paths) and 10,196 of 63,378 Data opens (1,632 paths) differ in case from disk, for example `maps\default\default.eft` and `scripts\game\command\`.
- Only `Lang\en` was opened. The mod's 28 language files were each opened in the mod, in Data, then in the mod. Supervisor videos were opened as `Data\lang\en\Supervisor\<id>.mpg` with no mod candidate.
- Three opens of `Data\Models\Objects\mod:Models\Objects\...\Spineboard.*` failed as invalid names while the mod's candidate for the same file opened. The game appended a full `mod:` name to a fixed directory for the Data candidate.

The trace cannot show the requested slash direction or empty parts, since it records every path with single backslashes. It does not record which logical name an open served, or lookups answered without an open, such as from a directory listing. It says nothing about case-sensitive volumes, locale fallback, since only `en` is installed, or LA Mod v2.1, which was not running. It is not tied to an executable hash.

Probes of the original game with authored inputs still needed, each on a hashed executable:

- A distinguishable file in both a mod and Data, and LA Mod's dfreeplay.eft. Decides whether the mod always wins.
- A `base:` reference to a file the mod also holds. Decides whether `base:` always skips the mod.
- An authored E4P reference written with backslashes, mixed separators, a leading slash and a doubled slash. Decides which forms resolve.
- An unprefixed relative path in an E4P and in an E4M table. Decides whether such names resolve and from which directory.
- A mod reference present in neither root. Decides what the original loads or reports on a miss.
- A mod file that differs from Data's only in case, in a case-sensitive directory. Decides whether the engine matches case itself or relies on the filesystem.
- A second language directory, and a mod without one of its `Lang/en` files. Decides language selection and fallback for `lang:` and `mod:Lang/...` names.

Input validation, same build. `src/content` and `src/scene/mesh.cpp` were read for every size, count, depth and index that comes from a file.

- Fixed: the E4P reader reserved room for each element's claimed children before reading them, at every depth at once; a 1 MiB file nesting 33 elements held 173 MB. Bone links were only range-checked, so first-child and next-sibling links could loop; a first child must now name the bone as its parent and a next sibling must follow it under the same parent, as in all 673 decodable skeletal models. A texture name with bytes above 127 threw an exception other than `content::Error` (above). A damaged model did not name its prototype, a damaged or short terrain its map, or an unloaded child its parent; they do now.
- Checked and held: E4P nesting stops at depth 32. Every binary count is checked against the bytes left before anything is read or reserved for it, and declared V3O counts against what the file holds. Triangle, animation, blend and bone-weight vertex indices are checked against the vertex count, blend bones against the bone count, parents against the bones before them, and triangle surfaces in `build_mesh`. DDS sides are 1 to 16384 and levels stop at 15, at 1×1 and at the end of the file. An EFT must be exactly 1,040 bytes plus one tile per grid cell, 1 to 16 a side. Size arithmetic is 64-bit on values bounded by the 256 MiB file limit. A packed payload is at most 64 MiB and 1,032 times its compressed size. A V3O line is split into 16 bytes per comma, so a 64 MiB text model can briefly hold 1 GiB.
- Sweeps: each reader's authored fixtures (E4P 2, V3O 3 plain and 3 packed, E4M 2, EFT header 1, DDS 2 plain and 2 packed) are fed in every prefix and with every byte set in turn to six other values. Each read must return or throw `content::Error` and hold at most 64 bytes of heap per input byte, 1,100 for packed input. Models also go through `build_mesh`, and every tile of every layout `read_eft_layout` accepts is built over 17- and 33-sample grids. Removing the count check in `ByteReader::count` or the level bound in `read_dds` makes the sweeps fail. They add about 3 seconds to the Release run.
- AddressSanitizer: this Visual Studio has only the x86 ASan runtime and the CMake build is x64 only, so the content and camera tests were compiled for x86 with `/fsanitize=address` outside CMake, under `build/asan-x86`, and run once with both game variables set. 25 test cases passed, the link test skipped, and ASan reported nothing. With the bounds check removed from `ByteReader::u32`, the same build stopped at the first sweep input. An x64 run needs the x64 ASan component.
- Links: every candidate, for a logical name or a texture, is compared with its root after both have every link followed, so a root reached through a link still works. One that leads outside is rejected, naming the logical file. The authored test uses symbolic links, which this account cannot create, so it skipped here. A one-off run with directory junctions rejected one leading out of the root, followed one inside it, and read through a root reached by a junction.
- Missing dependencies: a missing or damaged model names its prototype, a missing, damaged or short terrain its map, an unloaded child its parent, and a texture that cannot be read its model and surface. A missing texture is not a failure: the surface has no file and the viewer draws it grey without a message.
- Collisions: a file in two roots comes from the first, and a directory with the file's name does not hide the next root's copy. Names that differ only in case cannot be authored here: NTFS ignores case, and enabling case sensitivity on a directory was refused without administrator rights.
- Source content: content files are opened only by `std::ifstream` in `read_file_start`. Searching `src` for stdio, iostream, `std::filesystem` and SDL calls that create, change or remove files finds only the viewer's `--capture` PNG, written to the path the user gives.
- Still needed for the checkbox: the engine has no archive reader and no generated-asset cache, both T10's, so archive paths and keeping previous cache entries have nothing to exercise yet. The link test has not run with symbolic links, and ASan has not run on x64. The viewer reads the terrain file a second time to upload tiles and does not check that it still has the size checked at load.

- [ ] Mount a selected base installation and one mod read-only. Trace logical name, candidate roots and selected file. Probe explicit prefixes, relative references, missing overrides, slash direction, case collisions and locale fallback using distinguishable, user-authored inputs. Record original behaviour before fixing search order.
- [x] Implement bounded E4P tree reading and V3O model decoding. From a supplied logical prototype path, resolve mesh and material references. Reproduce the ITW counts in T00 and pass an independently authored fixture with different filenames and geometry.
- [ ] Read E4M scene references and EFT terrain. Load LA freeplay's differently named texture and the base campaign texture referenced by LA missions. Determine the original winner for dfreeplay.eft. Test terrain orientation and height with an asymmetric map.
- [ ] Inventory variants across available editions/mods. Record signatures, sizes, coordinate units, axis order, field meaning and unsupported cases separately. Compare editor outputs after changing one property at a time. Distinguish morph animation, skeletons, named children, collisions, lights and particle definitions.
- [ ] Validate archive paths, links, input sizes, recursion and decompression bounds. Exercise truncated assets, missing dependencies and collisions. A failed import must identify the logical file and leave source content and previous valid cache entries intact.

## T05. Render a vehicle, then a map · Spec sections 3, 6–7, 10

Requires the corresponding readers in T04 and both T02 backends.

**Partial, Windows D3D12 only.** `openem4 --prototype <logical> --root <Data>` draws a prototype with its children, and `openem4 --map <logical> --root <mod> --root <Data>` draws a map's terrain and objects. `--capture <file.png>` writes one offscreen frame. `--time <seconds>` and `--animation <name>` fix the moment and the animation; in a window, time runs on. Nothing here has been compared with an original editor or game view yet, and nothing has run on Metal.

The ITW ambulance draws with its chassis, four wheels and two doors, the DXT1 texture and its mip levels uploaded as BC1. In captures from three angles the lettering reads the right way round on both sides and the roof, the wheels sit in the arches, and both doors close flush with the body stripes continuous across them. What those captures settle for this model:

- Model space is right-handed with Z up and the vehicle's front toward +X. Triangles wind counter-clockwise seen from outside, and back-face culling with that rule leaves no holes.
- Texture coordinates are the stored values divided by 1024, with no vertical flip.
- A child's nine Rotation values are the rows of a matrix applied to column vectors, followed by the Pos translation. Door meshes hang along -Y from a hinge at their origin, and wheel meshes are centred on their axle. An authored fixture in the test suite keeps this placement.
- The polygon field after four zero fields is the one-based surface index. It spans exactly 1 to the surface count in all 552 multi-surface static base models.
- The doors' animation frames carry no vertex changes in `itw_door01`. Door motion is not implemented.

Mission 01 draws as its opening scene: the crane collapsed across the scaffolded church, with houses on their plots, walls on plot borders, lanterns along pavements and cars in parking bays. 980 of its 982 objects are placed; the other two name a particle effect as their model. LA Mod's freeplay draws with the mod searched before Data, and the lettering painted on its ground reads correctly. What the map captures settle:

- A map object's position and nine rotation values place its prototype the same way a child's do.
- Terrain tiles and the height grid sit where T04 records. Each tile is a mesh with a vertex at every height sample it covers.
- Textures missing beside a model are in `Data/basedata`. The loader looks in the model's directory in each root, then at the top of each root, then in the last root's `basedata`, the order the original opened them.
- Attached children such as `funnelsmoke04` are particle effects: prototypes with `isparticle` 1 whose `ModelName` is a bare name in `Emitters`, as the particle notes below record. A child that fails to load is reported and left out, and its parent still draws.

The viewer's shading is one fixed light for legibility. It does not reproduce the original's lighting or reflections. Opaque and cut-out surfaces that share a mesh, texture and pipeline draw as one instanced call, and terrain tiles have no mip levels.

Animation, same build. `read_vmo` reads all 516 installed `.vmo` files, 1,231 animations. The viewer poses skeletal models on the CPU into the existing vertex format, applies vertex animations the same way, and re-uploads the parts that move when the time changes. Captures read for this:

- A civilian man, `civilman01_red`, playing `walk` at 0, 0.25, 0.5 and 0.75 seconds. The strides alternate, arms, collar and legs stay attached, and a front view shows no tears. Over the cycle his lowest vertex stays between -1.9 and 0.8 units, and in `idle` between -0.1 and 0. He is 110 units tall; the ITW's roof is at 177. Persons face +X with Z up, like vehicles.
- `levelcrossing01` playing `open` at 0, 0.667 and 1.333 seconds, its first, a middle and its last frame. The boom turns from horizontal through 45° to vertical at full length while its counterweight swings down.
- Mission 01 at the collapsed crane and at the market: persons stand on the pavement where the map places them, at the scale of the benches and stalls beside them. All 37 skeletal prototypes, 75 objects, are posed, 36 with the map's animation from the shared adult set and the gliding birds from their own file. The 6 `Civilworker02` are posed; the alpha cut-out hid them until the material rules below.
- In one-off runs every skeletal prototype that loads plays its `defanim`, or shows its bind pose where that is `none`. That is Data 201, LA 55, BH 150, MT 58, SC 166. LA Mod's freeplay places 361 skeletal objects from 74 prototypes; SC's freeplay has 116 skeletal prototypes, 13 without a `.vmo` of their own.

What the data and captures settle:

- Frame times in `.vmo` files and the `M` value of vertex frames are the milliseconds from a frame to the next. The last frame holds 1 in every `.vmo` animation and in 295 of 298 multi-frame base vertex animations. Read as milliseconds, the adult `walk` cycle lasts 1 second and `run` 0.8, and their planted foot moves back at 74 and 151 units a second, about 0.7 and 1.4 body heights a second.
- Keys are irregular, from 33 milliseconds to several seconds apart, and base vertex animations hold poses with 129 pairs of equal consecutive keys, which only matters if frames are blended. The viewer blends: rotations along the shorter arc, translations and vertex offsets in a straight line. A frame with time 0 makes a jump.
- A vertex a frame does not list sits at its base position. 98% of listed offsets are non-zero, while reading unlisted vertices as unchanged would make 14% of listings repeat the previous offset. Frame normals replace the vertex normal; 97% have length 256, and the zero ones keep the base normal. Frame numbers run from 0 in file order. Names can end in a digit, as in `liftcarebox2` with frames `liftcarebox20` to `liftcarebox218`, so the viewer matches frames to a known animation name.
- A `.vmo` matrix is a bone's transform relative to its parent, with translations in whole units. A vertex sits at the weighted mean of where its bones put its `D` or `BP` position, in hundredths. No inverse bind matrix is involved, so the bind pose is an ordinary animation. Eight base animal files, the birds among them, mirror some bones in every frame, 1,730 matrices in all, and blending keeps the mirror.
- Animations come from the `.vmo` beside the model, then from `Models/Persons/adult_anim.vmo` for models with its 20 bones in its order. 141 base person files hold only `BindPose`. With the adult `BindPose`, `BP` and `D` positions agree in 179 of the 182 mod models with the adult skeleton and no `.vmo`. Base persons' own bind poses differ from the adult one mostly in the anchor, and in 10 women at shoulders and hips, but every adult animation sets those translations itself, so the viewer uses its transforms whole. In 65 mod models the `K` matrix holds each bone's bind transform relative to its parent, stored by columns; it brings `BP` and `D` together in the 3 of them without a `.vmo`. The viewer ignores it.
- An object plays the animation its map record names. On the 28 base maps that is the prototype's `defanim` for 2,265 skeletal and 18,124 vertex-animated objects and another name for 1,277 and 108, such as `layingwounded01` or `opened`. Where the map stores `none` and the prototype has a default, 126 objects, the viewer plays the default. Children play their own `defanim`.
- An animation that the prototype's `animations` element lists with mode 0 plays once and holds its last frame; the others repeat. Mode 0 vertex animations end away from their first frame in 121 of 141, and mode 1 ones return to it in 110 of 161. In `Specs/animationinfo.xml`, 97 of the 109 mode 1 adult animations end on their first frame, against 30 of 76 with mode 0. The ITW doors list `open` and `close` with mode 1, so mode is not simply looping.

Still open:

- `walkfemale` lifts women 0.9 to 4.3 units off the ground, because its anchor sits higher than the bind pose's.
- `Specs/animationinfo.xml` is not read, so persons without `animations` entries repeat every animation; mission 01's person animations are all mode 1 there. The viewer ignores the entries' `speed`, which is not 1 in 28 entries of 24 base prototypes. All instances of a prototype and animation move in step.
- The window path, where time runs on, builds but has not run here. Timing, blending, modes, defaults and phases have not been compared with the original, and nothing has run on Metal.

Materials, same build. Each surface draws opaque, cut out at half alpha, or blended. Blended surfaces draw after all others without depth writes, from far to near by the centre of the surface's triangles, the smallest unit drawn in one call; triangles within a surface keep file order. Surfaces marked two-sided are not culled. `scene::surface_material` decides from the SRF record, the texture's alpha and the prototype, and `scene::draw_order` orders a frame. Authored tests cover both; in one, a wall between two glass panes draws first from either side, then the far pane, then the near one. `read_dds_alpha` decodes DXT1, DXT3 and DXT5 alpha per texel. Mod PNG and BMP textures now load through SDL, without mip levels. Of the 5,400 surfaces of the 4,052 base prototypes that load, 3,812 draw opaque, 1,241 cut out and 347 blended; 707 are two-sided.

What the data shows, from Data's 5,144 SRF records and the mods' 15,696, numbering values from the name as `fields[0]`:

- `fields[6]`, the value after 517, is 0 or 2 in Data and marks texture alpha as transparency. With 2, 1,541 of 1,588 block-compressed textures hold transparent or partial texels: leaves, fences, cables, glass. With 0, 3,252 of 3,508 hold none, and most that do belong to persons and buildings whose alpha is under half nearly everywhere. The 35 DXT3 and DXT5 person textures with 0 have a median of 88% of texels at alpha 0, and those persons are visible in the game, so with 0 the alpha is not tested at any threshold.
- `AlphaReflection` 1 marks the alpha as a reflection weight. The 53 base persons with it use DXT3 textures with 90 to 100% of texels under half alpha; 122 of the 126 with 0 use DXT1 with almost none. 227 of the 233 surfaces of the 213 base prototypes with the flag have 0 in `fields[6]`. The other 6, the signs of `shopping_center_10`, have 2, as do LA Mod's hangar and aerial ladder, whose alpha is a gloss pattern. The viewer draws every surface of such a prototype opaque, which keeps 6 base and 43 LA Mod surfaces opaque that would otherwise cut out or blend. Reflection is not drawn.
- `fields[11]` is 1 on 693 base surfaces and marks them two-sided. Flagged surfaces without it repeat 12.4% of their triangles wound the other way, and 145 of 994 do so for most triangles; with it, 1.0% and 10 of 612. Flags, banners and a surface named `train02wrecke+d_2sided` have it.
- Nothing in the record separates cut-out from blended. The viewer blends a flagged surface when at least an eighth of its texture's texels are between a quarter and three quarters alpha, cuts it out when any texel is under half, and draws it opaque otherwise. Across the 848 distinct flagged base textures, in bands 0.02 wide from 0.02 to 0.16, that share is sparsest between 0.12 and 0.14, with 4 textures against 14 in the band below and 23 in the band above. 48 of the 60 textures named as glass or windows reach an eighth; the other 12 are broken panes, blinds and shards, which cut out. 108 of 111 foliage textures cut out, 2 are opaque and one ivy texture, at 0.125, blends.
- Mod tools write 2 in `fields[6]` on 11,859 of the mods' 15,696 surfaces and 1 in `fields[11]` on 10,446. 1,864 of the former have a DDS texture at full alpha throughout, so in mods the texture decides.
- DXT1 stores a texel as transparent only where the source image had alpha, and the viewer cuts such texels out on every surface. 10 base prototypes with 0 in `fields[6]` use `virtual_door01.dds`, DXT1 transparent at every texel: virtual walls and floors under `OpenHouses/Dummy`, `townfountain01_walkable`, `alien2` and `alien3`. They drew black and are now hidden. Nothing else separates them: no prototype attribute, and none of the map record fields the reader skips, whose values match 3,528 other persons and dozens of open-house parts. Missions 14 and 16 use the virtual floor as an open house a stranded person enters and call `Hide()` and `Show()` on it; d01's alien is named `predator`. 9 other base models with 0 sample DXT1 transparent texels on 5 to 51% of their area, which drew as black panels; cut out, they read as a balcony railing, a tank's ladder and grating, and broken stadium signs. 27 base surfaces move from opaque to cut out.
- Values with no established meaning: `fields[10]` on 47 base surfaces, such as 9, 29 and 39 on a tennis court's ground, net and fence and -1 on cracks, which would fit a draw order or depth bias; an equal grey in `fields[13]` to `[15]` on 45; 2 in `fields[2]` on one car's 9 surfaces; 5 for 517 on 7; 0 for the empty `fields[9]` on 24. The editor manual describes fire materials and detail-polygon blend modes, not model surfaces.

Captures, D3D12, read for this:

- `yacht10` from opposite sides and close up: the flybridge windscreen shows the helm behind it. LA Mod's `tiller_trailer` from opposite sides: the cab glass shows the seat, the wheel and the far panes through the near ones. Among base vehicles only the two yachts have blended glass; the others paint their windows into their textures.
- `fashionhouse01` from opposite sides and at its front: mannequins behind the shop glass. An apartment block on m01 from opposite sides: its windows are painted and stay opaque; skylights and the door canopy blend.
- Mission 01 at its default framing, at the church and crane from four sides, and at the market. The workers draw whole. The scaffold nets blend, so the tower shows through where the cut-out drew a grid, and the order holds from every side. Bushes and flower beds in front of a house keep clean cut-out edges, without fringes or new holes.
- `Civilworker02` alone draws whole, and the signs of `shopping_center_10` and LA Mod's hangar draw opaque.
- LA Mod's freeplay, at a kiosk with a glass roof from opposite sides and at a bank, whose windows show the interior.
- Beaverhead's `amr_paramedic`, with PNG textures, and `northwellmedflight`, with a BMP one, draw textured and upright.

Textures still grey, counting each model of the mods' prototypes under `Prototypes` once: JPEG on 1,538 surfaces, uncompressed DDS on 106, TGA on 4, files not found for 42. SDL reads every PNG and BMP texture, on 6,098 and 57 surfaces. In Data, 41 are not found, 5 are `.tex`, 1 TGA and 1 uncompressed DDS.

Later: JPEG textures decode through stb_image 2.34 (public domain or MIT), revision `6b5799bae8a1fe3792691ef4b72ae26434c3e799`, of which only the JPEG decoder is compiled. TGA model textures go through the corona reader, chosen by the file's extension. Uncompressed DDS of 24 and 32 bits, 1,018 of the 1,020 uncompressed images in Data, LA Mod and LA - South Central, upload as RGBA with the mip levels their files hold. The other two, of 8 and 16 bits, stay grey, as do `.tex` and files not found. LA - South Central's freeplay now loads without a texture warning and places 6,662 of 6,662 objects. Its textures take 1,778 MiB instead of 1,239 and its largest upload frame 159 ms instead of 46: JPEG images upload uncompressed and without mip levels, as PNG ones do. The counts above are from before this.

Still open:

- Comparison with the original. Source-alpha blending, the half-alpha cut-off and the eighth that separates blending from cutting out are viewer choices; the original may blend every flagged surface, cut at another threshold or write depth when blending.
- Whether the original cuts out DXT1's transparent texels or draws them black. SC's `fgrb` bridge vehicle has a DXT1 texture transparent at every texel and is now invisible where it drew black.
- A blended surface seen through itself can draw its far side last. `fields[10]` is not used.
- Nothing has run on Metal; the changed shader translates with shadercross.

Lights, same build. `content::read_lights` reads each prototype's `lights/light` elements and `load_prototype` finds each corona in `Textures/Coronas`, the mod's first. `scene::light_on` decides from the light, the time and the switches `--lights` sets (night, rear, blue, head, special, green, yellow, red, left, right or all); fixed lights show without one. Coronas draw as camera-facing squares and lit polygons in flat colour, both added by alpha after opaque draws and ordered with blended ones by `scene::draw_order`, whose authored test now orders additive draws among glass. Authored tests also cover the reader, the on and off rule, the squares and `content::read_tga`. The installed prototypes hold 52,598 lights in 2,341 files, Data 2,838 in 437.

What the data shows:

- `lighttype` runs from 0 to 9, not 1 to 4. In Data: 0 on houses, lanterns, tunnels and mission props (948); 1 red lights at vehicles' rears (347); 2 flashing blue and red lights on emergency vehicles (127, and 22,793 in all, mostly mod light bars); 3 headlights (749); 4 switches, signal boxes, consoles, a speed trap and two helicopters (24), the kind of objects missions 7, 8, 9, 11, 12, 17 and 18 switch with `EnableSpecialLights`, which `SearchLightOn` also calls; 5, 6 and 7 the green, yellow and red of traffic lights and rail signals, by their lit polygons' colours; 8 and 9 indicators, 311 each, flashing 2.5 times a second, every 8 at +Y and every 9 at -Y, the vehicle's left and right. Scripts switch them with `EnableBlueLights`, `EnableHeadLights`, `EnableSpecialLights`, `EnableTrafficLight` and `EnableBlinker`.
- `offset` is the corona's position in model units: the ITW's roof blue lights sit at z 145 and its grille's at x 161, where the captures show them. `coronasize` is read as the corona's width.
- `flashfreq` is flashes a second: 0.2 to 17.4, most 2.5 to 4. 3,676 lights hold under 0.000002 and none lies between that and 0.2; the viewer keeps those steady. `flashoffs` is a fraction of a period: Data's police cars pair offsets 0.3 and 0.8 at 1.8 flashes a second and 0.8 and 1.3 at 2.0, and the SW steps four lights by 0.3. As fractions these alternate and rotate; as seconds the 2.0 pair would flash together. The viewer lights a flashing light for the first half of each period.
- `lightvis` 0 shows at any time; 1 and 2 are read as night only. 1 is on lanterns, street lights and 747 of 749 headlights, 2 only on fixed lights, 285 in Data, nearly all lit house windows. What separates 2 from 1 is open.
- Corona textures carry their own colour: blue, red, yellow and white images bright to the edge, with alpha shaping the glow. A light's `color` is 0xff646464 on 26,814 of the 46,326 coronas and often disagrees with its texture, as on 767 blue coronas with a red `color`. The viewer leaves coronas untinted and reads `color` as the light map's. All 46,326 coronas resolve in `Textures/Coronas` as 32-bit TGA, 35,882 plain and 10,444 run-length encoded.
- Lit polygons sit in `polydata` elements whose `polygon` 1 enables them, or directly in the light: 63,142 outlines of up to 164 points, all with alpha 255. 8,406 have `textured` 1 with a mapping that is not known; they draw flat.
- In Data, `capintensity` is 1 on 878 of 881 flashing lights and 0 on 1,914 of 1,957 steady ones; `ilimit` is 0.71 on 616 flashing lights, mostly indicators, and 0.95 to 0.98 on blue lights. Neither is used.
- Not read: `color`, `lightmap`, `radiate` and the four `points`, which bound the ground the light map covers (the ITW's headlight quad runs from x 86 to 858); `billboard` (98 lights), `burnstatus` (1, 3 or 7), `brightlight` (22) and `darklight` (5). The manual says each placed object can switch its lights on or off; where the map stores that has not been found.

Particle effects, same build. `content::read_xml` reads UTF-16 or ASCII XML as far as the emitter files need: a declaration, elements and double-quoted ASCII attributes. `content::read_effect` reads all 846 installed `Emitters/*.xml`, 3,097 layers, 3,076 enabled. A prototype with `isparticle` 1 loads the effect its `ModelName` names, `mod:Emitters/<name>.xml`, through the resolver, and each layer's texture by its `TexName`. `scene::particles_at` gives a layer's particles from the time and a seed alone. The viewer seeds each placed layer differently, sorts its particles far to near and draws them as camera-facing squares, one draw per layer, ordered with the other blended draws by the particles' mean position. Authored tests cover the XML and effect readers, the curves, the simulation, and loading from a map object and from a child; the sweep feeds the emitter fixture cut short and altered.

What the data shows:

- Type 0 layers are bursts: explosions, splashes, muzzle flashes, sparks, 404 in Data. Type 1 layers emit continuously: fires, smoke, waves, 439. `fullinit` is on 277 of the continuous ones and 11 bursts; the viewer starts a continuous layer with it a longest life early.
- `blending` 0 goes with flames, sparks, flashes, explosions and water jets, 1 with smoke, dust, dirt, haze and debris; the viewer adds the first and mixes the second by alpha.
- `detail` is 1, 2 or 4. A burning house's flames and base smoke have 1, its sparks and extra smoke 2, its haze 4, which fits a minimum detail setting. The viewer draws every layer.
- 2,909 layers give speed, size and colour as curves of 2 to 10 values times a scale (`newspeed`, `newsize`, `colorRed` to `colorAlpha`), beside start and end values that differ from them. The viewer uses the curves, spread evenly over a particle's life, and the start and end values in the other 188.
- Read as model units and seconds, `funnelsmoke04` rises 40 units a second for 5.4 seconds in puffs 44 to 70 units wide, from a row house's chimneys about 490 units up; a person is 110 units tall.
- The simulation: particle i of a continuous layer is born i / rate after the delay, the rate limited to `maxparticles` per lifetime; a burst stops after `maxparticles`. Each particle starts in the box `radius` around `center` and moves along `direction`, varied per axis, by the speed curve plus its variation, falling by `gravity` as units a second squared. Direction and gravity turn with the object unless `worldspace` is set. Size and colour follow the curves; the sprite turns at `startspeed` radians a second, from a random angle where `randomStart` is 1.
- Every number in the files is a plain integer or decimal, and no file holds comments, entities, text or characters beyond ASCII. They hold at most 1,000 particles and 10 curve values; the reader rejects more than 10,000 and 64.
- Not used: `priority`, `Shape` (0, 1 or 2; every layer starts in a box), `alignment` 3 (678 layers), `restart` (224), `emitter` (88), `shader` (21), `distort`, `Collision`, `haze`, `invisible`, the rotation's end values, size variations and `flipTex` v.
- `isparticle` prototypes load in Data 215 of 216, LA 9 of 9, BH 16 of 16, MT 31 of 32 and SC 10 of 10; the other two name emitter files no root holds. 18 of Data's 757 layer textures are not found.
- `FireChild` effects are bare names, of which 3,221 of Data's 3,254 resolve in `Emitters` (LA 466 of 473, BH 2,249 of 2,259, MT 1,246 of 1,253, SC 942 of 951). They show while an object burns, which the viewer does not simulate.
- All 1,814 `Explosion/Emitter` values name `mod:/Emitter/<file>.xml`, a directory no root holds; 1,658 of the file names are in `Emitters`. How the original finds them is open. Explosions are not drawn.
- Mission 01 now places all 982 objects and draws 100 effects with 225 layers on 63 of them: 70 chimney smokes, 26 falling leaves, a smoking funnel, bees, a fire barrel and its sparks. It holds 790 lights. LA Mod's freeplay places 5,941 of 5,945 objects, leaves out no attached effect, and draws 295 effects with 620 layers on 184 objects; it holds 10,004 lights, 5,764 with coronas.

Captures, D3D12, read for this:

- The ITW with blue lights at 0, 0.2 and 0.4 seconds: its roof and grille lights, at 2.0, 1.8 and 3.0 flashes a second, are all on at 0 and 0.4 and all off at 0.2, as their offsets give. With every light on, the headlight glass is white and the indicators yellow.
- LA Mod's `tiller_trailer` with blue lights from opposite sides at 0 and 0.2 seconds: the low rear lights at 3.5 a second are on, then off, and the side lights with offset 0.5 the other way round. The cab glass shows the seat behind it, with the coronas in front.
- `rowhouse01` alone at 0 and 3 seconds: smoke rises from both chimney tops, leans one way with the layer's gravity, thins as it rises, and has moved on between the two times.
- Mission 01 at a row of houses, at a chimney close up and at the fire barrel by the crane: smoke over chimneys across the map, and flames added in the barrel with smoke rising in front of the scaffold. By night, lit windows.
- LA Mod's `lamod07`, a highway crash, from opposite sides at 0 and 0.3 seconds: both police cars' light bars lit and smoke from the wreck. From the far side the wreck's body hides the foot of its smoke and the coronas stay on its roof. Neither car has blended glass; their windows are painted or cut out.
- Mission 19's petrol station from opposite sides at 0 and 0.2 seconds by night with every light on: smoke beside the shop's blended glass roof, parked cars with their rear lights lit.
- One view and time captured twice gives identical PNG files.

No installed map places a vehicle with blue lights; they arrive in play. The trailer, the crash and the petrol station cover blue lights beside glass, flashing lights beside smoke, and smoke beside glass, but no capture holds all three.

Still open:

- Comparison with the original: corona size and brightness, adding coronas, the half-period flash, particle sizes and speeds, the rate limit, the random draws, every layer starting in a box, and the units of rotation and gravity.
- What switches rear lights; whether a child with `Instantiate` 0, which includes both chimney smokes and both funnels on `rowhouse01`, is created; where a map switches a placed object's lights off; light maps, `ilimit` and `capintensity`.
- A layer is ordered as one draw by its particles' mean position, so smoke that reaches past a glass pane draws wholly in front of it or behind it. A corona draws half its width nearer the eye, so one less than that behind a surface shows through it.
- Every layer of every placed effect in view is computed each frame; layers whose box lies outside the view are skipped.
- Nothing has run on Metal; the sprite shaders translate with shadercross. The window path builds but has not run here.

Resource sharing and bounded uploads, same build. `load::SceneLoad` reads and decodes a scene on the viewer's scheduler into `scene::LoadQueue`, ending with an item that carries any error. Each frame the main thread takes items while it has spent under 4 ms creating textures and buffers and they hold at most 4 MiB, at least one a frame, creates them, records their copies through one transfer buffer at the start of the frame's own command buffer, and adds models and placements in the order they were loaded, so objects appear as their resources arrive and draw order is the same as before. `Gpu::submit_frame` keeps at most two frames running, with or without a swapchain. A capture draws the loading frames into a target nobody reads, as a window would, and captures once the scene has loaded. `--switch-after <uploads>` followed by `--map` or `--prototype` and its own `--root`s replaces the scene loading once it has uploaded that many textures and buffers, or finished; it may repeat. Authored tests cover the queue's byte and time budget with a supplied clock, back-pressure, generations and cancellation without sleeping; they passed 50 runs in a row.

Measured on D3D12 with an RTX 4060, before any change (fc72046), after sharing (6bc2be5) and after incremental loading (0a39b6a):

- Mission 01: the first frame came after the whole load, 3.67 s and then 3.04 s, and now after 0.70 s, most of it creating the device; the scene is complete 2.1 s after start. 1,424 buffers of 5.6 MiB, then 709 of 4.2 MiB; 328 textures of 10.0 MiB throughout. Process memory 168, 157 and 183 MiB.
- LA Mod's freeplay: 14.16 s, then 11.18 s, now a first frame after 0.67 s and the scene complete after about 9 s. 5,670 buffers of 39.6 MiB, then 2,794 of 28.1 MiB; 1,198 textures of 82.0 MiB. Process memory 385, 345 and 414 MiB. Without the loading frames' draws it is 339 MiB. Drawing frames with two in flight holds the rest, as a window always did.
- Staging was a transfer buffer and a submitted command buffer for each resource, 121.6 MiB in all for LA, the largest 2.7 MiB, with nothing bounding how many were pending. Now it is one transfer buffer a frame, at most 3.1 MiB on LA over about 550 frames. Decoded data waiting for upload peaked at 16.0 MiB on LA, where the loader waited for room about 33 times; on mission 01 at 3.2 MiB, never waiting.
- Before, LA spent 6.75 s in uploads, each creating its resource and a transfer buffer and submitting a command buffer, 5.77 s in `load_prototype_tree` and 1.81 s reading and decoding textures.

Duplicates, counted before sharing by hashing every upload in a build not kept:

- Of mission 01's 619 parts that do not move, 339 come from a model file already uploaded, 0.74 MiB; LA has 1,267 of 2,374, 5.13 MiB in 2,534 buffers. Of moving parts, 13 of 68 and 89 of 205 repeat a file; only their index buffers, 0.45 MiB on LA, can be shared, and vertices in the same animation come to 0.04 MiB.
- Every terrain tile has the same index buffer, 0.59 MiB on mission 01 and 6.0 MiB on LA's 256 tiles. Tile textures and vertices are all distinct.
- By content, LA's model index buffers come to 3.09 of 5.93 MiB and vertex buffers to 12.42 of 19.16 MiB, so about 1.6 MiB of vertices repeat under different file names. Textures repeat under different paths 1 time on mission 01 and 17 times on LA, 0.25 MiB.
- Mission 01 has no failed textures and each of LA's 4 is named once, so remembering failures changes no count on either map.

Shared now: vertex and index buffers of parts that do not move by model file, and for skeletal ones the pose; index buffers by model file; one index buffer for terrain tiles with the same triangles. Textures stay shared by path. Content under different names and moving parts' vertices are not shared. A failed texture is reported once per load and not read again.

Creating a texture or buffer cost about 0.34 ms here, 1.37 s for LA's 3,992, against 0.06 s to copy their data and record the copies. With 4 MiB alone a frame created up to 78 resources and took up to 27 ms, and with 16 a frame up to 10.7 ms. With 8, the longest frame of each of 22 loads took 3.4 to 9.2 ms; a time budget replaced the count, below. Staging holds at most four frames' transfer buffers, 16 MiB, unless one resource alone is larger. Those are the frame being recorded, two running and one finished that SDL frees at its next submit or wait; on D3D12 the fence wait frees it. Decoded data waiting is at most 16 MiB in the queue, or one larger resource, plus 4 MiB of models decoded ahead of their turn and the model each decoder holds, the model the queuing job holds while it waits, and the 4 MiB, or one larger resource, a frame has taken until its copies are recorded. The queuing job also holds the terrain file whole while it cuts tiles from it, 32 MiB on LA. Each texture starts on 512 bytes in its frame's transfer buffer, a multiple of every block size, as Metal requires.

Decoding on every worker, and a time budget (631eded to bbcc5e0). The one decode thread was the limit on mission 02. Where its time went, on mission 02 and LA's freeplay: `load_prototype`, 1.57 of 1.75 s and 6.67 of 7.59 s. Within it, `is_file_in_root`'s two `canonical` calls for each file found took 0.68 and 2.64 s, on LA half of it for the root, the same each time; reading files 0.36 and 1.37 s; reading models with inflating 0.47 and 1.84 s. Prototypes were loaded 645 times for 359 and 2,699 for 1,251, because each parent loaded its children again: LA's 1,975 child entries name 630 prototypes, while placed prototypes repeat 80 times. Textures took 0.10 and 0.51 s, meshes and skinning 0.01 and 0.03 s.

- Attached prototypes and texture files are loaded once per load and dropped once the scene is queued. A placed prototype is loaded for each animation it is placed with.
- The viewer's scheduler has one fewer worker than the hardware threads, or `--workers`. One job reads the map, queues the terrain, then every item in order; the others decode models, each prototype with each animation it is placed with, claimed in the order the map first places them (`scene::OrderedWork`). The queuing job decodes a model no decoder has claimed, so one worker loads alone, and numbers textures, buffers and models as the one thread did, so nothing queued depends on which decoder finishes first. Decoders stop claiming while 4 MiB of models wait ahead of their turn; loads took as long as with 16 MiB.
- A frame creates resources while it has spent under 4 ms and they hold at most 4 MiB, at least one (`scene::upload_within`, given the clock). Creating a buffer took 0.38 to 0.41 ms on average and a texture 0.48 to 0.50, at most 2.3, whatever the size, and a frame's transfer buffer 0.45. Budgets of 3, 4, 5, 6 and 8 ms gave uploads of 3.8, 4.8, 5.8, 6.9 and 8.9 ms a frame at the median, and 6, 9, 11, 13 and 17 resources. At 5 ms the 90th percentile reached 6.2 to 6.8 ms, near a 144 Hz frame's 6.94; at 4 ms the 99th was 5.6 to 8.1.

Decoding alone, with the queue unbounded in a build not kept, took 1.04 s on mission 02, 1.00 s on mission 01 and 4.3 to 4.5 s on LA with one worker, and 0.27, 0.24 and 0.81 to 0.85 s with 15. Two workers are no faster than one: the queuing job waits for the one decoder.

Headless captures, five runs each before (261679a) and after (bbcc5e0). Waiting is the queue's peak, then the peak ahead of it; memory is at the end of the load, then the peak.

| | Loaded | Frames | Resources a frame | Slowest upload | Waiting | Memory |
|---|---|---|---|---|---|---|
| Mission 02, before | 1.63–1.95 s | 181–188 | 5.6–5.8 | 5.8–23.7 ms | 4.0 MiB | 176–180, 178–182 MiB |
| after | 0.80–1.03 s | 104–122 | 8.6–10.1 | 5.6–11.2 ms | 9.0 + 4.1 MiB | 186–189, 187–189 MiB |
| Mission 01, before | 1.62–1.86 s | 157–161 | 6.4–6.6 | 6.9–9.0 ms | 3.2 MiB | 178–181, 185–187 MiB |
| after | 0.96–1.09 s | 103–115 | 9.0–10.1 | 5.6–7.2 ms | 9.7 + 3.1 MiB | 188–192, 190–193 MiB |
| LA, before | 9.30–10.49 s | 541–546 | 7.3–7.4 | 8.8–53.5 ms | 16.0 MiB | 410–413, 416–419 MiB |
| after | 6.07–6.22 s | 417–424 | 9.4–9.6 | 6.9–8.6 ms | 16.0 + 13.6 MiB | 426–436, 432–442 MiB |

The first frame came 0.74 to 1.03 s after start in every run. Captures are byte-identical to those taken before, in every run and with 1, 2, 4 and 15 workers, and the warnings and counts logged are the same. In a window a frame still uploads for at most 4 ms, about 9.5 resources. At 60 Hz that is about 570 a second, so mission 02 should take 1.7 to 2.0 s and LA 7.0 s, against about 2.2 and 9.5 s before. At 144 Hz loading frames take longer than 6.94 ms, about 8 ms on mission 02 and 14.5 on LA, so loads should take the headless times.

What SDL does with a released object, from the pinned source:

- D3D12: releasing a buffer, texture, transfer buffer, sampler or pipeline queues it. Each command buffer counts the objects it records and lets go of them once its fence has signalled, and a later submit or wait destroys queued objects no command buffer holds. A buffer's or texture's handle is freed at once.
- Metal: buffers, textures and transfer buffers are deferred the same way. Samplers and pipelines are freed at once without a count; whether Metal keeps those a committed command buffer has encoded is up to Metal.
- So the viewer releases a buffer or texture as soon as no command buffer still being recorded will use it, and samplers and pipelines only after waiting for the GPU. A frame's transfer buffer is released once its copies are recorded, and `ModelView::clear` releases a scene's buffers and textures between frames without waiting. Waiting for the GPU remains in `~ModelView` before samplers and pipelines, in `render_offscreen` to read pixels, and in `~Gpu`.

Switching, verified on D3D12:

- Mission 01 replaced by LA after 300 uploads, LA by mission 01 after 1,500, LA by the ITW prototype after 2,000, and 20 switches between LA and mission 01 at 0 to 4,000 uploads and after complete loads, ending on LA: each capture is byte-identical to a direct capture of the last scene. Captures of both maps at two framings, with lights and time, are byte-identical to captures taken before any change, and those of the ITW, a walking person and the level crossing to captures taken after sharing.
- The old load stopped within 83 ms. The longest stops, 80 and 82 ms at the same point of LA's load in two runs, wait for the step the loader is in; it checks for cancellation before each prototype, each texture and each item it queues. Every complete load leaves the counts of a direct load, 709 buffers and 328 textures for mission 01 and 2,794 and 1,198 for LA, and each switch released what was live, such as 612 buffers and 291 textures after 903 uploads.
- Over the 20 switches the process's dedicated GPU memory, sampled from Windows' GPU Process Memory counters, peaked at 213, 223 and 217 MiB on the three complete LA loads against 221 MiB direct, and fell at each switch. Shared GPU memory ended at 41 MiB, as direct. Private memory stayed between 300 and 416 MiB, and LA loads ended at 409 to 414 MiB against 414 direct. Mission 01 loads ended at 185 to 202 MiB before the first complete LA load and at 404 MiB after it. The heap keeps what LA used, but it does not grow with switches.
- Re-run at bbcc5e0 with 15 workers: the three single switches and six runs of the 20 switches, ending on mission 01, give captures byte-identical to direct ones. Loads stopped in 0.3 to 29 ms; one 307 ms stop in a run of 0293640 did not recur in seven runs. Complete loads leave the direct counts, and each switch released what was live. The process's peak memory over the 20 switches was 458 to 466 MiB, reached by the eighth switch, against 424 to 430 MiB in earlier runs; LA loads ended at 423 to 433 MiB against 426 to 436 direct. Dedicated GPU memory peaked at 206 MiB in 13 samples.
- The D3D12 debug layer could not run. `d3d12SDKLayers.dll` comes with Windows' Graphics Tools feature, which is not installed. With SDL's debug mode, which checks API use without the layer, the 20 switches reported nothing beyond the content warnings. It reported no texture copy from an unaligned offset, so this driver copies those without SDL's extra copy.

Debug overlay. The window has a Dear ImGui panel in its top-left corner, which F1 hides and shows. It shows the mean frame time and rate over the last second with that second's slowest frame, the "Loaded after" figures, live while a scene loads, and the objects placed with the last frame's draw calls by blend, particle layers, coronas and lit polygons. `--overlay` draws it into a capture. On mission 02 it costs 0.06 ms of CPU a frame.
Dear ImGui 1.93.1 (MIT licence), revision `1ddd7ee13d12cf2663ca175141e38398fab39711`: the core and the SDL3 and SDL GPU backends. The device also declares DXBC and metallib, the backend's shader formats. The overlay has not run on Metal, and the window has not been opened with it.

Still open:

- Nothing has run on Metal, and the window has not been opened; loading frames ran headless.
- The D3D12 debug layer.
- The 4 ms budget comes from D3D12's creation cost on this machine; Metal's has not been measured.
- Creating resources is now the limit, about 0.45 ms each: SDL's D3D12 backend makes each buffer and texture a committed resource, and each frame creates its own transfer buffer.
- Cancelling waits for each job's current step, up to 29 ms here, during which no frame is drawn.
- Until the camera is moved, it reframes as objects arrive.
- There is no profile selection, only `--switch-after`.
- A model file named by several prototypes is read for each. `is_file_in_root` works out the root's real path on every lookup, `load_prototype` looks its model up twice, and a DDS header is read apart from its texture. None is the limit now.

Frame costs, 27d5f66 to d7dee72. `--measure <frames>` draws that many frames offscreen once the last scene has loaded, time advancing a 60th of a second a frame, waits for each, and prints the mean and slowest time of each part: posing, particles, the draw list, culling, ordering, uploading and recording on the frame's thread, then submitting and the wait for the GPU. The overlay shows the same parts. A frame now:

- Poses moving parts and simulates particle layers on the scheduler's free workers as well as its own thread (`jobs::parallel_for`). Moving parts playing the same clip of one file share one posed buffer.
- Skips placed parts, particle layers and lights whose box, worked out at placing around everything they can draw at any time, lies wholly outside the side planes or behind the eye (`scene::outside`). Depth is clamped, so neither the near nor the far plane culls. A moving mesh is posed only for a part in view.
- Draws opaque and cut-out surfaces that share a mesh, texture and pipeline as one instanced call, clip from model still multiplied on the CPU (`scene::SurfaceBatches`). Surfaces within 16 units of each other keep the order they were placed in, since at equal depth the first drawn stays; a view whose depth steps at the farthest part in view span 16 units draws in placed order instead.
- Builds the batches when parts are placed, and keeps each blended surface's centre in the world from then. Each frame culls, poses, simulates particles, orders blended draws, fills instance data and records.

Measured headless on D3D12 with an RTX 4060 and a Ryzen 7 2700X, 15 workers, 1280 × 800, 300 frames from 0 s; mean ms a frame over two runs. af27338 is measured through 27d5f66, which adds only the timing; there the list includes building every draw, and nothing is culled. The frame also holds submitting and up to 0.6 ms of other work. Framing is the default camera. Close is 1,500 units from a busy intersection at pitch 30 and yaw 35: South Central (6970, -2882, 0), LA Mod's freeplay (2291, -5098, 0), mission 02 (1552, -788, 0).

| View | Build | Pose | Particles | List | Cull | Order | Upload | Record | GPU | Frame |
|---|---|---|---|---|---|---|---|---|---|---|
| South Central, framing | af27338 | 13.9 | 9.9 | 4.2 | – | 0.2 | 0.6 | 18.7 | 12.9 | 60.0–62.5 |
| | e30cf8f | 2.1 | 0.9 | 1.2 | 0.7 | 18.5 | 1.6 | 6.3 | 12.9 | 44.1–44.6 |
| | d7dee72 | 2.0 | 0.9 | 0.5 | 0.7 | 0.6 | 1.5 | 7.9 | 5.1 | 19.2–19.7 |
| South Central, close | af27338 | 14.1 | 9.9 | 4.2 | – | 0.2 | 0.5 | 19.0 | 10.5 | 58.1–60.4 |
| | e30cf8f | 0.3 | 0.2 | 0.3 | 0.4 | 1.1 | 0.1 | 0.4 | 2.1 | 4.9–5.3 |
| | d7dee72 | 0.3 | 0.1 | 0.1 | 0.4 | 0.2 | 0.1 | 0.4 | 0.5 | 2.2–2.3 |
| LA Mod, framing | af27338 | 7.5 | 3.1 | 3.2 | – | 0.1 | 0.2 | 13.1 | 8.8 | 36.1–37.1 |
| | e30cf8f | 1.3 | 0.4 | 0.9 | 0.6 | 12.9 | 0.9 | 3.7 | 8.7 | 29.2–30.2 |
| | d7dee72 | 1.3 | 0.4 | 0.3 | 0.6 | 0.4 | 0.9 | 4.7 | 3.4 | 12.0–12.7 |
| LA Mod, close | af27338 | 7.7 | 3.2 | 3.4 | – | 0.1 | 0.2 | 13.7 | 6.0 | 34.7–35.1 |
| | e30cf8f | 0.3 | 0.2 | 0.2 | 0.3 | 0.7 | 0.1 | 0.2 | 0.5 | 2.5–2.7 |
| | d7dee72 | 0.3 | 0.1 | 0.1 | 0.3 | 0.2 | 0.0 | 0.2 | 0.4 | 1.8–1.9 |
| Mission 02, framing | af27338 | 2.0 | 0.3 | 0.3 | – | 0.0 | 0.0 | 1.2 | 0.4 | 4.1–4.9 |
| | e30cf8f | 0.4 | 0.2 | 0.2 | 0.1 | 2.0 | 0.1 | 0.6 | 0.4 | 4.0–4.1 |
| | d7dee72 | 0.4 | 0.2 | 0.0 | 0.1 | 0.1 | 0.1 | 0.6 | 0.3 | 1.9 |
| Mission 02, close | af27338 | 2.0 | 0.3 | 0.3 | – | 0.0 | 0.0 | 1.1 | 0.4 | 4.1–4.5 |
| | e30cf8f | 0.2 | 0.1 | 0.1 | 0.1 | 0.3 | 0.0 | 0.1 | 0.2 | 1.3 |
| | d7dee72 | 0.2 | 0.1 | 0.0 | 0.1 | 0.0 | 0.0 | 0.2 | 0.2 | 0.9 |

- South Central's framing view takes 19.2 to 19.7 ms a frame instead of 60.0 to 62.5, about 51 frames a second instead of 16 with each frame waited for. Its CPU time is 13.9 to 14.3 ms instead of 45.6 to 49.5. It draws 5,685 calls for 17,659 surfaces instead of 19,110.
- At e30cf8f ordering took 18.5 ms on that view, rebuilding the batches from every surface in view each frame; built at placing, they take 0.6 ms to walk.
- The GPU column is the wait after submitting, which follows the GPU's clock. Sampled every 0.1 s with `nvidia-smi` on South Central's framing view, the graphics clock had a median of 480 MHz during e30cf8f's frames and 900 MHz during d7dee72's, with the same draw calls. The GPU idles less between shorter frames; the draws did not get cheaper.
- Recording the same 5,685 calls takes 7.9 ms at d7dee72 against 6.3 at e30cf8f, in both runs, and 4.7 against 3.7 on LA. Why is not known. It is now the largest part of a full view.
- Batches now hold every surface placed, so a close view can split into more of them: South Central's close view binds 63 pipelines instead of 36 and makes 522 draw calls instead of 521.

Loading frames draw the scene, so a load takes longer the more the camera sees. "Loaded after" in seconds, from the same two runs:

| View | af27338 | e30cf8f | d7dee72 |
|---|---|---|---|
| South Central, framing | 18.5, 18.0 | 18.9, 21.3 | 10.0, 10.0 |
| South Central, close | 18.6, 18.3 | 5.7, 5.7 | 6.0, 5.4 |
| LA Mod, framing | 5.6, 5.8 | 6.1, 6.8 | 3.9, 3.6 |
| LA Mod, close | 6.4, 5.9 | 2.6, 2.6 | 2.5, 2.6 |
| Mission 02, framing | 0.77, 1.00 | 0.77, 0.75 | 0.71, 0.68 |
| Mission 02, close | 0.78, 0.98 | 0.65, 0.65 | 0.61, 0.65 |

Verified on D3D12:

- Captures of the three maps at both cameras, at 0 and 3.5 s, with no lights switched and with `--lights all`, 24 in all and no two alike: byte-identical between 27d5f66, e30cf8f and d7dee72, and at d7dee72 between `--workers` 1, 2 and the default 15. A view 100 units from LA's intersection at pitch 5, which draws in placed order, is byte-identical between the three builds at 0 and 3.5 s.
- Switching at d7dee72: LA to mission 02 after 1,500 uploads, mission 02 to South Central once loaded, South Central to LA after 2,000, and LA to South Central to mission 02 to LA after 500, 1,500 and a complete load. Each capture is byte-identical to a direct capture of the last map, and each complete load leaves the direct counts.
- The test suite with the game data and LA Mod: 137 of 138 cases pass; the symbolic link case skips without the privilege to make links.

Still open:

- No window has been opened, so the rate with CPU and GPU overlapping is not measured. South Central's 14 ms of CPU would allow about 70 frames a second. Nothing has run on Metal.
- Batching relies on surfaces more than 16 units apart never meeting at one depth value, from the depth step at the farthest part in view (`scene::depth_step`). Every capture so far agrees; it is not proven for every view.

- [ ] Render the ITW vehicle from its prototype on both platforms. Compare chassis orientation, material, door pivots and wheel placement with an original editor view. Preserve the observed transforms in an authored regression fixture.
- [ ] Render a map with terrain, props, animation and named attachments. Compare the same camera view on both backends. Check alpha ordering with glass, smoke and flashing lights at multiple times.
- [x] Implement resource sharing and bounded uploads. Keep GPU resources alive until submitted frames finish. Exercise a profile switch during loading and verify cancellation and retirement of the old world's resources.

## T06. Characterize and implement EM4 scripting · Spec sections 5, 7–9, 15

Research can start from T00. Use the T02 harness for execution; full map rendering is unnecessary.

**Item 1 partial, from files, the EngineProbe trace and the game log.** The [script inventory](OpenEM4-Script-Inventory.md) covers the 631 scripts and 36 PSCRIPT files of Data and the four mods by role: a grammar that parses all of them, the interpreter behaviour they rely on beyond ISO C++, 21 function bodies with syntax errors, callbacks by base class, 822 engine functions and 301 constants with call counts per root, the PSCRIPT layout and the engine rewrite it records, and which files the original opened in the traced session. Still open, because they need the running original: executed branches beyond the startup script and two mission 01 callbacks seen in the game log, and whether the original runs a `.script` or its `.pscript`. Section 8 of the inventory lists the probes for item 2.

**Item 3 partial: the front end, from source text to syntax tree.** `script::parse_script` in `src/script` reads a script into plain structs, and `openem4 --parse-script <file>` prints its objects, functions, globals and the bodies that do not parse. Every declaration, statement and expression has a line and column, operators are enum kinds and literals are converted. An `else if` chain is one node with its branches, and a `switch` keeps its labels as indexes into its body.

- Accepted: the grammar of inventory section 2. `//` and `/* */` comments, LF and CRLF line ends, bytes above 127 in comments and strings only. Decimal, hexadecimal and `0`-prefixed octal integers up to 32 bits, reals with a point or an exponent and an optional `f`, strings without escapes. `object`, `class` and `struct` with fields, methods, constructors, destructors and enums; free functions; declarations with `*` or `&`, array sizes and `=`, `{ }` or constructor-argument initializers; `if`, `for`, `while`, `switch`, `break`, `continue`, `return`; the operators of section 2 with C++ precedence, C casts, `reinterpret_cast` and `delete`.
- No table of type names: two names in a row, or a name, `*` or `&`, a name and then `=`, `;`, `,`, `[` or `(`, start a declaration. A parenthesized name is a cast only before a name or a literal.
- Tolerances, each commented with its place in the inventory: a function body that does not parse is skipped to its closing brace and kept with the error's location and message, and the rest of the file loads; `Object` for `object`; `< =` and `> =`; a method without a return type; a destructor named after another class, kept as written; statements at file scope, kept in order with the globals.
- Rejected with a message naming the construct: preprocessor directives, character literals, escapes, wide strings, integer suffixes, the C++ keywords the scripts never use (`goto`, `new`, `sizeof`, `this`, `typedef` and the rest), `^`, `<<`, `>>`, `~` and unary `+` as operators, the comma operator, adjacent strings, functional casts, pointers to pointers, references to pointers, functions without a body, default arguments, constructor parameters and initializer lists, nested brace lists, names with two `::`, labels, and `case` or `default` outside a switch's braces. A lexical error rejects the file; a syntax error in a function body only that function.
- Limits: 4 MiB a file, 256 bytes an identifier, 4,096 a string, 64 characters a number, nesting 128 deep and expressions 256 tall, where the installed scripts reach 23 and 21. Work is linear in the file's size. Every prefix of an authored script, and the script with each byte changed to six other values, parses or is rejected within 128 bytes of heap per byte; the whole script peaks at 53.

| Root | Files | Functions parsed | Bodies that do not parse (files) |
|---|---:|---:|---:|
| Data | 134 | 1,143 | 5 (5) |
| LA | 117 | 1,164 | 2 (2) |
| BH | 154 | 2,917 | 4 (4) |
| MT | 116 | 1,254 | 7 (5) |
| SC | 110 | 1,021 | 3 (3) |

A test asserts the Data and LA rows when the game variables are set; BH, MT and SC come from a scratch pass in `build/t06-front`. No file is rejected. Counted node kind by node kind, the trees match those the inventory was counted on in every file except MT `MTDummyFreeplay`, whose `checkBrush` puts `default:` after its switch's closing brace and is the 21st body that does not parse. The inventory's grammar, counts and Appendix A now account for it, and the Appendix says that its integer literal rows leave out array sizes and enums inside objects.

**Item 3 partial: execution.** `script::Runtime` in `src/script` walks the syntax tree. `Runtime::load(roots, logical, process_id)` opens a file only through `content::find_logical`, and each load is a module of its own: `PROCESS_ID`, then enums, globals, file-scope statements and one instance per `object`, in source order. An instance's base constructor gets `"CLASS_<Name>"` and `"<Name>"`, as the PSCRIPT rewrite shows. A global or instance that fails to load goes into `Module::errors()` and the rest of the file loads; reading that global or calling that instance fails with the original error. `unload` runs destructors newest first, then the host's `~Base`.

- Values: `bool`, `char`, `short`, `unsigned short`, `int`, `float`, `double`; `char` arrays and `const char*` sharing their characters; engine handles of class, slot and generation; records for script and host structs; arrays; pointers to variables, fields and elements that detect a variable no longer alive. `int` arithmetic wraps. Division by zero and `INT_MIN / -1` fail, as x86 faults on them. A float out of `int` range or NaN becomes `INT_MIN`, as x86 converts it. `float` arithmetic stays in `float`, `double` in `double`, IEEE 754.
- Dialect behaviours of inventory section 2, each commented in `runtime.cpp`: locals have function scope and a second declaration makes a new variable of the same name; locals start at zero; `switch`, `==` and `!=` compare strings by text; `Vehicle v(Caller)` and `Person p = obj` call a constructor the host registers, while a wrapper from its own class or a base copies the handle; reference parameters bind without `&`; arrays pass as pointers; `.` and `->` mean the same; a body that does not parse fails when called, at its stored location; free functions called before their definition, methods without a return type, a destructor named after another class, static locals, file-scope statements and MT's `Class::f()`. printf formatting (`script::format`, `HostCall::format`) takes `d i u x X o c s f F e E g G a A` with flags, width, precision and `h`, `hh` or `l`, and fails on a missing or mismatched argument.
- Host interface: `Host::add_class`, `add_struct` (a struct declaration), `add_enum`, `add_constant`, and `add` with a C-like signature for functions, methods, static functions, constructors and destructors. Overloads are tried as given, then with conversions. `Host::alive` checks handles. `HostCall` holds the converted arguments, writes through references, pointers and `char*`, and formats. A host function fails its call by throwing `HostError`.
- Errors: `RuntimeError` carries a fault (`script`, `unregistered`, `arguments`, `stale_handle`, `limit`, `unsupported`, `unparsed`, `host`), file, line, column, message, and the file, function and location of every frame, including frames of a callback the host started from inside another. An unregistered name is reported with the call's argument shapes, as in `function 'Missing(int, const char*, float)'`. Unsupported: `delete`; `reinterpret_cast` except between pointers to the same kind; writing one character of a string; an instance of an `object` or `class` other than its file's; operators on structs.
- `Limits`, per callback and per step of loading: 10 million steps, about 0.2 s here; 64 nested script calls; 16 MiB of script values made and alive; 4,096 bytes per string or `char` array. In the installed scripts the longest chain of script calls is 7 functions and none recurses, the largest array is the editor's 513 × 513 `noise` height map, 8.4 MB as script values, and the largest `char` array holds 255 bytes. Statements, expressions and calls nest at most 512 levels in all. A test drives a script to that bound and requires under 256 KB of native stack; MSVC x64 Release uses 187 KB. Exceeding a limit fails that callback only; the tests check that later callbacks run, that live script memory returns to where it was, and that the heap stays under twice the memory limit.
- Scripts reach only what the host registers. The runtime defines no function, type or constant; no `Value` holds a native pointer; the one file it opens is the script `load` names, through the content resolver. A test calls `fopen`, `system`, `LoadLibrary`, `CreateProcess`, `remove`, `System::SetEnv`, `Process::Boost` and `Process::Kill` and gets `unregistered` for each.

Every `.script` loaded with an empty host:

| Root | Files | Objects | Constructed | Unregistered function | Unregistered name | Unregistered type | Other errors |
|---|---:|---:|---:|---:|---:|---:|---:|
| Data | 134 | 137 | 2 | 22 | 60 | 53 | 1 |
| LA | 117 | 253 | 8 | 187 | 33 | 25 | 0 |
| BH | 154 | 627 | 12 | 534 | 57 | 29 | 0 |
| MT | 116 | 354 | 59 | 233 | 49 | 13 | 0 |
| SC | 110 | 274 | 11 | 213 | 34 | 16 | 0 |

A test asserts the Data and LA rows when the game variables are set; BH, MT and SC come from a scratch pass in `build/t06-exec`. The objects match the inventory's `object` declarations. Every unregistered name is host API: the `CommandScript` methods `SetGroupID`, `SetIcon`, `SetCursor` and `SetPriority`, `ACTOR_*`, `RESTRICT_*`, `TERRAIN_*` and `CGROUP_*` constants, the types `Vector`, `MoveResult`, `TargetPoint`, `Person`, `GameObject`, `Vehicle`, `PersonList`, `GameObjectList` and `SDialog`, and `Math::rand`. The other error is mission d01's `NAME_TRIGGER_HALFWAY`, a `char` initialized from a string, which the inventory's section 2 table now lists.

Chosen without evidence from the original, each marked in the code:

- A handle the host no longer recognizes fails the call as `stale_handle` before any host function sees it, `IsValid` included. A null handle reaches the host. Probe 7.
- A wrapper of another class is whatever the host's constructor returns. A C-style cast between engine classes fails unless the object is of the target class. Probe 7 and inventory section 7.
- Locals have function scope; a declaration run again, or in an inner block, makes a new zero-initialized variable under that name, so an inner declaration replaces the outer one. Probe 5.
- A non-void function that ends without `return` fails at its closing brace. 146 functions in 86 files can, base `Shoot::CheckPossible` among them. Probe 11.
- A body that does not parse fails when called, not when its file loads. Probe 11.
- Globals live from load to unload, every load constructs the instances again, and two loads of a file are independent modules. Which of two loaded commands answers to a name is the host's choice. Probes 3 and 4.
- Constructors run once each, at load, in source order. `class X : Base` makes no instance, since the rewrite is seen only for `object`. A name declared only in another file is not visible. Probe 4.
- An object whose base class the host does not register loads without a host part, and its base calls fail as unregistered.
- `switch`, `==` and `!=` on strings compare text. Probe 6.
- printf with a missing or mismatched argument fails, where C is undefined.
- Of two classes with one name in a file the first is kept and the second is a load error. Arguments evaluate left to right; inventory section 7 found no script that depends on the order.

Still open: operators on `Vector`; passing a host struct by pointer into a callback, as `ActionCallback*` and `Mission::MissionScoring*` arrive; a lexical error inside a function body rejects the whole file; PSCRIPT files are not parsed; Apple Clang has not compiled the front end or the runtime.

**Item 3's gameplay half, and items 4 and 5 partial: a headless world.** `src/game` runs command and mission scripts on a world held in an EnTT registry since T07 item 2. `game::Session` builds the world from an E4M map, registers the host functions below, loads scripts through the content resolver, issues commands and advances simulated time. `openem4 --run <map> --root <dir>... [--mission <logical>] [--issue <s> <command> <object> <x> <y>]... --for <s>` prints its trace, then each host function run with its count, and exits 1 if a callback failed. Tests drive the same code. The map reader now returns each placed object's command names.

- World: an object per placed map object with its kind, map ID, name, prototype, position and commands, and a floor object that a click targets. Commands are the map's list, or the prototype's E4P `commands` when the map's is empty; 10 of the 12 base placed objects that have a list differ from their prototype's, such as d03's ITW without `GoHome`. The harness finds an object by name without case (mission 01 asks for `injured` where the map has `Injured`) or as `#<map ID>`.
- Actions are moves and waits in a queue per object. A move is a straight line at 100 units/s for persons and 400 for vehicles; a wait runs its time. Time advances in 50 ms steps: actions advance, then the timers due fire. Actions a callback pushes start when it returns.
- Trace: one line, stamped with simulated time, per file loaded, constructor entered, callback entered (object, method, arguments, load) and returned (value), command issued (defining file and root), action pushed (insertion mode and the resulting queue), started, suspended, finished or removed (aborted where the unit stood, or never started), timer started, stopped or fired, object deleted, script error and undo. Times are integer milliseconds and positions print to 0.01; two runs of each scenario below gave the same bytes.
- Commands load as the EngineProbe trace shows: each file of the first root's `Scripts/Game/Command` in NTFS order, then each file name of the next root looked up mod first, so LA's 46 overrides are read twice. Evidenced: that order and which file each lookup reads. Chosen: each load constructs its objects again (probe 4); the first object loaded under a name answers to it, so a mod file at a new path beats Data's (probe 3); names compare without case (probe 2).
- Issuing calls `CheckPossible`, `CheckTarget`, then `PushActions`, each with the caller, the floor and childID 0, stopping at a false result (probe 9); base `MoveTo` stores in `CheckTarget` what `PushActions` reads, so that order is needed. A command whose `SetValidTargets` lacks `ACTOR_FLOOR` refuses the click. The harness gives a command to any object and says whether it holds it.
- Registered where honest on this world (coverage in [inventory section 9](OpenEM4-Script-Inventory.md)): the base class constructors and the 19 set-up calls of command constructors, kept on the command; `Commands::CheckMoveConditions`, which sends a person or vehicle straight to the clicked point, returns `MOVE_ABORT` for anything else and fails for a target other than the floor; `Actor::GetType`; `GameObject::GetFirehoseID`, 0 since nothing here attaches a hose; `HasCommand`; `PushActionMove(int, Vector, bool)`; `PushActionWait`; the `Vector` constructor; `Mission::StartSingleTimer`, `StartIntervalTimer`, `StopTimer`. Constants take this host's own values: no installed script passes a number to the calls that take them or compares `GetType` with one; `CGROUP_*` are 1 to 16, below the 19 to 98 that scripts pass as literal group IDs.

Scenarios, on mission 01's map with Data alone unless stated:

- Base `MoveTo`, `worker01` from (-1500.99, 1259.85, -782) to (-1100, 1000) at 1 s: `MoveTo::CheckTarget` returns true, `MoveTo::PushActions` pushes one move `newlist` with flag true; it starts at 1.000 and finishes at 5.800 at the target. Data's `MoveTo` has no `CheckPossible`.
- A second order at 3 s to (-1500, 800): the same two callbacks; the first move is removed, aborted at (-1333.15, 1151.09, -782.00), and the second starts there and finishes at 6.900. No callback reports the aborted move.
- LA Mod first: the issue names load 84, LA's `move.script` from root 0, and the trace differs from Data's only by `MoveTo::CheckPossible` returning true before each `CheckTarget`, with `HasCommand` run once per order; every action line is identical. On a vehicle, LA's `CheckPossible` stops at `Vehicle(GameObject*)`, unregistered; Data's `MoveTo` pushes its move, stops at the same constructor, and the move is undone. Since T08 item 3 both move the vehicle.
- Mission 01 constructs, with `Path` and `GameObjectList` registered as types for its fields, and `Start` stops at its first statement, `Game::CreateAreaLightsAroundTrigger` (`1.script:222`), so no timer starts. Area lights, weather and audio have no counterpart here, so that call stays unregistered; the object, person and path lookups after it would be honest to add but cannot run first. The trace lists the 18 callbacks mission 01 defines that this world never calls, among them `Update`, `OnPreAction`, `OnPostAction` and `OnPostCommand`.
- Authored map and scripts pin each insertion mode on a queue of a running move and two pending waits (probe 14): `NEWLIST` removes all three, aborting the move where the unit stands; `APPEND` adds last; `INSERT` puts the wait first and suspends the move, which starts again from where it stopped when the wait ends; `INSERTAFTERFIRST` puts it second; `REPLACEFIRST` removes the move, aborted. A move replaced before arrival behaves as in the installed case.
- Authored mission timers: single timers due together fire in start order, an interval timer fires each period until `StopTimer` inside `OnTimer`, and a timer started while others fire waits one step, so a callback that restarts its own timer cannot hold time still. One timer per name; starting a name again replaces it (probe 8).

A callback that fails changes nothing in the world. The session restores the actions it pushed, the timers it started or stopped and the objects it deleted, and traces the error with its location and the number of changes undone; units carry on with their queues. Script variables keep what the callback wrote. A file whose load reports errors keeps no world change either. Tests push a `NEWLIST` wait and then fail by a helper body that does not parse, an unregistered method, a wrong argument, a handle to an object deleted since, a null object, an insertion mode that is no `ACTION_*` value, and the step limit; each leaves the walking unit's queue as it was. Scripts reach files only through the resolver, which rejects `..`, absolute and missing names before anything loads.

Chosen without evidence, each marked in the code:

- Undoing a failed callback. The manual credits CINT, which would most likely keep what ran before the error (probe 11). Undoing it means a gap in this host never leaves a unit with half a command's queue.
- What each insertion mode does (probe 14).
- The 50 ms step, the speeds, and advancing actions before firing timers (probes 8 and 14, T08).
- `OnTimer`'s second argument is the timer's period; 3 of 35 installed missions read it (probe 8). One timer per name (probe 8).
- The call order and childID 0 (probe 9).
- `PushActionMove`'s third argument is kept and printed; its meaning is unknown.
- An empty command list on the map means the prototype's.

To compare items 4 and 5 with the original, which this machine cannot run:

1. On the hashed Steam Deluxe executable, Data only, author in the editor a flat map in a probe mod with one firefighter named `probe_unit` that holds `MoveTo`, paired in the mod's campaign spec with a mission whose `Start` starts the authored test's three timers and whose `OnTimer`, `OnCheckCommand`, `OnPreCommand`, `OnPostCommand`, `OnPreAction`, `OnPostAction` and `OnAbortAction` each `System::Log` their arguments and `probe_unit`'s position. Order it to a point A, then before arrival to B, and keep `logfile.txt`.
2. Here, once `System::Log` and `GetPosition` are registered: `openem4 --run <map> --root <probe mod> --root <Data> --mission <script> --issue <tA> MoveTo probe_unit <Ax> <Ay> --issue <tB> MoveTo probe_unit <Bx> <By> --for 30`.
3. Compare in order: `timer fire` lines against the logged `OnTimer` calls, including the two due together; `enter MoveTo::CheckTarget` and `PushActions` against any logged command callbacks; where the original logs `OnPreAction`, `OnAbortAction` or `OnPostCommand`, against this trace's `push`, `start`, `remove` and `finish` lines; the position at the second order against `remove ... aborted at`; arrival time against `finish`.
4. Item 5: repeat with LA Mod v2.1 mounted. For a person the visible result is the same; to see which file ran, move an LA vehicle that holds `VcmdAutoSirenOff`, since LA's `MoveTo` then runs `VcmdSiren`. Here that path needs the `Vehicle` constructor and `Game::ExecuteCommand`.

The first divergent callback or state transition is not recorded: the original has not been run. This world never calls a mission's action or command callbacks, so the first divergence the steps above can show is expected there.

- [ ] Inventory syntax and host calls by edition, mod and script role. Distinguish text occurrence, loaded script and executed branch. Determine when the original selects SCRIPT versus PSCRIPT using permitted observations. Record any unsupported family and the affected missions.
- [ ] Probe handles, null/deleted targets, global initialization, type conversions, timers, callback order, immediate read-after-write and state after reload. Use small independent scripts where reference behaviour is ambiguous.
- [x] Implement the custom runtime with source locations, stable handles, bounded execution and scoped host calls. Report unsupported constructs or APIs explicitly. Confirm that an invalid script can neither escape its permitted filesystem access nor silently complete a gameplay action.
- [ ] Run a representative command and a mission timer in the headless harness. Compare replacement, append and insertion of actions, including a move interrupted before arrival. Record the first divergent callback or state transition.
- [ ] Repeat with an LA override sharing its relative path with a base script. Verify which command executes and its visible result. Keep a coverage list of scripts and host calls required by each supported scenario.

## T07. Build the simulation runtime · Spec sections 7–9, 11, 14

Requires behavioural observations from T03/T06. Use synthetic scenes until the corresponding original content loads.

**Item 1 measured on Windows and on the hosted macOS ARM64 runner, selection awaiting the owner: [Flecs and EnTT compared](OpenEM4-ECS-Comparison.md).** On macOS, [run 46520186500](https://github.com/OMouta/OpenEM4/actions/runs/46520186500) passed every check for both libraries at 1,000 entities with the same spawn-order hash as Windows, and EnTT led every per-object operation by 1.4 to 3.0 times. Flecs 4.2.0 (MIT) at revision `6566d4b7bdc597d0b74d5e0a4104d4ae6ac49402`, built from `distr/flecs.c` with only the C++ API, cached queries and query plans, and EnTT 4.0.0 (MIT, header-only) at `85c6bba014049b5de8fad49d25424df2f1f6a8c1` are pinned in CMake for `openem4_tests` and `openem4_ecs`. Since item 2, `openem4_content`, and so the player, links EnTT as well; Flecs only those two. `openem4_ecs [entities...]` runs a workload with LA freeplay's component shares at 1,000, 6,000 and 50,000 entities and prints a line per figure. ctest runs its 1,000-entity tier, which fails only on a check. `tests/ecs.cpp` pins each library's slot reuse, generation wrap, order after a delete and re-spawn, and Flecs's staged deletes.

- Handles: an EnTT 64-bit identifier can be the script handle, with a 32-bit version and invalid at once. A Flecs id has a 16-bit generation that wraps after 65,536 reuses of a slot, and both libraries reuse the slot deleted last first, so a Flecs host keeps its own 32-bit generation per slot.
- Order: neither keeps spawn order after storage changes. Both are deterministic, with the same hashes across repetitions and processes. Script-visible order comes from the host's spawn sequence. Flecs 4.2.0's `order_by` repeats entities unless `FLECS_QUERY_PLANS` is on.
- At 6,000 entities a tick of the workload costs 0.16 ms with Flecs and 0.10 ms with EnTT, plus 0.45 and 0.23 ms for a full pass in spawn order. EnTT is 1.4 to 3.4 times faster per object: dispatch, adding a component, name lookup. Flecs is 1.3 to 2.4 times faster on passes over a 50,000-entity world.
- Recommended: EnTT, for its handle, immediate changes from callbacks, per-object speed and fewer breaking releases. The document says what would change that.

Still open: macOS ARM64 numbers, which hosted CI will log from the ctest tier once these commits are pushed and which have not been collected; compile time and size with Apple Clang; the owner's confirmation of the selection. The checkbox stays open.

**Item 2, Windows: the runtime on EnTT.** `src/game` holds the world in an EnTT 4.0.0 registry over `game::Entity`, a 64-bit identifier with a 32-bit slot and a 32-bit version. EnTT is now linked into `openem4_content` and so into the player; its licence is copied to `bin/licenses/EnTT.txt` as before. This builds on item 1's recommendation, which stays open.

- Entities. Every object has `Identity` (spawn number, kind, map ID, name, prototype) and `Position`, `Commands` if it holds any, and `Actions` while its queue is not empty. The script handle is the identifier as slot and version. Passes follow the world's own spawn-order list, and `World::names` is the name index, lower case, in spawn order. A test deletes the van, spawns a truck into its slot under the next version, and a handle a script kept to the van fails as stale.
- Traces. The six T06 scenarios in the table below print the same bytes before and after each commit. One test changed: a stale handle reports EnTT's first version, so `slot 2, generation 1` became `slot 2, generation 0`.
- Lifetime. `Session::load_world` builds a world from a map after unloading the one loaded, `unload_world` releases it, and `generation()` counts both. Unloading runs the scripts' destructors, newest load first, then drops modules, the runtime, commands, the mission, entities, timers and pending commands. The registry outlives the world, so every identifier of an unloaded world stays invalid when the next world reuses its slots, and command and mission parts carry the generation in their handles. The trace stays readable until the next load. A test checks that nothing is live after an unload, that the old walker and command handles match nothing in the next world, and that 20 cycles of load, play and unload leave the heap after each unload at the same byte count.

The tick and game speed. The baseline's mission captures show the original presenting uncapped at speed 1: medians of 5.7 to 5.9 ms, p99 of 10.9 to 12.1 ms, gaps up to 80 ms, CPU time equal to the interval. At game speed 2 the same ambulance trip took 8.0 s against 14.5 s, 1.9 to 2.0 times faster once human reaction is taken out, while the frame interval rose by about a tenth. So the original does not count mission time in frames of one length, and speed 2 about doubles simulated time per real second without halving the frame rate. Nothing recorded gives the tick length, whether the original's step is fixed or follows the frame, whether speed 2 runs twice the ticks or longer ones, what timers do while paused, or what happens after a stall.

- Chosen: a fixed 50 ms tick, T06's, which every trace already uses. Game speed n runs n ticks per 50 ms of real time with the same tick, so both speeds give the same outcomes at a different rate. Pause runs nothing, commands issued meanwhile included. One frame catches up at most 250 ms of real time, 5 ticks at speed 1. Real time beyond that is dropped: simulated time falls behind the clock, and no tick is skipped or lengthened.
- `Session::frame(elapsed, until)` is the frame driver. It runs the commands stamped for the current time, then the ticks that the elapsed real time makes due at the game speed, none past `until`. `run_until` runs ticks without real time, for tests and the harness.

The order, stated once in `session.cpp` above `run_commands`. At each tick boundary t, first the actions advance to t, entities in spawn order; then the timers due by t fire, earliest due first, then in start order, and a timer started while timers fire waits a tick; then the commands stamped t run in the order issued. A command is stamped with the first boundary at or after the time it is issued for, by default the current time. Actions a callback pushes start when it returns. Scripts and the simulation run on the caller's thread; since item 3 route jobs run on the scheduler's workers and are applied at the next boundary, and item 4 adds a trigger step between actions and timers. Nothing depends on container layout or hash order. Authored tests pin it:

- Timers due at 1.010 and 1.020 both fire at 1.050, the one due at 1.010 first.
- A timer due at a command's time fires before the command runs.
- Two commands to one unit at one time run in issue order, and the second's `NEWLIST` aborts the first's move where it started.
- A move that ends at a command's time finishes before the command runs. One tick earlier, the command aborts it at (297, 396).

Frame rate. An authored scenario with an interval timer, a single timer that starts another, and five stamped orders, two of them at one time and one an insert that suspends a move, gives the same trace and the same captures at 6 s and 12 s when driven by `run_until`, at 30, 60 and 144 frames a second, at 60 frames and speed 2, and at irregular intervals of 0.1 to 120 ms with a 1.5 s stall every 40 frames. Another test runs frames, pause, speed, and a 2 s stall that runs 5 ticks, each firing its timer.

The capture. `Session::capture()` returns text with the time, step and speeds; the next spawn, action and timer numbers; entities in spawn order with kind, map ID, name, prototype, position, commands and action queue; timers in start order; commands not yet run; command parts with their set-up calls; the mission; and each load's variables with their values (`PROCESS_ID`, globals and object instances in source order, static locals that have run). Floats are written as their bits. A handle is written as the spawn number of what it names, `stale` or `null`, and a command or mission part by its number. Left out: identifier slots and versions, the generation, pause, speed, real time owed, the trace and the counts of host calls. Not written: what a pointer points at, only its element, and whether two strings share characters. `game::digest` is 64-bit FNV-1a. A repeat run, a world loaded again in the same session and a fresh session give the same bytes. The runtime gained `script::Module::variables()` for this.

Floating point between MSVC x64 and Apple Clang ARM64. The world's arithmetic is IEEE 754 addition, subtraction, multiplication, division and `sqrt` in double, then conversion to float. Time is integer milliseconds and nothing calls a transcendental function. Both targets do double arithmetic in hardware without extended precision, and IEEE 754 requires each of those operations to round correctly, so the results agree as long as both compilers emit the same operations. Apple Clang's default `-ffp-contract=on` may fuse `a + b * c` written as one expression into a single FMA rounding; MSVC x64 does not. Two sums had that form, a move's squared distance and the terrain height under a click. Each product is now its own statement, which leaves the Windows bits as they were. Not checked: whether Clang contracts anything in the interpreter's arithmetic, and whether the two C libraries print `%.2f` and `%.3f` the same at exact halfway values, which would change a trace but not a capture. Agreement is unconfirmed until the macOS digests are compared.

Digests on Windows at revision `6a6f322`. Each scenario runs `openem4 --run mod:Maps/m01.e4m --root <LA Mod v2.1, where given> --root <Data> <orders> --digest`, unframed, with `--frames 30`, `60`, `144` and `irregular`, and with `--frames 60 --speed 2`. The six outputs of each scenario were byte-identical, and so was a repeat of the unframed run.

| Scenario | Orders | Digest | Capture bytes |
|---|---|---|---:|
| Base `MoveTo` | `--issue 1 MoveTo worker01 -1100 1000 --for 10` | `a3d54247e6ca98f0` | 139,756 |
| Interrupted | and `--issue 3 MoveTo worker01 -1500 800` | `68a00416d18cd8f9` | 139,756 |
| LA Mod first | both orders | `685b4979cf50b617` | 251,084 |
| Data on a vehicle | `--issue 1 MoveTo #15434 -1100 1000 --for 10` | `8da3888ec5d87910` | 139,756 |
| LA on a vehicle | the same | `db8c3c153216dda5` | 251,084 |
| Mission 01 | `--mission mod:Scripts/Game/Mission/1.script --for 5` | `0880328a4d99ed7c` | 141,266 |

The frame-rate test printed `T07 digests: trace a3b15c9751529f5d, capture at 6 s 412cf3f728711024, at 12 s e4505ffccb9efa55` into ctest's output at that revision; item 4 added a field to the capture and gives the line the hosted macOS log should repeat now.

Chosen without evidence, each marked in the code:

- The 50 ms tick, game speed as more ticks of the same length, and speeds as whole numbers (probe 8; the T03 two-speed run records no discrete outcome).
- Pause holds commands as well as ticks (probe 8).
- The 250 ms catch-up bound, and dropping real time beyond it. No stall of the original was measured.
- Actions, then timers, then commands at a boundary, and a timer due between boundaries firing at the next one (probes 8 and 9).
- A command issued for a time between boundaries runs at the next one. A command whose caller is deleted before it runs is dropped with a trace line.
- Unloading runs destructors, newest load first (probe 4).

Still open:

- macOS. Apple Clang has not compiled EnTT, the world or these tests in this project. The hosted run has to build, pass and print the same `T07 digests` line. The scenario digests above need the game, so CI cannot repeat them.
- Resolved in item 4: scripts now spawn, delete and issue commands, an undo covers each, and a bound limits what one boundary can set off.
- A player's click is stamped with the boundary current when a frame collects it, so which tick it lands on depends on when frames run. Replays keep the stamps.

**Item 3, Windows: the job scheduler.** `jobs::Scheduler` in `src/jobs` runs jobs on a number of worker threads fixed when it is made: one mutex, a first-in first-out list of jobs ready to start, and room for 1,024 jobs not yet started, beyond which `submit` waits. A job may name jobs it runs after; if one of those failed or was cancelled, it ends the same way without running. With 0 workers the scheduler is serial: no thread is created and each job runs inside `submit`, on the caller's thread. `wait` rethrows what a job threw, or throws `jobs::Cancelled`. `cancel` takes a job that has not started, with the jobs after it, and never waits. `shutdown`, which the destructor runs, cancels what is queued, lets running jobs finish and joins the workers. Nothing reports whether a job has finished except waiting for it. Jobs do not submit or wait for jobs.

- Consumption. What the simulation can observe is applied at a tick boundary fixed when it is asked for, and the simulation waits there for it. A move asks for its route when it starts at boundary t. The route is applied at t + 50 ms, as step 0 of that boundary, before actions advance, entities in spawn order (`game::apply_routes`; `session.cpp` states the order). Results only presentation uses go through `scene::LoadQueue`, and frames take what has arrived. The simulation reads no `LoadQueue`, and the scheduler gives it no way to see a result before its boundary.
- Staleness. A route request holds the world's generation and `World::topology`. Spawning or deleting an object bumps the topology, as does an undo that brings a deleted object back; a world starts at 0. T08 adds what its routes read, such as a blocked street. At the boundary, a request made under another revision is discarded with a trace line, `discard route for #200 'unit00' action 1: the topology changed since it was asked for; asking again`, its job is cancelled if still queued, and the route is asked for again from current data and waited for at the same boundary, so the move loses no tick. Requests live in their move, so unloading a world discards each with a trace line (`...: the world is unloading`) and cancels its job without waiting. A job already running finishes and its result goes nowhere. A suspended move drops its request and asks again from where it stands when it restarts. A request of an earlier generation reaching a boundary is a logic error.
- The viewer's load is a job per worker on a scheduler of its own (T05). It pushes into the same `LoadQueue` with the same back-pressure and generations, and a switch waits for its jobs. A replaced scene's decoded resources are still discarded by generation: the queue drops what it holds and refuses later pushes. The load cannot run in serial mode, where it would wait for frames that run on its own thread.
- A route job copies its `RouteQuery`, the start and the target. `game::straight_route` computes the offset and length with the operations the move used before, so moves are bit for bit as they were. `World::router` is where T08's routing goes; tests replace it to hold jobs back.
- `openem4 --run ... --workers <n>` sets the worker count, 0 for serial; by default one fewer than the hardware threads.

No recorded trace or digest changed. The T06 tests pass with their exact lines, the frame-rate test prints the same `T07 digests` line, and the capture's format is unchanged. Asking for and applying a route add no trace line; discards do, and no recorded scenario discards one.

Comparisons on Windows, 16 hardware threads, with the code at revision `a350643`:

- Authored: the frame-rate scenario, serial and on 1, 2 and 16 workers, each at 30, 60 and 144 frames a second and at irregular frames, at speeds 1 and 2: all 32 runs give the trace and captures of the unframed serial run.
- Installed: each of the six scenarios in the digest table, serial and on 1, 2 and 16 workers, unframed and at 30, 60, 144 and irregular frames at both speeds, and once with the default worker count: 37 runs a scenario, byte-identical output within each scenario, with the digests of the table.
- Stress, authored: 24 persons in a row each get a move at 1 s, twelve, then a crate is deleted, then twelve more. Each first route job waits at a gate. The test releases one started job at a time, the first of them in a scrambled order of units, and waits for it to finish: six before the delete, the rest from another thread while the simulation waits at 1.05 s. With one worker that order is the queue's. The first twelve are discarded at 1.05 s in spawn order and asked for again; every unit has moved 5 units at 1.05 s and 500 at 6 s. Serial, 1, 2 and 24 workers give the same trace and captures at 1.05 s and 6 s.
- Unload, authored: with four of the first twelve jobs finished and the rest held or queued, unloading returns while jobs are still held, traces twelve discards and cancels the queued jobs: 7 on one worker, 6 on two, none on 24. The next world then plays as a fresh session does, in every mode.
- The threaded tests passed 40 runs in a row with 421 assertions each. `tests/loading.cpp` no longer asserts inside a loop whose length depends on thread timing.

Measured, Release:

- Overhead per empty job, from `submit` to the end of `wait` (`openem4_tests "[bench]"`): serial 0.26 to 0.30 µs. In batches of 200,000: 0.64 to 0.80 µs on 1 worker, 0.89 to 1.00 on 2, 7.4 to 7.7 on 16, where the workers contend for the one mutex. One job submitted and waited for alone: 1.9 to 2.7 µs on 1 worker, 24 to 29 on 2 or 16, the time to wake a sleeping worker. A route costs that wake-up at its boundary only when ticks run back to back.
- LA freeplay through the scheduler loaded after 11.10, 12.09 and 11.39 s, against 12.53, 11.38 and 11.23 s for the build before it, measured the same day; the T05 notes recorded about 9 s on an earlier day. Buffers, textures, at most 16.0 MiB decoded waiting, 35 waits for room and 409 to 413 MiB of memory are as before. Mission 01: 1.87 s against 1.85 s. Captures of mission 01, mission 01 close up at night with lights, the ITW, LA three times, three switches and twenty switches ending on mission 01 are byte-identical to the earlier build's, and LA's to T05's.

Chosen without evidence:

- Applying a route at the next boundary. How long the original takes to route is not known (T08).
- Asking again for a stale route at the boundary that discards it, rather than holding the move a tick.
- Counting every spawn and delete as a topology change.
- One fewer than the hardware threads for the viewer and for `--run`.

Still open:

- macOS: threads have not run there. The hosted run has to build the scheduler and its tests with Apple Clang and libc++, pass the threaded tests and repeat the `T07 digests` line. Overhead on ARM is not measured.
- A scheduler shared by the viewer and a session would lose a worker to the queuing job for the whole load, and the rest while decoders have models to claim.
- With many workers, empty jobs contend for the one mutex. Nothing here makes it the bottleneck; T08's route counts and costs will show whether it is.

**Item 4, Windows: targeting, deletion, pending actions, unload, and a position tolerance.**

Registered, each doing on this world what its name says:

- `void Game::RemoveGameObject(GameObject*)` deletes the object. Each action in its queue is traced as removed, and a route still asked for is discarded with a line and its job cancelled.
- `GameObject Game::CreateObject(const char*, const char*)`, prototype then name, as the constants LA passes to `CreateVehicle` are named: an object at the origin holding its prototype's E4P commands, under the next ID after the map's largest.
- `void Game::ExecuteCommand(const char*, GameObject*, Actor*)` issues a command for a caller and a target, childID 0.
- `void GameObject::PushActionExecuteCommand(int, const char*, Actor*, int, bool)` queues an action that issues the command when it starts, with its owner as caller; the last argument is kept and printed.
- `void GameObject::PushActionDeleteOwner(int)` queues an action that deletes its owner when it starts.
- Pushing actions onto another object needs nothing new: `PushActionMove` and `PushActionWait` take any handle.
- Triggers: the map's trigger outlines load into the world, and an entry calls the mission's `OnTrigger(const char*, Actor*)`, defined by 29 installed missions.

The trigger entry rule. A person's or vehicle's position, its origin, is tested in x and y against the outline as a polygon, the last point joined to the first: a ray towards +x crosses an odd number of edges. A point on a left or lower edge is inside and one on a right or upper edge is not. The check is step 2 of the boundary, after actions advance and before timers fire, triggers in map order, then objects in spawn order, each entry traced and passed to `OnTrigger` as it is found. Leaving is traced and calls nothing. Persons and vehicles the map places inside are inside from the start and not reported; one spawned inside later is reported at the next check, though scripts can so far create only objects, which never enter; a deleted object leaves every trigger. `session.cpp` states the order above `run_commands`.

Rules the cases settled, each in an authored test that asserts the exact trace and checks that serial mode, 1, 2 and the machine's 16 workers each give the same trace and captures with ticks back to back, at 60 frames a second, at 144 a second at game speed 2 and at irregular frames:

- A command a script issues runs at the same boundary, in step 4, after every command already waiting, so after the callback that issued it. It runs `PushActions` alone: LA's `MoveTo` issues `DummyPatrol` to end a patrol, and `DummyPatrol`'s `CheckPossible` and `CheckTarget` return false; the 52 LA Dummy commands that scripts issue set no valid targets. A player's command and a script's for one unit at one boundary therefore run player first, script second, whatever order they were issued in.
- Three units ordered at one tick onto one crate: the two that reach it in the same tick run their execute actions in spawn order, the first deletes it, and the second's command and the third's later one are dropped, `its target #103 'crate' was deleted before the command ran`. A unit deleted by an action at a tick is neither caller nor target of a command at that tick.
- Deleted by a callback, an object's handle fails at once, also in that callback, and it leaves every list and pass, but its slot stays taken until the callback returns and is kept. An object created in the same callback takes another slot, and an undo brings the deleted object back under its handle. Once kept, the slot is free: an object created later in the same tick takes it under the next version, and the old handle still fails. A callback that deletes its command's caller or target ends the command there.
- A pass over objects, starting actions or checking triggers, covers those alive when it begins, skips one deleted during it and leaves one spawned during it to the next pass: `OnTrigger` deleting a person later in the pass means that person's entry is never reported. A timer due at the tick an object was deleted earlier sees its handle fail.
- Actions go with their owner, each traced as removed. An execute action whose target was deleted while it waited still issues its command, which is dropped when it runs. A delete owner pushed and removed in one callback never runs. A move removed or suspended by an insertion while its route is asked for drops the request; the job runs and its result goes nowhere, so an undo can restore it. Deleting the object cancels the job and traces the discard, and an undo of the delete asks again at the boundary, as the topology has changed. The boundary never waits for a deleted object's route: with 2 workers and that job held, the next boundary returns and the other unit moves.
- The five modes against a move started at the same tick, route still asked for: newlist and replacefirst remove it, aborted where it started; insert suspends it, and it asks again when it restarts; append and insertafterfirst keep it.
- An unload asked for during a callback, by the script's own host call or by the harness in a command's callback (`Session::on_host_call` lets a harness act there), happens when that callback returns. Destructors run, routes are discarded with a line each, and the timers still due, the commands stamped for that tick and later ones, and the actions queued behind running ones go with the world untraced. `run_until` and `frame` return there, and `load_world` refuses while scripts run. The next world, loaded after, plays exactly as a fresh session plays it, and 20 cycles of load, play and unload during a callback leave the heap at one byte count.

The undo of a failed callback now covers objects deleted, objects created, commands issued, actions pushed and timers. Spawn, action and timer numbers and object IDs are not reused. Trigger membership changes only in the trigger step or when a deletion is kept, so an undo has nothing there to restore.

Cascade bounds, per tick boundary: scripts may issue 1,024 commands and create 1,024 objects. The call past a bound fails as `more than 1024 commands issued by scripts at one tick boundary` or `more than 1024 objects created by scripts at one tick boundary`, and an execute action past it is traced as an error and ends without its command. Work undone with a failed callback does not count. A command that issues itself runs 1,024 times at a boundary and then fails; each callback keeps the runtime's own limits of 10 million steps and 64 nested calls.

What broke:

- The old undo brought a deleted object back by creating its identifier again and threw if the slot had been reused within the callback, which a create in the same callback would have done. It now keeps the slot (`game::Removed`) until the callback is kept. `settle` iterated the world's list while starting an action could delete its owner; passes now run over a copy. Both were found reading the code before the functions that could reach them were registered.
- An execute action whose target was deleted while it waited read the deleted entity to label the command and crashed (the concurrent targeting case). The label now comes from the action (`61bce98`).
- The trace still listed `OnTrigger` among a mission's callbacks the world never calls (`6df913f`).

Discrete and continuous. Compared exactly: callback order and arguments, action numbers and queues, every push, removal, issue and drop, command sequences, which object, IDs and spawn numbers, counts, timers (integer milliseconds), trigger membership, the tick of every event, and script values other than floats. Compared within a tolerance: positions, which are floats (entity positions, move targets and starts, clicked points), and float script values.

Calibration (`openem4_tests "[calibration]"`, hidden from ctest; 6.4 s). Single person moves at 100 units a second, 5 units a tick, run through the world's own `apply_routes`, `advance` and `check_triggers`. Two families of 1,000 moves each from splitmix64: random starts and targets crossing a slanted quadrilateral trigger, 900 to 1,300 units apart; and authored-style moves along x with whole-unit start, length and edges. Each move is run again with the start pushed along the path, the speed changed, or the step 1 ms off, both ways, and the moves whose entry or arrival tick changed are counted. + is ahead along the path, faster or a longer step; − the reverse:

| Change | Random entry +/− | Random arrival +/− | Whole-unit entry +/− | Whole-unit arrival +/− |
|---|---:|---:|---:|---:|
| start 1 ulp in x | 0 / 0 | 0 / 0 | 0 / 195 | 0 / 208 |
| start 0.0001 | 0 / 0 | 0 / 0 | 0 / 208 | 0 / 208 |
| start 0.001 | 1 / 1 | 0 / 0 | 0 / 208 | 0 / 208 |
| start 0.01 | 1 / 3 | 1 / 4 | 0 / 208 | 0 / 208 |
| start 0.05 | 4 / 10 | 7 / 10 | 0 / 208 | 0 / 208 |
| start 0.1 | 14 / 17 | 20 / 27 | 0 / 208 | 0 / 208 |
| start 0.5 | 101 / 95 | 103 / 101 | 0 / 208 | 0 / 208 |
| start 1 | 212 / 185 | 206 / 190 | 199 / 208 | 193 / 208 |
| start 2.5 | 507 / 493 | 517 / 483 | 386 / 614 | 393 / 607 |
| speed 1 ulp | 0 / 0 | 0 / 0 | 0 / 56 | 0 / 208 |
| speed × (1 ± 10⁻⁶) | 0 / 0 | 0 / 1 | 0 / 208 | 0 / 208 |
| speed × (1 ± 10⁻⁵) | 1 / 1 | 1 / 4 | 0 / 208 | 0 / 208 |
| speed × (1 ± 10⁻⁴) | 4 / 7 | 23 / 29 | 0 / 208 | 0 / 208 |
| speed × (1 ± 10⁻³) | 48 / 53 | 227 / 219 | 0 / 208 | 144 / 349 |
| speed × (1 ± 10⁻²) | 539 / 553 | 1,000 / 1,000 | 505 / 712 | 1,000 / 1,000 |
| step 51 / 49 ms | 514 / 439 | 513 / 468 | 564 / 640 | 612 / 618 |

- Every change moved a tick by one, except speed ± 1 %, which moved some by up to 3 (random) and 4 (whole units).
- Random geometry never put a tick exactly on the outline or an arrival exactly at a tick's end (0 of 1,000 each). A change of δ units moves about δ / 5 of the event ticks, as the 5-unit step predicts. The smallest start change that moved any tick was 0.001 units, 1 entry in 1,000; a speed 10⁻⁶ slower moved one arrival, about 0.001 units at arrival; changes of one unit in the last place moved none.
- Whole-unit moves sat exactly on the outline in 209 of 1,000 and arrived exactly at a tick's end in 208. A change that puts the unit back by as little as one unit in the last place, or slows it by one, moves each of those events a tick later; changes forward below a whole unit move none.
- A step change acts as a speed change, since a move covers speed × elapsed time; the world's step is whole milliseconds, so 1 ms (2 %) is the smallest.

The tolerance is 0.01 map units, `game::position_tolerance` in `session.hpp`, which `game::compare_captures` uses: two captures agree when every float, written as bits after `at`, `to`, `from`, `speeds`, `float` or `double`, is within it and every other byte matches. On random geometry, a start that far off moved 1 to 4 of 1,000 event ticks, each by one. It is the trace's print precision, and 5 units in the last place of a float at the map's edge, 16,384 units out.

Fragile near edges: the tick of a trigger entry or exit and the tick of an arrival. Runs on one platform must match exactly, as every test here requires. Between platforms, where both do the same IEEE operations, they should match too; if captures agree within the tolerance and one of those events falls a tick apart, the comparison should accept one tick for that event and reject any other discrete difference. Against the original, compare those ticks within a one-tick window on top of the original's own variance between runs (T03), and positions only once T08 reproduces its movement. Probes for the original should not use whole-unit distances on the 5-unit grid, which put about one event in five exactly on an edge. Only the capture comparison is implemented; a trace comparison with that window is not.

Installed content. On mission 01's map, Data only, with `1.script` loaded and its `Start` failing at its first statement as before, `MoveTo worker01 -800 1100` at 1 s: worker01 enters `target_church` at 4.100, where `OnTrigger` returns without a matching branch, and `move_plank` at 5.950, where `OnTrigger` calls `Actor::GetType`, matches `ACTOR_PERSON` and stops at the unregistered `Person(Actor*)` constructor (`1.script:4207:13`), undone with 0 changes. It arrives at 8.200. A test asserts these lines when the game variables are set. The worker01 moves of the T06 scenarios also cross into `target_church`, at 2.250.

Digests at revision `1952d59`, each scenario run unframed and at 30, 60, 144 and irregular frames at speeds 1 and 2, serial and on 1, 2 and 16 workers, and with the default worker count: 37 byte-identical outputs a scenario. Against item 2's table, every trace gained the two trigger lines at load and the worker01 scenarios the entry at 2.250; mission 01's no longer lists `OnTrigger` as uncalled. Every capture gained the next object ID and the two triggers' members. Host function counts are as before.

| Scenario | Orders | Digest | Capture bytes |
|---|---|---|---:|
| Base `MoveTo` | `--issue 1 MoveTo worker01 -1100 1000 --for 10` | `8170cdff39ec0055` | 139,860 |
| Interrupted | and `--issue 3 MoveTo worker01 -1500 800` | `09d5c5f76f562acc` | 139,860 |
| LA Mod first | both orders | `3f7c4732d67cd18a` | 251,188 |
| Data on a vehicle | `--issue 1 MoveTo #15434 -1100 1000 --for 10` | `83931dfbbbf98314` | 139,856 |
| LA on a vehicle | the same | `4e5344564787653f` | 251,184 |
| Mission 01 | `--mission mod:Scripts/Game/Mission/1.script --for 5` | `483459c8e12841ea` | 141,366 |
| Mission 01 triggers | the mission and `--issue 1 MoveTo worker01 -800 1100 --for 10` | `4e26ac32ee539c23` | 141,375 |

The frame-rate test now prints `T07 digests: trace a3b15c9751529f5d, capture at 6 s 635ab6971bb9bcaa, at 12 s e8e7158ebff59061`; its trace is unchanged. The suite passed 15 runs in a row with the same assertion count.

Chosen without evidence, each marked in the code, the new probes in [inventory section 8](OpenEM4-Script-Inventory.md):

- Commands that scripts issue run after the issuing callback, at the same boundary (probe 16).
- A command whose caller or target is deleted before it runs is dropped (probe 7).
- A created object stands at the origin, is of kind object and takes the next ID after the map's (probe 15).
- The trigger test, its point, its edges, its place in the order, who enters, and that leaving calls nothing (probe 17).
- An unload asked for during a callback waits for it and ends the tick there.
- The bounds of 1,024 commands and 1,024 objects a boundary. No installed script is known to come near them; none was counted.

Still open:

- macOS: the hosted run has to build these commits with Apple Clang, pass the threaded cases and print the `T07 digests` line above. Running `"[calibration]"` there should print the same table, as its arithmetic is IEEE operations in separate statements; that has not been checked. The installed digests need the game, which CI does not have.
- The original: probes 7, 9, 11, 15, 16 and 17 decide the choices above, and the tolerance and window are untested against its movement until T08.
- Mission 01's `OnTrigger` needs the `Person` and `Vehicle` constructors, `GetRole`, `IsCivilCar`, `GetID`, `Mission::PlayHint` and `Game::DeactivateTrigger` to run its branches. T08 item 3 registered the constructors, `GetRole` and `GetID`, and `move_plank` now runs to the end for a civilian; part (c) registered `IsCivilCar` and `PlayHint`, and `DeactivateTrigger` remains.

- [ ] Compare Flecs and EnTT on spawn/delete, dispatch, component queries and handle stability across both architectures. Record timing, memory and maintenance implications; select one and retain the workload for regressions.
- [x] Implement world lifetime, stable entity IDs, simulation time, pause/game speed, due events, command ordering and deterministic state capture. Set tick behaviour from observed timing. Ensure rendering frequency cannot advance mission time.
- [x] Add the custom bounded job scheduler for independent work. Keep a serial comparison mode. Discard stale route/import results after world or topology changes. Compare 1-worker and multi-worker traces at different presentation rates.
- [x] Exercise concurrent targeting, deletion during callbacks, pending actions and profile unload. Verify discrete outcomes exactly and calibrate floating-point tolerances against meaningful effects such as reaching a trigger.

## T08. Reproduce movement and emergency systems · Spec sections 5, 8–9

Requires T04, T06 and T07. Compare individual systems before diagnosing whole-mission failures.

**Item 1, content side, Windows: what the maps and specs store for navigation.** `read_e4m` now returns streets, path modes, lane offsets, entry and exit points, and more fields of spawn points, waiting points, stopping points and virtual objects. `read_terrain_rules` reads `Specs/terrain.xml`, and `mover_class` maps a prototype's `TerrainClass` to a class of mover. Routing and movement over this data are the next block's. The sources were the 54 supported maps, Data's Specs, the installed scripts, the editor manual and the editor's own dialog definitions in `Data/UI/Dialogs` (`street.xml`, `path.xml`, `spawn.xml`, `entryexit.xml`, `WaitingPointEditor.xml`, `stoppoint.xml`, `vobject.xml`). The dialogs name the fields the editor shows. The options of their radio groups are not in the files. Throwaway scripts outside the repository did the counting, and a C++ run of `read_e4m` over the 54 maps gives the same totals. `ctest --preset native` passes; with both game variables set, 142 of 143 cases pass and the symbolic-link case skips.

Streets, the records of type 4096 that the T04 notes call lines:

- 1,287 records: 1,259 on land, 21 on water, 7 with fewer than two points. Montana names all 38 of its streets after roads, such as `Hwy 30` and `1st ST`. m04 has `MainStreet`, m10 `road02` to `road11`, lamod04 `highway01`, `ramp01` and `ramp02`, m14 `pontonbridge`, and BH's dfreeplay 14 streets named after its fire stations and one `Hospital`. None of the 137 distinct names appears in a script, and no host call takes a street.
- Civilian traffic runs along them. Sampled every 100 units, 80.8% of the points on paths that only vehicles follow lie within 50 units of a land street, against 4.0% on paths that only persons follow and 3.2% of random points inside the inner map outline. On Data's maps the ground texture is grey under 79.5% of street samples and 46.9% of random points, but also under 72.8% of person-path samples, since pavements are grey. That check separates roads from open ground only.
- The value per pair of consecutive points is a lane offset: how far right of the centre line, seen in the direction of travel, vehicles drive. All 169 ground entries that end within 400 units of a street and parallel to it (within 26°) have the street on their left, at a median 0.93 of the segment's value (quartiles 0.90 and 1.12). 85 of 89 such exits leave with it on their left, at 1.07. 44 of the 108 streets they run along are used in both directions, so a street carries traffic both ways. Values have a median of 103 (quartiles 62 and 131). 280 streets have every value below 10, m14's `pontonbridge` at 0.7 among them, so vehicles there would drive on the centre line.
- The u32 after the offsets is 1 on 21 streets, and all 21 run over water: 5,262 of their 5,285 sample points lie in a virtual object with a water terrain. Montana's `Creek Boat Path` is one. Of the 1,266 with 0, 12 lie mostly in such areas: 9 in m20, where `Freely accessible` areas cover the same ground, m14's `pontonbridge` and two short lamod07 streets. The reader returns the flag as `water`.
- Junctions are not stored. A street ends on another street's segment, not on one of its points. Of the 752 ends of land streets in Data's maps, 423 lie within 20 units of another street and 455 within 50. The T04 notes counted ends that meet another street's end, 2 of 2,564. Joining each end to any street within 50 units makes one network of the land streets in 23 of the 28 base maps; the other five keep 68% to 98% of their length in the largest part. Mod maps are drawn looser: one network in 6 of 25 at 50 units, 15 at 150 and 18 at 300. Of the 294 base ends farther than 150 units from another street, 137 lie outside the inner map outline, where roads leave the map, 20 inside it within 500 units of its edge, and 137 farther in.
- Streets cross each other mid-segment 1,623 times. 1,335 crossings lie within 150 units of a street's end, an end running past the street it joins. 274 lie more than 300 units from any end, which fits four-way crossings and overpasses alike.
- Ruled out as streets: the two sections after the fire objects, empty in every map; the point lists, in other coordinates, which fit the editor's `MapWaypointEditor` dialog for the travel map (base, target and waypoints per mission index); and the closing data's named records, three in all maps.

Paths:

- Modes 0 to 3 are the manual's Forward, Backward, Loop and PingPong, on 1,190, 25, 116 and 185 paths. Vehicles placed on mode 0 paths stand right of the stored direction in 862 of 871 cases and on mode 1 paths left of it in 190 of 191, so mode 1 runs the points in reverse. Spawn points on mode 0 paths lie nearest the first point in 503 of 531, and on mode 1 paths nearest the last in 27 of 27. Mode 2 is closed on all 116 and no other mode ever is. Mode 3, PingPong by elimination, is open on all 185, and objects on it stand on both sides: vehicles 4 and 2, persons 247 and 190.
- The value per segment is the same lane offset. Vehicles placed on a path stand at a median 1.01 of their segment's value (quartiles 0.94 and 1.08) on mode 0 paths and 0.96 on mode 1. On paths only vehicles follow the median value is 131 (quartiles 121 and 149), on paths only persons follow 14 (0.9 and 34). Persons do not keep to one side: on mode 0 paths 1,001 stand right and 710 left, at 0.5 to 3.4 times the value (quartiles).
- The last byte is 1 on 1,279 paths and 0 on 237, of which 207 are followed by no placed object or spawn point. The path dialog's one checkbox, `Delete at end`, would fit. Scripts move actors along paths with either value. Read since as that flag (next block).

Spawn, entry and exit, waiting and stopping points. Labels from the editor's dialogs are in code type.

- Spawn points. The u32 after the version is 1 on all 296 that spawn only vehicles and 0 on all 503 that spawn only persons, and on 3 empty ones. The float before the last u32 is the dialog's initial speed: medians of 7 and 2 for the two kinds, equal to the path's speed in 399 of 562. Not read: two floats, `Interval` and `Variance` in the dialog, the first at least the second in 778 of 802 and the second 5 in 701; two bytes, `Enabled at start` and `Spawn on path`, both 1 in 717; a second path, set on 24 person spawn points, the dialog having a target and an escape path; a position and a float that is 100 in every map; a value per prototype, `Probability` in the dialog, 1 in 15,448 of 15,481 entries and otherwise 0.5, 2, 10, 0.1 or 100; and `Civilian Behaviour Type`, 3 or 4 on 12 person spawn points.
- Entry and exit points. The first u32 is 0 for an entry and 1 for an exit. The second follows the dialog's vehicle list, `Ground vehicles`, `Sea vehicles`, `Air vehicles`: all 20 sea entries end in a water body, and ground entries end beside streets as above. An entry drives from its position along its direction for its length: 370 of 372 have a positive length, and 370 end inside the first map outline. Exits hold under 1 in 185 of 195, and 6 hold the float whose bits are 0xCDCDCDCD, a debug heap's fill for memory never written. Every position lies on the ground. The last u32 is 500 on most. Twelve maps, Data's campaign, freeplay and multiplayer maps among them, hold 21 to 23 ground entries numbered 1 to 24, 101, 200 and 300, which fits the dialog's list of ground vehicles, and the tutorial holds 0xBAADF00D in one exit. What a number names is open. Item 3 (b) settles it: the TaskType of the vehicle the point is for, 500 for any vehicle.
- Waiting points. After the size come a byte, 1 on all 839, and a u32 type. Type 6 is on 47 points, 40 named `tfmb` or `TFMB` and 3 `LandingStage`, and 7 on 14, 12 named `fmb`: the manual's TFMB and FMB landing stages. The last float is the catchment radius, 290 to 738 on those two types and 100 on all 778 others; the manual describes a circle of about 300 within which a landing stage can be clicked. Type 5 is on 143 points, 112 named `gangster`, 8 on 25, 22 named as benches, and 0 on 610; the files say no more about them. The float after the type is the waiting probability, 0 to 1 and 1 on 477. Not read: the direction, a unit vector on all 839; the size; the byte, which fits `Active` and `Game::ActivateWaitingPoint`; and two floats, `Duration` and `Variance` in an order not established, most often 5 and 3.
- Stopping points. The u32 after the path name is 0 on all 21 named as bus stops, 1 on 5 taxi stands and m05's 2 `Hooker` stops, and 2 on 3 others: the manual's buses, taxis and halting cars. The name is a path on the map for 2 of those 3 and `none` otherwise. Not read: two positions, the first outside the area on all 31 and the second inside on 30, a rotation, and a byte, 1 on 30, which fits `Random halt`.

Access rules:

- `Specs/terrain.xml`, in Data only, lists 28 terrains. Each gives classes of mover a value of 0, 0.3, 0.5 or 1, which the manual calls how fast a prototype may move on the area. 14 classes appear in all 28 terrains, `diver` in 27 and `anything` in 5. All 5,262 terrain names in the maps match one exactly.
- A prototype's `TerrainClass` selects its class, numbered in the file's order with `anything` first. Only 0 to 6 and 8 to 10 occur across the 11,802 installed prototypes. In Data, 1 is on civil cars, 2 on 20 emergency vehicles, 3 on two more, 4 on trains, 5 on the fire boat and m08's floating barrel, 6 on ships, 8 on helicopters, 9 on civilians and animals, 10 on squad members, and 0 on objects, houses and vehicle parts.
- Scripts change both at run time. `SetTerrain` with `TERRAIN_CAR`, `TERRAIN_BOAT`, `TERRAIN_OFFROAD`, `TERRAIN_TRAFFIC`, `TERRAIN_ANYTHING` or `TERRAIN_TRACKVEHICLE` changes an object's class; no script defines their numbers. `SetVirtualObjectTerrain` with a terrain name occurs 256 times, most of them opening and closing station gates in LA Mod, South Central and BH. `TLRed` gives traffic 0 and car 1, so a red light stops traffic and not emergency vehicles, and `Road Block` gives both 0. No prototype holds traffic, and BH's siren control script sets civilian cars back to `TERRAIN_TRAFFIC` once they rejoin their path, so cars in traffic get that class from something the files do not show.
- Objects block routes as well. The manual says a prototype's physics geometry is a barricade for the route finder when its `router collision` box is checked, and 6,589 prototypes hold `RouterCollisions`. Read since: see the block on obstacles below.
- Virtual objects overlap. On a 200-unit grid over every map, 33.0% of points lie in at least one and 12.0% in two or more. The manual says a blocking value wins. In 14 of the 17 places where `Freely accessible` crosses `Deep Water`, its outline lies 109 to 986 units above the water's outline z plus the water's height, as a bridge deck would. So height decides which areas apply, in a way the files do not give; the reader returns the height. 67% of grid points lie in no virtual object, and nothing says which terrain applies there.

Chosen without evidence, marked in the code: `mover_class` accepts 7 and 11 to 15 and names them by the file's order. A closed street keeps its closed flag without a lane offset for the closing segment, as the one installed has none.

Routing can rely on street centre lines with a lane offset per segment and the water flag; path modes and lane offsets; entries with their run-in and exits per vehicle kind; landing stages with their catchment radius; and terrain values per class with each prototype's class. It will have to choose, each with the observation that would settle it:

- How close an end must lie to join another street, and whether streets that cross mid-segment join. Route a vehicle across authored T-junctions with gaps of 20, 50 and 150 units and across a crossing without an end, in the editor's `Router tests` dialog or in the game.
- How a lane offset changes at a corner and at a street's end. The editor draws the lane as a blue line, so one look at a corner in its street view settles it.
- The terrain where no virtual object lies, how values other than 0 combine where areas overlap, and how height selects the area that applies. Order a boat onto land beside water with no virtual object, a car across overlapping `Land` and `Road`, and a car over the bridge deck in m13 or the campaign map.
- Whether terrain names match regardless of case. Open an LA Mod fire station gate in the game; its script sets `Freely Accessible`, which the file spells `Freely accessible`.
- How cars in traffic get the traffic class, whether forward and backward paths delete at the end without `Delete at end`, and the spawn interval. Change one field at a time in the editor's path and spawn dialogs and compare the saved maps.
- What the per-vehicle entry numbers name. Settled in item 3 (b): a vehicle type.

The next block makes each of these choices except the spawn interval and the entry numbers, marks it in the code and names the probe that would settle it.

**Item 1, road routing, access rules and paths, Windows.** `src/game/navigation.*` builds, when a map has streets, virtual objects or paths, what routes and path followers read: the land and water networks, the areas with the rule each applies, and each path's lines. It is plain data built once per load and shared with route jobs through a `shared_ptr`, so workers read it without locks. The terrain each area is set to is a separate vector that a change replaces whole; a job keeps the one it was asked with. Each person and vehicle gets the class its prototype's `TerrainClass` gives. On a map with none of the three nothing is built, no class is looked up, and the world behaves as before: every authored trace and the `T07 digests` line are unchanged.

Joins. A street's end joins the nearest segment of another street within 50 units in x and y, moving onto it, and two streets join where their segments cross; both only where their heights there differ by 100 units or less. Over the 50 maps of Data and the four mods, of 1,382 crossings 1,347 differ in height by 50 units or less, 2 by 50 to 100 and 33 by 200 to 500, which are overpasses; of 1,351 ends within 150 units of another street, 1,209 differ by 1 unit or less. With crossings joined, every one of the 49 maps with land streets makes one network at 50 units; without them, 23 of the 28 base maps did (item 1 above). The 42 maps of Data and LA Mod are asserted in a test: from the first lane every lane is reached. Nodes are street points, joined ends and crossings; each stretch between two nodes has a lane each way, right of the centre line by its segment's lane offset.

Vehicles. A ground vehicle's move asks for a route over the land network, a boat's or ship's over the water network:

- Straight onto the nearest street that a straight line reaches, to one of its two lanes, without crossing an area closed to the vehicle's class; along lanes; through junctions as a straight line from one lane's end to the next lane's start; then from the street nearest the target that a straight line leaves the same way, straight to the target. Either lane may be joined, so a vehicle can start in either direction.
- Shortest by travel time: Dijkstra over lanes, each part's length over its terrain factor, and the first route found among equal ones, by cost and then lane index. The same query gives the same route on any worker. U-turns only where a street ends without joining another.
- A tick moves a vehicle on a street route its speed, 400 units a second, times the factor of the terrain it stands in, through the route's points. It does not move into an area closed to its class: it waits where it is. One standing in such an area moves out of it at full speed, and the router does not count the closed areas a vehicle stands in.
- A move for which no route is found is traced, `fail #301 'car' action 1 move: no route to (…): every way along the streets crosses an area its class may not enter` or `...: no street joins the start to the target`, and ends where the vehicle stands; the next action starts. A route over streets is traced as `route #301 'car' action 1 by street: 4 points, 1091.42 units`.
- Helicopters, persons and vehicles on maps without streets keep the straight line and ignore terrain, with the operations of T07, so their moves are bit for bit as before. Since the block on obstacles below, persons, and vehicles off the streets, go over the walkable ground.
- Vehicle dynamics and turning circles are not modelled: a vehicle advances along its route's points. The prototypes' `RouterCollisions` were not read; they are since the block on obstacles below, and movers stop for one another since the block on Jolt.

Access rules. An area applies to points inside its outline in x and y from 100 units below the outline's lowest point to its highest point plus the virtual object's height. The base maps' bridges need the height: campaign's `barricade_below_bridge` areas and m13's `bridge_barricade` stop 66 to 239 units below the street on the deck, and a `lariver_barricade` lies 263 units below an LA freeplay street. Where areas overlap the lowest factor wins, so a closed one does, as the manual says. Where no area lies, and for a class a terrain gives no value, the factor is 1. Terrain names compare without case: Data's mission 13 sets `freely accessible`, LA's stations `Freely Accessible`, and the file has `Freely accessible`.

Script calls, registered in `session.cpp` with undo on a failed callback:

- `void Actor::SetVirtualObjectTerrain(const char*)` sets an area's terrain; 253 calls across the installed roots.
- `ActorList Game::GetActors(const char*)`, `int ActorList::GetNumActors()` and `Actor* ActorList::GetActor(int)`, which scripts use to reach virtual objects. The list holds the virtual objects of the name, compared without case, in the map's order, as handles of a `VirtualObject` class derived from `Actor`; the capture writes them as `area <n>`.
- `void GameObject::SetTerrain(int)` with `TERRAIN_ANYTHING`, `TERRAIN_CAR`, `TERRAIN_OFFROAD`, `TERRAIN_TRACKVEHICLE`, `TERRAIN_BOAT` or `TERRAIN_TRAFFIC` sets an object's class. Base missions 8 and 18 call it on persons and objects as well as vehicles.
- Either change is traced (`terrain area 0 'Gate': 'Barricade' to 'Freely accessible'`, `class #301 'car': 3`) and bumps the topology, so a route asked for before it is discarded at the next boundary and asked for again, T07's mechanism. A failed callback restores the terrains and classes it changed. A route already applied is kept.
- Registering `ActorList` lets three more base missions construct, 10 of 25, which the Data row of inventory section 9 now gives.

Paths. A person or vehicle the map places on a path follows it from load, at the path's stored speed times 50 units a second, while its action queue is empty:

- It makes for the end of the segment of its line nearest it, in the stored direction, or the reverse for a backward path. A vehicle on a ping-pong path takes the direction whose lane passes nearer.
- Forward and backward paths run to their open end, where the object is deleted (`path end #401 'stroller' 'Walk East'`, then `delete`) if the path's `Delete at end` flag is set, and otherwise stops following it (`...: stops`). Loops go round; ping-pong paths turn back onto the other lane.
- Persons walk the path's own points and ignore terrain. Vehicles keep right of each segment at its lane offset, move as the traffic class, at the terrain's factor, and stop short of an area closed to traffic: a `TLRed` area holds them until a script sets it open.
- An order takes an object off its path while its actions run; once they are done it makes from where it stands for the point it made for.
- `read_e4m` returns the last byte of a path as `delete_at_end`. It is set on every path whose objects the base missions keep with `Path::SetOnFinishDeleteObject(false)`: `run_worker01` and `run_worker02` in m01, the dealer, civilian and cutscene paths of m03. In the 50 maps, 8 of the 782 vehicles and 10 of the 1,294 persons on forward and backward paths are on paths with it cleared.

The capture writes each person's and vehicle's class, the path each object follows with its direction and next point, the points of each street route still being driven (`via`, compared within the position tolerance), and each area's terrain. `openem4 --run` gains `--move <s> <object> <x> <y>`, which orders a person or vehicle without a command, since the installed `MoveTo` still stopped at the unregistered `Vehicle(GameObject*)` constructor for vehicles until item 3; and after the trace it prints the route jobs asked for, discarded, applied straight or by street and failed, with the mean and worst cost of street routes. The costs never reach the trace or the capture.

Tests, authored maps only: a network test (joins at 40 and not 60 units, an overpass 300 units up, U-turns only at dead ends, lanes either side); a T-junction, straight through and turning at a four-way crossing, east then west along one street on each side, into a dead end and out; equal routes round a square block, the same on 3 runs each with 1, 2 and 16 workers; a road block forcing a 5,166-unit detour that never enters it, and a move that fails with every way closed while the next action starts; a gate shut, opened by `SetVirtualObjectTerrain` in the tick the route is asked for (`discard`, then a route through it), and opened by a callback that then fails and is undone; rough ground closed to a car and at half speed for a truck (49 ticks of 20 units, 40 of 10), and the car through it after `SetTerrain(TERRAIN_OFFROAD)`; forward, backward, stopping, loop and ping-pong paths with an order in between; a red light holding traffic until a script opens it; and a scenario of a gate, a detour, a path and two reroutes giving the same trace and captures serially and on 1, 2 and the machine's 16 workers, unframed, at 60 frames and at irregular frames. With both game variables set, 152 of 153 cases pass and the symbolic-link case skips; `ctest --preset native` passes.

Installed content, Windows, at revision `ca30de2`. Each scenario runs `openem4 --run ... --digest` unframed and at 30, 60, 144 and irregular frames at speeds 1 and 2, serially and on 1, 2 and 16 workers, and with the default worker count: 37 byte-identical outputs a scenario, the route costs line left out.

| Scenario | Orders | T07 digest | Digest | Capture bytes |
|---|---|---|---|---:|
| Base `MoveTo` | as in T07 | `8170cdff39ec0055` | `fa3755b2c84931fa` | 142,302 |
| Interrupted | as in T07 | `09d5c5f76f562acc` | `49fec4b5bf8ff945` | 142,302 |
| LA Mod first | as in T07 | `3f7c4732d67cd18a` | `a2c70f52bb9d2305` | 253,630 |
| Data on a vehicle | as in T07 | `83931dfbbbf98314` | `47b237049bf3d49f` | 142,298 |
| LA on a vehicle | as in T07 | `4e5344564787653f` | `c439fe969be5d642` | 253,626 |
| Mission 01 | as in T07 | `483459c8e12841ea` | `021e2fb4d7598c49` | 143,802 |
| Mission 01 triggers | as in T07 | `4e26ac32ee539c23` | `a543508af0dad370` | 143,817 |
| m01 by street | `--move 1 #15434 2600 -2700 --for 60`, Data | | `70dea98701456062` | 142,301 |
| LA freeplay by street | `mod:Maps/freeplay.e4m`, LA and Data, `--move 1 #67492 -12000 9000 --move 1 #192014 11000 -12000 --for 120` | | `2781aa32a7fb38c1` | 854,901 |
| LA freeplay paths | the same map, `--for 60` | | `ea8eb88da8166483` | 860,734 |

Every T07 digest changed, persons' scenarios included, for three reasons: the capture now writes the class of m01's 75 persons and 31 vehicles, its 8 areas' terrains and the paths of the 35 objects that follow them; those 34 persons and one vehicle move along their paths, so their positions differ; and the traces gain the navigation and path lines at load, and in the mission scenarios `OnTrigger` for two path walkers entering `target_church` at 2.950 and 8.500. worker01's lines are as before, which the installed tests assert. The vehicle scenarios still stop at the `Vehicle` constructor in `MoveTo`, so the lorry does not move in them.

- m01: the lorry #15434 drives 9,497.03 units by street in 15 points and arrives at 24.750 s; one route, 0.040 ms.
- LA freeplay: #67492 drives 31,806.70 units in 21 points and arrives at 80.550 s; #192014 52,466.78 units in 44 points. Two routes, a mean of 0.096 ms and a worst of 0.104 ms. Load and 60 s of game time take about 2 s with `--run`.
- LA freeplay, 200 orders from a scratch harness, each a vehicle not on a path sent to another such vehicle's position between 1.0 and 3.0 s: 200 routes asked, none discarded, 198 by street and 1 not found, its target a boat's position in the port's water at z -1253. Serially a route cost 0.085 ms on average and 0.214 ms at worst; on 15 workers 0.099 and 0.314 ms; both runs gave the capture digest `2810373dce12e731` at 120 s, which took 3.1 s.
- Paths over the first minute. m01: 34 persons on ping-pong paths, 9 of which turn back, none deleted; one vehicle on a loop, which goes round. LA freeplay: of 109 persons on forward paths 11 are deleted at the end, of 47 on loops 10 go round and the 8 on `docker`, whose stored speed is 0, stand still, and the one on a ping-pong path turns back; of 72 vehicles on forward paths 47 are deleted, and the one on a loop goes round. No vehicle on a path stood still for a second.

What broke: with only the nearest street joined, 16 of the 200 LA freeplay orders found no route, each because the straight line between a car and its nearest street crossed a `lariver_barricade`; no lane crosses one. The router now joins the nearest street a straight line reaches.

No station gate. LA freeplay holds no `fs_vogate` areas; its stations have `No vehicles` and `Person only` areas. The command that opens gates, `DummyGates` in `LAFireStation.script`, needs `Game::GetGameObjects`, `GameObjectList`, `GetUserData`, `SetUserData` and `SetAnimation`, none registered, so no installed script opens a gate in a way this runtime reaches. The authored gate test covers the behaviour.

Spawning is left out. The two floats after a spawn point's type fit `Interval` then `Variance`: in the 50 maps the first is never 0, the second is 5 on 598 of 674, and the first is at least the second on 650. But which of the two bytes after them is `Enabled at start` is not established: they are 1 and 1 on 611, 1 and 0 on 52, 0 and 0 on 9, 0 and 1 on 2, and no installed script enables a spawn point by a call that can be tied to a map. Spawning also needs random draws, the variance and the per-prototype probability, and the world has no random generator. The reader leaves the fields unread.

Path calls left out, none needed by these scenarios: `SetObjectPath` (273 calls), `PushActionUsePath` (198), `HasObjectPath` (181), `PathList` and `GetPath` (127 and 128), `RemoveObjectPath` (78), `SetPausePath` (25), `GetObjectPath` (16), `Path::SetOnFinishDeleteObject` (13), `IsForwardOnPath`, `SetEscapePath` and `SetStandardPath`.

Chosen without evidence, each marked in the code, the probes in [inventory section 8](OpenEM4-Script-Inventory.md):

- The 50-unit join, the 100-unit height difference, joining at crossings, U-turns only at dead ends, a straight line from lane to lane at corners and junctions, joining and leaving at the nearest street a straight line reaches, the straight line on a map without streets, and trains on land streets (probe 18).
- The factor 1 where no area lies and for a class a terrain does not rate, the lowest factor where areas overlap, a vehicle waiting short of an area newly closed to it and leaving one it stands in, and the factor sampled where it stands each tick (probe 19).
- The 100 units below an area's outline (probe 20).
- The `Delete at end` byte, 50 units a second per unit of path speed, vehicles on paths as traffic, the starting direction, and path following waiting for actions (probe 21).
- `GetActors` returning only virtual objects (probe 22).
- A move without a route ending, and a route kept when terrain changes after it was applied (probe 23).
- A vehicle whose prototype gives no class is a car and a person a civilian; `TERRAIN_TRACKVEHICLE` is the track class.

Still open:

- The comparison with the original, which the T08 checkbox needs with Recast & Detour's pedestrian navigation; probes 18 to 23 settle the choices above.
- macOS: the hosted run has to build these commits with Apple Clang and pass. The route and path arithmetic is IEEE operations in separate statements as T07's; not checked there.
- Entry and exit points, landing stages, waiting points, stopping points and the routes of helicopters are not used. `RouterCollisions` and persons' routes are since the block on obstacles below.

The T08 checkbox stays open.

**Item 1, obstacles and walkable navigation, Windows.** `content::router_boxes` reads the boxes a prototype's physics geometry gives the route finder. Recast & Detour build a navigation mesh of the walkable ground for each map, one for persons and one for vehicles, and search it (`src/game/walk.*`). Persons route over theirs instead of the straight line; ground vehicles drive over the other to and from the streets, and on maps without streets. Street routing is as the block above describes. The sources were the 11,802 binary prototypes and 50 maps of Data and the four mods, the editor manual, and throwaway C++ tools outside the repository linking the content library. `ctest --preset native` passes; with both game variables set, 160 of 161 cases pass and the symbolic-link case skips.

What the prototypes store for obstacles:

- 6,639 prototypes hold a `PhysicsObject` and a `RouterCollisions` element, and none holds one without the other. In 562 the physics object names another file in `FileRef`: 557 persons and five ladders that firefighters carry. The other 6,077 hold `RigidBody` elements of `Geom` elements: one body in 5,985, every one at the origin with the identity rotation, several in 63 and none in 29.
- In each of the 6,077, every `Collision` entry names an existing body and geom, counted from 0, and there are as many entries as geoms. `collision` is 1 on 23,925 of all 24,671 entries and 0 on 746, which 710 prototypes hold: among them prototypes named as walkable escalators and gangways, a gate floor, an airport roof, bridge decks, the floors of open houses, burned spots and debris 4 units high, and 172 pieces of equipment. Read as the editor's router collision box, set on 1; comparing saved files with the box cleared would confirm it (probe 24).
- Geoms of class 1, 13,691 of 13,889, have a width, height and length; the 14 of class 2 a radius; the 160 of class 3 and 24 of class 4 a radius and a length.
- Where a box lies. Over the 4,547 single-body prototypes with unturned boxes and a model that is not skeletal, taking width, height and length as full extents along x, y and z and adding the physics object's `modelTransX`, `Y` and `Z` to each geom's position, the union of boxes shares its median edges with the model's vertex box: within 0.5% of the model's size in x, 2.7% in y, 0.0% in z. Its mean overlap with that box is 0.61; the next axis order gives 0.31 and leaving out `modelTrans` 0.21. Boxes often cover less than the model: at the 90th percentile the boxes' least x lies 33% of the model's size inside it.
- Turns, in radians. Roll turns a box about z: of the 17,665 placed objects whose prototype's boxes are turned only by Roll or Pitch, 6,065 match their stored bounds within 1 unit in x and y with Roll about z, 5,309 with Roll about x and 1,877 unturned. Data's airliner's two wing boxes, at y ±400 with Roll −0.38 and +0.39, sweep back only if Roll turns counter-clockwise looking down z, and that sign matches 6,065 objects against 5,929. Yaw about x and Pitch about y fit best, 61 of the 153 placed objects whose boxes only Yaw turns against 25 with Yaw about z, but their signs and the order of the three turns are not settled (probe 24).
- Placing. A placed object's nine rotation values are rows applied to columns, as the renderer places models. On Data's 28 maps 32,622 of the 52,076 placed objects that have router boxes match the bounds the map stores for them within 1 unit in x and y; with the rotation transposed 14,019 do, with the boxes not moved by `modelTrans` 13,372, and with the boxes' own turns transposed 32,509. A test asserts 52,076 and 32,622. The stored bounds take in more than the physics: over the 50 maps, of objects whose physics is unturned 76,975 of 111,166 match within 1 unit, and the physics lies inside the bounds at the 10th and 90th percentiles in x and y.
- A prototype's own `Collision` attribute is 1 on 10,659 and 0 on 1,143; 98 with 0 have router entries set. Routing does not read it (chosen, probe 24).

What the simulation does:

- The mesh is built from the height grid, two triangles to each 64-unit cell, and the router boxes of every object the map places other than persons and vehicles. A box closes the ground under the hull of its eight corners seen from above, grown by half a cell, from a mover's height below its lowest corner up to its highest, so a mover passes under a box only with room to stand. Recast then shrinks the walkable ground by the mover's radius. It covers the box round the map's objects, paths, streets, virtual objects and triggers, 1,000 units wider on each side, within the grid's square.
- Each walkable cell carries the set of virtual objects over it, as `covers` decides, numbered within its tile, so a polygon never straddles an area's edge; a table per tile turns a polygon's number back into areas. A query rates a polygon by the least factor of its areas for the mover's class: closed is not passed, a lower factor costs length over factor, and areas closed to the mover that it stands in are left out, as on the streets. `SetVirtualObjectTerrain` and `SetTerrain` change the rating without a rebuild and bump the topology as before, so a route asked for earlier is discarded and asked for again.
- A person's move asks for a route over the persons' mesh. Its start and target move onto the mesh within 200 units across and 400 up or down. Detour's A* finds the polygons; their corners, pulled tight, are the route's points, each at the ground's height there, and the last is the target where the target lies on the mesh. The trace gives `route #601 'walker' action 1 over the ground: 4 points, 1266.27 units`. A move without a route fails as a vehicle's does, `fail … move: no route to (…): ` and one of `no way over the ground joins the start to the target`, `every way over the ground crosses an area its class may not enter`, `the target lies in an area its class may not enter`, `the start is not on walkable ground`, `the target is not on walkable ground`, `the search ran out of nodes` or `the way passes more than 16384 polygons`, and the next action starts.
- A person moves along its route's points at 100 units a second times the factor of the terrain where it stands, and does not step into an area closed to its class, as vehicles. A route found while an area was already closed went round it; where the mesh's cells meet its edge the route can run along that edge, and the mover is not held there. Persons on paths walk their points and ignore terrain, as before.
- A ground vehicle's route chooses the street to join and leave as before, by the straight line to it; the leg onto that street and the leg off it to the target go over the vehicles' mesh, and on a map without streets the whole move does. A leg with an end the mesh does not reach within 400 units up or down, such as a street on an overpass, stays straight. Boats and ships keep straight legs, the mesh being the ground under the water, and helicopters fly straight.
- A map without streets, virtual objects or paths builds nothing and its moves are T07's straight lines, as before; of the 50 installed maps only Montana's freeplay is one.
- Each tile is built from the input alone, on the scheduler's workers through `jobs::parallel_for`, and the tiles are added in order. A test builds the same map serially and on 1, 2 and 16 workers and compares every tile's bytes. Objects a script creates or deletes later leave the mesh as it is; spawning and deleting still bump the topology. The trace's load lines gain `walkable ground: 711 router boxes of 606 objects; persons 143 tiles, 1761 polygons; vehicles 72 tiles, 1400 polygons` (mission 01), and a missing or malformed prototype gives `prototype … gives no router boxes: …` once.
- The capture writes `ground next` for a route over the ground alone, `street next` for one over the streets. `openem4 --run` counts routes over the ground with their mean and worst cost.

Mesh parameters, persons and vehicles:

| Parameter | Persons | Vehicles | From |
|---|---:|---:|---|
| Radius | 20 | 45 | Persons: between half the depth (22) and half the width (67) of the stored bounds of the 2,606 placed persons facing x, chosen (probe 25). Vehicles: half the median width of the 4,732 placed vehicles facing x, 90.5. |
| Height | 110 | 126 | The median of 11,374 placed persons' stored bounds; the 90th percentile of 10,912 vehicles'. |
| Climb | 30 | 30 | Chosen. Only the ground is rasterized, so it matters only where the ground steps. |
| Slope | 45° | 45° | Recast's default, chosen; 1.4% of the installed grid cells are steeper, and 53 of 22,271 placed persons and vehicles stand on such a cell. |
| Cell, cell height | 10, 2 | 15, 2 | Radius over a whole number of cells. |
| Tile | 128 cells | 128 cells | 1,280 and 1,920 units; a border of the radius and 3 cells. |
| Regions, contours | | | Watershed, Recast's demo values: islands under 64 cells dropped, regions under 400 merged, edges simplified within 1.3 cells, not split; 6 vertices a polygon; no detail mesh. Monotone partitioning built LA freeplay's persons' mesh 25% faster and gave routes 3% longer. |
| Ends of a route | 200 across, 400 up or down | as persons' | Chosen (probe 25). |
| Search | 65,535 nodes, 16,384 polygons | as persons' | Detour's node limit; none of the 1,800 random routes measured below reached either. |

Chosen without evidence, each marked in the code, the probes in [inventory section 8](OpenEM4-Script-Inventory.md):

- The axes, signs and order of Yaw and Pitch; spheres and capsules as the boxes round them, capsules along z; the body transform of multi-body prototypes; the prototype's `Collision` not read; persons and vehicles not obstacles; objects created or deleted later not changing the mesh (probe 24).
- The persons' radius, the climb, the slope, how far a route's ends move onto the mesh, the mesh's extent, a route running along a closed area's edge not being held there, and the person's terrain factor and stop (probe 25).
- Legs over the vehicles' mesh to the street chosen by the straight line, legs whose ends the mesh does not reach staying straight, and boats' legs staying straight (probe 26).

Dependency: Recast & Detour 1.6.0 (zlib licence), the commit of tag `v1.6.0`, `6dc1667f580357e8a2154c28b7867bea7e8ad3a7`, from codeload. 16 sources are compiled: Recast's heightfield, area, filter, region, contour and polygon mesh sources and Detour's mesh, mesh builder, query and node sources. Recast's layers and detail meshes, DetourCrowd, DetourTileCache, the debug utilities and the demo are not. `DT_VIRTUAL_QUERYFILTER` gives the queries a filter of their own, `DT_POLYREF64` 64-bit polygon references. The licence is in `bin/licenses/Recast Navigation.txt`.

Checks against installed content, on the meshes as the session builds them. A point is on a mesh when a polygon lies under it within the climb, 30 units, above or below.

| Check | Mission 01 | LA freeplay | South Central freeplay |
|---|---:|---:|---:|
| Samples every 100 units along the ground paths only persons follow, on the persons' mesh | 1,048 of 1,057 (99.1%) | 3,124 of 3,127 (99.9%) | no such path |
| Random ground points in the mesh's extent, on the persons' mesh | 85.2% | 76.3% | 79.0% |
| The same on the vehicles' mesh | 82.0% | 70.7% | 73.5% |
| Placed persons on the persons' mesh | 65 of 75 | 352 of 360 | 718 of 1,005 |
| Of them, those within 30 units of the ground | 65 of 71 | 352 of 357 | 718 of 910 |
| Placed vehicles on the vehicles' mesh | 31 of 31 | 785 of 798 | 577 of 614 |
| Houses, and objects of at least 300 by 300 units, with every box centre off the persons' mesh | 50 of 50 | 168 of 168 | 247 of 247 |
| Lane points every 100 units on the vehicles' mesh | 724 of 724 | 7,634 of 7,810 | 9,609 of 9,758 |

The footprint check takes, on the ground, the centre of each box whose top lies above the ground and whose bottom lies less than a person's height above it. Boxes wholly under the ground close nothing; South Central has 34, floors of an open house, a fire station and a bridge.

- Mission 01. Of its nine paths only persons follow, two are birds' paths 1,690 units above the ground, whose four birds stand 800 up; along the seven others 1,048 of 1,057 samples lie on the persons' mesh, and the 9 off it lie within a radius of a house or a road sign. Of its 75 placed persons, 10 stand off the mesh: the 4 birds, 3 within a radius of a fence or park object, 2 inside a mission object and 1 inside debris.
- LA freeplay. The 3 path samples off the mesh lie inside boxes of street objects. Of the 176 lane points off the vehicles' mesh, 148 lie on lanes more than 30 units above the ground, overpasses and ramps the ground mesh does not hold.
- South Central's freeplay has no path that only persons follow. 160 of its placed persons, 26 of its vehicles and 85 of its lane points stand inside one box of `SoFi_Piece1.e4p` that reaches from 2 to 1,121 units above the ground, round a stadium; 95 more persons stand over 30 units above the ground, on things the ground mesh does not hold. Whether the original routes round that box is probe 24's question.

Costs, Windows, 16 hardware threads, Release, the default 15 workers, on an idle machine:

| Map | Router boxes | Persons' mesh: tiles, polygons, build serially / on 15 workers | Vehicles' mesh | Memory | A person's route, mean / worst | Vehicles' legs, added to the street search |
|---|---|---|---|---:|---|---|
| Mission 01 | 711 of 606 objects | 143, 1,761, 0.70 / 0.10 s | 72, 1,400, 0.38 / 0.05 s | 0.6 MiB | 0.12 / 0.37 ms, 299 of 300 pairs | 0.11 / 0.21 ms over 0.02 / 0.11 ms, 299 |
| LA freeplay | 4,347 of 3,609 | 674, 13,950, 2.98 / 0.35 s | 321, 10,888, 1.59 / 0.18 s | 4.4 MiB | 0.38 / 1.74 ms, 215 | 0.14 / 0.34 ms over 0.08 / 0.17 ms, 225 |
| South Central freeplay | 4,552 of 3,936 | 635, 13,780, 3.05 / 0.36 s | 302, 11,538, 1.60 / 0.19 s | 4.5 MiB | 0.50 / 2.52 ms, 248 | 0.14 / 0.32 ms over 0.11 / 0.54 ms, 259 |

Memory is the tiles' data, Detour's tile records and the tables of areas; Recast's working data for a tile is freed when the tile is done and was not measured.

The routes are between random points on each mesh, which can lie on islands or in areas closed to the class, so not every pair has a route. Building both meshes of a large map serially takes 4 to 5 seconds, 0.5 seconds on 15 workers. Rasterizing the ground and building the compact heightfield take half of it, regions 28%, the rest a tenth or less each. Dropping Recast's span filters, which a single ground surface hardly needs, saved 7% and changed 14 of 13,950 polygons; they are kept. The cheapest larger change would be a coarser person cell of 20 units, about four times fewer cells, at the price of narrow gaps: a 60-unit door would close. Setting up Detour's query of 65,535 nodes takes 0.04 ms of each route. No cache was added.

An authored street map loads with both meshes in about 40 ms, ten sessions of the equal-routes test taking 0.38 s; those maps span 6,000 by 5,000 units. `openem4_tests` takes 11 s against 7.3 s before this block.

Persons ordered round buildings, the last two scenarios below: on mission 01, #3065 at (-3665.77, 2215.32) sent to (-252, 1828), 3,436 units in a straight line that crosses ground off the mesh for about three quarters of its length, walks 5,092.01 units through 16 points and arrives at 51.950. On LA freeplay, #353360 `ccarp_15a` at (-6902.20, 7832.20) sent to (-8489, 2653), 5,417 units straight with over half that line off the mesh, walks 11,174.60 units through 16 points and arrives at 112.750. The routes cost 0.50 and 0.63 ms.

Digests at revision `5ff0086`, each scenario unframed and at 30, 60, 144 and irregular frames at speeds 1 and 2, serially and on 1, 2 and 16 workers, and with the default worker count: 37 runs a scenario, the route costs line left out.

| Scenario | Orders | Digest before | Digest | Capture bytes |
|---|---|---|---|---:|
| Base `MoveTo` | as in T07 | `fa3755b2c84931fa` | `fa3755b2c84931fa` | 142,302 |
| Interrupted | as in T07 | `49fec4b5bf8ff945` | `49fec4b5bf8ff945` | 142,302 |
| LA Mod first | as in T07 | `a2c70f52bb9d2305` | `a2c70f52bb9d2305` | 253,630 |
| Data on a vehicle | as in T07 | `47b237049bf3d49f` | `47b237049bf3d49f` | 142,298 |
| LA on a vehicle | as in T07 | `c439fe969be5d642` | `c439fe969be5d642` | 253,626 |
| Mission 01 | as in T07 | `021e2fb4d7598c49` | `021e2fb4d7598c49` | 143,802 |
| Mission 01 triggers | as in T07 | `a543508af0dad370` | `a543508af0dad370` | 143,817 |
| m01 by street | as above | `70dea98701456062` | `70dea98701456062` | 142,301 |
| LA freeplay by street | as above | `2781aa32a7fb38c1` | `65b0fac6154d03cc` | 855,273 |
| LA freeplay paths | as above | `ea8eb88da8166483` | `ea8eb88da8166483` | 860,734 |
| m01 person round buildings | `--move 1 #3065 -252 1828 --for 70`, Data | | `b008cbc4e2933c1c` | 142,300 |
| LA freeplay person round buildings | `mod:Maps/freeplay.e4m`, LA and Data, `--move 1 #353360 -8489 2653 --for 130` | | `042b8e3132b667a0` | 853,254 |

The capture holds no mesh, and in nine of the ten earlier scenarios nothing it holds changed: each person or vehicle ordered there has reached its target, at the same point, by the time of the capture, or in the two vehicle scenarios does not move, the installed `MoveTo` stopping at the `Vehicle` constructor; persons and vehicles on paths move as before. LA freeplay by street changed because #192014 is still driving at 120 s: its legs to and from the streets go round buildings, 56 points and 55,105.35 units instead of 44 and 52,466.78, so it stands elsewhere and the capture writes more route points. #67492's route has 22 points and 31,807.70 units instead of 21 and 31,806.70, and it still arrives at 80.550.

Every trace changed. Each gains the `walkable ground` line at load. worker01's orders gain a `route … over the ground` line each; its way to (-1100, 1000) and to (-1500, 800) is straight, and its way to (-800, 1100) bends at two corners, 719.39 units, so in Mission 01 triggers it enters `target_church` at 3.850 and `move_plank` at 5.850 instead of 4.100 and 5.950, and still arrives at 8.200. The m01 lorry's route has 19 points and 9,599.60 units instead of 15 and 9,497.03 and arrives at 25.000 instead of 24.750.

The frame-rate test prints the same `T07 digests: trace a3b15c9751529f5d, capture at 6 s 635ab6971bb9bcaa, at 12 s e8e7158ebff59061` line: its map has no navigation.

macOS. For Apple Clang on ARM64 to give the same meshes and routes, it must do the same single-precision IEEE operations as MSVC on x64. The Recast and Detour sources and `walk.cpp`, which inlines Detour's arithmetic, build with `-ffp-contract=off` outside MSVC, and nothing builds with fast-math. The two C libraries may still round `cosf` in Recast's slope test, and `std::cos` and `std::sin` for turned boxes, differently in the last place; that would change a triangle's walkability or a box's corner only at an exact edge. Nothing depends on addresses or hash order: tiles are added in order, and the hull of a box sorts distinct points. Nothing compares meshes between platforms yet: a digest of the authored test mesh printed into ctest's output, as the `T07 digests` line is, would show it.

Not done:

- The comparison with the original, which the checkbox needs; probes 24 to 26 settle the choices above.
- Raised walkable surfaces: bridge decks, floors and roofs. The mesh holds only the ground, so a person cannot cross a river by a bridge whose deck the ground mesh does not hold, and a person standing on one routes from the ground below it within 400 units.
- Steering and avoidance. Contact between movers is in the block on Jolt below.
- Helicopters still fly straight; boats' legs to and from waterways stay straight.
- The street to join is still chosen by the straight line to it: 25 of 300 random LA freeplay vehicle routes fail because the vehicle cannot reach that street over the ground, where another street might be reachable.
- No picture of a mesh over a map: the checks above stand in for one. Drawing the polygons over the terrain in the viewer would be the next step if a doubt remains.
- macOS: the hosted run has to build these commits and pass; the meshes have not been compared between platforms.

The T08 checkbox stays open.

**Item 2, physical interaction, Windows: what the content needs, and Jolt for contact.** Before anything was integrated, the installed prototypes, maps and scripts were counted to find which physical interactions the supported scenarios depend on. The answer decided the scope: movers stopping for one another is the one interaction the runnable scenarios reach, so Jolt Physics holds the bodies and answers sweeps, and nothing falls, tips or is pushed. The sources were the 11,802 binary prototypes and 54 readable maps of Data and the four mods, the 631 installed scripts, the editor's dialog definitions in `Data/UI/Dialogs` (`PhysicsEditor.xml`, `childeditor.xml`, `childactivator.xml`, `TraitsEditor_Object.xml`, `trigger.xml`), and throwaway C++ tools outside the repository linking the content library, one of them a copy of the map reader that keeps the bytes it skips. `ctest --preset native` passes; with both game variables set, 166 of 167 cases pass and the symbolic-link case skips.

What the prototypes store under `PhysicsObject`, beyond the router boxes:

- 6,639 physics objects. `Enabled` is 1 on 112: 110 small objects (barrels, bins, buckets, pylons, barrier signs, boxes, chairs, tyres, bicycles, stones, gas bottles), one open-house floor and a buoy; 0 on 6,527. Of the 6,077 that hold bodies, `freezed` is 1 on 6,065 and 0 on 12 (the buoy, a tent, five stretchers and five spine boards); `static` is 1 on 8 (open-house floors, ruin walls, a barrage, an invisible pillar). `collMode` is 4 and `refBody` 0 on all. The object dialog has `EnablePhysics`, `PhysicsFreezedAtStartup` and `PhysicsStayFreezed` per placed object; where a map stores them was not found.
- Each geom has a mass, a density (1 on 13,814 of 13,889), a friction, a bounce (0.2 on 13,793) and a bounce velocity; each body a rolling friction.
- 2,332 joints in 63 prototypes: 61 persons carry a 20-body ragdoll with 18 one-axis joints (class 2) and 20 two-axis joints (class 4), `crane03` has 4 bodies and 6 class 1 joints, `bird01` 5 and 8. The 562 that name `PersonPhysics.e4p` or `PersonChildPhysics.e4p` keep theirs in those XML files, which are not read.
- Vehicles: one body each, 950 with two boxes and 685 with one. Over the 12,830 placed vehicles whose prototype has boxes, their union is a median 216 units along model x, 83 across and 66 high (10th percentile 161, 74, 58; 90th 286, 105, 116). The model's x axis points along the way for 844 of the 871 vehicles placed on forward paths, against it for 10.
- Movable in the files' sense are the 112 enabled objects, frozen until something unfreezes them. Everything else is a collision shape only.

Calls and callbacks in the installed scripts, counted as the name followed by `(`, so definitions and comments count (Data, LA, BH, MT, SC):

| Name | Calls | Where |
|---|---|---|
| `EnablePhysicsSimulation` / `DisablePhysicsSimulation` | 73, 3, 0, 1, 0 / 8, 2, 1, 3, 1 | 14 Data missions, LA's mission 16 and lamod07; diver drops and MT's dead and lift commands |
| `UnfreezePhysics` / `FreezePhysics` | 42, 1, 0, 0, 0 / 10, 0, 0, 2, 0 | 10 Data missions, mission 01 among them; lamod07 |
| `SetCollisionMode` (`PHYSIC_COLLISION_*`) | 64, 1, 0, 15, 0 | 9 Data missions, the tutorial's commands, lamod08, 7 MT files |
| `ApplyForce`, `StartPhysicsEvent`, `SetFloatage`, `SetPhysicsStatic` | 21, 18, 9, 7 in Data only | missions 1, 2, 8, 9, 10, 13, 14, 17, 18, 20 |
| `OnCheckMoveCollision` | defined in 12 missions | Data 2, 3, 8, 10, 13, 18, 20, d01, d02, d03, the tutorial; MT's mission script |
| `OnCollision` / `OnPhysicsEvent` / `OnHit` / `OnContact` | 8 / 12 / 11 / 1 definitions | `OnCollision` in Data 1, 2, 8, 11, 13, 14, 19 and d02 |
| `IsCollidingWithVirtualObject`, `CollectObstaclesOnVirtualObject` | 0, 61, 302, 96, 75; 30, 80, 120, 49, 82 | 80 command files of the four mods; 8 Data and 3 LA missions and 35 mod command files |
| `IsCollidingWithTrigger`, `CollectObstaclesOnTrigger`, `Game::IsInTrigger(name, Vector)` | 5, 12, 0, 1, 0; 18, 11, 0, 0, 0; 10 in Data | missions 5, 10, 17 to 20 and d03, lamod02, 03, 06, 08 and 10; four Data commands that enter stations |
| `FindFreePosition`, `GetPotentialCollisions` | 5, 42, 126, 62, 36; 0, 0, 1, 4, 1 | 114 mod command files and 5 missions; `move.script` in BH, MT and SC and three other MT files |
| `IsCarryingPerson`, `IsLinkedWithPerson`, `IsPulling` | 64, 125, 241, 134, 132; 87, 124, 241, 148, 132; 26, 89, 189, 70, 96 | commands in every root |
| `PushActionPull`, `PushActionLiftWithCrane`, `PushActionEnterBasket`, `PushActionPickUp`, `PushActionLinkPerson` | 6, 18, 15, 9, 7 in all | towing, cranes, the ladder basket, carrying, leading arrested persons |

- `OnCheckMoveCollision(GameObject*, Actor*)` returns `MCC_HALT_CONTINUE` 15 times, `MCC_IGNORE_CONTINUE` 13 and `MCC_HALT_DONE` twice, once in a comment; every definition ends with `MCC_HALT_CONTINUE`. Mission 8's train and mission 20's ship kill persons and destroy vehicles in their way and go on, d01's convoy plays a hint when it halts, mission 3 lets its dealers' car and persons through in a cutscene, and MT's script halts vehicles at virtual objects with user data 32 and lets trains through. So the original asks the mission when a moving person or vehicle is about to meet another actor, and by default halts it and lets it go on.
- `ActivateOBBCollision` is called on mission 11's plane and mission 14's rail waggons, and mission 3 tests `GetOBBCollision` for a car against a person: oriented boxes are something a mission switches on, so the default shape is something else.
- Mission 01, a supported scenario, drops its church: its `Collapse` timer, 21 s in, unfreezes the two `Debris` objects, about 940 and 1,110 units above the ground, `OnCollision` injures any person but worker01 they hit, and a hit on the `Barrel` (`container02_m01`, enabled) pushes it with `ApplyForce` and sets the heap burning if the barrel burns. The fire and the casualty of the reference scenarios come from there. Its `Start` stops at its first statement, `Game::CreateAreaLightsAroundTrigger`, so none of this runs yet.

Attachments:

- An object's `children` in a map are not placements: 36,779 IDs in 3,662 records, of which 35,267 name no placed object and 1,512 do, none standing where a prototype's `Child` entry would put it. Houses list hedges, walls and persons near them.
- A vehicle's data holds a second name on 669 vehicles: a person standing beside it, within 300 units in 601 cases and never at it, and never a car on a path. Read as the car's owner, not an occupant.
- Prototype `Child` entries are parts of the model: wheels (5,757, of which 5,633 have no physics), doors (2,009; 1,953) and superstructures (613; 558) move with their vehicle and the renderer draws them with it. `Instantiate` is 1 on 837 `Children` entries, furniture and house parts, and 175 `Walls` entries, never on a vehicle's moving parts.
- What moves with what at run time is made by actions: carrying, towing, cranes, the ladder basket, leading a person, entering a car. None was registered, and no runnable scenario reached one; item 3 registers entering and leaving a car.

Triggers. A trigger record holds, before its outline, a float height (512 on 231 of 414, 200 on 82, from 5 to 4,618), a u32 and a name. The editor's trigger dialog has a height and the checkboxes `Objects`, `Vehicles`, `Persons`, `By name`, `Person squads` and `Vehicle squads`; read as bits 1 to 32 in that order, the 15 triggers with bit 8 are exactly the 15 that hold a name (m05's `tdealer` triggers name `customer`), mission 01's `target_church`, whose `OnTrigger` waits for a vehicle, has 2, and `move_plank` has 4. 51 have none. Whether the original tests a point or a shape is not in the files: `OnTrigger` names its argument `Collider`, `GameObject::IsCollidingWithTrigger` takes an object and `Game::IsInTrigger` a point, which hints at shapes for objects and measures nothing.

What this decided:

- Contact and stopping between persons and vehicles: implemented, from `OnCheckMoveCollision`'s default.
- Moving attachments: not implemented. Nothing in the files attaches one placed object to another, and the actions that do belong to the next item.
- Trigger entry: the origin test is kept; the shape test is added beside it to measure the difference.
- Script calls: none. No runnable scenario reaches a collision or physics call; registering `UnfreezePhysics` alone would not let mission 01's `Start` run.
- Rigid bodies: not simulated. The first content that would need them is mission 01's collapse at 21 s, which also needs `Start` to run, `OnCollision`, `ApplyForce`, `IsBurning`, `Burn` and `Person::Injure`. Item 4 registers `IsBurning` and `Burn`.

What Jolt does now (`src/game/collision.*`, no Jolt type in the header):

- One physics system per world on a map with navigation, built after the meshes: a static body for each placed object whose prototype has physics geoms (`content::physics_boxes`, every geom of every body, router flag or not), a kinematic one for each person and vehicle. A person is an upright cylinder of the persons' walking radius and height, 20 and 110 units; a vehicle its boxes, or without any a cylinder of 45 and 126. Bodies are made in spawn order; an object a script creates gets one at the origin; a delete frees it with the entity's slot, so the undo of a delete keeps the body and the undo of a create frees it; an unload frees the system. A map without navigation, Montana's freeplay among the installed ones, builds nothing and its movers go through one another as before.
- Units: Jolt is tuned for metres, and a placed person's stored height is a median 110 units, so a unit is about 1.6 cm. A unit is taken as 1/64 m: a power of two, so converting is exact, and a person stands 1.72 m.
- Each mover's body follows it at its turn in the movement pass; a vehicle turns to face the way it went, starting from its placed model x axis. The system steps once a tick after actions advance with Jolt's single-threaded job system; with no dynamic body, that only updates its broad phase.
- The one question asked of it is a sweep: the mover's shape, a vehicle's boxes turned to the way it goes, cast along its step plus the gap, returning the movers it would meet and how far along. Hits are sorted by distance then spawn order, so the order in which Jolt finds them does not matter.
- Determinism: Jolt runs on the session's thread, bodies are added, moved and removed in the same order every run, and cross-platform determinism is on. Route jobs still run on workers and are applied at the boundary as before. Facing comes from `sqrt` alone, and the quaternions from half-angle formulas, so no C library sine or cosine is called.
- Not used for: static obstacles, which the walkable meshes handle; the 3,942 static bodies of LA freeplay are built and no query reads them yet. Their first readers would be `FindFreePosition`, `CollectObstaclesOn*`, `IsColliding*` and falling debris.

The contact rule, `advance` in `world.hpp`:

- On a map with navigation, a person or vehicle on a route over streets or ground, or on a path, sweeps its step plus 20 units. The first person or vehicle it would touch holds it 20 units short of touching, measured along the sweep: traced as `halt #601 'walker' behind #602 'guard' at (440.00, 0.00, -782.00)`. When nothing holds it, it goes on, `go on #601 'walker'`. One it already overlaps is not in its way. Straight moves, helicopters' among them, go through.
- So that nobody waits forever, a mover goes through the one in its way, traced as `pass ... through ...: why`, until its step no longer leads into it: when following who waits for whom from that one leads back to it and it is the first of that ring in spawn order (`each waits for the other`); and when that one stands, with no orders and no path, and has held it for 5 s (`it has stood in the way 5.000 s`). Traffic still queues behind a mover held at a red light or by another mover.
- The capture writes each waiting mover's state, `waiting behind <spawn> since <ms> through <spawn>...`, and each vehicle's facing.
- The movers that took their turn this tick stand where they went and the others where they stood, so the outcome depends on spawn order, as everything in the pass does.

Trigger entry by shape. `set_trigger_shapes`, or `--triggers shape` on `--run`, makes a trigger test a mover's body seen from above instead of its origin: a person's circle, or the hull of each of a vehicle's boxes turned to its facing, overlapping the outline. A walker of radius 20 at 5 units a tick enters a square at 3.000 and leaves at 5.000 by its origin, at 2.850 and 5.200 by its shape; a car whose box reaches 100 units ahead enters 250 ms earlier. On mission 01 with worker01 ordered to (-800, 1100), it enters `target_church` at 3.000 by its shape against 3.850 by its origin, its route running along the outline, and `move_plank` at 5.600 against 5.850; two persons on paths enter `target_church` 200 and 50 ms earlier. Trigger heights and kinds are still not read: every trigger reports persons and vehicles, at any height.

Dependency: Jolt Physics 5.7.0 (MIT) at `cf16769bb0ede9c45d57d06068ff0689e9702f5c`, the commit of tag `v5.7.0`, from codeload, built from its `Build` directory as a subproject, which makes only the library. Options and why:

- `CROSS_PLATFORM_DETERMINISTIC` on: Jolt then builds with `/fp:precise` or `-ffp-contract=off` and without FMA, and gives the same results on every compiler and architecture it tests, macOS ARM64 with Clang among them.
- No x86 instruction set beyond SSE2, `USE_SSE4_1` to `USE_FMADD` off: Windows 11 does not require AVX, AVX2, LZCNT, TZCNT or F16C, and under Ninja Jolt's build file emits no instruction-set definitions anyway, as it keys them on Visual Studio's platform name. ARM64 uses NEON without options. Speed does not matter while nothing is simulated.
- GPU compute (`JPH_USE_DX12`, `JPH_USE_VK`, `JPH_USE_MTL`, `JPH_USE_CPU_COMPUTE`), the debug renderer, the profiler, object streams, debug symbols, floating-point exceptions and install rules off; `USE_STATIC_MSVC_RUNTIME_LIBRARY` off, as the rest of the build uses the DLL runtime; link-time optimisation off; Jolt's own `/Wall /WX` off.
- `openem4_content`, which holds `collision.cpp`, is the only target that links it, privately; its compile definitions, `JPH_CROSS_PLATFORM_DETERMINISTIC` and `JPH_OBJECT_LAYER_BITS=16`, come from the Jolt target. FetchContent's `SYSTEM` keeps its headers out of this project's warnings, and `collision.cpp` builds with `-ffp-contract=off` outside MSVC, as `walk.cpp` does. The licence is in `bin/licenses/Jolt Physics.txt`.
- Cost: its 132 sources build in 22.0 s on 16 threads into a 6.9 MB library, and a clean build of everything took 110.7 s against 91.1 s without it. `openem4.exe` grew from 4,526,592 to 5,563,392 bytes and `openem4_tests.exe` from 4,018,688 to 5,108,736, both with this item's code.

Five minutes of LA freeplay, its path traffic and no orders, 15 workers, through a scratch tool that reads the world at the end: 1,158 persons and vehicles at load and 997 at 300 s, the rest deleted at the open ends of their paths; 69 still follow paths. One mover waits, for 4.25 s, behind a freeplay event person standing in its way (`ccarp_*`); none has waited 30 s. Over the five minutes the trace holds 468 halts, 315 passes and 293 go-ons, and no mover waits in a ring at the end.

- Without the 5 s rule, in an earlier version, 104 of the 147 movers still on paths waited at 300 s, in 22 queues each headed by a mover that stood with no orders and no path: 85 behind freeplay event cars and persons, named `ccar_*`, `ccard_*` and `ccarp_*`, which stand in lanes, and 19 behind other standing persons. That is what the rule is for.
- Whether the original shows those event objects before their event is not in the files read. No script or spec names them; their persons' record flags match every other person's; bit 0x100 of the u32 that starts the object record's 10-byte field is set on 43 of LA freeplay's 49 event cars and on none of its other vehicles, and the traits dialog has `Visible`, `Pullable` and `Recoverable` boxes it could be.

Costs, Windows, 16 hardware threads, Release, the default 15 workers, an idle machine. The collision world is built three times in one process with the session's rules after its prototypes are read; memory is the process's private bytes before and after, so it includes Jolt's fixed tables for 65,536 bodies. Ticks are timed in the session, the time spent in Jolt (moving bodies, sweeps, the step) apart from the rest of the tick, which includes waiting for route jobs.

| Map | Static bodies: objects, houses, open houses | Kinematic: vehicles, persons | Shapes | Build | Memory | First step | A tick's physics, mean / worst | The rest of the tick, mean / worst |
|---|---|---|---:|---|---|---|---|---|
| Mission 01 | 585, 48, 0 | 31, 75 | 151 | 1.5 to 2.3 ms | 2.1 to 2.7 MiB | 0.16 to 0.22 ms | 0.047 / 0.44 ms, paths and 20 vehicles sent, 120 s | 0.089 / 0.97 ms |
| LA freeplay | 3,816, 113, 13 | 798, 360 | 490 | 6.0 to 7.2 ms | 3.6 to 4.3 MiB | 1.0 to 1.2 ms | 0.194 / 4.72 ms, paths, 300 s; 0.309 / 4.41 ms with 100 vehicles sent | 1.446 / 5.37 ms; 1.469 / 4.23 ms |
| South Central freeplay | 4,053, 170, 64 | 614, 1,005 | 473 | 6.5 to 7.5 ms | 4.3 to 4.6 MiB | 1.1 to 1.3 ms | 0.192 / 1.10 ms, 100 vehicles sent, 300 s | 1.009 / 6.07 ms |

- "Sent" is a scratch harness's order: that many vehicles not on paths, in spawn order, each to the position of the vehicle half the list further on, between 1 and 3 s. South Central's freeplay has no path that objects follow, so nothing moves there without orders, and its ticks then spend 0.002 ms in Jolt.
- A sweep costs about 1.5 µs: LA's paths make 753,476 in 6,000 ticks for 0.194 ms a tick. With 100 vehicles sent, South Central has 11 movers waiting at 300 s, the longest for 29.8 s in a queue behind a standing event person, and LA one.
- Nothing is out of proportion to a 50 ms tick. The worst physics tick on LA freeplay, 4.4 to 4.7 ms, is 25 times its mean and was not traced to a cause; the first step after the build takes 1.0 to 1.2 ms. If it matters, the cheapest change is to call Jolt's `OptimizeBroadPhase` once after the static bodies are added, as its documentation advises after adding many bodies; that was not tried. Building the collision world adds under 10 ms to a load of seconds.

Digests at revision `d9c24b9`, each scenario unframed and at 30, 60, 144 and irregular frames at speeds 1 and 2, serially and on 1, 2 and 16 workers, and with the default worker count: 37 byte-identical outputs a scenario, the route and collision cost lines left out.

| Scenario | Orders | Digest before | Digest | Capture bytes |
|---|---|---|---|---:|
| Base `MoveTo` | as in T07 | `fa3755b2c84931fa` | `89af8d99ac2c22ca` | 143,077 |
| Interrupted | as in T07 | `49fec4b5bf8ff945` | `c8c2819511bc7a2b` | 143,077 |
| LA Mod first | as in T07 | `a2c70f52bb9d2305` | `ed5e9f6b7cbde8a3` | 254,405 |
| Data on a vehicle | as in T07 | `47b237049bf3d49f` | `af894c84e66e4763` | 143,073 |
| LA on a vehicle | as in T07 | `c439fe969be5d642` | `bc802ce9717cc134` | 254,401 |
| Mission 01 | as in T07 | `021e2fb4d7598c49` | `5948bcfe3207e0a8` | 144,577 |
| Mission 01 triggers | as in T07 | `a543508af0dad370` | `7f54798527ef4878` | 144,592 |
| m01 by street | as in item 1 | `70dea98701456062` | `017faf21f66bbdf5` | 143,076 |
| LA freeplay by street | as in item 1 | `65b0fac6154d03cc` | `f085ae92957a19ae` | 875,667 |
| LA freeplay paths | as in item 1 | `ea8eb88da8166483` | `2c918bde1ebec4a1` | 882,688 |
| m01 person round buildings | as in item 1 | `b008cbc4e2933c1c` | `ddf50ef2338c4139` | 143,075 |
| LA freeplay person round buildings | as in item 1 | `042b8e3132b667a0` | `6c023661ddba121f` | 873,179 |
| Mission 01 triggers by shape | Mission 01 triggers and `--triggers shape` | | `7f54798527ef4878` | 144,592 |

Every digest changed:

- Every capture writes each vehicle's facing, 25 bytes for each of mission 01's 31 vehicles, and the state of each mover still waiting at the end. Every trace gains the `collision:` line at load. With only those two changes, before contact was added, the twelve traces less that line were byte-identical to the previous ones, and so were the captures of m01 by street, LA freeplay by street and LA freeplay paths with the facing taken out, the three compared.
- Contact. In none of the twelve does a line about a mover that meets nothing change. On mission 01, five persons walking their paths meet, 14 contact lines by 10 s: two on one path meet head-on at 0.050 and the first in spawn order goes through, and two queue behind a third; their positions at the capture differ, which changes the seven mission 01 captures. worker01 meets nobody: its trigger entries at 3.850 and 5.850 and its arrival at 8.200 are as before. The m01 lorry meets path walkers three times, each ring resolved at once, waits behind a woman standing in the street and two cars parked near its target for 5 s each, and arrives at 40.000 instead of 25.000. #3065, the m01 person sent round buildings, meets nobody and still arrives at 51.950; others meet on its map, 144 contact lines in 70 s. On LA freeplay #67492 waits twice behind a car on a path, 4.85 s in all, and arrives at 85.400 instead of 80.550, #192014 waits behind five standing movers on its way, and #353360 waits 5 s behind a standing person and arrives at 117.750 instead of 112.750. LA freeplay's paths give 528 contact lines in 60 s, and 45 path ends instead of 58, as vehicles that waited have not reached them.
- Mission 01 triggers by shape gives the same capture at 10 s as by origin; its trace differs in four entry ticks, given above.
- The `T07 digests` line is unchanged, `trace a3b15c9751529f5d, capture at 6 s 635ab6971bb9bcaa, at 12 s e8e7158ebff59061`: its map has no navigation, so no collision world.

Chosen without evidence, each marked in the code, the probes in [inventory section 8](OpenEM4-Script-Inventory.md):

- The shapes: a person an upright cylinder of the persons' walking radius and height, a vehicle its physics boxes, every geom, or without any a cylinder; bodies upright, a vehicle turning at once to face its way; 1/64 m to a unit (probe 27).
- The contact rule: sweeping the step plus the gap; the 20-unit gap, measured along the sweep; hits by distance, then spawn order; a mover already overlapped not in the way; straight moves going through; movers stepping in spawn order against the others' current positions; the ring rule and who goes through; going through a standing mover after 5 s; contact only on maps with navigation (probe 27).
- Static bodies for every placed object with physics geoms, which nothing reads yet; an object a script creates unturned at the origin, as before (probe 15).
- The origin test for triggers, and the shape test's footprint (probe 17).
- Nothing falls, tips or is pushed, and nothing attached moves (probes 28 and 29).

What an observation of the original would settle, for each part of the checkbox:

- Obstacle contact: probe 27's authored mission logs every `OnCheckMoveCollision` with both actors and the tick: whether persons stop for persons, cars for persons and parked cars, whether a car on a path waits behind a parked car for good, goes round or goes through, and how two movers meeting head-on get past.
- Vehicle stopping position: in the same probe, a car driven along its lane toward a parked car of another length, both positions logged when it halts. The gap between bumpers is 20 units here, and the stop depends on both vehicles' boxes; a stop that depends only on the distance between their origins would show the original uses circles.
- Moving attachments: probe 29 logs, every 50 ms, a towed car, a carried patient, a firefighter in the ladder basket and a person in a car beside what carries them: whether they move in the same tick, keep their offset and turn with it.
- Collision-trigger timing: probe 17 walks a person and drives a car straight across a square trigger's edge and logs the position at `OnTrigger`: on the edge for the origin rule, a radius or a car's front short of it for the shape rule. `--triggers origin|shape` gives both predictions for any order, within the one-tick window of T07. The same probe confirms the bits of the trigger's kinds and how its height applies.

Tests, authored maps only:

- `content::physics_boxes` on the kiosk prototype, and the count over Data's prototypes (2,669 with geoms, 5,269 geoms) when the game variable is set.
- Bodies: a map's objects with physics geoms, persons and vehicles get them; a create adds one, a delete frees it, a callback that deletes a van and creates a box and then fails leaves the van's body and frees the box's; an unload frees the system; a map without navigation builds none.
- A person stops at x 440 behind one standing at 500, goes on 0.4 s after it leaves, and passes it 5 s after halting if it stays.
- A car with a 200-unit box stops at x -270 behind a parked truck with a 300-unit box at 0, then passes it.
- Two persons meeting head-on and two crossing give the same lines serially and on 1, 2 and 16 workers, three runs each.
- A trigger entered at different ticks by origin and by shape, for a person and for a car.
- The installed tests assert mission 01's collision line and the lorry's lines. `openem4_tests` takes about 12.5 s, against 11.6 s before.

Not done:

- The comparison with the original, which the checkbox needs: probes 17 and 27 to 29.
- Rigid bodies. Mission 01's collapse needs its `Start` to run and then `UnfreezePhysics`, falling bodies with the prototypes' masses, `OnCollision`, `ApplyForce`, `IsBurning`, `Burn` and `Person::Injure`. Item 4 registers `IsBurning` and `Burn`. Its debris' prototypes have `Enabled` 0, so the switch that lets them fall is the map's or the script's (probe 28).
- `OnCheckMoveCollision` is not called and the `MCC_*` constants are not registered, so no mission can let a mover through or end its move. None of the runnable scenarios' missions defines it.
- Movable objects are not in the contact rule: of the enabled prototypes, mission 01 places 44 objects, LA freeplay 96 and South Central 198. The walkable meshes route round them; movers on lanes and paths go through them, as through any object.
- Trigger heights and kinds are read past, not used.
- Attachments. Occupants move with their vehicle since item 3.
- A map without navigation has no contact; helicopters go through everything; vehicles turn at once.
- macOS: the hosted run has to build Jolt and these commits with Apple Clang and pass; no trace has been compared between platforms.

The T08 checkbox stays open.

**Item 3, part (a), inventory for the whole item: what the content defines for units and commands.** Item 3 is done in three parts: (a) this inventory, the script object model, and vehicle entry, exit and occupancy; (b) selection, dispatch from the base with costs, and cancellation; (c) roles, equipment and the three scenarios. The sources were the Specs of Data and the four mods, the 11,802 binary prototypes, the 50 readable maps, the 631 scripts parsed with `script::parse_script`, the editor's dialog definitions (`proto_traits.xml`, `VehicleEditor.xml`, `crew.xml`, `TraitsEditor_Person.xml`, `TraitsEditor_Vehicle.xml`), and throwaway C++ tools outside the repository linking the content library. Script counts are over the syntax trees, as in the script inventory; a method's class is its receiver's declared type where the receiver is a variable, parameter, field or cast, and otherwise the class it is most often called on.

Unit definitions:

- `Specs/vehicles.xml`, in Data only; no mod ships one, so with a mod mounted Data's is read. Corrected in part (b): the units the vehicle browser offers are the unit files under each root's `Units` directory, which LA Mod and the other mods ship; `vehicles.xml` is read as well but disagrees with them on prices. 4 groups (Ambulance, Fire Dept, Police, THW), 29 vehicles, 45 crew entries of 13 kinds and 14 equipment entries. A vehicle has a name (a string ID such as `ID_NAME_RTW`), a prototype, `space`, `loadspace`, `requires`, `speed`, `price` (0 to 4,000), `nodisplay` on 2 and `sendbuttons` on 1. A crew entry has a name, a prototype, an `alternative` on the doctors and policemen (the female model), `space` (1 on all 45), `requires`, `price` and `freeplayprice` (equal on all 45, 25 to 1,000) and `defaultCount` 1 on 21. `requires` lists missions 1 to 20 on all 74 vehicle and crew entries. Every vehicle's prototype exists; three crew prototypes and both alternatives name files Data does not hold (`doctorm`, `policemanm`, `psychologist`, where Data has `doctor_m`, `policeman_m` and `profiler`).
- Seats. The editor's prototype dialog has Passengers and Transports (`NumPassengers`, `NumTransports`). 267 of Data's 273 vehicle prototypes hold 0 passengers, RTW and NEF among them, though their crews enter them; where a Data prototype sets the fields they match `space` and `loadspace` (ITW 4 and 9, RHF 1 and 1, GTW 0 and 10), except DEKONP's 0 passengers against 3. LA's own vehicles are not in the spec, and 41 of its 169 vehicle prototypes set passengers (2 to 8) and 35 transports (1 to 9): its Dodge Charger 2 and 2, its ambulances 2 and 1. Read: a vehicle the spec lists takes its seats from there, any other from its prototype.
- `Specs/freeplaybase.xml` (Data, LA, BH, SC): Data's lists 25 vehicle prototypes with a count each, 3 or fewer, 0 on 13. `Specs/transaid.xml`: for missions 17, 18, 23, 24 and 25, vehicle and person kinds by spec name with a count, -1 excluding a kind.
- Money. `campaign_params.xml` gives 19 missions a `StartBudget` (12,500 to 25,000) and an `InjuredSavedReward`; mission 1 has no entry (the map's 20th stored value equals the budget for 14 of 18 missions, T04). The freeplay files give `StartBudget` (Data's single-player freeplay 75,000, LA's 120,000 to 999,999,999) and, in every single-player and two multiplayer files, `SellFactor` 0.5: read as the share of a unit's price returned when it is sent back, for part (b). Scripts read and set money with `Mission::GetMoneyLeft` (162 calls in 45 files) and `Mission::SetMoney` (125 in 45). Corrected in part (b): `campaign_params.xml`'s missions are the campaign's city phases, with quests to buy vehicle types; a mission's budget is `campaign.xml`'s `budget` (mission 01: 7,500). The manual applies `SellFactor` to selling a vehicle from the freeplay base, not to a unit sent back.

What a prototype stores for a person (194 in Data, 53 in LA):

- `Role`, the editor's Person Role: 1 on all 112 of Data's `Civil` persons and one police model, 2 on every person under a squad folder in every root (Ambulance, Fire Department, Police, TEC, LA's departments, US Army, government agents: 393 files), 5 on every `Animals` prototype and LA's two police dogs, 3 on Data's two rebels and a street racer, 0 on four dummies and SC's gang members and tourists. Read: `ROLE_CIVILIAN` 1, `ROLE_SQUAD` 2, `ROLE_GANGSTER` 3, `ROLE_ANIMAL` 5, and `ROLE_DROWNING` 4 by elimination, which no prototype holds and scripts set with `SetRole`.
- `SquadType`, the editor's Function: 1 on all 14 Data firefighters and divers, 2 on the 18 police, 3 on the 21 ambulance persons, 4 on the 4 engineers, 0 elsewhere. It is the department: doctors, paramedic teams, single paramedics and dog leaders all hold 3. Nothing else tells a paramedic team from a doctor or a single paramedic but its name, model and commands; `Flags` 256 is on every paramedic and dog leader and on 45 civilians. So the person types the scripts test (`PT_*`, `GetPersonType`, `IsParamedicTeam`) have no field in the files.
- Default commands (the prototype's list, 65 names on Data's persons, 83 on LA's), `Gender`, `Voice`, `AnimalRole` and resistances. Equipment, life, injury and contamination are per-object traits in the map (`TraitsEditor_Person.xml`) and are not read. Corrected in part (c): life, health, injury and the role are read; equipment and contamination are not.

What a prototype stores for a vehicle (273 in Data, 169 in LA, 2,023 in the five roots):

- `TaskType`, the editor's TaskForce Vehicle Type. In Data each value from 1 to 27 and 29, 100 to 102, 200, 300 and 400 is held by one kind of vehicle, and each kind's file names a `VT_` constant: 1 `fgr` (`VT_THW_FGRR_BKF`), 2 `fgrb`, 3 `fgri`, 4 `asf`, 5 `dekonp`, 6 `dlk`, 7 `rw`, 8 `tlf`, 9 `lf`, 10 `flb`, 11 `lpf`, 12 `fmb`, 13 `tfmb`, 14 `sw`, 15 `mtw`, 16 `phc`, 17 `stw`, 18 `waw`, 19 `getawaycar`, 20 `itw`, 21 `nef`, 22 `rhc`, 23 `rhf`, 24 `rtw`, 25 cabs (`VT_TAXI`), 26 buses, 27 civil cars with a driver (`VT_DRIVERCAR`), 100 `fgr_rb_dozer` (`VT_THW_FGRR_RL`), 101 `fgr_rb` (`TRL`), 102 `fgr_t` (`BH`), 200 `gtf`, 300 `gtw`, 400 `transevac`; 0 on 227, civil cars without a driver among them (`VT_NOSQUAD`). 29 is the TV helicopter, which no constant names; 28 is on no prototype. The spec's names agree (`ID_NAME_RL` is `fgr_rb_dozer`). LA reuses the values: its patrol cars hold 15 and 17, its ambulances 24.
- `NumPassengers` and `NumTransports` as above; `Driver`, a civil person prototype on 150 of Data's vehicles; default commands (36 names on Data's vehicles, `EmptyCar` on 18, `MoveTo` on 29, `GoHome` on 28).
- Doors. 2,009 `Doors/Child` entries, each a child prototype (the door's model) at a position in the vehicle's model, with a `Door` element: `ActionType` 0 to 3 (the editor's Door Action), `Type` 0 or 1, `GroupId`, axis, opening angle and sounds. Over the five roots' 2,023 vehicle prototypes: 879 doors of action 2, 799 of them ahead of the model's origin (the front side doors); 195 of action 1, 167 of them at or behind it, and 110 of the 129 vehicles with one are squad vehicles (equipment compartments); 280 of action 3, ahead of the origin on 177 and behind the vehicle's action-2 door on 47 of the 97 vehicles with both; 418 of action 0. Nothing else in a prototype marks where occupants get in or out, and scripts ask for doors only as `TARGET_PASSENGERDOOR`, `TARGET_REARDOOR` and `TARGET_EQUIPMENTDOOR`. Read: passenger door 2, equipment door 1, rear door 3, the last weakest. The editor's `crew.xml` dialog shows a car's crew slots and the space left.

Commands:

- With a script or built in. Data's prototypes name 95 commands; Data's scripts define 85 of them, and 10 have none: `CommitSuicide`, `CrossBridge`, `EnterHouseFromDLK`, `Observe`, `OpenDoor`, `Push`, `RaisePerson`, `Talk`, `UnloadTransEvac` and `UseCannon`, one prototype each. The 50 names on Data's placed objects all have scripts. LA's 157 prototype and 65 placed names all have scripts in LA or Data; BH leaves 38 and 6 without, MT 10 and 0, SC 39 and 0, nearly all `Dummy` markers and commands of files the mod does not ship. None of the 10 is needed by the three scenarios. What is built into the original is not commands but the actions scripts push and the state they read.
- Entering and leaving are scripts: `EnterCar` on 57 of Data's person prototypes and 45 of LA's, `EmptyCar` on 18 and 55 vehicle prototypes. Data's `EnterCar` checks the target and pushes a move to a door (`PushActionMove(mode, Actor*, TargetPoint)`), a turn (`PushActionTurnTo`) and the entry (`PushActionEnterCar`); `EmptyCar` stops the vehicle with a wait and pushes `PushActionLeaveCar` on each passenger. Its `CheckTarget` reads, before it looks at the vehicle's type, whether the person carries, leads or pulls someone, its equipment and hose, its car and the free seats; its `PushActions` asks `IsParamedicTeam` for every vehicle but the ITW, FMB and BH. LA's `EnterCar` asks `IsParamedicTeam` in its `CheckTarget` for police, fire and ambulance vehicles, and its `PushActions` leaves the target point unassigned for every vehicle but the RTW, BH and FMB, so the engine receives `TargetPoint` 0 there. Scripts also seat persons at once: `AddPassenger` (223 calls in 35 files), `SetMaxPassengers` (202 in 42), `SetMaxTransports` (130 in 37), `RemovePassenger` (42 in 23), `AddTransport` (10) and `RemoveTransport` (5), in LA's, BH's and MT's dispatch commands and in LA missions 3 and 8.
- The three scenarios. A rescue: `GetShears` and `UseShears` (`HasEnclosedPerson`, `PushActionGetEquipment`, `PushActionUseEquipment`), or `EnterHouse` and carrying out (`PickUp`, `Lift`: `PushActionEnterHouse`, `LeaveHouse`, `PickUp`, `Lift`, `IsInjured`, `IsDrowning`, `IsCarried`). A medical handoff: `Heal` (`PushActionHeal`, `IsInjured`, `IsHealing`, `IsParamedicTeam`; LA's `LAHeal` and `LAStabilize` read and set life, health and `SetClassified`), `Lift` or `PickUp`, `PutInCar` (`PushActionPutInCar`, `GetCarried`, `IsClassified`, `GetTargetPoint`), and the vehicle leaving with `GoHome` (`PushActionReturnToBase`, `HasTransportOnStretcher`, `IsReady`) or LA's `VcmdToHospital`. A police arrest and transport: `Arrest` (`PushActionArrest`, `GetState`, `IsEquipped`; LA's `LAArrest` also fights, shoots and sets behaviour), `PutInCar` into a patrol car (`GetArrested`), and `GoHome` or LA's `VcmdToPoliceStation`. Selection, which `IsParamedicWithInjuredInSelection`, `GetSelectedGameObjects` (144 calls in 55 files) and `IsSelected` (101 in 23) read, and dispatch, which scripts do with `Game::CreateVehicle` (307 in 90) and `CreatePerson` (385 in 65) and missions through the vehicle browser callbacks, are part (b).

The script-visible object model:

- Classes. Scripts construct wrappers of `Person` 2,565 times (from a `GameObject` 1,485, from an `Actor` 341, from a `Person` 24, from a call's result or a value 538, empty 177), `Vehicle` 2,183 (from a `GameObject` 917, an `Actor` 695, a `Vehicle` 32), `GameObject` 752 and `Actor` 159, and cast `(Person*)` 33 times in 20 files and `(Vehicle*)` 31 times in 14, all from `GameObject*` or a call's result. Lists: `GameObjectList` 631, `VehicleList` 333, `ActorList` 139, `PathList` 127, `PersonList` 112, mostly from a name or a call.
- Methods by class: `GameObject` 207 methods and 35,224 calls, `Actor` 14 and 15,302, `Person` 118 and 6,412, `Vehicle` 95 and 4,494, `GameObjectList` 6 and 3,471, `PersonList` 2 and 1,679, `ActorList` 2 and 1,498, `VehicleList` 2 and 607, `OpenHouse` 49 and 347.
- Actions. 9,623 `PushAction*` calls to 89 functions; by calls and files: `ExecuteCommand` 2,665 in 334, `Wait` 1,895 in 271, `Move` 1,246 in 375, `TurnTo` 818 in 286, `SwitchAnim` 806 in 155, `DeleteOwner` 420 in 170, `UsePath` 198, `ShowHide` 170, `GetEquipment` 123 in 88, `LeaveCar` 89 in 45, `ReturnToBase` 88 in 14, `EnterHouse` 53, `EnterCar` 52 in 30, `UseEquipment` 51, `Arrest` 48 in 25, `PutInCar` 17 in 13, `Lift` 11 in 8. Scripts name 52 engine actions as strings for `IsCurrentAction` and mission callbacks, `EActionTreatPerson` most (245), `EActionMove`, `EActionWait`, `EActionEnterCar`, `EActionLeaveCar` and `EActionTurnTo` among them.

Ranked by how many of the 574 command files and 24 campaign mission files (Data's, `empty` left out) call each, the calls not yet registered come first as: `Actor::IsValid` (550 and 24), `GetID` (500 and 23), the `Vehicle` and `Person` constructors (393 and 20, 385 and 22), `Person::GetEnteredCarID` (304 and 14), `PushActionTurnTo` (275 and 8), the `GameObject` constructor (251 and 13), `AssignCommand` (248 and 10), `GetPosition` (231 and 23), `IsLinkedWithPerson` (242 and 4), `RemoveCommand` (235 and 7), `IsCarryingPerson` (231 and 2), `StrCompare` (230 and 2), `GetPrototypeFileName` (226 and 1), `GameObjectList::GetNumObjects` (204 and 23), `SetPosition` (171 and 12), `GetVehicleType` (167 and 14), `GetEquipment` (161 and 6), `IsEquipped` (163), `IsPulling` (160), `GetTargetPoint` (159), `Mission::PlayHint` (137 and 23), `IsDestroyed` (151 and 8). No file needs only these: with the calls part (a) registers below, 5 of the 574 command files call nothing unregistered, against 1 before, because most files reach a hundred engine functions; what each command's callbacks reach when run is measured in the next block.

What this decides for part (a):

- Register the wrappers of `Person`, `Vehicle` and `GameObject` from any actor, the accessors the enter and leave commands and `MoveTo` read (`IsValid`, `GetID`, `GetPosition`, `GetObjectType`, `GetPrototypeFileName`, `GetVehicleType`, `GetRole`, `HasObjectPath`, `IsCurrentAction`, `AssignCommand`, `RemoveCommand`, `StrCompare`), seats and occupants (`GetEnteredCarID`, `GetNumPassengers`, `GetFreePassengers`, `GetNumTransported`, `GetFreeTransports`, `GetPassengers`, `GetTransports`, `PersonList`, `AddPassenger`, `RemovePassenger`, `AddTransport`, `RemoveTransport`, `SetMaxPassengers`, `SetMaxTransports`), the actions (`PushActionMove` to a door, `PushActionTurnTo`, `PushActionEnterCar`, `PushActionLeaveCar`), `Commands::IsEnterCarPossible`, and the `VT_`, `ROLE_`, `TYPE_` and `TARGET_` constants.
- Queries about systems this world does not have yet, which both installed `EnterCar` scripts read for every entry, answer from this world's state, each marked as the thing a later part changes: nobody carries, leads or pulls anyone, holds equipment, is contaminated; no vehicle is destroyed or has its lights on; no key is held. `IsParamedicTeam`, `GetPersonType` and `IsCivilCar` have no source in the files and stay unregistered, so Data's `EnterCar` stops at `IsParamedicTeam` for every vehicle but the ITW, FMB and BH, and LA's for police, fire and ambulance vehicles. Part (c) registers all three by a marked choice.
- Of the maps, only Data's tutorial places a crew beside a vehicle that an installed `EnterCar` takes without `IsParamedicTeam`: its engineer and the engineer vehicle, an FGRI with one seat in the spec, with LA mounted, whose `EnterCar` asks no person type for it. LA mission 7's map places two officers with `EnterCar` beside a Dodge Charger with `EmptyCar`, which needs `IsParamedicTeam`.

**Item 3, part (a), Windows: the object model, getting in and out, and occupancy.** `src/game/session.cpp` registers 49 host functions as thin as the earlier ones, each failing loudly on anything it does not take; `src/game/world.*` holds seats and occupants as two components and three more actions. No class mirrors the scripts' classes. `ctest --preset native` passes; with both game variables set, 172 of 173 cases pass and the symbolic-link case skips.

The object model:

- `Person p(Caller)`, `Vehicle v(Target)` and `GameObject g(Target)` from any actor give a wrapper of the same object when it is of that class (any person or vehicle or other placed object for `GameObject`), and a null wrapper otherwise: a `Person` of a vehicle, a `GameObject` of the floor or of a virtual object. A wrapper from its own class or a base copies the handle in the runtime, as before, and a C cast to a class the object is not of fails the callback (`a Person is not a Vehicle`).
- Accessors: `IsValid` (false only for a null wrapper; a handle to a deleted object fails before the host sees it, as T06 chose), `GetID` (the map ID), `GetPosition`, `GetObjectType` (`TYPE_*`), `GetPrototypeFileName`, `GetRole` (the prototype's `Role`, `ROLE_*` as the inventory read them), `GetVehicleType` (the prototype's `TaskType`, which the `VT_*` constants equal), `HasAnimation` (a name the prototype's animations element lists), `HasObjectPath(NULL)` (follows a path), `IsCurrentAction` (the first action's engine name: `EActionMove`, `EActionWait`, `EActionEnterCar`, `EActionLeaveCar`, `EActionTurnTo`), `AssignCommand` and `RemoveCommand` (traced, undone with a failed callback), `StrCompare` (strcmp's sign). `GetID` and `GetPosition` of the floor fail.
- Questions about systems the world does not have, which both installed `EnterCar` scripts ask of every entry and `MoveTo` and `EmptyCar` of every vehicle, answer what the world holds: `IsCarryingPerson`, `IsLinkedWithPerson`, `IsPulling` and `IsContaminated` false, `GetEquipment` `EQUIP_NONE`, `IsDestroyed`, `IsLightOn` and `IsBlueLightEnabled` false, `GetEnergy` and `GetMaxEnergy` 1000 (the editor's default), `Input::PriorityKeyPressed`, `LShiftPressed` and `RShiftPressed` false. The map's per-object equipment, contamination, energy and light switches are not read. Corrected in item 4: the maps hold an energy of 5,000, which `GetEnergy` and `GetMaxEnergy` now answer. Part (c) replaces the first five when it adds carrying, arrest, towing, equipment and contamination; item 4 `IsDestroyed` and the energy; T09's input and lights the rest.
- Types and constants: `PersonList`; the enumerations `TargetPoint` and `VehicleType`, so that `PutInCar`, `MD03PutInCar` and `Install` construct and every command object of the five roots does; `VT_*` (34 names, `VT_GANGSTER_GETAWAY` and `VT_ALL_SQUAD_VEHICLES` left out), `ROLE_*`, `TYPE_*` and the 29 `TARGET_*` names.

Seats, doors and occupants:

- A vehicle's seats are `space` and `loadspace` from `Specs/vehicles.xml` when it lists the vehicle's prototype, names compared without case, and otherwise its prototype's `NumPassengers` and `NumTransports`; its doors are its prototype's. A person takes a passenger seat (`EnterCar`, `AddPassenger`) or a transport seat (`AddTransport`).
- Where a person stands to use a door: beside a door of the kind the target point names, 40 units out from the side it is on, or from the end for one on the centre line, turned with the vehicle's facing. `TARGET_PASSENGERDOOR` is a door of action 2, `TARGET_REARDOOR` 3, `TARGET_EQUIPMENTDOOR` 1, `TARGET_ANY` any; going to a door, the one nearest the person, and getting out, the first in the prototype's order; without a door of the kind, any door; without any, 85 units left of the vehicle's origin. Other target points fail the call.
- `PushActionMove(mode, vehicle, point)` finds that point when the move starts, from where the vehicle then stands, and walks there by the usual route. `PushActionTurnTo` turns a person or vehicle to face the object when it starts, at once, and gives it a facing the capture writes. `PushActionEnterCar` seats the person when it starts, unless it is inside a vehicle already, the vehicle has no free seat of its kind, is moving (a started move, or following a path) or has been deleted, or the person stands farther than 100 units from every door point: each is traced as `enter #701 'driver' refused: …` and the next action starts. Seated, it is traced as `enter #16272 'engineer' into #2440 'engineer_vehicle' (action 3): passenger 1 of 1`.
- Inside, a person stands where its vehicle stands from the tick the vehicle moves, is in no trigger (it leaves at the next check, and may enter again once out), is met by no mover (its body stays where it got in and sweeps leave it out), follows no path, and a move of its fails at once (`fail … move: it is inside #704 'van'`). `GetEnteredCarID` gives the vehicle's ID, else -1.
- `PushActionLeaveCar(mode, by)` puts an occupant out when it starts, at its seat's door point (a passenger's passenger door, a transport's rear door), its body moved there; the second argument is printed. `EmptyCar` pushes one per passenger with `ACTION_NEWLIST` in the order they got in, and leave actions starting at one tick run in spawn order like every action, so occupants get out in spawn order, all at the same point; overlapping persons are not in each other's way.
- `AddPassenger`, `AddTransport`, `RemovePassenger` and `RemoveTransport` seat and unseat at once, without a door or distance, as dispatch scripts use them; a full vehicle, a person seated already, or one that is not that vehicle's occupant fails the call. `SetMaxPassengers` and `SetMaxTransports` set the seats, traced, and fail below the number seated. `GetPassengers` and `GetTransports` give a `PersonList` of the persons seated then, in the order they got in; equal lists share a handle, and a world holding more than 4,096 different lists fails the call.
- Deleting an occupant frees its seat (`unseat #701 'driver' from #704 'van': deleted`). Deleting a vehicle, by a script, a delete owner action or the open end of its path, deletes its occupants with it, passengers then transports, each traced. A failed callback undoes seats, seating and unseating like everything else: `SetMaxPassengers(3)`, `AddPassenger` and then an unregistered call leave the capture byte for byte as before the callback.
- The capture writes `inside <vehicle> passenger|transport` on an occupant's line, `seats <p> <t>` on a vehicle whose seats a script set, an `occupants passengers … transports …` line under a vehicle holding anyone, the new actions with their objects, and each person list's members. `--issue <s> <command> <object> <target>` clicks on an object.

Each case of the brief, in an authored test on a map without navigation unless given: a van with two seats is entered by two persons from 565.7 and 572.7 units at 100 units a second, at 6.700 and 6.750, both at its passenger door; it drives 1,500 units with them and they get out at 17.000 beside the door at its new place; a third is refused by `Board`'s `CheckTarget` reading `GetFreePassengers` 0; a car with one seat and no doors takes one and refuses the next at 10.400 (`has no free passenger seat (1 of 1 taken)`); a person reaching the van's door at 5.700 after it set off at 5.000 is refused (`is moving`); one ordered elsewhere half-way never gets in (its turn and enter are removed, never started); one 500 units away is refused at once; a script deleting an occupant, deleting the van, and the van's delete owner action; `AddPassenger` on the full van fails; a callback seating a person and then failing is undone (`rollback 2 changes`). On a map with navigation and a trigger round the van, a walker enters the trigger at 3.150, gets in at 5.800 and leaves the trigger in the same tick's check, the guard walks to where it got in without a halt, and the walker gets out 1,500 units on at 24.000 and enters the trigger again at 24.050; that scenario gives the same trace and captures serially and on 1, 2 and the machine's 16 workers, unframed and at irregular frames. The object model's test wraps a vehicle as a `Person` (null), as a `Vehicle` (ID 704, type 17) and the caller as a `GameObject` cast back to a `Person` (role 2), fails a cast to `Vehicle*`, and fails a handle kept past the van's deletion. The five tests take 0.7 s of the 13.9 s `openem4_tests` takes without the game. With both game variables set, a sixth asserts the tutorial crew's lines below.

Coverage. Counted over the syntax trees, 5 of the 574 command files call no engine function outside the registered set, against 1. Run instead, with a scratch harness that loads every command of a root on Data's tutorial map, which places squad persons and vehicles of most kinds, and issues each command once from the first object holding it on the nearest target of a kind it takes:

| Roots | Commands | Held by a placed object | Every callback run returned, before / after | Of them refused by valid targets | Failed, before / after | First call each stopped at, after |
|---|---:|---:|---:|---:|---:|---|
| Data | 104 / 107 | 56 / 57 | 4 / 22 | 3 / 3 | 52 / 35 | `IsFlagSet` 8, `IsEquipped` 3, `IsOnGround` 2, `OpenHouse` 2, `Shoot::CheckPossible` without a return 1, 19 others once each |
| LA, Data | 300 / 303 | 56 / 57 | 4 / 22 | 3 / 3 | 52 / 35 | `IsFlagSet` 7, `IsEquipped` 3, `IsOnGround` 2, `OpenHouse` 2 |
| BH, Data | 679 / 683 | 56 / 57 | 3 / 22 | 3 / 3 | 53 / 35 | `IsFlagSet` 7, `IsEquipped` 5, `IsInDLKBasket` 2, `IsOnGround` 2 |
| MT, Data | 400 / 403 | 56 / 57 | 4 / 18 | 4 / 4 | 52 / 39 | `IsFlagSet` 8, `IsChildEnabled` 3, `IsEquipped` 4, `IsOnGround` 2 |
| SC, Data | 329 / 333 | 56 / 57 | 3 / 21 | 3 / 3 | 53 / 36 | `IsFlagSet` 7, `IsEquipped` 3, `IsInDLKBasket` 2, `IsOnGround` 2, `OpenHouse` 2 |

Before, 43 to 45 commands in each stopped at `IsValid` and 7 or 8 at the `Person` constructor. A command that ran to the end mostly returned false in a check for the target the harness chose, such as `EnterCar` from the first firefighter on the crane; `MoveTo` is the one whose `PushActions` ran in every root. The one Data command stopping at the floor's `GetID` is `FlyToLanding`.

Installed content, Windows:

- `MoveTo` on a vehicle. Data's and LA's `MoveTo` now move m01's lorry: to (-1100, 1000), 8,090.86 units by street in 18 points; to (2600, -2700), the T08 `m01 by street` order given by the command instead of `--move`, the same 9,599.60-unit route and arrival at 40.000. On LA freeplay, LA's `MoveTo` sends #67492 to (-12000, 9000) as T08's `--move` order did: 31,807.70 units by street in 22 points, the same two waits behind a car on a path, 4.85 s in all, and arrival at 85.400. LA's `MoveTo` reads `IsLightOn`, `GetPrototypeFileName`, `StrCompare`, `HasCommand`, `IsBlueLightEnabled` and `HasObjectPath`; a vehicle holding `VcmdAutoSirenOff` also issues `VcmdSiren`, which stops at `EnableBlueLights`, unregistered, and is undone, as for LA mission 7's Dodge Charger.
- `MoveTo` on a person: worker01 on m01 as before; on LA freeplay LA's `MoveTo` sends #353360 to (-8489, 2653) as the `--move` order did: 11,174.60 units over the ground in 16 points, the same 5 s wait behind a standing person, and arrival at 117.750.
- A crew, with LA mounted on Data's tutorial map: LA's `EnterCar` sends the engineer #16272 to the FGRI #2440's passenger door, 360.82 units, where the FGRI itself holds him from 2.500 to 7.500 because the walkable mesh leaves vehicles out and the straight way runs through it; he turns at 9.600 and gets in, passenger 1 of 1. LA's `MoveTo` at 12 s drives the FGRI 6,564.36 units by street in 14 points; a firefighter standing in the lane holds it 5 s; it arrives at 33.400 with the engineer inside. LA's `EmptyCar` at 45 s stops it with a 50 ms wait and lets him out at (-710.71, -1054.65). With Data alone, Data's `EnterCar` passes `CheckTarget` and stops in `PushActions` at `IsParamedicTeam`, undone.
- Mission 01. `Start` stops at its first statement, `Game::CreateAreaLightsAroundTrigger`, as before. `OnTrigger` runs to the end for worker01 entering `move_plank`, a civilian by its prototype's `Role`, and for every `target_church` entry, whose branches test a state `Start` never set; a squad member entering `move_plank` would call `Mission::PlayHint` next and a vehicle `IsCivilCar`, both unregistered.

Digests at revision `a4dc8f7`, each scenario unframed and at 30, 60, 144 and irregular frames at speeds 1 and 2, serially and on 1, 2 and 16 workers, and with the default worker count: 37 byte-identical outputs a scenario, the route and collision cost lines left out. The previous revision, built apart, gave every digest of item 2's table again.

| Scenario | Orders | Digest before | Digest | Capture bytes |
|---|---|---|---|---:|
| Base `MoveTo` | as in T07 | `89af8d99ac2c22ca` | `6555a8fe607ed28a` | 143,519 |
| Interrupted | as in T07 | `c8c2819511bc7a2b` | `91ab4c5eb7e8bfcd` | 143,519 |
| LA Mod first | as in T07 | `ed5e9f6b7cbde8a3` | `c94c700d54391ab1` | 255,161 |
| Data on a vehicle | as in T07 | `af894c84e66e4763` | `eaa688ebfe938215` | 144,228 |
| LA on a vehicle | as in T07 | `bc802ce9717cc134` | `eed4c52e03c51041` | 255,870 |
| Mission 01 | as in T07 | `5948bcfe3207e0a8` | `91eb1b0ef46df8d2` | 145,019 |
| Mission 01 triggers | as in T07 | `7f54798527ef4878` | `443101eb2725b94c` | 145,034 |
| m01 by street | as in item 1 | `017faf21f66bbdf5` | `3d26ab4a9140b481` | 143,518 |
| LA freeplay by street | as in item 1 | `f085ae92957a19ae` | `ce901489daeb70c0` | 876,423 |
| LA freeplay paths | as in item 1 | `2c918bde1ebec4a1` | `502b96f4188f3923` | 883,444 |
| m01 person round buildings | as in item 1 | `ddf50ef2338c4139` | `0170a08eac72c6f5` | 143,517 |
| LA freeplay person round buildings | as in item 1 | `6c023661ddba121f` | `34666fc013c1d1a5` | 873,935 |
| Mission 01 triggers by shape | as in item 2 | `7f54798527ef4878` | `443101eb2725b94c` | 145,034 |
| m01 lorry by `MoveTo` | `--issue 1 MoveTo #15434 2600 -2700 --for 60`, Data | | `2411cc90e02991b5` | 143,518 |
| LA freeplay car by `MoveTo` | `mod:Maps/freeplay.e4m`, LA and Data, `--issue 1 MoveTo #67492 -12000 9000 --for 120` | | `6aa17de3ccc0aee3` | 874,570 |
| LA freeplay person by `MoveTo` | the same map, `--issue 1 MoveTo #353360 -8489 2653 --for 130` | | `36c4b4b1aa39f0bd` | 873,935 |
| Tutorial crew | `mod:Maps/tutorial.e4m`, LA and Data, `--issue 1 EnterCar engineer engineer_vehicle --issue 12 MoveTo engineer_vehicle -640 -980 --issue 45 EmptyCar engineer_vehicle engineer_vehicle --for 55` | | `0b2f4e169cdaba4f` | 446,115 |
| Tutorial `EnterCar`, Data | `mod:Maps/tutorial.e4m`, Data, `--issue 1 EnterCar engineer engineer_vehicle --for 15` | | `abffb9daa9662a2f` | 335,622 |

The m01 lorry and the LA person sent by `MoveTo` end in the state the `--move` orders of item 1 left them in: their captures differ from those only by the `MoveResult` the `MoveTo` object keeps.

Why each changed, from the previous revision's trace and capture compared line by line with this one's:

- Every capture writes the command objects that now construct, as parts and as their files' instances, so later command parts are numbered higher: with Data alone `Install`, `MD03PutInCar` and `PutInCar`, 442 more bytes; with LA mounted LA's `Install` and `PutInCar`, each read twice, and Data's `MD03PutInCar`, 756 more. With command parts and their instances left out, the captures of every scenario but the two that move the lorry are byte for byte the previous ones. Every trace constructs those objects where it printed three or five load errors, and counts more set-up calls; with load lines and counts left out, the traces of the same scenarios are the previous ones, except the mission 01 trigger scenarios below.
- Data and LA on a vehicle: the lorry now drives (above), going through three persons walking their paths, each ring of two resolved in a tick, and from 9.450 waits behind a person, #11951, until the capture at 10 s; its route, position, facing and waiting are new in the capture, and 21 and 26 lines in the traces.
- Mission 01 triggers, by origin and by shape: `OnTrigger` for `move_plank` returns where it failed at the `Person` constructor and was undone, one line for four; the captures change only by the command parts.
- The `T07 digests` line is unchanged.

Chosen without evidence, each marked in the code, probe 30 added to [inventory section 8](OpenEM4-Script-Inventory.md) and probe 7 extended:

- Seats from the spec for the vehicles it lists and from the prototype otherwise; a person takes one seat (every crew entry's `space` is 1).
- Door action 2 as the passenger door, 3 the rear door, 1 the equipment door; `TARGET_ANY` as 0, LA's unassigned value, meaning any door; the nearest door going in and the first out; 40 units out from the door; 85 units left of the origin for a vehicle without doors; the door point's z the vehicle's.
- Getting in at once, within 100 units of a door, never into a moving vehicle; turning at once; getting out at once, everyone at the same point, in spawn order.
- Occupants in no trigger, met by no mover, following no path and failing moves; a vehicle's deletion taking its occupants; an occupant's deletion freeing its seat.
- A wrapper of another class as null; the floor's `GetID` and `GetPosition` failing.
- `PersonList` as a copy; a full vehicle failing `AddPassenger`; seats below the seated failing.
- `IsEnterCarPossible` as a person outside any vehicle while some vehicle has a free passenger seat; `IsCurrentAction` naming the first action, started or not, without case; `StrCompare` with case; `HasAnimation` reading only the prototype's list.
- The answers for systems the world lacks, listed above; `ROLE_DROWNING` 4 by elimination.

What parts (b) and (c) need that is not here:

- (b) Selection: `Game::GetSelectedGameObjects` (144 calls in 55 files), `GetNumSelectedGameObjects` (95), `GameObject::IsSelected` (101), `Select` (36), `SetSelectable` (136), `Deselect`, `Game::IsParamedicWithInjuredInSelection` (Data's `EnterCar`, for a doctor entering an RTW or RHC). Lists: the `GameObjectList` constructor by name with `GetNumObjects` and `GetObject` (1,719 and 1,701 calls), `Game::GetGameObjects` (576), `VehicleList` (333 constructions). Dispatch: `Game::CreateVehicle` (307 in 90 files), `Game::CreatePerson` (385 in 65), `GameObject::SetPosition` (621), `SetRotation`, `UpdatePlacement`, `Game::FindFreePosition` (256), the map's entry and exit points (fields T08 item 1 left unread), the crew, prices, `defaultCount` and `requires` of `Specs/vehicles.xml`, `transaid.xml`, `freeplaybase.xml`, and the mission callbacks `OnVehicleBrowserOpened`, `OnVehicleBrowserClicked`, `OnSquadVehicleArrived` (21 missions) and `OnSquadArrived` (14) with `ScriptInterface::ShowVehicleBrowser`. Money: `Mission::GetMoneyLeft` (162) and `SetMoney` (125), `StartBudget` per mission and freeplay, the map's stored budget for mission 1, and `SellFactor` 0.5 for what sending a unit back returns. Cancellation and return: `GoHome` with `PushActionReturnToBase` (88), `Vehicle::IsReady`, `HasTransportOnStretcher`, `PushActionPutInBase` and `PushActionTurnBase`.
- (c) Roles: `Person::IsParamedicTeam`, `GetPersonType` with the `PT_*` constants, `IsRescueDog`, `IsWoundedSquad`, `Vehicle::IsCivilCar`, `SetRole`, `SetBehaviour`, with an observation that gives the person type, which no prototype field does (probe 30 logs it for each squad prototype). Equipment: `IsEquipped` (423), `SetEquipment` (155), `PushActionGetEquipment` (123 in 88 files), `PushActionUseEquipment` (51), `PushActionRemoveEquipment`, `PlaceObjectInRightHand` and `RemoveObjectInRightHand`, the equipment doors, the per-object equipment in maps, and replacing `GetEquipment` here. Rescue: `GameObject::IsFlagSet` (`OF_*`, the first stop of 7 or 8 commands above), `Vehicle::HasEnclosedPerson`, `GetShears` and `UseShears`, `OpenHouse` with `PushActionEnterHouse` and `LeaveHouse`, `PushActionPickUp`, `PushActionLift`, `PushActionDrop`, `PushActionUnloadPerson`, `GetCarried`, `IsCarried`, `GetCarriedObjects`, `IsCarryingAnything`, and replacing `IsCarryingPerson`. Medical: `PushActionHeal`, `IsInjured` (264 in 79 files), `IsDead`, `IsDrowning`, `IsHealing`, `IsClassified` and `SetClassified`, `GetLife`, `GetMaxLife`, `GetHealth`, `SetHealth`, `Heal`, `SetInjuredLifeDrain`, `IsComatose`, per-object life and injury in maps, `PushActionPutInCar` into a transport seat by the rear door, and an ambulance leaving with it (`GoHome`, or LA's `VcmdToHospital`, which also needs `CollectObstaclesOnVirtualObject`, `IsCollidingWithVirtualObject`, `FindFreePosition` and lights). Police: `PushActionArrest` (48 in 25 files), `GetState`, `IsArrested`, `GetArrested`, `GetArrestedID`, linking (`IsLinkedWithPerson` made true), `PutInCar` into a patrol car's transport seats, and `GoHome` or LA's `VcmdToPoliceStation`. `Vehicle::IsOnGround` for helicopters, and `Mission::PlayHint` for mission 01's squad branch.

Not done:

- The comparison with the original: probe 30, and probe 7's wrappers.
- Fixed in part (b): a person walking to a vehicle's door was held by that vehicle when its straight way ran through it, since the walkable mesh leaves vehicles out, and went through after 5 s.
- `IsParamedicTeam` and person types, so Data's `EnterCar` takes no crew into most vehicles and LA's none into police, fire or ambulance vehicles. Done in part (c) by a marked choice.
- macOS: the hosted run has to build these commits and pass; no trace has been compared between platforms.

The T08 checkbox stays open.

**Item 3, part (b), Windows: selection, calling units from the base, returning them, and cancelling.** The sources were the unit files under each root's `Units` directory, Data's `Specs` (`campaign.xml`, `campaign_params.xml`, `freeplaybase.xml`, the freeplay parameter files, `transaid.xml`, `vehicles.xml`), the 54 readable maps, the installed scripts, the EngineProbe file trace, the German player manual (mogelpower, [reference inventory](OpenEM4-Reference-Inventory.md)) and the installed LA Mod manual, and throwaway tools outside the repository. `ctest --preset native` passes; with both game variables set, 181 of 182 cases pass and the symbolic-link case skips.

What the content defines for calling units:

- Unit files. Each root holds `Units/<Vehicles|Personnel|Equipment>/<group>/<folder>/unit.xml`: Data 29 vehicles, 13 personnel and 8 equipment; LA Mod 96 and 44, 42 of them at Data's paths; BH 149 and 70 (3 at Data's paths); MT 74 and 44 (41); South Central 104 and 56 (none). The EngineProbe trace shows the original reading all 50 of Data's and all 160 of South Central's, 724 reads in all, with 780 failed opens of mod candidates, as for commands; it opened `Specs/vehicles.xml` 8 times as well. A file is `<unit id>` with a `campaign` and a `freeplay` section, each one or more `missions` blocks listing mission indexes. A vehicle's block gives its prototype, `price`, `speed`, `space` and `loadspace`, its personnel by unit ID with a `defaultcount`, its equipment, and on a few `count` (4 Data blocks), `hidden` (the FMB and RL, which the TFMB and TRL bring) and `sendmode` 2 (the LF aircraft); a person's gives a prototype per upgrade level 0 to 3 with a female alternative, `price` and `space`.
- They, not `vehicles.xml`, are what the vehicle browser offers: LA Mod ships no `vehicles.xml`, replaces Data's 29 vehicle units at their paths, 28 with empty mission lists and the FMB with its own boat, and adds its own, and its manual's prices are its unit files' (BLS ambulance 600, ALS ambulance 800, Engine 1 2,000, FF/EMT 25). Data's two files disagree: a doctor costs 25 in its unit file and 75 in `vehicles.xml`, the ITW 6,000 and 3,000. The unit files' default crews are LA's manual's staffing: Engine 1 two FF/EMTs and two FF/PMs, the ALS ambulance an FF/PM and an FF/PM stretcher team.
- Mission indexes. `campaign.xml` numbers the campaign 1 to 20, the tutorial 21 and the Deluxe missions 23 to 25, LA's own 26 to 35, each with its map and `budget` (mission 01: 7,500; 17, 18 and 23 to 25 have 0 and a `transevacBudget`). 22 is in every Data freeplay block but the FGRB's and in no campaign entry: freeplay. A unit's campaign list runs in the campaign's order from the mission that introduces it. `campaign_params.xml`'s missions are the campaign's city phases, with quests to buy vehicle types.
- Limits. Freeplay: `freeplaybase.xml` gives the vehicles of each prototype the base holds (Data 25 prototypes, 3 or fewer; LA 60), and the manual limits the base's parking places; LA's unit files' own `count` differs from its base (its ALS ambulance 3 and 4). Campaign: the manual gives an unlimited number of a vehicle type once bought, and `transaid.xml` limits vehicles and persons by count in missions 17, 18 and 23 to 25 (-1 excludes).
- Money. The freeplay parameter files give `StartBudget` (Data's endless 75,000, LA's 99,999,999), `BuyFactor` 10, `SellFactor` 0.5, `MaxParkingSpace` 35 and `SquadPriceGrowth` 30. The player manual: each vehicle sent and each squad member it carries costs its price when it is sent, the alarm display shows what would be left, and the budget cannot be overdrawn; in freeplay, vehicles are bought into the base and sold from it, the sale credited; nothing is said of a refund for a unit that returns or of recalling a unit on its way. `SellFactor` is the sale's, not a return's.
- Entry and exit points. Their last u32 is a vehicle type: in Data's 28 maps 90 ground entries, 22 on each of the campaign, freeplay, Deluxe freeplay and multiplayer maps and 2 on the tutorial, hold one of 23 values, the TaskTypes of the ground vehicles the unit files offer (1 to 8, 11, 13 to 15, 17 to 24, 101, 200, 300; 22, the RHC, on two freeplay maps), and every other point holds 500, but the tutorial's exit, 0xBAADF00D. LA's and South Central's freeplay maps also type 20 ground exits (6, 7, 13, 17: the LAPD garage the LA manual names as its spawn and exit). Sea and air points are all 500. So a vehicle uses the point of its type, any other the point numbered 500.
- The manual's sending: SEND to an assembly point at the map's edge, SEND TO to a clicked point; in the campaign the travel map shows units on their way from the base; in freeplay the base is in the city and the long drive is left out. A unit sent back to base drives back unless its way is blocked. Selection: clicking a squad vehicle or member selects it, a dragged frame selects all inside it, six groups.

Host calls and callbacks, calls per root as in the inventory's Appendix C (Data, LA, BH, MT, SC):

- Selection: `Game::GetSelectedGameObjects` 29, 20, 56, 16, 23; `GetNumSelectedGameObjects` 54, 0, 1, 40, 0; `GameObject::IsSelected` 70, 3, 9, 11, 8; `Select` 4, 4, 8, 11, 9; `Deselect` 4, 2, 6, 10, 6; `SetSelectable` 43, 16, 69, 17, 18; `Game::SetObjectsSelectable` 32 in Data; `EnableMultiSelection` 2; `IsParamedicWithInjuredInSelection` 1; the callback `OnUnitSelected` in 2 missions.
- Creating and placing: `Game::CreateVehicle` 0, 43, 132, 104, 47 and `CreatePerson` 0, 81, 131, 99, 81, in commands but for MT's two mission scripts (37 calls); `GameObject::SetPosition` 44, 96, 200, 203, 98, 96% with a `Vector`; `SetRotation` 315 in all; `UpdatePlacement` 349; `Game::FindFreePosition` 256. LA's dispatch commands read the selection, buy (`GetMoneyLeft`, then `SetMoney` 1,000 less), create a car and two officers, seat them with `AddPassenger`, find a free place by a spawn virtual object, place, hide and turn the car, and push a wait and a move.
- Money: `Mission::GetMoneyLeft` 0, 26, 47, 63, 26 and `SetMoney` 0, 22, 46, 35, 22.
- Returning: `PushActionReturnToBase` 4, 16, 36, 5, 27, Data's in `GoHome`; `PushActionPutInBase` 9; `IsReady` 15; `HasTransportOnStretcher` 13. `PushActionTurnBase` turns a water cannon's base, in `Cool` and `Extinguish`.
- Callbacks: `OnSquadVehicleArrived(Vehicle*)` in 21 missions and `OnSquadArrived(Person*)` in 14, which give arriving units mission commands; `OnMissionLeft(GameObject*)` in 19, among them the tutorial's, which waits for its RTW to leave; `OnVehicleBrowserOpened` and `OnVehicleBrowserClicked` in mission 01, with the browser calls of `ScriptInterface`.

What the session does now (`src/content/units.*`, `src/game/*`, `--run`):

- Readers: `read_unit`, `read_campaign`, `read_freeplay_base`, `read_start_budget`; the XML reader skips comments; `read_e4m` keeps the entry and exit type. At load the session reads every vehicle and personnel unit file of its roots, each root's names in turn, mod first, and decides what the map is: the campaign mission whose map it is, with that budget, or freeplay, index 22, with the endless file's `StartBudget` and the base's vehicles. The trace gains `units: 29 vehicles, 13 personnel` and `campaign mission 1: money 7500` or `freeplay: money 75000`.
- Selection: a `Selectable` component on squad members (Role 2) and squad vehicles (a VT_ TaskType but `VT_NOSQUAD`, `VT_TAXI`, `VT_BUS`, `VT_DRIVERCAR`) at load and on called units; the world's selection in the order selected; select, deselect and `SetSelectable` traced. Only a selectable person or vehicle outside any vehicle is selected; one deleted, seated or made unselectable leaves. `--select <s> <a>,<b>` or `none` replaces the selection at a boundary; `--issue`, `--move`, `--home` and `--cancel` to `selection` go to each object selected when the order runs, in order. Registered: `GetSelectedGameObjects` with `GameObjectList::GetNumObjects` and `GetObject`, `GetNumSelectedGameObjects`, `IsSelected`, `Select`, `Deselect`, `SetSelectable`.
- Calling: `--call <s> <unit> <x> <y>` calls a vehicle unit by its ID at a boundary, in the commands' turn. Refused, charging nothing and traced: no vehicle unit of that ID; not offered in this mission; hidden; a crew member not offered or a crew larger than the seats; no entry point for the vehicle's kind (sea for boats and ships, air for aircraft, ground otherwise) and type; in freeplay, every vehicle of that prototype the base holds already out; less money than its price. Otherwise the vehicle's price and its default crew's are charged at once (`money 7500 -> 5975: call 1 'RW', vehicle 1500, crew 25`). The unit reaches its entry 5 s later on a campaign mission and at once in freeplay: the vehicle at the entry of its type, else one numbered 500, facing the entry's way, with its unit's seats and its crew seated, named after their units, under the next IDs after the map's. It drives the entry's length in a straight line, then to its target by the usual route. The mission's `OnSquadVehicleArrived` and then `OnSquadArrived` for each crew member run as it appears.
- Scripts: `Game::CreateVehicle` and `CreatePerson` make a vehicle with its prototype's seats and doors, or a person, at the origin, as `CreateObject` does; `GameObject::SetPosition(Vector)` moves an object and its occupants; `Mission::GetMoneyLeft` and `SetMoney`. A failed callback restores the money, the selection and selectability, and moves bodies back with their objects.
- Returning: a return to base is a move whose target is found when it starts, the nearest exit of the vehicle's kind and type, else numbered 500; without one the move fails, traced, and the vehicle stays. Arrived, the vehicle leaves the map after the movement pass: `leave map #96308 'RW' at (...), occupants 0`, the mission's `OnMissionLeft` for it and then each occupant, and the vehicle is deleted with its occupants. Crew outside stay outside. Nothing is refunded. `--home <s> <object>` sends a vehicle home; registered: `PushActionReturnToBase` on vehicles, and `Vehicle::IsInstalled` and `IsDecontaminating`, which Data's `GoHome` asks of every vehicle and which answer false: this world installs nothing and decontaminates no one. They join part (a)'s answers for systems the world lacks.
- Cancelling: `--cancel <s> <call number>` before the call is made drops it, charging nothing; while its unit travels it refunds the charge and the unit never comes; once the unit is on the map it is refused, traced, and the unit must be sent home. `--cancel <s> <object>` removes the object's queue, a started action aborted where it stands. A move or an enter order replaced half-way by a new order (`NEWLIST`) was already defined: the move aborted where the unit stands, a pending turn and enter never started (part (a)). A return interrupted by a new order is aborted the same way, and the vehicle stays on the map.
- A name that no object has when an order is given, as a called unit's before it arrives, is looked up when the order runs; the order is dropped, traced, if it still matches none.
- The capture writes the money, `selectable` entities, the selection, straight and home moves, pending calls, selections, cancels and returns, and each call's stage, charge, arrival time and vehicle.
- The order of a tick boundary, in `session.cpp`: vehicles that reached their exit leave after actions advance and before triggers; calls, arrivals, cancellations, selections and returns run in the commands' turn in the order issued.
- The door fix: the contact sweep of a move to a vehicle's door leaves that vehicle out. On the tutorial with LA Mod the engineer gets into the FGRI at 4.650 instead of 9.600, without the halt from 2.500 to 7.500.

Every cancelling stage in an authored test (`depot`, campaign mission 3 with a budget of 2,000; a pumper costing 900 with two hosemen at 40, a cab at 300); the same trace and captures serially and on 1, 2 and 16 workers:

| Time | Order | Money before, after | State after |
|---|---|---|---|
| 1.000 | call 1 pumper, call 2 cab | 2,000, 1,020, 720 | both travelling, due at 6.000 |
| 2.000 | cancel call 3, ordered for 4.000 | 720, 720 | not made, nothing charged; at 4.000 nothing happens |
| 3.000 | cancel call 2, travelling | 720, 1,020 | refunded 300; the cab never comes |
| 6.000 | the pumper arrives | 1,020 | at the entry of its type, crew seated, driving in |
| 8.000 | cancel call 1 | 1,020 | refused: its unit is on the map |
| 8.000 | cancel the pumper's orders | 1,020 | its drive aborted where it stands |
| 15.000 | send the selection (the pumper) home | 1,020 | driving to the exit |
| 16.000 | move the pumper | 1,020 | the return aborted at (900, 0), the vehicle on the map |
| 17.000 | send it home | 1,020 | it leaves with the hoseman still inside; the one that got out at 14 s stays; `OnMissionLeft` for the pumper and that hoseman |

Other tests: each refusal, the typed entry, the run-in, crew seated on arrival, the arrival callbacks, the freeplay base refusing a second pumper and taking one again after the first left, a return failing without an exit, the selection's rules with a failed callback restoring it, scripts buying a unit with `SetMoney`, `CreateVehicle`, `CreatePerson`, `AddPassenger`, `SetPosition` and `Select` once undone (7 changes), and the door fix. `openem4_tests` takes about 17 s without the game against 14 s.

Installed content, Windows, unframed with the default worker count:

| Map, roots | Orders | Money | What happened |
|---|---|---|---|
| Mission 01, Data, with `1.script` | `--call 1 RW -1000 1100 --call 1 RTW -1100 1000 --call 2 STW -900 900 --cancel 4 3 --issue 30 EmptyCar RW RW --issue 30 EmptyCar RTW RTW --issue 35 EnterCar FIREFIGHTER RW --issue 35 EnterCar DOCTOR RTW --issue 50 GoHome RW RW --issue 50 GoHome RTW RTW --issue 55 MoveTo RTW -1100 1000 --issue 70 GoHome RTW RTW --for 110` | 7,500; 5,975 after the RW (1,500, firefighter 25); 5,425 after the RTW (500, doctor and paramedic team 25 each); 5,250 after the STW; 5,425 when its call is cancelled at 4 s on its way; then unchanged | Both arrive at 6.000 at the map's one ground entry (-6251.89, -406.74), drive 2,500 units in until 12.250 and reach their targets at 27.700 and 27.850 by street. `OnSquadVehicleArrived` runs to the end for both. `EmptyCar` puts out the three; `EnterCar` stops in `PushActions` at `IsParamedicTeam`. `GoHome` runs to the end for both; the RTW's return is aborted at 55 s by `MoveTo`; the RW leaves at 67.000, the RTW, sent again at 70 s, at 86.700, both empty. |
| Data's freeplay, Data | `--call 1 RW -9500 -1500 --call 1 RTW -9300 -1800 --call 3 STW -9000 -1500 --cancel 2 3 --issue 20 EmptyCar RW RW --issue 20 EmptyCar RTW RTW --issue 22 EnterCar FIREFIGHTER RW --issue 22 EnterCar DOCTOR RTW --select 30 RW,RTW --home 30 selection --move 32 RTW -9300 -1800 --home 40 RTW --for 90` | 75,000; 73,475; 72,925; the STW's call cancelled before it is made; then unchanged | They arrive at once at the base's entries for their types, (-11080.28, -1257.97) and (-11814.45, -1209.96). The RW reaches its target at 18.500; `EmptyCar` stops the RTW still driving at 20 s. `EnterCar` stops at `IsParamedicTeam`. Sent home through the selection; the RTW's return is aborted at 32 s; the RW leaves at 45.800, the RTW at 52.100, at the one ground exit. |
| LA freeplay, LA Mod and Data | `--call 1 FIRE_ENGINE1 -6000 -12000 --call 1 AMBULANCE02 14000 -9000 --call 3 CV_LAPD 0 0 --cancel 2 3 --issue 25 EmptyCar FIRE_ENGINE1 FIRE_ENGINE1 --issue 25 EmptyCar AMBULANCE02 AMBULANCE02 --issue 27 EnterCar FF_PARAMEDIC_STRETCHER AMBULANCE02 --issue 27 EnterCar #454876 FIRE_ENGINE1 --issue 40 GoHome FIRE_ENGINE1 FIRE_ENGINE1 --select 41 FIRE_ENGINE1,AMBULANCE02 --home 41 selection --move 45 AMBULANCE02 14000 -9000 --home 50 AMBULANCE02 --for 120` | 99,999,999; 99,997,899 (2,000 and four firefighters at 25); 99,997,049 (800 and two at 25); unchanged after | Engine 1 arrives with two FF/EMTs and two FF/PMs, the ALS ambulance with an FF/PM and a stretcher team, at their types' entries. LA's `EmptyCar` puts all six out; LA's `EnterCar` takes the stretcher team back in and stops for an FF/EMT in `CheckTarget` at `IsParamedicTeam`. LA's `GoHome` stops in `CheckPossible` at `Vehicle::IsCollidingWithVirtualObject`, so both go home by `--home`; the ambulance's return is aborted at 45 s; Engine 1 leaves at 83.450 empty, the ambulance at 91.450 with the stretcher team. |

What stops each installed script this part touches, by its first unregistered call: Data's `GoHome`, `EmptyCar` and `MoveTo` and LA's `EmptyCar` run to the end; Data's `EnterCar` stops in `PushActions` at `IsParamedicTeam`; LA's stops in `CheckTarget` at `IsParamedicTeam` for an FF/EMT getting into Engine 1 and runs to the end for the ALS ambulance's stretcher team; LA's `GoHome` at `IsCollidingWithVirtualObject`; LA's `PcmdCallPatrolCar`, issued by a called officer, reads the selection and stops at `Person::IsEquipped`; mission 01's `OnSquadVehicleArrived` runs to the end, its `OnTrigger` stops at `Vehicle::IsCivilCar` for a called vehicle and `Mission::PlayHint` for its crew entering `move_plank`. Since part (c), Data's `EnterCar` runs to the end, LA's `PcmdCallPatrolCar` no longer stops at `IsEquipped`, and mission 01's `OnTrigger` stops at `Game::DeactivateTrigger`.

Digests at revision `8f879b0`, each scenario unframed and at 30, 60, 144 and irregular frames at speeds 1 and 2, serially and on 1, 2 and 16 workers, and with the default worker count: 37 byte-identical outputs a scenario, the route and collision cost lines left out. At `de5966c`, which changes only the load line of missions that define `OnMissionLeft`, the unframed runs with the default worker count gave the same 21 digests.

| Scenario | Orders | Digest before | Digest | Capture bytes |
|---|---|---|---|---:|
| Base `MoveTo` | as in T07 | `6555a8fe607ed28a` | `f418bc28aa29c650` | 143,540 |
| Interrupted | as in T07 | `91ab4c5eb7e8bfcd` | `26b556eab4f8d2b5` | 143,540 |
| LA Mod first | as in T07 | `c94c700d54391ab1` | `4947e306001fcf05` | 255,182 |
| Data on a vehicle | as in T07 | `eaa688ebfe938215` | `1316b525c6be7cd7` | 144,249 |
| LA on a vehicle | as in T07 | `eed4c52e03c51041` | `177b5c1424ea590f` | 255,891 |
| Mission 01 | as in T07 | `91eb1b0ef46df8d2` | `ebac26868de655ee` | 145,040 |
| Mission 01 triggers | as in T07 | `443101eb2725b94c` | `53f85b87cbafadaa` | 145,055 |
| m01 by street | as in item 1 | `3d26ab4a9140b481` | `7d4c2fb7b1aafb95` | 143,539 |
| LA freeplay by street | as in item 1 | `ce901489daeb70c0` | `f4520dc757cf85a6` | 876,536 |
| LA freeplay paths | as in item 1 | `502b96f4188f3923` | `c675a48e267c69e5` | 883,557 |
| m01 person round buildings | as in item 1 | `0170a08eac72c6f5` | `0a03b9becf13b167` | 143,538 |
| LA freeplay person round buildings | as in item 1 | `34666fc013c1d1a5` | `233bc9cf943311a1` | 874,048 |
| Mission 01 triggers by shape | as in item 2 | `443101eb2725b94c` | `53f85b87cbafadaa` | 145,055 |
| m01 lorry by `MoveTo` | as in part (a) | `2411cc90e02991b5` | `37c7cdfd4b058b99` | 143,539 |
| LA freeplay car by `MoveTo` | as in part (a) | `6aa17de3ccc0aee3` | `638eced12cee878b` | 874,683 |
| LA freeplay person by `MoveTo` | as in part (a) | `36c4b4b1aa39f0bd` | `ba1c0c8901491ed9` | 874,048 |
| Tutorial crew | as in part (a) | `0b2f4e169cdaba4f` | `950cd802d637d3a2` | 446,356 |
| Tutorial `EnterCar`, Data | as in part (a) | `abffb9daa9662a2f` | `8fa04b4327fb8552` | 335,896 |
| m01 dispatch | the mission 01 orders above, with `--mission mod:Scripts/Game/Mission/1.script` | | `2b23bac1d0124a70` | 146,344 |
| Data freeplay dispatch | `mod:Maps/freeplay.e4m`, Data, the orders above | | `4bfbc771dbfdcdde` | 833,937 |
| LA freeplay dispatch | `mod:Maps/freeplay.e4m`, LA Mod and Data, the orders above | | `85d0bd6f605f4417` | 877,794 |

Every capture is longer by its `money` line (11 bytes on mission 01's map, 15 on LA freeplay), its `selection` line (10) and 11 bytes for each selectable entity.

Why each changed, from a build of the previous revision, `d019d7c`, run serially and unframed through a throwaway harness that writes the trace and the capture, compared line by line: with the two new load lines taken out of the trace (the units, and the campaign mission or freeplay with its money) and `OnSquadVehicleArrived` and `OnSquadArrived` out of mission 01's list of callbacks not called, all 18 traces but the tutorial crew's are the previous ones; the tutorial crew's differs only by the door fix above. With the `money` and `selection` lines and the `selectable` marks taken out, all 18 captures are the previous ones. Selectable entities: none on mission 01, 8 on LA freeplay, 20 on the tutorial with LA Mod and 23 with Data. The `T07 digests` line is now `trace 6ae3c6dbdb52df28, capture at 6 s 35bbab98b710b6d0, at 12 s 47b1a62e2434ca37`: two load lines in its trace, the `money` and `selection` lines in its captures.

Chosen without evidence, each marked in the code, probe 31 added to [inventory section 8](OpenEM4-Script-Inventory.md):

- Who is selectable (squad members and squad vehicles); an object selected goes last, one deleted, seated or made unselectable leaves; a script selecting what cannot be selected is traced, not failed; an order to the selection goes to each in the order selected.
- Unit files read root by root, names sorted without case, a mod's at Data's path in place of Data's; of units with one ID, the first that offers the unit here.
- Freeplay as index 22 with the endless parameter file; the freeplay limit from `freeplaybase.xml` alone, a prototype it does not list unlimited; the units' own `count`, `transaid.xml` and transevac budgets not used.
- 5 s from a campaign call to the entry, nothing in freeplay; the baseline's mission 01 ambulance took 14.5 s from its pick to its stop at a road point.
- An entry the first of its type in the map's order, else the first numbered 500; an exit the nearest of its type, else of 500.
- The run-in at the vehicle's usual speed in a straight line through other movers; the crew at upgrade level 0 and the male prototype; vehicles and crew named after their units.
- `OnSquadVehicleArrived`, then `OnSquadArrived` per crew member, as the vehicle appears, with its run-in and move queued: mission 01 reads `GetNumActions() == 1` there, which would fit the call after the run-in.
- On leaving, `OnMissionLeft` for the vehicle, then its occupants; crew outside staying outside; nothing refunded.
- A call cancelled on its way refunded whole and never arriving; one on the map refused.
- `CreateVehicle` and `CreatePerson` at the origin (probe 15); `SetPosition` taking a vehicle's occupants along.
- `IsInstalled` and `IsDecontaminating` false.

Not done:

- The comparison with the original: probes 30 and 31.
- The vehicle browser and HUD (T09); `SEND` to the assembly point without a target, sending several of a type, choosing crew, buying and selling at the freeplay base, upgrade levels; `sendmode`; helicopters' landing; transevac.
- `UpdatePlacement`, `SetRotation`, `FindFreePosition`, `Hide`, `PushActionShowHide`, `SetObjectsSelectable`, `PushActionPutInBase`, and the `GameObjectList` constructor and `Game::GetGameObjects`, which LA's dispatch commands need after `IsEquipped`.
- A person's return to base.
- macOS: the hosted run has to build these commits and pass; no trace has been compared between platforms.

What part (c) needs for its three scenarios, replacing part (a)'s list for (c):

- Roles and person types: `Person::IsParamedicTeam` (the first stop of Data's and LA's `EnterCar` for squad vehicles), `GetPersonType` with `PT_*`, `IsRescueDog`, `IsWoundedSquad`, `Vehicle::IsCivilCar` (mission 01's `OnTrigger` for a vehicle), `SetRole`, `SetBehaviour`, with probe 30's observation of each squad prototype's type.
- Equipment: `IsEquipped` (the first stop of LA's dispatch commands), `SetEquipment`, `PushActionGetEquipment`, `PushActionUseEquipment`, `PushActionRemoveEquipment`, `PlaceObjectInRightHand`, `RemoveObjectInRightHand`, the equipment doors, the vehicles' equipment lists in the unit files, and replacing `GetEquipment`.
- Rescue: `IsFlagSet`, `HasEnclosedPerson`, `GetShears` and `UseShears`, `OpenHouse` with `PushActionEnterHouse` and `LeaveHouse`, `PushActionPickUp`, `PushActionLift`, `PushActionDrop`, `PushActionUnloadPerson`, `GetCarried`, `IsCarried`, `GetCarriedObjects`, `IsCarryingAnything`, and replacing `IsCarryingPerson`.
- Medical handoff: `PushActionHeal`, `IsInjured`, `IsDead`, `IsDrowning`, `IsHealing`, `IsClassified`, `SetClassified`, `GetLife`, `GetMaxLife`, `GetHealth`, `SetHealth`, `Heal`, `SetInjuredLifeDrain`, `IsComatose`, per-object life and injury in maps, `PushActionPutInCar` into a transport seat by the rear door; the ambulance leaving by `GoHome`, which now runs in Data, with `HasTransportOnStretcher` and `IsReady`, the patient reported by `OnMissionLeft` as an occupant; LA's `VcmdToHospital` and `GoHome` need `IsCollidingWithVirtualObject`, `CollectObstaclesOnVirtualObject`, `FindFreePosition` and lights.
- Police arrest and transport: `PushActionArrest`, `GetState`, `IsArrested`, `GetArrested`, `GetArrestedID`, linking (`IsLinkedWithPerson`), `PutInCar` into a patrol car's transport seats, and the car leaving by `GoHome` with the arrested person inside, or LA's `VcmdToPoliceStation`.
- `Mission::PlayHint` for mission 01's squad branch, and `Vehicle::IsOnGround` for helicopters.

The T08 checkbox stays open.

**Item 3, part (c), inventory: person types, object flags, equipment, injury, carrying, arrest and rescue.** The sources were the unit files of the five roots, Data's `Specs/vehicles.xml`, the binary prototypes, the 54 readable maps, the installed scripts, the editor's dialog definitions (`TraitsEditor_Person.xml`, `TraitsEditor_Vehicle.xml`, `TraitsEditor_Object.xml`, `proto_traits.xml`), the installed editor manual and LA Mod manual by name only (neither could be rendered here), and throwaway C++ tools outside the repository, among them a copy of the map reader that prints the bytes it skips. Counts are over the 54 maps unless given. Call counts per root are Appendix C's (Data, LA, BH, MT, SC).

Person type. `GetPersonType` (66, 3, 7, 3, 0 calls) and `IsParamedicTeam` (6, 13, 9, 9, 10):

- Data names 13 kinds of squad member three times, with the same members: its 13 personnel unit files (`DOCTOR`, `PARAMEDICS`, `DOG LEADER`, `FIREFIGHTER`, `FIREFIGHTERMASK`, `FIREFIGHTERABC`, `DIVER`, `POLICEMAN`, `SHOOTER`, `SHARP SHOOTER`, `SCOUT`, `PROFILER`, `ENGINEER`); the 13 crew names of `Specs/vehicles.xml` (`ID_NAME_PSYCHOLOGIST` for the profiler); and the 13 `PT_` values Data's `EnterCar` switches on in its commented-out `IsEnterCarPossible`, Appendix B's 12 less `PT_NOSQUAD` with `PT_DIVER` and `PT_LEADERRESCUEDOG`.
- No prototype field separates them. `SquadType` is the department: 3 on doctors, paramedic teams, single paramedics and dog leaders alike. `Flags` 256 is on Data's paramedic teams, single paramedics and dog leaders and on 45 of its civilians, and on LA's stretcher teams, coroners and dog leader but not on its single stretcher bearers. `AnimalRole` is 0 on the rescue dog. Unit files have no type field.
- What links a person to a kind is its prototype in a unit file. Of Data's 58 prototypes with `Role` 2, 45 are listed, all levels and female alternatives, each by exactly one of the 13. The other 13 are the `_tut` copies, the single paramedics, the three `Paramedic with Injured` models, the rescue dog and a dummy. Of Data's maps only the tutorial places squad persons, 6 listed prototypes and 6 unlisted copies, and Data's scripts never call `CreatePerson`, so every squad member a Data campaign mission sees comes from a unit file. Mission 01's `Update` and `OnSquadVehicleArrived` and the tutorial's RTW check ask `GetPersonType` of called crews only, expecting `PT_DOCTOR` and `PT_PARAMEDIC` in an RTW and `PT_FIREFIGHTER_NORMAL` from an RW.
- Against it: LA Mod, BH and MT keep Data's 13 files at their paths with empty mission lists, and every mod lists its own members under IDs of its own (`FF_PARAMEDIC_STRETCHER`, `LAPD_OFFICER`, BH's `MPPD_OFFICER`). By the unit rule every mod member is `PT_NOSQUAD` and no mod stretcher team is a paramedic team. Five mod scripts test `PT_` values on what are probably their own members: BH's frisk command offers itself to `PT_POLICEMEN`, BH's `EnterHouse` and MT's `EnterBasket` and fire damage test firefighter types, LA missions 2 and 10 test `PT_FIREFIGHTER_ABC` and `_MASK`. LA's `EnterCar` asks `IsParamedicTeam` of its stretcher teams only after `HasCommand("PcmdHeal")` or `"PcmdStabilize"` has answered, which both teams hold.
- Chosen, marked: a person's type is that of the first unit file in read order whose blocks list its prototype, when that unit's ID is one of Data's 13, else `PT_NOSQUAD`; `IsParamedicTeam` is `PT_PARAMEDIC`. Probe 30 settles it, extended to log both for Data's 45 listed and 13 unlisted prototypes and for LA's stretcher team and BH's officer with each mod mounted.

Per-object role. The person record's behaviour block, whose five forms T04 measured, is the editor's per-object Role: form 1 civilian, 2 squad, 3 gangster (48 bytes), 4 drowning, 5 animal. It differs from the prototype's `Role` on 227 of 9,285 persons: 8 civilian prototypes made gangsters (m03's `dealer1` and `dealer2` among them; Data's gangster prototypes all hold `Role` 1), 13 made drowning, 9 squad prototypes made civilians, 8 gangster prototypes made civilians, and 189 persons of prototypes with `Role` 0 (SC's gang members, dummies) given 1 or 3. Mission 3's `OnMissionLeft` and Data's `Arrest` (`fight` for `ROLE_GANGSTER`) read it.

Object flags. The u32 at byte 1 of the 10-byte field that follows an object record's commands is the object's flags: its prototype's `Flags` as placed (m01's `Plank` holds its prototype's 160, civilians 256), changed per object in the editor's traits dialogs. Established bits:

- 0x80000000, `OF_BLOCKED`: on 20 persons. 19 are named as the blocked target of a debris object (the object record's last string, the dialog's `BlockedTarget`): m01's `Injured` under the `Plank`, two in m07, m13's `worker1` and `worker2`, one in m14, five in m15, three in m17, three in m20. The twentieth is m07's `BucketDriver`. 19 of the 20 named targets hold it.
- 0x1, `OF_PERSON_ENCLOSED`: on 579 of the 652 vehicles that name an enclosed person (the vehicle record's third string, the dialog's `Enclosed Person`), and on 43 of LA freeplay's 49 event cars, the bit T08 item 2 noted.
- 0x10000 to 0x800000, `OF_HAS_*`, matched against the equipment lists of the vehicle unit files of the five roots: fire extinguisher 0x10000, jaws of life (`OF_HAS_SHEARS`) 0x20000, chain saw 0x40000, fire hose 0x80000, jump pad 0x100000, road block 0x200000, flash grenade 0x400000, axe 0x800000. Data's TLF (extinguisher, axe) holds 0x810000, its GTF (hose, extinguisher, axe) 0x890000, MTW (road block) 0x200000, SW (road block, flash grenade) 0x600000, and RW (all six fire tools) 0x19F0000, 0x1000000 besides.
- 0x200 is on 44,353 objects, nearly all trees, bushes, hedges and plants, which fits `OF_CUTABLE`.
- Not established: the other 12 names. Bits 4, 7, 8 and 11 are on most civil cars, bit 7 on trees, bushes and 2,647 of 2,784 houses, bit 8 on 9,238 of 9,286 persons whatever their prototype's `Flags`. `IsFlagSet` (41, 61, 38, 52, 31) is the first unregistered call of 7 or 8 commands per root (part (a)); Data tests `OF_BLOCKED` 12 times and `OF_ACCESSIBLE` 8.

Equipment:

- Data's 8 equipment unit files: `FIRE EXTINGUISHER`, `FIRE HOSE`, `JAWS OF LIFE` (`prototype="SHEARS"`), `CHAIN SAW`, `AXE`, `JUMP PAD`, `FLASH GRENADE`, `ROAD BLOCK`. Vehicle units list them by ID: the RW six, GTF three, TLF two, MTW one, SW two. `EQUIP_*` (19 names) is what a person holds; `GetEquipment` 96, 68, 88, 78, 71, `IsEquipped` 21, 67, 176, 84, 75, `SetEquipment` 31, 38, 32, 41, 13.
- The person record's first u32 holds one bit, the dialog's Equipment droplist: 0x40 on 12 persons (LA's sheriff's officers, gangsters, soldiers), 0x80 on 15 (m15's terrorists and soldiers), 0x10000 on 89 civilians, 0x80000 on 51, 0x8000 on 12 workers, 0x2000 on the tutorial's engineer, and others on fewer. Which `EQUIP_` value each bit is would need the droplist's order; not read.
- Commands: `GetShears` and the other seven `Get` commands move to `GetTargetPoint(caller, TARGET_EQUIPMENTDOOR)`, turn and push `PushActionGetEquipment(mode, vehicle, EQUIP_x)` (8, 28, 33, 26, 28), gated by `IsFlagSet(OF_HAS_x)`. `RemoveEquipment` pushes `PushActionRemoveEquipment`. `UseShears` moves to `TARGET_SHEARSDOOR` and pushes `PushActionUseEquipment(mode, wreck, childID, 6.0f)`, the only duration of this item a file gives.

Injury and treatment:

- The person record, after the equipment u32: byte 4 bit 0 is `Injured`, set on 1,286; the float at byte 8 is health, 1000 on the uninjured and 0 on 1,283; the float at byte 12 is life, 1000 unless injured (m01's `Injured` 800, `Injured2` 750); the u32 at byte 16 the injury reason, 0 to 6. The 13 bytes after the resistance list are three floats in the dialog's order, injury life drain (2.0 as the editor writes it, 0.5 to 2.25 on injured persons), contamination life drain (2.0) and medicate life gain (10.0, 5 to 20 on injured persons), then a byte, 1 on injured persons, which fits `Blood Puddle`. Bit 1 of byte 4 is on 227 persons, 221 of them animals, three of the rest with life 0: not read. No maximum life is stored; the dialog's and the uninjured persons' life is 1000.
- What treatment does, from scripts: LA's `LAHeal`, which replaces the engine's treatment in LA Mod, sets `SetInjuredLifeDrain(0)` and `SetClassified(true)` at its first step, then `Heal(k × GetMedicalLifeGain())` once a second until `GetLife() >= GetMaxLife()`. Mission 01 waits for `GetLife() >= 0.9 × GetMaxLife()`. Data's `EnterCar` and `PutInCar` refuse to load a carried patient into an RTW, ITW or RHC until it `IsClassified()`. Data's `Heal` (`IsInjured` 109, 47, 30, 52, 26) moves to `TARGET_TREATMENT`, turns and pushes `PushActionHeal`, and treats an injured or wounded squad member who is not drowning, treated already, an animal, a rescue dog, in a vehicle or carried.

Carrying and loading:

- A stretcher team is one person: Data's `Paramedic Team` holds `Lift`, `UnloadPerson` and `PutInCar`; the three `Paramedic with Injured` prototypes, which no unit lists and no map places, fit its model carrying a patient. `Lift` moves to `TARGET_TOUCHPERSON`, turns and pushes `PushActionLift`; a firefighter carries with `PickUp` (`PushActionPickUp`) and puts down with `Drop`.
- Loading into an RTW is `EnterCar`, not `PutInCar`: Data's `PutInCar` takes a carried person only into an ITW or a transevac and a linked one only into police vehicles. `EnterCar` sends a paramedic team to the RTW's rear door, and for a person carrying or leading someone checks a free transport seat as well as a passenger seat.
- What leaves the map with an ambulance is its occupants, through `GoHome` as part (b) implemented. The RTW's unit seats 2 passengers and 1 transport and brings a doctor and a paramedic team; the NEF seats 1 and brings a doctor.

Arrest:

- Data's `Arrest` takes a target whose `GetState()` is `PERSONSTATE_NORMAL`, neither squad nor animal, from an officer who is unequipped and leads or carries no one; it moves to `TARGET_FOLLOW` and pushes `PushActionArrest(mode, target, fight)` (4, 11, 13, 11, 9), `fight` for a `ROLE_GANGSTER`. The officer is then `IsLinkedWithPerson` and `GetArrested` names the arrested. `PutInCar` takes a linked person into an STW, MTW, SW, GTW or landed PHC from an officer holding `UseRoadBlock` or `Aim`: it moves to `GetTargetPoint(caller, TARGET_REARDOOR)`, the passenger door for an SW or MTW, turns and pushes `PushActionPutInCar`.
- A gangster's 48-byte block holds the dialog's ranges and behaviour: 20 and 15 where the dialog's defaults are reaction range 20 and shoot range 15, and an index, 4 on m03's dealers and 1 or 3 on m15's terrorists. Gangster behaviour is not simulated and the block is not read.

Rescue:

- Candidates that need neither fire nor rigid bodies: freeing an enclosed person with the jaws of life (Data's `GetShears`, `UseShears`; `M14UseShears` and `M16UseShears`), 652 vehicles naming a person in Data's freeplay, campaign and multiplayer maps and missions 7, 13, 14, 15 and 20; carrying a person out with `PickUp` and `Drop`; and lifting debris off a blocked person, mission 01's plank, which needs the crane or rigid bodies.
- Chosen: the jaws of life on Data's freeplay map, which needs no mission script and is the one candidate that exercises equipment: an RW called, a firefighter fetches the shears from its equipment door, cuts the wreck for 6 s, and the enclosed person, injured, is free. The map places freeplay's 20 enclosed persons 100 to 250 units from their wrecks.

Missions. Of the 8 Data missions that define `OnMissionLeft`, mission 8 constructs and its `OnMissionLeft` is empty. The other 7 declare a field of type `OpenHouse`, as 13 Data missions do, and mission 3's constructor also calls `System::Log`. Registered as a type, `OpenHouse` lets missions 6, 9, 10, 15, 19 and the tutorial construct; each `Start` then stops within a few statements. Mission 15's and 19's `OnMissionLeft` run to the end for any valid object; m15 places 10 injured persons, 5 of them blocked, among them `chauffeur1`, free, with life 781, drain 1.25 and gain 5.75.

Scenarios chosen from this: the medical handoff on m15 with mission 15 and `chauffeur1`; the arrest on m03, without its mission, of `dealer1`, a gangster by the map; the rescue on Data's freeplay map, wreck `ccar_12` and its person `ccarp_12`. Corrected in the next block: `chauffeur1` is the person m15's limousine wreck encloses, so the medical handoff treats m15's other free injured person, `#93573`.

**Item 3, part (c), Windows: person types, equipment, injury, carrying, arrest and rescue, and the three scenarios.** `ctest --preset native` passes; with both game variables set, 189 of 190 cases pass and the symbolic-link case skips. `openem4_tests` takes 15.6 s without the game.

What the world does now (`src/game/world.*`, `session.cpp`, `src/content/e4m.*`, `units.*`):

- Person types. `read_unit` keeps every prototype a unit file lists, at any level and as the female alternative. A person is of the kind of the first personnel unit file in read order that lists its prototype, by Data's 13 unit IDs, else `PT_NOSQUAD`; `IsParamedicTeam` is `PT_PARAMEDIC`. `GetPersonType` returns `PersonType`, an enumeration scripts declare variables of.
- Roles. `read_e4m` returns a person's per-object role, the form of its behaviour block, and `GetRole` reads it, else the prototype's `Role`. The capture writes each person's known role.
- Object flags. `read_e4m` returns each object's flags; placed objects keep the map's, created ones their prototype's `Flags`. `IsFlagSet` answers for `OF_BLOCKED`, `OF_PERSON_ENCLOSED`, `OF_CUTABLE` and the eight `OF_HAS_` bits, and fails the call, naming the flag, for the other twelve. The capture writes non-zero flags.
- Equipment. A person holds one of the eight tools those bits name. `PushActionGetEquipment` takes it when it starts from within 100 units of a vehicle's equipment door, or an object's origin, whose flags hold it; the giver keeps its own. `PushActionRemoveEquipment` puts it away; `SetEquipment` sets it; `EQUIP_` values no vehicle gives, as `EQUIP_PISTOL`, fail the call. Placed persons hold nothing: the map's equipment bits are not read (inventory above).
- Injury and treatment. `read_e4m` returns a person's injured flag, health, life, injury reason, life drain and medicate gain; created persons are whole, 1000 each, the traits dialog's default and the maximum. An injured person loses its drain a second and is dead at no life, traced, and stays injured. `PushActionHeal` treats from within 100 units: the patient is classified and its drain stops for good when treatment starts, then it regains its gain a second until whole, when the action ends. A patient that is dead, in a vehicle, held, enclosed, treated by another or out of reach is refused, traced; one deleted, killed, put in a vehicle or lifted during treatment ends it, traced.
- Carrying. A person holds at most one other, carried or led; the held one stands where its holder stands from the tick the holder moves, loses its actions, follows no path and fails any move of its own. `PushActionLift` picks up a person within 100 units who is held by no one, in no vehicle, not blocked (`OF_BLOCKED`) and not enclosed. A holder getting in by an enter action takes its person along as a transport; `PushActionPutInCar` seats the held person as a transport and leaves the holder outside. A held person deleted frees its holder; a holder deleted puts its person down, and an arrested one is free again; a person seated by a script leaves its holder. Each release is traced.
- Arrest. `PushActionArrest` starts beside an uninjured, unarrested, unheld person outside any vehicle, within 100 units of a free officer, and runs 3 s; at its end, if the person can still be arrested, the officer leads it and it is arrested for good. The `fight` argument is kept and printed; gangsters do nothing. `GetState` is `PERSONSTATE_NORMAL` for a person neither injured, dead, arrested nor held, else 1.
- Rescue. A vehicle with `OF_PERSON_ENCLOSED` encloses the person its record names, who stays where the map places it. `PushActionUseEquipment` with the shears on a vehicle runs the time its command gives, Data's `UseShears` 6 s, from within 100 units of the vehicle's passenger door, taken as `TARGET_SHEARSDOOR`; at its end the vehicle loses the flag and the person stands at that door. Other tools or targets fail the call as not implemented.
- `GetTargetPoint` and moves to a target point now take a vehicle's equipment and shears doors and `TARGET_TREATMENT`, `TARGET_TOUCHPERSON` and `TARGET_FOLLOW`, 40 units from a person toward the mover. `OpenHouse` is a type without functions, so 20 of Data's 25 mission files and 11 of LA Mod's construct, against 10 and 8.
- The undo of a failed callback covers traits, flags and holding like every other component; enclosure and treatment change only in actions, outside callbacks. The capture writes traits, flags, enclosures, who carries or leads whom, a person's condition once it differs from a whole, free one (its floats compared within the tolerance), and the new actions. `IsCurrentAction` names them `EActionGetEquipment`, `EActionRemoveEquipment`, `EActionTreatPerson`, `EActionLiftPerson`, `EActionPutInCar`, `EActionArrest` and `EActionUseEquipment`.

Registered, beyond those named: `IsCivilCar` (no squad vehicle type), `Mission::PlayHint` (traced, nothing more: no script uses a result, and hints are T09's), `IsInjured`, `IsDead`, `IsClassified`, `IsDrowning` (the map's drowning role), `GetLife`, `GetMaxLife`, `GetHealth`, `GetMaxHealth`, `IsWoundedSquad`, `IsHealing`, `IsCarried`, `GetCarried`, `GetArrested`, `GetArrestedID`, `IsArrested`, `Game::IsParamedicWithInjuredInSelection`, `HasEnclosedPerson`, `IsEquipped`, `IsCommandEnabled` and `PushActionMove` without its third argument.

Answers about systems the world still lacks, each marked in the code for the part that adds the system: `IsRescueDog` false (only the dog leader's `SendDog` makes one), `GetEnteredHouseID` -1 (no houses are entered), `IsPhysicsSimulationEnabled` false (T08 item 2 simulates no object's physics), `IsInsideWater` false (water is item 4's), `IsCommandEnabled` as the commands held (`EnableCommand` is not registered). Of part (a)'s, `IsCarryingPerson`, `IsLinkedWithPerson` and `GetEquipment` now answer the real state; `IsContaminated`, `IsPulling`, `IsBlueLightEnabled`, `IsLightOn`, `IsDestroyed`, `GetEnergy`, `GetMaxEnergy` and the three `Input` keys remain, and part (b)'s `IsInstalled` and `IsDecontaminating`.

The scenarios, Windows, through installed Data commands. Every step after the calls ran through an installed command issued with `--issue`; the calls are the harness's `--call` from the unit files, as part (b) made them. No step needed an authored command.

Medical handoff, m15 with mission 15, Data. The patient is `#93573`, a civilian the map injures with life 650, losing 0.5 and regaining 6 a second; `chauffeur1` is enclosed in the limousine wreck, so its treatment is refused until the shears free it.

| Time | Order | Installed command | What happens |
|---|---|---|---|
| 1.000 | call RTW to (-1500, -1350), NEF to (-1500, -1600) | | money 32,000 → 31,450 (RTW 500, crew 50) → 31,275 (NEF 150, crew 25); both come at 6.000 with a doctor and a paramedic team, and a doctor; `OnSquadVehicleArrived` runs to the end |
| 50.000 | `EmptyCar` on both | `EmptyCar` | the three get out |
| 52.000 | NEF's doctor `Heal` on `#93573` | `Heal`: `IsParamedicTeam`, `IsCarryingPerson`, `IsDrowning`, `IsHealing`, `GetRole`, `IsRescueDog`, `IsInjured`, `GetEnteredCarID`, `IsCarried`; moves to `TARGET_TREATMENT` | treatment from 60.350 at life 619.80; whole at 123.750 |
| 110.000 | the team `Lift` on `#93573` | `Lift`: `IsEquipped`, `IsLinkedWithPerson`, `IsPulling`, `GetEnteredHouseID`; moves to `TARGET_TOUCHPERSON` | carried from 124.250 |
| 125.000 | the team `EnterCar` the RTW | `EnterCar`: `IsParamedicTeam` sends it to the rear door; `GetCarried`, `IsClassified` | 126.400 the patient transport 1 of 1, the team passenger 1 of 2 |
| 140.000 | the RTW's doctor `EnterCar` the RTW | `EnterCar`: `Heal` held and a patient aboard, the rear door | 142.000 passenger 2 of 2 |
| 160.000 | `GoHome` the RTW | `GoHome` | leaves at 198.600 with 3 occupants; `Mission15::OnMissionLeft` runs to the end for the RTW, the team, the doctor and the patient |

Police arrest and transport, m03 without its mission, Data:

| Time | Order | Installed command | What happens |
|---|---|---|---|
| 1.000 | call STW to (-1200, -1500) | | money 14,000 → 13,825 (150, policeman 25); comes at 6.000, there at 47.450 |
| 60.000 | `EmptyCar` the STW | `EmptyCar` | the policeman gets out |
| 62.000 | `Arrest` `dealer1` | `Arrest`: `IsPhysicsSimulationEnabled`, `IsEquipped`, `GetState`, `GetRole`; moves to `TARGET_FOLLOW`; `fight` true for a gangster by the map | arrest 64.400 to 67.400, then the policeman leads `dealer1` |
| 80.000 | `PutInCar` the STW | `PutInCar`: `IsLinkedWithPerson`, `GetArrested`, `HasCommand("UseRoadBlock")`, `GetTargetPoint(TARGET_REARDOOR)` | 82.400 `dealer1` transport 1 of 2 |
| 95.000 | `EnterCar` the STW | `EnterCar` | 95.050 passenger 1 of 2 |
| 110.000 | `GoHome` the STW | `GoHome` | leaves at 139.600 with both |

Rescue, Data's freeplay map, Data:

| Time | Order | Installed command | What happens |
|---|---|---|---|
| 1.000 | call RW to (-8450, 7150) | | money 75,000 → 73,475 (1,500, firefighter 25); comes at once, there at 56.600 |
| 70.000 | `EmptyCar` the RW | `EmptyCar` | the firefighter gets out |
| 72.000 | `GetShears` from the RW | `GetShears`: `IsFlagSet(OF_HAS_SHEARS)`, the RW's prototype flags 0x019F0990; `GetTargetPoint(TARGET_EQUIPMENTDOOR)` | equipped at 73.350 |
| 80.000 | `UseShears` on `ccar_12` | `UseShears`: `IsPhysicsSimulationEnabled`, `HasEnclosedPerson`, `IsInsideWater`, `IsCarried`, `GetTargetPoint(TARGET_SHEARSDOOR)`, 6 s | cut 93.350 to 99.350; `ccarp_12` free at the wreck's door, its flags 0x991 to 0x990 |
| 100.000 | `RemoveEquipment` | `RemoveEquipment`: `IsCommandEnabled` | shears put away |
| 105.000 | `EnterCar` the RW | `EnterCar` | 109.500 passenger 1 of 3 |
| 115.000 | `GoHome` the RW | `GoHome` | leaves at 160.500 with the firefighter; `ccarp_12` stays, injured and untreated |

Each scenario interrupted at its middle, the same orders otherwise. Nothing is refunded in any; the money after each is the money after its calls.

| Scenario, interruption | State before | State after | Money before, after |
|---|---|---|---|
| Medical: the NEF's doctor ordered away at 90 s | treating, the patient classified, drain 0, life 797.70 | treatment aborted where the doctor stood; the patient keeps classification, no drain and its life; the team lifts it at 118.300 and the RTW leaves at 198.600 with it as before | 31,275, 31,275 |
| Medical: the team ordered to (-1200, -1600) at 125 s, carrying | carrying the whole, classified patient | its enter order replaced; it walks there carrying the patient, who stands where the team stands; the RTW leaves at 198.600 with the doctor alone; team and patient stay on the map, the patient carried | 31,275, 31,275 |
| Medical: the RTW sent home at 115 s | empty and parked, the patient whole and classified, the team on its way to lift it | the team's enter is refused at 139.300 (moving), the RTW leaves empty at 153.600, its doctor's enter refused at 204.750 (deleted); the team keeps carrying the patient | 31,275, 31,275 |
| Police: the policeman ordered away at 65 s | arresting since 64.400 | arrest aborted, `dealer1` free and `PERSONSTATE_NORMAL`; `PutInCar` not offered (`CheckPossible`: not linked); the STW leaves at 139.600 with the policeman alone | 13,825, 13,825 |
| Police: the STW sent home at 70 s | leading `dealer1` since 67.400 | the STW leaves empty at 99.600; `PutInCar` refused at 122.050 (deleted); the policeman keeps leading `dealer1`, arrested | 13,825, 13,825 |
| Rescue: the firefighter ordered away at 96 s | cutting since 93.350 | cut aborted; `ccar_12` keeps `OF_PERSON_ENCLOSED` and encloses `ccarp_12`; the firefighter puts the shears away at 100 s and leaves with the RW | 73,475, 73,475 |
| Rescue: the RW sent home at 76 s | the firefighter holding the shears | the firefighter keeps them, frees `ccarp_12` at 94.400 and puts them away at 100 s; the RW leaves empty at 121.500; the firefighter's turn and enter toward it stay queued and will be refused | 73,475, 73,475 |

Nobody is left carried by no one, seated nowhere or arrested by a deleted officer: authored tests check `Holding` and `Held` empty after deleting a carried person, a holder, an officer and a car with its prisoner.

Tests, authored maps, prototypes, unit files and scripts only, and with the game variables set one that runs the three scenarios' main steps on installed content: kinds by unit file and level and alternative, roles from the map, `IsCivilCar` and `PlayHint`; fetching the shears at an equipment door, putting them away, `SetEquipment`, a pistol and an unestablished flag failing, the shears outliving their vehicle; life draining to death, treatment classifying and restoring, a doctor ordered away, the dead refused, a failed callback undone; lifting, carrying through moves, a move of the carried failing, a full vehicle refusing, a person dying carried, loading by `PutInCar` and by `EnterCar`, a carried person deleted, a holder deleted, a failed callback that deleted a carried person undone; an arrest aborted, completed, put in a car, its officer deleted, its car deleted; the shears cut aborted, completed, on a wreck that encloses no one, an enclosed person not lifted, a failed `PushActionUseEquipment` undone; and one run of treating, lifting, loading and arresting giving the same trace and captures serially and on 0, 1, 2 and the machine's 16 workers, back to back, at 60 frames, at 144 at speed 2 and at irregular frames.

Digests at revision `4792354`, whose later commits change only tests: each scenario unframed and at 30, 60, 144 and irregular frames at speeds 1 and 2, serially and on 1, 2 and 16 workers, and with the default worker count, 37 byte-identical outputs a scenario, the route and collision cost lines left out.

| Scenario | Orders | Digest before | Digest | Capture bytes |
|---|---|---|---|---:|
| Base `MoveTo` | as in T07 | `f418bc28aa29c650` | `004db8379b09d169` | 153,184 |
| Interrupted | as in T07 | `26b556eab4f8d2b5` | `07100ea042203dce` | 153,184 |
| LA Mod first | as in T07 | `4947e306001fcf05` | `c2af7536ff55a902` | 264,826 |
| Data on a vehicle | as in T07 | `1316b525c6be7cd7` | `476f3fc298f90d0c` | 153,893 |
| LA on a vehicle | as in T07 | `177b5c1424ea590f` | `80f2eda1dd4c06e4` | 265,535 |
| Mission 01 | as in T07 | `ebac26868de655ee` | `c427cf2ab48305eb` | 154,684 |
| Mission 01 triggers | as in T07 | `53f85b87cbafadaa` | `217f45f0fe3b5fe7` | 154,699 |
| m01 by street | as in item 1 | `7d4c2fb7b1aafb95` | `4e2f06cf96cada46` | 153,183 |
| LA freeplay by street | as in item 1 | `f4520dc757cf85a6` | `32d10c757de623e8` | 943,020 |
| LA freeplay paths | as in item 1 | `c675a48e267c69e5` | `45a524bafebc4770` | 950,879 |
| m01 person round buildings | as in item 1 | `0a03b9becf13b167` | `aa07c8567ed7c719` | 153,182 |
| LA freeplay person round buildings | as in item 1 | `233bc9cf943311a1` | `38831c1ce6f58f6f` | 940,480 |
| Mission 01 triggers by shape | as in item 2 | `53f85b87cbafadaa` | `217f45f0fe3b5fe7` | 154,699 |
| m01 lorry by `MoveTo` | as in part (a) | `37c7cdfd4b058b99` | `48c98b530acf7c3a` | 153,183 |
| LA freeplay car by `MoveTo` | as in part (a) | `638eced12cee878b` | `793714bfb3b88211` | 941,167 |
| LA freeplay person by `MoveTo` | as in part (a) | `ba1c0c8901491ed9` | `486c5fb00f70756b` | 940,480 |
| Tutorial crew | as in part (a) | `950cd802d637d3a2` | `d49e3ab3bf3a7943` | 458,386 |
| Tutorial `EnterCar`, Data | as in part (a) | `8fa04b4327fb8552` | `c2f7bafabf6b6b52` | 348,105 |
| m01 dispatch | as in part (b) | `2b23bac1d0124a70` | `f88e3b465dae3902` | 155,290 |
| Data freeplay dispatch | as in part (b) | `4bfbc771dbfdcdde` | `1447c6b69da8a2f8` | 888,447 |
| LA freeplay dispatch | as in part (b) | `85d0bd6f605f4417` | `2281675a0ee2991d` | 943,768 |
| m15 medical handoff | `mod:Maps/m15.e4m`, Data, `--mission mod:Scripts/Game/Mission/15.script --call 1 RTW -1500 -1350 --call 1 NEF -1500 -1600 --issue 50 EmptyCar #121018 #121018 --issue 50 EmptyCar #121021 #121021 --issue 52 Heal #121022 #93573 --issue 110 Lift #121020 #93573 --issue 125 EnterCar #121020 #121018 --issue 140 EnterCar #121019 #121018 --issue 160 GoHome #121018 #121018 --for 210` | | `391c7df289c89b7d` | 329,355 |
| m03 arrest and transport | `mod:Maps/m03.e4m`, Data, `--call 1 STW -1200 -1500 --issue 60 EmptyCar STW STW --issue 62 Arrest POLICEMAN dealer1 --issue 80 PutInCar POLICEMAN STW --issue 95 EnterCar POLICEMAN STW --issue 110 GoHome STW STW --for 150` | | `98bcd366d1dff662` | 331,980 |
| Data freeplay rescue | `mod:Maps/freeplay.e4m`, Data, `--call 1 RW -8450 7150 --issue 70 EmptyCar RW RW --issue 72 GetShears FIREFIGHTER RW --issue 80 UseShears FIREFIGHTER ccar_12 --issue 100 RemoveEquipment FIREFIGHTER FIREFIGHTER --issue 105 EnterCar FIREFIGHTER RW --issue 115 GoHome RW RW --for 170` | | `dfc98b3485be4f34` | 876,264 |

Why each changed, from a build of the previous revision, `4ba7e07`, which gives part (b)'s digests again, run serially and unframed through a throwaway harness that writes the trace and the capture, compared line by line:

- Captures. Every capture writes each person's known role (75 on m01, 349 on LA freeplay), each object's non-zero flags (593 of m01's objects, 3,867 of LA freeplay's) and a condition line for each injured person (m01's two workers, 56 persons on LA freeplay, 27 on Data's freeplay), whose life now drains. With those taken out, the captures of the 17 scenarios whose traces did not change are the previous ones.
- Traces. 17 traces are the previous ones: no injured person dies within them. Four changed, because installed commands now run further. Tutorial `EnterCar`, Data: Data's `EnterCar` passes `IsParamedicTeam` and the engineer gets into the FGRI at 4.650. m01 dispatch: the firefighter gets into the RW at 35.200 and the doctor into the RTW at 35.050, which leave at 67.000 and 86.700 with them; `OnTrigger` plays its hint and stops at `Game::DeactivateTrigger` where it stopped at `PlayHint` and `IsCivilCar`. Data freeplay dispatch: the firefighter and the doctor get in at 22.050 and leave with their vehicles. LA freeplay dispatch: the FF/EMT gets into Engine 1 at 27.100 and leaves with it at 83.450.

The `T07 digests` line is unchanged: `trace 6ae3c6dbdb52df28, capture at 6 s 35bbab98b710b6d0, at 12 s 47b1a62e2434ca37`.

Coverage. Each command of a root issued once on Data's tutorial map, from the first placed object holding it, on the nearest object of a kind it takes, the caller included, else the floor 200 units east, by a throwaway harness built against this revision and against `4ba7e07`. Part (a)'s harness is not kept and this one picks targets its own way, so the counts are not comparable with part (a)'s table.

| Roots | Held by a placed object | Every callback ran to the end, before / after | First calls they stopped at, after |
|---|---:|---:|---|
| Data | 57 | 23 / 41 | `HasTransportOnStretcher` 2, `IsOnGround` 2, `OpenHouse(Actor*)` 2, then one each: `ExistsObjectWithFlagSet`, `GetNumActiveFireChilds`, `IsAiming`, `IsBurning`, `IsCarryingAnything`, `PushActionEquipWeapon`, `CanStopUseDLKCannon`, `IsInDLKBasket`, `HasEngineerOnBoard`, a missing return |
| LA, Data | 57 | 23 / 40 | `OpenHouse(Actor*)`, `HasTransportOnStretcher` and `IsOnGround` 2 each, then one each |
| BH, Data | 57 | 24 / 42 | `HasTransportOnStretcher` 2, `IsOnGround` 2, then one each |
| MT, Data | 57 | 21 / 37 | `IsChildEnabled` 3, `HasTransportOnStretcher` 2, `IsOnGround` 2, `HasName` 1 |
| SC, Data | 57 | 23 / 40 | as LA Mod's |

Before, `IsFlagSet` stopped 7 or 8 commands per root and `IsEquipped` 2 to 5. Mission 01: `Start` still stops at its first statement, `Game::CreateAreaLightsAroundTrigger`; `OnTrigger` now plays its hint for a squad member and asks `IsCivilCar` of a vehicle entering `move_plank`, and stops at `Game::DeactivateTrigger`. LA Mod's `fp_freeplay.script` declares no mission object, before and after. LA's `PcmdCallPatrolCar` no longer stops at `IsEquipped`; for an officer in its car its `CheckPossible` returns false.

Chosen without evidence, each marked in the code, probes 32 to 34 added to [inventory section 8](OpenEM4-Script-Inventory.md) and probe 30 extended:

- A person's type from the first unit file listing its prototype by Data's 13 IDs; `IsParamedicTeam` as `PT_PARAMEDIC`; `IsCivilCar` as no squad vehicle type; `PlayHint` traced only (probe 30).
- The flag bits named above, the rest failing; the reach of 100 units at an equipment door; givers keeping their tools; the passenger door as the shears door; an enclosed person staying where the map places it and out of reach of treatment and lifting until freed (probe 32).
- Life drain and medicate gain as per second; 1000 as maximum life and health; treatment classifying and stopping the drain for good when it starts; treatment ending when life is whole and stopping when the patient is lifted; the dead staying injured; `IsWoundedSquad` (probe 33).
- Lifting, loading and arresting at once within 100 units; an arrest of 3 s, the person free meanwhile; the held standing where the holder stands; a holder entering taking its person as a transport; a deleted officer's prisoner free again; `GetState`'s non-normal value 1; `IsParamedicWithInjuredInSelection` ignoring its caller (probe 34).
- The answers about systems the world lacks listed above.

Corrected earlier statements: part (a)'s "Equipment, life, injury and contamination are per-object traits in the map ... not read", and its "`IsParamedicTeam`, `GetPersonType` and `IsCivilCar` ... stay unregistered"; part (b)'s first stops of Data's `EnterCar` and LA's `PcmdCallPatrolCar`; T07's mission 01 needs, of which `IsCivilCar` and `PlayHint` are registered and `DeactivateTrigger` remains. Each is marked where it stands.

What remains of T08 item 3:

- The comparison with the original: probes 30 to 34.
- The map's per-person equipment bits, contamination, the gangster behaviour block, and bit 1 of the injured byte, not read.
- Firefighters carrying with `PickUp` and `Drop`, `UnloadPerson`, houses (`EnterHouse`, `OpenHouse` functions), towing, dogs, the crane and the other uses of equipment; LA's scripted medical and police commands (`LAHeal`, `VcmdToHospital`, `VcmdToPoliceStation`) and LA's `GoHome`, which need `IsCollidingWithVirtualObject` and lights; gangsters that flee or fight; injuring anyone at run time.
- macOS: the hosted run has to build these commits and pass.

What T08 item 4, fire, finds in place: persons have health and life, an injured flag, a drain that kills and treatment that stops it, and `IsWoundedSquad` reading health below 1000, so damage from fire can lower health, injure (with `INJUREREASON_FIRE`) and drain life through the same `Traits`; objects carry the map's flags, where `OF_COOLABLE` and the burning and destroyed states have no established bit yet and `IsFlagSet` fails for them (corrected in item 4: `OF_COOLABLE` is 0x80, and the scripts name no flag for burning or destroyed); the four tools of the fire service, extinguisher, hose, axe and chain saw, are held and given by flag, but only the shears' use is implemented, so extinguishing needs `PushActionUseEquipment` for the extinguisher and hose; `IsDestroyed`, `GetEnergy` and `GetMaxEnergy` still answer whole vehicles; `IsInsideWater` answers false; the person record's `INJUREREASON_` value is read but the constants' values are this host's own.

The T08 checkbox stays open.

**Item 4, inventory: what the content defines for fire.** The sources were `Specs/materials.xml` of the roots that ship one, the 11,802 binary prototypes, the 50 readable maps, the installed scripts, Data's `Specs/freeplayparameters.xml`, the editor's dialog definitions (`material.xml`, `fireobject.xml`, `FireChildEditor.xml`, `burning.xml`, `TraitsEditor_Object.xml`, `TraitsEditor_Vehicle.xml`, `proto_traits.xml`), and the installed `Editor Manual.pdf`, whose text a throwaway tool outside the repository took from its compressed page streams: sections 4.2.3 (fire objects of a prototype), 18 (additional fire objects on the map), 19 (mission conditions) and 20 (materials). Counts come from throwaway C++ tools linking the content library, one of them a copy of the map reader that keeps the bytes it skips. Call counts per root are Appendix C's (Data, LA, BH, MT, SC).

Materials:

- `Specs/materials.xml`: Data 151 materials, BH 150 and MT 156 of their own; LA Mod and South Central ship none, so Data's applies. Root `Materials`, one `material` element each with the 10 attributes the manual's material dialog lists: `name`, `combustion`, `maxtemp`, `burntime`, `chargetime`, `cooling`, `heatres`, `force`, `forceradius`, `explode`. No name repeats in a file, ignoring case.
- The manual: combustion is the energy a material takes before it burns; burntime the average burning duration in seconds, which water can change; maxtemp the highest temperature it reaches; chargetime the seconds from starting to burn to that temperature; cooling what an object loses when it receives no burning energy from outside, so one with cooling 0 keeps what it received; resistance (`heatres`) the temperature below which a neighbour's fire does not influence it at all; force and forceradius the blast's force and radius in map units, falling off exponentially to the radius; explode makes an object explode instead of burning when its combustion is reached. No object burns without a material.
- Data's values: combustion 1 to 5e7 (median 40,000; trees 2,000 and 2,500, bushes 750 and 1,000, `Wood` 1,000, houses 50,000 to 350,000, `Car` 100,000); maxtemp 1 to 1e8 (median 3,000; bushes 200 and 300, trees 320 and 350, houses 2,000 to 3,500, `Car` 70,000); burntime 0.5 to 6,000 s (median 240; trees 220 and 270, houses 240 to 360, vehicles 1); chargetime 0 to 10,000 s (median 50); cooling 0 on 86, up to 1,000 (trees 40 and 80, houses 20 to 500, `Car` 200); heatres 0 on 106, up to 1.5e8 (`Car` 150, `undesctruct` 99,999); force equals forceradius on 138 of 151, usually a few units for materials that do not explode; explode on 24, every vehicle material among them.
- A prototype's `Material` attribute gives persons and vehicles a material: Data 466 prototypes, `Car` on 204 vehicles, `EmVehicle_01` to `_03` on squad vehicles (heatres 150, 2,000, 49,999), `Person` on 121 persons (combustion 1, maxtemp 1, heatres 290), and `EmPerson_01`, `_01b`, `_02`, `_02b`, `_03`, `_03b` on squad members, heatres 290, 800, 1,500, 2,500, 4,000 and 5,000. Data's normal and ABC firefighters hold `EmPerson_02` (upgraded `_02b`), the masked ones `EmPerson_03` (`_03b`).

Fire objects of prototypes:

- `Children/FireChild` elements, the manual's fire editing object: Data 1,146 in 625 of 4,293 prototypes (416 objects, 160 houses, 47 open houses, 2 vehicles), LA 145 in 59, BH 470 in 207, MT 285 in 155, SC 343 in 175. One on 417 of Data's 625, two on 100, up to 10.
- Each holds `ID`, `Name`, `PosX`, `PosY`, `PosZ`, `InnerRadius`, `OuterRadius`, `Material`, `Inhouse` and `Unlink`, every one of the 2,389, and `SmallFire`, `LargeFire` (an emitter and its place) and `Smutpatch` (a burn mark) children. The manual: the outer radius is the range of the energy the fire radiates, the inner its hottest core; small effects show when a fire starts and large ones at its peak. Data's inner radii run from 0 to 1,501 (median 314) and outer from 32 to 2,380 (median 598); inner is below outer on 1,144 of 1,146. `Inhouse` is 1 on 72 (the dialog's Inhouse Fire), `Unlink` on 647 (Unlink Effect).
- Materials: 30 of Data's 1,146 name `none`; every other one is in Data's file, and each mod's in its own or Data's but for 8 of South Central's, which no installed file defines.
- What burning changes in a prototype: `FullBurnedModelName` on 125 of Data's prototypes and `HalfBurnedModelName` on 28, always with the former; a `Child`'s `BurnStatus`, 7 on 5,032 of 5,143 and 1, 2 or 3 on the rest, and a light's `burnstatus`, 7 on 1,552, 3 on 1,278 and 1 on 8, which read as a mask of the states in which the part shows: 1 intact, 2 half burned, 4 fully burned (street lights go out when burnt). An `Explosion` element (emitter and wreck prototype) on 365 of Data's prototypes, 242 with a wreck.

Fire objects of maps (the manual's additional burning objects, F6): 66 in 8 maps, Data's d03 6, m04 7, m07 2, m09 3, m11 2, m18 4, m20 40, and LA's lamod10 2, of 20 materials, all in Data's file. After the material name the reader skipped two floats, the first never above the second (50 and 181 to 577 and 577), read as the inner and outer radius the editor's fire object dialog sets; 4 bytes that are 0 in all 66; and the small and large effect lists. Mission 18 reaches its four by name through `Game::GetActors` and `FireObject`.

Object state in maps:

- The object record's list of 6-byte entries before its trailing name, which the reader skipped as object links: 569 entries on 383 objects, and every entry's u32 is the `ID` of a fire child of that object's prototype. The two bytes are 0 0 on 380 and 1 1 on 189. 1 1 lies only in maps of missions that start with something burning: Data's m01 1 (the `Barrel`'s one fire child, which mission 01 expects to burn throughout: its objective counts the barrel out, and its `Barrel2_M01` burns 6,000 s), m02 4, m07 15, m10 5, m11 11, m12 5, m15 8, m16 9, m19 5, m20 8, d03 7; LA's lamod04 5, lamod05 5, lamod06 90, lamod10 9; South Central's freeplay and its autosave 1 each. 0 0 is on maps where nothing burns, Data's campaign map 68. Read: a fire child whose entry holds 1 burns when the map loads. Which of the two bytes says so, and what 0 0 records, would need an object saved in the editor with its fire child set burning, then not.
- Object flags, bit 0x80: on 3,068 of 3,118 houses whose prototype has fire children, 83,059 of 87,423 such objects, 490 of 490 such open-house parts and 10,627 of 10,813 vehicles whose material ignites (combustion below 999,999); on 17 of 84, 2,238 of 79,878, 5 of 20 and 43 of 99 of the others; never on a person. The traits dialogs of objects and vehicles both have `Coolable`, and the only `OF_` name about fire is `OF_COOLABLE`, which the `Cool` command restricts to. Read as `OF_COOLABLE`; probe 32's saved-file comparison would confirm it. The scripts name no flag for burning or destroyed: they ask `IsBurning`, `GetBurningStatus` (`OBS_HALFBURNED`, `OBS_FULLBURNED`) and `Vehicle::IsDestroyed`.
- Vehicles: the 10 bytes after the vehicle record's version are two floats and two bytes. The first float is 5,000 on 10,909 of the 10,912 placed vehicles, 4,035 and 2,650 on two civil cars of m20 and 200 on an LA freeplay wreck; the second is 5,000 on all. The traits dialog has `Energy` with buttons that change it, and scripts read `GetEnergy` and `GetMaxEnergy` (13, 9, 17, 47, 9 and 11, 9, 17, 47, 9 calls): read as energy and maximum energy. Data's `AttachFireHose` takes a GTF only while its energy is above a tenth of its maximum. So the 1,000 that part (a) answered, the dialog's caption, is not what the maps hold. The two floats after the vehicle's names are the dialog's `Resistance Shot` (0 on 10,768) and `Smoke` (1.5 on 9,482).
- Explosion and contamination on destruction: the `explode` materials and the `Explosion` element above; Data's missions 11, 14 and 18 call `Explode` and 13 `Destroy` (`Explode` 17 and 8 calls in Data and LA, `Destroy` 3); `OnExplode` is defined in 14 missions. Not implemented (out of scope).

Water:

- Data's commands. `GetExtinguisher` and `GetFirehose` fetch from an object whose flags hold `OF_HAS_FIRE_EXTINGUISHER` or `OF_HAS_HOSE`, as `GetShears` does. `AttachFireHose` takes a hydrant (`IsHydrant`, not `IsHydrantInUse`) or a GTF with energy above a tenth of its maximum and a free connector (`IsConnectorFree`), moves to `TARGET_FREE_CONNECTOR`, for the GTF pushes `PushActionCheckFreeConnector`, and pushes `PushActionUseEquipment(target, childID, 1.0)`. `RemoveFirehose` walks back with `PushActionMoveWithHose` and pushes `PushActionUseEquipment(hydrant, childID, 10.0)`. `Extinguish` takes a burning object, vehicle or house with active fire children from a person holding an extinguisher, or a hose whose `GetFirehoseID` is not 0, or from a vehicle: the person moves to `TARGET_EXTINGUISH_PERSON` (`TARGET_ENGINE_EXTINGUISH` for a vehicle), turns to `TARGET_FLAME_EFFECT` (`TARGET_ENGINE`) with `PushActionTurnTo(int, Vector)` and pushes `PushActionExtinguish(target, energy)`, the energy 12.5 for the extinguisher and 20 for the hose; a vehicle pushes it with 25 (TLF, LPF), 30 (FLB) or 70 (others) after a move to `TARGET_EXTINGUISH` unless `CheckExtinguishDistance`; a firefighter in a turntable ladder's basket (`CanUseDLKCannon`) pushes `PushActionTurnBase` and `PushActionCannonExtinguish(target, 25, false)`. `Cool` takes a coolable object that does not burn and has active fire children and pushes `PushActionCool(target)` without an energy, or from a basket `PushActionCannonExtinguish(target, 100, true)`.
- Hydrants: 4,511 placed objects whose prototype path names a hydrant, all with flags 0; Data's `hydrant01.e4p` holds nothing that marks it. m01 holds 18, the nearest 1,003 units from its heap. No file gives an extinguisher's capacity, a hose's length or a hydrant's flow.
- Vehicle cannons: TLF, LPF and FLB extinguish as vehicles; the WAW's `WaterOn` and `WaterOff` are the police water cannon. Data's TLF unit is offered in missions 5 to 20 but 13, the tutorial and Deluxe mission 25, not in missions 1 to 4; mission 01 offers the RW with all six fire tools. So the reference scenario's extinguishing is a firefighter's extinguisher or hose, and no cannon is needed for it.

Host calls, callbacks and conditions about fire, calls per root:

- Starting and stopping: `GameObject::Burn` (25, 47, 5, 10, 0), `StopBurning` (2, 0, 1, 1, 0), `SetFireObjectBurning(name)` (2), and on fire children `GetFireChild(int|name)` (39, 3, 0, 6, 0), `GetNumFireChilds` (16, 2, 0, 11, 0), `FireObject::SetActive` (21), `SetTemperature` and `GetMaxMaterialTemperature` (8, 1, 0, 3, 0 each), `Restart` (1). Missions call `Burn` and then set the temperature to the maximum, so a fire started by `Burn` starts cool; mission 12 calls `Restart` on a fully burnt fire child before burning it again.
- Asking: `IsBurning` (29, 10, 17, 10, 4), `GetNumActiveFireChilds` (4, 2, 4, 4, 4; `Cool` takes an object that does not burn only if it is non-zero, so it counts fire children not switched off, not burning ones), `GetBurningStatus` (10, 0, 2, 2, 0), `IsBurningInside` and `IsBurningOutside` (for the basket), `Vehicle::IsDestroyed` (26, 75, 131, 59, 81), `GameObjectList::GetNumBurningObjects` (5, 5).
- Water: `PushActionExtinguish` (3, 3, 4, 4, 5), `PushActionCool` (3, 0, 4, 4, 4), `PushActionCannonExtinguish` (4, 2, 4, 4, 4), `IsHydrant` (2, 2, 9, 6, 2), `IsHydrantInUse` (3, 2, 4, 3, 2), `GetHydrant` (1, 6, 14, 11, 12), `GetFirehoseID` (34, 80, 177, 76, 92), `PushActionMoveWithHose`, `CheckExtinguishDistance`, `IsConnectorFree`, `IsUsingConnector`, `GetUsedConnectorPosition`.
- Persons: `Person::Injure(INJUREREASON_*)` (12, 12, 15, 23, 7), `Kill` (25, 13, 11, 10, 7), `SetResistance(INJUREREASON_*, value)` (5, 10, 10, 38, 10); LA's lamod01 injures four civilians by fire, MT's `EnterHouse` gives firefighters entering a burning house a fire resistance of 999 to 9,999 and its volunteer scripts 10,000,000. Data's `PushIgnoreEnergy` and `PopIgnoreEnergy` (4 and 5 calls).
- Callbacks: `bool OnStartBurning(GameObject*)` in 16 missions, `OnStopBurning` in 8, `OnExplode` in 14, `OnObjectFullburned` in 1. Mission 01's `OnStartBurning` plays its fire-control hint when the object named `HintBurner`, a tree 472 units from the heap, starts burning.
- Conditions: the manual's mission conditions `Burning Houses`, `Burnt Houses`, `Burning Objects`, `Burnt Objects` and `Burnt Vehicles` ("exploded vehicles"), read with `Mission::GetCounter` (223, 80, 0, 27, 0 calls). Mission 01 adds its extinguishing objective while any object but the barrel burns and fails on any burning house.

Injury from fire: persons' prototypes hold both a material and a list of 8 resistances, `Resistance/Type` with an index 0 to 7 (on all 194 of Data's persons). Index 1 is 3,000 on the 7 normal and ABC firefighters and 6,000 on the 3 masked ones, 0 elsewhere; 5 to 7 are 100,000 on the 3 ABC suits and 0 elsewhere. With the 8 `INJUREREASON_` names, index 1 fits fire and 5 to 7 the three contaminations. Nothing in the files gives how fast heat hurts a person.

Fires the installed content starts:

- At load, by the map: the 189 fire children above, in 11 Data and 4 LA maps and South Central's freeplay.
- By mission scripts: Data's missions 1 (the heap, when the collapse's debris pushes the burning barrel), 4, 6, 8, 9, 10, 12, 16, 18, 19, d01, d03 and the tutorial call `Burn` outside comments, and 2, 7 and 15 only in comments; LA's 16, lamod01, 03, 05 and 06; BH's fire alarm and power outage commands; MT's freeplay commands.
- By freeplay events, which the engine generates from `Specs/freeplayparameters.xml`: random fire, cigarette, arsonist (burns a house), gas explosion, short circuit (burns a house half the time), lightning strike, a civil car that explodes after 90 s on average, forest fire. This world has no freeplay generator (T09).

What this decides: a fire object is a prototype's fire child or a map's fire object, with its material and two radii; an object burns while any of its fire children burns; persons and vehicles receive heat at their origin by their prototype's material; the map's 1 1 entries start fires at load; `OF_COOLABLE` is 0x80; vehicles' energy comes from the map; the extinguisher and the hose, with hydrants, are the water the reference scenario needs.

**Item 4, Windows: materials, heat, cooling, damage and water.** `content::read_materials` and `content::fire_children` (`src/content/fire.*`) read the materials and a prototype's fire children; `read_e4m` returns the fire children the map sets burning, a vehicle's energy and its maximum, and a map fire object's two radii. Over the installed content nothing is rejected. `src/game/fire.cpp` holds the fire step; components and declarations are in `world.hpp`, the host calls in `session.cpp`. `ctest --preset native` passes; with both game variables set, 200 of 201 cases pass and the symbolic-link case skips.

The model, once a tick (`fire_step` states it in full):

- What burns. Each object whose prototype has fire children holds one fire object per child: its ID, its material (an index into the materials, none for `none` or a name no file defines), its offset from the object turned as the map placed it, its radii, and its state: energy gathered, temperature, milliseconds burnt, burning, out. An object burns while any of its fire objects does. The map's own fire objects are fire objects at their own place, after every object's. Persons and vehicles whose prototype names a material feel heat at their origin.
- Heat. A burning fire object gives its temperature a second: all of it within its inner radius, falling in a straight line to nothing at its outer radius, measured in x and y. Each fire object, person and vehicle sums the fires it feels, each counted only where its heat reaches the receiver's resistance; a fire object does not feel itself. Sources are taken as they stood before the step, so the update order changes no heat.
- Gathering and cooling. A fire object that does not burn adds what it receives to its energy; receiving nothing, it loses its material's cooling a second, down to 0; sprayed with water it receives nothing and loses its cooling and the water a second. At its material's combustion it ignites at temperature 0; with an explode material it explodes instead, traced (`explode ... the blast, force 2000.00 over 500.00, is not simulated`), and is out.
- Burning. The temperature rises by the material's maximum over its charge time a second, to the maximum (at once for a charge time of 0), unless water reaches it, which lowers it by the water a second; at 0 it is put out with no energy, keeping the time it burnt. After the material's burn time it is out for good: `GetBurningStatus` gives `OBS_FULLBURNED` once every fire object with a material is out and `OBS_HALFBURNED` once one has burnt half its time.
- Persons. A person feeling heat beyond its material's resistance is injured by fire if it was not (health 0, the map's drain or the traits dialog's 2 a second), and loses from its life a second the heat beyond its resistance from each fire it feels; at no life it is dead. Treatment, lifting and the rest of item 3 apply as to any injured person. A person in a vehicle feels nothing.
- Vehicles. A vehicle gathers and loses energy by its material as a fire object does; at its combustion it is destroyed, its energy 0, `IsDestroyed` true, traced, the explosion not simulated. Its energy is otherwise the map's, 5,000 on all but three placed vehicles, and a created vehicle's 5,000; heat does not lower it.
- Load and order. Fire objects the map sets burning ignite at load and the mission is not told they start. The step runs after actions advance and vehicles leave, and before triggers, timers and commands (session.cpp's order, step 1b): it sees where movers went and which sprays still run, and scripts at the same boundary read this tick's fire. Entities in spawn order, fire objects in their prototype's order, then the map's; the traces and the events follow it. After the step the mission hears, in that order, `OnStartBurning` and `OnStopBurning` for each object whose burning changed and `OnExplode` for each vehicle whose material exploded. A step with nothing burning, warm or sprayed since the last is skipped; a step skips fire objects outside the box the fires' outer radii cover.

Parameters and where they come from:

| Parameter | Value | From |
|---|---|---|
| Ignition, maximum temperature, burn time, charge time, cooling, resistance, explosion | each material's `combustion`, `maxtemp`, `burntime`, `chargetime`, `cooling`, `heatres`, `explode` | `Specs/materials.xml`, with the manual's meanings (inventory above) |
| Where a fire object is and how far its heat reaches | a fire child's position, `InnerRadius` and `OuterRadius`; a map fire object's position and radii | prototypes, maps; the manual: the outer radius is the range of the radiated energy, the core the hottest |
| A person's and a vehicle's material | the prototype's `Material` (`Person`, `EmPerson_*`, `Car`, `EmVehicle_*`) | prototypes |
| What burns at load | the map's fire child entries holding 1 1 | maps (inventory above) |
| Vehicle energy and its maximum | the vehicle record's two floats | maps |
| `OF_COOLABLE` | bit 0x80 | maps against prototypes (inventory above) |
| Water a second | the energy `PushActionExtinguish` is given: 12.5 for the extinguisher, 20 for the hose in Data's `Extinguish`; for `Cool`, which gives none, the same by tool | scripts; chosen for `Cool` |
| Heat with distance | linear from the inner to the outer radius, in x and y | chosen (probe 35); worked out by hand from the map, with distances in 3D no fire the heap on mission 01 sets would reach the tree the mission names `HintBurner`, 339 units up, which its `OnStartBurning` expects to burn; in x and y it does, at 92.250 |
| Resistance per fire, not to the sum | each fire counted where it alone reaches it | chosen (probe 35) |
| Starting temperature | 0, also for a fire the map sets burning | chosen (probe 35); missions follow `Burn` with `SetTemperature` to the maximum |
| Unit of heat, cooling, water | per second | chosen (probe 35) |
| Reach of water | extinguisher 400, hose 600 units in x and y | chosen (probe 35) |
| Where a person sprays from | the burning fire object of the target nearest it, half way between its radii (where a fire at its maximum is half as hot), at most 450 units | chosen (probe 35) |
| Life lost to fire | the heat beyond resistance, a second; the drain 2 once injured | chosen (probe 35); the drain is the traits dialog's default |
| Hydrant | an object whose prototype path names one | chosen (probe 35) |

Water and hoses. `PushActionExtinguish` and `PushActionCool` from a person queue a spray of their object; a vehicle's cannon fails the call as not implemented. A spray starts while one of its object's fire objects within the tool's reach of the person burns (extinguish), or while the object does not burn and one can still burn (cool), and only with an extinguisher or a hose joined to a hydrant; it ends, traced, when nothing within reach burns, when the object burns (cool), the object goes or the tool does. The hose's use on a hydrant joins it after the command's time (1 s in Data's `AttachFireHose`), and on the hydrant it is joined to takes it off (10 s in `RemoveFirehose`); both then give `GetFirehoseID` the same number. Putting the hose away, or deleting either end, takes it off. No file gives an extinguisher's capacity, a hose's length or a hydrant's flow, so none runs out and a hose has no length.

Host calls registered: `GameObject::IsBurning`, `Burn` (every fire object that can burn, at temperature 0; traced when nothing can), `StopBurning`, `GetNumFireChilds`, `GetNumActiveFireChilds` (fire objects with a material not out), `GetBurningStatus` with `OBS_HALFBURNED` 1 and `OBS_FULLBURNED` 2, this host's own values; `IsHydrant`, `IsHydrantInUse`, `GetHydrant`, `PushActionExtinguish`, `PushActionCool`, `PushActionTurnTo(int, Vector)`, `PushActionMoveWithHose` (a move), `PushActionUseEquipment` for a hose on a hydrant; target points `TARGET_EXTINGUISH_PERSON`, `TARGET_EXTINGUISH`, `TARGET_ENGINE_EXTINGUISH` (where to spray from), `TARGET_FLAME_EFFECT`, `TARGET_ENGINE` (the flame) and `TARGET_FREE_CONNECTOR`, `TARGET_FIREHOSE_HOOKUP` (beside a hydrant); `IsCurrentAction` names `EActionExtinguish` and `EActionCool`. Made real: `Vehicle::IsDestroyed`, `GetEnergy`, `GetMaxEnergy`, `GameObject::GetFirehoseID`, `IsFlagSet(OF_COOLABLE)`. Answers about systems the world lacks, added: `GetParentHouseID` -1 (no object is in an open house) and `Person::CanUseDLKCannon` false (no turntable ladder basket), which Data's `Extinguish` and `Cool` ask of every person. The capture writes each fire object that is not cold, a vehicle's energy where it differs from its maximum or the vehicle is destroyed, the heat a vehicle has gathered, hoses, and the new actions; floats after `energy`, `max` and `temperature` compare within the tolerance. `openem4 --run` gains `--burn <s> <object>`, which sets an object burning as `Burn` does, and prints the fire steps' cost.

The item's comparisons, as tests on authored maps (materials, prototypes and scripts written for them), each the same in 17 runs: serially with ticks back to back, and on 0, 1, 2 and 16 workers, each back to back, at 60 frames a second, at 144 frames a second at game speed 2 and at irregular frames. A brazier (combustion 1, maximum 200, charge 0, burn time 1,000, resistance 99,999 so that it burns only when lit, radii 100 and 300) lit at 1 s gives heat from 1.100.

Continuous against intermittent heating, damp and dry wood (combustion 3,000, maximum 150, charge 10, burn time 60, cooling 100 and 0, radii 50 and 250) 150 units on either side of the brazier, 300 apart, each feeling three quarters of its 200:

| Heating | Water | Damp wood | Dry wood |
|---|---|---|---|
| Continuous, 20 s (lit 1.000 to 21.050) | none | ignites 21.050 | ignites 21.050 |
| Four bursts of 5 s with 5 s pauses, 20 s in all (lit 1.000, 11.000, 21.000, 31.000, each for 5.05 s) | none | never: loses 500 in each pause, ends at 1,500 | ignites 36.050, the last step of the fourth burst |
| Continuous | a firefighter cooling each from 300 units, from 0.600 | never | never |
| Bursts | the same | never | never |

The row, brazier at x 0, straw (combustion 500, maximum 300, charge 20, burn time 40, cooling 20) at 200, a shed of a straw and an oak (combustion 4,000, maximum 400, charge 30, burn time 90, cooling 10, resistance 40) fire child 120 apart at 450, dry wood at 720, slate (never burns) at 900, damp wood at 1,050 and dry wood at 1,500, to 200 s:

| Object | Ignites | Out | Outcome |
|---|---|---|---|
| Straw | 6.050 | 46.050 | burnt |
| Shed, straw end | 21.000 | 61.000 | burnt |
| Shed, oak end | 51.450 | 141.450 | burnt; the shed fully burnt |
| Dry wood at 720 | 98.000 | 158.000 | burnt |
| Slate, damp wood, dry wood at 1,500 | never | | untouched |

Other tests: straw lit at 4.400 by 150 a second; oak 200 from it never reaching its resistance for long enough; a bystander 78 from the brazier injured at 1.100 and dead at 20.250; a tanker 250 away, feeling 50, its resistance, destroyed at 51.050 with `OnExplode`; `OnStartBurning` and `OnStopBurning`; `GetBurningStatus`, `GetNumFireChilds`, `GetNumActiveFireChilds`, `IsDestroyed` and the energies read by a script; a firefighter walking to the spraying point, turning to the flame and putting the straw out at 41.650, the brazier lighting it again at 45.000, and the same firefighter ordered away half-way leaving it to burn out at 44.400; a hose refused before it is joined, joined at 6.100, putting the straw out and coming off when the hydrant is deleted; a fire the map sets burning, unheard by the mission; a burning object deleted, after which its neighbour keeps the 990 it had gathered and never ignites; a callback that lit a fire and then failed, undone to the byte. They take 1.4 s of the suite's 18.3 s without the game; with the game variables set, a test runs the extinguisher and hose steps on mission 01 through Data's commands (3.6 s).

Installed content, Windows, `openem4 --run` with the default 15 workers, unframed:

- Mission 01's heap, Data, `--burn 1 Heap --move 1 worker01 -1600 1430 --for 300`. The barrel burns from load at 100. The heap (heapm01: combustion 10,000,000, so heat never lights it; maximum 300, charge 45 s, burn time 180 s) lit at 1.000 lights the small tree 107 units away at 25.550, a portable toilet at 40.650, plastic barrels at 42.650, 69.150, 70.650, 93.550 and 110.750, a bush at 46.450, a bench at 52.050, `HintBurner` at 92.250, more bushes at 94.950 and 108.350 to 108.700, two electrical boxes at 116.050 and 117.700, a bench at 120.900 and litter bins at 137.150 and 170.450: 22 ignitions. The heap burns out at 181.000 and 18 others by 300 s. worker01, 70 units from the heap's fire, feels its heat beyond 290 once it passes that at 44.600 and dies at 134.100; worker02 at 179 units feels at most 243 and is not hurt. Money stays 7,500. Digest `0459799e0b88e5d2`, 154,754 bytes.
- The same heap with an RW called, Data: `--burn 1 Heap --call 1 RW -1350 1250 --issue 40 EmptyCar RW RW --issue 42 GetExtinguisher FIREFIGHTER RW --issue 50 Extinguish FIREFIGHTER Heap --for 120`. Money 7,500 → 5,975 (1,500, firefighter 25). The firefighter gets the extinguisher at 48.950, walks to the spraying point by 68.100 and puts the heap out at 92.050, 24 s at 12.5 a second; by then the tree it lit burns, and lights `HintBurner` at 92.250. Digest `c339101e81be2cd0`.
- With the hose: `--issue 42 GetFirehose FIREFIGHTER RW --issue 52 AttachFireHose FIREFIGHTER #3475 --issue 75 Extinguish FIREFIGHTER Heap --issue 120 RemoveFirehose FIREFIGHTER FIREFIGHTER --for 160`: the hose is joined to hydrant #3475, 1,003 units from the heap, at 67.450, the heap is out at 97.600 after 15 s at 20 a second, and the hose comes off at 137.600. Digest `e0146bb787a89783`.
- Every step after the call ran through installed Data commands: `EmptyCar`, `GetExtinguisher`, `GetFirehose`, `AttachFireHose`, `Extinguish`, `RemoveFirehose`, each callback to the end. Only the call and the fire are the harness's.
- Data's freeplay map, a row house set alight, `--burn 1 #18895 --for 600`: 118 ignitions in 600 s (49 wooden objects, 34 bushes and hedges, 19 trees, 11 plastic, 5 row houses: #18897 at 67.300, #18893 at 67.400, #18899 at 112.000, #18891 at 115.100), 116 burnt out by 600 s, three parked cars destroyed at 140.450, 216.650 and 265.800. Digest `9b5677abe4d75fc6`.
- LA's lamod06 without its mission, `--for 300`: the map sets 90 fire children burning; 738 ignitions in 300 s, 526 of the `Forest` material and 207 large trees, up to 645 fire objects burning at once.

Costs, the fire step against the rest of the tick (Windows, 16 hardware threads, Release, measured inside `--run`):

| Run | Fire objects burning at most | Fire step mean / worst | Rest of the tick mean / worst |
|---|---:|---|---|
| LA freeplay, nothing burns, 300 s, three runs | 0 | 0.00033 / 0.042 ms | 1.89 to 2.00 / 6.1 to 17.7 ms; the previous revision, two runs, 1.98 and 2.19 / 6.4 and 75.1 ms |
| Mission 01, the barrel alone, 120 s | 1 | 0.047 / 0.35 ms | 0.17 / 0.68 ms |
| Mission 01, the heap, 300 s | 22 | 0.050 / 0.40 ms | 0.17 / 0.97 ms |
| Data freeplay, a row house, 600 s | 89 | 0.32 / 7.3 ms | 2.6 / 24 ms |
| lamod06's forest, 300 s | 645 | 0.49 / 2.8 ms | 1.1 / 5.9 ms |

The bounding box round the fires took the row-house run from 0.52 to 0.35 ms a tick (0.32 on the idle machine), the digest unchanged. Heat is summed source by source over the receivers inside the box; with 645 sources burning it stays under 1% of a 50 ms tick on average. A grid of sources would be the next step if a larger fire needs it.

Digests at revision `639718b`, each scenario unframed and at 30, 60, 144 and irregular frames at speeds 1 and 2, serially and on 1, 2 and 16 workers, and with the default worker count: 37 byte-identical outputs a scenario, the route, collision and fire cost lines left out.

| Scenario | Orders | Digest before | Digest | Capture bytes |
|---|---|---|---|---:|
| Base `MoveTo` | as in T07 | `004db8379b09d169` | `3dabc9cc79bc524d` | 153,253 |
| Interrupted | as in T07 | `07100ea042203dce` | `ac83fd4052f247a2` | 153,253 |
| LA Mod first | as in T07 | `c2af7536ff55a902` | `727715ae8d51cc56` | 264,895 |
| Data on a vehicle | as in T07 | `476f3fc298f90d0c` | `9302b04660306d7e` | 153,962 |
| LA on a vehicle | as in T07 | `80f2eda1dd4c06e4` | `02dd44790db87cbe` | 265,604 |
| Mission 01 | as in T07 | `c427cf2ab48305eb` | `c2f50f59c760955e` | 154,752 |
| Mission 01 triggers | as in T07 | `217f45f0fe3b5fe7` | `4f8dcc7f7dbb88d5` | 154,768 |
| m01 by street | as in item 1 | `4e2f06cf96cada46` | `971887047b0b6712` | 153,252 |
| LA freeplay by street | as in item 1 | `32d10c757de623e8` | `004261997a0c3a12` | 943,049 |
| LA freeplay paths | as in item 1 | `45a524bafebc4770` | `f9437f2a7be5a844` | 950,908 |
| m01 person round buildings | as in item 1 | `aa07c8567ed7c719` | `bd3029904fb64432` | 153,251 |
| LA freeplay person round buildings | as in item 1 | `38831c1ce6f58f6f` | `ace4ec4f3f5dabeb` | 940,509 |
| Mission 01 triggers by shape | as in item 2 | `217f45f0fe3b5fe7` | `4f8dcc7f7dbb88d5` | 154,768 |
| m01 lorry by `MoveTo` | as in item 3 (a) | `48c98b530acf7c3a` | `0e2cadaf37d6d1b6` | 153,252 |
| LA freeplay car by `MoveTo` | as in item 3 (a) | `793714bfb3b88211` | `adfb28b8b44db3b5` | 941,196 |
| LA freeplay person by `MoveTo` | as in item 3 (a) | `486c5fb00f70756b` | `5b0581499d4f9677` | 940,509 |
| Tutorial crew | as in item 3 (a) | `d49e3ab3bf3a7943` | `d49e3ab3bf3a7943` | 458,386 |
| Tutorial `EnterCar`, Data | as in item 3 (a) | `c2f7bafabf6b6b52` | `c2f7bafabf6b6b52` | 348,105 |
| m01 dispatch | as in item 3 (b) | `f88e3b465dae3902` | `564d1873f9b31e5a` | 155,360 |
| Data freeplay dispatch | as in item 3 (b) | `1447c6b69da8a2f8` | `1447c6b69da8a2f8` | 888,447 |
| LA freeplay dispatch | as in item 3 (b) | `2281675a0ee2991d` | `5b9e5fb8e6c636e7` | 943,797 |
| m15 medical handoff | as in item 3 (c) | `391c7df289c89b7d` | `5905e78455f573fe` | 332,883 |
| m03 arrest and transport | as in item 3 (c) | `98bcd366d1dff662` | `98bcd366d1dff662` | 331,980 |
| Data freeplay rescue | as in item 3 (c) | `dfc98b3485be4f34` | `dfc98b3485be4f34` | 876,264 |
| m01 heap fire and worker01 | `mod:Maps/m01.e4m`, Data, `--burn 1 Heap --move 1 worker01 -1600 1430 --for 300` | | `0459799e0b88e5d2` | 154,754 |
| m01 heap, extinguisher | as above | | `c339101e81be2cd0` | 155,483 |
| m01 heap, hose | as above | | `e0146bb787a89783` | 155,558 |
| Data freeplay row house fire | `mod:Maps/freeplay.e4m`, Data, `--burn 1 #18895 --for 600` | | `9b5677abe4d75fc6` | 865,325 |
| lamod06 forest fire | `mod:Maps/lamod06.e4m`, LA Mod and Data, `--for 300` | | `5f28d662ceabeb84` | 900,610 |

Why each changed, from a build of the previous revision, `4f8030d`, which gives item 3 (c)'s digests again, run serially and unframed through a throwaway harness that writes the trace and the capture, compared line by line:

- Every trace gains the load line `fire: 151 materials; ... fire objects on ... objects, ... burning; ... fire objects of the map`. With it alone, the traces of the tutorial, Data freeplay and m03 scenarios are the previous ones and their captures are byte for byte the same: nothing burns there and every vehicle holds 5,000 of 5,000, so their digests stay.
- The 12 scenarios on mission 01's map also gain `ignite #96307 'Barrel' fire 3941 (Barrel2_M01): the map`, and the four that load its mission no longer list `OnStartBurning` among the callbacks this world does not call. Each capture gains one line, the barrel's fire state (69 bytes; 68 in mission 01's at 5 s and 70 in the dispatch's at 110 s, as its burnt time has fewer or more digits). The barrel's heat reaches 37 units and touches nothing, so no other line changes.
- The 6 on LA freeplay gain on one entity line the energy of the event wreck `ccard_12`, 200 of 5,000 (29 bytes).
- m15: the map sets 8 fire children burning, castle_west's three among them; by 210 s 41 more ignite by heat and 5 burn out. Mission 15's `OnStartBurning` now runs for each object that starts burning and stops at the unregistered `GameObject::GetFireChild(int)`, undone with 0 changes, as its `Start` already stopped at `PersonList(name)`. No person feels heat beyond its resistance, and every line of the medical handoff is as before. The capture gains 3,528 bytes of fire and heat lines.
- The `T07 digests` line is unchanged: `trace 6ae3c6dbdb52df28, capture at 6 s 35bbab98b710b6d0, at 12 s 47b1a62e2434ca37`.

Missions that depend on fire, Data and LA, each loaded with its map for 10 s; the first error now:

| Mission | Burning at load | First stop |
|---|---:|---|
| Data 1 | 1 | `Game::CreateAreaLightsAroundTrigger`, `Start`'s first statement, as before |
| Data 2 | 4, 16 ignitions in 10 s | `Game::GetGameObjects()` |
| Data 4, 18, d03 | 0, 0, 7 | the mission object does not construct: `FireObject` is not registered |
| Data 6, 15, 16; LA 16 | 0, 8, 9, 9 | `PersonList(name)` |
| Data 7, 8, 10, 11, 12, 20; LA lamod10 | 15, 0, 5, 8, 5, 8; 6 | `System::Log` |
| Data 9 | 0 | `Mission09::Start` does not parse, as before |
| Data 19 | 5 | `Game::GetGameObjects(name)` |
| Data d01 | 0 | a `const char*` passed as `char`, as before |
| Data tutorial | 0 | `ScriptInterface::EnableTutorialMode` |
| LA lamod01, 03, 04, 05, 06 | 0, 0, 5, 5, 90 | `Game::GetGameObjects()` |

None of them reaches the code that starts or fights its fires. Where a mission is loaded and something starts burning, as on m15, its `OnStartBurning` now runs: mission 15's stops at `GameObject::GetFireChild(int)` and is undone. Mission 01's `OnStartBurning` would stop at `GameObject::HasName`. On m11 and lamod10 the map sets three fire children of a shop burning whose material is `none`; they are traced and do not burn.

Chosen without evidence, each marked in the code; probes 35 and 36 added to [inventory section 8](OpenEM4-Script-Inventory.md):

- The law of heat with distance, in x and y; resistance per fire; the units of heat, cooling and water per second; ignition at temperature 0, also for what the map sets burning; the charge as a straight line; the burn time exact, though the manual calls it an average, as the world has no random generator (probe 35).
- Water: what it does to a burning fire object (lowers its temperature, stops its charge) and to one that does not burn (blocks heat, adds to cooling); the reach of each tool; the spraying point; water for `Cool` by tool; no supply running out and no hose length; a cannon not implemented (probe 35).
- Persons: injured at the first heat beyond resistance, losing that heat from life a second, the drain 2; the prototype's fire resistance (`Resistance` index 1) not used, though scripts change it with `SetResistance` (probe 35).
- Vehicles: destroyed at combustion with energy 0, energy not otherwise lowered by heat, no explosion; created vehicles at 5,000 (probe 35).
- `GetBurningStatus`'s half and full; `GetNumActiveFireChilds` counting fire objects that can still burn; hydrants by name; the map's 1 1 read from the first byte; fires the map sets burning not reported; the callbacks' results ignored; the fire step's place in the boundary (probe 35).
- `GetParentHouseID` and `CanUseDLKCannon` answering for systems the world lacks.

Answers about systems the world still lacks: from part (a) `IsContaminated`, `IsPulling`, `IsBlueLightEnabled`, `IsLightOn` and the three `Input` keys; from part (b) `IsInstalled` and `IsDecontaminating`; from part (c) `IsRescueDog`, `GetEnteredHouseID`, `IsPhysicsSimulationEnabled`, `IsInsideWater` (water bodies, not extinguishing water) and `IsCommandEnabled`; and from this item `GetParentHouseID` and `CanUseDLKCannon`. `IsDestroyed`, `GetEnergy`, `GetMaxEnergy` and `GetFirehoseID` are now real.

Corrected earlier statements: part (a)'s "`GetEnergy` and `GetMaxEnergy` 1000 (the editor's default)" (the maps hold 5,000); part (c)'s closing paragraph's "`OF_COOLABLE` ... no established bit" (0x80; the scripts name no flag for burning or destroyed); item 2's list of what mission 01's collapse needs, of which `IsBurning` and `Burn` are now registered; T04's table, where fire objects now also return their radii. Each is marked where it stands, and the format inventory says what the prototype reader now reads.

Not done:

- The comparison with the original: probes 35 and 36.
- Explosions and their blast, contamination, smoke as a hazard, debris, the collapse in mission 01, rendering of fire and smoke.
- `FireObject` and `FireObjectList` (`GetFireChild`, `SetActive`, `SetTemperature`, `GetMaxMaterialTemperature`, `Restart`), `SetFireObjectBurning`, `Mission::GetCounter` with the burning counters, `Explode`, `Destroy`, `Damage`, `SetEnergy`, `Person::Injure`, `SetResistance`, `IsBurningInside`, `IsBurningOutside`, `GameObjectList::GetNumBurningObjects`, `IsBurningObjectInVirtualObject`, and `OnObjectFullburned`.
- Vehicles' cannons (`PushActionCannonExtinguish`, `PushActionTurnBase`, `CheckExtinguishDistance`), the turntable ladder's basket, the GTF as a hose's water source (`IsConnectorFree`, `PushActionCheckFreeConnector`, `IsUsingConnector`, `GetUsedConnectorPosition`), the fire boat.
- The map's fire objects are read and burn by heat, but no host call reaches them, and none is set burning in the files.
- Fire children of a vehicle keep the offset its placement gave them when it turns.
- macOS: the hosted run has to build these commits and pass. The fire arithmetic is double, one operation a statement, and `sqrt`, which IEEE rounds exactly; no trace has been compared between platforms.

The T08 checkbox stays open.

**T08 as a whole.** Every item is implemented on Windows from the installed files, the editor's dialogs and manual, the player manual and the installed scripts, with each choice the files leave open marked in the code and named by a probe in [inventory section 8](OpenEM4-Script-Inventory.md). No box is ticked: each needs observations of the original, which needs the running game, and the macOS build of every item has still to pass the hosted run.

- Item 1, navigation. Implemented: streets joined into networks with a lane each way at the stored offsets and routes by travel time; paths with their four modes, `Delete at end` and lane offsets; virtual objects with the terrain rules of `Specs/terrain.xml`, their heights, and `SetVirtualObjectTerrain` and `SetTerrain`; walkable meshes from Recast & Detour for persons and for vehicles off the streets, round the prototypes' router boxes. Evidence: counts over the 54 maps (a single network on 49 of 49 maps with land streets; path, spawn, entry and waiting fields), and checks of the meshes against path samples, placed persons and vehicles, houses and lanes. Not implemented: spawning (its interval, variance, probability and enabled byte are not established and the world has no random generator), entry and exit points beyond calling units, waiting and stopping points, helicopters' routes. Needed from the original: probes 18 to 26: a car routed across authored junctions with gaps of 20, 50 and 150 units, across a crossing and under an overpass, the lane it takes at corners; terrain where no area lies, where areas overlap and under bridge decks; a forward path with `Delete at end` cleared, a timed walk and drive along a path of known length, a car on a path ordered elsewhere, a traffic light; a station gate opened by its command; persons through gaps of 40, 60 and 80 units, up slopes, to unreachable targets; vehicles parked behind buildings ordered onto the street. Each probe logs positions every 50 ms from a mission timer.
- Item 2, physical interaction. Implemented: a Jolt world of the prototypes' physics boxes and of persons and vehicles, a sweep that holds a mover 20 units short of another in its way with rules for rings and standing movers, and a trigger test by shape beside the origin test. Evidence: the physics objects and router entries of 11,802 prototypes, the installed `OnCheckMoveCollision` definitions (halt and continue by default), the trigger dialog's kinds. Not implemented: rigid bodies, falling debris, towing and other moving attachments but occupants and carried persons. Needed from the original: probe 27 (a car driven toward a parked car of another length, persons head-on and crossing, logged by `OnCheckMoveCollision` and positions every 50 ms: who halts for whom, the gap between bumpers, whether a car's shape is its boxes), probe 29 (a towed car, a carried patient, a basket and a passenger logged every 50 ms against what carries them), probe 17 (a person and a car crossing a square trigger's edge, the position at `OnTrigger`), probe 28 (mission 01's collapse logged from 21 s).
- Item 3, units, roles and equipment. Implemented and run through installed Data commands: selection, calling units from the unit files with their cost, entry, run-in and return, cancellation at each stage, getting in and out with seats and doors, person types, roles, object flags, equipment from vehicles, injury, treatment, carrying, loading, arrest and the shears; the medical handoff on m15, the arrest on m03 and the rescue on Data's freeplay map complete, each with state and money before and after an interruption. Evidence: the five roots' unit files and specs, the maps' person and object records, the scripts' calls, the player and LA Mod manuals. Needed from the original: probe 30 (seats, doors, entering and leaving, and `GetPersonType` and `IsParamedicTeam` of each squad prototype), probe 31 (the budget before and after a call, the travel time, the entry used, the run-in, what a return refunds, cancelling), probe 32 (each traits box set alone and saved, which names the flag bits not established, and fetching and cutting logged every 50 ms), probe 33 (life, health and drain logged through injury and treatment, which give their units), probe 34 (lifting, loading and arresting timed, and a holder deleted).
- Item 4, fire. Implemented: materials, fire objects with their radii, heat with distance, gathering, cooling, ignition, charge, burning out, damage to persons and destruction of vehicles, water from an extinguisher and from a hose joined to a hydrant, through Data's installed `GetExtinguisher`, `GetFirehose`, `AttachFireHose`, `Extinguish` and `RemoveFirehose`; fires the map sets burning; the comparisons of continuous and intermittent heating with and without water and a row's ignition order, the same at any speed, frame rate and worker count. Evidence: the materials files and the editor manual's section 20, the 2,389 fire children, the maps' fire child entries and vehicle energy, the commands' energies. Needed from the original: probe 35 (one parameter at a time: the law of heat with distance and height, resistance per fire or summed, what cooling does, the starting temperature, the units of heat, burn time and water, the water's reach, how persons are hurt and vehicles destroyed, which byte marks a fire burning at load, what makes a hydrant) and probe 36 (the item's comparison scenes rebuilt in a probe mod and timed at game speeds 1 and 2 against this implementation's table: both woods at 21.050 under continuous heat, dry wood alone at 36.050 in bursts, neither with water, and the row's order and ticks).

- [ ] Load authored civilian paths, emergency streets, spawns, virtual objects and access rules. Verify one-way endpoint deletion, looping, blocked streets, intersections, station aprons and class-specific access. Combine Recast & Detour walkable navigation with EM4 road routing.
- [ ] Integrate Jolt where physical interaction affects supported scenarios. Compare obstacle contact, vehicle stopping position, moving attachments and collision-trigger timing to the reference.
- [ ] Implement selection, dispatch, personnel roles, equipment, vehicle entry/exit and occupancy. Complete a rescue, a medical handoff and a police arrest/transport. Record state and costs before and after cancellation.
- [ ] Implement fire material parameters, heat transfer, cooling, damage and extinguishing. Compare intermittent heating and continuous exposure, with and without water. Check ignition order, outcome and timing independently of smoke rendering.

## T09. Deliver playable missions and freeplay · Spec sections 4–5, 8–10

Requires T05–T08.

- [ ] Connect mission triggers, objectives, budgets, timers, scoring, success/failure and transitions. Complete a reference mission and deliberately fail it. Compare event order and final score.
- [ ] Implement freeplay generation, incident resolution and progression. Compare repeated runs when original RNG seeds are unavailable. Check simultaneous incidents and offscreen actors over a long session.
- [ ] Implement the player HUD, camera, picking, keyboard/mouse commands, locale text, fonts and cutscenes. Match selection and input after a resize, fullscreen change or switch between monitors of different scale.
- [ ] Integrate miniaudio for speech, sirens, effects and streamed music. Verify loop lifetime, attenuation, device changes and localized speech against game events.
- [ ] Save and restore a world mid-action with script globals, RNG state, occupants, timers and queues. Compare resumed and uninterrupted outcomes. Write native saves atomically outside the install. Track legacy save import separately until its format and behaviour are known.

## T10. Support installation, profiles and representative mods · Spec sections 3–6, 13, 15

- [ ] Implement first-run discovery and manual selection, edition/language validation, profile switching and per-user settings, logs, caches and saves. Try a missing file, unsupported edition, read-only folder and a lawful data tree transferred to macOS.
- [ ] Key generated assets by source/dependency digests, importer version, options and target representation. Verify invalidation on mod override, bounded eviction and recovery from interrupted or concurrent writes.
- [ ] Support required mod packages and extracted trees within the resolver's safety rules. Distinguish installers from runtime hooks. Reject unsupported native dependencies with an actionable diagnostic.
- [ ] Expand the compatibility matrix across claimed editions, locales, campaign missions, Deluxe bonus missions and freeplay on both platforms. Exercise LA station dispatch, interrupted orders and patient transport. Use Beaverhead for a larger local content set. Record exactly which version and scenario passed.

## T11. Measure and improve sustained performance · Spec sections 3, 7, 10–12, 14

Instrumentation begins with T02. Speedup comparisons require the matched T03 and T09 scenarios.

- [ ] Capture CPU and worker timings with Tracy, GPU passes with PIX and Xcode Metal tools, and gameplay correctness from replay. Report median/p95/p99 frame time, tick debt, routing latency, draws, load time and memory. Measure profiling overhead.
- [ ] Follow measured bottlenecks. Compare spatial indexing, batching, SIMD or asynchronous queries against serial behaviour. Compare instancing, culling, upload scheduling and shader caching at identical resolution, scene composition and blend order.
- [ ] Measure resident assets, transient allocations, GPU budgets, cache growth and reload cycles. Separate discrete VRAM from system memory and avoid double-counting unified memory. Repeat until the world returns to a consistent idle state after each unload.
- [ ] Measure cold/warm runs, uncapped and capped presentation, idle power and sustained sessions on the fanless Air. Compare burst versus warmed-up results. Publish raw measurements and variability, including regressions; derive thresholds from repeatable hardware results.

## T12. Complete tools and settle optional compatibility claims · Spec sections 5, 9, 13–14

- [ ] Build Dear ImGui inspectors for entities, resource resolution, scripts, actions and navigation. Ensure the inspector reads consistent world state and can identify which profile supplied a selected asset.
- [ ] Build native authoring tools against the same readers, simulation and renderer. Edit a user-owned map or prototype in a separate workspace, reopen it and compare semantics. Claim original-editor round-trip support only for formats and fields preserved on export.
- [ ] For desired native multiplayer, characterize discovery, ordering and sync with consenting peers. If included in the supported product, exercise a complete co-op session across Windows and macOS with content-version mismatch, disconnect and divergent state handling.
- [ ] Decide legacy save interchange and original-client multiplayer independently. Record evidence, applicable rights, support status and limitations for each. An untested or deferred capability stays visible in the compatibility matrix.

## T13. Qualify distribution and close the research · Spec sections 1–5, 12–17

- [ ] Confirm the project name, licence and contributor provenance. Inventory shipped components, notices and corresponding-source obligations. Inspect final packages for game data, personal paths, secrets and restricted fixtures.
- [ ] Build native Windows packages and macOS app bundles through CI. Verify signing/notarization as applicable, clean installation, update, rollback and uninstall with user saves intact. Check optional crash reporting and consent. Keep symbols matched to build IDs.
- [ ] Prepare native nightly builds with revision, supported scope and known limitations. Verify physical GPU, input, long-session behaviour and performance on the declared minimum configurations. Record hardware still unqualified.
- [ ] Reconcile every claim in the spec and research brief with evidence. For each outstanding question, record the source or experiment, observed result, affected edition, confidence and consequence. A failed hypothesis is a valid research outcome. An unsupported required behaviour remains open implementation work.
- [ ] Complete release review against the declared platform, edition, mission, freeplay and mod matrix. Publish reproducible benchmark results, troubleshooting and precise exclusions with the release. Expand support only when the corresponding evidence exists.

**Research completion:** each material question has a cited or repeatable answer, or a documented limit explaining which claim cannot be made. **Product completion:** each required behaviour in the declared scope runs on both native targets, with compatibility results, performance measurements and distributable packages to support that claim.
