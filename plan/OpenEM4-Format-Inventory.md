# Installed format inventory

T04, 30 November 2026 · Steam Deluxe, English · Supplemental evidence for T04 in [the task list](TASKS.md)

## What was inspected and how

Five content roots: Data and the mods Los Angeles Mod v2.1 (LA), Beaverhead County Modification V1.5 (BH), Montana Mod 2.5 Public (MT) and LA - South Central (SC). LA - South Central - Copy is left out, here and in T04.

- Every regular file was grouped by lower-case extension. Its size and first 256 bytes were recorded and classified by magic number, byte-order mark and first XML element. Files starting with the packed container signature were inflated and their payload classified the same way.
- The repository's readers ran over every `.e4p`, `.v3o` and `.dds` through a scratch program linked against `openem4_content`.
- Throwaway Python scripts tallied V3O records, the E4P element and attribute vocabulary and the VMO layout, and checked the relations reported below. Scripts and outputs stay under `build/t04-formats`. Nothing from the installation was copied into the repository.

Not done: comparing editor output after changing one property at a time. That needs the running editor; the fields it would settle are listed at the end.

## Files by extension

| Extension | Data | LA | BH | MT | SC | Total | Sizes |
|---|---:|---:|---:|---:|---:|---:|---|
| `.dds` | 4,809 | 1,835 | 4,019 | 1,736 | 2,808 | 15,207 | 0 B–16 MB |
| `.e4p` | 4,295 | 818 | 2,659 | 1,413 | 2,619 | 11,804 | 1.1–395 KB |
| `.v3o` | 3,866 | 800 | 2,878 | 1,312 | 2,492 | 11,348 | 236 B–11.7 MB |
| `.png` | | 3 | 2,249 | 785 | 1,817 | 4,854 | 119 B–9.8 MB |
| `.wav` | 1,083 | 122 | 618 | 213 | 167 | 2,203 | 46 B–227 MB |
| `.xml` | 484 | 242 | 534 | 199 | 473 | 1,932 | 44 B–180 KB |
| `.jpg`, `.jpeg` | 1 | | 593 | 90 | 521 | 1,205 | 1 KB–9.4 MB |
| `.smu` | 635 | 28 | 135 | 69 | 45 | 912 | 0 B–33 KB |
| `.script` | 134 | 117 | 154 | 116 | 110 | 631 | 314 B–179 KB |
| `.vmo` | 178 | 54 | 100 | 54 | 130 | 516 | 863 B–3.9 MB |
| `.mpg` | 361 | | | | | 361 | 96 KB–31 MB |
| `.tga` | 203 | 1 | 46 | 6 | 51 | 307 | 48 B–12 MB |
| `.e4m` | 29 | 18 | 3 | 2 | 3 | 55 | 514 KB–6.4 MB |
| `.txt` | 1 | 6 | 15 | 4 | 18 | 44 | 0 B–5.5 KB |
| `.eft` | 29 | 6 | 2 | 1 | 2 | 40 | 129 KB–32 MB |
| `.bmp` | 1 | | 14 | | 23 | 38 | 70 B–4 MB |
| `.ogg` | 31 | | | 6 | | 37 | 371 KB–5 MB |
| `.pscript` | 24 | 11 | | 1 | | 36 | 866 B–27 KB |
| `.def` | 22 | | | | | 22 | 1.2–1.9 KB |
| `.tex` | 4 | | | | | 4 | 67 B–514 KB |
| `.xff` | 4 | | | | | 4 | 131 KB |
| `.info`, `.ico`, `.key` | 1 | 3 | 3 | 2 | 3 | 12 | 4 B–192 KB |
| Others in Data | 14 | | | | | 14 | |
| Others in mods | | | | 1 | 3 | 4 | |
| Authoring leftovers | | 2 | 107 | 3 | 73 | 185 | |
| All files | 16,209 | 4,066 | 14,129 | 6,013 | 11,358 | 51,775 | |

Others in Data: `shader.vsf` and `basedata/dynlight.vsf`, `basedata/allyouneed.vfn`, `Maps/empty.lit`, `Maps/empty.v3d`, `Save/score.sav`, `Save/reserved_for_savegames`, `UpdateNotify` and six speech files (`.cfg` ×2, `.dct`, `.htk`, `.list`, `.mmf`). Others in mods: MT's `savegame00.e4s` and SC's three misnamed prototypes. Authoring leftovers are `.blend`, `.blend1`, `.psd`, `.pdn`, `.obj`, `.mtl`, `.3ds`, `.z3d`, `.bak`, `.webp`, `.pdf`, `.bat`, `.json`, `Thumbs.db` and `.DS_Store` files.

### Files that are another format

| Under | Is | Count |
|---|---|---:|
| `.dds` | DDS inside the packed container | 755 (LA 417, BH 45, MT 2, SC 291) |
| `.dds` | empty | 3 (BH, MT, SC: one `brake3.dds`) |
| `.v3o` | DDS inside the packed container | 6 (BH 3, SC 3) |
| `.v3o` | DDS | 1 (BH) |
| `.v3o` | V3O text whose first 8 bytes are not text, where `[VNUM=1.` belongs | 2 (one `impala01.v3o` in BH and SC) |
| `.png` | PNG inside the packed container | 4 (BH 1, SC 3) |
| `.e4p` | UTF-16 XML `<Prototype>` | 2 (Data: PersonPhysics, PersonChildPhysics) |
| `.ico` | DDS, uncompressed | 1 (BH) |
| `.icestatione4p`, `.policestation`, `.policestation.mp3` | a binary E4P and two UTF-16 XML prototypes | 3 (SC, `Prototypes/Houses/`) |
| none | the packed container holding nothing | 1 (Data `UpdateNotify`) |

## Packed container

20-byte header, then one zlib stream to the end of the file: `d3 c0 37 13`, 32-bit 1, the inflated size, 32-bit 0, and `2c 3f c8 ec` in all 6,812 files. The last field's meaning is open. Six V3O streams stop short of their declared size (below). The container holds V3O text (6,010), DDS (761), mission scripts (36), PNG (4) and nothing (1). The format is decided by the payload, not the extension.

## V3O models

Text, either plain or in the packed container. Record and header layout for static models, units and axes are in the T04 and T05 notes.

| Root | Packed | Not packed | VNUM 1.43 | VNUM 1.41 | No VNUM |
|---|---:|---:|---:|---:|---:|
| Data | 3,866 | | 3,804 | 62 | |
| LA | 789 | 11 | 798 | 2 | |
| BH | 708 | 2,170 | 2,856 | 10 | 8 |
| MT | 5 | 1,307 | 1,309 | 3 | |
| SC | 648 | 1,844 | 2,465 | 20 | 4 |

The seven DDS files are left out of the version columns. Exporter comments name vMax in 4,557 files and Blender2v3o in 663. 109 models have no count headers, 62 of them in Data. Bracketed lines without `=` are flags or tool text: `[SKELETAL]`, `[BLENDED]`, `[MUSCLE]`, `[MUSCLE_USE_NORMALS]`, `[LEVEL_OF_DETAIL]` (one floodlight), `[v3o-Tool]`, `[Exporter=Blender2v3o]` and credit lines.

Models by kind: static, with vertex animation (`M` and `A` records) and skeletal (`K` records).

| Root | Static | Vertex animation | Skeletal |
|---|---:|---:|---:|
| Data | 3,458 | 235 | 173 |
| LA | 699 | 47 | 54 |
| BH | 2,595 | 85 | 194 |
| MT | 1,206 | 47 | 59 |
| SC | 2,213 | 82 | 194 |

132 of the mod skeletal models (BH 76, SC 56) have no `[SKELETAL]` flag and declare `NUMBLENDVERTS=0` while holding blend records.

### Record variants

| Record | Usual values | Other counts read | Layout of the variant |
|---|---:|---|---|
| `D` vertex | 12 | 11 in 69 mod models (101,243 records) | One value fewer at the end. All three values after the texture coordinates are zero in every such record; in 12-value records the first three of those four are zero everywhere except the one floodlight. |
| `SRF` surface | 18 | 17 in 24 mod models | Name and texture in the usual places, one value fewer. |
| `P` polygon | 20 | 19 in one floodlight, four copies | Surface number in the usual place; the other values after the corners are zero. |
| `A` frame vertex | 7 | 8 in one door, two copies (48 records) | An extra zero between position and normal, at every tenth vertex. The last three values match the vertex's own normal within one unit. |
| `A` frame vertex | 7 | 12 in four LA Mod vehicles (15,104 records) | After the position, the record repeats the vertex record from its normal's second value (aerial ladder, rollback door) or holds 256 and then the vertex record from its normal's third value (hazmat and USAR squads). There is no frame normal. |
| any integer | | empty in 140 mod models | Nothing between two commas, or a trailing comma. Where the value can be checked against the vertex, it is zero. 132 of these end bone records with a comma. |

### Vertex animation

An `M` record names a frame (animation name plus frame number) with one integer; the `A` records after it give vertex, position and normal. Positions are offsets from the base vertex. In 223 of the 225 base models with frames, adding a frame's positions to the base vertices keeps the distances between vertices closer to the base model's than using them in place, and for vertices more than 10 units from the origin, 856,946 of 865,733 frame positions lie closer to zero than to the vertex. In LA Mod's aerial ladder the first frame of each animation is zero at every vertex. The `M` value is the milliseconds to the next frame, as in VMO; the T05 notes give the evidence.

### Skeletal models

A skeletal model adds bone (`K`) and blend (`BP`) records; vertex, polygon and surface records are unchanged. Records come in the order `SRF`, `D`, `BP`, `P`, `K`, then `BOX`, `N`, `CBOX`.

| Record | Values | Meaning |
|---|---|---|
| `K` | name; parent, next sibling, first child; six bounds; 16 matrix values; 8 values; a weight count *n*; *n* pairs of vertex and weight | One bone. Links and vertices are one-based, 0 for no link. A weight of 1024 means the bone alone moves the vertex. |
| `BP` | position, normal, vertex, bone | The vertex's position and normal in that bone's space. |
| `NUMBONES` | bone count | Matches in every model that declares it. |
| `NUMBLENDVERTS` | blend count | 132 mod models declare 0 and hold blend records. |

Established from the 542 flagged skeletal models unless stated:

- Each model has one root bone. Every parent comes before its children. A bone's next sibling has the same parent, and its first child has it as parent. The adult person skeleton is 20 bones from `anchor` to `foot_r`; 578 of the 674 skeletal models use exactly that list.
- Each vertex is listed by one to four bones (16 models at most one, 456 at most two, 65 at most three, 5 at most four). A vertex listed by *k* bones has *k* − 1 `BP` records, and exactly one of its bones has none for it. Its `D` position and normal are in that bone's space. That bone is the first listed in 72,757 of 72,899 shared vertices; the other 142 are in BH, MT and SC models.
- A bone's six bounds are the box of its vertices in its own space: `D` positions for vertices it moves without a blend record, `BP` positions for the rest. This holds for all 3,163 base bones with vertices and 7,442 of 7,735 mod bones; bones without vertices have zero bounds. Positions are hundredths, as elsewhere.
- The 16 matrix values are the identity (16384 is 1) in every base bone. Some mod exporters store a rotation and translation there; 1,300 mod bones differ from the identity. The 8 following values are zero except in 50 bones, 6 of them in Data.
- Weights of one vertex sum to 1022–1024 in every base model and in 521 of the 542; 21 mod models fall outside.

All 673 skeletal models other than SC's `Shooter.V3O` now decode into `V3oModel::bones` and `V3oModel::blends`. `scene::skin` places their vertices from a pose.

### Rejected V3O files

| Cause | Count |
|---|---:|
| Packed stream inflates short of its declared size: Data's `jumppad01`, `fgr_t_rotor` and `phc_rotor`, and `helicopter_lapd_rotor` in LA, BH and SC | 6 |
| Plain text cut off mid-record: MT's `helicopter_lapd_rotor`, the same 979,354 bytes as the short stream | 1 |
| DDS image, packed or not | 7 |
| First 8 bytes not text (`impala01.v3o`, named by three BH prototypes) | 2 |
| Stray `ben` before the first header (`constrsign`, Data and BH) | 2 |
| A `CBOX` line whose tag reads `517` (BH `body_wheel01`) | 1 |
| Declares 21 surfaces and holds 2 (SC `Shooter`); its polygons use surfaces 1 and 2 | 1 |

## VMO skeletal animation

Binary, little-endian. 516 files: Data 178, LA 54, BH 100, MT 54, SC 130. A layout read from the files parses all 516 to their last byte:

| Part | Layout |
|---|---|
| Header | `VMOT`; 16-bit version, `0x143` in 429 files and `0x141` in 87; 16-bit animation count; 32-bit total frame count, equal to the sum over animations in every file; 32-bit bone count |
| Animation | Zero-terminated name; 17 bytes, zero in all 1,231 animations; 16-bit frame count; 16-bit bone count, equal to the header's |
| Per frame | Six integer bounds, 32-bit in version `0x143` and 16-bit in `0x141`, in whole units; one 32-bit time; 24 bytes, zero in every file |
| Per bone | Zero-terminated name, then one 4×4 float matrix per frame. The last row is (0, 0, 0, 1) in all 313,060 matrices, so translation sits in the last column. Units are whole model units. |

- Bone names and their order equal the model's `K` records in all 474 flagged skeletal models with a VMO beside them. The VMO version matches the model's VNUM in all but 11 of them.
- Each matrix is relative to the bone's parent. Chaining them from the root over the first animation maps each `BP` position and the `D` position of the same vertex to the same point in 465 of those 474 models.
- Frame times are multiples of 33⅓ rounded to whole numbers (33, 67, 100, 133, 167, 333 are the most common), so they read as milliseconds at 30 keys per second. Each is the time from a frame to the next, and the last frame of every animation has time 1.
- 493 files start with `BindPose`; others start with an animation such as `rotate` or `BoneReference`. 141 base person files hold only `BindPose`. `Data/Models/Persons/adult_anim.vmo` holds 187 animations on the 20-bone adult skeleton. `Specs/animationinfo.xml` lists 187 `animation` entries with `name`, `mode` and `speed` under `adultset`, naming the same animations except that it lists `BindPose` twice and omits `zombiewalk`.
- 183 mod skeletal models have no VMO beside them (BH 101, MT 6, SC 76), and 182 of them use the adult skeleton. With `adult_anim.vmo`'s `BindPose`, `BP` and `D` positions agree in 179 of those 182. In 65 mod models the `K` matrix holds each bone's bind transform relative to its parent, stored by columns, and it brings `BP` and `D` together in the 3 of them without a VMO.

`read_vmo` reads all 516 files.

## E4P prototypes

11,802 binary trees (layout in the T04 notes) read completely. The two XML prototypes in Data are physics definitions: 562 prototypes, mostly persons, name one of them in `PhysicsObject/FileRef`. They are not read.

Vocabulary across all 11,802 binary files. Occurrences, files, then attributes with their type (i integer, f float, s string); an attribute count in brackets means it is missing from some elements.

| Element | Occurrences | Files | Attributes |
|---|---:|---:|---|
| `Prototype` | 11,802 | 11,802 | AlphaReflection:i, Ambient:i, AnimalRole (651):i, CastShadow:i, Collision:i, DirtSpot:i, DirtSpotTexture (1,059):s, Driver (2,024):s, EditingNotes:i, FakeShadow:i, Flags:i, FullBurnedModelName:s, Gender (2,675):i, HalfBurnedModelName:s, Lit:i, Material (2,675):s, ModelName:s, Name:s, NumPassengers (2,024):i, NumTransports (2,024):i, Placement:i, PureAmbient:i, ReceiveShadow:i, Reflection:i, ResistanceShot (2,024):f, Role (651):i, ShadowCull:i, SmokeLevelDuration (2,024):f, Sound (2,024):i, SquadType (651):i, TaskType (2,024):i, TerrainClass:i, TerrainNameFB:s, TerrainNameHB:s, TerrainNameN:s, Voice (651):i, isparticle:i |
| `Children/Child` | 9,450 | 982 | BurnStatus:i, Filename:s, ID:i, Instantiate:i, Name:s, PosX:f, PosY:f, PosZ:f, Rotation:s, Type:i |
| `Doors/Child` | 2,009 | 1,256 | as `Children/Child` |
| `Doors/Child/Door` | 2,009 | 1,256 | ActionType:i, AxisX:f, AxisY:f, AxisZ:f, CloseSound:s, Entrance:i, GroupId:i, OpenAngle:f, OpenSound:s, Type:i |
| `Wheels/Child` | 5,757 | 1,395 | as `Children/Child` |
| `Wheels/Child/VehicleWheel` | 5,757 | 1,395 | Steering:i |
| `Superstructures/Child` | 613 | 333 | as `Children/Child`, with an empty `VehicleSuperstructure` element |
| `Walls/Child` | 455 | 130 | as `Children/Child` |
| `Ceiling/Child` | 125 | 125 | as `Children/Child` |
| `Children/FireChild` | 2,389 | 1,221 | ID:i, Inhouse:i, InnerRadius:f, Material:s, Name:s, OuterRadius:f, PosX:f, PosY:f, PosZ:f, Unlink:i |
| `FireChild/LargeFire`, `FireChild/SmallFire` | 4,406, 3,924 | 1,203, 1,202 | Effect:s, PosX:f, PosY:f, PosZ:f, RotX:f, RotY:f, RotZ:f |
| `FireChild/Smutpatch` | 1,125 | 410 | centerX:f, centerY:f, centerZ:f, height:i, rayradius:f, smuttex:s, targetX:f, targetY:f, targetZ:f, width:i |
| `Explosion` | 1,884 | 1,884 | Emitter (1,814):s, Wreck (1,658):s |
| `PhysicsObject` | 6,639 | 6,639 | Enabled:i, FileRef (562):s, UseAlwayPhysicsGeometry:i, and in 6,077: collMode:i, freezed:i, modelTransX/Y/Z:f, name:s, noMulti:i, refBody:i, static:i, version:s, x:f, y:f, z:f |
| `PhysicsObject/RigidBody` | 7,214 | 6,048 | R0–R8:f, collMode:i, name:s, rollfrict:f, x:f, y:f, z:f |
| `RigidBody/Geom` | 13,889 | 6,048 | Pitch:f, Roll:f, Yaw:f, bounce:f, bounceVel:f, class:i (1–4), density:f, friction:f, height (13,691):f, length (13,875):f, mass:f, radius (198):f, width (13,691):f, x:f, y:f, z:f |
| `RigidBody/Joint` | 2,332 | 63 | body:i, class:i, stopHi:f, stopLo:f, and in some: ax, ay, az, ax1–az2, stopHi2, stopLo2 (all f) |
| `RouterCollisions/Collision` | 24,671 | 6,589 | body:i, collision:i, geom:i |
| `contvol` | 94 | 94 | rotation:s, with `extents` and `position` children holding x, y, z:f |
| `lights/light` | 52,598 | 2,341 | billboard:i, brightlight:i, burnstatus:i, capintensity:i, color:i, corona:i, coronasize:f, coronatex:s, darklight (52,555):i, flashfreq:f, flashoffs:f, id:i, ilimit:f, lightmap:s, lighttype:i (0–9), lightvis:i (0–2), offset:s, polylightmap (12):s, radiate:i |
| `light/points/point` | 210,392 | 2,341 | x, y, z:f; four per light |
| `light/polydata` | 52,532 | 2,305 | polygon:i, with 63,076 `litpolygon` (litpolycolor:i, texture:s, textured:i) holding 321,924 `point` (x, y, z:f) |
| `light/litpolygon` | 66 | 36 | litpolycolor:i, polygon:i, textured:i, with 192 `point` |
| `animations/animation` | 1,997 | 789 | mode:i, name:s, speed:f |
| `defanim` | 11,802 | 11,802 | name:s |
| `commands/command` | 12,564 | 1,065 | name:s |
| `Resistance/Type` | 5,208 | 651 | index:i, value:f |
| `JumppadTarget` | 135 | 135 | IsUsed:i, PosX:f, PosY:f, PosZ:f, m00–m08:f |

`Children`, `animations`, `commands`, `defanim` and `lights` occur in every file; the other groups only where used. Nothing nests deeper than shown.

How the kinds are told apart:

- **Named children** are `Child` elements under `Children`, `Doors`, `Wheels`, `Superstructures`, `Walls` and `Ceiling`. Each names a prototype in `Filename` and places it with `PosX`–`PosZ` and a nine-value `Rotation`. `Type` is 0 under `Children`, `Walls` and `Ceiling`, 3 under `Doors`, 2 under `Wheels` and 4 under `Superstructures`.
- **Collision shapes** are `PhysicsObject/RigidBody/Geom` elements, each with a class, a size (length, width and height, or a radius), mass and friction; `RigidBody/Joint` elements join bodies; `RouterCollisions/Collision` entries name a body and geom. `contvol` is a separate volume with extents.
- **Lights** are `lights/light` elements: four points, colour, corona, flash frequency and offset, light map, and lit polygons.
- **Particle references** come in three forms. 292 prototypes have `isparticle` 1 and a `ModelName` with no prefix or extension; 290 of those name a file in `Emitters` in their own root or Data. `Explosion/Emitter` names `mod:/Emitter/<file>.xml` in 1,811 prototypes; no root has an `Emitter` directory, and 1,658 of the 1,814 file names are in `Emitters`. `FireChild/LargeFire` and `SmallFire` name an emitter by bare name in `Effect`; 8,264 of 8,330 name a file in `Emitters`.
- **Animations** are `animations/animation` entries and the default in `defanim`. In prototypes whose model has vertex animation, 1,179 of 1,200 `animation` names are frame names in that model without the frame number.

The engine reads the root's `ModelName`, `isparticle`, `defanim`, `AlphaReflection`, `TerrainClass` and the modes in `animations`; for every `Child` directly under a top-level element, `Filename`, `PosX`, `PosY`, `PosZ` and `Rotation`; and each light's type, visibility, flashing, corona and lit polygons, as the T05 notes describe. A child that fails to load is reported and left out. Since T08 it also reads the `RouterCollisions` entries and the `PhysicsObject` bodies and geoms they name (`content::router_boxes`; the T08 notes give the evidence), and every geom of every body as a box (`content::physics_boxes`). Nothing else is read yet: not the physics flags, masses, densities, frictions, bounces or joints. Since T08 item 4 it also reads each `Children/FireChild` (`content::fire_children`) and the root's `Material`, and `content::read_materials` reads `Specs/materials.xml`.

## Maps and terrain

E4M: 55 files (Data 29 including `default.e4m`, LA 18, BH 3, MT 2, SC 3), all starting `EM3M`. EFT: 40 files (Data 29, LA 6, BH 2, MT 1, SC 2), each starting with 32-bit 0, `01 01 00 00`, then the tile columns and rows. Layouts, units and axis order are in the T04 notes, which list the sections after the placed objects. The section of type 4096 holds the emergency vehicles' streets; the T08 notes give the evidence and the fields read from streets, paths, spawn, entry and exit, waiting and stopping points. `Specs/terrain.xml`, root `terrains` and in Data only, rates 16 classes of mover on 28 terrains; `read_terrain_rules` reads it. `Maps/empty.lit` starts `VLIT` and `Maps/empty.v3d` is text starting `[VNUM=1.72]`; neither is read.

## Textures

| Kind | Count | Read |
|---|---:|---|
| DDS DXT5 | 5,057 | header and mip levels |
| DDS DXT3 | 4,402 | header and mip levels |
| DDS DXT1 | 3,613 (one under `.v3o`) | header and mip levels |
| DDS uncompressed, 32-bit | 1,347 | header only; `read_dds` rejects the pixel format |
| DDS uncompressed, 24-, 16- and 8-bit | 32 (one under `.ico`) | header only |
| DDS in the packed container | 761 (755 under `.dds`) | as plain DDS once inflated |
| PNG, BMP | 4,850, 38 | by the viewer, through SDL |
| JPEG, TGA | 1,205, 307 | not read |

TGA files are type 2 (uncompressed, 233 with 32 bits and 64 with 24) or type 10 (run-length, 10). `.tex`: two UTF-16 text files and two binary files in Data. Model surfaces name `.dds` in 9,581 cases, `.png` in 8,654, `.jpg` or `.jpeg` in 2,337, `.bmp` in 87, `.tif` in 39 (Data, where no `.tif` exists), `.tga` in 7, `.tex` in 5, `.webp` in 1 and nothing in 129. `load_prototype` reads only DDS headers for model textures, inflating a packed one first. The viewer reads DXT levels and alpha, and PNG and BMP images through SDL.

## Particles and emitters

`Emitters/*.xml`: 846 UTF-16 files with root `<effect>` (Data 242, LA 50, BH 260, MT 34, SC 260) holding 3,097 `<layer>` elements. Each layer has elements including `birthrate`, `lifetime`, `maxparticles`, `speed`, `direction`, `gravity`, `size`, `startcolor`, `endcolor`, `blending`, `TexName`, `Shape` and `Collision`. `read_effect` reads all 846; the T05 notes give what it reads and how the viewer uses it.

## Sound, video and speech

- WAV: 2,203 RIFF WAVE files, all PCM. Mono 16-bit at 22,050 Hz in 1,063; other files use 8 to 24 bits, one or two channels and 8,000 to 96,000 Hz. 163 start with a `JUNK` chunk before `fmt `.
- Ogg: 37 soundtracks (Data 31, MT 6), listed by `Audio/Soundtracks/soundtracks.xml`.
- MPEG program streams: 361 in Data, 330 of them under `Lang/en`.
- `Speech/`: two text `.cfg`, `speech.dct` and `speech.htk` as text, and binary `.list` and `.mmf`.

## Fonts

`Data/Fonts`: 21 binary `.def` files, each with a `.dds` of the same name, plus 4 `.tga` and 4 `.xff` files starting `XFF\0`. `UI/Game/chicago.def` is a further `.def`. `basedata/allyouneed.vfn` starts `VFNT`.

Read (T09): a `.def` is a run of 10-byte records, five little-endian u16 each: a character code, then the left, top, right and bottom of its cell in the `.dds`, codes ascending. Each of the 21 holds code 0, a box drawn for a character the font lacks, and codes 32 to 126 and 160 to 255: 192 records, 191 in `default.def`, which also lacks 124. Every cell of a font is as high as the others. 11 atlases are uncompressed 32-bit with alpha and 10 DXT3. A shadowed font's cells hold the shadow and padding (`arial_8_bold`'s `A` cell is 14 wide with 9 of ink); the UI files' `charspaceh="-60"` closes that up as -6 units, read as tenths. The dialogs name fonts as `base:Fonts/arial_8_bold`, without extension. The `.xff` fonts were not read.

## Scripts

`.script`: 631 text files, 581 ASCII and 50 with bytes above 127 (Data 30, five in each mod); a first count of 11 looked only at each file's first 256 bytes. `.pscript`: 36 packed containers. The payload is 4 bytes followed by length-prefixed fields: a `mod:Scripts/...` path, a short name, then mostly printable text with a few binary values in it. Script semantics are T06's.

## XML specs, UI, language and saves

All XML is UTF-16 with a byte-order mark except 8 files in BH and MT, which are 8-bit text. Root elements by directory:

| Directory | Roots |
|---|---|
| `Specs` | `freeplayparameters` (49), `freeplaybase` (12), `xml` (6), `campaign`, `meta`, `infos`, `portraits` (5 each), `transaid` (4), `animationinfo` (2), `Materials` (3), `awards`, `keys`, `protoprecache`, `terrains`, `vehiclespecs` |
| `Units` | `unit` (687) |
| `Lang/en` | `strings` (139), one BH file without a root |
| `UI` | `dialog` (132), `stylesheet` (3), `page` (3), `desktop` (1) |
| `Save` | `highscores` (8), `progress` (5) |
| `Audio/Soundtracks` | `soundtracks` (5) |
| `Scripts/Editor` | `dialog` (1) |

Language files (T09): `<strings>` of `<string name="...">text</string>`, `name` the only attribute. Data's `Lang/en` has 28 files, 2,237 strings under 2,226 names: 11 names come twice. 53 texts hold characters above ASCII. Texts keep `\n` as two characters, a few `\S` and `\ ` slips, and marks starting with `§`: `§(n)` sets a colour, `§(-1)` resets it, `§{POI_X}...§{}` links a point of interest. LA Mod, Montana and South Central write `&` bare (`H&K`); Beaverhead writes `&amp;`. Montana's files hold comments. Under the same names, LA Mod has 2,657 names, Beaverhead 3,516, Montana 2,571 and South Central 3,007. The original's `logfile.txt` lists 30 files after `Loading strings meta list...`, `supervobj.xml` twice and `credits.xml`, which is not installed. Objective names are keys of `objectives.xml`, fail reasons of `fail.xml`, hints of `hints.xml`; the `SUPERV_` names scripts pass name videos in `Lang/en/Supervisor`.

UI dialogs (T09): `Data/UI/Game` holds 57 XML files: 51 `dialog`, 3 `stylesheet` (`DEF_Templates.xml`, `MainMenu/mainmenu_templates.xml`, `ingame_defs.xml`) and 3 `page` (`IngamePage.xml` and two loading screens). A dialog names stylesheets by `base:`, holds `define`s by id, and elements `box`, `button`, `togglebutton`, `staticbitmap`, `statictext`, `em3blinktext` and `em3vehiclelist` (with `prev`, `next` and the `element` it repeats every `elementHeight` under `contentTopEdge`). A button's looks are children `normal`, `highlighted`, `pressed`, `disabled`, `true` and `false`. `call="a;b"` gives an element or define the attributes of others. Positions are `x` and `y` from the parent, in units of a 1024 by 768 screen; attribute names come in either case (`singleLine`, `singleline`). Images are drawn from their top left; `imagewidth` and `imageheight` scale one. A dialog's background comes last. Quirks: `ingame_defs.xml` closes a `</dialog>` after its root; the navigator's box gives `y` twice; `createserver.xml` and `lobby.xml` call `defMatchMakingTextStyle` and `defImgReadySize`, which no file defines; `MessageTicker/win_message01_nos3tc.tga` is not installed; dialogs name `_nos3tc.dds` files installed as `.tga`. Read with their stylesheets, the 51 dialogs place 1,187 elements. Command icons are `Icons/Commands/<icon>_{normal,over,mousedown,disable}.dds`, 87 names, the icon a command's `SetIcon` names or else the command's name; a unit's browser images are `browser_{on,ov,cl,dis}.dds` in its unit folder. The other 74 files under `Data/UI`, the editor's `Dialogs` and `desktop.xml`, were not read.

`Data/UI` also holds 859 `.dds` and 57 `.tga` images. Saves: `Save/score.sav` is 12 binary bytes; MT holds one 13 MB `savegame00.e4s`, binary with UTF-16 strings; `reserved_for_savegames` is empty. Each mod has a UTF-16 `e4mod.info` with root `e4mod`, an `e4mod.dds` and an icon; three have a 4-byte `e4mod.key`, and Data has a 4-byte `Specs/xml.key`. `.smu` files sit beside prototypes; 500 are empty and the rest have sizes that are multiples of 4. Their meaning is open.

## Readers over the installed content

| Root | E4P read | V3O decoded | DDS read by `read_dds` |
|---|---:|---:|---:|
| Data | 4,293 of 4,295 | 3,862 of 3,866 | 4,404 of 4,809 |
| LA | 818 of 818 | 799 of 800 | 1,396 of 1,835 |
| BH | 2,659 of 2,659 | 2,870 of 2,878 | 3,644 of 4,019 |
| MT | 1,413 of 1,413 | 1,311 of 1,312 | 1,703 of 1,736 |
| SC | 2,619 of 2,619 | 2,486 of 2,492 | 1,924 of 2,808 |

## Fields that still need an editor comparison

Changing one property at a time in the editor and comparing the saved files would settle:

- V3O: the fourth value after the texture coordinates in `D`; the values after the surface number in `P`; the `SRF` values other than name and texture, including `517` and the colour triple; the `N` record; `CBOX` against `BOX`; the `M` value; the eight values after a bone's matrix.
- VMO: the 17 bytes after an animation name and the 24 bytes per frame, both zero in every file; whether frame times are milliseconds.
- E4P: `Flags`, `EditingNotes`, `Placement`, `ShadowCull`; the classes of `TerrainClass` 7 and 11 to 15, which no prototype uses; light `lighttype`, `lightvis`, `color` encoding and the units of `flashfreq` and `flashoffs`; `Geom` `collMode`, the axes, signs and order of `Yaw` and `Pitch`, and the shapes of classes 2 to 4; the prototype's `Collision`; door `ActionType` and `Type`; `contvol`; `JumppadTarget` `m00`–`m08`; animation `mode` and `speed`; `Resistance/Type` `index`.
- Emitter XML: units of rates, lifetimes, sizes and colours.
- E4M: the open items in the T04 and T08 notes.
