// Direction-first atlas: each tile contains the entire probe grid for one ray.
// Spatial interpolation is explicit so filtering can never cross direction tiles.
const float TWO_PI = 6.28318530718;
// Exceeds the max cascade-0-to-1 probe offset (0.75 * sqrt(2) * 4 = 4.243) so
// every Bilinear Fix segment from cascade c to cascade c+1 points strictly forward.
const float CASCADE_BASE_INTERVAL = 4.5;

layout(push_constant) uniform CascadeParameters
{
    ivec2 extent;
    int cascade;
    int cascadeCount;
    int jump;
    ivec2 gridOrigin;
} params;

ivec2 probeCount(int cascade)
{
    int spacing = 2 << cascade;
    // Extra probes bracket both boundaries as the world grid scrolls past them.
    return (params.extent + spacing - 1) / spacing + 2;
}

vec2 probeOffset(int cascade)
{
    float spacing = float(2 << cascade);
    return -mod(vec2(params.gridOrigin) + spacing * 0.5, spacing);
}

float cascadeIntervalStart(int cascade)
{
    float scale = exp2(2.0 * float(cascade));
    return CASCADE_BASE_INTERVAL * (scale - 1.0) / 3.0;
}

float cascadeIntervalLength(int cascade)
{
    return CASCADE_BASE_INTERVAL * exp2(2.0 * float(cascade));
}

vec2 cascadeDirection(int direction, int cascade)
{
    int tiles = 2 << cascade;
    float angle = TWO_PI * (float(direction) + 0.5) / float(tiles * tiles);
    return vec2(cos(angle), sin(angle));
}

vec4 sampleCascade(sampler2D atlas, vec2 position, int direction, int cascade)
{
    int tiles = 2 << cascade;
    ivec2 probes = probeCount(cascade);
    ivec2 tile = ivec2(direction % tiles, direction / tiles) * probes;
    vec2 grid = (position - probeOffset(cascade)) / float(tiles);
    ivec2 lower = ivec2(floor(grid));
    vec2 weight = fract(grid);
    ivec2 p00 = clamp(lower, ivec2(0), probes - 1);
    ivec2 p11 = clamp(lower + 1, ivec2(0), probes - 1);
    vec4 a = texelFetch(atlas, tile + p00, 0);
    vec4 b = texelFetch(atlas, tile + ivec2(p11.x, p00.y), 0);
    vec4 c = texelFetch(atlas, tile + ivec2(p00.x, p11.y), 0);
    vec4 d = texelFetch(atlas, tile + p11, 0);
    return mix(mix(a, b, weight.x), mix(c, d, weight.x), weight.y);
}
