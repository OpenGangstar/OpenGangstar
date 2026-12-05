// OG-294: RetailVehicleExplosionStage, the Vehicle explosion stage Vehicle::explode 0x3130a1 ->
// VehicleExplosionAnimCallback 0x30a2d1 -> Vehicle::postExplosion 0x30a2ad over the +900 / +901 bytes,
// which RetailVehicle::explode / postExplosion share and the production City mission car holds.
//
// Original evidence:
//  * postExplosion 0x30a2ac..0x30a2c8 (llvm-objdump --mcpu=arm1136jf-s): strb 0 at +900 (0xe1 << 2),
//    strb 1 at +901 (literal 0x385), bl immobilize 0x30a230, bl hideWheels 0x3090b0.
//  * explode 0x3130b2..0x3130c6: ldrb +900, bne to the return; strb 1 at +900. 0x31310c..0x313110:
//    +956 (0xef << 2) NULL skips the explosion animation. 0x313138..0x313160: setClip(0), setLoop(false),
//    jumpTo(+0x10), callbackData (+0xc) = this, callback (+8) = VehicleExplosionAnimCallback.
//  * The retail ./anim_car_explode.bdae timeline in the original execution (OG-169 unicorn trace
//    port/build/reviews/OG-169/og169_original.trace lines 20-21, digest-checked by
//    retail_collada_animator_assets): clip 0 "car_explode" 0..1299, loop 0, scale 1; the animator time
//    after animateNode(1000) then (1999) is 998 and after (2298) 1298, so the end (1299) is passed by
//    a frame more than 1299 ms after the first animate.
#include "retail_vehicle.h"

#include "filesystem.h"
#include "retail_collada_animator.h"

#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool ok, const std::string &what) {
    if (!ok)
        throw std::runtime_error("check failed: " + what);
}

struct Host final : RetailVehicleExplosionStage::Host {
    std::vector<std::string> calls;
    void immobilize() override { calls.push_back("immobilize"); }
    void hideWheels() override { calls.push_back("hideWheels"); }
};

// The OG-169 original values of the retail explosion clip.
constexpr std::int32_t carExplodeStart = 0, carExplodeEnd = 1299;

// The static +900 / +901 stores RetailVehicle::explode / postExplosion run.
void bytes() {
    RetailVehicleState st;
    require(RetailVehicleExplosionStage::begin(st) && st.exploding && !st.explosionFinished, "explode: +900 = 1");
    require(!RetailVehicleExplosionStage::begin(st) && st.exploding, "explode of an exploding vehicle returns");
    RetailVehicleExplosionStage::finish(st);
    require(!st.exploding && st.explosionFinished, "postExplosion: +900 = 0, +901 = 1");
    // postExplosion leaves +900 clear, so a second explode passes the gate again (as the original).
    require(RetailVehicleExplosionStage::begin(st) && st.exploding && st.explosionFinished,
            "explode after postExplosion: +900 = 1, +901 stays");
}

// loadExplosion found no animator (+956 NULL): explode stores +900 and never reaches postExplosion.
void withoutTimeline() {
    Host host;
    RetailVehicleExplosionStage stage(nullptr, host);
    stage.animate(1000);
    require(stage.explode() && stage.state().exploding && !stage.animatorAttached(), "+956 NULL: no animation");
    for (std::uint32_t t = 1000; t <= 100000; t += 1000)
        stage.animate(t);
    require(!stage.state().explosionFinished && host.calls.empty(), "+956 NULL: +901 stays 0");
    require(!stage.explode(), "explode of an exploding vehicle returns");
}

// The explosion timeline over `animator` from explode at time `t0`; returns the time of postExplosion.
std::uint32_t run(const std::shared_ptr<RetailColladaAnimator> &animator, std::uint32_t t0, std::int32_t start,
                  std::int32_t end) {
    Host host;
    auto &timeline = *animator->timeline();
    timeline.setClip(1 < timeline.clipCount() ? 1 : 0); // explode's setClip(0) must select clip 0 again
    timeline.setLoop(true);
    RetailVehicleExplosionStage stage(animator, host);
    // Before explode the animator is not on the scene node: OnAnimate does not reach it.
    stage.animate(t0 + 12345);
    require(!stage.animatorAttached() && timeline.getLoop(), "no animation before explode");
    require(stage.explode(), "explode");
    require(stage.animatorAttached() && stage.state().exploding && !stage.state().explosionFinished &&
                timeline.currentClipIndex() == 0 && !timeline.getLoop() && timeline.timeMs() == start &&
                timeline.startTime() == start && timeline.endTime() == end,
            "explode: setClip(0), setLoop(false), jumpTo(start)");
    require(!stage.explode() && host.calls.empty(), "a second explode returns at +900");
    stage.animate(t0); // the explode frame's OnAnimate: jumpTo cleared the previous time, no advance
    require(timeline.timeMs() == start, "the first animate records the time");
    std::uint32_t t = t0;
    while (!stage.state().explosionFinished) {
        require(t - t0 <= std::uint32_t(end - start) + 2, "the explosion timeline ends");
        require(host.calls.empty() && stage.state().exploding, "+900 holds until the end");
        stage.animate(++t);
    }
    require(!stage.state().exploding && host.calls == std::vector<std::string>({"immobilize", "hideWheels"}),
            "VehicleExplosionAnimCallback -> postExplosion: +900 = 0, +901 = 1, immobilize, hideWheels");
    for (std::uint32_t later = t + 1; later < t + 5000; later += 250)
        stage.animate(later);
    require(host.calls.size() == 2 && stage.state().explosionFinished, "the non-looping end notifies once");
    return t - t0;
}

void synthetic() {
    auto source = std::make_shared<CityAnimationLibrary>();
    source->path = "./anim_car_explode.bdae";
    source->animationCount = 1;
    source->tracks = {{0, "source", "car_body-node", CityAnimationTransform::translation, 1, 0, 1,
                       {{0, {0, 0, 0, 0}}, {500, {0, 0, 100, 0}}}}};
    source->clips.push_back({"explode", 500, {}, CityAnimationSource{0, 0, 500}});
    source->clips.push_back({"idle", 100, {}, CityAnimationSource{1, 0, 100}});
    const auto after = run(RetailColladaAnimator::create(source), 0, 0, 500);
    require(after == 501, "synthetic 0..500 clip: postExplosion in the first frame past 500 ms");
}

void assets(const std::string &directory) {
    ResourceFileSystem files(directory);
    RetailColladaAnimatorDatabase database(files);
    auto animator = database.constructAnimator("./anim_car_explode.bdae"); // loadExplosion 0x309045
    require(animator && animator->timeline(), "retail anim_car_explode.bdae animator and timeline");
    const auto &timeline = *animator->timeline();
    require(timeline.clipCount() == 2 && timeline.clipName(0) == "car_explode" &&
                timeline.clipStart(0) == carExplodeStart && timeline.clipEnd(0) == carExplodeEnd,
            "the OG-169 original clip 0 car_explode 0..1299");
    const auto after = run(animator, 0, carExplodeStart, carExplodeEnd);
    require(after == 1300, "retail: +901 in the first frame more than 1299 ms after the explode frame");
    // A destroyed stage clears its callback (~Vehicle drops the animator; the original would call freed memory).
    {
        Host host;
        auto again = database.constructAnimator("./anim_car_explode.bdae");
        {
            RetailVehicleExplosionStage stage(again, host);
            stage.explode();
            stage.animate(1000);
        }
        again->applyAnimationValues(1000 + 5000);
        require(host.calls.empty(), "no postExplosion after the stage is gone");
    }
    std::cout << "retail anim_car_explode.bdae: postExplosion " << after << " ms after the explode frame\n";
}
} // namespace

int main(int argc, char **argv) {
    try {
        std::string directory;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--assets" && i + 1 < argc)
                directory = argv[++i];
            else
                throw std::invalid_argument("usage: retail_vehicle_explosion_stage_test [--assets <dir>]");
        }
        bytes();
        withoutTimeline();
        synthetic();
        if (!directory.empty())
            assets(directory);
        std::cout << "OG-294 vehicle explosion stage matched explode 0x3130a1 / postExplosion 0x30a2ad.\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "retail_vehicle_explosion_stage_test: " << error.what() << '\n';
        return 1;
    }
}
