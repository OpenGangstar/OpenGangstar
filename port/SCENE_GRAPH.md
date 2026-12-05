# Scene-node edges (OG-244)

`RetailActorGraph` (retail_actor_graph.h) is the single owner of every scene-node edge: the
global root's children and, since OG-244, nested edges, where a whole scene sits under a node of
another scene. Examples are the muzzle flash under a gun's `flash_dummy_gun-node`, a gun under a
character's `r_h_weapon-node`, and the blood puddle under a Character's root. There is no second
registry and no parallel tree. The hierarchy is the nodes' own `childNodes` / `parentNode`. The
reference that the original's Children entry holds is stored on the child node.

## Ownership

Original `ISceneNode::addChild` grabs the child, and its parent's Children list holds that
reference. The native equivalent is the child's `edgeActor` (a whole `RetailActorScene`) or
`edgeSubtree` (a moved `RetailActorSubtree`, such as a registered shadow), on any parent.
`RetailActorGraph::retain` and `edgeReference` return that reference. `RetailActorGraph::reference`
wraps a caller-held scene (a host's construction) so that it can be added.

Authored nodes (the nodes a scene's construction made) carry no edge reference, because their
scene's vectors own them. Reparenting an authored node, or dropping one through `removeChild` /
`removeAll`, would free or move a node that the vectors still own. Both are refused before any
change.

A dying scene releases the nested children of its own nodes first. `~ISceneNode` 0x274814 starts
with `removeAll` 0x273b4d (call at 0x274834). Each released child's Parent, SceneManager and grab
are cleared, which may destroy that child. The node's manager is then notified, as `removeAll`
does unconditionally (0x273bb4), for every node of the dying scene that still has a manager. A
removed scene root's manager is cleared by `removeChild`, but its descendants keep theirs, so a
scene that dies after its removal (for example at a host's last construction `drop`) marks the
manager's hierarchy dirty, as in the original. This runs while every node of the dying scene still
exists (`RetailActorScene` / `RetailActorSubtree` destructors,
`RetailActorGraph::releaseForeignChildren`).

## Operations (any parent: the global root or a scene node)

* `addChild(parent, reference)`, `ISceneNode::addChild` 0x273479:
  * A NULL child (0x273480) or the parent itself (0x273484) changes nothing.
  * Otherwise: grab; `child->remove()` (vt+0x78, 0x27349c); append at the Children tail
    (0x2734a2..0x2734cc); `setParent` 0x273415 (Parent +0xec, flag 0x80 in +0x128, and
    `setSceneManager` 0x2727c9 from the parent when the managers differ); the parent's manager
    (+0x118) vt+0xc0 (0x2734e6); then child vt+0x100 `notifyVisibilityChanged` 0x2730d1 with the
    parent's `isVisible` (+0x12c, 0x273502).
  * A cycle is refused before any change. The original does not test for one.
* `removeChild(parent, child)`, 0x2731f5: a non-child returns false with no drop and no
  notification. A found child has its Parent and SceneManager cleared (only the child itself; the
  descendants keep theirs, 0x27321c..0x273226), its grab dropped (0x273238), the entry erased, and
  the parent's manager notified.
* `removeAll(parent)`, 0x273b4d: each entry in list order has its Parent and SceneManager cleared
  and is dropped (0x273b5a..0x273b7e). The list is then freed, and the manager is notified even for
  an empty list (0x273bb4).
* `remove(node)`, 0x2728fd: `if (Parent) Parent->removeChild(this)`.
* The root-only forms (`addChild(node)`, `addChild(reference)`, `removeChild(node)`,
  `attachActor`, `registerShadow`, `releaseActor`) are these operations with parent = `root()`.

## Transforms, visibility and traversal

There is no separate propagation step. The nodes' existing original functions follow the parent
pointer and child list:

* `updateAbsolutePosition` 0x273141: the parent's flag 0x40 or the node's own 0xbf flags. The
  result is the parent's AbsoluteTransformation `mult34` 0x272c0d the relative transform.
* OnAnimate 0x273335 skips an invisible node and its subtree. For a visible node it runs the
  animators, `updateAbsolutePosition(false)`, the children, then clears 0x40.
* `setVisible` 0x27305d / `notifyVisibilityChanged` 0x2730d1 propagate `isVisible` = local and
  inherited.
* `addChild` stores a new inherited value. Removal leaves the stale inherited value, as the
  original does.

`collectAllNodes` and `retailActorSceneDrawList` collect nested subtrees in preorder, as the
original manager does. `findUid` (`getSceneNodeFromUID` 0x273021) also searches nested subtrees.
A nested skin node needs its own scene's deformation pipeline, so a parent scene's draw call
throws for it.

## Verification

`retail_scene_graph` (tests/retail_scene_graph.cpp) replays `tests/retail_scene_graph_original.inc`.
The harness that generates it is `og244_oracle.py` in port/build/reviews/OG-244. It runs the
original edge, transform, visibility, OnAnimate, drop and list-erase functions unmodified under
unicorn, on nine nodes:

* the manager's root;
* three scene roots;
* their visual-scene `CSceneNode`s;
* two authored nodes.

There are 46 rows of 161 words. Rows 0..12 are the scenes' construction. The remaining 33
operations are compared word for word: result, manager notification, destructions, and for each
node its parent, ordered children, reference count, manager, flags & 0xc0, the three visibility
bytes and absolute [0], [12..14]. They cover:

* a root edge, a nested edge and a two-level nested edge, with the manager inherited;
* creator drops (the edge keeps the scene);
* recursive absolute updates through the chain;
* hiding and showing a nested parent;
* OnAnimate with an invisible and a visible parent, after a position change;
* reparenting between nested and root parents, with visibility re-inherited;
* re-adding (moves to the end), NULL and self adds;
* a non-child `removeChild`;
* `remove` of a last reference (destroyed);
* `removeAll` with a child (destroyed) and empty (still notifies);
* `remove` of a root edge and of a parentless node.

Native contracts in the same test cover the dying parent's `removeAll`, `lateFrame` through a
nested edge, and the refusals.

Production users:

* `RetailWorldWeaponHost::addChild` / `removeAll` / `remove` / `addToRoot` (K14, OG-210):
  `Weapon::loadWeaponFlash`, `WeaponManager::setWeapon` / `swapWeapon`.
* `RetailWorldNpcHost::showBloodPuddle` (K17, OG-194).
* `RetailWorldVehicleScene::addPooledChild` (K08, OG-248): `Vehicle::grabSceneNode`'s mount
  `addChild` of the pooled smoke / fire / light / siren scenes.
* `RetailScenePoolManager::Node::~Node` (OG-251): `SceneNodeManager::Node::~Node` 0x3215f1 calls
  `remove` (vt+0x78, 0x321604) on any parent before its construction `drop`, so a pooled scene
  still under a K08 mount or a K17 Character scene leaves that nested edge when `reclaimGarbage`
  or pool teardown deletes its Node. Before OG-251 only a global-root parent was removed.

Still unported:

* Authored-node reparenting or drops.
* The K03 highlight `removeChild` host (no producer, no graph).
* Nested skin-node drawing through a parent scene's draw list.
