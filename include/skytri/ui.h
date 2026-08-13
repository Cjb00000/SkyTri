#pragma once

#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif

#include <glm/glm.hpp>
#include <vector>

#include "skytri/camera_controller.h"
#include "skytri/cloth.h"
#include "skytri/clothstrip.h"

namespace skytri {

struct BoneColliderDef {
    const char* name;
    const char* boneA;
    const char* boneB;
    float       radius;
};

struct DebugUIState {
    bool showDebug = true;
    bool showColliders = false;
    bool wireframe = false;
    float pinTolerance = 0.15f;
};

void renderDebugUI(
    DebugUIState& state,
    Cloth& cape,
    WindField& wind,
    std::vector<CapsuleCollider>& colliders,
    std::vector<BoneColliderDef>& colliderDefs,
    CameraController& cameraController,
    float& walkSpeed,
    glm::vec3& capeOffset,
    glm::vec3& capeColor,
    bool* showStrips = nullptr,
    ClothStripSystem* capeStrips = nullptr
);

} // namespace skytri
