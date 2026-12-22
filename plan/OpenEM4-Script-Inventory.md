# Script inventory

T06 item 1, 30 November 2026 · Steam Deluxe, English · evidence for T06 in [the task list](TASKS.md)

## What was inspected and how

Five content roots, as in T04: Data and the mods Los Angeles Mod v2.1 (LA), Beaverhead County Modification V1.5 (BH), Montana Mod 2.5 Public (MT) and LA - South Central (SC). LA - South Central - Copy is left out. Every `.script` and `.pscript` under each root's `Scripts` directory was read.

- A C++ lexer that handles comments and string literals tokenized all 631 scripts. A recursive-descent parser written for this inventory then parsed every file into a syntax tree, and the counts below come from those trees, not from text search. Where the parser had to accept something outside ISO C++, it records that as a named tolerance, and the tolerances are counted below.
- A second pass resolved names against each file's declarations (locals, parameters, members, globals, enumerators) to separate script code from engine calls. It inferred the result types of engine calls from how scripts use them, so `list.GetObject(i)->...` resolves to a `GameObject` method.
- A scratch program linked to `openem4_content` dumped the command lists of every prototype and the named content of every map. Python read campaign specs, unit and spec XML, and the length-prefixed strings in every map.
- The EngineProbe file trace of 27 September 2026 (the copy under `build/t04`) and the game's own `logfile.txt` supplied the runtime evidence.
- Public sources: the installation's `Editor Manual.pdf` and the community [SDK reference](https://github.com/em4resource/EM4-Modding-Encyclopedia/blob/main/docs/sdk-reference.md) and [SDK deep dive](https://github.com/em4resource/EM4-Modding-Encyclopedia/blob/main/docs/sdk-deep-dive.md). Those pages name classes and about 90 functions but give no signatures.

Scratch scripts and outputs stay in `build/t06`. No script text was copied here. Function, type and command names, signatures and counts are given where they state a fact; code fragments below are written for this document.

Three levels are kept apart throughout:

- **Text occurrence.** A token or name in a file. Comments and string contents are not counted as code.
- **Loaded.** The original opened and read the file, per the trace. Whether it compiled is not visible.
- **Executed.** A branch the original ran. Only two scripts have any such evidence, from log lines they write (section 6). Everything else in this document is static.

Plain statements are observations of the files, the trace or the log. Statements marked *inferred* go beyond them.

## Summary for the implementer

- 631 scripts, 7.0 MB, 215,056 lines, plus 36 PSCRIPT files that are the engine's own rewrite of 36 mission scripts.
- No preprocessor directive occurs in any file. The dialect is a small C++ subset: one `object Name : Base { ... };` form, plain functions, `const` globals, enums, `if`, `for`, `while` and `switch`, the usual operators and C-style casts. Templates, namespaces, `new`, `do`, `goto`, the comma operator, `sizeof`, `this`, char literals and string escapes never occur.
- All 631 files parse with one grammar (section 2) plus named tolerances. 21 function bodies in 19 files hold outright syntax errors, among them base `M19EnterPanelRoom`, missions 8, 9, 15 and d01, and LA mission 5. The interpreter has to load a file whose unexecuted bodies do not parse.
- The scripts depend on interpreter behaviour that ISO C++ does not have. In order of reach: locals stay visible after their block closes (1,655 uses in 48 files) and the same name is declared twice in one block (211 times in 81 files); `switch` and `case` on strings (164 switches, 921 labels, 36 files) and `==` on strings (52 in 13 files); class wrappers built from pointers of another class, as in `Vehicle v(Caller)` (4,875 initializations in 581 files); host functions that write through reference out-parameters with no `&` at the call site.
- 103,410 engine calls: 97,863 calls to 822 functions (4 global functions, the rest in 33 classes) and 5,547 constructions of 16 engine types. 301 engine constants in 37 families. Base move, mission 01 and LA's move need 144 functions and constructors. Adding the next 50 most widely used covers 72 files and 86% of calls; adding 400 covers 514 files.
- PSCRIPT files are not opaque. Each inflates to its declared size and holds the mission text after the engine's rewrite: a namespace per file, `object` turned into `class CLASS_<Name> : public <Base>`, a base-class constructor call carrying both names, and one global instance named after the object. That rewrite is the clearest description available of how the original turned the dialect into the C++ its interpreter accepted. OpenEM4 reads them back (section 5): each of Data's 24 holds its script's declarations unchanged.
- Which of a `.script`/`.pscript` pair the original runs is still open. The trace never opened a PSCRIPT, but the recorded session loaded no mission that has one. Five LA pairs differ in content, and LA mission 1's PSCRIPT is a 58-line older version, so one traced LA mission 1 start would settle it.

## 1. Corpus

Files by role and root. "p" counts PSCRIPT files.

| Role | Data | LA | BH | MT | SC | Total |
|---|---:|---:|---:|---:|---:|---:|
| Command (`Scripts/Game/Command`) | 103 | 102 | 150 | 113 | 106 | 574 |
| Campaign mission (`Mission/<n>`) | 20 + 20p | 1 + 1p | | | | 21 + 21p |
| Deluxe bonus mission (`d01` to `d03`) | 3 + 3p | | | | | 3 + 3p |
| Tutorial | 1 + 1p | | | | | 1 + 1p |
| Mod mission (`lamod01` to `lamod10`, `mt_missionscript`) | | 10 + 10p | | 1 + 1p | | 11 + 11p |
| Empty mission (`empty`) | 1 | | | | | 1 |
| Freeplay (`fp_freeplay`, `fp_challenge`) | | 2 | 2 | 2 | 2 | 8 |
| Multiplayer (`mp_freeplay`, `mp_challenge`) | | 2 | 2 | | 2 | 6 |
| Startup (`Scripts/startup`) | 1 | | | | | 1 |
| Editor (`Scripts/Editor/Terrain`, `Tools`) | 5 | | | | | 5 |
| **Scripts** | 134 | 117 | 154 | 116 | 110 | 631 |
| Bytes | 1,394,769 | 1,098,923 | 2,276,295 | 1,334,565 | 929,433 | 7,033,985 |
| Lines | 45,925 | 35,030 | 67,536 | 38,255 | 28,310 | 215,056 |
| Smallest, median, largest (bytes) | 314, 1,626, 122,650 | 666, 4,585, 89,730 | 861, 6,245, 183,373 | 873, 6,403, 146,673 | 873, 4,597, 89,888 | |

Encoding. No file has a byte-order mark, a NUL or a control character other than tab, CR and LF. 50 files hold bytes above 127 (Data 30, five in each mod): 0xE4, 0xF6, 0xFC and 0xDF, the German letters ä, ö, ü and ß in Windows-1252. All of them sit in comments except six string literals, all `System::Log` format strings in Data missions 9, 20 and d01. The format inventory's figure of 11 such files came from the first 256 bytes of each file. Line ends are CRLF in 554 files, LF in 19 (BH 17, SC 2) and mixed in 58 (BH 56, LA 1, SC 1). 234 files do not end with a newline.

Overrides. A mod replaces a base script by holding a file at the same relative path, compared without case.

| Mod | Same path as a Data file | Byte-identical | Only in the mod |
|---|---:|---:|---:|
| LA | 46 commands, `16.script`, `16.pscript` | 1 (`ScoutArea`) | 56 commands, 20 mission files, 4 freeplay and multiplayer |
| BH | 41 commands | 0 | 109 commands, 4 freeplay and multiplayer |
| MT | 56 commands | 1 (`ScoutArea`) | 57 commands, 2 mission files, 2 freeplay |
| SC | 46 commands | 1 (`ScoutArea`) | 60 commands, 4 freeplay and multiplayer |

- Move, extinguish, enter car, pick up, put in car and arrest are overridden in all four mods. LA, MT and SC spell `AskPerson.script` with capitals where Data has `askperson.script`.
- A mod can also replace a base command by name from a different file. BH defines 10 base command names in files at other paths (`SendPeople`, `AskPerson`, `CheckVictim`, `DriveAwayPerson`, `EnterBasket`, `LiftWithCrane`, `GoHome`, `ShipAnchor`, `ShipDropWater`, `ShipUpWater`), and MT one (`M11EvacuateStation`). Data's files for those names are still loaded (section 6), so two definitions of each name reach the original. Which one wins is open.
- SC is built on LA: they share 100 relative paths and 61 of those files are identical.
- Mission scripts are named in each root's `Specs/campaign.xml`, always with the `.script` extension and paired with a map. Data lists 24, LA 34 (the 24 base missions plus `lamod01` to `lamod10`), MT 2 (`mt_missionscript`, `tutorial`). BH's and SC's lists are LA's, and their 10 `lamod` entries name maps and scripts that exist in neither the mod nor Data. `empty.script` is named nowhere.

## 2. The dialect

### Lexical level

- Comments are `//` and `/* */`. None is unterminated, and no `//` comment continues onto the next line with a backslash.
- No preprocessor directive appears in any file. Every `#` outside a string is inside a comment, mostly a `#Version n.n#` marker in a file header.
- Identifiers are ASCII. The keyword set the code uses is `if else for while switch case default break continue return`, `const static`, `bool char short int float double void unsigned`, `true false`, `enum struct class object public protected`, `delete` and `reinterpret_cast`. `object` is the dialect's own keyword; three files write `Object`.
- Integer literals are decimal (31,984), hexadecimal (38, only `0x0100` and `0x0101`) and `00` (3). No integer suffix occurs. Floats are written with a decimal point and an `f` suffix (8,271) or without a suffix (190). 14 use an exponent, all `1e30f` or `1e38f` standing for a very large distance; `1e38f` is near the largest `float`.
- 27,512 string literals. None holds a backslash escape, none is wide and no two are concatenated. 71 are empty. No character literal occurs.
- Operators seen: `= += -= *= /= %= &= |=`, `?:` (11), `|| && | &`, `== != < > <= >=`, `+ - * / %`, unary `! - & * ++ --`, postfix `++ --`, `.`, `->`, `::`, `[]`, `()`. Never seen: `^`, `<<`, `>>`, `~` as an operator, unary `+`, `->*`, `.*`, the comma operator.

### Grammar

This EBNF accepts all 631 files once the tolerances listed after it are added. `Ident` is an identifier, `TypeName` an identifier used as a type.

```
unit        = { top } ;
top         = ";" | object | struct | enum ";" | declaration | function | statement ;
object      = ( "object" | "class" ) Ident ":" TypeName "{" { member } "}" ";" ;
struct      = "struct" Ident "{" { member } "}" ";" ;
member      = ";" | ( "public" | "protected" ) ":" | enum ";" | ctor | dtor | declaration | function ;
ctor        = Ident "(" ")" block ;
dtor        = "~" Ident "(" ")" block ;
enum        = "enum" [ Ident ] "{" Ident [ "=" expr ] { "," Ident [ "=" expr ] } [ "," ] "}" ;
declaration = specifiers declarator { "," declarator } ";" ;
function    = specifiers { "*" | "&" } Ident "(" [ params ] ")" block ;
specifiers  = { "const" | "static" } type ;
type        = builtin { builtin } | TypeName [ "::" TypeName ] ;
builtin     = "void" | "bool" | "char" | "short" | "int" | "float" | "double" | "unsigned" ;
declarator  = { "*" | "&" } Ident { "[" [ expr ] "]" } [ "=" ( expr | "{" expr { "," expr } [ "," ] "}" ) | "(" [ args ] ")" ] ;
params      = param { "," param } ;
param       = specifiers { "*" | "&" } [ Ident ] { "[" [ expr ] "]" } ;
block       = "{" { statement } "}" ;
statement   = block | ";" | declaration | expr ";"
            | "if" "(" expr ")" statement [ "else" statement ]
            | "for" "(" ( declaration | [ expr ] ";" ) [ expr ] ";" [ expr ] ")" statement
            | "while" "(" expr ")" statement
            | "switch" "(" expr ")" "{" { "case" expr ":" | "default" ":" | statement } "}"
            | "break" ";" | "continue" ";" | "return" [ expr ] ";" ;
expr        = unary assign-op expr | cond ;              (* assign-op: = += -= *= /= %= &= |= *)
cond        = binary [ "?" expr ":" expr ] ;
binary      = unary { binop unary } ;                     (* C precedence: || && | & == != < > <= >= + - * / % *)
unary       = ( "!" | "-" | "&" | "*" | "++" | "--" ) unary | "(" type { "*" | "&" } ")" unary
            | "delete" unary | postfix ;
postfix     = primary { "(" [ args ] ")" | "[" expr "]" | ( "." | "->" ) Ident | "++" | "--" } ;
primary     = Number | String | "true" | "false" | Ident { "::" Ident }
            | "reinterpret_cast" "<" type { "*" } ">" "(" expr ")" | "(" expr ")" ;
args        = expr { "," expr } ;
```

Notes on the grammar as used:

- Every constructor and destructor takes no parameters, and no constructor has an initializer list. No default argument, out-of-class definition, operator overload, virtual function or multiple inheritance occurs.
- `type` decides between a declaration and an expression, and no table of type names is needed to tell them apart. A statement that starts with two names, or with a name, `*` or `&`, a name and then `=`, `;`, `,`, `[` or `(`, is a declaration. A parenthesized name is a cast when a name follows it: all 17 casts to a class or enum type without `*`, such as `(State)value`, are written that way. 36 engine type names occur in declarations (section 4).
- `Vehicle v(Caller);` declares and constructs. No function is declared without a body, so a declarator with parentheses inside a function never declares one.
- Array sizes may be left out when an initializer gives them: 7,955 times, nearly all `const char NAME[] = "..."`.

### Counts

Statements and declarations, all roots: 24,662 `if` (3,243 `else if`, 2,174 `else`), 2,495 `for` (2,477 declaring their variable), 7 `while`, 432 `switch` with 2,915 `case` and 36 `default`, 2,327 `break`, 166 `continue`, 11,676 `return` with a value and 1,353 without. 15,716 local declarations; 4,762 declarations construct from arguments, as in `Person p(Target)`. Appendix A has the full table per root.

Top level: 1,642 `object` declarations, 13 `class X : CommandScript`, 3 `Object`, 6 `struct` without a base, 40 enums (36 at file scope), 8,870 `const` globals, 615 mutable globals (none in Data; LA 41, BH 319, MT 197, SC 58), 65 free function definitions, 20 statements at file scope (one MT file).

Expressions: 101,135 calls, 52,665 `.` and 22,869 `->` member accesses, 279 C-style casts and 17 `reinterpret_cast`, 9,128 subscripts, 4,134 address-of, 199 dereferences.

### Behaviour the scripts need that ISO C++ does not give

Each row is a construct the corpus relies on, how often, and where. "Files" counts files with at least one.

| Behaviour | Occurrences (Data, LA, BH, MT, SC) | Files | Notes |
|---|---|---:|---|
| A local stays visible after its block ends | 1,655 (18, 437, 359, 420, 421) | 48 | A wrapper declared in an `if` block, used below it. Works only if a local lives until the function ends. |
| The same name declared twice in one block | 211 (11, 31, 41, 98, 30) | 81 | Base `EnterHouse`, `DriveAwayPerson`, `FlyTo`. A second declaration with an initializer has to reinitialize. |
| A name declared again after an earlier block declared it | 5,229 | 257 | Legal C++. Under function scope it is the same variable. |
| An inner local shadows an outer one | 181 | 65 | Legal C++. Under function scope the outer value changes. Probe in section 8. |
| `switch` on a `const char*`, `case` on `const char[]` constants | 164 switches (103, 49, 0, 12, 0); 921 labels | 36 | All 24 base missions, in `OnTimer`, `OnTrigger` and `OnPostCommand`. Cases compare text. *Inferred:* a pointer comparison could never match a name the engine passes. |
| `==` and `!=` between a `const char*` and a literal | 52 (48, 4, 0, 0, 0) | 13 | Mission 1 tests an action name this way. Same inference. |
| A class wrapper built from a pointer: `Vehicle v(Caller)`, `Person p = list.GetObject(i)` | 4,875 (770, 850, 1,423, 1,036, 796) | 581 | 3,898 from a pointer of another class. The wrapper refers to the same engine object. |
| A pointer assigned from a wrapper without `&` | 11 (0, 0, 0, 7, 4) | 5 | |
| `->` on a wrapper, `.` on a pointer | 2 `->` on wrappers, 0 `.` on pointers | 2 | |
| A C-style cast from `GameObject*` to `Person*` or `Vehicle*` | 69 | 28 | Unchecked downcast between engine wrappers. |
| Host functions writing through reference parameters, no `&` at the call | `Game::GetTime(h, m, s)`, `ScriptSerializer::Read(x)`, `GetLookatDir(x, y, z)`, `GetRotation` (9 floats), `Camera::GetRotation`, `Camera::GetTransition` | | 210 calls pass a local declared just before without a value. |
| Arrays passed to host functions as `float*` | `Math::EulerToMatrix`, `Math::RotateVector`, `Math::MultiplyMatrices`: 529 calls | | LA, BH, MT, SC. The host writes into a script array. |
| printf-style host functions | `System::Log`, `System::Error`, `System::Print`, `snprintf` | | `snprintf` (471 calls) writes into a script `char[]`. |
| A non-void function can end without `return` | 146 (8, 47, 32, 19, 40) | 86 | 143 `bool`, 3 `ActionCallbackResult`. Base `Shoot::CheckPossible`, `UploadVehicle::CheckGroupVisibility`. |
| A free function called before its definition, no prototype | 16 | 14 | `OnLoad` calling `start()` in the four mods' freeplay and multiplayer scripts. |
| A member function without a return type | 2 | 2 | Mission 9 `OnContact`; LA mission 6's constructor, misnamed `Mission06` in `object Mission05`. |
| A destructor named after another class | 2 | 2 | LA missions 6 and 9. |
| An uninitialized local counter incremented | 13 | 6 | MT only (`EnterHouse`, `heal`, `LASiren`, `LAPoliceStation`, and `randomSpawnNumber` in `LABattalionChief` and `LACallPatrolCar`). Relies on locals starting at zero. |
| An array sized by a variable | 6 | 2 | MT only. |
| A script class's member called as `Class::f()` from another class | 95 (0, 0, 3, 89, 3) | 13 | MT uses helper classes derived from `CommandScript` as namespaces. |
| Statements at file scope | 20 | 1 | MT `MTVolunteerScript` fills a global array at load time. |
| `object` written `Object` | 3 | 3 | LA `LARappel`, SC `LARappel`, BH `VehicleCommand_HelicopterRappel`. |
| `<=` or `>=` written with a space | 6 | 6 | `entercar` in all five roots (`CheckTarget`), base mission 5. |
| A name used in one file but declared only in another file | 13 names | 7 | BH and MT commands; see section 3. |
| A name declared nowhere | 13 names | 11 | Including `HINT_M19_ENCLOSEDINTUNNEL` in base mission 19 and `Collider` in mission 10. MT `MTPepperspray` also calls the enumerator `GENDER_FEMALE` as a function. |
| A statement with no effect | 9 | 7 | Base missions 2, 11, 13, 14, 15, 16 and LA's 16: a bare enumerator, `==` where `=` was meant. |
| A `char` initialized from a string | 1 (1, 0, 0, 0, 0) | 1 | Mission d01 declares the trigger name `NAME_TRIGGER_HALFWAY` as a `const char`, not a `char` array. C++ rejects it. Only the `OnTrigger` body that does not parse uses it. |

Syntax errors. These 21 function bodies do not parse. The interpreter should not reject a whole file for them. *Inferred:* CINT, which the manual credits, interprets a function body a statement at a time, so the original would fail only when a faulty statement runs. Probe 11 in section 8 checks this.

Lexical errors. No installed script holds one: no character literal, escape, directive, stray byte or malformed number outside comments and strings. OpenEM4 treats one inside a function body as it treats a syntax error there, and the rest of the file loads. *Inferred* from the same CINT reading; nothing in the files shows it.

**Probe C. Lexical errors.** A probe command whose `PushActions` logs a line, with three more methods that are never called: one holding a character literal, one a `#define` line and one a string left open at its line end. Decides whether the original loads the file and runs `PushActions`, as it would for a syntax error in a body (probe 11), or rejects the file.

| File | Function | Fault |
|---|---|---|
| Data `M19EnterPanelRoom` | `CheckTarget` | `if (a) && b)`: unbalanced parentheses |
| Data mission 8 | `OnTimer` | `v.!IsCivilCar()` |
| Data mission 9 | `Start` | `x = (OpenHouse*)obj);` |
| Data mission 15 | `OnHit` | missing `;` before `}`, and `->` on a wrapper |
| Data mission d01 | `OnTrigger` | `const char NAME:` written for `case NAME:` |
| LA `LAWye`, SC `LAWye`, SC `LAHoseExtensions`, BH `PersonCommand_HoseExtensionHydrant`, BH `PersonCommand_WyeHoseSplitter`, MT `MTHoseExtensions`, MT `MTWye`, MT `MTDummyFreeplay` | `PushActions` | `if (a) && b)` |
| BH `VehicleCommand_RapidDeploymentFireCrew`, MT `LARapidDeployment` (twice), SC `LARapidDeployment` | `PushActions`, `uninstallSupplyLine` | one `)` too many |
| LA mission 5 | `OnPreAction` | `break; else if` |
| BH `DispatchCommand_BattalionChiefDispatch` | `PushActions` | a stray `7` before `if` |
| MT `EnterHouse` | `PushActions` | `case 100` without `:` |
| MT `MTDummyFreeplay` | `checkBrush` | `default:` after the switch's closing brace |

Never used, so they can wait: the preprocessor, templates, namespaces, `typedef`, `union`, `new`, `sizeof`, `this`, `do`, `goto` and labels, the comma operator, exceptions, function pointers, default arguments, overloaded operators, virtual functions, initializer lists, nested or local classes, bit shifts and `^`, character literals, escapes, wide strings, integer suffixes, `static_cast`, `dynamic_cast`, `const_cast` and functional casts.

Rare, each in at most a few files: `delete` (1, the editor's `sprayer`), `reinterpret_cast` (17 in 12 files), `?:` (11 in 7), `while` (7 in 7), struct types (6 in 4 files: Data missions 8 and d01, MT `EnterHouse` and `heal`), member arrays of structs (d01), `static` locals (3 in 1), `&=` and `|=` (7 in 3), class-type arrays (17 in 5 MT files), access specifiers (2 in 1), a `case` falling through to the next (3 in 3).

## 3. Roles and entry points

### Declarations by role

| Role | Declarations | Base |
|---|---:|---|
| Command | 1,600 `object`, 13 `class`, 3 `Object` in 574 files | `CommandScript` |
| Mission | 37 `object` (Data 25, LA 11, MT 1) | `MissionScript` |
| Editor | 5 `object` | `EditorScript` |
| Startup, freeplay, multiplayer | free functions only: `bool OnLoad()` in all 15 | none |

Command files hold more than one command: 240 files define more than one `CommandScript` object, up to 51 in BH's `VcmdOpenMDT`. Commands per root: Data 107, LA 242, BH 628, MT 364, SC 275. Of these, 571 are named `Dummy...` (LA 53, BH 313, MT 133, SC 72): commands no player clicks, which scripts assign to an object to mark state or queue with `PushActionExecuteCommand` to run code later.

### Callbacks

The engine calls methods by name. Signatures are exactly as below in every file unless a second form is listed.

`CommandScript`

| Method | Objects | Signature |
|---|---:|---|
| constructor | 1,603 | `()`: sets the command's properties (`SetValidTargets`, `SetIcon`, `SetCursor`, `SetGroupID`, `SetRestrictions`, `SetPriority` and others) |
| `PushActions` | 1,375 | `void (GameObject *Caller, Actor *Target, int childID)` |
| `CheckTarget` | 1,219 | `bool (GameObject *Caller, Actor *Target, int childID)` |
| `CheckPossible` | 1,025 | `bool (GameObject *Caller)` |
| `CheckGroupVisibility` | 359 | `bool (GameObject *Caller)` |
| `PushActionsWithPosition` | 11 | `void (GameObject*, float, float, float)` |

The SDK page names `CheckPossible`, `CheckTarget` and `PushActions`. *Inferred* from the names: `CheckPossible` decides whether the command shows for the selected unit, `CheckTarget` whether the hovered target is valid, and `PushActions` runs on the click and fills the unit's action queue. `childID` is also the fourth argument of `PushActionExecuteCommand(mode, command, target, childID, bool)`, through which commands pass a number to the dummy command they queue. The other 550 method names on command objects are helpers the scripts call themselves.

`MissionScript` (37 objects)

| Method | Objects | Signature |
|---|---:|---|
| `Start` | 37 | `void ()` |
| constructor, destructor | 36, 35 | `()` |
| `OnTimer` | 36 | `void (const char *timer, float time)` |
| `GetMissionState` | 36 | `MissionState ()`: `MISSION_RUNNING`, `MISSION_SUCCEEDED`, `MISSION_FAILED` |
| `GetFailReason`, `GetFailComment` | 36, 34 | `char* ()` |
| `GetSuccessComment` | 34 | `char* (Mission::MissionScoring*)` |
| `SerializeTo`, `SerializeFrom` | 35, 35 | `bool (ScriptSerializer*)` |
| `OnPreAction`, `OnPostAction`, `OnAbortAction` | 33, 34, 14 | `ActionCallbackResult (const char *action, ActionCallback *data)`: `ACTION_CONTINUE`, `ACTION_SKIP` |
| `OnPathFinished` | 30 | `PathFinishedAction (const char *path, GameObject*)`: `PATH_DEFAULT`, `PATH_STOP` |
| `OnTrigger` | 29 | `void (const char *trigger, Actor *collider)` |
| `OnCameraTransitionFinished` | 24 | `void ()` |
| `OnSquadVehicleArrived`, `OnSquadArrived` | 21, 14 | `void (Vehicle*)`, `void (Person*)` |
| `OnMissionLeft` | 19 | `void (GameObject*)` |
| `Update` | 17 | `void ()` |
| `OnStartBurning`, `OnStopBurning`, `OnExplode` | 16, 8, 14 | `bool (GameObject*)` |
| `OnPostCommand` | 14 | `(const char*, GameObject*, Actor*)` returning `bool` in 9, `void` in 5 |
| `OnCheckCommand`, `OnPreCommand` | 9, 1 | `bool (const char*, GameObject*, Actor*)` |
| `OnPhysicsEvent` | 12 | `void (GameObject*)` |
| `OnCheckMoveCollision` | 12 | `MoveCollCheck (GameObject*, Actor*)`: `MCC_*` |
| `GetRating` | 11 | `float ()` |
| `OnHit` | 11 | `bool (GameObject*, GameObject*, Vector*)` |
| `OnCollision` | 8 | `void (GameObject*, GameObject*)` |
| `OnPersonInjured`, `OnPersonKilled` | 4, 3 | `void (Person*)` |
| `OnHalt` | 4 | `bool (Person*, GameObject*)` |
| `OnRedirectVehicle` | 4 | `bool (Person*, Vehicle*)`, once `(Actor*, Vehicle*)` |
| `OnActionTag` | 3 | `void (const char*)` |
| `OnCountDownEnded`, `OnJumpToEntryPoint`, `OnLoadSavegame` | 3, 2, 1 | `void ()` |
| `OnUnitSelected` | 2 | `bool (GameObject*)` |
| `OnVehicleBrowserOpened`, `OnVehicleBrowserClicked` | 1, 1 | `void (OrderGroupID)`, `void (VehicleType)` |
| `OnHeliHasReachedFollowTarget`, `OnDummyRifleShoot`, `OnCheckSendToTarget`, `OnObjectFullburned`, `OnClickedElement`, `OnKey0`, `OnKey8` | 1 each | |

The SDK deep dive describes missions only by area. The engine evidently calls `On*`, `Get*` and `Serialize*` methods by name; mission scripts also define 177 other method names. Mission 1's log lines show `OnVehicleBrowserOpened` and `OnVehicleBrowserClicked` running (section 6).

Structs the engine passes by pointer, counted on Data's syntax trees: 89 callbacks receive one. `GetSuccessComment` reads its `Mission::MissionScoring*` in 23 missions, `Efficiency` 95 times, `ThingsResult` 5 and `PersonResult` 2, always through `->` and never writing. `OnPreAction`, `OnPostAction` and `OnAbortAction` receive an `ActionCallback*` in 22, 24 and 11 missions and read `Owner` 72 times, as a constructor argument of `Person` or `Vehicle`, a method receiver or a value assigned to a `GameObject*`, and `Parameters[0]` to `Parameters[4]`: `iValue` 151 times, `fValue` 3, `bValue` 2 and `pValue` 9. Each `pValue` is cast with `reinterpret_cast` and written through at once, to a `float*` 7 times (a time in missions 8, 17, 18, d01, d02 and the tutorial, and a hurt factor in 17), to an `int*` once (mission 15) and to a `char*` once (mission 9). `OnHit` receives a `Vector*` in 8 missions and none of the 7 bodies that parse reads it; the tutorial's `OnCheckSendToTarget(Vector*)` copies it with `*`. The mod roots were not counted here. OpenEM4 lends such a struct to a call by pointer (`script::Lent`), and a script reads and writes it through the pointer while the host holds it.

**Probe B. Struct pointers kept.** A probe mission's `OnPreAction` stores its `ActionCallback*` in a global and its next `OnTimer` logs `Parameters[0].iValue` through it; `GetSuccessComment` does the same with its `Mission::MissionScoring*` from a later callback. Decides whether a pointer the engine passes outlives its callback. Here it fails when used after the host takes the struct back. Which parameters each action fills and what a write through `pValue` changes is probe 12.

`EditorScript` (5 objects): the four terrain scripts do their work in the constructor and end it with `Process::Kill()`; `sprayer` adds `OnThink`, `OnPlaceObject` returning `ScriptResult` (`CONTINUE`) and `OnObjectPlaced`, and a dialog (`SDialog`).

Startup, freeplay and multiplayer scripts define `bool OnLoad()`, and all 15 call `Process::Kill()` in it. *Inferred:* `Process::Kill` ends the script instance, so these scripts run once at load. `startup.script` sets graphics feature flags; the mods' freeplay scripts execute setup commands on map objects and set `e4_doocclusion` with `System::SetEnv`.

### The engine's rewrite of a script

The PSCRIPT payloads (section 5) show the source the engine produced from each mission script. Compared line by line with the `.script` beside it:

```
namespace _<file><hex> { const int PROCESS_ID=<n>;      (* added first line *)
#line <n>
class CLASS_Mission01 :  public  MissionScript          (* was: object Mission01 : MissionScript *)
{
public:
#line <n+1>
    CLASS_Mission01()
 : MissionScript("CLASS_Mission01", "Mission01") { ... } (* constructor renamed, base called with both names *)
    ~CLASS_Mission01() { ... }
    ...
};
CLASS_Mission01 Mission01;                               (* one global instance, named after the object *)
#line <n>
};                                                       (* end of namespace *)
```

- An object without a constructor named after itself gets `CLASS_X() : Base("CLASS_X", "X") { }` appended. LA mission 6's misnamed `Mission06()` stays an ordinary method, so that mission runs with an empty constructor.
- In `mt_missionscript` the constructor line ends in a `//` comment and the base call was inserted after it, inside the comment.
- `PROCESS_ID` is visible to the script: the editor's `sprayer` passes it to `Process::Boost`. *Inferred:* the same rewrite applies to every script, not only missions.
- In Data's 24 rewrites the text has three `#line` directives: before the class, after the `public:` the rewrite adds, and after the instance. The rewrite's own lines end in LF, the script's keep CRLF. Its first line, the namespace and `PROCESS_ID`, comes before any `#line`, so the script's lines before its object are one line later in the rewrite; the `#line` before the class sets the numbering right for the rest. The constructor's base call goes on its brace's line, in place of the indentation before the brace, so the lines after it keep their numbers.
- Each file lives in its own namespace. *Inferred:* names do not cross files, so the 13 names used in one command file but declared in another (BH `CallPatrolCarDispatch`, `CallTowTruckDispatch`, `BattalionChiefDispatch`; MT `LAChangeClothes`, `LAFireStation`, `LASiren`; SC `LASiren`) fail when that code runs, and MT's two different `class vehicleFunctions` in two files do not collide.

### How scripts refer to each other and to content

Scripts name other scripts only through command names and the campaign spec. String arguments were resolved through file constants such as `const char DUMMY_X[] = "..."`.

| Reference | Calls with a resolvable name | Checked against | Result |
|---|---:|---|---|
| Command names (`HasCommand`, `AssignCommand`, `RemoveCommand`, `PushActionExecuteCommand`, `Game::ExecuteCommand`, `EnableCommand`, `IsCommandEnabled`) | 14,554 | command objects in the root and Data | Unresolved names: Data 11, LA 6, BH 52, MT 45, SC 15. Ignoring case resolves 10 of Data's 11 (`putincar`, `extinguish`, `md03PutInTent` and others) and 29 of the other 118. |
| Prototype command lists (`commands/command` in E4P) | 12,564 entries | the same | Unresolved names: Data 10 (`CrossBridge`, `UseCannon`, `OpenDoor`, `Talk`, `Push`, `Observe`, `RaisePerson`, `CommitSuicide`, `EnterHouseFromDLK`, `UnloadTransEvac`), LA 3, BH 44, MT 13, SC 43. |
| Object names (`GameObjectList("x")`, `Game::GetGameObjects`, `HasName`) | 2,194 | the mission's map, else any map of the root and Data | Missions: 882 of 1,017 found. Commands: 485 of 1,177. Most misses are objects scripts create by name at run time. |
| Virtual objects (`GetActors`, `CollectObstaclesOnVirtualObject`, `IsCollidingWithVirtualObject`) | 1,999 | the same | Missions 67 of 85, commands 1,603 of 1,914. |
| Triggers (`Game::ActivateTrigger`, `DeactivateTrigger`, `IsInTrigger`, `OnTrigger` cases) | 263 | the same | Missions 255 of 257. |
| Paths (`PathList("x")`, `PushActionUsePath`, `SetEscapePath`) | 572 | the same | Missions 122 of 140, commands 432 of 432. |
| Cameras (`Camera::StartTransition`), ambient sounds, message groups, waiting points | 150 | the mission's map | 147 found. |
| Timers and counters (`Mission::StartSingleTimer`, `GetCounter`) | 1,702 | the editor manual's mission conditions table | Timer names are the scripts' own. 22 of the 25 counter names are in the manual's "Name (Script/Editor)" column, such as `Injured Persons`; `Civil Deaths` differs from it only in case, and `Not in car` and `Smoking Vehicles` are not there. |
| `mod:` and `base:` file names in strings | 4,211 | the root, then Data | 557 prototype names resolve nowhere: BH 278, SC 238, MT 38, LA 3, mostly LA vehicles and persons the mod does not ship. 23 sounds and 9 names without an extension miss as well. |

- Command name lookup and case. If the original compared names exactly, base `HasCommand("putincar")` and the other nine would never match. *Inferred:* command names compare without case. Probe in section 8.
- 8 of the 10 Data prototype commands with no script object are listed in `Specs/audiocommands.xml` beside scripted ones; `CommitSuicide` and `UnloadTransEvac` are not. *Inferred:* they are engine commands with no script.
- Command objects no prototype, map, spec or script names: Data 8, LA 1, BH 74, MT 16, SC 3. Data's 8 are mission commands (`M10EnterHouse`, `M14UseShears`, `M18EnterStation`, `M18EvacuateStation`, `M19EnterPanelRoom` and the three `MD03` ones). `M10EnterHouse` and `M19EnterPanelRoom` occur in their missions only inside comments; the `MD03` names occur in mission d03 with other capitalization.
- No map names a script, and no file names `fp_freeplay`, `fp_challenge`, `mp_freeplay`, `mp_challenge`, `startup`, `empty` or an editor script. The engine loads those by fixed name or by directory; the trace shows `startup` and `fp_freeplay` loading (section 6).

## 4. Host API

Classes, distinct functions and calls per root. A type's constructor counts as one function. A method called on a `Person`, `Vehicle` and `GameObject` is listed under the most general of the receivers seen, in the order `Actor`, `GameObject`, then the others. "SDK pages" counts functions the two community pages name.

| Class | Functions | Data | LA | BH | MT | SC | SDK pages |
|---|---:|---:|---:|---:|---:|---:|---:|
| GameObject | 217 | 2,481 | 6,302 | 13,312 | 7,679 | 6,467 | 18 |
| Actor | 14 | 2,882 | 2,701 | 4,668 | 3,009 | 2,271 | 1 |
| Person | 128 | 1,572 | 1,520 | 2,163 | 1,954 | 1,239 | 15 |
| CommandScript (unqualified, in command objects) | 20 | 495 | 1,032 | 2,036 | 1,318 | 1,138 | 0 |
| Vehicle | 94 | 738 | 1,089 | 1,649 | 1,429 | 1,082 | 14 |
| Game | 88 | 936 | 940 | 1,817 | 1,117 | 781 | 17 |
| Mission | 35 | 1,993 | 827 | 695 | 652 | 188 | 14 |
| Global functions (`StrCompare`, `snprintf`, `rand`, `StrFind`) | 4 | 13 | 499 | 2,212 | 962 | 655 | 0 |
| GameObjectList | 7 | 950 | 630 | 1,181 | 754 | 475 | 1 |
| ScriptSerializer | 3 | 1,916 | 530 | 0 | 60 | 0 | 0 |
| PersonList | 3 | 538 | 292 | 439 | 264 | 254 | 1 |
| ActorList | 3 | 172 | 268 | 582 | 327 | 234 | 0 |
| Audio | 9 | 352 | 214 | 304 | 240 | 137 | 0 |
| System | 10 | 602 | 162 | 205 | 172 | 73 | 0 |
| Math | 13 | 62 | 156 | 379 | 219 | 159 | 0 |
| VehicleList | 3 | 133 | 106 | 360 | 247 | 97 | 1 |
| Vector | 4 | 48 | 45 | 286 | 98 | 49 | 0 |
| Input | 6 | 3 | 121 | 181 | 92 | 123 | 0 |
| ScriptInterface | 62 | 408 | 52 | 4 | 12 | 4 | 6 |
| PathList | 3 | 50 | 12 | 185 | 18 | 12 | 1 |
| OpenHouse | 23 | 118 | 23 | 18 | 42 | 20 | 0 |
| Camera | 19 | 131 | 69 | 0 | 5 | 0 | 0 |
| Path | 8 | 37 | 14 | 56 | 17 | 12 | 0 |
| Weather | 21 | 38 | 6 | 0 | 43 | 0 | 0 |
| FireObject | 5 | 44 | 2 | 0 | 6 | 0 | 0 |
| EditorScript (unqualified) | 12 | 45 | | | | | 0 |
| GameDialog | 3 | | | | 33 | | 0 |
| Process | 2 | 7 | 4 | 4 | 2 | 4 | 0 |
| Commands | 2 | 3 | 4 | 5 | 5 | 4 | 0 |
| OpenHouseList, SDialog, SpawnPointList, FireObjectList, SpawnPoint | 3, 6, 3, 3, 2 | 17 | | | 11 | | 3 |

- Distinct functions per root: Data 724, LA 478, BH 428, MT 522, SC 387; 838 in all, counting construction of each type as one. 231 occur only in Data, 172 of them only in its missions: camera, cutscene, weather and tutorial interface calls.
- 92 of the 838 are named on the community SDK pages; none has a published signature there. Five functions the pages name are never called: `Arrested`, `BlinkPopupMenuCommand`, `SetCurrentCommand`, `SetSirenFile`, `ShowMessageTickerTextForAll`. Every other function is known only from the scripts.
- Engine types in declarations: `GameObject` (5,870, as a pointer in 4,830), `Actor` (3,086), `Vehicle` (2,803), `Person` (2,742), `Vector` (2,154), `GameObjectList` (1,489), `ActorList` (1,014), `PersonList` (463), `VehicleList` (334), `Path` (156), `PathList` (127), `OpenHouse` (86), `ActionCallback` and `ActionCallbackResult` (81 each), `ScriptSerializer` (70), `MissionState` (36), `Mission::MissionScoring` (34), `PathFinishedAction` (30), `FireObject` (25), `MoveResult` (20), `TargetPoint` (15), `MoveCollCheck` (12), and 14 more used 10 times or fewer. Builtins: `char` 9,021 (nearly all `const char[]` names), `int` 8,084, `bool` 4,110, `float` 2,304, `void` 2,190, `double` 69.
- Fields read on engine structures: `MoveResult::Mode`, `Target`, `Intermediate1`, `Intermediate2`, `EnterHouse`, `LeaveHouse`, `UnInstall`, `BasketDown`; `ActionCallback::Owner` and `Parameters[n]` with `.iValue`, `.fValue`, `.bValue` and `.pValue`; `Mission::MissionScoring::Efficiency`, `ThingsResult` and `PersonResult` (section 3, callbacks). `Vector` has public `x`, `y`, `z` and arithmetic operators. Counted on Data's syntax trees, scripts apply three: 24 differences of two vectors, as in `(a->GetPosition() - b.GetPosition()).GetLen()`, 4 sums of two, and 9 products of a vector and a number, the vector first, such as a direction's `GetNormal()` times a force. They are in 13 missions and the `UploadVehicle` command. No Data script divides, negates, compares or compound-assigns a vector, multiplies two, or puts the number first. The mod roots were not counted here. OpenEM4's world registers the three forms, component by component in float.

**Probe A. Vector operators.** A probe mission's timer logs, each in its own callback so that one the engine lacks fails alone, the components of `a + b`, `a - b`, `a * 2.5f`, `2.5f * a`, `a * b`, `a / 2.f`, `-a` and `a` after `a += b`, the value of `a == b`, and `a * 0.1f` for components that round differently in float and in double. Decides which operators the engine's `Vector` has, whether `*` of two vectors is a dot product or a product per component, and in which precision it computes. The [first probe run](#first-probe-run) answers all but the precision: only `+`, `-` and `Vector * float` exist.
- Appendix B lists all 301 engine constants. The largest families: `ACTION_*` (7 names, 9,716 uses), `ACTOR_*` (9, 4,127), `VT_*` vehicle types (36, 1,701), `RESTRICT_*` (25), `EQUIP_*` (19), `OF_*` object flags (22), `TARGET_*` (29), `ROLE_*`, `BEHAVIOUR_*` (25), `CGROUP_*` (16), `INJUREREASON_*`, `TYPE_*`, `MISSION_*`, `PT_*` person types, `NULL`.
- Appendix C is the full catalogue: every function with per-root counts, the argument types seen and how the result is used.

### Action queue insertion modes

T00 counted three modes. The first argument of every `PushAction*` call is one of five:

| Mode | Data | LA | BH | MT | SC | Files |
|---|---:|---:|---:|---:|---:|---:|
| `ACTION_NEWLIST` | 312 | 507 | 941 | 820 | 483 | 555 |
| `ACTION_APPEND` | 312 | 1,139 | 2,459 | 1,437 | 1,130 | 464 |
| `ACTION_INSERT` | 26 | 9 | 9 | 21 | 9 | 26 |
| `ACTION_INSERTAFTERFIRST` | 6 | 2 | | | | 4 (missions 5, 8, 20, LA 6) |
| `ACTION_REPLACEFIRST` | 1 | | | | | 1 (mission 20) |

9,623 `PushAction*` calls to 89 functions use them, always as a named constant in the first position, never a variable or a number, and the constants appear nowhere else. A typical command clears the queue with `ACTION_NEWLIST`, then appends: in base `MoveTo`, `PushActionMove(ACTION_NEWLIST, ...)` is followed by `PushActionEnterHouse(ACTION_APPEND, ...)` and another move, and an `ACTION_INSERT` puts a light switch or deinstall in front of whatever is queued. `ACTION_CONTINUE` and `ACTION_SKIP` are `ActionCallbackResult` values that mission callbacks return.

### What a minimal set of scenarios needs

The scenarios are base `move.script` (`MoveTo`), mission 01 (`1.script`) and LA's `move.script` override.

| File | Engine functions | Dialect beyond plain C++ |
|---|---:|---|
| Base `MoveTo` | 17 | `MoveResult` fields, `Vehicle v(Caller)` from a pointer, an `int` switch, redeclared block locals |
| Mission 01 | 117 | string `switch` and `==`, C casts, `*` on a returned pointer, shadowed and redeclared locals, `ScriptSerializer` |
| LA `MoveTo` | 32 | as base, plus `StrCompare` on prototype file names, `Input::LShiftPressed`, dummy commands through `PushActionExecuteCommand` and `Game::ExecuteCommand` |
| Together | 144 | |

Coverage as more functions are added, taking the rest in order of how many files use them. A file counts as covered when every engine function it calls is present.

| Functions | Files fully covered | Calls covered |
|---:|---:|---:|
| 144 (the three scenarios) | 4 | |
| 194 | 72 | 88,678 (86%) |
| 244 | 98 | 95,296 (92%) |
| 344 | 212 | 100,260 (97%) |
| 444 | 375 | 101,709 |
| 544 | 514 | 102,555 |
| 744 | 606 | 103,237 |
| 838 | 631 | 103,410 |

The long tail is Data's missions. At 544 functions, 492 of the 574 command files are covered and 3 of the 21 campaign mission files.

## 5. PSCRIPT

Each of the 36 `.pscript` files is the packed container the models use: the 20-byte header (`d3 c0 37 13`, 1, the inflated size, 0, `2c 3f c8 ec`) and one zlib stream. Every stream inflates to exactly the declared size and stops without the final block and checksum, as 130 base models do. A strict test that demands a complete stream fails on all of them, which is what T00 recorded. `content::inflate_packed` reads all 36.

The payload:

| Offset | Field |
|---|---|
| 0 | 4 bytes. Not CRC-32, Adler-32, FNV-1 or a truncated MD5 or SHA-1 of the payload, the text or the `.script` twin. Open. |
| 4 | 32-bit length, then the logical path of the source followed by a hex string: `mod:Scripts/Game/Mission/1.script` and `622f5`. d01 writes `mod:/scripts/game/mission/d01.script`. |
| | 32-bit length, then the namespace name: `_`, the file's base name and the same hex string. |
| | 32-bit length, then the rewritten source text (section 3), CRLF as in the source. |

The three fields fill each payload exactly. `PROCESS_ID` is 98 to 105 in Data's files and 300 to 309 in LA's and MT's.

Relation to the twin. Every PSCRIPT has a `.script` beside it. After undoing the rewrite:

- Data's 24, LA's `16`, `lamod02` to `lamod05`, `lamod07` and MT's `mt_missionscript` match their `.script` line for line, apart from the constructor's brace moving onto the inserted line.
- LA `lamod01` holds a 58-line mission against the `.script`'s 535 lines. `lamod06`, `lamod09` and `lamod10` lack blocks the `.script` has (the tiller checks in `OnMissionLeft` and `Start`); `lamod08` lacks two lines and carries an older `#Version` header. Those five PSCRIPTs come from older versions of their scripts.

Which file the original runs:

- The trace session loaded no mission that has a PSCRIPT, and no `.pscript` was opened in its 60 minutes, successfully or not. For SC's `fp_freeplay.script`, which has no twin, the original opened the mod's `.script`, failed on Data's, and read the mod's. It never tried a `.pscript` name.
- Every file the original loaded as a script got the same first read as a model or texture: 20 bytes, the container header. *Inferred:* a packed `.script` would be accepted.
- `Specs/campaign.xml` names `.script` files, and the game log records `Load mission mod:Scripts/Game/Mission/1.script`. Neither shows which file was opened.
- *Inferred, weakly:* if the original preferred a PSCRIPT, LA mission 1 would run a 58-line stub and LA's edits to missions 6, 8, 9 and 10 would have no effect. The trace cannot settle it. A traced start of LA mission 1 can: the trace shows which file is opened, and the two versions add different objectives.

Read back by OpenEM4 (`script::read_rewrite`, `openem4 --parse-script <file>.pscript`), Data's 24 rewrites give the same 723 functions and 4 unparsed bodies as their scripts, and no declaration differs in content from the script's: fields, enums, globals, every method's statements, and the unparsed bodies' tokens. The 2,262 declarations before each object's class are one line later in the rewrite (section 3). Every object has its instance `CLASS_<Name> <Name>;` after its class and its constructor's base call. The leading four bytes differ in every file. LA's and MT's 12 rewrites are not installed where this was run, and the account of them above comes from the inventory's own pass.

T00's note that the PSCRIPT inputs fail inflation is corrected in the task list.

## 6. Loaded and executed

The trace covers one LA - South Central freeplay session with the original executable (not tied to a hash). Script files opened and read in full, in five passes:

| Time after start | Files read in full | What |
|---|---|---|
| 0.6 s | 1 | Data `Scripts/startup.script` |
| 23 to 30 s | 103 | all of Data's commands, in directory order |
| 281 to 320 s | 106 | SC's commands, in directory order. Each lookup opened the mod's file, then Data's (60 fail), then read the mod's. |
| 321 to 324 s | 103 | Data's command names again, looked up mod first: 46 read SC's file a second time, 57 read Data's after two failed opens of the mod candidate |
| 524 s | 1 | SC `Scripts/Game/Mission/fp_freeplay.script`, mod then Data (fails) then mod |

- Opened: 211 distinct script files, Data 104 and SC 107. Present in the two roots: 244 `.script` and 24 `.pscript`. Never opened: Data's 25 mission scripts and 24 PSCRIPTs, its 5 editor scripts, SC's `fp_challenge`, `mp_freeplay` and `mp_challenge`. Data's 46 commands that SC overrides were read in full before the mod was mounted, and after it only their 20-byte header was read.
- *Inferred:* the engine lists each command directory and loads every file in it, the mod's first, then Data's names through the same mod-first lookup. A command defined at the same path in both is read twice from the mod. What happens to the 46 base versions loaded before mounting, and to a name defined in two different files of the active roots (BH's 10 cases), cannot be seen.
- 175 opens failed with 0xC0000034 (name not found), all of them candidates the mod-first lookup tries and the file is not there.
- Paths keep the case the game asked for: commands are opened under `scripts\game\command\`, missions under `Scripts\Game\Mission\`.

Never referenced by any map, spec, prototype or script: `empty.script`; the 10 `lamod` entries in BH's and SC's campaign specs point at files that do not exist; the unreferenced command objects in section 3. Freeplay, multiplayer, startup and editor scripts are named by nothing and load by fixed name.

Executed. The game's `logfile.txt` was last written at 02:43 on 30 November 2026, the day of the T03 mission 01 runs with the executable whose SHA-256 begins `58be7081` (see [the Windows baseline](OpenEM4-Windows-Baseline.md)). It holds output that only scripts write:

- `startup.script` ran `OnLoad`: the `Graphics system:` line its `SetGFXFeatures` logs is there.
- None of the ten "not found" warnings that mission 01's `Start` logs for missing objects is there. With the callbacks below running, that fits `Start` having found every object, though an absence alone does not show `Start` ran.
- Mission 01's `OnVehicleBrowserOpened` and `OnVehicleBrowserClicked` ran: the log holds their `M01: state:` lines.

No other branch has evidence. Whether a given `CheckTarget`, `PushActions` or mission callback ran, in what order, and with what result needs the running original; the probes in section 8 are chosen to decide that.

## 7. Unsupported families and risk

Nothing in the corpus loads a native library, opens a file, starts a process or touches the network. No call names `fopen`, `system`, `LoadLibrary` or anything like them; the only C library functions used are `snprintf`, `rand`, `atoi`, `atof`, `sqrt`, `sin`, `cos`, `acos` and `fabs`. What an independent interpreter has to guard:

| Family | Where | Affected |
|---|---|---|
| Writes through raw pointers the engine passes | `reinterpret_cast<float*>`, `<int*>`, `<char*>` of `ActionCallback::Parameters[n].pValue`, then `*p = ...`: 17 in 12 files | Data missions 8, 9, 15, 17, 18, d01, d02, tutorial; LA missions 2, 3, 8; MT `mt_missionscript`. The engine's meaning of each parameter must be known before the write can be supported. OpenEM4 passes a write through a `float*` or `int*` to a value the host lends, and through the `char*` of Data mission 9 to a `char` the host lends, though `char*` is otherwise a string there. |
| Script arrays filled by the engine | `snprintf` into `char[]` (471 calls: BH 293, MT 173); `Math::EulerToMatrix`, `RotateVector`, `MultiplyMatrices` writing `float[9]` (529 calls); reference out-parameters | Mainly BH and MT commands. Sizes must be checked. |
| Unchecked downcasts | `(Person*)obj`, `(Vehicle*)obj` from `GameObject*`: 69 in 28 files | Data missions 2, 3, 4, 6, 8, 13, 16, 17, 20; LA 16; MT `mt_missionscript`; BH, MT and SC commands. Needs a checked conversion that fails cleanly on a wrong type. |
| Engine settings from scripts | `System::SetEnv` with `e4_doocclusion` in all 14 mod freeplay and multiplayer scripts, and with `e4_bloom` too in `mt_missionscript`; `System::GetEnvInt("e4_detaillevel")` in mission d01; `System::SetGFXFeatureFlag` (startup); `Process::Boost(PROCESS_ID, PRIORITY_REALTIME)` (editor `sprayer`) | Every mod's freeplay. Needs an allow-list. |
| Deleting an engine object | `delete` of a dialog pointer, editor `sprayer` | Editor only. |
| Reading uninitialized locals | 13 counters in 6 MT command files | MT `EnterHouse`, `heal`, `LASiren`, `LAPoliceStation`, `LABattalionChief`, `LACallPatrolCar`. Zero-initializing locals keeps them working. |
| Missing return values | 146 functions in 86 files | 8 in Data: `Shoot::CheckPossible`, `UploadVehicle::CheckGroupVisibility`, missions 3, 4, 11, 18, 20, tutorial. The value the engine sees is undefined in C++. |
| Code that cannot run as written | the 21 bodies with syntax errors; one `char` initialized from a string (d01); 13 names declared nowhere (11 files); 13 names declared only in another file (7 files) | Data `M19EnterPanelRoom`, missions 8, 9, 10, 15, 19, d01; LA missions 4, 5, 7; MT `mt_missionscript`; hose, wye, rapid deployment, dispatch and siren commands in all four mods. Each must fail at the statement, with its location, without stopping the rest. |
| String identity | 921 string `case` labels, 52 string `==` | Every base mission. Must compare text. |
| Evaluation order | No binary expression modifies a variable that its other operand reads or modifies. | None found. |

No pointer arithmetic occurs. No script depends on the size or layout of an engine type except through the 17 parameter casts.

## 8. Open questions for T06 item 2

Each probe is a small authored script in a test mod, run on the hashed executable with EngineProbe tracing and `System::Log` output. Nothing here can be settled from files. The three runs at the end of this section answer many of them, in part or whole; the [results of the third](#results-of-the-third-run-against-openem4) say what was found and what is still open.

1. **Which of a pair runs.** Start LA mission 1 with tracing on; then an authored mission whose `.script` and packed `.pscript` log different lines. Decides SCRIPT against PSCRIPT, and whether the leading 4-byte value or a stale PSCRIPT matters.
2. **Command names.** An authored command `ProbeCase`; another command calls `HasCommand`, `AssignCommand` and `PushActionExecuteCommand` with `probecase`. Decides case-insensitive lookup, which 39 referenced names depend on.
3. **Two definitions of one command name.** The same object name in a mod file at a new path and in a Data-style file, each logging its own line. Decides which wins, for BH's 10 names.
4. **Namespaces and globals.** A command reading a constant declared only in another command file; a mutable global incremented in `PushActions`, logged across invocations, across two objects in one file, across a mission restart, and after save and load. Decides per-file isolation, global lifetime and when the constructor of each global instance runs (once at load, or again when the mod is mounted, since the trace shows commands loaded twice).
5. **Locals.** A local declared in an inner block and read after it; an inner declaration shadowing an outer one, then the outer one logged; one name declared twice in one block with different initializers; an `int` declared without a value and logged. Decides function scope, redeclaration and zero initialization.
6. **Strings.** `switch` on a `const char*` parameter with `case` on a `const char[]` constant; `==` between a parameter and a literal; the same with a `char[]` filled by `snprintf`. Decides content comparison.
7. **Handles to deleted objects.** Keep a `GameObject` wrapper and a `GameObject*`, delete the object (`Game::RemoveGameObject`, `PushActionDeleteOwner`), then call `IsValid`, `GetID` and `HasCommand` on both. Repeat after a new object takes the same ID. Since T08 item 3, also build `Person p(v)` from a vehicle and `Vehicle w(p)` from a person and call `IsValid` and `GetID` on each, and call `GetID` and `GetPosition` on the floor a command was clicked on: here such a wrapper is null and the floor fails both calls. Since T09's campaign calls, also `GetID` on a `GameObject` declared without a value, which here gives -1, and a call such as `SetNeverResort` on a `Person` read from an array entry never filled, as mission 20 makes. Decides handle semantics.
8. **Timers.** Two single timers due at the same time, an interval timer, `StopTimer` inside `OnTimer`, timers while paused and at game speed 2. Decides expiry order and timing.
9. **Callback order.** One command logging in `CheckPossible`, `CheckTarget`, `PushActions`; a mission logging `OnCheckCommand`, `OnPreCommand`, `OnPostCommand`, `OnPreAction`, `OnPostAction`, `OnAbortAction`. Click once, interrupt a move with another order. Decides the order and which return values the engine reads, including `OnPostCommand` declared `void`.
10. **Read after write.** In one `PushActions`: `SetPosition` then `GetPosition`; `AssignCommand` then `HasCommand`; `PushActionMove` then `GetNumActions` and `IsCurrentAction`; `SetFlag` then `IsFlagSet`. Decides immediate visibility.
11. **Errors.** A command whose unexecuted method has a syntax error; a `bool` callback that falls off its end; a call to an undeclared function in a branch taken once; a `PushActions` that pushes a move and then divides by zero. Decides load-time against run-time failure, the value of a missing return, and whether actions pushed before an error stay.
12. **Callback parameters.** Log `Parameters[n]` and write one through `pValue` in `OnPreAction` for a lift and a move. Decides what missions 15, 17 and 18 change.
13. **State after reload.** Mission 01 saved mid-mission and loaded, with a member written by `SerializeTo` and one not. Decides what survives.
14. **Insertion modes.** A command that pushes a move and two waits; while the move runs, a second command that pushes a short wait with each of `ACTION_NEWLIST`, `ACTION_APPEND`, `ACTION_INSERT`, `ACTION_INSERTAFTERFIRST` and `ACTION_REPLACEFIRST`, logging `GetNumActions` and `IsCurrentAction` before and after and the unit's position until it is idle. Decides whether each mode aborts, suspends or keeps the running action, what happens to the pending ones, and whether a suspended move resumes.
15. **Created objects.** `Game::CreateObject` and `CreatePerson` with a prototype and a name, then `GetID`, `GetPosition` and `HasCommand` logged before any `SetPosition`; the same twice in one callback and once in a callback that then fails. Decides where a new object stands, which IDs new objects get, which commands they hold, and whether a failed callback keeps them.
16. **Commands that scripts issue.** A command that logs in `CheckPossible`, `CheckTarget` and `PushActions` and pushes a wait with `ACTION_NEWLIST`, issued with `Game::ExecuteCommand` from another command's `PushActions` that logs before and after the call and then pushes its own move with `ACTION_APPEND`; then the same through `PushActionExecuteCommand`. Decides whether the issued command runs inside the call or after the issuing callback, and which of its callbacks run.
17. **Triggers.** A mission whose `OnTrigger` logs its arguments, the collider's position and `System::GetTickCount`, on a flat map with a square trigger; a person walked across one edge at a shallow angle, a person stopped with its origin exactly on an edge, a vehicle driven through a corner, an object created inside, and a person standing inside at load. Decides which point of an object is tested against which outline, when entry is reported relative to movement, timers and commands, whether leaving is reported, and what objects placed or created inside report. Since T08 item 2: walk a person and drive a car straight across a square edge at a known speed, logging `GetPosition` at `OnTrigger`; the origin rule puts the position on the edge, the shape rule a radius (person) or half a length (car) short of it, so `openem4 --run ... --triggers origin|shape` gives the two predictions. Also save triggers with each of the dialog's `Objects`, `Vehicles`, `Persons`, `By name`, `Person squads` and `Vehicle squads` checked alone and compare the saved u32, to confirm the bits; drive a car through a `Persons` trigger and a person through a `Vehicles` one; and walk a person under a trigger of height 100 drawn 300 units up. Since T08 item 2's block on triggers: walk a person 50 and 150 units below a trigger's outline on a slope, drive a civil car and a squad car through a trigger of `Vehicle squads` alone, and a person of another name through a `Persons` and `By name` trigger; check a trigger with no box set against every kind of mover; call `Game::DeactivateTrigger` while a person stands inside it and `ActivateTrigger` after it has left and come back; and log `IsSquadInTrigger` for a squad member inside a `Vehicles` trigger. Decides how kinds combine, what no kind means, how far below the outline a trigger applies, and what a switched-off trigger keeps.
18. **Streets.** In the editor's `Router tests` dialog or in the game, route a car across authored T-junctions whose side street ends 20, 50 and 150 units short of the main street, across two streets that cross without an end at one height, and under an overpass; start it 10 and 500 units off the nearest street, and once behind an area closed to it; order it to a point behind it on its own street and to the end of a dead end; watch the lane it takes at corners and through junctions. A train ordered on a map with streets, and a car on a map without any. Decides the join distance and height, crossings, how a vehicle joins and leaves the streets, where it may turn back, the lane through corners and junctions, which classes drive on streets and what a vehicle does without them.
19. **Terrain values.** A car driven across ground with no virtual object, across overlapping `Land` and `Road`, and across an area whose terrain gives its class no value; a car timed across a terrain rated 0.5; a road block set across a street ahead of a car already driving it, and a car standing in an area closed to it ordered out. Decides the factor where no area lies, how values combine where areas overlap, the value for a class a terrain does not rate, where along the way the factor changes speed, and whether a car stops short of a closed area, inside it or reroutes.
20. **Height.** A car over the bridge decks of m13 and the campaign map, a boat under them, and a car along the LA freeplay street that passes over a `lariver_barricade`. Decides how an area's outline height and its Height select the points it applies to.
21. **Paths.** Clear `Delete at end` on a forward path in the editor and compare the saved maps, then watch a car reach its end in the game; time a car and a person along a path of known length at its stored speed; order a car on a path elsewhere and watch whether it returns to its path; note which side of a ping-pong path a placed car starts on; drive a car on a path and one not on a path into a `TLRed` area. Decides the byte, the unit of a path's speed, what an order does to path following, the starting direction, and whether cars on paths move as traffic.
22. **Actors by name.** `Game::GetActors` with a name shared by a virtual object, a person and a path, logging `GetNumActors` and each actor's `GetType`; the same with the name in another case. Decides which actors the list holds, in which order, and whether names compare without case.
23. **Routes that cannot be found or change.** Order a car to a point every way to which is closed, logging `GetNumActions` and its position; close a gate on a car's route after it has started. Decides whether a move without a route ends, waits or drives as near as it can, and whether a route being driven is computed again when terrain changes.
24. **Router geometry.** In the editor's physics view, open prototypes whose boxes are turned only by Yaw, only by Pitch and by both, and a capsule, and compare the drawn shapes; clear the router collision box of one geom and compare the saved files. In the game, order a person past such an object, past one whose prototype has `Collision` 0 with router entries set, past a parked car and a standing person, and through the place of a fence a script deleted with `Game::RemoveGameObject`. Decides the axes, signs and order of Yaw and Pitch, the shapes of round geoms, what the prototype's `Collision` does to routing, and whether movers and objects deleted or created later change routes.
25. **Persons on foot.** Order a person through gaps of 40, 60 and 80 units between authored walls, up slopes of 30, 45 and 60 degrees, to a click 100, 200 and 400 units inside a building, into a walled pen, along the edge of an area closed to civilians, across an area rated 0.5 for civilians (timed), and to a point 1,500 units beyond the map's last object. Decides the radius and slope persons route with, where a click off the walkable ground leads, what an unreachable target does, whether a route may run along a closed area's edge, and how far the walkable ground reaches.
26. **Vehicles off the streets.** Order a car parked behind a building onto the street in front of it, a car on a street to a yard behind a fence, a car in a fenced yard whose nearest street lies across the fence, and a car standing under an elevated freeway. Decides whether vehicles drive round buildings to and from the streets, which street a vehicle joins when the nearest cannot be reached over the ground, the radius vehicles route with, and how they join streets above them.
27. **Contact and stopping.** An authored mission whose `OnCheckMoveCollision` logs both actors, their positions and `System::GetTickCount` and returns `MCC_HALT_CONTINUE`, on a flat map with one street: a car driven along its lane toward a parked car of another length, a person walked along a line toward a standing person, two persons and two cars sent head-on along one line, two persons crossing at right angles at one time, a car on a path whose lane a parked car blocks for two minutes, and a helicopter landing beside a car. Then the same with `MCC_IGNORE_CONTINUE` and `MCC_HALT_DONE`, and without the callback. Since T08 item 2's block on collision callbacks: log `System::GetTickCount` and both movers' positions in the callback, and whether it runs again each tick a mover waits; with `MCC_HALT_DONE`, log `GetNumActions` of a mover on a move and of one on a path. Decides when the mission is asked, how often, from when its answer holds, and what ending a move does to a path follower. Log each mover's position every 50 ms from a timer. Decides whether movers stop for movers at all and for which kinds, the gap between bumpers and between persons, whether a car's shape is its boxes, a circle or an oriented box (`ActivateOBBCollision`), how two that meet head-on get past each other, how long traffic waits behind a parked car, whether it waits, goes round or through, whether a helicopter takes part, and what the original does without the callback.
28. **Rigid bodies.** Mission 01 with tracing from its start to 30 s: log `UnfreezePhysics` at the `Collapse` timer, every `OnCollision` with both objects and the time, `GetPosition` of both `Debris` objects and the `Barrel` every 50 ms, and which persons `Injure` hits. Then in the editor, save one object with each of the object dialog's `EnablePhysics`, `PhysicsFreezedAtStartup` and `PhysicsStayFreezed` set alone and compare the saved maps. Decides when and where the debris land, which persons and objects they hit and in which order, whether the fire on the heap depends on the barrel's contact, and where the map stores an object's physics switches. Since T08 item 2's rigid bodies, also: in `OnCollision`, log whether either argument is null (mission 01 checks `a && b`, as if the ground came as null) and whether a pair is reported again while it stays in contact; on a flat authored map, drop an enabled barrel from 500 units and log its position every 50 ms until it rests; push a frozen barrel and a falling one with `ApplyForce(0, GetPosition(), Vector(-400, 0, 0))`, as mission 01 does, and log their positions; drop a crate onto a frozen enabled barrel. Decides gravity in map units, whether a geom's `mass`, `friction` and `bounce` act as kilograms, a coefficient in hundredths and restitution, the unit of `ApplyForce`'s force and how long it acts, whether a force unfreezes a frozen object, how often and in what order `OnCollision` comes and whether the ground is reported, and whether a falling object wakes a frozen one it hits (`PhysicsStayFreezed`). Here mission 01's first debris lands on the plate of the scaffolding `crane02` (#30548), a geom turned by `Pitch` alone, and neither debris reaches the barrel; with `Pitch` negated, a choice probe 24 decides, it reaches the barrel, which is pushed and lights the heap. Watching where the debris land in the original settles which. Since T08 item 2's body settings, also, on the flat map: push a barrel with `ApplyForce` after `SetPhysicsFriction` of 30, 100 and 9,000,000 and log how far it slides; drop a barrel off-centre onto a crate given `SetCollisionResponseByForces(5.0)`, then `50.0`, and onto one without, logging the barrel's position every 50 ms; drive a car given 5 and one given 50 into an enabled barrel, frozen and set falling, and move an object given 50 into a person, a car and a barrel with `PushActionMoveToPoint`, as missions 11 and 14 move their plane and waggons, logging positions, whether the mover halts and every `OnCollision`; drop barrels set to each `PHYSIC_COLLISION_*` mode onto a crate on the ground and log where they stop and which `OnCollision` calls come; set `PHYSIC_COLLISION_NONE` on a person and drive a car at it. Decides whether `SetPhysicsFriction` takes the geoms' unit, whether the response value is an acceleration, a force or a factor, in which direction and whether only a moving object pushes, whether an object moved by actions with a response tells `OnCollision` of what it meets and wakes it, what each mode leaves out (which bodies are external and internal, what a trace line is), and whether a mode changes what movers halt for.
29. **Moving attachments.** Log every 50 ms from a timer the position and `GetRotation` of: a car a tow truck pulls (`PushActionPull`) through a right-angle turn, an injured person on a stretcher two paramedics carry, a firefighter in a turntable ladder's basket as it turns and rises, and a person in a car that drives off. Decides whether an attached object moves in the same tick as what carries it, where it sits relative to it, whether it turns with it at once, and whether its collision shape goes with it.
30. **Getting in and out.** On an authored flat map with a street, an RTW (seats in `Specs/vehicles.xml`, none in its prototype), an LA patrol car (seats in its prototype only) and a DEKONP (3 passengers in the spec, 0 in the prototype), with a mission whose timer logs every 50 ms each person's `GetPosition`, `GetEnteredCarID` and `IsCurrentAction("EActionEnterCar")`, and each vehicle's `GetNumPassengers`, `GetFreePassengers`, `GetFreeTransports` and the order of `GetPassengers`: send persons into each vehicle with `EnterCar` from either side, one more than its seats, one while the vehicle drives off, and one ordered elsewhere half-way; `EmptyCar` with two passengers; delete a vehicle with passengers by `Game::RemoveGameObject`, send another off the map by `GoHome`, and delete a passenger; call `AddPassenger` past the seats and `SetMaxPassengers` below the seated; log `TARGET_ANY`, `TARGET_PASSENGERDOOR`, `TARGET_REARDOOR` and `TARGET_EQUIPMENTDOOR` as integers; drive a car with a passenger through a trigger; call `StrCompare` on strings that differ only in case, `HasAnimation("walk")` on a firefighter and `Commands::IsEnterCarPossible` with every vehicle full; and log `GetPersonType` and `IsParamedicTeam` for each of Data's squad prototypes, which no prototype field answers: the 45 a personnel unit file lists and the 13 it does not, and, with each mod mounted, LA Mod's stretcher team and BH's `MPPD_OFFICER`, which only units of the mods' own IDs list; also `IsCivilCar` for a squad car, a civil car with a driver and a wreck, and whether `Mission::PlayHint` returns anything. Decides where seats come from, which door each target point names and where a person stands to use it, how near and how long getting in takes, whether a moving vehicle can be entered, where and in what order occupants get out, what happens to occupants of a deleted vehicle and to the seat of a deleted occupant, whether a full vehicle fails `AddPassenger` or ignores it, whether `GetPassengers` is a copy, whether an occupant is in triggers, the turn's duration, and those calls' answers. Each is chosen without evidence here (T08 item 3).
31. **Calling, returning and selecting units.** On the campaign and freeplay maps, with a mission whose timer logs every 50 ms `Mission::GetMoneyLeft`, `Game::GetNumSelectedGameObjects` and each squad vehicle's and member's position and `GetNumActions`, and whose `OnSquadVehicleArrived`, `OnSquadArrived` and `OnMissionLeft` log their argument and the time: send an RTW and an RW with SEND TO and one with SEND, and note the budget the alarm display shows before and after; time the call to the vehicle's first position and log where it appears and which way it drives in, on maps with one entry and on the freeplay map with an entry per vehicle type; send a vehicle back to base with a crew member outside and one inside, from both ends of the map, and log where it leaves, the budget and which `OnMissionLeft` calls follow; give it a move half-way back; in freeplay, call one more vehicle of a type than the base holds, send one back, and call again; try to recall a vehicle on the travel map; click a civilian, a squad member inside a vehicle and a civil car with a driver, drag a frame over squad units, and call `Select` on a civilian and `SetSelectable(false)` on a selected unit; log `GetSelectedGameObjects` in order. Decides when a call is charged and what is refunded, the travel time, which entry and exit a vehicle uses, the run-in, when the arrival callbacks run and with what queue, what leaving reports, the base's limit, cancelling, and who is selectable and in what order (T08 item 3, part (b)).
32. **Flags, equipment and wrecks.** In the editor, save an object with each box of the object and vehicle traits dialogs set alone (`Visible`, `Usable`, `Accessible`, `Locked`, `Coolable`, `Shootable`, `Transportable`, `Pullable`, `Recoverable`, `Flotsam`, `Megaphone`, `Bulldozable`, `Carryable`, `Wreck`, `Parking`) and one person with each equipment of the droplist, and compare the saved u32s; that names the flag bits not established and the person equipment bits. In the game, on Data's freeplay map, log every 50 ms the firefighter's position, `GetEquipment`, `IsCurrentAction("EActionGetEquipment")` and `"EActionUseEquipment"`, and the wreck's `IsFlagSet(OF_PERSON_ENCLOSED)` and `HasEnclosedPerson`, and the enclosed person's position, `GetEnteredCarID`, `IsInjured` and `GetLife`: fetch the shears from an RW twice, from two firefighters, and from the RW driving off; cut a wreck open and order the cutter away half-way; try `Heal` and `Lift` on the enclosed person before the cut. Decides where a person stands to fetch and to cut, how long fetching takes, whether a vehicle keeps its tools, where an enclosed person is while enclosed and where it stands when freed, and whether it can be reached before (T08 item 3, part (c)).
33. **Injury and treatment.** On m15 with mission 15 and a timer logging every 50 ms the treated person's `GetLife`, `GetMaxLife`, `GetHealth`, `IsClassified`, `IsHealing`, `IsDead` and the doctor's `IsCurrentAction("EActionTreatPerson")`: leave one injured person untreated until it dies, time it; treat another to the end, and another but order the doctor away half-way and log whether its life drains again; lift a patient during treatment. Compare the life over time with the map's life, drain and gain. Decides the unit of drain and gain, the maximum life, when a patient is classified, whether treatment stops the drain for good and when it ends, and whether the dead stay injured (T08 item 3, part (c)).
34. **Carrying and arrest.** On m03, with a timer logging every 50 ms the positions and `IsCurrentAction` of an STW's officer, `dealer1`, an RTW's paramedic team and an injured person, and `IsCarryingPerson`, `IsCarried`, `IsLinkedWithPerson`, `IsArrested`, `GetState` and `GetArrestedID`: arrest `dealer1` and order the officer away half-way through the arrest; arrest it, walk it about, put it in the STW, and delete the officer of another arrested person with `Game::RemoveGameObject`; lift a person with the team and get into the RTW, into an RTW whose transport seat is taken, and send the RTW home while the team carries. Decides how long lifting, loading and arresting take and from how far, where a carried or led person stands and whether it collides, what happens to a person when its holder is deleted or ordered elsewhere, `GetState`'s values, and what a holder entering a vehicle does with its person (T08 item 3, part (c)).

35. **Fire.** A probe mod with its own `Specs/materials.xml` and prototypes of one fire child each, on a flat map, with a mission whose `OnStartBurning`, `OnStopBurning` and `OnExplode` log the object and `System::GetTickCount`, and whose timer logs every 50 ms each object's `IsBurning`, `GetBurningStatus` and `GetNumActiveFireChilds`, each person's `GetLife`, `GetHealth` and `IsInjured`, and each vehicle's `GetEnergy` and `IsDestroyed`. Light a source of combustion 1, charge time 0 and a long burn time with `Burn`, and place receivers that differ from one another in one parameter: inside its inner radius, half way to its outer radius, just beyond it, and one at the same distance in x and y but 300 units higher. Then: a receiver of cooling 0 and one of cooling 100 heated and left; one of resistance 40 at distances where the source gives 30 and 60; a person of the `Person` material and a firefighter at the inner radius; a car of the `Car` material at several distances; an extinguisher and a hose on a burning object of known maximum temperature, timed from `EActionExtinguish` to `OnStopBurning`, and the same from 100, 300 and 600 units away; `Cool` on an object beside a fire; a fire child set burning in the editor's instance properties, saved, then set back, and the bytes of its entry compared; and `Burn` followed by `SetTemperature(GetMaxMaterialTemperature())` against `Burn` alone. Decides the law of distance and whether height counts, whether resistance applies to each fire or their sum, what cooling does, the starting temperature and charge, the burn time's unit, the water's unit and reach, where a person stands to spray, how heat hurts persons and destroys vehicles, which byte of a fire child's entry says it burns, whether a fire the map sets burning is reported, and what makes a hydrant (T08 item 4). Since T08 item 4's block on cannons: a TLF, an LPF and the fire boat sent by `Extinguish` and `Cool` at 300, 800, 1,200 and 2,000 units from a burning object, logging `CheckExtinguishDistance`, where they stop and when the fire goes out; decides the cannons' reach and water. And four hosemen joining a GTF through `AttachFireHose`, a fifth sent after them, and one taken off by `RemoveFirehose`, logging each person's position at the connector, `IsConnectorFree` and `GetUsedConnectorPosition`; decides where a hose joins, which connector it takes and what happens to one that finds none free.
36. **Heating, water and spread.** The authored scenes of the T08 item 4 tests, rebuilt in a probe mod: a brazier (combustion 1, maximum 200, charge 0, burn time 1,000, resistance 99,999) with damp and dry wood (combustion 3,000, maximum 150, charge 10, burn time 60, cooling 100 and 0) 150 units on either side; a mission timer lights the brazier with `Burn` and puts it out with `StopBurning` once for 20 s, or four times for 5 s with pauses of 5 s, and logs each wood's `IsBurning` every 50 ms; then the same with a firefighter cooling each wood with an extinguisher from 300 units. And the row: the brazier at x 0, straw at 200, a shed of a straw and an oak fire child 120 apart at 450, dry wood at 720, slate at 900, damp wood at 1,050 and dry wood at 1,500, logging `OnStartBurning`, `OnStopBurning` and `GetBurningStatus`. Run each at game speeds 1 and 2 and time from the brazier's `Burn`. The table in T08 item 4 gives this implementation's ticks: both woods at 21.050 under continuous heat, dry wood alone at 36.050 in bursts, neither with water; in the row straw at 6.050, the shed's straw end at 21.000 and its oak end at 51.450, dry wood at 98.000, the rest untouched. Each difference points at a rule of probe 35.

37. **Fire objects, explosions and harm from scripts.** A probe mod with a prototype of two fire children named `Burning` and `burning` at one place and one named `Exploding` of an explode material, a vehicle prototype with a fire child 100 units ahead of its origin, and a map with two fire objects named `oil` and a virtual object of that name. A mission timer logs every 50 ms each fire object's `IsBurning`, `GetPosition` and, through `GetFireChild`, `IsValid`, and the mission logs `OnStartBurning`, `OnStopBurning`, `OnExplode` and `OnObjectFullburned` with `System::GetTickCount`. Then: `GetFireChild("BURNING")`, `GetFireChild("none")` and `GetFireChild(5)` on it, logging `IsValid` and calling `SetActive(false)` on the missing one; `SetActive(false)` on a burning fire object and on a cold one beside a fire, then `SetActive(true)`, logging `GetNumActiveFireChilds`; `SetTemperature` above the maximum and on one that does not burn, then `GetMaxMaterialTemperature` on a fire child of material `none`; `Restart` on a fully burnt one and `Burn`; `ActorList("oil")` and `FireObjectList("oil")` with their counts; `Mission::GetCounter` for each of the editor manual's 40 names, with a house burning, one fully burnt, a burning car, an exploded one, injured and dead civilians, squad members and gangsters, before and after a coroner removes a dead person; `Explode` on a car and on the prototype above, with `OnExplode` returning false and then true, logging `IsDestroyed` and `GetEnergy` at once and 50 ms later; `Damage` by a third of `GetMaxEnergy` four times, `SetEnergy(0)` and `SetEnergy` above the maximum; `Injure` with a reason, with each bool, and with 250.0f, `Hurt` by a third of `GetMaxHealth` three times and `Kill`, logging `GetLife`, `GetHealth`, `IsInjured` and `IsDead`; `SetResistance(INJUREREASON_FIRE, v)` below and above a person's material resistance beside a fire; and the vehicle driven through a right-angle turn while its fire child burns, logging the fire child's position. Decides how fire children are named and found, what switching off, setting a temperature and restarting do, which lists hold a map's fire objects, what each counter counts, whether `Explode` asks `OnExplode` and what an explosion leaves, how energy and health fall and what `Injure`'s arguments mean, how a script's fire resistance combines with a material's, when `OnObjectFullburned` comes, and whether fire children turn with their vehicle (T08 item 4, script calls).

38. **Objects, positions and units from scripts.** In the editor, save one person with each item of the traits dialog's `Equipment` droplist and compare the saved u32s; that names the six bits T08 did not establish and confirms 0x40 as the pistol and 0x80 as the rifle. In the game, with a mission timer logging every 50 ms: `GetGameObjects` with a name in another case, with a prefix, and with `ACTOR_PERSON` and with `TYPE_PERSON`, logging each list's count and members' IDs; a car and a person hidden with `Hide`, then driven into a trigger, clicked and selected, logging `OnTrigger` and `IsSelected`; `SetRotation` with nine values and from another object, then `GetRotation`; `SetPosition` 500 units up and `UpdatePlacement`, logging `GetPosition`; `FindFreePosition` for a person and a car beside a wall, a parked car and a standing person, with radii of 10, 100 and 1,000, logging the result and the point; `SetObjectsSelectable(false)` with a unit selected, then a click on another and a script's `Select`; `PushActionPutInBase` on a vehicle with a passenger and on a person, logging `OnMissionLeft` and the time; `PushActionPickUp` by a firefighter on a dead animal and by the fire boat on a drowning person, then `PushActionDrop` and `PushActionUnloadPerson`, logging `IsCarryingAnything`, `IsCarryingObjects` and the positions. Decides the equipment bits, what the lists hold, what hiding does, how rotation and placement work, where a free position lies, what turning selection off does, when and how a unit put in base leaves, and how picking up and dropping work (T08 item 3, unit host calls).

39. **The mission's end, its per-tick calls and the level.** In the probe mod, a mission whose `Update`, `GetMissionState`, `OnTimer`, `OnTrigger`, `OnPreAction`, `OnPostAction` and `OnAbortAction` log `System::GetTickCount` and a tick counter the mission's timer advances. Log the order of those callbacks within one tick, with an order given and a timer due in it. From a timer at 10 s, return `MISSION_SUCCEEDED`, and in a second run `MISSION_FAILED`, logging whether `Update`, timers or action callbacks run after it, whether `GetFailReason`, `GetFailComment` and `GetSuccessComment` are called, and the `MissionScoring` the last receives. Pause with `EnableUpdateMissionOnPause` true and false. Return `ACTION_SKIP` from `OnPreAction` for a move and from `OnAbortAction`. Log `Mission::GetCounter` for each of the editor manual's person counters with persons in vehicles, the map's injured, persons injured and killed by script, and after a coroner. Call `AddObjective` twice with one name, `SetObjectiveAccomplished` and `RemoveObjective` on a name never added, and `AllObjectivesAccomplished` with no objectives. Ask `IsDefaultLogicPositive` and `IsDefaultLogicNegative` on mission 01's map with its editor mission conditions met and not. Ask `IsIdle` and `GetNumActions` of a placed civilian following its path; `ExistsFreeVehicle` with each of its last two values 1; `Game::GetFirefighters` with each firefighter kind on the map; `VehicleList` with two different types. Give orders during `StartCutScene`. Read `Weather::GetRainIntensity` at load on maps with and without rain. Count `GetGameObjects("arealight")` after `CreateAreaLightsAroundTrigger`. Decides where in a tick the mission is asked, what ends a mission and what still runs, what `ACTION_SKIP` does, what the counters count and from when, the objective rules, what the default logic answers, what idle means, what `ExistsFreeVehicle` and `VehicleList` take, what a cutscene holds back, the rain at load and what area lights are (T09 item 1).
40. **Pulling debris.** On mission 01, with a timer logging every 50 ms the firefighter's and the Plank's positions, `IsPulling`, `IsCurrentAction("EActionPull")` and `GetNumActions`, and Injured's `IsFlagSet(OF_BLOCKED)`: order `Pull` on the Plank from 50, 150 and 400 units; order the firefighter elsewhere half-way; walk him about after the pull ends; push `PushActionPull` on a person, on a vehicle and on an object another person pulls, and `PushActionStopPulling` with nothing pulled; delete the Plank during a pull. Decides where `Pull` walks a person, from how far a pull takes hold, how long it takes, where the object goes and whether it follows the person, when the person under it loses `OF_BLOCKED`, and what ends a pull (T09 item 1).
41. **Fleeing.** On mission 01, with a timer logging every 50 ms `worker01`'s and `worker02`'s positions and `GetNumActions`: `SetEscapePath` then `SetFleeing(true)` with the worker at the path's start, half-way along and 1,000 units from it, and with actions queued; `SetFleeing(false)` half-way; `SetFleeing(true)` on a person with no escape path; and paths with `SetOnFinishDeleteObject(false)` and without. Decides where a fleeing person joins its path, at what speed it runs, what happens to its actions, what happens at the path's end, and what a person without an escape path does (T09 item 1).
42. **Music levels.** A probe mod with its own `Audio/Soundtracks/soundtracks.xml`, whose pieces are tones of distinct pitch and known length, and a mission whose timer calls the audio functions while the game's output is recorded by loopback: `PlaySoundtrack` without a second argument and with 0.0 and 0.5; `SetMusicLevel` before any soundtrack, to a level the piece playing lists with `start`, with `fade_sync`, with none, and to a level no piece has; again during a fade; pieces whose `next` is their own id, another piece's, `prev` and `stop`; a transition with `return="0.0"`, as one of soundtrack 7's has. Decides what `PlaySoundtrack`'s second argument is, how long a fade lasts and whether `fade_sync` starts the new piece where the old one was, what a level without a transition does, whether a repeating piece has a gap, and what `return` does (T09 item 4).
43. **Distance, direction and ambient sounds.** On a flat probe map, a looping tone of known level started by `PlaySample3D` at 0, 500, 1,000, 2,000, 4,000, 6,000 and 8,000 units from the camera and recorded by loopback, with the camera raised and lowered between runs and the tone placed under its eye and under the point it looks at; the tone to the left of the view, to the right and behind it, and moved past with `UpdatePos`; then an ambient sound of a tone with the camera over its outline, at its edge and 1,000 to 6,000 units outside it; and all of it again with `soundMaxDistance` in `em4.cfg` set to 3,000. Decides the law and reference distance of attenuation, where the listener is, whether height counts, the pan law, Doppler, how an ambient outline is heard and what `soundMaxDistance` does (T09 item 4).
44. **Voices and sound numbers.** A mission logging what 40 calls of `PlaySample` and `PlaySample3D` in one tick return; `StopSample` on a number whose sound has ended, on one never returned and twice on one; 40 looping tones started together and then one more, recorded by loopback; a looping `PlaySample3D` attached with `AttachSound` to a car that drives off and is deleted with `Game::RemoveGameObject`, and another unattached with `UnattachSound` before the delete; `UpdatePos` with its bool true and false; `SetVolume` above 1. Decides how sounds are numbered, how many play at once and which gives way, what stopping an unknown number does, whether an attached sound follows its object and ends with it, and what `UpdatePos`'s bool means (T09 item 4).
45. **Comments.** `PlayComment` twice in one tick and once more while one speaks, logging `IsCommentPlaying` every 50 ms; a name whose file is missing from `Lang/<language>/Supervisor` with `s_language` set to a language without it; music and samples recorded by loopback during a comment. Decides whether comments wait, replace each other or are dropped, whether a missing one falls back to English, and whether music and sounds are lowered under speech (T09 item 4).
46. **What the campaign missions ask of the level and their objects.** In the probe mod, on mission 01's map, a mission whose timer logs every 50 ms `Game::GetTime(h, m, s)` and `Game::GetTime()` beside `System::GetTickCount`, before and after `SetTimeSpeed(0)`, `(1)` and `(60)`; `Math::rand()` ten times in `Start`, on two loads of the map and after a restart; `Mission::SetCounter`, `IncCounter` with one and two arguments, and `GetCounter` on a new name and on `Injured Persons`; `StartCountDown(5)` with `OnCountDownEnded` logging the tick count, a second `StartCountDown` half-way, and `StartCountDown(0)`; `System::Error` followed by a `System::Log`; `GetGameString` on `SUPERV_M01_OBJ03` and on a name the language files lack. On a worker: `SetLife` and `SetHealth` at 500, 0 and above `GetMaxLife`, logging `IsInjured`, `IsDead` and `GetLife`; `SetEnteredHouseID(7)` and whether the worker can then be ordered or seen; `SetCommandable(false)` and an order given to it. On a parked car: `SetSmoking(true)` with `SetSmokeLevelDuration(1)` and `(100)`, watching for flames and `IsBurning` over 120 s. `GetActors(ACTOR_PATH)` and `ActorList(ACTOR_VIRTUAL)`, logging each actor's name and the order; `GetPosition` of a virtual object; `CollectObstaclesOnTrigger` with a list that already holds objects, and its answer with none inside; `CollectObstaclesOnVirtualObject` without types; `GetNumInjuredPersonNotOnTransport(true)` and `(false)` with injured persons lying, carried and in an RTW. Decides the day clock's speed and what `GetTime()` counts, the random generator and its seed, the counters a script sets, the countdown, what `System::Error` does, the game string text, life and health from scripts, what a house ID, commandability and smoke do, the order of lists by type, a virtual object's position, what the collect calls answer and replace, and what the argument of the injured count changes (T09).
47. **The faults missions 8, 9 and d01 run past.** In the probe mod, a mission whose `Start` logs a line after each of: `if (v.!IsCivilCar())` on a civilian car and on a police car, logging which branch ran; `x = (int)2.5f);` then `x`; a global `const char HALFWAY = "halfway";` logged with `%s` and with `%d`; and a `switch` on a string holding `case "gate": ... break; const char HALFWAY: { System::Log("halfway"); } break;`, called with `"gate"` and `"halfway"`. On mission d01, drive the convoy through the `halfway` trigger and watch whether hint 9 still shows. Decides whether `v.!f()` negates `f()`, whether a `)` too many before `;` is skipped or fails the statement, what a `char` initialized from a string holds, and whether the declaration in d01's switch is a label (T09).
49. **Armed persons.** In the probe mod, on mission 01's map, a gangster with a pistol given `SetBehaviour(BEHAVIOUR_GANGSTER_ATTACKSQUAD)` and a policeman walked toward it from 1,500 units, logging every 50 ms `GetPosition` of both, `IsCurrentAction("EActionShoot")`, `IsAiming`, `GetAimTargetID`, the policeman's `GetHealth` and `IsResorting`, and a civilian's `IsResorting` at 100, 300 and 1,000 units; repeated with `SetShootRange`, `SetShootPower`, `SetShootFrequency` and the map block's reaction range, spread and sight angle each changed alone, the policeman behind the gangster, `ATTACKSQUAD_SMART`, `ATTACKALL`, a psychologist with and without `SetShootAtPsychologist`, `SetPrimaryTarget` on a person and on a house, `SetNeverResort`, and `SetResistance(INJUREREASON_SHOT, 40)`; `PushActionShoot` at a person, at a vehicle and from an unarmed person; `OnHit` logging its arguments and returning false; `GetBehaviour` after each `SetBehaviour` and `GetVehicleType` after `SetVehicleRole(VT_GANGSTER_GETAWAY)`, printed as numbers; a person resorting after a water cannon's spray or a fire nearby, and for how long. Decides the distance and moment an attack starts, the target chosen, when a shot hits and what it takes, the shot rate, how long a person resorts and what starts it, what `OnHit`'s answer does, the values of `BEHAVIOUR_*` and `VT_GANGSTER_GETAWAY`, and, with the map's blocks dumped beside it, which behaviour the map's index names and what the flag after the flee range is (T08 item 3). Since T09's campaign calls, also: `GetBehaviour` before any `SetBehaviour` on a gangster of each index the maps use, which here counts the box's ten labels from the end of their run in `Em4.exe` (0 `ATTACKALL`, 5 `CIVILUNARMED`, 9 `THROWMOLOTOV`); and `IsSquadInRange` and `IsPoliceSquadInRange` with the policeman walked toward the gangster, inside a car within the range, and with a squad car alone in range, which here measure in x and y to squad persons outside vehicles.
50. **Actions, paths and the parts of objects the campaign missions use.** In the probe mod, on mission 5's map, logging every 50 ms the positions and facings of `train` and `waggon`, `GetNumActions` and `IsCurrentAction` for a list of names: `AddTrainWaggon` on the waggon, on the train itself, on a person and on a waggon a second train holds; then `PushActionUsePath(ACTION_APPEND, "trainpath1", speed)` with speeds 0, 3 and 12, with the train first placed off the path's start; through `trainpath1`'s bends, whether the waggon keeps its gap and how it turns; `Game::RemoveGameObject` of the train and, in another run, of the waggon. A mission whose `OnPreAction`, `OnPostAction` and `OnAbortAction` log their names and whose `OnPathFinished` logs its path and object and returns `PATH_DEFAULT`, `PATH_STOP`, 1, 2 and 7 in turn, for a use-path action on `trainpath1` and on the delete-at-end `trainpath2`, for an object set on a path by `SetObjectPath` and for a fleeing person's escape path. A person given `PushActionUsePath` while inside a vehicle and while carried. `PushActionNOP(ACTION_NEWLIST)` on a person walking a map path, then `PushActionWait(ACTION_REPLACEFIRST, 1.f)`, logging the action names and where the person goes. `PushActionInterruptAnim(ACTION_INSERT, "cough")` on a walking person, logging `IsCurrentAction("EActionSwitchAnim")` and the tick it ends, then with a name `adult_anim.vmo` lacks. On the tutorial's map, `transaid`'s `GetNumPassengers` and `GetNumTransports` after each `AddSquad`, where its squad stands when it drives and after `PushActionUnloadTransEvac`, `RemovePassenger` on a squad member, and what deleting the vehicle does to them. On mission 10's map, `HasParticleEffectEnded` on a firework at load, after `StopParticleEffect`, and every 50 ms after `StartParticleEffect` until it answers true, and the same on a smoke effect that emits continuously. On mission 17's map, an ice floe's position every 50 ms with a boat or a person in its way. On d03's map, `GetChildID(0)` to `(15)` on the tent, and `OpenDoor` and `CloseDoor` with each answer, a bed's ID and 999, with `IsDoorOpen` if it exists. Decides a waggon's gap, turning and what deleting either does; what a use-path action's speed counts in, where it joins its path and its engine names; when `OnPathFinished` is called and what other answers do; what `PushActionNOP` and an interrupting animation are called and how long the animation lasts; whether a squad takes seats and where it goes; when a particle effect has ended; whether an object on a path stops for movers; and which children `GetChildID` counts (T09). Since T09's campaign calls, also, on mission 11's map, logging every 50 ms: `PushActionMoveToPoint` of the plane to a frame at speeds 1 and 4, with the frame moved and turned after the push, logging the plane's position and facing, `IsCurrentAction("EActionMoveToPoint")` and `OnPostAction`'s parameters; the four-argument form with 0, 3.5 and 20, as missions 8 and 14 pass; `SetSpeed(4)` before it, and on an object following a path; `PushActionTurnTo` with 0.5 and 20 as its third number, timing the turn; and `PushActionSwitchAnim` with `cough`, logging `IsCurrentAction("EActionSwitchAnim")` until it ends. Here a move to a frame goes straight, at 50 units a second a speed unit, to where the frame stood when pushed, without its facing, and the fourth number, a turn's third and the speed of an object on no path are not read.
51. **Sounds the engine plays.** In the probe mod, with the output recorded by loopback and a mission logging every 50 ms: persons of each `Gender` and of `Voice` -1, 0, 1, 2 and 3, each selected, then given one command of `Specs/audiocommands.xml` five times; a vehicle called by its crew, called from a freeplay base, emptied and arriving; a person injured by fire and by a collapse, shot, contaminated, carried, treated, set fleeing and killed, and two of those in one tick; a campaign mission started through its briefing screen and with it skipped, with `s_language` set to a language that lacks the briefing; `EnableBlueLights(true)` and `(false)` on a Data vehicle, and on one after `SetSirenFile`; B pressed with a vehicle selected, with a person selected and with two vehicles of which one is lit, logging `IsBlueLightEnabled`; a vehicle of each Data department called and arriving, logging its lights; a map saved with a vehicle's lights on; a script's `Injure` with `INJUREREASON_SHOT` and a freeplay casualty falling; the game paused while music, a comment and a looping sample play. Decides which events answer and in whose voice a vehicle answers, which sample of a list is heard, whether answers and briefings are placed, which folder a `Voice` without one speaks from, which scream a person gives for several harms at once and when, when and from where the briefing plays, whether the sirens follow the blue lights, which `Emsiren` each vehicle sounds and from which tick, whether the engine switches blue lights itself, what B does to a selection, whether a map starts lights on, which scream a script's shot and a freeplay fall give, and what pausing holds (T09 item 4).
52. **Language files, fonts and the HUD.** A probe mod with `Lang/en/command.xml` holding only `Heal` with new text, and a `gui.xml` that defines a name `mainmenu.xml` also defines; a mission whose timer logs `GetGameString` of `Arrest`, `Heal`, the shared name, a text holding `\n` and `§` marks, and a text longer than the buffer, with a non-ASCII character at the cut. Then, at 1024×768 and at 1600×1200, screenshots: the navigator, vehicle browser, a hint, the objectives and both mission result dialogs; a firefighter selected beside a fire truck and away from it, with the command bar captured each time; each speed button clicked while running and while paused, with `System::GetTickCount` logged against `Game::GetTime`; each department button clicked with the vehicle browser open; and a dialog in the probe mod naming `x_nos3tc.dds` that is installed only as `x_nos3tc.tga`, a define called after another that sets the same attribute, and an element with `y` given twice. Decides whether a mod's language file replaces Data's whole or string by string and which duplicate wins; what `GetGameString` does with escapes, marks and a short buffer; how the dialogs are placed and whether they scale; which commands the bar shows (here the first 20 of the object's list, the rest in the panel) and in what order; the rates of the speed buttons (here 1, 2 and 4, the pause button toggling) and whether one unpauses; whether the department buttons filter the browser (here they do nothing); where and for how long a hint shows (here `HelpTextWindow.xml` for 10 s); what `charspaceh` counts (here tenths of a unit); the `.dds`/`.tga` swap; which of two calls and of a repeated attribute wins (here the later call and the first attribute); and the draw order of a dialog's elements (here later siblings first, so the background that comes last is drawn under the rest) (T09 locale, fonts and HUD). Since T09 item 3's keys and windows, also, with a mission logging `Camera::Get` and `GetRotation` every 50 ms: each camera key of `Specs/keys.xml` held for 2 s at two `e4_scrollspeed` values, and held until it stops against `e4_mincampitch`, `e4_maxcampitch`, `e4_mincamz` and `e4_maxcamz`; N and M pressed five times with some units busy and some idle, noting which unit the view centres on; the keypad's Enter and the main Return; the objectives window screenshotted at the mission's start, after Tab and after its button, with `IsObjectivesWindowOpen` logged; the mouse rested on a button with a tooltip and screenshotted every 100 ms for 2 s, with `ui_tooltipfadetime` 1 and 0; the success dialog after successes that rate each row 0, 0.5 and 1 and score 47; the minimap screenshotted while a vehicle drives across the map; a command that calls `ScriptInterface::ShowMessageTickerTextForSinglePlayer`; and the HUD at 1600×1200 on a display set to 150 %. Decides the camera keys' rates and limits and the tilts' sense; which unit the jumps take and what counts as idle; what each Enter does; where the objectives window starts and rests when closed, and whether scripts hear it open; a tooltip's look, delay and fade; how a rating fills its scale and which grade image and medal it shows; how the efficiency is written; how `Maps/<map>.dds` lies over the world; where the message ticker shows; and whether the HUD scales with the display (here the keys slide the view its distance a second, tilt 30 degrees a second with PgUp steeper, and halve or double the distance a second, the limits measured above the point looked at; the jumps take the next selectable unit in spawn order, idle meaning without an action; Enter is the keypad's; the window starts closed, raised until its button's row shows, and `IsObjectivesWindowOpen` answers false; a tooltip shows at once, unfaded, in `arial_8_bold` on a dark box; a rating lights that share of the first `imagewidth` texels of its scale, the efficiency is the score beside the percent sign `MissionResult/background.dds` carries, and the grade images and medal are not drawn; the minimap and ticker are not built; and a dialog unit is a window unit, the display scale that Windows gives apart from the pixel density not applied).
53. **What the campaign missions ask of lists, persons, vehicles, open houses and settings.** In the probe mod, a mission whose timer logs every 50 ms: `ContainsSquad`, `ContainsPoliceSquad` and `ContainsNonSquad` of a `GameObjectList` holding only squad cars, only a civilian car, a squad member that `Game::RemoveGameObject` then deletes, and a crate; `PersonList(ROLE_SQUAD)` and `PersonList(ROLE_CIVILIAN)` with squad members in a vehicle and out, logging each ID in order; `PushIgnoreEnergy` on a civilian standing in a fire, logging `GetLife` and `IsInjured`, then a shot, `Hurt` and `Injure` on it, two pushes and one pop, and a pop with none pushed; `Vehicle::SetMaxEnergy(3500)` on a car at 5,000 and above its energy, logging `GetEnergy` and `GetMaxEnergy`; `GetUserData` on an object never given one; `OpenHouse::GetEntranceDoorID` on `bank_k`, whose two doors both have `Entrance` 1, and on a house with none; `NumSquadPersonsInside`, `NumNonSquadPersonsInside` and both lists with a person the map places inside, one walked in with a command and one put in with `SetEnteredHouseID`; `System::GetEnvInt` of `e4_detaillevel` at each detail setting, of `e4_difficulty` and of a name `em4.cfg` lacks; `SetPlacementNone` on an object 250 units below the ground, then `UpdatePlacement` and a move, logging its position; and, as mission 8 does, `PushActionAppear(ACTION_NEWLIST, 25.f)` on a barrel so placed, logging its position and `GetNumActions` until it is idle. Decides which objects count as squad, police and non-squad and whether deleted ones do, a list by role's order and reach, what ignoring energy spares and what an unmatched pop does, what a new maximum does to the energy, where user data starts, which of two entrances is taken, who is inside a house, what the settings answer, what placement none leaves to `UpdatePlacement`, and what `PushActionAppear`'s number is (T09). Here squad cars count for the lists, deleted members and other objects do not, a list by role holds persons in vehicles too in spawn order, ignoring energy spares the fire's heat alone, a new maximum lowers the energy to it, user data starts at 0, the first entrance is taken, a house holds only those a script put in it, the detail level is 0 and other settings fail, and an object without placement stays where it is.
54. **The score, the comments and the campaign's next mission.** In the probe mod, on mission 01's map with its scoring table, a mission that succeeds from a timer and whose `GetSuccessComment` logs `Efficiency`, `TimeResult`, `BudgetResult`, `ThingsResult` and `PersonResult` times 1,000, then `GetDefaultCommentForEfficiency` of 0 to 1 in steps of 0.05. Succeed at 2, 5, 10 and 15 minutes of game time, and once at 5 minutes with the game speed raised; after spending 2,000, 2,950, 5,000 and 7,500; with 0, 2, 4 and 6 persons injured, 1 and 2 dead, and with a crate and a car burnt. Then with a `GetRating` that returns 0.5 and logs when it is called, and with no `GetSuccessComment`. After each, note the result screen's figures and the score `Save/campaignprogress.xml` keeps. Succeed mission 1 a second time from the mission menu with a lower score and read which score the file keeps. Succeed mission 20 and each of d01 to d03 and note what the game offers next. Succeed one of an award's missions at 90 % or more, then all of them, and note when the award is granted. Decides how a row rates between its min and max, whether the rows make a weighted mean, how and when `GetRating` enters, whether the time row counts game time and the budget row the money spent, whether the score is cut or rounded, the default comment's bands and whether A or B is said, what follows the final and special missions, which score a repeat keeps, and when an award is granted (T09). Here a row rates 1 at or below its min, 0 at or above its max and linearly between; `Efficiency` is the rows' mean weighted by their factors, times `GetRating`, called at the success; `TimeResult` and `BudgetResult` are their rows' ratings, `ThingsResult` and `PersonResult` the weighted means of the burnt rows and of injuries and deaths; a mean over no factor is 1; the rows count the `person injuries`, `person deaths` and burnt counters, the minutes of simulated time since the map loaded and the money spent; the score is cut to whole percent; the default comment is `SUPERV_RES01A` from 0.8 up and each fifth below one grade lower, always the A wording; the next mission has the least order above, never the tutorial, and none follows a final mission, the tutorial or a failure, so d01 leads to d02 and d03 and nothing leads to d01; a later success's score replaces an earlier one; and no award is granted.
55. **Freeplay's events.** In the probe mod, on Data's freeplay map in endless mode, with a mission whose timer logs every 50 ms `Game::GetTime`, the money, and each person's and object's ID, name, role, `IsInjured`, `GetLife`, `IsBurning` and position when one changes: play an hour sending no units, and an hour sending units to each event, noting each event's announcement, time and place, each points and failed message and each subsidy. Play the first ten minutes twice from the same start and once after restarting the game. Then, with a copy of `fp_params_endless.xml` in the probe mod, all events but one disabled and `GlobalEventFrequencyFactor` 10, for the fall, the random fire, the cigarette and the earthquake in turn; once with `Seed` 1; and once with `MinDurationBetweenEvents` 0. Decides who a medical event befalls (walkers, idle persons, named ones, which roles), whether they stop and how fast they lose life; what the random fire lights and how many of its fire objects; how far from its smoker a cigarette lands and whether the smoker is part of the event; how many houses and persons an earthquake takes; how the frequencies, the factor, the boost, the waits and `MaxIdleDuration` become timing, and whether an event with nowhere to go still waits the minimum; whether a run repeats and what `Seed` does; which event a fire belongs to when it spreads; when an event is won or lost (a death, a person gone, a house burnt down, a casualty driven off by any vehicle); which file's scores endless freeplay pays and when the `NoHouses` score applies; and when the subsidy is paid (T09 item 2). Here a medical event befalls a civilian named nothing or `Unnamed`, unhurt, free and without orders, who leaves its path and is injured as `Person::Injure` injures, losing 2 life a second on Data; the random fire lights every fire object of an unburning object or house; the cigarette lights such an object within 500 map units of a bystander in x and y, and the smoker is not part of the event; the earthquake takes from half to one and a half times each average, evenly, rounded, of houses and bystanders anywhere on the map; from the first wait on, each tick starts an event with the chance the frequencies give a tick, the first's multiplied by the boost, drawn as 30 bits from the scripts' `Math::rand`, which `--freeplay` seeds and `Seed` does not; the minimum wait follows a draw that found no place too; a fire joins the first running event whose burning fire object reaches one of its fire objects with its outer radius in x and y; an event is lost at once when a casualty dies or is deleted or one of its objects burns down, and won when its fires are out and its casualties have left the map alive in a vehicle returning to base; it scores `freeplayparameters.xml`'s points, the `NoHouses` score when no house burned in it; and no subsidy is paid.
56. **The camera.** In the probe mod, a mission whose timer logs `Camera::Get`, `GetRotation` and `GetDirection` every 50 ms: `StartTransition` to a camera location over 2 s with each pair of `stopSmooth_` and `startSmooth_`, logging when `OnCameraTransitionFinished` comes against the tick's timers and countdown; a second transition started while one runs, and `SetCameraToLocation` during one; `StartTransition(Vector, float, float, float, float, float)` at a point with heights 500 and 3,000; `GetRotation` with the camera turned, tilted and rolled; `StartCutScene`, a transition, then `EndCutScene(true, 2.f)`, `EndCutScene(true)` and `EndCutScene(false)` in three runs; `ShowBlackBars`, `HideBlackBars` and `CloseBlackBars(1.f, 2.f)` with durations 0 and 1, screenshotted every 100 ms; the camera keys, the wheel and Home pressed during a cutscene and during a transition outside one; Home with units called to two places, with none called, and after `DisableCameraXYMovement` with and without `EnableEntryPoint`; the camera driven to the map's edge with `SetMapBoundsBlockCamera` true and false, and a transition past the edge; `StartCamShake(1.f, 2.f)`. Decides a transition's easing and when its end is told; what `EndCutScene` restores and how; the bars' duration, look and timing; what the six-number `StartTransition` means; whether the player may move the view during a cutscene or a transition; where the entry point is and when the jump is allowed; the camera's bounds; and what a shake does (T09 item 3). Here the eye and the angles move evenly, the yaw the shorter way, eased by smoothstep at the ends given as smooth; the end is told after the tick's timers and countdown; `EndCutScene(true, d)` goes back to where the cutscene began by a transition of d s; a bar duration of 0 takes `e4_blackbar_fadetime`'s 3 s; the bars, `e4_blackbar_height` 128 units, slide in and out, and closing ones meet in the middle, hold for their black time and clear at once; the six-number form looks at the point from that height, or from straight above where it cannot look down at it; `SetCameraToLocation` stops a transition without telling its end; the player's view and jump are refused while a cutscene or a transition holds the camera; the entry point is the last call's target, looked at from the camera's height and angles; the map's bounds are not read and a shake is traced only.
57. **Saves.** In the probe mod, on mission 01's map, a mission whose timer logs every 50 ms `Game::GetTime`, a draw of `Math::rand`, a global of each kind and a counter it changes, with an interval timer of 0.5 s and a single timer of 30 s, and whose `SerializeTo` and `SerializeFrom` log what they write and read and leave one global out. With a person walking with two waits queued behind its move, a vehicle driving with passengers, a fire spreading and an object falling, press F5 at 20 s, play 30 s, press F9 and play the same 30 s again; then restart the game, load the save from the menu and play on. Press F5 during a cutscene, during a camera transition and while a script's `OnTimer` runs a long loop; save under one mod and load under another; note the file F5 writes, its folder, and whether F5 again overwrites it; and search the file for a global's distinctive number and text. Decides whether saving calls `SerializeTo` and loading `SerializeFrom`, and when against `Start`, the timers and the camera; whether a global `SerializeTo` leaves out comes back; whether `Math::rand`, the timers' remaining time, an action's progress and queue, a falling object, a fire and freeplay's next event go on as if the game had not stopped; whether saving is refused or put off in any state; where the quick save goes and how many there are; what a save made under another mod does; and what the `.e4s` header's 2 and 1,993 are (T09 item 5). It also decides whether original saves can be imported, which stays open until it is run. Here neither callback is called and every variable of every loaded script comes back, so mission 01's `SerializeFrom` never reads `System::GetTickCount`; the RNG, timers, actions, paths, bodies, fires and freeplay's generator come back as they were, so a resumed run reaches the uninterrupted one's digest; saving is refused only while a script or a command runs or a callback's changes are recorded, never between ticks, so F5 saves during a cutscene or a transition; F5 overwrites one quick save, `quicksave` in OpenEM4's own saves folder, and F9 loads it on the map it was made on, the view looking at where the saved view meets the ground; a save made on another map, other script files or another build's host types is refused.

### First probe run

2 December 2026, on the [Windows reference machine](OpenEM4-Windows-Baseline.md), English Steam Deluxe, `Em4.exe` SHA-256 `58be708110c4ff07f59833a040726e4a9f6cb2b804f8e14040b06cde1893b536`. The mod `OpenEM4 Probe`, which `tools/probe/install.ps1` writes, is Data's campaign with mission 1's script replaced by `tools/probe/probe.script`, and `probecmd.script` in `Scripts/Game/Command`. A new campaign was started and left without input for 210 s. The mission creates its own persons, vehicles and objects on `m01.e4m` and orders them about from a 0.5 s interval timer, one step per firing, as `PbStep` lists. Results are the `PRB` lines of the game's `logfile.txt`. The run's copy is `tools/probe/run2.log`, kept local. EngineProbe tracing was off.

Run once in full. An earlier run gave the same lines for its first 9 s and then closed (see Errors). Times are `System::GetTickCount`, which steps by about 16 ms. A `bool` logged with `%d` carries junk above its low byte, so read the low byte.

**Tick and game speed (probe 8).** `Update` and `GetMissionState` each ran 10 times per firing of the 0.5 s timer, 3,600 times in 360 firings. A tick is 50 ms. After `Game::SetGameSpeed(2.0f)` the firings came 250 ms apart, still with 10 calls each, and a person still walked 10 units a tick. Speed 2 is twice as many ticks.

**Timers (probe 8).**

- `OnTimer`'s second argument is the timer's period, for periods of 0.5, 0.2, 1.0 and 0.01 s.
- A single timer of 0.01 s fired on the next tick.
- Timers due on one tick fired in the order of their names, not of their starts. `tb` was started before `ta` and `ta` fired first, at both game speeds. The four due together fired as `ta`, `tb`, `ti`, `tr`.
- A single timer started again inside its own callback fired one period later.
- `StopTimer` inside an interval timer's own callback stopped it, and `TimerIsStarted` then gave false. It gives false for a name never started.
- Pause was not tested.

**Locals, strings and returns (probes 5, 6, 11).**

- An `int outer = 2` in an inner block replaced the outer `outer`, which read 2 after the block. The block's own local was readable after it. `int a = 1; int a = 5;` gave 5. An uninitialized `int`, `float` and `bool` read 0.
- A literal passed as `const char*` matched `case "abc"`, `== "abc"` and a `const char[]` constant. The same text in a `char[16]` filled by `snprintf`, passed the same way, matched none of the three, though `%s` printed it as `abc`. The names the engine passes to `OnTimer` matched their `case` labels. Why the built string fails is not established.
- A `bool` and an `int` function without `return` gave 0 and logged no error.
- `7 / 2` is 3, `7.f / 2` 3.5, `(int)(-3.99f)` -3 and `-7 % 3` -1.

**Errors (probe 11).** A call the engine cannot resolve fails when its statement runs, not when the file loads. The log gets `Error: ...`, the file with `LINE:` and `!!!Error recovered!!!`. The rest of that function does not run: the line the probe logs after its call of an undeclared function never appeared. Timers, callbacks and the mission went on, and the mission ended through `MISSION_SUCCEEDED`. The first of six errors opened a dialog that held the game for 35 s until Ignore was clicked. The other five opened none. On the earlier run the game closed after its first error, `2.5f * a` on a `Vector`. What closed it is not known. Syntax errors, division by zero and what happens to actions pushed before an error were not tested.

**Vector (Probe A).** `a + b`, `a - b`, `a * 2.5f`, `GetLen` and `GetNormal` work. `2.5f * a`, `a / 2.f`, `a += b`, `a == b` and `a * b` are errors of the form `operator/ not defined for Vector`, and `-a` fails as `Can't call Vector::Vector(NULL)`. No installed script uses any of the six. The precision test was not run.

**Names and lookups (probes 2, 22, 38).**

- `Game::GetGameObjects(name)`, `Game::GetActors(name)` and `HasCommand` ignore case. After `AssignCommand("ProbeCase")`, `HasCommand` holds for `ProbeCase`, `probecase` and `PROBECASE`, and `Game::ExecuteCommand("probecase", ...)` runs `ProbeCase`.
- A name two objects share returns both (`Debris`).
- `GetGameObjects()` gave 985 objects on m01, and `GetGameObjects("Unnamed")` 962 of them. `GetGameObjectsWithPrefix("hydrant")` gave 4.
- `GetActors` returns more than virtual objects. `target_church` and `move_plank` gave a trigger, whose `GetType` is 2048, a value no `ACTOR_*` constant the scripts use holds. `traffic_1_1` gave a virtual object (64), `run_worker01` a path (256) and `hydrant01` an object (2).
- `GetType` returns the `ACTOR_*` value, 16 for a person and 8 for a vehicle, not the `TYPE_*` one.
- On m01 at load, `Mission::GetMoneyLeft` is 7,500, the campaign's budget for the mission, and `Game::GetTime` 16:38:07. The counters `Injured Persons` and `Burning Objects` are 2 and 1.

**Constants (Appendix B).** As logged with `%d`:

- `ACTION_*`: APPEND 0, INSERT 1, INSERTAFTERFIRST 2, NEWLIST 4, REPLACEFIRST 5. CONTINUE 0, SKIP 1.
- `ACTOR_*`: FLOOR 1, OBJECT 2, HOUSE 4, VEHICLE 8, PERSON 16, VIRTUAL 64, PATH 256, OPEN_HOUSE 8192, SPAWNPOINT 16384.
- `TYPE_*`: OBJECT 1, PERSON 2, HOUSE 3, VEHICLE 4, OPEN_HOUSE 5.
- `ROLE_*`: CIVILIAN 1, SQUAD 2, GANGSTER 3, DROWNING 4, ANIMAL 5.
- `MCC_*`: HALT_CONTINUE 0, IGNORE_CONTINUE 1, HALT_DONE 2.
- `MISSION_*`: RUNNING 0, SUCCEEDED 1, FAILED 2. `PATH_DEFAULT` 0, `PATH_STOP` 3. `PERSONSTATE_NORMAL` 0. `OBS_HALFBURNED` 2, `OBS_FULLBURNED` 4.
- `TARGET_*`: ANY 0, EQUIPMENTDOOR 1, PASSENGERDOOR 3, REARDOOR 4, ENGINE 6, EXTINGUISH 7, LOADUP 14, TREATMENT 17, UNLOAD 18, FOLLOW 22, TOUCHPERSON 30, USE 31.
- `EQUIP_*`: NONE 0, FIRE_EXTINGUISHER 1, SHEARS 2, CHAINSAW 4, JUMPPAD 8, ROADBLOCK 16, FLASHGRENADE 32, PISTOL 64, RIFLE 128, FIREHOSE 256, FIREAXE 512, EMERGENCY_CASE 1024.
- `INJUREREASON_*`: UNKNOWN 0, FIRE 1, SHOT 2, ENERGY 3, DROWN 4, CONTAM_ATOM 5, CONTAM_CHEM 6, CONTAM_BIO 7.
- `PT_*`: NOSQUAD 0, ENGINEER 2, FIREFIGHTER_NORMAL 3, FIREFIGHTER_MASK 4, FIREFIGHTER_ABC 5, SHOOTER 7, SHARPSHOOTER 8, PSYCHOLOGIST 9, SCOUT 10, POLICEMEN 11, DOCTOR 12, PARAMEDIC 13.
- `OF_*`: PERSON_ENCLOSED 0x1, USABLE 0x4, TRANSPORTABLE 0x10, PULLABLE 0x20, ACCESSIBLE 0x40, COOLABLE 0x80, SHOOTABLE 0x100, CUTABLE 0x200, USABLE_WITH_MEGAPHONE 0x400, RECOVERABLE 0x800, FLOTSAM 0x1000, HIDDEN 0x2000, CARRYABLE_BY_BULLDOZER 0x8000, HAS_FIRE_EXTINGUISHER 0x10000, HAS_SHEARS 0x20000, HAS_CHAINSAW 0x40000, HAS_HOSE 0x80000, HAS_JUMPPAD 0x100000, HAS_ROADBLOCK 0x200000, HAS_FLASHGRENADE 0x400000, HAS_FIREAXE 0x800000, BLOCKED 0x80000000.
- `VT_*`: NOSQUAD 0, FIREFIGHTERS_RW 7, POLICE_STW 17, AMBULANCE_RTW 24, ALL_SQUAD_VEHICLES 500.

`EQUIP_PISTOL` and `EQUIP_RIFLE` agree with the 0x40 and 0x80 T08 took from the maps. That a map stores the other equipment and the flags in these same bits is likely and not shown.

**Created objects (probes 7, 15).**

- `Game::CreatePerson` and `CreateVehicle` return a valid wrapper standing at (-65500, 65500, -65500).
- A new ID is above every ID in use. Five persons made in one callback got 103573, 103575, 103577, 103579 and 103581. The map's spawn points take IDs in between as the mission runs.
- A removed person's ID was not given to the next person created.
- A created firefighter holds `MoveTo`. `GetRole` is 2 for the squad prototypes and 1 for the civilian.
- A created RTW has energy and maximum energy 5,000 and `GetVehicleType` 24. It has no seats: `GetFreePassengers` and `GetFreeTransports` are 0.
- `SetPosition` moves a person or vehicle at once, and `GetPosition` reads the new place in the same callback.
- The barrel made with `Game::CreateObject` did not move on `SetPosition`. `OnStartBurning` a tick later and a firefighter's route to it 127 s later both gave the creation point. Whether the four wood piles moved is not known.
- `IsValid` on the wrapper of a person removed 143 s before gave false and logged no error. `GetID` on such a wrapper, a wrapper of the other class and a kept pointer were not tested.

**Moves (probes 10, 12, 23, 25).**

- A `PushActionMove` to a point reaches the action callbacks as `EActionFindPath`: `OnPreAction` on the next tick, `OnPostAction` at arrival. `Parameters[0..2].iValue` are the bits of the target's x, y and z as floats. Straight after the push `GetNumActions` is 1 and `IsCurrentAction("EActionFindPath")` true.
- Other actions put an ID in `Parameters[0].iValue`: the vehicle for `EActionEnterCar`, the person for `EActionTreatPerson`, `EActionArrestPerson` and `EActionLinkPerson`, the object for `EActionCool`. `EActionExecuteCommand` gives 0, the childID and the target's ID. `EActionWait` gives zeros.
- A firefighter and a policeman walk 10 units a tick, 200 a second. A civilian and a doctor walk 5. A firefighter given an extinguisher by `SetEquipment` and a policeman leading an arrested person walk 5. Persons move at full speed from the first tick to the last.
- The RTW gains about 1.85 units a tick each tick up to 37.1 units a tick, 742 a second, after 20 ticks. It stops on its target without slowing. Ordered to a point 1,000 units behind it in its lane, it reversed all the way at 18.55 units a tick.
- A vehicle's heading follows its direction of travel within two ticks. It turned back in 0.6 s.
- A wait of 1.5 s ran 1,500 ms from `OnPreAction` to `OnPostAction`. One tick passes between an action's `OnPostAction` and the next one's `OnPreAction`.
- `ACTION_NEWLIST` on a running move calls `OnAbortAction` inside the push. The person goes on from where it stands.
- A person sent to a point another person stands on gets a new target 53 units away, (-1837.5, -212.5) for (-1800, -250), and `OnPostAction` gives the new point. Of two persons sent to each other's places, the second ended its move on the next tick without moving in two cases of three.
- Persons walk round standing persons. The RTW drove round a car parked in its lane, 1,040 units for 800. Neither called `OnCheckMoveCollision`.
- Sent from the main street's east lane to a point on the side street, the RTW left the lane at once and cut the corner over the ground. Its target (-2614, 1500) became (-2592, 1648), which `OnPostAction` gave. The samples are the `S` and `R` lines for `V1` from 38.2 s.
- A person sent to (-3300, 350), inside a house, walked to (-3298, 167) and its move ended through `OnPostAction` with the target unchanged. A person sent to x -15,000, far past the last object of the map, walked there.
- The vehicle's position read through the `Actor*` of `OnTrigger` lies 16.5 units behind and 2 to the left of `Vehicle::GetPosition` for the RTW, 12.5 and 2 for the civil car. For a person the two agree.

**Insertion modes (probe 14).** Five firefighters each had a running move and waits of 2 and 3 s pending when a 1.5 s wait was pushed.

| Mode | `GetNumActions` | What happened |
|---|---|---|
| `NEWLIST` | 3 to 1 | `OnAbortAction` for the move inside the push. The wait ran, then nothing. |
| `APPEND` | 3 to 4 | The move finished, then the waits of 2, 3 and 1.5 s. |
| `INSERT` | 3 to 4 | The wait became the current action at once, with no callback for the move. When it ended the move got a new `OnPreAction` and finished, then the waits of 2 and 3 s. |
| `INSERTAFTERFIRST` | 3 to 4 | The move finished, then the waits of 1.5, 2 and 3 s. |
| `REPLACEFIRST` | 3 to 3 | `OnPostAction` for the move inside the push, not `OnAbortAction`. The wait ran with no `OnPreAction` of its own, then the waits of 2 and 3 s. |

**Commands scripts issue (probes 9, 16).**

- `Game::ExecuteCommand` runs the command's `PushActions` inside the call, with childID 0. A command issued from that `PushActions` also ran inside its call. Its `ACTION_NEWLIST` removed the move the outer command had pushed, and the outer command's `ACTION_APPEND` then followed it.
- `CheckPossible` and `CheckTarget` did not run, nor the mission's `OnCheckCommand`, `OnPreCommand` and `OnPostCommand`.
- `PushActionExecuteCommand` queues an `EActionExecuteCommand`. Its `OnPreAction` came on the next tick, `PushActions` ran inside the action with the childID given, and `OnPostAction` followed in the same tick. An `ACTION_NEWLIST` pushed from there left the running `EActionExecuteCommand` in the list.
- Commands from clicks, and the order of their callbacks, were not tested.

**Triggers (probe 17).**

- `OnTrigger` runs on every tick an object is inside, not once on entry: 1,710 calls for a vehicle standing inside for 80 s.
- Nothing reports leaving. The calls stop.
- `target_church`, whose map record has the Vehicles kind only, never reported a firefighter who walked 170 units into it. `Game::IsSquadInTrigger` was true while he and the RTW stood inside.
- `move_plank`, with the Persons kind, reported a walking firefighter from 31 to 33 units outside its outline, and not at 38. The origin is not the point tested. It also reported, on every tick, a map person lying 38.9 units outside its north-east edge, which one radius for both does not explain.
- The RTW was reported with its origin 83 units short of the edge and not at 120 on the way in, forwards. Reversing out it was still reported at 95 and not at 113.
- `OnTrigger` runs before the tick's movement. It reports a position on the tick after the object reached it.
- A vehicle created and set inside, a vehicle or person set inside by `SetPosition`, and a vehicle already inside when `Game::ActivateTrigger` ran were each reported from the next tick. While `Game::DeactivateTrigger` held, a vehicle driving in was not reported.

**Collision callback (probe 27).** `OnCheckMoveCollision` ran 109 times, for the map's own walkers meeting each other or a standing probe person, and about every 2 s for a traffic car waiting at the virtual object `traffic_1_1` or at the actor with ID 4788, which is then the second argument. It never ran with a probe person or vehicle as the mover, so the test of the three return values did not happen.

**Units (probe 30).**

- `GetPersonType` by prototype: `firefighternorm` and `firefighternorm_upgrade` 3, `firefightermask` 4, `firefighterabc` 5, `diver` 6, `shooter` 7, `sharpshooter` 8, `profiler` 9, `scout` 10, `policeman_m` and `policeman_f` 11, `doctor_m` and `doctor_f` 12, `paramedic` 13, `leaderrescuedog` 14, `engineer` 2, `paramedic_single` and `rescuedog` 1, `civilman01` 0. `IsParamedicTeam` is true for `paramedic` alone.
- With the RTW at (-1100, -405) facing +x, `GetTargetPoint` gave (-1061.0, -504.0) for `TARGET_PASSENGERDOOR` and for `TARGET_EQUIPMENTDOOR`, (-1296.4, -384.3) for `TARGET_REARDOOR` and (-1207.5, -357.6) for `TARGET_ANY`.
- Three persons sent to the passenger door stopped at the door point and 53 and 92 units beside it. Each `EActionEnterCar` got `OnPreAction` and `OnAbortAction` on the same tick and nobody entered. `AddPassenger` left `GetNumPassengers` at 0 and the person's `GetEnteredCarID` at -1. The created RTW has no seats, which is the likely reason. Getting in and out stays open.

**Injury and arrest (probes 33, 34).**

- A civilian's `GetMaxLife` and `GetMaxHealth` are 1,000.
- `Injure` calls `OnPersonInjured` inside the call and leaves health 0, life 1,000 and `IsInjured` true.
- `Hurt(INJUREREASON_ENERGY, 340)` took 340 health a call. At 0 the person was injured, with `OnPersonInjured` inside the call.
- An injured person's life falls 2 a second.
- `Kill` calls `OnPersonInjured` inside the call and leaves life -30. `IsDead` was false straight after and true half a second later, and `OnPersonKilled` came 2 ticks after the call.
- A doctor's `PushActionHeal` reached the callbacks as `EActionTreatPerson`. `IsHealing` was true from its start. Life went on falling for 3.5 s, then rose 8 a second to 999.9 and stayed. `IsInjured` stayed true and the action had not ended 80 s later.
- `PushActionArrest` gave `OnPreAction` for `EActionArrestPerson`, 3 ticks later `OnPreAction` and `OnPostAction` for `EActionLinkPerson`, and on the next tick `OnPreAction` and `OnPostAction` for `EActionArrestPerson`, 190 ms in all. Then `IsArrested` was true, `GetArrestedID` gave the person and `IsLinkedWithPerson` false. The arrested person followed the policeman's walk about 35 units from him.

**Vehicle energy and explosions (probe 37).**

- A civil car has energy and maximum energy 5,000. `Damage(1700)` took 1,700 a call and stopped at 0.
- At 0 `IsBurning` was true and `IsDestroyed` false, with no `OnStartBurning`. 16.5 s later came `OnExplode`, then `OnStartBurning` 0.5 s after it, a second `OnExplode` 125 ms after that, and `OnStopBurning` with `GetBurningStatus` 4 after 1.4 s of burning.
- `Explode` calls `OnExplode` inside the call and leaves energy 0 and `IsDestroyed` true. The same `OnStartBurning`, second `OnExplode` and `OnStopBurning` followed.
- `OnObjectFullburned` was never called. `OnExplode` returned true each time, so what false does is not known.

**Fire (probes 35, 36).** The scene did not form, since the source stayed at the creation point (see Created objects). Nothing spread in 195 s. What the run does show: `Burn` calls `OnStartBurning` inside the call and adds 1 to `Burning Objects`; `GetNumActiveFireChilds` is 1 on an object that does not burn; and `OnStartBurning` runs once during load, 1.7 s before `Start`, with an object whose `GetID` is 0 and whose name is empty.

**Not reached by this run.** Probes 1, 3, 4, 13, 18 to 21, 24, 26, 28, 29, 31 and 32, Probes B and C, and everything listed as not tested above: pause, clicks and selection, save and load, the editor comparisons, hoses, towing, carrying, and called units with their seats and budgets.

### Second probe run

Authored 4 December 2026 and played on 21 December 2026 as missions A and B of the third run below, whose results cover it. `tools/probe/install.ps1` (run 2, its default) writes the mod `OpenEM4 Probe` as Data's campaign with two missions replaced:

- `MISSION01` (order 0) runs `probe2a.script` on m01. It drives itself for 135 s and ends in success.
- `MISSION02` (order 1) runs `probe2b.script` on m07, mission 7's map. It drives itself for 10 s and fails on purpose.

`install.ps1 -Run 1` installs the first run's `probe.script` as before. Both missions follow the first run's pattern: a 0.5 s timer runs one step per firing, a 50 ms timer samples positions, and every line starts `PRB <probe>` with the `Update` count as its time. Every call is one the first run showed to work in the original or one an installed script makes the same way. Each call OpenEM4 lacks has a step of its own, since OpenEM4 undoes a failed callback.

**Owner's steps** (about 6 minutes):

1. `pwsh tools/probe/install.ps1 -Game "<game folder>"`, then start the game and load the mod `OpenEM4 Probe`.
2. Start a new campaign. Mission 1 runs by itself for 2 min 15 s and ends in success. Do not click on the map. If an error dialog opens, click Ignore.
3. Click through the result screens and start the next mission. It loads mission 7's map, runs by itself for about 11 s and fails on purpose. If a dialog opens near its end, click Ignore (or OK).
4. Quit the game and send `logfile.txt` from the game's folder.

**Comparing.** `pwsh tools/probe/prb.ps1 -Log <logfile.txt>` writes `probe2a.orig.prb` and `probe2b.orig.prb` beside the log, one per mission, with `ERR <message>` for each script error. `git diff --no-index tools/probe/probe2a.prb <folder>/probe2a.orig.prb` then shows every line where OpenEM4's prediction differs. `prb.ps1 -Predict -Exe <openem4> -Data <Data>` regenerates the predictions; `probe2a.origin.prb` holds the P17 lines under `--triggers origin`.

**Sorting.** Probes 17 to 46 fall in three groups:

- (a) Timers alone on mission 01's map and objects: 22 (in part), 28, 37 to 39, 41 and 46.
- (b) Player orders the scripts can give themselves: 17, 33, 34 and 40, through `Game::ExecuteCommand` of Data's commands, `PushAction*` and `SetPosition` steps instead of driving.
- (c) An editor, an authored map, prototypes or materials, called units with seats, the player's clicks, or sound recorded by loopback: everything else.

**Per probe.** "A" and "B" name the mission; the tag is what the lines start with.

| Probe | This run | Still needs |
|---|---|---|
| 17 | A, `P17`: a firefighter set 5 units further each step across `move_plank`'s west edge at y 1050, a civil car and an RTW 10 units each step across `target_church` in the east lane, with `OnTrigger`'s position; A, `P38`: a hidden car and person set inside. Shape rule in `probe2a.prb`, origin rule in `probe2a.origin.prb`. | Flat map with a square trigger, shallow angle, corner, kinds saved in the editor, slope, raised trigger, `DeactivateTrigger` while inside, squad kinds. |
| 18 to 21 | Not scripted. | Authored junctions and the editor's router tests (18), terrain areas (19), m13's bridges and the freeplay street (20), the editor's path byte and placed path vehicles (21). |
| 22 | A, `P46 actors`: names, order and `GetType` of `GetActors(ACTOR_PATH)` and `ActorList(ACTOR_VIRTUAL)`, then `GetID` and `GetPosition` of each in steps of their own. | One name shared by a virtual object, a person and a path, on an authored map. |
| 23 to 26 | Not scripted. | Closed areas and gates (23), the editor's physics view and router boxes (24), authored walls, slopes and pens (25), yards and fences (26). |
| 27 | Not scripted. The first run never got a probe mover into `OnCheckMoveCollision`. | Flat authored map with one street. |
| 28 | A, `P28`: mission 01's collapse at 3 s with `UnfreezePhysics` on both `Debris`, every `OnCollision` (null arguments as -1, repeats kept), both debris and the `Barrel` every 50 ms; the barrel pushed with mission 01's `ApplyForce` at 18 s if no debris hit it, then raised 500 units and unfrozen at 35 s; `IsPhysicsFreezed` before and after. The heap is not lit by the script, so whether it catches from the barrel shows. | Editor saves of the physics switches, a flat map, a crate onto a frozen barrel. |
| 29 to 32 | Not scripted. | A tow truck, stretcher team and ladder (29), seats, which created vehicles lack (30), called units and clicks (31), editor flag and equipment saves and a called RW with tools (32). |
| 33 | A, `P33`: an injured civilian at life 30 left to die; one treated by a doctor (`Heal` through `ExecuteCommand`) who is ordered away half-way; one lifted by a paramedic team during treatment. | m15 with mission 15's life, drain and gain. |
| 34 | A, `P34`: an arrest whose officer is ordered away a tick after its first `OnPreAction`; an arrested person walked about, then its officer deleted; the lift of probe 33. | m03's `dealer1`, an STW to load into, an RTW with seats. |
| 35, 36 | Not scripted. | Authored materials, prototypes and a flat map. |
| 37 | A, `P37`: `Explode` with `OnExplode` returning false; `SetEnergy(0)` and above the maximum; `Injure(ENERGY, 250.0f)`, `(UNKNOWN, true)` and `(UNKNOWN, false)`. B, `P37`: `GetNumFireChilds` and each child of `tanker1` and `tanker3`, mission 7's `GetFireChild("explosion").SetActive(false)` on both, and last `GetMaxMaterialTemperature` on that child. | The authored prototype and fire objects, `SetResistance`, counters with houses burning, a fire child on a turning vehicle. |
| 38 | A, `P38`: `GetGameObjects(TYPE_PERSON)` against `ACTOR_PERSON`; `SetRotation` with nine values and from the barrel, each followed by `GetRotation`; a person 500 units up, then `UpdatePlacement`; `FindFreePosition` at 10, 100 and 1,000 beside a car; `Hide`. | Editor equipment saves, selection and clicks, `PutInBase`, `PickUp` and `Drop`. |
| 39 | A, `P39`: callback order over 8 ticks with a timer and an order due (`P39 ord`); what runs after `MISSION_SUCCEEDED` (A) and `MISSION_FAILED` (B), the comments and `MissionScoring`; `ACTION_SKIP` from `OnPreAction` and `OnAbortAction`; the 18 installed counter names at load and after injuries; objective rules; default logic; map persons' `IsIdle`; `ExistsFreeVehicle`; `GetFirefighters`; `VehicleList` with two types; orders during a cutscene; rain at load; area lights. | Pause (the player's), persons in vehicles (seats), a coroner. |
| 40 | A, `P40`: `Pull` on the Plank through `ExecuteCommand` from 400, 150 and 50 units; the second puller ordered away; the first walked off after; the Plank deleted during the third pull; `PushActionPull` on a car and on a person; `PushActionStopPulling` with nothing pulled; `Injured`'s `OF_BLOCKED`. | An object another person pulls. |
| 41 | A, `P41`: `worker01` fleeing 3 s after the collapse as mission 01 has it; `worker02` with a queued move and wait, on `run_worker02`; one 1,000 units from the path; one without an escape path; one at the path's start whose fleeing is switched off half-way; `run_worker01` kept with `SetOnFinishDeleteObject(false)`. | Nothing in scope. |
| 42 to 45 | Not scripted. | Authored soundtracks and sounds recorded by loopback. |
| 46 | A and B, `P46`: `GetTime` both ways every 0.5 s through `SetTimeSpeed(0)`, `(60)` and `(1)`; `Math::rand` at two loads; counters a script sets; countdowns of 5, again half-way, and 0; `System::Error` (B); `GetGameString`; `SetLife` and `SetHealth`; `SetEnteredHouseID(7)`; `SetCommandable(false)`; smoke at durations 1 and 100 until the mission ends, about 2 minutes; the collect calls; `GetNumInjuredPersonNotOnTransport()`. | A restart (the player's); the `(true)` and `(false)` forms, which no installed script uses; injured persons carried and in an RTW. |

**What the predictions showed before the run.** OpenEM4 failed these calls, so the original's lines at the same places decide them: `IsPhysicsFreezed`, `Vehicle::GetRotation`, `GetNumInjuredPersonNotOnTransport()` without its bool, `Injure` with an amount, `SetEnergy` above the maximum, `IsFlagSet(OF_PULLABLE)`, `PushActionPull` on a person or vehicle, `ExistsFreeVehicle` with other values than 0, 0, `GetCounter` on an unknown name, a second `AddObjective` of one name, `GetID` and `GetPosition` of virtual and path actors, and anything on a null fire child. `tanker1` and `tanker3` have no fire children in OpenEM4. One prediction contradicts the first run: OpenEM4 gives `GetType` 64 for the path actors and 256 for the virtual ones, where the first run logged 256 for `run_worker01` and 64 for `traffic_1_1`.

**Risks.** A script error may open a dialog or, as once in the first run, close the game. The steps that can fail in the original are those above, kept in steps of their own. Mission B calls `System::Error` at 8 s and the null fire child at 9 s, last, so a closed game loses only its end lines. Whether `MISSION02` loads m07 from Data through `mod:` and plays after mission A's success is not established.

### Third probe run

Authored 21 December 2026. It plays the second run's two missions and ten new scripts in one campaign, then ten minutes of freeplay. `pwsh tools/probe/run.ps1` installs the mod, prints the player's steps, waits for the game and records it until it exits. After a crash the same command plays what is left, without the step the game crashed in. Three beeps mean that a mission did not start or does not end. The whole run takes about 45 minutes, of which mission H needs six at the keyboard.

`tools/probe/missions.ps1` holds the order. `install3.ps1` writes the mod: Data's campaign with its first 14 missions replaced, plus materials, wood piles, tones, a soundtrack, a language file and two person prototypes, all made from the installation's Data.

| Mission | Map | Probes | Task boxes |
|---|---|---|---|
| P, played three times | m01 | 1: `run.ps1` changes the script between plays, once with a newer and once with an older file time. 46: `Math::rand` at three loads. 54: three scores from other injuries, wrecks, money and ratings. | T06 `SCRIPT` or `PSCRIPT`, T09 scoring |
| A | m01 | Second run | As the second run |
| C | m01 | 19, 21, 23, 25, 27, 28, 38, 50: falls, forces, friction, ramming, each `MCC_*` answer, paths, terrain. One scene at game speeds 1, 1 and 2. | T03 two speeds, T08 streets and physics |
| D | m01 | 35 to 37: a fire object's energy twice a second at nine distances, resistance, cooling, burn and charge times, heat in bursts, water. | T08 fire |
| E | m01 | 29, 30, 32 to 34, 38, 53: seats, entry and exit, treatment, carrying, arrest, shears, towing, base. | T05 parts, T08 units |
| F | m01 | 49: 16 gangsters against policemen. | T08 units |
| G | m01 | 2 to 4, 7, 11, 32, 38, 47, 52, 53, 56: file choice by prefix and case, handles, the faults shipped scripts hold, every map object's flags and equipment, camera, pictures of the HUD. | T04, T05, T06, T09 HUD |
| S | m01 | 42 to 45, 51: tones at known distances and a soundtrack of four levels, recorded from the game's process alone. | T09 audio |
| T | m05 | 50: train and waggon. | T08 |
| U | m10 | 50, 53: open houses, a particle effect's end. | T08 |
| H | m01 | 8, 9, 13, 31, 39, 52, 57: clicks, orders, a called ambulance, pause, F5 and F9. | T06, T08 dispatch, T09 |
| B | m07 | Second run | As the second run |
| Freeplay | freeplay | 55: injuries, fires and money every half second for ten minutes of play at five times the event frequency. After that, calls that may close the game: handles that are not valid (7), missing prototypes, an unarmed shot (49). | T09 freeplay |

Results go to `build/probe/run3-<time>`: `logfile.txt`, `gamelog.tsv` with times, `frames.csv`, `memory.csv`, `run.txt` with the machine, `sound.wav`, `shots`, the installed `scripts`, and `written` with every file the game wrote. `prb.ps1 -Log <logfile.txt>` splits the log by mission. `prb.ps1 -Predict -Run 3 -Out <folder> -Exe <openem4> -Data <Data>` writes OpenEM4's lines for the same missions.

**First session, 21 December 2026** (`build/probe/run3-20261221-222420`). The first play of P ended in success, with its one error dialog ignored. A stopped at its step 140, `StartCutScene`: `Update` and actions went on, but the three interval timers already running did not fire again in the 174 s that followed, so the timer step that ended the cutscene never came (probe 39). `Update` now ends it and logs whether timers begun during a cutscene fire and whether the old ones go on after it. The other missions take their steps from `Update` when their timers stop.

**Second session, 21 December 2026** (`build/probe/run3-20261221-224155`). P, C and D ended, all three plays of P included. The game then closed in E with an access violation, inside `GetTargetPoint(&person, 13)` (`TARGET_DLK_BASKET`) on an ITW, which has no ladder. Targets 0 to 12 had answered. E now stops at 12. The original also rejected four calls and printed their signatures: `GetTerrainSpeed(GameObject*)`, `GetSpeedFactor(const Vector&) const`, `GetModelPosition(float&, float&, float&)` and `ApplyForce(int, const Vector&, const Vector&)`, which has no form with one float. C's terrain speeds are therefore missing. E now reads the speed factors.

**Third session, 21 December 2026** (`build/probe/run3-20261221-230333`). P and F ended. The game then loaded G and ran the map without a mission, with no message. Its rewrite of G, `probe3g.pscript`, has the renamed class and constructor but lacks the instance `CLASS_PrbEngine PrbEngine;` after the class (section 3), which the rewrites of A, C, D, E, F and P have. G alone had a string with backslashes, and so has none of the 741 scripts of Data and the installed mods. *Inferred:* a backslash in a string keeps the original from finding the object's end, so a mission script cannot name a path with one. G no longer does.

The pictures of the first three sessions are black or one frozen frame: the game presents by legacy flip, past the desktop image they were copied from. `deskshot.cpp` replaces that copy with desktop duplication.

**Fourth session, 21 December 2026** (`build/probe/run3-20261221-232352`). P, G, S, T and U ended, S with its sound. The game then closed in A with an access violation at step 162, as `EActionStopPulling` began for a firefighter who pulled nothing. A's steps before it are recorded. Its cutscene ran: interval and single timers begun during it fired, and the interval timers that had stopped at `StartCutScene` fired again after `EndCutScene`. A no longer gives that order or pulls a person, and E gives no order whose person, load or tool is missing. H no longer calls `ScheduleMissionStart`. Of the session's 128 pictures 52 are the desktop's old frame; the tool now drops the first ones it gets.

**Fifth session, 21 December 2026** (`build/probe/run3-20261221-234809`). P, A, E, H and B ended, A with all 270 of its steps and E with all 264. 122 of its 129 pictures differ. In H both firefighters, a called ambulance, the treatment, the pause, the save and two loads are recorded. The ambulance left with its crew and the patient at stage 7, before the save, instead of at stage 9. The call took 550 credits, and neither the patient nor the return changed the money. A load ran the constructor and then `SerializeFrom`: the member that `SerializeTo` writes came back, the one it leaves out had the constructor's value, and the single timer begun four ticks before the save fired 20 s after its start. The value H had given with `System::SetEnv` read 0 after each load, so H asked for another load each time; it now goes by `SerializeFrom`. The original has no `VehicleList` constructor with one vehicle type, so H's half-second lines stop after three. The player quit after B, before freeplay.

**Sixth session, 22 December 2026** (`build/probe/run3-20261222-022742`). Endless freeplay for 830 s at normal speed with no units sent. The logging command ran once, from `OnLoad`, and never again, with no message; why is not known. It ran on a container created without a position, and `OnLoad` did not end with `Process::Kill()` as the installed mods' do. The new version uses `empty.e4p` as they do, starts a second loop on an object of the map, and `run.ps1` sounds an alarm within 30 s when the log does not begin or stops. What was recorded comes from the pictures, one every five seconds (seconds from 07:30 on the clock):

- The clock went from 07:30 to 13:00 at 24 times real time, an hour in 150 s.
- The money stayed at 75,000 until 11:59 and was 105,000 at 12:01: `Earnings`, 30,000, paid at noon. No other change.
- "Traffic Accident!" was announced at about 5 s, with 2 injured. No other event was announced until "Mission failed: Traffic Accident!" at about 586 s, followed at once by "Technical Failure of Level-Crossing Barriers!".
- The log has `EFPDemonstration triggered` at 622 s, and "Rioter!" was announced at about 652 s, with the level crossing still open. The injured rose to 3 between 675 and 680 s and to 4 between 705 and 710 s.
- The field under the clock read 100 throughout, the failed event included.
- At `OnLoad` 27 civilians were already injured, named `ccarp_` and `ccard_` 1 to 12 and placed at (-65500, 65500), outside the map. `GetNumInjuredPersonNotOnTransport(false)` counts them; the HUD does not. *Inferred:* they are the casualties of the car accidents to come.

**Checked.** Every script parses and every mission reaches its end under `openem4 --run`, with stand-ins for the host functions OpenEM4 lacks. `Em4.exe` holds the name of every host function they call. `run.ps1` recorded, resumed and restored `em4.cfg` against a stand-in for the game. Every mission has run to its end in the original; freeplay's log has not. `run.ps1` sounded its alarm against the stand-in for a log that never began and for one that stopped.

**Not covered.** Editor comparisons, authored maps, junctions, closed areas and gates (18, 20, 22, 24, 26), LA Mod, and an unmodified original mission for T03's frame times.

### Results of the third run against OpenEM4

Every line the twelve missions logged was compared with OpenEM4's for the same scripts, and `src/` changed to follow the original except where the list at the end says it does not. The comments in `src/game` give each rule with its numbers, and say "chosen" where the run did not settle one. T03 in [the task list](TASKS.md) lists the earlier choices the run contradicted.

**Scripts (probes 1 to 4, 7, 11, 47, 57).**

- The original ran the text of the `.script`, whether it was newer or older than its `.pscript` (three plays, three texts).
- A command in the mod replaced Data's of the same path. Names compare without case. `Game::CreatePerson` takes a prototype by `mod:` only; `base:` and no prefix give an invalid person.
- Globals start again at each mission load. A load of a save runs the constructor, then `SerializeFrom`.
- A callback that fails ends there, with all its callers, and keeps what it did. OpenEM4 undid it.
- `v.!IsCivilCar()` looks for a member of that name and fails when reached: `Can't call Vehicle::!IsCivilCar() in current scope`. A `char` initialized from a string holds its first character.
- `Math::rand` gives 0 to 32,767 and other numbers at each load. OpenEM4 keeps its own fixed start, so that runs repeat.
- Unknown names: `GetEnvInt` 0, `GetCounter` 0, `GetFireChild` an invalid object, `GetGameString` the name. `e4_detaillevel` read 2 and `e4_difficulty` 1.

**Ticks, timers and actions (8, 9, 14, 39).**

- A tick calls `Update`, `GetMissionState`, `OnTrigger`, the action callbacks and then the timers.
- An action pushed in tick n has its `OnPreAction` in n+1 and moves from n+2. After one ends, the next starts a tick later. `OnAbortAction` runs inside the push that aborts.
- Lengths in ticks: `EnterCar` 19, `LeaveCar` 19, `GetEquipment` 29, `LiftPerson` 43, `Pull` 21 or 22, arrest 3, `UseShears` 120, `LoadUp` 40, a ladder's `Install` 58, `BasketUp` 59.
- `StartCutScene` holds the timers that run, and `EndCutScene` lets them run on. Timers begun during it run. `StartCountDown(0)` never ends.
- `ACTION_SKIP` from `OnPreAction` drops the action. From `OnAbortAction` it did nothing visible.

**Movement (19, 21, 23, 25, 27, 50).**

- Units a tick: 10 for a firefighter or policeman, 5 for civilians and medics and for anyone with an extinguisher or an arrested person, 3.73 with the shears, 15 fleeing.
- A vehicle reaches its best speed in 20 ticks and does not brake. It backs up at half speed to a target up to 1,000 units behind it. A called RTW drives 33.33 units a tick.
- A route goes round the movers that stand when it is planned. A mover that stops in the way later held an ordered one for about 0.8 s, then it planned again.
- Only movers on paths ask `OnCheckMoveCollision`, every 48 to 65 ticks while held.
- Areas closed or slowed by `SetVirtualObjectTerrain` do not change the way of an ordered vehicle. Persons go round them.
- Waiting points: persons stop at type 0 by its probability, turn to its direction and stay for its duration plus up to its variance. Type 5 is the gangsters'.
- `GetGameObjects` and the person lists are in ascending ID order, and take `TYPE_` constants, not `ACTOR_`.

**Physics (28).** Steps of 0.03 s, 517 in 300 ticks, gravity 490.5 units a second squared. A push gives 1.5 times its force over the mass. `Pitch` turns the other way round from what OpenEM4 had, so mission 01's debris slides off the crane's plate onto the barrel. `OnCollision` comes for both orders of a pair and with a null object for the ground.

**Life and work (30, 32 to 34, 40, 41, 46).**

- Treatment starts to help from its 71st tick. The drain goes on meanwhile and after it. Below 0 life the drain halves, and the person dies at -30, or below 0 if carried.
- A doctor with nothing to do treats an injured person nearby after 10 to 13 s.
- `SetLife(0)` and `SetHealth(0)` neither injure nor kill. `SetEnergy(0)` does not destroy, and more than the maximum is taken.
- A person at a vehicle's door stands 60 units out from the middle of the leaf. A vehicle a script creates has no seat beyond those its prototype gives.
- Pulled objects trail at the distance of the first grip. A person set fleeing runs to the path's end even after `SetFleeing(false)`.
- A smoking vehicle goes through ten smoke levels, each lasting the set duration, and then explodes. `OnExplode` returning false stops the explosion.

**Fire (35 to 37).** Heat falls with the square of 1 - gap / outer radius, where the gap is the distance in three dimensions less the receiver's inner radius. Cooling goes on while an object is heated. With these rules OpenEM4 lights 18 of the 19 objects that caught fire on mission 10's map, within 7% of the original's times, and no others. `FireObject::GetEnergy` is the fuel left, 1 to 0. Heat did nothing to persons. An extinguisher and a TLF did not put out a pile whose material resists 99,999, so what water does to an ordinary fire is still not known.

**Gangsters (49).** They decide every 5 ticks. The map's ranges count 50 units each. Behaviours 0 to 3 and 8 shoot, 6 throws a stone every 210 ticks for 10 health, 7 fights with fists for about 2 health a tick on both sides, and 4, 5 and 9 did nothing. `SetShootPower` starts at 200.

**Presentation (31, 38, 42 to 45, 51 to 53, 56).** A camera transition eases each half by itself. The player's camera stays 1,400 to 3,500 units above the ground. At most 46 voices sounded at once. `IsCommentPlaying` stays true for 70 ticks. The language files are those `Specs/metastrings.xml` lists, and a mod without its own list has none of its texts read.

**Campaign and freeplay (39, 54, 55).** The scoring formula gave the original's numbers for all three endings of P. An RTW's call cost 550 and its return refunded nothing. The freeplay clock runs at 24 times real time from 07:30, the money starts at 75,000 and `Earnings` is paid at noon. The first event came at about 5 s.

**Two speeds (T03).** C played one scene at speeds 1, 1 and 2. Persons and vehicles stood at the same place, 0.0 units apart, on all 152 and 143 sampled ticks. A falling barrel differed by up to 39 units, so physics is not repeatable to the unit in the original.

**Costs.** Per session at 1920x1080 and 144 Hz: frame intervals of 5.2 to 7.3 ms at the median, 7.6 to 10.9 ms at p95 and 10 to 19 ms at p99, a working set peaking at 375 to 501 MB and private memory at 414 to 529 MB, over 448 to 1,228 s.

**Known differences that stay.**

- Not simulated: traffic from the maps' spawn points, curved steering, blast damage, idle animations and their `EActionNOP`, the callbacks for each leg of a followed path, trains whose waggons follow, area lights as objects.
- The original's gangster shots ordered by a script were all aborted before they hit; OpenEM4's hit. Outcomes of shots were therefore not recorded.
- Two vehicles changed their way half-way for no reason the log shows (C's third at tick 1505, E's sixth at 1450).
- A body given 200 by `SetPhysicsVelocity` slides in the original and is thrown here. Bodies come to rest later, and a plank shifts by a few units.
- A fire's last tick is 0 to 4 ticks off. After smoke the original called `OnExplode` twice.
- Not registered, and used by installed scripts: `Person::SetStandardPath`, `IsInsideMap`, contamination, `StartPhysicsEvent`, `IsDoorLocked`, `IsLocked`, entering houses, ladders, and LA Mod's `Vehicle::IsCollidingWithVirtualObject(const char*)`. Mission 6 stops at 14.8 s for the first, and missions 15 and 17 stop for the next two. The other missions of Data and the tutorial's maps start and run 60 s without a script error, but for d01's own draw past its list.
- Not registered, and in no installed script: `GetSpeedFactor`, `GetTerrainSpeed`, `GetBoundingRadius`, `GetOrientedBBoxPoint`, `GetChildName`, `GetModelPosition`, `GetMissionTime`, `GetTick`, `Camera::LookAt` and the like.
- `SerializeTo` and `SerializeFrom` are not called; OpenEM4's saves hold every script variable.

## 9. Headless scenarios and host coverage

T06 items 4 and 5. `openem4 --run` runs scripts on the world in `src/game` and prints its trace, then each host function run with its count; T06 in [the task list](TASKS.md) describes the world. Each scenario below loads every command file of its roots, as the trace in section 6 shows the original did. "Named, unregistered" lists the engine functions of section 4's catalogue that the files whose callbacks ran name and this host does not register; the base class constructors are left out.

| Scenario | Files loaded | Host functions run (calls) | Named, unregistered |
|---|---|---|---|
| Base `MoveTo` on mission 01's `worker01`, then a second order at 3 s. Roots: Data | 103 command files from Data | `CommandScript` constructor (104), 18 `CommandScript` set-up methods, `Commands::CheckMoveConditions` (2), `Actor::GetType` (2), `GameObject::GetFirehoseID` (2), `GameObject::PushActionMove(int, Vector, bool)` (2) | 9 of base `move.script`'s 17: `PushActionBasketDown`, `PushActionDeinstall`, `PushActionEnterHouse`, `PushActionLeaveHouse`, `PushActionLightOn`, `PushActionMoveWithHose`, the `Vehicle` constructor, `GetVehicleType`, `IsLightOn` |
| The same with LA Mod first. Roots: LA, Data | 205 loads: LA's 102 files, then Data's 103 names, 46 of which read LA's file again and 57 Data's | the same, with 347 constructor calls, 19 set-up methods and `Actor::GetType` 4 times, plus `GameObject::HasCommand` (2) | 22 of LA `move.script`'s 32: the 9 above, `StrCompare`, `Game::ExecuteCommand`, `AssignCommand`, `EnableBlinker`, `EnableBlueLights`, `GetPrototypeFileName`, `HasObjectPath`, `IsBlueLightEnabled`, `PushActionExecuteCommand`, `RemoveCommand`, `SetCommandable`, `Input::LShiftPressed`, `Input::RShiftPressed` |
| Mission 01 loaded and run for 5 s. Roots: Data | 103 command files and `Mission/1.script` | As of T09 item 1, besides the command constructors: `MissionScript` constructor (1); `Game::GetGameObjects` (6), `GetGameObjectsWithPrefix` (1) and `GetSelectedGameObjects` (100), `GameObjectList::GetNumObjects` (106) and `GetObject` (6); `PersonList(const char*)` (4) with `GetNumPersons` (4) and `GetPerson` (4); `PathList` (2) with `GetNumPaths` (2) and `GetPath` (2), `Path::SetOnFinishDeleteObject` (2); `Person(Actor*)` (100), `Person::GetRole` (100), `Actor::GetType` (100), `Actor::IsValid` (400), `GameObject::IsBurning` (100), `GameObject::SetHighlighted` (300); `Mission::GetCounter` (600), `HasObjective` (200), `IsObjectiveAccomplished` (100), `IsDefaultLogicNegative` (100), `AddObjective` with three strings (1), `StartSingleTimer` (1) and `StartIntervalTimer` (1); `System::GetTickCount` (1), `Weather::GetRainIntensity` (2) and `SetRainIntensity` (1); and, traced only, `Game::CreateAreaLightsAroundTrigger`, `SetAmbientSoundVolumeByName`, `ShowHelpTextWindow(const char*, int)`, `Audio::PlaySoundtrack`, `ScriptInterface::BlinkNavigatorAmbulanceButton` and `BlinkNavigatorFireDepartmentButton` (1 each) | 6 of the 120 it names, each in a callback this world does not call: `GameObject::ApplyForce` and `StartParticleEffect` (`OnCollision`), `Mission::GetDefaultCommentForEfficiency` (`GetSuccessComment`), `ScriptSerializer::Read`, `ReadBool` and `Write` (`SerializeTo` and `SerializeFrom`). Counted by name over the file without comments and strings: qualified calls by class, member calls by method under any receiver class, a type registered as a class counting its declarations. At T06 it was 111 of 117 and `Start` stopped at its first statement |

Registered: the two base class constructors, the 19 set-up methods that command constructors call, `Actor::GetType`, `GameObject::GetFirehoseID`, `HasCommand`, `PushActionMove(int, Vector, bool)` and `PushActionWait`, `Commands::CheckMoveConditions`, the `Vector` constructor and `Mission::StartSingleTimer`, `StartIntervalTimer` and `StopTimer`; the types `Actor`, `GameObject`, `Person`, `Vehicle`, `Path`, `GameObjectList`, `Vector` and `MoveResult`; and the `ACTION_*` insertion modes, `ACTOR_*`, `MOVE_*`, `RESTRICT_*`, `RESTRICT2_*`, `CPE_*`, `OF_*`, `EQUIP_*`, `CGROUP_*`, `CFN_*` and `NULL`. By name, 1 of the 631 files calls no engine function outside that set: Data's `M19EnterPanelRoom`, whose `CheckTarget` does not parse.

Since T06: `Game::ExecuteCommand`, `RemoveGameObject`, `CreateObject`, `GetActors` with `ActorList`, `PushActionExecuteCommand`, `PushActionDeleteOwner`, `SetVirtualObjectTerrain`, `SetTerrain` and the `TERRAIN_*` classes (T07 item 4 and T08 item 1). T08 item 3 adds 49: the `Person`, `Vehicle` and `GameObject` constructors from an `Actor*`; `IsValid`, `GetID`, `GetPosition`, `GetObjectType`, `GetPrototypeFileName`, `AssignCommand`, `RemoveCommand`, `IsCurrentAction`, `HasObjectPath`, `HasAnimation`, `GetRole`, `GetVehicleType` and `StrCompare`; seats and occupants (`GetEnteredCarID`, `GetNumPassengers`, `GetFreePassengers`, `GetNumTransported`, `GetFreeTransports`, `GetPassengers`, `GetTransports`, `PersonList::GetNumPersons` and `GetPerson`, `AddPassenger`, `RemovePassenger`, `AddTransport`, `RemoveTransport`, `SetMaxPassengers`, `SetMaxTransports`) and `Commands::IsEnterCarPossible`; the actions `PushActionMove(int, Actor*, TargetPoint)`, `PushActionTurnTo`, `PushActionEnterCar` and `PushActionLeaveCar`; and, answering for systems the world does not have yet, `IsCarryingPerson`, `IsLinkedWithPerson`, `IsContaminated`, `IsPulling`, `GetEquipment`, `IsBlueLightEnabled`, `IsLightOn`, `IsDestroyed`, `GetEnergy`, `GetMaxEnergy` and `Input::PriorityKeyPressed`, `LShiftPressed` and `RShiftPressed`; with the types `PersonList`, `TargetPoint` and `VehicleType` and the `VT_*`, `ROLE_*`, `TYPE_*` and `TARGET_*` constants. Counted over the syntax trees, 5 of the 574 command files call nothing outside this set, against 1 before; issued on Data's tutorial map from the first object holding each, 22 of the 57 commands a placed object holds run every callback to the end, against 4 (T08 item 3 gives the counts per root). T08 item 3 part (b) adds, for selection, `Game::GetSelectedGameObjects` with `GameObjectList::GetNumObjects` and `GetObject`, `GetNumSelectedGameObjects`, `GameObject::IsSelected`, `Select`, `Deselect` and `SetSelectable`; for calling and placing units, `Game::CreateVehicle`, `CreatePerson`, `GameObject::SetPosition(Vector)`, `Mission::GetMoneyLeft` and `SetMoney`; for returning, `PushActionReturnToBase`; and, answering for systems the world does not have, `Vehicle::IsInstalled` and `IsDecontaminating`. The world also calls a mission's `OnSquadVehicleArrived`, `OnSquadArrived` and `OnMissionLeft`. Data's `GoHome` now runs to the end; LA's stops at `IsCollidingWithVirtualObject`, and LA's dispatch commands at `IsEquipped`. T08 item 3 part (c) adds, for person types and roles, `GetPersonType` with the `PersonType` enumeration and `PT_*`, `IsParamedicTeam`, `Vehicle::IsCivilCar` and `Mission::PlayHint`; for flags and equipment, `IsFlagSet` for the bits established, `IsEquipped`, `SetEquipment`, `PushActionGetEquipment`, `PushActionRemoveEquipment`, `PushActionUseEquipment` (the shears on a vehicle), `HasEnclosedPerson`, `Actor::GetTargetPoint` and `PushActionMove(int, Vector)`, with `GetEquipment` now real; for injury, `IsInjured`, `IsDead`, `IsClassified`, `IsDrowning`, `GetLife`, `GetMaxLife`, `GetHealth`, `GetMaxHealth`, `IsWoundedSquad`, `IsHealing` and `PushActionHeal`; for carrying and arrest, `GetCarried`, `IsCarried`, `GetArrested`, `GetArrestedID`, `IsArrested`, `GetState` with `PERSONSTATE_NORMAL`, `Game::IsParamedicWithInjuredInSelection`, `PushActionLift`, `PushActionPutInCar` and `PushActionArrest`, with `IsCarryingPerson` and `IsLinkedWithPerson` now real; the type `OpenHouse`; and, answering for systems the world does not have, `IsRescueDog`, `GetEnteredHouseID`, `IsPhysicsSimulationEnabled`, `IsInsideWater` and `IsCommandEnabled`. Issued on Data's tutorial map from the first object holding each, 41 of the 57 commands a placed object holds run every callback to the end, against 23 (T08 item 3 part (c) gives the counts per root). T08 item 4 adds, for fire, `GameObject::IsBurning`, `Burn`, `StopBurning`, `GetNumFireChilds`, `GetNumActiveFireChilds` and `GetBurningStatus` with `OBS_HALFBURNED` and `OBS_FULLBURNED`; for water, `PushActionExtinguish` and `PushActionCool` from a person, `PushActionTurnTo(int, Vector)`, `PushActionMoveWithHose`, `IsHydrant`, `IsHydrantInUse`, `GetHydrant`, `PushActionUseEquipment` with a hose on a hydrant and the target points `TARGET_EXTINGUISH_PERSON`, `TARGET_EXTINGUISH`, `TARGET_ENGINE_EXTINGUISH`, `TARGET_FLAME_EFFECT`, `TARGET_ENGINE`, `TARGET_FREE_CONNECTOR` and `TARGET_FIREHOSE_HOOKUP`; `OF_COOLABLE` as bit 0x80; with `Vehicle::IsDestroyed`, `GetEnergy`, `GetMaxEnergy` and `GameObject::GetFirehoseID` now real; and, answering for systems the world does not have, `GetParentHouseID` and `Person::CanUseDLKCannon`. The world also calls a mission's `OnStartBurning`, `OnStopBurning` and `OnExplode`. Data's `GetExtinguisher`, `GetFirehose`, `AttachFireHose`, `Extinguish` and `RemoveFirehose` run to the end for a firefighter of a called RW on mission 01's map.

T09 item 1 adds 68 signatures, and the world now calls a mission's `Update` and `GetMissionState` on every tick, `GetFailReason` and `GetFailComment` when it fails, and `OnPreAction`, `OnPostAction` and `OnAbortAction` for actions, with the types `ActionCallback`, `ActionParameter` and `Mission::MissionScoring` and the `MISSION_*` and `ACTION_CONTINUE`/`ACTION_SKIP` values. Implemented in the world: the objectives (`Mission::AddObjective` with one and with three strings, `HasObjective`, `IsObjectiveAccomplished`, `SetObjectiveAccomplished`, `AllObjectivesAccomplished`), `TimerIsStarted`, `IsDefaultLogicPositive`, `IsDefaultLogicNegative`, `StartCutScene`, `EndCutScene` and `IsCutSceneRunning`; `Weather::GetRainIntensity`, `SetRainIntensity` and `SetRainVisible`, and `Game::EnableUpdateMissionOnPause`; `Game::GetActor`, `Actor::HasName`, `GameObject::IsIdle`, `GetNumActions` and `SetHighlighted`; the `PersonList(const char*)` constructor, `Game::GetFirefighters`, `GetDoctors` and `GetParamedics`; the type `VehicleList` with its `(int, int)` constructor, `GetNumVehicles` and `GetVehicle`, and `Game::ExistsFreeVehicle`; the type `PathList` with its constructor, `GetNumPaths` and `GetPath`, and `Path::SetOnFinishDeleteObject`; `Person::SetEscapePath` and `SetFleeing`; `PushActionPull` and `PushActionStopPulling`, with `IsPulling` now real and the map's `BlockedTarget` read; `System::GetTickCount` and `Log`. `Mission::GetCounter` now counts persons, injuries and deaths, and fails on a name the editor manual does not give. `GameObject::UnfreezePhysics` is registered to fail: the world has no rigid bodies. Traced only, as presentation without a window: `Game::CreateAreaLightsAroundTrigger`, `ShowHelpTextWindow` with one and two arguments, `CloseHelpTextWindow`, `SetDefaultMessageGroup`, `StopAmbientSound`, `SetAmbientSoundVolumeByName`, `Audio::PlaySoundtrack`, `SetMusicLevel`, `PlaySample`, `Camera::StartTransition`, `Mission::ShowBlackBars`, `HideBlackBars` and `PlayComment`, and the `ScriptInterface` calls `BlinkActionButton` and `BlinkEquipmentButton` (each by number and by name), `BlinkNavigatorAmbulanceButton`, `BlinkNavigatorFireDepartmentButton`, `BlinkSendVehicleTargetButton`, `BlinkCrewButton`, `BlinkAmbulanceVehicle` and `BlinkFireDepartmentVehicle`. The HUD's questions answer that nothing is open: `ScriptInterface::IsCurrentCommand`, `IsEquipmentMenuOpen` and `IsFireDepartmentVehicleSelected` false, `GetNumVehicleCrewMembersAdded` 0. Mission 01 runs from `Start` to its end through its own `GetMissionState`, to success and to the failure its script defines; its `Collapse` timer fails at `UnfreezePhysics` (T09 in [the task list](TASKS.md)).

T09's campaign missions add 123 signatures, `System::Log` with printf arguments among them in place of the one-string form, the class `OpenHouseList`, `OpenHouse` now derived from `GameObject`, and `Math::RANDMAX`. Implemented in the world: `Actor::HasNamePrefix` and `GetName` for objects, virtual objects, paths and triggers, and `HasName` now for all four; `Game::GetActors(int)` and `ActorList(int)`; `Game::GetGameObjects(int)` with `TYPE_PERSON` or `ACTOR_PERSON` only (probe 38); `Path(Actor*)` and `Path::IsValid`; `VehicleList(const char*)`; `OpenHouse(Actor*)`, `OpenHouseList(const char*)`, `GetNumOpenHouses` and `GetOpenHouse`; `GameObject::SetFlag` and `ClearFlag`, `EnableCommand`, `SetObjectPath` for persons and vehicles, `SetPosition(GameObject*)`, `ClearActions` and `SetCommandable`; `Person::SetEnteredHouseID`, `SetLife`, `SetHealth` and `IsEngineer`; `Vehicle::SetSmoking`, `IsSmoking` and `SetSmokeLevelDuration`; `Game::GetTime` in both forms and `SetTimeSpeed`; `Weather::Get`/`Set` `Fog`, `Storm`, `Snow` and `Flash` `Intensity` and `Set...Visible`; `Mission::SetCounter`, `IncCounter` with one and two arguments, `RemoveObjective` and `StartCountDown`, whose end calls the mission's `OnCountDownEnded`; `Game::CollectObstaclesOnTrigger`, `CollectObstaclesOnVirtualObject` with and without types, `GetNumInjuredPersonNotOnTransport` and `GetGameString`; `Math::rand` and `snprintf`; `System::Print` and `Error`, which is traced and lets the script go on. `SetObjectiveAccomplished` on an objective never added is now traced and changes nothing, and `SetRotation(GameObject*)` copies the facing the map placed an object with. Traced only, as presentation: `GameObject::StopParticleEffect`, `SetParticleEffectStrength`, `EnableSpecialLights`, `EnableHeadLights` and `SetAnimation`; `Audio::PlaySample3D` (which numbers its sound), `StopSample`, `SetVolume`, both `UpdatePos` and `PlaySoundtrack(const char*, float)`; `Vehicle::GetHeliSound` (0); `Mission::SetCountDownColor`, `Weather::SetFogColor`; `Game::EnableMultiSelection`, `SetNavigatorCounter` and `SetMapBoundsBlockCamera`; the six `Camera::Enable`/`Disable` movement calls; and 37 `ScriptInterface` calls of the tutorial and HUD; its 8 questions answer that no window is open, no message is shown and nothing is selected, `NoticeIsHidden` true. The runtime now passes a row of an array of objects to a pointer parameter (mission 6) and converts an object assigned to a variable of another class as its constructor would (mission 14). Each campaign mission's state after 60 s is in T09 in [the task list](TASKS.md).

T08 item 2's body settings add 3 signatures and the `PHYSIC_COLLISION_*` values, the host's own in Appendix B's order: `GameObject::SetPhysicsFriction(float)`, `SetCollisionResponseByForces(float)`, which missions 11 and 14 call on objects and 15 on a vehicle, and `SetCollisionMode(int)`, implemented for `ALL`, `NONE`, `NORESPONSE` and `NOWORLD` and failing for the other three. They act on the body of an object, person or vehicle in Jolt's steps; T08 item 2's block on them gives the rules.

T09 item 4 registers `int Audio::PlaySample3D(const char*, Vector)`, `void GameObject::AttachSound(int)` and `void GameObject::UnattachSound(int)`, and keeps these, `PlaySample3D` with its bool, `StopSample`, `SetVolume` and both `UpdatePos` for the sound player beside their trace lines; `PlaySample3D` numbers its sound from the session's count of sounds. Data's missions 2, 8, 10, 11, 14, 19, 20, d01, d02 and d03 call the two-argument `PlaySample3D`. LA Mod's siren and alarm commands, which attach sounds, stop earlier, at `EnableBlueLights` (`VcmdSiren`) and `IsSpecialLightEnabled` (`VcmdStart`, `VcmdAlarm`, `DummyCallCrew`), neither registered.

T09 item 4's lights add 2 signatures, `void GameObject::EnableBlueLights(bool)` and `bool GameObject::IsSpecialLightEnabled()`, and make world state of `EnableSpecialLights(bool)`, until then a presentation call, and `IsBlueLightEnabled()`, until then false: the lights are in the capture and a failed callback takes them back. `Vehicle::IsLightOn` still answers false and `Vehicle::SetSirenFile` is not registered. With them LA Mod's `VcmdAlarm` and `VcmdStart` run to their end and attach the fire stations' alarms. `VcmdSiren`, which LA's `MoveTo` runs on the one vehicle of LA's freeplay map that holds `VcmdAutoSirenOff`, attaches sound 0 to its dummy, whose `DummyUpdatePos` then fails at the bound of 1,024 commands issued by scripts at one tick boundary. `DummyCallCrew` stops at `Vehicle::IsCollidingWithVirtualObject`, not registered.

T09's actions and paths add 9 signatures, the enum `PathFinishedAction` with `PATH_DEFAULT` 0 and `PATH_STOP` 3 (the first probe run's values), and the world now calls a mission's `OnPathFinished`. Implemented in the world: `GameObject::PushActionUsePath`, whose end the mission hears of, `PushActionNOP` and `PushActionInterruptAnim`, which plays an animation for the sum of its frame times in the `.vmo` beside the model or in `adult_anim.vmo` and is `EActionSwitchAnim` to `IsCurrentAction`; `Vehicle::AddTrainWaggon`, with which a train draws its waggons at the gaps they stood at, and `AddSquad`; `GameObject::HasParticleEffectEnded`, with `StartParticleEffect` and `StopParticleEffect` now starting and stopping a particle effect object's emission (on any other object they stay traced only); `SetObjectPath` now for objects; and `OpenHouse::GetChildID`, `OpenDoor` and `CloseDoor` over the doors the prototype lists. Unestablished behaviour is marked with probe 50.

T08's armed persons add 17 signatures: `Person::SetShootFrequency`, `SetShootRange`, `SetShootPower`, `SetCivilsFleeRange`, `SetShootAtPsychologist`, `SetNeverResort`, `IsResorting`, `SetBehaviour`, `SetRole` and `SetPrimaryTarget`; `GameObject::IsAiming`, `PushActionShoot(int, Actor*)`, `PushActionPrepareAim`, `PushActionAimEnd` and `PushActionEquipWeapon`; `Vehicle::SetVehicleRole` and `SetAutoShoot`, which fails when switched on. With them come the 25 `BEHAVIOUR_*` constants, of which `SetBehaviour` carries out the gangsters' three attacking ones, `CIVILARMED` and `CIVILUNARMED` and fails the rest, and `VT_GANGSTER_GETAWAY`. `GetVehicleType` now answers a role `SetVehicleRole` set, and `IsCurrentAction` names `EActionShoot` and `EActionPrepareAim`. The world also calls a mission's `OnHit` for each shot (T08 in [the task list](TASKS.md), probe 49). Missions 12 and d02 now run 60 s with no failed call.

T09's calls for missions 5 to 20 and d01 add 37 signatures and the `GENDER_*`, `CONTAMINATION_*` and `DAT_*` values. Implemented in the world: `GameObjectList::ContainsSquad`, `ContainsPoliceSquad` and `ContainsNonSquad`; `GameObject::IsSquadInRange`, `IsPoliceSquadInRange`, `IsCollidingWithTrigger`, `HasAnyAction`, `SetUserData`, `GetUserData`, `SetPlacementNone`, `SetObjectPath(Path*)` and `SetSpeed`; `Person::GetBehaviour`, `GetGender`, `PushIgnoreEnergy` and `PopIgnoreEnergy`; `PersonList(int)`; `Vehicle::SetMaxEnergy`; `OpenHouse::GetEntranceDoorID`, `GetSquadPersonsInside`, `GetNonSquadPersonsInside`, `NumSquadPersonsInside` and `NumNonSquadPersonsInside`; the actions `PushActionMoveToPoint` with three and four arguments, `PushActionTurnTo(int, Actor*, float)` and `(int, Vector, float)` and `PushActionSwitchAnim`; `Path::GetStartPosition` and `GetPathSpeed`; `Vector::GetLen`; `System::GetEnvInt`. Traced only: `OpenHouse::SetDoorCollision`, and as presentation `Weather::SetFogColor(int, int)`, `Person::SetDisableGangsterSymbol`, `Vehicle::PlayAnimOpenDoor` and `PlayAnimCloseDoor`. `Audio::PlaySample` now returns its sound's number, `Actor::GetID` gives -1 for a null object, and `IsCurrentAction` and the action callbacks name `EActionMoveToPoint`. Unestablished behaviour is marked with probe 53, or with probes 7, 49 and 50 where they cover it. Each campaign mission's state after 60 s is in T09 in [the task list](TASKS.md).

T09's score and transitions add 1 signature, `const char* Mission::GetDefaultCommentForEfficiency(float)`, whose parameter `Em4.exe` names `efficiency_`; it answers one of `supervresult.xml`'s grades. `Mission::MissionScoring` gains `TimeResult` and `BudgetResult`, so its five members are those `Em4.exe` names, in its order. The world now calls a mission's `GetRating` and `GetSuccessComment` when it succeeds, with the scoring computed from the map's table (probe 54), and no longer lists them as not called. No mission script reads the campaign: the next mission is the session's (`Session::next_mission`, `--run --campaign`).

T09 item 3's camera adds 17 signatures: `Vector Camera::Get()`, `GetRotation`, `GetDirection` and `GetTransition` with reference parameters, `StartTransition(const char*, float, bool)`, `StartTransition(Vector, float, float, float, float)` and its six-number form, `SetCameraToLocation`, `EnableEntryPoint`, `Mission::StartCutScene(bool)`, `EndCutScene(bool)` and `EndCutScene(bool, float)`, `ShowBlackBars(float)`, `HideBlackBars(float)` and `CloseBlackBars(float, float)`; and, traced only, `Camera::StartCamShake` and `SetShakingEnabled`. `StartTransition(const char*, float)`, `ShowBlackBars()`, `HideBlackBars()` and the six `Enable`/`Disable` movement calls, traced only until now, act on the camera the session keeps as level state, and `StartCutScene()` and `EndCutScene()` keep and restore it. The world now calls a mission's `OnCameraTransitionFinished` and `OnJumpToEntryPoint`, which leave the list of callbacks not called. Unestablished behaviour is marked with probe 56. The tutorial gets past `Camera::Get` at 0.600 s and stops at 0.900 s at `Mission::IsCommentPlaying` (tutorial.script:619), not registered.

Every `.script` under each root's `Scripts/Game/Command` and `Scripts/Game/Mission`, loaded with this host, each root alone, as of T08 item 3 part (c). Data and LA are asserted in a test; BH, MT and SC come from a scratch pass.

| Root | Command files | Objects constructed | Mission files | Objects constructed |
|---|---:|---:|---:|---:|
| Data | 103 | 107 of 107 | 25 | 25 of 25 |
| LA | 102 | 242 of 242 | 15 | 11 of 11 |
| BH | 150 | 627 of 627 | 4 | none declared |
| MT | 113 | 353 of 353 | 3 | 0 of 1 |
| SC | 106 | 274 of 274 | 4 | none declared |

Every command object constructs since T08 item 3 registered `TargetPoint` (`PutInCar`, `MD03PutInCar`) and `VehicleType` (`Install`), which before stopped 3 objects in Data, BH and SC and 2 in LA and MT. Since T08 item 3 part (c) registered `OpenHouse` as a type, which 13 Data missions and 3 LA missions declare fields of, 5 Data mission objects do not construct: 17 declares a `VehicleList` field, 4, 18 and d03 a `FireObject` field, and mission 3's constructor calls `System::Log`; MT's declares a `GameDialog` field. Three Data missions failed on `ActorList` fields until T08 item 1 registered the type, and six Data missions and one LA mission met a `PersonList` field first until item 3 did. Since T09 registered the calls the campaign constructors make, all 25 Data mission objects construct; that row is as of then, the others as of T08 item 3 (c).

## Appendix A. Construct counts

Counted on the syntax trees, so comments, strings and the 21 bodies with syntax errors are excluded. "Files" is the number of files with at least one. The integer literal rows leave out integers in array sizes (Data 20, LA 98, BH 279, MT 286, SC 107) and in enums declared inside an object (Data 9).

| Construct | Data | LA | BH | MT | SC | Files |
|---|---:|---:|---:|---:|---:|---:|
| decl: '=' initializer | 4,062 | 3,672 | 7,082 | 3,720 | 2,705 | 540 |
| decl: array (1-D) | 1,635 | 1,758 | 2,947 | 1,245 | 1,152 | 414 |
| decl: array of builtin | 1 | 98 | 145 | 119 | 104 | 133 |
| decl: array of class type | 0 | 0 | 0 | 17 | 0 | 5 |
| decl: array with size from initializer | 1,634 | 1,660 | 2,671 | 945 | 1,045 | 398 |
| decl: char array | 1,634 | 1,660 | 2,802 | 1,109 | 1,048 | 407 |
| decl: class-type default construction | 155 | 209 | 412 | 149 | 181 | 172 |
| decl: const-qualified | 2,246 | 1,846 | 2,872 | 1,004 | 1,055 | 408 |
| decl: constructor arguments | 651 | 700 | 1,549 | 1,117 | 745 | 584 |
| decl: no initializer | 257 | 353 | 745 | 531 | 307 | 291 |
| decl: pointer declarator | 76 | 209 | 514 | 249 | 201 | 161 |
| decl: static local | 3 | 0 | 0 | 0 | 0 | 1 |
| expr: -> on an object (not a pointer) | 1 | 0 | 0 | 1 | 0 | 2 |
| expr: assignment %= | 4 | 0 | 0 | 0 | 0 | 4 |
| expr: assignment &= | 3 | 0 | 0 | 0 | 0 | 2 |
| expr: assignment *= | 12 | 3 | 5 | 6 | 3 | 11 |
| expr: assignment += | 48 | 4 | 35 | 38 | 3 | 41 |
| expr: assignment -= | 35 | 10 | 28 | 25 | 8 | 37 |
| expr: assignment /= | 0 | 0 | 4 | 0 | 0 | 1 |
| expr: assignment = | 3,214 | 954 | 2,122 | 1,339 | 460 | 313 |
| expr: assignment used as a value | 1 | 0 | 0 | 0 | 0 | 1 |
| expr: assignment \|= | 4 | 0 | 0 | 0 | 0 | 1 |
| expr: binary != | 398 | 491 | 1,159 | 701 | 511 | 563 |
| expr: binary % | 58 | 23 | 211 | 244 | 26 | 78 |
| expr: binary & | 4 | 0 | 0 | 0 | 0 | 1 |
| expr: binary && | 1,352 | 1,082 | 1,620 | 1,314 | 989 | 508 |
| expr: binary * | 198 | 60 | 220 | 90 | 51 | 131 |
| expr: binary + | 94 | 78 | 433 | 245 | 51 | 168 |
| expr: binary - | 117 | 33 | 139 | 61 | 25 | 79 |
| expr: binary / | 47 | 9 | 32 | 10 | 10 | 34 |
| expr: binary < | 1,099 | 463 | 749 | 585 | 278 | 263 |
| expr: binary <= | 73 | 17 | 125 | 82 | 17 | 93 |
| expr: binary == | 1,830 | 1,817 | 4,638 | 2,313 | 1,831 | 577 |
| expr: binary > | 288 | 238 | 715 | 303 | 214 | 275 |
| expr: binary >= | 136 | 48 | 87 | 82 | 25 | 118 |
| expr: binary \| | 110 | 185 | 260 | 218 | 187 | 294 |
| expr: binary \|\| | 758 | 1,440 | 3,322 | 1,707 | 1,627 | 587 |
| expr: call | 16,745 | 17,032 | 32,530 | 20,077 | 14,751 | 631 |
| expr: call of a script function | 612 | 112 | 1,338 | 411 | 18 | 127 |
| expr: cast c | 118 | 11 | 95 | 46 | 9 | 50 |
| expr: cast reinterpret_cast | 9 | 4 | 0 | 4 | 0 | 12 |
| expr: cast to builtin type | 81 | 14 | 78 | 30 | 8 | 40 |
| expr: cast to class type | 12 | 0 | 0 | 4 | 0 | 9 |
| expr: cast to class type pointer | 34 | 1 | 17 | 16 | 1 | 28 |
| expr: comparison operator written with a space | 2 | 1 | 1 | 1 | 1 | 6 |
| expr: delete | 1 | 0 | 0 | 0 | 0 | 1 |
| expr: float compared with == or != | 2 | 10 | 30 | 46 | 9 | 25 |
| expr: integer division or modulo | 73 | 18 | 198 | 30 | 23 | 66 |
| expr: member -> | 5,085 | 4,394 | 6,166 | 3,975 | 3,249 | 612 |
| expr: member . | 6,898 | 8,621 | 17,450 | 11,385 | 8,311 | 599 |
| expr: method call via -> | 4,746 | 4,282 | 6,166 | 3,925 | 3,249 | 612 |
| expr: method call via . | 6,152 | 8,398 | 16,895 | 10,762 | 8,167 | 599 |
| expr: parentheses | 321 | 236 | 585 | 416 | 265 | 373 |
| expr: postfix ++ | 1,006 | 362 | 662 | 509 | 219 | 233 |
| expr: postfix ++/-- used as a value | 12 | 1 | 0 | 0 | 0 | 6 |
| expr: postfix -- | 24 | 9 | 4 | 8 | 0 | 18 |
| expr: qualified call A::f() | 4,535 | 2,555 | 3,597 | 2,648 | 1,476 | 452 |
| expr: qualified name A::B | 9 | 0 | 0 | 1 | 0 | 7 |
| expr: string compared with == or != | 48 | 4 | 0 | 0 | 0 | 13 |
| expr: subscript [] | 2,900 | 1,935 | 1,443 | 1,698 | 1,152 | 173 |
| expr: temporary of class type T(...) | 147 | 154 | 289 | 144 | 51 | 167 |
| expr: ternary ?: | 4 | 0 | 5 | 1 | 1 | 7 |
| expr: unary ! | 1,447 | 1,436 | 2,505 | 1,498 | 1,283 | 603 |
| expr: unary & | 299 | 534 | 1,451 | 1,383 | 467 | 319 |
| expr: unary * | 154 | 27 | 1 | 11 | 6 | 40 |
| expr: unary ++ | 83 | 32 | 0 | 1 | 0 | 27 |
| expr: unary - | 351 | 179 | 683 | 348 | 184 | 412 |
| expr: unary -- | 7 | 2 | 0 | 0 | 0 | 3 |
| expr: unqualified call f() | 1,312 | 1,797 | 5,872 | 2,742 | 1,859 | 621 |
| function body with syntax error | 5 | 2 | 4 | 7 | 3 | 19 |
| lit: decimal integer | 4,630 | 5,017 | 11,633 | 6,600 | 4,096 | 615 |
| lit: empty string | 24 | 2 | 45 | 0 | 0 | 19 |
| lit: float with f suffix | 1,526 | 1,242 | 3,073 | 1,575 | 855 | 414 |
| lit: float without suffix | 14 | 21 | 63 | 73 | 19 | 36 |
| lit: hex integer | 26 | 11 | 0 | 1 | 0 | 35 |
| lit: octal integer | 2 | 1 | 0 | 0 | 0 | 3 |
| lit: string | 4,508 | 4,157 | 8,415 | 6,143 | 3,689 | 546 |
| lit: true/false | 2,980 | 2,895 | 6,182 | 3,714 | 2,692 | 624 |
| member: access specifier | 2 | 0 | 0 | 0 | 0 | 1 |
| member: array field | 197 | 37 | 0 | 4 | 0 | 36 |
| member: const field | 33 | 2 | 0 | 0 | 0 | 9 |
| member: constructor | 138 | 252 | 627 | 356 | 274 | 615 |
| member: destructor | 24 | 11 | 0 | 1 | 0 | 36 |
| member: enum (anonymous) | 1 | 0 | 0 | 0 | 0 | 1 |
| member: enum (named) | 3 | 0 | 0 | 0 | 0 | 3 |
| member: field | 1,083 | 296 | 53 | 96 | 40 | 175 |
| member: field with in-class initializer | 7 | 0 | 2 | 9 | 1 | 6 |
| member: method definition | 984 | 895 | 2,253 | 898 | 742 | 613 |
| member: method without return type | 1 | 1 | 0 | 0 | 0 | 2 |
| member: stray ';' | 1 | 0 | 0 | 0 | 0 | 1 |
| param: array parameter | 0 | 0 | 6 | 0 | 0 | 1 |
| param: pointer parameter | 1,021 | 1,357 | 2,556 | 1,345 | 1,254 | 610 |
| param: reference parameter | 5 | 1 | 254 | 0 | 0 | 14 |
| scope: local shadows an enclosing local | 47 | 27 | 30 | 39 | 38 | 65 |
| scope: local used after its block ended | 18 | 437 | 359 | 420 | 421 | 48 |
| scope: name declared twice in one block | 11 | 31 | 41 | 98 | 30 | 81 |
| scope: name redeclared after an earlier block's local | 996 | 775 | 1,132 | 833 | 693 | 257 |
| stmt: block | 5,575 | 3,773 | 6,784 | 4,351 | 2,950 | 631 |
| stmt: break | 1,320 | 323 | 219 | 447 | 18 | 83 |
| stmt: case | 1,137 | 351 | 908 | 481 | 38 | 81 |
| stmt: case falls through from previous case | 3 | 0 | 0 | 0 | 0 | 3 |
| stmt: case label that is a string | 600 | 248 | 0 | 73 | 0 | 36 |
| stmt: continue | 29 | 2 | 132 | 3 | 0 | 34 |
| stmt: declaration directly in a switch body | 12 | 1 | 0 | 15 | 0 | 17 |
| stmt: default | 1 | 1 | 10 | 23 | 1 | 11 |
| stmt: else | 288 | 330 | 639 | 602 | 315 | 360 |
| stmt: else if | 774 | 453 | 1,160 | 551 | 305 | 273 |
| stmt: empty ';' | 5 | 1 | 1 | 0 | 1 | 7 |
| stmt: expression | 12,058 | 9,054 | 15,867 | 10,500 | 6,890 | 630 |
| stmt: expression without effect | 8 | 1 | 0 | 0 | 0 | 7 |
| stmt: for | 959 | 369 | 548 | 418 | 201 | 234 |
| stmt: for with declaration | 941 | 369 | 548 | 418 | 201 | 234 |
| stmt: for without init | 6 | 0 | 0 | 0 | 0 | 2 |
| stmt: if | 4,303 | 3,857 | 8,719 | 4,603 | 3,180 | 623 |
| stmt: local declaration | 1,744 | 2,381 | 5,602 | 3,627 | 2,362 | 613 |
| stmt: return with value | 1,564 | 1,631 | 5,312 | 1,689 | 1,480 | 617 |
| stmt: return without value | 74 | 136 | 793 | 195 | 155 | 223 |
| stmt: switch | 164 | 64 | 99 | 102 | 3 | 81 |
| stmt: switch on a string | 103 | 49 | 0 | 12 | 0 | 36 |
| stmt: while | 6 | 0 | 0 | 1 | 0 | 7 |
| top: Object declaration | 0 | 1 | 1 | 0 | 1 | 3 |
| top: class declaration | 0 | 0 | 1 | 11 | 1 | 13 |
| top: class with base | 137 | 253 | 628 | 365 | 275 | 616 |
| top: class without base | 4 | 0 | 0 | 2 | 0 | 4 |
| top: enum (anonymous) | 14 | 2 | 0 | 0 | 0 | 12 |
| top: enum (named) | 17 | 0 | 0 | 3 | 0 | 13 |
| top: function definition | 2 | 8 | 41 | 6 | 8 | 18 |
| top: global constant | 2,214 | 1,835 | 2,771 | 995 | 1,055 | 403 |
| top: global variable | 0 | 41 | 319 | 197 | 58 | 175 |
| top: object declaration | 137 | 252 | 626 | 354 | 273 | 616 |
| top: statement at file scope | 0 | 0 | 0 | 20 | 0 | 1 |
| top: stray ';' | 0 | 4 | 4 | 4 | 4 | 14 |
| top: struct declaration | 4 | 0 | 0 | 2 | 0 | 4 |

## Appendix B. Engine constants

Upper-case names the scripts use without declaring them, after removing the 16 that other scripts declare or that nothing declares (section 2) and the `PROCESS_ID` the rewrite adds. `NULL` is included. Uses per root:

| Family | Names | Data | LA | BH | MT | SC |
|---|---:|---:|---:|---:|---:|---:|
| `ACTION_*` | 7 | 719 | 1,685 | 3,409 | 2,281 | 1,622 |
| `ACTOR_*` | 9 | 633 | 672 | 1,216 | 899 | 707 |
| `VT_*` | 36 | 302 | 285 | 470 | 335 | 309 |
| `RESTRICT_*` | 25 | 89 | 200 | 295 | 194 | 213 |
| `EQUIP_*` | 19 | 158 | 146 | 166 | 162 | 126 |
| `OF_*` | 22 | 144 | 170 | 103 | 175 | 86 |
| `TARGET_*` | 29 | 112 | 118 | 163 | 145 | 122 |
| `ROLE_*` | 5 | 115 | 98 | 90 | 136 | 43 |
| `BEHAVIOUR_*` | 25 | 60 | 72 | 70 | 84 | 33 |
| `NULL` | 1 | 19 | 38 | 107 | 108 | 32 |
| `CGROUP_*` | 16 | 40 | 55 | 84 | 59 | 54 |
| `INJUREREASON_*` | 8 | 21 | 54 | 66 | 95 | 41 |
| `TYPE_*` | 5 | 21 | 36 | 46 | 87 | 36 |
| `MISSION_*` | 3 | 151 | 52 | 0 | 0 | 0 |
| `BLT_*` | 3 | 0 | 38 | 80 | 34 | 41 |
| `DAT_*` | 4 | 6 | 28 | 24 | 46 | 22 |
| `CPE_*` | 17 | 25 | 19 | 21 | 18 | 21 |
| `PT_*` | 12 | 79 | 3 | 7 | 3 | 0 |
| `PHYSIC_*` | 7 | 51 | 1 | 0 | 15 | 0 |
| `PATH_*` | 2 | 31 | 14 | 0 | 2 | 0 |
| `MOVE_*` | 5 | 7 | 9 | 10 | 10 | 9 |
| `PLACEMENT_*` | 4 | 2 | 4 | 5 | 24 | 7 |
| `MCC_*` | 3 | 22 | 0 | 0 | 4 | 0 |
| `CONTAMINATION_*` | 3 | 14 | 2 | 3 | 7 | 0 |
| `CFN_*` | 2 | 8 | 3 | 5 | 4 | 4 |
| `TLT_*` | 3 | 0 | 3 | 7 | 5 | 8 |
| `TERRAIN_*` | 8 | 6 | 0 | 10 | 6 | 0 |
| `GENDER_*` | 4 | 6 | 0 | 0 | 16 | 0 |
| `PERSONSTATE_*` | 1 | 3 | 4 | 5 | 4 | 4 |
| `OBS_*` | 2 | 10 | 0 | 2 | 2 | 0 |
| `HALT_*` | 2 | 2 | 2 | 3 | 1 | 2 |
| `Math::` | 1 | 8 | 0 | 0 | 1 | 0 |
| `RESTRICT2_*` | 3 | 3 | 2 | 2 | 1 | 1 |
| `GROUP_*` | 2 | 5 | 0 | 0 | 0 | 0 |
| `CONTINUE` | 1 | 4 | 0 | 0 | 0 | 0 |
| `Process::` | 1 | 1 | 0 | 0 | 0 | 0 |
| `SDE_*` | 1 | 1 | 0 | 0 | 0 | 0 |

- `ACTION_*`: ACTION_APPEND, ACTION_CONTINUE, ACTION_INSERT, ACTION_INSERTAFTERFIRST, ACTION_NEWLIST, ACTION_REPLACEFIRST, ACTION_SKIP
- `ACTOR_*`: ACTOR_FLOOR, ACTOR_HOUSE, ACTOR_OBJECT, ACTOR_OPEN_HOUSE, ACTOR_PATH, ACTOR_PERSON, ACTOR_SPAWNPOINT, ACTOR_VEHICLE, ACTOR_VIRTUAL
- `VT_*`: VT_ALL_SQUAD_VEHICLES, VT_AMBULANCE_ITW, VT_AMBULANCE_NEF, VT_AMBULANCE_RHC, VT_AMBULANCE_RHF, VT_AMBULANCE_RTW, VT_AMBULANCE_TRANSEVAC, VT_BUS, VT_DRIVERCAR, VT_FIREFIGHTERS_ASF, VT_FIREFIGHTERS_DEKONP, VT_FIREFIGHTERS_DLK, VT_FIREFIGHTERS_FLB, VT_FIREFIGHTERS_FMB, VT_FIREFIGHTERS_GTF, VT_FIREFIGHTERS_LF, VT_FIREFIGHTERS_LPF, VT_FIREFIGHTERS_RW, VT_FIREFIGHTERS_TFMB, VT_FIREFIGHTERS_TLF, VT_GANGSTER_GETAWAY, VT_NOSQUAD, VT_POLICE_GETAWAY, VT_POLICE_GTW, VT_POLICE_MTW, VT_POLICE_PHC, VT_POLICE_STW, VT_POLICE_SW, VT_POLICE_WAW, VT_TAXI, VT_THW_FGRB_BLF, VT_THW_FGRI_EKW, VT_THW_FGRR_BKF, VT_THW_FGRR_RL, VT_THW_FGRR_TRL, VT_THW_FGRT_BH
- `RESTRICT_*`: RESTRICT_BULLDOZABLE, RESTRICT_BURNING, RESTRICT_COOLABLE, RESTRICT_CUTABLE, RESTRICT_FLOTSAM, RESTRICT_HASCHAINSAW, RESTRICT_HASFIREAXE, RESTRICT_HASFIREEXT, RESTRICT_HASFIREHOSE, RESTRICT_HASFLASHGRENADE, RESTRICT_HASJUMPPAD, RESTRICT_HASROADBLOCK, RESTRICT_HASSHEARS, RESTRICT_IDLE, RESTRICT_NOTARRESTED, RESTRICT_NOTBURNING, RESTRICT_NOTDESTROYED, RESTRICT_NOTINJURED, RESTRICT_NOTLINKED, RESTRICT_PULLABLE, RESTRICT_RECOVERABLE, RESTRICT_SELFEXECUTE, RESTRICT_SHOOTABLE, RESTRICT_TRANSPORTABLE, RESTRICT_USABLE
- `EQUIP_*`: EQUIP_BOTTLE, EQUIP_CHAINSAW, EQUIP_DEALERCASE, EQUIP_DUMMYRIFLE, EQUIP_EMERGENCY_CASE, EQUIP_FIREAXE, EQUIP_FIREHOSE, EQUIP_FIRE_EXTINGUISHER, EQUIP_FLASHGRENADE, EQUIP_JUMPPAD, EQUIP_NONE, EQUIP_PISTOL, EQUIP_REDIRECTSIGN, EQUIP_RIFLE, EQUIP_ROADBLOCK, EQUIP_SHEARS, EQUIP_STARTERFLAG, EQUIP_THW_CASE, EQUIP_TVCAMERA
- `OF_*`: OF_ACCESSIBLE, OF_BLOCKED, OF_CARRYABLE_BY_BULLDOZER, OF_COOLABLE, OF_CUTABLE, OF_FLOTSAM, OF_HAS_CHAINSAW, OF_HAS_FIREAXE, OF_HAS_FIRE_EXTINGUISHER, OF_HAS_FLASHGRENADE, OF_HAS_HOSE, OF_HAS_JUMPPAD, OF_HAS_ROADBLOCK, OF_HAS_SHEARS, OF_HIDDEN, OF_PERSON_ENCLOSED, OF_PULLABLE, OF_RECOVERABLE, OF_SHOOTABLE, OF_TRANSPORTABLE, OF_USABLE, OF_USABLE_WITH_MEGAPHONE
- `TARGET_*`: TARGET_ANY, TARGET_AXE, TARGET_CHAINSAW, TARGET_DLK_BASKET_BASE, TARGET_ENGINE, TARGET_ENGINE_EXTINGUISH, TARGET_ENTRANCEDOOR, TARGET_ENTRY_WINDOW_PARKING, TARGET_EQUIPMENTDOOR, TARGET_EXTINGUISH, TARGET_EXTINGUISH_PERSON, TARGET_FIREHOSE_HOOKUP, TARGET_FLAME_EFFECT, TARGET_FOLLOW, TARGET_FREE_CONNECTOR, TARGET_INSTALL_FGRB, TARGET_LOADUP, TARGET_MEGAPHONE_DISTANCE, TARGET_OBJECTSURFACE, TARGET_PASSENGERDOOR, TARGET_RANDOM, TARGET_REARDOOR, TARGET_SHEARSDOOR, TARGET_SHOOT, TARGET_TOUCHPERSON, TARGET_TREATMENT, TARGET_UNLOAD, TARGET_UNLOAD_TFMB, TARGET_USE
- `ROLE_*`: ROLE_ANIMAL, ROLE_CIVILIAN, ROLE_DROWNING, ROLE_GANGSTER, ROLE_SQUAD
- `BEHAVIOUR_*`: BEHAVIOUR_ANIMAL_ATTACKINGWOLF, BEHAVIOUR_ANIMAL_COW, BEHAVIOUR_ANIMAL_DEER, BEHAVIOUR_ANIMAL_HORSE, BEHAVIOUR_ANIMAL_POLARBEAR, BEHAVIOUR_ANIMAL_SHEEP, BEHAVIOUR_ANIMAL_WOLF, BEHAVIOUR_CIVILIAN_GAZER, BEHAVIOUR_CIVILIAN_HOSTAGE, BEHAVIOUR_CIVILIAN_NORMAL, BEHAVIOUR_CIVILIAN_PANIC, BEHAVIOUR_GANGSTER_ATTACKALL, BEHAVIOUR_GANGSTER_ATTACKSQUAD, BEHAVIOUR_GANGSTER_ATTACKSQUAD_SMART, BEHAVIOUR_GANGSTER_CIVILARMED, BEHAVIOUR_GANGSTER_CIVILUNARMED, BEHAVIOUR_GANGSTER_FISTFIGHT, BEHAVIOUR_GANGSTER_GUARDHOSTAGE, BEHAVIOUR_GANGSTER_GUARDPASSAGE, BEHAVIOUR_GANGSTER_THROWMOLOTOV, BEHAVIOUR_GANGSTER_THROWSTONES, BEHAVIOUR_SQUAD_FIREFIGHTER, BEHAVIOUR_SQUAD_POLICE, BEHAVIOUR_SQUAD_RESCUE, BEHAVIOUR_SQUAD_THW
- `NULL`: NULL
- `CGROUP_*`: CGROUP_ARREST, CGROUP_CANNON_WAW, CGROUP_CARRY_PERSON, CGROUP_CRANE, CGROUP_DLK_BASKET, CGROUP_DOG, CGROUP_DRAW_WEAPON, CGROUP_FIREHOSE, CGROUP_GETEQUIPMENT, CGROUP_INSTALL, CGROUP_LIGHT, CGROUP_PICKUP, CGROUP_PULLING, CGROUP_SEARCHLIGHT, CGROUP_SHIPDROP, CGROUP_UNLOADVEHICLE
- `INJUREREASON_*`: INJUREREASON_CONTAM_ATOM, INJUREREASON_CONTAM_BIO, INJUREREASON_CONTAM_CHEM, INJUREREASON_DROWN, INJUREREASON_ENERGY, INJUREREASON_FIRE, INJUREREASON_SHOT, INJUREREASON_UNKNOWN
- `TYPE_*`: TYPE_HOUSE, TYPE_OBJECT, TYPE_OPEN_HOUSE, TYPE_PERSON, TYPE_VEHICLE
- `MISSION_*`: MISSION_FAILED, MISSION_RUNNING, MISSION_SUCCEEDED
- `BLT_*`: BLT_BOTH, BLT_NONE, BLT_RIGHT
- `DAT_*`: DAT_EQUIPMENT, DAT_NONE, DAT_PERSON, DAT_SPECIAL
- `CPE_*`: CPE_ACCESSIBLE_HOUSE, CPE_ASKABLE_PERSON, CPE_CAR_W_ENCLOSED_PERSON, CPE_COOLABLE_OBJECTS, CPE_CUTABLE_OBJECTS, CPE_DROWNING_PERSONS, CPE_EXTINGUISHABLE_OBJECTS, CPE_FREE_DLK, CPE_FREE_HOSE_CONNECTION, CPE_HOUSE_FOR_JUMPPAD, CPE_INJURED_PERSON, CPE_LOCKED_HOUSE, CPE_NONIJURED_PERSON, CPE_OBJECTS_PULLABLE, CPE_REPAIRABLE_CAR, CPE_USABLE_WM_OBJECTS, CPE_WOUNDED_SQUAD
- `PT_*`: PT_DOCTOR, PT_ENGINEER, PT_FIREFIGHTER_ABC, PT_FIREFIGHTER_MASK, PT_FIREFIGHTER_NORMAL, PT_NOSQUAD, PT_PARAMEDIC, PT_POLICEMEN, PT_PSYCHOLOGIST, PT_SCOUT, PT_SHARPSHOOTER, PT_SHOOTER
- `PHYSIC_*`: PHYSIC_COLLISION_ALL, PHYSIC_COLLISION_NOEXTERNALBODIES, PHYSIC_COLLISION_NOINTERNALBODIES, PHYSIC_COLLISION_NONE, PHYSIC_COLLISION_NORESPONSE, PHYSIC_COLLISION_NOTRACELINE, PHYSIC_COLLISION_NOWORLD
- `PATH_*`: PATH_DEFAULT, PATH_STOP
- `MOVE_*`: MOVE_ABORT, MOVE_HOUSE_TO_HOUSE, MOVE_HOUSE_TO_POSITION, MOVE_INTO_HOUSE, MOVE_TO_POSITION
- `PLACEMENT_*`: PLACEMENT_AXISALIGNED, PLACEMENT_BOXALIGNED, PLACEMENT_CUSTOM_PLACEMENT, PLACEMENT_NONE
- `MCC_*`: MCC_HALT_CONTINUE, MCC_HALT_DONE, MCC_IGNORE_CONTINUE
- `CONTAMINATION_*`: CONTAMINATION_ATOMIC, CONTAMINATION_BIOLOGICAL, CONTAMINATION_CHEMICAL
- `CFN_*`: CFN_FAIL, CFN_NEEDED
- `TLT_*`: TLT_GREEN, TLT_NONE, TLT_RED
- `TERRAIN_*`: TERRAIN_ANYTHING, TERRAIN_BOAT, TERRAIN_CAR, TERRAIN_OFFROAD, TERRAIN_RAISE, TERRAIN_SOFTEN, TERRAIN_TRACKVEHICLE, TERRAIN_TRAFFIC
- `GENDER_*`: GENDER_ANIMAL, GENDER_CHILD, GENDER_FEMALE, GENDER_MALE
- `PERSONSTATE_*`: PERSONSTATE_NORMAL
- `OBS_*`: OBS_FULLBURNED, OBS_HALFBURNED
- `HALT_*`: HALT_PERSONS, HALT_VEHICLES
- `Math::`: Math::RANDMAX
- `RESTRICT2_*`: RESTRICT2_CANBEPICKEDUP, RESTRICT2_ISHYDRANT, RESTRICT2_ISHYDRANTORSELF
- `GROUP_*`: GROUP_AMBULANCE, GROUP_FIREDEPT
- `CONTINUE`: CONTINUE
- `Process::`: Process::PRIORITY_REALTIME
- `SDE_*`: SDE_CLICKED

## Appendix C. Host API catalogue

Every engine function the scripts call, with calls per root. A method called on `Person`, `Vehicle`, `GameObject` or `Actor` receivers is listed once, under the most general receiver seen. "(constructor)" counts declarations and temporaries of the type built from arguments, such as `Vehicle v(Caller)` or `Vector(0, 0, 0)`. ◆ marks a function the community SDK pages name. The one call of an enumerator as a function (`GENDER_FEMALE()` in MT) is left out.

Argument types: `str` a string literal or `char` array, `int`, `float` and `bool` a literal or variable of that type, `T*` a pointer variable, `&T` the address of a `T`, `T` a wrapper or value of that type, `ACTION_*` and similar a constant of that family, `bitor` flags combined with `|`, `arith` an arithmetic expression, `?` a type the analysis could not infer. The two most common argument lists are shown with their share; "+n" counts the other forms. A call with several arities shows each as a separate form.

Result use: discarded (an expression statement), condition (`if`, loop, `!`, `&&`, `||`), operand (arithmetic or comparison), argument (passed to another call), initializer or assigned (stored in a variable), receiver (`.` or `->` applied to the result), returned, dereferenced, construct (a constructor in a declaration).
### GameObject

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| HasCommand ◆ | 95 | 799 | 1,919 | 1,109 | 832 | `(str)` | condition 97%, operand 2% |
| GetPrototypeFileName | 1 | 491 | 1,853 | 551 | 650 | `()` | argument 100%, initializer 0% |
| RemoveCommand ◆ | 14 | 742 | 1,194 | 620 | 786 | `(str)` | discarded |
| AssignCommand ◆ | 24 | 614 | 1,207 | 631 | 725 | `(str)` | discarded |
| PushActionExecuteCommand ◆ | 1 | 466 | 994 | 735 | 482 | `(ACTION_*, str, GameObject*, int, bool)` 42%; `(ACTION_*, str, &Vehicle, int, bool)` 21%; +13 | discarded |
| PushActionWait ◆ | 65 | 341 | 835 | 370 | 306 | `(ACTION_*, float)` 99%; `(ACTION_*, int)` 1%; +1 | discarded |
| PushActionMove ◆ | 162 | 226 | 375 | 262 | 221 | `(ACTION_*, Vector)` 55%; `(ACTION_*, Actor*, TARGET_*)` 14%; +13 | discarded |
| PushActionTurnTo | 76 | 128 | 253 | 228 | 133 | `(ACTION_*, Actor*)` 41%; `(ACTION_*, Vector)` 37%; +9 | discarded |
| PushActionSwitchAnim | 31 | 152 | 269 | 199 | 155 | `(ACTION_*, str)` | discarded 100%, address taken 0% |
| SetPosition ◆ | 44 | 96 | 200 | 203 | 98 | `(Vector)` 96%; `(&GameObject)` 3%; +5 | discarded |
| IsCollidingWithVirtualObject |  | 61 | 302 | 96 | 75 | `(str)` | condition 59%, returned 37% |
| GetFirehoseID | 34 | 80 | 177 | 76 | 92 | `()` | operand 100%, condition 0% |
| IsEquipped | 21 | 67 | 176 | 84 | 75 | `()` | condition 97%, operand 3% |
| PushActionDeleteOwner | 24 | 64 | 132 | 140 | 63 | `(ACTION_*)` | discarded 100%, address taken 0% |
| (constructor) | 59 | 53 | 107 | 138 | 63 | `(Actor*)` 75%; `(GameObject*)` 15%; +4 | construct 89%, receiver 4% |
| IsPulling | 18 | 70 | 175 | 68 | 76 | `()` | condition 98%, operand 2% |
| SetCommandable ◆ | 7 | 52 | 137 | 153 | 57 | `(bool)` | discarded |
| GetEquipment | 96 | 68 | 88 | 78 | 71 | `()` | operand |
| GetPlayerMP |  | 83 | 201 | 24 | 87 | `()` | argument 65%, operand 24% |
| IsCurrentAction | 28 | 52 | 148 | 68 | 66 | `(str)` | condition 98%, operand 2% |
| SetAnimation | 48 | 79 | 118 | 39 | 78 | `(str)` | discarded |
| UpdatePlacement | 5 | 48 | 127 | 118 | 51 | `()` | discarded |
| SetPlayerMP |  | 68 | 152 | 24 | 72 | `(int)` | discarded |
| SetRotation ◆ | 20 | 74 | 90 | 57 | 74 | `(float, float, float, float, float, float, float, float, float)` 77%; `(GameObject*)` 14%; +4 | discarded |
| GetRotation |  | 59 | 87 | 71 | 64 | `(float, float, float, float, float, float, float, float, float)` | discarded |
| SetObjectPath | 74 | 45 | 134 | 4 | 16 | `(str, float, bool)` 63%; `(str)` 22%; +4 | discarded |
| SetSpeed | 4 | 40 | 111 | 73 | 44 | `(float)` | discarded |
| SetChildEnabled | 15 | 43 | 54 | 94 | 42 | `(str, bool)` | discarded |
| EnableSpecialLights ◆ | 34 | 50 | 93 | 13 | 39 | `(bool)` | discarded |
| IsFlagSet ◆ | 41 | 61 | 38 | 52 | 31 | `(OF_*)` | condition |
| EnableBlueLights ◆ |  | 52 | 68 | 45 | 50 | `(bool)` | discarded |
| GetObjectType | 19 | 36 | 42 | 77 | 36 | `()` | operand |
| PushActionUsePath | 12 | 13 | 164 | 7 | 2 | `(ACTION_*, str, float, bool)` 83%; `(ACTION_*, str, float)` 8%; +4 | discarded |
| GetBoundingRadiusDistXYToObject | 1 | 46 | 54 | 43 | 46 | `(&Person)` 59%; `(&Vehicle)` 20%; +3 | operand 99%, initializer 1% |
| HasObjectPath | 8 | 28 | 79 | 39 | 27 | `(NULL)` 88%; `(str)` 12% | condition 99%, operand 1% |
| EnableBlinker |  | 38 | 79 | 20 | 40 | `(BLT_*)` | discarded |
| SetFlag ◆ | 47 | 40 | 17 | 62 | 6 | `(OF_*)` | discarded |
| PushActionShowHide | 2 | 27 | 68 | 45 | 28 | `(ACTION_*, bool)` | discarded |
| StopParticleEffect | 119 | 50 |  |  |  | `()` | discarded |
| SetSelectable | 43 | 16 | 69 | 17 | 18 | `(bool)` | discarded |
| IsChildEnabled |  | 26 | 55 | 48 | 32 | `(str)` | condition 97%, address taken 1% |
| SetEquipment ◆ | 31 | 38 | 32 | 41 | 13 | `(EQUIP_*)` | discarded |
| PushActionGetEquipment | 8 | 28 | 33 | 26 | 28 | `(ACTION_*, Actor*, EQUIP_*)` 90%; `(ACTION_*, &Vehicle, EQUIP_*)` 7%; +1 | discarded |
| ClearActions | 20 | 13 | 61 | 13 | 16 | `()` | discarded |
| EnableHeadLights |  |  | 66 | 35 | 15 | `(bool)` | discarded |
| IsBlueLightEnabled |  | 33 | 19 | 21 | 31 | `()` | condition |
| IsSelected | 70 | 3 | 9 | 11 | 8 | `()` | condition |
| ClearFlag ◆ | 43 | 22 | 6 | 26 | 3 | `(OF_*)` | discarded |
| IsAiming | 6 | 21 | 28 | 21 | 21 | `()` | condition 89%, returned 11% |
| IsCarried | 30 | 16 | 18 | 13 | 16 | `()` | condition 96%, operand 4% |
| GetChildPosition | 1 | 13 | 23 | 31 | 21 | `(str)` 99%; `(int)` 1% | initializer 66%, argument 29% |
| PushActionReturnToBase | 4 | 16 | 36 | 5 | 27 | `(ACTION_*)` | discarded |
| Burn ◆ | 25 | 47 | 5 | 10 |  | `()` | discarded |
| IsCurrentAnimation |  | 18 | 20 | 26 | 23 | `(str)` | condition |
| StartParticleEffect | 74 | 9 |  |  |  | `()` | discarded |
| RemoveObjectPath | 3 | 21 | 28 | 16 | 10 | `()` | discarded |
| IsBurning | 29 | 10 | 17 | 10 | 4 | `()` | condition 99%, operand 1% |
| SetCollisionMode | 51 | 1 |  | 15 |  | `(PHYSIC_*)` | discarded |
| PushActionShoot | 24 | 9 | 10 | 15 | 8 | `(ACTION_*, &Person)` 53%; `(ACTION_*, Actor*)` 24%; +1 | discarded |
| EnablePhysicsSimulation | 57 | 3 |  | 1 |  | `()` 87%; `(bool, bool, bool)` 5%; +2 | discarded |
| PushActionEquipWeapon | 5 | 11 | 23 | 9 | 10 | `(ACTION_*, bool)` | discarded |
| SetLookatDir |  |  | 24 | 22 | 10 | `(float, float, float)` 68%; `(arith, arith, float)` 18%; +2 | discarded |
| GetCarriedObjects | 15 | 9 | 9 | 12 | 9 | `()` | initializer 67%, receiver 33% |
| PushActionFlyTo | 13 | 12 | 11 | 6 | 12 | `(ACTION_*, Vector, bool, float)` 93%; `(ACTION_*, &Path, ?, ?)` 4%; +1 | discarded |
| PushActionEnterHouse | 16 | 8 | 9 | 12 | 8 | `(ACTION_*, Actor*)` 34%; `(ACTION_*, int)` 25%; +4 | discarded |
| PushActionDeinstall | 10 | 12 | 10 | 9 | 11 | `(ACTION_*)` | discarded |
| PushActionEnterCar | 8 | 8 | 18 | 12 | 6 | `(ACTION_*, &Vehicle)` 67%; `(ACTION_*, Actor*)` 33% | discarded |
| PushActionUseEquipment | 11 | 11 | 10 | 12 | 7 | `(ACTION_*, Actor*, int, float)` 51%; `(ACTION_*, &GameObject, int, float)` 20%; +2 | discarded |
| GetObjectsInRange | 4 | 1 | 18 | 22 | 6 | `(float, ACTOR_*)` 94%; `(float, bitor)` 6% | initializer |
| IsCommandEnabled | 2 | 2 | 18 | 9 | 18 | `(str)` | condition |
| PushActionArrest | 4 | 11 | 13 | 11 | 9 | `(ACTION_*, &Person, bool)` 71%; `(ACTION_*, Actor*, bool)` 10%; +4 | discarded |
| GetFireChild | 39 | 3 |  | 6 |  | `(int)` 65%; `(str)` 35% | receiver 44%, initializer 38% |
| IsPhysicsSimulationEnabled | 12 | 6 | 9 | 11 | 6 | `()` | condition |
| GetHydrant | 1 | 6 | 14 | 11 | 12 | `()` | initializer |
| IsHidden | 27 |  |  | 17 |  | `()` | condition |
| SetPlacement | 2 | 4 | 5 | 24 | 7 | `(PLACEMENT_*)` | discarded |
| GetEntrancePosition | 16 | 3 | 3 | 15 | 3 | `(bool)` 72%; `(bool, float)` 28% | initializer 65%, assigned 22% |
| UnfreezePhysics | 35 | 1 |  |  |  | `()` | discarded |
| SetHighlighted | 36 |  |  |  |  | `(bool)` | discarded |
| PushActionBasketDown | 7 | 7 | 6 | 8 | 7 | `(ACTION_*, Vector)` | discarded |
| AttachSound |  | 8 | 17 | 3 | 7 | `(int)` | discarded |
| IsCarryingAnything | 8 | 6 | 6 | 7 | 6 | `()` | operand 61%, condition 36% |
| PushActionMoveToPoint | 17 | 5 | 2 | 5 | 2 | `(ACTION_*, &GameObject, float)` 74%; `(ACTION_*, &Person, float)` 10%; +2 | discarded |
| IsSpecialLightEnabled |  | 7 | 16 | 1 | 7 | `()` | condition |
| SetParticleEffectStrength | 11 | 19 |  |  |  | `(float)` | discarded |
| GetNumFireChilds | 16 | 2 |  | 11 |  | `()` | operand 66%, initializer 28% |
| Deselect | 4 | 2 | 6 | 10 | 6 | `()` | discarded |
| HasChild |  |  | 8 | 14 | 6 | `(str)` | condition |
| UnattachSound |  | 5 | 10 | 6 | 5 | `(int)` | discarded |
| PushActionPrepareAim | 1 | 5 | 7 | 7 | 5 | `(ACTION_*)` | discarded |
| SetPausePath | 2 | 21 |  | 2 |  | `(bool)` | discarded |
| IsMoving | 10 | 4 | 3 | 7 | 1 | `()` | condition |
| IsIdle | 20 | 1 | 1 | 2 | 1 | `()` | condition |
| Explode | 17 | 8 |  |  |  | `()` | discarded |
| EnableTrafficLight |  | 3 | 7 | 5 | 8 | `(TLT_*)` | discarded |
| PushActionFistFight | 6 | 2 | 4 | 8 | 2 | `(ACTION_*, &Person, bool)` 68%; `(ACTION_*, Actor*)` 27%; +1 | discarded |
| PushActionRemoveEquipment | 1 | 2 | 14 | 3 | 2 | `(ACTION_*)` | discarded |
| PushActionAimEnd | 1 | 4 | 6 | 6 | 4 | `(ACTION_*)` | discarded |
| IsHydrant | 2 | 2 | 9 | 6 | 2 | `()` | condition |
| HasAnimation | 7 | 4 | 4 | 2 | 4 | `(str)` | condition 95%, operand 5% |
| PushActionLeaveHouse | 5 | 3 | 3 | 7 | 3 | `(ACTION_*, &?)` 48%; `(ACTION_*, &Actor)` 33%; +1 | discarded |
| PushActionInstall | 3 | 5 | 4 | 3 | 5 | `(ACTION_*, Actor*)` 60%; `(ACTION_*, int)` 25%; +2 | discarded |
| PushActionExtinguish | 3 | 3 | 4 | 4 | 5 | `(ACTION_*, Actor*, float)` | discarded |
| PushActionLoadUp | 5 | 3 | 3 | 5 | 3 | `(ACTION_*, Actor*)` 63%; `(ACTION_*, GameObject*)` 37% | discarded |
| GetNumActiveFireChilds | 4 | 2 | 4 | 4 | 4 | `()` | operand |
| PushActionCannonExtinguish | 4 | 2 | 4 | 4 | 4 | `(ACTION_*, Actor*, float, bool)` | discarded |
| PushActionLiftWithCrane | 3 | 4 | 4 | 3 | 4 | `(ACTION_*, Actor*)` | discarded |
| PushActionPutInCar | 3 | 4 | 3 | 3 | 4 | `(ACTION_*, Actor*)` 94%; `(ACTION_*, &Person)` 6% | discarded |
| GetLookatDir | 5 |  | 4 | 4 | 4 | `(float, float, float)` 53%; `()` 47% | discarded 53%, argument 35% |
| IsInsideMap | 4 | 2 | 4 | 6 |  | `()` | condition |
| RemoveEquipment ◆ | 2 | 3 | 4 | 4 | 3 | `()` | discarded |
| GetObjectPath | 2 | 2 | 7 | 3 | 2 | `()` | initializer |
| GetPrototypeName | 1 |  |  | 15 |  | `()` | argument |
| GetBlinkerStatus |  |  | 1 | 14 | 1 | `()` | operand |
| PushActionCool | 3 |  | 4 | 4 | 4 | `(ACTION_*, Actor*)` | discarded |
| PushActionEnterBasket | 3 | 3 | 3 | 3 | 3 | `(ACTION_*, Actor*)` | discarded |
| ApplyForce | 15 |  |  |  |  | `(int, Vector, Vector)` 73%; `(int, Vector, float)` 27% | discarded |
| IsHydrantInUse | 3 | 2 | 4 | 3 | 2 | `()` | condition |
| IsPathPaused | 4 | 10 |  |  |  | `()` | condition 43%, returned 29% |
| GetNumActions | 6 | 1 | 2 | 4 | 1 | `()` | operand |
| StartPhysicsEvent | 14 |  |  |  |  | `(int)` | discarded |
| GetBurningStatus | 10 |  | 2 | 2 |  | `()` | operand |
| DisablePhysicsSimulation | 7 | 2 | 1 | 3 | 1 | `()` 93%; `(bool)` 7% | discarded |
| PushActionDisappear | 12 |  |  | 2 |  | `(ACTION_*, float)` 50%; `(ACTION_*, float, float, bool)` 43%; +1 | discarded |
| IsCommandable | 2 |  |  | 12 |  | `()` | condition |
| GetPhysicsLinearVelocity | 5 | 2 | 2 | 2 | 2 | `(int, Vector)` | discarded |
| PushActionUse | 3 | 3 | 2 | 3 | 2 | `(ACTION_*, Actor*)` 77%; `(ACTION_*, &GameObject)` 23% | discarded |
| PushActionMoveWithHose | 2 | 4 | 2 | 3 | 2 | `(ACTION_*, Vector)` 62%; `(ACTION_*, ?)` 38% | discarded |
| SetLightEnabled |  |  | 10 | 3 |  | `(int, bool)` | discarded |
| GetSpeed |  |  | 1 | 12 |  | `()` | operand 77%, argument 15% |
| PushActionLightOn | 4 | 2 | 2 | 2 | 2 | `(ACTION_*, bool)` | discarded |
| PushActionMoveBucket | 4 | 2 | 2 | 2 | 2 | `(ACTION_*, Actor*, bool)` | discarded |
| IsInsideWater | 6 |  | 1 | 4 | 1 | `()` | condition |
| IsWaterCannonActive | 4 | 4 | 4 |  |  | `()` | returned 50%, operand 50% |
| PushActionLift | 3 | 2 | 3 | 1 | 2 | `(ACTION_*, Actor*)` 73%; `(ACTION_*, &GameObject)` 18%; +1 | discarded |
| IsBridge | 1 | 1 | 1 | 7 | 1 | `()` | condition |
| GetParentHouseID | 3 | 2 | 2 |  | 3 | `()` | operand |
| PushActionBasketUp | 2 | 2 | 1 | 3 | 2 | `(ACTION_*)` | discarded |
| IsBurningOutside | 2 | 1 | 2 | 3 | 2 | `()` | condition |
| PushActionHalt | 2 | 2 | 3 | 1 | 2 | `(ACTION_*, int, HALT_*)` | discarded |
| IsPhysicsFreezed | 6 | 1 | 1 | 1 | 1 | `()` | condition |
| PushActionInterruptAnim | 6 | 2 |  | 2 |  | `(ACTION_*, str)` 80%; `(ACTION_*, str, float, bool)` 20% | discarded |
| IsJumppad | 2 | 2 | 2 | 2 | 2 | `()` | condition |
| HasAnyAction | 5 | 1 | 1 | 2 | 1 | `()` | condition |
| FreezePhysics | 8 |  |  | 2 |  | `()` | discarded |
| ChangeModel | 2 | 1 | 1 | 5 | 1 | `(str)` | discarded |
| PushActionCheckFreeConnector | 1 | 2 | 2 | 2 | 2 | `(ACTION_*, Actor*)` 56%; `(ACTION_*, &Vehicle)` 44% | discarded |
| PushActionTurnBase | 2 | 1 | 2 | 2 | 2 | `(ACTION_*, Actor*)` | discarded |
| PushActionDrop | 5 | 1 | 1 | 1 | 1 | `(ACTION_*)` | discarded |
| PushActionPickUp | 2 | 2 | 2 | 2 | 1 | `(ACTION_*, Actor*)` | discarded |
| PushActionRedirect | 1 | 2 | 2 | 2 | 2 | `(ACTION_*)` | discarded |
| PushActionUnload | 3 | 1 | 1 | 3 | 1 | `(ACTION_*, int)` 67%; `(ACTION_*)` 33% | discarded |
| GetClosestObjectInRange | 2 | 2 |  | 5 |  | `(float, ACTOR_*)` 56%; `(float, bitor)` 22%; +2 | initializer 78%, assigned 22% |
| PushActionRelease | 4 |  | 2 | 2 |  | `(ACTION_*)` | discarded |
| PushActionTag | 6 |  |  | 1 |  | `(ACTION_*, str)` | discarded |
| SetPhysicsStatic | 7 |  |  |  |  | `(bool)` | discarded |
| GetPhysicsPosition | 7 |  |  |  |  | `(Vector)` | discarded |
| PushActionLinkPerson | 3 | 1 | 1 | 1 | 1 | `(ACTION_*, &Person)` | discarded |
| PushActionPull | 1 | 1 | 1 | 2 | 1 | `(ACTION_*, Actor*)` | discarded |
| PushActionRepair | 1 | 1 | 1 | 2 | 1 | `(ACTION_*, &Vehicle)` 83%; `(ACTION_*, Actor*)` 17% | discarded |
| PushActionThrow | 2 | 1 | 1 | 1 | 1 | `(ACTION_*, Vector)` | discarded |
| SetTraceAccuracy_NoCollision | 6 |  |  |  |  | `()` | discarded |
| SetPlacementNone | 2 |  |  | 4 |  | `()` | discarded |
| PushActionAskPerson | 1 | 1 | 1 | 1 | 1 | `(ACTION_*, Actor*)` | discarded |
| PushActionCheckVictim | 1 | 1 | 1 | 1 | 1 | `(ACTION_*, &Person, float)` | discarded |
| PushActionEvacuate | 3 |  |  | 2 |  | `(ACTION_*, Actor*)` 60%; `(ACTION_*, NULL)` 40% | discarded |
| IsBurningInside | 1 | 1 | 1 | 1 | 1 | `()` | condition |
| PushActionNegotiate | 1 | 1 | 1 | 1 | 1 | `(ACTION_*, Actor*)` | discarded |
| IsRoadblock | 1 | 1 | 1 | 1 | 1 | `()` | condition |
| PushActionScoutArea | 1 | 1 | 1 | 1 | 1 | `(ACTION_*)` | discarded |
| PushActionSendPeople | 1 | 1 | 1 | 1 | 1 | `(ACTION_*, float, Vector)` | discarded |
| PushActionEmptyBoat | 1 | 1 | 1 | 1 | 1 | `(ACTION_*)` | discarded |
| SetFloatage | 5 |  |  |  |  | `(float)` | discarded |
| IsForwardOnPath | 1 |  | 1 | 3 |  | `()` | condition 40%, initializer 40% |
| PushActionHeal | 1 | 1 |  | 1 | 1 | `(ACTION_*, Actor*)` | discarded |
| SetCollisionResponseByForces | 4 |  |  |  |  | `(float)` | discarded |
| ActivateOBBCollision | 4 |  |  |  |  | `()` | discarded |
| DisablePhysics | 1 |  |  | 3 |  | `()` | discarded |
| StopBurning ◆ | 2 |  | 1 | 1 |  | `()` | discarded |
| PushActionNOP | 2 |  |  | 2 |  | `(ACTION_*)` | discarded |
| PushActionStopPulling | 1 |  |  | 2 |  | `(ACTION_*)` | discarded |
| PushActionStopUseCannon | 1 |  |  | 1 | 1 | `(ACTION_*)` | discarded |
| PushActionUnloadPerson | 2 |  |  | 1 |  | `(ACTION_*)` | discarded |
| PushActionWaterOff | 1 | 1 | 1 |  |  | `(ACTION_*)` | discarded |
| PushActionWaterOn | 1 | 1 | 1 |  |  | `(ACTION_*)` | discarded |
| HasParticleEffectEnded | 3 |  |  |  |  | `()` | condition |
| SetPhysicsPosition | 3 |  |  |  |  | `(Vector)` | discarded |
| IsPhysicsObjectFloating | 3 |  |  |  |  | `()` | condition |
| PushActionExamineVehicle |  | 1 | 1 |  | 1 | `(ACTION_*, Actor*)` | discarded |
| PushActionDropWithCrane | 2 |  |  |  |  | `(ACTION_*, Vector)` | discarded |
| PushActionLiftWithRope | 2 |  |  |  |  | `(ACTION_*, Actor*)` | discarded |
| PushActionScoutHouse | 2 |  |  |  |  | `(ACTION_*, Actor*)` | discarded |
| CanStopAction | 1 |  |  | 1 |  | `()` | initializer |
| SetPhysicsFriction | 2 |  |  |  |  | `(float)` | discarded |
| SetContaminationArea | 1 |  | 1 |  |  | `(CONTAMINATION_*, float)` | discarded |
| HasBlockedPerson | 2 |  |  |  |  | `()` | condition |
| EnableBrakeLights | 2 |  |  |  |  | `(bool)` | discarded |
| EnableOnContactCallback | 2 |  |  |  |  | `(bool)` | discarded |
| IsInSight | 1 |  |  | 1 |  | `(int)` 50%; `()` 50% | condition |
| RemoveContaminationArea |  |  | 2 |  |  | `()` | discarded |
| PushActionCallDog | 1 |  |  |  |  | `(ACTION_*, Actor*)` | discarded |
| PushActionDive | 1 |  |  |  |  | `(ACTION_*, int)` | discarded |
| IsCarryingObjects | 1 |  |  |  |  | `()` | returned |
| PushActionEvacuatePerson | 1 |  |  |  |  | `(ACTION_*, Actor*)` | discarded |
| PushActionHeliFollow | 1 |  |  |  |  | `(ACTION_*, Actor*)` | discarded |
| PushActionLetDownEngineer | 1 |  |  |  |  | `(ACTION_*)` | discarded |
| PushActionPlanate | 1 |  |  |  |  | `(ACTION_*, Actor*)` | discarded |
| PushActionUnfastenPerson | 1 |  |  |  |  | `(ACTION_*)` | discarded |
| EnablePhysics | 1 |  |  |  |  | `()` | discarded |
| RelativeToWorldPosition | 1 |  |  |  |  | `(Vector)` | assigned |
| GetPhysicsMass | 1 |  |  |  |  | `()` | operand |
| SetPhysicsVelocity | 1 |  |  |  |  | `(float, float, float)` | discarded |
| GetOBBCollision | 1 |  |  |  |  | `()` | condition |
| AddExplosionForceField | 1 |  |  |  |  | `(str)` | discarded |
| SetEffect | 1 |  |  |  |  | `(str, str)` | discarded |
| PauseParticleEffectChild | 1 |  |  |  |  | `(str)` | discarded |
| GetModelFileName |  |  |  | 1 |  | `()` | argument |

### Actor

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| IsValid | 644 | 709 | 1,609 | 780 | 710 | `()` | condition 98%, operand 2% |
| GetID | 726 | 557 | 786 | 656 | 403 | `()` | operand 80%, argument 13% |
| GetPosition ◆ | 203 | 347 | 677 | 507 | 321 | `()` 100%; `(float, float, float)` 0% | initializer 47%, argument 23% |
| GetType | 376 | 300 | 585 | 436 | 332 | `()` | operand 100%, switch 0% |
| HasName | 503 | 314 | 256 | 115 | 60 | `(str)` | condition 100%, operand 0% |
| SetUserData | 5 | 108 | 258 | 151 | 123 | `(int)` 100%; `(?)` 0%; +1 | discarded |
| GetUserData | 4 | 134 | 168 | 153 | 144 | `()` | operand 83%, initializer 11% |
| Hide | 216 | 67 | 117 | 51 | 35 | `()` | discarded |
| GetTargetPoint | 28 | 48 | 70 | 59 | 56 | `(GameObject*, TARGET_*)` 84%; `(&Person, TARGET_*)` 11%; +2 | initializer 86%, assigned 11% |
| SetVirtualObjectTerrain | 20 | 65 | 98 | 14 | 56 | `(str)` | discarded |
| Show | 115 | 27 | 15 | 18 | 4 | `()` | discarded |
| GetName | 11 | 18 | 15 | 50 | 27 | `()` | argument 93%, initializer 7% |
| HasNamePrefix | 30 | 6 | 14 | 19 |  | `(str)` | condition |
| IsInsideVirtualObject | 1 | 1 |  |  |  | `(Vector)` | condition |

### Person

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| (constructor) | 303 | 354 | 569 | 435 | 304 | `(GameObject*)` 79%; `(Actor*)` 15%; +5 | construct 93%, assigned 7% |
| GetEnteredCarID | 101 | 102 | 246 | 130 | 112 | `()` | operand 99%, argument 1% |
| IsLinkedWithPerson | 71 | 105 | 227 | 146 | 112 | `()` | condition 89%, operand 10% |
| IsCarryingPerson | 49 | 106 | 227 | 132 | 112 | `()` | condition 96%, operand 4% |
| GetRole | 79 | 54 | 40 | 96 | 35 | `()` | operand 98%, initializer 2% |
| GetEnteredHouseID | 57 | 42 | 59 | 69 | 45 | `()` | operand 85%, argument 12% |
| IsInjured ◆ | 109 | 47 | 30 | 52 | 26 | `()` | condition 97%, operand 3% |
| SetUpgradeLevel |  | 53 | 92 | 59 | 45 | `(int)` | discarded |
| IsDead ◆ | 24 | 56 | 46 | 65 | 38 | `()` | condition 96%, operand 4% |
| SetBehaviour ◆ | 56 | 55 | 28 | 51 | 13 | `(BEHAVIOUR_*)` 100%; `(int)` 0% | discarded |
| PlaceObjectInRightHand ◆ | 4 | 32 | 37 | 39 | 29 | `(str)` | discarded |
| SetRole | 33 | 40 | 20 | 19 | 3 | `(ROLE_*)` 99%; `(BEHAVIOUR_*)` 1% | discarded |
| IsArrested ◆ | 50 | 21 | 23 | 13 | 4 | `()` | condition 95%, operand 5% |
| GetBehaviour | 4 | 17 | 36 | 31 | 20 | `()` | operand |
| EnableCommand | 15 |  | 30 | 20 | 30 | `(str, bool)` | discarded |
| SetFleeing ◆ | 46 | 33 | 2 | 8 | 2 | `(bool)` 85%; `(bool, bool)` 15% | discarded |
| PushActionLeaveCar | 10 | 19 | 32 | 17 | 11 | `(ACTION_*, &Vehicle)` 53%; `(ACTION_*, Actor*)` 28%; +1 | discarded |
| GetPersonType | 66 | 3 | 7 | 3 |  | `()` | operand 87%, initializer 13% |
| GetEnteredCarTargetID | 16 | 10 | 17 | 18 | 15 | `()` | operand 95%, argument 5% |
| Hurt | 3 | 20 | 21 | 16 | 16 | `(INJUREREASON_*, float)` | discarded |
| IsContaminated | 16 | 11 | 15 | 19 | 12 | `()` | condition |
| SetResistance | 5 | 10 | 10 | 38 | 10 | `(INJUREREASON_*, float)` | discarded |
| Injure ◆ | 12 | 12 | 15 | 23 | 7 | `(INJUREREASON_*)` 71%; `(INJUREREASON_*, bool)` 28%; +1 | discarded |
| IsClassified | 4 | 19 | 17 | 6 | 21 | `()` | condition 94%, operand 6% |
| IsInDLKBasket | 4 | 10 | 15 | 22 | 15 | `()` | condition 70%, operand 26% |
| Kill ◆ | 25 | 13 | 11 | 10 | 7 | `(INJUREREASON_*)` 58%; `()` 39%; +1 | discarded |
| ChangePrototype |  |  | 34 | 27 | 1 | `(str)` 95%; `(?)` 5% | discarded |
| SetAutoHealDistance | 1 | 12 | 15 | 18 | 12 | `(float)` | discarded |
| RemoveObjectInRightHand ◆ | 1 | 14 | 16 | 14 | 12 | `()` | discarded |
| EnableAutoTarget | 2 | 2 | 20 | 18 | 15 | `(bool)` | discarded |
| GetLife ◆ | 9 | 10 | 10 | 11 | 11 | `()` | operand 94%, initializer 6% |
| IsDrowning | 10 | 9 | 11 | 10 | 10 | `()` | condition |
| GetMaxLife | 6 | 10 | 16 | 6 | 11 | `()` | operand |
| SetEnteredHouseID | 30 | 7 | 2 | 8 | 2 | `(int)` | discarded |
| IsParamedicTeam | 6 | 13 | 9 | 9 | 10 | `()` | condition |
| SetNeverResort | 27 | 2 |  | 16 |  | `(bool)` | discarded |
| SetDisableGangsterSymbol | 7 | 5 | 12 | 11 | 5 | `(bool)` | discarded |
| SetLife ◆ | 6 | 4 | 6 | 23 |  | `(float)` | discarded |
| IsInHouseWithGroundEntrance | 7 | 6 | 8 | 10 | 6 | `()` | condition |
| GetMaxHealth | 2 | 14 | 6 | 9 | 5 | `()` | operand |
| Select | 4 | 4 | 8 | 11 | 9 | `()` | discarded |
| SetInjuredLifeDrain | 3 | 16 | 5 | 6 | 5 | `(float)` | discarded |
| IsComatose ◆ |  | 6 | 4 | 16 | 7 | `()` | condition |
| IsRescueDog | 7 | 6 | 8 | 5 | 6 | `()` | condition |
| GetArrested | 8 | 1 | 7 | 13 | 1 | `()` | initializer 97%, assigned 3% |
| GetHealth | 2 | 9 | 4 | 10 | 5 | `()` | operand 80%, argument 13% |
| IsHealing | 19 | 1 | 2 | 4 | 1 | `()` | condition |
| SetClassified | 1 | 5 | 8 | 8 | 5 | `(bool)` | discarded |
| GetCarried | 12 | 3 | 3 | 5 | 3 | `()` | initializer 96%, receiver 4% |
| SetHealth | 1 | 7 | 3 | 10 | 4 | `(float)` | discarded |
| SetPrimaryTarget | 6 | 7 | 4 | 3 | 4 | `(&Person)` 79%; `(&Vehicle)` 12%; +2 | discarded |
| GetGender | 6 |  |  | 17 |  | `()` | operand |
| SetCivilsFleeRange | 17 | 5 |  |  |  | `(float)` | discarded |
| SetMessageGroup | 3 | 3 |  | 15 |  | `(str)` | discarded |
| GetState | 3 | 4 | 5 | 4 | 4 | `()` | operand |
| GetAimTargetID | 19 |  |  |  |  | `()` | operand 84%, returned 16% |
| Heal ◆ |  | 6 | 6 | 1 | 6 | `(float)` | discarded |
| IsCollidingWithTrigger | 5 | 12 |  | 1 |  | `(str)` | condition |
| SetIdleAnimation | 6 |  | 3 | 9 |  | `()` | discarded |
| GetMedicalLifeGain |  | 6 | 6 |  | 6 | `()` | operand |
| SetEscapePath | 8 | 9 |  |  |  | `(str)` | discarded |
| StopMovement | 16 | 1 |  |  |  | `()` | discarded |
| SetShootRange | 8 | 9 |  |  |  | `(float)` | discarded |
| GetInjuryReason |  |  | 10 | 6 | 1 | `()` | operand 88%, discarded 6% |
| CanLeaveDLK | 4 | 3 | 1 | 4 | 3 | `()` | operand 53%, condition 27% |
| IsResorting | 15 |  |  |  |  | `()` | condition 67%, operand 33% |
| SetBloodPuddle ◆ | 1 | 4 | 3 | 7 |  | `(bool)` | discarded |
| SetShootPower | 6 | 9 |  |  |  | `(float)` | discarded |
| Decontaminate | 9 |  |  | 6 |  | `(CONTAMINATION_*)` | discarded |
| GetArrestedID | 4 | 2 | 4 | 2 | 2 | `()` | operand |
| SetMedicalLifeGain | 1 | 6 |  | 7 |  | `(float)` 93%; `(?)` 7% | discarded |
| GetThrowPosition | 2 | 2 | 3 | 4 | 2 | `(Vector)` | condition |
| IsFleeing | 2 | 3 | 3 | 2 | 3 | `()` | condition |
| CanUseDLKCannon | 2 | 1 | 3 | 2 | 3 | `()` | condition |
| IsWoundedSquad | 1 | 2 | 3 | 2 | 2 | `()` | condition 90%, operand 10% |
| SetStandardPath | 8 | 2 |  |  |  | `(str)` 90%; `(?)` 10% | discarded |
| SetCivilsFleeing |  |  | 1 | 9 |  | `(bool)` | discarded |
| PushActionPutInBase |  | 1 | 1 | 6 | 1 | `(ACTION_*)` | discarded |
| IsCarWithPrefixInRange | 8 |  |  |  |  | `(float, str, int)` | condition |
| GetInjuredLifeDrain |  |  | 2 | 6 |  | `()` | operand 88%, argument 12% |
| IsVictim | 1 | 2 | 2 |  | 2 | `()` | condition |
| ExposeContamination | 4 | 2 |  | 1 |  | `(CONTAMINATION_*)` | discarded |
| IsSquadInRange | 7 |  |  |  |  | `(float)` | condition |
| CheckDLKExtinguishDistance | 2 | 1 | 1 |  | 2 | `(Actor*)` | condition |
| GetEnteredHouseEntrancePosition | 2 | 1 | 1 | 1 | 1 | `(bool)` | assigned 83%, initializer 17% |
| CanStopUseDLKCannon | 2 |  |  | 2 | 2 | `()` | returned |
| SetShootAtPsychologist | 6 |  |  |  |  | `(bool)` | discarded |
| SetShootFrequency | 5 | 1 |  |  |  | `(float)` | discarded |
| Revive ◆ |  |  | 1 | 4 | 1 | `()` | discarded |
| CanEnterDekonP | 1 | 1 | 1 | 1 | 1 | `()` | condition |
| CanEnterHouseFromDLK | 2 | 1 | 1 |  | 1 | `(&OpenHouse)` | condition |
| IsCommandInRange | 1 | 1 | 1 | 1 | 1 | `(float)` | condition |
| IsEngineer | 3 |  |  | 2 |  | `()` | condition |
| PopIgnoreEnergy | 5 |  |  |  |  | `()` | discarded |
| CanBeAsked | 1 | 1 | 1 |  | 1 | `()` | condition |
| PushIgnoreEnergy | 4 |  |  |  |  | `()` | discarded |
| HasArrived | 4 |  |  |  |  | `(str)` 50%; `(str, float)` 50% | condition |
| SetObjectToEquipmentLocation | 4 |  |  |  |  | `(GameObject)` 50%; `(GameObject, bool)` 50% | condition |
| SetInjuredAnimation |  |  |  | 4 |  | `()` | discarded |
| IsWaiting | 3 |  |  |  |  | `()` | condition |
| SetFoundByDog |  |  | 3 |  |  | `(bool)` | discarded |
| SetMaxLife |  |  |  | 3 |  | `(float)` | discarded |
| PushActionDogSearch | 1 |  | 1 |  |  | `(ACTION_*)` | discarded |
| IsPoliceSquadInRange | 2 |  |  |  |  | `(float)` | condition |
| PushActionJump | 1 |  |  | 1 |  | `(ACTION_*, Vector)` 50%; `(ACTION_*, Vector, bool)` 50% | discarded |
| IsFireFighterABC | 1 |  | 1 |  |  | `()` | condition |
| PushActionThrowMolotov | 1 |  |  | 1 |  | `(ACTION_*, Vector, float)` 50%; `(ACTION_*, Vector, float, float)` 50% | discarded |
| SetSightAngle | 1 | 1 |  |  |  | `(float)` | discarded |
| SetDogPerceptionRange | 1 | 1 |  |  |  | `(float)` | discarded |
| Contaminate |  |  | 2 |  |  | `(CONTAMINATION_*)` | discarded |
| GetMessageGroup |  |  |  | 2 |  | `()` | argument |
| IsLinkedWithContaminatedPerson | 1 |  |  |  |  | `()` | operand |
| IsCarryingContaminatedPerson | 1 |  |  |  |  | `()` | operand |
| ClearReceivedEnergies | 1 |  |  |  |  | `()` | discarded |
| SetMaxHealth | 1 |  |  |  |  | `(float)` | discarded |
| IsDoctor | 1 |  |  |  |  | `()` | condition |
| IsPolarBear | 1 |  |  |  |  | `()` | condition |
| SetAnimationTime | 1 |  |  |  |  | `(float)` | discarded |
| StopAnimation | 1 |  |  |  |  | `()` | discarded |
| RemoveRouterObject | 1 |  |  |  |  | `()` | discarded |
| IsSquadCarInRange | 1 |  |  |  |  | `(float)` | condition |
| SetStoneThrowLifeDuration | 1 |  |  |  |  | `(float)` | discarded |
| PushActionThrowStone | 1 |  |  |  |  | `(ACTION_*, Vector, float)` | discarded |
| IsAnimationFinished | 1 |  |  |  |  | `()` | condition |
| Carried | 1 |  |  |  |  | `(bool, bool, &Person)` | discarded |
| IsGazing |  |  |  | 1 |  | `()` | condition |
| SetDefaultMessageGroup |  |  |  | 1 |  | `()` | discarded |
| IsBeingHealed |  |  |  | 1 |  | `()` | condition |

### CommandScript (called unqualified inside command objects)

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| SetGroupID | 40 | 146 | 434 | 227 | 173 | `(int)` 71%; `(CGROUP_*)` 29% | discarded |
| SetIcon | 39 | 146 | 271 | 169 | 169 | `(str)` | discarded |
| SetCursor | 42 | 140 | 260 | 168 | 162 | `(str)` | discarded |
| SetValidTargets | 92 | 122 | 212 | 156 | 125 | `(bitor)` 55%; `(ACTOR_*)` 45% | discarded |
| SetRestrictions | 59 | 118 | 198 | 117 | 128 | `(RESTRICT_*)` 64%; `(bitor)` 36% | discarded |
| SetPriority | 50 | 83 | 160 | 104 | 89 | `(int)` | discarded |
| SetPossibleCallers | 34 | 58 | 114 | 88 | 65 | `(ACTOR_*)` 97%; `(bitor)` 3% | discarded |
| SetGroupLeader | 16 | 62 | 107 | 81 | 69 | `(bool)` | discarded |
| SetDeselectCaller | 25 | 28 | 73 | 46 | 27 | `(bool)` | discarded |
| SetSelfClickActivation | 10 | 25 | 58 | 37 | 24 | `(bool)` | discarded |
| SetHighlightingEnabled | 10 | 20 | 57 | 37 | 20 | `(bool)` | discarded |
| SetNeedsCarWithFlagSet | 8 | 32 | 28 | 24 | 32 | `(OF_*)` | discarded |
| SetDoubleClickable | 21 | 15 | 16 | 22 | 14 | `(bool)` | discarded |
| SetPossibleExists | 21 | 15 | 17 | 16 | 17 | `(CPE_*)` 79%; `(bitor)` 21% | discarded |
| SetPossibleEquipment | 14 | 11 | 11 | 15 | 12 | `(EQUIP_*)` 86%; `(bitor)` 14% | discarded |
| SetKeepAsCurrentCommand | 3 | 5 | 7 | 5 | 6 | `(bool)` | discarded |
| SetNeedsConnectedHose | 8 | 3 | 5 | 4 | 4 | `(CFN_*)` | discarded |
| SetRestrictions2 | 3 | 2 | 2 | 1 | 1 | `(RESTRICT2_*)` | discarded |
| SetCommandName |  |  | 5 |  |  | `(str)` | discarded |
| SetActivationByLeftClick |  | 1 | 1 | 1 | 1 | `(bool)` | discarded |

### Vehicle

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| (constructor) | 202 | 334 | 440 | 350 | 325 | `(GameObject*)` 53%; `(Actor*)` 40%; +5 | construct 95%, assigned 3% |
| GetVehicleType ◆ | 160 | 211 | 287 | 221 | 242 | `()` | operand 98%, switch 1% |
| IsDestroyed | 26 | 75 | 131 | 59 | 81 | `()` | condition 99%, operand 1% |
| AddPassenger ◆ |  | 46 | 80 | 63 | 34 | `(&Person)` 97%; `(&Person*)` 3%; +1 | discarded |
| SetMaxPassengers | 2 | 39 | 83 | 65 | 26 | `(int)` 99%; `(int, bool)` 0%; +1 | discarded |
| GetPassengers ◆ | 13 | 44 | 84 | 22 | 45 | `()` | initializer 96%, assigned 3% |
| GetNumPassengers | 10 | 20 | 55 | 72 | 26 | `()` | operand 99%, argument 1% |
| SetMaxTransports | 1 | 27 | 45 | 49 | 17 | `(int)` 99%; `(?)` 1% | discarded |
| IsOnGround | 21 | 25 | 30 | 19 | 26 | `()` | condition 89%, operand 11% |
| IsInstalled | 11 | 21 | 32 | 26 | 27 | `()` | condition 91%, returned 4% |
| SetSmokeLevelDuration | 4 | 1 | 27 | 72 | 1 | `(float)` 98%; `(int)` 1%; +1 | discarded |
| IsSmoking | 10 | 17 | 41 | 18 | 13 | `()` | condition |
| GetNumTransported | 10 | 15 | 28 | 25 | 19 | `()` | operand 98%, condition 1% |
| GetEnergy | 13 | 9 | 17 | 47 | 9 | `()` | operand 99%, argument 1% |
| GetMaxEnergy | 11 | 9 | 17 | 47 | 9 | `()` | operand |
| GetTransports ◆ | 22 | 10 | 24 | 10 | 11 | `()` | initializer 91%, assigned 6% |
| IsUplifted | 13 | 15 | 13 | 17 | 16 | `()` | condition 89%, returned 5% |
| GetFreePassengers ◆ | 3 | 3 | 27 | 25 | 9 | `()` | operand 99%, argument 1% |
| PlayAnimCloseDoor ◆ | 3 | 14 | 12 | 24 | 11 | `(DAT_*, float, GameObject*)` 66%; `(DAT_*, float, &Vehicle)` 20%; +2 | discarded |
| PlayAnimOpenDoor ◆ | 3 | 14 | 12 | 22 | 11 | `(DAT_*, float, GameObject*)` 68%; `(DAT_*, float, &Vehicle)` 18%; +2 | discarded |
| GetFreeTransports ◆ | 11 | 7 | 14 | 10 | 11 | `()` | operand 98%, argument 2% |
| GetInstallTargetID | 14 | 9 | 3 | 11 | 7 | `()` | operand 98%, argument 2% |
| IsParking | 2 | 9 | 15 | 13 | 5 | `()` | condition 95%, argument 2% |
| Damage | 2 | 9 | 14 | 10 | 9 | `(float)` | discarded |
| RemovePassenger ◆ |  | 13 | 14 | 3 | 12 | `(&Person*)` 60%; `(&Person)` 38%; +1 | discarded |
| IsUplifting | 8 | 9 | 5 | 6 | 9 | `()` | condition |
| IsCivilCar | 16 | 4 | 7 | 7 | 3 | `()` | condition |
| HasBoatUploaded | 5 | 5 | 5 | 6 | 5 | `()` | condition 62%, returned 19% |
| GetValidLandingAngle | 1 | 7 | 6 | 2 | 7 | `(&GameObject, Vector)` | initializer 78%, assigned 22% |
| SetVehicleRole ◆ | 9 | 3 | 6 | 5 |  | `(VT_*)` | discarded |
| SetParking | 1 | 8 | 5 | 5 | 2 | `(bool)` | discarded |
| PushActionRotateTarget |  |  | 1 | 19 | 1 | `(ACTION_*, &Vehicle, int, int, int, float)` 52%; `(ACTION_*, &Person, int, int, int, float)` 48% | discarded |
| IsInLandingStage | 4 | 4 | 4 | 4 | 4 | `(bool, Vector, float)` | operand 50%, assigned 50% |
| WasStoppedByRoadblock | 3 | 4 | 3 | 5 | 3 | `()` | condition |
| SetTerrain | 2 |  | 10 | 6 |  | `(TERRAIN_*)` | discarded |
| AddTrainWaggon | 6 | 4 | 1 | 3 | 4 | `(&GameObject)` 61%; `(&Vehicle)` 28%; +2 | discarded |
| CheckExtinguishDistance | 2 | 1 | 4 | 4 | 5 | `(GameObject)` | condition |
| IsBasketEmpty | 2 | 3 | 4 | 2 | 5 | `()` | condition |
| IsReady | 3 | 3 | 3 | 3 | 3 | `()` | condition |
| SetSmoking | 8 | 1 | 2 | 3 | 1 | `(bool)` | discarded |
| IsLightOn | 6 | 2 | 2 | 2 | 2 | `()` | condition 86%, returned 7% |
| HasTransportOnStretcher | 9 | 1 | 1 | 1 | 1 | `()` | condition 77%, operand 23% |
| IsDecontaminating | 2 | 3 | 2 | 2 | 3 | `()` | condition |
| RemoveTrainWaggon |  | 4 | 1 | 2 | 4 | `(&GameObject)` | discarded |
| SetAutoShoot | 9 |  |  | 1 |  | `(bool)` | discarded |
| AddTransport ◆ | 1 |  | 5 | 3 | 1 | `(&Person)` 90%; `(Person*)` 10% | discarded 90%, condition 10% |
| IsCannonInUse | 2 | 2 | 1 | 1 | 3 | `()` | condition |
| HasEngineerOnBoard | 9 |  |  |  |  | `()` | condition 67%, operand 33% |
| CanBeTaken | 1 | 2 | 2 | 2 | 2 | `(&GameObject)` | condition |
| Distance |  |  | 9 |  |  | `(?, ?, ?)` | initializer |
| HasEnclosedPerson | 6 |  |  | 2 |  | `()` | condition |
| GetUsedConnectorPosition ◆ | 1 | 3 | 1 | 2 | 1 | `(GameObject*, Vector)` 62%; `(&Person, Vector)` 38% | condition |
| SetMaxEnergy | 5 | 3 |  |  |  | `(float)` | discarded |
| IsConnectorFree ◆ | 1 | 1 | 2 | 2 | 1 | `()` | condition |
| IsBucketUp | 3 | 1 | 1 | 1 | 1 | `()` | condition |
| IsSearchlightOn | 6 |  |  |  |  | `()` | condition 50%, operand 33% |
| FindLandingStage | 1 | 1 | 1 | 2 | 1 | `(bool, Vector, float)` | assigned |
| IsFGRBEmpty | 1 | 1 | 1 | 1 | 1 | `()` | condition |
| GetBridgeInstallPoint | 1 | 1 | 1 | 1 | 1 | `(?, ?, ?)` | assigned |
| FindReachablePosition | 1 | 1 | 1 | 1 | 1 | `(&GameObject, Vector)` | discarded |
| IsUsingConnector | 1 | 1 | 1 | 1 | 1 | `(GameObject*)` | condition |
| FindLandingStageFMB | 1 | 1 | 1 | 1 | 1 | `(Vector, float)` | condition |
| HasVehicleUploaded | 5 |  |  |  |  | `()` | condition 60%, returned 20% |
| RemoveTransport ◆ | 1 |  | 1 | 2 | 1 | `(&Person)` 80%; `(Person)` 20% | discarded |
| SetCurrentPathSpeed |  | 3 |  | 2 |  | `(float)` 40%; `(float, float)` 40%; +1 | discarded |
| GetCurrentPathSpeed |  | 1 | 1 | 3 |  | `()` | initializer |
| CheckUnloadPossible | 2 |  |  | 2 |  | `(GameObject*, Vector)` | condition |
| IsAmbulance | 1 |  | 2 |  | 1 | `()` | condition |
| IsDriveByShooting |  | 1 | 1 | 1 | 1 | `()` | condition |
| Destroy | 3 |  |  |  |  | `()` | discarded |
| IsFirefighter | 1 |  |  | 2 |  | `()` | condition |
| IsPolice | 1 |  |  | 2 |  | `()` | condition |
| GetNumUsedConnectors |  | 3 |  |  |  | `()` | operand |
| PushActionAppear |  |  |  | 3 |  | `(ACTION_*, float)` | discarded |
| GetBoundingRadiusXY | 2 |  |  |  |  | `()` | operand |
| SetIgnoreUserData | 1 | 1 |  |  |  | `(int)` | discarded |
| SetEnclosedPerson | 1 |  |  | 1 |  | `(?)` | discarded |
| GetHeliSound | 2 |  |  |  |  | `()` | argument |
| AddRifleToGetawayCar | 1 |  |  | 1 |  | `()` | discarded |
| CanBeDropped | 1 |  |  |  |  | `(Vector)` | condition |
| IsValidEngineerDropPosition | 1 |  |  |  |  | `(&GameObject, Vector)` | returned |
| RemoveEnclosedPerson | 1 |  |  |  |  | `()` | discarded |
| IsThw | 1 |  |  |  |  | `()` | condition |
| SetEnergy | 1 |  |  |  |  | `(?)` | discarded |
| GetSmokeLevelDuration | 1 |  |  |  |  | `()` | argument |
| GetDestination | 1 |  |  |  |  | `(?, ?, ?)` | discarded |
| CheckCollision | 1 |  |  |  |  | `(Vector)` | condition |
| PushActionRedirectCar | 1 |  |  |  |  | `(ACTION_*, bool, bool)` | discarded |
| GetFollowTarget | 1 |  |  |  |  | `()` | initializer |
| DistanceXY | 1 |  |  |  |  | `(GameObject)` | operand |
| AddSquad | 1 |  |  |  |  | `(Person*)` | discarded |
| PushActionUnloadTransEvac | 1 |  |  |  |  | `(ACTION_*)` | discarded |
| GetNumTrainWaggons |  |  |  | 1 |  | `()` | operand |
| SetInsideWater |  |  |  | 1 |  | `(bool)` | discarded |

### Game

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| GetActors | 28 | 202 | 488 | 199 | 199 | `(str)` 99%; `(ACTOR_*)` 1%; +2 | initializer 79%, assigned 21% |
| GetGameObjects ◆ | 165 | 155 | 121 | 63 | 90 | `(str)` 91%; `()` 6%; +2 | initializer 68%, assigned 27% |
| ShowHelpTextWindow | 226 |  | 167 | 28 | 6 | `(str, float)` 47%; `(str, int)` 47%; +2 | discarded |
| ExecuteCommand ◆ |  | 88 | 138 | 117 | 76 | `(str, &Vehicle, &Vehicle)` 69%; `(str, Vehicle*, Vehicle*)` 11%; +10 | discarded |
| CreatePerson ◆ |  | 81 | 131 | 99 | 81 | `(str, str)` 97%; `(?, str)` 2%; +3 | assigned 51%, initializer 49% |
| CollectObstaclesOnVirtualObject ◆ | 20 | 80 | 120 | 49 | 82 | `(str, GameObjectList, ACTOR_*)` 97%; `(str, GameObjectList)` 2%; +2 | discarded |
| CreateVehicle ◆ |  | 43 | 132 | 104 | 47 | `(str, str)` 100%; `(?, str)` 0% | initializer 62%, assigned 38% |
| FindFreePosition ◆ | 3 | 40 | 121 | 59 | 33 | `(&Vehicle, Vector, float)` 22%; `(&Person, Vector)` 21%; +13 | discarded 73%, condition 26% |
| GetActor | 52 | 12 | 28 | 92 | 7 | `(int)` 66%; `(?)` 34% | initializer 73%, assigned 26% |
| GetCommandPos | 16 | 25 | 62 | 48 | 26 | `()` | initializer 61%, assigned 29% |
| CreateObject ◆ | 4 | 13 | 51 | 78 | 15 | `(str, str)` 98%; `(?, str)` 2% | initializer 81%, assigned 19% |
| GetSelectedGameObjects | 29 | 20 | 56 | 16 | 23 | `()` | initializer |
| DeactivateTrigger | 65 | 35 |  |  |  | `(str)` | discarded |
| GetNumSelectedGameObjects | 54 |  | 1 | 40 |  | `()` | operand |
| GetGameObjectsWithPrefix ◆ | 1 |  | 24 | 34 | 6 | `(str)` | initializer 98%, assigned 2% |
| IsMission ◆ |  | 12 | 29 | 1 | 12 | `()` | condition |
| IsFreeplay ◆ |  | 22 | 17 |  | 15 | `()` | condition |
| IsMultiplayer |  | 19 | 14 | 1 | 12 | `()` | condition |
| ExistsNormalObjectWithFlagSet | 2 | 10 | 10 | 7 | 10 | `(OF_*)` | condition 72%, operand 28% |
| IsSquadInVirtualObject ◆ |  | 20 | 1 | 10 | 8 | `(str)` | condition |
| ActivateSceneLens | 3 | 9 | 11 | 6 | 9 | `(bool)` | discarded |
| ShowEvent |  |  | 36 |  | 1 | `(str, Vector)` | assigned 51%, discarded 46% |
| IsWater | 7 | 5 | 5 | 12 | 5 | `(Vector)` 94%; `(Vector, bool)` 6% | condition 82%, operand 18% |
| SetAmbientSoundVolumeByName | 21 | 6 | 2 | 4 |  | `(str, float)` | discarded |
| SetObjectsSelectable | 32 |  |  |  |  | `(bool)` | discarded |
| CollectObstaclesOnTrigger | 17 | 11 |  |  |  | `(str, GameObjectList, bitor)` 57%; `(str, GameObjectList, ACTOR_*)` 43% | discarded 79%, condition 21% |
| GetParamedics | 24 |  |  |  |  | `()` | initializer |
| GetTime ◆ | 10 | 4 | 4 | 6 |  | `(int, int, int)` 88%; `()` 12% | discarded 88%, assigned 8% |
| ExistsObjectWithFlagSet | 2 | 5 | 4 | 4 | 4 | `(OF_*)` | returned 53%, operand 47% |
| SetEventFinished |  |  | 18 |  | 1 | `(int, bool, int)` | discarded |
| ExistsFreeLandingStage | 3 | 3 | 3 | 4 | 3 | `(bool)` | operand 62%, returned 38% |
| GetDoctors | 16 |  |  |  |  | `()` | initializer |
| CloseHelpTextWindow | 13 |  |  | 1 |  | `()` | discarded |
| GetFirefighters | 12 |  |  |  |  | `()` | initializer |
| SetTimeSpeed | 7 | 4 |  | 1 |  | `(int)` | discarded |
| ExistsDrowningPerson | 2 | 2 | 2 | 3 | 2 | `()` | operand 55%, returned 45% |
| IsSquadInTrigger | 10 | 1 |  |  |  | `(str)` 45%; `(str, ACTOR_*)` 36%; +1 | condition 64%, initializer 18% |
| IsInTrigger | 9 |  |  |  |  | `(str, Vector)` | condition |
| CreateAreaLightsAroundTrigger | 4 | 3 |  | 2 |  | `(str, str, float)` | discarded |
| SetDefaultMessageGroup | 8 |  |  |  |  | `(str)` | discarded |
| AddToGroup |  |  |  | 8 |  | `(GameObject*, int)` 62%; `(&Person, int)` 25%; +1 | discarded |
| ExistsInjuredPerson | 3 | 1 | 1 | 1 | 1 | `()` | returned 71%, operand 29% |
| EnableUpdateMissionOnPause | 7 |  |  |  |  | `(bool)` | discarded |
| IsBurningObjectInVirtualObject ◆ |  |  | 5 |  | 2 | `(str)` | condition 86%, initializer 14% |
| SetGameSpeed | 5 | 1 |  |  |  | `(float)` | discarded |
| ActivateTrigger | 6 |  |  |  |  | `(str)` | discarded |
| GetPotentialCollisions |  |  | 1 | 4 | 1 | `(GameObject*, ActorList, float, ACTOR_*)` 33%; `(&Vehicle, ActorList, float, bitor)` 17%; +3 | discarded |
| ExistsNonInjuredPerson | 1 | 1 | 1 | 1 | 1 | `()` | operand 80%, condition 20% |
| ExistsFreeBridgeInstallPoint | 1 | 1 | 1 | 1 | 1 | `()` | returned |
| ExistsFreeFMB | 1 | 1 | 1 | 1 | 1 | `()` | returned |
| ExistsFreeTFMB | 1 | 1 | 1 | 1 | 1 | `()` | returned |
| ExistsPickableAnimal | 1 | 1 | 1 | 1 |  | `()` | operand 75%, returned 25% |
| StopAmbientSound | 4 |  |  |  |  | `(str)` | discarded |
| GetNumInjuredPersonNotOnTransport | 4 |  |  |  |  | `()` 50%; `(bool)` 50% | operand 75%, initializer 25% |
| RemoveGameObject ◆ | 1 |  | 3 |  |  | `(GameObject*)` 50%; `(&GameObject)` 50% | discarded |
| SetAmbientSoundVolumeBySound |  |  | 4 |  |  | `(str, float)` | discarded |
| SetTime ◆ |  |  |  | 4 |  | `(int, int, int)` | discarded |
| IsSubmergible | 1 |  |  | 2 |  | `(Vector)` | condition 67%, returned 33% |
| ExistsInstalledJumppad | 1 | 1 | 1 |  |  | `()` | operand |
| HasNamePrefix | 2 | 1 |  |  |  | `(str, str)` | condition |
| DeactivateWaitingPoint | 2 | 1 |  |  |  | `(str)` | discarded |
| DeactivateLiquid | 1 |  |  | 2 |  | `(str)` | discarded |
| SetMapBoundsBlockCamera | 3 |  |  |  |  | `(bool)` | discarded |
| GetNumActors | 1 |  |  | 1 |  | `(ACTOR_*)` | operand |
| GetFloorHeight | 2 |  |  |  |  | `(?, ?)` | assigned 50%, operand 50% |
| FindAvailablePosition ◆ | 2 |  |  |  |  | `(&Person, Vector)` 50%; `(&Person, Vector, float, bool)` 50% | discarded 50%, condition 50% |
| ActivateLiquid | 1 |  |  | 1 |  | `(str)` | discarded |
| EnableMultiSelection | 2 |  |  |  |  | `(bool)` | discarded |
| ExistsFreeRescueDog | 1 |  |  |  |  | `()` | operand |
| IsHomicideEventRunning | 1 |  |  |  |  | `()` | returned |
| ExistsDiveArea | 1 |  |  |  |  | `()` | condition |
| IsParamedicWithInjuredInSelection | 1 |  |  |  |  | `(GameObject*)` | condition |
| GetGroundHeight | 1 |  |  |  |  | `(?, ?)` | operand |
| ExistsCarWithEnclosedPerson | 1 |  |  |  |  | `()` | returned |
| ExistsInstalledRoadblock | 1 |  |  |  |  | `()` | returned |
| ExistsEmptyFGRR_RL | 1 |  |  |  |  | `()` | returned |
| ExistsEmptyFGRR_TRL | 1 |  |  |  |  | `()` | returned |
| ExistsFreeVehicle | 1 |  |  |  |  | `(VT_*, int, int)` | initializer |
| IsCivilianInTrigger | 1 |  |  |  |  | `(str, ACTOR_*, bool)` | condition |
| GetLastTickDuration | 1 |  |  |  |  | `()` | assigned |
| PlayEmitter | 1 |  |  |  |  | `(str, Vector)` | discarded |
| ActivateWaitingPoint | 1 |  |  |  |  | `(str)` | discarded |
| GetNrObjectsWithFlagSet | 1 |  |  |  |  | `(OF_*)` | initializer |
| SetNavigatorCounter | 1 |  |  |  |  | `(str)` | discarded |
| GetGameString | 1 |  |  |  |  | `(str, str, int)` | discarded |
| ScheduleMissionStart | 1 |  |  |  |  | `(int, bool)` | discarded |
| IsCivilianInVirtualObject ◆ |  |  | 1 |  |  | `(str)` | condition |
| GetTimeSpeed |  |  |  | 1 |  | `()` | argument |

### Mission

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| PlayHint ◆ | 189 | 181 | 395 | 249 | 134 | `(str)` 100%; `(HINT_*)` 0% | discarded |
| StartSingleTimer ◆ | 332 | 112 |  | 49 |  | `(str, float)` 91%; `(str, script-enum)` 4%; +4 | discarded |
| SetObjectiveAccomplished ◆ | 231 | 72 | 24 | 44 | 2 | `(str, bool)` 100%; `(TASK_*, bool)` 0% | discarded |
| GetCounter ◆ | 223 | 80 |  | 27 |  | `(str)` | operand 98%, initializer 2% |
| StopTimer ◆ | 151 | 65 |  | 23 |  | `(str)` | discarded |
| IsObjectiveAccomplished | 128 | 66 |  | 18 |  | `(str)` | condition 100%, initializer 0% |
| AddObjective ◆ | 126 | 45 | 12 | 27 | 1 | `(str)` 97%; `(str, str, str)` 3% | discarded |
| HasObjective | 42 | 25 | 46 | 73 | 2 | `(str)` 99%; `(TASK_*)` 1% | condition |
| GetMoneyLeft |  | 26 | 47 | 63 | 26 | `()` | initializer 62%, operand 38% |
| PlayComment ◆ | 126 | 6 |  |  |  | `(str)` | discarded |
| SetMoney |  | 22 | 46 | 35 | 22 | `(int)` | discarded |
| ShowMessageTickerText ◆ |  |  | 101 |  |  | `(str, float, float, float)` | discarded |
| StartIntervalTimer ◆ | 66 | 20 |  | 10 |  | `(str, float)` 95%; `(str, script-enum)` 5% | discarded |
| StartCutScene ◆ | 49 | 13 |  | 1 |  | `()` 94%; `(bool)` 6% | discarded |
| EndCutScene ◆ | 43 | 12 |  | 3 |  | `()` 71%; `(bool, float)` 28%; +1 | discarded |
| ShowBlackBars | 45 | 12 |  |  |  | `()` 79%; `(float)` 21% | discarded |
| HideBlackBars | 36 | 11 |  |  |  | `()` 85%; `(float)` 15% | discarded |
| RemoveObjective | 15 | 5 | 14 | 11 | 1 | `(str)` | discarded |
| TimerIsStarted | 21 | 9 |  | 10 |  | `(str)` | condition |
| IsCutSceneRunning | 33 | 3 |  | 2 |  | `()` | condition |
| IsDefaultLogicPositive | 24 | 11 |  |  |  | `()` | condition |
| AllObjectivesAccomplished ◆ | 23 | 11 |  | 1 |  | `()` | condition |
| GetDefaultCommentForEfficiency | 24 | 11 |  |  |  | `(?)` | returned |
| IsDefaultLogicNegative | 24 | 3 |  |  |  | `()` | condition |
| RemoveAllObjectives | 18 |  |  | 2 |  | `()` | discarded |
| IncCounter ◆ | 8 | 1 |  |  |  | `(str, int)` 89%; `(str)` 11% | discarded |
| GetNumObjectivesNotAccomplished |  |  | 6 |  |  | `()` | operand |
| PauseTimer | 2 | 1 |  | 2 |  | `(str)` | discarded |
| ResumeTimer | 1 | 1 |  | 2 |  | `(str)` | discarded |
| SetCounter ◆ | 4 |  |  |  |  | `(str, int)` | discarded |
| GetMissionTime |  |  | 4 |  |  | `()` | operand |
| CloseBlackBars | 3 |  |  |  |  | `(float, float)` | discarded |
| StartCountDown | 2 | 1 |  |  |  | `(float)` 67%; `(script-enum)` 33% | discarded |
| SetCountDownColor | 1 | 2 |  |  |  | `(float, float, float)` | discarded |
| IsCommentPlaying | 3 |  |  |  |  | `()` | condition |

### Global functions

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| StrCompare | 6 | 491 | 1,898 | 569 | 644 | `(str, str)` 63%; `(?, str)` 36%; +6 | operand 100%, condition 0% |
| snprintf | 2 |  | 293 | 173 | 3 | `(str, int, str, str)` 34%; `(str, int, str, int)` 33%; +13 | discarded |
| rand |  | 8 | 21 | 220 | 8 | `()` | operand |
| StrFind | 5 |  |  |  |  | `(str, str)` | condition |

### GameObjectList

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| GetNumObjects | 361 | 317 | 591 | 293 | 247 | `()` | operand 98%, argument 1% |
| GetObject | 531 | 290 | 418 | 343 | 210 | `(int)` | initializer 51%, receiver 36% |
| (constructor) ◆ | 49 | 10 | 169 | 97 | 13 | `(str)` | construct 96%, assigned 4% |
| ContainsSquad | 1 | 8 | 3 | 21 | 5 | `()` | condition |
| GetNumBurningObjects | 5 | 5 |  |  |  | `()` | operand |
| ContainsPoliceSquad | 2 |  |  |  |  | `()` | condition |
| ContainsNonSquad | 1 |  |  |  |  | `()` | assigned |

### ScriptSerializer

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| Write | 958 | 265 |  | 30 |  | `(bool)` 25%; `(int)` 20%; +15 | discarded |
| Read | 726 | 233 |  | 26 |  | `(int)` 26%; `(GameObject)` 26%; +15 | discarded |
| ReadBool | 232 | 32 |  | 4 |  | `()` | assigned |

### PersonList

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| GetPerson | 313 | 200 | 256 | 155 | 179 | `(int)` | receiver 77%, initializer 13% |
| GetNumPersons | 192 | 83 | 154 | 78 | 71 | `()` | operand 97%, argument 1% |
| (constructor) ◆ | 33 | 9 | 29 | 31 | 4 | `(ROLE_*)` 57%; `(str)` 43% | construct 95%, assigned 4% |

### ActorList

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| GetActor | 76 | 169 | 303 | 189 | 153 | `(int)` | receiver 70%, initializer 15% |
| GetNumActors | 63 | 97 | 275 | 135 | 81 | `()` | operand 98%, condition 1% |
| (constructor) | 33 | 2 | 4 | 3 |  | `(str)` 95%; `(ACTOR_*)` 5% | construct |

### Audio

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| PlaySample3D | 28 | 128 | 177 | 162 | 130 | `(str, Vector)` 65%; `(str, Vector, bool)` 33%; +1 | discarded 72%, assigned 23% |
| SetMusicLevel | 221 | 52 |  | 17 |  | `(float)` | discarded |
| PlaySample | 50 | 9 | 109 | 48 | 2 | `(str)` | discarded 95%, argument 4% |
| StopSample | 21 | 13 | 18 | 6 | 5 | `(int)` | discarded |
| PlaySoundtrack | 23 | 11 |  | 7 |  | `(str, float)` 98%; `(str)` 2% | discarded |
| UpdatePos | 2 | 1 |  |  |  | `(int, Vector, bool)` 67%; `(int, Vector)` 33% | discarded |
| SetVolume | 3 |  |  |  |  | `(?, int)` 67%; `(int, float)` 33% | discarded |
| PlayTextureVideo | 3 |  |  |  |  | `(str, str, bool)` | discarded |
| PlayVideo | 1 |  |  |  |  | `(str)` | discarded |

### System

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| Log | 545 | 141 | 184 | 160 | 59 | `(str)` 67%; `(str, int)` 17%; +36 | discarded |
| Error | 36 | 17 | 17 | 8 | 10 | `(str)` 83%; `(str, ?, int)` 11%; +1 | discarded |
| SetEnv |  | 4 | 4 | 4 | 4 | `(str, int)` | discarded |
| SetGFXFeatureFlag | 8 |  |  |  |  | `(str, bool)` | discarded |
| Print | 7 |  |  |  |  | `(str, int)` | discarded |
| GetTickCount | 2 |  |  |  |  | `()` | operand |
| GetEnvInt | 1 |  |  |  |  | `(str)` | operand |
| GetGFXVendorString | 1 |  |  |  |  | `()` | initializer |
| GetGFXExtensionsString | 1 |  |  |  |  | `()` | initializer |
| GetGFXRendererString | 1 |  |  |  |  | `()` | initializer |

### Math

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| rand | 46 | 15 | 134 | 25 | 18 | `()` | operand 97%, initializer 3% |
| EulerToMatrix |  | 41 | 51 | 50 | 42 | `(float, float, float, float*)` | discarded |
| MultiplyMatrices |  | 38 | 51 | 46 | 39 | `(float*, float*)` | discarded |
| RotateVector |  | 33 | 60 | 44 | 34 | `(float, float, float, float*)` 98%; `(?, ?, ?, float*)` 2% | discarded |
| dist | 12 | 26 | 54 | 47 | 22 | `(?, ?, ?, ?)` 96%; `(?, ?, ?, int, int, int)` 3%; +1 | initializer 75%, operand 25% |
| sqrt |  | 2 | 23 |  | 2 | `(float)` | initializer 70%, returned 26% |
| atoi |  |  | 3 | 5 | 1 | `(str)` 89%; `(?)` 11% | initializer |
| atof | 1 |  |  | 2 |  | `(str)` | initializer 67%, operand 33% |
| acos |  | 1 | 1 |  | 1 | `(float)` | initializer |
| fabs | 2 |  |  |  |  | `(float)` 50%; `(arith)` 50% | operand |
| VectorLen | 1 |  |  |  |  | `(arith, arith, float)` | operand |
| sin |  |  | 1 |  |  | `(float)` | operand |
| cos |  |  | 1 |  |  | `(float)` | operand |

### VehicleList

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| GetNumVehicles | 53 | 31 | 135 | 92 | 27 | `()` | operand 99%, condition 1% |
| (constructor) ◆ | 45 | 31 | 141 | 89 | 28 | `(VT_*, VT_*)` 51%; `(str)` 49% | construct 100%, assigned 0% |
| GetVehicle | 35 | 44 | 84 | 66 | 42 | `(int)` | initializer 53%, receiver 33% |

### Vector

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| (constructor) | 11 | 43 | 281 | 87 | 45 | `(float, float, float)` 65%; `(float, float, int)` 27%; +3 | operand 87%, argument 7% |
| GetLen | 21 | 2 | 2 | 2 | 2 | `()` | operand 83%, initializer 14% |
| Set | 9 |  | 3 | 9 | 2 | `(float, float, float)` 87%; `(int, int, int)` 9%; +1 | discarded |
| GetNormal | 7 |  |  |  |  | `()` | operand 57%, assigned 29% |

### Input

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| LShiftPressed |  | 58 | 81 | 23 | 57 | `()` | condition 99%, operand 1% |
| RShiftPressed |  | 58 | 81 | 23 | 57 | `()` | condition 99%, operand 1% |
| LCtrlPressed |  | 2 | 7 | 19 | 3 | `()` | condition 90%, operand 10% |
| RCtrlPressed |  | 2 | 7 | 19 | 3 | `()` | condition 90%, operand 10% |
| PriorityKeyPressed | 2 | 1 | 5 | 8 | 3 | `()` | condition |
| GetFloorPos | 1 |  |  |  |  | `(float, float, float)` | discarded |

### ScriptInterface

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| BlinkActionButton | 118 |  |  |  |  | `(int)` 58%; `(str)` 42% | discarded |
| ShowTutorialInstruction | 56 |  |  |  |  | `(str, int, int, float)` 82%; `(str, int)` 12%; +2 | assigned 82%, discarded 18% |
| BlinkNavigatorAmbulanceButton | 34 |  |  |  |  | `(bool)` | discarded |
| BlinkNavigatorFireDepartmentButton | 34 |  |  |  |  | `(bool)` | discarded |
| CloseTutorialInstruction | 20 |  |  |  |  | `()` | discarded |
| ShowMessageTickerTextForSinglePlayer ◆ | 4 | 4 | 4 | 3 | 4 | `(GameObject*, str)` 95%; `(&Vehicle, str)` 5% | discarded |
| IsCurrentCommand | 12 |  |  |  |  | `(str)` | condition |
| BlinkEquipmentButton | 12 |  |  |  |  | `(str)` 58%; `(int)` 42% | discarded |
| BlinkSendVehicleTargetButton | 11 |  |  |  |  | `(bool)` | discarded |
| IsEquipmentMenuOpen | 9 |  |  |  |  | `()` | condition 56%, operand 22% |
| HideMouseCursor | 1 | 8 |  |  |  | `(bool)` | discarded |
| BlinkFireDepartmentVehicle | 8 |  |  |  |  | `(str, bool)` | discarded |
| BlinkAmbulanceVehicle | 7 |  |  |  |  | `(str, bool)` | discarded |
| BlinkCrewButton | 6 |  |  |  |  | `(str, bool)` | discarded |
| HideNavigator | 1 | 4 |  | 1 |  | `()` | discarded |
| UnlockObjectivesWindow | 6 |  |  |  |  | `()` | discarded |
| ShowNavigator | 1 | 4 |  | 1 |  | `()` | discarded |
| ShowInfoBar | 1 | 4 |  | 1 |  | `()` | discarded |
| EnableNavigatorFireDepartmentButton | 5 |  |  |  |  | `(bool)` | discarded |
| LockObjectivesWindow | 5 |  |  |  |  | `()` | discarded |
| HideRadar ◆ |  | 4 |  | 1 |  | `()` | discarded |
| HideInfoBar |  | 4 |  | 1 |  | `()` | discarded |
| ShowRadar ◆ |  | 4 |  | 1 |  | `()` | discarded |
| IsFireDepartmentVehicleSelected | 4 |  |  |  |  | `(str)` | condition |
| EnableNavigatorAmbulanceButton | 4 |  |  |  |  | `(bool)` | discarded |
| HideMap |  | 4 |  |  |  | `()` | discarded |
| HideVehicleBrowser ◆ |  | 4 |  |  |  | `()` | discarded |
| ShowMap |  | 4 |  |  |  | `()` | discarded |
| ShowVehicleBrowser ◆ |  | 4 |  |  |  | `()` | discarded |
| GetNumVehicleCrewMembersAdded | 3 |  |  |  |  | `()` | operand |
| HideTutorialOverlay | 3 |  |  |  |  | `()` | discarded |
| BlinkNavigatorObjectivesButton | 3 |  |  |  |  | `(bool)` | discarded |
| IsNavigatorWindowOpen |  |  |  | 3 |  | `()` | condition |
| IsFireDepartmentWindowOpen | 2 |  |  |  |  | `()` | condition |
| SetMission | 2 |  |  |  |  | `(str)` | discarded |
| SetRadarTexture ◆ | 2 |  |  |  |  | `(str)` | discarded |
| HideInterface | 2 |  |  |  |  | `()` | discarded |
| SetEnableActionButtonsBlinking | 2 |  |  |  |  | `(bool)` | discarded |
| SetVehicleBrowserAutohide | 2 |  |  |  |  | `(bool)` | discarded |
| DisableTutorialMode | 2 |  |  |  |  | `()` | discarded |
| EnableOpenCloseBaseWindow | 2 |  |  |  |  | `()` | discarded |
| SetBaseWindowKeepOpen | 2 |  |  |  |  | `(bool)` | discarded |
| IsObjectivesWindowOpen | 2 |  |  |  |  | `()` | condition |
| CloseAllVehicleBrowsers | 2 |  |  |  |  | `()` | discarded |
| ShowBriefing | 1 |  |  |  |  | `()` | discarded |
| EnableTutorialMode | 1 |  |  |  |  | `()` | discarded |
| UnlockExit | 1 |  |  |  |  | `()` | discarded |
| HideActionBar | 1 |  |  |  |  | `()` | discarded |
| SetMessageTickerSpeed | 1 |  |  |  |  | `(float)` | discarded |
| ShowNotice | 1 |  |  |  |  | `(str)` | discarded |
| NoticeIsHidden | 1 |  |  |  |  | `()` | condition |
| DidUserHitOK | 1 |  |  |  |  | `()` | condition |
| OpenNavigator | 1 |  |  |  |  | `()` | discarded |
| ShowActionBar | 1 |  |  |  |  | `()` | discarded |
| OpenActionBar | 1 |  |  |  |  | `()` | discarded |
| BlinkSendVehicleButton | 1 |  |  |  |  | `(bool)` | discarded |
| OpenInfoBar | 1 |  |  |  |  | `()` | discarded |
| IsAmbulanceWindowOpen | 1 |  |  |  |  | `()` | condition |
| IsAmbulanceVehicleSelected | 1 |  |  |  |  | `(str)` | condition |
| SetShowVehiclePageAfterOrder | 1 |  |  |  |  | `(bool)` | discarded |
| GetOrderTargetMode | 1 |  |  |  |  | `()` | condition |
| IsTutorialMessageOpen | 1 |  |  |  |  | `()` | condition |

### PathList

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| GetPath | 19 | 6 | 91 | 6 | 6 | `(int)` | initializer 83%, assigned 10% |
| (constructor) ◆ | 17 | 6 | 91 | 7 | 6 | `(str)` | construct |
| GetNumPaths | 14 |  | 3 | 5 |  | `()` | operand 55%, condition 45% |

### OpenHouse

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| (constructor) | 31 | 11 | 7 | 20 | 8 | `(Actor*)` 47%; `(GameObject*)` 27%; +2 | construct 74%, assigned 26% |
| HasGroundEntrance | 8 | 6 | 5 | 8 | 6 | `()` | condition |
| GetNonSquadPersonsInside | 14 |  |  | 5 |  | `()` | receiver 63%, initializer 32% |
| GetEntranceDoorID | 9 | 2 | 2 | 2 | 2 | `()` | operand 76%, argument 24% |
| ShowCeiling | 14 |  |  |  |  | `(bool)` 50%; `(bool, bool, bool)` 50% | discarded |
| GetSquadPersonsInside | 9 |  |  | 1 |  | `()` | receiver 80%, initializer 20% |
| IsLocked | 4 | 1 | 1 | 1 | 1 | `()` | condition |
| IsOpen | 3 | 1 | 1 | 1 | 1 | `()` | condition |
| GetJumppadTarget | 1 | 1 | 1 | 2 | 1 | `()` | initializer |
| HasJumppadTarget | 1 | 1 | 1 | 1 | 1 | `()` | condition |
| OpenDoor | 3 |  |  |  |  | `(?)` | discarded |
| NumSquadPersonsInside | 2 |  |  | 1 |  | `()` | operand |
| SetTraceAccuracy_Polygons | 3 |  |  |  |  | `()` | discarded |
| IsDoor | 2 |  |  |  |  | `(int)` | condition |
| IsDoorLocked | 2 |  |  |  |  | `(int)` | condition |
| SetDoorCollision | 2 |  |  |  |  | `(?, bool)` | discarded |
| IsCeilingOpen | 2 |  |  |  |  | `()` | operand 50%, condition 50% |
| SetFireObjectBurning | 2 |  |  |  |  | `(str)` | discarded |
| GetChildID | 2 |  |  |  |  | `(int)` | argument |
| GetDoorPosition | 1 |  |  |  |  | `(int, bool)` | assigned |
| SetCeilingCollision | 1 |  |  |  |  | `(bool)` | discarded |
| NumNonSquadPersonsInside | 1 |  |  |  |  | `()` | operand |
| CloseDoor | 1 |  |  |  |  | `(?)` | discarded |

### Camera

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| StartTransition | 72 | 19 |  | 1 |  | `(str, float)` 75%; `(Vector, ?, float, float, float, float)` 14%; +2 | discarded |
| Get | 14 | 4 |  | 1 |  | `()` | assigned 95%, initializer 5% |
| GetRotation | 10 | 4 |  | 1 |  | `(float, float, float)` | discarded |
| FollowTarget | 2 | 8 |  | 1 |  | `(&Vehicle, Vector, bool)` 64%; `(&GameObject, Vector, bool)` 18%; +2 | discarded |
| LookAtTarget | 1 | 8 |  | 1 |  | `(&Vehicle, bool, float, float)` 70%; `(&GameObject, bool, float, float)` 10%; +2 | discarded |
| DisableCameraXYMovement | 7 | 3 |  |  |  | `()` | discarded |
| Rotate | 2 | 7 |  |  |  | `(int, int, int, int)` | discarded |
| EnableCameraXYMovement | 6 | 3 |  |  |  | `()` | discarded |
| GetTransition | 5 | 1 |  |  |  | `(str, Vector, float, float, float)` | discarded |
| EnableCameraRotation | 2 | 3 |  |  |  | `()` | discarded |
| DisableCameraZMovement | 1 | 3 |  |  |  | `()` | discarded |
| DisableCameraRotation | 1 | 3 |  |  |  | `()` | discarded |
| EnableCameraZMovement | 1 | 3 |  |  |  | `()` | discarded |
| SetShakingEnabled | 2 |  |  |  |  | `(bool)` | discarded |
| GetDirection | 1 |  |  |  |  | `(?, ?, ?)` | discarded |
| LookAtPoint | 1 |  |  |  |  | `(Vector, bool, float, float)` | discarded |
| SetCameraToLocation | 1 |  |  |  |  | `(str)` | discarded |
| StartCamShake | 1 |  |  |  |  | `(float, float)` | discarded |
| EnableEntryPoint | 1 |  |  |  |  | `()` | discarded |

### Path

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| GetPoint | 7 | 6 | 39 | 7 | 6 | `(int)` | initializer 97%, argument 2% |
| GetNearestPointIndex | 3 | 6 | 17 | 7 | 6 | `(Vector)` | initializer 87%, assigned 13% |
| SetOnFinishDeleteObject | 12 |  |  | 1 |  | `(bool)` | discarded |
| (constructor) | 6 | 1 |  |  |  | `(Actor*)` | assigned |
| GetNumPoints | 4 |  |  |  |  | `()` | operand |
| GetPointID | 4 |  |  |  |  | `(int)` | argument |
| GetDistance | 1 | 1 |  |  |  | `(Vector)` | initializer |
| GetStartPosition |  |  |  | 2 |  | `()` | argument |

### Weather

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| GetFogIntensity | 8 |  |  | 1 |  | `()` | initializer 56%, assigned 22% |
| GetRainIntensity | 5 | 1 |  | 1 |  | `()` | initializer 57%, assigned 43% |
| SetFogIntensity | 6 |  |  | 1 |  | `(float)` 86%; `(int)` 14% | discarded |
| IsRainVisible |  |  |  | 7 |  | `()` | condition |
| SetRainVisible | 2 | 1 |  | 3 |  | `(bool)` | discarded |
| IsFogVisible |  |  |  | 6 |  | `()` | condition |
| IsStormVisible |  |  |  | 6 |  | `()` | condition |
| IsFlashVisible |  |  |  | 6 |  | `()` | condition |
| SetRainIntensity | 2 | 2 |  | 1 |  | `(float)` | discarded |
| SetFogVisible | 3 |  |  | 2 |  | `(bool)` | discarded |
| GetFlashIntensity | 2 |  |  | 1 |  | `()` | initializer 67%, assigned 33% |
| GetStormIntensity | 2 |  |  | 1 |  | `()` | initializer 67%, assigned 33% |
| SetFogColor | 3 |  |  |  |  | `(int, int)` | discarded |
| SetFlashVisible |  | 1 |  | 2 |  | `(bool)` | discarded |
| SetStormIntensity | 1 |  |  | 1 |  | `(float)` | discarded |
| GetSnowIntensity | 2 |  |  |  |  | `()` | assigned 50%, initializer 50% |
| SetFlashIntensity |  | 1 |  | 1 |  | `(float)` | discarded |
| SetStormVisible |  |  |  | 2 |  | `(bool)` | discarded |
| SetSnowVisible | 1 |  |  |  |  | `(bool)` | discarded |
| SetSnowIntensity | 1 |  |  |  |  | `(float)` | discarded |
| SetStormSpeed |  |  |  | 1 |  | `(float)` | discarded |

### FireObject

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| SetActive | 21 |  |  |  |  | `(bool)` | discarded |
| GetMaxMaterialTemperature | 8 | 1 |  | 3 |  | `()` | argument 92%, operand 8% |
| SetTemperature | 8 | 1 |  | 3 |  | `(?)` 92%; `(float)` 8% | discarded |
| (constructor) | 6 |  |  |  |  | `(Actor*)` 67%; `()` 33% | assigned 83%, construct 17% |
| Restart | 1 |  |  |  |  | `()` | discarded |

### EditorScript (called unqualified inside editor objects)

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| TerrainPaint | 10 |  |  |  |  | `(int, int)` | discarded |
| SetTerrainBrush | 7 |  |  |  |  | `(str)` | discarded |
| BeginTerrainPaint | 5 |  |  |  |  | `()` | discarded |
| EndTerrainPaint | 5 |  |  |  |  | `()` | discarded |
| SetTerrainBrushSize | 5 |  |  |  |  | `(int)` | discarded |
| ChangeTerrainMode | 4 |  |  |  |  | `(TERRAIN_*)` 75%; `(ETEditMode)` 25% | discarded |
| SetTerrainBrushStrength | 4 |  |  |  |  | `(int)` | discarded |
| AddTerrainBitmap | 1 |  |  |  |  | `(int, int, int, int, unsigned short*)` | discarded |
| LoadDialog | 1 |  |  |  |  | `(str, str)` | assigned |
| GetMousePrototype | 1 |  |  |  |  | `()` | initializer |
| GetMouseObject | 1 |  |  |  |  | `()` | initializer |
| PlaceObject | 1 |  |  |  |  | `(void*, float, float, float, float, int, int)` | discarded |

### GameDialog

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| StaticText_SetText |  |  |  | 17 |  | `(str, str)` | discarded |
| Load |  |  |  | 15 |  | `(str)` | discarded |
| Show |  |  |  | 1 |  | `(str, bool)` | discarded |

### Process

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| Kill | 6 | 4 | 4 | 2 | 4 | `()` | discarded |
| Boost | 1 |  |  |  |  | `(PROCESS_*, Process::PRIORITY_*)` | discarded |

### Commands

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| CheckMoveConditions | 2 | 4 | 5 | 5 | 4 | `(GameObject*, Actor*, int)` | assigned |
| IsEnterCarPossible | 1 |  |  |  |  | `(GameObject*)` | returned |

### OpenHouseList

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| (constructor) ◆ | 2 |  |  | 2 |  | `(str)` | construct |
| GetOpenHouse | 2 |  |  | 2 |  | `(int)` | assigned 50%, initializer 50% |
| GetNumOpenHouses | 2 |  |  | 1 |  | `()` | condition 67%, initializer 33% |

### SDialog

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| CheckboxIsChecked | 3 |  |  |  |  | `(str)` | condition |
| CheckboxSetChecked | 1 |  |  |  |  | `(str, bool)` | discarded |
| Show | 1 |  |  |  |  | `(bool)` | discarded |
| GetEvent | 1 |  |  |  |  | `(SDialogEvent)` | condition |
| GetControl | 1 |  |  |  |  | `(str)` | operand |
| GetCaption | 1 |  |  |  |  | `(str)` | initializer |

### SpawnPointList

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| GetNumSpawnPoints |  |  |  | 2 |  | `()` | operand |
| (constructor) ◆ |  |  |  | 1 |  | `(str)` | construct |
| GetSpawnPoint |  |  |  | 1 |  | `(int)` | assigned |

### FireObjectList

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| (constructor) ◆ | 1 |  |  |  |  | `(str)` | construct |
| GetNumFireObjects | 1 |  |  |  |  | `()` | condition |
| GetFireObject | 1 |  |  |  |  | `(int)` | dereferenced |

### SpawnPoint

| Method | Data | LA | BH | MT | SC | Arguments seen (most common) | Result used as |
|---|---:|---:|---:|---:|---:|---|---|
| SetEnabled |  |  |  | 1 |  | `(bool)` | discarded |
| (constructor) |  |  |  | 1 |  | `(Actor*)` | assigned |
