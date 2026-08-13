// Source.cpp contains the main SkyTri scene implementation used for the
// alternate cape strip demo. It handles loading the character, scene models,
// cloth systems, and ImGui debug controls.

#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include <skytri/application.h>
#include <skytri/camera_controller.h>
#include <skytri/filesystem.h>
#include <skytri/shader.h>
#include <skytri/model.h>
#include <skytri/cloth.h>
#include <skytri/animator.h>
#include <skytri/clothstrip.h>
#include <skytri/ui.h>

#include <iostream>

const unsigned int SCR_WIDTH  = 1920;
const unsigned int SCR_HEIGHT = 1080;
const float        CAPE_SCALE      = 0.2f;    // Scale of imported cape
const float        CHARACTER_SCALE = 0.065f;  // Scale of imported character model

float deltaTime = 0.0f;  // Time between current frame and last frame, makes physics framerate-independent
float lastFrame = 0.0f;

int main()
{
    GLFWwindow* window = skytri::initWindow(SCR_WIDTH, SCR_HEIGHT, "SkyTri");
    if (!window) { glfwTerminate(); return -1; }

    if (!skytri::initGlad())
    {
        glfwTerminate();
        return -1;
    }

    skytri::setupImGui(window);

    skytri::CameraController cameraController(SCR_WIDTH, SCR_HEIGHT);
    cameraController.attachToWindow(window);

    unsigned int fbo, colorTex, depthTex;
    skytri::createFramebuffer(SCR_WIDTH, SCR_HEIGHT, fbo, colorTex, depthTex);

    unsigned int quadVAO, quadVBO;
    skytri::createFullscreenQuad(quadVAO, quadVBO);

    Shader postShader  ("shaders/post.vert",          "shaders/post.frag");
    Shader ourShader   ("shaders/model_loading.vert", "shaders/model_loading.frag");
    Shader clothShader ("shaders/cloth.vert",         "shaders/cloth.frag");
    Shader staticShader("shaders/static.vert",        "shaders/static.frag");

    glEnable(GL_DEPTH_TEST);

    // ── 1. Load the definitive base model (With Skin / T-Pose) ───────────────
    Model ourModel(FileSystem::getPath("assets/models/yubel/YubelTPoseMixamo.fbx"));

    Model backgroundModel(FileSystem::getPath(
        "assets/models/DQ-Battle Backgrounds-Plains/Plains (Dark)/PlainsDark.obj"));

    // Create standalone importers for the external animation clips (Without Skin)
    Assimp::Importer walkImporter;
    Assimp::Importer idleImporter;

    const aiScene* walkScene = walkImporter.ReadFile(
        FileSystem::getPath("assets/models/yubel/YubelWalkWithoutSkin.fbx"),
        aiProcess_LimitBoneWeights);

    const aiScene* idleScene = idleImporter.ReadFile(
        FileSystem::getPath("assets/models/yubel/YubelOrcIdleWithoutSkin.fbx"),
        aiProcess_LimitBoneWeights);

    if (!walkScene || !walkScene->HasAnimations())
        std::cerr << "ERROR::ASSIMP::Walk animation failed to load!" << std::endl;
    if (!idleScene || !idleScene->HasAnimations())
        std::cerr << "ERROR::ASSIMP::Idle animation failed to load!" << std::endl;

    // ── 2. Initialize the Animator ────────────────────────────────────────────
    Animator animator;
    animator.loadAnimation(walkScene, 0);
    animator.loadIdleAnimation(idleScene, 0);

    // ── 3. Diagnostics ────────────────────────────────────────────────────────
    std::cout << "=== Mesh Bone Names (T-Pose Base) ===" << std::endl;
    for (auto& [name, info] : ourModel.boneMap)
        std::cout << "  " << name << std::endl;
    std::cout << "=====================================" << std::endl;

    if (walkScene && walkScene->HasAnimations()) {
        auto* anim = walkScene->mAnimations[0];
        std::cout << "[Walk] channels: " << anim->mNumChannels
                  << ", duration: " << anim->mDuration << std::endl;
    }
    if (idleScene && idleScene->HasAnimations()) {
        auto* anim = idleScene->mAnimations[0];
        std::cout << "[Idle] channels: " << anim->mNumChannels
                  << ", duration: " << anim->mDuration << std::endl;
    }

    // Character world state — driven by arrow keys
    glm::vec3 charPos   = glm::vec3(0.0f);
    float     charYaw   = 0.0f;
    bool      isWalking = false;
    float     walkSpeed = 1.0f;

    // ── Bone-driven collider definitions ──────────────────────────────────────
    // a = top endpoint, b = bottom endpoint, both driven by Mixamo bone world positions.
    std::vector<skytri::BoneColliderDef> colliderDefs = {
        { "Head",        "mixamorig:Head",       "mixamorig:Neck",         0.20f },
        { "Torso",       "mixamorig:Neck",        "mixamorig:Spine",        0.15f },
        { "L arm upper", "mixamorig:LeftArm",     "mixamorig:LeftForeArm",  0.07f },
        { "L forearm",   "mixamorig:LeftForeArm", "mixamorig:LeftHand",     0.08f },
        { "R arm upper", "mixamorig:RightArm",    "mixamorig:RightForeArm", 0.07f },
        { "R forearm",   "mixamorig:RightForeArm","mixamorig:RightHand",    0.08f },
        { "L thigh",     "mixamorig:LeftUpLeg",   "mixamorig:LeftLeg",      0.09f },
        { "L shin",      "mixamorig:LeftLeg",     "mixamorig:LeftFoot",     0.08f },
        { "R thigh",     "mixamorig:RightUpLeg",  "mixamorig:RightLeg",     0.09f },
        { "R shin",      "mixamorig:RightLeg",    "mixamorig:RightFoot",    0.08f },
    };
    std::vector<CapsuleCollider> colliders;

    // Finds the highest Y value among the cloth vertices and pins those within pinYTolerance of it.
    float pinYTolerance = 0.15f;

    Cloth cape = Cloth::loadFromOBJ(
        FileSystem::getPath("assets/models/cape/Cape3.obj"),
        pinYTolerance
    );

    // ── Cape strip system ─────────────────────────────────────────────────────
    // Five strips fanned across the back, all anchored to Spine2.
    // Spine2 is the upper back bone — it stays stable during arm movement,
    // which avoids the cape thrashing when the character swings their arms.
    // Hips is the secrebone: it pulls the strip tips downward naturally.
    //
    // ashift fans the strips left/right around the spine bone's Y axis.
    // frontshift pushes each strip away from the spine into space behind the back.
    // xradmult < 1 tapers the strip narrower toward the tip (natural cape shape).
    //
    // Tune these values with the ImGui Cape Strips tab once running.
    ClothStripSystem capeStrips;

    // Helper to configure a strip with shared cape defaults
    auto makeCapeStrip = [&](const std::string& name, float ashift) -> ClothStrip& {
        auto& s        = capeStrips.add(name);
        s.rebbone      = "mixamorig:Spine2"; // upper back, stable anchor
        //s.secrebone    = "mixamorig:Spine1";   // soft pull toward hips = natural droop
        s.rows         = 16;                 // length of strip (more = longer cape)
        s.col          = 9;                  // width per strip (5 strips x 2 = 10 cols total)
        s.ashift       = ashift;             // fan position across the back
        s.vertshift    =  0.07f;              // no vertical offset from spine
        s.frontshift   = -0.05f;             // push behind the spine
        s.depthshift   =  0.0f;
        s.acompress    =  0.9f;              // slight length compression
        s.xradmult     =  1.05f;             // taper: to make each row is 1.xx wider than previous
        s.yradmult     =  1.00f;             // rows spread slightly further apart toward tip
        s.windsens     =  1.0f;
        s.stiffness    =  0.25f;
        s.damping      =  0.97f;
        s.gravity      = -9.8f;
        s.secPull      =  0.01f;             // gentle pull toward hips
        s.shadeless    =  false;
        s.color        = glm::vec3(0.95f, 0.85f, 0.9f); // match existing capeColor
        return s;
    };

    // Five strips spanning the back
    makeCapeStrip("cape",   0.0f);

    // Build needs bone world positions. Do one silent animator update at t=0
    // to populate boneGlobalTransforms before the render loop starts.
    glm::mat4 charModelInit = glm::translate(glm::mat4(1.0f), charPos);
    charModelInit = glm::rotate(charModelInit, glm::radians(charYaw), glm::vec3(0,1,0));
    charModelInit = glm::scale(charModelInit, glm::vec3(CHARACTER_SCALE));
    animator.update(0.0f, ourModel.rootNode, ourModel.globalInverse, ourModel.boneMap, 0.0f);
    auto [initBonePos, initBoneRot] = ClothStripSystem::extractBones(
        animator.boneGlobalTransforms, charModelInit);
    capeStrips.build(initBonePos, initBoneRot);

    WindField wind;
    wind.direction  = glm::vec3(0.1f, 0.0f, -1.0f);
    wind.strength   = 1.0f;
    wind.turbulence = 4.0f;

    glm::vec3 characterPos = glm::vec3(0.0f);
    glm::vec3 capeOffset   = glm::vec3(0.09f, -0.01f, 0.12f);
    glm::vec3 capeColor    = glm::vec3(0.95f, 0.85f, 0.9f);
    skytri::DebugUIState uiState;
    bool                 showStrips = true; // toggle strip cape visibility

    DebugCapsule debugCapsule;

    glm::vec3 backgroundPos   = glm::vec3(0.0f);
    glm::vec3 backgroundScale = glm::vec3(1.0f);
    float     backgroundYaw   = 0.0f;

    while (!glfwWindowShouldClose(window))
    {
        float currentFrame = static_cast<float>(glfwGetTime());
        deltaTime = std::min(currentFrame - lastFrame, 0.02f);
        lastFrame = currentFrame;

        cameraController.processInput(window, deltaTime);

        // ── Character movement (arrow keys) ──────────────────────────────────
        isWalking = false;
        if (glfwGetKey(window, GLFW_KEY_UP) == GLFW_PRESS)
        {
            float rad = glm::radians(charYaw);
            charPos  += glm::vec3(sin(rad), 0.0f, cos(rad)) * walkSpeed * deltaTime;
            isWalking = true;
        }
        if (glfwGetKey(window, GLFW_KEY_LEFT)  == GLFW_PRESS) charYaw -= 90.0f * deltaTime;
        if (glfwGetKey(window, GLFW_KEY_RIGHT) == GLFW_PRESS) charYaw += 90.0f * deltaTime;

        // Smoothly blend toward walk (1.0) when moving, idle (0.0) when not
        static float blendFactor = 0.0f;
        float blendTarget = isWalking ? 1.0f : 0.0f;
        blendFactor += (blendTarget - blendFactor) * std::min(deltaTime * 8.0f, 1.0f);

        animator.update(deltaTime, ourModel.rootNode, ourModel.globalInverse,
                        ourModel.boneMap, blendFactor);

        // Build character model matrix (before collider and cape updates)
        glm::mat4 charModel = glm::translate(glm::mat4(1.0f), charPos);
        charModel = glm::rotate(charModel, glm::radians(charYaw), glm::vec3(0, 1, 0));
        charModel = glm::scale(charModel, glm::vec3(CHARACTER_SCALE));

        // Cape model for the old OBJ-based cape
        glm::mat4 capeModel = glm::translate(glm::mat4(1.0f), charPos);
        capeModel = glm::rotate(capeModel, glm::radians(charYaw), glm::vec3(0, 1, 0));
        capeModel = glm::translate(capeModel, capeOffset); // local-space offset
        capeModel = glm::scale(capeModel, glm::vec3(CAPE_SCALE));

        // ── Bone-driven collider update ───────────────────────────────────────
        auto getBoneWorldPos = [&](const char* boneName) -> glm::vec3 {
            auto it = animator.boneGlobalTransforms.find(boneName);
            if (it == animator.boneGlobalTransforms.end()) return glm::vec3(0.0f);
            return glm::vec3(charModel * it->second * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
        };

        colliders.clear();
        for (auto& def : colliderDefs)
        {
            CapsuleCollider c;
            c.a      = getBoneWorldPos(def.boneA);
            c.b      = getBoneWorldPos(def.boneB);
            c.radius = def.radius;
            snprintf(c.name, sizeof(c.name), "%s", def.name);
            colliders.push_back(c);
        }

        characterPos = charPos;

        // ── Extract bone world transforms for strip system ────────────────────
        // extractBones combines animator.boneGlobalTransforms with charModel to
        // give world-space position and rotation for every bone this frame.
        auto [bonePos, boneRot] = ClothStripSystem::extractBones(
            animator.boneGlobalTransforms, charModel);

        // ── Update cape strips ────────────────────────────────────────────────
        capeStrips.update(deltaTime, bonePos, boneRot,
                        wind.strength, wind.direction, wind.turbulence,
                        colliders);

        // ── View / projection matrix ──────────────────────────────────────────
        glm::vec3 orbitTarget = charPos + glm::vec3(0.0f, cameraController.getOrbitTargetHeight(), 0.0f);
        glm::mat4 view = cameraController.getViewMatrix(orbitTarget);
        glm::mat4 projection = cameraController.getProjectionMatrix();

        // Fixed-timestep physics for the OBJ cape
        const float physicsDt = 1.0f / 60.0f;
        static float accumulator = 0.0f;
        accumulator += deltaTime;
        while (accumulator >= physicsDt)
        {
            cape.update(physicsDt, wind, colliders, capeModel, characterPos);
            accumulator -= physicsDt;
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImGui::GetIO().MouseDrawCursor = !cameraController.isMouseCaptured();

        skytri::renderDebugUI(uiState, cape, wind, colliders, colliderDefs,
                              cameraController, walkSpeed, capeOffset, capeColor,
                              &showStrips, &capeStrips);

        // First pass: scene to FBO
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_DEPTH_TEST);
        glClearColor(0.05f, 0.05f, 0.05f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        // Background
        glm::mat4 backgroundTransform = glm::translate(glm::mat4(1.0f), backgroundPos);
        backgroundTransform = glm::rotate(backgroundTransform, glm::radians(backgroundYaw), glm::vec3(0,1,0));
        backgroundTransform = glm::scale(backgroundTransform, backgroundScale);
        staticShader.use();
        staticShader.setMat4("projection", projection);
        staticShader.setMat4("view", view);
        staticShader.setMat4("model", backgroundTransform);
        backgroundModel.Draw(staticShader);

        // Draw the character model
        ourShader.use();
        ourShader.setVec3("lightPos", glm::vec3(5, 5, 5));
        ourShader.setMat4("projection", projection);
        ourShader.setMat4("view", view);
        ourShader.setMat4("model", charModel);
        for (int i = 0; i < (int)animator.finalBoneMatrices.size(); i++)
        {
            std::string u = "boneMatrices[" + std::to_string(i) + "]";
            ourShader.setMat4(u, animator.finalBoneMatrices[i]);
        }
        ourModel.Draw(ourShader);

        // Draw bone-anchored strip cape.
        // Strips are in world space already so model matrix is identity.
        // The cloth shader is reused — strips share the same position-only vertex layout.
        if (showStrips)
        {
            clothShader.use();
            clothShader.setMat4("projection", projection);
            clothShader.setMat4("view", view);
            clothShader.setMat4("model", glm::mat4(1.0f)); // strips already in world space
            capeStrips.draw(clothShader.ID);
        }

        // Draw colliders
        if (uiState.showColliders)
        {
            glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
            clothShader.use();
            clothShader.setMat4("projection", projection);
            clothShader.setMat4("view", view);
            clothShader.setVec3("uColor", glm::vec3(1.f, 0.35f, 0.35f));
            for (auto& c : colliders)
            {
                clothShader.setMat4("model", DebugCapsule::makeMatrix(c));
                debugCapsule.draw();
            }
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        }

        // Second pass: post-process
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDisable(GL_DEPTH_TEST);
        glClear(GL_COLOR_BUFFER_BIT);
        postShader.use();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, colorTex);
        postShader.setInt("colorTex", 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, depthTex);
        postShader.setInt("depthTex", 1);
        postShader.setFloat("near", 0.1f);
        postShader.setFloat("far",  10.0f);
        glBindVertexArray(quadVAO);
        glDrawArrays(GL_TRIANGLES, 0, 6);

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
        glfwPollEvents();
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwTerminate();
    return 0;
}

void scroll_callback(GLFWwindow*, double, double y)
{
}