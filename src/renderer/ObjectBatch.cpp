#include "ObjectBatch.hpp"
#include "Renderer.hpp"
#include "SpriteMeshDictionary.hpp"
#include "common.hpp"
#include "glm/fwd.hpp"
#include "math/ConvexList.hpp"
#include "math/ConvexPolygon.hpp"
#include "../profiler.hpp"
#include <Geode/Enums.hpp>
#include <array>
#include <cstring>
#include <optional>

using namespace geode::prelude;

static constexpr usize quadVertexCount = 6;

static const std::array<glm::vec2, quadVertexCount> quadVerticies = {
    glm::vec2 { 0, 0 },
    glm::vec2 { 1, 0 },
    glm::vec2 { 1, 1 },
    glm::vec2 { 1, 1 },
    glm::vec2 { 0, 1 },
    glm::vec2 { 0, 0 }
};

// Objects with sprites that change while playing
static bool isObjectAnimated(GameObject* object) {
    switch (object->m_objectType) {
    case GameObjectType::SecretCoin:
    case GameObjectType::UserCoin:
    case GameObjectType::Collectible:
        return true;
    default:
        return false;
    }
}

// Objects that can disappear while playing
static bool isObjectDestroyable(GameObject* object) {
    return isObjectAnimated(object) || object->m_objectType == GameObjectType::Breakable;
}

static ObjectVertex createSpriteVertex(const SpriteVertexTransforms& transforms, glm::vec2 pos, u32 spriteIndex) {
    ObjectVertex vertex;

    vertex.positionOffset = transforms.positionRight * pos.x +
                            transforms.positionUp    * pos.y +
                            transforms.positionBottomLeft;

    vertex.texCoord = transforms.texCoordRight * pos.x +
                      transforms.texCoordUp    * pos.y +
                      transforms.texCoordBottomLeft;

    vertex.spriteIndex = spriteIndex;

    return vertex;
}

SpriteVertexTransforms ObjectBatch::getSpriteVertexTransform(
    cocos2d::CCSprite* sprite,
    const cocos2d::CCAffineTransform& transform,
    SpriteSheet spriteSheet
) {
    CCRect crop = sprite->getTextureRect();
    
    CCTexture2D* texture = renderer.getSpriteSheetTexture(spriteSheet);
    if (texture == nullptr) return {};

    glm::vec2 posBottomLeft  = ccPointToGLM(CCPointApplyAffineTransform(sprite->getOffsetPosition(), transform));
    glm::vec2 posRightVector = glm::vec2(transform.a, transform.b) * crop.size.width;
    glm::vec2 posUpVector    = glm::vec2(transform.c, transform.d) * crop.size.height;

    glm::vec2 texBottomLeft;
    glm::vec2 texRightVector;
    glm::vec2 texUpVector;

    if (!sprite->isTextureRectRotated()) {
        texBottomLeft  = { crop.origin.x, crop.origin.y + crop.size.height };
        texRightVector = { crop.size.width, 0 };
        texUpVector    = { 0, -crop.size.height };
    } else {
        texBottomLeft  = { crop.origin.x, crop.origin.y };
        texRightVector = { 0, crop.size.width };
        texUpVector    = { crop.size.height, 0 };
    }
    
    if (sprite->isFlipX()) {
        posBottomLeft += posRightVector;
        posRightVector = -posRightVector;
    }
    if (sprite->isFlipY()) {
        posBottomLeft += posUpVector;
        posUpVector = -posUpVector;
    }

    float contentScaleFactor = CCDirector::get()->getContentScaleFactor();
    glm::vec2 texCoordFactor = glm::vec2(
        contentScaleFactor / texture->getPixelsWide(),
        contentScaleFactor / texture->getPixelsHigh()
    );

    texBottomLeft  *= texCoordFactor;
    texRightVector *= texCoordFactor;
    texUpVector    *= texCoordFactor;

    return {
        posBottomLeft, posRightVector, posUpVector,
        texBottomLeft, texRightVector, texUpVector
    };
}

void ObjectBatch::prepareSpriteMeshWrite(
    GameObject* object,
    cocos2d::CCSprite* sprite,
    SpriteType type,
    const cocos2d::CCAffineTransform& transform
) {
    SpriteSheet spriteSheet = ObjectUtils::getSpritesheetOfObject(object, type);
    if (spriteSheetFilter != (SpriteSheet)-1 && spriteSheet != spriteSheetFilter)
        return;

    // Verticies are relative to the start position of the object
    currentSpriteVertexTransforms = getSpriteVertexTransform(sprite, transform, spriteSheet);
    currentSpriteVertexTransforms.positionBottomLeft -= ccPointToGLM(object->m_startPosition);

    currentSpriteObjectIndex = renderer.getObjectIndex(object);
    currentSpriteVertexIndex = verticies.size();
}

void ObjectBatch::writeSpriteVertex(glm::vec2 pos) {
    verticies.push_back(createSpriteVertex(currentSpriteVertexTransforms, pos, currentSpriteIndex));
}

/*
void ObjectBatch::writeSpriteIndex(u32 index) {
    indicies.push_back(currentSpriteVertexIndex + index);
}
*/

void ObjectBatch::writeSpriteMeshFromConvexList(const ConvexList& list) {
    u32 vertexIndex = 0;
    list.triangulate([&](const glm::vec2& p1, const glm::vec2& p2, const glm::vec2& p3) {
        writeSpriteVertex(p1);
        writeSpriteVertex(p2);
        writeSpriteVertex(p3);
        // writeSpriteIndex(vertexIndex + 0);
        // writeSpriteIndex(vertexIndex + 1);
        // writeSpriteIndex(vertexIndex + 2);
        vertexIndex += 3;
    });
}

static bool doesObjectHaveCustomVanillaMesh(GameObject* object) {
    int id = object->m_objectID;

    return id >= 1769 && id <= 1810 && id != 1798;
}

void ObjectBatch::addSprite(
    GameObject* object,
    cocos2d::CCSprite* sprite,
    SpriteType type,
    const cocos2d::CCAffineTransform& transform
) {
    if (object->m_hasNoGlow && type == SpriteType::GLOW)
        return;

    spriteCount++;

    prepareSpriteMeshWrite(object, sprite, type, transform);

    usize trianglesStart = verticies.size() / 3;

    currentSpriteIndex = inputSprites.size();

    if (doesObjectHaveCustomVanillaMesh(object)) {
        addSpriteWithCustomVanillaMesh(sprite);
    } else {
        ConvexList* spriteMesh = SpriteMeshDictionary::getSpriteMeshForSprite(sprite);

        // Meshes only fit the first frame, so sprites that change frames always use a quad
        if (spriteMesh && enableSpriteMeshes && !isObjectAnimated(object)) {
            writeSpriteMeshFromConvexList(*spriteMesh);
        } else {
            for (const auto& pos : quadVerticies)
                writeSpriteVertex(pos);

            // writeSpriteIndex(QUAD_BL);
            // writeSpriteIndex(QUAD_TL);
            // writeSpriteIndex(QUAD_TR);
            // writeSpriteIndex(QUAD_BL);
            // writeSpriteIndex(QUAD_TR);
            // writeSpriteIndex(QUAD_BR);
        }
    }

    usize trianglesCount = verticies.size() / 3 - trianglesStart;

    inputSprites.push_back({
        .objectIndex = (u32)currentSpriteObjectIndex,
        .spriteType = (u32)type,
        .indexStart = (u32)trianglesStart,
        .indexCount = (u32)trianglesCount
    });

    ZLayer zLayer = object->getObjectZLayer();
    SpriteSheet spriteSheet = ObjectUtils::getSpritesheetOfObject(object, type);

    if (currentDynamicObject) {
        currentDynamicObject->sprites.push_back({
            .sprite = sprite,
            .spriteSheet = spriteSheet,
            .inputSprite = inputSprites.back(),
            .inputSpriteIndex = currentSpriteIndex,
            .isVisible = true,
            .transforms = currentSpriteVertexTransforms
        });
    }

    usedLayerKeys.insert({zLayer, spriteSheet, false});
    usedLayerKeys.insert({zLayer, spriteSheet, true});

    usedLayerKeys.insert({(ZLayer)((int)zLayer + 1), spriteSheet, false});
    usedLayerKeys.insert({(ZLayer)((int)zLayer + 1), spriteSheet, true});

    workGroupScheduler.addSprite(object, sprite, type, currentSpriteIndex, trianglesCount);
}

void ObjectBatch::addSpriteWithCustomVanillaMesh(cocos2d::CCSprite* sprite) {
    auto quad = sprite->getQuad();

    CCPoint offset = sprite->getOffsetPosition();
    CCPoint size   = sprite->getTextureRect().size;

    CCPoint bl = (ccp(quad.bl.vertices.x, quad.bl.vertices.y) - offset) / size;
    CCPoint br = (ccp(quad.br.vertices.x, quad.br.vertices.y) - offset) / size;
    CCPoint tl = (ccp(quad.tl.vertices.x, quad.tl.vertices.y) - offset) / size;
    CCPoint tr = (ccp(quad.tr.vertices.x, quad.tr.vertices.y) - offset) / size;

    writeSpriteVertex(ccPointToGLM(bl));
    writeSpriteVertex(ccPointToGLM(br));
    writeSpriteVertex(ccPointToGLM(tr));
    writeSpriteVertex(ccPointToGLM(tr));
    writeSpriteVertex(ccPointToGLM(tl));
    writeSpriteVertex(ccPointToGLM(bl));
}

void ObjectBatch::beginDynamicObject(GameObject* object) {
    auto& dynamicObject = dynamicObjects.emplace_back();

    dynamicObject.object = object;
    dynamicObject.enhancedObject = typeinfo_cast<EnhancedGameObject*>(object);
    dynamicObject.effectObject = typeinfo_cast<EffectGameObject*>(object);
    dynamicObject.groupCombinationIndex = renderer.getGroupManager().getGroupCombinationIndexForObject(object);
    dynamicObject.isAnimated = isObjectAnimated(object);

    auto addRootSprite = [&](CCSprite* sprite) {
        auto transform = ObjectUtils::getStartTransformOfSprite(object, sprite);
        auto anchorPosition = CCPointApplyAffineTransform(sprite->getAnchorPointInPoints(), transform);

        dynamicObject.rootSprites.push_back({
            .sprite = sprite,
            .transform = transform,
            .anchorPosition = ccPointToGLM(anchorPosition) - ccPointToGLM(object->m_startPosition)
        });
    };

    addRootSprite(object);
    if (object->m_glowSprite)
        addRootSprite(object->m_glowSprite);
    if (object->m_colorSprite && !ObjectUtils::isColorSpriteInsideObject(object))
        addRootSprite(object->m_colorSprite);

    currentDynamicObject = &dynamicObject;
}

void ObjectBatch::writeGameObject(GameObject* object) {
    float originalScaleX = object->getScaleX();
    float originalScaleY = object->getScaleY();

    if (object->m_usesAudioScale) {
        object->setScaleX(object->m_scaleX);
        object->setScaleY(object->m_scaleY);
    }

    if (isObjectDestroyable(object))
        beginDynamicObject(object);

    ObjectUtils::unpackObjectIntoSprites(object, [&](const UnpackedSprite& sprite) {
        addSprite(sprite.parentObject, sprite.sprite, sprite.type, sprite.transform);
    });

    currentDynamicObject = nullptr;

    object->setScaleX(originalScaleX);
    object->setScaleY(originalScaleY);
}

void ObjectBatch::finishWriting() {
    assert(vertexBuffer == nullptr);

    vertexCount = verticies.size();
    // indexCount  = indicies.size();

    vertexBuffer      = Buffer::createStaticDraw("VertexBuffer", verticies.data(), vertexCount * sizeof(ObjectVertex));
    inputSpriteBuffer = Buffer::createStaticDraw("InputSpriteBuffer", inputSprites.data(), inputSprites.size() * sizeof(InputSprite));

    rawSpriteBuffer   = RawSprite::Buffer::create(getSpriteCount(), GL_DYNAMIC_DRAW, false);
    culledIndexBuffer = Buffer::createGPUExclusive("CulledTriIndexBuffer", vertexCount / 3 * sizeof(u32));

    verticies.clear();
    // indicies.clear();
    inputSprites.clear();

    for (auto blendStates : renderer.getPredictedObjectBlendStates())
        workGroupScheduler.fetchSortedBatchForBlendStates(blendStates);

    workGroupScheduler.waitForJobs();
    workGroupScheduler.generateAllBuffers();
}

void ObjectBatch::draw(const LayerKey& layer) {
    PROFILER_SCOPE("ObjectBatch::draw");

    if (!shouldDraw(layer))
        return;

    auto spriteSheet = renderer.getSpriteSheetTexture(layer.spriteSheet);
    if (!spriteSheet)
        return;

    const auto& range = sortedBatch->workGroupRangePerLayerKey[layer];

    auto shader = renderer.getDrawingShader();
    if (!shader->isInUse()) {
        shader->use();
        rawSpriteBuffer->bind();
        sortedBatch->drawCommandBuffer->bindAs(GL_DRAW_INDIRECT_BUFFER);
        vertexBuffer->bindAsStorageBuffer(VERTEX_BUFFER_BINDING);
        culledIndexBuffer->bindAsStorageBuffer(CULLED_TRI_INDEX_BUFFER);
    }

    ccGLBindTexture2D(spriteSheet->getName());

    if (layer.blending || layer.spriteSheet == SpriteSheet::GLOW)
        ccGLBlendFunc(GL_SRC_ALPHA, GL_ONE);
    else
        ccGLBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    glMultiDrawArraysIndirect(
        GL_TRIANGLES,
        (void*)(range.offset * sizeof(DrawCommand)),
        range.count,
        sizeof(DrawCommand)
    );

    glMemoryBarrier(GL_ALL_BARRIER_BITS);
}

static std::optional<CCAffineTransform> getDynamicSpriteTransform(const DynamicObject& object, CCSprite* sprite) {
    CCAffineTransform transform = CCAffineTransformMakeIdentity();

    for (CCNode* node = sprite; node; node = node->getParent()) {
        for (const auto& root : object.rootSprites) {
            if (root.sprite != node)
                continue;

            // The size of the sprite can change between frames, so make
            // sure that its anchor point always stays at the same place
            CCAffineTransform rootTransform = root.transform;
            CCPoint anchor = node->getAnchorPointInPoints();

            rootTransform.tx = root.anchorPosition.x - (rootTransform.a * anchor.x + rootTransform.c * anchor.y);
            rootTransform.ty = root.anchorPosition.y - (rootTransform.b * anchor.x + rootTransform.d * anchor.y);

            return CCAffineTransformConcat(transform, rootTransform);
        }

        transform = CCAffineTransformConcat(transform, node->nodeToParentTransform());
    }

    // The sprite isn't part of the object anymore
    return std::nullopt;
}

void ObjectBatch::setDynamicSpriteVisible(DynamicObject::Sprite& sprite, bool visible) {
    if (sprite.isVisible == visible)
        return;
    sprite.isVisible = visible;

    // The culling shader doesn't output any triangles for a sprite with an index count of 0
    InputSprite inputSprite = sprite.inputSprite;
    if (!visible)
        inputSprite.indexCount = 0;

    inputSpriteBuffer->write(&inputSprite, sizeof(InputSprite), sprite.inputSpriteIndex * sizeof(InputSprite));
}

void ObjectBatch::updateDynamicSpriteFrame(const DynamicObject& object, DynamicObject::Sprite& sprite) {
    auto transform = getDynamicSpriteTransform(object, sprite.sprite);
    if (!transform || sprite.sprite->getDontDraw()) {
        setDynamicSpriteVisible(sprite, false);
        return;
    }

    setDynamicSpriteVisible(sprite, true);

    auto transforms = getSpriteVertexTransform(sprite.sprite, *transform, sprite.spriteSheet);
    if (std::memcmp(&transforms, &sprite.transforms, sizeof(SpriteVertexTransforms)) == 0)
        return;
    sprite.transforms = transforms;

    std::array<ObjectVertex, quadVertexCount> quad;
    for (usize i = 0; i < quad.size(); i++)
        quad[i] = createSpriteVertex(transforms, quadVerticies[i], sprite.inputSpriteIndex);

    // 'indexStart' is actually the index of the first triangle
    vertexBuffer->write(quad.data(), sizeof(quad), sprite.inputSprite.indexStart * 3 * sizeof(ObjectVertex));
}

void ObjectBatch::updateDynamicObjects() {
    PROFILER_SCOPE("ObjectBatch::updateDynamicObjects");

    auto layer = renderer.getPlayLayer();
    float totalTime = layer->m_gameState.m_totalTime;
    float hoverOffset = layer->m_hoverNode ? layer->m_hoverNode->getPositionY() : 0.0f;

    for (auto& dynamicObject : dynamicObjects) {
        auto object = dynamicObject.object;

        // This gets set when an object is collected or destroyed. It is
        // unset by the game on a level reset or when loading a checkpoint.
        if (object->m_isDisabled) {
            for (auto& sprite : dynamicObject.sprites)
                setDynamicSpriteVisible(sprite, false);
            continue;
        }

        if (!dynamicObject.isAnimated) {
            for (auto& sprite : dynamicObject.sprites)
                setDynamicSpriteVisible(sprite, true);
            continue;
        }

        if (!renderer.isObjectOnScreen(object, dynamicObject.groupCombinationIndex))
            continue;

        // This is what PlayLayer::updateVisibility does for every visible object
        if (dynamicObject.enhancedObject && dynamicObject.enhancedObject->getHasSyncedAnimation())
            dynamicObject.enhancedObject->updateSyncedAnimation(totalTime, -1);

        if (dynamicObject.effectObject && object->m_objectType == GameObjectType::Collectible)
            dynamicObject.effectObject->updateInteractiveHover(hoverOffset);

        for (auto& sprite : dynamicObject.sprites) {
            // This is set while an object waits for an animate trigger
            if (object->m_isDisabled2)
                setDynamicSpriteVisible(sprite, false);
            else
                updateDynamicSpriteFrame(dynamicObject, sprite);
        }
    }
}

void ObjectBatch::predraw() {
    PROFILER_SCOPE("ObjectBatch::predraw");
    cullingComputeShaderTimer.start();

    const auto& blendStates = renderer.getColorChannelBlendStates();

    // This uses a different thread to avoid a lag spike
    auto newSortedBatch = workGroupScheduler.fetchSortedBatchForBlendStates(blendStates);
    if (newSortedBatch)
        sortedBatch = newSortedBatch;
    else if (!sortedBatch) {
        workGroupScheduler.waitForJobs();
        sortedBatch = workGroupScheduler.fetchSortedBatchForBlendStates(blendStates);
        if (!sortedBatch)
            return;
    }

    Shader* computeShader = renderer.getCullingComputeShader();

    computeShader->use();

    prepareCullingComputeShader();
    renderer.bindCullingComputeShaderBuffers();
    sortedBatch->bindBuffers();

    glDispatchCompute(sortedBatch->workGroupCount, 1, 1);

    cullingComputeShaderTimer.stop();
}

void ObjectBatch::prepareCullingComputeShader() {
    inputSpriteBuffer->bindAsStorageBuffer(INPUT_SPRITE_BUFFER_BINDING);
    rawSpriteBuffer->bind();
}