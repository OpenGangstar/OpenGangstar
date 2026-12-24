#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string_view>

class RetailGameObjectList;
class RetailGameObjectManagerLists;

// OG-243: a destructor (or a noexcept destroy) reached a state the original would crash on (a NULL
// dereference, a list mutation through a clearing list's links, an object no owner can destroy).
// Reports `where` and the rejection on stderr and aborts: the diagnosis a throw out of a noexcept
// destructor would lose to a bare std::terminate.
[[noreturn]] void retailTeardownAbort(const char *where, const char *what) noexcept;
// OG-684: takes the reason before the process ends (error_report.cpp's log and dialog); none by default.
extern void (*retailTeardownReport)(const char *where, const char *what) noexcept;

// Orthogonal interface on the SAME canonical entity as RetailTargetEntity.
// Owns its sole intrusive hook; never a separate registry/snapshot/control block.
class RetailGameObjectListEntity {
public:
    RetailGameObjectListEntity() = default;
    virtual ~RetailGameObjectListEntity() = default;
    RetailGameObjectListEntity(const RetailGameObjectListEntity&) = delete;
    RetailGameObjectListEntity& operator=(const RetailGameObjectListEntity&) = delete;
    virtual void update(std::int32_t elapsed) = 0;
    virtual const char* name() const = 0; // Actual borrowed C-string, NULL allowed.
    virtual std::int32_t levelCategory() = 0; // Loaded s_type, not raw factory type.
    virtual bool isDead() = 0;
    virtual std::int32_t metatype() = 0;
    virtual void setName(std::string_view) = 0;

    RetailGameObjectList* objectList() const noexcept { return hook.list; }
    bool linked() const noexcept { return hook.linked; }
    RetailGameObjectListEntity* previous() const;
    RetailGameObjectListEntity* next() const;
    // Original Load selects objectList before insertion. Native membership is
    // distinct from that preselection, without maintaining another entity list.
    void preselectList(RetailGameObjectList*);
private:
    friend class RetailGameObjectList;
    struct Hook {
        RetailGameObjectListEntity *previous = nullptr, *next = nullptr;
        RetailGameObjectList* list = nullptr;
        bool linked = false; // Checked native membership, not a game alive flag.
    } hook;
};

// Required canonical owner operations, no default implementation. destroy must
// complete actual teardown at this call, not merely drop a shared_ptr and defer
// effects. Owner must preflight active query leases BEFORE list mutation. It
// must keep captured-next/current objects alive where source iteration rereads
// them. Direct external destruction that violates those domains is unsupported.
class RetailGameObjectLifetime {
public:
    virtual ~RetailGameObjectLifetime() = default;
    // Throws to reject destroying this entity (active target lease or another
    // strong owner). Every destroy path calls it BEFORE its first list/count
    // mutation; Clear/clearLists preflight every entity before destroying any.
    virtual void preflightDestroy(RetailGameObjectListEntity&) = 0;
    virtual void destroy(RetailGameObjectListEntity&) noexcept = 0;
    virtual RetailGameObjectListEntity* createFromMetatype(std::int32_t) = 0;
};

class RetailGameObjectList {
public:
    using Entity = RetailGameObjectListEntity;
    using Condition = std::function<bool(Entity&, std::int32_t)>;
    using Function = std::function<void(Entity&, std::int32_t)>;
    explicit RetailGameObjectList(RetailGameObjectLifetime&);
    // Lifetime owner outlives this list; destruction requires all entities are
    // genuinely destroyable. Callbacks must not query/mutate/walk this clearing
    // list's links. Current entity objectList()/linked() remain observable for
    // teardown. OG-243: the one mutation a callback may make is the original's
    // unlinked Remove (GameObjectList::Remove 0x314b28 of a never-linked object
    // designated to this list writes no list or neighbour word: NPC D2 0x2fdb79's
    // RemoveAndDestroy of its createWeapon 0x33172d Weapon). A rejection inside
    // the destructor is reported by retailTeardownAbort.
    ~RetailGameObjectList();
    RetailGameObjectList(const RetailGameObjectList&) = delete;
    RetailGameObjectList& operator=(const RetailGameObjectList&) = delete;
    std::int32_t size() const;
    Entity* first() const;
    void add(Entity&, bool flag);
    void insertAfter(Entity&, Entity& previous);
    // Original Remove0x314b29 on a Load-preselected, never-linked entity of this
    // list (OG-106 executed) writes no list/neighbour link, clears objectList
    // and returns NULL, also while this list is clearing (OG-243). Any other
    // non-member, and a linked entity while this list is clearing, rejects.
    Entity* remove(Entity&);
    Entity* removeAndDestroy(Entity&);
    void clear();
    void updateGameObjects(std::int32_t elapsed, bool skip);
    void forEach(const Function&, bool flag) const;
    Entity* next(const Condition&, const Entity&, bool flag, const std::int32_t* context = nullptr) const;
    Entity* first(const Condition&, bool flag, const std::int32_t* context = nullptr) const;
    void forEachIf(const Function&, const Condition&, bool flag) const;
    // Explicit native replacement for the ORIGINAL UNINITIALIZED stack context.
    // output may be NULL for counting; otherwise caller supplies capacity slots.
    bool fillList(const Condition&, std::int32_t capacity, Entity** output,
                  std::int32_t& count, bool flag, std::int32_t initialContext) const;
    Entity* getGameObjectByName(std::string_view, bool flag, bool respawnDead,
                               RetailGameObjectManagerLists&) const;
private:
    friend class RetailGameObjectListEntity;
    friend class RetailGameObjectManagerLists;
    void preflightAll() const;
    void requireUsable() const;
    void requireFresh(const Entity&) const;
    // The checked domain of Remove: a member, or the unlinked designated entity
    // (allowed while clearing). Throws before any count or list write.
    void requireRemovable(const Entity&) const;
    static bool unlinkedDesignated(const Entity&, const RetailGameObjectList*);
    RetailGameObjectLifetime& lifetime;
    Entity *head = nullptr, *tail = nullptr;
    bool clearing = false;
};

// Actual intrusive-list/count component of the manager, not a substitute GOM
// factory, loader, pool or global singleton. Canonical owner supplies lifecycle.
class RetailGameObjectManagerLists {
public:
    using Entity = RetailGameObjectListEntity;
    explicit RetailGameObjectManagerLists(RetailGameObjectLifetime&);
    // Embedded list destruction (order 1, 2, 0). The original runs it on lists
    // GameObjectManager::Clear 0x314fa0 already emptied; natively the remaining
    // linked objects are destroyed here. OG-243: their destructors may make the
    // original's RemoveAndDestroy / Remove / Add/RemoveGameObjectOfType of
    // UNLINKED objects (the counts outlive the lists); every walk, Add, name
    // query, factory call and clearLists still rejects. A rejection inside the
    // destructor is reported by retailTeardownAbort.
    ~RetailGameObjectManagerLists();
    // The embedded destruction above, run early by the canonical owner
    // (RetailGameObjectManager's destructor) while its other members live.
    void destroyLists() noexcept;
    RetailGameObjectManagerLists(const RetailGameObjectManagerLists&) = delete;
    RetailGameObjectManagerLists& operator=(const RetailGameObjectManagerLists&) = delete;
    void add(Entity&, std::int32_t selector);
    Entity* first(std::int32_t selector) const;
    RetailGameObjectList& getObjectList(std::int32_t selector);
    Entity* remove(Entity&);
    // Original NULL branch returns NULL. The list domain (requireRemovable) and
    // the lifetime preflight run before the category decrement.
    Entity* removeAndDestroy(Entity*);
    void addGameObjectOfType(std::int32_t category);
    void removeGameObjectOfType(std::int32_t category);
    std::int32_t typeCount(std::int32_t category) const;
    void clearLists(); // Original explicit order0,2,1; no delete-this/global reset.
    Entity* createFromMetatype(std::int32_t);
    Entity* getGameObjectByName(std::string_view, bool respawnDead);
private:
    void requireUsable() const;
    RetailGameObjectLifetime& lifetime;
    std::array<std::int32_t, 17> counts{};
    RetailGameObjectList list0, list2, list1;
    bool destroying = false;
};
