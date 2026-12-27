#!/usr/bin/env python3
"""Generate port/ORIGINAL_COVERAGE.md: an original code coverage ledger.

Enumerates every function symbol in the original libsanangeles.so .text
section, groups the functions into class/namespace families and subsystems,
and maps each family to native coverage evidence found in the port sources,
tests, component documents and WORK_QUEUE.json.

Standard library only. Run isolated from the repository root, for example:

    python -I port/tools/original_coverage.py \
        --elf games/gangstar-wch/baselib/libsanangeles.so \
        --functions-tsv games/gangstar-wch/config/functions.tsv \
        --gameswf-src port/build/x64/_deps/gameswf-src

The ELF symbol table is authoritative for counts and sizes. The optional
functions.tsv (from the matching decompilation checkout) only supplies source
file/origin/area attribution; without it, attribution falls back to name
heuristics. llvm-cxxfilt is required for demangling.

Evidence levels per original function (highest wins):
  implemented  cited at its entry address or by unique qualified name, in a
               non-negative context, by native code/tests, a component document
               or a MERGED implementation queue task;
  partial      only interior/branch addresses cited, overloaded-name match, or a
               queue entry that also names interior branches of the function;
  studied      cited only by research/review queue tasks, ledger documents
               (STATUS, OBJECT_FACTORY_COVERAGE, the generated HOST_INVENTORY,
               ...), unmerged tasks or pure virtual host-interface declarations;
  negative     cited only in contexts that state it is unported, missing,
               outside the component, uncomposed, pending, a strict stop that
               throws, etc. (including a negative comment list heading);
  none         never cited.
Negative and studied citations are never counted as coverage. In code, only
comments cite; the previous comment line (negation, portion) and a wrapped
continuation line (negation) are context only, never a source of citations.
"""

from __future__ import annotations

import argparse
import bisect
import collections
import csv
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
from dataclasses import dataclass, field

# ---------------------------------------------------------------------------
# ELF symbol enumeration


@dataclass
class Func:
    start: int                 # address without Thumb bit
    value: int                 # st_value (Thumb bit preserved)
    size: int
    names: list = field(default_factory=list)       # raw names (aliases)
    demangled: list = field(default_factory=list)
    binding: int = 0
    primary: str = ""
    family: str = ""
    method: str = ""
    subsystem: str = ""
    origin: str = ""
    source: str = ""
    area: str = ""
    level: int = 0             # 0 none, 1 negative, 2 studied, 3 partial, 4 implemented
    cites: list = field(default_factory=list)


LEVEL_NAMES = {0: "none", 1: "negative", 2: "studied", 3: "partial", 4: "implemented"}


def read_elf_functions(path):
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise SystemExit("expected a 32-bit little-endian ELF: " + path)
    shoff, = struct.unpack_from("<I", data, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", data, 0x2E)
    sections = [struct.unpack_from("<10I", data, shoff + i * shentsize) for i in range(shnum)]

    def cstr(table_offset, offset):
        end = data.index(b"\0", table_offset + offset)
        return data[table_offset + offset:end].decode("latin-1")

    shstr_off = sections[shstrndx][4]
    names = [cstr(shstr_off, s[0]) for s in sections]
    try:
        symtab = sections[names.index(".symtab")]
        strtab = sections[names.index(".strtab")]
        text_index = names.index(".text")
    except ValueError as error:
        raise SystemExit("ELF lacks .symtab/.strtab/.text: %s" % error)
    text = sections[text_index]
    by_start = {}
    raw_count = 0
    for offset in range(symtab[4], symtab[4] + symtab[5], 16):
        name_off, value, size, info, _other, shndx = struct.unpack_from("<IIIBBH", data, offset)
        if shndx != text_index or (info & 15) != 2:      # STT_FUNC in .text only
            continue
        raw_count += 1
        name = cstr(strtab[4], name_off)
        start = value & ~1
        func = by_start.get(start)
        if func is None:
            func = by_start[start] = Func(start=start, value=value, size=size, binding=info >> 4)
        elif size != func.size:
            func.size = max(func.size, size)
        if name not in func.names:
            func.names.append(name)
        func.binding = max(func.binding, info >> 4)
    funcs = sorted(by_start.values(), key=lambda f: f.start)
    info = {
        "sha256": hashlib.sha256(data).hexdigest(),
        "text_addr": text[3],
        "text_size": text[5],
        "raw_symbols": raw_count,
    }
    return funcs, info


def find_cxxfilt(explicit):
    candidates = [explicit] if explicit else []
    candidates += [shutil.which("llvm-cxxfilt"), shutil.which("c++filt"),
                   r"C:\Program Files\LLVM\bin\llvm-cxxfilt.exe"]
    for candidate in candidates:
        if candidate and os.path.isfile(candidate):
            return candidate
    raise SystemExit("llvm-cxxfilt not found; pass --cxxfilt")


def demangle_all(funcs, cxxfilt):
    names = [n for f in funcs for n in f.names]
    result = subprocess.run([cxxfilt], input="\n".join(names) + "\n", capture_output=True,
                            text=True, encoding="utf-8", check=True).stdout.split("\n")
    if len(result) < len(names):
        raise SystemExit("demangler returned fewer lines than names")
    i = 0
    for f in funcs:
        f.demangled = result[i:i + len(f.names)]
        i += len(f.names)
        # Primary: the first mangled C++ name if any, else the first name.
        order = sorted(range(len(f.names)), key=lambda k: (not f.names[k].startswith("_Z"), k))
        f.primary = f.demangled[order[0]]


# ---------------------------------------------------------------------------
# Demangled-name decomposition


THUNKS = ("non-virtual thunk to ", "virtual thunk to ", "covariant return thunk to ")


def strip_templates(text):
    out, depth = [], 0
    for ch in text:
        if ch == "<":
            depth += 1
        elif ch == ">":
            depth = max(0, depth - 1)
        elif depth == 0:
            out.append(ch)
    return "".join(out)


def split_qualified(text):
    parts, depth, cur, i = [], 0, [], 0
    while i < len(text):
        ch = text[i]
        if ch in "<(":
            depth += 1
        elif ch in ">)":
            depth -= 1
        if depth == 0 and text.startswith("::", i):
            parts.append("".join(cur))
            cur = []
            i += 2
            continue
        cur.append(ch)
        i += 1
    parts.append("".join(cur))
    return parts


def qualified_parts(demangled):
    """Return ([qualifier components], method) with template arguments removed."""
    name = demangled.replace("(anonymous namespace)::", "")
    for prefix in THUNKS:
        if name.startswith(prefix):
            name = name[len(prefix):]
    op = re.search(r"(?:^|::)operator\b", name)
    if op:
        qualifier = name[:op.start()]
        method = "operator"
        qualifier = strip_templates(qualifier)
        qualifier = qualifier.rsplit(" ", 1)[-1]
        comps = [c for c in qualifier.split("::") if c]
        return comps, method
    depth, cut = 0, len(name)
    for i, ch in enumerate(name):
        if ch == "<":
            depth += 1
        elif ch == ">":
            depth -= 1
        elif ch == "(" and depth == 0:
            cut = i
            break
    name = name[:cut]
    depth, start = 0, 0
    for i, ch in enumerate(name):
        if ch == "<":
            depth += 1
        elif ch == ">":
            depth -= 1
        elif ch == " " and depth == 0:
            start = i + 1
    name = name[start:]
    comps = [strip_templates(c).strip() for c in split_qualified(name)]
    comps = [c for c in comps if c]
    if not comps:
        return [], demangled
    return comps[:-1], comps[-1]


# ---------------------------------------------------------------------------
# Attribution (functions.tsv) and fallback heuristics


def load_functions_tsv(path):
    table = {}
    if not path or not os.path.isfile(path):
        return table
    with open(path, encoding="utf-8") as handle:
        rows = csv.reader((line for line in handle if not line.startswith("#")), delimiter="\t")
        header = next(rows)
        col = {name: i for i, name in enumerate(header)}
        for row in rows:
            address = int(row[col["address"]], 16) & ~1
            table.setdefault(address, (row[col["source_file"]], row[col["origin"]], row[col["area"]]))
    return table


C_PREFIX_ORIGINS = [
    (r"^(png_|_png)", "libpng"),
    (r"^(jpeg_|jinit_|jcopy_|jdiv_|jround_|jzero_)", "libjpeg"),
    (r"^(inflate|deflate|adler32|crc32|_tr_|zcalloc|zcfree|compress|uncompress)", "zlib"),
    (r"^(FT_|ft_|FTC_|ftc_|TT_|tt_|T1_|t1_|cff_|af_|ps_|psh_|pfr_|bdf_|pcf_|cid_|t42_|T42_|sfnt_)", "freetype"),
    (r"^b2", "box2d"),
    (r"^__(aeabi|gnu|div|mod|udiv)", "libgcc"),
]


STATIC_INIT = re.compile(r"^(__static_initialization_and_destruction_\d+|_GLOBAL__[ID]_|_GLOBAL__sub_[ID]_|__tcf_\d+|"
                         r"global constructors keyed to |global destructors keyed to )")


def attribute(funcs, tsv):
    matched = 0
    for f in funcs:
        entry = tsv.get(f.start)
        comps, method = qualified_parts(f.primary)
        f.method = method
        if entry:
            matched += 1
            f.source, f.origin, f.area = entry
        else:
            f.source, f.area = "<unknown>", "-"
            top = comps[0] if comps else ""
            if top == "irr":
                f.origin = "irrlicht"
            elif top == "gameswf":
                f.origin = "gameswf"
            elif top in ("std", "stlp_priv", "stlp_std", "_STL"):
                f.origin = "stlport"
            elif top.startswith("b2"):
                f.origin = "box2d"
            else:
                f.origin = "game"
                for pattern, origin in C_PREFIX_ORIGINS:
                    if re.match(pattern, method):
                        f.origin = origin
        if STATIC_INIT.match(f.primary) or any(STATIC_INIT.match(n) for n in f.names):
            label = f.source if f.source and f.source != "<unknown>" else f.origin
            f.family = "<static init/teardown: %s>" % label
        elif comps and comps[0] in ("std", "stlp_std", "stlp_priv", "_STL"):
            f.family = "::".join(comps[:2]) if len(comps) > 1 else comps[0]
        elif comps:
            f.family = "::".join(comps)
        else:
            label = f.source if f.source and f.source != "<unknown>" else f.origin
            f.family = "<%s free functions: %s>" % (f.origin, label)
    return matched


# ---------------------------------------------------------------------------
# Subsystems and replacement policy

PLATFORM_SOURCES = {
    "app-android.c": "Android NDK app glue",
    "jni_Gangstar.c": "Android JNI entry points",
    "jni_GLMediaPlayer.c": "Android JNI media/sound bridge",
    "importgl.c": "Android GL ES loader",
    "MediaPlayerIPhone.cpp": "iPhone media player",
    "CIrrDevicePS3.cpp": "PS3 device stub",
    "FileSystemIPhone.cpp": "iPhone file system",
    "TouchScreenIPhone.cpp": "iPhone touch input",
    "AccelerometerIPhone.cpp": "iPhone accelerometer",
    "AccelerometerWin32.cpp": "original Win32 dev accelerometer",
    "TouchScreenWin32.cpp": "original Win32 dev touch",
    "FileSystemWin32.cpp": "original Win32 dev file system",
    "Irrlicht.cpp": "Irrlicht device factory (createDevice)",
    "wrapper.cpp": "Android/platform wrapper",
    "Memory.cpp": "platform allocator hooks",
    "png_helper.cpp": "platform PNG helper",
}

PLATFORM_FAMILY_PATTERNS = [
    (r"^irr::video::(CCommonGL|COpenGLES|COGLES|CCommonGLES)", "OpenGL ES driver (Vulkan renderer in vulkan_device.cpp)"),
    (r"^(CCommonGL|COpenGLES|COGLES)", "OpenGL ES material renderers (Vulkan renderer in vulkan_device.cpp)"),
    (r"^irr::(CIrrDevice|CTimer|COSOperator)", "Irrlicht platform device (Win32 main.cpp)"),
    (r"^gameswf::(render_handler_irrlicht|bitmap_info_ogl)|^(render_handler_irrlicht|bitmap_info_ogl|MaterialRenderer_GameSWF)",
     "GameSWF GL ES render handler (menu_swf.cpp/menu_raster.cpp Vulkan raster)"),
    (r"^(irr::)?(io::)?CFileSystem|^irr::io::C(Read|Write|Limit|Memory)File|^irr::io::C(Zip|Pak)Reader|^CCustomFileSystem|^FactoryFileSystem",
     "Irrlicht/Android file access (filesystem.cpp ResourceFileSystem)"),
]

# Irrlicht format loaders/writers and stock nodes with no known retail data use.
# Classified as unported engine code of low priority; this is a heuristic.
IRR_UNUSED = re.compile(
    r"^irr::scene::(CQ3LevelMesh|CQuake3ShaderSceneNode|CXMeshFileLoader|COgreMeshFileLoader|C3DSMeshFileLoader|"
    r"CB3DMeshFileLoader|COBJMeshFileLoader|CMY3DMeshFileLoader|CMS3DMeshFileLoader|CDMFLoader|COCTLoader|"
    r"CIrrMeshFileLoader|CIrrMeshWriter|CColladaMeshWriter|CColladaFileLoader|CSTLMeshFileLoader|CSTLMeshWriter|"
    r"CBSPMeshFileLoader|CMD2MeshFileLoader|CMD3MeshFileLoader|CAnimatedMeshMD2|CAnimatedMeshMD3|CLMTSMeshFileLoader|"
    r"CCSMLoader|CLWOMeshFileLoader|CPLYMeshFileLoader|CPLYMeshWriter|COBJMeshWriter|CSMFMeshFileLoader|CTerrainSceneNode|"
    r"CTerrainTriangleSelector|CVolumeLightSceneNode|CWaterSurfaceSceneNode|CSkyDomeSceneNode|"
    r"CQuake3|CSceneLoaderIrr|CAnimatedMeshHalfLife|CHalfLife)"
    r"|^irr::scene::quake3|^irr::video::CImageWriter"
    r"|^irr::gui::(?!CGUITTFont|CGUITTGlyph|CGUITTFace)")


def subsystem_of(f):
    fam, src, origin, area = f.family, f.source, f.origin, f.area
    if fam.startswith("<static init/teardown"):
        return "Compiler-generated static init/teardown"
    if origin == "libgcc":
        return "Third-party: compiler runtime (libgcc)"
    if origin == "stlport" or re.match(r"^(std|stlp_std|stlp_priv|_STL)(::|$)", fam):
        return "Third-party: STLport"
    if origin == "zlib":
        return "Third-party: zlib"
    if origin == "libpng":
        return "Third-party: libpng"
    if origin == "libjpeg":
        return "Third-party: libjpeg"
    if origin == "freetype":
        return "Third-party: FreeType"
    if origin == "box2d":
        return "Physics: Box2D (third-party)"
    if src in PLATFORM_SOURCES or re.match(r"^(Java_|native[A-Z]|app[A-Z])", f.method):
        return "Platform: Android/iOS/JNI glue"
    for pattern, _label in PLATFORM_FAMILY_PATTERNS:
        if re.search(pattern, fam):
            return "Platform: GL ES / file / device"
    if origin == "gameswf":
        return "UI: GameSWF (third-party)"
    if re.match(r"^irr::core::(array|string|list|map|irrAllocator|irrAllocatorFast|heapsort|heapsink|"
                r"swap|Unicode|stringc|stringw)\b", fam) or fam in ("irr::core",) and \
            re.match(r"^(heapsort|heapsink|swap|fast_atof|strtol10|strtof10|fast_atof_move|isdigit|"
                     r"isFileExtension|getFileName)", f.method):
        return "Engine: Irrlicht containers/strings"
    if origin == "irrlicht":
        base_source = os.path.splitext(src)[0]
        if IRR_UNUSED.search(fam) or (base_source and IRR_UNUSED.search("irr::scene::" + base_source)):
            return "Engine: Irrlicht unused formats/stock nodes"
        if re.search(r"animation_track|Animator|CTimelineController|CSkinnedMesh|CColladaSkinnedMesh|"
                     r"CColladaModularSkinnedMesh|CColladaMorphingMesh|CBoneSceneNode|quaternion|CQuaternion", fam):
            return "Animation (Irrlicht/Collada)"
        if fam.startswith("irr::collada") or "Collada" in fam or "CRes" in fam or src.startswith("CCollada") \
                or src.startswith("CRes") or "resFile" in src:
            return "Rendering: Collada/BDAE resources"
        if fam.startswith("irr::ps") or "Particle" in fam or "particle" in src.lower():
            return "Rendering: particles"
        if fam.startswith("irr::gui"):
            return "UI: Irrlicht GUI/TTF"
        if fam.startswith("irr::io"):
            return "Engine: Irrlicht I/O, XML, attributes"
        if fam.startswith("irr::video"):
            return "Rendering: Irrlicht video core"
        return "Rendering: Irrlicht scene core"
    # Game code: family overrides first, then decomp area.
    overrides = [
        (r"^(PhysicAttributes|ContactListener|ContactFilter|MeshCollision|PhysicInfo|CollisionBodyDef|OctTreeAABB)", "Physics: game"),
        (r"^(Script|ScriptManager|EventManager|Structs)", "Scripting/VM"),
        (r"(Camera|CameraManager|CameraVariants)", "Camera"),
        (r"^(CHudManager|CWalkingHud|CDrivingHud|CCameraHud|SniperHud|MiniMap|HealthBar|ArmorBar|CarBar|Gauge|SpyGauge|"
         r"HudElement|TargetMarker|ASprite|ASpriteData|HitWarning)", "HUD"),
        (r"^(Menus|Widgets|MenuManager|MenuState|MenuFX|menufx|GS\w*Menu|GSUpsell|GSBlockingTutorial|Shop|Cash|"
         r"SlideControl|SwipeButton|ToggleButton|VirtualButton|AnimatedButton|Background|Message|Preferences|"
         r"RenderFX|MenuWidget)", "UI: menus/SWF glue"),
        (r"^(SaveGame|Persistence|FileManager|BufferStream|DataStream|FileStream|Stream|StreamReader|"
         r"FileSystemBase|StringManager|IFileStream)", "Saves/persistence/streams"),
        (r"^(Vehicle|CarSounds|VehicleBodyShapes|CCarFactory|CCarMorphingMesh|CarSoundSettings|CarSoundCallbacks)", "Vehicles"),
        (r"^(Weapon|WeaponManager|Ammo|Rocket|Explosion|BulletTraceManager)", "Weapons/combat"),
        (r"^(Mission|SideMission|SideMissionManager|MissionCondition\w*|Checkpoint|Reward|Revive|"
         r"WantedLevelManager|WantedMeter|AmbulanceSideMission|DeliverySideMission|TaxiSideMission)", "Missions"),
        (r"^(NPC|NPCController|AIManager|CopController|CopVehicleController|GuardController|"
         r"CivPassiveController|CivAgressiveController|VehicleController|RadioStationController|StateMachine)", "AI"),
        (r"^(Character|PlayerTest|Transformation|AnimObject|RenderObject)", "Characters/player"),
        (r"^(GameObjectManager|GameObjectList|LevelObject|SceneNodeManager|SpawnPoint|Map|World|WorldDescriptor|"
         r"Trail|TrailMgr|Path|ResStream|DataReloaderManager)", "World/objects/streaming"),
        (r"^(SoundManager|CSound\w*|StaticSound\w*|StreamingSound\w*|SoundBuffersPool|Radio|Adpcm\w*|ISoundDecoder)",
         "Audio"),
        (r"^(CControlManager|COnFootControlHandler|CDrivingControlHandler|SniperControlHandler|AnalogStick|"
         r"TouchScreenBase|AccelerometerBase|IControlHandler|Wheel)", "Input"),
        (r"^(AchievementManager|Achievements|Item|Factions|Race)", "Meta: achievements/items"),
        (r"^(GS3DStuff|CustomSkyBoxSceneNode|CustomBillboardSceneNode|LODSceneNode|RetroEffect|PVRT|"
         r"CCustomMaterialRenderer|CCustomSceneManager|CLowResCitySceneManager|BufferedRenderer|CCustomIrrFactory|"
         r"GameBillboardFactory|CColladaConverter)", "Rendering: game"),
        (r"^(Application|GSFade|GSFailure|GSGameloftLogo|GSLoading|GSMoviePlayer|GSSplash)", "App/game states"),
    ]
    for pattern, name in overrides:
        if re.search(pattern + r"(?:::|$)", fam):
            return name
    area_map = {
        "ai": "AI", "app": "App/game states", "audio": "Audio", "characters": "Characters/player",
        "combat": "Weapons/combat", "core": "Core/utilities", "hud": "HUD", "input": "Input",
        "meta": "Meta: achievements/items", "missions": "Missions", "persistence": "Saves/persistence/streams",
        "rendering": "Rendering: game", "scripting": "Scripting/VM", "ui": "UI: menus/SWF glue",
        "vehicles": "Vehicles", "world": "World/objects/streaming",
    }
    if area in area_map:
        return area_map[area]
    return "Core/utilities"


# Native replacement records. Each states the native artifact that stands in for
# the original family; the generator verifies that the named file exists.
THIRD_PARTY_REPLACEMENT = {
    "Third-party: compiler runtime (libgcc)": ("third-party replaced", "MSVC x64 runtime (no port needed)", None),
    "Third-party: STLport": ("third-party replaced", "MSVC C++17 standard library", None),
    "Third-party: zlib": ("third-party replaced", "pinned zlib 1.4 (FetchContent, CMakeLists.txt)", "CMakeLists.txt"),
    "Third-party: libjpeg": ("third-party replaced", "pinned IJG jpeg-6b (cmake/Jpeg.cmake, jpeg_decode.c)", "cmake/Jpeg.cmake"),
    "Physics: Box2D (third-party)": ("third-party replaced", "pinned Box2D 2.0.1 (cmake/Box2D.cmake, BOX2D_PARITY.md)", "cmake/Box2D.cmake"),
    "Third-party: libpng": ("platform replaced", "Windows Imaging Component PNG decode (texture.cpp readPng); "
                            "original libpng write paths have no native equivalent", "texture.cpp"),
    "Third-party: FreeType": ("platform replaced", "GDI glyph outlines (menu_font.cpp); rasterization/hinting parity "
                              "with FreeType is not established", "menu_font.cpp"),
    "Platform: Android/iOS/JNI glue": ("platform replaced", "Win32 entry/loop, WaveOut/Media Foundation, Win32 input "
                                       "(main.cpp, windows_audio.h, intro_movie.cpp, win32_touch.cpp, filesystem.cpp)", "main.cpp"),
    "Engine: Irrlicht containers/strings": ("third-party replaced", "C++17 standard library containers/strings "
                                            "used by native code", None),
    "Platform: GL ES / file / device": ("platform replaced", "Vulkan renderer and Win32 resource file system "
                                        "(vulkan_device.cpp, menu_raster.cpp, filesystem.cpp)", "vulkan_device.cpp"),
}

# Native adaptations written before address citation became policy. These claim
# at most "partial" for the named original families; each note cites the
# STATUS.md/native evidence. Families are matched exactly.
CURATED_PARTIAL = [
    # OG-317: Script, ScriptManager, EventManager, SaveGame and Persistence notes rewritten from
    # SCRIPT_VM.md / SAVES.md and the cited native owners.
    (("Script",), "retail_script_vm.cpp",
     "RetailScriptVm decodes and dispatches every loadCommand opcode (SCRIPT_VM.md); executeCommand 0x339cb9 "
     "is partial in production: the world session binds no RetailScriptHost and the city playback's "
     "RetailMissionScriptHost throws for 59 host methods (SCRIPT_VM.md 'Production reach of executeCommand')"),
    (("ScriptManager",), "retail_script_vm.cpp",
     "script table, update script loop, resetGame/loadGame and blocking-command control (RetailScriptVm, "
     "RetailScriptManager, SCRIPT_VM.md) and the K29 RetailWorldScriptManagerHost, which owns the setState "
     "0x33f1ed state switch (OG-327; its State1 / State4 last-used Vehicle relocation throws: "
     "world_host_script_manager.cpp)"),
    (("EventManager",), "retail_events.cpp", "RetailEventManager (SCRIPT_VM.md 'EventManager (OG-115)')"),
    (("MissionConditionBeQuick", "MissionConditionStayWithin", "MissionConditionStayBetween",
      "MissionConditionPhotographQuickly", "MissionConditionProtectCar", "MissionConditionProtectNPC"),
     "retail_mission.cpp", "RetailBeQuick/RetailStayWithin/RetailStayBetween/RetailPhotographQuickly/"
     "RetailProtectionTarget conditions and the eight-entry condition manager"),
    (("WantedLevelManager", "WantedMeter"), "retail_mission.cpp", "RetailWantedState blink phases only"),
    (("SoundManager", "CarSounds"), "retail_audio.cpp",
     "RetailAudio voices, priority cues, restricted SFX, V6 RPM filter (STATUS.md audio); other engines, "
     "positional audio open"),
    (("Radio", "RadioStationController"), "retail_radio.cpp",
     "Radio catalogue, station queue/selector and tuning cue; radio HUD and saved station open"),
    (("Preferences",), "retail_save.cpp", "Preferences volume fields read/write (Preferences::SampleAndSave)"),
    (("SaveGame",), "retail_save.cpp",
     "LoadAndApply 0x34425d and SampleAndSave 0x344821 (retailLoadAndApply / retailSampleAndSave, SAVES.md); "
     "the world session applies through K28 RetailWorldScriptGame and writes through K41 RetailWorldSave, "
     "the city playback leaves the write unbound (SAVES.md 'Production status (OG-149)')"),
    (("Persistence",), "retail_save.cpp",
     "block codec: the constructor, PeekBlock, ReadBlock, WriteBlock and SeekBlock (SAVES.md)"),
    (("AchievementManager",), "retail_achievements.cpp", "RetailAchievementState rules/stats/notifications"),
    (("MiniMap",), "retail_minimap.cpp", "Minimap assets/frame/raster steps"),
    (("ASprite", "ASpriteData"), "retail_sprite.cpp", "ASprite module/frame/animation decode and raster"),
    (("CHudManager", "HealthBar", "ArmorBar", "Gauge"), "retail_sprite.cpp",
     "RetailHudGauge/RetailHealthBlink/RetailStatusHud subset"),
    (("Menus", "Widgets", "MenuManager", "MenuState"), "menu_runtime.cpp",
     "MenuRuntime SWF menu flow, navigation, language, sound options; in-game menus open"),
    (("Structs::*",), "city_assets.cpp",
     "retail record layouts decoded natively (CityMetatypeCatalog, typed script/object decoders); "
     "per-struct Read parity not individually verified"),
    (("StateMachine",), "CMakeLists.txt", "original ai/StateMachine.cpp compiled natively (patched)"),
    (("TouchScreenBase",), "CMakeLists.txt", "original input/TouchScreenBase.cpp compiled natively (patched)"),
    (("FileSystemBase", "StreamReader"), "CMakeLists.txt", "original persistence sources compiled natively"),
    (("FollowCamera", "VehicleCamera", "CameraManager"), "city_view.cpp",
     "retail on-foot/vehicle camera offsets, setback bounds, blends and shake (STATUS.md physics/camera)"),
    (("GSGameloftLogo", "GSSplash"), "startup_logo.cpp", "startup logo/splash presentation"),
    (("GSMoviePlayer",), "intro_movie.cpp", "intro movie through Media Foundation"),
]

# Families compiled from original source by the native build (verified against CMake).
COMPILED_ORIGINAL_SOURCES = ("StateMachine.cpp", "TouchScreenBase.cpp", "FileSystemBase.cpp", "StreamReader.cpp")

PRIORITY_WEIGHT = {
    "Scripting/VM": 10, "Missions": 9, "AI": 9, "Characters/player": 9, "Vehicles": 9,
    "World/objects/streaming": 9, "Physics: game": 8, "Weapons/combat": 8, "Saves/persistence/streams": 8,
    "HUD": 7, "UI: menus/SWF glue": 7, "Audio": 7, "Camera": 7, "Animation (Irrlicht/Collada)": 7,
    "Input": 6, "Rendering: game": 6, "App/game states": 6, "Rendering: Collada/BDAE resources": 6,
    "UI: GameSWF (third-party)": 5, "Meta: achievements/items": 5, "Rendering: particles": 5,
    "Rendering: Irrlicht scene core": 3, "Rendering: Irrlicht video core": 3, "Core/utilities": 2,
    "Engine: Irrlicht I/O, XML, attributes": 2, "UI: Irrlicht GUI/TTF": 2,
    "Engine: Irrlicht unused formats/stock nodes": 0, "Compiler-generated static init/teardown": 0,
}

SUGGESTIONS = [
    (r"^Vehicle$", "new port/retail_vehicle.cpp/.h; port/city_view.cpp (replace approximate driving)",
     "LevelObject lifecycle (OG-099), SceneNodeManager (OG-103), Box2D bodies (retail_physics), ContactListener"),
    (r"^CarSounds$", "port/retail_audio.cpp", "Vehicle state, SoundManager"),
    (r"^(NPC|NPCController|AIManager|CopController|CopVehicleController|GuardController|CivPassiveController|"
     r"CivAgressiveController|VehicleController|RadioStationController)$",
     "new port/retail_npc.cpp/.h, port/retail_ai.cpp/.h", "Character host, retail_npc_path, retail_steering, "
     "compiled StateMachine, LevelObject (OG-099)"),
    (r"^(Script|ScriptManager|EventManager)$", "port/retail_mission.cpp/.h, port/city_assets.cpp (Structs decoders)",
     "live world host bindings (LevelObject, Character, Vehicle)"),
    (r"^Structs", "port/city_assets.cpp/.h", "none"),
    (r"^(Mission|SideMission|SideMissionManager|Checkpoint|Reward|Revive|MissionCondition\w*|WantedLevelManager|"
     r"WantedMeter|AmbulanceSideMission|DeliverySideMission|TaxiSideMission)$",
     "port/retail_mission.cpp/.h (or new port/retail_side_mission.cpp)", "ScriptManager, HUD, Vehicle/NPC hosts"),
    (r"^(SaveGame|Persistence|FileManager)$", "port/retail_save.cpp/.h", "complete object/weapon/mission state owners"),
    (r"^StringManager$", "new port/retail_text.cpp (retail_text.h exists)", "none"),
    (r"^(CHudManager|CWalkingHud|CDrivingHud|CCameraHud|SniperHud|HealthBar|ArmorBar|CarBar|Gauge|SpyGauge|"
     r"HudElement|TargetMarker|HitWarning)$", "new port/retail_hud.cpp/.h; port/retail_sprite.cpp",
     "ASprite raster (retail_sprite), Player/Vehicle state"),
    (r"^MiniMap$", "port/retail_minimap.cpp/.h", "World map data, HUD manager"),
    (r"^(Menus|Widgets|MenuManager|MenuState|MenuFX|RenderFX|GS\w*Menu|Shop|Cash|SlideControl|Message)$",
     "port/menu_runtime.cpp/.h, port/menu_swf.cpp", "GameSWF fork extensions, StringManager"),
    (r"^(CControlManager|COnFootControlHandler|CDrivingControlHandler|SniperControlHandler|AnalogStick|Wheel)$",
     "new port/retail_controls.cpp/.h; port/win32_touch.cpp", "compiled TouchScreenBase, Character/Vehicle hosts"),
    (r"Camera", "new port/retail_camera.cpp/.h (from port/city_view.cpp)", "Character/Vehicle poses"),
    (r"^(GameObjectManager|LevelObject|SpawnPoint|SceneNodeManager|World|WorldDescriptor|Map|Trail|TrailMgr|"
     r"ResStream|DataReloaderManager|Path)$", "port/retail_game_object_list.cpp; new port/retail_level_object.cpp",
     "OG-099 LevelObject, OG-103 SceneNodeManager"),
    (r"^(Weapon|WeaponManager|Ammo|Rocket|Explosion|BulletTraceManager)$", "port/retail_weapon.cpp/.h",
     "Character host, ContactListener, HUD effects"),
    (r"^(Character|PlayerTest|Transformation|AnimObject)$",
     "port/retail_actor_controller.cpp, port/retail_character_*.cpp", "OG-040 player host binding"),
    (r"^(PhysicAttributes|ContactListener|ContactFilter|MeshCollision)$",
     "port/retail_height.cpp, port/retail_contacts.cpp, port/retail_physics.cpp", "Box2D world (retail_world)"),
    (r"^(GS3DStuff|CustomSkyBoxSceneNode|CustomBillboardSceneNode|LODSceneNode|RetroEffect|CCustomSceneManager|"
     r"CLowResCitySceneManager|BufferedRenderer)$", "port/retail_scene.cpp, port/session_frame_renderer.cpp, port/city_view.cpp",
     "scene graph (retail_actor_graph), material state"),
    (r"^(SoundManager|CSound\w*|StaticSound\w*|StreamingSound\w*|SoundBuffersPool|Radio)$",
     "port/retail_audio.cpp/.h, port/retail_radio.cpp", "windows_audio.h backend"),
    (r"^(Application|GSFade|GSFailure|GSLoading)$", "port/main.cpp; new port/retail_app_state.cpp",
     "compiled StateMachine"),
    (r"^(AchievementManager|Item|Factions|Race)$", "port/retail_achievements.cpp; new port/retail_item.cpp",
     "save state, GameObjectManager"),
    (r"^irr::collada|Collada|CRes", "port/city_assets.cpp, port/retail_actor_resource.cpp", "none"),
    (r"animation_track|Animator|Timeline|Skinned|Morph", "port/retail_animation.cpp, port/retail_timeline.cpp, "
     "port/retail_deformation.cpp", "retained actor scene"),
    (r"^gameswf", "pinned GameSWF fork patches (port/cmake/GameSWF.cmake) or new port/gameswf_ext.cpp", "none"),
]


# ---------------------------------------------------------------------------
# Native evidence scanning

LEDGER_DOCS = {"STATUS.md", "MIGRATION.md", "README.md", "OBJECT_FACTORY_COVERAGE.md", "WORK_SCHEDULING.md",
               "REMAINING_MATERIALS.md", "METATYPES.md",
               # Generated host-method inventory (tools/host_inventory.py): its rows cite
               # callees of routed, partial, strict (throwing) and unbound host methods alike.
               "HOST_INVENTORY.md"}
EXCLUDED_FILES = {"ORIGINAL_COVERAGE.md"}

NEGATIVE = re.compile(
    r"\bunported\b|\bnot (?:yet )?(?:ported|implemented|composed|bound|wired|supported|claimed)\b|\bunimplemented\b|"
    r"\buncomposed\b|\bunbound\b|\bunresolved\b|\bmissing\b|\babsent\b|\bpending\b|\bblocked\b|\bdeferred\b|"
    r"\boutside (?:this|the|its)\b|\bout of scope\b|\bnot (?:a |the )?(?:complete|full)\b|"
    r"\bdoes not (?:implement|port|compose|own|parse|construct|attach|create|perform|bind|establish|cover|include|"
    r"reproduce|claim)\b|\bdo not (?:yet )?(?:implement|port|compose|own|bind)\b|"
    r"\bremains? (?:open|incomplete|unbound|unresolved|pending|unported|missing|separate|future|outside|unimplemented)\b|"
    r"\bremaining (?:work|boundar|implementation|unported)|\bstill (?:need|require|ignore|lack|uses?)\b|"
    r"\bno (?:native|default) (?:implementation|equivalent|owner|caller)\b|\bfuture\b|\bTODO\b|\bnot yet\b|"
    r"\brequired(?:, still-uncomposed)? (?:production )?endpoint|\bboundar(?:y|ies)\b|\bunverified\b|"
    # Explicit strict stops: a callee with no native owner is a named throw
    # (`unbound(...)`, `notOwned(...)`, `unported(...)`), never coverage.
    r"\bthrow(?:s|n|ing)?\b|\bstrict (?:stop|throw|boundar|at\b)|\|\s*strict\s*\||\bnotOwned\b|\bnot ?reached\b|\bunreached\b",
    re.IGNORECASE)
NEGATIVE_HEADING = re.compile(r"remaining|missing|unported|not (?:yet )?(?:ported|implemented)|\bopen\b|gaps?\b|"
                              r"boundar|future|pending|outside|unresolved|limitations|not covered|unbound|"
                              r"\bstrict\b|\bthrow(?:s|n|ing)?\b", re.I)
IMPL_VERB = re.compile(r"^\s*(Port|Implement|Compose|Correct|Expose|Support|Preserve|Share|Fix|Add|Retain|Reject|"
                       r"Build|Bind|Apply|Decode|Replace)\b", re.I)
PURE_VIRTUAL = re.compile(r"\bvirtual\b[^;]*\)\s*(?:const\s*)?(?:noexcept\s*)?(?:override\s*)?=\s*0\s*;|"
                          r"\boverride\s*=\s*0\s*;")
HEX = re.compile(r"0x([0-9a-fA-F]{5,8})(?:\s*\.\.\s*(?:0x)?([0-9a-fA-F]{5,8}))?")
QUALIFIED = re.compile(r"((?:[A-Za-z_][A-Za-z0-9_]*::)+~?[A-Za-z_][A-Za-z0-9_]*)")


class Index:
    def __init__(self, funcs, text_addr, text_size):
        self.funcs = funcs
        self.starts = [f.start for f in funcs]
        self.lo, self.hi = text_addr, text_addr + text_size
        self.by_name = collections.defaultdict(set)
        for i, f in enumerate(funcs):
            for dm in f.demangled:
                comps, method = qualified_parts(dm)
                if comps:
                    self.by_name[comps[-1] + "::" + method].add(i)

    def containing(self, address):
        address &= ~1
        if not (self.lo <= address < self.hi):
            return None, False
        i = bisect.bisect_right(self.starts, address) - 1
        if i < 0:
            return None, False
        f = self.funcs[i]
        if address < f.start + max(f.size, 2):
            return i, address == f.start
        return None, False


def sentences(block):
    return re.split(r"(?<=[.;!?])\s+(?=[A-Z`(*])", block)


def doc_blocks(text):
    """Yield (heading, block_text) for markdown paragraphs, list items and table rows."""
    heading, current = "", []
    for line in text.splitlines():
        stripped = line.strip()
        starts_item = bool(re.match(r"^([-*+]\s|\d+[.)]\s|\|)", stripped))
        if stripped.startswith("#"):
            if current:
                yield heading, " ".join(current)
                current = []
            heading = stripped.lstrip("#").strip()
            continue
        if not stripped or starts_item:
            if current:
                yield heading, " ".join(current)
                current = []
        if stripped:
            current.append(stripped)
            if stripped.startswith("|"):
                yield heading, " ".join(current)
                current = []
    if current:
        yield heading, " ".join(current)


def cite_text(index, text, add, base_level, neg_check=True, origin="", names_are_entries=False):
    """Find address and qualified-name citations in text, recording each.

    An exact entry address may attest a whole function. Interior addresses and
    ranges attest part of it. A prose/code-comment name mention attests at most
    part of it (it usually describes one reproduced detail); structured queue
    signatures (names_are_entries) count as entries when the name is unique."""
    negative = bool(NEGATIVE.search(text)) if neg_check else False
    level = 1 if negative else base_level
    hits, interior = {}, set()
    for m in HEX.finditer(text):
        first = int(m.group(1), 16)
        addrs = [first]
        if m.group(2):
            second = m.group(2)
            if len(second) < len(m.group(1)):
                second = m.group(1)[:len(m.group(1)) - len(second)] + second
            addrs.append(int(second, 16))
        for k, a in enumerate(addrs):
            if a % 0x1000 == 0:      # round values are flags/masks/sizes, not code addresses
                continue
            i, entry = index.containing(a)
            if i is None:
                continue
            exact = entry and not m.group(2)
            if not exact:
                interior.add(i)
            prev = hits.get(i)
            hits[i] = (prev or False) or exact
    # The same text naming an entry and an interior branch, or describing a
    # branch/opcode/portion, attests only part of the function.
    portion = bool(re.search(r"\b(portion|branch|slice|subset|opcode|leaf)\b", text, re.I))
    for i in list(hits):
        if hits[i] and (i in interior or portion):
            hits[i] = False
    for m in QUALIFIED.finditer(text):
        comps = m.group(1).split("::")
        if comps[0] in ("std", "Microsoft"):
            continue
        key = comps[-2] + "::" + comps[-1]
        ids = index.by_name.get(key)
        if not ids:
            continue
        unique = len(ids) == 1
        for i in ids:
            if i not in hits:
                hits[i] = unique and names_are_entries
    for i, entry in hits.items():
        lvl = level
        if lvl == 4 and not entry:
            lvl = 3
        add(i, lvl, origin)
    return hits


def scan_port(port, index, funcs):
    files_scanned = []
    records = collections.Counter()

    def add(i, lvl, origin):
        f = funcs[i]
        f.cites.append((origin, lvl))
        if lvl > f.level:
            f.level = lvl
        records[LEVEL_NAMES[lvl]] += 1

    paths = []
    for root, dirs, names in os.walk(port):
        rel_root = os.path.relpath(root, port)
        parts = rel_root.replace("\\", "/").split("/")
        if rel_root != "." and (parts[0] in ("build", "tools", "__pycache__") or parts[0].startswith(".")):
            dirs[:] = []
            continue
        for name in names:
            if name in EXCLUDED_FILES:
                continue
            if os.path.splitext(name)[1].lower() in (".cpp", ".h", ".c", ".md", ".cmake", ".txt", ".json",
                                                      ".vert", ".frag"):
                paths.append(os.path.join(root, name))
    paths.sort()
    for path in paths:
        rel = os.path.relpath(path, port).replace("\\", "/")
        raw = open(path, "rb").read()
        try:
            text = raw.decode("utf-8")
        except UnicodeDecodeError:
            text = raw.decode("latin-1")
        files_scanned.append(rel)
        name = os.path.basename(rel)
        if name == "WORK_QUEUE.json":
            scan_queue(json.loads(text), index, add)
            continue
        if rel.endswith(".md"):
            ledger = name in LEDGER_DOCS
            for heading, block in doc_blocks(text):
                neg_section = bool(NEGATIVE_HEADING.search(heading))
                for sentence in sentences(block):
                    if not (HEX.search(sentence) or "::" in sentence):
                        continue
                    if neg_section:
                        cite_text(index, sentence, add, 1, neg_check=False, origin=rel)
                    else:
                        cite_text(index, sentence, add, 2 if ledger else 4, origin=rel)
            continue
        # Code: only comments cite original code. Identifiers and hex literals in
        # code are native names/constants (flags, GameSWF fork API), not citations.
        in_block = False
        previous = ""
        if rel.endswith((".cmake", ".txt")):
            for line in text.splitlines():
                comment = line.split("#", 1)[1].strip() if "#" in line else ""
                if comment and (HEX.search(comment) or "::" in comment):
                    cite_text(index, previous + " " + comment, add, 4, origin=rel)
                previous = comment
            continue
        lines = []          # (comment text, comment-only line)
        for line in text.splitlines():
            comment = ""
            code = ""
            rest = line
            if in_block:
                end = rest.find("*/")
                comment += rest if end < 0 else rest[:end]
                in_block = end < 0
                rest = "" if end < 0 else rest[end + 2:]
            while rest:
                slash = rest.find("//")
                block = rest.find("/*")
                if slash >= 0 and (block < 0 or slash < block):
                    code += rest[:slash]
                    comment += " " + rest[slash + 2:]
                    break
                if block >= 0:
                    code += rest[:block]
                    end = rest.find("*/", block + 2)
                    comment += " " + (rest[block + 2:] if end < 0 else rest[block + 2:end])
                    if end < 0:
                        in_block = True
                        break
                    rest = rest[end + 2:]
                    continue
                code += rest
                break
            lines.append((comment.strip(), code))
        neg_list = False
        for k, (comment, code) in enumerate(lines):
            previous = lines[k - 1][0] if k else ""
            # A sentence wrapped onto the next comment-only line keeps its negation
            # ("... PreloadGlyphs 0x3edc7d: the gameswf glyph caches have no native"
            # / "owner"). The continuation, up to its first sentence end, is used only
            # for the negative check; its own citations are recorded on its own line.
            # A pure virtual host-interface declaration names the original callee the
            # method stands for; whether it is ported depends on the overrides (which
            # may be strict throws or unbound), so the declaration alone is only studied.
            # A comment-only line ending in ':' that states a negative ("Strict stops
            # (callees with no native owner; each throws naming the original):")
            # heads a list: the following comment-only lines, up to an empty comment
            # line or code, are negative context like a negative markdown section.
            if code.strip() or not comment:
                neg_list = False
            level = 2 if PURE_VIRTUAL.search(code) else 4
            if neg_list:
                level = 1
            elif not code.strip() and comment.endswith(":") and NEGATIVE.search(comment):
                neg_list = True
            if not (comment and (HEX.search(comment) or "::" in comment)):
                continue
            if not re.search(r"[.;!?]$", comment) and k + 1 < len(lines) and not lines[k + 1][1].strip():
                continuation = re.split(r"(?<=[.;!?])\s", lines[k + 1][0], maxsplit=1)[0]
                if NEGATIVE.search(comment + " " + continuation):
                    level = 1
            # The previous comment is context only (negation, portion): its own
            # citations were recorded on its own line at its own level, so a pure
            # virtual or negative previous line cannot gain this line's level.
            own = cite_text(index, comment, lambda i, lvl, origin: None, level, origin=rel)
            cite_text(index, previous + " " + comment, lambda i, lvl, origin: own.get(i) is not None and add(i, lvl, origin),
                      level, origin=rel)
    return files_scanned, records


def scan_queue(queue, index, add):
    for task in queue.get("tasks", []):
        status = task.get("status", "")
        desc = task.get("description", "")
        implementation = status == "MERGED" and bool(IMPL_VERB.match(desc))
        base = 4 if implementation else 2
        origin = "WORK_QUEUE.json:%s(%s)" % (task.get("id"), status)
        for entry in task.get("symbols", []) or []:
            if isinstance(entry, dict):
                main = " ".join(str(entry.get(k) or "") for k in ("signature", "address"))
                extra = " ".join(str(v) for k, v in entry.items() if k not in ("signature", "address") and v)
            else:
                main, extra = str(entry), ""
            # An entry that also names interior branches/ranges of a function, or
            # describes a portion/slice/subset, attests only part of it.
            whole = main + " " + extra
            interior = set()
            for m in HEX.finditer(whole):
                for g in (m.group(1), m.group(2)):
                    if g:
                        if len(g) < len(m.group(1)):
                            g = m.group(1)[:len(m.group(1)) - len(g)] + g
                        i, exact = index.containing(int(g, 16))
                        if i is not None and (not exact or m.group(2)):
                            interior.add(i)
            portion = bool(re.search(r"portion|branch|slice|subset|opcode|leaf|\bcall\b", whole, re.I))

            def add_entry(i, lvl, o, interior=interior, portion=portion):
                if lvl == 4 and (i in interior or portion):
                    lvl = 3
                add(i, lvl, o)

            cite_text(index, main, add_entry, base, neg_check=False, origin=origin, names_are_entries=True)
            if extra:
                cite_text(index, extra, add, min(base, 3), neg_check=False, origin=origin)
        cite_text(index, desc + " " + task.get("scope", ""), add, 2, neg_check=False, origin=origin)


# ---------------------------------------------------------------------------
# Classification


def classify(funcs, port):
    families = collections.OrderedDict()
    # A family is one class/namespace. Template members instantiated in several
    # translation units share it; the family subsystem is the byte majority of
    # its members. Members whose own subsystem is platform or third-party code
    # (for example Application's Android-only entry points) form a separate row.
    for f in funcs:
        f.subsystem = subsystem_of(f)
        kind = "platform" if f.subsystem.startswith("Platform") else \
            "third-party" if f.subsystem.startswith("Third-party") else "main"
        families.setdefault((f.family, kind), []).append(f)
    regrouped = collections.OrderedDict()
    for (family, kind), members in families.items():
        weight = collections.Counter()
        for f in members:
            weight[f.subsystem] += f.size or 1
        subsystem = sorted(weight.items(), key=lambda kv: (-kv[1], kv[0]))[0][0]
        for f in members:
            f.subsystem = subsystem
        label = family
        if kind != "main" and (family, "main") in families:
            label = "%s (%s members)" % (family, kind)
        regrouped[(subsystem, label)] = members
    families = regrouped

    curated = {}
    for names, native_file, note in CURATED_PARTIAL:
        exists = os.path.isfile(os.path.join(port, native_file))
        for name in names:
            curated[name] = (native_file, note, exists)

    def curated_for(family):
        if family in curated:
            return curated[family]
        for name, value in curated.items():
            if name.endswith("*") and family.startswith(name[:-1]):
                return value
        return None

    results = []
    for (subsystem, family), members in families.items():
        total = sum(f.size for f in members)
        by_level = collections.Counter()
        for f in members:
            by_level[f.level] += f.size
        impl, part, studied, neg = by_level[4], by_level[3], by_level[2], by_level[1]
        sources = sorted({f.source for f in members})
        note = ""
        status = None
        replacement = THIRD_PARTY_REPLACEMENT.get(subsystem)
        if replacement:
            status, note, required = replacement
            if required and not os.path.isfile(os.path.join(port, required)):
                status, note = "unported", "expected native replacement %s not found" % required
            elif subsystem.startswith("Platform"):
                specific = [PLATFORM_SOURCES[s] for s in sources if s in PLATFORM_SOURCES]
                specific += [label for pattern, label in PLATFORM_FAMILY_PATTERNS if re.search(pattern, family)]
                if specific:
                    note = "; ".join(sorted(set(specific)))
                if "GL ES" in note and "material" in family.lower() + note.lower() or family.startswith(
                        "irr::video::CCommonGLDriver"):
                    note += "; GL render-state semantics must still be reproduced in Vulkan " \
                            "(MATERIAL_MODES.md, REMAINING_MATERIALS.md)"
        elif subsystem == "UI: GameSWF (third-party)":
            status, note = gameswf_status(family)
        elif sources and all(s in COMPILED_ORIGINAL_SOURCES for s in sources):
            status, note = "ported", "original source compiled into the native build"
        if status is None:
            if total and impl / total >= 0.9:
                status = "ported"
            elif impl or part:
                status = "partial"
            else:
                status = "unported"
            hit = curated_for(family)
            if hit:
                native_file, cnote, exists = hit
                if exists:
                    # Text only: a family with cited evidence is no longer an uncited adaptation.
                    note = "%snative adaptation in %s: %s" % ("" if impl or part else "uncited ",
                                                              native_file, cnote)
                    if status == "unported":
                        status = "partial"
                    if "compiled" in cnote and status != "ported":
                        status = "ported"
            if status == "unported" and subsystem == "Compiler-generated static init/teardown":
                note = "compiler-generated global construction/destruction; follows the owning translation unit"
            elif status == "unported" and subsystem == "Engine: Irrlicht unused formats/stock nodes":
                note = "stock Irrlicht code; no retail data use identified (heuristic), lowest priority"
            elif status == "unported" and studied:
                note = (note + "; " if note else "") + "studied in queue/ledger docs only"
            elif status == "unported" and neg:
                note = (note + "; " if note else "") + "cited only as unported/outside scope"
        results.append({
            "subsystem": subsystem, "family": family, "functions": len(members), "bytes": total,
            "impl": impl, "partial": part, "studied": studied, "negative": neg, "status": status,
            "note": note, "members": members, "sources": sources,
        })
    return results


_GAMESWF_NAMES = None


def gameswf_status(family):
    comps = family.split("::")
    name = comps[1] if len(comps) > 1 else comps[0]
    if _GAMESWF_NAMES is None:
        return "third-party replaced", "pinned GameSWF fork (fork divergence not checked: no --gameswf-src)"
    if family.startswith("<"):
        return "third-party replaced", "pinned GameSWF fork (free functions; per-function presence not checked)"
    if name in _GAMESWF_NAMES:
        return "third-party replaced", "pinned GameSWF fork (cmake/GameSWF.cmake) defines %s" % name
    return "unported", "Gameloft GameSWF extension: %s is absent from the pinned fork" % name


def load_gameswf_names(path):
    names = set()
    if not path or not os.path.isdir(path):
        return None
    for root, _dirs, files in os.walk(path):
        for file in files:
            if file.endswith((".h", ".cpp")):
                text = open(os.path.join(root, file), encoding="latin-1").read()
                names.update(re.findall(r"\b(?:struct|class|union)\s+(?:exported_module\s+)?([A-Za-z_]\w*)", text))
                names.update(re.findall(r"\bnamespace\s+([A-Za-z_]\w*)", text))
    return names


# ---------------------------------------------------------------------------
# Report


STATUS_ORDER = ["ported", "partial", "third-party replaced", "platform replaced", "unported"]


def fmt(n):
    return "{:,}".format(n)


def entry_points(members, limit=5):
    keyed = []
    for f in members:
        key_name = re.search(r"(Update|update|Load|Read|Init|init|Create|execute|Run|Step|Draw|Render|Save|Restore|"
                             r"Spawn|Start|Process|handle)", f.method or "")
        keyed.append((0 if key_name else 1, -f.size, f))
    keyed.sort(key=lambda t: (t[0], t[1]))
    out, seen = [], set()
    for _k, _s, f in keyed:
        label = short_name(f)
        if label in seen:
            continue
        seen.add(label)
        out.append("`%s` 0x%08x (%d B)" % (label, f.value, f.size))
        if len(out) >= limit:
            break
    return out


def short_name(f):
    comps, method = qualified_parts(f.primary)
    return "::".join(comps[-1:] + [method]) if comps else method


def suggestion(family):
    for pattern, files, deps in SUGGESTIONS:
        if re.search(pattern, family):
            return files, deps
    return "new port/ file per family", "see subsystem"


def write_report(path, results, funcs, info, args, files_scanned, matched_tsv, cite_records, gameswf_checked):
    unique_bytes = sum(f.size for f in funcs)
    overlaps = sum(1 for a, b in zip(funcs, funcs[1:]) if a.start + a.size > b.start)
    zero = sum(1 for f in funcs if f.size == 0)
    aliases = sum(len(f.names) - 1 for f in funcs)
    lines = []
    w = lines.append
    w("# Original code coverage ledger")
    w("")
    w("Generated by `port/tools/original_coverage.py`; do not edit by hand. Regenerate with:")
    w("")
    w("```")
    w("python -I port/tools/original_coverage.py --elf games/gangstar-wch/baselib/libsanangeles.so \\")
    w("    --functions-tsv games/gangstar-wch/config/functions.tsv --gameswf-src port/build/x64/_deps/gameswf-src")
    w("```")
    w("")
    w("This ledger accounts for every function in the original Android `libsanangeles.so` `.text` against native")
    w("Windows x86-64 coverage. Coverage evidence is a citation of an original entry address, interior address or")
    w("qualified name in native code, tests, component documents or `WORK_QUEUE.json`, classified by context. A")
    w("citation in a ledger document (including the generated `HOST_INVENTORY.md`), research/review task, pure")
    w("virtual host-interface declaration or a context stating that the behavior is unported, missing, pending,")
    w("uncomposed, outside the component or a strict stop that throws is **not** coverage. Byte counts are")
    w("original ARM/Thumb code bytes, a measure of original code volume rather than of native effort. A `ported`")
    w("family has at least 90% of its bytes in functions with implemented evidence; `partial` has any implemented")
    w("or partial evidence or a curated uncited native adaptation (named in the notes). Third-party and platform")
    w("families are classified by the native replacement the build actually uses. Implemented evidence states that")
    w("native code reproduces cited original behavior; it does not by itself establish that all callers are composed")
    w("into the running game (see `CLAUDE_HANDOFF.md`).")
    w("")
    w("## Inputs")
    w("")
    w("| Input | Value |")
    w("| --- | --- |")
    w("| ELF | `%s` sha256 `%s` |" % (os.path.basename(args.elf), info["sha256"]))
    w("| `.text` | 0x%08x, %s bytes |" % (info["text_addr"], fmt(info["text_size"])))
    w("| Attribution | %s (%s of %s unique functions matched by address) |" % (
        "`functions.tsv` from the decompilation checkout" if matched_tsv else "name heuristics only",
        fmt(matched_tsv), fmt(len(funcs))))
    w("| GameSWF fork check | %s |" % ("class/struct names from the pinned fork source" if gameswf_checked
                                      else "not performed (no `--gameswf-src`)"))
    w("| Native files scanned | %d under `port/` (excluding `build/`, `tools/`, this ledger) |" % len(files_scanned))
    w("| Citation records | %s |" % ", ".join("%s %s" % (k, fmt(v)) for k, v in sorted(cite_records.items())))
    w("")
    w("## Symbol-table reconciliation")
    w("")
    w("| Quantity | Value |")
    w("| --- | ---: |")
    w("| `STT_FUNC` symbols in `.text` (`.symtab`) | %s |" % fmt(info["raw_symbols"]))
    w("| Unique function addresses (counted below) | %s |" % fmt(len(funcs)))
    w("| Alias symbols at an already counted address | %s |" % fmt(aliases))
    w("| Zero-size function symbols | %s |" % fmt(zero))
    w("| Overlapping function ranges | %s |" % fmt(overlaps))
    w("| Sum of unique function sizes | %s bytes |" % fmt(unique_bytes))
    w("| `.text` bytes not covered by any function symbol | %s bytes |" % fmt(info["text_size"] - unique_bytes))
    w("| Families | %s |" % fmt(len(results)))
    w("")
    status_tot = collections.OrderedDict((s, [0, 0, 0]) for s in STATUS_ORDER)
    for r in results:
        t = status_tot[r["status"]]
        t[0] += 1
        t[1] += r["functions"]
        t[2] += r["bytes"]
    w("| Family status | Families | Functions | Bytes | Share |")
    w("| --- | ---: | ---: | ---: | ---: |")
    for s, (a, b, c) in status_tot.items():
        w("| %s | %s | %s | %s | %.1f%% |" % (s, fmt(a), fmt(b), fmt(c), 100.0 * c / unique_bytes))
    w("| **total** | **%s** | **%s** | **%s** | 100.0%% |" % (
        fmt(sum(v[0] for v in status_tot.values())), fmt(sum(v[1] for v in status_tot.values())),
        fmt(sum(v[2] for v in status_tot.values()))))
    w("")
    lvl_tot = collections.Counter()
    lvl_cnt = collections.Counter()
    for f in funcs:
        lvl_tot[f.level] += f.size
        lvl_cnt[f.level] += 1
    w("Function-level evidence (independent of family status):")
    w("")
    w("| Evidence | Functions | Bytes |")
    w("| --- | ---: | ---: |")
    for lvl in (4, 3, 2, 1, 0):
        w("| %s | %s | %s |" % (LEVEL_NAMES[lvl], fmt(lvl_cnt[lvl]), fmt(lvl_tot[lvl])))
    w("")
    w("## Per-subsystem summary")
    w("")
    w("Bytes by family status (a `partial` family counts all of its bytes there). `Impl%` and `Part%` are the")
    w("shares of subsystem bytes in functions with implemented or partial function-level evidence; they are the")
    w("better measure of how much original code a native implementation actually reproduces.")
    w("")
    w("| Subsystem | Families | Functions | Bytes | Ported | Partial | 3rd-party repl. | Platform repl. | Unported | Impl% | Part% |")
    w("| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |")
    subs = collections.OrderedDict()
    for r in sorted(results, key=lambda r: r["subsystem"]):
        s = subs.setdefault(r["subsystem"], collections.Counter())
        s["families"] += 1
        s["functions"] += r["functions"]
        s["bytes"] += r["bytes"]
        s[r["status"]] += r["bytes"]
        s["impl"] += r["impl"]
        s["part"] += r["partial"]
    totals = collections.Counter()
    for name, s in sorted(subs.items(), key=lambda kv: -kv[1]["bytes"]):
        totals.update(s)
        w("| %s | %s | %s | %s | %s | %s | %s | %s | %s | %.1f%% | %.1f%% |" % (
            name, fmt(s["families"]), fmt(s["functions"]), fmt(s["bytes"]), fmt(s["ported"]), fmt(s["partial"]),
            fmt(s["third-party replaced"]), fmt(s["platform replaced"]), fmt(s["unported"]),
            100.0 * s["impl"] / s["bytes"], 100.0 * s["part"] / s["bytes"]))
    s = totals
    w("| **total** | %s | %s | %s | %s | %s | %s | %s | %s | %.1f%% | %.1f%% |" % (
        fmt(s["families"]), fmt(s["functions"]), fmt(s["bytes"]), fmt(s["ported"]), fmt(s["partial"]),
        fmt(s["third-party replaced"]), fmt(s["platform replaced"]), fmt(s["unported"]),
        100.0 * s["impl"] / s["bytes"], 100.0 * s["part"] / s["bytes"]))
    w("")

    # Priority list
    w("## Prioritized unported and partial families")
    w("")
    w("Ranked by subsystem gameplay weight times original bytes lacking implemented evidence (partial evidence")
    w("counts half). Third-party, platform and stock-Irrlicht families are excluded. Entry points are Thumb")
    w("symbol addresses (bit 0 set); update/load/init-style entries first, then the largest functions.")
    w("Suggested files and dependencies are generator hints, not reservations.")
    w("")
    ranked = []
    for r in results:
        if r["status"] not in ("partial", "unported"):
            continue
        weight = PRIORITY_WEIGHT.get(r["subsystem"], 1)
        if weight == 0:
            continue
        remaining = r["bytes"] - r["impl"] - r["partial"] // 2
        ranked.append((weight * remaining, r))
    ranked.sort(key=lambda t: -t[0])
    w("| # | Family | Subsystem | Status | Funcs | Bytes | Evidence bytes | Key entry points | Suggested native files | Dependencies |")
    w("| ---: | --- | --- | --- | ---: | ---: | ---: | --- | --- | --- |")
    for n, (_score, r) in enumerate(ranked[:args.top], 1):
        files, deps = suggestion(r["family"])
        w("| %d | `%s` | %s | %s | %d | %s | %s | %s | %s | %s |" % (
            n, r["family"], r["subsystem"], r["status"], r["functions"], fmt(r["bytes"]),
            fmt(r["impl"] + r["partial"]), "<br>".join(entry_points(r["members"])), files, deps))
    w("")

    # Family ledger
    w("## Family ledger")
    w("")
    w("Every family, grouped by subsystem and ordered by bytes. `Impl/Part/Studied` are function-level evidence")
    w("bytes.")
    for name, s in sorted(subs.items(), key=lambda kv: -kv[1]["bytes"]):
        w("")
        w("### %s" % name)
        w("")
        w("| Family | Status | Funcs | Bytes | Impl | Part | Studied | Note |")
        w("| --- | --- | ---: | ---: | ---: | ---: | ---: | --- |")
        for r in sorted((r for r in results if r["subsystem"] == name), key=lambda r: (-r["bytes"], r["family"])):
            w("| `%s` | %s | %d | %s | %s | %s | %s | %s |" % (
                r["family"].replace("|", "\\|"), r["status"], r["functions"], fmt(r["bytes"]), fmt(r["impl"]),
                fmt(r["partial"]), fmt(r["studied"]), r["note"].replace("|", "\\|")))
    w("")

    # Evidence index
    w("## Function evidence index")
    w("")
    w("Original functions with implemented or partial evidence, and the native files citing them.")
    w("")
    w("| Address | Size | Function | Evidence | Cited by |")
    w("| --- | ---: | --- | --- | --- |")
    for f in funcs:
        if f.level < 3:
            continue
        origins = sorted({o for o, lvl in f.cites if lvl >= 3})
        shown = ", ".join("`%s`" % o for o in origins[:4]) + (" +%d" % (len(origins) - 4) if len(origins) > 4 else "")
        w("| 0x%08x | %d | `%s` | %s | %s |" % (f.value, f.size, f.primary.replace("|", "\\|")[:140],
                                                LEVEL_NAMES[f.level], shown))
    w("")
    with open(path, "w", encoding="utf-8", newline="\n") as handle:
        handle.write("\n".join(lines))
    return ranked


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    port = os.path.dirname(here)
    repo = os.path.dirname(port)
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--elf", default=os.path.join(repo, "games", "gangstar-wch", "baselib", "libsanangeles.so"))
    parser.add_argument("--functions-tsv", default=os.path.join(repo, "games", "gangstar-wch", "config", "functions.tsv"))
    parser.add_argument("--gameswf-src", default=os.path.join(port, "build", "x64", "_deps", "gameswf-src"))
    parser.add_argument("--port", default=port)
    parser.add_argument("--output", default=os.path.join(port, "ORIGINAL_COVERAGE.md"))
    parser.add_argument("--cxxfilt", default=None)
    parser.add_argument("--top", type=int, default=40)
    parser.add_argument("--explain", action="append", default=[],
                        help="print per-function citations for a family (repeatable); report still written")
    args = parser.parse_args()

    funcs, info = read_elf_functions(args.elf)
    demangle_all(funcs, find_cxxfilt(args.cxxfilt))
    matched = attribute(funcs, load_functions_tsv(args.functions_tsv))
    global _GAMESWF_NAMES
    _GAMESWF_NAMES = load_gameswf_names(args.gameswf_src)
    index = Index(funcs, info["text_addr"], info["text_size"])
    files_scanned, records = scan_port(args.port, index, funcs)
    results = classify(funcs, args.port)
    total = sum(r["bytes"] for r in results)
    if total != sum(f.size for f in funcs) or sum(r["functions"] for r in results) != len(funcs):
        raise SystemExit("internal reconciliation failure")
    ranked = write_report(args.output, results, funcs, info, args, files_scanned, matched, records,
                          _GAMESWF_NAMES is not None)
    for family in args.explain:
        for r in results:
            if r["family"] != family:
                continue
            print("== %s [%s] %s: %s" % (family, r["subsystem"], r["status"], r["note"]))
            for f in r["members"]:
                if f.cites:
                    print("  0x%08x %5d %-11s %s" % (f.value, f.size, LEVEL_NAMES[f.level], f.primary[:90]))
                    for origin, lvl in sorted(set(f.cites)):
                        print("        %-11s %s" % (LEVEL_NAMES[lvl], origin))
    print("functions %d bytes %d families %d -> %s" % (len(funcs), total, len(results), args.output))
    for status in STATUS_ORDER:
        print("  %-22s %10d" % (status, sum(r["bytes"] for r in results if r["status"] == status)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
