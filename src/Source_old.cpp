// Source_old.cpp contains the active SkyTri entrypoint and current runtime
// scene setup. It uses skytri::application helpers for initialization while the
// refactor into Source.cpp is still under development.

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
#include <skytri/camera.h>
#include <skytri/model.h>
#include <skytri/cloth.h>
#include <skytri/animator.h>
#include <skytri/ui.h>

#include <iostream>

const unsigned int SCR_WIDTH  = 1920;
const unsigned int SCR_HEIGHT = 1080;
const float        CAPE_SCALE      = 0.2f;    // Scale of imported cape
const float        CHARACTER_SCALE = 0.065f;  // Scale of imported character model

// ── Camera controller (free + orbit modes) ───────────────────────────────────
// Encapsulates all camera state and input handling. Toggle between modes with C key,
// WASD/mouse in free mode, mouse drag/scroll in orbit mode.
skytri::CameraController cameraController(SCR_WIDTH, SCR_HEIGHT, 60.0f);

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

    // Attach camera controller after GLAD is initialized, because it calls glViewport().
    cameraController.attachToWindow(window);

    skytri::setupImGui(window);

    // Framebuffer
    // Post-processing, instead of drawing to the default framebuffer, draw to two textures
    // colorTex and depthTex so the post-processing shader can read them and apply effects.
    unsigned int fbo, colorTex, depthTex;
    skytri::createFramebuffer(SCR_WIDTH, SCR_HEIGHT, fbo, colorTex, depthTex);

    unsigned int quadVAO, quadVBO;
    skytri::createFullscreenQuad(quadVAO, quadVBO);

    Shader postShader ("shaders/post.vert",          "shaders/post.frag");
    Shader ourShader  ("shaders/model_loading.vert", "shaders/model_loading.frag");
    Shader clothShader("shaders/cloth.vert",         "shaders/cloth.frag");
    Shader staticShader("shaders/static.vert",       "shaders/static.frag");

    glEnable(GL_DEPTH_TEST);

    // ── 1. Load the definitive base model (With Skin / T-Pose) ─────────────────
    // Change this path to point to your new clean T-Pose asset
    Model ourModel(FileSystem::getPath("assets/models/yubel/YubelTPoseMixamo.fbx"));

    Model backgroundModel(
    FileSystem::getPath(
        "assets/models/DQ-Battle Backgrounds-Plains/Plains (Dark)/PlainsDark.obj"));

    // Create standalone importers for the external animation clips (Without Skin)
    Assimp::Importer walkImporter;
    Assimp::Importer idleImporter;

    // Read the scenes containing only bone animations
    const aiScene* walkScene = walkImporter.ReadFile(
        FileSystem::getPath("assets/models/yubel/YubelWalkWithoutSkin.fbx"), 
        aiProcess_LimitBoneWeights
    );

    const aiScene* idleScene = idleImporter.ReadFile(
        FileSystem::getPath("assets/models/yubel/YubelOrcIdleWithoutSkin.fbx"), 
        aiProcess_LimitBoneWeights
    );

    // Safety checks to ensure Assimp successfully loaded the files
    if (!walkScene || !walkScene->HasAnimations()) {
        std::cerr << "ERROR::ASSIMP::Walk animation failed to load!" << std::endl;
    }
    if (!idleScene || !idleScene->HasAnimations()) {
        std::cerr << "ERROR::ASSIMP::Idle animation failed to load!" << std::endl;
    }

    // ── 2. Initialize the Animator ─────────────────────────────────────────────
    Animator animator;
    // Individually downloaded Mixamo clips always nest their data at animation index 0
    animator.loadAnimation(walkScene, 0);      
    animator.loadIdleAnimation(idleScene, 0);  

    // ── 3. Updated Diagnostics Printouts ───────────────────────────────────────
    std::cout << "=== Mesh Bone Names (T-Pose Base) ===" << std::endl;
    for (auto& [name, info] : ourModel.boneMap)
        std::cout << "  " << name << std::endl;
    std::cout << "=====================================" << std::endl;

    if (walkScene && walkScene->HasAnimations()) {
        auto* anim = walkScene->mAnimations[0];
        std::cout << "[Walk File Loaded] channels: " << anim->mNumChannels
                  << ", duration: " << anim->mDuration << std::endl;
    }
    if (idleScene && idleScene->HasAnimations()) {
        auto* anim = idleScene->mAnimations[0];
        std::cout << "[Idle File Loaded] channels: " << anim->mNumChannels
                  << ", duration: " << anim->mDuration << std::endl;
    }

    // Character world state — driven by arrow keys
    glm::vec3 charPos   = glm::vec3(0.0f);
    float     charYaw   = 0.0f;   // Y-axis rotation in degrees
    bool      isWalking = false;
    float     walkSpeed = 1.0f;   // World units per second. Increase to move faster.

    // ── Bone-driven collider definitions ─────────────────────────────────────
    // Each entry maps two Mixamo bone names to a CapsuleCollider's endpoints.
    // The collider positions are rebuilt automatically every frame from the
    // current animation pose — no manual adjustment needed.
    // If a bone name isn't found, that endpoint stays at world origin (0,0,0);
    // check the bone name printout above to get the exact names for your FBX.
    std::vector<skytri::BoneColliderDef> colliderDefs = {
        // Head
        { "Head",        "mixamorig:Head",            "mixamorig:Neck",          0.20f },
        // Torso
        { "Torso",       "mixamorig:Neck",            "mixamorig:Spine",         0.15f },
        // Left arm
        { "L arm upper", "mixamorig:LeftArm",         "mixamorig:LeftForeArm",   0.07f },
        { "L forearm",   "mixamorig:LeftForeArm",     "mixamorig:LeftHand",      0.08f },
        // Right arm
        { "R arm upper", "mixamorig:RightArm",        "mixamorig:RightForeArm",  0.07f },
        { "R forearm",   "mixamorig:RightForeArm",    "mixamorig:RightHand",     0.08f },
        // Left leg
        { "L thigh",     "mixamorig:LeftUpLeg",       "mixamorig:LeftLeg",       0.09f },
        { "L shin",      "mixamorig:LeftLeg",         "mixamorig:LeftFoot",      0.08f },
        // Right leg
        { "R thigh",     "mixamorig:RightUpLeg",      "mixamorig:RightLeg",      0.09f },
        { "R shin",      "mixamorig:RightLeg",        "mixamorig:RightFoot",     0.08f },
    };

    // colliders is rebuilt from bone positions each frame — see the update section below.
    // The ImGui colliders tab shows them for visualization; position edits won't persist
    // since they're overwritten every frame, but radius sliders still work via colliderDefs.
    std::vector<CapsuleCollider> colliders;

    // Finds the highest Y value among the cloth vertices and pins those within pinTolerance of it.
    skytri::DebugUIState uiState;

    Cloth cape = Cloth::loadFromOBJ(
        FileSystem::getPath("assets/models/cape/Cape3.obj"),
        uiState.pinTolerance
    );

    WindField wind;
    wind.direction  = glm::vec3(0.1f, 0.0f, -1.0f);
    wind.strength   = 1.0f;
    wind.turbulence = 4.0f;

    glm::vec3 characterPos = glm::vec3(0.0f);
    glm::vec3 capeOffset   = glm::vec3(0.09f, -0.01f, 0.12f);
    glm::vec3 capeColor    = glm::vec3(0.95f, 0.85f, 0.9f);

    DebugCapsule debugCapsule;

    glm::vec3 backgroundPos   = glm::vec3(0.0f);
    glm::vec3 backgroundScale = glm::vec3(1.0f);
    float backgroundYaw       = 0.0f;

    while (!glfwWindowShouldClose(window))
    {
        float currentFrame = static_cast<float>(glfwGetTime());
        deltaTime = std::min(currentFrame - lastFrame, 0.02f);
        lastFrame = currentFrame;

        cameraController.processInput(window, deltaTime);

        // ── Character movement (arrow keys) ──────────────────────────────────
        // Arrow keys move/rotate the character independently of the camera.
        // walkSpeed controls how fast the character moves in world units per second.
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

        // Build character model matrix here (before collider update and cape update)
        // so bone world positions can be computed correctly.
        glm::mat4 charModel = glm::translate(glm::mat4(1.0f), charPos);
        charModel = glm::rotate(charModel, glm::radians(charYaw), glm::vec3(0, 1, 0));
        charModel = glm::scale(charModel, glm::vec3(CHARACTER_SCALE));

        // Cape model — offset is applied after rotation so it stays relative to
        // the character's facing direction regardless of charYaw.
        glm::mat4 capeModel = glm::translate(glm::mat4(1.0f), charPos);
        capeModel = glm::rotate(capeModel, glm::radians(charYaw), glm::vec3(0, 1, 0));
        capeModel = glm::translate(capeModel, capeOffset);  // local-space offset, rotates with character
        capeModel = glm::scale(capeModel, glm::vec3(CAPE_SCALE));

        // ── Bone-driven collider update ───────────────────────────────────────
        // Extracts the world-space origin of a bone by applying the character's
        // model matrix to the bone's global transform stored by the animator.
        auto getBoneWorldPos = [&](const char* boneName) -> glm::vec3 {
            auto it = animator.boneGlobalTransforms.find(boneName);
            if (it == animator.boneGlobalTransforms.end())
                return glm::vec3(0.0f);
            return glm::vec3(charModel * it->second * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
        };

        // Rebuild colliders each frame from the current animation pose.
        // a = top endpoint, b = bottom endpoint, both driven by Mixamo bone world positions.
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

        // Keep characterPos (used by cape) in sync with charPos.
        // cloth.h transforms this into local space internally, so pass the raw world position.
        characterPos = charPos;

        // ── View / projection matrix ──────────────────────────────────────────
        // CameraController handles both free and orbit camera modes seamlessly.
        glm::vec3 orbitTarget = charPos + glm::vec3(0.0f, cameraController.getOrbitTargetHeight(), 0.0f);
        glm::mat4 view = cameraController.getViewMatrix(orbitTarget);
        glm::mat4 projection = cameraController.getProjectionMatrix();

        const float physicsDt = 1.0f / 60.0f;

        static float accumulator = 0.0f;
        accumulator += deltaTime;

        while (accumulator >= physicsDt)
        {   
            std::map<std::string, glm::vec3> boneWorldPositions;

            // SOMETHING WRONG WITH THE TRANSORFM I THINK
            for (const auto& [name, transform] : animator.boneGlobalTransforms)
            {
                glm::vec3 worldPos =
                    glm::vec3(charModel * transform * glm::vec4(0,0,0,1));

                boneWorldPositions[name] = worldPos;
            }

            cape.update(
                physicsDt,
                wind,
                colliders,
                capeModel,
                characterPos,
                boneWorldPositions);

            accumulator -= physicsDt;
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImGui::GetIO().MouseDrawCursor = !cameraController.isMouseCaptured();

        skytri::renderDebugUI(uiState, cape, wind, colliders, colliderDefs,
                              cameraController, walkSpeed, capeOffset, capeColor);

        // First pass: scene to FBO
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_DEPTH_TEST);
        glClearColor(0.05f, 0.05f, 0.05f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glm::mat4 backgroundTransform = glm::mat4(1.0f);

        backgroundTransform =
            glm::translate(backgroundTransform, backgroundPos);

        backgroundTransform =
            glm::rotate(backgroundTransform,
                        glm::radians(backgroundYaw),
                        glm::vec3(0, 1, 0));

        backgroundTransform =
            glm::scale(backgroundTransform, backgroundScale);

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

        // Upload bone matrices for skeletal animation
        for (int i = 0; i < (int)animator.finalBoneMatrices.size(); i++)
        {
            std::string u = "boneMatrices[" + std::to_string(i) + "]";
            ourShader.setMat4(u, animator.finalBoneMatrices[i]);
        }

        ourModel.Draw(ourShader);

        // Draw the cape
        clothShader.use();
        clothShader.setMat4("projection", projection);
        clothShader.setMat4("view", view);
        clothShader.setVec3("uColor", capeColor);
        clothShader.setMat4("model", capeModel);
        if (uiState.wireframe) glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
        cape.draw();
        if (uiState.wireframe) glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

        // Draw colliders, just using the simple cloth shader currently.
        if (uiState.showColliders)
        {
            glPolygonMode(GL_FRONT_AND_BACK, GL_LINE); // Render only edges for colliders
            clothShader.use();
            clothShader.setMat4("projection", projection);
            clothShader.setMat4("view", view);
            clothShader.setVec3("uColor", glm::vec3(1.f, 0.35f, 0.35f));
            for (auto& c : colliders)
            {
                clothShader.setMat4("model", DebugCapsule::makeMatrix(c));
                debugCapsule.draw();
            }
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);  // restore regular fill mode
        }

        // Second pass: post-process, unbind FBO to draw to the screen.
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

        // Render ImGui on top of everything
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
        glfwPollEvents();
    }

    skytri::shutdownImGui();
    glfwTerminate();
    return 0;
}