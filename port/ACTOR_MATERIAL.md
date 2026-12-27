# Live actor material ownership

The default actor factory now constructs real root-local prepared material
owners and ordered node references. `RetailActorMaterial::current()` returns
the live CityMaterial in the format used by the verified064 rendering equations;
`state()` aliases that same object's RetailMaterialState for063 mutations.
There is one mutable scalar state per prepared owner, with no render snapshot
or second mutation implementation.

Original reference ELF SHA256:
`b322b642d365a34c48e140234b7ef4efd965d1e81acd2b95d9034e2f4386ea8a`.

## Indexed source and root-local identity

`CityScene::materialCatalog` preserves literal source material order, including
duplicate and case-colliding UIDs. The existing renderer `materials` map retains
its compatible first-name entry. `MaterialRef::sourceIndex` preserves original
SInstanceMaterial+8; unknown hand-built metadata is distinct from authored0.
The authoritative reader supplies the index, and the actor never infers it
from a URL, buffer symbol or material name.

Original constructGeometry(instance)0x2966f9 selects a local material by that
index, or enters its external-database branch. Controller binding0x2964c9 uses
the local index even if unused path/name fields disagree. The native ordinary
external-material branch rejects until its actual database owner is supplied;
the controller keeps its source-backed local-index semantics. Existing external
geometry/controller factory restrictions remain unchanged.

After resolving the indexed source record, original prepareMaterial0x2a2cb1
uses IRootSceneNode::hasLibraryMaterial0x2a2971 and addLibraryMaterial0x2a2995.
The first case-sensitive C-string UID in that root's ordered library wins.
Construction order controls first use; the source catalog/map order does not
replace it. Each live mesh node retains its actual ordered shared owners.
Repeated source UIDs may consequently alias between buffers, different fresh
geometry resources, and multiple nodes. Different actor roots retain separate
mutable material libraries even when sharing immutable decoded source.

The native owner retains immutable source and its exact initial source index,
never ActorScene. Scene nodes expose `materialCount()` and `materialOwner(i)`.
A retained shared owner is the actual live identity, not a copied scalar. Its
index remains that of the first selected source record when later indexed
records with the same UID reuse it. Missing/out-of-range indices and missing
catalog entries reject; there is no white-material or name-lookup fallback.

## Source buffers have a different material

Each fresh ordinary runtime mesh owns one independent embedded source-buffer
RetailMaterialState per geometry buffer. Original CColladaMeshBuffer C1
0x2a17b1 calls SMaterial constructor0x20e7ed on buffer+12. Its defaults are
word0=1, flags40=0x387, ambient/specular/current=0xffffffff, emissive=0 and
dirtyFlags=0xfc. These are the source-buffer constructor's real values, not
prepared CityMaterial values. In supplied shadows, prepared flags0x187 differ
from source flags0x387; body prepared colors also differ.

`RetailActorSceneMesh::sourceMaterial(i)` returns that actual embedded state.
Skin access delegates to the identical base-buffer address, matching borrowed
proxy material references. Node scalar changes leave those source states
untouched. References remain borrowed from the actual runtime mesh; retaining
ActorScene alone does not lease a mesh moved out by068. General movable-mesh
borrowing requires a separate genuine lifetime mechanism. The074 scene binding
is restricted to owned live skin bases until that mechanism exists.

## Exact mutation traversal and graph lifetime

GS3DStuff::SetColor0x2ded05 recognizes only ordinary0x6d656164 and
skin0x73656164 nodes. It changes only material0 and stops there; other node
types recurse in child order. SetAlpha0x2df34d uses the same node distinction,
with only selector0 changing the current alpha byte. The native alpha input
narrows through063 to the original unsigned-char domain.

SetMaterialFlag0x2dc0ed follows a different rule: it changes every own material
in index order through ISceneNode::setMaterialFlag0x273d95, then always visits
children. Material-bearing ordinary nodes with a different runtime type still
participate in flags even though color/alpha skip their own material. Shared
identities can receive repeated calls; no identity deduplication is introduced.
The three native recursion functions invoke the existing063 leaves.

Node material references move with the actual068 shadow subtree. They do not
retain a dead actor through a root-library backlink. If another alias remains
under the actor, actor-only traversal can still change a detached shadow via
the shared material. After those aliases are removed, traversal no longer
reaches it. Final actor teardown releases its node/library references while a
pooled shadow keeps its material; final shadow removal releases the owner.
Source-buffer storage remains on its fresh mesh and is not merged with this
prepared-material ownership.

## Texture layers (OG-273)

`RetailActorMaterial::setTexture(i, texture)` is SMaterial::setTexture0x21d7e5
on the material's SMaterial (CMaterial+0x20): i>3 changes nothing, an equal
TextureLayer[i].Texture word (SMaterial+8+8*i) changes nothing, otherwise the
dirty word+0x58 gets bit1 and the word is stored (the driver keeps the
texture). Its first caller is Vehicle::repair0x30b9a5 / Update0x313b01's
`+416->getMaterial(0).setTexture(0, +408/+412)` (K09 setBodyTexture). The
stored identity is a video driver ITexture (RetailVehicleHost::texture).

Initial layer words: a layer the decoded material leaves unbound (layer 0
without current().texture, layer i > 0 without a non-empty
additionalTextures[i - 1]) is NULL, so a NULL store there changes nothing.
Checked domain: a bound layer setTexture has not written is the decoded image,
whose driver ITexture identity is not modelled (actor images are not
CTextureManager entries), so the first store to a bound layer always differs
(the original compares it with the decoded image's ITexture, SImage+0x10).
The store stays, layer 0 included: see "OG-599" below.

OG-536: `SessionFrameRenderer` draws the stored word of layer 0. All 17 material
renderers of the original (the 15 of CCommonGLMaterialRenderer, the game's
VERTEX_COLOR_ALPHA and GameSWF's) pass a layer's stored word to setTexture 0x2c6df5, SOLID at
0x2cbebe. The only stores on an actor's material are the three of Vehicle
(repair, Update, explode), all on layer 0 and all from +408 / +412. The other
callers of setMaterialTexture 0x272929 are the sky box, the sun's glow and the
trail (CSceneNodeAnimatorTexture 0x287c9d is Irrlicht's own), whose nodes are
not actors. Nothing stores layer 1 to 3 of an actor.

## OG-599: a layer-0 store stays (CMaterial::get does not re-bind)

The sorts' word image (`retailActorMaterialWords`) reads a setTexture store on
every layer. Before OG-599 it re-bound layer 0 of a material with a decoded
layer-0 image to that image whatever was stored, on the claim that
CMaterial::get 0x2a2625 re-syncs layer 0 from the effect image before every
registration. With the supplied data it never does:

- get loads the effect image +0x18 (0x2a2628) and returns at 0x2a2630 (`beq
  0x2a266a`) when it is NULL. Only past that does it compare the image's
  ITexture (+0x18 -> +0x18) with the layer-0 word +0x28 (0x2a2636), set +0x78
  bit 1 (0x2a263a..0x2a2640) and store (0x2a2668).
- prepareMaterial 0x2a0905 stores NULL in +0x18 (0x2a0942) and a non-NULL
  value only from getLibraryImage behind `SImage+0xc == 1` (0x2a0db0..0x2a0dc2).
  The ctor stores NULL (0x29d2ee). No SImage record of the supplied 359 BRES
  files has +0xc == 1 (OG-585: 730 images, 0 nonzero).
- So layer 0 is prepareMaterial's setTexture(0, SImage+0x10) (0x2a0984 /
  0x2a0d26), until Vehicle::repair / Update's
  `getMaterial(0).setTexture(0, +408 / +412)` replaces it. SMaterial::setTexture
  0x21d7e5 sets +0x58 bit 1 (0x21d7fe..0x21d804) only when the word changes
  (`cmp` 0x21d7fa, `beq` 0x21d7fc).

A damaged car body therefore sorts with car_texture_damage's identity, and a
repaired one with the repair texture's (`og599BodyStore`,
tests/retail_actor_material.cpp). A decoded layer 0 whose identity is not NULL
still adds dirty bit 1 to the image: prepareMaterial's setTexture over the
ctor's NULL word.

**Bit 1 on every sort.** The port rebuilds the image for every sort from live
state whose dirty bits are never cleared, so the image carries bit 1 each time.
The original's first `updateHashValue` 0x20e879 clears bits 0..2 (`bics`
0x20e94c, `str` 0x20e94e), and with the supplied data only a later setTexture
that changes a word sets bit 1 again. This is harmless. With bit 1 set,
updateHashValue recomputes the texture hash (0x20e8b0..0x20e8f0) from the four
layer words alone (+8, +0x10, +0x18, +0x20). The original's cached hash is that
same function of the same words, because every word change since its last
recompute set bit 1 (an unchanged store changes no word).

**Remaining edge.** A NULL store over a bound layer whose image is NULL (it did
not open or decode) sets bit 1 in `RetailActorMaterial::setTexture`, which
does not know the decoded image's identity. The original's compare finds
NULL == NULL and sets nothing, so its hash keeps the ctor's texture bits (word0
1) where the port's image hashes four NULL words. The only caller is the
Vehicle body store, whose ./car_texture.tga and ./car_texture_damage.tga both
exist in the supplied data, so it never stores NULL and no run reaches the edge.

## Checked input domain and remaining hosts

The original allocates one raw binding slot per actual buffer, then writes the
authored binding count. A missing entry can retain uninitialized allocator
bytes; an extra entry can store beyond capacity. Native construction checks
binding count equals buffer count before indexing. All4,235 resolved mesh
instances across the supplied359 libraries satisfy equality, with counts1..11.
The other10 kind1 splines have no mesh. Original adversarial execution with
poisoned allocation proves the missing-slot and extra-store cases. This is an
explicit native safety boundary, not parity with legacy undefined memory use.

This supplies genuine static prepared material ownership and scalar mutation,
not the complete Character animation/material/render host. Original CMaterial
get0x2a2625 can also observe dynamic CImage texture replacement and adjust
texture refs/dirty state; that image owner path is not represented by current().
General reprepare/read-only-material rendering, external material databases,
texture/driver ownership, renderer submission/culling and full world scheduling
remain separate. No empty image callback or fabricated renderer multiplier is
added. Existing055 skin-cache and077/078 scene behavior are preserved.

Validation covers real Player/jail factory materials, root-local sharing,
indexed duplicate/case controls, source/proxy material separation, detached
shadow destruction, literal LevelObject/Character mutation sequences, all359
raw catalogues and1366 original prepared material states. Release/Debug results,
original instruction-window boundaries and exact artifact hashes are recorded
in the ignored OG079 submission report. No manual gameplay is required.
