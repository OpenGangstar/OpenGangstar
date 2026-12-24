// OG-675: RetailParticleEffect (CityRender's particle nodes) against the original code.
//
// synthetic: the middle a damaged car's timelines are held at.
// --assets: every emitter the game loads (p_smoke_00, p_fire_00, p_explosion_00, p_blood_00) over the timeline the game
// gives it. Per frame the oracle (retail_particle_effect_original.inc) ran the original CAnimationTrack::applyValue of
// every emitter parameter and material colour track at the timeline's time, IParticleSystem::update 0x2a638d and
// PRenderDataBillboardModel::getRenderData 0x2aa7a1 with that material. Compared: the applied parameters, the material
// colour, every SParticle word and every vertex word and index. The session's own draw of the node
// (collada::CParticleSystemSceneNode::render 0x2ab179 through retailActorSceneNodeRender) must give the same vertices.
// --dump <file>: the emitter node's AbsoluteTransformation and the material colour per frame, the oracle's input.
#include "retail_particle_effect.h"

#include "filesystem.h"
#include "retail_actor_material.h"
#include "retail_actor_resource.h"
#include "retail_actor_scene_draw.h"
#include "retail_collada_animator.h"
#include "retail_timeline.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
#include "retail_particle_effect_original.inc"

void require(bool value, const std::string& message) { if (!value) throw std::runtime_error(message); }
std::uint32_t bits(float value) { std::uint32_t r; std::memcpy(&r, &value, 4); return r; }
std::uint32_t fnv(std::uint32_t hash, std::uint32_t word) { return (hash ^ word) * 0x01000193u; }

constexpr RetailSceneMatrix parent{0.8f, 0.6f, 0, 0, -0.6f, 0.8f, 0, 0, 0, 0, 1, 0, 1234.5f, -987.25f, 42, 1};
constexpr std::array<float, 16> view{0.6f, 0, -0.8f, 0, -0.48f, 0.8f, -0.36f, 0, 0.64f, 0.6f, 0.48f, 0, 10, -20, 30, 1};
constexpr std::uint32_t frames = 90;
constexpr std::array<std::uint32_t, 5> steps{33, 16, 50, 20, 33};

struct Case {
    const char* name;
    bool held; // a car's node: at the middle while damaged (60 frames), then at the start; else a one-shot from its start
};
constexpr std::array<Case, 4> cases{{{"./p_smoke_00.bdae", true}, {"./p_fire_00.bdae", true},
                                     {"./p_explosion_00.bdae", false}, {"./p_blood_00.bdae", false}}};

// The emitter parameters a retail track can write (SAnimation properties 28..34 and 43).
std::array<std::uint32_t, 7> parameters(const RetailParticleSettings& s)
{
    return {bits(s.birthRate), bits(s.targetSize), bits(s.sizeVariation), bits(s.speed), bits(s.speedVariation),
            bits(s.directionVariation), bits(s.animLength)};
}

struct SessionDriver final : RetailActorMeshDriver {
    std::vector<RetailParticleVertex> vertices;
    std::vector<std::uint16_t> indices;
    void setTransform(const RetailSceneMatrix&) override {}
    void setMaterial(const RetailActorMaterial&) override {}
    void drawMeshBuffer(RetailActorSceneNode&, std::size_t) override { throw std::logic_error("mesh"); }
    void drawSkinMeshBuffer(RetailActorSceneNode&, std::size_t, const RetailDeformationView&, std::uint32_t) override
    {
        throw std::logic_error("skin");
    }
    const RetailActorDeformationPipeline& deformation(RetailActorSceneNode&) override { throw std::logic_error("skin"); }
    std::optional<RetailSceneMatrix> activeCameraView(const RetailActorSceneNode&) override { return view; }
    void drawParticles(RetailActorSceneNode&, std::vector<RetailParticleVertex> v, std::vector<std::uint16_t> i) override
    {
        vertices = std::move(v);
        indices = std::move(i);
    }
};

std::uint32_t vertexHash(const std::vector<RetailParticleVertex>& vertices, const std::vector<std::uint16_t>& indices)
{
    std::uint32_t hash = 0x811c9dc5u;
    for (const auto& v : vertices) {
        for (const float f : v.position) hash = fnv(hash, bits(f));
        for (const float f : v.normal) hash = fnv(hash, bits(f));
        for (const float f : v.uv) hash = fnv(hash, bits(f));
        hash = fnv(hash, v.color);
    }
    for (const auto i : indices) hash = fnv(hash, i);
    return hash;
}

std::uint32_t particleHash(const std::vector<RetailParticle>& particles)
{
    std::uint32_t hash = 0x811c9dc5u;
    for (const auto& p : particles) {
        std::uint32_t words[19]; // SParticle +0x00..+0x4b
        static_assert(sizeof(p) == sizeof(words));
        std::memcpy(words, &p, sizeof(words));
        for (const auto word : words) hash = fnv(hash, word);
    }
    return hash;
}

void synthetic()
{
    require(retailParticleEffectMiddle(0, 1000) == 500 && retailParticleEffectMiddle(0, 3333) == 1666 &&
                retailParticleEffectMiddle(33, 100) == 66,
            "Vehicle::Update's timeline middle");
}

void assets(const std::string& directory, const std::string& dump)
{
    ResourceFileSystem files(directory);
    RetailColladaAnimatorDatabase animators(files);
    std::ofstream out;
    if (!dump.empty()) out.open(dump);
    std::size_t at = 0, words = 0, drawn = 0;
    const auto next = [&] {
        require(at < std::size(original_particle_effect), "the oracle table ends early");
        return original_particle_effect[at++];
    };
    for (const auto& entry : cases) {
        const std::string name = entry.name;
        const auto resource = RetailActorLoadedResource::load(files, name);
        RetailParticleEffect effect(resource, animators, name);
        // The session's node: the same scene and animator, run by the timeline's own clock where nothing holds it.
        RetailActorScene session(resource, RetailActorNodeFactory::gameFactory);
        const auto animator = animators.attachSceneAnimator(session, name);
        auto& timeline = *animator->timeline();
        timeline.setLoop(false);
        timeline.jumpTo(timeline.startTime());
        std::uint32_t clock = 1000;
        std::uint32_t most = 0;
        if (dump.empty()) require(next() == frames, name + ": oracle frame count");
        for (std::uint32_t frame = 0; frame < frames; ++frame) {
            const auto step = frame ? steps[frame % steps.size()] : 0;
            clock += step;
            if (entry.held) {
                const auto held = frame < 60 ? retailParticleEffectMiddle(effect.startMs(), effect.endMs()) : effect.startMs();
                timeline.jumpTo(held);
                timeline.setScale(frame < 60 ? 1.f : 0.f);
                effect.jumpTo(held);
                effect.setScale(frame < 60 ? 1.f : 0.f);
            }
            effect.step(parent, clock);
            const auto local = effect.timelineMs();
            session.root().setRelativeTransformation(parent);
            session.root().setPosition({parent[12], parent[13], parent[14]});
            session.root().onAnimate(clock);
            const auto where = name + " frame " + std::to_string(frame);
            if (entry.held) require(local == (frame < 60 ? (effect.startMs() + effect.endMs()) / 2 : effect.startMs()),
                                    where + ": a jumpTo in every frame does not hold the timeline there");
            else require(effect.completed() == (local == effect.endMs()), where + ": the one-shot's end");
            // The smoke's and the fire's emitter node is at its scene's origin: it follows the place it is given.
            if (entry.held) require(effect.absolute() == parent, where + ": the emitter is not where its scene was put");
            std::vector<RetailParticleVertex> vertices;
            std::vector<std::uint16_t> indices;
            effect.renderData(view, vertices, indices);
            SessionDriver driver;
            retailActorSceneNodeRender(*session.particleSystems().front(), nullptr, driver);
            require(driver.vertices.size() == vertices.size() &&
                        vertexHash(driver.vertices, driver.indices) == vertexHash(vertices, indices),
                    where + ": the session's draw of the node differs");
            if (!dump.empty()) {
                out << name.substr(2) << ' ' << local << ' ' << clock << ' ' << effect.materialColor();
                for (const float f : effect.absolute()) out << ' ' << bits(f);
                out << '\n';
                continue;
            }
            std::uint32_t applied = 0x811c9dc5u;
            for (const auto value : parameters(effect.settings())) applied = fnv(applied, value);
            require(applied == next(), where + ": the emitter parameters differ from the original's tracks");
            // CityRender puts an undamaged car's timelines at the start: nothing is born there.
            if (entry.held) require((effect.settings().birthRate > 0) == (frame < 60), where + ": the birth rate");
            const auto color = effect.materialColor();
            require(color == next(), where + ": the material colour differs from the original's track");
            require(effect.particles().size() == next(), where + ": particle count");
            require(particleHash(effect.particles()) == next(), where + ": particle words");
            require(vertexHash(vertices, indices) == next(), where + ": vertex words");
            // The fire's vertices are (4, 0, 0, A): *(SAnimation +0x20) with the alpha track's byte.
            if (name == "./p_fire_00.bdae")
                for (const auto& v : vertices) require(v.color == 0xff000004u, where + ": the fire's vertex colour");
            words += 5;
            drawn += vertices.size();
            most = std::max(most, std::uint32_t(effect.particles().size()));
        }
        if (dump.empty()) {
            require(most > 0, name + ": no particles were compared");
            effect.restart();
            require(effect.particles().empty(), name + ": restart keeps particles");
            if (!entry.held) { // CityRender's explosion node plays again for the next blast
                require(effect.completed(), name + ": the one-shot did not end");
                effect.jumpTo(effect.startMs());
                effect.step(parent, clock + 16);
                effect.step(parent, clock + 32);
                const auto run = effect.timelineMs() - effect.startMs(); // seconds as float: 15 or 16 ms
                require(!effect.completed() && (run == 15 || run == 16), name + ": it does not play again");
            }
            std::cout << name << ": " << frames << " frames equal the original's, up to " << most << " particles\n";
        }
    }
    if (dump.empty()) {
        require(at == std::size(original_particle_effect), "the oracle table has more words");
        std::cout << "OG-675: " << words << " oracle words over " << drawn << " drawn vertices.\n";
    }
}
} // namespace

int main(int argc, char** argv)
{
    try {
        std::string directory, dump;
        for (int i = 1; i + 1 < argc; i += 2) {
            const std::string arg = argv[i];
            if (arg == "--assets") directory = argv[i + 1];
            else if (arg == "--dump") dump = argv[i + 1];
            else throw std::invalid_argument("usage: retail_particle_effect_test [--assets <dir> [--dump <file>]]");
        }
        synthetic();
        if (!directory.empty()) assets(directory, dump);
        std::cout << "retail_particle_effect_test passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "retail_particle_effect_test: " << error.what() << '\n';
        return 1;
    }
}
