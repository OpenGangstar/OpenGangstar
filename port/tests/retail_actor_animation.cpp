// The catalogue, the binding and Character::setAnimation with the intervals of the shared timeline, as every Character of a
// world session selects (RetailCharacterTimelineIntervals), and updateAnimation's step over the bound animator.
#include "retail_actor_animation.h"
#include "retail_actor_animation_host.h"
#include "session_animation_rig.h"
#include "filesystem.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
uint32_t bits(float x) { uint32_t result; std::memcpy(&result, &x, 4); return result; }
const std::array<float, 16> identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
CityScene model() {
    CityScene result; result.path = "char_pthug.bdae";
    CityNode root{}; root.name = "Bip01-node"; root.parent = -1; root.translation = {7,8,9};
    result.nodes.push_back(root); root.name = "shadow-node"; result.nodes.push_back(root); return result;
}
// The one root track of the library: every clip has a key at its start and one at its end.
const CityAnimationKeys& rootKeys() {
    static const CityAnimationKeys keys = [] {
        std::vector<CityAnimationKey> list;
        for (int i = 0; i < 213; ++i) {
            list.push_back({i*1000, {float(i),2,3,0}});
            list.push_back({i*1000+101, {float(i+101),204,306,0}});
        }
        return CityAnimationKeys(list);
    }();
    return keys;
}
std::vector<CityAnimationClip> clips() {
    std::vector<CityAnimationClip> result;
    for (uint32_t i = 0; i < 213; ++i) {
        CityAnimationClip clip{"clip" + std::to_string(i), 101, {}};
        clip.source = CityAnimationSource{i, int32_t(i*1000), int32_t(i*1000+101)};
        // OG-386: a clip channel is the whole library track plus the clip start, so the keys sit at the clip's
        // absolute interval; advanceRetailAnimation samples at the clock's absolute time.
        clip.channels.push_back({{}, CityAnimationTransform::translation, rootKeys(), "Bip01-node", int32_t(i*1000)});
        result.push_back(std::move(clip));
    }
    return result;
}
// Character's globals after the first bindAnimation (its timeline is s_timelineController), and one bound animator.
struct Session {
    RetailActorAnimationGlobals globals;
    RetailCharacterTimelineIntervals intervals{globals};
    std::shared_ptr<RetailActorScene> actor = session_animation::sceneOf({"Bip01-node"});
    std::shared_ptr<RetailActorPose> pose;
    RetailActorGraph graph;
    Session() : Session(std::make_shared<const RetailActorAnimationCatalog>(clips()),
                        session_animation::libraryOf(clips().front().channels.front())) {}
    Session(std::shared_ptr<const RetailActorAnimationCatalog> catalog, std::shared_ptr<const CityAnimationLibrary> library,
            std::shared_ptr<RetailActorScene> scene = {})
        : globals(std::move(catalog), std::move(library)) {
        if (scene) actor = std::move(scene);
        RetailActorAnimationHost first(actor, graph, globals);
        first.constructAnimator(retailActorAnimationResource);
        first.retainAnimatorTimeline({144,94,92,93,95,90,91});
        first.clearAnimatorTimeline();
        pose = first.pose();
        first.bindAnimatorToActor();
        first.releaseAnimatorReference();
    }
    RetailAnimationSelection select(RetailAnimationClock& clock, uint32_t& flags, const RetailAnimationRequest& request,
                                    RetailActorAnimationWeaponHost& weapon) const {
        return selectRetailActorAnimation(clock, flags, request, false, weapon, intervals);
    }
    RetailAnimationStep advance(RetailAnimationClock& clock, const RetailActorAnimationBinding& binding, float elapsed) const {
        return advanceRetailAnimation(clock, elapsed,
                                      clock.animation == -1 ? nullptr : &binding.rootChannel(clock.animation), identity,
                                      true, {}, RetailAnimationInterpolation::linear, pose.get());
    }
};
struct Scene final : RetailActorAnimationSceneHost {
    const CityScene& source;
    struct Node { int value; } actor{1}, root{2}, shadow{3}, mesh{4};
    std::vector<std::string> calls;
    bool missingActor = false, missingRoot = false, missingShadow = false, missingMesh = false;
    bool sharedTimeline = false;
    explicit Scene(const CityScene& source) : source(source) {}
    const CityScene& sourceModel() const override { return source; }
    const void* actorInstance() const override { return missingActor ? nullptr : &actor; }
    void constructAnimator(std::string_view path) override {
        require(path == "./anim_ingame.bdae", "Original animator resource"); calls.push_back("construct");
    }
    void clearAnimatorTimeline() override { calls.push_back("detach"); }
    bool hasSharedTimeline() const override { return sharedTimeline; }
    void retainAnimatorTimeline(const std::array<int32_t,7>& sequence) override {
        require(!sharedTimeline && sequence==std::array<int32_t,7>{144,94,92,93,95,90,91},
                "Original first timeline retains identity and initializes fists sequence once");
        sharedTimeline=true;calls.push_back("retain");
    }
    void bindAnimatorToActor() override { calls.push_back("bind"); }
    void releaseAnimatorReference() override { calls.push_back("release"); }
    const void* findNodeByUID(std::string_view uid) override {
        calls.push_back(std::string(uid));
        if (uid == "Bip01-node") return missingRoot ? nullptr : &root;
        if (uid == "shadow-node") return missingShadow ? nullptr : &shadow;
        return nullptr;
    }
    void setFirstChildRenderingLayer(const void* node, int32_t layer) override {
        require(node == &shadow && layer == 1, "Shadow child rendering layer, not inferred visibility"); calls.push_back("layer1");
    }
    void setColor(const void* node, uint32_t color, uint32_t type) override {
        require(node == &shadow && type <= 3 && color == (type == 3 ? 0xff000000u : 0xffffffffu),
                "Original literal shadow color/type"); calls.push_back("color"+std::to_string(type));
    }
    void setMaterialFlag(const void* node, uint32_t flag, bool value) override {
        require(node == &shadow && ((flag == 0x400 || flag == 0x200) ? !value : value) &&
                    (flag == 0x400 || flag == 0x200 || flag == 4 || flag == 16), "Original literal shadow material flags");
        calls.push_back("flag"+std::to_string(flag));
    }
    void registerShadow(const void* node) override {
        require(node == &shadow, "Register actual bound shadow"); calls.push_back("register");
    }
    const void* findMesh() override { calls.push_back("mesh"); return missingMesh ? nullptr : &mesh; }
};
struct Weapon final : RetailActorAnimationWeaponHost {
    int type = 0, queries = 0, reloads = 0;
    std::function<void()> callback;
    int32_t weaponType() override { ++queries; return type; }
    void reloadRocket() override { ++reloads; if (callback) callback(); }
};
void catalogIdentity() {
    auto entries = clips(); entries[0].name = "move"; entries[1].name = "MOVE"; entries[2].name = "move";
    entries[1].source->startMs = -101; entries[1].source->endMs = 0;
    RetailActorAnimationCatalog catalog(std::move(entries));
    require(catalog.find("move") == 0 && catalog.find("MOVE") == 1 && catalog.find("Move") == -1,
            "Original exact strcmp/first-match lookup preserves duplicate indexed entries");
    require(catalog.at(2).source->index == 2 && catalog.at(1).source->startMs == -101,
            "Signed interval and duplicate-name indexed identity survive");
    auto bad = clips(); bad[0].source.reset(); bool failed = false;
    try { RetailActorAnimationCatalog invalid(std::move(bad)); } catch (const std::invalid_argument&) { failed = true; }
    require(failed, "Missing original metadata is explicit");
    bad = clips(); bad[1].source->index = 0; failed = false;
    try { RetailActorAnimationCatalog invalid(std::move(bad)); } catch (const std::invalid_argument&) { failed = true; }
    require(failed, "Decoded catalogue must preserve source index order");
}
void bindingAndCache() {
    Session session; const auto& catalog = session.globals.catalog(); auto source = model(); Scene scene(source);
    RetailAnimationClock clock; clock.cachedRoot = {11,13,17}; clock.rootHeight = 19; clock.cursor = 23;
    uint32_t flags = 0;
    RetailActorAnimationBinding binding(catalog, scene, clock, flags);
    require(scene.calls == std::vector<std::string>{"construct","retain","detach","bind","release","Bip01-node","shadow-node",
                "layer1","color3","color0","color1","color2","flag1024","flag512","flag4","flag16","register","mesh"},
            "Original bindAnimation required operation sequence");
    require(binding.rootInstance() == &scene.root &&
                binding.rootInstance() != &source.nodes[0] && binding.meshInstance() == &scene.mesh &&
                *binding.rootChannel(0).node == 0, "Live identities remain distinct from source CityNode identity/index");
    require(clock.cachedRoot == std::array<float,3>{11,13,17} && clock.rootHeight == 19 && clock.cursor == 23,
            "Binding does not establish a guessed first-frame cache or reset the clock");
    scene.calls.clear();
    { RetailActorAnimationBinding next(catalog,scene,clock,flags); }
    require(scene.calls.front()=="construct" && scene.calls[1]=="detach" && scene.sharedTimeline,
            "Later binding reuses the application's retained first timeline without reinitializing combat sequence");
    { // OG-743: the pooled NPCs of one model share its bound clips; another model has its own; the last binding frees them.
        std::weak_ptr<const std::vector<CityAnimationClip>> left;
        {
            auto moved = source;
            moved.nodes.insert(moved.nodes.begin(), CityNode{});
            Scene otherScene(moved);
            RetailActorAnimationBinding same(catalog, scene, clock, flags), other(catalog, otherScene, clock, flags);
            left = catalog.bound(moved);
            require(&same.clip(1) == &binding.clip(1) && &other.clip(1) != &binding.clip(1) &&
                        *binding.rootChannel(1).node == 0 && *other.rootChannel(1).node == 1 && !left.expired(),
                    "OG-743: bindings of one model share the bound clips, and each model's tracks name its own nodes");
        }
        require(left.expired(), "OG-743: a model's bound clips end with its last binding");
        clock.cursor = 23;
    }
    Weapon weapon;
    require(session.select(clock, flags, {202,1,true,true,false}, weapon) == RetailAnimationSelection::accepted,
            "Genuine indexed interval selected");
    require(clock.startMs == 202000 && clock.endMs == 202101 && clock.cachedRoot[0] == 11,
            "Accepted clip interval comes from source metadata while retained cache survives");
    const auto first = session.advance(clock, binding, 0);
    require(first.evaluated && first.absoluteMs == 202000 && first.sampledRoot == std::array<float,3>{202,2,3} &&
                clock.cachedRoot == first.sampledRoot && clock.rootHeight == 3 && !first.bodyVelocity,
            "First sample uses verified sampler and real indexed start without guessed speed");
    clock.cursor = 17; clock.nextAnimation = 99;
    require(session.select(clock, flags, {202,99,false,false,true}, weapon) == RetailAnimationSelection::repeated &&
                clock.cursor == 17 && clock.rate == 1 && clock.rootMotion && clock.nextAnimation == 99,
            "Repeated ID preserves phase/options/cache/deferred state");
    const auto cache = clock.cachedRoot;
    session.select(clock, flags, {-1,1,false,false,false}, weapon);
    const auto cleared = session.advance(clock, binding, 100);
    require(!cleared.evaluated && clock.cachedRoot == cache && clock.nextAnimation == 99,
            "Clear/unbound clock does not advance or clear retained cache/deferred state");
    clock.animation=1;clock.startMs=1000;clock.endMs=1101;clock.cursor=0;clock.rate=2;clock.loop=false;
    clock.nextAnimation=-1;
    require(session.select(clock, flags, {2,std::numeric_limits<float>::max(),true,true,false}, weapon)==RetailAnimationSelection::deferred &&
                clock.animation==1 && clock.cursor==0 && clock.rate==2 && clock.nextAnimation==2 && clock.cachedRoot==cache,
            "Guard-only deferred selection mutates only the pending ID, without accepted rate validation");
    require(session.select(clock, flags, {202,1,true,true,false}, weapon)==RetailAnimationSelection::rejected && clock.nextAnimation==2,
            "Protected rejection preserves the guard's preceding deferred state");
    for (int missing = 0; missing < 4; ++missing) {
        Scene invalid(source); invalid.missingActor=missing==0; invalid.missingRoot=missing==1;
        invalid.missingShadow=missing==2; invalid.missingMesh=missing==3;
        bool failed=false;
        try { RetailActorAnimationBinding unavailable(catalog,invalid,clock,flags); }
        catch(const std::invalid_argument&) { failed=true; }
        require(failed,"Missing actual runtime binding is explicit, never a fabricated source pointer");
    }
}
void liveReload(bool dump) {
    Session session; const auto& catalog = session.globals.catalog(); auto source = model(); Scene scene(source);
    RetailAnimationClock clock; uint32_t flags = 5; RetailActorAnimationBinding binding(catalog,scene,clock,flags);
    clock.animation=67;clock.startMs=700;clock.endMs=800;clock.cursor=44;clock.rate=2;clock.loop=true;
    clock.speedMultiplier=2;clock.cachedRoot={1,2,3};clock.rootHeight=4;
    Weapon weapon;weapon.type=7;
    weapon.callback=[&] {
        require(clock.animation==67 && clock.cursor==44 && flags==5 && clock.cachedRoot[0]==1,
                "Reload observes LIVE old actor before accepted clock/flag commit");
        clock.animation=86;clock.cursor=12;clock.loop=false;clock.speedMultiplier=3;
        clock.cachedRoot={7,8,9};clock.rootHeight=77;clock.nextAnimation=999;flags|=0x820;
    };
    const auto selection=session.select(clock, flags, {164,.25f,true,true,false}, weapon);
    require(selection==RetailAnimationSelection::accepted && weapon.queries==1 && weapon.reloads==1,
            "Required rocket reload consumed exactly once after guard acceptance");
    require(clock.animation==164 && clock.startMs==164000 && clock.endMs==164101 && clock.cursor==0 &&
                clock.rate==.75f && clock.speedMultiplier==3 && clock.nextAnimation==-1 && clock.loop && clock.rootMotion &&
                !clock.directionalMotion && clock.cachedRoot==std::array<float,3>{7,8,9} && clock.rootHeight==77 && flags==0x80000825,
            "Commit reads live multiplier/preserves cache and flag effects; newly set blocker does not rerun guards");
    if(dump) std::cout<<"reload "<<clock.animation<<' '<<clock.startMs<<' '<<clock.endMs<<' '<<bits(clock.cursor)<<' '
        <<bits(clock.rate)<<' '<<clock.speedMultiplier<<' '<<clock.nextAnimation<<' '<<clock.loop<<' '<<clock.rootMotion<<' '
        <<clock.directionalMotion<<' '<<bits(clock.cachedRoot[0])<<' '<<bits(clock.cachedRoot[1])<<' '<<bits(clock.cachedRoot[2])
        <<' '<<bits(clock.rootHeight)<<' '<<flags<<' '<<weapon.reloads<<'\n';
    // Guard rejection must not even look up an unavailable clip or query weapon.
    const auto priorQueries=weapon.queries;
    require(session.select(clock, flags, {999,1,true,true,false}, weapon)==RetailAnimationSelection::rejected && weapon.queries==priorQueries,
            "Selection guards precede catalogue getters and live weapon operations");
}
void reloadBeforeRateValidation(bool dump) {
    Session session; const auto& catalog = session.globals.catalog(); auto source=model(); Scene scene(source);
    RetailAnimationClock clock; uint32_t flags=5; RetailActorAnimationBinding binding(catalog,scene,clock,flags);
    clock.animation=67;clock.startMs=700;clock.endMs=800;clock.cursor=44;clock.rate=2;clock.loop=true;
    clock.speedMultiplier=2;clock.cachedRoot={1,2,3};clock.rootHeight=4;
    Weapon weapon;weapon.type=7;
    weapon.callback=[&] {
        require(clock.animation==67 && clock.speedMultiplier==2 && clock.cursor==44,
                "Overflow regression reload must observe unchanged live pre-commit state");
        clock.speedMultiplier=1;
    };
    const auto maximum=std::numeric_limits<float>::max();
    RetailAnimationSelection selected;
    try { selected=session.select(clock, flags, {164,maximum,true,true,false}, weapon); }
    catch(const std::runtime_error&) {
        require(weapon.reloads==1,"Accepted rate validation ran before required live reload");
        throw;
    }
    require(selected==RetailAnimationSelection::accepted && weapon.reloads==1 && weapon.queries==1 &&
                clock.animation==164 && clock.startMs==164000 && clock.endMs==164101 && clock.cursor==0 &&
                bits(clock.rate)==0x7f7fffff && clock.speedMultiplier==1 && clock.nextAnimation==-1 &&
                clock.loop && clock.rootMotion && !clock.directionalMotion &&
                clock.cachedRoot==std::array<float,3>{1,2,3} && clock.rootHeight==4 && flags==0x80000005,
            "Old multiplier overflow must not block a finite accepted rate after live reload");
    if(dump) std::cout<<"reload_overflow "<<clock.animation<<' '<<clock.startMs<<' '<<clock.endMs<<' '<<bits(clock.cursor)<<' '
        <<bits(clock.rate)<<' '<<clock.speedMultiplier<<' '<<clock.nextAnimation<<' '<<clock.loop<<' '<<clock.rootMotion<<' '
        <<clock.directionalMotion<<' '<<bits(clock.cachedRoot[0])<<' '<<bits(clock.cachedRoot[1])<<' '<<bits(clock.cachedRoot[2])
        <<' '<<bits(clock.rootHeight)<<' '<<flags<<' '<<weapon.reloads<<'\n';
    clock.animation=67;clock.cursor=44;clock.loop=true;clock.speedMultiplier=2;flags=5;
    weapon.reloads=0;weapon.queries=0;weapon.callback=[] {};
    bool failed=false;
    try { session.select(clock, flags, {164,maximum,true,true,false}, weapon); }
    catch(const std::runtime_error& error) { failed=std::string_view(error.what())=="Animation rate overflow."; }
    require(failed && weapon.reloads==1 && weapon.queries==1,
            "Finite-rate checks remain enforced AFTER live reload when the actual multiplier still overflows");
}
void supplied(const std::filesystem::path& directory,bool dump) {
    ResourceFileSystem assets(directory); CityAnimationLibraries libraries(assets);
    const auto library=libraries.require(retailActorAnimationResource);
    const auto entries=std::make_shared<const RetailActorAnimationCatalog>(cityAnimationCatalog(*library));
    const auto& catalog=*entries;
    require(catalog.clips().size()==213 && catalog.find("move_run")==188 && catalog.find("move_walk")==202 &&
                catalog.find("move_turn")==201 && catalog.find("move_walk_to_idle")==212 &&
                catalog.find("move_idle")==165 && catalog.find("MOVE_WALK")==-1,
            "Actual player IDs are source catalogue facts, not hardcoded runtime mapping");
    for(const auto& name:{"char_pthug.bdae","char_pthug_jail.bdae"}) {
        const auto decoded=loadRetailActorSceneSource(assets,name);const auto& source=decoded->model;Scene scene(source);
        const Session session(entries,library,std::make_shared<RetailActorScene>(decoded));
        const auto sourceRoot=size_t(std::find_if(source.nodes.begin(),source.nodes.end(),
            [](const auto& node) { return node.name=="Bip01-node"; })-source.nodes.begin());
        RetailAnimationClock clock;uint32_t flags=0;
        RetailActorAnimationBinding binding(catalog,scene,clock,flags);Weapon weapon;size_t keys=0,checked=0;
        for(size_t i=0;i<catalog.clips().size();++i) {
            const auto& c=catalog.at(static_cast<int32_t>(i));const auto& root=binding.rootChannel(static_cast<int32_t>(i));
            keys+=root.keys.size(); require(root.node==sourceRoot && root.target=="Bip01-node",
                "Every actual catalogue root resolves to the loaded player source UID and separate live root");
            clock=RetailAnimationClock{};
            session.select(clock, flags, {static_cast<int32_t>(i),1,true,true,false}, weapon);
            require(clock.startMs==c.source->startMs && clock.endMs==c.source->endMs && clock.cachedRoot==std::array<float,3>{},
                    "Constructor zero cache and each original interval retained across all supplied IDs");
            if(dump && std::string_view(name)=="char_pthug.bdae")
                std::cout<<"clip "<<i<<' '<<c.source->startMs<<' '<<c.source->endMs<<' '<<c.name<<'\n';
            for(uint32_t t:{0u,1u,c.durationMs-1}) {
                const auto sampled=session.pose->evaluate(static_cast<int32_t>(t),c.source->startMs+static_cast<int32_t>(t));
                require(std::isfinite(sampled[0]) && std::isfinite(sampled[1]) && std::isfinite(sampled[2]),
                        "Every root of the bound animator is finite");
                if(dump && std::string_view(name)=="char_pthug.bdae")
                    std::cout<<"root "<<i<<' '<<t<<' '<<bits(sampled[0])<<' '<<bits(sampled[1])<<' '<<bits(sampled[2])<<'\n';
                ++checked;
            }
        }
        std::cout<<name<<": "<<catalog.clips().size()<<" indexed roots, "<<keys<<" root keys, "<<checked<<" samples; root source node "
                 <<sourceRoot<<".\n";
    }
}
}
int main(int argc,char** argv) {
    try {
        const bool dump=argc>=2 && std::string_view(argv[argc-1])=="--oracle-dump";
        catalogIdentity();bindingAndCache();liveReload(dump);reloadBeforeRateValidation(dump);
        if(argc>=2 && std::string_view(argv[1])!="--oracle-dump") supplied(argv[1],dump);
        std::cout<<"Retail actor animation binding fixtures passed.\n";return 0;
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
}
