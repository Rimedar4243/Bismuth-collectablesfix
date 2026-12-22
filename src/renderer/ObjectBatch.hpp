#pragma once

#include <Geode/binding/EffectGameObject.hpp>
#include <Geode/binding/EnhancedGameObject.hpp>
#include <Geode/binding/GameObject.hpp>
#include <common.hpp>
#include <Geode/Geode.hpp>
#include <vector>

#include "Buffer.hpp"
#include "glm/fwd.hpp"
#include "math/ConvexList.hpp"
#include "ObjectUtils.hpp"
#include "WorkGroupScheduler.hpp"
#include "../utils/GPUTimer.hpp"

using namespace geode;

class Renderer;

struct SpriteVertexTransforms {
    glm::vec2 positionBottomLeft;
    glm::vec2 positionRight;
    glm::vec2 positionUp;
    glm::vec2 texCoordBottomLeft;
    glm::vec2 texCoordRight;
    glm::vec2 texCoordUp;
};

/*
    Sprites are written to the GPU once at the start of the level.
    That doesn't work for objects that can disappear when touched
    (coins, items, breakable blocks) or that play an animation (coins,
    items). These are kept track of so that their sprites can be
    updated on the GPU whenever they change.
*/
struct DynamicObject {
    // A sprite that isn't a child of another sprite of the object
    struct RootSprite {
        cocos2d::CCSprite* sprite;
        // Translation is unused as it depends on the size of the current frame
        cocos2d::CCAffineTransform transform;
        // Where the anchor point is, relative to the object's start position
        glm::vec2 anchorPosition;
    };

    struct Sprite {
        cocos2d::CCSprite* sprite;
        SpriteSheet spriteSheet;
        InputSprite inputSprite;
        u32 inputSpriteIndex;
        bool isVisible;
        // The transforms that are currently on the GPU, relative to the object's start position
        SpriteVertexTransforms transforms;
    };

    GameObject* object;
    // These are null if the object isn't of that type
    EnhancedGameObject* enhancedObject;
    EffectGameObject* effectObject;

    u32 groupCombinationIndex;
    bool isAnimated;

    std::vector<RootSprite> rootSprites;
    std::vector<Sprite> sprites;
};

class ObjectBatch {
public:
    inline ObjectBatch(Renderer& renderer)
        : renderer(renderer)
    {
        enableSpriteMeshes = Mod::get()->getSettingValue<bool>("enable_sprite_meshes");
    }

    SpriteVertexTransforms getSpriteVertexTransform(
        cocos2d::CCSprite* sprite,
        const cocos2d::CCAffineTransform& transform,
        SpriteSheet spriteSheet
    );

    void prepareSpriteMeshWrite(
        GameObject* parentObject,
        cocos2d::CCSprite* sprite,
        SpriteType type,
        const cocos2d::CCAffineTransform& transform
    );

    void writeSpriteVertex(glm::vec2 pos);
    // void writeSpriteIndex(u32 index);

    void writeSpriteMeshFromConvexList(const ConvexList& list);

    void addSprite(
        GameObject* parentObject,
        cocos2d::CCSprite* sprite,
        SpriteType type,
        const cocos2d::CCAffineTransform& transform
    );

    void addSpriteWithCustomVanillaMesh(cocos2d::CCSprite* sprite);

    void writeGameObject(GameObject* object);

    void finishWriting();

    void draw(const LayerKey& layer);

    inline bool shouldDraw(const LayerKey& layer) const {
        if (!sortedBatch) return false;
        auto it = sortedBatch->workGroupRangePerLayerKey.find(layer);
        return it != sortedBatch->workGroupRangePerLayerKey.end() &&
               it->second.count > 0;
    }

    inline usize getVertexBufferSize() { return vertexCount * sizeof(ObjectVertex); }
    inline void setSpriteSheetFilter(SpriteSheet sheet) { spriteSheetFilter = sheet; }
    inline const std::set<LayerKey>& getUsedLayerIds() { return usedLayerKeys; }
    inline usize getSpriteCount() { return workGroupScheduler.getSpriteCount(); }

    void predraw();

    /*
        Hides objects that have been collected or destroyed (and shows them again
        after a reset) and advances the animation of coins and items.
    */
    void updateDynamicObjects();

    void prepareCullingComputeShader();

private:
    void beginDynamicObject(GameObject* object);

    void setDynamicSpriteVisible(DynamicObject::Sprite& sprite, bool visible);

    void updateDynamicSpriteFrame(const DynamicObject& object, DynamicObject::Sprite& sprite);

private:
    Renderer& renderer;

    bool enableSpriteMeshes;

    SpriteSheet spriteSheetFilter = (SpriteSheet)-1;

    // Static buffers
    UPtr<Buffer> vertexBuffer = nullptr;
    UPtr<Buffer> indexBuffer = nullptr;
    UPtr<Buffer> inputSpriteBuffer = nullptr;

    // GPU buffers
    UPtr<RawSprite::Buffer> rawSpriteBuffer = nullptr;
    UPtr<Buffer> culledIndexBuffer = nullptr;

    GPUTimer cullingComputeShaderTimer { "Culling compute shader time" };

    WorkGroupScheduler workGroupScheduler;
    SortedObjectBatch* sortedBatch = nullptr;

    usize spriteCount = 0;

    std::vector<ObjectVertex> verticies;
    u32 vertexCount = 0;

    // std::vector<u32> indicies;
    // u32 indexCount = 0;

    std::vector<InputSprite> inputSprites;
    // std::vector<PreCulledSprite> preCulledSprites;

    std::set<LayerKey> usedLayerKeys;

    std::vector<DynamicObject> dynamicObjects;
    // The dynamic object that is currently being written, null if the current object is static
    DynamicObject* currentDynamicObject = nullptr;

    SpriteVertexTransforms currentSpriteVertexTransforms;
    u32 currentSpriteVertexIndex;
    u32 currentSpriteObjectIndex;
    u32 currentSpriteIndex;
};