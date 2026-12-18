#version 460

#extension GL_EXT_nonuniform_qualifier : require

layout(set = 0, binding = 2) uniform sampler2D textures[512];
layout(set = 1, binding = 0) uniform sampler2D historyIrradiance;

layout(push_constant) uniform SceneCapturePush
{
    mat4 prevViewProj;
    vec4 prevCapture;    // prevCoverageScale, prevUvOffset.xy, bounceStrength
    vec4 lightingExtent;
} capture;

layout(location = 0) in VS_OUT
{
    vec4 fColor;
    vec2 fTexCoord;
    vec2 fMaskCoord;
    vec2 fPrevLightUV;
    flat vec4 fAtlasCell;
    flat float fIsAtlas;
    flat int fDiffSampl;
    flat int fExtraSampl;
    flat vec4 fEmissionOpacity;
    flat float fReceivesLight;
} fs_in;

layout(location = 0) out vec4 outScene;

void main()
{
    vec2 uv = fs_in.fTexCoord;
    if (fs_in.fIsAtlas > 0.5)
    {
        vec2 texSize = vec2(textureSize(textures[nonuniformEXT(fs_in.fDiffSampl)], 0));
        vec2 halfTexel = 0.5 / max(texSize, vec2(1.0));
        uv = clamp(uv, fs_in.fAtlasCell.xy + halfTexel, fs_in.fAtlasCell.zw - halfTexel);
    }
    vec4 surface = fs_in.fColor * texture(textures[nonuniformEXT(fs_in.fDiffSampl)], uv);
    if (fs_in.fExtraSampl > 0)
    {
        surface *= texture(textures[nonuniformEXT(fs_in.fExtraSampl - 1)], fs_in.fMaskCoord);
    }
    vec3 emission = max(fs_in.fEmissionOpacity.rgb, vec3(0.0));
    float opacity = clamp(fs_in.fEmissionOpacity.a, 0.0, 1.0);
    bool hasEmission = any(greaterThan(emission, vec3(0.0)));
    if (surface.a <= 0.001 || (opacity <= 0.001 && !hasEmission))
        discard;

    vec3 bounceRadiance = vec3(0.0);
    if (capture.prevCapture.w > 0.001 && opacity > 0.001 && fs_in.fReceivesLight > 0.5)
    {
        vec2 prevUV = fs_in.fPrevLightUV;
        if (all(greaterThanEqual(prevUV, vec2(0.0))) && all(lessThanEqual(prevUV, vec2(1.0))))
        {
            vec3 prevLight = max(texture(historyIrradiance, prevUV).rgb, vec3(0.0));
            bounceRadiance = capture.prevCapture.w * prevLight * opacity;
        }
    }

    // Preserve authored opacity: non-blocking emitters (opacity == 0) add radiance
    // without casting shadows or overwriting underlying surfaces.
    outScene = vec4(surface.rgb * (emission + bounceRadiance) * surface.a, opacity * surface.a);
}
