#pragma once
// irr::os::Randomizer (rand 0x1e07ed, reset 0x1e0841), split out of
// retail_spawn_point.h (OG-165) so that consumers outside opengangstar_physics
// (the SoundManager radio in retail_radio.cpp) borrow the same instance without
// the SpawnPoint/Box2D include chain or a link dependency.
#include <cstdint>

// irr::os::Randomizer: the Irrlicht Park-Miller stream (rand 0x1e07ed), NOT the
// libc lrand48 stream (RetailRandom48). SpawnPoint only calls Randomizer::rand.
// One instance belongs to the application context; every Randomizer consumer
// borrows it. The seed word is .data 0x4b4ddc = 0x0f0f0f0f, which is also the
// value reset 0x1e0841 stores.
class RetailIrrlichtRandomizer {
  public:
    static constexpr std::int32_t initialSeed = 0x0f0f0f0f;
    RetailIrrlichtRandomizer() = default;
    RetailIrrlichtRandomizer(const RetailIrrlichtRandomizer &) = delete;
    RetailIrrlichtRandomizer &operator=(const RetailIrrlichtRandomizer &) = delete;
    // 0x1e07ed: seed = 40692 * (seed % 52774) - 3791 * (seed / 52774); negative
    // + 0x7fffff07. __aeabi_idivmod / __aeabi_idiv are C truncating division, as here.
    std::int32_t rand() {
        const std::int64_t remainder = seed % 52774, quotient = seed / 52774;
        std::int64_t next = 40692 * remainder - 3791 * quotient;
        if (next < 0)
            next += 2147483399;
        seed = static_cast<std::int32_t>(next);
        return seed;
    }
    void reset() { seed = initialSeed; }       // 0x1e0841
    std::int32_t state() const { return seed; }

  private:
    std::int32_t seed = initialSeed;
};

// The application's one irr::os::Randomizer (the retail seed word is a single
// .data static). Production consumers that have no application context object
// to borrow from use this instance; tests construct their own.
inline RetailIrrlichtRandomizer &retailApplicationRandomizer() {
    static RetailIrrlichtRandomizer instance;
    return instance;
}
