#include "retail_steering.h"
#include "retail_height.h"
#include "retail_actor_physics.h"
#include "retail_actor_scene.h"
#include "retail_animation.h"
#include "filesystem.h"
#include <iomanip>
#include <cstring>

#include <cmath>
#include <iostream>
#include <list>
#include <stdexcept>

namespace {
void require(bool value, const char* message)
{
    if (!value) throw std::runtime_error(message);
}

void near(float actual, float expected, const char* message, float tolerance = .02f)
{
    require(std::abs(actual - expected) < tolerance, message);
}

b2AABB bounds(float x1 = -2000, float y1 = -2000, float x2 = 2000, float y2 = 2000)
{
    b2AABB result;
    result.lowerBound.Set(x1, y1);
    result.upperBound.Set(x2, y2);
    return result;
}

struct Fixture {
    RetailPhysicsOwnerState actorOwner{5, 100, 0, 0};
    RetailSteeringActor actor{actorOwner, b2Vec2(0, 0), 2};
    RetailPhysicsOwnerState obstacleOwner{7, 0, 0, 0};
    std::list<RetailPhysicsBodyData> records;
    // Bodies die before all metadata, owners and actor references.
    b2World world{bounds(), b2Vec2(0, 0), true};

    b2Body* body(float x, float y)
    {
        records.push_back({&obstacleOwner, RetailPhysicsZBounds{-10000, 10000}, {0, 0, 0, 0}, false});
        b2BodyDef definition;
        definition.position.Set(x, y);
        definition.userData = &records.back();
        return world.CreateBody(&definition);
    }
    b2Shape* circle(float x, float y, float radius = .3f)
    {
        b2CircleDef circle;
        circle.radius = radius;
        return body(x, y)->CreateShape(&circle);
    }
    b2Shape* box(float x, float y, float halfX = .2f, float halfY = 2.f, float angle = 0)
    {
        auto* owner = body(x, y);
        require(owner->SetXForm(b2Vec2(x, y), angle), "Box fixture left the world.");
        b2PolygonDef definition;
        definition.SetAsBox(halfX, halfY);
        return owner->CreateShape(&definition);
    }
    RetailPhysicsBodyData& data(b2Shape* shape)
    {
        return *static_cast<RetailPhysicsBodyData*>(shape->GetBody()->GetUserData());
    }
    bool detailed(const RetailSteeringPoint& destination, RetailSteeringPoint& hit, RetailSteeringPoint& adjusted)
    {
        return retailCanGoToPoint(world, actor, destination, hit, adjusted);
    }
};

void checkClearAndOverloads()
{
    Fixture fixture;
    const RetailSteeringPoint destination{1000, 0, 100};
    RetailSteeringPoint hit{-1, -1, -1}, adjusted{17, 23, 29};
    require(fixture.detailed(destination, hit, adjusted), "An empty offset query was obstructed.");
    require(hit.x == 1000 && hit.y == 0 && hit.z == 100, "Clear hit output did not equal destination.");
    require(adjusted.x == 17 && adjusted.y == 23 && adjusted.z == 29, "Clear query modified unused adjusted output.");
    require(retailCanGoToPoint(fixture.world, fixture.actor, destination), "Empty point query failed its equal-axis padding.");
    require(retailCanGoToPoint(fixture.world, fixture.actor, {0, 0, 100}), "Zero-length point query changed its original zero normalization.");
    require(fixture.detailed({0, 0, 100}, hit, adjusted), "Zero-length character query fabricated an obstruction.");
    fixture.circle(5, .5f, .1f);
    require(!fixture.detailed(destination, hit, adjusted), "The offset ray ignored an off-centre obstacle.");
    require(retailCanGoToPoint(fixture.world, fixture.actor, destination), "The point overload incorrectly acquired offset rays.");
    fixture.actorOwner.levelCategory = 7;
    bool rejected = false;
    try { fixture.detailed(destination, hit, adjusted); }
    catch (const std::domain_error&) { rejected = true; }
    require(rejected, "A zero-margin degenerate AABB silently acquired fabricated padding.");
    require(fixture.detailed({1000, 200, 100}, hit, adjusted), "Nondegenerate zero-margin clear query failed.");
}

void checkCircleAndMargins()
{
    for (float y : {.5f, -.5f}) {
        Fixture fixture;
        fixture.circle(5, y);
        RetailSteeringPoint hit{}, adjusted{};
        require(!fixture.detailed({1000, 0, 100}, hit, adjusted), "A circle failed to obstruct its offset ray.");
        near(hit.x, 470, "Circle intersection fraction was not propagated to hit X.");
        near(hit.z, 100, "Node-backed circle intersection lost its Z.");
        near(adjusted.x, 500, "Circle adjustment did not use body origin.");
        near(adjusted.y, y > 0 ? -75.f : 75.f, "Circle first/second-ray 75 cm adjustment changed.");
        near(adjusted.z, 100, "Circle adjustment did not preserve scratch Z.");
    }
    for (int category : {5, 8, 3}) {
        Fixture fixture;
        fixture.actorOwner.levelCategory = category;
        const float offset = category == 3 ? 1.5f : .5f;
        fixture.circle(5, offset);
        RetailSteeringPoint hit{}, adjusted{};
        require(!fixture.detailed({1000, 0, 100}, hit, adjusted), "Live actor category did not select original margin.");
        near(hit.x, 470, "Margin-selected ray hit the wrong circle coordinate.");
        near(adjusted.y, -75, "Category margin and circle centre adjustment were conflated.");
    }
    Fixture threeD;
    threeD.circle(5, .5f, .05f);
    RetailSteeringPoint hit{}, adjusted{};
    require(threeD.detailed({1000, 0, 1100}, hit, adjusted), "Offset normalization incorrectly discarded destination Z.");
    // Direction is (1/sqrt(2),0,1/sqrt(2)), so offset Y is 0.353553 m.
    near(hit.z, 1100, "Full 3D clear hit lost destination Z.");
}

void checkPolygonCorners()
{
    for (int category : {5, 3}) {
        Fixture fixture;
        fixture.actorOwner.levelCategory = category;
        fixture.box(5, 0);
        RetailSteeringPoint hit{}, adjusted{};
        require(!fixture.detailed({1000, 0, 100}, hit, adjusted), "A rectangle did not obstruct the first ray.");
        const float extension = category == 3 ? 200.f : 100.f;
        const float length = std::sqrt(20.f * 20.f + 200.f * 200.f);
        near(hit.x, 480, "Rectangle first-hit X differs from its left face.");
        near(adjusted.x, 480 - 20 / length * extension, "Polygon X did not extend the selected corner from body origin.");
        near(adjusted.y, 200 + 200 / length * extension, "Polygon Y did not extend the selected corner.");
        near(adjusted.z, 100, "Polygon adjustment lost scratch Z.");
    }
    Fixture second;
    second.box(5, -.5f, .2f, .1f);
    RetailSteeringPoint hit{}, adjusted{};
    require(!second.detailed({1000, 0, 100}, hit, adjusted), "Second-ray rectangle was missed.");
    const float length = std::sqrt(20.f * 20.f + 10.f * 10.f);
    near(adjusted.x, 480 - 20 / length * 100, "Second-ray corner X changed.");
    near(adjusted.y, -40 + 10 / length * 100, "Zero cross product must choose the original current corner.");

    Fixture rotated;
    rotated.box(5, 0, 2, .2f, b2_pi / 2);
    require(!rotated.detailed({1000, 0, 100}, hit, adjusted), "Rotated polygon normal matching failed.");
    // Upper-left world corner (4.8,2), extended from centre (5,0).
    const float rotatedLength = std::sqrt(20.f * 20.f + 200.f * 200.f);
    near(adjusted.x, 480 - 20 / rotatedLength * 100, "Rotated corner transformation lost world X.");
    near(adjusted.y, 200 + 200 / rotatedLength * 100, "Rotated corner transformation lost world Y.");

    Fixture positive;
    positive.box(5, .8f);
    require(!positive.detailed({1000, 0, 100}, hit, adjusted), "Positive-cross polygon was missed.");
    near(adjusted.x, 480 - 20 / rotatedLength * 100, "Positive cross selected the wrong polygon corner X.");
    near(adjusted.y, -120 - 200 / rotatedLength * 100, "Positive cross did not advance the corner index modulo four.");

    Fixture five;
    b2PolygonDef pentagon;
    pentagon.vertexCount = 5;
    pentagon.vertices[0].Set(-.2f, 1);
    pentagon.vertices[1].Set(-.2f, -1);
    pentagon.vertices[2].Set(.2f, -1);
    pentagon.vertices[3].Set(.3f, 0);
    pentagon.vertices[4].Set(.2f, 1);
    five.body(5, 0)->CreateShape(&pentagon);
    require(!five.detailed({1000, 0, 100}, hit, adjusted), "A valid first-four normal on a five-vertex polygon was rejected.");
    const float fiveLength = std::sqrt(20.f * 20.f + 100.f * 100.f);
    near(adjusted.x, 480 - 20 / fiveLength * 100, "Five-vertex polygon corner X changed.");
    near(adjusted.y, 100 + 100 / fiveLength * 100, "Five-vertex polygon corner Y changed.");
}

void checkQueryFilters()
{
    for (int mode = 0; mode < 7; ++mode) {
        Fixture fixture;
        auto* shape = fixture.circle(5, 0, 1);
        auto filter = shape->GetFilterData();
        filter.categoryBits = mode < 4 ? 0 : 1;
        filter.groupIndex = mode == 0 ? 9 : 3;
        filter.maskBits = mode == 1 || mode == 4 ? 0 : 0xffff;
        shape->SetFilterData(filter);
        if (mode == 3) {
            // Real sensor geometry, not a mutated sensor flag.
            fixture.world.DestroyBody(shape->GetBody());
            auto* owner = fixture.body(5, 0);
            b2CircleDef definition;
            definition.radius = 1;
            definition.isSensor = true;
            shape = owner->CreateShape(&definition);
        }
        if (mode == 5) fixture.data(shape).owner = &fixture.actorOwner;
        if (mode == 6) {
            fixture.data(shape).owner = nullptr;
            fixture.data(shape).nodeBounds.reset();
            fixture.data(shape).heightsCm = {900, 900, 0, 0};
        }
        RetailSteeringPoint hit{}, adjusted{};
        const bool skipped = mode == 0 || mode == 1 || mode == 3 || mode == 5;
        require(fixture.detailed({1000, 0, 100}, hit, adjusted) == (skipped || mode == 6),
                "Detailed category/group/mask/sensor/self/ownerless gate changed.");
        require(retailCanGoToPoint(fixture.world, fixture.actor, {1000, 0, 100}) == skipped,
                "Point overload's distinct candidate filtering changed.");
    }
}

void checkHeightAndScratch()
{
    Fixture fixture;
    auto* circle = fixture.circle(5, 0, 1);
    auto& data = fixture.data(circle);
    RetailSteeringPoint hit{}, adjusted{};
    data.nodeBounds = RetailPhysicsZBounds{100, 100};
    require(!fixture.detailed({1000, 0, 100}, hit, adjusted), "Inclusive node-height endpoints were rejected.");
    data.nodeBounds = RetailPhysicsZBounds{101, 200};
    require(fixture.detailed({1000, 0, 100}, hit, adjusted), "Height-rejected offset hit still obstructed the detailed overload.");
    require(!retailCanGoToPoint(fixture.world, fixture.actor, {1000, 0, 100}),
            "Point overload lost its retained fraction after height rejection.");
    data.nodeBounds.reset();
    data.heightsCm = {101, 200, -10000, 10000};
    data.jumpSurface = true;
    require(fixture.detailed({1000, 0, 100}, hit, adjusted), "Steering invented four-height or jump-flag interval semantics.");
    data.heightsCm = {900, 900, -10000, 10000};
    require(!fixture.detailed({1000, 0, 100}, hit, adjusted), "Equal node-less heights did not bypass Z rejection.");
    near(adjusted.z, 0, "Equal-height query fabricated scratch intersection Z.");
    fixture.obstacleOwner.levelCategory = 3;
    require(!fixture.detailed({1000, 0, 100}, hit, adjusted), "Equal-height vehicle circle was missed.");
    near(adjusted.x, 0, "Equal-height vehicle query fabricated scratch X.");
    near(adjusted.y, 100, "Equal-height vehicle query changed zero-cross side adjustment.");
    near(adjusted.z, 0, "Equal-height vehicle query fabricated scratch Z.");

    Fixture firstRay;
    auto* polygon = firstRay.box(5, 0, .2f, 2, b2_pi / 4);
    firstRay.data(polygon).nodeBounds = RetailPhysicsZBounds{600, 650};
    // First (+Y) ray hits near x4.217, Z521.7; second hits near x5.217,
    // Z621.7. Height rejection of the first hit must not try the second ray.
    require(firstRay.detailed({1000, 0, 1100}, hit, adjusted),
            "A height-rejected first-ray hit incorrectly fell through to its second ray.");
}

void checkStrictFractionAndOrder()
{
    Fixture endpoint;
    endpoint.box(10.2f, 0);
    RetailSteeringPoint hit{}, adjusted{7, 11, 13};
    require(endpoint.detailed({1000, 0, 100}, hit, adjusted), "Fraction exactly one replaced the no-hit state.");
    require(adjusted.x == 7 && adjusted.y == 11 && adjusted.z == 13, "Endpoint hit changed unused adjustment.");
    require(retailCanGoToPoint(endpoint.world, endpoint.actor, {1000, 0, 100}), "Point endpoint fraction was treated as obstructed.");

    Fixture ties;
    auto* upper = ties.circle(5, .5f);
    auto* lower = ties.circle(5, -.5f);
    b2Shape* ordered[100]{};
    const auto count = ties.world.Query(bounds(-.5f, -.5f, 10.5f, .5f), ordered, 100);
    require(count == 2 && ((ordered[0] == upper && ordered[1] == lower) ||
                          (ordered[0] == lower && ordered[1] == upper)), "Tie fixture query changed shape identities.");
    require(!ties.detailed({1000, 0, 100}, hit, adjusted), "Equal-fraction obstacles were missed.");
    near(adjusted.y, ordered[0] == upper ? -75.f : 75.f, "Equal fraction overwrote the first query-order hit.");

    Fixture firstAccepted;
    auto* left = firstAccepted.circle(3, 0, 1);
    firstAccepted.circle(7, 0, 1);
    b2Shape* initial[100]{};
    require(firstAccepted.world.Query(bounds(0, 0, 10, .01f), initial, 100) == 2,
            "First-accepted fixture did not return both shapes.");
    const bool firstIsLeft = initial[0] == left;
    firstAccepted.actor.positionXYCm.x = firstIsLeft ? 1000.f : 0.f;
    const RetailSteeringPoint end{firstIsLeft ? 400.f : 600.f, 0, 100};
    b2Shape* finalOrder[100]{};
    require(firstAccepted.world.Query(bounds(firstIsLeft ? 4.f : 0.f, 0, firstIsLeft ? 10.f : 6.f, .01f),
                                     finalOrder, 100) == 2 && finalOrder[0] == initial[0],
            "First-accepted fixture lost its native broad-phase order.");
    require(retailCanGoToPoint(firstAccepted.world, firstAccepted.actor, end),
            "Point overload sorted by fraction instead of returning its first accepted endpoint hit.");
    require(!firstAccepted.detailed(end, hit, adjusted), "Detailed overload failed to retain its nearer offset hit.");

    Fixture cap;
    for (int i = 0; i < 101; ++i) cap.circle(5, 0, 1);
    b2Shape* limited[100]{};
    b2Shape* all[102]{};
    const auto query = bounds(-.5f, -.5f, 10.5f, .5f);
    require(cap.world.Query(query, limited, 100) == 100 && cap.world.Query(query, all, 102) == 101,
            "The real broad phase did not produce the 101-shape cap fixture.");
    for (auto* shape : limited) cap.data(shape).owner = &cap.actorOwner;
    require(cap.detailed({1000, 0, 100}, hit, adjusted), "Detailed steering exceeded its original 100-shape query cap.");
    require(retailCanGoToPoint(cap.world, cap.actor, {1000, 0, 100}), "Point steering exceeded its original 100-shape query cap.");
}

void checkLaterRejectedScratch()
{
    Fixture fixture;
    fixture.obstacleOwner.levelCategory = 3;
    auto* left = fixture.circle(3, 0, 1);
    fixture.circle(7, 0, 1);
    b2Shape* order[100]{};
    require(fixture.world.Query(bounds(-.5f, -.5f, 10.5f, .5f), order, 100) == 2,
            "Retained scratch fixture did not return both shapes.");
    const bool forward = order[0] == left;
    fixture.actor.positionXYCm.x = forward ? 0.f : 1000.f;
    fixture.data(order[1]).nodeBounds = RetailPhysicsZBounds{5000, 6000};
    RetailSteeringPoint hit{}, adjusted{};
    require(!fixture.detailed({forward ? 1000.f : 0.f, 0, 1100}, hit, adjusted),
            "Nearest accepted obstacle was lost after a later height rejection.");
    // Full 3D direction gives |offsetY|=0.5/sqrt(2). The first and second
    // circle entry distances are respectively 3-sqrt(0.875),7-sqrt(0.875) m.
    const float halfChord = std::sqrt(.875f);
    const float nearestDistanceCm = (3.f - halfChord) * 100.f;
    const float laterDistanceCm = (7.f - halfChord) * 100.f;
    near(hit.x, forward ? nearestDistanceCm : 1000.f - nearestDistanceCm,
         "Closest hit fraction was replaced by later rejected scratch.");
    near(adjusted.x, forward ? laterDistanceCm : 1000.f - laterDistanceCm,
         "Vehicle adjustment failed to retain later rejected scratch X.");
    near(adjusted.z, 100.f + laterDistanceCm,
         "Adjusted scratch Z was incorrectly saved with the closest accepted hit.");
}

void checkVehicleAndFailures()
{
    for (float y : {.4f, -.4f}) {
        Fixture fixture;
        fixture.obstacleOwner.levelCategory = 3;
        fixture.circle(5, y);
        RetailSteeringPoint hit{}, adjusted{};
        require(!fixture.detailed({1000, 0, 100}, hit, adjusted), "Vehicle circle was missed.");
        near(adjusted.x, 500.f - std::sqrt(.3f * .3f - .1f * .1f) * 100.f,
             "Vehicle adjustment did not use retained intersection scratch X.");
        near(adjusted.y, y > 0 ? 100.f : -100.f, "Vehicle-relative cross-product sign or 50 cm offset changed.");
    }
    for (int mode = 0; mode < 3; ++mode) {
        Fixture fixture;
        b2Shape* shape;
        if (mode == 0) {
            shape = fixture.circle(5, 0, 1);
            shape->GetBody()->SetUserData(nullptr);
        } else {
            b2PolygonDef definition;
            if (mode == 1) {
                definition.vertexCount = 3;
                definition.vertices[0].Set(-1, -1);
                definition.vertices[1].Set(1, 0);
                definition.vertices[2].Set(-1, 1);
            } else {
                definition.vertexCount = 5;
                definition.vertices[0].Set(-.2f, -1);
                definition.vertices[1].Set(.2f, -1);
                definition.vertices[2].Set(.3f, 0);
                definition.vertices[3].Set(.2f, 1);
                definition.vertices[4].Set(-.2f, 1);
            }
            shape = fixture.body(5, 0)->CreateShape(&definition);
        }
        RetailSteeringPoint hit{}, adjusted{};
        bool rejected = false;
        try { fixture.detailed({1000, 0, 100}, hit, adjusted); }
        catch (const std::logic_error&) { rejected = true; }
        require(rejected, "Unsupported native metadata or polygon entries silently acquired approximate steering.");
        if (mode == 0) {
            rejected = false;
            try { retailCanGoToPoint(fixture.world, fixture.actor, {1000, 0, 100}); }
            catch (const std::logic_error&) { rejected = true; }
            require(rejected, "Point query accepted intersected missing metadata.");
        }
    }
}
struct LiveNode final : RetailPhysicsNodeReads {
    std::shared_ptr<const RetailActorCollisionBinding> actual;
    mutable unsigned calls=0;
    explicit LiveNode(std::shared_ptr<const RetailActorCollisionBinding> binding):actual(std::move(binding)) {}
    const RetailPhysicsOwnerState& ownerIdentity() const override { return actual->ownerIdentity(); }
    RetailPhysicsZBounds transformedBoundingBoxCm() const override { ++calls;return actual->transformedBoundingBoxCm(); }
};
void liveRetailNodes(const std::string& assets) {
    ResourceFileSystem files(assets);
    const auto dumpVector=[](const RetailSteeringPoint& v) {
        std::array<float,3> values{v.x,v.y,v.z};std::cout<<'[';
        for(size_t i=0;i<3;++i) {if(i)std::cout<<',';uint32_t bits;std::memcpy(&bits,&values[i],4);std::cout<<bits;}
        std::cout<<']';
    };
    for(const auto* model : {"char_pthug.bdae","char_pthug_jail.bdae"}) {
        const auto source=loadRetailActorSceneSource(files,model);
        for(bool detailed : {false,true}) {
            Fixture f;
            auto scene=std::make_shared<RetailActorScene>(source);
            RetailActorSceneNode* skin=nullptr;
            for(const auto& n:scene->nodes()) if(n->type()==retailSceneSkinnedMeshType)skin=n.get();
            require(skin,"Actual retained Player skin node");
            RetailAnimationClock clock{};
            auto binding=std::make_shared<RetailActorCollisionBinding>(f.obstacleOwner,clock,scene,scene->root(),*skin);
            auto node=std::make_shared<LiveNode>(binding);
            auto* shape=f.circle(5,detailed?.5f:0.f,.3f);
            auto& data=f.data(shape);data.nodeBounds.reset();data.liveOwner=binding;data.liveNode=node;
            for(unsigned phase=0;phase<6;++phase) {
                if(phase==1){scene->root().setPosition({0,0,1000});scene->root().updateAbsolutePosition(true);}
                else if(phase==2)skin->mesh()->computeBoundingBox();
                else if(phase==3){scene->root().setPosition({0,0,2000});scene->root().onAnimate(20);skin->mesh()->skinMatrices();}
                else if(phase==4)scene->root().onAnimate(21);
                else if(phase==5){scene->root().onAnimate(22);shape->GetBody()->SetXForm(b2Vec2(5,detailed?0.f:.309f),0);}
                RetailSteeringPoint hit{-1,-1,-1},adjusted{17,23,29};
                node->calls=0;
                const bool result=detailed?f.detailed({1000,0,100},hit,adjusted):retailCanGoToPoint(f.world,f.actor,{1000,0,100});
                require(node->calls==(phase==5?0u:1u),"Both overloads call transformed node getter once only after a real segment hit");
                require(skin->mesh()->skinCacheDirty()==(phase==5),"Actual original lazy/shared dirty behavior through steering");
                std::cout<<"steeringlive {\"name\":"<<std::quoted(std::string(model)+"|"+(detailed?"detailed":"point")+"|"+std::to_string(phase))
                         <<",\"result\":"<<result<<",\"dirty\":"<<skin->mesh()->skinCacheDirty()<<",\"nodeCalls\":"<<node->calls<<",\"hit\":";
                dumpVector(hit);std::cout<<",\"adjusted\":";dumpVector(adjusted);
                if(!skin->mesh()->skinCacheDirty()) {
                    const auto& box=skin->mesh()->boundingBox();std::cout<<",\"box\":[";
                    for(size_t i=0;i<6;++i){if(i)std::cout<<',';uint32_t bits;std::memcpy(&bits,&box[i/3][i%3],4);std::cout<<bits;}std::cout<<']';
                    const auto& matrices=skin->mesh()->skinMatrices();std::cout<<",\"palette\":[";
                    for(size_t i=0;i<matrices.size();++i){if(i)std::cout<<',';std::cout<<'[';for(size_t j=0;j<16;++j){if(j)std::cout<<',';uint32_t bits;std::memcpy(&bits,&matrices[i][j],4);std::cout<<bits;}std::cout<<']';}std::cout<<']';
                }
                std::cout<<"}\n";
            }
        }
    }
}


// OG-612: Character::CheckDestination 0x2f2135 (retailCheckDestination) over the three-output canGoToPoint 0x317fb5.
void checkCharacterCheckDestination()
{
    {
        Fixture fixture;
        const auto clear = retailCheckDestination(fixture.world, fixture.actor, {1000, 0, 100});
        require(clear.reachable && clear.adjustedCm.x == 1000 && clear.adjustedCm.y == 0 && clear.adjustedCm.z == 100,
                "CheckDestination 0x2f2158: a clear destination must be reachable with adjusted = destination.");
        // 0x2f215e..0x2f2168 copy +0x5c..+0x64 itself, not canGoToPoint's hit: from Z 100, (0.1 - 100) + 100 != 0.1f.
        const auto exact = retailCheckDestination(fixture.world, fixture.actor, {1000, 0, .1f});
        require(exact.reachable && exact.adjustedCm.z == .1f,
                "CheckDestination 0x2f215e: a clear destination's adjusted must be the destination, not the hit point.");
    }
    {
        Fixture fixture;
        fixture.circle(5, .4f);
        RetailSteeringPoint hit{0, 0, 0}, adjusted{0, 0, 0};
        require(!fixture.detailed({1000, 0, 100}, hit, adjusted), "Blocked CheckDestination fixture was clear.");
        const auto blocked = retailCheckDestination(fixture.world, fixture.actor, {1000, 0, 100});
        require(!blocked.reachable && blocked.adjustedCm.x == adjusted.x && blocked.adjustedCm.y == adjusted.y &&
                    blocked.adjustedCm.z == adjusted.z,
                "CheckDestination 0x2f216e: a blocked destination must store canGoToPoint's adjusted output.");
    }
}

// OG-612 / OG-615: CheckDestination over a real Character body (RetailActorPhysics, the collisionBody of every session
// Character) in PhysicAttributes::s_world: the query as RetailCharacter::checkDestination makes it, with GetPosition's Z
// stored into the owner and the index of the PhysicAttributes (group - 1). tests/retail_character.cpp calls
// RetailCharacter::checkDestination itself and checks that wiring.
void checkCharacterBodyCheckDestination()
{
    CityMesh mesh;
    for (const auto& corner : std::vector<std::array<float, 3>>{{-2000, -2000, 0}, {2000, -2000, 0}, {2000, 2000, 0}, {-2000, 2000, 0}})
        mesh.positions.push_back(corner);
    mesh.buffers = {{"", {}}, {"", {}}, {"", {0, 1, 2, 0, 2, 3}}};
    CityNavigation arrays;
    arrays.buffers.resize(3);
    for (auto& buffer : arrays.buffers) {
        const auto count = &buffer == &arrays.buffers[2] ? 2u : 0u;
        buffer.roadFlags.assign(count, 0);
        for (size_t lane = 0; lane < buffer.neighbors.size(); ++lane)
            buffer.neighbors[lane].assign(count, lane < 6 ? UINT16_MAX : 0);
        buffer.overlaps.resize(count);
    }
    arrays.cliffVertexKeys.assign(mesh.positions.size() * 2, 0);
    RetailPhysicsOwnerState wallOwner{7, 0, 0, 0};
    std::list<RetailPhysicsBodyData> records;
    RetailPhysicsOwnerState playerOwner{8, 0, 0, 0}, npcOwner{5, 0, 0, 0};
    b2World world(bounds(-1000, -1000, 1000, 1000), b2Vec2(0, 0), true);
    RetailHeightTerrain height(mesh, arrays);
    const std::array<float, 3> start{0, 0, 550};
    RetailActorPhysics player(height, world, playerOwner);
    player.initialize(start, RetailPhysicsZBounds{450, 650}, &playerOwner);
    const auto checkDestination = [&](const std::array<float, 3>& position, const std::array<float, 3>& destination,
                                      std::array<float, 3>& adjusted) {
        player.ownerState().positionZCm = position[2];
        const RetailSteeringActor steering{player.ownerState(), b2Vec2(position[0], position[1]),
                                           player.heightController().groupIndex() - 1};
        const auto result = retailCheckDestination(player.physicsWorld(), steering,
                                                   {destination[0], destination[1], destination[2]});
        adjusted = {result.adjustedCm.x, result.adjustedCm.y, result.adjustedCm.z};
        return result.reachable;
    };

    // body: the body carrying the player's Box2DUserInfo owner, at the pose; still the body without collisions.
    auto* body = player.body();
    require(body != nullptr, "RetailActorPhysics::body gave no b2Body for a live player.");
    const auto* data = static_cast<const RetailPhysicsBodyData*>(body->GetUserData());
    require(data && data->owner == &playerOwner && body->GetPosition().x == 0 && body->GetPosition().y == 0,
            "RetailActorPhysics::body is not the body of the player's Box2DUserInfo owner.");
    size_t owned = 0;
    for (auto* b = world.GetBodyList(); b; b = b->GetNext()) {
        const auto* d = static_cast<const RetailPhysicsBodyData*>(b->GetUserData());
        if (d && d->owner == &playerOwner) {
            ++owned;
            require(b == body, "OG-602's owner search finds another body than RetailActorPhysics::body.");
        }
    }
    require(owned == 1, "The player's owner must carry exactly one body.");
    player.removeCollisions();
    require(player.body() == body, "removeCollisions must keep the player's body.");
    player.resetCollisions();

    // Every Character body has its PhysicAttributes: the group is their pool index + 1 and never 0. A Character without
    // them stops in RetailCharacter::requirePhysics (tests/retail_character.cpp).
    std::array<float, 3> adjusted{-1, -1, -1};
    const auto group = static_cast<std::int16_t>(player.heightController().groupIndex());
    require(group > 0 && player.savedFilter().groupIndex == group,
            "The body's group must be its PhysicAttributes pool index + 1.");

    // Clear: reachable, adjusted = destination. The player's own circle at the start is skipped (its owner).
    require(checkDestination(start, {1000, 0, 550}, adjusted) &&
                adjusted == std::array<float, 3>{1000, 0, 550},
            "A clear CheckDestination of the player is not reachable with adjusted = destination.");

    // A category-0 wall of the player's own group (PhysicAttributes index + 1) between 3 and 4 m, 500..600 cm high.
    const auto wall = [&](float x, std::int16_t group) {
        records.push_back({&wallOwner, RetailPhysicsZBounds{500, 600}, {0, 0, 0, 0}, false});
        b2BodyDef definition;
        definition.position.Set(x, 0);
        definition.userData = &records.back();
        auto* w = world.CreateBody(&definition);
        b2PolygonDef shape;
        shape.SetAsBox(.5f, 2.f);
        shape.filter.categoryBits = 0;
        shape.filter.maskBits = 0xffff;
        shape.filter.groupIndex = group;
        w->CreateShape(&shape);
        return w;
    };
    auto* own = wall(3.5f, group);
    // GetPosition's Z (550) is inside the wall's 500..600: blocked at its x = 3 m face (first ray, y = +0.5 m); the
    // adjusted point is the corner (3, 2) m plus the category-8 margin (0.5 m) + 50 cm along centre-to-corner.
    require(!checkDestination(start, {1000, 0, 550}, adjusted),
            "The player's CheckDestination missed a category-0 wall of its PhysicAttributes group at its own height.");
    near(adjusted[0], 300.f - 100.f * (.5f / std::sqrt(4.25f)), "Player CheckDestination adjusted X (wall corner).");
    near(adjusted[1], 200.f + 100.f * (2.f / std::sqrt(4.25f)), "Player CheckDestination adjusted Y (wall corner).");
    near(adjusted[2], 550.f, "Player CheckDestination adjusted Z.");
    // GetPosition's Z is canGoToPoint's start height: from 0 cm the segment meets the wall at 165 cm (fraction 0.3), under it.
    require(checkDestination({0, 0, 0}, {1000, 0, 550}, adjusted) &&
                adjusted == std::array<float, 3>{1000, 0, 550},
            "CheckDestination ignored GetPosition's Z (the wall is above the segment from 0 cm).");
    world.DestroyBody(own);
    // A category-0 shape of another group is not a candidate.
    auto* other = wall(3.5f, static_cast<std::int16_t>(group + 1));
    require(checkDestination(start, {1000, 0, 550}, adjusted),
            "A category-0 wall of another PhysicAttributes group blocked the player's CheckDestination.");
    world.DestroyBody(other);

    // Another Character (an NPC body, category 4) in the way: owner category 5, adjusted = its centre + 125 cm aside.
    npcOwner.positionZCm = 550;
    RetailActorPhysics npc(height, world, npcOwner);
    npc.initialize({500, 30, 550}, RetailPhysicsZBounds{450, 650}, &playerOwner);
    require(!checkDestination(start, {1000, 0, 550}, adjusted),
            "The player's CheckDestination missed an NPC body in the way.");
    near(adjusted[0], 500.f, "NPC-adjusted CheckDestination X.");
    near(adjusted[1], 30.f - 125.f, "NPC-adjusted CheckDestination Y (first ray: + perpendicular * 125).");
}

}

int main(int argc, char** argv)
{
    try {
        checkClearAndOverloads();
        checkCircleAndMargins();
        checkPolygonCorners();
        checkQueryFilters();
        checkHeightAndScratch();
        checkStrictFractionAndOrder();
        checkLaterRejectedScratch();
        checkVehicleAndFailures();
        checkCharacterCheckDestination();
        checkCharacterBodyCheckDestination();
        if (argc==3 && std::string(argv[1])=="--assets") liveRetailNodes(argv[2]);
        std::cout << "Retail native steering geometry, overloads, query ordering, heights and binding errors passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
