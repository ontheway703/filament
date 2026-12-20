/*
 * Copyright (C) 2026 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "materials/uberarchive.h"

#include <gltfio_ext/AnimationAsset.h>
#include <gltfio_ext/Animator.h>
#include <gltfio_ext/AssetLoader.h>
#include <gltfio_ext/FilamentAsset.h>
#include <gltfio_ext/FilamentInstance.h>
#include <gltfio_ext/MaterialProvider.h>
#include <gltfio_ext/ResourceLoader.h>

#include <private/filament/EngineEnums.h>

#include <filament/Engine.h>
#include <filament/RenderableManager.h>
#include <filament/Scene.h>
#include <filament/TransformManager.h>

#include <utils/EntityManager.h>
#include <utils/NameComponentManager.h>

#include <math/mat4.h>

#include <gtest/gtest.h>

#include <array>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

using namespace filament;
using namespace filament::gltfio_ext;
using namespace utils;

class InstanceLifecycleTest : public ::testing::Test {
protected:
    void SetUp() override {
        mEngine = Engine::create(Engine::Backend::NOOP);
        ASSERT_NE(mEngine, nullptr);

        mNameManager = new NameComponentManager(EntityManager::get());
        mMaterials = createUbershaderProvider(mEngine, UBERARCHIVE_DEFAULT_DATA,
                UBERARCHIVE_DEFAULT_SIZE);
        ASSERT_NE(mMaterials, nullptr);

        AssetConfiguration assetConfig;
        assetConfig.engine = mEngine;
        assetConfig.materials = mMaterials;
        assetConfig.names = mNameManager;
        mLoader = AssetLoader::create(assetConfig);
        ASSERT_NE(mLoader, nullptr);

        ResourceConfiguration resourceConfig;
        resourceConfig.engine = mEngine;
        resourceConfig.gltfPath = nullptr;
        resourceConfig.normalizeSkinningWeights = false;
        mResourceLoader = new ResourceLoader(resourceConfig);
    }

    void TearDown() override {
        for (Scene* scene : mScenes) {
            mEngine->destroy(scene);
        }
        for (FilamentAsset* asset : mAssets) {
            mLoader->destroyAsset(asset);
        }
        delete mResourceLoader;
        AssetLoader::destroy(&mLoader);
        if (mMaterials) {
            mMaterials->destroyMaterials();
            delete mMaterials;
        }
        delete mNameManager;
        Engine::destroy(&mEngine);
    }

    std::vector<uint8_t> readBinaryFile(const char* path) {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file) {
            return {};
        }
        const std::streamsize size = file.tellg();
        file.seekg(0, std::ios::beg);
        std::vector<uint8_t> bytes(size);
        if (!file.read(reinterpret_cast<char*>(bytes.data()), size)) {
            return {};
        }
        return bytes;
    }

    FilamentAsset* createAsset(const std::vector<uint8_t>& bytes,
            FilamentInstance** instances, size_t instanceCount) {
        FilamentAsset* asset = mLoader->createInstancedAsset(bytes.data(), bytes.size(),
                instances, instanceCount);
        if (asset) {
            mAssets.push_back(asset);
        }
        return asset;
    }

    Scene* createScene() {
        Scene* scene = mEngine->createScene();
        mScenes.push_back(scene);
        return scene;
    }

    static Entity findRenderable(const FilamentInstance& instance,
            const RenderableManager& renderableManager) {
        const Entity* entities = instance.getEntities();
        for (size_t i = 0, count = instance.getEntityCount(); i < count; ++i) {
            if (renderableManager.hasComponent(entities[i])) {
                return entities[i];
            }
        }
        return {};
    }

    Engine* mEngine = nullptr;
    NameComponentManager* mNameManager = nullptr;
    MaterialProvider* mMaterials = nullptr;
    AssetLoader* mLoader = nullptr;
    ResourceLoader* mResourceLoader = nullptr;
    std::vector<FilamentAsset*> mAssets;
    std::vector<Scene*> mScenes;
};

TEST_F(InstanceLifecycleTest, PartialClipAfterReleaseUsesOriginalTransform) {
    for (auto const* file : {"panel-omitted.glb", "panel-zero.glb", "panel-authored.glb"}) {
        SCOPED_TRACE(file);
        auto bytes = readBinaryFile(file);
        ASSERT_FALSE(bytes.empty());
        std::array<FilamentInstance*, 2> instances = {};
        auto* asset = createAsset(bytes, instances.data(), instances.size());
        ASSERT_NE(asset, nullptr);
        ASSERT_TRUE(mResourceLoader->loadResources(asset));
        auto* a = instances[0]->getAnimator();
        auto* b = instances[1]->getAnimator();
        ASSERT_TRUE(a && b);
        ASSERT_EQ(a->getAnimationCount(), 3u);
        asset->releaseSourceData();
        auto& tm = mEngine->getTransformManager();
        auto& rm = mEngine->getRenderableManager();
        auto findPanel = [&](FilamentInstance* instance) {
            for (size_t i = 0; i < instance->getEntityCount(); ++i) {
                Entity const entity = instance->getEntities()[i];
                auto* name = asset->getName(entity);
                if (name && std::string(name) == "Panel") return entity;
            }
            return Entity{};
        };
        auto const panel = findPanel(instances[0]);
        auto const control = findPanel(instances[1]);
        ASSERT_TRUE(panel && control);
        auto const first = tm.getInstance(panel);
        auto const second = tm.getInstance(control);
        ASSERT_TRUE(first && second);
        EXPECT_EQ(rm.getPrimitiveCount(rm.getInstance(panel)), 2u);
        EXPECT_EQ(rm.getMorphTargetBuffer(rm.getInstance(panel)),
                rm.getMorphTargetBuffer(rm.getInstance(control)));
        b->applyAnimation(1, 1.0f);
        auto const expected = tm.getTransform(second);
        EXPECT_NEAR(expected[0].y, 0.5f, 0.00001f);
        for (int iteration = 0; iteration < 20; ++iteration) {
            a->applyAnimation(0, 1.0f);
            EXPECT_NEAR(tm.getTransform(first)[3].x, 0.4f, 0.00001f);
            a->applyAnimation(2, float(iteration % 2));
            instances[0]->resetMorphWeights();
            ASSERT_TRUE(a->resetToBindPose());
            a->applyAnimation(1, 1.0f);
            for (int column = 0; column < 4; ++column) {
                for (int row = 0; row < 4; ++row) {
                    EXPECT_FLOAT_EQ(tm.getTransform(first)[column][row], expected[column][row]);
                    EXPECT_FLOAT_EQ(tm.getTransform(second)[column][row], expected[column][row]);
                }
            }
        }
    }
}

TEST_F(InstanceLifecycleTest, SkinningBudgetCountsOnlyUsedPalettes) {
    AssetLoader::SkinningLimit limit;
    auto check = [&](char const* path, size_t required) {
        SCOPED_TRACE(path);
        auto bytes = readBinaryFile(path);
        ASSERT_FALSE(bytes.empty());
        std::array<FilamentInstance*, 2> instances{};
        auto* asset = mLoader->createInstancedAsset(bytes.data(), uint32_t(bytes.size()),
                instances.data(), instances.size(), &limit);
        if (asset) mAssets.push_back(asset);
        if (required > CONFIG_MAX_BONE_COUNT) {
            EXPECT_FALSE(asset);
            EXPECT_FALSE(instances[0]);
            EXPECT_FALSE(instances[1]);
            EXPECT_EQ(limit.requested, required);
            EXPECT_EQ(limit.limit, CONFIG_MAX_BONE_COUNT);
        } else {
            ASSERT_TRUE(asset && instances[0] && instances[1]);
            EXPECT_EQ(limit.requested, 0u);
            EXPECT_EQ(limit.limit, 0u);
            ASSERT_TRUE(mResourceLoader->loadResources(asset));
        }
    };
    check("skin-256.glb", 256u);
    check("skin-257.glb", 257u);
    check("xmuscle_skinning_512.glb", 512u);
    check("skin-513.glb", 513u);
    check("skin-513-unused.glb", 0u);
}

TEST_F(InstanceLifecycleTest, CubicSplineUsesSecondsForEveryPath) {
    auto bytes = readBinaryFile("panel-cubic.glb");
    ASSERT_FALSE(bytes.empty());
    FilamentInstance* instance = nullptr;
    auto* asset = createAsset(bytes, &instance, 1);
    ASSERT_TRUE(asset && instance);
    ASSERT_TRUE(mResourceLoader->loadResources(asset));
    auto* animator = instance->getAnimator();
    ASSERT_TRUE(animator);
    auto external = mLoader->loadAnimationAsset(bytes.data(), uint32_t(bytes.size()));
    ASSERT_TRUE(external);
    ASSERT_EQ(external->getAnimationCount(), 3u);
    // Three keys with two morph weights, each storing in, value and out exactly once.
    ASSERT_EQ(external->getAnimation(2).samplers[0].values.size(), 18u);
    std::vector<Animator::ChannelIssue> issues;
    ASSERT_EQ(animator->loadAnimationsFromSource("cubic", external.get(), &issues), 3u);
    EXPECT_TRUE(issues.empty());
    asset->releaseSourceData();
    external.reset();
    auto& tm = mEngine->getTransformManager();
    auto const panel = tm.getInstance(asset->getFirstEntityByName("Panel"));
    ASSERT_TRUE(panel);
    for (bool cached : {false, true}) {
        SCOPED_TRACE(cached);
        auto sample = [&](size_t i, char const* name, float time) {
            if (cached) {
                ASSERT_TRUE(animator->applyAnimation("cubic", name, time));
            } else {
                animator->applyAnimation(i, time);
            }
        };
        ASSERT_TRUE(animator->resetToBindPose());
        sample(0, "Move", 0.0f);
        EXPECT_FLOAT_EQ(tm.getTransform(panel)[3].x, 0.0f);
        sample(0, "Move", 1.0f);
        EXPECT_FLOAT_EQ(tm.getTransform(panel)[3].x, 0.75f);
        EXPECT_FLOAT_EQ(tm.getTransform(panel)[1].y, 0.75f);
        sample(0, "Move", 2.0f);
        EXPECT_FLOAT_EQ(tm.getTransform(panel)[3].x, 1.0f);
        sample(0, "Move", 2.25f);
        EXPECT_FLOAT_EQ(tm.getTransform(panel)[3].x, 0.625f);
        sample(0, "Move", 2.5f);
        EXPECT_FLOAT_EQ(tm.getTransform(panel)[3].x, 0.0f);
        sample(1, "Spin", 1.0f);
        // Normalized quaternion (0, 0, 0.25, 1) gives sin(angle) = 8/17.
        EXPECT_NEAR(tm.getTransform(panel)[0].y, 8.0f / 17.0f, 0.00001f);
        sample(2, "Shape", 1.0f);
        sample(2, "Shape", 2.5f);
    }
}

TEST_F(InstanceLifecycleTest, DiagnosticsAndReplacementKeepOnlyUniqueChannels) {
    auto mesh = readBinaryFile("skin-24-duplicates.glb");
    auto bytes = readBinaryFile("ecorche_animation_only.glb");
    ASSERT_FALSE(mesh.empty());
    ASSERT_FALSE(bytes.empty());
    FilamentInstance* instance = nullptr;
    auto* asset = createAsset(mesh, &instance, 1);
    ASSERT_TRUE(asset && instance);
    ASSERT_TRUE(mResourceLoader->loadResources(asset));
    auto* animator = instance->getAnimator();
    ASSERT_TRUE(animator);
    auto motion = mLoader->loadAnimationAsset(bytes.data(), uint32_t(bytes.size()));
    ASSERT_TRUE(motion);
    motion->nodes.resize(24);
    motion->joints.clear();
    motion->animations.resize(2);
    auto& first = motion->animations[0];
    auto& second = motion->animations[1];
    first.channels[0].targetNodeIndex = 0;
    second.channels[0].targetNodeIndex = 1;
    auto add = [&](int node) {
        auto channel = second.channels.front();
        channel.targetNodeIndex = node;
        second.channels.push_back(channel);
    };
    add(22); // Two eligible joints.
    add(23); // Missing, but 22/24 source names still match.
    using Reason = Animator::ChannelIssue::Reason;
    std::vector<Animator::ChannelIssue> issues;
    auto const* id = "source-with-a-name-longer-than-the-inline-string-buffer";
    animator->setAnimationCacheSize(2);
    ASSERT_EQ(animator->loadAnimationsFromSource(id, motion.get(), &issues), 2u);
    ASSERT_EQ(issues.size(), 2u);
    EXPECT_EQ(issues[0].clipIndex, 1u);
    EXPECT_EQ(issues[0].channelIndex, 1u);
    EXPECT_EQ(issues[0].reason, Reason::AmbiguousTarget);
    EXPECT_EQ(issues[1].reason, Reason::MissingTarget);

    // Bone_000 also names a mesh; a unique joint must win without moving the mesh itself.
    auto& tm = mEngine->getTransformManager();
    auto const root = tm.getInstance(instance->getJointsAt(0)[0]);
    auto const surface = tm.getInstance(findRenderable(*instance, mEngine->getRenderableManager()));
    ASSERT_TRUE(root && surface);
    ASSERT_TRUE(animator->applyAnimation(id, "Pull", first.getDuration()));
    EXPECT_NEAR(tm.getTransform(root)[3].x, 0.01f, 0.00001f);
    EXPECT_FLOAT_EQ(tm.getTransform(surface)[3].x, 0.0f);

    // A duplicate path must not silently win by channel order. This also leaves no valid
    // channel in clip 1, so neither replacing the existing source nor LRU eviction can occur.
    add(1);
    for (auto* candidate : {id, "other"}) {
        EXPECT_EQ(animator->loadAnimationsFromSource(candidate, motion.get(), &issues), 0u);
        ASSERT_EQ(issues.size(), 4u);
        EXPECT_EQ(issues[0].reason, Reason::DuplicateChannel);
        EXPECT_EQ(issues[3].reason, Reason::DuplicateChannel);
        EXPECT_FALSE(animator->hasSource("other"));
        EXPECT_TRUE(animator->hasAnimation(id, "Pull"));
        EXPECT_TRUE(animator->applyAnimation(id, "Push", second.getDuration()));
        EXPECT_EQ(animator->getAnimationCacheStats().cachedCount, 2u);
    }
    second.channels.resize(1);
    motion->nodes[2].name = motion->nodes[1].name;
    EXPECT_EQ(animator->loadAnimationsFromSource(id, motion.get(), &issues), 0u);
    ASSERT_EQ(issues.size(), 1u);
    EXPECT_EQ(issues.front().reason, Reason::DuplicateSource);
    motion->nodes[2].name = "unmatched";
    add(2);
    // Below the global threshold, diagnostics still retain the skipped target.
    EXPECT_EQ(animator->loadAnimationsFromSource(id, motion.get(), &issues), 0u);
    ASSERT_EQ(issues.size(), 1u);
    EXPECT_EQ(issues.front().reason, Reason::MissingTarget);
    EXPECT_TRUE(animator->hasAnimation(id, "Push"));
    animator->unloadAnimationsFromSource(id);
    animator->unloadAnimationsFromSource(id);
    EXPECT_EQ(animator->getAnimationCacheStats().cachedCount, 0u);
    EXPECT_FALSE(animator->hasAnimationByName("Pull"));
    EXPECT_FALSE(animator->hasSource(id));
}

TEST_F(InstanceLifecycleTest, StepBoundariesAndSingleKeyChannels) {
    auto bytes = readBinaryFile("panel-boundaries.glb");
    ASSERT_FALSE(bytes.empty());
    FilamentInstance* instance = nullptr;
    auto* asset = createAsset(bytes, &instance, 1);
    ASSERT_NE(asset, nullptr);
    ASSERT_TRUE(mResourceLoader->loadResources(asset));
    auto* animator = instance->getAnimator();
    ASSERT_NE(animator, nullptr);
    auto& tm = mEngine->getTransformManager();
    Entity panel;
    for (size_t i = 0; i < instance->getEntityCount(); ++i) {
        Entity const entity = instance->getEntities()[i];
        auto* name = asset->getName(entity);
        if (name && std::string(name) == "Panel") panel = entity;
    }
    ASSERT_TRUE(panel);
    auto const transform = tm.getInstance(panel);
    ASSERT_TRUE(transform);
    EXPECT_FLOAT_EQ(animator->getAnimationDuration(0), 2.5f);
    auto verify = [&](auto sample) {
        for (float time : { 0.0f, 0.999f, 1.0f, 1.001f, 1.999f, 2.0f, 2.5f, 0.5f }) {
            SCOPED_TRACE(time);
            sample(time);
            auto const pose = tm.getTransform(transform);
            EXPECT_FLOAT_EQ(pose[3].x, time >= 1.0f && time < 2.0f ? 0.4f : 0.0f);
            EXPECT_FLOAT_EQ(pose[0].x, 1.5f);
        }
    };
    verify([&](float time) { animator->applyAnimation(0, time); });
    ASSERT_TRUE(animator->resetToBindPose());
    auto external = mLoader->loadAnimationAsset(bytes.data(), uint32_t(bytes.size()));
    ASSERT_TRUE(external);
    ASSERT_EQ(animator->loadAnimationsFromSource("timing", external.get()), 3u);
    EXPECT_FLOAT_EQ(animator->getAnimationDuration("timing", "Move"), 2.5f);
    verify([&](float time) { ASSERT_TRUE(animator->applyAnimation("timing", "Move", time)); });
    animator->unloadAnimationsFromSource("timing");
}

TEST_F(InstanceLifecycleTest, UnboundChannelsDoNotPublishPlayableClips) {
    auto bytes = readBinaryFile("panel-authored.glb");
    ASSERT_FALSE(bytes.empty());
    FilamentInstance* instance = nullptr;
    auto* asset = createAsset(bytes, &instance, 1);
    ASSERT_NE(asset, nullptr);
    ASSERT_TRUE(mResourceLoader->loadResources(asset));
    auto* animator = instance->getAnimator();
    ASSERT_NE(animator, nullptr);
    auto motion = mLoader->loadAnimationAsset(bytes.data(), uint32_t(bytes.size()));
    ASSERT_TRUE(motion);
    ASSERT_EQ(motion->nodes.size(), 2u);
    // The reference still matches. All three clips target only the unnamed node.
    motion->nodes[0].name.clear();
    EXPECT_EQ(animator->loadAnimationsFromSource("unbound", motion.get()), 0u);
    EXPECT_EQ(animator->getAnimationCacheStats().cachedCount, 0u);
    EXPECT_FALSE(animator->applyAnimation("unbound", "Move", 0.5f));
}

TEST_F(InstanceLifecycleTest, SharedTargetsIndependentAnimators) {
    auto bytes = readBinaryFile("AnimatedMorphCube.glb");
    ASSERT_FALSE(bytes.empty());
    std::array<FilamentInstance*, 2> instances = {};
    auto* asset = createAsset(bytes, instances.data(), instances.size());
    ASSERT_NE(asset, nullptr);
    ASSERT_TRUE(mResourceLoader->loadResources(asset));
    auto& rm = mEngine->getRenderableManager();
    auto first = rm.getInstance(findRenderable(*instances[0], rm));
    auto second = rm.getInstance(findRenderable(*instances[1], rm));
    ASSERT_TRUE(first && second);
    ASSERT_NE(rm.getMorphTargetBuffer(first), nullptr);
    EXPECT_EQ(rm.getMorphTargetBuffer(first), rm.getMorphTargetBuffer(second));
    EXPECT_NE(instances[0]->getAnimator(), instances[1]->getAnimator());
    instances[0]->resetMorphWeights();
    instances[1]->resetMorphWeights();
}

TEST_F(InstanceLifecycleTest, InstancedAssetHasIndependentMutableState) {
    const std::vector<uint8_t> mesh = readBinaryFile("ecorche_full.glb");
    ASSERT_FALSE(mesh.empty());

    std::array<FilamentInstance*, 2> instances = {};
    FilamentAsset* asset = createAsset(mesh, instances.data(), instances.size());
    ASSERT_NE(asset, nullptr);
    ASSERT_TRUE(mResourceLoader->loadResources(asset));
    ASSERT_NE(instances[0], nullptr);
    ASSERT_NE(instances[1], nullptr);

    EXPECT_EQ(asset->getAssetInstanceCount(), instances.size());
    EXPECT_EQ(asset->getAssetInstances()[0], instances[0]);
    EXPECT_EQ(asset->getAssetInstances()[1], instances[1]);
    EXPECT_NE(instances[0]->getRoot(), instances[1]->getRoot());
    EXPECT_NE(instances[0]->getAnimator(), instances[1]->getAnimator());
    ASSERT_EQ(instances[0]->getEntityCount(), instances[1]->getEntityCount());

    std::unordered_set<Entity, Entity::Hasher> firstEntities;
    for (size_t i = 0, count = instances[0]->getEntityCount(); i < count; ++i) {
        firstEntities.insert(instances[0]->getEntities()[i]);
    }
    for (size_t i = 0, count = instances[1]->getEntityCount(); i < count; ++i) {
        EXPECT_EQ(firstEntities.count(instances[1]->getEntities()[i]), 0u);
    }

    TransformManager& transforms = mEngine->getTransformManager();
    const TransformManager::Instance firstRoot = transforms.getInstance(instances[0]->getRoot());
    const TransformManager::Instance secondRoot = transforms.getInstance(instances[1]->getRoot());
    ASSERT_TRUE(firstRoot);
    ASSERT_TRUE(secondRoot);
    const float secondRootX = transforms.getTransform(secondRoot)[3].x;
    transforms.setTransform(firstRoot, math::mat4f::translation(math::float3{7.0f, 0.0f, 0.0f}));
    EXPECT_FLOAT_EQ(transforms.getTransform(firstRoot)[3].x, 7.0f);
    EXPECT_FLOAT_EQ(transforms.getTransform(secondRoot)[3].x, secondRootX);

    RenderableManager& renderables = mEngine->getRenderableManager();
    const Entity firstRenderable = findRenderable(*instances[0], renderables);
    const Entity secondRenderable = findRenderable(*instances[1], renderables);
    ASSERT_TRUE(firstRenderable);
    ASSERT_TRUE(secondRenderable);
    const RenderableManager::Instance firstRenderableInstance =
            renderables.getInstance(firstRenderable);
    const RenderableManager::Instance secondRenderableInstance =
            renderables.getInstance(secondRenderable);
    const uint8_t secondMask = renderables.getLayerMask(secondRenderableInstance);
    const uint8_t changedMask = renderables.getLayerMask(firstRenderableInstance) ^ 0x80u;
    renderables.setLayerMask(firstRenderableInstance, 0xffu, changedMask);
    EXPECT_EQ(renderables.getLayerMask(firstRenderableInstance), changedMask);
    EXPECT_EQ(renderables.getLayerMask(secondRenderableInstance), secondMask);

    ASSERT_EQ(instances[0]->getMaterialInstanceCount(),
            instances[1]->getMaterialInstanceCount());
    ASSERT_GT(instances[0]->getMaterialInstanceCount(), 0u);
    EXPECT_NE(instances[0]->getMaterialInstances()[0],
            instances[1]->getMaterialInstances()[0]);
}

TEST_F(InstanceLifecycleTest, InstanceEntitiesMoveBetweenScenesIndependently) {
    const std::vector<uint8_t> mesh = readBinaryFile("ecorche_full.glb");
    ASSERT_FALSE(mesh.empty());

    std::array<FilamentInstance*, 2> instances = {};
    FilamentAsset* asset = createAsset(mesh, instances.data(), instances.size());
    ASSERT_NE(asset, nullptr);
    ASSERT_TRUE(mResourceLoader->loadResources(asset));

    Scene* firstScene = createScene();
    Scene* secondScene = createScene();
    firstScene->addEntities(instances[0]->getEntities(), instances[0]->getEntityCount());
    secondScene->addEntities(instances[1]->getEntities(), instances[1]->getEntityCount());

    for (size_t i = 0, count = instances[0]->getEntityCount(); i < count; ++i) {
        const Entity entity = instances[0]->getEntities()[i];
        EXPECT_TRUE(firstScene->hasEntity(entity));
        EXPECT_FALSE(secondScene->hasEntity(entity));
    }
    for (size_t i = 0, count = instances[1]->getEntityCount(); i < count; ++i) {
        const Entity entity = instances[1]->getEntities()[i];
        EXPECT_FALSE(firstScene->hasEntity(entity));
        EXPECT_TRUE(secondScene->hasEntity(entity));
    }

    firstScene->removeEntities(instances[0]->getEntities(), instances[0]->getEntityCount());
    secondScene->addEntities(instances[0]->getEntities(), instances[0]->getEntityCount());
    for (size_t i = 0, count = instances[0]->getEntityCount(); i < count; ++i) {
        const Entity entity = instances[0]->getEntities()[i];
        EXPECT_FALSE(firstScene->hasEntity(entity));
        EXPECT_TRUE(secondScene->hasEntity(entity));
    }

    secondScene->removeEntities(instances[0]->getEntities(), instances[0]->getEntityCount());
    firstScene->addEntities(instances[0]->getEntities(), instances[0]->getEntityCount());
    for (size_t i = 0, count = instances[0]->getEntityCount(); i < count; ++i) {
        const Entity entity = instances[0]->getEntities()[i];
        EXPECT_TRUE(firstScene->hasEntity(entity));
        EXPECT_FALSE(secondScene->hasEntity(entity));
    }

    firstScene->removeAllEntities();
    secondScene->removeAllEntities();
}

TEST_F(InstanceLifecycleTest, PreallocatedInstancesSurviveSourceDataRelease) {
    const std::vector<uint8_t> mesh = readBinaryFile("ecorche_full.glb");
    const std::vector<uint8_t> animation = readBinaryFile("ecorche_animation_only.glb");
    ASSERT_FALSE(mesh.empty());
    ASSERT_FALSE(animation.empty());

    std::array<FilamentInstance*, 2> instances = {};
    FilamentAsset* asset = createAsset(mesh, instances.data(), instances.size());
    ASSERT_NE(asset, nullptr);
    ASSERT_TRUE(mResourceLoader->loadResources(asset));
    asset->releaseSourceData();

    EXPECT_EQ(mLoader->createInstance(asset), nullptr);
    EXPECT_NE(instances[0]->getAnimator(), nullptr);
    EXPECT_NE(instances[1]->getAnimator(), nullptr);

    std::unique_ptr<AnimationAsset> animationAsset =
            mLoader->loadAnimationAsset(animation.data(), animation.size());
    ASSERT_NE(animationAsset, nullptr);
    Animator* firstAnimator = instances[0]->getAnimator();
    Animator* secondAnimator = instances[1]->getAnimator();
    const size_t firstCount = firstAnimator->loadAnimationsFromSource("phase0", animationAsset.get());
    const size_t secondCount =
            secondAnimator->loadAnimationsFromSource("phase0", animationAsset.get());
    ASSERT_GT(firstCount, 0u);
    ASSERT_EQ(firstCount, secondCount);

    const std::vector<std::string> names = firstAnimator->getAnimationsInSource("phase0");
    ASSERT_FALSE(names.empty());
    EXPECT_TRUE(firstAnimator->applyAnimation("phase0", names.front().c_str(), 0.1f));
    EXPECT_TRUE(secondAnimator->applyAnimation("phase0", names.back().c_str(), 0.7f));
    firstAnimator->unloadAnimationsFromSource("phase0");
    secondAnimator->unloadAnimationsFromSource("phase0");
}

TEST_F(InstanceLifecycleTest, RetainedSourceDataSupportsLateInstanceExpansion) {
    const std::vector<uint8_t> mesh = readBinaryFile("ecorche_full.glb");
    ASSERT_FALSE(mesh.empty());

    FilamentAsset* asset = mLoader->createAsset(mesh.data(), mesh.size());
    ASSERT_NE(asset, nullptr);
    mAssets.push_back(asset);
    ASSERT_TRUE(mResourceLoader->loadResources(asset));
    FilamentInstance* first = asset->getInstance();
    ASSERT_NE(first, nullptr);

    FilamentInstance* second = mLoader->createInstance(asset);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(asset->getAssetInstanceCount(), 2u);
    EXPECT_NE(first->getRoot(), second->getRoot());
    EXPECT_NE(first->getAnimator(), second->getAnimator());

    Scene* firstScene = createScene();
    Scene* secondScene = createScene();
    firstScene->addEntities(first->getEntities(), first->getEntityCount());
    secondScene->addEntities(second->getEntities(), second->getEntityCount());
    for (size_t i = 0, count = second->getEntityCount(); i < count; ++i) {
        const Entity entity = second->getEntities()[i];
        EXPECT_FALSE(firstScene->hasEntity(entity));
        EXPECT_TRUE(secondScene->hasEntity(entity));
    }
    firstScene->removeAllEntities();
    secondScene->removeAllEntities();

    asset->releaseSourceData();
    EXPECT_EQ(mLoader->createInstance(asset), nullptr);
}

TEST_F(InstanceLifecycleTest, AssetOwnsEveryInstanceEntity) {
    const std::vector<uint8_t> mesh = readBinaryFile("ecorche_full.glb");
    ASSERT_FALSE(mesh.empty());

    std::array<FilamentInstance*, 2> instances = {};
    FilamentAsset* asset = createAsset(mesh, instances.data(), instances.size());
    ASSERT_NE(asset, nullptr);

    std::vector<Entity> entities;
    for (FilamentInstance* instance : instances) {
        entities.push_back(instance->getRoot());
        entities.insert(entities.end(), instance->getEntities(),
                instance->getEntities() + instance->getEntityCount());
    }
    for (Entity entity : entities) {
        ASSERT_TRUE(EntityManager::get().isAlive(entity));
    }

    mLoader->destroyAsset(asset);
    mAssets.clear();
    for (Entity entity : entities) {
        EXPECT_FALSE(EntityManager::get().isAlive(entity));
    }
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
