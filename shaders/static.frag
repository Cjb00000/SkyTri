#version 330 core

out vec4 FragColor;

in vec3 FragPos;
in vec3 Normal;
in vec2 TexCoords;

uniform sampler2D texture_diffuse1;

uniform vec3 lightPos;
uniform vec3 viewPos;

void main()
{
    vec4 texColor = texture(texture_diffuse1, TexCoords);

    // IMPORTANT: cut out transparent pixels (tree leaves, grass, etc.)
    if (texColor.a < 0.1)
        discard;

    vec3 albedo = texColor.rgb;

    vec3 norm = normalize(Normal);
    vec3 lightDir = normalize(lightPos - FragPos);

    float diff = max(dot(norm, lightDir), 0.0);

    vec3 ambient = 0.25 * albedo;
    vec3 diffuse = diff * albedo;

    FragColor = vec4(ambient + diffuse, 1.0);
}