#include "skytri/ui.h"

#include <imgui.h>
#include <algorithm>

namespace skytri {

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
    bool* showStrips,
    ClothStripSystem* capeStrips
)
{
    if (!state.showDebug)
        return;

    ImGui::SetNextWindowSize(ImVec2(320, 600), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
    ImGui::Begin("Cloth debug", &state.showDebug);

    if (ImGui::BeginTabBar("tabs"))
    {
        if (ImGui::BeginTabItem("Cloth"))
        {
            ImGui::SeparatorText("Simulation");
            ImGui::SliderFloat("Gravity Y", &cape.gravity.y, -20.f, 0.f, "%.2f");
            ImGui::SliderFloat("Damping", &cape.damping, 0.8f, 1.f, "%.3f");
            ImGui::SliderFloat("Stretch limit", &cape.stretchLimit, 1.0f, 1.5f, "%.2f");
            ImGui::SliderFloat("Inertia scale", &cape.inertiaScale, 0.0f, 10.0f, "%.1f");
            ImGui::SliderFloat("Structural stiffness", &cape.structStiffness, 0.0f, 1.0f, "%.2f");
            ImGui::SliderFloat("Bend stiffness", &cape.bendStiffness, 0.0f, 0.1f, "%.3f");

            ImGui::SeparatorText("Character");
            ImGui::SliderFloat("Walk speed", &walkSpeed, 0.5f, 10.0f, "%.1f");

            ImGui::SeparatorText("Transform");
            ImGui::SliderFloat("Offset X", &capeOffset.x, -3.f, 3.f, "%.2f");
            ImGui::SliderFloat("Offset Y", &capeOffset.y, -3.f, 3.f, "%.2f");
            ImGui::SliderFloat("Offset Z", &capeOffset.z, -3.f, 3.f, "%.2f");

            ImGui::SeparatorText("Pins");
            float minY = 1e9f, maxY = -1e9f;
            for (auto& p : cape.particles)
            {
                minY = std::min(minY, p.restPosition.y);
                maxY = std::max(maxY, p.restPosition.y);
            }
            ImGui::Text("Mesh Y: %.4f  to  %.4f", minY, maxY);
            ImGui::Text("Threshold: %.4f", maxY - state.pinTolerance);
            if (ImGui::SliderFloat("Pin tolerance", &state.pinTolerance, 0.001f, 1.0f, "%.3f"))
                cape.repinByHeight(state.pinTolerance);

            int pinCount = 0;
            for (auto& p : cape.particles)
                if (p.pinned)
                    pinCount++;
            ImGui::Text("Pinned: %d / %d", pinCount, (int)cape.particles.size());

            ImGui::SeparatorText("Appearance");
            ImGui::ColorEdit3("Color", &capeColor.x);
            ImGui::Checkbox("Wireframe", &state.wireframe);

            ImGui::SeparatorText("Info");
            ImGui::Text("Particles: %d  Springs: %d", (int)cape.particles.size(), (int)cape.springs.size());
            ImGui::Text("Substeps: %d  Iters: %d", cape.substeps, Cloth::SOLVER_ITERS);

            ImGui::SeparatorText("Performance");
            ImGui::Text("FPS: %.1f", ImGui::GetIO().Framerate);
            ImGui::Text("Frame Time: %.3f ms", 1000.0f / ImGui::GetIO().Framerate);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Colliders"))
        {
            ImGui::Checkbox("Show colliders", &state.showColliders);
            ImGui::TextDisabled("Positions driven by skeleton — radius is editable.");
            ImGui::Spacing();

            for (int i = 0; i < (int)colliders.size(); i++)
            {
                auto& c = colliders[i];
                auto& def = colliderDefs[i];
                ImGui::PushID(i);
                if (ImGui::CollapsingHeader(c.name, ImGuiTreeNodeFlags_DefaultOpen))
                {
                    ImGui::SeparatorText("Top (a) — read only");
                    ImGui::Text("%.2f  %.2f  %.2f", c.a.x, c.a.y, c.a.z);
                    ImGui::SeparatorText("Bottom (b) — read only");
                    ImGui::Text("%.2f  %.2f  %.2f", c.b.x, c.b.y, c.b.z);
                    ImGui::SeparatorText("Shape");
                    ImGui::SliderFloat("Radius", &def.radius, 0.02f, 0.5f, "%.2f");
                }
                ImGui::PopID();
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Camera"))
        {
            ImGui::Text("Mode: %s  (C to toggle)", cameraController.isOrbitMode() ? "Orbit" : "Free");
            bool prevOrbit = cameraController.isOrbitMode();
            bool orbitMode = prevOrbit;
            ImGui::Checkbox("Orbit camera", &orbitMode);
            if (orbitMode != prevOrbit)
                cameraController.setOrbitMode(orbitMode);
            ImGui::Spacing();

            if (cameraController.isOrbitMode())
            {
                ImGui::SeparatorText("Orbit");
                float distance = cameraController.getOrbitDistance();
                float pitch = cameraController.getOrbitPitch();
                float targetHeight = cameraController.getOrbitTargetHeight();

                if (ImGui::SliderFloat("Distance", &distance, 0.5f, 15.0f, "%.1f"))
                    cameraController.setOrbitDistance(distance);
                if (ImGui::SliderFloat("Pitch", &pitch, 3.0f, 85.0f, "%.1f"))
                    cameraController.setOrbitPitch(pitch);
                if (ImGui::SliderFloat("Target height", &targetHeight, 0.0f, 3.0f, "%.2f"))
                    cameraController.setOrbitTargetHeight(targetHeight);
            }
            else
            {
                ImGui::TextDisabled("WASD to move, mouse to look, scroll to zoom.");
            }
            ImGui::EndTabItem();
        }

        if (showStrips && capeStrips && ImGui::BeginTabItem("Cape Strips"))
        {
            ImGui::Checkbox("Show strips", showStrips);
            ImGui::Spacing();

            if (!capeStrips->strips.empty())
            {
                auto& s0 = capeStrips->strips[0];

                ImGui::SeparatorText("Shared (all strips)");
                bool changed = false;
                changed |= ImGui::SliderFloat("Stiffness",   &s0.stiffness,  0.0f, 1.0f,  "%.2f");
                changed |= ImGui::SliderFloat("Damping##s",  &s0.damping,    0.8f, 1.0f,  "%.3f");
                changed |= ImGui::SliderFloat("Gravity##s",  &s0.gravity,   -20.f, 0.f,   "%.1f");
                changed |= ImGui::SliderFloat("Wind sens",   &s0.windsens,   0.0f, 3.0f,  "%.2f");
                changed |= ImGui::SliderFloat("Sec pull",    &s0.secPull,    0.0f, 0.3f,  "%.3f");
                changed |= ImGui::SliderFloat("Front shift", &s0.frontshift,-0.3f, 0.3f,  "%.3f");
                changed |= ImGui::SliderFloat("Vert shift",  &s0.vertshift, -0.3f, 0.3f,  "%.3f");
                changed |= ImGui::SliderFloat("X rad mult",  &s0.xradmult,  0.5f, 1.5f,  "%.2f");
                changed |= ImGui::SliderFloat("Y rad mult",  &s0.yradmult,  0.8f, 1.5f,  "%.2f");
                changed |= ImGui::SliderFloat("A compress",  &s0.acompress, 0.3f, 2.0f,  "%.2f");
                changed |= ImGui::ColorEdit3("Strip color",  &s0.color.x);
                changed |= ImGui::Checkbox("Shadeless",      &s0.shadeless);

                if (changed) {
                    for (auto& s : capeStrips->strips) {
                        s.stiffness   = s0.stiffness;
                        s.damping     = s0.damping;
                        s.gravity     = s0.gravity;
                        s.windsens    = s0.windsens;
                        s.secPull     = s0.secPull;
                        s.frontshift  = s0.frontshift;
                        s.vertshift   = s0.vertshift;
                        s.xradmult    = s0.xradmult;
                        s.yradmult    = s0.yradmult;
                        s.acompress   = s0.acompress;
                        s.color       = s0.color;
                        s.shadeless   = s0.shadeless;
                    }
                }

                ImGui::SeparatorText("Per-strip ashift (fan angle)");
                for (int i = 0; i < (int)capeStrips->strips.size(); i++) {
                    auto& s = capeStrips->strips[i];
                    ImGui::PushID(i);
                    ImGui::SliderFloat(s.name.c_str(), &s.ashift, -90.f, 90.f, "%.1f°");
                    ImGui::PopID();
                }

                ImGui::SeparatorText("Info");
                int totalParticles = 0;
                for (auto& s : capeStrips->strips)
                    totalParticles += (int)s.particles.size();
                ImGui::Text("Strips: %d   Total particles: %d",
                            (int)capeStrips->strips.size(), totalParticles);
            }
            else
            {
                ImGui::Text("No cape strips are configured.");
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Wind"))
        {
            ImGui::SeparatorText("Direction");
            ImGui::SliderFloat("X##w", &wind.direction.x, -2.f, 2.f, "%.2f");
            ImGui::SliderFloat("Y##w", &wind.direction.y, -2.f, 2.f, "%.2f");
            ImGui::SliderFloat("Z##w", &wind.direction.z, -2.f, 2.f, "%.2f");
            ImGui::SeparatorText("Properties");
            ImGui::SliderFloat("Strength", &wind.strength, 0.f, 100.f, "%.1f");
            ImGui::SliderFloat("Turbulence", &wind.turbulence, 0.f, 10.f, "%.1f");
            if (ImGui::Button("Copy wind"))
            {
                char buf[128];
                snprintf(buf, sizeof(buf),
                         "wind={{%.2ff,%.2ff,%.2ff},%.1ff,%.1ff};",
                         wind.direction.x, wind.direction.y, wind.direction.z,
                         wind.strength, wind.turbulence);
                ImGui::SetClipboardText(buf);
            }
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::End();
}

} // namespace skytri
