#version 460

#extension GL_EXT_nonuniform_qualifier : require

layout(set = 0, binding = 2) uniform sampler2D textures[512];
layout(set = 0, binding = 3) uniform sampler2D irradiance;
layout(set = 0, binding = 4) uniform sampler2D irradianceDirX;
layout(set = 0, binding = 5) uniform sampler2D irradianceDirY;
layout(set = 0, binding = 0) uniform UniformBufferObject
{
    mat4 viewProj;
    vec4 lighting; // enabled, ambient, intensity, coverage scale
    vec4 viewport; // width, height, lighting capture UV offset
} ubo;

layout(location = 0) in VS_OUT
{
   vec4 fColor;
   vec2 fTexCoord;
   vec2 fMaskCoord;
   flat vec4 fAtlasCell;
   flat float fIsAtlas;

   flat int fDiffSampl;
   flat int fExtraSampl;
   flat int fNormalSampl;
   flat vec2 fScreenTangent;
   flat vec2 fScreenBitangent;
   flat vec4 fEmissionOpacity;
   flat float fReceivesLight;
}
fs_in;

layout(location = 0) out vec4 outColor;

// Highlight-preserving filmic shoulder (Khronos PBR Neutral shoulder):
// preserves low/midtones 1:1 while smoothly compressing and desaturating HDR peaks.
vec3 toneMapFilmic(vec3 color)
{
    color = max(color, vec3(0.0));
    const float startCompression = 0.8;
    const float desaturation = 0.15;
    float peak = max(color.r, max(color.g, color.b));
    if (peak <= startCompression)
        return color;
    const float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / (peak + d - startCompression);
    color *= newPeak / peak;
    float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
    return mix(color, vec3(newPeak), g);
}

void
main(void)
{
    vec2 duvdx = dFdx(fs_in.fTexCoord);
    vec2 duvdy = dFdy(fs_in.fTexCoord);
    vec2 uv = fs_in.fTexCoord;
    if (fs_in.fIsAtlas > 0.5)
    {
        vec2 texSize = vec2(textureSize(textures[nonuniformEXT(fs_in.fDiffSampl)], 0));
        vec2 halfTexel = 0.5 / max(texSize, vec2(1.0));
        uv = clamp(uv, fs_in.fAtlasCell.xy + halfTexel, fs_in.fAtlasCell.zw - halfTexel);
    }
    vec4 base = textureGrad(textures[nonuniformEXT(fs_in.fDiffSampl)], uv, duvdx, duvdy);
    outColor = fs_in.fColor * base;
    if (fs_in.fExtraSampl > 0)
    {
        outColor *= texture(textures[nonuniformEXT(fs_in.fExtraSampl - 1)], fs_in.fMaskCoord);
    }
    if (outColor.a <= 0.001)
        discard;
    if (ubo.lighting.x > 0.5)
    {
        vec3 illumination = vec3(1.0);
        if (fs_in.fReceivesLight > 0.5)
        {
            // The visible viewport occupies the center of the expanded lighting capture.
            vec2 lightUV = (gl_FragCoord.xy / ubo.viewport.xy - 0.5) /
                           max(ubo.lighting.w, 1.0) + 0.5 + ubo.viewport.zw;
            vec3 e0 = texture(irradiance, lightUV).rgb;
            vec3 rad = e0;
            if (fs_in.fNormalSampl > 0)
            {
                vec2 normalUV = uv;
                if (fs_in.fIsAtlas > 0.5)
                {
                    vec2 normSize = vec2(textureSize(textures[nonuniformEXT(fs_in.fNormalSampl - 1)], 0));
                    vec2 normHalfTexel = 0.5 / max(normSize, vec2(1.0));
                    normalUV = clamp(fs_in.fTexCoord, fs_in.fAtlasCell.xy + normHalfTexel,
                                     fs_in.fAtlasCell.zw - normHalfTexel);
                }
                vec3 n = textureGrad(textures[nonuniformEXT(fs_in.fNormalSampl - 1)], normalUV, duvdx, duvdy).xyz * 2.0 - 1.0;
                float nLen = length(n);
                n = nLen > 1e-4 ? (n / nLen) : vec3(0.0, 0.0, 1.0);
                vec2 screenN = n.x * fs_in.fScreenTangent + n.y * fs_in.fScreenBitangent;
                vec3 ex = texture(irradianceDirX, lightUV).rgb;
                vec3 ey = texture(irradianceDirY, lightUV).rgb;
                rad = max(e0 * (0.35 + 0.65 * max(n.z, 0.0))
                          + 1.41421356 * (screenN.x * ex + screenN.y * ey),
                          vec3(0.0));
            }
            illumination = vec3(ubo.lighting.y) + ubo.lighting.z * rad;
        }
        outColor.rgb = toneMapFilmic(outColor.rgb * (illumination + fs_in.fEmissionOpacity.rgb));
    }
}
