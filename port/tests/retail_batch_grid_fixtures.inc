// Captured from the original ARM execution (port/build/reviews/OG-137/og137_oracle.py, rerun by
// OG-138 in port/build/reviews/OG-138 after the placed-city alpha-reference override and the
// type-15 renderer correction): the oracle reproduced every compared batch/segment/cell and
// per-camera result, so these digests of the native results equal the original's. The 38th
// camera is the production opening camera.
const std::uint64_t originalConstructionFixture = 0x348e3dd1deaf593ull;
const std::array<std::uint64_t, 38> originalFrameFixtures{
    0xa1deaee4c3e2bde1ull, 0x9f16b9075ed2f621ull, 0x24cafc841e6f5aa8ull,
    0x588fb4e905e17ea8ull, 0x7d423ecc91596248ull, 0x6fb3530adfb559ccull,
    0xfc7feee792ccafebull, 0xb31ed49d11117914ull, 0x9a080041f3718538ull,
    0xee495eaa561f8fbaull, 0xce1f20fdbd0afc5full, 0x67f42362b34c7f7eull,
    0x1ff26ba7784e56d4ull, 0xb85948a9cbe02971ull, 0x72f11339a737c2e7ull,
    0x8d9e31f05dfed4a8ull, 0x773315a564e52d48ull, 0xb15f465040216c2full,
    0x20b5249a338de319ull, 0xa1d55746b42eed45ull, 0xc79d77de4c4cf19bull,
    0xb7767a9c261741e9ull, 0x1f7468648a39edfcull, 0xe7a75910a2e299aull,
    0x4d9a648e886e4fe3ull, 0xa96189c62898ef8dull, 0x9c14f30f146c57ecull,
    0x5fc320f23f4f9875ull, 0x7692393f8bac1a52ull, 0xeeef3995e9e72f05ull,
    0xdf3cfdcdbcb93f13ull, 0xf7c02106636e2281ull, 0xeeff752a53faa7aaull,
    0x1dde7fbe1278a4a3ull, 0x478e686cee2b9a3aull, 0xe519753133101bb2ull,
    0x4e692ad4f7aadcdcull, 0x67f044e8f04ffd83ull,
};
