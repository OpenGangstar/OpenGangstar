# MeshCollision and the detailed CastRay mesh test

OG-352 ports the original `MeshCollision` family (`MeshCollision.cpp`) and connects it to
`LevelObject::CastRay` 0x3179d5. Before this change, the detailed mode stopped with a
`std::logic_error`. Source: `retail_mesh_collision.{h,cpp}`. Test:
`tests/retail_mesh_collision.cpp`, with original rows in `tests/retail_mesh_collision_original.inc`.

| Original | Native |
| --- | --- |
| `MeshCollision::MeshCollision(const IMesh*, const ISceneNode*)` 0x318eed | `RetailMeshCollision` constructor |
| `MeshCollision::checkCollision(const triangle3d&, const line3d&) const` 0x318f01 | `RetailMeshCollision::checkCollision` |
| `MeshCollision::isRayCollideMesh(const line3d&) const` 0x319119 | `RetailMeshCollision::isRayCollideMesh` |
| `CMatrix4<float>::getInverse(CMatrix4&) const` 0x1c8fcd | `retailMatrixInverse` |
| `triangle3d<float>::getIntersectionWithLine` 0x28057d | `retailTriangleIntersectionWithLine` (retail_raycast.h, sharing the existing OG-271 leaves) |
| CastRay 0x317c6e..0x317f4a: `getType` vt+0xd4 mesh selection | `retailActorNodeCastRayMesh`, `RetailPhysicsNodeReads::castRayDetailedMesh` |

## Original behaviour (llvm-objdump --mcpu=arm1136jf-s)

- The object is 48 bytes: +0 node, +4 mesh, +8..+0x1c the local segment box (lowerX, upperX,
  lowerY, upperY, lowerZ, upperZ), +0x20 squared length and +0x24 direction. The constructor zeroes
  only the direction. `checkCollision` before any `isRayCollideMesh` reads uninitialized words, so
  natively it throws.
- `isRayCollideMesh` sets up an identity `CMatrix4`, which has its +0x40 definitelyIdentity byte
  set. It then calls `getInverse` on the node's `getAbsoluteTransformation` (vt+0x38) and ignores the
  result, so a singular matrix leaves the identity in place. It transforms both ends with inlined
  `transformVect` (`((x*M0 + y*M4) + z*M8) + M12`). For each axis the box is `a < b ? a : b` and
  `a < b ? b : a`. The direction is `normalize(end - start)` (0x20a2d1), and the length is
  `((dx*dx + dy*dy) + dz*dz)` of `start - end`.
- For each buffer, the code reads `getIndexCount` (vt+0x3c), `getIndices` (vt+0x34) and
  `getVertexType` (vt+0x18), in that order.
  - Vertex type 3 reads `getVertices()` (vt+0x1c) and then tries the float position accessor
    0x1c7d20 (non-NULL pointer, type 6). If that fails, it tries the short accessor 0x1c7e48 (type
    2: `(float)s * scale + bias`, with scale at +0x78 and bias at +0x84). If both fail, it skips the
    buffer.
  - Other vertex types call `getPosition` (vt+0x4c).
  - Triangles are `(i + 2, i + 1, i)`, read in that order. The loop runs while
    `i != ((count - 1) / 3 + 1) * 3` and is skipped when the count is 0. For a count that is not a
    multiple of 3, the original reads past the index list. Natively, that read and an index past the
    vertex data throw `std::out_of_range`.
- `checkCollision` rejects the triangle when all three points lie below `lower` on one axis, or all
  three lie above `upper`. It checks X, Y and Z in turn, lower first. Otherwise it calls
  `getIntersectionWithLine(line.start, direction, out = 0)`, and accepts when both
  `|out - start|^2 < length` and `|out - end|^2 < length`.
- `getInverse`: when the +0x40 byte is set, it copies all 0x41 bytes and returns true. Otherwise it
  computes twelve 2x2 minors, then the determinant. When `(det & 0x7fffffff) <= 1e-6f`
  (`__aeabi_fcmple`), it returns false and leaves `out` untouched; a NaN determinant goes on to the
  next step. Each unscaled cofactor is multiplied by `1.0f / det`. A symbolic unicorn trace recovered
  the exact expression order (`og352_oracle.py` sibling `trace_inverse.py`).

## CastRay selection

In detailed mode, a body node whose owner category is not 5 calls `castRayDetailedMesh(start, start +
direction)` on its `RetailPhysicsNodeReads` in place of the node box test. A true result accepts the
hit, and the box test is skipped. A false result skips the body. A numerical snapshot node
(`nodeBounds`) has no scene node and throws. The default `castRayDetailedMesh` throws for a node
implementation without a mesh binding. `RetailActorCollisionBinding` (the getSkinMesh node), the
Rocket's `RocketMeshReads` (the FindAMesh node) and, since OG-360, the Vehicle body's
`RetailVehicle::CollisionReads` call `retailActorNodeCastRayMesh`. The Vehicle's node is the +324
`CustomSkinnedMeshSceneNode` that `Vehicle::CreateBody` stored in Box2DUserInfo +4
(`ldr r3, [r7, #0x144]; str r3, [r0, #0x4]` at 0x30fdfe..0x30fe04), captured at CreateBody time; the
ContactFilter's `getTransformedBoundingBox` reads the same captured node:

- `'daem'` 0x6d656164: `getMesh` vt+0x10c. The node's `RetailActorSceneMesh` provides the decoded
  buffers: vertex type 3, float positions (the loader accepts only stream type 6) and the 16-bit
  index lists. A NULL mesh accepts the hit. A morph or skin resource on such a node throws, because
  its current streams have no native view.
- `'daes'` 0x73656164: reads byte +0x25 of the +0x14c mesh, which is the skinning-enabled flag
  (`setIsSkinningEnabled` 0x2b1111; the base constructor 0x2a3521 sets it). When the flag is set, no
  mesh is selected and the hit is accepted. When it is clear (OG-360; every Vehicle after
  `Vehicle::enableSkinning(false)` 0x309171), `getMesh` vt+0x10c is `CColladaMeshSceneNode::getMesh`
  0x2a2679 (+0x14c, the `CColladaSkinnedMesh`; the `CustomSkinnedMeshSceneNode` vtable keeps both
  `CSkinnedMeshSceneNode::getType` 0x2b255d and that getter). As an IMesh it answers
  `getMeshBufferCount` 0x2b0dfd (the +0x6c source mesh's count) and `getMeshBuffer` 0x2b0e0d (+0x58[i],
  a `CMeshBufferProxy` built by `prepareSkinBuffers` 0x2b1659). A proxy's `getVertexType` 0x2a20b5 is 3,
  `getVertices` 0x2a202d its own +0x10 component arrays, and `getIndices` 0x2a2075 / `getIndexCount`
  0x2a2095 forward to the source buffer (+0xc). Its position pointer / stride are the skin's process
  output, except that `setIsSkinningEnabled(false)` on a mesh without process buffers (byte +0x24 clear)
  copies the source buffer's current pointer / stride (+4 / +8, and normals +0x10 / +0x14) and
  `setIsSkinningEnabled(true)` clears them. The native view is the skin's `RetailDeformationMesh`
  process in the node scene's deformation composition (`RetailActorScene::deformation` of the first
  ancestor that is a scene root), whose `view(slot)` holds exactly that state
  (`RetailDeformationMesh::setSkinningEnabled`): float positions of the current stream, an absent
  stream as the NULL pointer both accessors fail on (the buffer is skipped), and the source topology's
  indices. A scene without a composition throws, as does a NULL +0x14c mesh.
- `'mesh'`, `'bgsn'`, `'basn'`, `'daeM'` and `'amsh'` throw. No native scene node of those classes
  exists. For `'amsh'`, the original calls `getFrameNr` vt+0x134 and `getMesh` vt+0x154, then
  `IAnimatedMesh::getMesh(frame, 255, -1, -1)`.
- Every other type selects no mesh and accepts the hit.

## Evidence

`port/build/reviews/OG-352/og352_oracle.py` runs the original functions in unicorn. It produces
these rows:

- 58 `getInverse` rows: identity flag, singular, NaN, random and TRS matrices.
- 89 `isRayCollideMesh` rows: hit, miss, edge, vertex, parallel, in-plane, zero-length and box
  rejection. They also cover buffer order, `getPosition`, NULL and type 0 components, short
  accessors with stride, translated, rotated and scaled nodes, the identity flag, a singular node,
  and 60 random rows.
- 47 `checkCollision` rows.
- Review rows (OG-352 review): 3 `getInverse` rows at the `|det| <= 1e-6f` boundary, 24
  `isRayCollideMesh` rows over full 3x3 affine nodes (`transformVect` association), 2 NaN segment
  ends (`min_` / `max_` operand order) and 1 `checkCollision` row whose direction z is exactly
  1e-6f (the `getIntersectionOfPlaneWithLine` parallel test). Totals: 61 / 115 / 48.

The native implementation matches every result bit, including the +8..+0x2c state and the
constructor's zeroed direction.

`port/build/reviews/OG-360/og360_oracle.py` runs `CColladaSkinnedMesh::setIsSkinningEnabled` 0x2b1111,
the real `CColladaSkinnedMesh` and `CMeshBufferProxy` vtables, `getType` 0x2b255d, `getMesh` 0x2a2679
and `MeshCollision` 0x318eed / 0x319119 over a two-proxy skin, and produces
`tests/retail_mesh_collision_skin_original.inc` (134 rays): disabled without process buffers (the source
stream borrowed), disabled with process buffers (the skinned output kept), enabled (accepted before any
mesh read), enable then disable, and disabled over an absent source stream. The native test builds the
same skin in a default-factory composition and replays every ray. `tests/retail_vehicle.cpp` `og360`
checks the Vehicle body's captured node read.
