// Captured from the original ARM execution. OG-144 replaced the compile draw stream with the
// one its original load-step-4 traversal produced (port/build/reviews/OG-144/og144_compile.py),
// then reran port/build/reviews/OG-144/og137_oracle.py: the oracle reproduced every compared
// batch/segment/cell and per-camera result, so these digests of the native results equal the
// original's. The 38th camera is the OG-138 production opening camera. OG-148 added the 39th
// (the first frame of the original CameraManager's opening SceneCamera) and reran og137_oracle.py
// over all 39 cameras (port/build/reviews/OG-148/oracle).
// OG-237: the stream now carries loadCityPart's SetMaterialFlag 2/4/16; port/build/reviews/OG-237/oracle
// reran og144_compile.py with GS3DStuff::SetMaterialFlag 0x2dc0ed executed (per-draw SMaterial words all
// equal) and og137_oracle.py (715 batches, 1,354 segments, 256 cells, 39 cameras, 0 mismatches). The
// frame digests are unchanged (they hold no material words).
const std::uint64_t originalConstructionFixture = 0xc477dc28dae76ffdull;
const std::array<std::uint64_t, 39> originalFrameFixtures{
    0x7daaafa2ea92a62ull, 0xb2f1e346eee24871ull, 0x28cc83186d22b208ull,
    0x1b0ee5503025ecc8ull, 0x1d96f3bbe91bcf70ull, 0xb56c1232035bc179ull,
    0x946cbc275a6620d8ull, 0xbd07fc41a9cce41aull, 0xb3010e7f69d2e59aull,
    0xf49ca8646e7e79baull, 0xf358e78597e5b673ull, 0xafd794f32b9f66a3ull,
    0xc889f4cd0a57e3fcull, 0x281fdff0a0e06a0dull, 0xb2eda365c859db0bull,
    0xd44b13f8c71a13dfull, 0x3961734c140a905aull, 0x8dd65c1e3bbfe0faull,
    0x91f2c2ffe0588a5full, 0xd5ae63214ebaf7c1ull, 0x190c9acd5db625d4ull,
    0x99fccb46c38fdd42ull, 0xa9fb83054a37a2a9ull, 0x762e4dead6b9a686ull,
    0xf9f35e0d77c1a349ull, 0x2fd90e2d54cc49b5ull, 0x753712199f45b413ull,
    0x506616f4d7a06673ull, 0xf685df220ce0b527ull, 0x399b59587bb7ad74ull,
    0xd05b08bffe931211ull, 0x179a57750d986ecaull, 0xf78c1e6f67e46090ull,
    0x60d258d873713f61ull, 0x94ae18843505e3b2ull, 0xfcc4f86f702a12a3ull,
    0x4bfb5867c28b21f2ull, 0x51cf5fe1673f877full, 0x51cf5fe1673f877full,
};
