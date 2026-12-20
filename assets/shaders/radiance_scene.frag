#version 460

#extension GL_EXT_nonuniform_qualifier : require

layout(set = 0, binding = 2) uniform sampler2D textures[512];
layout(set = 1, binding = 0) uniform sampler2D historyIrradiance;

layout(push_constant) uniform SceneCapturePush
{
    mat4 prevViewProj;
    vec4 prevCapture;    // prevCoverageScale, prevUvOffset.xy, bounceStrength
    vec4 lightingExtent; // width, height, coverageScale, unused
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
    flat int fHeightSampl;
    flat vec4 fEmissionOpacity;
    flat float fReceivesLight;
    flat vec4 fConeData;
} fs_in;

layout(location = 0) out vec4 outScene;
layout(location = 1) out float outHeight;
layout(location = 2) out vec4 outCone;

// Calibrated to the linear Relay height-map range:
// <= 0.46: ground, sidewalks, curbs, grates, door tracks, and flush floor clutter (never blocks light)
// 0.46..0.60: low and medium props (cast 2.5D shadows without blocking distant lights)
// >= 0.60: buildings, walls, containers, and tall structures (block light completely at all distances)
const float FLOOR_HEIGHT_THRESHOLD = 0.46;
const float WALL_HEIGHT_THRESHOLD = 0.60;

void main()
{
    vec4 surface = vec4(1.0);
    if (fs_in.fDiffSampl >= 0)
    {
        // Compute derivatives before atlas clamping so hardware 2x2 pixel quads never
        // collapse dFdx/dFdy to zero and strobe MIP levels at atlas borders during camera pans.
        vec2 duvdx = dFdx(fs_in.fTexCoord);
        vec2 duvdy = dFdy(fs_in.fTexCoord);
        vec2 uv = fs_in.fTexCoord;
        if (fs_in.fIsAtlas > 0.5)
        {
            vec2 texSize = vec2(textureSize(textures[nonuniformEXT(fs_in.fDiffSampl)], 0));
            vec2 halfTexel = 0.5 / max(texSize, vec2(1.0));
            uv = clamp(uv, fs_in.fAtlasCell.xy + halfTexel, fs_in.fAtlasCell.zw - halfTexel);
        }
        surface = fs_in.fColor * textureGrad(textures[nonuniformEXT(fs_in.fDiffSampl)], uv, duvdx, duvdy);
        if (fs_in.fExtraSampl > 0)
        {
            surface *= texture(textures[nonuniformEXT(fs_in.fExtraSampl - 1)], fs_in.fMaskCoord);
        }
    }
    vec3 emission = max(fs_in.fEmissionOpacity.rgb, vec3(0.0));
    float opacity = clamp(fs_in.fEmissionOpacity.a, 0.0, 1.0);
    bool hasEmission = any(greaterThan(emission, vec3(0.0)));
    if (surface.a <= 0.001 || (opacity <= 0.001 && !hasEmission))
        discard;

    float effectiveOpacity = opacity;
    float occlusionHeight = 0.0;
    if (opacity > 0.001)
    {
        if (fs_in.fHeightSampl > 0)
        {
            ivec2 hSize = textureSize(textures[nonuniformEXT(fs_in.fHeightSampl - 1)], 0);
            vec2 heightUV = fs_in.fTexCoord;
            if (fs_in.fIsAtlas > 0.5)
            {
                vec2 hHalfTexel = 0.5 / max(vec2(hSize), vec2(1.0));
                heightUV = clamp(heightUV, fs_in.fAtlasCell.xy + hHalfTexel,
                                 fs_in.fAtlasCell.zw - hHalfTexel);
            }
            ivec2 hTexel = clamp(ivec2(floor(heightUV * vec2(hSize))), ivec2(0), hSize - 1);
            float rawHeight = texelFetch(textures[nonuniformEXT(fs_in.fHeightSampl - 1)], hTexel, 0).r;
            if (rawHeight <= FLOOR_HEIGHT_THRESHOLD)
            {
                effectiveOpacity = 0.0;
                occlusionHeight = 0.0;
            }
            else if (opacity >= 0.99)
            {
                // Explicitly authored 100% solid structures (e.g., full buildings) block at full height.
                occlusionHeight = 1.0;
            }
            else
            {
                occlusionHeight = clamp((rawHeight - FLOOR_HEIGHT_THRESHOLD)
                                            / (WALL_HEIGHT_THRESHOLD - FLOOR_HEIGHT_THRESHOLD),
                                        0.0, 1.0);
            }
        }
        else
        {
            // Sprites without a height map retain full-height 2D occlusion.
            occlusionHeight = 1.0;
        }
    }

    if (effectiveOpacity <= 0.001 && !hasEmission)
        discard;

    vec3 bounceRadiance = vec3(0.0);
    if (capture.prevCapture.w > 0.001 && effectiveOpacity > 0.001 && fs_in.fReceivesLight > 0.5)
    {
        vec2 prevUV = fs_in.fPrevLightUV;
        if (all(greaterThanEqual(prevUV, vec2(0.0))) && all(lessThanEqual(prevUV, vec2(1.0))))
        {
            vec3 prevLight = max(texture(historyIrradiance, prevUV).rgb, vec3(0.0));
            bounceRadiance = capture.prevCapture.w * prevLight * effectiveOpacity;
        }
    }

    // Smoothly fade radiance strictly within the outer off-screen capture margin so lights
    // entering or exiting the capture rectangle glide in/out without single-frame popping.
    float marginUV = 0.5 * (1.0 - 1.0 / max(capture.lightingExtent.z, 1.0));
    float fadeWidth = min(marginUV * 0.65, 0.15);
    float borderFade = 1.0;
    if (fadeWidth > 1e-4)
    {
        vec2 captureUV = gl_FragCoord.xy / max(capture.lightingExtent.xy, vec2(1.0));
        float edgeDist = min(min(captureUV.x, 1.0 - captureUV.x), min(captureUV.y, 1.0 - captureUV.y));
        borderFade = smoothstep(0.0, fadeWidth, edgeDist);
    }

    // Preserve authored opacity: non-blocking emitters (effectiveOpacity == 0) add radiance
    // without casting shadows or overwriting underlying surfaces.
    float outAlpha = effectiveOpacity * surface.a;
    outScene = vec4(surface.rgb * (emission + bounceRadiance) * borderFade * surface.a, outAlpha);
    outHeight = outAlpha > 0.001 ? occlusionHeight : 0.0;

    if (hasEmission && fs_in.fConeData.z > 0.001)
    {
        float halfAngle = fs_in.fConeData.z;
        float softness = clamp(fs_in.fConeData.w, 0.0, 1.0);
        float cosOuter = cos(halfAngle);
        float cosInner = cos(halfAngle * (1.0 - softness));
        float dirAngle = atan(fs_in.fConeData.y, fs_in.fConeData.x);
        outCone = vec4(dirAngle, cosOuter, cosInner, 1.0);
    }
    else if (hasEmission)
    {
        // Omnidirectional emitter overwrites any underlying cone direction.
        outCone = vec4(0.0, -2.0, -2.0, 1.0);
    }
    else
    {
        // Non-emitting occluder preserves underlying cone data via SRC_ALPHA = 0.
        outCone = vec4(0.0);
    }
}
