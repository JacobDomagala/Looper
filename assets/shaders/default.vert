#version 460

layout(set = 0, binding = 0) uniform UniformBufferObject
{
   mat4 u_viewProjMat;
   vec4 u_lighting; // enabled, ambient, intensity, coverage scale
   vec4 u_viewport; // viewport size, lighting capture UV offset
   vec4 u_postFx;   // rewind intensity, rewind time (s), smear dir X, smear dir Y
   vec4 u_fogOfWar;       // active, exploredBrightness, exploredDesaturation, exploreMemory
   vec4 u_fogWorldBounds; // worldOrigin.xy, worldSize.xy
}
ubo;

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

layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_texCoordDrawID;

layout(location = 0) out VS_OUT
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
vs_out;

void
main(void)
{
   float drawID = a_texCoordDrawID.z;
   BufferData curInstanceData = Transforms[int(drawID)];

   // Hidden light-only emitters (texSamples.x < 0) are culled from the visible pass.
   if (curInstanceData.texSamples.x < -0.5)
   {
      gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
      return;
   }

   vec2 rawUV = a_texCoordDrawID.xy;
   vs_out.fMaskCoord = rawUV;
   vs_out.fTexCoord = rawUV;
   vs_out.fAtlasCell = vec4(0.0, 0.0, 1.0, 1.0);
   vs_out.fIsAtlas = 0.0;

   uint animPacked = uint(max(curInstanceData.texSamples.w, 0.0) + 0.5);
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

   vs_out.fColor = curInstanceData.color;
   vs_out.fEmissionOpacity = curInstanceData.emissionOpacity;
   // The sign encodes receiving light without growing the per-instance SSBO stride.
   vs_out.fReceivesLight = curInstanceData.emissionOpacity.a >= 0.0 ? 1.0 : 0.0;
   if (vs_out.fReceivesLight < 0.5)
       vs_out.fEmissionOpacity.a = -curInstanceData.emissionOpacity.a - 1.0;

   vs_out.fDiffSampl = int(curInstanceData.texSamples.x);
   vs_out.fExtraSampl = int(curInstanceData.texSamples.y);
   float rawExtraMaps = curInstanceData.texSamples.z;
   uint packedExtraMaps =
      uint(max(rawExtraMaps < 0.0 ? (-rawExtraMaps - 1.0) : rawExtraMaps, 0.0) + 0.5);
   vs_out.fNormalSampl = int(packedExtraMaps & 0xFFFu);

   mat4 modelMat = curInstanceData.modelMat;
   // Unused affine bottom-row entries carry cone parameters for radiance capture.
   modelMat[0][3] = 0.0;
   modelMat[1][3] = 0.0;
   modelMat[2][3] = 0.0;
   mat4 mvp = ubo.u_viewProjMat * modelMat;
   if (vs_out.fNormalSampl > 0)
   {
      vec2 viewportSize = max(ubo.u_viewport.xy, vec2(1.0));
      vec2 screenT = mvp[0].xy * viewportSize;
      vec2 screenB = mvp[1].xy * viewportSize;
      vs_out.fScreenTangent = length(screenT) > 1e-6 ? normalize(screenT) : vec2(1.0, 0.0);
      vs_out.fScreenBitangent = length(screenB) > 1e-6 ? normalize(screenB) : vec2(0.0, -1.0);
   }
   else
   {
      vs_out.fScreenTangent = vec2(1.0, 0.0);
      vs_out.fScreenBitangent = vec2(0.0, -1.0);
   }

   vs_out.fWorldPos = (modelMat * vec4(a_position.xyz, 1.0f)).xy;
   gl_Position = mvp * vec4(a_position.xyz, 1.0f);
}
