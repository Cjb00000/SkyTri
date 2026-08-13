#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aTexCoords;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in vec3 aBitangent;
layout(location = 5) in ivec4 aBoneIDs;
layout(location = 6) in vec4  aWeights;

out vec2 TexCoords;

uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;
uniform mat4 boneMatrices[100];

void main()
{
    mat4 skin =
        aWeights.x * boneMatrices[aBoneIDs.x] +
        aWeights.y * boneMatrices[aBoneIDs.y] +
        aWeights.z * boneMatrices[aBoneIDs.z] +
        aWeights.w * boneMatrices[aBoneIDs.w];

    // Fall back to identity if this vertex has no bone weights
    if (dot(aWeights, vec4(1.0)) < 0.001)
        skin = mat4(1.0);

    TexCoords   = aTexCoords;
    gl_Position = projection * view * model * skin * vec4(aPos, 1.0);
}