#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>
#include <map>
#include <cmath>
#include <vector>
#include <string>
#include <algorithm>
#include <glad/glad.h>
#include <GLFW/glfw3.h>

// Forward declare CapsuleCollider so clothstrip.h doesn't need to include cloth.h.
// The struct is defined in cloth.h — make sure cloth.h is included before clothstrip.h.
struct CapsuleCollider;

// ── ClothStrip ────────────────────────────────────────────────────────────────
// A single procedurally-generated rectangular strip of cloth/hair physics.
// Strips are flat grids of particles anchored at the top row to a bone.
// Multiple strips are managed by ClothStripSystem.
//
// Coordinate convention (strip-local, before bone transform):
//   +X = width (left/right across strip)
//   +Y = up (along strip toward anchor)
//   +Z = out of strip face (normal direction)

struct ClothStrip
{
    // ── Identity ──────────────────────────────────────────────────────────────
    std::string name;       // debug name, e.g. "hair_left_01"

    // ── Bone attachment ───────────────────────────────────────────────────────
    std::string rebbone;    // primary bone — top row anchors here each frame
    std::string secrebone;  // secondary bone — exerts a soft pull on the tip row
                            // (leave empty for free-hanging strip)

    // ── Grid dimensions ───────────────────────────────────────────────────────
    int rows = 6;           // number of particle rows (length of strip)
    int col  = 3;           // number of particle columns (width of strip)

    // ── Shape offsets (applied in bone-local space before anchoring) ──────────
    float vertshift  =  0.0f; // vertical offset from bone origin (along bone Y)
    float frontshift =  0.0f; // forward offset from bone (along bone Z)
    float depthshift =  0.0f; // depth offset (pushes strip in/out along its normal)
    float ashift     =  0.0f; // angular rotation of the strip around the bone Y axis (degrees)

    // ── Shape modifiers ───────────────────────────────────────────────────────
    float acompress  =  1.0f; // compresses particle spacing along strip length (1=none, <1=compressed)
    float xradmult   =  1.0f; // horizontal taper: multiplied per-row, <1 narrows toward tip
    float yradmult   =  1.0f; // vertical spacing scale per-row, >1 spreads rows further apart

    // ── Simulation ────────────────────────────────────────────────────────────
    float windsens   =  1.0f;  // wind sensitivity multiplier (0=ignore wind, 2=twice as sensitive)
    float stiffness  =  0.3f;  // spring stiffness — both stretch AND compress (enables ripple)
    float damping    =  0.97f; // velocity damping per frame
    float gravity    = -9.8f;  // gravity strength (negative = downward)
    float secPull    =  0.05f; // strength of secondary bone pull on tip (0=off, 1=strong)

    // ── Rendering ─────────────────────────────────────────────────────────────
    bool      shadeless = false;
    glm::vec3 color     = glm::vec3(0.1f, 0.08f, 0.06f);

    // ── Runtime state (set by ClothStripSystem, don't set manually) ──────────
    struct Particle {
        glm::vec3 pos;
        glm::vec3 prev;
        bool      pinned = false;
    };

    std::vector<Particle>     particles;
    std::vector<glm::uvec2>   springs;      // index pairs
    std::vector<float>        restLengths;
    std::vector<unsigned int> indices;      // triangle list for rendering

    unsigned int VAO = 0, VBO = 0, EBO = 0;
    bool gpuReady = false;

    // Returns particle index at grid position (r=row, c=col), row 0 = anchored top.
    int pidx(int r, int c) const { return r * col + c; }
};

// ── ClothStripSystem ──────────────────────────────────────────────────────────
// Manages a collection of ClothStrips. Call build() once after adding strips,
// then update() every frame with current bone world positions.
class ClothStripSystem
{
public:
    std::vector<ClothStrip> strips;

    // Add a strip definition and return a reference to it for configuration.
    ClothStrip& add(const std::string& name)
    {
        strips.emplace_back();
        strips.back().name = name;
        return strips.back();
    }

    // Call once after all strips are configured.
    // bonePos: map of bone name -> world-space position
    // boneRot: map of bone name -> world-space rotation quaternion
    void build(const std::map<std::string, glm::vec3>& bonePos,
               const std::map<std::string, glm::quat>& boneRot)
    {
        for (auto& s : strips)
            buildStrip(s, bonePos, boneRot);
    }

    // Call every frame. Pass current bone positions/rotations so anchors track skeleton.
    // colliders is the same capsule list used by the OBJ cape — strips share collision.
    void update(float dt,
                const std::map<std::string, glm::vec3>& bonePos,
                const std::map<std::string, glm::quat>& boneRot,
                float windStrength                          = 0.0f,
                glm::vec3 windDir                           = glm::vec3(0,0,-1),
                float windTurbulence                        = 0.0f,
                const std::vector<CapsuleCollider>& colliders = {})
    {
        for (auto& s : strips)
            updateStrip(s, dt, bonePos, boneRot,
                        windStrength, windDir, windTurbulence, colliders);
    }

    // Draw all strips. Bind your strip shader before calling.
    // The shader receives uColor and uShadeless uniforms per strip.
    void draw(unsigned int shaderID) const
    {
        for (auto& s : strips)
        {
            if (!s.gpuReady || s.indices.empty()) continue;

            glUniform3fv(glGetUniformLocation(shaderID, "uColor"),
                         1, &s.color[0]);
            glUniform1i(glGetUniformLocation(shaderID, "uShadeless"),
                        s.shadeless ? 1 : 0);

            glBindVertexArray(s.VAO);
            glDrawElements(GL_TRIANGLES,
                           (unsigned int)s.indices.size(),
                           GL_UNSIGNED_INT, 0);
            glBindVertexArray(0);
        }
    }

    // Convenience: extract bone world positions and rotations from
    // animator.boneGlobalTransforms combined with the character model matrix.
    // Usage in Source.cpp:
    //   auto [bPos, bRot] = ClothStripSystem::extractBones(animator.boneGlobalTransforms, charModel);
    static std::pair<std::map<std::string, glm::vec3>,
                     std::map<std::string, glm::quat>>
    extractBones(const std::map<std::string, glm::mat4>& globalTransforms,
                 const glm::mat4& charModel)
    {
        std::map<std::string, glm::vec3> pos;
        std::map<std::string, glm::quat> rot;
        for (auto& [name, mat] : globalTransforms)
        {
            glm::mat4 world = charModel * mat;
            pos[name] = glm::vec3(world[3]);

            // Extract rotation from world matrix (strip scale out first)
            glm::vec3 scale;
            scale.x = glm::length(glm::vec3(world[0]));
            scale.y = glm::length(glm::vec3(world[1]));
            scale.z = glm::length(glm::vec3(world[2]));
            glm::mat3 rotMat(
                glm::vec3(world[0]) / scale.x,
                glm::vec3(world[1]) / scale.y,
                glm::vec3(world[2]) / scale.z
            );
            rot[name] = glm::normalize(glm::quat_cast(rotMat));
        }
        return {pos, rot};
    }

private:
    // More iterations = stiffer, more stable. 4 is a good balance.
    static constexpr int SOLVER_ITERS = 4;

    // ── Build ─────────────────────────────────────────────────────────────────
    void buildStrip(ClothStrip& s,
                    const std::map<std::string, glm::vec3>& bonePos,
                    const std::map<std::string, glm::quat>& boneRot)
    {
        s.particles.clear();
        s.springs.clear();
        s.restLengths.clear();
        s.indices.clear();

        const float baseSpacingX = 0.05f;
        const float baseSpacingY = 0.07f;

        // Get anchor bone transform
        glm::vec3 anchorPos = glm::vec3(0.0f);
        glm::quat anchorRot = glm::quat(1,0,0,0);
        if (bonePos.count(s.rebbone)) anchorPos = bonePos.at(s.rebbone);
        if (boneRot.count(s.rebbone)) anchorRot = boneRot.at(s.rebbone);

        // ashift fans the strip around the bone's Y axis
        glm::quat aRotation = anchorRot
            * glm::angleAxis(glm::radians(s.ashift), glm::vec3(0,1,0));
        glm::mat3 boneFrame = glm::mat3_cast(aRotation);

        // Build particle grid — row 0 = anchored top, row rows-1 = free tip
        s.particles.resize(s.rows * s.col);

        for (int r = 0; r < s.rows; r++)
        {
            // xradmult tapers width toward the tip
            float rowXScale  = std::pow(s.xradmult, (float)r);
            // yradmult spreads rows further apart toward the tip
            float rowYOffset = baseSpacingY * s.acompress
                             * std::pow(s.yradmult, (float)r) * (float)r;

            for (int c = 0; c < s.col; c++)
            {
                float localX = ((float)c - (float)(s.col - 1) * 0.5f)
                             * baseSpacingX * rowXScale;
                float localY = -rowYOffset;
                float localZ = s.depthshift;

                glm::vec3 localPos(localX, localY + s.vertshift, localZ + s.frontshift);

                glm::vec3 worldPos = anchorPos
                    + boneFrame[0] * localPos.x
                    + boneFrame[1] * localPos.y
                    + boneFrame[2] * localPos.z;

                auto& p  = s.particles[s.pidx(r, c)];
                p.pos    = worldPos;
                p.prev   = worldPos;
                p.pinned = (r == 0); // only top row pinned to bone
            }
        }

        // Helper to register a spring
        auto addSpring = [&](int a, int b) {
            s.springs.push_back({(unsigned int)a, (unsigned int)b});
            s.restLengths.push_back(
                glm::length(s.particles[a].pos - s.particles[b].pos));
        };

        // Structural springs (horizontal + vertical)
        for (int r = 0; r < s.rows; r++)
        for (int c = 0; c < s.col; c++)
        {
            if (c + 1 < s.col)  addSpring(s.pidx(r, c), s.pidx(r, c+1));
            if (r + 1 < s.rows) addSpring(s.pidx(r, c), s.pidx(r+1, c));
        }

        // Shear springs (diagonals — resist in-plane shearing)
        for (int r = 0; r < s.rows - 1; r++)
        for (int c = 0; c < s.col - 1; c++)
        {
            addSpring(s.pidx(r,   c),   s.pidx(r+1, c+1));
            addSpring(s.pidx(r,   c+1), s.pidx(r+1, c));
        }

        // Bend springs (2 steps apart — resist folding, key for ripple)
        for (int r = 0; r < s.rows - 2; r++)
        for (int c = 0; c < s.col; c++)
            addSpring(s.pidx(r, c), s.pidx(r+2, c));
        for (int r = 0; r < s.rows; r++)
        for (int c = 0; c < s.col - 2; c++)
            addSpring(s.pidx(r, c), s.pidx(r, c+2));

        // Triangle index list — both windings so strip is two-sided
        for (int r = 0; r < s.rows - 1; r++)
        for (int c = 0; c < s.col - 1; c++)
        {
            unsigned int tl = s.pidx(r,   c),   tr = s.pidx(r,   c+1);
            unsigned int bl = s.pidx(r+1, c),   br = s.pidx(r+1, c+1);
            s.indices.push_back(tl); s.indices.push_back(bl); s.indices.push_back(tr);
            s.indices.push_back(tr); s.indices.push_back(bl); s.indices.push_back(br);
            s.indices.push_back(tl); s.indices.push_back(tr); s.indices.push_back(bl);
            s.indices.push_back(tr); s.indices.push_back(br); s.indices.push_back(bl);
        }

        setupGPU(s);
    }

    // ── Update ────────────────────────────────────────────────────────────────
    void updateStrip(ClothStrip& s,
                     float dt,
                     const std::map<std::string, glm::vec3>& bonePos,
                     const std::map<std::string, glm::quat>& boneRot,
                     float windStrength,
                     glm::vec3 windDir,
                     float windTurbulence,
                     const std::vector<CapsuleCollider>& colliders)
    {
        if (s.particles.empty()) return;
        dt = std::min(dt, 0.02f);

        // ── 1. Snap pinned top row to current bone position ───────────────────
        // This is what makes the strip track the skeleton — the top row is
        // forcibly teleported to the bone's current world position every frame,
        // and prev is set equal to pos to kill any accumulated Verlet velocity.
        glm::vec3 anchorPos = glm::vec3(0.0f);
        glm::quat anchorRot = glm::quat(1,0,0,0);
        if (bonePos.count(s.rebbone)) anchorPos = bonePos.at(s.rebbone);
        if (boneRot.count(s.rebbone)) anchorRot = boneRot.at(s.rebbone);

        glm::quat aRotation = anchorRot
            * glm::angleAxis(glm::radians(s.ashift), glm::vec3(0,1,0));
        glm::mat3 boneFrame = glm::mat3_cast(aRotation);

        const float baseSpacingX = 0.05f;
        for (int c = 0; c < s.col; c++)
        {
            float localX = ((float)c - (float)(s.col - 1) * 0.5f) * baseSpacingX;
            glm::vec3 localPos(localX, s.vertshift, s.depthshift + s.frontshift);
            glm::vec3 target = anchorPos
                + boneFrame[0] * localPos.x
                + boneFrame[1] * localPos.y
                + boneFrame[2] * localPos.z;
            auto& p = s.particles[s.pidx(0, c)];
            p.pos   = target;
            p.prev  = target; // zero velocity so no snap on first frame
        }

        // ── 2. Secondary bone — soft pull on tip row ──────────────────────────
        bool hasSec  = !s.secrebone.empty() && bonePos.count(s.secrebone);
        glm::vec3 secPos = hasSec ? bonePos.at(s.secrebone) : glm::vec3(0.0f);

        // ── 3. Verlet integration ─────────────────────────────────────────────
        float turb = windTurbulence > 0.0f
            ? 1.0f + windTurbulence * std::sin((float)glfwGetTime() * 2.3f) * 0.5f
            : 1.0f;
        glm::vec3 windForce = windDir * windStrength * s.windsens * turb;
        glm::vec3 accel     = glm::vec3(0, s.gravity, 0) + windForce;

        for (auto& p : s.particles)
        {
            if (p.pinned) continue;
            glm::vec3 tmp = p.pos;
            // Verlet: pos + (pos - prev) gives implicit velocity, accel*dt² adds acceleration.
            p.pos  = p.pos + (p.pos - p.prev) + accel * dt * dt;
            p.prev = tmp;
        }

        // Soft pull toward secondary bone for the tip row
        if (hasSec && s.secPull > 0.0f)
        {
            for (int c = 0; c < s.col; c++)
            {
                auto& p = s.particles[s.pidx(s.rows - 1, c)];
                if (!p.pinned)
                    p.pos += (secPos - p.pos) * std::min(s.secPull * dt * 60.0f, 1.0f);
            }
        }

        // ── 4. Spring constraint solving ──────────────────────────────────────
        // Bidirectional correction (both stretch AND compression) is what enables
        // rippling — the strip can push back against compression, creating waves.
        // The original one-directional (stretch-only) version caused the strip to
        // droop flatly with no secondary motion.
        for (int iter = 0; iter < SOLVER_ITERS; iter++)
        {
            for (int i = 0; i < (int)s.springs.size(); i++)
            {
                unsigned int ai = s.springs[i][0];
                unsigned int bi = s.springs[i][1];
                auto& pa = s.particles[ai];
                auto& pb = s.particles[bi];

                glm::vec3 d    = pb.pos - pa.pos;
                float     dist = glm::length(d);
                if (dist < 1e-6f) continue;

                float stretch = dist - s.restLengths[i];
                // Correct both directions — positive stretch pulls together,
                // negative stretch (compression) pushes apart. This is the
                // key difference from the old stretch-only solver.
                glm::vec3 corr = d * (stretch / dist * s.stiffness * 0.5f);
                if (!pa.pinned) pa.pos += corr;
                if (!pb.pinned) pb.pos -= corr;
            }
        }

        // ── 5. Capsule collision ──────────────────────────────────────────────
        // Strips are in world space so collision is direct — no model matrix
        // transform needed unlike the OBJ cape which lives in local OBJ space.
        for (auto& p : s.particles)
        {
            if (p.pinned) continue;
            for (auto& c : colliders)
            {
                // Find closest point on capsule segment a→b to this particle
                glm::vec3 ab   = c.b - c.a;
                float     len2 = glm::dot(ab, ab);
                float     t    = len2 > 0.0f
                                 ? glm::clamp(glm::dot(p.pos - c.a, ab) / len2, 0.0f, 1.0f)
                                 : 0.0f;
                glm::vec3 closest = c.a + t * ab;

                glm::vec3 d    = p.pos - closest;
                float     dist = glm::length(d);

                if (dist < c.radius && dist > 0.0f)
                {
                    // Push particle to capsule surface
                    glm::vec3 normal = d / dist;
                    p.pos = closest + normal * c.radius;

                    // Cancel implicit Verlet velocity into the surface so the
                    // particle slides along the collider rather than bouncing.
                    glm::vec3 vel = p.pos - p.prev;
                    float     vd  = glm::dot(vel, normal);
                    if (vd < 0.0f) p.prev += normal * vd;
                }
            }
        }

        // ── 6. Damping ────────────────────────────────────────────────────────
        for (auto& p : s.particles)
        {
            if (p.pinned) continue;
            glm::vec3 vel = p.pos - p.prev;
            p.prev = p.pos - vel * s.damping;
        }

        // ── 7. Upload positions to GPU ────────────────────────────────────────
        if (!s.gpuReady) return;
        std::vector<glm::vec3> posBuf(s.particles.size());
        for (size_t i = 0; i < s.particles.size(); i++)
            posBuf[i] = s.particles[i].pos;
        glBindBuffer(GL_ARRAY_BUFFER, s.VBO);
        glBufferSubData(GL_ARRAY_BUFFER, 0,
                        posBuf.size() * sizeof(glm::vec3), posBuf.data());
    }

    // ── GPU setup ─────────────────────────────────────────────────────────────
    void setupGPU(ClothStrip& s)
    {
        if (s.VAO)
        {
            glDeleteVertexArrays(1, &s.VAO);
            glDeleteBuffers(1, &s.VBO);
            glDeleteBuffers(1, &s.EBO);
        }

        glGenVertexArrays(1, &s.VAO);
        glGenBuffers(1, &s.VBO);
        glGenBuffers(1, &s.EBO);
        glBindVertexArray(s.VAO);

        glBindBuffer(GL_ARRAY_BUFFER, s.VBO);
        glBufferData(GL_ARRAY_BUFFER,
                     s.particles.size() * sizeof(glm::vec3),
                     nullptr, GL_DYNAMIC_DRAW);

        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s.EBO);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                     s.indices.size() * sizeof(unsigned int),
                     s.indices.data(), GL_STATIC_DRAW);

        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), (void*)0);

        glBindVertexArray(0);
        s.gpuReady = true;

        // Upload initial rest positions
        std::vector<glm::vec3> posBuf(s.particles.size());
        for (size_t i = 0; i < s.particles.size(); i++)
            posBuf[i] = s.particles[i].pos;
        glBindBuffer(GL_ARRAY_BUFFER, s.VBO);
        glBufferSubData(GL_ARRAY_BUFFER, 0,
                        posBuf.size() * sizeof(glm::vec3), posBuf.data());
    }
};