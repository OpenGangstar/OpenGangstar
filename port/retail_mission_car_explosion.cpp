#include "retail_mission_car_explosion.h"

#include "retail_physics.h"
#include "retail_script_error.h"
#include "retail_weapon_effects.h"
#include "retail_world_load.h"

#include <cmath>
#include <memory>
#include <optional>
#include <stdexcept>

namespace {
using Victim = RetailCityExplosionVictim;

[[noreturn]] void stop(const Victim& victim, const std::string& what)
{
    throw RetailScriptError("unbound host: Explosion::applyExplosionDamage 0x0032f769 (" + victim.name + ": " + what +
                            ")");
}

// Whether a point lies within `margin` of the query box (position -/+ radius, in cm).
bool nearBox(const std::array<float, 3>& point, const std::array<float, 3>& position, float radius, float margin)
{
    const float reach = radius + margin;
    return point[0] >= position[0] - reach && point[0] <= position[0] + reach && point[1] >= position[1] - reach &&
           point[1] <= position[1] + reach;
}

// OG-477: retailApplyExplosionDamage's factor (radius - |victim - source|) / radius in single precision (the victim's
// GetPosition first): at or below 0 the amount is (int)(damage * 0) = 0 for any damage.
bool vehicleUnharmed(const std::array<float, 3>& victim, const std::array<float, 3>& source, float radius)
{
    const float dx = victim[0] - source[0], dy = victim[1] - source[1], dz = victim[2] - source[2];
    return (radius - std::sqrt(dx * dx + dy * dy + dz * dz)) / radius <= 0.0f;
}

// The victims' identities as LevelObject tokens: retailApplyExplosionDamage only compares and passes them back.
RetailEffectObject token(const Victim& victim)
{
    return reinterpret_cast<RetailEffectObject>(const_cast<Victim*>(&victim));
}
} // namespace

std::vector<std::size_t> retailCityExplosionQuery(const std::vector<Victim>& victims,
                                                  const std::array<float, 3>& position, float radius)
{
    // A scratch PhysicAttributes::s_world (InitWorld 0x31a951: bounds [-2000, 2000]^2 m) with each Character's
    // circle: radius 0.5 m at its position / 100 (PlayerTest(b2World*) 0x303701; RetailActorPhysics).
    // OG-488: built on the heap (its b2World made a 102 KiB Debug stack frame), at the same point, freed at the
    // same scope exit.
    const std::unique_ptr<RetailPhysicAttributesWorld> scratchOwner(new RetailPhysicAttributesWorld);
    auto& scratch = *scratchOwner;
    auto& world = scratch.world();
    std::vector<RetailPhysicsOwnerState> owners(victims.size());
    std::vector<std::unique_ptr<RetailPhysicsBodyData>> data;
    for (std::size_t i = 0; i < victims.size(); ++i) {
        const auto& victim = victims[i];
        if (victim.kind == Victim::Kind::vehicle) {
            // OG-477: a Vehicle at or beyond `radius` from the source takes amount 0 (0x32f7ee..0x32f80a: the factor
            // clamps at 0), and Vehicle::applyDamage 0x30a2e1 (vt+0x84) then stores health - 0 (0x30a2f2), whether or
            // not +4 bit 2 is set; its category (3) is not 5, so the dead-in-vehicle branch is not reached either. Its
            // shapes change nothing however many the query returns: it is left out (no shapes needed).
            if (vehicleUnharmed(victim.position, position, radius)) continue;
            if (nearBox(victim.position, position, radius, retailCityExplosionVehicleReachCm))
                stop(victim, "a Vehicle, whose Box2D bodies (Vehicle::CreateBody) CityRender does not keep");
            continue;
        }
        // OG-426: a seated player's circle stays in the broad phase where it got in (Character::removeCollisions
        // only clears the filter, b2World::Query ignores filters): it is queried like an on-foot one.
        owners[i].levelCategory = victim.kind == Victim::Kind::player ? 8 : 5;
        b2BodyDef definition;
        definition.position.Set(victim.position[0] / 100.0f, victim.position[1] / 100.0f);
        auto* body = world.CreateBody(&definition);
        if (!body) throw std::runtime_error("Explosion::applyExplosionDamage: could not create a scratch body.");
        b2CircleDef circle;
        circle.radius = 0.5f;
        if (!body->CreateShape(&circle))
            throw std::runtime_error("Explosion::applyExplosionDamage: could not create a scratch circle.");
        data.push_back(std::make_unique<RetailPhysicsBodyData>(
            RetailPhysicsBodyData{&owners[i], std::nullopt, {0, 0, 0, 0}, false}));
        body->SetUserData(data.back().get());
    }
    // 0x32f7a0..0x32f7d6: (position -/+ radius) / 100 in single precision, as retailApplyExplosionDamage.
    const auto found = retailExplosionQueryOwners(
        world, (position[0] - radius) / 100.0f, (position[1] - radius) / 100.0f, (radius + position[0]) / 100.0f,
        (radius + position[1]) / 100.0f, [&](const RetailPhysicsOwnerState& owner) {
            return token(victims[static_cast<std::size_t>(&owner - owners.data())]);
        });
    std::vector<std::size_t> out;
    for (const auto object : found) {
        if (!object) continue;
        out.push_back(static_cast<std::size_t>(reinterpret_cast<const Victim*>(object) - victims.data()));
    }
    return out;
}

void retailCityExplosionPreflight(const std::vector<Victim>& victims, const std::array<float, 3>& position, float radius)
{
    for (const auto index : retailCityExplosionQuery(victims, position, radius)) {
        const auto& victim = victims[index];
        switch (victim.kind) {
        case Victim::Kind::player:
            if (!victim.health) throw std::logic_error("Explosion victim player without PlayerTest +0xe0.");
            break;
        case Victim::Kind::pedestrian:
            stop(victim, "an ambient pedestrian: NPC::applyDamage 0x002fed91 has no CityRender health word");
        case Victim::Kind::npc:
            if (!victim.health) throw std::logic_error("Explosion victim NPC without its health word.");
            if (victim.flags240 & 0x10000u)
                stop(victim, "an NPC in a vehicle (+236 bit 0x10000): the dead-in-vehicle branch 0x0032f8fe");
            if ((victim.flags4 & 4u) && *victim.health > 0)
                stop(victim, "EvNPC 9 of a live NPC reaches its NPCController::onEvent 0x0034228d, which the "
                             "CityPlayback melee AI does not keep");
            break;
        case Victim::Kind::vehicle:
            throw std::logic_error("retailCityExplosionQuery returned a Vehicle.");
        }
    }
}

void retailCityApplyExplosionDamage(std::vector<Victim>& victims, const RetailCityExplosionReceivers& receivers,
                                    const std::array<float, 3>& sourcePosition, float radius, std::int32_t damage)
{
    retailCityExplosionPreflight(victims, sourcePosition, radius);
    if (!receivers.wantedLevelManager || !receivers.stayBetween)
        throw std::logic_error("Explosion::applyExplosionDamage: the EvNPC receivers are not bound.");
    if (!receivers.vehicleApplyDamage || !receivers.recordDamage)
        for (const auto index : retailCityExplosionQuery(victims, sourcePosition, radius))
            if (victims[index].kind == Victim::Kind::player && victims[index].seated)
                throw std::logic_error("Explosion::applyExplosionDamage: the seated player's Vehicle::applyDamage / "
                                       "AchievementManager::recordDamage are not bound.");

    // The source (the exploding car) is its own token: it is never a victim (Vehicles have no scratch body).
    static const char sourceIdentity = 0;
    const auto source = reinterpret_cast<RetailEffectObject>(const_cast<char*>(&sourceIdentity));

    struct Host final : RetailExplosionHost {
        std::vector<Victim>& victims;
        const RetailCityExplosionReceivers& receivers;
        RetailEffectObject source;
        std::array<float, 3> sourcePosition;
        Host(std::vector<Victim>& v, const RetailCityExplosionReceivers& r, RetailEffectObject s,
             const std::array<float, 3>& p)
            : victims(v), receivers(r), source(s), sourcePosition(p) {}

        Victim& victim(RetailEffectObject object)
        {
            auto* found = reinterpret_cast<Victim*>(object);
            if (found < victims.data() || found >= victims.data() + victims.size())
                throw std::logic_error("Explosion::applyExplosionDamage: an object that is no CityRender victim.");
            return *found;
        }
        std::vector<RetailEffectObject> queryOwners(float lowerX, float lowerY, float upperX, float upperY) override
        {
            // retailCityExplosionQuery forms the same box from the same position and radius.
            (void)lowerX, (void)lowerY, (void)upperX, (void)upperY;
            std::vector<RetailEffectObject> out;
            for (const auto index : retailCityExplosionQuery(victims, sourcePosition, radius))
                out.push_back(token(victims[index]));
            return out;
        }
        RetailEffectPoint objectPosition(RetailEffectObject object) override
        {
            if (object == source) return sourcePosition; // Vehicle vt+0x30 GetPosition
            return victim(object).position;              // Character vt+0x30 GetPosition
        }
        static void subtract(Victim& v, std::int32_t amount)
        {
            const auto value = static_cast<std::int64_t>(*v.health) - amount;
            *v.health = static_cast<std::int32_t>(v.zeroIsDead && value < 0 ? 0 : value);
        }
        void objectApplyDamage(RetailEffectObject object, std::int32_t amount, RetailEffectObject from,
                               bool flag) override
        {
            if (from || !flag) throw std::logic_error("Explosion::applyExplosionDamage passes (amount, NULL, true).");
            auto& v = victim(object);
            switch (v.kind) {
            case Victim::Kind::player:
                // PlayerTest::applyDamage 0x30142d: exitSniping returns (no SniperControlHandler is ever current
                // in production); +382 is PlayerTest(b2World*)'s 0.
                if (v.seated) {
                    // OG-426: seated (+0xf0 bit 0x400, 0x30146e; +0xc0 non-NULL, 0x3014ac): the vehicle's
                    // applyDamage vt+0x84 with (amount, source, bool) (0x3014b0..0x3014bc), then
                    // AchievementManager::recordDamage(amount) (0x3014c6). +0xe0 is not written.
                    receivers.vehicleApplyDamage(amount);
                    receivers.recordDamage(amount);
                    return;
                }
                // On foot: the bool argument is 1, so the armor is skipped (0x301488 cmp r8, #0) and
                // +0xe0 -= amount (0x301496..0x30149c).
                subtract(v, amount);
                return;
            case Victim::Kind::npc:
                // NPC::applyDamage 0x2fed91: only with +4 bit 2 (0x2fed96 lsls #0x1d).
                if (!(v.flags4 & 4u)) return;
                subtract(v, amount); // 0x2fed9a..0x2feda0 +0xdc
                // NPC::notifyAttacked 0x2fed45 with a NULL source: no SetTarget; EvNPC {16, 9, this}. Its receivers
                // in attach order: WantedLevelManager (world load), the StayBetween conditions; the NPC's own
                // controller was removed at its death (a live one is a preflight stop).
                receivers.wantedLevelManager(9, v.npcCategory);
                receivers.stayBetween(v.name);
                return;
            default:
                throw std::logic_error("Explosion::applyExplosionDamage: a preflight-excluded victim was damaged.");
            }
        }
        std::int32_t objectCategory(RetailEffectObject object) override
        {
            return victim(object).kind == Victim::Kind::player ? 8 : 5; // LevelObject::s_type[objectType]
        }
        std::uint32_t objectFlags240(RetailEffectObject object) override { return victim(object).flags240; }
        std::int32_t objectHealth(RetailEffectObject object) override { return *victim(object).health; }
        // The dead-in-vehicle branch (0x32f8fe..) is a preflight stop: none of these is reached.
        std::uint32_t objectFlags4(RetailEffectObject) override { unreached("LevelObject +4"); }
        void storeObjectFlags4(RetailEffectObject, std::uint32_t) override { unreached("LevelObject +4 store"); }
        void* objectSceneNode(RetailEffectObject) override { unreached("LevelObject +16"); }
        void* objectShadowNode(RetailEffectObject) override { unreached("Character +176"); }
        bool objectIsPlayer(RetailEffectObject) override { unreached("Character::isPlayer"); }
        RetailEffectObject lockTarget() override { unreached("Lock::getInstance()->target"); }
        void lockClearTarget() override { unreached("Lock::setTarget"); }
        void setNodeVisible(void*, bool) override { unreached("ISceneNode::setVisible"); }
        void loadExplosion(RetailExplosionGlobals&) override { unreached("Explosion::loadExplosion"); }
        void setNodePosition(void*, const RetailEffectPoint&) override { unreached("ISceneNode::setPosition"); }
        void updateNodeAbsolutePosition(void*, bool) override { unreached("ISceneNode::updateAbsolutePosition"); }
        void setMaterialFlag(void*, std::uint32_t, bool) override { unreached("GS3DStuff::SetMaterialFlag"); }
        bool restartExplosionTimeline(void*) override { unreached("the explosion timeline"); }
        [[noreturn]] static void unreached(const char* what)
        {
            throw std::logic_error(std::string("Explosion::applyExplosionDamage reached ") + what +
                                   " outside its preflight.");
        }
        float radius = 0;
    } host(victims, receivers, source, sourcePosition);
    host.radius = radius;
    retailApplyExplosionDamage(host, source, sourcePosition, radius, damage);
}
