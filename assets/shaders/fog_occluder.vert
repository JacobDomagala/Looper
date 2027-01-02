#version 460

layout(set = 0, binding = 0) uniform UniformBufferObject
{
    mat4 u_viewProjMat;
    vec4 u_lighting;
    vec4 u_viewport;
    vec4 u_postFx;
    vec4 u_fogOfWar;
    vec4 u_fogWorldBounds;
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

layout(push_constant) uniform FogOccluderPush
{
    float wallOpacityThreshold;
    int playerRenderIdx;
    int pad0;
    int pad1;
} params;

layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_texCoordDrawID;

layout(location = 0) out VS_OUT
{
    vec2 fTexCoord;
    vec2 fMaskCoord;
    flat vec4 fAtlasCell;
    flat float fIsAtlas;
    flat float fColorAlpha;
    flat int fDiffSampl;
    flat int fExtraSampl;
    flat int fHeightSampl;
} vs_out;

void main()
{
    int drawID = int(a_texCoordDrawID.z);
    if (drawID == params.playerRenderIdx)
    {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }

    BufferData cur = Transforms[drawID];
    float opacity = cur.emissionOpacity.a;
    if (opacity < 0.0)
        opacity = -opacity - 1.0;

    // Only solid tall walls/buildings (opacity >= threshold) block Fog of War line-of-sight.
    if (cur.texSamples.x < -0.5 || cur.color.a <= 0.001 || opacity < params.wallOpacityThreshold)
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

    vs_out.fColorAlpha = cur.color.a;
    vs_out.fDiffSampl = int(cur.texSamples.x);
    vs_out.fExtraSampl = int(cur.texSamples.y);
    uint packedExtraMaps = uint(max(cur.texSamples.z, 0.0) + 0.5);
    vs_out.fHeightSampl = int((packedExtraMaps >> 12u) & 0xFFFu);

    mat4 modelMat = cur.modelMat;
    modelMat[0][3] = 0.0;
    modelMat[1][3] = 0.0;
    modelMat[2][3] = 0.0;
    gl_Position = ubo.u_viewProjMat * modelMat * vec4(a_position, 1.0);
}
