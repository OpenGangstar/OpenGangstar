# Texture load order (OG-582, OG-598)

The session numbers SMaterial texture words in the order CTextureManager::getTexture was first asked for each name
(`RetailTextureIdentities`, world_host_boundary.h; HUD.md "OG-535"): the compile stream's table first (OG-144's
first-use stand-in), then every other name in the process's texture load order (`cityTextureLoads`, bres_texture.h).
This file records where that order comes from in the original, and how the port builds it.

Listings: port/build/reviews/OG-582/arm (`llvm-objdump -d -C --mcpu=arm1136jf-s`, libsanangeles.so b322b642...).

## OG-582: the original's load order in the opening session

GS3DStuff::load 0x2dfb15 (called by GSLoading::update at 0x2e2c64), by step:

| Step | Call | Texture requests |
| --- | --- | --- |
| 3 | loadCityVisual 0x2df2e5, per cityparts.array entry | See "City parts" below. |
| 5 | loadCityGameObjects(descriptor, false) per part; SpawnPoint::CreateAllSpawnInstances | The game objects' BRES loads, in object-file order. A pooled object (flags 0x200) constructs only up to its metatype's pool size, so a pool size of 0 loads nothing (`char_abuelita.bdae`, the first shared_gameplay.gmap record). |
| 6 | constructScene(santa_monica_heightmap.bdae) | Its image table. |
| 7 | getTexture(backgroundTex), then the CustomSkyBoxSceneNode constructor | backgroundTex.tga, then ./add-sun.tga (CustomSkyBoxSceneNode.cpp). |
| 8 | sun glow setMaterialTexture(getTexture(add-glow)) | add-glow.tga. |
| 9 | the PlayerTest constructor: _SetTarget(0, false) calls Lock::getInstance | sfx_lock.bdae (lock.tga). |
| 9 | WeaponManager::init: CreateGameObjectFromMetatype per weapon; Weapon::Load and loadWeaponFlash | Gun BRES, then the muzzle flash BRES (muzzle_flash_01, muzzle_flash_front_01). |
| 9 | switchContext(Context0) calls Map::setMap(0) | ./minimap_map.bmp. |
| 11 | loadHighlights, then loadBloodObjects | Highlight pools, then blood_puddle / p_blood_00 (blood.tga). |
| 12 | BulletTraceManager (impacts: beretta_flash.bdae), then TrailMgr::Init, then Trail::Init and CreateMeshSceneNode | The trail texture. |

A BRES joins the order once. CResFileManager::get 0x2aea69 finds a file that is already loaded. Only a new CResFile
runs postLoadProcess 0x2ae0a8, and so updateExternalResources 0x2adb90 (called at 0x2ae0fe), which asks getTexture for
each image record in record order.

### City parts (step 3)

For each part, in cityparts.array order:

1. loadCityPart 0x2df1f5 constructs `WorldDescriptor+8` only (`ldr r0, [r5, #0x8]` at 0x2df222). The low-detail scene
   at +12 is read by WorldDescriptor::Read and freed by the destructor. No code constructs it. So `*_low.bdae` images
   are never asked for: low_city_01.tga and low_city_02.tga are named only by those scenes.
2. A part with no scene gets a NULL node and returns at 0x2df22e, before any getTexture: shared_gmap and
   sidemission_gmap.
3. The part's own image table.
4. constructNode 0x29692d walks the nodes depth first: a node's instances in record order, then its children (the
   recursion at 0x296a0c). Instance kinds are dispatched through the jump table at 0x40ea90 (computed from 0x296c98):
   - Kind 3 is constructGeometry(SInstanceGeometry*) 0x2966f9. A library path calls constructGeometry(lib, url)
     0x296585, which loads that BRES through CResFileManager::get(CResFile*, const char*, bool) 0x2aec91 (called at
     0x2965aa).
   - Then each material with a library path goes through getMaterial(lib, url) 0x2966b5. That calls the
     CColladaDatabase(parent, lib) constructor 0x29512d, which loads through the same get (0x295140).
   - Kind 4 lights resolve locally.
   - The OptimizeSceneNodes branch at 0x296952 (bss 0x4b645c) is never set by game code.
5. Driver getTexture("props_alpha.tga"), then ("props_alpha_01.tga") (0x2df236 on). findTexture returns names that are
   already loaded.
6. AddXRef 0x2deebd constructs each kind 3 library scene again (constructScene, CGameFactory). The libraries are
   already loaded. With the retail assets, no library references another BRES.

### The port before OG-582

loadCityAssets decoded every district's scene and then its low-detail scene, then every library. Each decode appended
its image table, so the order was:
- all seven scenes, each followed by its low scene;
- then the libraries, in district / scene / low scene node order.

Two things differed from the original:
- the low scenes' images joined the order;
- the libraries came after all the parts, not after their own part.

The second change moves only compile names or NULL names. All 35 city images that open, other than low_city_01 and
low_city_02, are compile-table names. The other 12 do not open. So only the first change reaches the numbering.

### The port since OG-582

The city's BRES decodes report nothing while loadCityAssets runs. `recordCityAssetsTextureLoads` (bres_texture.h) then
reports them in the original's order, as above (only the load order moves: cityImageOwners and the OG-583
cityBresTextureLoaded results are still recorded at decode, in decode order):
- each part's table;
- then its libraries, in constructNode order (geometry, then the materials);
- then the props_alpha requests.

Low scenes are never reported. The city's load order drops from 47 names to 45 (tests/retail_batch_grid.cpp, assets
run: "OG-582: city texture loads 45").

Every name after the compile table moves two slots down. For example, gloweffects goes from k 35 to k 33, and add-glow
from 0x0A000AC0 to 0x0A000A40.

The opening session's 277 drawAll sorts keep their order (OPENGANGSTAR_OG515_SORT_DUMP, old against new: 0 order
changes). The og515 oracle passes on the new dump. No pin moves: every pin, smoke and matrix log is unchanged.
That is expected, not missing coverage of the numbering: a texture word is only a drawAll sort key, and the frame and
draw-list digests hash the submitted draws (their order and state), never a texture word's value. So a renumbering
that keeps every sort's order keeps every digest. The numbering itself is pinned by the assets run's load-order hash
(0x6cfce4381c4f8150, the 45 names in order).

`OPENGANGSTAR_OG582_DECODE_ORDER_TEXTURE_LOADS=1` (DIAGNOSTIC ONLY, `cityOg582DecodeOrderTextureLoads`) restores the
decode order byte-identically.

The post-city order (game objects, sky, glow, lock, guns, map, blood, trail) already matched the steps above.

### Gaps (documented, not modeled)

- **Libraries loaded first through a material.** Five libraries first load through a material reference:
  jump_01_01, sign_highway_downtown, sign_highway_harbor, railroad_crossing, s_factory_05.
  - getMaterial(lib, url) does not clear CResFileManager+0x18, unlike constructGeometry(lib, url) at 0x2965ba.
  - ~CColladaDatabase 0x295fbc can therefore unload such a file straight away (0x295ff6), which releases its
    textures.
  - A later geometry load would then ask for those textures again.
  - The port reports each library once, at its first load. Every image those libraries name is a compile name or
    NULL, so the numbering does not move.
- **Path matching.** Names are image names, not the absolute paths findTexture compares (HUD.md "OG-535").

## OG-598: a later game in one process

In the original, Menus::Map::Update 0x2ebb31 calls GS3DStuff::unload at 0x2ebc2a. The game's CResFiles end there, and
~CResFile 0x2ae035 releases their textures (releaseTextures 0x2ad2fd; the chain is in port/build/reviews/OG-585). The next
game allocates new ones.

The port keeps the load order for the whole process, and this is right as it is:
- **No surface can get a wrong picture.** The number is only a sort key of drawAll. A picture is found by its file name, and
  all BRES files are in one folder, so it does not matter which one named it first.
- **Every game has the same order.** A game asks for all of its 60 textures while it loads, in the same order each time. Three
  games in one process and one in a fresh process had the same 60 names in the same order at their start and after a tour of
  the city, with the same pixels (port/build/reviews/OG-743/logs/textures598.txt).
- **Releasing the names would only move the port's order away.** backgroundTex, add-sun, add-glow and the trail texture stay
  loaded in the original, so with a release they came first in the second game. In the original the number is a heap address,
  and where the new textures land beside those four is the allocator's choice. No data says that it changes.

The functions that OG-598 had prepared for a release were never called, and OG-743 removed them.
