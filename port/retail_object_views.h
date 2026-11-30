#pragma once

// OG-245: the per-object native views of a LevelObject (the AI views of OG-209 RetailWorldAi and the
// K17 NPC host's combat / random-position records). The original has no such records: its NPC and
// Vehicle ARE the AI / combat objects. A native view adapts one object's own fields, so it is keyed
// by the object's address AND its shared-ownership identity (the control block weak_from_this
// names), never by the address alone:
//   - an entry whose object died is retired when another object takes its address (kept alive, as
//     a controller may still hold the view, and never handed out again);
//   - the lookup still answers during the object's own destruction, where weak_from_this has
//     expired but names the same control block (NPC D2 0x2fdb79 -> NPC::clean 0x2fd869 ->
//     AIManager::removeAI(this) 0x3407e5 reads the dying NPC's view).
// An object no shared owner ever held has no identity and is rejected.

#include "retail_level_object.h"

#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

template <class View> class RetailObjectViews {
  public:
    // The live view of `object`, built by make() (returning std::unique_ptr<View>) when it has none.
    template <class Make> View &get(RetailLevelObject &object, Make &&make, const char *kind) {
        auto identity = object.weak_from_this();
        if (sameOwner(identity, std::weak_ptr<RetailLevelObject>{}))
            throw std::logic_error(std::string(kind) + " view of an object no shared owner holds (the views follow the "
                                                       "GameObjectManager's / GS3DStuff's ownership).");
        const RetailLevelObject *key = &object;
        if (const auto found = live.find(key); found != live.end()) {
            if (sameOwner(found->second.identity, identity))
                return *found->second.view;
            retired.push_back(std::move(found->second.view)); // the previous object at this address died
            live.erase(found);
        }
        auto view = std::forward<Make>(make)();
        if (!view)
            throw std::logic_error(std::string(kind) + " view construction produced no view.");
        auto &entry = live[key];
        entry.identity = std::move(identity);
        entry.view = std::move(view);
        return *entry.view;
    }
    // The live view of `object`, or NULL when it has none (a retired view is never answered).
    View *find(const RetailLevelObject &object) const {
        const auto found = live.find(&object);
        if (found == live.end())
            return nullptr;
        std::weak_ptr<const RetailLevelObject> identity = object.weak_from_this();
        return sameOwner(found->second.identity, identity) ? found->second.view.get() : nullptr;
    }
    // Releases the retired views once nothing can reference them (RetailWorldAi::clean: AIManager::
    // clean deleted every controller).
    void releaseRetired() { retired.clear(); }
    std::size_t retiredCount() const { return retired.size(); }
    std::size_t liveCount() const { return live.size(); }

  private:
    template <class A, class B> static bool sameOwner(const std::weak_ptr<A> &a, const std::weak_ptr<B> &b) {
        return !a.owner_before(b) && !b.owner_before(a);
    }
    struct Entry {
        std::weak_ptr<RetailLevelObject> identity;
        std::unique_ptr<View> view;
    };
    std::unordered_map<const RetailLevelObject *, Entry> live;
    std::vector<std::unique_ptr<View>> retired;
};
