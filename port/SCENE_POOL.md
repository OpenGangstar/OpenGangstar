# Native SceneNodeManager scene-node pool

`RetailScenePoolManager` (`retail_scene_pool.h/.cpp`) is the canonical native
SceneNodeManager. It owns pool records and each pooled scene's construction
reference. The hierarchy edge of every pooled scene lives only in the borrowed
real `RetailActorGraph` global root. There is no second graph, entity list or
scene registry. The original static `getInstance`0x321b21 storage becomes one
host-owned manager object.

## Endpoints

| Original | Native |
| --- | --- |
| `CColladaDatabase::constructScene(name, factory)`0x297ddc | Borrowed `RetailScenePoolFactory::constructScene(name)`, returning the sole `std::shared_ptr<RetailActorScene>` construction reference |
| `ISceneNode::setVisible(false)` vtable+0x50 | `RetailActorSceneNode::setVisible(false)` on the scene root |
| device scene manager root `addChild` vtable+0x6c | `RetailActorGraph::attachActor`, which retains the graph-edge reference |
| `ISceneNode::remove` vtable+0x78 | `removeChild` on the root's current real manager, when the root is linked under that manager's root |
| `IReferenceCounted::drop` | release of the pool's construction reference |
| `ITimer::getRealTime` (device +0x38, timer +0x8) | Injected `RetailScenePoolTimer::getRealTime` |
| `LevelObject::setupSceneNode` vtable+0x8 | `RetailScenePoolOwner::setupSceneNode(poolID, scene, count, parameters)` |
| `CCustomFileSystem::getAbsolutePath` | Identity, as in the original override, which returns its input |

The timer, the Collada database/factory dispatch and LevelObject are not yet
ported owners, so they are explicit injected interfaces. A factory must return a
genuine scene or throw. A null scene, or a pool created with a null factory, is
rejected with an exception. The original default-factory path for a NULL
`CColladaFactory*` is not ported. Scene type is the existing `RetailActorScene`,
and the graph is the existing `RetailActorGraph`. Endpoints must outlive the
manager.

## Recovered policy

- Constructor0x321aa1: countdown at +1060 and interval at +1064 are both
  10000. It builds the reflected 0x04c11db7 table, so `crc` is zlib-equivalent
  CRC32.
- `update`0x321421: when interval > 0, subtracts the elapsed time and resets to
  the interval only when the result is negative. It never reclaims. There is no
  garbage scheduler. `reclaimGarbage` is explicit.
- Pool0x3218a1 fields: owned name, borrowed factory, mode, timestamp, used
  count, minimum and the node vector. `findOrCreatePool` always creates pools with
  mode 0. Node fields: free flag, scene, unmanaged parameters (NULL) and
  last-return time (0).
- Node0x321659 hides its scene, then adds it to the root. ~Node0x3215f1 removes
  the scene from its current parent (any parent: the root or a nested mount, OG-251), drops it,
  then deletes its parameters. ~Pool0x322155 deletes the
  name, then each Node in vector order. `tearDown`0x3221ad deletes the pools in
  order, clears the vector, then clears the map. The destructor0x322209 calls
  `tearDown`. `setup`0x32141d is empty.
- Partition: free prefix, used suffix.
- `grab`0x322389 takes only `nodes[0]` when it is free. It swaps that node with
  the last free node when `size - 1 > used`. It allocates a missing parameter
  array only when count != 0, and never calls setup on reuse. On exhaustion it
  constructs a scene and a Node and runs `setupUnmanaged(count)`. It calls
  `owner->setupSceneNode` for that new scene only, then appends the node. It
  returns the same scene identity with no extra reference, and writes the node's
  array to the optional out-parameter.
- `manage`0x321699 needs a valid pool and a non-null owner. A count <= 0 returns
  true unchanged. Otherwise every node lacking an array, free or used, is
  allocated and set up. `setupUnmanaged`0x321631 allocates zeros only when the
  array is NULL and count > 0. It never resizes.
- `drop`0x3219cd rejects a null scene, an invalid pool or a pool with zero used
  nodes. It scans only the used suffix, backward. On a match it marks the node
  free, reads the timer once, writes that time to the node and then the pool,
  swaps the node with the first used slot and decrements the used count. A double
  or wrong return is false. It never hides or detaches.
- `reclaimGarbage`0x3218d9 reads the timer once. A pool is considered only
  when size > minimum, its unsigned age `now - poolStamp` is over 60000 and
  `nodes[0]` is free. It walks the free prefix. A node with an unsigned age over
  60000 is deleted. Then `nodes[i] = nodes[lastFree]`,
  `nodes[lastFree] = nodes[size-1]`, the vector pops and index i is checked
  again. The walk stops at a used node or when size reaches the minimum. The used
  count is unchanged. Ages wrap as unsigned values.
- Name identity: `findOrCreatePool`0x32268d and `getPoolID(const char*)`0x322099
  hash the absolute path. `getPoolID(int)`0x321445 is a signed map lookup that
  returns -1 when absent. On a miss a pool is created, appended, then
  `map[key] = id`. An existing pool keeps its original factory. A CRC collision
  maps both names to one pool, as in the original. Names are strlen-bounded.
- `report`0x321721 reads the timer before the pool loop, even with no pools.
  Its text is byte-identical to the original puts/printf output, including the
  unsigned per-pool usage and idle division and the signed totals. The native
  method returns that text instead of writing it to stdout.

## Deliberate deviation: checked `Pool::extend`

Original `Pool::extend`0x3225bd does nothing when `requested <= minimum`. When
`requested` is at most the live size, it only stores the minimum. Otherwise it
resizes, stamps the pool with the timer and constructs Nodes from index
`minimum` (the OLD MINIMUM) up to `requested`. It then swaps the used suffix to
the end. When dynamic growth made the live size exceed the minimum, those
constructions overwrite still-live Node pointers with no remove or drop. OG-100
shows this: minimum 1, grown to 3 used, then `extend(4)` produces
`[9 free, 4 used, 7 free, 8 free]` with used = 3. Live scenes 5 and 6 are lost
and leaked.

The native port does not reproduce that ownership corruption. It constructs only
from the old live size up to `requested`. It then sets minimum = `requested` and
runs the original used-suffix swap loop. Each new scene is constructed before
the pool is changed, so a failed construction leaves the pool unchanged. The
timer read still comes before the constructions. When the live size equals the
minimum, which covers every preallocation without prior dynamic growth, the
result is identical to the original. The test checks the OG-100 case: it yields
`[7 free, 4, 5, 6 used]`, keeps scenes 5 and 6 attached and returnable, and
records the original lost set {5, 6}.

## Native exception domain

Exceptions raised by factory, owner or graph endpoints propagate. A failed new
grab leaves the pool unchanged. Reentrant graph mutation during frame dispatch
is rejected by `RetailActorGraph`. A Node destructor reached during such
dispatch therefore terminates. The pool has no legacy invalid-pointer or
allocation-failure parity.

## Verification

`tests/retail_scene_pool.cpp` encodes every row of OG-100
`policy-results.json` as literal expectations: used count, minimum, pool stamp,
per-node scene identity, free flag, parameters, parameter0 and stamp, events
and countdown. The final extend row is replaced by its adapted expectation.
The test records timer, construct, setup and drop (actual scene destruction)
events as they occur. Hide and attach are checked against real scene and graph
state before the next construction or the owner setup. Remove is checked
against the real root's children. The test also covers the free-prefix extend
adaptation, the reclaim deletion swap order, unsigned wraparound, a used first
entry blocking reclaim, invalid ids, null and wrong returns, `manage`
semantics, the CRC32 values of the OG-100 names, both `getPoolID` overloads,
report text and teardown order.

## Limits

The native Collada database cache, the default factory, the device timer and
LevelObject owners remain host prerequisites. They are injected, not simulated.
No caller in the port uses the pool yet. Integration into Character, NPC,
Vehicle and Item spawning is separate work. Nothing in the original schedules
`reclaimGarbage` from `update`, and no caller is invented here.
