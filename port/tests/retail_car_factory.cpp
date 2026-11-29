#include "retail_actor_deformation.h"
#include "city_assets.h"
#include "filesystem.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>

namespace {
using Process = RetailDeformationMesh;
using Pipeline = RetailActorDeformationPipeline;
constexpr auto car = RetailColladaFactory::carFactory;
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
template<class F> void rejects(F action) {
  bool failed = false;
  try { action(); } catch (const std::exception&) { failed = true; }
  require(failed,"Expected explicit CarFactory composition rejection");
}
std::uint32_t bits(float value) { std::uint32_t result; std::memcpy(&result,&value,4); return result; }
CityNode node(const char* uid, const char* scope = "") {
  CityNode result{}; result.name = uid; result.jointName = scope; result.parent = -1;
  result.rotation = {0,0,0,1}; result.scale = {1,1,1}; return result;
}
// Same nested ordinary/morph/skin shape as the actual vehicle body resources.
std::shared_ptr<RetailActorSceneSource> fixture() {
  auto source = std::make_shared<RetailActorSceneSource>(); auto& model = source->model;
  model.path = "car_fixture.bdae"; model.materialCatalog.push_back({"material",{}});
  for (const char* uid : {"base","front","back"}) {
    CityMesh mesh; mesh.name = uid; mesh.floatNormals = true;
    for (unsigned i = 0; i < 16; ++i) {
      const float offset = uid == std::string("base") ? 0.f : uid == std::string("front") ? 100.f : 200.f;
      mesh.positions.push_back({offset+float(i+1),offset+float(i+2),offset+float(i+3)});
      mesh.normals.push_back({0,1,0});
    }
    mesh.buffers.push_back({"",{2,3,4,4,5,6}});
    mesh.rawBoundsCm = RetailSkinBoundingBox{{{-1,-2,-3},{4,5,6}}}; model.meshes.push_back(std::move(mesh));
  }
  model.morphControllers.push_back({"morph","base",0,{{1,0},{2,0}}});
  model.nodes = {node("body"),node("Bip01-node","Bone")};
  model.nodes[0].geometry.push_back({{},"base",{{{},"material",0}}});
  model.nodes[0].instances.push_back({2,0,{},"skin",false});
  model.visualScenes.push_back({"visual","visual",0,model.nodes.size()});
  CitySkin skin{}; skin.meshName = "base"; skin.controllerUid = "skin"; skin.sourceUid = "morph";
  skin.bindShape = retailSceneIdentity; skin.joints.push_back({1,retailSceneIdentity,"Bone"});
  skin.vertices.resize(16,{{0,1}}); skin.jointBoundsCm = std::vector<RetailSkinBoundingBox>{};
  source->skins.push_back(std::move(skin)); return source;
}
RetailActorSceneMesh& bodySkin(RetailActorScene& scene) {
  for (const auto& resource : scene.meshes())
    if (resource->skin() && resource->baseMesh().morphRuntime()) return *resource;
  throw std::runtime_error("Actual nested skin/morph body resource is missing.");
}
// Literal caller arithmetic from Vehicle::collision 0x3134c0/0x31385c: value +
// amount, clamped by `> 1.0f`, then the shared compare/store/arm.
void collide(Process& morph, std::size_t target, float amount) {
  float changed = amount + morph.morphRuntime()->controller().targets.at(target).weight;
  if (changed > 1.0f) changed = 1.0f;
  morph.storeCarDamageWeight(target,changed);
}
void repair(Process& morph) { morph.storeCarDamageWeight(0,0.f); morph.storeCarDamageWeight(1,0.f); }

void contracts() {
  auto source = fixture();
  auto scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(source));
  auto& skin = bodySkin(*scene); auto& morph = skin.baseMesh();
  auto pipeline = Pipeline::create(scene,car);
  require(pipeline->factory() == car && Pipeline::create(scene,car) == pipeline,"One active CarFactory composition");
  rejects([&]{Pipeline::create(scene);});
  auto& mo = pipeline->process(morph); auto& sk = pipeline->process(skin);
  require(mo.carMorph() && !sk.carMorph() && mo.carPreparationArmed(),"CCarMorphingMesh gate starts armed; skin stays base");
  require(mo.processBuffersPresent() && mo.view(0).positionsPresent() && mo.view(0).normalsPresent() &&
          !sk.processBuffersPresent() && !sk.view(0).positionsPresent(),"Eager morph constructor allocation; deferred skin");
  require(mo.morphRuntime() == morph.morphRuntime(),"One canonical RetailMorphState");
  const auto persistent = &mo.view(0).streams().currentPositions;
  require(sk.prepare(0,0) == 16 && !mo.carPreparationArmed() && mo.morphBaseWeight() == 1.f &&
          mo.view(0).streams().currentPositions.at(2)[0] == 3.f,"Step0 computes persistent morph, skin registration16");
  require(sk.prepare(1,0) == 4 && !sk.sourceReleasePending() && sk.view(0).streams().currentPositions.at(2)[0] == 3.f,
          "Step1 gate returns16 and skin consumes persistent morph output");
  require(mo.prepare(0,0) == 16,"Closed gate skips base step0");
  mo.storeCarDamageWeight(0,0.f); mo.storeCarDamageWeight(1,-0.f);
  require(!mo.carPreparationArmed() && !std::signbit(morph.morphRuntime()->controller().targets[1].weight),"Equal store neither writes nor arms");
  collide(mo,0,.5f); require(mo.carPreparationArmed() && morph.morphRuntime()->controller().targets[0].weight == .5f,"Changed store arms");
  require(sk.prepare(0,0) == 16 && !mo.carPreparationArmed() && mo.morphBaseWeight() == .5f &&
          &mo.view(0).streams().currentPositions == persistent,"Re-armed step0 reuses persistent output");
  require(mo.view(0).streams().currentPositions.at(2)[0] == .5f*3.f + .5f*103.f,"Damage target contributes after rearm");
  collide(mo,0,.75f); collide(mo,0,.75f);
  require(morph.morphRuntime()->controller().targets[0].weight == 1.f,"Collision clamp at one");
  require(mo.prepare(0,0) == 4 && !mo.carPreparationArmed() && mo.morphBaseWeight() == 0.f,"Direct morph prepare uses same gate");
  repair(mo); require(mo.carPreparationArmed(),"Repair zero store arms");
  require(mo.prepare(1,0) == 16 && !mo.carPreparationArmed(),"Step1 consumes gate without base computation");
  require(mo.morphBaseWeight() == 0.f,"No kernel ran at gated step1");
  mo.storeCarDamageWeight(0,std::nanf("")); require(mo.carPreparationArmed(),"NaN compares unequal and stores");
  rejects([&]{mo.release(0);});
  sk.release(0);
  require(mo.processBuffersPresent() && mo.view(0).positionsPresent(),"Skin step1 release has no source obligation");
  // Lifetime: a released CarFactory Scene cannot rebuild constructor state.
  std::weak_ptr<Pipeline> weak = pipeline; pipeline.reset(); require(weak.expired(),"No Scene/process cycle");
  rejects([&]{Pipeline::create(scene);}); rejects([&]{Pipeline::create(scene,car);});
  // DefaultFactory Scene keeps reuse/recreation and cannot later become car.
  auto plain = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(source));
  auto first = Pipeline::create(plain); rejects([&]{Pipeline::create(plain,car);});
  auto& dm = first->process(bodySkin(*plain).baseMesh());
  require(!dm.carMorph() && !dm.processBuffersPresent(),"Default morph deferred without gate");
  rejects([&]{dm.carPreparationArmed();}); rejects([&]{dm.storeCarDamageWeight(0,1);});
  first.reset(); require(Pipeline::create(plain)->factory() == RetailColladaFactory::defaultFactory,"Default recreation");
  rejects([&]{Pipeline::create(plain,car);});
  rejects([&]{Pipeline::create(plain,static_cast<RetailColladaFactory>(7));});
  auto billboard = fixture(); billboard->model.nodes[1].userProperties = "BillBoard = 1";
  auto flagged = std::make_shared<RetailActorScene>(RetailActorLoadedResource::create(billboard));
  rejects([&]{Pipeline::create(flagged,car);});
  require(Pipeline::create(flagged)->factory() == RetailColladaFactory::defaultFactory,"Default factory has no billboard override");
}

void streamWords(const RetailDeformationView& view, bool normal) {
  const auto data = view.streams(); const auto& stream = normal ? data.currentNormals : data.currentPositions;
  std::cout << '[';
  for (std::size_t i = view.firstVertex(); i < view.endVertex(); ++i) {
    if (i != view.firstVertex()) std::cout << ',';
    std::cout << '[' << bits(stream.at(i)[0]) << ',' << bits(stream.at(i)[1]) << ',' << bits(stream.at(i)[2]) << ']';
  }
  std::cout << ']';
}

// Same scenario script as port/build/reviews/OG-107/OG-107-car-descriptors.py.
void carPhases(const std::shared_ptr<RetailActorLoadedResource>& loadedTemplate, const std::string& name) {
  for (const char* scenario : {"registration-draw","draw-first","damage","disabled-skin"}) {
    auto loaded = RetailActorLoadedResource::create(loadedTemplate->source()); // Separate physical load.
    auto scene = std::make_shared<RetailActorScene>(loaded);
    auto pipeline = Pipeline::create(scene,car);
    auto& skin = bodySkin(*scene); auto& morph = skin.baseMesh();
    auto& sk = pipeline->process(skin); auto& mo = pipeline->process(morph);
    require(morph.morphTargets().size() == 2,"Vehicle body morph has front and back damage targets");
    bool comma = false, morphDefined = false, skinDefined = false;
    std::cout << "car {\"model\":" << std::quoted(name) << ",\"scenario\":" << std::quoted(scenario) << ",\"phases\":[";
    const auto snapshot = [&](const char* phase, std::optional<std::uint32_t> flags = {}) {
      auto s = sk.view(0), m = mo.view(0);
      const auto& targets = morph.morphRuntime()->controller().targets;
      if (comma) std::cout << ',';
      comma = true;
      std::cout << "{\"phase\":" << std::quoted(phase) << ",\"flags\":";
      if (flags) std::cout << *flags; else std::cout << "null";
      std::cout << ",\"skinPresent\":" << sk.processBuffersPresent() << ",\"morphPresent\":" << mo.processBuffersPresent()
                << ",\"enabled\":" << sk.skinningEnabled() << ",\"dirty\":" << skin.skinCacheDirty()
                << ",\"release42\":" << sk.sourceReleasePending() << ",\"gate\":" << mo.carPreparationArmed()
                << ",\"skinPositionPresent\":" << s.positionsPresent() << ",\"skinNormalPresent\":" << s.normalsPresent()
                << ",\"morphPositionPresent\":" << m.positionsPresent() << ",\"morphNormalPresent\":" << m.normalsPresent()
                << ",\"positionAlias\":" << (s.positionsPresent() && m.positionsPresent() && &s.streams().currentPositions == &m.streams().currentPositions)
                << ",\"normalAlias\":" << (s.normalsPresent() && m.normalsPresent() && &s.streams().currentNormals == &m.streams().currentNormals)
                << ",\"first\":" << s.firstVertex() << ",\"end\":" << s.endVertex() << ",\"baseBits\":" << bits(mo.morphBaseWeight())
                << ",\"frontBits\":" << bits(targets[0].weight) << ",\"backBits\":" << bits(targets[1].weight);
      // Values are emitted only once an original kernel wrote them; eager or
      // draw-first storage before that has no claimed original value.
      if (morphDefined && m.positionsPresent()) {
        std::cout << ",\"morphPositions\":"; streamWords(m,false);
        if (m.normalsPresent()) {std::cout << ",\"morphNormals\":"; streamWords(m,true);}
      }
      if (skinDefined && s.positionsPresent()) {
        std::cout << ",\"skinPositions\":"; streamWords(s,false);
        if (s.normalsPresent()) {std::cout << ",\"skinNormals\":"; streamWords(s,true);}
      }
      std::cout << '}';
    };
    const auto step = [&](std::uint32_t index, const char* phase) {
      const bool armed = mo.carPreparationArmed();
      const auto flags = sk.prepare(index,0);
      if (armed && index == 0) morphDefined = true;
      if (sk.skinningEnabled() && index != 0 && (flags & 4)) skinDefined = morphDefined;
      snapshot(phase,flags);
      return flags;
    };
    snapshot("constructed");
    const std::string_view kind = scenario;
    if (kind == "registration-draw") {
      require(step(0,"registration0") == 16 && step(1,"draw1") == 4 && step(1,"draw1-again") == 4,"Car registration/draw flags");
      sk.release(0); skinDefined = false; snapshot("release-skin");
    } else if (kind == "draw-first") {
      require(step(1,"draw1-before-registration") == 4 && !mo.carPreparationArmed(),"Gated base step1 consumes gate");
      require(step(0,"registration0-closed") == 16,"Closed registration");
      collide(mo,0,.5f); snapshot("front-collision");
      require(step(0,"registration0-rearmed") == 16 && step(1,"draw1-defined") == 4,"Rearmed registration then draw");
      sk.release(0); skinDefined = false; snapshot("release-skin");
    } else if (kind == "damage") {
      step(0,"registration0"); step(1,"draw1");
      collide(mo,0,.3f); snapshot("front-collision-0.3");
      step(0,"registration0-front"); step(1,"draw1-front");
      collide(mo,1,.9f); snapshot("back-collision-0.9");
      collide(mo,1,.9f); snapshot("back-collision-clamped");
      step(0,"registration0-back"); step(1,"draw1-back");
      collide(mo,1,.5f); snapshot("back-collision-unchanged");
      step(0,"registration0-unchanged");
      repair(mo); snapshot("repair");
      step(0,"registration0-repaired"); step(1,"draw1-repaired");
      repair(mo); snapshot("repair-unchanged");
      sk.release(0); skinDefined = false; snapshot("release-skin");
    } else {
      sk.setSkinningEnabled(false); snapshot("disable-before-prepare");
      require(step(0,"registration0-disabled") == 4 && step(1,"draw1-disabled") == 16,"Disabled skin returns car morph flags");
      sk.setSkinningEnabled(true); snapshot("enable");
      step(1,"draw1-enabled");
      sk.setSkinningEnabled(false); snapshot("disable-present");
      sk.release(0); skinDefined = false; snapshot("release-disabled");
    }
    std::cout << "]}\n";
  }
}

void actualAssets(const std::filesystem::path& directory) {
  ResourceFileSystem files(directory);
  // Every serialized tag3 record is a Vehicle whose Load 0x30ff41 passes
  // CCarFactory::getInstance to LevelObject::Load. Other object kinds use
  // CGameFactory; DefaultFactory is the generic database default.
  std::map<std::string, unsigned> metatypes, placed;
  for (const auto& vehicle : loadCityVehicleMetatypes(files)) ++metatypes[vehicle.model];
  const auto city = loadCityAssets(files);
  for (const auto& district : city.districts)
    for (const auto& vehicle : district.vehicles) ++placed[vehicle.model];
  std::set<std::string> models;
  for (const auto& [model, count] : metatypes) models.insert(model);
  for (const auto& [model, count] : placed) models.insert(model);
  unsigned records = 0;
  for (const auto& [model, count] : metatypes) records += count;
  std::cout << "vehicles {\"metatypeRecords\":" << records << ",\"placedRecords\":";
  unsigned placedRecords = 0; for (const auto& [model, count] : placed) placedRecords += count;
  std::cout << placedRecords << ",\"models\":[";
  bool comma = false;
  for (const auto& model : models) { std::cout << (comma ? "," : "") << std::quoted(model); comma = true; }
  std::cout << "]}\n";
  for (const auto& model : models) {
    require(!model.empty(),"Vehicle record without CarFactory scene");
    auto loaded = RetailActorLoadedResource::load(files,model);
    auto scene = std::make_shared<RetailActorScene>(loaded);
    auto pipeline = Pipeline::create(scene,car);
    auto& skin = bodySkin(*scene);
    unsigned morphs = 0;
    for (const auto& mesh : scene->meshes()) if (mesh->morphRuntime()) ++morphs;
    require(morphs == 1,"Each vehicle model has one body morph");
    std::cout << "carmodel {\"model\":" << std::quoted(model) << ",\"skinUid\":" << std::quoted(skin.uid())
              << ",\"morphUid\":" << std::quoted(skin.baseMesh().uid()) << ",\"targets\":[";
    for (std::size_t i = 0; i < skin.baseMesh().morphTargets().size(); ++i)
      std::cout << (i ? "," : "") << std::quoted(skin.baseMesh().morphTargets()[i]->uid());
    std::cout << "]}\n";
    pipeline.reset();
    carPhases(loaded,model.substr(model.find_last_of('/') + 1));
  }
  require(models.size() == 21,"All supplied CarFactory vehicle models accounted for");
}
}
int main(int argc, char** argv) {
  try {
    contracts();
    if (argc == 3 && std::string(argv[1]) == "--assets") actualAssets(argv[2]);
    std::cout << "CarFactory deformation composition checks passed.\n"; return 0;
  } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
