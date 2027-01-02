#version 460

#extension GL_EXT_nonuniform_qualifier : require

layout(set = 0, binding = 2) uniform sampler2D textures[512];
layout(set = 0, binding = 3) uniform sampler2D irradiance;
layout(set = 0, binding = 4) uniform sampler2D irradianceDirX;
layout(set = 0, binding = 5) uniform sampler2D irradianceDirY;
layout(set = 0, binding = 6) uniform sampler2D fogVisibility;
layout(set = 0, binding = 7) uniform sampler2D fogExplored;
layout(set = 0, binding = 0) uniform UniformBufferObject
{
    mat4 viewProj;
    vec4 lighting;       // enabled, ambient, intensity, coverage scale
    vec4 viewport;       // width, height, lighting capture UV offset
    vec4 postFx;         // rewind intensity, rewind time (s), smear dir X, smear dir Y
    vec4 fogOfWar;       // active, exploredBrightness, exploredDesaturation, exploreMemory
    vec4 fogWorldBounds; // worldOrigin.xy, worldSize.xy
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
   vec2 fWorldPos;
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
    vec2 uvMin = vec2(0.0);
    vec2 uvMax = vec2(1.0);
    if (fs_in.fIsAtlas > 0.5)
    {
        vec2 texSize = vec2(textureSize(textures[nonuniformEXT(fs_in.fDiffSampl)], 0));
        vec2 halfTexel = 0.5 / max(texSize, vec2(1.0));
        uvMin = fs_in.fAtlasCell.xy + halfTexel;
        uvMax = fs_in.fAtlasCell.zw - halfTexel;
        uv = clamp(uv, uvMin, uvMax);
    }

    float rewindAmt = clamp(ubo.postFx.x, 0.0, 1.0);
    vec4 base = textureGrad(textures[nonuniformEXT(fs_in.fDiffSampl)], uv, duvdx, duvdy);
    if (rewindAmt > 0.001)
    {
        float rewindT = ubo.postFx.y;
        vec2 screenUV = gl_FragCoord.xy / max(ubo.viewport.xy, vec2(1.0));
        vec2 smearDir = length(ubo.postFx.zw) > 0.01 ? normalize(ubo.postFx.zw) : vec2(1.0, 0.0);
        vec2 pxStep = duvdx * smearDir.x + duvdy * smearDir.y;

        // Horizontal VHS slice jitter.
        float band = floor(screenUV.y * 44.0 + rewindT * 20.0);
        float bandHash = fract(sin(dot(vec2(band, floor(rewindT * 24.0)), vec2(127.1, 311.7))) * 43758.5453);
        float glitchPx = step(0.84, bandHash) * (((bandHash - 0.84) / 0.16) * 2.0 - 1.0) * 14.0 * rewindAmt;

        // Chromatic RGB split + trailing smear along rewind direction.
        float caPx = (3.8 + 2.4 * sin(rewindT * 26.0 + screenUV.y * 14.0)) * rewindAmt;
        float smearPx = 7.5 * rewindAmt;

        vec2 uvCenter = clamp(uv + pxStep * glitchPx, uvMin, uvMax);
        vec2 uvRed = clamp(uv + pxStep * (glitchPx - caPx), uvMin, uvMax);
        vec2 uvBlue = clamp(uv + pxStep * (glitchPx + caPx), uvMin, uvMax);
        vec2 uvSmear1 = clamp(uv + pxStep * (glitchPx - smearPx), uvMin, uvMax);
        vec2 uvSmear2 = clamp(uv + pxStep * (glitchPx - 2.0 * smearPx), uvMin, uvMax);

        vec4 sCenter = textureGrad(textures[nonuniformEXT(fs_in.fDiffSampl)], uvCenter, duvdx, duvdy);
        vec4 sRed = textureGrad(textures[nonuniformEXT(fs_in.fDiffSampl)], uvRed, duvdx, duvdy);
        vec4 sBlue = textureGrad(textures[nonuniformEXT(fs_in.fDiffSampl)], uvBlue, duvdx, duvdy);
        vec4 sSmear1 = textureGrad(textures[nonuniformEXT(fs_in.fDiffSampl)], uvSmear1, duvdx, duvdy);
        vec4 sSmear2 = textureGrad(textures[nonuniformEXT(fs_in.fDiffSampl)], uvSmear2, duvdx, duvdy);

        vec3 splitRgb = vec3(
            mix(sCenter.r, sRed.r, 0.85 * rewindAmt),
            sCenter.g,
            mix(sCenter.b, sBlue.b, 0.85 * rewindAmt));
        vec3 smearedRgb = splitRgb * 0.56 + sSmear1.rgb * 0.28 + sSmear2.rgb * 0.16;
        float smearedAlpha = max(sCenter.a, max(sSmear1.a * 0.55, sSmear2.a * 0.30) * rewindAmt);
        base = vec4(mix(base.rgb, smearedRgb, rewindAmt), mix(base.a, smearedAlpha, rewindAmt));
    }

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
    if (ubo.fogOfWar.x > 0.5)
    {
        vec2 screenUV = gl_FragCoord.xy / max(ubo.viewport.xy, vec2(1.0));
        float curVis = clamp(texture(fogVisibility, screenUV).r, 0.0, 1.0);
        if (ubo.fogOfWar.w > 0.5)
        {
            vec2 worldUV = (fs_in.fWorldPos - ubo.fogWorldBounds.xy)
                         / max(ubo.fogWorldBounds.zw, vec2(1e-4));
            float explored = clamp(texture(fogExplored, worldUV).r, 0.0, 1.0);
            float memVis = max(curVis, explored);
            float lum = dot(outColor.rgb, vec3(0.2126, 0.7152, 0.0722));
            vec3 memTint = vec3(lum) * vec3(0.78, 0.86, 1.0);
            vec3 exploredRgb =
                mix(outColor.rgb, memTint, clamp(ubo.fogOfWar.z, 0.0, 1.0)) * ubo.fogOfWar.y;
            outColor.rgb = mix(exploredRgb, outColor.rgb, curVis) * memVis;
        }
        else
        {
            outColor.rgb *= curVis;
        }
    }
    if (rewindAmt > 0.001)
    {
        float rewindT = ubo.postFx.y;
        vec2 screenUV = gl_FragCoord.xy / max(ubo.viewport.xy, vec2(1.0));

        // Subtle cyberpunk cyan-teal shadow / magenta highlight color grade.
        float lum = dot(outColor.rgb, vec3(0.2126, 0.7152, 0.0722));
        vec3 cyberTint = mix(vec3(0.14, 0.82, 1.05), vec3(1.12, 0.38, 0.92), smoothstep(0.25, 0.85, lum));
        vec3 graded = mix(outColor.rgb, outColor.rgb * cyberTint + vec3(0.015, 0.055, 0.085) * (1.0 - lum), 0.48 * rewindAmt);

        // Animated CRT scanlines + scrolling VHS tracking band.
        float scan = 1.0 - 0.14 * rewindAmt * (0.5 + 0.5 * sin(gl_FragCoord.y * 1.65 - rewindT * 48.0));
        float wavePos = fract(screenUV.y + rewindT * 0.55);
        float trackingBand = exp(-pow((wavePos - 0.5) * 18.0, 2.0)) * 0.22 * rewindAmt;

        // Radial neon-edged vignette.
        float edgeDist = length((screenUV - 0.5) * vec2(1.25, 1.0));
        float vignette = 1.0 - smoothstep(0.32, 0.88, edgeDist) * 0.38 * rewindAmt;
        vec3 edgeGlow = mix(vec3(0.08, 0.88, 1.0), vec3(0.95, 0.16, 0.68), screenUV.x)
                        * smoothstep(0.42, 0.92, edgeDist) * 0.20 * rewindAmt;

        outColor.rgb = graded * scan * vignette + vec3(0.18, 0.86, 1.0) * trackingBand + edgeGlow;
    }
}
