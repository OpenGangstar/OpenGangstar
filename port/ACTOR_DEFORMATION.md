# Loaded DefaultFactory deformation composition

`RetailActorScene(loadedResource)` constructs the actual ordinary, morph and
skin resource chain. `RetailActorDeformationPipeline::create(scene)` composes
their existing software process owners in dependency order. This is the
DefaultFactory deferred CPU path, independently checked with all 21 supplied
nested vehicle resources and both Player scenes. The production vehicle
CarFactory eager/damage-gate path is described separately below. Neither is
a renderer/frame scheduler.

## Identity and canonical storage

The caller supplies one `RetailActorLoadedResource` for a genuine physical
load. Fresh actors reuse that handle. Each factory call still creates fresh
mutable resource, material, cache and palette identities. Ordinary resources
retain the load's exact current position/normal alias; the pipeline never copies
full meshes or substitutes immutable bind-pose streams. Separate physical loads
remain separate even when their immutable source metadata is shared.

Skin's `baseMesh()` is its actual immediate source, which may be ordinary or
morph. Morph owns its actual ordinary base and ordered ordinary targets.
`sourceMaterial` and its box alias the actual base, not a flattened mesh-name
lookup. Each morph has one `RetailMorphState`, retained intrinsically by Scene
and shared with the process; process release or recreation does not reset its
weights/base entry. The state's catalogue alias retains only immutable decoded
source, never the live Scene. Its index is the native decoded morph-catalogue
index, not a claimed raw global SController index.

The typed morph process overload verifies the exact Scene, immediate base,
ordered target resource addresses and canonical state before using the existing
arithmetic core. Skin verifies that same Scene and its exact immediate base.
Loaded ordinary sources must supply their exact canonical stream alias. Equal
UIDs, mesh values, shared geometry metadata and a foreign physical load do not
establish these bindings.

Only actual ordinary dependencies of owned skins/morphs are accepted as actor
process sources and protected against extraction. A movable ordinary shadow
cannot impersonate a dependency even if it shares the same geometry and loaded
arrays. Its own intrinsic stream alias nevertheless survives legitimate shadow
extraction and actor destruction without retaining the old actor. Existing
bound-Pose shadow transfer rules are unchanged.

## Process ownership and lifetime

The pipeline retains Scene and builds one process per actual resource address.
It exposes borrowed references, not escaping process shared pointers. Scene
holds only a weak association with its active pipeline: repeated `create` calls
return that active owner, and dropping it permits later reconstruction using
the same canonical Scene state. There is no Scene/process ownership cycle.

A retained output view has the existing independent allocation/Scene lifetime;
it can survive process release and pipeline destruction. Borrowed process
references cannot. The legacy low-level factories remain available for explicit
controls and require their caller to preserve one active mutable process owner
per resource. The pipeline's weak association is not a registry policing those
independent APIs. Concurrent mutation requires caller synchronization.

## Literal deferred behavior

Each process is prepared through its genuine dependency chain; the pipeline
does not additionally prepare every map entry. This preserves the original
source-first ordering and the distinction between registration and draw steps.

* Disabling skin before its deferred morph allocates leaves skin descriptors
  absent. A later draw computes the morph and arms skin's source-release flag,
  but does not refresh the disabled skin descriptors.
* Repeating the disabled setter copies the source's now-current descriptors.
  Repeating the same boolean is therefore an observable operation.
* Disabling with skin output already present preserves that own output.
* Release honors the pending source obligation first, temporarily enables and
  clears disabled skin output, then restores disabled state.
* Step 2 does not arm the step-1 source-release obligation; releasing skin can
  leave morph output present until explicit morph release.

The existing morph loop preserves its original source-entry-zero quirk and
current target lookup, including live loaded target mutations. No duplicate
kernel, weight policy, decoder, palette or clock is introduced.

## Source evidence and validation

Reference `libsanangeles.so` SHA256:
`b322b642d365a34c48e140234b7ef4efd965d1e81acd2b95d9034e2f4386ea8a`.
Default morph creation `0x29d27d` supplies defer=true/NULL driver; the distinct
CarFactory path is `0x3092b5`. Scene construction `0x296dc1` performs authored
visual construction and finalizes through `0x293da9`. Geometry/skin creation
allocates fresh resources (`0x29d2a5`, `0x29d061`); loaded descriptors retain
source arrays (`0x2a18e8..0x2a1942`). Existing software operations are documented
in DEFORMATION.md: morph/skin preparation `0x2a58f5`/`0x2b1195`, toggle
`0x2b1111`, release `0x2a536d`/`0x2b1099`, and kernels
`0x2a56e5`/`0x2b1c6d`.

Independent original execution covers all 21 nested factories with two fresh
instances per load. A separate 23-scene probe checks completed factories have
empty ordinary/bound animator lists even where a global animation library is
present. Native actual-asset tests construct all 23 loaded scenes and compare
all immediate dependency, material/box alias, storage and palette identities.
Four scenarios per vehicle compare 378 original descriptor phases and 742,608
used stream component words plus 378 runtime base-entry words bit for bit in
both Release and Debug. The fourth scenario seeds source entry99, mutates a
current loaded target and changes live weights before re-preparing.

Original reference probes execute real factory/finalizer, process preparation,
toggle/release and CPU kernels with an isolated CommonGL software receiver and
native-import hooks. Pointer values are compared as presence/alias relations,
not as matching allocation addresses. This is no GPU/device or allocator
teardown parity claim. Native tests separately cover foreign-load/instance and
target-order rejection, weak pipeline reuse/recreation, retained views and
extracted shadow storage lifetime. Full Release/Debug builds and all 51 CTests
pass at the submission baseline. No gameplay progression was used.

## CarFactory production composition

`RetailActorDeformationPipeline::create(scene, RetailColladaFactory::carFactory)`
composes the factory that `Vehicle::Load` 0x30ff41 passes to
`LevelObject::Load`: `CCarFactory::getInstance` 0x3081b5, a guarded static
singleton with no state beyond its vtable (destructors 0x30b601/0x30b5b1 only
restore vtables). Every serialized tag3 record is a Vehicle, so all 44 vehicle
metatypes and 21 placed district vehicles select CarFactory; together they
reference exactly the 21 supplied `car_*.bdae` body models. NPC, Weapon,
Transformation, Rocket, SceneCamera, Item and generic LevelObject loads pass
CGameFactory; vehicle lights, cop lights and smoke/fire pools also use
CGameFactory, door animators use DefaultFactory. OG-402: CGameFactory (vtable
0x4a8ae8) keeps CColladaFactory's createSkin / createSkinNode / createMorph, so
its scenes (and PlayerTest::switchContext 0x301cc0's DefaultFactory scene)
compose `RetailColladaFactory::defaultFactory` (world_session.cpp,
world_host_player_context.cpp), unregistered. Only three CarFactory slots differ from CColladaFactory: createMorph,
createNode and createSkinNode; createSkin 0x29d061 is inherited, so the skin
process remains deferred and unchanged.

`createMorph` 0x3092b5 builds `CCarMorphingMesh`: the base constructor with
defer=false, so the persistent stream-mask output is allocated at
construction and byte36 is set, then byte88 (`prepareBuffer`) is stored as
one. Native `RetailDeformationMesh::carMorph` is the same verified constructed
morph binding with that eager allocation plus the gate; it reuses the Scene's
sole `RetailMorphState` and the existing kernel. `onPrepare` 0x309339 returns
16 with no base call while byte88 is clear; otherwise it runs the base step
and clears byte88 whatever flags it returned. Consequently registration step0
reuses the exact persistent output and recomputes the morph (4), while a draw
step1 hits the base type0-with-persistent branch (16) and consumes the gate
without computing. A first draw before registration therefore consumes the
initial gate and the skin reads persistent storage no kernel has written yet;
that value is not claimed. The skin's step1 source obligation is never armed,
so releasing the skin leaves the eager morph output present. Explicit
transient release of the persistent morph output remains rejected.

`Vehicle::grabSceneNode`/`setupSceneNode` take `repairVisualState` from the
root record; original execution proves it is this same CCarMorphingMesh for
all 21 vehicles. Its +60 entry array words +12/+20 are authored targets 1 and
2 by position (names and order vary: cooper_green, fordvan, lincoln and taxi
author a back-named mesh first; ford150, limo and viper use other mesh names),
and +88 is the gate. `storeCarDamageWeight` implements only the store shared by
collision 0x313385, explode 0x3130a1 and repair 0x30b9a5 (collision and repair
windows executed; explode from matched source): an unequal `__aeabi_fcmpeq` result stores
the runtime weight and arms byte88, so NaN always stores and -0 never replaces
+0. Each caller's add, `> 1` clamp or zero value, front/back dot selection,
health and texture effects belong to `RetailVehicle` (VEHICLE.md).

CarFactory must be the Scene's first composition, it rejects a different
active factory and, once released, the Scene rejects every later composition:
the original builds eager state once per construction, so recreating it would
be fabricated. The association slot holds a never-expiring released marker for
that purpose; there is still no Scene/process ownership cycle.

`createNode` 0x30a6a1 builds `CustomBillboardSceneNode` when the node property
`billboard` parses as1, otherwise the same CSceneNode as DefaultFactory
(executed node vtables match for every other node in all 21 vehicles). No
retail vehicle contains any spelling of `billboard`; the billboard node is not
implemented, so a CarFactory composition rejects any node property naming it.
`createSkinNode` 0x309359 builds `CustomSkinnedMeshSceneNode` (both skin nodes
of every vehicle). It overrides only getBoundingBox 0x307b01, which returns the
skin's immediate source mesh box instead of the skin's lazy palette box, and
getTransformedBoundingBox 0x307fc5, which copies that box to node+212 and
transforms it by the absolute matrix (0x243cad). A successful CarFactory
composition records `RetailActorSkinNodeVariant::carCustomSkinned` on the
Scene and each skin node (`RetailActorScene::useCarSkinNodes`); DefaultFactory
Scenes keep `colladaSkinned`. The getters themselves live in
`RetailActorSceneNode`; see ACTOR_SCENE.md. The variant is recorded only after
the pipeline is constructed, stays after release (the original node class
never changes), and the composition is rejected if a Default skin-node getter
result was already observed on that Scene. The root finalizer is unaffected
because CSceneNode aggregation skips skin-tag children.

Independent original execution of the actual Custom getters through their
vtable slots 48/52 on all 21 CarFactory scenes (both skin nodes each: 21
through the CCarMorphingMesh, 21 direct) covers seven phases: constructed,
stale skin position, skin update, root scale/rotation/update, the skin's own
lazy palette getter 0x2b23b9, stale ancestor positions and root update. Each
snapshot calls getBoundingBox once and getTransformedBoundingBox twice and
compares returned box identity (terminal ordinary box, node storage),
flags before/between/after, skin dirty and cached skin box, local,
transformed, repeat and storage box bits and the absolute matrix: 294
snapshots and 14,994 state/float words match bit for bit in Release and
Debug. Reproduction: `port/build/reviews/OG-134/` (`OG-134-skin-bounds.py`,
`OG-134-compare.py`), native `retail_car_factory_test --assets` `carbounds`
lines.

Independent original execution constructs each vehicle through the database
with its factory pointer set to the real singleton, finalizes it, then runs
real skin preparation 0x2b1195, toggle 0x2b1111, release 0x2b1099 and the
literal collision (0x3134c0/0x31385c..0x3134f2) and repair (0x30ba30..0x30ba68)
instruction windows on the constructed objects. Four scenarios per vehicle
(registration/draw, draw-first, damage/clamp/unchanged/repair, disabled skin)
compare 777 phases, 2,970,432 used stream component words and 2,331 runtime
weight words bit for bit, plus skin/morph/target identities and order. Stream
values are compared only after a kernel wrote them. Reproduction is under
`port/build/reviews/OG-107/` (`OG-107-car-descriptors.py`, `OG-107-compare.py`);
native `retail_car_factory_test --assets <extracted gangstar>` prints the
matching dumps and enumerates the vehicle records with the existing decoders.

## Supported boundary

The metadata-only Scene constructor retains its conservative morph and global
animation-library rejection. Explicit loaded scenes permit unattached global
definitions but reject authored instance kinds outside 2/3/4, external
references, alternate selectors and genuinely resolved lights. No automatic
animator attachment is inferred from a library's presence. Existing actual
bound-Pose transfer safeguards remain active.

Default and CarFactory loaded software process composition are implemented
here, including CarFactory skin-node bounds. The Vehicle damage
arithmetic/controller, the CustomBillboardSceneNode, CGameFactory, general attached animator update, hardware
batch deformation, GPU upload/draw and outer vehicle/actor scheduling are other components (DEFORMATION.md, VEHICLE.md, SCENE_MANAGER.md, WORLD_UPDATE.md). The caller must supply the genuine loaded handle
and use the existing graph/pose/material owners; this module does not fabricate
those systems or claim a complete vehicle controller.
