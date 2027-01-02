#version 460

#extension GL_EXT_nonuniform_qualifier : require

layout(set = 0, binding = 2) uniform sampler2D textures[512];

layout(location = 0) in VS_OUT
{
    vec2 fTexCoord;
    vec2 fMaskCoord;
    flat vec4 fAtlasCell;
    flat float fIsAtlas;
    flat float fColorAlpha;
    flat int fDiffSampl;
    flat int fExtraSampl;
    flat int fHeightSampl;
} fs_in;

layout(location = 0) out float outOccluder;

// Matches radiance_scene.frag: pixels <= 0.46 are flush ground/sidewalk aprons, not walls.
const float FLOOR_HEIGHT_THRESHOLD = 0.46;

void main()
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

    float alpha = fs_in.fColorAlpha
                * textureGrad(textures[nonuniformEXT(fs_in.fDiffSampl)], uv, duvdx, duvdy).a;
    if (fs_in.fExtraSampl > 0)
    {
        alpha *= texture(textures[nonuniformEXT(fs_in.fExtraSampl - 1)], fs_in.fMaskCoord).a;
    }
    if (alpha <= 0.35)
        discard;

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
            discard;
    }

    outOccluder = 1.0;
}
