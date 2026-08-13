#ifndef ANIMATOR_H
#define ANIMATOR_H

#define GLM_ENABLE_EXPERIMENTAL

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>

#include <assimp/scene.h>

#include <vector>
#include <string>
#include <map>

// ── Bone info (shared with model.h) ──────────────────────────────────────────
struct BoneInfo {
    int       id;
    glm::mat4 offsetMatrix; // bind-pose inverse
};

// ── Per-bone keyframe data ────────────────────────────────────────────────────
struct BoneKeyframes {
    struct PosKey { float time; glm::vec3 val; };
    struct RotKey { float time; glm::quat val; };
    struct ScaKey { float time; glm::vec3 val; };

    std::vector<PosKey> positions;
    std::vector<RotKey> rotations;
    std::vector<ScaKey> scales;
};

// ── Animator ──────────────────────────────────────────────────────────────────
class Animator
{
public:
    // Uploaded to the shader each frame — one matrix per bone.
    std::vector<glm::mat4> finalBoneMatrices;

    // World-space transform of each bone's origin, filled every update().
    // Use these to drive collider positions: charModel * boneGlobalTransforms[name] * (0,0,0,1)
    std::map<std::string, glm::mat4> boneGlobalTransforms;

    float duration    = 0.0f;
    float currentTime = 0.0f;

    // ── Walk animation ────────────────────────────────────────────────────────
    // Call once after loading the walk FBX.
    void loadAnimation(const aiScene* scene, int animIndex = 0)
    {
        channels.clear();
        duration       = 0.0f;
        ticksPerSecond = 25.0f;
        currentTime    = 0.0f;

        if (!scene || !scene->HasAnimations()) return;

        aiAnimation* anim = scene->mAnimations[animIndex];
        duration          = static_cast<float>(anim->mDuration);
        ticksPerSecond    = anim->mTicksPerSecond != 0.0
                            ? static_cast<float>(anim->mTicksPerSecond)
                            : 25.0f;

        for (unsigned int i = 0; i < anim->mNumChannels; i++)
        {
            aiNodeAnim*   ch = anim->mChannels[i];
            BoneKeyframes kf;

            for (unsigned int k = 0; k < ch->mNumPositionKeys; k++)
                kf.positions.push_back({
                    static_cast<float>(ch->mPositionKeys[k].mTime),
                    toVec3(ch->mPositionKeys[k].mValue) });

            for (unsigned int k = 0; k < ch->mNumRotationKeys; k++)
                kf.rotations.push_back({
                    static_cast<float>(ch->mRotationKeys[k].mTime),
                    toQuat(ch->mRotationKeys[k].mValue) });

            for (unsigned int k = 0; k < ch->mNumScalingKeys; k++)
                kf.scales.push_back({
                    static_cast<float>(ch->mScalingKeys[k].mTime),
                    toVec3(ch->mScalingKeys[k].mValue) });

            channels[ch->mNodeName.C_Str()] = kf;
        }
    }

    // ── Idle animation ────────────────────────────────────────────────────────
    // Call once after loading the idle FBX. Also stores the idle FBX's node
    // transforms so that non-animated nodes use the idle FBX's bind pose as
    // their fallback instead of the walk FBX's, preventing walk pose bleed-through.
    void loadIdleAnimation(const aiScene* scene, int animIndex = 0)
    {
        idleChannels.clear();
        idleNodeTransforms.clear();
        idleDuration       = 0.0f;
        idleTicksPerSecond = 25.0f;
        idleTime           = 0.0f;

        if (!scene || !scene->HasAnimations()) return;

        // Store every node's mTransformation from the idle FBX so we can use
        // them as the correct fallback for bones not covered by the idle channels.
        buildIdleNodeTransforms(scene->mRootNode);

        aiAnimation* anim = scene->mAnimations[animIndex];
        idleDuration       = static_cast<float>(anim->mDuration);
        idleTicksPerSecond = anim->mTicksPerSecond != 0.0
                             ? static_cast<float>(anim->mTicksPerSecond)
                             : 25.0f;

        for (unsigned int i = 0; i < anim->mNumChannels; i++)
        {
            aiNodeAnim*   ch = anim->mChannels[i];
            BoneKeyframes kf;

            for (unsigned int k = 0; k < ch->mNumPositionKeys; k++)
                kf.positions.push_back({
                    static_cast<float>(ch->mPositionKeys[k].mTime),
                    toVec3(ch->mPositionKeys[k].mValue) });

            for (unsigned int k = 0; k < ch->mNumRotationKeys; k++)
                kf.rotations.push_back({
                    static_cast<float>(ch->mRotationKeys[k].mTime),
                    toQuat(ch->mRotationKeys[k].mValue) });

            for (unsigned int k = 0; k < ch->mNumScalingKeys; k++)
                kf.scales.push_back({
                    static_cast<float>(ch->mScalingKeys[k].mTime),
                    toVec3(ch->mScalingKeys[k].mValue) });

            idleChannels[ch->mNodeName.C_Str()] = kf;
        }
    }

    // Call every frame before Draw().
    // blendFactor: 0.0 = full idle, 1.0 = full walk. Both animations always
    // advance so there's no pop when switching between them.
    void update(float dt,
                const aiNode*                        rootNode,
                const glm::mat4&                     globalInverse,
                std::map<std::string, BoneInfo>&     boneMap,
                float                                blendFactor = 1.0f)
    {
        // Advance walk time
        if (duration > 0.0f)
            currentTime = std::fmod(currentTime + dt * ticksPerSecond, duration);

        // Always advance idle time so it's ready to blend into at any moment
        if (idleDuration > 0.0f)
            idleTime = std::fmod(idleTime + dt * idleTicksPerSecond, idleDuration);

        // Resize to number of bones (safe to call every frame)
        finalBoneMatrices.assign(boneMap.size(), glm::mat4(1.0f));
        boneGlobalTransforms.clear();

        processNode(rootNode, glm::mat4(1.0f), globalInverse, boneMap, blendFactor);
    }

private:
    float ticksPerSecond = 25.0f;

    // Walk animation channels
    std::map<std::string, BoneKeyframes> channels;

    // Idle animation channels and per-node bind transforms from the idle FBX.
    // idleNodeTransforms is the key fix — it ensures non-animated nodes use the
    // idle FBX's own transform as their fallback, not the walk FBX's transform.
    std::map<std::string, BoneKeyframes> idleChannels;
    std::map<std::string, aiMatrix4x4>  idleNodeTransforms;
    float idleDuration       = 0.0f;
    float idleTicksPerSecond = 25.0f;
    float idleTime           = 0.0f;

    // Recursively store every node's local transform from the idle FBX.
    void buildIdleNodeTransforms(const aiNode* node)
    {
        if (!node) return;
        idleNodeTransforms[node->mName.C_Str()] = node->mTransformation;
        for (unsigned int i = 0; i < node->mNumChildren; i++)
            buildIdleNodeTransforms(node->mChildren[i]);
    }

    // ── Recursive node traversal ──────────────────────────────────────────────
    void processNode(const aiNode*                    node,
                     glm::mat4                        parentTransform,
                     const glm::mat4&                 globalInverse,
                     std::map<std::string, BoneInfo>& boneMap,
                     float                            blendFactor)
    {
        std::string name = node->mName.C_Str();

        // Walk fallback: use the walk FBX's node transform (node->mTransformation)
        aiVector3D walkDefaultScale, walkDefaultPos;
        aiQuaternion walkDefaultRot;
        node->mTransformation.Decompose(walkDefaultScale, walkDefaultRot, walkDefaultPos);

        glm::vec3 walkPos   = toVec3(walkDefaultPos);
        glm::quat walkRot   = toQuat(walkDefaultRot);
        glm::vec3 walkScale = toVec3(walkDefaultScale);

        auto walkIt = channels.find(name);
        if (walkIt != channels.end()) {
            walkPos   = interpPos(walkIt->second, currentTime);
            walkRot   = interpRot(walkIt->second, currentTime);
            walkScale = interpSca(walkIt->second, currentTime);
        }

        // Idle fallback: use the idle FBX's own node transform, NOT the walk FBX's.
        // This is the fix — without this, non-animated nodes bleed the walk pose
        // through at blendFactor=0 because they'd use the walk node's mTransformation.
        glm::vec3 idlePos, idleScale;
        glm::quat idleRot;

        auto idleNodeIt = idleNodeTransforms.find(name);
        if (idleNodeIt != idleNodeTransforms.end()) {
            aiVector3D idleDefaultScale, idleDefaultPos;
            aiQuaternion idleDefaultRot;
            idleNodeIt->second.Decompose(idleDefaultScale, idleDefaultRot, idleDefaultPos);
            idlePos   = toVec3(idleDefaultPos);
            idleRot   = toQuat(idleDefaultRot);
            idleScale = toVec3(idleDefaultScale);
        } else {
            // Idle FBX doesn't have this node at all — fall back to walk's bind pose
            idlePos   = walkPos;
            idleRot   = walkRot;
            idleScale = walkScale;
        }

        // Override idle with its actual animation data if available
        auto idleIt = idleChannels.find(name);
        if (idleIt != idleChannels.end()) {
            idlePos   = interpPos(idleIt->second, idleTime);
            idleRot   = interpRot(idleIt->second, idleTime);
            idleScale = interpSca(idleIt->second, idleTime);
        }

        // Blend between idle and walk
        glm::vec3 blendPos   = glm::mix(idlePos,   walkPos,   blendFactor);
        glm::quat blendRot   = glm::normalize(glm::slerp(idleRot, walkRot, blendFactor));
        glm::vec3 blendScale = glm::mix(idleScale, walkScale, blendFactor);

        glm::mat4 localTransform = glm::translate(glm::mat4(1.0f), blendPos)
                                 * glm::toMat4(blendRot)
                                 * glm::scale(glm::mat4(1.0f), blendScale);

        glm::mat4 globalTransform = parentTransform * localTransform;

        // Store the global transform so callers can extract bone world positions
        // by computing:  charModel * boneGlobalTransforms[name] * vec4(0,0,0,1)
        boneGlobalTransforms[name] = globalTransform;

        auto boneIt = boneMap.find(name);
        if (boneIt != boneMap.end())
        {
            int idx = boneIt->second.id;
            finalBoneMatrices[idx] = globalInverse
                                   * globalTransform
                                   * boneIt->second.offsetMatrix;
        }

        for (unsigned int i = 0; i < node->mNumChildren; i++)
            processNode(node->mChildren[i], globalTransform, globalInverse, boneMap, blendFactor);
    }

    // ── Keyframe interpolation ────────────────────────────────────────────────
    glm::vec3 interpPos(BoneKeyframes& kf, float t)
    {
        if (kf.positions.empty()) return glm::vec3(0.0f);
        if (kf.positions.size() == 1) return kf.positions[0].val;
        for (int i = 0; i < (int)kf.positions.size() - 1; i++)
        {
            if (t < kf.positions[i + 1].time)
            {
                float span = kf.positions[i + 1].time - kf.positions[i].time;
                float f    = (t - kf.positions[i].time) / span;
                return glm::mix(kf.positions[i].val, kf.positions[i + 1].val, f);
            }
        }
        return kf.positions.back().val;
    }

    glm::quat interpRot(BoneKeyframes& kf, float t)
    {
        if (kf.rotations.empty()) return glm::quat(1, 0, 0, 0);
        if (kf.rotations.size() == 1) return kf.rotations[0].val;
        for (int i = 0; i < (int)kf.rotations.size() - 1; i++)
        {
            if (t < kf.rotations[i + 1].time)
            {
                float span = kf.rotations[i + 1].time - kf.rotations[i].time;
                float f    = (t - kf.rotations[i].time) / span;
                return glm::normalize(glm::slerp(kf.rotations[i].val,
                                                 kf.rotations[i + 1].val, f));
            }
        }
        return kf.rotations.back().val;
    }

    glm::vec3 interpSca(BoneKeyframes& kf, float t)
    {
        if (kf.scales.empty()) return glm::vec3(1.0f);
        if (kf.scales.size() == 1) return kf.scales[0].val;
        for (int i = 0; i < (int)kf.scales.size() - 1; i++)
        {
            if (t < kf.scales[i + 1].time)
            {
                float span = kf.scales[i + 1].time - kf.scales[i].time;
                float f    = (t - kf.scales[i].time) / span;
                return glm::mix(kf.scales[i].val, kf.scales[i + 1].val, f);
            }
        }
        return kf.scales.back().val;
    }

    // ── Type conversion helpers ───────────────────────────────────────────────

    // Manually converts aiMatrix4x4 (row-major) to glm::mat4 (column-major).
    // Do NOT use glm::make_mat4 or glm::transpose here — aiMatrix4x4 is not
    // a plain float array in the layout glm::make_mat4 expects.
    static glm::mat4 toMat4(const aiMatrix4x4& m)
    {
        glm::mat4 r;
        r[0][0] = m.a1;  r[1][0] = m.a2;  r[2][0] = m.a3;  r[3][0] = m.a4;
        r[0][1] = m.b1;  r[1][1] = m.b2;  r[2][1] = m.b3;  r[3][1] = m.b4;
        r[0][2] = m.c1;  r[1][2] = m.c2;  r[2][2] = m.c3;  r[3][2] = m.c4;
        r[0][3] = m.d1;  r[1][3] = m.d2;  r[2][3] = m.d3;  r[3][3] = m.d4;
        return r;
    }

    static glm::vec3 toVec3(const aiVector3D& v)
    {
        return { v.x, v.y, v.z };
    }

    // aiQuaternion stores (w, x, y, z); glm::quat constructor is (w, x, y, z)
    static glm::quat toQuat(const aiQuaternion& q)
    {
        return glm::quat(q.w, q.x, q.y, q.z);
    }
};

#endif // ANIMATOR_H