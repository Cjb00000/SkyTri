#version 330 core

out vec4 FragColor;
in vec2 TexCoords;

uniform sampler2D colorTex;

// --- Kuwahara (unchanged core) ---
vec3 kuwahara(sampler2D tex, vec2 uv, vec2 texel)
{
    const int r = 6;

    vec3 mean[4];
    vec3 var[4];

    for (int i = 0; i < 4; i++)
    {
        mean[i] = vec3(0.0);
        var[i]  = vec3(0.0);
    }

    for (int region = 0; region < 4; region++)
    {
        vec2 start;

        if (region == 0) start = vec2(-r, -r);
        if (region == 1) start = vec2( 0, -r);
        if (region == 2) start = vec2(-r,  0);
        if (region == 3) start = vec2( 0,  0);

        float count = 0.0;

        for (int y = 0; y <= r; y++)
        for (int x = 0; x <= r; x++)
        {
            vec3 c = texture(tex, uv + (start + vec2(x, y)) * texel).rgb;

            mean[region] += c;
            var[region]  += c * c;
            count += 1.0;
        }

        mean[region] /= count;
        var[region] = abs(var[region] / count - mean[region] * mean[region]);
    }

    float bestVar = 1e20;
    vec3 result = vec3(0.0);

    for (int i = 0; i < 4; i++)
    {
        float v = var[i].r + var[i].g + var[i].b;

        if (v < bestVar)
        {
            bestVar = v;
            result = mean[i];
        }
    }

    return result;
}

// --- tiny cross-edge blur (KEY FIX for silhouettes) ---
vec3 edgeBlend(sampler2D tex, vec2 uv, vec2 texel)
{
    vec3 c =
        texture(tex, uv).rgb * 0.40 +
        texture(tex, uv + texel * vec2( 1, 0)).rgb * 0.15 +
        texture(tex, uv + texel * vec2(-1, 0)).rgb * 0.15 +
        texture(tex, uv + texel * vec2( 0, 1)).rgb * 0.15 +
        texture(tex, uv + texel * vec2( 0,-1)).rgb * 0.15;

    return c;
}

void main()
{
    vec2 texel = 1.0 / vec2(textureSize(colorTex, 0));

    // 1. main painterly pass
    vec3 kuw = kuwahara(colorTex, TexCoords, texel);

    // 2. very subtle edge bleed (fixes sharp cutout look)
    vec3 blur = edgeBlend(colorTex, TexCoords, texel);

    // 3. blend (keep Kuwahara dominant)
    vec3 color = mix(kuw, blur, 0.20);

    FragColor = vec4(color, 1.0);
}