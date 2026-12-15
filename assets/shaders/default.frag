#version 460

#extension GL_ARB_shader_storage_buffer_object : require
#extension GL_ARB_shader_image_load_store : require
#extension GL_ARB_gpu_shader_int64 : enable

layout(set = 0, binding = 2) uniform sampler2D textures[256];
layout(set = 0, binding = 3) uniform sampler2D irradiance;
layout(set = 0, binding = 4) uniform sampler2D irradianceDirX;
layout(set = 0, binding = 5) uniform sampler2D irradianceDirY;
layout(set = 0, binding = 0) uniform UniformBufferObject
{
    mat4 projection;
    mat4 view;
    vec4 cameraPosition;
    vec4 lighting; // enabled, ambient, intensity, coverage scale
    vec4 viewport; // width, height, lighting capture UV offset
} ubo;

layout(location = 0) in VS_OUT
{
   vec4 fColor;
   vec2 fTexCoord;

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
    vec4 base = texture(textures[fs_in.fDiffSampl], fs_in.fTexCoord);
    vec4 mask = texture(textures[fs_in.fExtraSampl], fs_in.fTexCoord);
    outColor = fs_in.fColor * base * mask;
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
                vec3 n = texture(textures[fs_in.fNormalSampl - 1], fs_in.fTexCoord).xyz * 2.0 - 1.0;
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
