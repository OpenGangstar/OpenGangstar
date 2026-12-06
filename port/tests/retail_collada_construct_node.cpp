// OG-247: CColladaDatabase::constructNode(scene, node, factory) 0x2971c9 in the native CGameFactory
// (RetailColladaSceneFactory::constructNode over RetailActorScene::constructNode).
//
//   retail_collada_construct_node_test                  the original-execution trace's shape
//   retail_collada_construct_node_test --assets <dir>   also the native construction of every case over the
//                                                       retail resources, against the original
//
// tests/retail_collada_construct_node_original.inc is port/build/reviews/OG-247/og247_construct_node.py's
// execution of the original 0x2971c8 / 0x2970d0 / 0x297084 / 0x297030 / 0x294e20 / 0x296e6c over the retail
// gun_rpg.bdae and gun_beretta.bdae images: which SNode getNode finds (depth-first, preorder, in library
// visual scene 0), a fresh root from the factory's createScene with that one subtree as its child (no
// visual-scene container), the subtree reference's drop (the root's child edge holds the node's only
// reference, the returned root its construction reference), no onPostLoad / constructScene(bool) /
// constructAnimator, NULL for a missing SNode before any createScene. The authored subtree rows (UID, TRS,
// instances, bind_material targets) are the records of the SNode the original found.
//
// A missing resource is NULL in the original (CResFileManager::load) and throws natively, as constructScene
// (WORLD_LOAD.md "Factory animator tail").
#include "filesystem.h"
#include "retail_actor_deformation.h"
#include "retail_actor_material.h"
#include "retail_actor_scene.h"
#include "retail_collada_animator.h"
#include "world_session.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
#include "retail_collada_construct_node_original.inc"

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}

struct Case {
    std::string tag, file, node;
};
const Case cases[] = {{"rpg", "gun_rpg.bdae", "gun_rpg-node"},
                      {"rocket", "gun_rpg.bdae", "gun_rocket-node"},
                      {"rpg-dummy", "gun_rpg.bdae", "rocket_dummy_gun-node"},
                      {"beretta", "gun_beretta.bdae", "gun_beretta-node"},
                      {"beretta-pivot", "gun_beretta.bdae", "gun_beretta-node_PIVOT"},
                      {"beretta-flash", "gun_beretta.bdae", "flash_dummy_gun-node"},
                      {"missing-node", "gun_rpg.bdae", "no_such-node"},
                      {"missing-file", "no_such.bdae", "gun_rpg-node"}};

std::vector<std::string> original(const std::string &tag) {
    std::vector<std::string> out;
    const std::string prefix = tag + ": ";
    for (const char *line : og247OriginalConstructNode)
        if (std::string(line).rfind(prefix, 0) == 0)
            out.push_back(std::string(line).substr(prefix.size()));
    require(!out.empty(), "original trace has no case " + tag);
    return out;
}
std::vector<std::string> subtreeRows(const std::vector<std::string> &lines) {
    std::vector<std::string> out;
    for (const auto &line : lines)
        if (line.rfind("node depth ", 0) == 0)
            out.push_back(line);
    return out;
}
bool contains(const std::vector<std::string> &lines, const std::string &text) {
    for (const auto &line : lines)
        if (line.find(text) != std::string::npos)
            return true;
    return false;
}

// The trace shape every found case shares, and the missing cases'.
void shape() {
    for (const auto &c : cases) {
        const auto lines = original(c.tag);
        require(lines.front() == "CResFileManager::load ./" + c.file + " flags=0,0 byte18=90",
                c.tag + ": CResFileManager::load(name, false, NULL) with byte +0x18 still set");
        require(!contains(lines, "onPostLoad") && !contains(lines, "constructScene(bool)") &&
                    !contains(lines, "constructAnimator"),
                c.tag + ": no CRootSceneNode::onPostLoad, no constructScene(bool) tail, no constructAnimator");
        require(lines.back().rfind("node depth", 0) == 0 || lines.back() == "byte18=90",
                c.tag + ": byte +0x18 restored");
        if (c.tag == "missing-file") {
            require(lines == std::vector<std::string>{lines.front(), "return NULL", "byte18=90"},
                    c.tag + ": a NULL resource returns NULL without a database");
            continue;
        }
        if (c.tag == "missing-node") {
            require(lines == std::vector<std::string>{lines.front(), "~CColladaDatabase resource=resource refcount=2 byte18=0",
                                                      "return NULL", "byte18=90"},
                    c.tag + ": getNode NULL returns NULL before any createScene");
            continue;
        }
        const std::vector<std::string> expected{
            lines.front(),
            "factory.createScene database.resource=resource",
            "constructNode(SNode " + c.node + ", root root) database.resource=resource factory=factory",
            "root.addChild root.ISceneNode node refcount=2",
            "~CColladaDatabase resource=resource refcount=2 byte18=0",
            "return root.ISceneNode root.refcount=1",
            "child node refcount=1",
            "byte18=90"};
        require(std::vector<std::string>(lines.begin(), lines.begin() + 8) == expected,
                c.tag + ": createScene, constructNode(SNode, root), root addChild, drop, ~CColladaDatabase");
        require(subtreeRows(lines).front().rfind("node depth 0 uid " + c.node + " ", 0) == 0,
                c.tag + ": getNode found the SNode of that UID");
    }
    std::cout << "original constructNode trace: " << std::size(og247OriginalConstructNode) << " lines, "
              << std::size(cases) << " cases\n";
}

std::string bits(float value) {
    std::uint32_t word;
    std::memcpy(&word, &value, 4);
    char text[9];
    std::snprintf(text, sizeof text, "%08x", word);
    return text;
}
std::string fragment(const std::string &uid) { return "#" + uid; }

// The native subtree as the original's rows: each authored container (preorder), its TRS, and per mesh
// child (one per SInstanceGeometry) the mesh UID and its node materials.
void nativeRows(const RetailActorSceneNode &node, int depth, std::vector<std::string> &out) {
    std::string trs;
    for (const auto v : node.position())
        trs += (trs.empty() ? "" : " ") + bits(v);
    for (const auto v : node.rotation())
        trs += " " + bits(v);
    for (const auto v : node.scale())
        trs += " " + bits(v);
    std::string instances;
    std::vector<const RetailActorSceneNode *> authored;
    for (const auto *child : node.children()) {
        if (child->sourceIndex()) {
            authored.push_back(child);
            continue;
        }
        require(child->mesh() != nullptr, "a non-authored child of an SNode container is its mesh instance");
        std::string materials;
        for (std::size_t i = 0; i < child->materialCount(); ++i)
            materials += (i ? " " : "") + fragment(child->materialOwner(i)->uid());
        instances += (instances.empty() ? "" : "; ") + std::string("kind 3 url ") + fragment(child->mesh()->uid()) +
                     " materials [" + materials + "]";
    }
    out.push_back("node depth " + std::to_string(depth) + " uid " + node.uid() + " trs " + trs + " instances [" +
                  instances + "]");
    for (const auto *child : authored)
        nativeRows(*child, depth + 1, out);
}

void retail(const std::string &directory) {
    ResourceFileSystem files(directory);
    RetailColladaAnimatorDatabase animators(files);
    RetailColladaSceneFactory game(files, animators, RetailColladaSceneFactory::Kind::gameFactory);
    std::size_t built = 0;
    for (const auto &c : cases) {
        const auto lines = original(c.tag);
        const auto name = "./" + c.file;
        if (c.tag == "missing-file") {
            bool threw = false;
            try {
                game.constructNode(name, c.node);
            } catch (const std::exception &) {
                threw = true;
            }
            require(threw, c.tag + ": a missing resource throws natively (NULL in the original)");
            continue;
        }
        auto root = game.constructNode(name, c.node);
        if (c.tag == "missing-node") {
            require(root == nullptr, c.tag + ": no such SNode returns NULL");
            continue;
        }
        require(root != nullptr, c.tag + ": the SNode is found");
        // The returned construction reference is the only one (root.refcount=1); the factory keeps a weak one.
        require(root.use_count() == 1 && game.owner(*root) == root, c.tag + ": the caller owns the only reference");
        auto &r = root->root();
        require(r.type() == retailActorRootType && r.uid() == root->source().model.path && !root->postLoaded() &&
                    r.animatorCount() == 0 && r.children().size() == 1,
                c.tag + ": a CRootSceneNode without onPostLoad or animator, the one subtree as its only child");
        const auto &top = *r.children()[0];
        require(top.uid() == c.node && top.parent() == &r && !top.edgeGrabbed(),
                c.tag + ": the SNode's node is the root's child, owned by the construction (child refcount=1)");
        // No onPostLoad: no updateAbsolutePosition(true), so every absolute matrix is still the constructor's.
        for (const auto &node : root->nodes())
            require(node->absolute() == retailSceneIdentity, c.tag + ": no absolute update without onPostLoad");
        std::vector<std::string> native;
        nativeRows(top, 0, native);
        const auto expected = subtreeRows(lines);
        require(native == expected, c.tag + ": the native subtree differs from the original's SNode subtree:\n  " +
                                        (native.empty() ? std::string() : native.front()) + "\n  " + expected.front());
        // The same SNode under a whole-scene construction carries the same local TRS.
        const auto whole = game.constructScene(name);
        // OG-402: CGameFactory's vtable 0x4a8ae8 keeps CColladaFactory's createSkin 0x29d061 / createMorph 0x29d27d,
        // so both constructions carry the DefaultFactory deformation composition over the returned scene, which owns
        // it (the returned reference shares its ownership: still the caller's only one).
        {
            const auto subtree = root->deformation();
            const auto scene = whole->deformation();
            require(subtree && &subtree->scene() == root.get() &&
                        subtree->factory() == RetailColladaFactory::defaultFactory && scene &&
                        &scene->scene() == whole.get() && scene->factory() == RetailColladaFactory::defaultFactory,
                    c.tag + ": the CGameFactory constructions compose the DefaultFactory deformation pipeline");
        }
        require(whole->postLoaded() && whole->root().findUid(c.node) &&
                    whole->root().findUid(c.node)->position() == top.position() &&
                    whole->root().findUid(c.node)->rotation() == top.rotation(),
                c.tag + ": constructScene runs onPostLoad; the SNode's local TRS agrees");
        std::cout << "  " << c.tag << ": " << native.size() << " authored nodes, " << root->nodes().size()
                  << " native nodes, " << root->meshes().size() << " meshes, " << root->materialLibrary().size()
                  << " materials: equal to the original\n";
        ++built;
    }
    std::cout << built << " retail constructNode cases equal the original\n";
}
} // namespace

int main(int argc, char **argv) {
    try {
        shape();
        if (argc >= 3 && std::string(argv[1]) == "--assets")
            retail(argv[2]);
        std::cout << "constructNode checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
