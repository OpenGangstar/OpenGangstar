// OG-143 combat replay: every case was executed in the ORIGINAL retail ARM code
// (port/build/reviews/OG-143/og143_*.py, unicorn) and the fixtures hold only the
// resulting numbers. Each case rebuilds the same world in a recording fake of the
// required interfaces, runs the native port and compares the ordered calls and
// the resulting state word for word.
#include "retail_npc.h"
#include "retail_weapon_effects.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "retail_combat_original.inc"
#include "retail_weapon_effects_original.inc"
#include "retail_factions_original.inc"

namespace {
using Words = std::vector<std::uint32_t>;
float F(std::uint32_t v) { float f; std::memcpy(&f, &v, 4); return f; }
std::uint32_t B(float f) { std::uint32_t v; std::memcpy(&v, &f, 4); return v; }
std::int32_t S(std::uint32_t v) { return static_cast<std::int32_t>(v); }
// The original's libgcc soft-float returns the default quiet NaN 0x7fc00000 for an
// invalid operation; x86 SSE returns 0xffc00000. Recorded NaNs are canonical.
std::uint32_t CB(float f) { return f != f ? 0x7fc00000u : B(f); }

// Trace opcodes (og143_oracle.py OP).
enum Op : std::uint32_t {
    SETANIM = 1, GOIDLE, RUNTO, SETTARGET, GOTOVEH, RAISE, PLAY, PUNCHED, APPLYDMG, SHOOTED, CASTRAY, WSHOOT, WPROJ,
    WRELOAD, WREADY, HITWARN, SETROT, REMOVECOLL, RESETCOLL, HIDE, SETHITBYCAR, SHADOWVIS, HIJACK, POSINVEH, EXITVEH,
    GETINVEH, CLOSEDOOR, THROWOUT, ADDAI_NPC, ADDAI_VEH, UNLOCK, PCLEARHIT, BSGRAB, MATFLAG, ADDROOT, VIS, SETPOS,
    UPDABS, TIMELINE, REMOVEDESTROY, CREATEWEAPON, HANDREMOVEALL, HANDADD, CHARDIE, DROP, PSETTARGET0, TURNTOWARD,
    SETDEST, CHARRUNTO, MOBILIZE, VFLAG80, VAITARGET, COPY776, ATTACKABLE, GETREALTIME, VSHOOT,
    QUERY = 60, LOADEXPL, LOCKCLEAR, PHYSINFO, REPARENT, CREATEBODY, CREATESHAPE, MASS, BODYDATA, GOMADD, ONGROUND,
    ROCKETLAUNCHED, ROCKETSETPOS, GETHEIGHT,
    IMPACTVIS = 80, IMPACTPOS, IMPACTROT, IMPACTUPD, IMPACTTL, CAMERA, MATERIAL, DRAW, REGISTER
};

// Configuration layout (og143_world.py SELF / WORLD / OBJ / WPN).
enum Self {
    S_category, S_cat428, S_faction, S_flags356, S_flags240, S_anim, S_next, S_punch, S_p228, S_kick, S_acc, S_h156,
    S_target, S_px, S_py, S_pz, S_fx, S_fy, S_fz, S_rx, S_ry, S_rz, S_qx, S_qy, S_qz, S_qw, S_dead, S_isPlayer,
    S_weapon, S_wtype, S_lhand, S_rhand, S_remember, S_targeting, S_a340, S_a344, S_a396, S_a400, S_a404, S_a408,
    S_t432, S_r436, S_cash, S_driver, S_outside, S_spec165, S_spec188, S_spec202, S_seat, S_id, S_count
};
enum World {
    W_player, W_pvehicle, W_p372, W_pflags240, W_p417, W_attackable, W_unarmedRange, W_now, W_bloodOn, W_bloodPool,
    W_bloodSplash, W_grabNode, W_timeline, W_castBlocked, W_cpx, W_cpy, W_cpz, W_cnx, W_cny, W_cnz, W_castHit, W_camx,
    W_camy, W_camz, W_lookx, W_looky, W_lookz, W_friendly, W_seatAnim, W_seatImmobile, W_seatDriver, W_seatNamed,
    W_seat344, W_seatAiTarget, W_create0, W_createN, W_fist0, W_count = W_fist0 + 7
};
enum Obj { O_id, O_category, O_x, O_y, O_z, O_anim, O_dead, O_flags4, O_faction, O_health, O_vehicle, O_mflags,
           O_driver, O_count };
enum Wpn { P_id, P_type, P_clip, P_range, P_cone, P_damage, P_flags58, P_flags4, P_metatype, P_ready, P_x, P_y, P_z,
           P_node, P_secondary, P_count };
constexpr std::size_t HEAD = 8, NOBJ = 8, NWPN = 6, NRAND = 24;

RetailLevelObject *ident(std::uint32_t id) {
    return id ? reinterpret_cast<RetailLevelObject *>(static_cast<std::uintptr_t>(id) * 64u) : nullptr;
}
std::uint32_t idOf(const void *p) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p) / 64u); }
void *nodeId(std::uint32_t id) { return id ? reinterpret_cast<void *>(static_cast<std::uintptr_t>(id) * 64u) : nullptr; }

int failures = 0;
void fail(const std::string &what) {
    if (++failures < 30)
        std::printf("FAIL %s\n", what.c_str());
}

struct Config {
    Words head, self, world;
    std::vector<Words> objs, wpns;
    std::vector<std::uint32_t> rand;
};

Config decode(const std::uint32_t *&p) {
    Config c;
    c.head.assign(p, p + HEAD); p += HEAD;
    c.self.assign(p, p + S_count); p += S_count;
    c.world.assign(p, p + W_count); p += W_count;
    const std::uint32_t no = *p++;
    for (std::size_t i = 0; i < NOBJ; ++i, p += O_count)
        if (i < no) c.objs.emplace_back(p, p + O_count);
    const std::uint32_t nw = *p++;
    for (std::size_t i = 0; i < NWPN; ++i, p += P_count)
        if (i < nw) c.wpns.emplace_back(p, p + P_count);
    const std::uint32_t nr = *p++;
    c.rand.assign(p, p + nr); p += NRAND;
    return c;
}

// ---- The recording fake (one NPC, its weapons and the objects around it).
struct FakeWeapon final : RetailCombatWeapon {
    Words w;
    std::vector<Words> *trace = nullptr;
    std::int32_t weaponType() override { return S(w[P_type]); }
    std::int32_t clip() override { return S(w[P_clip]); }
    std::int32_t range() override { return S(w[P_range]); }
    std::int32_t cone() override { return S(w[P_cone]); }
    std::int32_t damage() override { return S(w[P_damage]); }
    bool isDouble() override { return (w[P_flags58] & 1u) != 0; }
    bool isReady(bool npc) override { trace->push_back({WREADY, w[P_id], npc ? 1u : 0u}); return w[P_ready] != 0; }
    RetailCombatPoint position() override { return {F(w[P_x]), F(w[P_y]), F(w[P_z])}; }
    void shoot(bool blocked, const RetailCombatPoint &t, RetailCombatPoint &n) override {
        trace->push_back({WSHOOT, w[P_id], blocked ? 1u : 0u, B(t[0]), B(t[1]), B(t[2]), B(n[0]), B(n[1]), B(n[2])});
    }
    void shootProjectile(const RetailCombatPoint &d) override {
        trace->push_back({WPROJ, w[P_id], B(d[0]), B(d[1]), B(d[2])});
    }
    void reloadRocket() override { trace->push_back({WRELOAD, w[P_id]}); }
    void *sceneNode() override { return nodeId(w[P_node]); }
    void *secondaryNode() override { return nodeId(w[P_secondary]); }
    std::uint32_t flags4() override { return w[P_flags4]; }
    std::int32_t metatype() override { return S(w[P_metatype]); }
};

struct FakeSeat final : RetailCombatSeatVehicle {
    std::vector<Words> *trace = nullptr;
    std::uint32_t id = 0, flags4 = 0x11, aiTargetId = 0, f344 = 0, v776 = 0;
    std::int32_t seated = 0;
    bool immobile = false, isNamed = false;
    std::uint32_t driverId = 0;
    std::int32_t seatedAnimation() override { return seated; }
    bool immobilized() override { return immobile; }
    void mobilize() override { trace->push_back({MOBILIZE}); }
    RetailCombatObject driver() override { return ident(driverId); }
    bool named() override { return isNamed; }
    void setFlags4Bit80() override { flags4 |= 0x80u; }
    void setAiTarget(RetailCombatObject o) override { aiTargetId = idOf(o); }
    RetailCombatObject aiTarget() override { return ident(aiTargetId); }
    std::uint32_t &flags344() override { return f344; }
    void copy188To776() override { v776 = 0x188188; }
    RetailCombatObject object() override { return ident(id); }
};

struct Fake final : RetailNpcCombat, RetailNpcCombatHost {
    FakeSeat seat;
    Config c;
    std::vector<Words> trace;
    std::map<std::uint32_t, FakeWeapon> weapons;
    std::map<std::uint32_t, Words> objs;
    std::uint32_t selfId;
    // live self words
    std::uint32_t flags240, flags356;
    std::int32_t anim, next, punch, p228, kick, acc, a340, a344, a396, a400;
    float t432;
    bool r436;
    std::uint32_t target, weapon, remember;
    std::array<float, 4> rotation;
    std::size_t randPos = 0;
    bool p424set = false, p424 = false;

    explicit Fake(Config cfg) : c(std::move(cfg)) {
        const Words &s = c.self;
        selfId = s[S_id] ? s[S_id] : 1;
        flags240 = s[S_flags240]; flags356 = s[S_flags356];
        anim = S(s[S_anim]); next = S(s[S_next]); punch = S(s[S_punch]); p228 = S(s[S_p228]); kick = S(s[S_kick]);
        acc = S(s[S_acc]); a340 = S(s[S_a340]); a344 = S(s[S_a344]); a396 = S(s[S_a396]); a400 = S(s[S_a400]);
        t432 = F(s[S_t432]); r436 = (s[S_r436] & 255) != 0;
        target = s[S_target]; weapon = s[S_weapon]; remember = s[S_remember];
        rotation = {F(s[S_qx]), F(s[S_qy]), F(s[S_qz]), F(s[S_qw])};
        for (auto &w : c.wpns) { auto &fw = weapons[w[P_id]]; fw.w = w; fw.trace = &trace; }
        for (auto &o : c.objs) objs[o[O_id]] = o;
        seat.trace = &trace;
        seat.id = s[S_seat];
        seat.seated = S(c.world[W_seatAnim]);
        seat.immobile = (c.world[W_seatImmobile] & 255) != 0;
        seat.isNamed = c.world[W_seatNamed] != 0;
        seat.driverId = c.world[W_seatDriver];
        seat.aiTargetId = c.world[W_seatAiTarget];
        seat.f344 = c.world[W_seat344];
    }
    void log(Words w) { trace.push_back(std::move(w)); }
    const Words &obj(RetailCombatObject o) {
        auto it = objs.find(idOf(o));
        if (it == objs.end()) throw std::runtime_error("unknown object " + std::to_string(idOf(o)));
        return it->second;
    }
    bool isSelf(RetailCombatObject o) const { return idOf(o) == selfId; }

    // ---- RetailCharacterCombat
    std::uint32_t &combatFlags240() override { return flags240; }
    std::int32_t combatAnimation() override { return anim; }
    std::int32_t &combatNextAnimation() override { return next; }
    std::int32_t &combatPunchIndex() override { return punch; }
    std::int32_t &combatPunchLast() override { return p228; }
    std::int32_t &combatKickIndex() override { return kick; }
    std::int32_t &combatAccuracy() override { return acc; }
    float combatHeight156() override { return F(c.self[S_h156]); }
    RetailCombatObject combatSelf() override { return ident(selfId); }
    RetailCombatObject combatTarget() override { return ident(target); }
    std::int32_t combatCategory() override { return S(c.self[S_category]); }
    std::int32_t combatCategory428() override { return S(c.self[S_cat428]); }
    std::int32_t combatFaction() override { return S(c.self[S_faction]); }
    std::uint32_t combatFlags356() override { return flags356; }
    bool combatSetAnimation(std::int32_t id, float speed, bool loop, bool root, bool dir) override {
        log({SETANIM, selfId, static_cast<std::uint32_t>(id), B(speed), loop ? 1u : 0u, root ? 1u : 0u, dir ? 1u : 0u});
        anim = id;
        return true;
    }
    RetailCombatWeapon *combatWeaponOrNull() override {
        if (!weapon) return nullptr;
        return &weapons.at(weapon);
    }
    RetailCombatPoint combatPosition() override { return {F(c.self[S_px]), F(c.self[S_py]), F(c.self[S_pz])}; }
    RetailCombatPoint combatFront() override { return {F(c.self[S_fx]), F(c.self[S_fy]), F(c.self[S_fz])}; }
    RetailCombatPoint combatRight() override { return {F(c.self[S_rx]), F(c.self[S_ry]), F(c.self[S_rz])}; }
    RetailActorHeadingQuaternion combatRotation() override { return rotation; }
    void combatSetRotation(const RetailActorHeadingQuaternion &q) override {
        log({SETROT, B(q[0]), B(q[1]), B(q[2]), B(q[3])});
        rotation = q;
    }
    std::int32_t combatSpecificAnimation(std::int32_t i) override {
        if (i == 165) return S(c.self[S_spec165]);
        if (i == 188) return S(c.self[S_spec188]);
        if (i == 202) return S(c.self[S_spec202]);
        return i;
    }
    RetailCharacterCombatContext *context = nullptr;
    bool combatShoot(float speed, bool pressed) override {
        log({VSHOOT, selfId, B(speed), pressed ? 1u : 0u});
        return retailCharacterShoot(*context, speed, pressed);
    }
    bool combatIsPlayer() override { return c.world[W_player] == selfId; }
    bool combatIsDead() override { return c.self[S_dead] != 0; }
    void combatGoToIdle() override { log({GOIDLE}); }
    void combatRunToLocation(const RetailCombatPoint &p) override { log({RUNTO, selfId, B(p[0]), B(p[1]), B(p[2])}); }
    void combatRemoveCollisions() override { log({REMOVECOLL}); }
    void combatResetCollisions() override { log({RESETCOLL}); }
    void combatHide() override { log({HIDE}); }
    void combatSetNpcHitByCar(bool b) override { log({SETHITBYCAR, b ? 1u : 0u}); }
    void combatShadowSetVisible(bool b) override { log({SHADOWVIS, b ? 1u : 0u}); }
    void combatHijacked() override { log({HIJACK}); }
    void combatPositionInVehicle(bool b) override { log({POSINVEH, b ? 1u : 0u}); }
    void combatExitVehicle(bool b) override { log({EXITVEH, b ? 1u : 0u}); }
    void combatGetInVehicle(bool b) override { log({GETINVEH, b ? 1u : 0u}); }
    void combatCloseVehicleDoorFromInside(bool b) override { log({CLOSEDOOR, b ? 1u : 0u}); }
    void combatThrowOutDriver(bool b) override { log({THROWOUT, b ? 1u : 0u}); }
    RetailCombatSeatVehicle &combatVehicle() override {
        if (!seat.id) throw std::runtime_error("no Character+188 vehicle");
        return seat;
    }
    // ---- RetailNpcCombat
    std::uint32_t &npcFlags356() override { return flags356; }
    RetailCombatWeapon *npcWeaponField() override { return combatWeaponOrNull(); }
    void npcRemoveAndDestroyWeapon() override { log({REMOVEDESTROY, weapon}); weapon = 0; }
    void npcCreateWeapon(std::int32_t type) override {
        log({CREATEWEAPON, static_cast<std::uint32_t>(type)});
        weapon = type == 0 ? c.world[W_create0] : c.world[W_createN];
        if (weapon && !weapons.count(weapon)) weapon = 0;
    }
    std::int32_t npcWeaponType() override { return S(c.self[S_wtype]); }
    void *npcLeftHand() override { return nodeId(c.self[S_lhand]); }
    void *npcRightHand() override { return nodeId(c.self[S_rhand]); }
    RetailCombatObject npcRememberedTarget() override { return ident(remember); }
    void npcSetRememberedTarget(RetailCombatObject o) override { remember = idOf(o); }
    RetailCombatObject npcTargetingCharacter() override { return ident(c.self[S_targeting]); }
    std::int32_t &npcAttackTime() override { return a340; }
    std::int32_t &npcAttackDelay() override { return a344; }
    std::int32_t &npcAttackCount() override { return a396; }
    std::int32_t &npcAttackLimit() override { return a400; }
    std::int32_t npcDelayMinimum() override { return S(c.self[S_a404]); }
    std::int32_t npcDelayMaximum() override { return S(c.self[S_a408]); }
    float &npcTurnStep() override { return t432; }
    bool &npcRun436() override { return r436; }
    std::int32_t npcCashDrop() override { return S(c.self[S_cash]); }
    std::int32_t npcDriverBehavior() override { return S(c.self[S_driver]); }
    void npcStoreTarget(RetailCombatObject o) override { target = idOf(o); }
    void npcSetTarget(RetailCombatObject o) override { log({SETTARGET, selfId, idOf(o)}); target = idOf(o); }
    void npcGoToVehicle(RetailCombatObject v, bool a, bool b, bool cc, bool d) override {
        log({GOTOVEH, idOf(v), a ? 1u : 0u, b ? 1u : 0u, cc ? 1u : 0u, d ? 1u : 0u});
    }
    bool npcIsOutsideSearchRadius() override { return c.self[S_outside] != 0; }
    void npcCharacterDie(bool b) override { log({CHARDIE, b ? 1u : 0u}); }
    void npcSetDestination(const RetailCombatPoint &p, std::int32_t l) override {
        log({SETDEST, B(p[0]), B(p[1]), B(p[2]), static_cast<std::uint32_t>(l)});
    }
    void npcCharacterRunToLocation(const RetailCombatPoint &p) override { log({CHARRUNTO, B(p[0]), B(p[1]), B(p[2])}); }
    void npcTurnToward(const RetailCombatPoint &p) override { log({TURNTOWARD, B(p[0]), B(p[1]), B(p[2])}); }
    // ---- RetailCharacterCombatHost
    std::int32_t combatRand48() override {
        if (randPos >= c.rand.size()) throw std::runtime_error("lrand48 pool exhausted");
        return S(c.rand[randPos++]);
    }
    void combatPlaySound(std::int32_t id) override { log({PLAY, static_cast<std::uint32_t>(id)}); }
    std::uint32_t combatRealTime() override { log({GETREALTIME}); return c.world[W_now]; }
    std::int32_t objectCategory(RetailCombatObject o) override {
        return isSelf(o) ? S(c.self[S_category]) : S(obj(o)[O_category]);
    }
    RetailCombatPoint objectPosition(RetailCombatObject o) override {
        if (isSelf(o)) return combatPosition();
        const Words &w = obj(o);
        return {F(w[O_x]), F(w[O_y]), F(w[O_z])};
    }
    std::int32_t objectAnimation(RetailCombatObject o) override { return isSelf(o) ? anim : S(obj(o)[O_anim]); }
    bool objectIsDead(RetailCombatObject o) override { return isSelf(o) ? combatIsDead() : obj(o)[O_dead] != 0; }
    std::uint32_t objectFlags4(RetailCombatObject o) override { return obj(o)[O_flags4]; }
    std::int32_t objectFaction(RetailCombatObject o) override { return S(obj(o)[O_faction]); }
    void objectPunched(RetailCombatObject v, std::int32_t a, std::int32_t d, RetailCombatObject at) override {
        log({PUNCHED, idOf(v), static_cast<std::uint32_t>(a), static_cast<std::uint32_t>(d), idOf(at)});
    }
    void objectApplyDamage(RetailCombatObject o, std::int32_t n, RetailCombatObject src, bool f) override {
        log({APPLYDMG, idOf(o), static_cast<std::uint32_t>(n), idOf(src), f ? 1u : 0u});
    }
    void objectShooted(RetailCombatObject o, std::int32_t n, RetailCombatObject src) override {
        log({SHOOTED, idOf(o), static_cast<std::uint32_t>(n), idOf(src)});
    }
    bool castRay(RetailCombatObject, const RetailCombatPoint &s, const RetailCombatPoint &r, RetailCombatPoint &pt,
                 RetailCombatPoint &n, RetailCombatObject &hit) override {
        log({CASTRAY, B(s[0]), B(s[1]), B(s[2]), B(r[0]), B(r[1]), B(r[2])});
        pt = {F(c.world[W_cpx]), F(c.world[W_cpy]), F(c.world[W_cpz])};
        n = {F(c.world[W_cnx]), F(c.world[W_cny]), F(c.world[W_cnz])};
        hit = ident(c.world[W_castHit]);
        return c.world[W_castBlocked] != 0;
    }
    RetailCombatObject playerObject() override { return ident(c.world[W_player]); }
    RetailCombatObject playerVehicle() override {
        if (!c.world[W_player]) throw std::runtime_error("no Player");
        if (c.world[W_player] == selfId) return nullptr; // the self Character has no vehicle in these cases
        return ident(obj(ident(c.world[W_player]))[O_vehicle]);
    }
    std::int32_t playerUnknown372() override { return S(c.world[W_p372]); }
    std::uint32_t playerFlags240() override { return c.world[W_pflags240]; }
    void playerClearHitByCar() override { log({PCLEARHIT}); }
    // OG-143's oracle ran Character::shoot with Factions::isFactionFriendly0x2fc009 answering the
    // W_friendly bitmask (bit f = faction f friendly). OG-181: the native shoot reads the ONE
    // RetailFactions table, holding exactly those relations (friendly where the bit is set,
    // neutral elsewhere); a bit above faction 5 has no s_factions slot.
    RetailFactions factionTable;
    const RetailFactions &factions() override {
        if (c.world[W_friendly] >> 6)
            throw std::runtime_error("W_friendly names a faction outside Factions::s_factions[0..5]");
        for (std::int32_t f = 0; f < 6; ++f) {
            if ((c.world[W_friendly] >> f) & 1u)
                factionTable.setFactionAsFriendly(f);
            else
                factionTable.setFactionAsNeutral(f);
        }
        return factionTable;
    }
    RetailCombatPoint cameraPosition() override { return {F(c.world[W_camx]), F(c.world[W_camy]), F(c.world[W_camz])}; }
    RetailCombatPoint cameraLookAt() override { return {F(c.world[W_lookx]), F(c.world[W_looky]), F(c.world[W_lookz])}; }
    void hitWarning(std::int32_t i) override { log({HITWARN, static_cast<std::uint32_t>(i)}); }
    void controlUnlock() override { log({UNLOCK}); }
    void addNpcAi(RetailCombatObject n, std::int32_t s) override { log({ADDAI_NPC, idOf(n), static_cast<std::uint32_t>(s)}); }
    void addVehicleAi(RetailCombatObject v, std::int32_t s) override { log({ADDAI_VEH, idOf(v), static_cast<std::uint32_t>(s)}); }
    void raiseNpcEvent(std::int32_t s, RetailCombatObject n) override { log({RAISE, 16, static_cast<std::uint32_t>(s), idOf(n)}); }
    void raiseNpcDespawn(RetailCombatObject n) override { log({RAISE, 18, 0, idOf(n)}); }
    void *grabBloodSplash(std::int32_t pool) override {
        log({BSGRAB, static_cast<std::uint32_t>(pool)});
        return nodeId(c.world[W_grabNode]);
    }
    void setMaterialFlag(void *n, std::uint32_t f, bool v) override { log({MATFLAG, idOf(n), f, v ? 1u : 0u}); }
    void addToRoot(void *n) override { log({ADDROOT, idOf(n)}); }
    void setNodeVisible(void *n, bool v) override { log({VIS, idOf(n), v ? 1u : 0u}); }
    void setNodePosition(void *n, const RetailCombatPoint &p) override { log({SETPOS, idOf(n), B(p[0]), B(p[1]), B(p[2])}); }
    void updateNodeAbsolutePosition(void *n, bool v) override { log({UPDABS, idOf(n), v ? 1u : 0u}); }
    bool restartBloodSplashTimeline(void *n) override {
        log({TIMELINE, idOf(n), c.world[W_timeline]});
        return c.world[W_timeline] != 0;
    }
    // ---- RetailNpcCombatHost
    RetailCombatObject attackableTarget(RetailCombatObject) override { log({ATTACKABLE}); return ident(c.world[W_attackable]); }
    void handRemoveAll(void *h) override { log({HANDREMOVEALL, idOf(h)}); }
    void handAddChild(void *h, void *m) override { log({HANDADD, idOf(h), idOf(m)}); }
    std::int32_t unarmedRange() override { return S(c.world[W_unarmedRange]); }
    std::int32_t objectHealth(RetailCombatObject o) override { return S(obj(o)[O_health]); }
    RetailCombatObject objectVehicle(RetailCombatObject o) override { return ident(obj(o)[O_vehicle]); }
    std::uint32_t objectMovementFlags(RetailCombatObject o) override { return obj(o)[O_mflags]; }
    RetailCombatObject vehicleDriver(RetailCombatObject v) override { return ident(obj(v)[O_driver]); }
    void raiseNpcDeath(RetailCombatObject n) override { log({RAISE, 17, 0, idOf(n)}); }
    void dropItem(std::int32_t m, const RetailCombatPoint &p, std::int32_t a) override {
        log({DROP, static_cast<std::uint32_t>(m), B(p[0]), B(p[1]), B(p[2]), static_cast<std::uint32_t>(a)});
    }
    bool playerUnknown417() override { return c.world[W_p417] != 0; }
    void setPlayerUnknown424(bool v) override { p424set = true; p424 = v; }
    void playerClearTarget() override { log({PSETTARGET0, 0, 1}); }

    Words state(std::uint32_t ret) {
        Words s{ret, flags240, flags356, static_cast<std::uint32_t>(anim), static_cast<std::uint32_t>(next),
                static_cast<std::uint32_t>(punch), static_cast<std::uint32_t>(p228), static_cast<std::uint32_t>(kick),
                static_cast<std::uint32_t>(acc), static_cast<std::uint32_t>(a340), static_cast<std::uint32_t>(a344),
                static_cast<std::uint32_t>(a396), static_cast<std::uint32_t>(a400), B(t432), r436 ? 1u : 0u, target,
                weapon, remember, static_cast<std::uint32_t>(c.rand.size() - randPos)};
        for (float q : rotation) s.push_back(B(q));
        return s;
    }
};

std::uint32_t runCombat(Fake &f, RetailCharacterGlobals &cg, RetailCharacterCombatGlobals &g) {
    const Words &h = f.c.head;
    RetailCharacterCombatContext cc{f, f, cg, g};
    RetailNpcCombatContext nc{f, f, cg, g};
    f.context = &cc;
    switch (h[0]) {
    case 1: return retailCharacterAttack(cc);
    case 2: return retailCharacterPunch(cc);
    case 3: return retailCharacterKick(cc);
    case 4: return retailCharacterShoot(cc, F(h[1]), h[2] != 0);
    case 5: retailCharacterGoToCombatIdle(cc); return 0;
    case 6: retailCharacterReady(cc, F(h[1])); return 0;
    case 7: retailCharacterSwitchAnimation(cc); return 0;
    case 8: return retailCharacterSwitchMoveAnimation(cc);
    case 9: return retailCharacterSwitchCombatAnimation(cc);
    case 10: retailCharacterShowBloodSplash(cc, {F(h[1]), F(h[2]), F(h[3])}); return 0;
    case 11: return retailCharacterIsFacingTarget(cc, ident(h[1]));
    case 12: return retailCharacterTurnTowardTarget(cc, ident(h[1]), F(h[2]));
    case 13: retailCharacterTurnTowardTarget(cc, F(h[1])); return 0;
    case 14: return retailCharacterIsTargetInRange(cc, F(h[1]), F(h[2]));
    case 15: retailCharacterRunToTarget(cc, S(h[1])); return 0;
    case 20: retailNpcEquipWeapon(nc, h[1] != 0, h[2] != 0); return 0;
    case 21: retailNpcAcquireTarget(nc); return 0;
    case 22: retailNpcArrest(nc); return 0;
    case 23: retailNpcFreeze(nc); return 0;
    case 24: retailNpcFlee(nc, {F(h[1]), F(h[2]), F(h[3])}); return 0;
    case 25: retailNpcFleeDefault(nc); return 0;
    case 26: retailNpcDie(nc, h[1] != 0); return 0;
    case 27: return retailNpcAttackCurrentTarget(nc);
    case 28: retailNpcAttachWeaponToHand(nc, nodeId(h[1]), nodeId(h[2])); return 0;
    case 29: { // combat sequence: attackTarget() per frame, then die(true)
        const std::uint32_t start = f.c.world[W_now];
        std::uint32_t hits = 0;
        for (std::uint32_t k = 0; k < h[1]; ++k) {
            f.c.world[W_now] = start + k * h[2];
            hits += retailNpcAttackCurrentTarget(nc) ? 1u : 0u;
        }
        retailNpcDie(nc, true);
        return hits;
    }
    default: throw std::runtime_error("unknown combat function");
    }
}

Words readList(const std::uint32_t *&p) {
    const std::uint32_t n = *p++;
    Words w(p, p + n);
    p += n;
    return w;
}

std::string dump(const std::vector<Words> &t) {
    std::string s;
    for (auto &r : t) {
        s += "[";
        for (auto v : r) s += std::to_string(v) + ",";
        s += "]";
    }
    return s;
}

int replayCombat() {
    const std::uint32_t *p = retailCombatOriginal;
    const Words base = readList(p); // the shared base configuration; cases list their differences
    const std::uint32_t cases = *p++;
    for (std::uint32_t i = 0; i < cases; ++i) {
        const std::uint32_t pairs = *p++;
        Words words = base;
        for (std::uint32_t k = 0; k < pairs; ++k, p += 2)
            words.at(p[0]) = p[1];
        const std::uint32_t *q = words.data();
        Config cfg = decode(q);
        // expected: trace rows, state, extra (player424 set / value, blood splash id)
        const std::uint32_t rows = *p++;
        std::vector<Words> expected;
        for (std::uint32_t r = 0; r < rows; ++r) expected.push_back(readList(p));
        const Words state = readList(p);
        const Words extra = readList(p);
        Fake f(cfg);
        RetailCharacterGlobals cg;
        cg.bloodOn = cfg.world[W_bloodOn] != 0;
        RetailCharacterCombatGlobals g;
        g.bloodSplashPool = S(cfg.world[W_bloodPool]);
        g.bloodSplash = nodeId(cfg.world[W_bloodSplash]);
        for (std::size_t k = 0; k < 7; ++k) g.fistsCombatSequence[k] = S(cfg.world[W_fist0 + k]);
        std::uint32_t ret = 0;
        try {
            ret = runCombat(f, cg, g);
        } catch (const std::exception &e) {
            fail("case " + std::to_string(i) + " fn " + std::to_string(cfg.head[0]) + " threw " + e.what());
            continue;
        }
        if (f.trace != expected)
            fail("case " + std::to_string(i) + " fn " + std::to_string(cfg.head[0]) + " trace\n  native " +
                 dump(f.trace) + "\n  original " + dump(expected));
        const Words got = f.state(ret & 0xffu);
        Words want = state;
        want[0] &= 0xffu;
        if (got != want)
            fail("case " + std::to_string(i) + " fn " + std::to_string(cfg.head[0]) + " state\n  native " +
                 dump({got}) + "\n  original " + dump({want}));
        Words gotExtra{f.p424set ? 1u : 0u, f.p424 ? 1u : 0u, idOf(g.bloodSplash), 0, 0, 0, 0};
        if (f.seat.id)
            gotExtra = {gotExtra[0], gotExtra[1], gotExtra[2], f.seat.flags4, f.seat.aiTargetId, f.seat.f344, f.seat.v776};
        if (gotExtra != extra)
            fail("case " + std::to_string(i) + " extra " + dump({gotExtra}) + " vs " + dump({extra}));
    }
    std::printf("combat: %u original cases\n", cases);
    return static_cast<int>(cases);
}

// ---- Weapon effects (Rocket / Explosion / BulletTraceManager) ----------------
struct EffectObject {
    std::uint32_t id = 0;
    RetailEffectPoint pos{};
    std::int32_t category = 0, health = 0;
    std::uint32_t flags4 = 0, flags240 = 0, scene = 0, shadow = 0;
    bool player = false;
};

struct EffectsFake final : RetailExplosionHost, RetailRocketHost, RetailBulletTraceHost, RetailBulletTraceSceneNode {
    std::vector<Words> trace;
    std::map<std::uint32_t, EffectObject> objs;
    std::vector<std::uint32_t> order;
    std::uint32_t lock = 0;
    bool explosionNode = false;
    // rocket
    RetailEffectPoint rpos{}, rright{};
    std::uint32_t rflags4 = 0;
    std::int32_t index = 0;
    float ground = 0;
    RetailPhysicsBodyData bodyData{};
    // bullets
    std::vector<std::uint32_t> rand;
    std::size_t randPos = 0;
    RetailEffectPoint camera{};
    std::vector<std::uint32_t> drawn;
    std::int32_t culling = 0; // the manager node's AutomaticCulling (+0x120)
    void log(Words w) { trace.push_back(std::move(w)); }
    EffectObject &obj(RetailEffectObject o) {
        auto it = objs.find(idOf(o));
        if (it == objs.end()) throw std::runtime_error("unknown effect object");
        return it->second;
    }
    static Words vec(const RetailEffectPoint &p) { return {B(p[0]), B(p[1]), B(p[2])}; }
    // RetailExplosionHost
    std::vector<RetailEffectObject> queryOwners(float a, float b, float c, float d) override {
        log({QUERY, B(a), B(b), B(c), B(d)});
        std::vector<RetailEffectObject> out;
        for (std::uint32_t e : order)
            out.push_back(e >= 0xfffffffeu ? nullptr : ident(e));
        return out;
    }
    RetailEffectPoint objectPosition(RetailEffectObject o) override { return idOf(o) == 1 && !objs.count(1) ? rpos : obj(o).pos; }
    void objectApplyDamage(RetailEffectObject o, std::int32_t n, RetailEffectObject s, bool f) override {
        log({APPLYDMG, idOf(o), static_cast<std::uint32_t>(n), idOf(s), f ? 1u : 0u});
    }
    std::int32_t objectCategory(RetailEffectObject o) override { return obj(o).category; }
    std::uint32_t objectFlags240(RetailEffectObject o) override { return obj(o).flags240; }
    std::int32_t objectHealth(RetailEffectObject o) override { return obj(o).health; }
    std::uint32_t objectFlags4(RetailEffectObject o) override { return obj(o).flags4; }
    void storeObjectFlags4(RetailEffectObject o, std::uint32_t value) override { obj(o).flags4 = value; }
    void *objectSceneNode(RetailEffectObject o) override { return nodeId(obj(o).scene); }
    void *objectShadowNode(RetailEffectObject o) override { return nodeId(obj(o).shadow); }
    bool objectIsPlayer(RetailEffectObject o) override { return obj(o).player; }
    RetailEffectObject lockTarget() override { return ident(lock); }
    void lockClearTarget() override { log({LOCKCLEAR}); lock = 0; }
    void setNodeVisible(void *n, bool v) override { log({VIS, idOf(n), v ? 1u : 0u}); }
    void loadExplosion(RetailExplosionGlobals &g) override {
        log({LOADEXPL});
        if (explosionNode && !g.explosion) g.explosion = nodeId(60);
    }
    void setNodePosition(void *n, const RetailEffectPoint &p) override { log({SETPOS, idOf(n), B(p[0]), B(p[1]), B(p[2])}); }
    void updateNodeAbsolutePosition(void *n, bool v) override { log({UPDABS, idOf(n), v ? 1u : 0u}); }
    void setMaterialFlag(void *n, std::uint32_t f, bool v) override { log({MATFLAG, idOf(n), f, v ? 1u : 0u}); }
    bool restartExplosionTimeline(void *n) override { log({TIMELINE, idOf(n), 1}); return true; }
    // RetailRocketHost
    RetailEffectObject rocketObject() override { return ident(1); }
    RetailEffectPoint rocketPosition() override { return rpos; }
    void rocketSetPosition(const RetailEffectPoint &p) override { rpos = p; log({ROCKETSETPOS, CB(p[0]), CB(p[1]), CB(p[2])}); }
    RetailEffectPoint rocketRight() override { return rright; }
    std::uint32_t &rocketFlags4() override { return rflags4; }
    void reparentToRootKeepingTransform() override { log({ADDROOT, 1}); log({REPARENT}); }
    void setRotation(const RetailActorHeadingQuaternion &q) override { log({SETROT, B(q[0]), B(q[1]), B(q[2]), B(q[3])}); }
    void updateAbsolutePosition(bool v) override { log({UPDABS, 1, v ? 1u : 0u}); }
    void setVisible(bool v) override { log({VIS, 1, v ? 1u : 0u}); }
    void copyOwnerPhysicInfo() override { log({PHYSINFO, 0}); }
    std::int32_t physicsIndex() override { return index; }
    void setIsOnGround(std::int32_t i, bool b) override { log({ONGROUND, static_cast<std::uint32_t>(i), b ? 1u : 0u}); }
    float groundHeight(const RetailEffectPoint &p) override {
        log({GETHEIGHT, CB(p[0]), CB(p[1]), CB(p[2]), 0, 0});
        return ground;
    }
    RetailPhysicsBodyData *rocketBodyData() override { log({BODYDATA}); return &bodyData; }
    void gomAdd() override { log({GOMADD, 1, 0}); }
    bool ownerGone = false; // OG-665
    void ownerRocketLaunched() override {
        if (ownerGone)
            throw RetailWeaponEffectError("the Rocket's owner is gone");
        log({ROCKETLAUNCHED});
    }
    void playSound(std::int32_t id) override { log({PLAY, static_cast<std::uint32_t>(id)}); }
    // RetailBulletTraceHost
    std::int32_t traceRand48() override {
        if (randPos >= rand.size()) throw std::runtime_error("lrand48 pool exhausted");
        return S(rand[randPos++]);
    }
    void impactSetVisible(std::size_t i, bool v) override { log({IMPACTVIS, static_cast<std::uint32_t>(i), v ? 1u : 0u}); }
    void impactSetPosition(std::size_t i, const RetailEffectPoint &p) override {
        log({IMPACTPOS, static_cast<std::uint32_t>(i), B(p[0]), B(p[1]), B(p[2])});
    }
    void impactSetRotation(std::size_t i, const RetailActorHeadingQuaternion &q) override {
        log({IMPACTROT, static_cast<std::uint32_t>(i), B(q[0]), B(q[1]), B(q[2]), B(q[3])});
    }
    void impactUpdateAbsolutePosition(std::size_t i, bool v) override { log({IMPACTUPD, static_cast<std::uint32_t>(i), v ? 1u : 0u}); }
    bool impactRestartTimeline(std::size_t i) override {
        const bool has = i % 3 != 1; // the harness gives impact nodes 1, 4 and 7 no timeline controller
        log({IMPACTTL, static_cast<std::uint32_t>(i), has ? 1u : 0u});
        return has;
    }
    RetailEffectPoint cameraAbsolutePosition() override { log({CAMERA}); return camera; }
    void setMaterialAndIdentity() override { log({MATERIAL}); }
    void drawTriangles(const std::array<RetailBulletTraceVertex, 24> &v, const std::array<std::uint16_t, 24> &,
                       std::uint32_t vc, std::uint32_t pc) override {
        log({DRAW, 0, vc, pc, 0, 6, 0, 0});
        for (std::uint32_t k = 0; k < vc; ++k)
            for (float c : v[k].position) drawn.push_back(B(c));
    }
    // RetailBulletTraceSceneNode (OnRegisterSceneNode 0x2f035d)
    std::int32_t automaticCulling() override { return culling; }
    void setAutomaticCulling(std::int32_t c) override { culling = c; }
    void registerNodeForRendering(const void *material, const void *data, std::int32_t pass) override {
        log({REGISTER, material ? 1u : 0u, data ? 1u : 0u, static_cast<std::uint32_t>(pass),
             static_cast<std::uint32_t>(culling)});
    }
};

RetailEffectPoint P3(const std::uint32_t *w) { return {F(w[0]), F(w[1]), F(w[2])}; }

void replayEffect(std::size_t index, const Words &in, const std::vector<Words> &expected, const Words &state,
                  const Words &extra) {
    EffectsFake f;
    Words got, gotExtra;
    bool traceChecked = false;
    const std::string tag = "effect case " + std::to_string(index) + " kind " + std::to_string(in[0]);
    if (in[0] == 1) {
        const float radius = F(in[1]);
        const std::int32_t damage = S(in[2]);
        const RetailEffectPoint position = P3(&in[3]);
        std::size_t k = 7;
        std::vector<std::uint32_t> ids;
        for (std::uint32_t n = 0; n < in[6]; ++n, k += 12) {
            EffectObject o;
            o.id = in[k]; o.pos = P3(&in[k + 1]); o.category = S(in[k + 4]); o.flags4 = in[k + 5];
            o.flags240 = in[k + 6]; o.health = S(in[k + 7]); o.scene = in[k + 8]; o.shadow = in[k + 9];
            o.player = in[k + 10] != 0;
            if (in[k + 11]) f.lock = o.id;
            f.objs[o.id] = o;
            ids.push_back(o.id);
        }
        for (std::uint32_t n = in[k++]; n; --n) f.order.push_back(in[k++]);
        retailApplyExplosionDamage(f, ident(1), position, radius, damage);
        for (auto id : ids) got.push_back(f.objs[id].flags4);
        got.push_back(f.lock);
    } else if (in[0] == 2) {
        b2AABB bounds;
        bounds.lowerBound.Set(-1000.f, -1000.f);
        bounds.upperBound.Set(1000.f, 1000.f);
        b2World world(bounds, b2Vec2(0.f, 0.f), true);
        f.rpos = P3(&in[1]); f.rright = P3(&in[4]);
        RetailRocketValues v;
        v.damage = S(in[7]); v.radius = S(in[8]); v.speed = S(in[9]); v.bodyRadius = S(in[10]);
        v.explosionScale = S(in[11]); v.launchDuration = S(in[12]);
        f.explosionNode = in[13] != 0;
        f.index = S(in[14]); f.rflags4 = in[15]; f.ground = F(in[16]);
        const RetailEffectPoint dir = P3(&in[17]);
        EffectObject victim;
        victim.id = 2; victim.pos = {150.f, 230.f, 50.f}; victim.category = 5; victim.flags4 = 6; victim.health = 10;
        victim.scene = 40; victim.shadow = 41;
        f.objs[2] = victim;
        f.order = {2, 1};
        RetailExplosionGlobals globals;
        RetailRocket rocket(world, f, globals, f, v);
        f.trace.clear(); // Rocket(int)'s loadExplosion is not part of the replayed functions
        rocket.launch(dir);
        const Words launchBody{B(rocket.body()->GetPosition().x), B(rocket.body()->GetPosition().y),
                               B(rocket.body()->GetAngle())};
        std::size_t k = 21;
        for (std::uint32_t n = in[20]; n; --n, k += 3) {
            rocket.body()->SetXForm(b2Vec2(F(in[k + 1]), F(in[k + 2])), rocket.body()->GetAngle());
            rocket.update(S(in[k]));
        }
        if (in[k] != 0xffffffffu)
            rocket.explode(in[k] != 0);
        b2Body *body = rocket.body();
        got = {f.rflags4, static_cast<std::uint32_t>(rocket.launchTimer()), rocket.explodedPending() ? 1u : 0u,
               rocket.launched() ? 1u : 0u};
        for (float c : rocket.direction()) got.push_back(B(c));
        for (float c : rocket.launchPosition()) got.push_back(B(c));
        got.push_back(body->IsSleeping() ? 8u : 0u);
        got.push_back(B(body->GetLinearVelocity().x));
        got.push_back(B(body->GetLinearVelocity().y));
        got.push_back(B(body->GetAngularVelocity()));
        got.push_back(0); // m_sleepTime (private in Box2D 2.0.1): WakeUp and PutToSleep both store 0
        got.push_back(body->GetUserData() == &f.bodyData ? 1u : 0u);
        for (float c : f.rpos) got.push_back(CB(c));
        got.push_back(B(globals.cameraShakeTimer));
        got.push_back(globals.explosion ? 1u : 0u);
        got.push_back(f.objs[2].flags4);
        // Box2D definitions, read back from the real body and shape.
        b2Shape *shape = body->GetShapeList();
        const auto *circle = static_cast<b2CircleShape *>(shape);
        const b2FilterData filter = shape->GetFilterData();
        // extra = [10, posx, posy, angle, linDamp, angDamp, allowSleep, isSleeping, fixedRot, isBullet,
        //          11, friction, restitution, density, isSensor, cat, mask, group, lpx, lpy, radius, 1]
        if (extra.size() == 22) {
            if (Words(extra.begin() + 1, extra.begin() + 4) != launchBody)
                fail(tag + " body definition position/angle");
            if (extra[4] != B(0.f) || extra[5] != B(0.f) || extra[6] != 1 || extra[7] != 0 || extra[8] != 0 ||
                extra[9] != (body->IsBullet() ? 1u : 0u))
                fail(tag + " body definition flags");
            const Words wantShape{B(shape->GetFriction()), B(shape->GetRestitution()), extra[13],
                                  shape->IsSensor() ? 1u : 0u, filter.categoryBits, filter.maskBits,
                                  static_cast<std::uint32_t>(static_cast<std::int32_t>(filter.groupIndex)),
                                  B(circle->GetLocalPosition().x), B(circle->GetLocalPosition().y),
                                  B(circle->GetRadius())};
            if (Words(extra.begin() + 11, extra.begin() + 21) != wantShape)
                fail(tag + " shape definition\n  native " + dump({wantShape}) + "\n  original " + dump({extra}));
            if (extra[13] != B(1.f) || extra[21] != 1)
                fail(tag + " density / SetMassFromShapes");
        } else {
            fail(tag + " box record size " + std::to_string(extra.size()));
        }
        gotExtra = extra;
        if (f.trace != expected)
            fail(tag + " trace\n  native " + dump(f.trace) + "\n  original " + dump(expected));
        traceChecked = true; // ~Rocket (its onRocketLaunched) runs at scope exit; it is not replayed here
    } else {
        std::size_t k = 2;
        struct Call { RetailEffectPoint s, t, i; bool flag; };
        std::vector<Call> calls;
        for (std::uint32_t n = 0; n < in[1]; ++n, k += 10)
            calls.push_back({P3(&in[k]), P3(&in[k + 3]), P3(&in[k + 7]), in[k + 6] != 0});
        for (std::uint32_t n = in[k++]; n; --n) f.rand.push_back(in[k++]);
        const std::uint32_t frames = in[k++];
        f.camera = P3(&in[k]);
        f.culling = S(in[k + 3]);
        RetailBulletTraceManager m(f);
        // OG-268: OnRegisterSceneNode before any trace, after each PlayBulletTrace and after each
        // OnAnimate, as og143_effects.py run_bullet calls it.
        m.onRegisterSceneNode(f);
        for (auto &c : calls) {
            m.playBulletTrace(c.s, c.t, c.flag, c.i);
            m.onRegisterSceneNode(f);
        }
        for (std::uint32_t n = 0; n < frames; ++n) {
            m.onAnimate();
            m.onRegisterSceneNode(f);
        }
        m.render();
        got.push_back(static_cast<std::uint32_t>(m.active()));
        for (auto &t : m.traces()) {
            for (auto *p : {&t.start, &t.target, &t.impactNormal})
                for (float c : *p) got.push_back(B(c));
            got.push_back(t.showImpact ? 1u : 0u);
            got.push_back(B(t.current)); got.push_back(B(t.progress)); got.push_back(B(t.rate));
        }
        got.push_back(static_cast<std::uint32_t>(f.culling)); // +0x120 after the last registration
        gotExtra = f.drawn;
    }
    if (!traceChecked && f.trace != expected)
        fail(tag + " trace\n  native " + dump(f.trace) + "\n  original " + dump(expected));
    if (got != state)
        fail(tag + " state\n  native " + dump({got}) + "\n  original " + dump({state}));
    if (gotExtra != extra)
        fail(tag + " extra\n  native " + dump({gotExtra}) + "\n  original " + dump({extra}));
}

int replayEffects() {
    const std::uint32_t *p = retailWeaponEffectsOriginal;
    const std::uint32_t cases = *p++;
    std::uint32_t counts[4] = {};
    std::uint32_t debugSkipped = 0;
    for (std::uint32_t i = 0; i < cases; ++i) {
        const Words in = readList(p);
        const std::uint32_t rows = *p++;
        std::vector<Words> expected;
        for (std::uint32_t r = 0; r < rows; ++r) expected.push_back(readList(p));
        const Words state = readList(p);
        const Words extra = readList(p);
#ifndef NDEBUG
        // A rocket body radius <= 0 gives Box2D a degenerate proxy AABB. Release Box2D
        // (as in the retail library) accepts it; the Debug build of the native Box2D 2.0.1
        // asserts in b2BroadPhase::CreateProxy. Those flights replay in Release only.
        if (in[0] == 2 && S(in[10]) <= 0) {
            ++debugSkipped;
            continue;
        }
#endif
        try {
            replayEffect(i, in, expected, state, extra);
        } catch (const std::exception &e) {
            fail("effect case " + std::to_string(i) + " threw " + e.what());
        }
        ++counts[in[0] & 3];
    }
    std::printf("weapon effects: %u original cases (explosion %u, rocket %u, bullet traces %u)\n", cases, counts[1],
                counts[2], counts[3]);
    if (debugSkipped)
        std::printf("weapon effects: %u zero/negative-radius rocket flights are Release-only (Box2D Debug assert)\n",
                    debugSkipped);
    return static_cast<int>(cases);
}
} // namespace

// Native-only checks: checked domains where the original faults or reads out of bounds,
// and the production Box2D query.
void nativeChecks() {
    auto expectThrow = [](const char *what, auto &&fn) {
        try {
            fn();
            fail(std::string("expected rejection: ") + what);
        } catch (const std::exception &) {
        }
    };
    // Build a configuration from the fixture's base world.
    const std::uint32_t *p = retailCombatOriginal;
    const Words base = readList(p);
    auto make = [&](std::uint32_t fn) {
        Words w = base;
        w[0] = fn;
        const std::uint32_t *q = w.data();
        return decode(q);
    };
    RetailCharacterGlobals cg;
    RetailCharacterCombatGlobals g;
    {
        Config c = make(3); // kick with kickIndex 7: s_fistsCombatSequence[7] is past the array
        c.self[S_anim] = 89;
        c.self[S_kick] = 7;
        Fake f(c);
        RetailCharacterCombatContext cc{f, f, cg, g};
        f.context = &cc;
        expectThrow("fists sequence index 7", [&] { retailCharacterKick(cc); });
    }
    {
        Config c = make(27); // attackTarget without a weapon: the original dereferences +308
        c.self[S_target] = 2;
        c.self[S_weapon] = 0;
        Fake f(c);
        RetailCharacterCombatContext cc{f, f, cg, g};
        f.context = &cc;
        RetailNpcCombatContext nc{f, f, cg, g};
        expectThrow("attackTarget with a NULL weapon", [&] { retailNpcAttackCurrentTarget(nc); });
    }
    {
        Config c = make(27); // unarmed attack delay lrand48() % (+408 - +404) with +404 == +408
        c.self[S_target] = 2; c.self[S_weapon] = 9; c.self[S_anim] = 89; c.self[S_flags240] = 0x4000000;
        c.self[S_a404] = 700; c.self[S_a408] = 700; c.self[S_fx] = B(0.f); c.self[S_fy] = B(1.f);
        c.self[S_rx] = B(1.f); c.self[S_ry] = B(0.f);
        c.objs.at(0)[O_x] = B(100.f); c.objs.at(0)[O_y] = B(260.f);
        c.rand = {1, 2, 3, 4};
        Fake f(c);
        RetailCharacterCombatContext cc{f, f, cg, g};
        f.context = &cc;
        RetailNpcCombatContext nc{f, f, cg, g};
        bool threwSpan = false;
        try {
            retailNpcAttackCurrentTarget(nc);
        } catch (const RetailCombatError &e) {
            threwSpan = std::string(e.what()).find("division by zero") != std::string::npos;
        }
        if (!threwSpan)
            fail("attack delay span zero must reject (original integer division by zero)");
    }
    {
        Config c = make(10); // blood splash grab returning NULL
        c.world[W_grabNode] = 0;
        c.world[W_bloodSplash] = 0;
        c.world[W_bloodOn] = 1;
        Fake f(c);
        RetailCharacterCombatContext cc{f, f, cg, g};
        RetailCharacterCombatGlobals empty;
        RetailCharacterCombatContext c2{f, f, cg, empty};
        expectThrow("blood splash without a pooled node", [&] { retailCharacterShowBloodSplash(c2, {0, 0, 0}); });
    }
    {
        EffectsFake f;
        b2AABB bounds;
        bounds.lowerBound.Set(-100.f, -100.f);
        bounds.upperBound.Set(100.f, 100.f);
        b2World world(bounds, b2Vec2(0.f, 0.f), true);
        RetailExplosionGlobals globals;
        RetailRocket rocket(world, f, globals, f, RetailRocketValues{});
        expectThrow("explode before launch", [&] { rocket.explode(false); });
        expectThrow("drawExplosion without s_explosion", [&] { retailDrawExplosion(globals, f, {0, 0, 0}); });
        // Production query: real Box2D bodies with native metadata.
        RetailPhysicsOwnerState ownerA{5, 0, 0, 0}, ownerB{3, 0, 0, 0};
        RetailPhysicsBodyData dataA{&ownerA, {}, {}, false}, dataNoOwner{nullptr, {}, {}, false};
        RetailPhysicsBodyData dataB{&ownerB, {}, {}, false};
        auto addBody = [&](float x, float y, RetailPhysicsBodyData *data) {
            b2BodyDef d;
            d.position.Set(x, y);
            b2Body *b = world.CreateBody(&d);
            b2CircleDef cdef;
            cdef.radius = 0.5f;
            b->CreateShape(&cdef);
            b->SetUserData(data);
        };
        addBody(1.f, 1.f, &dataA);
        addBody(2.f, 1.f, &dataNoOwner);
        addBody(1.f, 2.f, nullptr);
        addBody(50.f, 50.f, &dataB); // outside the queried bounds
        const auto owners = retailExplosionQueryOwners(world, 0.f, 0.f, 3.f, 3.f, [&](const RetailPhysicsOwnerState &o) {
            return ident(&o == &ownerA ? 7u : 8u);
        });
        std::size_t found = 0, empty = 0;
        for (auto *o : owners) (o ? found : empty) += 1;
        if (owners.size() != 3 || found != 1 || empty != 2 || std::find(owners.begin(), owners.end(), ident(7)) == owners.end())
            fail("production explosion query owners");
    }
    std::printf("native checks: domains and the production Box2D query\n");
}

// OG-665: runs this program again with `argument` and returns its exit code and what it wrote to stderr. The child ends in
// retailTeardownAbort, whose abort() must neither show the CRT's dialog nor start a crash report.
std::pair<int, std::string> teardownChild(const std::string &program, const std::string &argument) {
    std::fflush(nullptr);
    std::FILE *pipe = _popen(("\"\"" + program + "\" " + argument + " 2>&1\"").c_str(), "r");
    if (!pipe)
        throw std::runtime_error("The teardown child process did not start.");
    std::string text;
    char buffer[256];
    while (std::fgets(buffer, sizeof buffer, pipe))
        text += buffer;
    return {_pclose(pipe), text};
}

// OG-665: ~Rocket D2 0x32fd15. beginDestruction runs its body once (DestroyBody 0x32fd44, then Character::
// onRocketLaunched 0x32fd76 only while +93 is set) and throws the host's error to its caller; the destructor of a Rocket
// nobody began ends the process with that error's text (`child`: the second run of this program).
struct FlyingRocket {
    EffectsFake f;
    RetailExplosionGlobals globals;
    static b2AABB bounds() {
        b2AABB value;
        value.lowerBound.Set(-100.f, -100.f);
        value.upperBound.Set(100.f, 100.f);
        return value;
    }
    b2World world{bounds(), b2Vec2(0.f, 0.f), true};
    std::optional<RetailRocket> rocket;
    explicit FlyingRocket(bool launch) {
        RetailRocketValues values;
        values.bodyRadius = 5;
        values.launchDuration = 1000;
        rocket.emplace(world, f, globals, f, values);
        if (launch)
            rocket->launch({1.f, 0.f, 0.f});
        f.trace.clear();
    }
};
[[noreturn]] void rocketTeardownChild() {
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    FlyingRocket flying(true);
    flying.f.ownerGone = true;
    flying.rocket.reset();
    std::exit(0); // not reached: the destructor reports the error
}
void rocketDestruction(const std::string &program) {
    const std::vector<Words> told{{ROCKETLAUNCHED}};
    {
        FlyingRocket flying(true);
        auto &rocket = *flying.rocket;
        const int bodies = flying.world.GetBodyCount();
        rocket.beginDestruction();
        if (!rocket.destructionBegun() || rocket.body() || flying.world.GetBodyCount() != bodies - 1 ||
            rocket.launched() || rocket.launchTimer() != 0 || flying.f.trace != told)
            fail("Rocket D2: DestroyBody, then onRocketLaunched, +88 and +93 cleared");
        bool twice = false;
        try {
            rocket.beginDestruction();
        } catch (const std::logic_error &) {
            twice = true;
        }
        flying.rocket.reset();
        if (!twice || flying.f.trace != told)
            fail("Rocket D2 runs once");
    }
    {
        FlyingRocket flying(true);
        flying.rocket.reset();
        if (flying.f.trace != told)
            fail("the destructor of a launched Rocket runs its D2");
        FlyingRocket held(false);
        held.f.ownerGone = true;
        held.rocket.reset();
        if (!held.f.trace.empty())
            fail("a Rocket that was never launched does not reach its owner");
    }
    {
        FlyingRocket flying(true);
        flying.f.ownerGone = true;
        std::string error;
        try {
            flying.rocket->beginDestruction();
        } catch (const RetailWeaponEffectError &e) {
            error = e.what();
        }
        if (error != "the Rocket's owner is gone" || flying.rocket->body())
            fail("beginDestruction reports the owner's error to its caller, after DestroyBody");
        flying.rocket.reset(); // begun: the destructor does not reach the owner again
    }
    const auto [code, text] = teardownChild(program, "--rocket-teardown");
    if (code != 3 || text.find("teardown failure in Rocket D2 0x32fd15") == std::string::npos ||
        text.find("the Rocket's owner is gone") == std::string::npos)
        fail("~RetailRocket hides or loses its error: exit " + std::to_string(code) + ", " + text);
    std::printf("Rocket D2: order, one run, and its errors reported\n");
}

// OG-181: NPC::isHostileTo 0x2fe0e9 replayed against the ORIGINAL ARM code
// (port/build/reviews/OG-181/og181_oracle.py: every flags / identity / category / faction /
// Factions::s_factions combination, with the real GetPlayer and Factions::isFactionEnemy).
void replayHostility() {
    const RetailLevelObject *ids[4] = {nullptr, reinterpret_cast<const RetailLevelObject *>(std::uintptr_t(0x1000)),
                                       reinterpret_cast<const RetailLevelObject *>(std::uintptr_t(0x2000)),
                                       reinterpret_cast<const RetailLevelObject *>(std::uintptr_t(0x3000))};
    std::size_t cases = 0, enemyReads = 0;
    for (const auto &row : kHostileCases) {
        // `table` holds the oracle's relations; `flipped` swaps enemy and not-enemy in every slot.
        // Only Factions::isFactionEnemy reads the table, so the native result differs between the
        // two exactly when the native code reached that call.
        RetailFactions table, flipped;
        for (std::int32_t f = 0; f < 6; ++f) {
            const int relation = kHostileTables[row[7]][f];
            if (relation == RetailFactions::friendly)
                table.setFactionAsFriendly(f);
            else if (relation == RetailFactions::enemy)
                table.setFactionAsEnemy(f);
            if (relation == RetailFactions::enemy)
                flipped.setFactionAsNeutral(f);
            else
                flipped.setFactionAsEnemy(f);
        }
        RetailNpcHostility npc;
        npc.flags356 = static_cast<std::uint32_t>(row[0]);
        npc.target260 = ids[row[1]];
        npc.faction424 = static_cast<std::int32_t>(row[5]);
        RetailNpcHostilityTarget target;
        target.object = ids[row[2]];
        target.category = static_cast<std::int32_t>(row[4]);
        target.faction424 = static_cast<std::int32_t>(row[6]);
        const RetailLevelObject *player = row[3] ? ids[3] : nullptr;
        const auto run = [&](const RetailFactions &factions) -> long long {
            try {
                return retailNpcIsHostileTo(npc, target, player, factions) ? 1 : 0;
            } catch (const RetailCombatError &) {
                return -1;
            }
        };
        const long long got = run(table);
        const bool enemyRead = got != run(flipped); // the native Factions::isFactionEnemy call
        if (got != row[8] || enemyRead != (row[9] != 0)) {
            fail("isHostileTo case " + std::to_string(cases) + ": native " + std::to_string(got) + ", original " +
                 std::to_string(row[8]) + (enemyRead ? " (read)" : ""));
        }
        enemyReads += enemyRead;
        ++cases;
    }
    if (cases != 20736 || enemyReads != 2160)
        fail("isHostileTo oracle size " + std::to_string(cases) + " / " + std::to_string(enemyReads));
    std::printf("retail_combat: isHostileTo %zu original cases (%zu Factions::isFactionEnemy reads)\n", cases,
                enemyReads);
}

int main(int argc, char **argv) {
    if (argc > 1 && std::string(argv[1]) == "--rocket-teardown")
        rocketTeardownChild();
    replayCombat();
    replayEffects();
    nativeChecks();
    rocketDestruction(argv[0]);
    replayHostility();
    if (failures) {
        std::printf("%d failures\n", failures);
        return 1;
    }
    std::printf("retail_combat: all checks passed\n");
    return 0;
}
