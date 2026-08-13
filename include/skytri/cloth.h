#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <vector>
#include <set>
#include <string>
#include <map>
#include <algorithm>
#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>

// Each vertex of the cape obj becomes one of these particles.
struct ClothParticle {
    glm::vec3   position;      // current position (world space)
    glm::vec3   prevPosition;  // previous frame position — used to calculate velocity
    glm::vec3   restPosition;  // where it started (pin system reads this)
    bool        pinned     = false; // if true, this particle is fixed or bone-driven
    bool        hasBonePin = false; // if true, follows boneName each frame rather than freezing
    std::string boneName   = "";    // which mixamo bone this particle follows (set from vertex color)
    std::string pinColor   = "";    // "collar", "left_shoulder" etc — the color region name
};

// Connects two particles.
struct Spring {
    int   a, b;          // indices of the two particles this spring connects
    float restLength;    // how long the spring wants to be
    bool  isBend = false;// if true, this is a bend spring (connects particles 2 apart)
};

// Represents a capsule-shaped collider.
struct CapsuleCollider {
    glm::vec3 a;        // top endpoint (world space)
    glm::vec3 b;        // bottom endpoint (world space)
    float     radius;
    char      name[32];
};

// Wind direction and strength.
struct WindField {
    glm::vec3 direction  = glm::vec3(0.1f, 0.0f, -1.0f);
    float     strength   = 1.0f;
    float     turbulence = 4.0f;
};

// ── Mixamo vertex color → bone name table ─────────────────────────────────────
// Paint cloth attachment regions in Blender vertex paint mode using these colors.
// Everything black (unpainted) simulates freely.
// Add more entries here if you need more attachment points.
//
//  Color          RGB          Bone
//  ─────────────────────────────────────────────────────────
//  Red            (1,0,0)   →  mixamorig:Spine2        (upper back)
//  Green          (0,1,0)   →  mixamorig:LeftShoulder
//  Blue           (0,0,1)   →  mixamorig:RightShoulder
//  Yellow         (1,1,0)   →  mixamorig:Neck
//  Cyan           (0,1,1)   →  mixamorig:LeftArm        (sleeve top)
//  Magenta        (1,0,1)   →  mixamorig:RightArm       (sleeve top)
//  White          (1,1,1)   →  rigid freeze (no bone, world-space pin)
//  Black          (0,0,0)   →  free simulation (no pin)
//
static const std::string clothColorToBone(float r, float g, float b)
{
    auto near = [](float v){ return v > 0.6f; };
    auto off  = [](float v){ return v < 0.4f; };

    if (near(r) && off(g)  && off(b))  return "mixamorig:Spine2";
    if (off(r)  && near(g) && off(b))  return "mixamorig:LeftShoulder";
    if (off(r)  && off(g)  && near(b)) return "mixamorig:RightShoulder";
    if (near(r) && near(g) && off(b))  return "mixamorig:Neck";
    if (off(r)  && near(g) && near(b)) return "mixamorig:LeftArm";
    if (near(r) && off(g)  && near(b)) return "mixamorig:RightArm";
    if (near(r) && near(g) && near(b)) return "__rigid__"; // white = world-space freeze
    return ""; // black = free
}


class Cloth {
public:
    int width  = 0;
    int height = 0;

    std::vector<ClothParticle>  particles;
    std::vector<Spring>         springs;
    std::vector<unsigned int>   indices;
    std::vector<glm::vec3>      positionBuffer;

    unsigned int VAO, VBO, EBO;

    float damping         = 0.995f;
    float stretchLimit    = 1.1f;
    float inertiaScale    = 3.0f;
    float structStiffness = 0.5f;
    float bendStiffness   = 0.005f;
    glm::vec3 gravity     = glm::vec3(0.0f, -9.8f, 0.0f);
    int       substeps    = 4;

    static constexpr int SOLVER_ITERS = 3;

    // Returns a fully constructed Cloth object loaded from an OBJ file.
    //
    // PIN SYSTEM — vertex colors control which particles are pinned and to what:
    //   Paint attachment rows/regions in Blender Vertex Paint mode using the
    //   color table defined in clothColorToBone() above.
    //   Unpainted (black) vertices simulate freely.
    //   If the mesh has NO vertex colors at all, falls back to Y-height pinning
    //   using pinYTolerance (preserves the old cape behaviour).
    static Cloth loadFromOBJ(const std::string& path,
                             float pinYTolerance = 0.01f)
    {
        Cloth cloth;

        Assimp::Importer imp;
        const aiScene* scene = imp.ReadFile(path,
            aiProcess_Triangulate |
            aiProcess_JoinIdenticalVertices); // JoinIdenticalVertices avoids duplicate verts that break the spring system

        if (!scene || !scene->mRootNode || scene->mNumMeshes == 0) {
            printf("Cloth::loadFromOBJ — failed: %s\n", imp.GetErrorString());
            return cloth;
        }

        bool hasVertexColors = false;

        // Every vertex in the OBJ becomes a ClothParticle.
        for (unsigned int mi = 0; mi < scene->mNumMeshes; mi++)
        {
            aiMesh* m    = scene->mMeshes[mi];
            int     base = (int)cloth.particles.size();

            bool meshHasColors = m->HasVertexColors(0);
            if (meshHasColors) hasVertexColors = true;

            for (unsigned int i = 0; i < m->mNumVertices; i++)
            {
                ClothParticle p;
                p.position     = glm::vec3(m->mVertices[i].x,
                                           m->mVertices[i].y,
                                           m->mVertices[i].z);
                p.prevPosition = p.position;
                p.restPosition = p.position;
                p.pinned       = false;
                p.hasBonePin   = false;
                p.boneName     = "";
                p.pinColor     = "";

                if (meshHasColors)
                {
                    float r = m->mColors[0][i].r;
                    float g = m->mColors[0][i].g;
                    float b = m->mColors[0][i].b;

                    std::string bone = clothColorToBone(r, g, b);

                    if (bone == "__rigid__")
                    {
                        // White = world-space freeze, no bone
                        p.pinned     = true;
                        p.hasBonePin = false;
                    }
                    else if (!bone.empty())
                    {
                        // Colored = bone-driven pin
                        p.pinned     = true;
                        p.hasBonePin = true;
                        p.boneName   = bone;
                    }
                    // black / empty = free particle, no pin
                }

                cloth.particles.push_back(p);
            }

            // Every triangle becomes 3 indices for rendering.
            for (unsigned int i = 0; i < m->mNumFaces; i++)
            {
                aiFace& f = m->mFaces[i];
                if (f.mNumIndices != 3) continue;
                cloth.indices.push_back(base + f.mIndices[0]);
                cloth.indices.push_back(base + f.mIndices[1]);
                cloth.indices.push_back(base + f.mIndices[2]);
            }
        }

        if (cloth.particles.empty()) return cloth;

        // Fallback: if the mesh has no vertex colors, pin the top row by Y height.
        // This preserves the original behaviour for meshes without vertex paint.
        if (!hasVertexColors)
        {
            printf("Cloth::loadFromOBJ — no vertex colors, falling back to Y-height pinning.\n");
            printf("  To use bone pins, paint attachment regions in Blender vertex paint mode.\n");
            float maxY = -1e9f;
            for (auto& p : cloth.particles)
                maxY = std::max(maxY, p.restPosition.y);
            for (auto& p : cloth.particles)
                if (p.restPosition.y >= maxY - pinYTolerance)
                    p.pinned = true;
        }

        // Build springs from triangle edge set.
        std::set<std::pair<int,int>> edgeSet;
        for (size_t i = 0; i < cloth.indices.size(); i += 3)
        {
            int a = cloth.indices[i], b = cloth.indices[i+1], c = cloth.indices[i+2];
            auto addEdge = [&](int x, int y) {
                edgeSet.insert({std::min(x,y), std::max(x,y)});
            };
            addEdge(a, b); addEdge(b, c); addEdge(a, c);
        }

        // Structural springs — every triangle edge.
        for (auto& [a, b] : edgeSet)
        {
            Spring s;
            s.a = a; s.b = b;
            s.restLength = glm::length(
                cloth.particles[a].position - cloth.particles[b].position);
            cloth.springs.push_back(s);
        }

        // Adjacency list for bend spring construction.
        std::vector<std::vector<int>> adj(cloth.particles.size());
        for (auto& [a, b] : edgeSet) {
            adj[a].push_back(b);
            adj[b].push_back(a);
        }

        // Bend springs (2 steps apart) — resist folding, create ripple.
        //             [B]  <-- 2 steps up
        //              :
        //             [ ]  <-- (neighbor)
        //              :
        // [B]. .[ ]. .(X). .[ ]. .[B]
        //              :
        //             [ ]  <-- (neighbor)
        //              :
        //             [B]  <-- 2 steps down
        std::set<std::pair<int,int>> bendSet;
        for (int i = 0; i < (int)cloth.particles.size(); i++)
        for (int nb  : adj[i])
        for (int nb2 : adj[nb])
        {
            if (nb2 == i) continue;
            auto key = std::make_pair(std::min(i,nb2), std::max(i,nb2));
            if (edgeSet.count(key) == 0 && bendSet.count(key) == 0)
            {
                bendSet.insert(key);
                Spring s;
                s.a = i; s.b = nb2;
                s.isBend = true;
                s.restLength = glm::length(
                    cloth.particles[i].position - cloth.particles[nb2].position);
                cloth.springs.push_back(s);
            }
        }

        cloth.positionBuffer.resize(cloth.particles.size());
        cloth.setupBuffers();
        return cloth;
    }

    // Grid-based cloth constructor (not currently used, loadFromOBJ is the main path).
    Cloth(int w, int h, float spacing, bool pinTop = true)
        : width(w), height(h)
    {
        for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            ClothParticle p;
            p.position     = glm::vec3(x*spacing, -y*spacing, 0.0f);
            p.prevPosition = p.position;
            p.restPosition = p.position;
            p.pinned       = pinTop && (y == 0);
            p.hasBonePin   = false;
            particles.push_back(p);
        }
        positionBuffer.resize(particles.size());

        for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            if (x+1 < w) addSpring(idx(x,y), idx(x+1,y));
            if (y+1 < h) addSpring(idx(x,y), idx(x,y+1));
        }
        for (int y = 0; y < h-1; y++)
        for (int x = 0; x < w-1; x++)
        {
            addSpring(idx(x,y), idx(x+1,y+1));
            addSpring(idx(x+1,y), idx(x,y+1));
        }
        for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            if (x+2 < w) addSpring(idx(x,y), idx(x+2,y));
            if (y+2 < h) addSpring(idx(x,y), idx(x,y+2));
        }
        for (int y = 0; y < h-1; y++)
        for (int x = 0; x < w-1; x++)
        {
            indices.push_back(idx(x,  y));   indices.push_back(idx(x+1,y));
            indices.push_back(idx(x,  y+1)); indices.push_back(idx(x+1,y));
            indices.push_back(idx(x+1,y+1)); indices.push_back(idx(x,  y+1));
        }
        setupBuffers();
    }

    // Pins particles near a world point to a specific bone.
    // Use at load time with T-pose bone positions for proximity-based pinning
    // (alternative to vertex color pinning for simple single-attachment garments).
    void pinToBone(const std::string& boneName,
                   glm::vec3 boneWorldPos,
                   float radius,
                   const glm::mat4& modelMatrix)
    {
        glm::mat4 invModel   = glm::inverse(modelMatrix);
        glm::vec3 localPoint = glm::vec3(invModel * glm::vec4(boneWorldPos, 1.0f));
        for (auto& p : particles)
        {
            if (glm::length(p.restPosition - localPoint) < radius)
            {
                p.pinned     = true;
                p.hasBonePin = true;
                p.boneName   = boneName;
            }
        }
    }

    // Called every frame.
    // boneWorldPositions: map of bone name → world-space position, used to drive
    // bone-pinned particles. Build this from animator.boneGlobalTransforms each frame.
    void update(float dt,
                const WindField& wind,
                const std::vector<CapsuleCollider>& colliders,
                const glm::mat4& modelMatrix,
                glm::vec3 characterWorldPos = glm::vec3(0.0f),
                const std::map<std::string, glm::vec3>& boneWorldPositions = {})
    {
        // More wind = more substeps to prevent tunnelling through colliders.
        substeps = std::min(4 + (int)(wind.strength * 2.0f), 12);

        // Compute world-space character velocity for inertia.
        glm::vec3 charVelocityWorld = (characterWorldPos - prevCharacterPos) / dt;
        prevCharacterPos = characterWorldPos;

        glm::mat4 invModel = glm::inverse(modelMatrix);

        // Transform character velocity and wind into cloth local space.
        glm::vec3 charVelocityLocal = glm::vec3(invModel * glm::vec4(charVelocityWorld, 0.0f));
        WindField localWind = wind;
        localWind.direction = glm::vec3(invModel * glm::vec4(wind.direction, 0.0f));

        // ── Drive bone-pinned particles to their bone's current world position ──
        // This is what makes the cloth follow the skeleton.
        // Painted red vertices follow Spine2, green follows LeftShoulder, etc.
        // Setting prevPosition = position kills Verlet velocity so there's no snap.
        for (auto& p : particles)
        {
            if (!p.pinned || !p.hasBonePin) continue;

            auto it = boneWorldPositions.find(p.boneName);
            if (it == boneWorldPositions.end()) continue;

            // Convert bone world pos into cloth local space
            glm::vec3 localTarget = glm::vec3(invModel * glm::vec4(it->second, 1.0f));
            p.position     = localTarget;
            p.prevPosition = localTarget;
        }

        float subDt = dt / substeps;

        for (int s = 0; s < substeps; s++)
        {
            applyForces(subDt, localWind, charVelocityLocal);
            satisfyConstraints();
            stretchLimitPass();
            resolveCollisions(colliders, modelMatrix, invModel);
        }

        // Damping once per frame on the implicit Verlet velocity.
        for (auto& p : particles)
        {
            if (p.pinned) continue;
            glm::vec3 vel = p.position - p.prevPosition;
            p.prevPosition = p.position - vel * damping;
        }

        uploadToGPU();
    }

    void draw()
    {
        glBindVertexArray(VAO);
        glDrawElements(GL_TRIANGLES, (unsigned int)indices.size(),
                       GL_UNSIGNED_INT, 0);
        glBindVertexArray(0);
    }

    // Repin by Y height — kept as a debug/fallback tool.
    // For vertex color pinned meshes, use Blender vertex paint instead.
    void repinByHeight(float pinYTolerance)
    {
        float maxY = -1e9f;
        for (auto& p : particles)
            maxY = std::max(maxY, p.restPosition.y);
        for (auto& p : particles) {
            p.pinned     = (p.restPosition.y >= maxY - pinYTolerance);
            p.hasBonePin = false;
            p.boneName   = "";
        }
    }

    // Returns a count of pinned particles per bone — useful for ImGui debug display.
    std::map<std::string, int> getPinCounts() const
    {
        std::map<std::string, int> counts;
        for (auto& p : particles)
        {
            if (!p.pinned) continue;
            std::string key = p.hasBonePin ? p.boneName : "__rigid__";
            counts[key]++;
        }
        return counts;
    }

private:
    glm::vec3 prevCharacterPos = glm::vec3(0.0f);

    int idx(int x, int y) { return y * width + x; }

    void addSpring(int a, int b)
    {
        Spring s;
        s.a = a; s.b = b;
        s.restLength = glm::length(particles[a].position - particles[b].position);
        springs.push_back(s);
    }

    // Adds wind force to each triangle based on its face normal relative to wind.
    // Directly facing wind = full force, parallel to wind = zero force.
    void applyWindToTriangle(int i0, int i1, int i2,
                             float dt, const WindField& wind)
    {
        ClothParticle& p0 = particles[i0];
        ClothParticle& p1 = particles[i1];
        ClothParticle& p2 = particles[i2];

        glm::vec3 e1 = p1.position - p0.position;
        glm::vec3 e2 = p2.position - p0.position;
        glm::vec3 n  = glm::normalize(glm::cross(e1, e2));

        float turb = 1.0f + wind.turbulence *
            sin(glfwGetTime()*2.3f + p0.position.x*3.7f) *
            cos(glfwGetTime()*1.7f + p0.position.y*2.9f);

        glm::vec3 wf = wind.direction * wind.strength * turb;
        float     wd = glm::dot(n, glm::normalize(wf));
        // Verlet: force adds as accel*dt², divide by 3 to share across triangle verts
        glm::vec3 f = n * wd * glm::length(wf) * dt * dt / 3.0f;

        if (!p0.pinned) p0.position += f;
        if (!p1.pinned) p1.position += f;
        if (!p2.pinned) p2.position += f;
    }

    void applyForces(float dt, const WindField& wind, glm::vec3 charVelocityLocal)
    {
        // Inertia: negate character velocity in cloth local space so the cloth
        // billows backward when the character moves forward.
        glm::vec3 inertia = -charVelocityLocal * inertiaScale;
        glm::vec3 accel   = gravity + inertia;

        for (auto& p : particles)
        {
            if (p.pinned) continue;
            glm::vec3 temp = p.position;
            // Verlet integration: pos + implicit_velocity + accel*dt²
            p.position     = p.position
                           + (p.position - p.prevPosition)
                           + accel * dt * dt;
            p.prevPosition = temp;
        }

        // Wind adds per-triangle after Verlet step
        for (size_t i = 0; i + 2 < indices.size(); i += 3)
            applyWindToTriangle(indices[i], indices[i+1], indices[i+2], dt, wind);
    }

    // Jakobsen spring constraint projection.
    // Structural springs: correct stretch only, NO compression correction so cloth folds freely.
    // Bend springs: correct both ways but weakly — resists sharp creasing, enables ripple.
    void satisfyConstraints()
    {
        for (int iter = 0; iter < SOLVER_ITERS; iter++)
        for (auto& s : springs)
        {
            ClothParticle& a = particles[s.a];
            ClothParticle& b = particles[s.b];
            glm::vec3 d  = b.position - a.position;
            float dist   = glm::length(d);
            if (dist == 0.0f) continue;
            float stretch = dist - s.restLength;

            if (s.isBend)
            {
                // Bend: weak correction both ways — creates ripple without rigidity
                float corr = stretch / dist * bendStiffness;
                glm::vec3 mv = d * corr;
                if (!a.pinned) a.position += mv;
                if (!b.pinned) b.position -= mv;
            }
            else
            {
                // Structural: only correct stretch, NOT compression
                // This allows the cloth to fold and drape naturally
                if (stretch > 0.0f)
                {
                    float corr   = stretch / dist * structStiffness;
                    glm::vec3 mv = d * corr;
                    if (!a.pinned) a.position += mv;
                    if (!b.pinned) b.position -= mv;
                }
            }
        }
    }

    // Hard-clamps any spring stretched beyond stretchLimit.
    // Prevents extreme stretching from gravity/fast movement without making the sim stiff.
    void stretchLimitPass()
    {
        for (auto& s : springs)
        {
            if (s.isBend) continue;
            ClothParticle& a = particles[s.a];
            ClothParticle& b = particles[s.b];
            glm::vec3 d  = b.position - a.position;
            float dist   = glm::length(d);
            float maxLen = s.restLength * stretchLimit;
            if (dist > maxLen && dist > 0.0f)
            {
                float corr   = (dist - maxLen) / dist * 0.5f;
                glm::vec3 mv = d * corr;
                if (!a.pinned) a.position += mv;
                if (!b.pinned) b.position -= mv;
            }
        }
    }

    // PBD capsule collision — directly moves particles to capsule surface.
    // More stable than force-based and prevents tunnelling at high speeds.
    void resolveCollisions(const std::vector<CapsuleCollider>& colliders,
                           const glm::mat4& modelMatrix,
                           const glm::mat4& invModel)
    {
        for (auto& p : particles)
        {
            if (p.pinned) continue;

            glm::vec3 worldPos = glm::vec3(modelMatrix * glm::vec4(p.position, 1.0f));

            for (auto& c : colliders)
            {
                glm::vec3 ab   = c.b - c.a;
                float     len2 = glm::dot(ab, ab);
                float     t    = len2 > 0.0f
                                 ? glm::clamp(glm::dot(worldPos - c.a, ab) / len2, 0.0f, 1.0f)
                                 : 0.0f;
                glm::vec3 closest = c.a + t * ab;
                glm::vec3 d       = worldPos - closest;
                float     dist    = glm::length(d);

                if (dist < c.radius && dist > 0.0f)
                {
                    glm::vec3 worldNormal = d / dist;
                    glm::vec3 newWorldPos = closest + worldNormal * c.radius;
                    p.position = glm::vec3(invModel * glm::vec4(newWorldPos, 1.0f));

                    // Cancel implicit velocity into the surface — allows sliding
                    glm::vec3 localNormal = glm::normalize(
                        glm::vec3(glm::transpose(modelMatrix) * glm::vec4(worldNormal, 0.0f)));
                    glm::vec3 implicitVel = p.position - p.prevPosition;
                    float vd = glm::dot(implicitVel, localNormal);
                    if (vd < 0.0f) p.prevPosition += localNormal * vd;
                }
            }
        }
    }

    void setupBuffers()
    {
        glGenVertexArrays(1, &VAO);
        glGenBuffers(1, &VBO);
        glGenBuffers(1, &EBO);
        glBindVertexArray(VAO);
        glBindBuffer(GL_ARRAY_BUFFER, VBO);
        glBufferData(GL_ARRAY_BUFFER,
                     particles.size() * sizeof(glm::vec3),
                     nullptr, GL_DYNAMIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, EBO);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                     indices.size() * sizeof(unsigned int),
                     indices.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE,
                              sizeof(glm::vec3), (void*)0);
        glBindVertexArray(0);
        uploadToGPU();
    }

    void uploadToGPU()
    {
        for (size_t i = 0; i < particles.size(); i++)
            positionBuffer[i] = particles[i].position;
        glBindBuffer(GL_ARRAY_BUFFER, VBO);
        glBufferSubData(GL_ARRAY_BUFFER, 0,
                        positionBuffer.size() * sizeof(glm::vec3),
                        positionBuffer.data());
    }

    Cloth() {}
};

// ── DebugCapsule ──────────────────────────────────────────────────────────────
struct DebugCapsule {
    unsigned int VAO, VBO, EBO;
    int indexCount;

    DebugCapsule(int stacks = 8, int slices = 16)
    {
        std::vector<glm::vec3>    verts;
        std::vector<unsigned int> idx;

        // Top hemisphere
        for (int i = 0; i <= stacks; i++)
        {
            float phi = glm::half_pi<float>() * (float)i / stacks;
            for (int j = 0; j <= slices; j++)
            {
                float theta = 2.f * glm::pi<float>() * j / slices;
                verts.push_back(glm::vec3(
                    sin(phi)*cos(theta), cos(phi)+0.5f, sin(phi)*sin(theta)));
            }
        }

        // Bottom hemisphere
        for (int i = 0; i <= stacks; i++)
        {
            float phi = glm::half_pi<float>() + glm::half_pi<float>()*(float)i/stacks;
            for (int j = 0; j <= slices; j++)
            {
                float theta = 2.f * glm::pi<float>() * j / slices;
                verts.push_back(glm::vec3(
                    sin(phi)*cos(theta), cos(phi)-0.5f, sin(phi)*sin(theta)));
            }
        }

        // Cylinder rings
        int cylBase = (int)verts.size();
        for (int ring = 0; ring <= 1; ring++)
        {
            float y = ring == 0 ? 0.5f : -0.5f;
            for (int j = 0; j <= slices; j++)
            {
                float theta = 2.f * glm::pi<float>() * j / slices;
                verts.push_back(glm::vec3(cos(theta), y, sin(theta)));
            }
        }

        int totalRows = (stacks+1)*2;
        for (int i = 0; i < totalRows-1; i++)
        for (int j = 0; j < slices; j++)
        {
            int a = i*(slices+1)+j, b = a+slices+1;
            idx.push_back(a); idx.push_back(b);
            idx.push_back(a); idx.push_back(a+1);
        }
        for (int j = 0; j <= slices; j++)
        {
            idx.push_back(cylBase+j);
            idx.push_back(cylBase+(slices+1)+j);
        }

        indexCount = (int)idx.size();

        glGenVertexArrays(1, &VAO);
        glGenBuffers(1, &VBO);
        glGenBuffers(1, &EBO);
        glBindVertexArray(VAO);
        glBindBuffer(GL_ARRAY_BUFFER, VBO);
        glBufferData(GL_ARRAY_BUFFER, verts.size()*sizeof(glm::vec3), verts.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, EBO);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, idx.size()*sizeof(unsigned int), idx.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), (void*)0);
        glBindVertexArray(0);
    }

    static glm::mat4 makeMatrix(const CapsuleCollider& c)
    {
        glm::vec3 center = (c.a + c.b) * 0.5f;
        float     segLen = glm::length(c.b - c.a);
        glm::vec3 dir    = segLen > 0.0001f
                           ? glm::normalize(c.b - c.a)
                           : glm::vec3(0.f, 1.f, 0.f);
        glm::vec3 up(0.f, 1.f, 0.f);
        glm::mat4 rot(1.f);
        if (glm::abs(glm::dot(dir, up)) < 0.9999f)
        {
            glm::vec3 axis  = glm::normalize(glm::cross(up, dir));
            float     angle = acos(glm::clamp(glm::dot(up, dir), -1.f, 1.f));
            rot = glm::rotate(glm::mat4(1.f), angle, axis);
        }
        glm::mat4 m = glm::translate(glm::mat4(1.f), center) * rot;
        return glm::scale(m, glm::vec3(c.radius, segLen*0.5f+c.radius, c.radius));
    }

    void draw()
    {
        glBindVertexArray(VAO);
        glDrawElements(GL_LINES, indexCount, GL_UNSIGNED_INT, 0);
        glBindVertexArray(0);
    }
};