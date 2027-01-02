#version 460

layout(set = 0, binding = 0) uniform UniformBufferObject
{
    mat4 u_viewProjMat;
    vec4 u_lighting; // enabled, ambient, intensity, coverage scale
    vec4 u_viewport; // viewport size, lighting capture UV offset
} ubo;

struct BufferData
{
    mat4 modelMat;
    vec4 color;
    vec4 texSamples;
    vec4 emissionOpacity;
};

layout(std430, set = 0, binding = 1) readonly buffer Block
{
    BufferData Transforms[];
};

layout(push_constant) uniform SceneCapturePush
{
    mat4 prevViewProj;
    vec4 prevCapture;    // prevCoverageScale, prevUvOffset.xy, bounceStrength
    vec4 lightingExtent; // width, height, unused, unused
} capture;

layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_texCoordDrawID;

layout(location = 0) out VS_OUT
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
    flat vec4 fConeData; // captureConeDir.xy, coneHalfAngleRad, coneSoftness
} vs_out;

void main()
{
    int drawID = int(a_texCoordDrawID.z);
    BufferData cur = Transforms[drawID];

    vec4 emissionOpacity = cur.emissionOpacity;
    float receivesLight = emissionOpacity.a >= 0.0 ? 1.0 : 0.0;
    if (receivesLight < 0.5)
        emissionOpacity.a = -emissionOpacity.a - 1.0;

    // Emitters handled by the direct elevated/mounted pass encode modelMat[2][3] < -0.5 so
    // they do not double-emit into Radiance Cascades (while still keeping their opacity blocker).
    if (cur.modelMat[2][3] < -0.5)
    {
        emissionOpacity.rgb = vec3(0.0);
    }

    bool hasEmission = any(greaterThan(emissionOpacity.rgb, vec3(0.0)));
    // Cull non-emitting, non-blocking, or invisible sprites before rasterization.
    if (cur.color.a <= 0.001 || (emissionOpacity.a <= 0.001 && !hasEmission))
    {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }

    vec2 rawUV = a_texCoordDrawID.xy;
    vs_out.fMaskCoord = rawUV;
    vs_out.fTexCoord = rawUV;
    vs_out.fAtlasCell = vec4(0.0, 0.0, 1.0, 1.0);
    vs_out.fIsAtlas = 0.0;

    uint animPacked = uint(max(cur.texSamples.w, 0.0) + 0.5);
    if (animPacked > 0u)
    {
        uint cols = animPacked & 0x3Fu;
        uint rows = (animPacked >> 6u) & 0x3Fu;
        uint frame = (animPacked >> 12u) & 0xFFFu;
        if (cols > 0u && rows > 0u)
        {
            uint col = frame % cols;
            uint row = frame / cols;
            vec2 cellSize = vec2(1.0 / float(cols), 1.0 / float(rows));
            vec2 cellMin = vec2(float(col), float(row)) * cellSize;
            vec2 cellMax = cellMin + cellSize;
            vs_out.fTexCoord = mix(cellMin, cellMax, rawUV);
            vs_out.fAtlasCell = vec4(cellMin, cellMax);
            vs_out.fIsAtlas = 1.0;
        }
    }

    vs_out.fColor = cur.color;
    vs_out.fEmissionOpacity = emissionOpacity;
    vs_out.fReceivesLight = receivesLight;
    vs_out.fDiffSampl = int(cur.texSamples.x);
    vs_out.fExtraSampl = int(cur.texSamples.y);
    float rawExtraMaps = cur.texSamples.z;
    uint packedExtraMaps =
        uint(max(rawExtraMaps < 0.0 ? (-rawExtraMaps - 1.0) : rawExtraMaps, 0.0) + 0.5);
    vs_out.fHeightSampl = int((packedExtraMaps >> 12u) & 0xFFFu);

    mat4 modelMat = cur.modelMat;
    vec3 coneParams = vec3(modelMat[0][3], modelMat[1][3], modelMat[2][3]);
    modelMat[0][3] = 0.0;
    modelMat[1][3] = 0.0;
    modelMat[2][3] = 0.0;

    if (hasEmission && coneParams.y > 0.001)
    {
        vec2 basisX = length(modelMat[0].xy) > 1e-6 ? normalize(modelMat[0].xy) : vec2(1.0, 0.0);
        vec2 basisY = length(modelMat[1].xy) > 1e-6 ? normalize(modelMat[1].xy) : vec2(0.0, 1.0);
        vec2 worldConeDir = basisX * cos(coneParams.x) + basisY * sin(coneParams.x);
        vec2 clipConeDir = (ubo.u_viewProjMat * vec4(worldConeDir, 0.0, 0.0)).xy;
        vec2 pixelConeDir = clipConeDir * max(capture.lightingExtent.xy, vec2(1.0));
        vec2 captureConeDir = length(pixelConeDir) > 1e-6 ? normalize(pixelConeDir) : vec2(1.0, 0.0);
        vs_out.fConeData = vec4(captureConeDir, coneParams.y, coneParams.z);
    }
    else
    {
        vs_out.fConeData = vec4(1.0, 0.0, 0.0, 0.0);
    }

    mat4 mvp = ubo.u_viewProjMat * modelMat;
    float coverageScale = max(ubo.u_lighting.w, 1.0);
    vec3 localPos = a_position;

    // Guarantee sub-texel light strips rasterize reliably while conserving total flux.
    if (hasEmission && capture.lightingExtent.x > 0.0 && capture.lightingExtent.y > 0.0)
    {
        vec4 clipCenter = mvp * vec4(0.0, 0.0, a_position.z, 1.0);
        float w = max(abs(clipCenter.w), 1e-6);
        float invScale = 0.5 / (w * coverageScale);
        float lenX = length(mvp[0].xy * invScale * capture.lightingExtent.xy);
        float lenY = length(mvp[1].xy * invScale * capture.lightingExtent.xy);
        const float minTexels = 1.15;
        float energyScale = 1.0;
        if (lenX > 1e-4 && lenX < minTexels)
        {
            localPos.x *= minTexels / lenX;
            energyScale *= lenX / minTexels;
        }
        if (lenY > 1e-4 && lenY < minTexels)
        {
            localPos.y *= minTexels / lenY;
            energyScale *= lenY / minTexels;
        }
        vs_out.fEmissionOpacity.rgb *= energyScale;
    }

    if (capture.prevCapture.w > 0.001)
    {
        vec4 prevClip = capture.prevViewProj * (modelMat * vec4(a_position, 1.0));
        float prevW = max(abs(prevClip.w), 1e-6);
        vs_out.fPrevLightUV = (prevClip.xy / prevW) / (2.0 * max(capture.prevCapture.x, 1.0))
                              + 0.5 + capture.prevCapture.yz;
    }
    else
    {
        vs_out.fPrevLightUV = vec2(-1.0);
    }

    gl_Position = mvp * vec4(localPos, 1.0);
    gl_Position.xy = gl_Position.xy / coverageScale + 2.0 * ubo.u_viewport.zw * gl_Position.w;
}
